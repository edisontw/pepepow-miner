#include "pepepow/cuda_engine_ipc_session.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace {

using namespace pepepow::cuda_engine_ipc;
using namespace std::chrono_literals;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

PersistentEngineSession::Deadline after(std::chrono::milliseconds delay) {
  return PersistentEngineSession::Clock::now() + delay;
}

PersistentEngineSessionConfig config_for(const std::string& engine,
                                         const std::string& guard,
                                         std::vector<std::string> arguments = {},
                                         std::uint32_t maximum_restarts = 3,
                                         std::chrono::milliseconds initial_delay = 1ms,
                                         std::chrono::milliseconds maximum_delay = 10ms) {
  PersistentEngineSessionConfig config;
  config.child_process.executable = engine;
  config.child_process.arguments = std::move(arguments);
#ifndef _WIN32
  config.child_process.process_guard_executable = guard;
#else
  (void)guard;
#endif
  config.engine_instance_id = "test-engine";
  config.maximum_restarts = maximum_restarts;
  config.initial_restart_delay = initial_delay;
  config.maximum_restart_delay = maximum_delay;
  return config;
}

SearchRequest make_request(const std::string& engine_id, std::uint64_t request_id,
                           std::uint64_t connection = 7,
                           std::uint64_t job_generation = 11) {
  std::array<std::uint8_t, 80> header{};
  std::array<std::uint8_t, 32> target{};
  target.fill(0xff);
  ImmutableWorkSnapshot work("job-session", connection, job_generation,
                             header, target, 100, 8);
  return SearchRequest(engine_id, request_id, std::move(work));
}

GenerationSnapshot current(std::uint64_t connection = 7,
                           std::uint64_t job_generation = 11) {
  return GenerationSnapshot{connection, job_generation};
}

void wait_for_search(PersistentEngineSession& session) {
  for (int attempt = 0; attempt < 400; ++attempt) {
    if (session.search_in_flight()) return;
    std::this_thread::sleep_for(5ms);
  }
  throw std::runtime_error("search did not become in flight");
}

std::uint64_t read_process_id(const std::filesystem::path& path) {
  for (int attempt = 0; attempt < 200; ++attempt) {
    std::ifstream input(path);
    std::uint64_t process_id = 0;
    if (input >> process_id && process_id != 0) return process_id;
    std::this_thread::sleep_for(5ms);
  }
  throw std::runtime_error("fake engine did not record its PID after shutdown request");
}

bool process_is_running(std::uint64_t process_id) {
#ifdef _WIN32
  if (process_id > std::numeric_limits<DWORD>::max()) {
    throw std::runtime_error("fake engine PID does not fit the Windows process ID type");
  }
  HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(process_id));
  if (process == nullptr) {
    const DWORD error = GetLastError();
    if (error == ERROR_INVALID_PARAMETER) return false;
    throw std::runtime_error("could not inspect fake engine process after shutdown");
  }
  const DWORD state = WaitForSingleObject(process, 0);
  (void)CloseHandle(process);
  if (state == WAIT_OBJECT_0) return false;
  if (state == WAIT_TIMEOUT) return true;
  throw std::runtime_error("could not wait on fake engine process after shutdown");
#else
  if (process_id > static_cast<std::uint64_t>(std::numeric_limits<pid_t>::max())) {
    throw std::runtime_error("fake engine PID does not fit the POSIX process ID type");
  }
  errno = 0;
  if (kill(static_cast<pid_t>(process_id), 0) == 0) return true;
  if (errno == ESRCH) return false;
  if (errno == EPERM) return true;
  throw std::runtime_error("could not inspect fake engine process after shutdown");
#endif
}

void test_ready_handshake_search_staleness_and_shutdown(const std::string& engine,
                                                        const std::string& guard) {
  auto session = PersistentEngineSession::launch(config_for(engine, guard), after(3s));
  const auto startup = session->startup_timings();
  require(startup && startup->device_discovery_wall_us == 11 &&
              startup->context_init_wall_us == 12 &&
              startup->device_buffer_allocation_wall_us == 13 &&
              startup->event_creation_wall_us == 14,
          "ready handshake lost persistent startup timings");
  auto first = session->search(make_request(session->engine_instance_id(), 1),
                               [] { return current(); }, after(3s));
  require(first.kind == CompletionKind::ReadyForCpuRecheck &&
              first.processed_nonce_count == 8 && first.candidates.empty(),
          "valid completed search did not remain pending parent CPU recheck");
  require(first.persistent_timings &&
              first.persistent_timings->gpu_kernel_cuda_event_us == 23 &&
              first.persistent_timings->helper_verified_candidate_count == 0 &&
              first.persistent_ipc_timings &&
              first.persistent_ipc_timings->request_frame_send_wall_us <= 1'000'000 &&
              first.persistent_ipc_timings->response_decode_wall_us > 0,
          "search completion lost child or parent-observed timing boundaries");

  auto stale = session->search(make_request(session->engine_instance_id(), 2),
                               [] { return current(8, 11); }, after(3s));
  require(stale.kind == CompletionKind::StaleDiscarded,
          "old generation search result was not discarded");
  session->graceful_shutdown(after(3s), 100ms);
  const auto teardown = session->teardown_timings();
  require(teardown && teardown->device_buffer_cleanup_wall_us == 31 &&
              teardown->cuda_event_cleanup_wall_us == 32,
          "shutdown acknowledgement lost persistent CUDA teardown timings");
  bool stopped_session_rejected_search = false;
  try {
    (void)session->search(make_request(session->engine_instance_id(), 3),
                          [] { return current(); }, after(1s));
  } catch (const ProcessError&) {
    stopped_session_rejected_search = true;
  }
  require(stopped_session_rejected_search,
          "search was accepted after graceful session shutdown");
}

void test_shutdown_timeout_escalates_and_retires_session(
    const std::string& engine, const std::string& guard) {
  const auto pid_file = std::filesystem::temp_directory_path() /
      ("pepepow-ipc-shutdown-timeout-" +
       std::to_string(PersistentEngineSession::Clock::now().time_since_epoch().count()) +
       ".pid");
  std::filesystem::remove(pid_file);
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard,
                 {"--withhold-shutdown-ack", "--shutdown-pid-file", pid_file.string()}),
      after(3s));

  const auto shutdown_started = PersistentEngineSession::Clock::now();
  bool timed_out = false;
  try {
    session->graceful_shutdown(after(250ms), 100ms);
  } catch (const ProcessTimeout&) {
    timed_out = true;
  }
  const auto elapsed = PersistentEngineSession::Clock::now() - shutdown_started;
  const auto child_pid = read_process_id(pid_file);
  std::filesystem::remove(pid_file);
  require(timed_out,
          "withheld shutdown acknowledgement did not surface the bounded deadline timeout");
  require(elapsed >= 150ms && elapsed < 6s,
          "shutdown timeout escalation did not complete within its bounded window");

  bool child_reaped = false;
  for (int attempt = 0; attempt < 200; ++attempt) {
    if (!process_is_running(child_pid)) {
      child_reaped = true;
      break;
    }
    std::this_thread::sleep_for(5ms);
  }
  require(child_reaped, "shutdown timeout escalation left the fake engine process running");
  require(!session->restart_after_failure(after(1s)),
          "timed-out shutdown allowed the retired session to launch a replacement");

  bool retired_session_rejected_search = false;
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(1s));
  } catch (const ProcessError&) {
    retired_session_rejected_search = true;
  }
  require(retired_session_rejected_search,
          "timed-out shutdown left the retired session available for search");
}

void test_cancel_during_search_and_backpressure(const std::string& engine,
                                                const std::string& guard) {
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard, {"--wait-for-cancel"}), after(3s));
  std::exception_ptr error;
  InFlightCompletion result;
  std::thread search([&] {
    try {
      result = session->search(make_request(session->engine_instance_id(), 1),
                               [] { return current(); }, after(4s));
    } catch (...) {
      error = std::current_exception();
    }
  });
  wait_for_search(*session);

  bool shutdown_blocked = false;
  try {
    session->graceful_shutdown(after(1s), 100ms);
  } catch (const BackpressureError&) {
    shutdown_blocked = true;
  }
  require(shutdown_blocked,
          "graceful shutdown raced an active search instead of applying backpressure");

  bool backpressure = false;
  try {
    (void)session->search(make_request(session->engine_instance_id(), 2),
                          [] { return current(); }, after(1s));
  } catch (const BackpressureError&) {
    backpressure = true;
  }
  require(backpressure, "second concurrent search was not rejected by one-in-flight policy");
  require(session->cancel(after(2s)) == 1,
          "cancel request did not target the active request ID");
  search.join();
  if (error) std::rethrow_exception(error);
  require(result.kind == CompletionKind::CancelledResultDiscarded,
          "cancelled search result was not fenced from candidate use");
  session->graceful_shutdown(after(3s), 100ms);
}

void test_cancel_if_in_flight_after_terminal_is_benign(
    const std::string& engine, const std::string& guard) {
  auto session = PersistentEngineSession::launch(config_for(engine, guard), after(3s));
  const auto first = session->search(make_request(session->engine_instance_id(), 1),
                                     [] { return current(); }, after(3s));
  require(first.kind == CompletionKind::ReadyForCpuRecheck,
          "fixture search did not complete before the conditional cancel");
  require(!session->cancel_if_in_flight(after(1s)),
          "conditional cancel claimed a request after its terminal response");
  require(!session->search_in_flight(),
          "conditional cancel changed the retired request state");

  const auto next = session->search(make_request(session->engine_instance_id(), 2),
                                    [] { return current(); }, after(3s));
  require(next.kind == CompletionKind::ReadyForCpuRecheck,
          "late conditional cancel poisoned reuse of the healthy child");
  session->graceful_shutdown(after(3s), 100ms);
}

void test_late_cancel_ack_after_next_search_starts(const std::string& engine,
                                                   const std::string& guard) {
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard,
                 {"--wait-for-cancel", "--late-cancel-ack-after-next-result"}),
      after(3s));
  std::exception_ptr error;
  InFlightCompletion cancelled;
  std::thread search([&] {
    try {
      cancelled = session->search(make_request(session->engine_instance_id(), 1),
                                  [] { return current(); }, after(4s));
    } catch (...) {
      error = std::current_exception();
    }
  });
  wait_for_search(*session);
  (void)session->cancel(after(2s));
  std::cerr << "  late-cancel: sent cancel\n";
  search.join();
  std::cerr << "  late-cancel: terminal returned\n";
  if (error) std::rethrow_exception(error);
  require(cancelled.kind == CompletionKind::CancelledResultDiscarded,
          "terminal result that won the cancel race was not discarded");

  const auto next = session->search(make_request(session->engine_instance_id(), 2),
                                    [] { return current(); }, after(3s));
  std::cerr << "  late-cancel: next search returned\n";
  require(next.kind == CompletionKind::ReadyForCpuRecheck,
          "late acknowledgement from the previous request broke the next search");
  const auto following = session->search(make_request(session->engine_instance_id(), 3),
                                          [] { return current(); }, after(3s));
  require(following.kind == CompletionKind::ReadyForCpuRecheck,
          "late acknowledgement older than the previous request was not discarded");
  session->graceful_shutdown(after(3s), 100ms);
  std::cerr << "  late-cancel: shutdown returned\n";
}

void test_stop_fences_candidate_after_generation_callback(const std::string& engine,
                                                          const std::string& guard) {
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard, {"--candidate-on-search"}), after(3s));
  std::mutex callback_mutex;
  std::condition_variable callback_condition;
  bool callback_entered = false;
  bool release_callback = false;
  std::exception_ptr search_error;
  InFlightCompletion completion;
  std::thread search([&] {
    try {
      completion = session->search(
          make_request(session->engine_instance_id(), 1),
          [&] {
            std::unique_lock lock(callback_mutex);
            callback_entered = true;
            callback_condition.notify_all();
            callback_condition.wait(lock, [&] { return release_callback; });
            return current();
          },
          after(4s));
    } catch (...) {
      search_error = std::current_exception();
    }
  });

  bool entered = false;
  {
    std::unique_lock lock(callback_mutex);
    entered = callback_condition.wait_for(lock, 3s, [&] { return callback_entered; });
  }
  if (!entered) {
    session->stop();
    {
      std::lock_guard lock(callback_mutex);
      release_callback = true;
    }
    callback_condition.notify_all();
    search.join();
    throw std::runtime_error("search did not reach its generation callback");
  }

  session->stop();
  {
    std::lock_guard lock(callback_mutex);
    release_callback = true;
  }
  callback_condition.notify_all();
  search.join();
  if (search_error) std::rethrow_exception(search_error);
  require(completion.kind == CompletionKind::CancelledResultDiscarded &&
              completion.candidates.empty(),
          "stopped session published candidates after its generation callback resumed");
}

void test_handshake_and_correlation_fail_closed(const std::string& engine,
                                                const std::string& guard) {
  bool handshake_failed = false;
  try {
    (void)PersistentEngineSession::launch(
        config_for(engine, guard, {"--bad-version"}), after(2s));
  } catch (const ProtocolError&) {
    handshake_failed = true;
  }
  require(handshake_failed, "unsupported protocol version passed the startup handshake");

  auto session = PersistentEngineSession::launch(
      config_for(engine, guard, {"--mismatch-request"}), after(3s));
  bool mismatch_failed = false;
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(3s));
  } catch (const ProtocolError&) {
    mismatch_failed = true;
  }
  require(mismatch_failed,
          "request correlation failure was represented as a successful empty search");
  session->stop();

  auto wrong_engine = PersistentEngineSession::launch(
      config_for(engine, guard, {"--mismatch-engine"}), after(3s));
  bool engine_mismatch_failed = false;
  try {
    (void)wrong_engine->search(
        make_request(wrong_engine->engine_instance_id(), 1),
        [] { return current(); }, after(3s));
  } catch (const ProtocolError&) {
    engine_mismatch_failed = true;
  }
  require(engine_mismatch_failed,
          "response from a different engine instance passed correlation validation");
  wrong_engine->stop();

  auto malformed = PersistentEngineSession::launch(
      config_for(engine, guard, {"--malformed-after-ready"}), after(3s));
  bool malformed_failed = false;
  try {
    (void)malformed->search(make_request(malformed->engine_instance_id(), 1),
                            [] { return current(); }, after(3s));
  } catch (const ProtocolError&) {
    malformed_failed = true;
  }
  require(malformed_failed, "malformed protocol response passed session validation");
  malformed->stop();

  auto failed_engine = PersistentEngineSession::launch(
      config_for(engine, guard, {"--protocol-error"}), after(3s));
  const auto error_result = failed_engine->search(
      make_request(failed_engine->engine_instance_id(), 1),
      [] { return current(); }, after(3s));
  require(error_result.kind == CompletionKind::EngineError &&
              error_result.error_code == EngineErrorCode::CudaRuntime &&
              error_result.candidates.empty(),
          "terminal engine error was confused with successful empty search output");
  failed_engine->stop();
}

void test_restart_identity_capacity_is_validated_before_launch(
    const std::string& engine, const std::string& guard) {
  const auto counter = std::filesystem::temp_directory_path() /
      ("pepepow-ipc-long-engine-id-" +
       std::to_string(PersistentEngineSession::Clock::now().time_since_epoch().count()) +
       ".txt");
  std::filesystem::remove(counter);
  auto config = config_for(engine, guard,
                           {"--fail-second-ready", counter.string()}, 1);
  config.engine_instance_id =
      std::string(kMaxEngineInstanceIdBytes - 2U, 'x');
  bool rejected = false;
  std::unique_ptr<PersistentEngineSession> session;
  try {
    session = PersistentEngineSession::launch(std::move(config), after(2s));
  } catch (const ProtocolError&) {
    rejected = true;
  }
  if (session) session->stop();
  require(rejected,
          "restart configuration without suffix capacity was accepted at launch");
  require(!std::filesystem::exists(counter),
          "invalid restart identity launched a child before validation");
  std::filesystem::remove(counter);
}

void test_child_crash_bounded_restart_and_budget(const std::string& engine,
                                                const std::string& guard) {
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard, {"--crash-on-search"}, 1), after(3s));
  bool crashed = false;
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(3s));
  } catch (const ProcessError&) {
    crashed = true;
  }
  require(crashed, "child crash was not surfaced as a transport failure");
  require(session->restart_after_failure(after(3s)),
          "bounded restart did not launch a replacement after clearing the old tree");
  require(session->engine_instance_id() == "test-engine-r1" &&
              session->restart_attempts() == 1,
          "replacement engine did not receive a new instance identity");

  bool crashed_again = false;
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(3s));
  } catch (const ProcessError&) {
    crashed_again = true;
  }
  require(crashed_again, "replacement child crash was not reported");
  require(!session->restart_after_failure(after(3s)) &&
              session->restart_attempts() == 1,
          "restart budget exhaustion allowed an extra process launch");
  session->stop();
}

void test_restart_retries_failed_handshake(const std::string& engine,
                                           const std::string& guard) {
  const auto counter = std::filesystem::temp_directory_path() /
      ("pepepow-ipc-restart-" +
       std::to_string(PersistentEngineSession::Clock::now().time_since_epoch().count()) +
       ".txt");
  std::filesystem::remove(counter);
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard,
                 {"--crash-on-search", "--fail-second-ready", counter.string()},
                 2, 1ms, 10ms),
      after(3s));
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(3s));
    throw std::runtime_error("fake engine did not crash before restart retry test");
  } catch (const ProcessError&) {
  }

  require(session->restart_after_failure(after(3s)),
          "restart did not retry after replacement failed version negotiation");
  require(session->restart_attempts() == 2 &&
              session->engine_instance_id() == "test-engine-r2",
          "failed restart handshake did not consume one bounded attempt");
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(3s));
    throw std::runtime_error("replacement fake engine did not crash for exhaustion check");
  } catch (const ProcessError&) {
  }
  require(!session->restart_after_failure(after(3s)) &&
              session->restart_attempts() == 2,
          "restart retry exceeded its configured attempt budget");
  session->stop();
  std::filesystem::remove(counter);
}

void test_external_stop_interrupts_replacement_handshake(const std::string& engine,
                                                         const std::string& guard) {
  const auto counter = std::filesystem::temp_directory_path() /
      ("pepepow-ipc-handshake-stop-" +
       std::to_string(PersistentEngineSession::Clock::now().time_since_epoch().count()) +
       ".txt");
  std::filesystem::remove(counter);
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard,
                 {"--crash-on-search", "--withhold-second-ready", counter.string()},
                 2, 1ms, 10ms),
      after(3s));
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(3s));
    throw std::runtime_error("fake engine did not crash before handshake Stop test");
  } catch (const ProcessError&) {
  }

  std::stop_source external_stop;
  std::atomic<bool> restart_result{true};
  std::exception_ptr restart_error;
  std::thread restart([&] {
    try {
      restart_result = session->restart_after_failure(after(8s), external_stop.get_token());
    } catch (...) {
      restart_error = std::current_exception();
    }
  });

  bool replacement_started = false;
  for (int attempt = 0; attempt < 400; ++attempt) {
    std::ifstream input(counter);
    unsigned starts = 0;
    if (input >> starts && starts >= 2) {
      replacement_started = true;
      break;
    }
    std::this_thread::sleep_for(5ms);
  }
  const auto stop_requested_at = PersistentEngineSession::Clock::now();
  external_stop.request_stop();
  restart.join();
  if (restart_error) std::rethrow_exception(restart_error);
  std::filesystem::remove(counter);
  require(replacement_started,
          "replacement child did not start before handshake Stop test deadline");
  require(!restart_result.load(),
          "external Stop allowed a replacement without readiness to be installed");
  require(PersistentEngineSession::Clock::now() - stop_requested_at < 2s,
          "external Stop did not interrupt replacement readiness wait promptly");
  require(session->restart_attempts() == 1,
          "interrupted readiness wait exceeded the bounded restart budget");
  session->stop();
}

void test_stop_interrupts_restart_backoff(const std::string& engine,
                                          const std::string& guard) {
  auto session = PersistentEngineSession::launch(
      config_for(engine, guard, {"--crash-on-search"}, 2, 5s, 5s), after(3s));
  try {
    (void)session->search(make_request(session->engine_instance_id(), 1),
                          [] { return current(); }, after(3s));
    throw std::runtime_error("fake engine did not crash for backoff test");
  } catch (const ProcessError&) {
  }

  std::stop_source external_stop;
  std::atomic<bool> restart_result{true};
  std::thread restart([&] {
    restart_result = session->restart_after_failure(after(8s), external_stop.get_token());
  });
  std::this_thread::sleep_for(50ms);
  external_stop.request_stop();
  restart.join();
  require(!restart_result.load(), "external Stop did not interrupt restart backoff");
  require(session->restart_attempts() == 1,
          "cancelled restart wait was not counted against the bounded budget");
  session->stop();

  auto stopped_session = PersistentEngineSession::launch(
      config_for(engine, guard, {"--crash-on-search"}, 2, 5s, 5s), after(3s));
  try {
    (void)stopped_session->search(
        make_request(stopped_session->engine_instance_id(), 1),
        [] { return current(); }, after(3s));
    throw std::runtime_error("fake engine did not crash for session Stop test");
  } catch (const ProcessError&) {
  }

  std::atomic<bool> stopped_restart_result{true};
  std::thread stopped_restart([&] {
    stopped_restart_result = stopped_session->restart_after_failure(after(8s));
  });
  std::this_thread::sleep_for(50ms);
  stopped_session->stop();
  stopped_restart.join();
  require(!stopped_restart_result.load(),
          "session Stop did not interrupt its restart backoff");
  require(stopped_session->restart_attempts() == 1,
          "session Stop did not preserve the bounded restart count");
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc < 2 || argc > 3) {
      throw std::runtime_error("usage: test_cuda_engine_ipc_session ENGINE [GUARD]");
    }
    const std::string engine = argv[1];
    const std::string guard = argc > 2 ? argv[2] : std::string{};
    std::cerr << "session test: handshake, generations, shutdown\n";
    test_ready_handshake_search_staleness_and_shutdown(engine, guard);
    std::cerr << "session test: shutdown timeout escalation and retirement\n";
    test_shutdown_timeout_escalates_and_retires_session(engine, guard);
    std::cerr << "session test: active cancellation and backpressure\n";
    test_cancel_during_search_and_backpressure(engine, guard);
    std::cerr << "session test: terminal/cancel retirement race\n";
    test_cancel_if_in_flight_after_terminal_is_benign(engine, guard);
    std::cerr << "session test: late cancellation acknowledgement\n";
    test_late_cancel_ack_after_next_search_starts(engine, guard);
    std::cerr << "session test: Stop fences terminal candidates\n";
    test_stop_fences_candidate_after_generation_callback(engine, guard);
    std::cerr << "session test: handshake and correlation failures\n";
    test_handshake_and_correlation_fail_closed(engine, guard);
    std::cerr << "session test: restart identity capacity\n";
    test_restart_identity_capacity_is_validated_before_launch(engine, guard);
    std::cerr << "session test: crash recovery and restart budget\n";
    test_child_crash_bounded_restart_and_budget(engine, guard);
    std::cerr << "session test: retries after failed handshake\n";
    test_restart_retries_failed_handshake(engine, guard);
    std::cerr << "session test: Stop interrupts replacement readiness\n";
    test_external_stop_interrupts_replacement_handshake(engine, guard);
    std::cerr << "session test: stop interrupts backoff\n";
    test_stop_interrupts_restart_backoff(engine, guard);
    std::cout << "C++ persistent engine protocol session contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "C++ persistent engine protocol session contract failed: "
              << error.what() << '\n';
    return 1;
  }
}
