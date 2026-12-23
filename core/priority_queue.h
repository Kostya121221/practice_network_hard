#pragma once

#include "dynamic_array.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace practice {
struct QueueEntry {
  std::string id;
  int priority = 0;
  std::uint64_t sequence = 0;
};

class PriorityQueue {
public:
  void push(const QueueEntry &entry);
  bool pop(QueueEntry &entry);
  const QueueEntry *peek() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;

private:
  DynamicArray<QueueEntry> heap_;
  static bool higher(const QueueEntry &a, const QueueEntry &b) noexcept;
  void siftUp(std::size_t child);
  void siftDown(std::size_t parent);
};
}
