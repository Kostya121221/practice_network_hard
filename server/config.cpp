#include "config.h"
#include "options.h"
#include "task_system.h"
#include "transport.h"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

using namespace std;

void usage(ostream &out) {
  out << "Использование: taskserver [--listen адрес:порт] [--data файл]\n"
      << "  [--mode open|protected] [--token-file файл]\n"
      << "  [--max-payload байты] [--client-timeout мс] [--shutdown-timeout мс]\n"
      << "  [--log-level error|info|debug]\n";
}

namespace {
bool readTokens(const string &path, uint32_t limit,
                vector<string> &tokens) {
  ifstream in(path);
  if (!in)
    return false;
  string line;
  while (tsk::nextToken(in, line)) {
    if (line.size() > UINT16_MAX || line.size() > limit - 2 || !tsk::validUtf8(line))
      return false;
    tokens.push_back(line);
  }
  return in.eof() && !in.bad() && !tokens.empty();
}

bool checkFiles(const Config &cfg, string &error) {
  struct stat state, tokens;
  const bool exists = ::lstat(cfg.path.c_str(), &state) == 0;
  if (cfg.path.empty() || cfg.path.back() == '/' || (!exists && errno != ENOENT) ||
      (exists && (!S_ISREG(state.st_mode) || ::access(cfg.path.c_str(), R_OK | W_OK) != 0))) {
    error = "Укажите в --data доступный для чтения и записи файл состояния.";
    return false;
  }
  if (cfg.protectedMode) {
    if (::stat(cfg.tokenFile.c_str(), &tokens) != 0 || !S_ISREG(tokens.st_mode)) {
      error = "В защищённом режиме нужен файл токенов --token-file.";
      return false;
    }
    if (exists && state.st_dev == tokens.st_dev && state.st_ino == tokens.st_ino) {
      error = "Укажите разные файлы для --data и --token-file.";
      return false;
    }
  }

  // При сохранении рядом с базой создаётся временный файл.
  string temp = cfg.path + practice::tempSuffix;
  const int fd = ::mkstemp(&temp[0]);
  if (fd < 0) {
    error = "Не удалось создать временный файл рядом с --data. Проверьте путь и права.";
    return false;
  }
  const bool removed = ::unlink(temp.c_str()) == 0;
  if (::close(fd) != 0 || !removed) {
    error = "Не удалось закрыть или удалить временный файл рядом с --data.";
    return false;
  }
  return true;
}
}

bool parseConfig(int argc, char **argv, Config &cfg, string &error) {
  for (int i = 1; i < argc; ++i) {
    const string flag = argv[i];
    if (i + 1 == argc || string(argv[i + 1]).compare(0, 2, "--") == 0) {
      error = "Не указано значение параметра сервера.";
      return false;
    }
    const string value = argv[++i];
    if (flag == "--listen") {
      cfg.listen = value;
    } else if (flag == "--data") {
      cfg.path = value;
    } else if (flag == "--mode" && (value == "open" || value == "protected")) {
      cfg.protectedMode = value == "protected";
    } else if (flag == "--token-file") {
      cfg.tokenFile = value;
    } else if (flag == "--log-level" &&
               (value == "error" || value == "info" || value == "debug")) {
      cfg.logLevel = value;
    } else if (flag == "--max-payload") {
      if (!tsk::parseNumber(value, UINT32_MAX, cfg.maxPayload) || cfg.maxPayload < 4) {
        error = "Лимит нагрузки должен вмещать минимум 4 байта.";
        return false;
      }
    } else if (flag == "--client-timeout" || flag == "--shutdown-timeout") {
      int &timeout = flag == "--client-timeout" ? cfg.clientTimeout : cfg.shutdownTimeout;
      if (!tsk::parseTimeout(value, timeout)) {
        error = "Тайм-аут должен быть положительным числом миллисекунд.";
        return false;
      }
    } else {
      error = "Неизвестный параметр сервера или недопустимое значение.";
      return false;
    }
  }
  if (!tsk::validAddress(cfg.listen)) {
    error = "Некорректный адрес сервера.";
    return false;
  }
  if (!checkFiles(cfg, error))
    return false;
  if (cfg.protectedMode && !readTokens(cfg.tokenFile, cfg.maxPayload, cfg.tokens)) {
    error = "Не удалось загрузить непустой список токенов.";
    return false;
  }
  return true;
}
