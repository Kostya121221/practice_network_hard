#include "protocol.h"

#include <algorithm>
#include <utility>

namespace tsk {
namespace {
const std::uint8_t magic[] = {'T', 'S', 'K', '1'};

std::uint64_t readBigEndian(const std::uint8_t *bytes, std::size_t width) {
  std::uint64_t result = 0;
  for (std::size_t i = 0; i < width; ++i)
    result = (result << 8) | bytes[i];
  return result;
}

void appendBigEndian(std::vector<std::uint8_t> &bytes, std::uint64_t value,
                     std::size_t width) {
  for (std::size_t i = width; i > 0; --i) {
    const auto shift = (i - 1) * 8;
    bytes.push_back(static_cast<std::uint8_t>(value >> shift));
  }
}

bool validUtf8Bytes(const std::uint8_t *p, std::size_t size) {
  for (std::size_t i = 0; i < size;) {
    const unsigned lead = p[i++];
    if (lead <= 0x7f)
      continue;

    std::size_t count = 0;
    unsigned firstMin = 0x80, firstMax = 0xbf;
    if (lead >= 0xc2 && lead <= 0xdf) {
      count = 1;
    } else if (lead >= 0xe0 && lead <= 0xef) {
      count = 2;
      if (lead == 0xe0)
        firstMin = 0xa0;
      if (lead == 0xed)
        firstMax = 0x9f;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
      count = 3;
      if (lead == 0xf0)
        firstMin = 0x90;
      if (lead == 0xf4)
        firstMax = 0x8f;
    } else {
      return false;
    }

    // У второго байта UTF-8 границы зависят от первого.
    if (count > size - i || p[i] < firstMin || p[i] > firstMax)
      return false;
    ++i;
    for (std::size_t n = 1; n < count; ++n, ++i) {
      if (p[i] < 0x80 || p[i] > 0xbf)
        return false;
    }
  }
  return true;
}

bool validType(std::uint8_t type) {
  return type >= REQUEST && type <= ERROR;
}

bool validTask(const TaskRecord &task) {
  if (task.id.empty() || task.type.empty() || task.priority > 100 ||
      task.status < QUEUED || task.status > CANCELLED)
    return false;
  return task.status == FAILED ? !task.error.empty() : task.error.empty();
}
}

Error decodeHeader(const std::uint8_t *bytes, std::size_t size, Header &header,
                   std::uint32_t limit) {
  // equal сравнивает первые четыре байта с TSK1.
  if (!bytes || size != HEADER_SIZE || !std::equal(magic, magic + 4, bytes))
    return INVALID_FRAME;
  header.version = bytes[4];
  header.type = bytes[5];
  header.command = static_cast<std::uint16_t>(readBigEndian(bytes + 6, 2));
  header.id = readBigEndian(bytes + 8, 8);
  header.length = static_cast<std::uint32_t>(readBigEndian(bytes + 16, 4));
  if (header.length > limit)
    return MESSAGE_TOO_LARGE;
  if (header.version != VERSION)
    return UNSUPPORTED_VERSION;
  return validType(header.type) ? OK : INVALID_FRAME;
}

Error encodeFrame(const Frame &frame, std::vector<std::uint8_t> &bytes,
                  std::uint32_t limit) {
  if (frame.version != VERSION)
    return UNSUPPORTED_VERSION;
  if (!validType(frame.type))
    return INVALID_FRAME;
  if (frame.payload.size() > limit || HEADER_SIZE > bytes.max_size() ||
      frame.payload.size() > bytes.max_size() - HEADER_SIZE)
    return MESSAGE_TOO_LARGE;

  std::vector<std::uint8_t> result;
  result.reserve(HEADER_SIZE + frame.payload.size());
  result.insert(result.end(), magic, magic + 4);
  result.push_back(frame.version);
  result.push_back(frame.type);
  appendBigEndian(result, frame.command, 2);
  appendBigEndian(result, frame.id, 8);
  appendBigEndian(result, frame.payload.size(), 4);
  result.insert(result.end(), frame.payload.begin(), frame.payload.end());
  bytes = std::move(result);
  return OK;
}

Error decodeFrame(const std::vector<std::uint8_t> &bytes, Frame &frame,
                  std::uint32_t limit) {
  if (bytes.size() < HEADER_SIZE)
    return INVALID_FRAME;
  Header header;
  Error error = decodeHeader(bytes.data(), HEADER_SIZE, header, limit);
  if (error != OK)
    return error;
  if (header.length != bytes.size() - HEADER_SIZE)
    return INVALID_FRAME;
  Frame result;
  result.version = header.version;
  result.type = header.type;
  result.command = header.command;
  result.id = header.id;
  result.payload.assign(bytes.begin() + HEADER_SIZE, bytes.end());
  frame = std::move(result);
  return OK;
}

bool validUtf8(const std::string &text) {
  return validUtf8Bytes(reinterpret_cast<const std::uint8_t *>(text.data()),
                        text.size());
}

Writer::Writer(std::uint32_t limit) : limit_(limit) {}

bool Writer::putNumber(std::uint64_t value, std::size_t width) {
  if (error_ != OK)
    return false;
  if (width > limit_ - data_.size() || width > data_.max_size() - data_.size())
    return reject(MESSAGE_TOO_LARGE);
  appendBigEndian(data_, value, width);
  return true;
}

bool Writer::putText(const std::string &text, std::size_t width) {
  if (error_ != OK)
    return false;
  const std::uint64_t maxLength = width == 2 ? UINT16_MAX : UINT32_MAX;
  // Берём меньший из лимитов кадра и вектора.
  const std::size_t space = std::min<std::size_t>(limit_, data_.max_size()) - data_.size();
  if (text.size() > maxLength || width > space || text.size() > space - width)
    return reject(MESSAGE_TOO_LARGE);
  if (!validUtf8(text))
    return reject(INVALID_UTF8);
  appendBigEndian(data_, text.size(), width);
  data_.insert(data_.end(), text.begin(), text.end());
  return true;
}

bool Writer::putU8(std::uint8_t value) { return putNumber(value, 1); }
bool Writer::putU16(std::uint16_t value) { return putNumber(value, 2); }
bool Writer::putU32(std::uint32_t value) { return putNumber(value, 4); }
bool Writer::putU64(std::uint64_t value) { return putNumber(value, 8); }
bool Writer::putBool(bool value) { return putU8(value ? 1 : 0); }
bool Writer::putShort(const std::string &text) { return putText(text, 2); }
bool Writer::putLong(const std::string &text) { return putText(text, 4); }
Error Writer::error() const { return error_; }
const std::vector<std::uint8_t> &Writer::data() const { return data_; }
std::vector<std::uint8_t> Writer::take() { return std::move(data_); }

bool Writer::reject(Error error) {
  if (error_ == OK)
    error_ = error;
  return false;
}

Reader::Reader(const std::vector<std::uint8_t> &data) : data_(data) {}

bool Reader::getNumber(std::uint64_t &value, std::size_t width) {
  if (error_ != OK)
    return false;
  if (width > remaining())
    return reject(INVALID_ARGUMENTS);
  value = readBigEndian(data_.data() + pos_, width);
  pos_ += width;
  return true;
}

bool Reader::getText(std::string &text, std::size_t width) {
  std::uint64_t length = 0;
  if (!getNumber(length, width))
    return false;
  if (length > remaining() || length > text.max_size())
    return reject(INVALID_ARGUMENTS);
  const std::uint8_t *bytes = data_.data() + pos_;
  const std::size_t size = static_cast<std::size_t>(length);
  if (!validUtf8Bytes(bytes, size))
    return reject(INVALID_UTF8);
  text.assign(reinterpret_cast<const char *>(bytes), size);
  pos_ += size;
  return true;
}

bool Reader::getU8(std::uint8_t &value) {
  std::uint64_t number = 0;
  if (!getNumber(number, 1))
    return false;
  value = static_cast<std::uint8_t>(number);
  return true;
}

bool Reader::getU16(std::uint16_t &value) {
  std::uint64_t number = 0;
  if (!getNumber(number, 2))
    return false;
  value = static_cast<std::uint16_t>(number);
  return true;
}

bool Reader::getU32(std::uint32_t &value) {
  std::uint64_t number = 0;
  if (!getNumber(number, 4))
    return false;
  value = static_cast<std::uint32_t>(number);
  return true;
}

bool Reader::getU64(std::uint64_t &value) { return getNumber(value, 8); }
bool Reader::getBool(bool &value) {
  std::uint8_t flag = 0;
  if (!getU8(flag))
    return false;
  if (flag > 1)
    return reject(INVALID_ARGUMENTS);
  value = flag == 1;
  return true;
}

bool Reader::getShort(std::string &text) { return getText(text, 2); }
bool Reader::getLong(std::string &text) { return getText(text, 4); }
Error Reader::error() const { return error_; }
Error Reader::finish() const {
  return error_ != OK ? error_ : (remaining() == 0 ? OK : INVALID_ARGUMENTS);
}
std::size_t Reader::remaining() const { return data_.size() - pos_; }
bool Reader::reject(Error error) {
  if (error_ == OK)
    error_ = error;
  return false;
}

bool writeTask(Writer &w, const TaskRecord &task) {
  if (!validTask(task))
    return w.reject(INVALID_ARGUMENTS);
  return w.putShort(task.id) && w.putShort(task.type) && w.putLong(task.payload)
         && w.putU8(task.priority) && w.putU8(task.status)
         && w.putU64(task.createdAt) && w.putU64(task.updatedAt)
         && w.putShort(task.error);
}

bool readTask(Reader &r, TaskRecord &task) {
  TaskRecord value;
  if (!(r.getShort(value.id) && r.getShort(value.type) && r.getLong(value.payload)
        && r.getU8(value.priority) && r.getU8(value.status)
        && r.getU64(value.createdAt) && r.getU64(value.updatedAt)
        && r.getShort(value.error)))
    return false;
  if (!validTask(value))
    return r.reject(INVALID_ARGUMENTS);
  task = std::move(value);
  return true;
}

bool writeStats(Writer &w, const StatsRecord &stats) {
  if (stats.hasMaxPriority && stats.maxPriority > 100)
    return w.reject(INVALID_ARGUMENTS);
  return w.putU64(stats.total) && w.putU64(stats.queued)
         && w.putU64(stats.running) && w.putU64(stats.completed)
         && w.putU64(stats.failed) && w.putU64(stats.cancelled)
         && w.putBool(stats.hasMaxPriority)
         && (!stats.hasMaxPriority || w.putU8(stats.maxPriority));
}

bool readStats(Reader &r, StatsRecord &stats) {
  StatsRecord value;
  if (!(r.getU64(value.total) && r.getU64(value.queued)
        && r.getU64(value.running) && r.getU64(value.completed)
        && r.getU64(value.failed) && r.getU64(value.cancelled)
        && r.getBool(value.hasMaxPriority)
        && (!value.hasMaxPriority || r.getU8(value.maxPriority))))
    return false;
  if (value.maxPriority > 100)
    return r.reject(INVALID_ARGUMENTS);
  stats = value;
  return true;
}

bool writeError(Writer &w, Error error, const std::string &message) {
  if (error < INVALID_FRAME || error > INTERNAL_ERROR)
    return w.reject(INVALID_ARGUMENTS);
  return w.putU16(error) && w.putShort(message);
}

bool readError(Reader &r, Error &error, std::string &message) {
  std::uint16_t code = 0;
  if (!r.getU16(code))
    return false;
  if (code < INVALID_FRAME || code > INTERNAL_ERROR)
    return r.reject(INVALID_ARGUMENTS);
  if (!r.getShort(message))
    return false;
  error = static_cast<Error>(code);
  return true;
}
}
