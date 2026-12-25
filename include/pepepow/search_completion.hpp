#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace pepepow {

// A completion notification avoids waiting for the socket poll timeout after
// the search worker has finished. Socket readiness is still checked separately.
class SearchCompletion {
 public:
  bool finished() const { return finished_.load(std::memory_order_acquire); }

  void finish() {
    {
      std::lock_guard lock(mutex_);
      finished_.store(true, std::memory_order_release);
    }
    changed_.notify_one();
  }

  void wait_for(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    changed_.wait_for(lock, timeout, [this] { return finished(); });
  }

 private:
  std::atomic_bool finished_{false};
  std::mutex mutex_;
  std::condition_variable changed_;
};

}  // namespace pepepow
