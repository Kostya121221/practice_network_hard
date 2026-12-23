#include "service.h"

#include <algorithm>
#include <utility>

namespace tsk {
namespace {
Frame reply(const Frame &request, std::uint8_t type) {
  Frame result;
  result.type = type;
  result.command = request.command;
  result.id = request.id;
  return result;
}

std::uint8_t statusCode(practice::Status status) {
  switch (status) {
  case practice::Status::queued: return QUEUED;
  case practice::Status::running: return RUNNING;
  case practice::Status::completed: return COMPLETED;
  case practice::Status::failed: return FAILED;
  case practice::Status::cancelled: return CANCELLED;
  }
  return 0;
}

std::uint64_t taskSize(const practice::Task &task) {
  const std::uint64_t fixed = MIN_TASK_SIZE;
  return fixed + task.id.size() + task.type.size() + task.payload.size() + task.error.size();
}

bool encodeTask(Writer &out, const practice::Task &task, std::uint32_t limit) {
  if (taskSize(task) > limit - out.data().size())
    return out.reject(MESSAGE_TOO_LARGE);
  TaskRecord record;
  record.id = task.id;
  record.type = task.type;
  record.payload = task.payload;
  record.priority = static_cast<std::uint8_t>(task.priority);
  record.status = statusCode(task.status);
  record.createdAt = static_cast<std::uint64_t>(task.createdAt);
  record.updatedAt = static_cast<std::uint64_t>(task.updatedAt);
  record.error = task.error;
  return writeTask(out, record);
}

void writeList(Writer &out, const practice::TaskSystem &core, std::uint8_t status,
               std::uint32_t limit) {
  std::size_t count = 0;
  for (std::size_t i = 0; i < core.size(); ++i) {
    if (status == 0 || statusCode(core.at(i)->status) == status)
      ++count;
  }
  if (count > UINT32_MAX) {
    out.reject(MESSAGE_TOO_LARGE);
    return;
  }
  out.putU32(static_cast<std::uint32_t>(count));
  for (std::size_t i = 0; i < core.size() && out.error() == OK; ++i) {
    const auto &task = *core.at(i);
    if (status == 0 || statusCode(task.status) == status)
      encodeTask(out, task, limit);
  }
}

StatsRecord makeStats(const practice::Statistics &stats) {
  StatsRecord result;
  result.total = stats.total;
  result.queued = stats.queued;
  result.running = stats.running;
  result.completed = stats.completed;
  result.failed = stats.failed;
  result.cancelled = stats.cancelled;
  result.hasMaxPriority = stats.hasQueued;
  result.maxPriority = static_cast<std::uint8_t>(stats.maxQueuedPriority);
  return result;
}

struct TaskArgs {
  std::string id, type, text;
  std::uint8_t priority = 0;
  std::uint8_t status = 0;
};

Error readArgs(const Frame &request, TaskArgs &args) {
  Reader in(request.payload);
  bool hasFilter = false;
  switch (request.command) {
  case CREATE:
    in.getShort(args.type);
    in.getU8(args.priority);
    in.getLong(args.text);
    if (args.type.empty() || args.priority > 100)
      in.reject(INVALID_ARGUMENTS);
    break;
  case GET:
  case COMPLETE:
  case FAIL:
  case CANCEL:
    in.getShort(args.id);
    if (request.command == FAIL)
      in.getShort(args.text);
    if (args.id.empty() || (request.command == FAIL && args.text.empty()))
      in.reject(INVALID_ARGUMENTS);
    break;
  case LIST:
    if (in.getBool(hasFilter) && hasFilter) {
      in.getU8(args.status);
      if (args.status < QUEUED || args.status > CANCELLED)
        in.reject(INVALID_ARGUMENTS);
    }
    break;
  case START_NEXT:
  case STATS:
    break;
  default:
    return UNKNOWN_COMMAND;
  }
  return in.finish();
}

const char *describe(Error code) {
  switch (code) {
  case INVALID_FRAME: return "Ожидался кадр запроса.";
  case UNSUPPORTED_VERSION: return "Версия протокола не поддерживается.";
  case UNKNOWN_COMMAND: return "Неизвестная команда.";
  case UNAUTHORIZED: return "Требуется авторизация.";
  case INVALID_TOKEN: return "Токен не принят.";
  case NOT_FOUND: return "Задание не найдено.";
  case INVALID_UTF8: return "Строка не является UTF-8.";
  case MESSAGE_TOO_LARGE: return "Превышен лимит размера сообщения.";
  case INVALID_ARGUMENTS: return "Некорректные поля запроса.";
  default: return "Внутренняя ошибка сервера.";
  }
}
}

Frame errorFrame(const Frame &request, Error code, const std::string &message,
                 std::uint32_t limit) {
  Frame result = reply(request, ERROR);
  // min ограничивает текст размером кадра и короткой строки.
  const std::size_t maxText = limit < 4 ? 0 :
      std::min<std::uint32_t>(limit - 4, UINT16_MAX);
  std::size_t size = std::min(maxText, message.size());
  // Не разрезаем символ UTF-8 при обрезке.
  while (size > 0 && size < message.size() &&
         (static_cast<unsigned char>(message[size]) & 0xC0) == 0x80)
    --size;
  Writer payload(limit);
  if (writeError(payload, code, message.substr(0, size))) {
    result.payload = payload.take();
  } else {
    Writer fallback(limit);
    writeError(fallback, code, "");
    result.payload = fallback.take();
  }
  return result;
}

Service::Service(std::string path, std::uint32_t limit,
                 std::vector<std::string> tokens, const std::atomic<bool> &stopping)
    : path_(std::move(path)), limit_(limit), tokens_(std::move(tokens)),
      stopping_(stopping) {}

bool Service::load(std::string &error) {
  if (!core_.load(path_, error))
    return false;
  std::uint64_t largest = 0;
  for (std::size_t i = 0; i < core_.size(); ++i) {
    const auto &task = *core_.at(i);
    if (task.id.size() > UINT16_MAX || task.type.size() > UINT16_MAX ||
        task.error.size() > UINT16_MAX || !validUtf8(task.id) || !validUtf8(task.type) ||
        !validUtf8(task.payload) || !validUtf8(task.error)) {
      error = "Запись №" + std::to_string(i + 1) + " в --data не подходит для протокола TSK1.";
      return false;
    }
    // Самое большое задание должно целиком помещаться в ответ GET.
    largest = std::max(largest, taskSize(task));
  }
  if (largest > limit_) {
    error = "Для этой базы укажите --max-payload не меньше " +
            std::to_string(largest) + " байт.";
    return false;
  }
  return true;
}

bool Service::save(std::string &error) {
  return core_.save(path_, error);
}

Frame Service::reject(const Frame &request, Error code,
                      const std::string &message) const {
  return errorFrame(request, code, message.empty() ? describe(code) : message, limit_);
}

Frame Service::respond(const Frame &request, Writer &payload) const {
  if (payload.error() != OK)
    return reject(request, payload.error());
  Frame result = reply(request, RESPONSE);
  result.payload = payload.take();
  return result;
}

Frame Service::dispatch(const Frame &request, Session &session) {
  if (request.type != REQUEST)
    return reject(request, INVALID_FRAME);

  const auto command = request.command;
  if ((command < HELLO || command > QUIT) && (command < CREATE || command > STATS))
    return reject(request, UNKNOWN_COMMAND);
  if (session.state == SessionState::connected && command != HELLO)
    return reject(request, INVALID_ARGUMENTS, "Сначала отправьте HELLO.");
  if (session.state == SessionState::authRequired &&
      command != AUTH && command != PING && command != QUIT)
    return reject(request, UNAUTHORIZED);

  switch (command) {
  case HELLO:
    return hello(request, session);
  case AUTH:
    return authorize(request, session);
  case PING:
  case QUIT:
    if (!request.payload.empty())
      return reject(request, INVALID_ARGUMENTS);
    session.close = command == QUIT;
    return reply(request, RESPONSE);
  default:
    return runCommand(request);
  }
}

Frame Service::hello(const Frame &request, Session &session) const {
  if (session.state != SessionState::connected)
    return reject(request, INVALID_ARGUMENTS, "HELLO уже выполнена.");

  Reader in(request.payload);
  std::uint8_t version;
  if (!in.getU8(version) || in.finish() != OK)
    return reject(request, INVALID_ARGUMENTS);
  if (version != VERSION)
    return reject(request, UNSUPPORTED_VERSION);

  session.state = tokens_.empty() ? SessionState::ready : SessionState::authRequired;
  Writer out(limit_);
  out.putU8(VERSION);
  return respond(request, out);
}

Frame Service::authorize(const Frame &request, Session &session) const {
  if (session.state != SessionState::authRequired)
    return reject(request, INVALID_ARGUMENTS, "Авторизация уже завершена или не требуется.");

  Reader in(request.payload);
  std::string token;
  in.getShort(token);
  Error code = in.finish();
  // find ищет токен в списке разрешённых.
  if (code == OK && std::find(tokens_.begin(), tokens_.end(), token) == tokens_.end())
    code = INVALID_TOKEN;
  if (code != OK) {
    ++session.attempts;
    session.close = session.attempts >= 3;
    return reject(request, code);
  }
  session.state = SessionState::ready;
  return reply(request, RESPONSE);
}

Frame Service::runCommand(const Frame &request) {
  TaskArgs args;
  const Error code = readArgs(request, args);
  if (code != OK)
    return reject(request, code);
  if (args.text.size() > practice::maxFieldBytes)
    return reject(request, MESSAGE_TOO_LARGE, "Размер поля задания превышает 64 МиБ.");

  const std::lock_guard<std::mutex> lock(mutex_);
  if (stopping_)
    return reject(request, INTERNAL_ERROR, "Сервер завершает работу.");

  Writer out(limit_);
  if (request.command == LIST) {
    writeList(out, core_, args.status, limit_);
    return respond(request, out);
  }
  if (request.command == STATS) {
    writeStats(out, makeStats(core_.stats()));
    return respond(request, out);
  }
  if (!args.id.empty()) {
    const auto *task = core_.get(args.id);
    if (!task)
      return reject(request, NOT_FOUND);
    if (request.command == GET) {
      encodeTask(out, *task, limit_);
      return respond(request, out);
    }
  }

  // Новое состояние станет общим только после успешной записи на диск.
  practice::TaskSystem next(core_);
  std::string error;
  if (request.command == CREATE) {
    if (!next.create(args.type, args.priority, args.text, args.id, error))
      return reject(request, INTERNAL_ERROR, error);
    if (taskSize(*next.get(args.id)) > limit_)
      return reject(request, MESSAGE_TOO_LARGE);
    out.putShort(args.id);
  } else if (request.command == START_NEXT) {
    const auto *task = next.startNext(error);
    if (!task)
      return reject(request, QUEUE_EMPTY, error);
    encodeTask(out, *task, limit_);
  } else {
    bool changed = false;
    switch (request.command) {
    case COMPLETE: changed = next.complete(args.id, error); break;
    case FAIL: changed = next.fail(args.id, args.text, error); break;
    case CANCEL: changed = next.cancel(args.id, error); break;
    }
    if (!changed)
      return reject(request, INVALID_TRANSITION, error);
    encodeTask(out, *next.get(args.id), limit_);
  }

  Frame result = respond(request, out);
  if (result.type != RESPONSE)
    return result;
  if (!next.save(path_, error))
    return reject(request, INTERNAL_ERROR, "Не удалось сохранить состояние.");
  core_ = std::move(next);
  return result;
}
}
