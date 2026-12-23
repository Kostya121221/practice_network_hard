#include "task_system.h"

#include <chrono>

namespace practice {
std::size_t TaskSystem::size() const noexcept { return tasks_.size(); }

std::size_t TaskSystem::hashCapacity() const noexcept {
  return byId_.capacity();
}

std::size_t TaskSystem::hashResizeCount() const noexcept {
  return byId_.resizeCount();
}

double TaskSystem::hashMaxLoadFactor() const noexcept {
  return byId_.maxLoadFactor();
}

std::int64_t TaskSystem::nowMs() noexcept {
  using namespace std::chrono;
  const auto elapsed = system_clock::now().time_since_epoch();
  return duration_cast<milliseconds>(elapsed).count();
}

bool TaskSystem::create(const std::string &type, int priority,
                        const std::string &payload, std::string &createdId,
                        std::string &error) {
  if (type.empty()) {
    error = "Тип задания не должен быть пустым.";
    return false;
  }
  if (type.size() > maxFieldBytes || payload.size() > maxFieldBytes) {
    error = "Размер полей задания не должен превышать 64 МиБ.";
    return false;
  }
  if (priority < 0 || priority > 100) {
    error = "Приоритет должен быть от 0 до 100.";
    return false;
  }
  if (nextSequence_ == UINT64_MAX) {
    error = "Закончились доступные номера заданий.";
    return false;
  }
  std::uint64_t idNumber = nextId_;
  Task task;
  do {
    if (idNumber == UINT64_MAX) {
      error = "Закончились доступные номера заданий.";
      return false;
    }
    task.id = "task-" + std::to_string(idNumber++);
  } while (byId_.find(task.id));

  task.type = type;
  task.payload = payload;
  task.priority = priority;
  task.status = Status::queued;
  task.createdAt = task.updatedAt = nowMs();
  task.sequence = nextSequence_;

  const std::size_t index = tasks_.size();
  if (!byId_.insert(task.id, index)) {
    error = "Не удалось добавить задание в индекс.";
    return false;
  }
  try {
    tasks_.pushBack(task);
    queue_.push({task.id, task.priority, task.sequence});
  } catch (...) {
    byId_.erase(task.id);
    if (tasks_.size() > index)
      tasks_.popBack();
    throw;
  }
  nextId_ = idNumber;
  ++nextSequence_;
  createdId = task.id;
  error.clear();
  return true;
}

const Task *TaskSystem::get(const std::string &id) const {
  const auto *index = byId_.find(id);
  return index ? at(*index) : nullptr;
}

const Task *TaskSystem::at(std::size_t index) const {
  return index < tasks_.size() ? &tasks_[index] : nullptr;
}

const Task *TaskSystem::startNext(std::string &error) {
  QueueEntry entry;
  while (queue_.pop(entry)) {
    // Отменённые задания остаются в куче и отбрасываются здесь.
    const auto *index = byId_.find(entry.id);
    if (!index || *index >= tasks_.size())
      continue;
    Task &task = tasks_[*index];
    if (task.status != Status::queued || task.sequence != entry.sequence)
      continue;
    task.status = Status::running;
    task.updatedAt = nowMs();
    error.clear();
    return &task;
  }
  error = "Нет ожидающих заданий.";
  return nullptr;
}

Task *TaskSystem::findTask(const std::string &id, std::string &error) {
  const auto *index = byId_.find(id);
  if (!index) {
    error = "Задание не найдено: " + id;
    return nullptr;
  }
  return &tasks_[*index];
}

bool TaskSystem::complete(const std::string &id, std::string &error) {
  Task *task = findTask(id, error);
  if (!task)
    return false;
  if (task->status != Status::running) {
    error = "Завершить можно только выполняющееся задание.";
    return false;
  }
  task->status = Status::completed;
  task->error.clear();
  task->updatedAt = nowMs();
  error.clear();
  return true;
}

bool TaskSystem::fail(const std::string &id, const std::string &message,
                      std::string &error) {
  if (message.empty()) {
    error = "Укажите причину ошибки.";
    return false;
  }
  if (message.size() > maxFieldBytes) {
    error = "Причина ошибки не должна превышать 64 МиБ.";
    return false;
  }
  Task *task = findTask(id, error);
  if (!task)
    return false;
  if (task->status != Status::running) {
    error = "Завершить с ошибкой можно только выполняющееся задание.";
    return false;
  }
  task->error = message;
  task->status = Status::failed;
  task->updatedAt = nowMs();
  error.clear();
  return true;
}

bool TaskSystem::cancel(const std::string &id, std::string &error) {
  Task *task = findTask(id, error);
  if (!task)
    return false;
  if (task->status != Status::queued) {
    error = "Отменить можно только ожидающее задание.";
    return false;
  }
  task->status = Status::cancelled;
  task->updatedAt = nowMs();
  error.clear();
  return true;
}

Statistics TaskSystem::stats() const {
  Statistics result;
  result.total = tasks_.size();
  for (std::size_t i = 0; i < tasks_.size(); ++i) {
    const Task &task = tasks_[i];
    switch (task.status) {
    case Status::queued:
      ++result.queued;
      if (!result.hasQueued || task.priority > result.maxQueuedPriority) {
        result.maxQueuedPriority = task.priority;
        result.hasQueued = true;
      }
      break;
    case Status::running:
      ++result.running;
      break;
    case Status::completed:
      ++result.completed;
      break;
    case Status::failed:
      ++result.failed;
      break;
    case Status::cancelled:
      ++result.cancelled;
      break;
    }
  }
  result.queueSize = result.queued;
  return result;
}
}
