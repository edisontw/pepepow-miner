#include "pepepow/cuda_engine_ipc_session.hpp"

#include "pepepow/cuda_engine_ipc_supervisor_support.hpp"

#include <condition_variable>
#include <exception>
#include <mutex>
#include <optional>
#include <set>
#include <utility>

namespace pepepow::cuda_engine_ipc {

class PersistentEngineSession::Impl final {
 public:
  explicit Impl(PersistentEngineSessionConfig config)
      : config_(std::move(config)),
        engine_instance_id_(config_.engine_instance_id),
        state_(engine_instance_id_),
        restart_budget_(config_.maximum_restarts,
                        config_.initial_restart_delay,
                        config_.maximum_restart_delay) {
    if (config_.maximum_restarts != 0 &&
        engine_instance_id_.size() + 2U +
                std::to_string(config_.maximum_restarts).size() >
            kMaxEngineInstanceIdBytes) {
      throw ProtocolError(
          "engine instance ID leaves insufficient room for bounded restart suffixes");
    }
  }

  void start(Deadline deadline) {
    std::shared_ptr<IpcChildProcess> child(IpcChildProcess::launch(config_.child_process));
    ReadyMessage ready;
    try {
      ready = await_ready(child, deadline);
    } catch (...) {
      terminate_noexcept(child);
      throw;
    }
    std::lock_guard lock(state_mutex_);
    process_ = std::move(child);
    startup_timings_ = ready.persistent_startup_timings;
    started_ = true;
  }

  InFlightCompletion search(SearchRequest request,
                            CurrentGenerations current_generations,
                            Deadline deadline) {
    if (!current_generations) {
      throw ProtocolError("current generation provider is required");
    }
    const auto request_body = encode_search_request(request);
    std::shared_ptr<IpcChildProcess> child;
    std::exception_ptr send_failure;
    PersistentCudaIpcTimings ipc_timings;
    {
      std::lock_guard send_lock(send_mutex_);
      {
        std::lock_guard state_lock(state_mutex_);
        require_running();
        state_.begin(std::move(request));
        child = process_;
      }
      try {
        const auto send_started = Clock::now();
        child->send_frame(request_body, deadline);
        ipc_timings.request_frame_send_wall_us =
            elapsed_us(Clock::now() - send_started);
      } catch (...) {
        send_failure = std::current_exception();
      }
    }
    if (send_failure) {
      terminate_noexcept(child);
      try {
        std::rethrow_exception(send_failure);
      } catch (const std::exception& error) {
        const auto child_diagnostics = child->stderr_snapshot();
        if (!child_diagnostics.empty()) {
          throw ProcessError(std::string(error.what()) +
                             "; child stderr: " + child_diagnostics);
        }
        throw;
      }
    }

    try {
      for (;;) {
        const auto receive_started = Clock::now();
        auto frame = child->receive_frame(deadline);
        ipc_timings.terminal_frame_receive_wait_wall_us +=
            elapsed_us(Clock::now() - receive_started);
        const auto decode_started = Clock::now();
        auto message = parse_engine_message(frame);
        ipc_timings.response_decode_wall_us +=
            elapsed_us(Clock::now() - decode_started);
        if (std::holds_alternative<CancelAck>(message)) {
          const auto& acknowledgement = std::get<CancelAck>(message);
          std::lock_guard state_lock(state_mutex_);
          if (is_retired_or_stale(acknowledgement.engine_instance_id,
                                  acknowledgement.request_id)) continue;
          (void)state_.accept_cancel_ack(acknowledgement);
          continue;
        }
        if (std::holds_alternative<SearchResponse>(message)) {
          auto response = std::get<SearchResponse>(std::move(message));
          const auto current = current_generations();
          std::lock_guard state_lock(state_mutex_);
          if (is_retired_or_stale(response.engine_instance_id, response.request_id)) continue;
          const auto completed_id = response.request_id;
          auto completion = state_.finish(response, current.connection_generation,
                                          current.job_generation);
          completion.persistent_ipc_timings = ipc_timings;
          if ((stopped_ || process_ != child) &&
              completion.kind == CompletionKind::ReadyForCpuRecheck) {
            completion.kind = CompletionKind::CancelledResultDiscarded;
            completion.candidates.clear();
          }
          last_terminal_request_id_ = completed_id;
          return completion;
        }
        if (std::holds_alternative<ProtocolErrorMessage>(message)) {
          auto error = std::get<ProtocolErrorMessage>(std::move(message));
          std::lock_guard state_lock(state_mutex_);
          if (is_retired_or_stale(error.engine_instance_id, error.request_id)) continue;
          const auto failed_id = error.request_id;
          auto completion = state_.fail(std::move(error));
          last_terminal_request_id_ = failed_id;
          return completion;
        }
        throw ProtocolError("unexpected engine message while search was in flight");
      }
    } catch (const std::exception& error) {
      terminate_noexcept(child);
      const auto child_diagnostics = child->stderr_snapshot();
      if (!child_diagnostics.empty()) {
        throw ProcessError(std::string(error.what()) +
                           "; child stderr: " + child_diagnostics);
      }
      throw;
    } catch (...) {
      terminate_noexcept(child);
      throw;
    }
  }

  std::optional<std::uint64_t> cancel_if_in_flight(Deadline deadline) {
    std::optional<CancelRequest> cancellation;
    std::shared_ptr<IpcChildProcess> child;
    std::exception_ptr send_failure;
    {
      std::lock_guard send_lock(send_mutex_);
      {
        std::lock_guard state_lock(state_mutex_);
        require_running();
        if (!state_.has_in_flight_request()) return std::nullopt;
        cancellation = state_.request_cancel();
        child = process_;
      }
      try {
        child->send_frame(encode_cancel_request(*cancellation), deadline);
      } catch (...) {
        send_failure = std::current_exception();
      }
    }
    if (send_failure) {
      terminate_noexcept(child);
      std::rethrow_exception(send_failure);
    }
    return cancellation->request_id;
  }

  std::uint64_t cancel(Deadline deadline) {
    const auto request_id = cancel_if_in_flight(deadline);
    if (!request_id) throw ProtocolError("no search request is active");
    return *request_id;
  }

  void graceful_shutdown(Deadline deadline,
                         std::chrono::milliseconds escalation_grace) {
    std::unique_lock send_lock(send_mutex_);
    std::shared_ptr<IpcChildProcess> child;
    ShutdownRequest request;
    std::string current_engine;
    {
      std::lock_guard lock(state_mutex_);
      require_running();
      if (state_.has_in_flight_request()) {
        throw BackpressureError("cannot shut down while a search is in flight");
      }
      shutting_down_ = true;
      child = process_;
      current_engine = engine_instance_id_;
      request = ShutdownRequest{current_engine};
    }

    try {
      child->send_frame(encode_shutdown_request(request), deadline);
      send_lock.unlock();
      for (;;) {
        auto message = parse_engine_message(child->receive_frame(deadline));
        if (std::holds_alternative<ShutdownAck>(message)) {
          const auto acknowledgement = std::get<ShutdownAck>(std::move(message));
          validate_shutdown_ack(request, acknowledgement);
          {
            std::lock_guard lock(state_mutex_);
            teardown_timings_ = acknowledgement.persistent_teardown_timings;
          }
          break;
        }
        if (std::holds_alternative<CancelAck>(message)) {
          const auto& acknowledgement = std::get<CancelAck>(message);
          std::lock_guard state_lock(state_mutex_);
          if (is_retired_or_stale(acknowledgement.engine_instance_id,
                                  acknowledgement.request_id)) continue;
          (void)state_.accept_cancel_ack(acknowledgement);
          continue;
        }
        if (std::holds_alternative<SearchResponse>(message)) {
          const auto& response = std::get<SearchResponse>(message);
          std::lock_guard state_lock(state_mutex_);
          if (is_retired_or_stale(response.engine_instance_id, response.request_id)) continue;
        }
        throw ProtocolError("unexpected engine message during shutdown");
      }

      child->close_input(deadline);
      int exit_code = -1;
      if (!child->wait_for_exit(deadline, exit_code)) {
        throw ProcessTimeout("engine did not exit before the shutdown deadline");
      }
      if (exit_code != 0) {
        throw ProcessError("engine returned a non-zero shutdown exit code");
      }
      child->terminate_tree(escalation_grace);
      {
        std::lock_guard lock(state_mutex_);
        if (process_ == child) process_.reset();
        stopped_ = true;
        started_ = false;
        shutting_down_ = false;
      }
      stop_source_.request_stop();
    } catch (...) {
      terminate_noexcept(child, escalation_grace);
      {
        std::lock_guard lock(state_mutex_);
        if (process_ == child) process_.reset();
        stopped_ = true;
        started_ = false;
        starting_ = false;
        shutting_down_ = false;
      }
      stop_source_.request_stop();
      throw;
    }
  }

  bool restart_after_failure(Deadline deadline, std::stop_token external_stop) {
    std::lock_guard restart_lock(restart_mutex_);
    if (stop_source_.stop_requested() || external_stop.stop_requested()) return false;

    std::shared_ptr<IpcChildProcess> old_child;
    std::string old_engine;
    {
      std::lock_guard lock(state_mutex_);
      if (stopped_ || shutting_down_ || !started_ || !process_) return false;
      old_child = process_;
      old_engine = engine_instance_id_;
    }
    old_child->terminate_tree(std::chrono::milliseconds(100));
    if (!old_child->tree_cleared()) {
      throw ProcessError("old engine process tree was not cleared before restart");
    }
    {
      std::lock_guard lock(state_mutex_);
      if (process_ == old_child) process_.reset();
      started_ = false;
      starting_ = true;
    }

    std::exception_ptr last_start_failure;
    for (;;) {
      if (stop_source_.stop_requested() || external_stop.stop_requested()) {
        std::lock_guard lock(state_mutex_);
        starting_ = false;
        return false;
      }

      const auto delay = restart_budget_.consume();
      if (!delay) {
        {
          std::lock_guard lock(state_mutex_);
          starting_ = false;
        }
        if (last_start_failure) std::rethrow_exception(last_start_failure);
        return false;
      }
      const auto wake_at = Clock::now() + *delay;
      if (wake_at > deadline || !wait_interruptibly(wake_at, external_stop)) {
        std::lock_guard lock(state_mutex_);
        starting_ = false;
        return false;
      }

      const auto next_engine = config_.engine_instance_id +
          "-r" + std::to_string(restart_budget_.attempts());
      std::optional<OneInFlightSearch> next_state;
      try {
        next_state.emplace(next_engine);  // Validate identity before launch.
      } catch (...) {
        std::lock_guard lock(state_mutex_);
        starting_ = false;
        throw;
      }

      std::shared_ptr<IpcChildProcess> replacement;
      try {
        replacement = IpcChildProcess::launch(config_.child_process);
      } catch (...) {
        last_start_failure = std::current_exception();
        continue;
      }

      bool cancelled_before_install = false;
      {
        std::lock_guard lock(state_mutex_);
        cancelled_before_install = stopped_ || stop_source_.stop_requested() ||
                                   external_stop.stop_requested();
        if (!cancelled_before_install) {
          retired_engine_ids_.insert(old_engine);
          while (retired_engine_ids_.size() > kMaxChildRestarts) {
            retired_engine_ids_.erase(retired_engine_ids_.begin());
          }
          engine_instance_id_ = next_engine;
          state_ = std::move(*next_state);
          last_terminal_request_id_ = 0;
          process_ = replacement;
          starting_ = true;
        }
      }
      if (cancelled_before_install) {
        terminate_noexcept(replacement);
        std::lock_guard lock(state_mutex_);
        starting_ = false;
        return false;
      }

      ReadyMessage replacement_ready;
      try {
        std::stop_callback session_handshake_stop(
            stop_source_.get_token(), [replacement] { terminate_noexcept(replacement); });
        std::stop_callback external_handshake_stop(
            external_stop, [replacement] { terminate_noexcept(replacement); });
        replacement_ready = await_ready(replacement, deadline);
      } catch (...) {
        last_start_failure = std::current_exception();
        terminate_noexcept(replacement);
        if (!replacement->tree_cleared()) {
          std::lock_guard lock(state_mutex_);
          starting_ = false;
          throw ProcessError("failed replacement process tree was not cleared");
        }
        const bool stopping = stop_source_.stop_requested() || external_stop.stop_requested();
        {
          std::lock_guard lock(state_mutex_);
          if (process_ == replacement) process_.reset();
          started_ = false;
          starting_ = true;
        }
        if (stopping) {
          std::lock_guard lock(state_mutex_);
          starting_ = false;
          return false;
        }
        old_engine = next_engine;
        continue;
      }

      bool cancelled = false;
      {
        std::lock_guard lock(state_mutex_);
        cancelled = stopped_ || process_ != replacement || stop_source_.stop_requested() ||
                    external_stop.stop_requested();
        starting_ = false;
        if (!cancelled) {
          started_ = true;
          startup_timings_ = replacement_ready.persistent_startup_timings;
        }
      }
      if (cancelled) {
        terminate_noexcept(replacement);
        std::lock_guard lock(state_mutex_);
        if (process_ == replacement) process_.reset();
        return false;
      }
      return true;
    }
  }

  void stop() noexcept {
    stop_source_.request_stop();
    std::shared_ptr<IpcChildProcess> child;
    {
      std::lock_guard lock(state_mutex_);
      stopped_ = true;
      started_ = false;
      child = std::move(process_);
    }
    terminate_noexcept(child);
  }

  std::string engine_instance_id() const {
    std::lock_guard lock(state_mutex_);
    return engine_instance_id_;
  }

  std::uint32_t restart_attempts() const {
    std::lock_guard lock(restart_mutex_);
    return restart_budget_.attempts();
  }

  bool search_in_flight() const {
    std::lock_guard lock(state_mutex_);
    return state_.has_in_flight_request();
  }

  std::optional<PersistentCudaStartupTimings> startup_timings() const {
    std::lock_guard lock(state_mutex_);
    return startup_timings_;
  }

  std::optional<PersistentCudaTeardownTimings> teardown_timings() const {
    std::lock_guard lock(state_mutex_);
    return teardown_timings_;
  }

 private:
  void require_running() const {
    if (stopped_ || !started_ || starting_ || shutting_down_ || !process_) {
      throw ProcessError("persistent engine session is not ready");
    }
  }

  bool is_retired_or_stale(const std::string& engine_id,
                           std::uint64_t request_id) const {
    if (retired_engine_ids_.contains(engine_id)) return true;
    if (engine_id != engine_instance_id_) {
      throw ProtocolError("engine response instance ID does not match the active child");
    }
    if (const auto* active = state_.active_request()) {
      if (request_id < active->request_id()) return true;
    } else if (request_id <= last_terminal_request_id_) {
      return true;
    }
    return false;
  }

  static ReadyMessage await_ready(const std::shared_ptr<IpcChildProcess>& child,
                                  Deadline deadline) {
    auto message = parse_engine_message(child->receive_frame(deadline));
    if (!std::holds_alternative<ReadyMessage>(message)) {
      throw ProtocolError("persistent engine did not complete the version handshake");
    }
    return std::get<ReadyMessage>(std::move(message));
  }

  static std::uint64_t elapsed_us(Clock::duration duration) noexcept {
    if (duration <= Clock::duration::zero()) return 0U;
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(duration).count());
  }

  bool wait_interruptibly(Deadline wake_at, std::stop_token external_stop) const {
    std::condition_variable_any condition;
    std::mutex mutex;
    std::unique_lock lock(mutex);
    std::stop_source combined_stop;
    std::stop_callback external_callback(external_stop, [&combined_stop] {
      combined_stop.request_stop();
    });
    std::stop_callback session_callback(stop_source_.get_token(), [&combined_stop] {
      combined_stop.request_stop();
    });
    (void)condition.wait_until(lock, combined_stop.get_token(), wake_at,
                               [] { return false; });
    return !combined_stop.stop_requested() && Clock::now() >= wake_at;
  }

  static void terminate_noexcept(
      const std::shared_ptr<IpcChildProcess>& child,
      std::chrono::milliseconds grace = std::chrono::milliseconds(100)) noexcept {
    if (!child) return;
    try {
      child->terminate_tree(grace);
    } catch (...) {
    }
  }

  PersistentEngineSessionConfig config_;
  mutable std::mutex state_mutex_;
  mutable std::mutex restart_mutex_;
  std::mutex send_mutex_;
  std::shared_ptr<IpcChildProcess> process_;
  std::string engine_instance_id_;
  OneInFlightSearch state_;
  BoundedRestartBudget restart_budget_;
  std::set<std::string> retired_engine_ids_;
  std::optional<PersistentCudaStartupTimings> startup_timings_;
  std::optional<PersistentCudaTeardownTimings> teardown_timings_;
  std::uint64_t last_terminal_request_id_ = 0;
  std::stop_source stop_source_;
  bool started_ = false;
  bool starting_ = false;
  bool shutting_down_ = false;
  bool stopped_ = false;
};

PersistentEngineSession::PersistentEngineSession(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

std::unique_ptr<PersistentEngineSession> PersistentEngineSession::launch(
    PersistentEngineSessionConfig config, Deadline deadline) {
  auto impl = std::make_unique<Impl>(std::move(config));
  impl->start(deadline);
  return std::unique_ptr<PersistentEngineSession>(
      new PersistentEngineSession(std::move(impl)));
}

PersistentEngineSession::~PersistentEngineSession() = default;

InFlightCompletion PersistentEngineSession::search(
    SearchRequest request, CurrentGenerations current_generations,
    Deadline deadline) {
  return impl_->search(std::move(request), std::move(current_generations), deadline);
}

std::uint64_t PersistentEngineSession::cancel(Deadline deadline) {
  return impl_->cancel(deadline);
}

std::optional<std::uint64_t> PersistentEngineSession::cancel_if_in_flight(
    Deadline deadline) {
  return impl_->cancel_if_in_flight(deadline);
}

void PersistentEngineSession::graceful_shutdown(
    Deadline deadline, std::chrono::milliseconds escalation_grace) {
  impl_->graceful_shutdown(deadline, escalation_grace);
}

bool PersistentEngineSession::restart_after_failure(
    Deadline deadline, std::stop_token external_stop) {
  return impl_->restart_after_failure(deadline, external_stop);
}

void PersistentEngineSession::stop() noexcept { impl_->stop(); }

std::string PersistentEngineSession::engine_instance_id() const {
  return impl_->engine_instance_id();
}

std::uint32_t PersistentEngineSession::restart_attempts() const {
  return impl_->restart_attempts();
}

bool PersistentEngineSession::search_in_flight() const {
  return impl_->search_in_flight();
}

std::optional<PersistentCudaStartupTimings>
PersistentEngineSession::startup_timings() const {
  return impl_->startup_timings();
}

std::optional<PersistentCudaTeardownTimings>
PersistentEngineSession::teardown_timings() const {
  return impl_->teardown_timings();
}

}  // namespace pepepow::cuda_engine_ipc
