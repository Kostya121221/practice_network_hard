#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tsk {
constexpr std::uint8_t VERSION = 1;
constexpr std::size_t HEADER_SIZE = 20;
constexpr std::uint32_t DEFAULT_MAX_PAYLOAD = 1024 * 1024;
constexpr std::size_t MIN_TASK_SIZE = 28;

enum MessageType : std::uint8_t { REQUEST = 1, RESPONSE = 2, ERROR = 3 };
enum TaskStatus : std::uint8_t { QUEUED = 1, RUNNING, COMPLETED, FAILED, CANCELLED };
enum Command : std::uint16_t {
  HELLO = 0x0001, AUTH, PING, QUIT,
  CREATE = 0x0101, GET, LIST, START_NEXT, COMPLETE, FAIL, CANCEL, STATS
};
enum Error : std::uint16_t {
  OK = 0, INVALID_FRAME, UNSUPPORTED_VERSION, UNKNOWN_COMMAND, UNAUTHORIZED,
  INVALID_TOKEN, NOT_FOUND, INVALID_TRANSITION, QUEUE_EMPTY, MESSAGE_TOO_LARGE,
  INVALID_UTF8, INVALID_ARGUMENTS, INTERNAL_ERROR
};

struct Header {
  std::uint8_t version = VERSION;
  std::uint8_t type = REQUEST;
  std::uint16_t command = 0;
  std::uint64_t id = 0;
  std::uint32_t length = 0;
};

struct Frame {
  std::uint8_t version = VERSION;
  std::uint8_t type = REQUEST;
  std::uint16_t command = 0;
  std::uint64_t id = 0;
  std::vector<std::uint8_t> payload;
};

Error decodeHeader(const std::uint8_t *bytes, std::size_t size, Header &header,
                   std::uint32_t limit = DEFAULT_MAX_PAYLOAD);
Error encodeFrame(const Frame &frame, std::vector<std::uint8_t> &bytes,
                  std::uint32_t limit = DEFAULT_MAX_PAYLOAD);
Error decodeFrame(const std::vector<std::uint8_t> &bytes, Frame &frame,
                  std::uint32_t limit = DEFAULT_MAX_PAYLOAD);

bool validUtf8(const std::string &text);

class Writer {
public:
  explicit Writer(std::uint32_t limit = DEFAULT_MAX_PAYLOAD);
  bool putU8(std::uint8_t value);
  bool putU16(std::uint16_t value);
  bool putU32(std::uint32_t value);
  bool putU64(std::uint64_t value);
  bool putBool(bool value);
  bool putShort(const std::string &text);
  bool putLong(const std::string &text);
  Error error() const;
  const std::vector<std::uint8_t> &data() const;
  std::vector<std::uint8_t> take();
  bool reject(Error error);

private:
  bool putNumber(std::uint64_t value, std::size_t width);
  bool putText(const std::string &text, std::size_t width);
  std::uint32_t limit_;
  Error error_ = OK;
  std::vector<std::uint8_t> data_;
};

class Reader {
public:
  explicit Reader(const std::vector<std::uint8_t> &data);
  Reader(std::vector<std::uint8_t> &&) = delete;
  bool getU8(std::uint8_t &value);
  bool getU16(std::uint16_t &value);
  bool getU32(std::uint32_t &value);
  bool getU64(std::uint64_t &value);
  bool getBool(bool &value);
  bool getShort(std::string &text);
  bool getLong(std::string &text);
  Error error() const;
  Error finish() const;
  std::size_t remaining() const;
  bool reject(Error error);

private:
  bool getNumber(std::uint64_t &value, std::size_t width);
  bool getText(std::string &text, std::size_t width);
  const std::vector<std::uint8_t> &data_;
  std::size_t pos_ = 0;
  Error error_ = OK;
};

struct TaskRecord {
  std::string id, type, payload, error;
  std::uint8_t priority = 0;
  std::uint8_t status = QUEUED;
  std::uint64_t createdAt = 0;
  std::uint64_t updatedAt = 0;
};

struct StatsRecord {
  std::uint64_t total = 0, queued = 0, running = 0, completed = 0, failed = 0,
                cancelled = 0;
  bool hasMaxPriority = false;
  std::uint8_t maxPriority = 0;
};

bool writeTask(Writer &writer, const TaskRecord &task);
bool readTask(Reader &reader, TaskRecord &task);
bool writeStats(Writer &writer, const StatsRecord &stats);
bool readStats(Reader &reader, StatsRecord &stats);
bool writeError(Writer &writer, Error error, const std::string &message);
bool readError(Reader &reader, Error &error, std::string &message);
}
