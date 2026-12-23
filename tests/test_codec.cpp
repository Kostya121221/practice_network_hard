#include "protocol.h"

#include <cstdlib>
#include <iostream>

namespace {
using namespace tsk;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const std::string &description) {
  if (!ok) {
    std::cerr << "Ошибка теста кодека: " << description << '\n';
    std::exit(1);
  }
}

void checkTask(const TaskRecord &task) {
  check(task.id == "task-1" && task.type == "email" &&
        task.payload == "я" && task.error.empty(), "строки задания");
  check(task.priority == 70 && task.status == 1 && task.createdAt == 1 &&
        task.updatedAt == 2, "числа записи задания");
}

void checkFrame(const Frame &frame, const Bytes &expected, const std::string &name) {
  Bytes encoded;
  check(encodeFrame(frame, encoded) == OK && encoded == expected, name);
  Frame decoded;
  check(decodeFrame(encoded, decoded) == OK &&
        decoded.version == frame.version && decoded.type == frame.type &&
        decoded.command == frame.command && decoded.id == frame.id &&
        decoded.payload == frame.payload, "чтение кадра, " + name);
}

struct CommandCase {
  Command command;
  std::uint8_t hi, lo, size;
  Bytes actual, expected;
};

void checkCommand(const CommandCase &item, MessageType type) {
  Frame frame;
  frame.type = type;
  frame.command = item.command;
  frame.id = 2;
  frame.payload = item.actual;
  const std::uint8_t kind = type == REQUEST ? 1 : 2;
  Bytes expected = {0x54,0x53,0x4b,0x31,1,kind,item.hi,item.lo,
                    0,0,0,0,0,0,0,2,0,0,0,item.size};
  expected.insert(expected.end(), item.expected.begin(), item.expected.end());
  const std::string label = type == REQUEST ? "запрос команды " : "ответ команды ";
  checkFrame(frame, expected, label + std::to_string(item.command));
}

void goldenFrames() {
  const Bytes hello = {0x54,0x53,0x4b,0x31,1,1,0,1,1,2,3,4,5,6,7,8,
                       0,0,0,1,1};
  Frame frame;
  frame.command = HELLO;
  frame.id = 0x0102030405060708ULL;
  Writer payload;
  check(payload.putU8(VERSION), "нагрузка HELLO");
  frame.payload = payload.take();
  checkFrame(frame, hello, "эталон HELLO и точный 20-байтовый заголовок");

  const Bytes create = {0x54,0x53,0x4b,0x31,1,1,1,1,0,0,0,0,0,0,0,2,
                        0,0,0,0x10,0,5,'e','m','a','i','l',70,
                        0,0,0,4,'s','e','n','d'};
  frame.command = CREATE;
  frame.id = 2;
  Writer fields;
  check(fields.putShort("email") && fields.putU8(70) && fields.putLong("send"),
        "нагрузка CREATE");
  frame.payload = fields.take();
  checkFrame(frame, create, "эталон CREATE");
  Frame decoded;
  check(decodeFrame(create, decoded) == OK && decoded.command == CREATE &&
        decoded.id == 2, "чтение эталона CREATE");
  Reader reader(decoded.payload);
  std::string type, body;
  std::uint8_t priority = 0;
  check(reader.getShort(type) && reader.getU8(priority) && reader.getLong(body)
        && reader.finish() == OK && type == "email" && priority == 70 &&
        body == "send", "поля CREATE");

  Writer auth, id, list, filtered, fail;
  check(auth.putShort("x") && id.putShort("t") && list.putBool(false) &&
        filtered.putBool(true) && filtered.putU8(4) &&
        fail.putShort("t") && fail.putShort("e"),
        "нагрузки команд");
  const CommandCase cases[] = {
    {AUTH,0,2,3,auth.data(),{0,1,'x'}},
    {PING,0,3,0,{},{}}, {QUIT,0,4,0,{},{}},
    {GET,1,2,3,id.data(),{0,1,'t'}},
    {LIST,1,3,1,list.data(),{0}},
    {LIST,1,3,2,filtered.data(),{1,4}},
    {START_NEXT,1,4,0,{},{}},
    {COMPLETE,1,5,3,id.data(),{0,1,'t'}},
    {FAIL,1,6,6,fail.data(),{0,1,'t',0,1,'e'}},
    {CANCEL,1,7,3,id.data(),{0,1,'t'}},
    {STATS,1,8,0,{},{}}
  };
  for (const CommandCase &item : cases)
    checkCommand(item, REQUEST);
}

void goldenRecords() {
  const Bytes taskBytes = {0,6,'t','a','s','k','-','1',0,5,'e','m','a','i','l',
                           0,0,0,2,0xd1,0x8f,70,1,
                           0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,2,0,0};
  TaskRecord task;
  task.id = "task-1";
  task.type = "email";
  task.payload = "я";
  task.priority = 70;
  task.createdAt = 1;
  task.updatedAt = 2;
  Writer taskWriter;
  check(writeTask(taskWriter, task) && taskWriter.data() == taskBytes,
        "эталон записи задания");
  Reader taskReader(taskBytes);
  TaskRecord decoded;
  check(readTask(taskReader, decoded) && taskReader.finish() == OK,
        "чтение полной записи задания");
  checkTask(decoded);

  const Bytes statsBytes = {0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,1,
                            0,0,0,0,0,0,0,2,0,0,0,0,0,0,0,3,
                            0,0,0,0,0,0,0,4,0,0,0,0,0,0,0,5,1,70};
  StatsRecord stats;
  stats.total = 15; stats.queued = 1; stats.running = 2;
  stats.completed = 3; stats.failed = 4; stats.cancelled = 5;
  stats.hasMaxPriority = true; stats.maxPriority = 70;
  Writer statsWriter;
  check(writeStats(statsWriter, stats) && statsWriter.data() == statsBytes,
        "эталон STATS");
  Reader statsReader(statsBytes);
  StatsRecord statsDecoded;
  check(readStats(statsReader, statsDecoded) && statsReader.finish() == OK &&
        statsDecoded.total == 15 && statsDecoded.queued == 1 &&
        statsDecoded.running == 2 && statsDecoded.completed == 3 &&
        statsDecoded.failed == 4 && statsDecoded.cancelled == 5 &&
        statsDecoded.hasMaxPriority && statsDecoded.maxPriority == 70,
        "чтение STATS с приоритетом");
  const Bytes noPriority(49);
  Writer emptyStatsWriter;
  check(writeStats(emptyStatsWriter, StatsRecord{}) &&
        emptyStatsWriter.data() == noPriority, "STATS без приоритета");
  Reader emptyStats(noPriority);
  check(readStats(emptyStats, statsDecoded) && emptyStats.finish() == OK &&
        !statsDecoded.hasMaxPriority, "чтение STATS без приоритета");

  const Bytes errorBytes = {0,8,0,6,0xd0,0x9d,0xd0,0xb5,0xd1,0x82};
  const std::string errorText = "Нет";
  Writer errorWriter;
  check(writeError(errorWriter, QUEUE_EMPTY, errorText) &&
        errorWriter.data() == errorBytes, "эталон ERROR");
  Frame error;
  error.command = START_NEXT;
  error.id = 4;
  error.type = ERROR;
  error.payload = errorWriter.take();
  checkFrame(error, {0x54,0x53,0x4b,0x31,1,3,1,4,0,0,0,0,0,0,0,4,0,0,0,10,
                     0,8,0,6,0xd0,0x9d,0xd0,0xb5,0xd1,0x82}, "кадр ERROR");
  Reader errorReader(errorBytes);
  Error code = OK;
  std::string message;
  check(readError(errorReader, code, message) && errorReader.finish() == OK &&
        code == QUEUE_EMPTY && message == errorText, "чтение ERROR");

  Writer version, id, list;
  check(version.putU8(1) && id.putShort("task-1") && list.putU32(1) &&
        writeTask(list, task), "нагрузки ответов");
  Bytes listBytes = {0,0,0,1};
  listBytes.insert(listBytes.end(), taskBytes.begin(), taskBytes.end());
  Bytes runningBytes = taskBytes, completedBytes = taskBytes,
        failedBytes = taskBytes, cancelledBytes = taskBytes;
  runningBytes[22] = 2;
  completedBytes[22] = 3;
  failedBytes[22] = 4;
  failedBytes[40] = 1;
  failedBytes.push_back('e');
  cancelledBytes[22] = 5;
  Writer running, completed, failed, cancelled;
  task.status = 2;
  check(writeTask(running, task), "RUNNING");
  task.status = 3;
  check(writeTask(completed, task), "COMPLETED");
  task.status = 4;
  task.error = "e";
  check(writeTask(failed, task), "FAILED");
  task.status = 5;
  task.error.clear();
  check(writeTask(cancelled, task), "CANCELLED");
  const CommandCase cases[] = {
    {HELLO,0,1,1,version.take(),{1}}, {AUTH,0,2,0,{},{}},
    {PING,0,3,0,{},{}}, {QUIT,0,4,0,{},{}},
    {CREATE,1,1,8,id.take(),{0,6,'t','a','s','k','-','1'}},
    {GET,1,2,41,taskWriter.data(),taskBytes}, {LIST,1,3,45,list.take(),listBytes},
    {START_NEXT,1,4,41,running.take(),runningBytes},
    {COMPLETE,1,5,41,completed.take(),completedBytes},
    {FAIL,1,6,42,failed.take(),failedBytes},
    {CANCEL,1,7,41,cancelled.take(),cancelledBytes},
    {STATS,1,8,50,statsWriter.data(),statsBytes}
  };
  for (const CommandCase &item : cases)
    checkCommand(item, RESPONSE);
}

void numberLimits() {
  const Bytes expected = {0xff,0xff,0xff,0xff,0xff,0xff,
                          0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff};
  Writer numbers(14);
  check(numbers.putU16(UINT16_MAX) && numbers.putU32(UINT32_MAX) &&
        numbers.putU64(UINT64_MAX) && numbers.data() == expected,
        "максимумы u16/u32/u64");
  Reader reader(expected);
  std::uint16_t u16 = 0;
  std::uint32_t u32 = 0;
  std::uint64_t u64 = 0;
  check(reader.getU16(u16) && reader.getU32(u32) && reader.getU64(u64) &&
        reader.finish() == OK && u16 == UINT16_MAX && u32 == UINT32_MAX &&
        u64 == UINT64_MAX, "чтение максимумов");
  check(!numbers.putU8(0) && numbers.error() == MESSAGE_TOO_LARGE,
        "число сверх лимита");

  Writer zeros;
  check(zeros.putU16(0) && zeros.putU32(0) && zeros.putU64(0) &&
        zeros.data() == Bytes(14), "нули u16/u32/u64");
  Reader zeroReader(zeros.data());
  check(zeroReader.getU16(u16) && zeroReader.getU32(u32) &&
        zeroReader.getU64(u64) && zeroReader.finish() == OK &&
        u16 == 0 && u32 == 0 && u64 == 0, "чтение нулей");

  const Bytes ordered = {1,2,3,4,5,6,7,8,9,10,11,12,13,14};
  Writer fields;
  check(fields.putU16(0x0102) && fields.putU32(0x03040506) &&
        fields.putU64(0x0708090a0b0c0d0eULL) && fields.data() == ordered,
        "порядок байтов u16/u32/u64");
  Reader input(ordered);
  check(input.getU16(u16) && input.getU32(u32) && input.getU64(u64) &&
        input.finish() == OK && u16 == 0x0102 && u32 == 0x03040506 &&
        u64 == 0x0708090a0b0c0d0eULL, "чтение чисел big-endian");
}

void stringLimits() {
  const Bytes emptyFields = {0,0,0,0,0,0};
  Writer zeros(6);
  check(zeros.putShort("") && zeros.putLong("") && zeros.data() == emptyFields,
        "пустые строки");
  Reader emptyReader(emptyFields);
  std::string text = "old";
  check(emptyReader.getShort(text) && text.empty() && emptyReader.getLong(text)
        && text.empty() && emptyReader.finish() == OK, "чтение пустых строк");
  const std::string maxShort(UINT16_MAX, 'x');
  Writer strings;
  check(strings.putShort(maxShort) && strings.data().size() == 65537 &&
        strings.data()[0] == 0xff && strings.data()[1] == 0xff,
        "строка максимальной длины u16");
  Reader shortReader(strings.data());
  check(shortReader.getShort(text) && text == maxShort &&
        shortReader.finish() == OK, "чтение строки из 65535 байт");
  Writer tooLong;
  check(!tooLong.putShort(maxShort + 'x') && tooLong.error() == MESSAGE_TOO_LARGE,
        "строка не помещается в u16");
  Writer maxLong(16);
  check(maxLong.putLong(std::string(12, 'x')) && maxLong.data().size() == 16,
        "длинная строка ровно до лимита");
  Writer longOverLimit(16);
  check(!longOverLimit.putLong(std::string(13, 'x')) &&
        longOverLimit.error() == MESSAGE_TOO_LARGE, "длинная строка сверх лимита");
}

void frameLimits() {
  const std::string text(1048576 - 8, 'x');
  Writer fields;
  check(fields.putShort("t") && fields.putU8(100) && fields.putLong(text),
        "CREATE ровно на 1 МиБ");
  Frame frame;
  frame.command = CREATE;
  frame.id = UINT64_MAX;
  frame.payload = fields.take();
  Bytes expected = {0x54,0x53,0x4b,0x31,1,1,1,1,
                    255,255,255,255,255,255,255,255,0,0x10,0,0,
                    0,1,'t',100,0,0x0f,0xff,0xf8};
  expected.insert(expected.end(), text.size(), 'x');
  checkFrame(frame, expected, "кадр с максимальной нагрузкой");
  Frame decoded;
  check(decodeFrame(expected, decoded, 1048575) == MESSAGE_TOO_LARGE,
        "размер нагрузки больше заданного лимита на байт");
  frame.payload.push_back(0);
  Bytes bytes;
  check(encodeFrame(frame, bytes) == MESSAGE_TOO_LARGE, "запись сверх лимита");

  const Bytes huge = {0xff,0xff,0xff,0xff};
  Reader reader(huge);
  std::string result;
  check(!reader.getLong(result) && reader.finish() == INVALID_ARGUMENTS,
        "длина UINT32_MAX без данных");
}

void invalidInput() {
  const Bytes invalidBool = {2}, extraBytes = {0,0,1},
              badText = {0,2,0xc0,0xaf}, lengthExceeds = {0,3,'x'};
  bool flag = false;
  std::string text;
  Reader badBool(invalidBool), trailing(extraBytes),
         badUtf8(badText), badLength(lengthExceeds);
  check(!badBool.getBool(flag) && badBool.finish() == INVALID_ARGUMENTS,
        "недопустимый флаг");
  check(trailing.getShort(text) && trailing.finish() == INVALID_ARGUMENTS,
        "лишние байты в нагрузке");
  check(!badUtf8.getShort(text) && badUtf8.finish() == INVALID_UTF8,
        "неверный UTF-8 во входной строке");
  check(!badLength.getShort(text) && badLength.finish() == INVALID_ARGUMENTS,
        "объявленная длина больше остатка");
  check(validUtf8("\xf4\x8f\xbf\xbf") && !validUtf8("\xf4\x90\x80\x80") &&
        !validUtf8("\xed\xa0\x80") && !validUtf8("\xe2\x82") &&
        !validUtf8("\x80"), "границы UTF-8");
  Writer invalidUtf8;
  check(!invalidUtf8.putShort("\xc0\xaf") && invalidUtf8.error() == INVALID_UTF8,
        "неверный UTF-8 при записи");

  const Bytes goodFrame = {0x54,0x53,0x4b,0x31,1,1,0,1,0,0,0,0,0,0,0,1,
                           0,0,0,1,1};
  Frame frame;
  for (std::size_t n = 0; n < goodFrame.size(); ++n) {
    const Bytes part(goodFrame.begin(), goodFrame.begin() + n);
    check(decodeFrame(part, frame) == INVALID_FRAME, "усечён заголовок или нагрузка");
  }
  Bytes badFrame = goodFrame;
  badFrame.push_back(0);
  check(decodeFrame(badFrame, frame) == INVALID_FRAME, "лишний байт после кадра");
  badFrame = goodFrame;
  badFrame[0] = 0;
  check(decodeFrame(badFrame, frame) == INVALID_FRAME, "ложная сигнатура");
  badFrame = goodFrame;
  badFrame[4] = 2;
  check(decodeFrame(badFrame, frame) == UNSUPPORTED_VERSION, "неизвестная версия");
  badFrame = goodFrame;
  badFrame[5] = 0;
  check(decodeFrame(badFrame, frame) == INVALID_FRAME, "неизвестный тип");
  badFrame = goodFrame;
  badFrame[16] = 1;
  check(decodeFrame(badFrame, frame) == MESSAGE_TOO_LARGE, "заявлен размер сверх лимита");
}

void invalidRecords() {
  Bytes record = {0,1,'t',0,1,'x',0,0,0,0,101,1,
                  0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,2,0,0};
  TaskRecord task;
  Reader priority(record);
  check(!readTask(priority, task) && priority.error() == INVALID_ARGUMENTS,
        "приоритет больше 100");
  record[10] = 0;
  record[11] = 6;
  Reader status(record);
  check(!readTask(status, task) && status.error() == INVALID_ARGUMENTS,
        "неизвестный статус");
  record[11] = 4;
  Reader missingError(record);
  check(!readTask(missingError, task), "FAILED без причины ошибки");
  record[11] = 1;
  Bytes extraError = record;
  extraError.back() = 1;
  extraError.push_back('e');
  Reader queuedError(extraError);
  check(!readTask(queuedError, task), "QUEUED с непустой ошибкой");
  for (std::size_t n = 0; n < record.size(); ++n) {
    const Bytes part(record.begin(), record.begin() + n);
    Reader in(part);
    check(!readTask(in, task) && in.error() == INVALID_ARGUMENTS,
          "оборванная запись задания");
  }

  Bytes stats(49);
  stats[48] = 1;
  StatsRecord result;
  Reader missing(stats);
  check(!readStats(missing, result) && missing.error() == INVALID_ARGUMENTS,
        "нет приоритета после флага 1");
  stats.push_back(101);
  Reader invalid(stats);
  check(!readStats(invalid, result) && invalid.error() == INVALID_ARGUMENTS,
        "недопустимый максимум в STATS");
  const Bytes unknown = {0,13,0,0};
  Reader error(unknown);
  Error code;
  std::string message;
  check(!readError(error, code, message) && error.error() == INVALID_ARGUMENTS,
        "неизвестный код ошибки");
}
}

int main() {
  goldenFrames();
  goldenRecords();
  numberLimits();
  stringLimits();
  frameLimits();
  invalidInput();
  invalidRecords();
  std::cout << "Проверки кодека пройдены.\n";
}
