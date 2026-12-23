#pragma once

#include <cstdint>
#include <string>

namespace practice {
enum class Status { queued, running, completed, failed, cancelled };

struct Task {
  std::string id;
  std::string type;
  std::string payload;
  int priority = 0;
  Status status = Status::queued;
  std::int64_t createdAt = 0;
  std::int64_t updatedAt = 0;
  std::string error;
  std::uint64_t sequence = 0;
};

const char *statusName(Status status) noexcept;
bool parseStatus(const std::string &text, Status &status) noexcept;
}
