#pragma once

#include <cstddef>

namespace practice {
template <class T> class DynamicArray {
public:
  DynamicArray();
  ~DynamicArray();
  DynamicArray(const DynamicArray &other);
  DynamicArray &operator=(const DynamicArray &) = delete;
  DynamicArray(DynamicArray &&other) noexcept;
  DynamicArray &operator=(DynamicArray &&other) noexcept;

  void pushBack(const T &value);
  void pushBack(T &&value);
  void popBack();
  bool set(std::size_t index, const T &value);
  bool erase(std::size_t index);
  void clear();
  std::size_t size() const noexcept;
  std::size_t capacity() const noexcept;
  bool empty() const noexcept;
  T &operator[](std::size_t index);
  const T &operator[](std::size_t index) const;

private:
  T *data_ = nullptr;
  std::size_t size_ = 0;
  std::size_t capacity_ = 0;

  void reserve(std::size_t required);
};
}
