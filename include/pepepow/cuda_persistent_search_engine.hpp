#pragma once

#include "pepepow/cuda_engine_ipc_session.hpp"
#include "pepepow/cuda_search_engine.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#if defined(PEPEPOW_RESEARCH_STOP_AWARE_WATCH)
#include <condition_variable>
#include <mutex>
#endif
#include <cstdint>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace pepepow {

// Opt-in persistent process adapter. One immutable request is in flight at a
// time; protocol candidates still pass a complete parent-side Core digest and
// target recheck before SearchResult::Found can be returned.
class PersistentCudaSearchEngine final : public ICudaSearchEngine {
 public:
  PersistentCudaSearchEngine(CpuWorkerPool& cpu,
                             CudaSearchProcessOptions options)
      : cpu_(cpu), options_(std::move(options)),
        engine_instance_id_(make_engine_instance_id()) {}

  ~PersistentCudaSearchEngine() override { shutdown_noexcept(); }

  PersistentCudaSearchEngine(const PersistentCudaSearchEngine&) = delete;
  PersistentCudaSearchEngine& operator=(const PersistentCudaSearchEngine&) = delete;

  SearchResult search(const CudaSearchWorkSnapshot& work,
                      SearchClock::time_point deadline,
                      const std::atomic_bool* cancel = nullptr,
                      std::string* diagnostic = nullptr,
                      CudaSearchProcessTimings* timings = nullptr) override {
    if (diagnostic) diagnostic->clear();
    if (timings) *timings = {};
    if (options_.engine.empty() || options_.cpu_oracle.empty() ||
        !valid_persistent_cuda_batch(options_.batch_size) ||
        options_.cancellation_grace.count() < 0 || work.nonce_count == 0U ||
        static_cast<std::uint64_t>(work.nonce_count) >
            (std::uint64_t{1} << 32) - work.nonce_start) {
      if (diagnostic) *diagnostic = "invalid persistent CUDA search request";
      return {SearchStatus::Invalid, std::nullopt};
    }
    if (cancel && cancel->load(std::memory_order_acquire))
      return {SearchStatus::Cancelled, std::nullopt};
    if (SearchClock::now() >= deadline)
      return {SearchStatus::Timeout, std::nullopt};

    const auto launch_started = SearchClock::now();
    try {
      ensure_session(deadline);
    } catch (const std::exception& error) {
      if (diagnostic) *diagnostic = std::string("persistent CUDA child launch failed: ") + error.what();
      reset_session();
      return {SearchStatus::Invalid, std::nullopt};
    }
    if (timings) timings->cuda_child_startup_us = elapsed_us(
        SearchClock::now() - launch_started);
    if (timings && !startup_telemetry_reported_) {
      timings->persistent_startup_timings = session_->startup_timings();
      startup_telemetry_reported_ = true;
    }

    std::array<std::uint8_t, 80> header{};
    std::array<std::uint8_t, 32> target{};
    std::copy(work.header.begin(), work.header.end(), header.begin());
    std::copy(work.target_le.begin(), work.target_le.end(), target.begin());
    std::string job_id = work.job_id.empty()
        ? "job-" + std::to_string(work.connection_generation) + "-" +
              std::to_string(work.job_generation)
        : work.job_id;

    try {
      if (next_request_id_ == 0U) throw cuda_engine_ipc::ProtocolError(
          "persistent CUDA request ID exhausted");
      cuda_engine_ipc::ImmutableWorkSnapshot immutable_work(
          std::move(job_id), work.connection_generation, work.job_generation,
          header, target, work.nonce_start, work.nonce_count);
      cuda_engine_ipc::SearchRequest request(
          engine_instance_id_, next_request_id_++, std::move(immutable_work));

      std::atomic_bool completed{false};
      std::atomic_bool cancellation_watch_stopped_session{false};
      std::jthread cancellation_watch([&](std::stop_token stop) {
#if defined(PEPEPOW_RESEARCH_STOP_AWARE_WATCH)
        // Research-only: stop wakes the wait immediately. External cancellation
        // and deadlines retain the same polling interval.
        std::mutex wait_mutex;
        std::condition_variable_any wake;
#endif
        while (!stop.stop_requested() &&
               !completed.load(std::memory_order_acquire)) {
          const bool requested = cancel && cancel->load(std::memory_order_acquire);
          const bool expired = SearchClock::now() >= deadline;
          if ((requested || expired) && session_ && session_->search_in_flight()) {
            try {
              // The request can retire after search_in_flight() but before
              // cancellation acquires the session state lock. Treat that as
              // an already-completed request; do not stop a healthy child.
              (void)session_->cancel_if_in_flight(
                  cuda_engine_ipc::PersistentEngineSession::Clock::now() +
                  options_.cancellation_grace);
            } catch (...) {
              if (session_) {
                session_->stop();
                cancellation_watch_stopped_session.store(
                    true, std::memory_order_release);
              }
            }
            return;
          }
#if defined(PEPEPOW_RESEARCH_STOP_AWARE_WATCH)
          std::unique_lock lock(wait_mutex);
          wake.wait_for(lock, stop, std::chrono::milliseconds(2), [] { return false; });
#else
          std::this_thread::sleep_for(std::chrono::milliseconds(2));
#endif
        }
      });

      const auto wait_started = SearchClock::now();
      auto completion = session_->search(
          std::move(request),
          [connection = work.current_connection_generation,
           job = work.current_job_generation,
           initial_connection = work.connection_generation,
           initial_job = work.job_generation] {
            return cuda_engine_ipc::GenerationSnapshot{
                connection ? connection->load(std::memory_order_acquire)
                           : initial_connection,
                job ? job->load(std::memory_order_acquire) : initial_job};
          },
          cancellation_deadline(deadline, options_.cancellation_grace));
      completed.store(true, std::memory_order_release);
      cancellation_watch.request_stop();
      if (timings) timings->cuda_child_wait_us = elapsed_us(
          SearchClock::now() - wait_started);
      // request_stop() only signals the watcher; it does not synchronize its
      // access to session_. Join before any completion branch can reset it.
      if (cancellation_watch.joinable()) cancellation_watch.join();
      if (cancellation_watch_stopped_session.load(std::memory_order_acquire)) {
        reset_session();
        if (cancel && cancel->load(std::memory_order_acquire))
          return {SearchStatus::Cancelled, std::nullopt};
        if (SearchClock::now() >= deadline)
          return {SearchStatus::Timeout, std::nullopt};
        return {SearchStatus::Invalid, std::nullopt};
      }
      if (timings) {
        timings->persistent_request_timings = completion.persistent_timings;
        timings->persistent_ipc_timings = completion.persistent_ipc_timings;
        if (completion.persistent_timings) {
          const auto& measured = *completion.persistent_timings;
          timings->engine_timings_available = true;
          timings->job_prepare_us = measured.job_prepare_wall_us;
          timings->gpu_kernel_us = measured.gpu_kernel_cuda_event_us;
          timings->host_to_device_us = measured.host_to_device_wall_us;
          timings->device_to_host_us = measured.device_to_host_wall_us;
          timings->cpu_candidate_recheck_us =
              measured.helper_cpu_candidate_recheck_wall_us;
        }
      }

      if (completion.kind == cuda_engine_ipc::CompletionKind::Cancelled ||
          completion.kind == cuda_engine_ipc::CompletionKind::CancelledResultDiscarded ||
          completion.kind == cuda_engine_ipc::CompletionKind::StaleDiscarded) {
        return {cancel && cancel->load(std::memory_order_acquire)
                    ? SearchStatus::Cancelled
                    : SearchClock::now() >= deadline ? SearchStatus::Timeout
                                                     : SearchStatus::Cancelled,
                std::nullopt, static_cast<std::uint32_t>(completion.processed_nonce_count)};
      }
      if (completion.kind == cuda_engine_ipc::CompletionKind::EngineError) {
        if (diagnostic) *diagnostic = "persistent CUDA child returned an engine error";
        reset_session();
        return {SearchStatus::Invalid, std::nullopt};
      }
      if (completion.processed_nonce_count > work.nonce_count ||
          completion.processed_nonce_count > UINT32_MAX) {
        if (diagnostic) *diagnostic = "persistent CUDA child exceeded its nonce range";
        reset_session();
        return {SearchStatus::Invalid, std::nullopt};
      }
      const auto processed = static_cast<std::uint32_t>(completion.processed_nonce_count);
      if (completion.candidates.empty()) {
        if (processed != work.nonce_count) {
          if (diagnostic) *diagnostic = "persistent CUDA child returned incomplete nonce coverage";
          reset_session();
          return {SearchStatus::Invalid, std::nullopt, processed};
        }
        return {SearchStatus::Exhausted, std::nullopt, processed};
      }

      const auto parent_recheck_started = SearchClock::now();
      const auto generation_current = [&work] {
        return (!work.current_connection_generation ||
                work.current_connection_generation->load(std::memory_order_acquire) ==
                    work.connection_generation) &&
               (!work.current_job_generation ||
                work.current_job_generation->load(std::memory_order_acquire) == work.job_generation);
      };
      std::optional<SearchResult> verified_result;
      for (const auto& candidate : completion.candidates) {
        if (!generation_current() || (cancel && cancel->load(std::memory_order_acquire)))
          return {SearchStatus::Cancelled, std::nullopt, processed};
        if (SearchClock::now() >= deadline)
          return {SearchStatus::Timeout, std::nullopt, processed};
        const auto verified = cpu_.search(
            work.header, work.target_le, candidate.nonce, 1U, deadline, cancel);
        if (verified.status != SearchStatus::Found || !verified.candidate ||
            verified.candidate->digest != candidate.digest) {
          if (diagnostic) *diagnostic =
              "pinned-Core parent full-digest recheck rejected persistent CUDA candidate";
          reset_session();
          return {verified.status == SearchStatus::Cancelled ? SearchStatus::Cancelled :
                      verified.status == SearchStatus::Timeout ? SearchStatus::Timeout :
                                                                 SearchStatus::Invalid,
                  std::nullopt, processed};
        }
        if (!verified_result) verified_result = verified;
      }
      if (timings) timings->parent_cpu_candidate_recheck_us = elapsed_us(
          SearchClock::now() - parent_recheck_started);
      if (!generation_current() || (cancel && cancel->load(std::memory_order_acquire)))
        return {SearchStatus::Cancelled, std::nullopt, processed};
      if (SearchClock::now() >= deadline)
        return {SearchStatus::Timeout, std::nullopt, processed};
      if (!verified_result || !verified_result->candidate) {
        if (diagnostic) *diagnostic = "persistent CUDA candidate list was empty after recheck";
        reset_session();
        return {SearchStatus::Invalid, std::nullopt, processed};
      }
      verified_result->hashes = processed;
      return *verified_result;
    } catch (const std::exception& error) {
      if (diagnostic) *diagnostic = std::string("persistent CUDA IPC failed: ") + error.what();
      reset_session();
      return {cancel && cancel->load(std::memory_order_acquire)
                  ? SearchStatus::Cancelled
                  : SearchClock::now() >= deadline ? SearchStatus::Timeout
                                                   : SearchStatus::Invalid,
              std::nullopt};
    }
  }

  std::string_view engine_kind() const noexcept override {
    return "cuda-persistent-process";
  }

  std::optional<cuda_engine_ipc::PersistentCudaTeardownTimings>
  shutdown_with_timings() noexcept {
    if (!session_) return std::nullopt;
    if (session_->search_in_flight()) {
      reset_session();
      return std::nullopt;
    }
    try {
      session_->graceful_shutdown(
          cuda_engine_ipc::PersistentEngineSession::Clock::now() +
              std::chrono::seconds(3), std::chrono::milliseconds(250));
      const auto timings = session_->teardown_timings();
      session_.reset();
      startup_telemetry_reported_ = false;
      return timings;
    } catch (...) {
      reset_session();
      return std::nullopt;
    }
  }

 private:
  static SearchClock::time_point cancellation_deadline(
      SearchClock::time_point deadline,
      std::chrono::milliseconds grace) noexcept {
    const auto remaining = SearchClock::time_point::max() - deadline;
    if (std::chrono::duration_cast<std::chrono::milliseconds>(remaining) <= grace)
      return SearchClock::time_point::max();
    return deadline + std::chrono::duration_cast<SearchClock::duration>(grace);
  }

  static std::uint64_t elapsed_us(SearchClock::duration duration) noexcept {
    if (duration <= SearchClock::duration::zero()) return 0U;
    return static_cast<std::uint64_t>(std::chrono::duration_cast<
        std::chrono::microseconds>(duration).count());
  }

  static std::string make_engine_instance_id() {
    static std::atomic<std::uint64_t> sequence{0U};
    return "pepepow-cuda-" + std::to_string(
        SearchClock::now().time_since_epoch().count()) + "-" +
        std::to_string(sequence.fetch_add(1U, std::memory_order_relaxed));
  }

  void ensure_session(SearchClock::time_point deadline) {
    if (session_) return;
    if (SearchClock::now() >= deadline)
      throw cuda_engine_ipc::ProcessTimeout("persistent child launch deadline expired");
    cuda_engine_ipc::PersistentEngineSessionConfig config;
    config.engine_instance_id = engine_instance_id_;
    config.child_process.executable = options_.engine;
    config.child_process.arguments = options_.engine_prefix_arguments;
    config.child_process.arguments.insert(config.child_process.arguments.end(), {
        "--persistent-stdio", "--batch-size", std::to_string(options_.batch_size),
        "--cpu-oracle", detail::path_argument(options_.cpu_oracle),
        "--timing-telemetry"});
#ifndef _WIN32
    config.child_process.process_guard_executable = options_.process_guard_executable;
#endif
    const auto startup_deadline = (std::min)(deadline,
        SearchClock::now() + std::chrono::seconds(5));
    session_ = cuda_engine_ipc::PersistentEngineSession::launch(
        std::move(config), startup_deadline);
  }

  void reset_session() noexcept {
    if (session_) session_->stop();
    session_.reset();
    startup_telemetry_reported_ = false;
  }

  void shutdown_noexcept() noexcept {
    (void)shutdown_with_timings();
  }

  CpuWorkerPool& cpu_;
  CudaSearchProcessOptions options_;
  std::string engine_instance_id_;
  std::unique_ptr<cuda_engine_ipc::PersistentEngineSession> session_;
  std::uint64_t next_request_id_ = 1U;
  bool startup_telemetry_reported_ = false;
};

}  // namespace pepepow
