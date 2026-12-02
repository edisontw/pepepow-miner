#pragma once

#include "pepepow/cuda_engine_ipc_process.hpp"
#include "pepepow/cuda_engine_ipc_protocol.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

namespace pepepow::cuda_engine_ipc {

struct GenerationSnapshot final {
  std::uint64_t connection_generation = 0;
  std::uint64_t job_generation = 0;
};

struct PersistentEngineSessionConfig final {
  ChildProcessConfig child_process;
  std::string engine_instance_id;
  std::uint32_t maximum_restarts = 3;
  std::chrono::milliseconds initial_restart_delay{100};
  std::chrono::milliseconds maximum_restart_delay{2'000};
};

// Couples the OS child owner with the versioned message protocol. Search
// completions marked ReadyForCpuRecheck still require the parent-side full
// digest verification before any candidate can be submitted.
class PersistentEngineSession final {
 public:
  using Clock = IpcChildProcess::Clock;
  using Deadline = IpcChildProcess::Deadline;
  using CurrentGenerations = std::function<GenerationSnapshot()>;

  static std::unique_ptr<PersistentEngineSession> launch(
      PersistentEngineSessionConfig config, Deadline deadline);
  ~PersistentEngineSession();

  PersistentEngineSession(const PersistentEngineSession&) = delete;
  PersistentEngineSession& operator=(const PersistentEngineSession&) = delete;
  PersistentEngineSession(PersistentEngineSession&&) = delete;
  PersistentEngineSession& operator=(PersistentEngineSession&&) = delete;

  InFlightCompletion search(SearchRequest request,
                            CurrentGenerations current_generations,
                            Deadline deadline);
  std::uint64_t cancel(Deadline deadline);
  std::optional<std::uint64_t> cancel_if_in_flight(Deadline deadline);
  void graceful_shutdown(Deadline deadline,
                        std::chrono::milliseconds escalation_grace);

  // Call after a search/transport failure. The old child tree must be cleared
  // before the interruptible, bounded backoff and replacement handshake.
  bool restart_after_failure(Deadline deadline,
                            std::stop_token external_stop = {});
  void stop() noexcept;

  std::string engine_instance_id() const;
  std::uint32_t restart_attempts() const;
  bool search_in_flight() const;
  std::optional<PersistentCudaStartupTimings> startup_timings() const;
  std::optional<PersistentCudaTeardownTimings> teardown_timings() const;

 private:
  class Impl;
  explicit PersistentEngineSession(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace pepepow::cuda_engine_ipc
