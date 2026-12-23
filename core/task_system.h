#pragma once

#include "dynamic_array.h"
#include "hash_table.h"
#include "priority_queue.h"
#include "task.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace practice {
constexpr std::size_t maxFieldBytes = 64U * 1024U * 1024U;
constexpr char tempSuffix[] = ".tmp.XXXXXX";

struct Statistics {
  std::size_t total = 0;
  std::size_t queued = 0;
  std::size_t running = 0;
  std::size_t completed = 0;
  std::size_t failed = 0;
  std::size_t cancelled = 0;
  std::size_t queueSize = 0;
  int maxQueuedPriority = 0;
  bool hasQueued = false;
};

class TaskSystem {
public:
  bool create(const std::string &type, int priority, const std::string &payload,
              std::string &createdId, std::string &error);
  const Task *get(const std::string &id) const;
  const Task *at(std::size_t index) const;
  std::size_t size() const noexcept;
  const Task *startNext(std::string &error);
  bool complete(const std::string &id, std::string &error);
  bool fail(const std::string &id, const std::string &message,
            std::string &error);
  bool cancel(const std::string &id, std::string &error);
  Statistics stats() const;
  std::size_t hashCapacity() const noexcept;
  std::size_t hashResizeCount() const noexcept;
  double hashMaxLoadFactor() const noexcept;
  bool save(const std::string &path, std::string &error) const;
  bool load(const std::string &path, std::string &error);

private:
  DynamicArray<Task> tasks_;
  HashTable byId_;
  PriorityQueue queue_;
  std::uint64_t nextId_ = 1;
  std::uint64_t nextSequence_ = 1;
  Task *findTask(const std::string &id, std::string &error);
  static std::int64_t nowMs() noexcept;
};
}
