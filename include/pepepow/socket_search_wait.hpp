#pragma once

#ifdef _WIN32
#include "pepepow/stratum_socket_io.hpp"

#include <atomic>

namespace pepepow {

// Windows research wait. The socket must already be nonblocking and must have
// a single reader. The owner joins the worker before resetting or destroying it.
class SocketSearchWait {
 public:
  explicit SocketSearchWait(socket_io::Socket socket) : socket_(socket) {
    completed_ = WSACreateEvent();
    readable_ = WSACreateEvent();
    if (completed_ != WSA_INVALID_EVENT && readable_ != WSA_INVALID_EVENT &&
        WSAEventSelect(socket_, readable_, FD_READ | FD_CLOSE) == 0) registered_ = true;
  }
  SocketSearchWait(const SocketSearchWait&) = delete;
  SocketSearchWait& operator=(const SocketSearchWait&) = delete;
  ~SocketSearchWait() {
    if (registered_) WSAEventSelect(socket_, nullptr, 0);
    if (completed_ != WSA_INVALID_EVENT) WSACloseEvent(completed_);
    if (readable_ != WSA_INVALID_EVENT) WSACloseEvent(readable_);
  }

  bool valid() const { return registered_; }
  bool begin() {
    finished_.store(false, std::memory_order_relaxed);
    return registered_ && WSAResetEvent(completed_);
  }
  bool finished() const { return finished_.load(std::memory_order_acquire); }
  void finish() {
    finished_.store(true, std::memory_order_release);
    // A failed signal is still observed on the next bounded timeout.
    WSASetEvent(completed_);
  }
  socket_io::Readiness wait() {
    using socket_io::Readiness;
    const WSAEVENT handles[] = {completed_, readable_};
    const auto result = WSAWaitForMultipleEvents(2, handles, FALSE, 1, FALSE);
    if (result == WSA_WAIT_TIMEOUT || result == WSA_WAIT_EVENT_0) return Readiness::Timeout;
    if (result != WSA_WAIT_EVENT_0 + 1) return Readiness::Error;
    WSANETWORKEVENTS events{};
    if (WSAEnumNetworkEvents(socket_, readable_, &events)) return Readiness::Error;
    if ((events.lNetworkEvents & FD_READ) && events.iErrorCode[FD_READ_BIT]) return Readiness::Error;
    if ((events.lNetworkEvents & FD_CLOSE) && events.iErrorCode[FD_CLOSE_BIT]) return Readiness::Error;
    // Other session code may already have consumed a previously signaled frame.
    return socket_io::socket_ready(socket_, 0);
  }

 private:
  socket_io::Socket socket_;
  WSAEVENT completed_ = WSA_INVALID_EVENT, readable_ = WSA_INVALID_EVENT;
  std::atomic_bool finished_{false};
  bool registered_ = false;
};

}  // namespace pepepow
#endif
