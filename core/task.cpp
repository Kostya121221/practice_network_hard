#include "task.h"

namespace practice {
const char *statusName(Status status) noexcept {
  switch (status) {
  case Status::queued:
    return "queued";
  case Status::running:
    return "running";
  case Status::completed:
    return "completed";
  case Status::failed:
    return "failed";
  case Status::cancelled:
    return "cancelled";
  }
  return "неизвестно";
}

bool parseStatus(const std::string &text, Status &status) noexcept {
  if (text == "queued")
    status = Status::queued;
  else if (text == "running")
    status = Status::running;
  else if (text == "completed")
    status = Status::completed;
  else if (text == "failed")
    status = Status::failed;
  else if (text == "cancelled")
    status = Status::cancelled;
  else
    return false;
  return true;
}
}
