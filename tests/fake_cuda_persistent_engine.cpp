#include "pepepow/cuda_engine_ipc_frame.hpp"
#include "pepepow/cuda_engine_ipc_protocol.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

using namespace pepepow::cuda_engine_ipc;
using namespace std::chrono_literals;

std::size_t read_stdin(std::uint8_t* destination, std::size_t size) {
  const auto count = std::fread(destination, 1, size, stdin);
  if (count == 0 && std::ferror(stdin)) throw FrameError("fake engine stdin read failed");
  return count;
}

std::size_t write_stdout(const std::uint8_t* source, std::size_t size) {
  const auto count = std::fwrite(source, 1, size, stdout);
  if (count == 0 || (count < size && std::ferror(stdout))) {
    throw FrameError("fake engine stdout write failed");
  }
  return count;
}

void send(std::string_view body) {
  write_frame(write_stdout, body);
  if (std::fflush(stdout) != 0) throw FrameError("fake engine stdout flush failed");
}

SearchResponse cancelled_response(const SearchRequest& request) {
  const auto& work = request.work();
  SearchResponse response{request.engine_instance_id(), request.request_id(),
                          work.connection_generation(), work.job_generation(),
                          work.job_id(), TerminalStatus::Cancelled, 0, {},
                          std::nullopt, std::nullopt};
  response.persistent_timings =
      PersistentCudaRequestTimings{false, 0, 0, 0, 0, 0, 0, 0};
  return response;
}

SearchResponse complete_response(const SearchRequest& request, bool mismatch_request,
                                 bool mismatch_engine, bool include_candidate,
                                 bool mismatch_candidate_digest, bool candidate_last,
                                 const std::optional<std::array<std::uint8_t, 32>>& digest) {
  const auto& work = request.work();
  std::vector<Candidate> candidates;
  if (include_candidate) {
    const auto nonce = candidate_last
        ? static_cast<std::uint32_t>(work.nonce_start() + work.nonce_count() - 1U)
        : work.nonce_start();
    Candidate candidate{nonce, digest.value_or(std::array<std::uint8_t, 32>{})};
    if (mismatch_candidate_digest) candidate.digest.fill(0xffU);
    candidates.push_back(candidate);
  }
  SearchResponse response{
      mismatch_engine ? "other-engine" : request.engine_instance_id(),
      request.request_id() + static_cast<std::uint64_t>(mismatch_request),
      work.connection_generation(), work.job_generation(), work.job_id(),
      TerminalStatus::Complete, work.nonce_count(), std::move(candidates),
      std::nullopt, std::nullopt};
  response.persistent_timings =
      PersistentCudaRequestTimings{true, 21, 22, 23, 24, 25, 26,
                                   static_cast<std::uint64_t>(include_candidate)};
  return response;
}

bool has_mode(int argc, char** argv, const char* mode) {
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], mode) == 0) return true;
  }
  return false;
}

std::uint64_t current_process_id() {
#ifdef _WIN32
  return static_cast<std::uint64_t>(GetCurrentProcessId());
#else
  return static_cast<std::uint64_t>(getpid());
#endif
}

unsigned increment_start_counter(const std::filesystem::path& path) {
  unsigned count = 0;
  {
    std::ifstream input(path);
    if (input) input >> count;
  }
  ++count;
  std::ofstream output(path, std::ios::trunc);
  if (!output || !(output << count)) {
    throw std::runtime_error("could not update fake engine startup counter");
  }
  return count;
}

int run(int argc, char** argv) {
#ifdef _WIN32
  if (_setmode(_fileno(stdin), _O_BINARY) == -1 ||
      _setmode(_fileno(stdout), _O_BINARY) == -1) {
    throw FrameError("fake engine could not set binary standard streams");
  }
#endif
  const bool bad_version = has_mode(argc, argv, "--bad-version");
  const bool crash_on_search = has_mode(argc, argv, "--crash-on-search");
  const bool malformed_after_ready = has_mode(argc, argv, "--malformed-after-ready");
  const bool mismatch_request = has_mode(argc, argv, "--mismatch-request");
  const bool mismatch_engine = has_mode(argc, argv, "--mismatch-engine");
  const bool protocol_error = has_mode(argc, argv, "--protocol-error");
  const bool engine_error_after_cancel =
      has_mode(argc, argv, "--engine-error-after-cancel");
  const bool late_cancel_ack = has_mode(argc, argv, "--late-cancel-ack");
  const bool late_cancel_ack_after_result =
      has_mode(argc, argv, "--late-cancel-ack-after-next-result");
  const bool candidate_on_search = has_mode(argc, argv, "--candidate-on-search");
  const bool mismatch_candidate_digest =
      has_mode(argc, argv, "--mismatch-candidate-digest");
  const bool candidate_last = has_mode(argc, argv, "--candidate-last");
  std::optional<std::array<std::uint8_t, 32>> candidate_digest;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--candidate-digest-hex") == 0) {
      candidate_digest = protocol_detail::decode_hex<32>(
          protocol_detail::JsonParser(protocol_detail::quote_json(argv[i + 1])).parse());
      break;
    }
  }
  const bool withhold_shutdown_ack = has_mode(argc, argv, "--withhold-shutdown-ack");
  std::filesystem::path shutdown_pid_file;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--shutdown-pid-file") == 0) {
      shutdown_pid_file = argv[i + 1];
      break;
    }
  }
  unsigned delayed_search_ms = 0U;
  unsigned cancel_ack_delay_ms = 0U;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--delay-search-ms") == 0) {
      char* end = nullptr;
      const auto parsed = std::strtoul(argv[i + 1], &end, 10);
      if (end == argv[i + 1] || *end != '\0' || parsed > 5'000U)
        throw std::runtime_error("invalid fake search delay");
      delayed_search_ms = static_cast<unsigned>(parsed);
      break;
    }
    if (std::strcmp(argv[i], "--cancel-ack-delay-ms") == 0) {
      char* end = nullptr;
      const auto parsed = std::strtoul(argv[i + 1], &end, 10);
      if (end == argv[i + 1] || *end != '\0' || parsed > 5'000U)
        throw std::runtime_error("invalid fake cancel acknowledgement delay");
      cancel_ack_delay_ms = static_cast<unsigned>(parsed);
      break;
    }
  }
  bool cancellation_fixture_consumed = false;
  std::optional<std::string> late_ack_pending;

  bool fail_second_start = false;
  bool withhold_second_ready = false;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::strcmp(argv[i], "--fail-second-ready") == 0) {
      fail_second_start = increment_start_counter(argv[i + 1]) == 2;
      break;
    }
    if (std::strcmp(argv[i], "--withhold-second-ready") == 0) {
      withhold_second_ready = increment_start_counter(argv[i + 1]) == 2;
      break;
    }
  }

  if (bad_version || fail_second_start) {
    send("{\"protocol_version\":99,\"type\":\"ready\"}");
    return 0;
  }
  if (withhold_second_ready) {
    for (;;) std::this_thread::sleep_for(1s);
  }
  send(encode_ready_message(ReadyMessage{
      PersistentCudaStartupTimings{11, 12, 13, 14}}));

  std::optional<SearchRequest> cancelled_search;
  for (;;) {
    auto body = read_frame(read_stdin);
    if (!body) return 0;
    auto message = parse_client_message(*body);
    if (std::holds_alternative<SearchRequest>(message)) {
      auto request = std::get<SearchRequest>(std::move(message));
      if (crash_on_search) return 23;
      if (malformed_after_ready) {
        send("{\"protocol_version\":1,\"type\":\"search_result\"");
        continue;
      }
      if (protocol_error) {
        send(std::string("{\"protocol_version\":1,\"type\":\"protocol_error\",\"engine_instance_id\":") +
             protocol_detail::quote_json(request.engine_instance_id()) +
             ",\"request_id\":" + protocol_detail::decimal(request.request_id()) +
             ",\"code\":\"cuda_runtime\"}");
        continue;
      }
      if ((has_mode(argc, argv, "--wait-for-cancel") ||
           engine_error_after_cancel) &&
          !cancellation_fixture_consumed) {
        cancellation_fixture_consumed = true;
        cancelled_search = std::move(request);
        continue;
      }
      if (delayed_search_ms != 0U)
        std::this_thread::sleep_for(std::chrono::milliseconds(delayed_search_ms));
      send(encode_search_response(
          complete_response(request, mismatch_request, mismatch_engine,
                            candidate_on_search, mismatch_candidate_digest,
                            candidate_last, candidate_digest)));
      if (late_ack_pending) {
        send(*late_ack_pending);
        late_ack_pending.reset();
      }
      continue;
    }
    if (std::holds_alternative<CancelRequest>(message)) {
      const auto request = std::get<CancelRequest>(std::move(message));
      const auto ack = std::string("{\"protocol_version\":1,\"type\":\"cancel_ack\",\"engine_instance_id\":") +
          protocol_detail::quote_json(request.engine_instance_id) +
          ",\"request_id\":" + protocol_detail::decimal(request.request_id) + "}";
      if (cancelled_search && cancelled_search->request_id() == request.request_id) {
        const auto terminal = encode_search_response(cancelled_response(*cancelled_search));
        if (engine_error_after_cancel) {
          send(std::string("{\"protocol_version\":1,\"type\":\"protocol_error\",\"engine_instance_id\":") +
               protocol_detail::quote_json(cancelled_search->engine_instance_id()) +
               ",\"request_id\":" +
               protocol_detail::decimal(cancelled_search->request_id()) +
               ",\"code\":\"cuda_runtime\"}");
          std::this_thread::sleep_for(
              std::chrono::milliseconds(cancel_ack_delay_ms));
          send(ack);
        } else if (late_cancel_ack_after_result) {
          send(terminal);
          late_ack_pending = ack;
        } else if (late_cancel_ack) {
          send(terminal);
          std::this_thread::sleep_for(25ms);
          send(ack);
        } else {
          send(ack);
          send(terminal);
        }
        cancelled_search.reset();
      } else {
        send(ack);
      }
      continue;
    }
    const auto request = std::get<ShutdownRequest>(std::move(message));
    if (withhold_shutdown_ack) {
      if (shutdown_pid_file.empty()) {
        throw std::runtime_error("withheld shutdown acknowledgement requires a PID file");
      }
      std::ofstream output(shutdown_pid_file, std::ios::trunc);
      if (!output || !(output << current_process_id())) {
        throw std::runtime_error("could not write fake engine shutdown PID");
      }
      output.flush();
      if (!output) throw std::runtime_error("could not flush fake engine shutdown PID");
      output.close();
      for (;;) std::this_thread::sleep_for(1s);
    }
    send(encode_shutdown_ack(ShutdownAck{
        request.engine_instance_id,
        PersistentCudaTeardownTimings{31, 32}}));
    return 0;
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& error) {
    std::cerr << "fake persistent engine: " << error.what() << '\n';
    return 2;
  }
}
