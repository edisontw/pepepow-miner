#pragma once

#include "pepepow/cuda_engine_ipc_supervisor_support.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace pepepow::cuda_engine_ipc {

class ProcessError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

class ProcessTimeout final : public ProcessError {
 public:
  using ProcessError::ProcessError;
};

struct ChildProcessConfig final {
  std::filesystem::path executable;
  std::vector<std::string> arguments;
#ifndef _WIN32
  // Linux launchers require the small guard executable in the runtime bundle.
  // It owns the process group and reacts to unexpected parent exit.
  std::filesystem::path process_guard_executable;
#endif
  std::size_t stderr_capacity_bytes = kMaxCapturedStderrBytes;
  std::size_t max_queued_output_frames = 32;
  std::size_t max_pipe_write_chunk_bytes = 4096;
};

// Owns one persistent child and its process tree. stdout frames and stderr
// diagnostics are drained on independent reader threads; stdin writes are
// serialized on a bounded writer queue. All deadlines use steady_clock.
class IpcChildProcess final {
 public:
  using Clock = std::chrono::steady_clock;
  using Deadline = Clock::time_point;

  static std::unique_ptr<IpcChildProcess> launch(ChildProcessConfig config);
  ~IpcChildProcess();

  IpcChildProcess(const IpcChildProcess&) = delete;
  IpcChildProcess& operator=(const IpcChildProcess&) = delete;
  IpcChildProcess(IpcChildProcess&&) = delete;
  IpcChildProcess& operator=(IpcChildProcess&&) = delete;

  void send_frame(std::string body, Deadline deadline);
  std::string receive_frame(Deadline deadline);
  bool wait_for_exit(Deadline deadline, int& exit_code);
  void close_input(Deadline deadline);

  // Sends a protocol shutdown request, checks the exact acknowledgement,
  // closes stdin, waits for exit code 0, then verifies and closes the process
  // tree. Any failure escalates to forced tree termination before returning.
  void graceful_shutdown(std::string shutdown_frame,
                         std::string expected_ack,
                         Deadline deadline,
                         std::chrono::milliseconds escalation_grace);

  // Returns only after the OS process-tree container is empty. It sends TERM
  // first on POSIX and escalates to KILL after grace; Windows uses a kill-on-
  // close Job Object and explicit job termination.
  void terminate_tree(std::chrono::milliseconds grace);

  std::string stderr_snapshot() const;
  std::uint64_t dropped_stderr_bytes() const;
  std::uint64_t child_process_id() const noexcept;
  bool tree_cleared() const noexcept;

 private:
  class Impl;
  explicit IpcChildProcess(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace pepepow::cuda_engine_ipc
