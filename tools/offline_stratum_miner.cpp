#include "pepepow/local_handshake.hpp"
#include "pepepow/cpu_benchmark.hpp"
#include "pepepow/cpu_worker_pool.hpp"
#include "pepepow/cuda_batch_policy.hpp"
#include "pepepow/json_number.hpp"
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
#include "pepepow/cuda_search_engine.hpp"
#include "pepepow/cuda_persistent_search_engine.hpp"
#endif
#include "pepepow/offline_stratum_search.hpp"
#include "pepepow/stratum_nonce_cursor.hpp"
#include "pepepow/stratum_endpoint.hpp"
#ifdef PEPEPOW_SESSION_WAIT_RESEARCH
#include "pepepow/search_completion.hpp"
#endif
#ifdef PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH
#if !defined(_WIN32) || !defined(PEPEPOW_SESSION_WAIT_RESEARCH)
#error Socket event research requires Windows and the loopback-only session guard
#endif
#include "pepepow/socket_search_wait.hpp"
#endif
#if defined(PEPEPOW_ENABLE_LIVE_POOL_MINER) && !defined(PEPEPOW_SESSION_WAIT_RESEARCH)
#include "pepepow/session_socket_wait.hpp"
#endif

#include <atomic>
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
using pepepow::OfflineStratumController;
using pepepow::SearchStatus;
using pepepow::socket_io::Socket;
using pepepow::socket_io::invalid_socket;
using pepepow::socket_io::Clock;
using pepepow::socket_io::Deadline;
using pepepow::socket_io::Readiness;
using pepepow::socket_io::socket_ready;

std::atomic_bool stop_requested{false};
std::atomic_bool stop_file_requested{false};
std::atomic_bool stop_file_error{false};
static_assert(std::atomic_bool::is_always_lock_free);
void request_stop(int) { stop_requested.store(true, std::memory_order_relaxed); }
const auto process_started_at = Clock::now();
std::uint64_t share_correlation_sequence = 0;

std::uint64_t elapsed_microseconds(Clock::duration duration) {
  if (duration <= Clock::duration::zero()) return 0;
  const auto value = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
  return static_cast<std::uint64_t>((std::max)(std::int64_t{1}, value));
}

using TimingInterval = std::pair<Clock::time_point, Clock::time_point>;

std::uint64_t interval_sum_microseconds(const std::vector<TimingInterval>& intervals) {
  std::uint64_t total = 0;
  for (const auto& [start, end] : intervals)
    if (end > start) total += elapsed_microseconds(end - start);
  return total;
}

std::uint64_t interval_union_microseconds(std::vector<TimingInterval> intervals,
                                          Clock::time_point window_start,
                                          Clock::time_point window_end) {
  for (auto& [start, end] : intervals) {
    start = (std::max)(start, window_start);
    end = (std::min)(end, window_end);
  }
  intervals.erase(std::remove_if(intervals.begin(), intervals.end(),
      [](const auto& interval) { return interval.second <= interval.first; }),
      intervals.end());
  std::sort(intervals.begin(), intervals.end(), [](const auto& left, const auto& right) {
    return left.first < right.first;
  });
  if (intervals.empty()) return 0;
  auto merged_start = intervals.front().first;
  auto merged_end = intervals.front().second;
  std::uint64_t total = 0;
  for (std::size_t index = 1; index < intervals.size(); ++index) {
    if (intervals[index].first <= merged_end) {
      merged_end = (std::max)(merged_end, intervals[index].second);
    } else {
      total += elapsed_microseconds(merged_end - merged_start);
      merged_start = intervals[index].first;
      merged_end = intervals[index].second;
    }
  }
  total += elapsed_microseconds(merged_end - merged_start);
  return total;
}

const std::string& process_session_id() {
  static const std::string value = "s-" + std::to_string(
      std::chrono::steady_clock::now().time_since_epoch().count());
  return value;
}

constexpr auto request_budget = std::chrono::seconds(2);
constexpr std::size_t maximum_socket_poll_timing_intervals = 4096U;

struct Options {
  unsigned port = 0;
  unsigned fallback_port = 0;
  unsigned retries = 0;
  unsigned workers = 1;
  unsigned backoff_ms = 100;
  std::string_view mode = "POOL";
  std::string login;
  std::string extranonce2;
  std::uint32_t start = 0;
  std::uint32_t count = 0;
  std::uint32_t timeout_ms = pepepow::default_search_timeout_ms;
  std::uint32_t response_goal = 1;
#ifdef _WIN32
  std::uint32_t cuda_batch_size = pepepow::default_persistent_cuda_batch;
#else
  std::uint32_t cuda_batch_size = 128;
#endif
  double wire_scale = pepepow::OfflineStratumSearch::default_wire_difficulty_scale;
  bool live_pool = false;
  bool continuous = false;
  bool cuda_device = false;
  bool socket_event_wait = false;
  std::string_view cuda_engine_mode = "one-shot";
  std::uint32_t max_runtime_seconds = 0;
  std::uint32_t submit_interval_ms = 250;
  std::filesystem::path cuda_engine;
  std::filesystem::path cuda_cpu_oracle;
  std::filesystem::path cuda_process_guard;
  std::filesystem::path stop_file;
  std::optional<pepepow::socket_io::StratumTcpEndpoint> endpoint;
  std::optional<pepepow::socket_io::StratumTcpEndpoint> fallback_endpoint;
};

template <typename Integer>
bool decimal(std::string_view text, Integer& value) {
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  return error == std::errc{} && end == text.data() + text.size();
}

#ifdef PEPEPOW_ENABLE_LIVE_POOL_MINER
std::filesystem::path path_from_cli(std::string_view value) {
  std::u8string utf8;
  utf8.reserve(value.size());
  for (const unsigned char byte : value) utf8.push_back(static_cast<char8_t>(byte));
  return std::filesystem::path(utf8);
}
#endif

void refresh_stop_file_request(const std::filesystem::path& path) {
  if (path.empty() || stop_requested.load(std::memory_order_relaxed)) return;
  std::error_code error;
  const bool requested = std::filesystem::exists(path, error);
  if (error) {
    stop_file_error.store(true, std::memory_order_relaxed);
    stop_requested.store(true, std::memory_order_relaxed);
  } else if (requested) {
    stop_file_requested.store(true, std::memory_order_relaxed);
    stop_requested.store(true, std::memory_order_relaxed);
  }
}

class StopFileWatcher {
 public:
  StopFileWatcher() = default;
  StopFileWatcher(const StopFileWatcher&) = delete;
  StopFileWatcher& operator=(const StopFileWatcher&) = delete;
  ~StopFileWatcher() { stop(); }

  bool start(const std::filesystem::path& path) {
    if (path.empty()) return true;
    std::error_code initial_error;
    const bool already_requested = std::filesystem::exists(path, initial_error);
    if (initial_error) {
      stop_file_error.store(true, std::memory_order_relaxed);
      stop_requested.store(true, std::memory_order_relaxed);
      return true;
    }
    if (already_requested) {
      stop_file_requested.store(true, std::memory_order_relaxed);
      stop_requested.store(true, std::memory_order_relaxed);
      return true;
    }
    try {
      thread_ = std::thread([this, path] {
        while (!done_.load(std::memory_order_relaxed) && !stop_requested) {
          std::error_code error;
          const bool requested = std::filesystem::exists(path, error);
          if (error) {
            stop_file_error.store(true, std::memory_order_relaxed);
            stop_requested.store(true, std::memory_order_relaxed);
            return;
          }
          if (requested) {
            stop_file_requested.store(true, std::memory_order_relaxed);
            stop_requested.store(true, std::memory_order_relaxed);
            return;
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
      });
    } catch (...) {
      return false;
    }
    return true;
  }

  void stop() {
    done_.store(true, std::memory_order_relaxed);
    if (thread_.joinable()) thread_.join();
  }

 private:
  std::atomic_bool done_{false};
  std::thread thread_;
};

bool parse_options(int argc, char** argv, Options& options) {
  if (argc < 6) return false;
  if (!decimal(std::string_view(argv[1]), options.port) ||
      options.port == 0 || options.port > 65535) return false;
  options.login = argv[2];
  if (!pepepow::encode_authorize_request(1, options.login)) return false;
  if (!decimal(std::string_view(argv[3]), options.start) ||
      !decimal(std::string_view(argv[4]), options.count) ||
      !pepepow::valid_search_range(options.start, options.count)) return false;
  options.extranonce2 = argv[5];
  bool saw_timeout = false;
  bool saw_responses = false;
  bool saw_scale = false;
  bool saw_retries = false;
  bool saw_backoff = false;
  bool saw_mode = false;
  bool saw_workers = false;

  for (int i = 6; i < argc; ++i) {
    const std::string_view name(argv[i]);
    if (i + 1 >= argc) return false;
    const std::string_view value(argv[++i]);
    if (name == "--max-ms") {
      if (saw_timeout || !decimal(value, options.timeout_ms) || options.timeout_ms == 0 ||
          options.timeout_ms > pepepow::max_search_timeout_ms) return false;
      saw_timeout = true;
    } else if (name == "--responses") {
      if (saw_responses || !decimal(value, options.response_goal) || options.response_goal == 0 ||
          options.response_goal > 4096) return false;
      saw_responses = true;
    } else if (name == "--threads") {
      if (saw_workers || !decimal(value, options.workers) || !options.workers ||
          options.workers > pepepow::max_cpu_workers) return false;
      saw_workers = true;
    } else if (name == "--retries") {
      if (saw_retries || !decimal(value, options.retries) || options.retries > 10) return false;
      saw_retries = true;
    } else if (name == "--fallback-port") {
      if (options.fallback_port || !decimal(value, options.fallback_port) ||
          !options.fallback_port || options.fallback_port > 65535 ||
          options.fallback_port == options.port) return false;
    } else if (name == "--backoff-ms") {
      if (saw_backoff || !decimal(value, options.backoff_ms) ||
          !options.backoff_ms || options.backoff_ms > 2000) return false;
      saw_backoff = true;
    } else if (name == "--mode") {
      if (saw_mode || (value != "POOL" && value != "SOLO")) return false;
      options.mode = value;
      saw_mode = true;
    } else if (name == "--scale") {
      const auto [end, error] =
          std::from_chars(value.data(), value.data() + value.size(), options.wire_scale);
      if (saw_scale || error != std::errc{} || end != value.data() + value.size() ||
          !std::isfinite(options.wire_scale) || options.wire_scale < 1.0) return false;
      saw_scale = true;
    } else {
      return false;
    }
  }
  return !options.fallback_port || options.retries != 0;
}

#ifdef PEPEPOW_ENABLE_LIVE_POOL_MINER
bool parse_live_options(int argc, char** argv, Options& options) {
  bool saw_endpoint = false;
  bool saw_login = false;
  bool saw_extranonce = false;
  bool saw_threads = false;
  bool saw_responses = false;
  bool saw_runtime = false;
  bool saw_continuous = false;
  bool saw_mode = false;
  bool saw_batch = false;
  bool saw_submit_interval = false;
  bool saw_stop_file = false;
#ifndef PEPEPOW_SESSION_WAIT_RESEARCH
  bool saw_socket_wait = false;
#endif
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
  bool saw_device = false;
  bool saw_cuda_engine = false;
  bool saw_cuda_oracle = false;
  bool saw_cuda_batch = false;
  bool saw_cuda_engine_mode = false;
  bool saw_cuda_process_guard = false;
#endif
  bool saw_retries = false;
  bool saw_scale = false;
  options.live_pool = true;
  options.continuous = false;
  options.response_goal = 0;
  options.max_runtime_seconds = 0;
  options.count = 10000;
  options.backoff_ms = 100;
  for (int i = 2; i < argc; ++i) {
    const std::string_view name(argv[i]);
    if (name == "--continuous") {
      if (saw_continuous) return false;
      options.continuous = true;
      saw_continuous = true;
      continue;
    }
    if (i + 1 >= argc) return false;
    const std::string_view value(argv[++i]);
    if (name == "--endpoint") {
      if (saw_endpoint) return false;
      pepepow::socket_io::StratumTcpEndpoint endpoint;
      if (!pepepow::socket_io::parse_stratum_tcp_endpoint(value, endpoint)) return false;
      options.endpoint = std::move(endpoint);
      saw_endpoint = true;
    } else if (name == "--fallback-endpoint") {
      if (options.fallback_endpoint) return false;
      pepepow::socket_io::StratumTcpEndpoint endpoint;
      if (!pepepow::socket_io::parse_stratum_tcp_endpoint(value, endpoint)) return false;
      options.fallback_endpoint = std::move(endpoint);
    } else if (name == "--login") {
      if (saw_login || !pepepow::encode_authorize_request(1, value)) return false;
      options.login = value;
      saw_login = true;
    } else if (name == "--login-env") {
      if (saw_login || value.empty() || value.size() > 128 ||
          !((value.front() >= 'A' && value.front() <= 'Z') ||
            (value.front() >= 'a' && value.front() <= 'z') || value.front() == '_'))
        return false;
      for (const char ch : value) {
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
              (ch >= '0' && ch <= '9') || ch == '_')) return false;
      }
      const std::string variable_name(value);
      const char* const environment_login = std::getenv(variable_name.c_str());
      if (!environment_login || !*environment_login ||
          !pepepow::encode_authorize_request(1, environment_login)) return false;
      options.login = environment_login;
      saw_login = true;
    } else if (name == "--extranonce2") {
      if (saw_extranonce || value.empty() || value.size() > 64 || value.size() % 2 != 0)
        return false;
      for (const char ch : value) {
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
              (ch >= 'A' && ch <= 'F'))) return false;
      }
      options.extranonce2 = value;
      saw_extranonce = true;
    } else if (name == "--mode") {
      if (saw_mode || (value != "POOL" && value != "SOLO")) return false;
      options.mode = value;
      saw_mode = true;
#ifndef PEPEPOW_SESSION_WAIT_RESEARCH
    } else if (name == "--socket-wait") {
      if (saw_socket_wait || (value != "poll" && value != "event")) return false;
      options.socket_event_wait = value == "event";
      saw_socket_wait = true;
#endif
    } else if (name == "--stop-file") {
      if (saw_stop_file || value.empty()) return false;
      options.stop_file = path_from_cli(value);
      if (options.stop_file.empty()) return false;
      saw_stop_file = true;
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
    } else if (name == "--device") {
      if (saw_device || (value != "cpu" && value != "cuda")) return false;
      options.cuda_device = value == "cuda";
      saw_device = true;
    } else if (name == "--cuda-engine") {
      if (saw_cuda_engine || value.empty()) return false;
      options.cuda_engine = path_from_cli(value);
      saw_cuda_engine = true;
    } else if (name == "--cpu-oracle") {
      if (saw_cuda_oracle || value.empty()) return false;
      options.cuda_cpu_oracle = path_from_cli(value);
      saw_cuda_oracle = true;
    } else if (name == "--cuda-batch-size") {
      if (saw_cuda_batch || !decimal(value, options.cuda_batch_size) ||
          !pepepow::valid_persistent_cuda_batch(options.cuda_batch_size)) return false;
      saw_cuda_batch = true;
    } else if (name == "--cuda-engine-mode") {
      if (saw_cuda_engine_mode || (value != "one-shot" && value != "persistent"))
        return false;
      options.cuda_engine_mode = value;
      saw_cuda_engine_mode = true;
    } else if (name == "--cuda-process-guard") {
      if (saw_cuda_process_guard || value.empty()) return false;
      options.cuda_process_guard = path_from_cli(value);
      saw_cuda_process_guard = true;
#endif
    } else if (name == "--threads") {
      if (saw_threads || !decimal(value, options.workers) || !options.workers ||
          options.workers > pepepow::max_cpu_workers) return false;
      saw_threads = true;
    } else if (name == "--responses") {
      if (saw_responses || !decimal(value, options.response_goal) ||
          options.response_goal == 0 || options.response_goal > 10000) return false;
      saw_responses = true;
    } else if (name == "--max-runtime-seconds") {
      if (saw_runtime || !decimal(value, options.max_runtime_seconds) ||
          options.max_runtime_seconds < 10 || options.max_runtime_seconds > 604800) return false;
      saw_runtime = true;
    } else if (name == "--batch-size") {
      if (saw_batch || !decimal(value, options.count) || options.count == 0 ||
          options.count > 10000000) return false;
      saw_batch = true;
    } else if (name == "--submit-interval-ms") {
      if (saw_submit_interval || !decimal(value, options.submit_interval_ms) ||
          options.submit_interval_ms < 100 || options.submit_interval_ms > 10000) return false;
      saw_submit_interval = true;
    } else if (name == "--retries") {
      if (saw_retries || !decimal(value, options.retries) || options.retries > 10) return false;
      saw_retries = true;
    } else if (name == "--scale") {
      const auto [end, error] =
          std::from_chars(value.data(), value.data() + value.size(), options.wire_scale);
      if (saw_scale || error != std::errc{} || end != value.data() + value.size() ||
          !std::isfinite(options.wire_scale) || options.wire_scale < 1.0) return false;
      saw_scale = true;
    } else {
      return false;
    }
  }
  const bool bounded_limits_valid = options.continuous
      ? saw_continuous && !saw_responses && !saw_runtime
      : !saw_continuous && saw_responses && saw_runtime;
  if (!saw_endpoint || !saw_login || !saw_extranonce || !saw_threads ||
      !bounded_limits_valid || !saw_mode ||
      (options.fallback_endpoint && options.retries == 0)) return false;
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
  if (options.cuda_device != (saw_cuda_engine && saw_cuda_oracle) ||
      saw_cuda_engine != saw_cuda_oracle) return false;
  if (options.cuda_device) {
    if (options.cuda_batch_size > 256U && options.cuda_engine_mode != "persistent") return false;
    std::error_code engine_error;
    std::error_code oracle_error;
    if (!std::filesystem::is_regular_file(options.cuda_engine, engine_error) ||
        !std::filesystem::is_regular_file(options.cuda_cpu_oracle, oracle_error))
      return false;
#ifndef _WIN32
    if (options.cuda_engine_mode == "persistent") {
      std::error_code guard_error;
      if (!saw_cuda_process_guard ||
          !std::filesystem::is_regular_file(options.cuda_process_guard, guard_error))
        return false;
    }
#endif
  } else if (saw_cuda_engine_mode || saw_cuda_process_guard) {
    return false;
  }
#endif
  if (options.fallback_endpoint && options.endpoint &&
      options.fallback_endpoint->host == options.endpoint->host &&
      options.fallback_endpoint->port == options.endpoint->port) return false;
  // Event mode remains confined to local validation until separately approved.
  if (options.socket_event_wait && (!options.endpoint || options.endpoint->host != "127.0.0.1" ||
      (options.fallback_endpoint && options.fallback_endpoint->host != "127.0.0.1"))) return false;
#ifdef PEPEPOW_SESSION_WAIT_RESEARCH
  // This binary is for isolated loopback research only.
  if (!options.endpoint || options.endpoint->host != "127.0.0.1" ||
      (options.fallback_endpoint && options.fallback_endpoint->host != "127.0.0.1")) return false;
#endif
#ifdef PEPEPOW_STAGE9_BATCH_RESEARCH
  if (!options.endpoint || options.endpoint->host != "127.0.0.1" ||
      (options.fallback_endpoint && options.fallback_endpoint->host != "127.0.0.1")) return false;
#endif
#ifdef PEPEPOW_WATCHER_PAIR_RESEARCH
  // The paired binaries may only contact the local acceptance fixture.
  if (!options.endpoint || options.endpoint->host != "127.0.0.1" ||
      (options.fallback_endpoint && options.fallback_endpoint->host != "127.0.0.1")) return false;
#endif
  return true;
}
#endif

void event(std::string_view name, std::string_view fields = {}) {
  const auto timestamp_us = elapsed_microseconds(Clock::now() - process_started_at);
  std::cout << "{\"event\":\"" << name << "\",\"session_id\":\""
            << process_session_id() << "\",\"event_time_us\":" << timestamp_us;
  if (!fields.empty()) std::cout << ',' << fields;
  std::cout << "}\n" << std::flush;
}

std::string json_escape(std::string_view value) {
  constexpr char digits[] = "0123456789abcdef";
  std::string escaped;
  escaped.reserve(value.size());
  for (const unsigned char character : value) {
    switch (character) {
      case '"': escaped += "\\\""; break;
      case '\\': escaped += "\\\\"; break;
      case '\b': escaped += "\\b"; break;
      case '\f': escaped += "\\f"; break;
      case '\n': escaped += "\\n"; break;
      case '\r': escaped += "\\r"; break;
      case '\t': escaped += "\\t"; break;
      default:
        if (character < 0x20U) {
          escaped += "\\u00";
          escaped.push_back(digits[character >> 4]);
          escaped.push_back(digits[character & 0x0fU]);
        } else {
          escaped.push_back(static_cast<char>(character));
        }
    }
  }
  return escaped;
}

std::string json_quote(std::string_view value) {
  std::string quoted;
  quoted.reserve(value.size() + 2U);
  quoted.push_back('"');
  quoted += json_escape(value);
  quoted.push_back('"');
  return quoted;
}

void emit_work_received_events(const OfflineStratumController::WorkEvents& incoming,
                               const OfflineStratumController& controller,
                               std::uint64_t connection_generation) {
  for (const auto& transition : incoming.transitions) {
    event(transition.event,
          "\"job_id\":" + json_quote(transition.job_id) +
          ",\"job_generation\":" + std::to_string(transition.generation) +
          ",\"connection_generation\":" + std::to_string(connection_generation) +
          ",\"difficulty\":" + std::to_string(transition.difficulty) +
          ",\"clean_jobs\":" + (transition.event == "job_transition"
              ? (transition.clean_jobs ? "true" : "false") : "null") +
          ",\"repeated_notification\":" +
              (transition.repeated_notification ? "true" : "false"));
  }
  if (incoming.applied == 0) return;
  const auto active = controller.session().jobs().active();
  std::string fields = "\"applied\":" + std::to_string(incoming.applied) +
      ",\"connection_generation\":" + std::to_string(connection_generation);
  if (active)
    fields += ",\"job_id\":" + json_quote(active->id) +
        ",\"job_generation\":" + std::to_string(active->generation);
  event("work_received", fields);
}

template <typename Bytes>
std::string hex(const Bytes& bytes) {
  constexpr char digits[] = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (const auto byte : bytes) {
    out.push_back(digits[byte >> 4]);
    out.push_back(digits[byte & 15]);
  }
  return out;
}

std::string nonce_hex(std::uint32_t nonce) {
  constexpr char digits[] = "0123456789abcdef";
  std::string out(8, '0');
  for (int i = 7; i >= 0; --i) {
    out[static_cast<std::size_t>(i)] = digits[nonce & 15];
    nonce >>= 4;
  }
  return out;
}

bool clean_events(const OfflineStratumController::WorkEvents& received) {
  return received.framing_rejected == 0 && received.ignored == 0;
}

std::string_view search_status_name(SearchStatus status) {
  switch (status) {
    case SearchStatus::Found: return "found";
    case SearchStatus::Exhausted: return "exhausted";
    case SearchStatus::Timeout: return "timeout";
    case SearchStatus::Cancelled: return "cancelled";
    case SearchStatus::Invalid: return "invalid";
  }
  return "invalid";
}

bool receive_event(Socket socket, OfflineStratumController& controller,
                   std::uint64_t generation,
                   OfflineStratumController::WorkEvents& received,
                   Deadline deadline = Deadline::max()) {
  auto result = pepepow::socket_io::receive_controller_line(
      socket, controller, generation, deadline, &stop_requested);
  if (!result) return false;
  received = *result;
  if (clean_events(received)) return true;
  controller.disconnected();
  return false;
}

bool wait_handshake_reply(Socket socket, OfflineStratumController& controller,
                          std::uint64_t generation, Deadline deadline,
                          std::size_t OfflineStratumController::WorkEvents::* reply) {
  OfflineStratumController::WorkEvents received;
  while (receive_event(socket, controller, generation, received, deadline)) {
    if (received.*reply == 1) return true;
  }
  return false;
}

bool handshake(Socket socket, OfflineStratumController& controller,
               std::uint64_t generation, std::string_view login,
               std::string_view transport, Clock::time_point runtime_deadline,
               std::string_view& failed_stage) {
  using Events = OfflineStratumController::WorkEvents;
  using namespace pepepow::socket_io;
  const auto handshake_started = Clock::now();
  failed_stage = "subscribe";
  const auto subscribe_deadline = (std::min)(Clock::now() + request_budget, runtime_deadline);
  const auto subscribe = controller.make_subscribe_request();
  if (!subscribe || !send_before(socket, *subscribe, subscribe_deadline, stop_requested) ||
      !wait_handshake_reply(socket, controller, generation, subscribe_deadline, &Events::subscribed))
    return false;
  failed_stage = "authorize";
  const auto authorize_deadline = (std::min)(Clock::now() + request_budget, runtime_deadline);
  const auto authorize = controller.make_authorize_request(login);
  if (!authorize || !send_before(socket, *authorize, authorize_deadline, stop_requested) ||
      !wait_handshake_reply(socket, controller, generation, authorize_deadline, &Events::authorized) ||
      !controller.session().jobs().is_authorized())
    return false;
  event("authorized", "\"transport\":\"" + std::string(transport) +
        "\",\"handshake_us\":" +
        std::to_string(elapsed_microseconds(Clock::now() - handshake_started)));
  return true;
}

bool set_nonblocking(Socket socket) {
#ifdef _WIN32
  u_long enabled = 1;
  return ioctlsocket(socket, FIONBIO, &enabled) == 0;
#else
  const int flags = fcntl(socket, F_GETFL, 0);
  return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

struct Totals {
  static constexpr std::size_t max_ambiguous_submissions = 64;
  static constexpr std::size_t max_ambiguous_submission_bytes = 4u * 1024u * 1024u;

  std::uint64_t accepted = 0;
  std::uint64_t rejected = 0;
  std::uint64_t pool_errors = 0;
  std::uint64_t stale = 0;
  std::uint64_t invalid = 0;
  std::uint64_t low_difficulty = 0;
  std::uint64_t duplicate = 0;
  std::uint64_t stale_replies = 0;
  std::uint64_t other_errors = 0;
  std::uint64_t hashes = 0;
  double accepted_wire_difficulty = 0;
  std::string terminal_stop_reason;
  Clock::duration search_elapsed{};
  Clock::duration active_search_elapsed{};
  bool active_search_fully_measured = true;
  // The offline harness keeps its historical whole-run duplicate semantics.
  std::unordered_set<std::string> submitted;
  // Live sessions retain only unresolved sends across reconnects. Once a pool
  // response arrives, the key is no longer ambiguous and can be discarded.
  std::unordered_set<std::string> ambiguous_submissions;
  std::size_t ambiguous_submission_bytes = 0;
  struct LiveNonceProgress {
    std::string work_identity;
    std::string extranonce2;
    std::uint64_t next_nonce = 0;
  };
  std::optional<LiveNonceProgress> live_nonce_progress;
  std::uint64_t responses() const { return accepted + rejected + pool_errors; }
};

std::string live_work_identity(const OfflineStratumController& controller,
                               const pepepow::JobSnapshot& job,
                               std::string_view transport,
                               std::string_view initial_extranonce2,
                               double wire_scale) {
  const auto& subscription = controller.session().subscription();
  const auto* notify = controller.session().active_notify();
  if (!subscription || !notify) return {};
  std::string identity;
  const auto append = [&identity](std::string_view part) {
    identity += std::to_string(part.size());
    identity.push_back(':');
    identity.append(part);
  };
  append(job.id);
  append(transport);
  append(subscription->extranonce1);
  append(std::to_string(subscription->extranonce2_size));
  append(initial_extranonce2);
  append(notify->prevhash);
  append(notify->coinb1);
  append(notify->coinb2);
  append(notify->version);
  append(notify->bits);
  append(notify->ntime);
  append(std::to_string(notify->merkle_branch.size()));
  for (const auto& branch : notify->merkle_branch) append(branch);
  const auto difficulty_bits = std::bit_cast<std::uint64_t>(job.difficulty);
  append(std::string_view(reinterpret_cast<const char*>(&difficulty_bits),
                          sizeof(difficulty_bits)));
  const auto scale_bits = std::bit_cast<std::uint64_t>(wire_scale);
  append(std::string_view(reinterpret_cast<const char*>(&scale_bits), sizeof(scale_bits)));
  return identity;
}

pepepow::SearchResult search_live_batch(
    pepepow::CpuWorkerPool& cpu, const pepepow::Header& header,
    const pepepow::Digest& target, std::uint32_t start, std::uint32_t count,
    pepepow::SearchClock::time_point deadline, const std::atomic_bool* cancel,
    std::uint64_t* active_search_us = nullptr,
    std::vector<TimingInterval>* search_intervals = nullptr) {
  constexpr std::uint32_t max_batch_size = 10000000;
  constexpr std::uint32_t max_search_slice = 10000;
  const auto range_end = static_cast<std::uint64_t>(start) + count;
  if (count == 0 || count > max_batch_size || range_end > (std::uint64_t{1} << 32))
    return {SearchStatus::Invalid, std::nullopt};

  std::uint32_t completed = 0;
  while (completed < count) {
    const auto slice = (std::min)(max_search_slice, count - completed);
    const auto search_started = Clock::now();
    auto result = cpu.search(header, target, start + completed, slice, deadline, cancel);
    const auto search_ended = Clock::now();
    if (active_search_us)
      *active_search_us += elapsed_microseconds(search_ended - search_started);
    if (search_intervals) search_intervals->emplace_back(search_started, search_ended);
    if (result.hashes > count - completed)
      return {SearchStatus::Invalid, std::nullopt, completed};
    completed += result.hashes;
    if (result.status != SearchStatus::Exhausted) {
      result.hashes = completed;
      return result;
    }
    if (result.hashes < slice)
      return {SearchStatus::Invalid, std::nullopt, completed};
  }
  return {SearchStatus::Exhausted, std::nullopt, completed};
}

int mine_session(Socket socket, OfflineStratumController& controller,
                 const Options& options, Totals& totals, pepepow::CpuWorkerPool& cpu,
                 std::string_view transport, Clock::time_point runtime_deadline) {
  using namespace pepepow::socket_io;
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
  std::unique_ptr<pepepow::ICudaSearchEngine> cuda_search_engine;
  if (options.live_pool && options.cuda_device) {
    pepepow::CudaSearchProcessOptions cuda_options;
    cuda_options.engine = options.cuda_engine;
    cuda_options.cpu_oracle = options.cuda_cpu_oracle;
    cuda_options.process_guard_executable = options.cuda_process_guard;
    cuda_options.batch_size = options.cuda_batch_size;
    if (options.cuda_engine_mode == "persistent") {
      cuda_search_engine = std::make_unique<pepepow::PersistentCudaSearchEngine>(
          cpu, std::move(cuda_options));
    } else {
      cuda_search_engine = std::make_unique<pepepow::OneShotCudaSearchEngine>(
          cpu, std::move(cuda_options));
    }
  }
#endif
  const auto generation = controller.session().session_generation();
  std::atomic<std::uint64_t> current_connection_generation{generation};
  const auto initial_job = controller.session().jobs().active();
  std::atomic<std::uint64_t> current_job_generation{
      initial_job ? initial_job->generation : 0U};
  const auto publish_job_generation = [&] {
    const auto active = controller.session().jobs().active();
    current_job_generation.store(active ? active->generation : 0U,
                                 std::memory_order_release);
  };
  std::string_view failed_stage = "subscribe";
  if (!handshake(socket, controller, generation, options.login, transport,
                 runtime_deadline, failed_stage)) {
    std::cerr << "Local Stratum " << failed_stage << " handshake failed\n";
    if (options.live_pool) event("handshake_failed", "\"transport\":\"" +
                                  std::string(transport) + "\",\"stage\":\"" +
                                  std::string(failed_stage) + "\"");
    return 1;
  }
#ifdef PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH
  pepepow::SocketSearchWait socket_wait(socket);
  if (!socket_wait.valid()) {
    std::cerr << "Could not register the research socket wait\n";
    return 1;
  }
#elif defined(PEPEPOW_ENABLE_LIVE_POOL_MINER) && !defined(PEPEPOW_SESSION_WAIT_RESEARCH)
  pepepow::SessionSocketWait socket_wait(socket, options.socket_event_wait);
  const auto report_wait_failure = [&] {
    if (const auto failure = socket_wait.take_failure()) {
      event("socket_wait_fallback", "\"requested\":\"event\",\"selected\":\"poll\",\"stage\":\"" +
            std::string(failure->stage) + "\",\"error_code\":" + std::to_string(failure->code));
    }
  };
  report_wait_failure();
  bool wait_selection_reported = false;
#endif
  int exit_code = 1;
  std::optional<std::uint64_t> attempted_job_generation;
  std::optional<std::uint64_t> cursor_job_generation;
  pepepow::StratumNonceCursor nonce_cursor;
  std::string extranonce2 = options.extranonce2;
  const std::string initial_extranonce2 = options.extranonce2;
  std::string cursor_work_identity;
  const auto save_live_nonce_progress = [&] {
    if (options.live_pool && !cursor_work_identity.empty()) {
      totals.live_nonce_progress = Totals::LiveNonceProgress{
          cursor_work_identity, extranonce2, nonce_cursor.next_nonce()};
    }
  };
  auto next_submit_at = Clock::time_point::min();
  bool failed = false;
  std::uint64_t job_wait_us = 0U;
  while ((options.continuous || totals.responses() < options.response_goal) &&
         !failed && !stop_requested && Clock::now() < runtime_deadline) {
    auto job = controller.session().jobs().active();
    if (!job || !controller.session().active_notify()) {
      OfflineStratumController::WorkEvents incoming;
      const auto job_wait_started = Clock::now();
      if (!receive_event(socket, controller, generation, incoming, runtime_deadline)) {
        job_wait_us += elapsed_microseconds(Clock::now() - job_wait_started);
        failed = true;
        break;
      }
      job_wait_us += elapsed_microseconds(Clock::now() - job_wait_started);
      emit_work_received_events(incoming, controller, generation);
      publish_job_generation();
      continue;
    }
    if (!options.live_pool && attempted_job_generation == job->generation) {
      OfflineStratumController::WorkEvents incoming;
      const auto job_wait_started = Clock::now();
      if (!receive_event(socket, controller, generation, incoming, runtime_deadline)) {
        job_wait_us += elapsed_microseconds(Clock::now() - job_wait_started);
        failed = true;
        break;
      }
      job_wait_us += elapsed_microseconds(Clock::now() - job_wait_started);
      emit_work_received_events(incoming, controller, generation);
      publish_job_generation();
      continue;
    }

    if (options.live_pool && cursor_job_generation != job->generation) {
      cursor_job_generation = job->generation;
      cursor_work_identity = live_work_identity(
          controller, *job, transport, initial_extranonce2, options.wire_scale);
      if (cursor_work_identity.empty()) {
        event("nonce_cursor_error", "\"job_id\":" + json_quote(job->id));
        totals.terminal_stop_reason = "nonce_cursor_error";
        exit_code = 3;
        failed = true;
        break;
      }
      if (totals.live_nonce_progress &&
          totals.live_nonce_progress->work_identity == cursor_work_identity) {
        extranonce2 = totals.live_nonce_progress->extranonce2;
        if (!nonce_cursor.restore_next_nonce(totals.live_nonce_progress->next_nonce)) {
          event("nonce_cursor_error", "\"job_id\":" + json_quote(job->id));
          totals.terminal_stop_reason = "nonce_cursor_error";
          exit_code = 3;
          failed = true;
          break;
        }
      } else {
        nonce_cursor.reset();
        extranonce2 = initial_extranonce2;
      }
      save_live_nonce_progress();
    }
    if (options.live_pool && nonce_cursor.exhausted()) {
      if (!pepepow::increment_stratum_extranonce2(extranonce2)) {
        event("nonce_space_exhausted", "\"job_id\":" + json_quote(job->id));
        totals.terminal_stop_reason = "nonce_space_exhausted";
        exit_code = 3;
        failed = true;
        break;
      }
      nonce_cursor.reset();
      save_live_nonce_progress();
      event("extranonce2_advanced", "\"job_id\":" + json_quote(job->id));
    }

    std::uint32_t batch_start = options.start;
    std::uint32_t batch_count = options.count;
    if (options.live_pool) {
      const auto batch = nonce_cursor.reserve(options.count);
      if (!batch) {
        event("nonce_cursor_error", "\"job_id\":" + json_quote(job->id));
        totals.terminal_stop_reason = "nonce_cursor_error";
        exit_code = 3;
        failed = true;
        break;
      }
      batch_start = batch->start;
      batch_count = batch->count;
    }

    const auto job_prepare_started = Clock::now();
    auto work = pepepow::OfflineStratumSearch::capture(
        controller, extranonce2, options.wire_scale);
    const auto job_prepare_us = elapsed_microseconds(Clock::now() - job_prepare_started);
    if (!work) {
      std::cerr << "Current job cannot produce a valid header and share target\n";
      totals.terminal_stop_reason = "invalid_work";
      exit_code = 2;
      failed = true;
      break;
    }

    std::atomic_bool cancel{false};
#if defined(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH)
    if (!socket_wait.begin()) {
      std::cerr << "Could not reset the research completion event\n";
      exit_code = 1;
      failed = true;
      break;
    }
#elif defined(PEPEPOW_SESSION_WAIT_RESEARCH)
    pepepow::SearchCompletion completion;
#elif defined(PEPEPOW_ENABLE_LIVE_POOL_MINER)
    if (!socket_wait.begin()) {
      std::cerr << "Could not unregister the socket event safely\n";
      failed = true;
      break;
    }
    report_wait_failure();
    if (!wait_selection_reported && socket_wait.using_event()) {
      event("socket_wait_selected", "\"selected\":\"event\"");
      wait_selection_reported = true;
    }
#else
    std::atomic_bool finished{false};
#endif
    SearchStatus search_status = SearchStatus::Invalid;
    std::string cuda_diagnostic;
    std::uint64_t cpu_active_search_us = 0;
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
    pepepow::CudaSearchProcessTimings cuda_timings;
#endif
    std::vector<TimingInterval> worker_search_intervals;
    std::vector<TimingInterval> socket_poll_intervals;
    const auto search_started = Clock::now();
    const auto search_deadline = options.live_pool ? runtime_deadline :
        (std::min)(search_started + std::chrono::milliseconds(options.timeout_ms), runtime_deadline);
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
    const auto work_connection_generation = generation;
    const auto work_job_generation = job->generation;
#endif
    std::thread worker([&] {
      search_status = work->search_with([&](const auto& header, const auto& target) {
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
        if (options.live_pool && options.cuda_device) {
          if (!cuda_search_engine) {
            cuda_diagnostic = "CUDA one-shot engine adapter is unavailable";
            return pepepow::SearchResult{SearchStatus::Invalid, std::nullopt};
          }
          const pepepow::CudaSearchWorkSnapshot snapshot{
              header, target, batch_start, batch_count,
              work_connection_generation, work_job_generation, job->id,
              &current_connection_generation, &current_job_generation};
          const auto cuda_process_started = Clock::now();
          auto result = cuda_search_engine->search(
              snapshot,
              search_deadline, &cancel, &cuda_diagnostic, &cuda_timings);
          worker_search_intervals.emplace_back(cuda_process_started, Clock::now());
          return result;
        }
#endif
        if (options.live_pool)
          return search_live_batch(cpu, header, target, batch_start, batch_count,
                                   search_deadline, &cancel, &cpu_active_search_us,
                                   &worker_search_intervals);
        const auto cpu_started = Clock::now();
        auto result = cpu.search(header, target, batch_start, batch_count,
                                 search_deadline, &cancel);
        const auto cpu_ended = Clock::now();
        cpu_active_search_us += elapsed_microseconds(cpu_ended - cpu_started);
        worker_search_intervals.emplace_back(cpu_started, cpu_ended);
        return result;
      });
#if defined(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH)
      socket_wait.finish();
#elif defined(PEPEPOW_SESSION_WAIT_RESEARCH)
      completion.finish();
#elif defined(PEPEPOW_ENABLE_LIVE_POOL_MINER)
      socket_wait.finish();
#else
      finished.store(true, std::memory_order_release);
#endif
    });
    event("search_started", "\"job_id\":" + json_quote(job->id) + ",\"generation\":" +
                                std::to_string(job->generation) +
                                ",\"job_generation\":" + std::to_string(job->generation) +
                                ",\"connection_generation\":" + std::to_string(generation));

    std::uint64_t worker_socket_poll_wait_us = 0;
    std::uint64_t socket_poll_interval_samples = 0;
    bool timing_interval_cap_reached = false;
#if defined(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH)
    while (!socket_wait.finished() &&
#elif defined(PEPEPOW_SESSION_WAIT_RESEARCH)
    while (!completion.finished() &&
#elif defined(PEPEPOW_ENABLE_LIVE_POOL_MINER)
    while (!socket_wait.finished() &&
#else
    while (!finished.load(std::memory_order_acquire) &&
#endif
           !stop_requested && Clock::now() < search_deadline) {
      const auto socket_wait_started = Clock::now();
#if defined(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH)
      const auto ready = socket_wait.wait();
#elif defined(PEPEPOW_SESSION_WAIT_RESEARCH)
      const auto ready = socket_ready(socket, 0);
#elif defined(PEPEPOW_ENABLE_LIVE_POOL_MINER)
      const auto ready = socket_wait.wait();
#else
      const auto ready = socket_ready(socket, 1);
#endif
      const auto socket_wait_ended = Clock::now();
      ++socket_poll_interval_samples;
      if (socket_poll_intervals.size() < maximum_socket_poll_timing_intervals)
        socket_poll_intervals.emplace_back(socket_wait_started, socket_wait_ended);
      else
        timing_interval_cap_reached = true;
      worker_socket_poll_wait_us += elapsed_microseconds(socket_wait_ended - socket_wait_started);
      if (ready == Readiness::Timeout) {
#if defined(PEPEPOW_SESSION_WAIT_RESEARCH) && !defined(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH)
        completion.wait_for(std::chrono::milliseconds(1));
#endif
        continue;
      }
      if (ready == Readiness::Error) {
        controller.disconnected();
        failed = true;
        break;
      }
      OfflineStratumController::WorkEvents incoming;
      if (!receive_event(socket, controller, generation, incoming, search_deadline)) {
        cancel.store(true, std::memory_order_release);
        failed = true;
        break;
      }
      emit_work_received_events(incoming, controller, generation);
      publish_job_generation();
      if (!controller.session().jobs().can_submit(*job)) {
        cancel.store(true, std::memory_order_release);
        event("search_cancel_requested", "\"job_id\":" + json_quote(job->id));
        break;
      }
    }
    if (failed || stop_requested || Clock::now() >= search_deadline)
      cancel.store(true, std::memory_order_release);
    worker.join();
    if (options.live_pool) refresh_stop_file_request(options.stop_file);
    const auto elapsed = Clock::now() - search_started;
    auto measured_intervals = worker_search_intervals;
    measured_intervals.insert(measured_intervals.end(), socket_poll_intervals.begin(),
                              socket_poll_intervals.end());
    const auto measured_union_us = interval_union_microseconds(
        measured_intervals, search_started, Clock::now());
    const auto measured_duration_sum_us = interval_sum_microseconds(worker_search_intervals) +
                                          interval_sum_microseconds(socket_poll_intervals);
    const auto backend_wall_us = elapsed_microseconds(elapsed);
    const auto unclassified_search_window_us = backend_wall_us > measured_union_us
        ? backend_wall_us - measured_union_us : 0U;
    const auto measured_overlap_us = measured_duration_sum_us > measured_union_us
        ? measured_duration_sum_us - measured_union_us : 0U;
    std::uint64_t active_search_us = cpu_active_search_us;
    bool active_search_available = !options.cuda_device;
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
    if (options.cuda_device) {
      active_search_available = cuda_timings.engine_timings_available;
      active_search_us = active_search_available ? cuda_timings.gpu_kernel_us : 0U;
    }
#endif
    totals.hashes += work->hashes();
    totals.search_elapsed += elapsed;
    if (active_search_available)
      totals.active_search_elapsed += std::chrono::microseconds(active_search_us);
    else
      totals.active_search_fully_measured = false;
    const auto seconds = std::chrono::duration<double>(elapsed).count();
    const auto active_seconds = static_cast<double>(active_search_us) / 1000000.0;
    const auto total_active_seconds =
        std::chrono::duration<double>(totals.active_search_elapsed).count();
    std::string metric_fields = "\"workers\":" + std::to_string(std::min(options.workers, options.count)) +
                            ",\"hashes\":" + std::to_string(work->hashes()) +
                            ",\"total_hashes\":" + std::to_string(totals.hashes) +
                            ",\"elapsed_ms\":" + std::to_string(seconds * 1000) +
                            ",\"backend_wall_us\":" + std::to_string(elapsed_microseconds(elapsed)) +
                            ",\"search_window_us\":" + std::to_string(backend_wall_us) +
                            ",\"worker_execution_us\":" + std::to_string(
                                interval_sum_microseconds(worker_search_intervals)) +
                            ",\"job_prepare_us\":" + std::to_string(job_prepare_us) +
                            ",\"job_wait_us\":" + std::to_string(job_wait_us) +
                            ",\"worker_socket_poll_wait_us\":" + std::to_string(worker_socket_poll_wait_us) +
                            ",\"socket_poll_interval_samples\":" +
                                std::to_string(socket_poll_interval_samples) +
                            ",\"timing_accounting_status\":\"" +
                                (timing_interval_cap_reached ? "interval_cap_reached" : "complete") + "\"" +
                            ",\"unclassified_search_window_us\":" +
                                (timing_interval_cap_reached ? "null" :
                                 std::to_string(unclassified_search_window_us)) +
                            ",\"measured_overlap_us\":" + (timing_interval_cap_reached ? "null" :
                                 std::to_string(measured_overlap_us)) +
                            ",\"timing_overlap_policy\":\"interval_union\"" +
                            ",\"timing_overlap_notes\":\"worker execution overlaps socket polling; CUDA device-to-host wall time can include kernel completion wait\"" +
                            ",\"active_search_us\":";
    metric_fields += active_search_available ? std::to_string(active_search_us) : "null";
    metric_fields += ",\"active_search_rate_hps\":";
    metric_fields += active_search_available && active_seconds > 0
        ? std::to_string(work->hashes() / active_seconds) : "null";
    metric_fields += ",\"average_active_search_rate_hps\":";
    metric_fields += totals.active_search_fully_measured && total_active_seconds > 0
        ? std::to_string(totals.hashes / total_active_seconds) : "null";
    metric_fields += ",\"active_search_timing_status\":\"";
    metric_fields += active_search_available ? "measured" : "unavailable";
    metric_fields += "\",\"connection_generation\":" + std::to_string(generation) +
                            ",\"job_generation\":" + std::to_string(job->generation);
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
    if (options.cuda_device) {
      const bool one_shot_timings = options.cuda_engine_mode != "persistent";
      const auto append_timing = [&metric_fields](std::string_view name,
                                                   std::uint64_t value,
                                                   bool available) {
        metric_fields += ",\"" + std::string(name) + "\":";
        metric_fields += available ? std::to_string(value) : "null";
      };
      append_timing("cuda_request_prepare_us", cuda_timings.cuda_request_prepare_us,
                    one_shot_timings);
      append_timing("cuda_child_startup_us", cuda_timings.cuda_child_startup_us, true);
      append_timing("cuda_process_wall_us",
                    interval_sum_microseconds(worker_search_intervals), true);
      append_timing("cuda_child_wait_us", cuda_timings.cuda_child_wait_us, true);
      append_timing("cuda_child_cleanup_us", cuda_timings.cuda_child_cleanup_us,
                    one_shot_timings);
      append_timing("cuda_result_read_decode_us",
                    cuda_timings.cuda_result_read_decode_us, one_shot_timings);
      append_timing("cuda_job_prepare_us", cuda_timings.job_prepare_us,
                    cuda_timings.engine_timings_available);
      append_timing("gpu_kernel_us", cuda_timings.gpu_kernel_us,
                    cuda_timings.engine_timings_available);
      append_timing("host_to_device_us", cuda_timings.host_to_device_us,
                    cuda_timings.engine_timings_available);
      append_timing("device_to_host_us", cuda_timings.device_to_host_us,
                    cuda_timings.engine_timings_available);
      append_timing("engine_cpu_candidate_recheck_us",
                    cuda_timings.cpu_candidate_recheck_us,
                    cuda_timings.engine_timings_available);
      append_timing("parent_cpu_candidate_recheck_us",
                    cuda_timings.parent_cpu_candidate_recheck_us, true);
      metric_fields += ",\"engine_lifecycle_timings_available\":" +
          std::string(cuda_timings.engine_lifecycle_timings_available ? "true" : "false");
      const auto append_lifecycle_timing = [&metric_fields, &cuda_timings](
          std::string_view name, std::uint64_t value) {
        metric_fields += ",\"" + std::string(name) + "\":";
        metric_fields += cuda_timings.engine_lifecycle_timings_available
            ? std::to_string(value) : "null";
      };
      append_lifecycle_timing("cuda_device_discovery_wall_us",
                              cuda_timings.cuda_device_discovery_wall_us);
      append_lifecycle_timing("cuda_context_init_wall_us",
                              cuda_timings.cuda_context_init_wall_us);
      append_lifecycle_timing("device_buffer_allocation_wall_us",
                              cuda_timings.device_buffer_allocation_wall_us);
      append_lifecycle_timing("cuda_event_creation_wall_us",
                              cuda_timings.cuda_event_creation_wall_us);
      append_lifecycle_timing("job_prepare_wall_us",
                              cuda_timings.job_prepare_wall_us);
      append_lifecycle_timing("matrix_prepare_cuda_event_us",
                              cuda_timings.matrix_prepare_cuda_event_us);
      append_lifecycle_timing("gpu_kernel_cuda_event_us",
                              cuda_timings.gpu_kernel_cuda_event_us);
      append_lifecycle_timing("host_to_device_wall_us",
                              cuda_timings.host_to_device_wall_us);
      append_lifecycle_timing("device_to_host_wall_us",
                              cuda_timings.device_to_host_wall_us);
      append_lifecycle_timing("helper_cpu_candidate_recheck_wall_us",
                              cuda_timings.helper_cpu_candidate_recheck_wall_us);
      append_lifecycle_timing("device_buffer_cleanup_wall_us",
                              cuda_timings.device_buffer_cleanup_wall_us);
      append_lifecycle_timing("cuda_event_cleanup_wall_us",
                              cuda_timings.cuda_event_cleanup_wall_us);
      if (cuda_timings.persistent_startup_timings) {
        const auto& value = *cuda_timings.persistent_startup_timings;
        metric_fields += ",\"persistent_cuda_startup\":{\"device_discovery_wall_us\":" +
            std::to_string(value.device_discovery_wall_us) +
            ",\"context_init_wall_us\":" + std::to_string(value.context_init_wall_us) +
            ",\"device_buffer_allocation_wall_us\":" +
            std::to_string(value.device_buffer_allocation_wall_us) +
            ",\"event_creation_wall_us\":" +
            std::to_string(value.event_creation_wall_us) + "}";
      }
      if (cuda_timings.persistent_request_timings) {
        const auto& value = *cuda_timings.persistent_request_timings;
        metric_fields += ",\"persistent_cuda_request\":{\"matrix_cache_hit\":" +
            std::string(value.matrix_cache_hit ? "true" : "false") +
            ",\"job_prepare_wall_us\":" + std::to_string(value.job_prepare_wall_us) +
            ",\"matrix_prepare_cuda_event_us\":" +
            std::to_string(value.matrix_prepare_cuda_event_us) +
            ",\"gpu_kernel_cuda_event_us\":" +
            std::to_string(value.gpu_kernel_cuda_event_us) +
            ",\"host_to_device_wall_us\":" +
            std::to_string(value.host_to_device_wall_us) +
            ",\"device_to_host_wall_us\":" +
            std::to_string(value.device_to_host_wall_us) +
            ",\"helper_cpu_candidate_recheck_wall_us\":" +
            std::to_string(value.helper_cpu_candidate_recheck_wall_us) +
            ",\"helper_verified_candidate_count\":" +
            std::to_string(value.helper_verified_candidate_count) + "}";
      }
      if (cuda_timings.persistent_ipc_timings) {
        const auto& value = *cuda_timings.persistent_ipc_timings;
        metric_fields += ",\"persistent_cuda_ipc\":{\"request_frame_send_wall_us\":" +
            std::to_string(value.request_frame_send_wall_us) +
            ",\"terminal_frame_receive_wait_wall_us\":" +
            std::to_string(value.terminal_frame_receive_wait_wall_us) +
            ",\"response_decode_wall_us\":" +
            std::to_string(value.response_decode_wall_us) + "}";
      }
    } else {
      metric_fields += ",\"cpu_search_us\":" + std::to_string(cpu_active_search_us);
    }
#endif
    event("search_metrics", metric_fields +
                            ",\"reason\":\"" + (stop_requested ? "shutdown" : failed ? "transport" :
                                 !controller.session().jobs().can_submit(*job) ? "job_replaced" :
                                 std::string(search_status_name(search_status))) + "\"");
    if (stop_requested) break;
    if (Clock::now() >= search_deadline &&
        (failed || controller.session().jobs().can_submit(*job))) {
      event(options.live_pool ? "runtime_limit" : "timeout",
            "\"job_id\":" + json_quote(job->id));
      exit_code = 4;
      failed = true;
    }
    if (failed || stop_requested) break;

    // Drain complete frames already queued before registering a submit.
    // The controller still rechecks job generation at request creation.
    while (!stop_requested && Clock::now() < search_deadline) {
      const auto ready = socket_ready(socket, 0);
      if (ready == Readiness::Timeout) break;
      if (ready == Readiness::Error) {
        controller.disconnected();
        failed = true;
        break;
      }
      OfflineStratumController::WorkEvents incoming;
      if (!receive_event(socket, controller, generation, incoming, search_deadline)) {
        failed = true;
        break;
      }
      emit_work_received_events(incoming, controller, generation);
      publish_job_generation();
      if (!controller.session().jobs().can_submit(*job)) break;
    }
    if (stop_requested) break;
    if (Clock::now() >= search_deadline &&
        (failed || controller.session().jobs().can_submit(*job))) {
      event("timeout", "\"job_id\":" + json_quote(job->id));
      exit_code = 4;
      failed = true;
    }
    if (failed) break;
    if (!controller.session().jobs().can_submit(*job)) {
      ++totals.stale;
      attempted_job_generation = job->generation;
      event("stale_candidate", "\"job_id\":" + json_quote(job->id) +
                                ",\"search_status\":\"" +
                                std::string(search_status_name(search_status)) +
                                "\",\"stale_candidates\":" +
                                std::to_string(totals.stale));
      continue;
    }
    if (search_status == SearchStatus::Timeout) {
      event("timeout", "\"job_id\":" + json_quote(job->id));
      exit_code = 4;
      failed = true;
      break;
    }
    if (search_status == SearchStatus::Cancelled) {
      std::cerr << "Search cancelled without a job replacement\n";
      failed = true;
      break;
    }
    if (search_status == SearchStatus::Exhausted) {
      if (options.live_pool) {
        if (!nonce_cursor.advance_exhausted_batch(batch_count)) {
          event("nonce_cursor_error", "\"job_id\":" + json_quote(job->id));
          totals.terminal_stop_reason = "nonce_cursor_error";
          exit_code = 3;
          failed = true;
          break;
        }
        save_live_nonce_progress();
        event("nonce_batch_exhausted", "\"job_id\":" + json_quote(job->id) +
                                         ",\"next_nonce\":" +
                                         std::to_string(nonce_cursor.next_nonce()));
      } else {
        attempted_job_generation = job->generation;
        event("range_exhausted", "\"job_id\":" + json_quote(job->id));
      }
      continue;
    }
    const auto* candidate = work->candidate();
    if (search_status != SearchStatus::Found || !candidate) {
      if (options.cuda_device && !cuda_diagnostic.empty()) {
        event("search_error", "\"device\":\"cuda\",\"code\":\"engine_failure\",\"message\":\"" +
                                  json_escape(cuda_diagnostic) + "\"");
        std::cerr << "CUDA search failed: " << cuda_diagnostic << '\n';
        totals.terminal_stop_reason = "engine_failure";
      } else {
        std::cerr << "Native CPU search returned an invalid state\n";
        totals.terminal_stop_reason = "invalid_work";
      }
      failed = true;
      break;
    }
    if (options.live_pool && !nonce_cursor.advance_after_candidate(candidate->nonce)) {
      event("nonce_cursor_error", "\"job_id\":" + json_quote(job->id));
      totals.terminal_stop_reason = "nonce_cursor_error";
      exit_code = 3;
      failed = true;
      break;
    }
    save_live_nonce_progress();

    const auto share_correlation_id = "share-" +
        std::to_string(++share_correlation_sequence);
    event("candidate", "\"job_id\":" + json_quote(job->id) + ",\"job_generation\":" +
                       std::to_string(job->generation) +
                       ",\"connection_generation\":" + std::to_string(generation) +
                       ",\"share_correlation_id\":\"" + share_correlation_id +
                       "\",\"device\":\"" +
                       (options.cuda_device ? "cuda" : "cpu") +
                       "\",\"cpu_recheck\":\"" +
                       (options.cuda_device ? "passed" : "not_applicable") +
                       "\",\"nonce\":\"" + nonce_hex(candidate->nonce) +
                       "\",\"header_hex\":\"" + hex(candidate->header) +
                       "\",\"digest_raw\":\"" + hex(candidate->digest) + "\"");

    // A failed/ambiguous write must never be replayed after reconnect.
    const auto key = job->id + ':' + hex(candidate->header);
    const bool duplicate = options.live_pool
        ? totals.ambiguous_submissions.contains(key)
        : !totals.submitted.insert(key).second;
    if (duplicate) {
      if (!options.live_pool) attempted_job_generation = job->generation;
      event("duplicate_candidate", "\"share_correlation_id\":\"" +
            share_correlation_id + "\",\"job_id\":" + json_quote(job->id) +
            ",\"job_generation\":" + std::to_string(job->generation));
      continue;
    }

    std::uint64_t submit_schedule_wait_us = 0U;
    if (options.live_pool && Clock::now() < next_submit_at) {
      const auto submit_schedule_started = Clock::now();
      bool candidate_stale = false;
      while (!stop_requested && Clock::now() < runtime_deadline &&
             Clock::now() < next_submit_at) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
            next_submit_at - Clock::now());
        const auto ready = socket_ready(socket, static_cast<int>((std::min)(
            remaining, std::chrono::milliseconds(25)).count()));
        if (ready == Readiness::Timeout) continue;
        if (ready == Readiness::Error) {
          controller.disconnected();
          failed = true;
          break;
        }
        OfflineStratumController::WorkEvents incoming;
        if (!receive_event(socket, controller, generation, incoming, runtime_deadline)) {
          failed = true;
          break;
        }
        emit_work_received_events(incoming, controller, generation);
        publish_job_generation();
        if (!controller.session().jobs().can_submit(*job)) {
          candidate_stale = true;
          break;
        }
      }
      submit_schedule_wait_us = elapsed_microseconds(Clock::now() - submit_schedule_started);
      if (failed || stop_requested) break;
      if (candidate_stale) {
        ++totals.stale;
        event("stale_candidate", "\"job_id\":" + json_quote(job->id) +
                                  ",\"share_correlation_id\":\"" + share_correlation_id +
                                  "\",\"stale_candidates\":" +
                                  std::to_string(totals.stale));
        continue;
      }
      if (Clock::now() >= runtime_deadline) break;
    }
    if (options.live_pool) refresh_stop_file_request(options.stop_file);
    if (stop_requested) break;

    if (options.live_pool &&
        (totals.ambiguous_submissions.size() >= Totals::max_ambiguous_submissions ||
         key.size() > Totals::max_ambiguous_submission_bytes -
                          totals.ambiguous_submission_bytes)) {
      event("ambiguous_submission_limit",
            "\"count_limit\":" + std::to_string(Totals::max_ambiguous_submissions) +
            ",\"byte_limit\":" +
                std::to_string(Totals::max_ambiguous_submission_bytes));
      totals.terminal_stop_reason = "ambiguous_submission_limit";
      std::cerr << "Too many unresolved share submissions; stopping to prevent replay\n";
      exit_code = 3;
      failed = true;
      break;
    }

    auto submit = work->make_mock_submit(controller, options.login);
    if (!submit) {
      // A notify may invalidate a candidate in the narrow interval after
      // the socket drain and before the controller creates the request.
      if (!controller.session().jobs().can_submit(*job)) {
        ++totals.stale;
        if (!options.live_pool) attempted_job_generation = job->generation;
        event("stale_candidate", "\"job_id\":" + json_quote(job->id) +
                                  ",\"search_status\":\"found\","
                                  "\"stale_candidates\":" +
                                  std::to_string(totals.stale));
        continue;
      }
      std::cerr << "Cannot register a submit for the current job\n";
      failed = true;
      break;
    }
    if (options.live_pool) {
      totals.ambiguous_submission_bytes += key.size();
      totals.ambiguous_submissions.insert(key);
    }
    event("submit_request", "\"job_id\":" + json_quote(job->id) +
          ",\"job_generation\":" + std::to_string(job->generation) +
          ",\"connection_generation\":" + std::to_string(generation) +
          ",\"share_correlation_id\":\"" + share_correlation_id +
          "\",\"nonce\":\"" + nonce_hex(candidate->nonce) +
          "\",\"submit_schedule_wait_us\":" + std::to_string(submit_schedule_wait_us));
    const auto submit_deadline = (std::min)(Clock::now() + request_budget, runtime_deadline);
    if (!send_before(socket, *submit, submit_deadline, stop_requested)) {
      event("submit_outcome_unknown", "\"reason\":\"unknown\",\"stage\":\"write\""
            ",\"job_id\":" + json_quote(job->id) + ",\"job_generation\":" +
            std::to_string(job->generation) + ",\"connection_generation\":" +
            std::to_string(generation) + ",\"share_correlation_id\":\"" +
            share_correlation_id + "\"");
      controller.disconnected();
      std::cerr << "Local mock submit write failed\n";
      failed = true;
      break;
    }
    if (!options.live_pool) attempted_job_generation = job->generation;
    else next_submit_at = Clock::now() + std::chrono::milliseconds(options.submit_interval_ms);
    event("submit_sent", "\"job_id\":" + json_quote(job->id) + ",\"nonce\":\"" +
                          nonce_hex(candidate->nonce) + "\",\"job_generation\":" +
                          std::to_string(job->generation) + ",\"connection_generation\":" +
                          std::to_string(generation) + ",\"share_correlation_id\":\"" +
                          share_correlation_id + "\"");

    const auto counters_before = controller.session().share_counters();
    const auto response_wait_started = Clock::now();
    bool share_response_observed = false;
    while (controller.pending_status().submit_pending != 0) {
      OfflineStratumController::WorkEvents incoming;
      if (!receive_event(socket, controller, generation, incoming, submit_deadline)) {
        if (!share_response_observed)
          event("submit_outcome_unknown", "\"reason\":\"unknown\",\"stage\":\"response_wait\""
                ",\"job_id\":" + json_quote(job->id) + ",\"job_generation\":" +
                std::to_string(job->generation) + ",\"connection_generation\":" +
                std::to_string(generation) + ",\"share_correlation_id\":\"" +
                share_correlation_id + "\",\"submit_response_wait_us\":" +
                std::to_string(elapsed_microseconds(Clock::now() - response_wait_started)));
        failed = true;
        break;
      }
      emit_work_received_events(incoming, controller, generation);
      publish_job_generation();
      if (incoming.shares_accepted) {
        const auto response_wait_us = elapsed_microseconds(Clock::now() - response_wait_started);
        event("submit_response", "\"outcome\":\"accepted\",\"share_correlation_id\":\"" +
              share_correlation_id + "\",\"submit_response_wait_us\":" +
              std::to_string(response_wait_us));
        event("share_accepted", "\"count\":" + std::to_string(incoming.shares_accepted) +
                                 ",\"wire_difficulty\":" + std::to_string(job->difficulty) +
                                 ",\"job_id\":" + json_quote(job->id) + ",\"job_generation\":" +
                                 std::to_string(job->generation) +
                                 ",\"connection_generation\":" + std::to_string(generation) +
                                 ",\"share_correlation_id\":\"" + share_correlation_id + "\"");
        share_response_observed = true;
        totals.accepted += incoming.shares_accepted;
        const auto weighted_difficulty =
            (job->difficulty / options.wire_scale) * 65536.0;
        if (std::isfinite(weighted_difficulty) && weighted_difficulty > 0)
          totals.accepted_wire_difficulty += weighted_difficulty * incoming.shares_accepted;
      }
      if (incoming.shares_rejected) {
        const auto response_wait_us = elapsed_microseconds(Clock::now() - response_wait_started);
        event("submit_response", "\"outcome\":\"rejected\",\"code\":\"unknown\",\"reason\":\"unknown\""
              ",\"share_correlation_id\":\"" + share_correlation_id +
              "\",\"submit_response_wait_us\":" + std::to_string(response_wait_us));
        event("share_rejected", "\"count\":" + std::to_string(incoming.shares_rejected) +
              ",\"code\":\"unknown\",\"reason\":\"unknown\",\"job_id\":" +
              json_quote(job->id) + ",\"job_generation\":" + std::to_string(job->generation) +
              ",\"connection_generation\":" + std::to_string(generation) +
              ",\"share_correlation_id\":\"" + share_correlation_id + "\"");
        share_response_observed = true;
        totals.rejected += incoming.shares_rejected;
      }
      if (incoming.shares_pool_errors) {
        const auto response_wait_us = elapsed_microseconds(Clock::now() - response_wait_started);
        event("submit_response", "\"outcome\":\"pool_error\",\"reason\":\"unknown\""
              ",\"share_correlation_id\":\"" + share_correlation_id +
              "\",\"submit_response_wait_us\":" + std::to_string(response_wait_us));
        event("share_pool_error", "\"count\":" + std::to_string(incoming.shares_pool_errors) +
              ",\"reason\":\"pool_error\",\"job_id\":" + json_quote(job->id) +
              ",\"job_generation\":" + std::to_string(job->generation) +
              ",\"connection_generation\":" + std::to_string(generation) +
              ",\"share_correlation_id\":\"" + share_correlation_id + "\"");
        share_response_observed = true;
        totals.pool_errors += incoming.shares_pool_errors;
      }
      if (incoming.shares_invalid) {
        event("share_classification", "\"class\":\"invalid\",\"count\":" +
              std::to_string(incoming.shares_invalid) + ",\"share_correlation_id\":\"" +
              share_correlation_id + "\"");
        totals.invalid += incoming.shares_invalid;
      }
      if (incoming.shares_low_difficulty) {
        event("share_classification", "\"class\":\"low_difficulty\",\"count\":" +
              std::to_string(incoming.shares_low_difficulty) + ",\"share_correlation_id\":\"" +
              share_correlation_id + "\"");
        totals.low_difficulty += incoming.shares_low_difficulty;
      }
      if (incoming.shares_duplicate) {
        event("share_classification", "\"class\":\"duplicate\",\"count\":" +
              std::to_string(incoming.shares_duplicate) + ",\"share_correlation_id\":\"" +
              share_correlation_id + "\"");
        totals.duplicate += incoming.shares_duplicate;
      }
      if (incoming.shares_stale) {
        event("share_classification", "\"class\":\"stale\",\"count\":" +
              std::to_string(incoming.shares_stale) + ",\"share_correlation_id\":\"" +
              share_correlation_id + "\"");
        totals.stale_replies += incoming.shares_stale;
      }
      if (incoming.shares_other_errors) {
        event("share_classification", "\"class\":\"other_pool_error\",\"count\":" +
              std::to_string(incoming.shares_other_errors) + ",\"share_correlation_id\":\"" +
              share_correlation_id + "\"");
        totals.other_errors += incoming.shares_other_errors;
      }
    }
    if (failed) break;
    event("submit_metrics", "\"job_id\":" + json_quote(job->id) +
          ",\"job_generation\":" + std::to_string(job->generation) +
          ",\"connection_generation\":" + std::to_string(generation) +
          ",\"share_correlation_id\":\"" + share_correlation_id +
          "\",\"submit_schedule_wait_us\":" + std::to_string(submit_schedule_wait_us) +
          ",\"submit_response_wait_us\":" + std::to_string(
              elapsed_microseconds(Clock::now() - response_wait_started)));
    if (options.live_pool) {
      const auto unresolved = totals.ambiguous_submissions.find(key);
      if (unresolved != totals.ambiguous_submissions.end()) {
        totals.ambiguous_submission_bytes -= unresolved->size();
        totals.ambiguous_submissions.erase(unresolved);
      }
    }
    const auto counters = controller.session().share_counters();
    if (counters.accepted == counters_before.accepted &&
        counters.rejected == counters_before.rejected &&
        counters.pool_errors == counters_before.pool_errors) {
      if (!share_response_observed)
        event("submit_outcome_unknown", "\"reason\":\"unknown\",\"stage\":\"response_accounting\""
              ",\"job_id\":" + json_quote(job->id) + ",\"job_generation\":" +
              std::to_string(job->generation) + ",\"connection_generation\":" +
              std::to_string(generation) + ",\"share_correlation_id\":\"" +
              share_correlation_id + "\"");
      std::cerr << "Submit response did not update share accounting\n";
      failed = true;
      break;
    }
  }
  if (options.live_pool && !options.continuous && !failed && !stop_requested &&
      Clock::now() >= runtime_deadline && totals.responses() < options.response_goal) {
    event("runtime_limit", "\"responses\":" + std::to_string(totals.responses()));
    exit_code = 4;
  }
  if (options.live_pool && !options.continuous && Clock::now() >= runtime_deadline &&
      totals.responses() < options.response_goal && !stop_requested) {
    exit_code = 4;
    failed = false;
  }
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
  if (options.cuda_device && options.cuda_engine_mode == "persistent" &&
      cuda_search_engine) {
    auto* persistent_engine =
        static_cast<pepepow::PersistentCudaSearchEngine*>(cuda_search_engine.get());
    if (const auto teardown = persistent_engine->shutdown_with_timings()) {
      event("persistent_cuda_teardown",
            "\"persistent_cuda_teardown_timings\":{\"device_buffer_cleanup_wall_us\":" +
                std::to_string(teardown->device_buffer_cleanup_wall_us) +
                ",\"cuda_event_cleanup_wall_us\":" +
                std::to_string(teardown->cuda_event_cleanup_wall_us) + "}");
    }
  }
#endif
  return !options.continuous && !failed &&
                 totals.responses() >= options.response_goal ? 0 : exit_code;
}

int run(const Options& options) {
  StopFileWatcher stop_file_watcher;
  if (!stop_file_watcher.start(options.stop_file)) {
    std::cerr << "Could not start the stop-file watcher; refusing to start the live session\n";
    return 5;
  }
#ifdef _WIN32
  WSADATA winsock{};
  if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0) {
    std::cerr << "Cannot initialize Winsock\n";
    return 5;
  }
#endif
  using namespace pepepow::socket_io;
  OfflineStratumController controller;
  Totals totals;
  pepepow::CpuWorkerPool cpu(options.workers);
  const auto run_started = Clock::now();
  const auto runtime_deadline = options.live_pool && !options.continuous
      ? run_started + std::chrono::seconds(options.max_runtime_seconds)
      : Deadline::max();
  if (options.live_pool) {
    std::string fields = "\"endpoint\":\"" +
        format_stratum_tcp_endpoint(*options.endpoint) + "\",\"mode\":\"" +
        std::string(options.mode) + "\",\"threads\":" + std::to_string(options.workers) +
        ",\"continuous\":" + (options.continuous ? "true" : "false") +
        ",\"retries\":" + std::to_string(options.retries) +
        ",\"submit_interval_ms\":" + std::to_string(options.submit_interval_ms) +
        ",\"device\":\"" + (options.cuda_device ? "cuda" : "cpu") + "\"" +
        ",\"process_startup_us\":" +
            std::to_string(elapsed_microseconds(Clock::now() - process_started_at));
    if (options.cuda_device)
      fields += ",\"cuda_engine_mode\":\"" +
          std::string(options.cuda_engine_mode) + "\"";
    if (!options.continuous) {
      fields += ",\"response_goal\":" + std::to_string(options.response_goal) +
          ",\"max_runtime_seconds\":" + std::to_string(options.max_runtime_seconds);
    }
    event("run_started", fields);
  }
  int exit_code = 1;
  auto backoff = std::chrono::milliseconds(options.backoff_ms);
  bool opened_session = false;
  for (unsigned attempt = 0; attempt <= options.retries && !stop_requested; ++attempt) {
    if (Clock::now() >= runtime_deadline) {
      exit_code = 4;
      break;
    }
    unsigned port = options.port;
    std::uint64_t connection_setup_us = 0U;
    const auto connection_started = Clock::now();
    std::string transport = "127.0.0.1";
    Socket socket = invalid_socket;
    pepepow::socket_io::StratumConnectResult connect_result{};
    if (options.live_pool) {
      const auto& endpoint = options.fallback_endpoint && attempt % 2
          ? *options.fallback_endpoint : *options.endpoint;
      transport = format_stratum_tcp_endpoint(endpoint);
      port = endpoint.port;
      const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
          runtime_deadline - Clock::now());
      connect_result = connect_stratum_tcp_endpoint(endpoint,
          (std::min)(remaining, std::chrono::milliseconds(2000)));
      socket = connect_result.socket;
    } else {
      port = options.fallback_port && attempt % 2 ? options.fallback_port : options.port;
      socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    }
    connection_setup_us = elapsed_microseconds(Clock::now() - connection_started);
    const auto report_live_connect_failure = [&]() {
      if (!options.live_pool || stop_requested || Clock::now() >= runtime_deadline) return;
      std::string details = "\"endpoint\":\"" + transport +
          "\",\"attempt\":" + std::to_string(attempt + 1) +
          ",\"connection_setup_us\":" + std::to_string(connection_setup_us) +
          ",\"stage\":\"" + std::string(connect_result.failure_stage) +
          "\",\"reason\":\"" + std::string(connect_result.failure_reason) + "\"";
      if (connect_result.error_code != 0)
        details += ",\"error_code\":" + std::to_string(connect_result.error_code);
      event("connect_failed", details);

      if (connect_result.failure_stage == "resolve")
        std::cerr << "Could not resolve the Stratum TCP endpoint";
      else if (connect_result.failure_stage == "socket")
        std::cerr << "Could not create a socket for the Stratum TCP endpoint";
      else
        std::cerr << "Could not connect to the Stratum TCP endpoint";
      if (connect_result.failure_reason == "timeout") std::cerr << " (timed out)";
      else if (connect_result.failure_reason == "busy")
        std::cerr << " (another resolver request is pending)";
      if (connect_result.error_code != 0)
        std::cerr << " (error code " << connect_result.error_code << ")";
      std::cerr << '\n';
    };
    if (socket != invalid_socket) {
      bool connected = true;
      if (!options.live_pool) {
        sockaddr_in remote{};
        remote.sin_family = AF_INET;
        remote.sin_port = htons(static_cast<std::uint16_t>(port));
        remote.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        connected = pepepow::cli::connect_local_with_timeout(socket, remote, 2000);
      }
      if (connected && set_nonblocking(socket) && !stop_requested) {
        controller.connected();
        event("connected", "\"transport\":\"" + transport + "\",\"port\":" + std::to_string(port) +
                           ",\"mode\":\"" + std::string(options.mode) +
                           "\",\"connection_setup_us\":" + std::to_string(connection_setup_us) +
                           ",\"connection_generation\":" +
                           std::to_string(controller.session().session_generation()));
        opened_session = true;
        exit_code = mine_session(socket, controller, options, totals, cpu,
                                 transport, runtime_deadline);
        if (controller.pending_status().connected) controller.disconnected();
      } else if (options.live_pool && connect_result.failure_stage[0] != '\0') {
        report_live_connect_failure();
      } else {
        if (!stop_requested && Clock::now() < runtime_deadline) {
          std::cerr << (options.live_pool ? "Could not connect to the Stratum TCP endpoint\n" :
                                            "Could not connect to the specified 127.0.0.1 port\n");
        }
      }
      close_socket(socket);
    } else {
      report_live_connect_failure();
    }
    if (exit_code != 1 || attempt == options.retries || stop_requested) break;
    event("retry_wait", "\"backoff_ms\":" + std::to_string(backoff.count()) +
          ",\"planned_backoff_us\":" + std::to_string(
              std::chrono::duration_cast<std::chrono::microseconds>(backoff).count()));
    const auto until = Clock::now() + backoff;
    const auto backoff_started = Clock::now();
    while (!stop_requested && Clock::now() < until && Clock::now() < runtime_deadline)
      std::this_thread::sleep_until(std::min(until, Clock::now() + std::chrono::milliseconds(25)));
    event("reconnect_backoff_complete", "\"actual_backoff_us\":" +
          std::to_string(elapsed_microseconds(Clock::now() - backoff_started)));
    backoff = std::min(backoff * 2, std::chrono::milliseconds(2000));
  }
  stop_file_watcher.stop();
  if (stop_file_error) {
    std::cerr << "Could not inspect the configured stop file; the session was stopped\n";
  }
  if (opened_session || options.live_pool) {
    const auto elapsed = std::chrono::duration<double>(Clock::now() - run_started).count();
    const auto active_search_seconds = std::chrono::duration<double>(
        totals.active_search_elapsed).count();
    if (options.live_pool) {
      const std::string stop_reason = stop_file_error ? "stop_file_error" :
          stop_file_requested ? "stop_file" : stop_requested ? "signal" :
          (!options.continuous && totals.responses() >= options.response_goal)
              ? "response_goal" :
          (!options.continuous && exit_code == 4) ? "runtime_limit" :
          !totals.terminal_stop_reason.empty() ? totals.terminal_stop_reason :
          opened_session ? "transport_or_protocol" : "connect_failed";
      event("summary", "\"accepted\":" + std::to_string(totals.accepted) +
                       ",\"rejected\":" + std::to_string(totals.rejected) +
                       ",\"pool_errors\":" + std::to_string(totals.pool_errors) +
                       ",\"stale_candidates\":" + std::to_string(totals.stale) +
                       ",\"invalid\":" + std::to_string(totals.invalid) +
                       ",\"low_difficulty\":" + std::to_string(totals.low_difficulty) +
                       ",\"duplicate\":" + std::to_string(totals.duplicate) +
                       ",\"stale_replies\":" + std::to_string(totals.stale_replies) +
                       ",\"other_errors\":" + std::to_string(totals.other_errors) +
                       ",\"hashes\":" + std::to_string(totals.hashes) +
                       ",\"local_hashrate_hps\":" +
                       (totals.active_search_fully_measured && active_search_seconds > 0
                           ? pepepow::json_number(totals.hashes / active_search_seconds) : "null") +
                       ",\"average_active_search_rate_hps\":" +
                       (totals.active_search_fully_measured && active_search_seconds > 0
                           ? pepepow::json_number(totals.hashes / active_search_seconds) : "null") +
                       ",\"whole_session_hashrate_hps\":" +
                       pepepow::json_number(elapsed > 0 ? totals.hashes / elapsed : 0) +
                       ",\"active_search_timing_status\":\"" +
                       (totals.active_search_fully_measured ? "measured" : "unavailable") + "\"" +
                       ",\"accepted_wire_difficulty_sum\":" +
                       std::to_string(totals.accepted_wire_difficulty) +
                       ",\"difficulty_weighted_accepted_hashrate_hps\":" +
                       pepepow::json_number(elapsed > 0 ? totals.accepted_wire_difficulty / elapsed : 0) +
                       ",\"elapsed_seconds\":" + pepepow::json_number(elapsed) +
                       ",\"stop_reason\":\"" + stop_reason + "\"");
    } else {
      event("summary", "\"accepted\":" + std::to_string(totals.accepted) +
                       ",\"rejected\":" + std::to_string(totals.rejected) +
                       ",\"pool_errors\":" + std::to_string(totals.pool_errors) +
                       ",\"stale_candidates\":" + std::to_string(totals.stale));
    }
  }
#ifdef _WIN32
  WSACleanup();
#endif
  return stop_file_error ? 5 : stop_requested ? 130 : exit_code;
}
}  // namespace

int main(int argc, char** argv) {
  const auto process_started = pepepow::SearchClock::now();
  if (argc >= 2 && std::string_view(argv[1]) == "--benchmark")
    return pepepow::run_cpu_benchmark(argc - 1, argv + 1, process_started);
  const bool general_help = argc == 2 && std::string_view(argv[1]) == "--help";
#ifdef PEPEPOW_ENABLE_LIVE_POOL_MINER
  const bool live_help = argc == 3 && std::string_view(argv[1]) == "--mine" &&
                         std::string_view(argv[2]) == "--help";
#else
  constexpr bool live_help = false;
#endif
  if (general_help || live_help) {
    std::cout << "Usage: offline_stratum_miner PORT LOGIN START COUNT EXTRANONCE2 "
                 "[--responses N] [--max-ms N] [--scale N] [--retries N]\n"
                 "       [--fallback-port PORT] [--backoff-ms N] [--mode POOL|SOLO] [--threads N]\n"
                 "       offline_stratum_miner --benchmark [--threads N|all] [--seconds N]\n"
                 "--threads accepts 1..256 (default 1); all is available in benchmark mode.\n"
                 "Benchmark mode is offline and never opens a pool connection. Ctrl+C stops cooperatively.\n"
                 "Connects only to IPv4 127.0.0.1; requires a local mock server.\n"
                 "Search uses pinned Core HooHash; no public pool endpoint is accepted.\n";
#ifdef PEPEPOW_ENABLE_LIVE_POOL_MINER
#ifdef PEPEPOW_SESSION_WAIT_RESEARCH
    std::cout << "\nResearch mode accepts only stratum+tcp://127.0.0.1:PORT, "
                 "including fallback endpoints. Use a local mock server.\n"
                 "Run --mine with explicit login, mode, threads and limits. "
                 "No public endpoint is accepted.\n";
#elif defined(PEPEPOW_WATCHER_PAIR_RESEARCH)
    std::cout << "\nWatcher comparison research mode accepts only "
                 "stratum+tcp://127.0.0.1:PORT, including fallback endpoints.\n";
#ifdef PEPEPOW_RESEARCH_STOP_AWARE_WATCH
    std::cout << "Watcher variant: stop-aware\n";
#else
    std::cout << "Watcher variant: sleep-control\n";
#endif
#else
#ifdef PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH
    std::cout << "\nExplicit live mode (public TCP only; no TLS):\n"
                 "  pepepow-live-miner --mine --endpoint stratum+tcp://HOST:PORT "
                 "(--login ADDRESS[.WORKER] | --login-env VARIABLE) "
                 "--extranonce2 HEX --mode POOL|SOLO\n"
                 "      --threads N (--continuous | --responses N --max-runtime-seconds 10..604800)\n"
                 "      [--batch-size N] [--submit-interval-ms 100..10000] [--scale N]\n"
                 "      [--retries N] [--fallback-endpoint stratum+tcp://HOST:PORT]\n"
                 "      [--stop-file PATH]\n"
                 "      [--device cpu|cuda --cuda-engine PATH --cpu-oracle PATH]\n"
                 "      [--cuda-batch-size 1..256] (Windows persistent also accepts 512 or 1024)\n"
                 "      [--cuda-engine-mode one-shot|persistent] [--cuda-process-guard PATH]\n"
                 "Continuous mode runs until --stop-file, Ctrl+C, or an unrecoverable error; it has no share or time cap.\n"
                 "CUDA candidates are checked again by the pinned-Core CPU path.\n"
                 "--login-env reads the login from the named environment variable and never logs its value.\n"
                 "Creating the --stop-file path requests a graceful session stop; the miner does not delete it.\n"
                 "The public endpoint is contacted only with the explicit --mine command.\n";
#else
    std::cout << "\nExplicit live CPU mode (public TCP only; no TLS):\n"
                 "  pepepow-live-cpu-miner --mine --endpoint stratum+tcp://HOST:PORT "
                 "(--login ADDRESS[.WORKER] | --login-env VARIABLE) "
                 "--extranonce2 HEX --mode POOL|SOLO\n"
                 "      --threads N (--continuous | --responses N --max-runtime-seconds 10..604800)\n"
                 "      [--batch-size N] [--submit-interval-ms 100..10000] [--scale N]\n"
                 "      [--retries N] [--fallback-endpoint stratum+tcp://HOST:PORT]\n"
                 "      [--stop-file PATH]\n"
                 "Continuous mode runs until --stop-file, Ctrl+C, or an unrecoverable error; it has no share or time cap.\n"
                 "--login-env reads the login from the named environment variable and never logs its value.\n"
                 "Creating the --stop-file path requests a graceful session stop; the miner does not delete it.\n"
                 "The public endpoint is contacted only with the explicit --mine command.\n";
#endif
#endif
#ifndef PEPEPOW_SESSION_WAIT_RESEARCH
    std::cout << "      [--socket-wait poll|event] (default poll; event requires 127.0.0.1)\n"
                 "Event mode uses Windows socket events and falls back to poll if unavailable.\n";
#endif
#endif
    return 0;
  }
#ifdef PEPEPOW_ENABLE_LIVE_POOL_MINER
  if (argc >= 2 && std::string_view(argv[1]) == "--mine") {
    Options options;
    if (!parse_live_options(argc, argv, options)) {
      std::cerr << "Invalid live-mining arguments; run --help for usage\n";
      return 2;
    }
    std::signal(SIGINT, request_stop);
    std::signal(SIGTERM, request_stop);
#ifdef SIGBREAK
    std::signal(SIGBREAK, request_stop);
#endif
    return run(options);
  }
#endif
  Options options;
  if (!parse_options(argc, argv, options)) {
    std::cerr << "Invalid arguments; run --help for usage\n";
    return 2;
  }
  std::signal(SIGINT, request_stop);
  std::signal(SIGTERM, request_stop);
  return run(options);
}
