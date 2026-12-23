#include "config.h"
#include "service.h"
#include "transport.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <functional>
#include <iostream>
#include <list>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>

namespace {
struct Connection {
  int fd = -1;
  std::thread thread;
};

class Workers {
public:
  Workers(tsk::Service &service, const Config &cfg, std::atomic<bool> &stopping)
      : service_(service), cfg_(cfg), stopping_(stopping) {}
  void start(int fd);
  void joinFinished();
  void finish();

private:
  void handle(Connection &client);
  bool idle() const;
  void shutdownClients(int how);

  tsk::Service &service_;
  const Config &cfg_;
  std::atomic<bool> &stopping_;
  std::mutex mutex_;
  std::condition_variable done_;
  std::list<Connection> clients_;
};

void Workers::start(int fd) {
  Connection *client = nullptr;
  try {
    // У элементов списка адрес не меняется при добавлении клиентов.
    clients_.emplace_back();
    client = &clients_.back();
    client->fd = fd;
    client->thread = std::thread(&Workers::handle, this, std::ref(*client));
  } catch (...) {
    if (client)
      clients_.pop_back();
    ::close(fd);
    std::cerr << "Не удалось выделить обработчик соединения.\n";
  }
}

void sendReadError(int fd, const tsk::Frame &request, tsk::Io io, const Config &cfg) {
  tsk::Error code;
  const char *reason;
  switch (io) {
  case tsk::Io::too_large:
    code = tsk::MESSAGE_TOO_LARGE;
    reason = "Превышен лимит размера сообщения.";
    break;
  case tsk::Io::unsupported:
    code = tsk::UNSUPPORTED_VERSION;
    reason = "Версия протокола не поддерживается.";
    break;
  case tsk::Io::invalid:
    if (request.version == 0)
      return;
    code = tsk::INVALID_FRAME;
    reason = "Повреждённый или неполный кадр.";
    break;
  default:
    return;
  }
  const auto reply = tsk::errorFrame(request, code, reason, cfg.maxPayload);
  tsk::writeFrame(fd, reply, cfg.clientTimeout, tsk::Timeout::idle);
}

void Workers::handle(Connection &client) {
  tsk::Session session;
  const int fd = client.fd;
  const int timeout = cfg_.clientTimeout;
  try {
    while (!stopping_) {
      tsk::Frame request;
      const auto io = tsk::readFrame(fd, request, cfg_.maxPayload, timeout, tsk::Timeout::idle);
      if (stopping_)
        break;
      if (io != tsk::Io::ok) {
        sendReadError(fd, request, io, cfg_);
        break;
      }

      tsk::Frame response;
      try {
        response = service_.dispatch(request, session);
      } catch (...) {
        response = tsk::errorFrame(request, tsk::INTERNAL_ERROR,
                                   "Внутренняя ошибка сервера.", cfg_.maxPayload);
      }
      const auto sent = tsk::writeFrame(fd, response, timeout, tsk::Timeout::idle);
      if (sent != tsk::Io::ok || session.close)
        break;
    }
  } catch (...) {
    std::cerr << "Внутренняя ошибка при обработке соединения.\n";
  }
  const std::lock_guard<std::mutex> lock(mutex_);
  ::close(fd);
  client.fd = -1;
  done_.notify_all();
}

bool Workers::idle() const {
  for (const auto &client : clients_)
    if (client.fd >= 0)
      return false;
  return true;
}

void Workers::shutdownClients(int how) {
  for (const auto &client : clients_)
    if (client.fd >= 0)
      ::shutdown(client.fd, how);
}

void Workers::joinFinished() {
  const std::lock_guard<std::mutex> lock(mutex_);
  auto it = clients_.begin();
  while (it != clients_.end()) {
    if (it->fd >= 0) {
      ++it;
    } else {
      it->thread.join();
      it = clients_.erase(it);
    }
  }
}

void Workers::finish() {
  using namespace std::chrono;
  stopping_ = true;
  const auto deadline = steady_clock::now() + milliseconds(cfg_.shutdownTimeout);
  std::unique_lock<std::mutex> lock(mutex_);
  shutdownClients(SHUT_RD);
  while (!idle()) {
    if (done_.wait_until(lock, deadline) == std::cv_status::timeout) {
      shutdownClients(SHUT_RDWR);
      break;
    }
  }
  // Поток сам берёт этот мьютекс перед закрытием сокета.
  lock.unlock();
  for (auto &client : clients_)
    client.thread.join();
  clients_.clear();
}

int setupSignals() {
  sigset_t signals;
  ::sigemptyset(&signals);
  ::sigaddset(&signals, SIGINT);
  ::sigaddset(&signals, SIGTERM);
  if (::pthread_sigmask(SIG_BLOCK, &signals, nullptr) != 0)
    return -1;
  return ::signalfd(-1, &signals, SFD_CLOEXEC);
}

int acceptClients(int fd, int signalFd, Workers &workers, bool debug) {
  pollfd sockets[] = {{signalFd, POLLIN, 0}, {fd, POLLIN, 0}};
  const short errors = POLLERR | POLLHUP | POLLNVAL;
  while (true) {
    workers.joinFinished();
    if (::poll(sockets, 2, 1000) < 0) {
      if (errno == EINTR)
        continue;
      return 1;
    }
    if (sockets[0].revents & POLLIN)
      return 0;
    if ((sockets[0].revents | sockets[1].revents) & errors)
      return 1;
    if (!(sockets[1].revents & POLLIN))
      continue;

    const int client = ::accept4(fd, nullptr, nullptr, SOCK_CLOEXEC);
    if (client < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNABORTED)
        continue;
      std::cerr << "Не удалось принять соединение.\n";
      return 1;
    }
    if (debug)
      std::cerr << "Принято соединение.\n";
    workers.start(client);
  }
}

int runServer(int argc, char **argv) {
  if (argc == 2 && std::string(argv[1]) == "--help") {
    usage(std::cout);
    return 0;
  }
  Config cfg;
  std::string error;
  if (!parseConfig(argc, argv, cfg, error)) {
    std::cerr << error << '\n';
    usage(std::cerr);
    return 2;
  }
  std::atomic<bool> stopping(false);
  tsk::Service service(cfg.path, cfg.maxPayload, std::move(cfg.tokens), stopping);
  if (!service.load(error)) {
    std::cerr << error << '\n';
    return 1;
  }

  const int signalFd = setupSignals();
  if (signalFd < 0) {
    std::cerr << "Не удалось настроить завершение сервера.\n";
    return 1;
  }
  const int fd = tsk::listenTcp(cfg.listen);
  if (fd < 0) {
    ::close(signalFd);
    std::cerr << "Не удалось открыть серверный сокет.\n";
    return 1;
  }

  if (cfg.logLevel != "error")
    std::cout << "Сервер слушает " << cfg.listen << std::endl;
  Workers workers(service, cfg, stopping);
  const int result = acceptClients(fd, signalFd, workers, cfg.logLevel == "debug");

  ::close(fd);
  ::close(signalFd);
  workers.finish();
  if (!service.save(error)) {
    std::cerr << error << '\n';
    return 1;
  }
  if (result != 0)
    std::cerr << "Не удалось продолжить приём соединений.\n";
  return result;
}
}

int main(int argc, char **argv) {
  try {
    return runServer(argc, argv);
  } catch (...) {
    std::cerr << "Внутренняя ошибка сервера.\n";
    return 1;
  }
}
