#include "hash_table.h"

#include <algorithm>
#include <utility>

namespace practice {
HashTable::HashTable() : buckets_(new Bucket[17]), capacity_(17) {}

HashTable::~HashTable() { delete[] buckets_; }

HashTable::HashTable(const HashTable &other)
    : size_(other.size_), capacity_(other.capacity_),
      usedSlots_(other.usedSlots_), resizeCount_(other.resizeCount_),
      maxLoadFactor_(other.maxLoadFactor_) {
  if (capacity_ == 0)
    return;
  Bucket *data = new Bucket[capacity_];
  try {
    for (std::size_t i = 0; i < capacity_; ++i)
      data[i] = other.buckets_[i];
  } catch (...) {
    delete[] data;
    throw;
  }
  buckets_ = data;
}

HashTable::HashTable(HashTable &&other) noexcept
    : buckets_(other.buckets_), size_(other.size_), capacity_(other.capacity_),
      usedSlots_(other.usedSlots_), resizeCount_(other.resizeCount_),
      maxLoadFactor_(other.maxLoadFactor_) {
  other.buckets_ = nullptr;
  other.size_ = other.capacity_ = other.usedSlots_ = other.resizeCount_ = 0;
  other.maxLoadFactor_ = 0.0;
}

HashTable &HashTable::operator=(HashTable &&other) noexcept {
  if (this != &other) {
    delete[] buckets_;
    buckets_ = other.buckets_;
    size_ = other.size_;
    capacity_ = other.capacity_;
    usedSlots_ = other.usedSlots_;
    resizeCount_ = other.resizeCount_;
    maxLoadFactor_ = other.maxLoadFactor_;
    other.buckets_ = nullptr;
    other.size_ = other.capacity_ = other.usedSlots_ = other.resizeCount_ = 0;
    other.maxLoadFactor_ = 0.0;
  }
  return *this;
}

bool HashTable::insert(const std::string &key, std::size_t value) {
  if (key.empty())
    return false;
  if (std::size_t *existing = find(key)) {
    *existing = value;
    return true;
  }
  if (capacity_ == 0)
    resize(17);
  if ((usedSlots_ + 1) * 10 >= capacity_ * 7)
    resize(capacity_ * 2 + 1);

  // find уже проверил ключ, так что подойдёт и удалённая ячейка.
  std::size_t pos = hash(key) % capacity_;
  while (buckets_[pos].state == State::occupied)
    pos = (pos + 1) % capacity_;

  Bucket &bucket = buckets_[pos];
  bucket.key = key;
  bucket.value = value;
  if (bucket.state == State::empty)
    ++usedSlots_;
  bucket.state = State::occupied;
  ++size_;
  recordLoadFactor();
  return true;
}

std::size_t *HashTable::find(const std::string &key) {
  const std::size_t pos = findPosition(key);
  return pos == capacity_ ? nullptr : &buckets_[pos].value;
}

const std::size_t *HashTable::find(const std::string &key) const {
  const std::size_t pos = findPosition(key);
  return pos == capacity_ ? nullptr : &buckets_[pos].value;
}

bool HashTable::erase(const std::string &key) {
  const std::size_t pos = findPosition(key);
  if (pos == capacity_)
    return false;
  buckets_[pos].key.clear();
  buckets_[pos].value = 0;
  buckets_[pos].state = State::deleted;
  --size_;
  return true;
}

std::size_t HashTable::size() const noexcept { return size_; }
std::size_t HashTable::capacity() const noexcept { return capacity_; }
std::size_t HashTable::resizeCount() const noexcept { return resizeCount_; }
double HashTable::maxLoadFactor() const noexcept { return maxLoadFactor_; }

void HashTable::recordLoadFactor() noexcept {
  if (capacity_ == 0)
    return;
  // max сохраняет самое большое заполнение таблицы.
  const double load = static_cast<double>(usedSlots_) / capacity_;
  maxLoadFactor_ = std::max(maxLoadFactor_, load);
}

std::size_t HashTable::hash(const std::string &key) noexcept {
  // FNV-1a смешивает байты ключа в одно число.
  std::size_t value = static_cast<std::size_t>(14695981039346656037ULL);
  for (unsigned char c : key) {
    value ^= c;
    value *= static_cast<std::size_t>(1099511628211ULL);
  }
  return value;
}

std::size_t HashTable::findPosition(const std::string &key) const noexcept {
  if (capacity_ == 0)
    return 0;
  std::size_t pos = hash(key) % capacity_;
  for (std::size_t i = 0; i < capacity_; ++i) {
    const Bucket &bucket = buckets_[pos];
    if (bucket.state == State::empty)
      return capacity_;
    if (bucket.state == State::occupied && bucket.key == key)
      return pos;
    pos = (pos + 1) % capacity_;
  }
  return capacity_;
}

void HashTable::resize(std::size_t newCapacity) {
  Bucket *data = new Bucket[newCapacity];
  for (std::size_t i = 0; i < capacity_; ++i) {
    Bucket &old = buckets_[i];
    if (old.state != State::occupied)
      continue;
    std::size_t pos = hash(old.key) % newCapacity;
    while (data[pos].state != State::empty)
      pos = (pos + 1) % newCapacity;
    data[pos].key.swap(old.key);
    data[pos].value = old.value;
    data[pos].state = State::occupied;
  }
  delete[] buckets_;
  buckets_ = data;
  capacity_ = newCapacity;
  usedSlots_ = size_;
  recordLoadFactor();
  ++resizeCount_;
}
}
