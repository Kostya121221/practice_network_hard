#pragma once

#include <cstddef>
#include <string>

namespace practice {
class HashTable {
public:
  HashTable();
  ~HashTable();
  HashTable(const HashTable &other);
  HashTable &operator=(const HashTable &) = delete;
  HashTable(HashTable &&other) noexcept;
  HashTable &operator=(HashTable &&other) noexcept;

  bool insert(const std::string &key, std::size_t value);
  std::size_t *find(const std::string &key);
  const std::size_t *find(const std::string &key) const;
  bool erase(const std::string &key);
  std::size_t size() const noexcept;
  std::size_t capacity() const noexcept;
  std::size_t resizeCount() const noexcept;
  double maxLoadFactor() const noexcept;

private:
  enum class State : unsigned char { empty, occupied, deleted };
  struct Bucket {
    std::string key;
    std::size_t value = 0;
    State state = State::empty;
  };

  Bucket *buckets_ = nullptr;
  std::size_t size_ = 0;
  std::size_t capacity_ = 0;
  std::size_t usedSlots_ = 0;
  std::size_t resizeCount_ = 0;
  double maxLoadFactor_ = 0.0;

  void recordLoadFactor() noexcept;
  static std::size_t hash(const std::string &key) noexcept;
  std::size_t findPosition(const std::string &key) const noexcept;
  void resize(std::size_t newCapacity);
};
}
