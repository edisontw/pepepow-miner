#include "pepepow/cuda_engine_ipc_process.hpp"

#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <fstream>
#include <unistd.h>
#endif

namespace {

using namespace pepepow::cuda_engine_ipc;
using namespace std::chrono_literals;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

IpcChildProcess::Deadline after(std::chrono::milliseconds duration) {
  return IpcChildProcess::Clock::now() + duration;
}

#ifdef __linux__
class ScopedClosedStdin final {
 public:
  ScopedClosedStdin() {
    saved_ = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    if (saved_ < 0 && errno != EBADF) {
      throw std::runtime_error("could not preserve stdin for descriptor collision test");
    }
    (void)close(STDIN_FILENO);
  }
  ~ScopedClosedStdin() {
    if (saved_ >= 0) {
      (void)dup2(saved_, STDIN_FILENO);
      (void)close(saved_);
    }
  }

  ScopedClosedStdin(const ScopedClosedStdin&) = delete;
  ScopedClosedStdin& operator=(const ScopedClosedStdin&) = delete;

 private:
  int saved_ = -1;
};

bool process_is_running(pid_t process_id) {
  std::ifstream input("/proc/" + std::to_string(process_id) + "/stat");
  std::string stat;
  if (!std::getline(input, stat)) return false;
  const auto closing_name = stat.rfind(')');
  if (closing_name == std::string::npos || closing_name + 2 >= stat.size()) return true;
  const char state = stat[closing_name + 2];
  return state != 'Z' && state != 'X';
}
#endif

ChildProcessConfig config_for(const std::string& child, const std::string& guard,
                              std::vector<std::string> arguments = {},
                              std::size_t write_chunk = 4096) {
  ChildProcessConfig config;
  config.executable = child;
  config.arguments = std::move(arguments);
  config.max_pipe_write_chunk_bytes = write_chunk;
#ifndef _WIN32
  config.process_guard_executable = guard;
#else
  (void)guard;
#endif
  return config;
}

void test_persistent_requests_and_normal_shutdown(const std::string& child,
                                                 const std::string& guard) {
  auto process = IpcChildProcess::launch(config_for(child, guard));
  for (const auto* request : {"request-one", "request-two", "request-three"}) {
    process->send_frame(request, after(2s));
    require(process->receive_frame(after(2s)) == request,
            "persistent child did not preserve request/response framing");
  }
  process->graceful_shutdown(
      "{\"protocol_version\":1,\"type\":\"shutdown\"}",
      "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}",
      after(3s), 100ms);
  require(process->tree_cleared(), "normal shutdown did not clear the process tree");
}

void test_launcher_thread_exit_does_not_kill_child(const std::string& child,
                                                   const std::string& guard) {
  std::unique_ptr<IpcChildProcess> process;
  std::exception_ptr launch_error;
  std::thread launcher([&] {
    try {
      process = IpcChildProcess::launch(config_for(child, guard));
    } catch (...) {
      launch_error = std::current_exception();
    }
  });
  launcher.join();
  if (launch_error) std::rethrow_exception(launch_error);
  require(static_cast<bool>(process), "worker thread did not return child ownership");

  // On Linux, PR_SET_PDEATHSIG is tied to the creating thread. Keep the worker
  // gone while proving the process owner can still exchange frames.
  std::this_thread::sleep_for(100ms);
  process->send_frame("owned-after-launcher-exit", after(2s));
  require(process->receive_frame(after(2s)) == "owned-after-launcher-exit",
          "launcher thread exit incorrectly terminated the owned child");
  process->graceful_shutdown(
      "{\"protocol_version\":1,\"type\":\"shutdown\"}",
      "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}",
      after(3s), 100ms);
}

#ifdef __linux__
void test_closed_stdin_does_not_clobber_child_pipes(const std::string& child,
                                                    const std::string& guard) {
  std::unique_ptr<IpcChildProcess> process;
  {
    ScopedClosedStdin closed_stdin;
    process = IpcChildProcess::launch(config_for(child, guard));
  }
  process->send_frame("standard-descriptor-collision", after(2s));
  require(process->receive_frame(after(2s)) == "standard-descriptor-collision",
          "closed parent stdin clobbered the child's remapped standard descriptors");
  process->graceful_shutdown(
      "{\"protocol_version\":1,\"type\":\"shutdown\"}",
      "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}",
      after(3s), 100ms);
}

void test_guard_exit_does_not_skip_descendant_cleanup(const std::string& child,
                                                     const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--grandchild", "--ignore-shutdown"}));
  for (int attempt = 0; attempt < 200; ++attempt) {
    if (process->stderr_snapshot().find("grandchild_pid=") != std::string::npos) break;
    std::this_thread::sleep_for(5ms);
  }
  const auto diagnostics = process->stderr_snapshot();
  const auto marker = diagnostics.find("grandchild_pid=");
  require(marker != std::string::npos, "fake engine did not start its test grandchild");
  const auto grandchild = static_cast<pid_t>(
      std::stol(diagnostics.substr(marker + std::string("grandchild_pid=").size())));

  require(kill(static_cast<pid_t>(process->child_process_id()), SIGKILL) == 0,
          "could not terminate only the process guard in the fault-injection test");
  int exit_code = -1;
  require(process->wait_for_exit(after(2s), exit_code),
          "parent did not observe the process guard exit");
  process->terminate_tree(50ms);
  require(process->tree_cleared(),
          "guard exit caused process-tree cleanup to be skipped");
  for (int attempt = 0; attempt < 200 && process_is_running(grandchild); ++attempt) {
    std::this_thread::sleep_for(5ms);
  }
  require(!process_is_running(grandchild),
          "descendant remained active after cleanup of an independently killed guard");
}
#endif

void test_partial_frame_io(const std::string& child, const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--partial"}, 1));
  const std::string request = "partial-frame-payload";
  process->send_frame(request, after(2s));
  require(process->receive_frame(after(2s)) == request,
          "partial child writes were not reassembled into one frame");
  process->graceful_shutdown(
      "{\"protocol_version\":1,\"type\":\"shutdown\"}",
      "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}",
      after(3s), 100ms);
}

void test_cancel_during_search_and_late_terminal(const std::string& child,
                                                const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--cancel-race"}));
  process->send_frame("search:41", after(2s));
  process->send_frame("cancel:41", after(2s));
  require(process->receive_frame(after(2s)) == "cancel_ack:41",
          "cancel acknowledgement was not delivered during active search");
  require(process->receive_frame(after(2s)) == "late_result:41",
          "late terminal response was lost instead of being delivered for fencing");
  process->graceful_shutdown(
      "{\"protocol_version\":1,\"type\":\"shutdown\"}",
      "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}",
      after(3s), 100ms);
}

void test_bounded_stderr_flood(const std::string& child, const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--stderr-flood", "262144"}));
  process->send_frame("after-flood", after(2s));
  require(process->receive_frame(after(3s)) == "after-flood",
          "stderr flood blocked stdout/IPC progress");
  const auto diagnostics = process->stderr_snapshot();
  require(diagnostics.size() <= kMaxCapturedStderrBytes,
          "child stderr exceeded the fixed diagnostic bound");
  require(process->dropped_stderr_bytes() > 0,
          "stderr flood was not recorded as truncated diagnostics");
  process->graceful_shutdown(
      "{\"protocol_version\":1,\"type\":\"shutdown\"}",
      "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}",
      after(3s), 100ms);
}

void test_stdout_queue_memory_bound(const std::string& child,
                                   const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--burst"}));
  process->send_frame("burst", after(2s));
  std::this_thread::sleep_for(100ms);
  bool failed_closed = false;
  try {
    (void)process->receive_frame(after(2s));
  } catch (const ProcessError&) {
    failed_closed = true;
  }
  require(failed_closed,
          "oversized queued stdout was not failed closed after the byte bound");
  process->terminate_tree(100ms);
}

void test_child_crash_is_not_empty_success(const std::string& child,
                                           const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--crash"}));
  try {
    process->send_frame("search-request", after(2s));
  } catch (const ProcessError&) {
  }
  bool failed = false;
  try {
    (void)process->receive_frame(after(2s));
  } catch (const ProcessError&) {
    failed = true;
  }
  require(failed, "child crash was incorrectly represented as a successful empty result");
  int exit_code = -1;
  require(process->wait_for_exit(after(2s), exit_code),
          "process guard did not report child crash completion");
  require(exit_code == 23, "process guard did not preserve the fake engine exit code");
  process->terminate_tree(100ms);
}

void test_broken_stdin_pipe_is_reported(const std::string& child,
                                        const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--broken-pipe"}));
  for (int attempt = 0; attempt < 200; ++attempt) {
    if (process->stderr_snapshot().find("stdin closed") != std::string::npos) break;
    std::this_thread::sleep_for(5ms);
  }
  require(process->stderr_snapshot().find("stdin closed") != std::string::npos,
          "fake child did not close its input pipe");
  bool send_failed = false;
  try {
    process->send_frame("must-fail", after(2s));
  } catch (const ProcessError&) {
    send_failed = true;
  }
  require(send_failed, "broken child stdin was reported as a successful send");
  bool receive_failed = false;
  try {
    (void)process->receive_frame(after(2s));
  } catch (const ProcessError&) {
    receive_failed = true;
  }
  require(receive_failed, "broken pipe failure was converted to an empty result");
  process->terminate_tree(100ms);
}

void test_truncated_frame_is_transport_failure(const std::string& child,
                                               const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--truncate"}));
  bool failed = false;
  try {
    (void)process->receive_frame(after(2s));
  } catch (const ProcessError&) {
    failed = true;
  }
  require(failed, "truncated frame was accepted as an empty successful response");
  int exit_code = -1;
  require(process->wait_for_exit(after(2s), exit_code),
          "truncated-frame child did not exit");
  process->terminate_tree(100ms);
}

void test_forced_cleanup_and_grandchild(const std::string& child,
                                        const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--grandchild", "--ignore-shutdown"}));
  for (int attempt = 0; attempt < 200; ++attempt) {
    const auto diagnostics = process->stderr_snapshot();
    if (diagnostics.find("grandchild_pid=") != std::string::npos) break;
    std::this_thread::sleep_for(5ms);
  }
  require(process->stderr_snapshot().find("grandchild_pid=") != std::string::npos,
          "fake engine did not start its test grandchild");
  process->terminate_tree(100ms);
  require(process->tree_cleared(), "forced termination did not confirm a cleared tree");
}

void test_graceful_timeout_escalates(const std::string& child,
                                     const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--ignore-shutdown"}));
  bool failed = false;
  try {
    process->graceful_shutdown(
        "{\"protocol_version\":1,\"type\":\"shutdown\"}",
        "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}",
        after(200ms), 100ms);
  } catch (const ProcessError&) {
    failed = true;
  }
  require(failed, "unresponsive child unexpectedly completed graceful shutdown");
  require(process->tree_cleared(), "shutdown timeout did not escalate to tree termination");
}

int parent_crash_probe(const std::string& child, const std::string& guard) {
  auto process = IpcChildProcess::launch(
      config_for(child, guard, {"--grandchild"}));
  for (int attempt = 0; attempt < 200; ++attempt) {
    if (process->stderr_snapshot().find("grandchild_pid=") != std::string::npos) break;
    std::this_thread::sleep_for(5ms);
  }
  const auto diagnostics = process->stderr_snapshot();
  const auto grandchild = diagnostics.find("grandchild_pid=");
  if (grandchild == std::string::npos) return 2;
  std::cout << "guard_pid=" << process->child_process_id() << '\n';
  std::cout << diagnostics.substr(diagnostics.find("engine_pid=")) << std::flush;
  std::_Exit(0);  // Intentionally bypasses IpcChildProcess cleanup.
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 4 && std::string(argv[1]) == "--crash-parent-probe") {
      return parent_crash_probe(argv[2], argv[3]);
    }
    if (argc < 2 || argc > 3) {
      throw std::runtime_error("usage: test_cuda_engine_ipc_process CHILD [GUARD]");
    }
    const std::string child = argv[1];
    const std::string guard = argc > 2 ? argv[2] : std::string{};
    test_launcher_thread_exit_does_not_kill_child(child, guard);
#ifdef __linux__
    test_closed_stdin_does_not_clobber_child_pipes(child, guard);
    test_guard_exit_does_not_skip_descendant_cleanup(child, guard);
#endif
    test_persistent_requests_and_normal_shutdown(child, guard);
    test_partial_frame_io(child, guard);
    test_cancel_during_search_and_late_terminal(child, guard);
    test_bounded_stderr_flood(child, guard);
    test_stdout_queue_memory_bound(child, guard);
    test_child_crash_is_not_empty_success(child, guard);
    test_broken_stdin_pipe_is_reported(child, guard);
    test_truncated_frame_is_transport_failure(child, guard);
    test_forced_cleanup_and_grandchild(child, guard);
    test_graceful_timeout_escalates(child, guard);
    for (int attempt = 0; attempt < 5; ++attempt) {
      auto process = IpcChildProcess::launch(config_for(child, guard));
      process->send_frame("repeat-start-stop", after(2s));
      require(process->receive_frame(after(2s)) == "repeat-start-stop",
              "repeated start/stop child failed its loopback exchange");
      process->terminate_tree(50ms);
    }
    std::cout << "C++ persistent process supervisor contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "C++ persistent process supervisor contract failed: "
              << error.what() << '\n';
    return 1;
  }
}
