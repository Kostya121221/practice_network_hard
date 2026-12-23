#include "commands.h"
#include "options.h"
#include "transport.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <unistd.h>

namespace {
using namespace std;
using namespace cli;
using namespace tsk;

struct Options {
  string address = "127.0.0.1:9000";
  string token;
  uint32_t maxPayload = DEFAULT_MAX_PAYLOAD;
  int timeout = 5000;
  bool debug = false;
};

bool wantsHelp(const Args &args) {
  return args.empty() || args.front() == "--help" || args.front() == "help";
}

bool readToken(const string &path, string &token, string &error) {
  if (!path.empty()) {
    ifstream file(path);
    if (!nextToken(file, token)) {
      error = "Не удалось прочитать токен из файла.";
      return false;
    }
  } else if (const char *value = getenv("TASKCTL_TOKEN")) {
    token = value;
  }
  if (token.size() > UINT16_MAX || !validUtf8(token)) {
    error = "Недопустимый формат токена.";
    return false;
  }
  return true;
}

bool parseOptions(int argc, char **argv, Options &opts, Args &args,
                  string &error) {
  if (const char *address = getenv("TASKCTL_SERVER"))
    opts.address = address;
  string tokenFile;
  int i = 1;
  while (i < argc) {
    const string option = argv[i];
    if (option == "--help" || option.compare(0, 2, "--") != 0)
      break;
    ++i;
    if (option == "--debug") {
      opts.debug = true;
      continue;
    }
    if (option != "--server" && option != "--token-file" &&
        option != "--timeout-ms" && option != "--max-payload") {
      error = "Неизвестный параметр клиента.";
      return false;
    }
    if (i == argc) {
      error = "Не указано значение параметра клиента.";
      return false;
    }
    const string arg = argv[i++];
    if (option == "--server") {
      opts.address = arg;
    } else if (option == "--token-file") {
      if (arg.empty()) {
        error = "Укажите имя файла токена.";
        return false;
      }
      tokenFile = arg;
    } else if (option == "--timeout-ms") {
      if (!parseTimeout(arg, opts.timeout)) {
        error = "Тайм-аут должен быть положительным числом миллисекунд.";
        return false;
      }
    } else if (!parseNumber(arg, UINT32_MAX, opts.maxPayload) || opts.maxPayload == 0) {
      error = "Размер нагрузки должен быть положительным числом байтов.";
      return false;
    }
  }
  args.assign(argv + i, argv + argc);
  if (wantsHelp(args))
    return true;
  if (!validAddress(opts.address)) {
    error = "Укажите адрес сервера и порт в формате АДРЕС:ПОРТ.";
    return false;
  }
  return readToken(tokenFile, opts.token, error);
}

const char *ioText(Io result) {
  switch (result) {
  case Io::eof: return "Сервер закрыл соединение.";
  case Io::timeout: return "Истекло время ожидания.";
  case Io::invalid: return "Сервер прислал повреждённый кадр.";
  case Io::too_large: return "Размер ответа превышает лимит клиента.";
  case Io::unsupported: return "Версия протокола не поддерживается.";
  default: return "Ошибка сетевого соединения.";
  }
}

void printHeader(const char *direction, const Frame &frame) {
  cerr << direction << " type=" << static_cast<unsigned>(frame.type)
       << " command=" << frame.command << " request_id=" << frame.id;
  if (frame.command != AUTH)
    cerr << " payload_length=" << frame.payload.size();
  cerr << '\n';
}

enum CommandResult { Success = 0, Rejected = 1, ConnectionError = 2 };

CommandResult showReply(const Frame &reply, bool silent) {
  if (reply.type == ERROR) {
    Reader in(reply.payload);
    Error code;
    string message;
    if (readError(in, code, message) && in.finish() == OK) {
      report(code);
      return Rejected;
    }
  } else if (printResponse(reply, silent)) {
    return Success;
  }
  cerr << "Ошибка: повреждённый ответ сервера.\n";
  return ConnectionError;
}

class Session {
public:
  Session(int fd, const Options &opts) : fd_(fd), opts_(opts) {}
  ~Session() { close(fd_); }
  Session(const Session &) = delete;
  Session &operator=(const Session &) = delete;

  CommandResult sendCommand(Frame &request, bool silent = false) {
    request.id = nextId_++;
    if (opts_.debug)
      printHeader("Запрос", request);
    Frame reply;
    Io io = writeFrame(fd_, request, opts_.timeout);
    if (io == Io::ok)
      io = readFrame(fd_, reply, opts_.maxPayload, opts_.timeout);
    if (io != Io::ok) {
      cerr << "Ошибка: " << ioText(io) << '\n';
      return ConnectionError;
    }
    if (reply.id != request.id || reply.command != request.command ||
        (reply.type != RESPONSE && reply.type != ERROR)) {
      cerr << "Ошибка: ответ не соответствует запросу.\n";
      return ConnectionError;
    }
    if (opts_.debug)
      printHeader("Ответ", reply);
    return showReply(reply, silent);
  }

  bool start(uint16_t command) {
    if (command == HELLO)
      return true;
    Frame hello;
    hello.command = HELLO;
    hello.payload = {VERSION};
    if (sendCommand(hello, true) != Success)
      return false;

    if (opts_.token.empty() || command == AUTH || command == PING || command == QUIT)
      return true;
    Frame auth;
    return makeRequest({"auth"}, opts_.token, opts_.maxPayload, auth) &&
           sendCommand(auth, true) == Success;
  }

private:
  int fd_;
  const Options &opts_;
  uint64_t nextId_ = 1;
};

int shell(Session &session, const Options &opts) {
  const bool prompt = isatty(STDIN_FILENO);
  string line;
  while (true) {
    if (prompt)
      cout << "taskctl> " << flush;
    if (!getline(cin, line))
      break;
    Args args;
    if (!splitLine(line, args)) {
      cerr << "Ошибка: незакрытая кавычка или обратная косая черта.\n";
      continue;
    }
    if (args.empty())
      continue;
    if (wantsHelp(args)) {
      help();
      continue;
    }
    Frame request;
    if (!makeRequest(args, opts.token, opts.maxPayload, request))
      continue;
    const auto status = session.sendCommand(request);
    if (status == ConnectionError || (request.command == QUIT && status == Success))
      return status;
  }
  Frame quit;
  quit.command = QUIT;
  return session.sendCommand(quit, true);
}

int run(int argc, char **argv) {
  Options opts;
  Args args;
  string error;
  if (!parseOptions(argc, argv, opts, args, error)) {
    cerr << "Ошибка: " << error << '\n';
    return 2;
  }
  if (wantsHelp(args)) {
    help();
    return args.empty() ? 2 : 0;
  }
  const bool interactive = args.front() == "shell";
  Frame request;
  if (interactive && args.size() != 1) {
    report(INVALID_ARGUMENTS);
    return 2;
  }
  if (!interactive && !makeRequest(args, opts.token, opts.maxPayload, request))
    return 2;
  const int fd = connectTcp(opts.address, opts.timeout);
  if (fd < 0) {
    cerr << "Ошибка: не удалось подключиться к серверу.\n";
    return 1;
  }
  Session session(fd, opts);
  if (!session.start(request.command))
    return 1;
  if (interactive)
    return shell(session, opts);
  return session.sendCommand(request);
}
}

int main(int argc, char **argv) {
  try {
    return run(argc, argv);
  } catch (...) {
    std::cerr << "Ошибка: не удалось выполнить команду.\n";
    return 1;
  }
}
