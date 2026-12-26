#pragma once

#include "pepepow/stratum_socket_io.hpp"
#ifdef _WIN32
#include "pepepow/socket_search_wait.hpp"
#endif

#include <atomic>
#include <optional>

namespace pepepow {

struct SocketWaitFailure {
  const char* stage;
  int code;
};

// One instance per connected socket. Only the session thread changes the
// selected backend, and it joins each worker before starting the next search.
class SessionSocketWait {
 public:
  SessionSocketWait(socket_io::Socket socket, bool request_event) : socket_(socket) {
    if (!request_event) return;
#ifdef _WIN32
    event_.emplace(socket);
    if (!event_->valid()) {
      failure_ = SocketWaitFailure{event_->failure_stage(), event_->failure_code()};
      event_.reset();
    }
#else
    failure_ = SocketWaitFailure{"unsupported_platform", 0};
#endif
  }

  bool begin() {
    finished_.store(false, std::memory_order_relaxed);
#ifdef _WIN32
    if (event_ && !event_->begin()) {
      failure_ = SocketWaitFailure{event_->failure_stage(), event_->failure_code()};
      // Never reuse a socket whose event registration could not be removed.
      if (!event_->detach()) return false;
      event_.reset();
    }
#endif
    return true;
  }

  bool using_event() const {
#ifdef _WIN32
    return event_.has_value();
#else
    return false;
#endif
  }
  std::optional<SocketWaitFailure> take_failure() {
    const auto result = failure_;
    failure_.reset();
    return result;
  }
  bool finished() const {
#ifdef _WIN32
    if (event_) return event_->finished();
#endif
    return finished_.load(std::memory_order_acquire);
  }
  void finish() {
#ifdef _WIN32
    if (event_) { event_->finish(); return; }
#endif
    finished_.store(true, std::memory_order_release);
  }
  socket_io::Readiness wait() {
#ifdef _WIN32
    if (event_) return event_->wait();
#endif
    return socket_io::socket_ready(socket_, 1);
  }

 private:
  socket_io::Socket socket_;
  std::atomic_bool finished_{false};
  std::optional<SocketWaitFailure> failure_;
#ifdef _WIN32
  std::optional<SocketSearchWait> event_;
#endif
};

}  // namespace pepepow
