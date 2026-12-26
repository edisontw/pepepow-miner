#pragma once

#ifdef _WIN32
#include "pepepow/stratum_socket_io.hpp"

#include <atomic>
#ifdef PEPEPOW_SOCKET_WAIT_TEST_HOOKS
#include <cstdlib>
#include <string_view>
#endif

namespace pepepow {

// The socket must already be nonblocking and must have
// a single reader. The owner joins the worker before resetting or destroying it.
class SocketSearchWait {
 public:
  explicit SocketSearchWait(socket_io::Socket socket) : socket_(socket) {
    if (injected_failure("create_completion")) return;
    completed_ = WSACreateEvent();
    if (completed_ == WSA_INVALID_EVENT) { fail("create_completion"); return; }
    if (injected_failure("create_read")) return;
    readable_ = WSACreateEvent();
    if (readable_ == WSA_INVALID_EVENT) { fail("create_read"); return; }
    if (injected_failure("register")) return;
    if (WSAEventSelect(socket_, readable_, FD_READ | FD_CLOSE) != 0) { fail("register"); return; }
    registered_ = true;
  }
  SocketSearchWait(const SocketSearchWait&) = delete;
  SocketSearchWait& operator=(const SocketSearchWait&) = delete;
  ~SocketSearchWait() {
    detach();
    if (completed_ != WSA_INVALID_EVENT) WSACloseEvent(completed_);
    if (readable_ != WSA_INVALID_EVENT) WSACloseEvent(readable_);
  }

  bool valid() const { return registered_; }
  const char* failure_stage() const { return failure_stage_; }
  int failure_code() const { return failure_code_; }
  bool detach() {
    if (!registered_) return true;
    if (WSAEventSelect(socket_, nullptr, 0) != 0) { fail("unregister"); return false; }
    registered_ = false;
    return true;
  }
  bool begin() {
    finished_.store(false, std::memory_order_relaxed);
    if (!registered_ || injected_failure("reset")) return false;
    if (!WSAResetEvent(completed_)) { fail("reset"); return false; }
    return true;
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
  void fail(const char* stage) { failure_stage_ = stage; failure_code_ = WSAGetLastError(); }
  bool injected_failure(const char* stage) {
#ifdef PEPEPOW_SOCKET_WAIT_TEST_HOOKS
    const char* requested = std::getenv("PEPEPOW_TEST_SOCKET_WAIT_FAIL");
    if (requested && std::string_view(requested) == stage) {
      failure_stage_ = stage;
      failure_code_ = WSAENOBUFS;
      return true;
    }
#else
    (void)stage;
#endif
    return false;
  }
  socket_io::Socket socket_;
  WSAEVENT completed_ = WSA_INVALID_EVENT, readable_ = WSA_INVALID_EVENT;
  std::atomic_bool finished_{false};
  bool registered_ = false;
  const char* failure_stage_ = "none";
  int failure_code_ = 0;
};

}  // namespace pepepow
#endif
