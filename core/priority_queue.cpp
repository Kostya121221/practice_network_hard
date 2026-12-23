#include "priority_queue.h"

#include <utility>

namespace practice {
void PriorityQueue::push(const QueueEntry &entry) {
  heap_.pushBack(entry);
  siftUp(heap_.size() - 1);
}

bool PriorityQueue::pop(QueueEntry &entry) {
  if (heap_.empty())
    return false;
  entry = heap_[0];
  if (heap_.size() == 1) {
    heap_.popBack();
    return true;
  }
  heap_[0] = std::move(heap_[heap_.size() - 1]);
  heap_.popBack();
  siftDown(0);
  return true;
}

const QueueEntry *PriorityQueue::peek() const noexcept {
  return heap_.empty() ? nullptr : &heap_[0];
}

std::size_t PriorityQueue::size() const noexcept { return heap_.size(); }
bool PriorityQueue::empty() const noexcept { return heap_.empty(); }

bool PriorityQueue::higher(const QueueEntry &a, const QueueEntry &b) noexcept {
  return a.priority != b.priority ? a.priority > b.priority
                                  : a.sequence < b.sequence;
}

void PriorityQueue::siftUp(std::size_t child) {
  while (child > 0) {
    const std::size_t parent = (child - 1) / 2;
    if (!higher(heap_[child], heap_[parent]))
      break;
    using std::swap;
    swap(heap_[child], heap_[parent]);
    child = parent;
  }
}

void PriorityQueue::siftDown(std::size_t parent) {
  for (;;) {
    const std::size_t left = parent * 2 + 1;
    if (left >= heap_.size())
      return;
    const std::size_t right = left + 1;
    std::size_t best = left;
    if (right < heap_.size() && higher(heap_[right], heap_[left]))
      best = right;
    if (!higher(heap_[best], heap_[parent]))
      return;
    using std::swap;
    swap(heap_[best], heap_[parent]);
    parent = best;
  }
}
}
