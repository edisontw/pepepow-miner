#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace pepepow::cuda_engine_ipc {

inline constexpr std::size_t kMaxCapturedStderrBytes = 64 * 1024;
inline constexpr std::uint32_t kMaxChildRestarts = 16;
inline constexpr std::uint32_t kMaxRestartDelayMs = 60'000;

class SupervisorConfigurationError final : public std::invalid_argument {
 public:
  using std::invalid_argument::invalid_argument;
};

// A thread-safe bounded tail for child stderr. It retains the newest bytes and
// records how much older output was discarded; callers must not treat this as
// a complete log when dropped_bytes() is non-zero.
class BoundedDiagnosticTail final {
 public:
  explicit BoundedDiagnosticTail(std::size_t capacity_bytes)
      : buffer_(validate_capacity(capacity_bytes)), capacity_(capacity_bytes) {}

  void append(std::string_view bytes) {
    if (bytes.empty()) return;
    std::lock_guard lock(mutex_);

    if (bytes.size() >= capacity_) {
      add_dropped(static_cast<std::uint64_t>(size_ + bytes.size() - capacity_));
      const auto tail = bytes.substr(bytes.size() - capacity_);
      std::copy(tail.begin(), tail.end(), buffer_.begin());
      start_ = 0;
      size_ = capacity_;
      return;
    }

    const auto overflow = size_ + bytes.size() > capacity_
                              ? size_ + bytes.size() - capacity_
                              : 0;
    if (overflow != 0) {
      start_ = (start_ + overflow) % capacity_;
      size_ -= overflow;
      add_dropped(static_cast<std::uint64_t>(overflow));
    }

    for (const char byte : bytes) {
      buffer_[(start_ + size_) % capacity_] = byte;
      ++size_;
    }
  }

  std::string snapshot() const {
    std::lock_guard lock(mutex_);
    std::string result;
    result.reserve(size_);
    const auto first = std::min(size_, capacity_ - start_);
    result.append(buffer_.data() + start_, first);
    if (first < size_) result.append(buffer_.data(), size_ - first);
    return result;
  }

  std::size_t size() const {
    std::lock_guard lock(mutex_);
    return size_;
  }

  std::uint64_t dropped_bytes() const {
    std::lock_guard lock(mutex_);
    return dropped_bytes_;
  }

  std::size_t capacity() const noexcept { return capacity_; }

 private:
  static std::size_t validate_capacity(std::size_t value) {
    if (value == 0 || value > kMaxCapturedStderrBytes) {
      throw SupervisorConfigurationError("stderr capture capacity is outside 1..65536 bytes");
    }
    return value;
  }

  void add_dropped(std::uint64_t amount) noexcept {
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    dropped_bytes_ = amount > maximum - dropped_bytes_ ? maximum
                                                        : dropped_bytes_ + amount;
  }

  mutable std::mutex mutex_;
  std::vector<char> buffer_;
  const std::size_t capacity_;
  std::size_t start_ = 0;
  std::size_t size_ = 0;
  std::uint64_t dropped_bytes_ = 0;
};

// Per-child-lifetime exponential restart allowance. It deliberately has no
// implicit reset after a short successful run, avoiding a rapid crash/restart
// loop. A fresh allowance is created only for an explicitly new engine session.
class BoundedRestartBudget final {
 public:
  using Duration = std::chrono::milliseconds;

  BoundedRestartBudget(std::uint32_t maximum_restarts, Duration initial_delay,
                       Duration maximum_delay)
      : maximum_restarts_(maximum_restarts),
        initial_delay_(initial_delay),
        maximum_delay_(maximum_delay) {
    if (maximum_restarts > kMaxChildRestarts || initial_delay.count() <= 0 ||
        maximum_delay < initial_delay ||
        maximum_delay.count() > kMaxRestartDelayMs) {
      throw SupervisorConfigurationError("restart policy is outside its permitted bounds");
    }
  }

  std::optional<Duration> consume() noexcept {
    if (attempts_ >= maximum_restarts_) return std::nullopt;
    auto delay = initial_delay_;
    for (std::uint32_t i = 0; i < attempts_; ++i) {
      if (delay >= maximum_delay_ / 2) {
        delay = maximum_delay_;
        break;
      }
      delay *= 2;
    }
    if (delay > maximum_delay_) delay = maximum_delay_;
    ++attempts_;
    return delay;
  }

  std::uint32_t attempts() const noexcept { return attempts_; }
  std::uint32_t maximum_restarts() const noexcept { return maximum_restarts_; }
  bool exhausted() const noexcept { return attempts_ >= maximum_restarts_; }

 private:
  const std::uint32_t maximum_restarts_;
  const Duration initial_delay_;
  const Duration maximum_delay_;
  std::uint32_t attempts_ = 0;
};

}  // namespace pepepow::cuda_engine_ipc
