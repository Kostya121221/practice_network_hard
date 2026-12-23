#include "task_system.h"

#include <algorithm>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace practice {
namespace {
bool checkPath(const std::string &path, bool &exists) {
  struct stat info;
  if (::stat(path.c_str(), &info) == 0) {
    exists = true;
    return true;
  }
  if (errno == ENOENT) {
    exists = false;
    return true;
  }
  return false;
}

bool getFileSize(const std::string &path, std::uintmax_t &size) {
  struct stat info;
  if (::stat(path.c_str(), &info) != 0 || info.st_size < 0) {
    return false;
  }
  size = static_cast<std::uintmax_t>(info.st_size);
  return true;
}

constexpr std::uintmax_t checksumFooterSize = 18;

bool calcChecksum(const std::string &path, std::uintmax_t bytesToRead,
                  std::uint32_t &checksum, std::string &error) {
  if (bytesToRead >
      static_cast<std::uintmax_t>(std::numeric_limits<std::streamoff>::max())) {
    error = "Файл данных слишком велик для проверки.";
    return false;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = "Не удалось открыть файл данных для проверки.";
    return false;
  }

  char buffer[65536]{};
  std::uint32_t crc = 0xffffffffU;
  std::uintmax_t remaining = bytesToRead;
  while (remaining > 0) {
    // За один раз читаем не больше одного буфера.
    const auto chunk = static_cast<std::streamsize>(
        std::min<std::uintmax_t>(remaining, sizeof(buffer)));
    in.read(buffer, chunk);
    if (in.gcount() != chunk) {
      error = "Файл данных оборвался во время проверки.";
      return false;
    }
    for (std::streamsize i = 0; i < chunk; ++i) {
      crc ^= static_cast<unsigned char>(buffer[i]);
      for (int bit = 0; bit < 8; ++bit)
        crc = (crc & 1U) ? (crc >> 1U) ^ 0xedb88320U : crc >> 1U;
    }
    remaining -= static_cast<std::uintmax_t>(chunk);
  }
  checksum = crc ^ 0xffffffffU;
  return true;
}

bool readChecksum(const std::string &path, std::uintmax_t bodySize,
                  std::uint32_t &checksum, std::string &error) {
  if (bodySize >
      static_cast<std::uintmax_t>(std::numeric_limits<std::streamoff>::max())) {
    error = "Файл данных слишком велик для проверки.";
    return false;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = "Не удалось открыть файл данных для проверки.";
    return false;
  }
  in.seekg(static_cast<std::streamoff>(bodySize));
  std::string footer;
  if (!in || !std::getline(in, footer) || footer.size() != 17 ||
      footer.compare(0, 9, "CHECKSUM ") != 0) {
    error = "В файле отсутствует или повреждена контрольная сумма.";
    return false;
  }
  if (footer.find_first_not_of("0123456789abcdefABCDEF", 9) != std::string::npos) {
    error = "Контрольная сумма записана неверно.";
    return false;
  }
  checksum = static_cast<std::uint32_t>(std::strtoul(footer.c_str() + 9, nullptr, 16));
  return true;
}

void writeField(std::FILE *out, const std::string &value) {
  std::fprintf(out, "%zu\n", value.size());
  std::fwrite(value.data(), 1, value.size(), out);
  std::fputc('\n', out);
}

bool parseUnsigned(const std::string &text, std::uint64_t &number) {
  if (text.empty())
    return false;
  number = 0;
  for (char c : text) {
    if (c < '0' || c > '9')
      return false;
    const unsigned digit = c - '0';
    if (number > (UINT64_MAX - digit) / 10)
      return false;
    number = number * 10 + digit;
  }
  return true;
}

bool readField(std::istream &in, std::string &value, std::uintmax_t bodySize) {
  std::string line;
  std::uint64_t length;
  if (!std::getline(in, line) || !parseUnsigned(line, length) || length > maxFieldBytes)
    return false;
  const std::streamoff pos = in.tellg();
  if (pos < 0 || static_cast<std::uintmax_t>(pos) >= bodySize ||
      length >= bodySize - static_cast<std::uintmax_t>(pos))
    return false;
  value.resize(static_cast<std::size_t>(length));
  if (length && !in.read(&value[0], static_cast<std::streamsize>(length)))
    return false;
  return in.get() == '\n';
}

bool parseTime(const std::string &text, std::int64_t &number) {
  std::uint64_t value;
  if (!parseUnsigned(text, value) || value > INT64_MAX)
    return false;
  number = static_cast<std::int64_t>(value);
  return true;
}

bool parsePriority(const std::string &text, int &priority) {
  std::uint64_t value;
  if (!parseUnsigned(text, value) || value > 100) {
    return false;
  }
  priority = static_cast<int>(value);
  return true;
}

bool parseCount(const std::string &text, std::size_t &count) {
  std::uint64_t value = 0;
  if (!parseUnsigned(text, value) || value > 100000000 ||
      value > std::numeric_limits<std::size_t>::max()) {
    return false;
  }
  count = static_cast<std::size_t>(value);
  return true;
}

bool readTask(std::istream &in, std::uintmax_t bodySize, Task &task) {
  if (!readField(in, task.id, bodySize) || task.id.empty() ||
      !readField(in, task.type, bodySize) || task.type.empty() ||
      !readField(in, task.payload, bodySize))
    return false;

  std::string line;
  if (!std::getline(in, line) || !parsePriority(line, task.priority))
    return false;
  if (!std::getline(in, line) || !parseStatus(line, task.status))
    return false;
  if (!std::getline(in, line) || !parseTime(line, task.createdAt))
    return false;
  if (!std::getline(in, line) || !parseTime(line, task.updatedAt))
    return false;
  if (!std::getline(in, line) || !parseUnsigned(line, task.sequence))
    return false;
  if (!readField(in, task.error, bodySize))
    return false;
  return task.status == Status::failed ? !task.error.empty() : task.error.empty();
}
}

bool TaskSystem::save(const std::string &path, std::string &error) const {
  if (path.empty()) {
    error = "Укажите путь к файлу данных.";
    return false;
  }
  std::string temporary = path + tempSuffix;
  const int fd = ::mkstemp(&temporary[0]);
  if (fd < 0) {
    error = "Не удалось создать временный файл данных.";
    return false;
  }
  std::FILE *out = ::fdopen(fd, "wb");
  if (!out) {
    ::close(fd);
    ::unlink(temporary.c_str());
    error = "Не удалось открыть временный файл данных.";
    return false;
  }

  std::fprintf(out, "TASKCTL 2\n%" PRIu64 "\n%" PRIu64 "\n%zu\n",
               nextId_, nextSequence_, tasks_.size());
  for (std::size_t i = 0; i < tasks_.size(); ++i) {
    const Task &t = tasks_[i];
    writeField(out, t.id);
    writeField(out, t.type);
    writeField(out, t.payload);
    std::fprintf(out, "%d\n%s\n%" PRId64 "\n%" PRId64 "\n%" PRIu64 "\n",
                 t.priority, statusName(t.status), t.createdAt, t.updatedAt, t.sequence);
    writeField(out, t.error);
  }

  std::uintmax_t bodySize;
  std::uint32_t checksum = 0;
  bool ok = !std::ferror(out) && std::fflush(out) == 0 &&
            getFileSize(temporary, bodySize) && calcChecksum(temporary, bodySize, checksum, error);
  if (ok) {
    ok = std::fprintf(out, "CHECKSUM %08" PRIx32 "\n", checksum) == 18 &&
         std::fflush(out) == 0 && ::fsync(fd) == 0;
  }
  if (std::fclose(out) != 0)
    ok = false;
  if (!ok || std::rename(temporary.c_str(), path.c_str()) != 0) {
    ::unlink(temporary.c_str());
    error = "Не удалось сохранить файл состояния.";
    return false;
  }
  error.clear();
  return true;
}

bool TaskSystem::load(const std::string &path, std::string &error) {
  bool exists = false;
  if (!checkPath(path, exists)) {
    error = "Не удалось проверить путь к файлу данных.";
    return false;
  }
  if (!exists) {
    *this = TaskSystem{};
    error.clear();
    return true;
  }
  std::uintmax_t fileSize = 0;
  if (!getFileSize(path, fileSize)) {
    error = "Не удалось определить размер файла данных.";
    return false;
  }
  if (fileSize < checksumFooterSize) {
    error = "Файл данных слишком мал или повреждён.";
    return false;
  }
  const std::uintmax_t bodySize = fileSize - checksumFooterSize;
  std::uint32_t expectedChecksum = 0, actualChecksum = 0;
  if (!readChecksum(path, bodySize, expectedChecksum, error) ||
      !calcChecksum(path, bodySize, actualChecksum, error))
    return false;
  if (expectedChecksum != actualChecksum) {
    error = "Контрольная сумма не совпала: файл повреждён.";
    return false;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = "Не удалось открыть файл данных: " + path;
    return false;
  }
  std::string line;
  if (!std::getline(in, line) || line != "TASKCTL 2") {
    error = "Версия файла не поддерживается или его заголовок повреждён.";
    return false;
  }
  // Заменяем текущее состояние только после проверки всего файла.
  TaskSystem loaded;
  std::uint64_t nextId = 0, nextSequence = 0;
  std::size_t count = 0;
  if (!std::getline(in, line) || !parseUnsigned(line, nextId)) {
    error = "В файле повреждён следующий номер задания.";
    return false;
  }
  if (!std::getline(in, line) || !parseUnsigned(line, nextSequence)) {
    error = "В файле повреждён номер порядка создания.";
    return false;
  }
  if (!std::getline(in, line) || !parseCount(line, count)) {
    error = "В файле повреждено число заданий.";
    return false;
  }
  loaded.nextId_ = nextId;
  loaded.nextSequence_ = nextSequence;
  std::uint64_t previousSequence = 0;
  for (std::size_t i = 0; i < count; ++i) {
    Task task;
    if (!readTask(in, bodySize, task) || task.sequence <= previousSequence) {
      error = "Повреждена запись задания №" + std::to_string(i) + ".";
      return false;
    }
    previousSequence = task.sequence;
    const std::size_t index = loaded.tasks_.size();
    if (loaded.byId_.find(task.id)) {
      error = "В файле повторяется ID задания: " + task.id;
      return false;
    }
    if (!loaded.byId_.insert(task.id, index)) {
      error = "Не удалось восстановить индекс заданий.";
      return false;
    }
    if (task.status == Status::queued)
      loaded.queue_.push({task.id, task.priority, task.sequence});
    loaded.tasks_.pushBack(std::move(task));
  }
  const std::streamoff parsedBytes = in.tellg();
  if (parsedBytes < 0 || static_cast<std::uintmax_t>(parsedBytes) != bodySize) {
    error = "В файле есть лишние данные.";
    return false;
  }
  if (nextId == 0 || nextSequence == 0) {
    error = "Состояние в файле данных неверно.";
    return false;
  }
  if (previousSequence >= nextSequence) {
    error = "Следующий номер порядка создания неверен.";
    return false;
  }
  *this = std::move(loaded);
  error.clear();
  return true;
}
}
