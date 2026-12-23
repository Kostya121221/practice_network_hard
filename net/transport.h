#pragma once

#include "protocol.h"

namespace tsk {
enum class Io { ok, eof, timeout, invalid, too_large, unsupported, failed };
enum class Timeout { frame, idle };

bool validAddress(const std::string &address);
int listenTcp(const std::string &address);
int connectTcp(const std::string &address, int timeoutMs);
Io readFrame(int fd, Frame &frame, uint32_t maxPayload, int timeoutMs,
             Timeout mode = Timeout::frame);
Io writeFrame(int fd, const Frame &frame, int timeoutMs, Timeout mode = Timeout::frame);
}
