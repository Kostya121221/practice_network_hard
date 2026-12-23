#include "commands.h"
#include "options.h"

#include <cctype>
#include <iostream>

namespace cli {
using namespace std;
using namespace tsk;

namespace {
struct CommandName {
  const char *name;
  Command code;
};

const CommandName commands[] = {
    {"hello", HELLO}, {"auth", AUTH}, {"ping", PING}, {"quit", QUIT},
    {"create", CREATE}, {"get", GET}, {"list", LIST},
    {"start-next", START_NEXT}, {"complete", COMPLETE}, {"fail", FAIL},
    {"cancel", CANCEL}, {"stats", STATS}
};

const char *const statuses[] = {
    "", "queued", "running", "completed", "failed", "cancelled"
};

uint16_t commandCode(const string &name) {
  for (const CommandName &cmd : commands) {
    if (name == cmd.name)
      return cmd.code;
  }
  return 0;
}

uint8_t statusCode(const string &name) {
  for (uint8_t i = QUEUED; i <= CANCELLED; ++i) {
    if (name == statuses[i])
      return i;
  }
  return 0;
}

const char *errorText(Error code) {
  switch (code) {
  case INVALID_FRAME: return "Повреждённый или неполный кадр.";
  case UNSUPPORTED_VERSION: return "Версия протокола не поддерживается.";
  case UNKNOWN_COMMAND: return "Неизвестная команда.";
  case UNAUTHORIZED: return "Требуется авторизация.";
  case INVALID_TOKEN: return "Токен не принят.";
  case NOT_FOUND: return "Задание не найдено.";
  case INVALID_TRANSITION: return "Недопустимый переход состояния.";
  case QUEUE_EMPTY: return "Нет ожидающих заданий.";
  case MESSAGE_TOO_LARGE: return "Превышен допустимый размер нагрузки.";
  case INVALID_UTF8: return "Строка не является UTF-8.";
  case INVALID_ARGUMENTS: return "Некорректные поля или порядок команд.";
  case INTERNAL_ERROR: return "Внутренняя ошибка сервера.";
  default: return "Неизвестная ошибка протокола.";
  }
}

bool putCreate(const Args &args, Writer &out) {
  if (args.size() != 7)
    return false;

  string type, priority;
  size_t payloadIndex = 0;
  for (size_t i = 1; i < args.size(); i += 2) {
    const auto &value = args[i + 1];
    if (args[i] == "--type")
      type = value;
    else if (args[i] == "--priority")
      priority = value;
    else if (args[i] == "--payload")
      payloadIndex = i + 1;
    else
      return false;
  }

  uint32_t n;
  if (type.empty() || payloadIndex == 0 || !parseNumber(priority, 100, n))
    return false;
  return out.putShort(type) && out.putU8(static_cast<uint8_t>(n)) &&
         out.putLong(args[payloadIndex]);
}

bool encodeArgs(uint16_t command, const Args &args, const string &token,
                Writer &out) {
  switch (command) {
  case HELLO: {
    uint32_t version = VERSION;
    if (args.size() > 2)
      return false;
    if (args.size() == 2 && !parseNumber(args[1], 255, version))
      return false;
    return out.putU8(static_cast<uint8_t>(version));
  }
  case AUTH:
    return args.size() == 1 && out.putShort(token);
  case CREATE:
    return putCreate(args, out);
  case GET:
  case COMPLETE:
  case CANCEL:
    return args.size() == 2 && !args[1].empty() && out.putShort(args[1]);
  case FAIL:
    return args.size() == 4 && args[2] == "--error" && !args[1].empty() &&
           !args[3].empty() && out.putShort(args[1]) && out.putShort(args[3]);
  case LIST: {
    if (args.size() == 1)
      return out.putBool(false);
    if (args.size() != 3 || args[1] != "--status")
      return false;
    uint8_t status = statusCode(args[2]);
    return status != 0 && out.putBool(true) && out.putU8(status);
  }
  case PING:
  case QUIT:
  case START_NEXT:
  case STATS:
    return args.size() == 1;
  default:
    return false;
  }
}

void printTask(const TaskRecord &task) {
  cout << "ID: " << task.id << "\nТип: " << task.type
       << "\nДанные: " << task.payload
       << "\nПриоритет: " << static_cast<unsigned>(task.priority)
       << "\nСтатус: " << statuses[task.status]
       << "\nСоздано: " << task.createdAt
       << "\nОбновлено: " << task.updatedAt
       << "\nОшибка: " << task.error << '\n';
}

bool printList(Reader &in) {
  uint32_t count;
  vector<TaskRecord> tasks;
  if (!in.getU32(count) || count > in.remaining() / MIN_TASK_SIZE ||
      count > tasks.max_size())
    return false;
  tasks.resize(count);
  for (TaskRecord &task : tasks) {
    if (!readTask(in, task))
      return false;
  }
  if (in.finish() != OK)
    return false;
  if (tasks.empty())
    cout << "Заданий нет.\n";
  for (const TaskRecord &task : tasks) {
    cout << "---\n";
    printTask(task);
  }
  return true;
}

bool printStats(Reader &in) {
  StatsRecord stats;
  if (!readStats(in, stats) || in.finish() != OK)
    return false;
  cout << "Всего: " << stats.total << "\nОжидают: " << stats.queued
       << "\nВыполняются: " << stats.running
       << "\nЗавершены: " << stats.completed
       << "\nС ошибкой: " << stats.failed
       << "\nОтменены: " << stats.cancelled
       << "\nНаибольший приоритет: ";
  if (stats.hasMaxPriority)
    cout << static_cast<unsigned>(stats.maxPriority);
  else
    cout << "нет";
  cout << '\n';
  return true;
}
}

void help() {
  cout << "Использование: taskctl [--server АДРЕС:ПОРТ] "
          "[--timeout-ms МС] [--debug]\n"
          "                [--token-file ФАЙЛ] [--max-payload БАЙТ] КОМАНДА\n"
          "Адрес и токен можно задать через TASKCTL_SERVER и TASKCTL_TOKEN.\n"
          "Команды:\n"
          "  hello [версия], auth, ping, quit, shell, stats\n"
          "  create --type ТИП --priority 0..100 --payload ТЕКСТ\n"
          "  get ID, list [--status СТАТУС], start-next\n"
          "  complete ID, fail ID --error ТЕКСТ, cancel ID\n"
          "При запуске shell клиент сам отправит hello и, если есть токен, auth.\n"
          "Статусы: queued, running, completed, failed, cancelled.\n";
}

bool splitLine(const string &line, Args &args) {
  string word;
  char quote = 0;
  // Пустые кавычки тоже задают аргумент, например --payload "".
  bool escaped = false, started = false;
  for (char c : line) {
    if (escaped) {
      word += c;
      escaped = false;
    } else if (c == '\\' && quote != '\'') {
      escaped = started = true;
    } else if (quote) {
      if (c == quote)
        quote = 0;
      else
        word += c;
    } else if (c == '\'' || c == '"') {
      quote = c;
      started = true;
    } else if (isspace(static_cast<unsigned char>(c))) {
      if (started) {
        args.push_back(word);
        word.clear();
        started = false;
      }
    } else {
      started = true;
      word += c;
    }
  }
  if (quote || escaped)
    return false;
  if (started)
    args.push_back(word);
  return true;
}

bool report(Error code) {
  cerr << "Ошибка " << static_cast<unsigned>(code) << ": "
       << errorText(code) << '\n';
  return false;
}

bool makeRequest(const Args &args, const string &token, uint32_t limit, Frame &request) {
  request.command = commandCode(args.front());
  if (!request.command)
    return report(UNKNOWN_COMMAND);
  if (request.command == AUTH && token.empty()) {
    cerr << "Ошибка: укажите токен через --token-file или TASKCTL_TOKEN.\n";
    return false;
  }

  Writer out(limit);
  if (!encodeArgs(request.command, args, token, out))
    return report(out.error() == OK ? INVALID_ARGUMENTS : out.error());
  request.payload = out.take();
  return true;
}

bool printResponse(const Frame &frame, bool silent) {
  Reader in(frame.payload);
  switch (frame.command) {
  case HELLO: {
    uint8_t version;
    if (!in.getU8(version) || version != VERSION || in.finish() != OK)
      return false;
    if (!silent)
      cout << "Версия протокола: " << static_cast<unsigned>(version) << '\n';
    return true;
  }
  case AUTH:
  case PING:
  case QUIT:
    if (in.finish() != OK)
      return false;
    if (silent)
      return true;
    if (frame.command == AUTH)
      cout << "Авторизация успешна.\n";
    else if (frame.command == PING)
      cout << "Сервер доступен.\n";
    else
      cout << "Соединение закрыто.\n";
    return true;
  case CREATE: {
    string id;
    if (!in.getShort(id) || id.empty() || in.finish() != OK)
      return false;
    cout << "Создано задание " << id << '\n';
    return true;
  }
  case GET:
  case START_NEXT:
  case COMPLETE:
  case FAIL:
  case CANCEL: {
    TaskRecord task;
    if (!readTask(in, task) || in.finish() != OK)
      return false;
    printTask(task);
    return true;
  }
  case LIST:
    return printList(in);
  case STATS:
    return printStats(in);
  default:
    return false;
  }
}
}
