#include "transport.h"
#include "options.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace tsk {
namespace {
using Clock = std::chrono::steady_clock;

bool splitAddress(const std::string &address, std::string &host, std::string &port) {
  const std::size_t colon = address.rfind(':');
  if (colon == std::string::npos || colon == 0 || colon + 1 == address.size())
    return false;
  host = address.substr(0, colon);
  if (host.front() == '[' && host.back() == ']') {
    host = host.substr(1, host.size() - 2);
  } else if (host.find(':') != std::string::npos ||
             host.find_first_of("[]") != std::string::npos) {
    return false;
  }
  if (host.empty() || host.find_first_of(" \t\r\n") != std::string::npos ||
      host.find('\0') != std::string::npos)
    return false;
  port = address.substr(colon + 1);
  uint32_t value;
  return parseNumber(port, 65535, value) && value != 0;
}

Io waitSocket(int fd, short events, Clock::time_point deadline) {
  while (true) {
    const auto left = deadline - Clock::now();
    if (left <= Clock::duration::zero()) return Io::timeout;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(left).count();
    const int wait = ms >= INT_MAX ? INT_MAX : static_cast<int>(ms) + 1;
    pollfd item{fd, events, 0};
    const int result = poll(&item, 1, wait);
    if (result > 0)
      return (item.revents & POLLNVAL) ? Io::failed : Io::ok;
    if (result < 0 && errno != EINTR)
      return Io::failed;
  }
}

bool canRetry(int error) {
  return error == EINTR || error == EAGAIN || error == EWOULDBLOCK;
}

Io readBytes(int fd, uint8_t *data, std::size_t size, Clock::time_point &deadline,
             int idleMs) {
  std::size_t pos = 0;
  while (pos < size) {
    const Io wait = waitSocket(fd, POLLIN, deadline);
    if (wait != Io::ok) return wait;
    const ssize_t count = recv(fd, data + pos, size - pos, MSG_DONTWAIT);
    if (count == 0) return pos == 0 ? Io::eof : Io::invalid;
    if (count < 0) {
      if (canRetry(errno)) continue;
      return Io::failed;
    }
    pos += static_cast<std::size_t>(count);
    if (idleMs)
      deadline = Clock::now() + std::chrono::milliseconds(idleMs);
  }
  return Io::ok;
}

addrinfo *resolve(const std::string &address) {
  std::string host, port;
  if (!splitAddress(address, host, port)) return nullptr;
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_NUMERICSERV;
  addrinfo *list = nullptr;
  return getaddrinfo(host.c_str(), port.c_str(), &hints, &list) == 0 ? list : nullptr;
}
}

bool validAddress(const std::string &address) {
  std::string host, port;
  return splitAddress(address, host, port);
}

int listenTcp(const std::string &address) {
  addrinfo *list = resolve(address);
  if (!list) return -1;
  int fd = -1;
  for (auto *item = list; item; item = item->ai_next) {
    fd = socket(item->ai_family, item->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK,
                item->ai_protocol);
    if (fd < 0) continue;
    const int yes = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) == 0 &&
        bind(fd, item->ai_addr, item->ai_addrlen) == 0 && listen(fd, SOMAXCONN) == 0)
      break;
    close(fd);
    fd = -1;
  }
  freeaddrinfo(list);
  return fd;
}

int connectTcp(const std::string &address, int timeoutMs) {
  const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
  addrinfo *list = resolve(address);
  if (!list) return -1;
  int fd = -1;
  for (auto *item = list; item && Clock::now() < deadline; item = item->ai_next) {
    fd = socket(item->ai_family, item->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK,
                item->ai_protocol);
    if (fd < 0) continue;
    if (connect(fd, item->ai_addr, item->ai_addrlen) == 0) break;
    if ((errno == EINPROGRESS || errno == EINTR) &&
        waitSocket(fd, POLLOUT, deadline) == Io::ok) {
      int error = 0;
      socklen_t len = sizeof(error);
      if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0)
        break;
    }
    close(fd);
    fd = -1;
  }
  freeaddrinfo(list);
  return fd;
}

Io readFrame(int fd, Frame &frame, uint32_t maxPayload, int timeoutMs, Timeout mode) {
  frame = Frame{};
  frame.version = 0;
  auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
  const int idleMs = mode == Timeout::idle ? timeoutMs : 0;
  uint8_t bytes[HEADER_SIZE];
  Io result = readBytes(fd, bytes, sizeof(bytes), deadline, idleMs);
  if (result != Io::ok) return result;

  // При неверной подписи кодек не заполняет заголовок.
  Header header{0};
  const Error error = decodeHeader(bytes, sizeof(bytes), header, maxPayload);
  frame.version = header.version;
  frame.type = header.type;
  frame.command = header.command;
  frame.id = header.id;
  if (error == MESSAGE_TOO_LARGE || header.length > frame.payload.max_size())
    return Io::too_large;
  if (error == UNSUPPORTED_VERSION) return Io::unsupported;
  if (error != OK) return Io::invalid;

  // min ограничивает каждый кусок оставшейся длиной и 64 КиБ.
  while (frame.payload.size() < header.length) {
    const auto pos = frame.payload.size();
    const auto chunk = std::min<std::size_t>(header.length - pos, 64 * 1024);
    frame.payload.resize(pos + chunk);
    result = readBytes(fd, frame.payload.data() + pos, chunk, deadline, idleMs);
    if (result == Io::eof) return Io::invalid;
    if (result != Io::ok) return result;
  }
  return Io::ok;
}

Io writeFrame(int fd, const Frame &frame, int timeoutMs, Timeout mode) {
  std::vector<uint8_t> bytes;
  if (encodeFrame(frame, bytes, UINT32_MAX) != OK) return Io::invalid;
  auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
  std::size_t pos = 0;
  while (pos < bytes.size()) {
    const Io wait = waitSocket(fd, POLLOUT, deadline);
    if (wait != Io::ok) return wait;
    const ssize_t count = send(fd, bytes.data() + pos, bytes.size() - pos,
                               MSG_DONTWAIT | MSG_NOSIGNAL);
    if (count < 0) {
      if (canRetry(errno)) continue;
      return Io::failed;
    }
    if (count == 0) return Io::failed;
    pos += static_cast<std::size_t>(count);
    if (mode == Timeout::idle)
      deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
  }
  return Io::ok;
}
}
