#include "dynamic_array.h"

#include "priority_queue.h"
#include "task.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace practice {
template <class T> DynamicArray<T>::DynamicArray() = default;

template <class T> DynamicArray<T>::~DynamicArray() { delete[] data_; }

template <class T>
DynamicArray<T>::DynamicArray(const DynamicArray &other) {
  if (other.capacity_ == 0)
    return;
  T *data = new T[other.capacity_];
  try {
    for (std::size_t i = 0; i < other.size_; ++i)
      data[i] = other.data_[i];
  } catch (...) {
    delete[] data;
    throw;
  }
  data_ = data;
  size_ = other.size_;
  capacity_ = other.capacity_;
}

template <class T>
DynamicArray<T>::DynamicArray(DynamicArray &&other) noexcept
    : data_(other.data_), size_(other.size_), capacity_(other.capacity_) {
  other.data_ = nullptr;
  other.size_ = other.capacity_ = 0;
}

template <class T>
DynamicArray<T> &DynamicArray<T>::operator=(DynamicArray &&other) noexcept {
  if (this != &other) {
    delete[] data_;
    data_ = other.data_;
    size_ = other.size_;
    capacity_ = other.capacity_;
    other.data_ = nullptr;
    other.size_ = other.capacity_ = 0;
  }
  return *this;
}

template <class T> void DynamicArray<T>::pushBack(const T &value) {
  reserve(size_ + 1);
  data_[size_] = value;
  ++size_;
}

template <class T> void DynamicArray<T>::pushBack(T &&value) {
  reserve(size_ + 1);
  data_[size_] = std::move(value);
  ++size_;
}

template <class T> void DynamicArray<T>::popBack() {
  if (empty())
    throw std::out_of_range("Нельзя удалить элемент из пустого массива.");
  data_[--size_] = T{};
}

template <class T>
bool DynamicArray<T>::set(std::size_t index, const T &value) {
  if (index >= size_)
    return false;
  data_[index] = value;
  return true;
}

template <class T> bool DynamicArray<T>::erase(std::size_t index) {
  if (index >= size_)
    return false;
  for (std::size_t i = index; i + 1 < size_; ++i)
    data_[i] = std::move(data_[i + 1]);
  popBack();
  return true;
}

template <class T> void DynamicArray<T>::clear() {
  for (std::size_t i = 0; i < size_; ++i)
    data_[i] = T{};
  size_ = 0;
}

template <class T> std::size_t DynamicArray<T>::size() const noexcept {
  return size_;
}

template <class T> std::size_t DynamicArray<T>::capacity() const noexcept {
  return capacity_;
}

template <class T> bool DynamicArray<T>::empty() const noexcept {
  return size_ == 0;
}

template <class T> T &DynamicArray<T>::operator[](std::size_t index) {
  if (index >= size_)
    throw std::out_of_range("Индекс массива вне допустимого диапазона.");
  return data_[index];
}

template <class T>
const T &DynamicArray<T>::operator[](std::size_t index) const {
  if (index >= size_)
    throw std::out_of_range("Индекс массива вне допустимого диапазона.");
  return data_[index];
}

template <class T> void DynamicArray<T>::reserve(std::size_t required) {
  if (required <= capacity_)
    return;
  std::size_t next = capacity_ == 0 ? 8 : capacity_;
  while (next < required) {
    if (next > std::numeric_limits<std::size_t>::max() / 2)
      throw std::length_error(
          "Превышен допустимый размер динамического массива.");
    next *= 2;
  }
  T *replacement = new T[next];
  try {
    for (std::size_t i = 0; i < size_; ++i)
      replacement[i] = std::move_if_noexcept(data_[i]);
  } catch (...) {
    delete[] replacement;
    throw;
  }
  delete[] data_;
  data_ = replacement;
  capacity_ = next;
}

template class DynamicArray<Task>;
template class DynamicArray<QueueEntry>;
}
