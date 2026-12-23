#pragma once

#include "protocol.h"
#include "task_system.h"

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace tsk {
enum class SessionState { connected, authRequired, ready };

struct Session {
  SessionState state = SessionState::connected;
  unsigned attempts = 0;
  bool close = false;
};

Frame errorFrame(const Frame &request, Error code, const std::string &message,
                 std::uint32_t limit);

class Service {
public:
  Service(std::string path, std::uint32_t limit,
          std::vector<std::string> tokens, const std::atomic<bool> &stopping);
  bool load(std::string &error);
  bool save(std::string &error);
  Frame dispatch(const Frame &request, Session &session);

private:
  Frame hello(const Frame &request, Session &session) const;
  Frame authorize(const Frame &request, Session &session) const;
  Frame runCommand(const Frame &request);
  Frame respond(const Frame &request, Writer &payload) const;
  Frame reject(const Frame &request, Error code, const std::string &message = "") const;

  practice::TaskSystem core_;
  std::mutex mutex_;
  std::string path_;
  std::uint32_t limit_;
  std::vector<std::string> tokens_;
  const std::atomic<bool> &stopping_;
};
}
