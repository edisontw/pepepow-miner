#include "pepepow/cuda_engine_ipc_protocol.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using namespace pepepow::cuda_engine_ipc;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

template <typename Function>
void require_protocol_error(Function&& action, const char* message) {
  bool threw = false;
  try {
    action();
  } catch (const ProtocolError&) {
    threw = true;
  }
  require(threw, message);
}

SearchRequest request(std::uint64_t id = 1, std::uint64_t connection = 4,
                      std::uint64_t generation = 9, std::uint32_t nonce_start = 40,
                      std::uint64_t nonce_count = 4) {
  std::array<std::uint8_t, 80> header{};
  std::array<std::uint8_t, 32> target{};
  header[0] = 0x12;
  target[31] = 0x34;
  return SearchRequest(
      "engine-a", id,
      ImmutableWorkSnapshot("job-λ", connection, generation, header, target,
                            nonce_start, nonce_count));
}

SearchResponse complete_for(const SearchRequest& request_value) {
  SearchResponse response;
  response.engine_instance_id = request_value.engine_instance_id();
  response.request_id = request_value.request_id();
  response.connection_generation = request_value.work().connection_generation();
  response.job_generation = request_value.work().job_generation();
  response.job_id = request_value.work().job_id();
  response.status = TerminalStatus::Complete;
  response.processed_nonce_count = request_value.work().nonce_count();
  response.candidates.push_back(Candidate{request_value.work().nonce_start() + 1, {}});
  return response;
}

void test_search_message_round_trip_and_strict_schema() {
  const auto original = request();
  const auto encoded = encode_search_request(original);
  const auto decoded = parse_client_message(encoded);
  const auto* parsed = std::get_if<SearchRequest>(&decoded);
  require(parsed != nullptr, "search request parsed as the wrong message type");
  require(parsed->engine_instance_id() == original.engine_instance_id(),
          "engine instance identity changed in the round trip");
  require(parsed->request_id() == original.request_id(),
          "request correlation changed in the round trip");
  require(parsed->work().job_id() == original.work().job_id(),
          "job identity changed in the round trip");
  require(parsed->work().header() == original.work().header(),
          "immutable header changed in the round trip");
  require(parsed->work().target() == original.work().target(),
          "immutable target changed in the round trip");
  require(parsed->work().nonce_start() == original.work().nonce_start() &&
              parsed->work().nonce_count() == original.work().nonce_count(),
          "nonce range changed in the round trip");

  auto unknown_field = encoded;
  unknown_field.insert(unknown_field.size() - 1, ",\"extra\":1");
  require_protocol_error([&] { (void)parse_client_message(unknown_field); },
                         "unknown protocol field was accepted");

  auto fractional_integer = encoded;
  const auto request_id = fractional_integer.find("\"request_id\":1");
  require(request_id != std::string::npos, "request fixture lacks request ID");
  fractional_integer.replace(request_id, std::string("\"request_id\":1").size(),
                             "\"request_id\":1.0");
  require_protocol_error([&] { (void)parse_client_message(fractional_integer); },
                         "fractional request ID was accepted");

  auto duplicate_key = encoded;
  duplicate_key.insert(1, "\"protocol_version\":1,");
  require_protocol_error([&] { (void)parse_client_message(duplicate_key); },
                         "duplicate JSON key was accepted");

  auto invalid_utf8 = encoded;
  const auto job = invalid_utf8.find("job-\xce\xbb");
  require(job != std::string::npos, "UTF-8 fixture lacks its multibyte job ID");
  invalid_utf8[job + 4] = static_cast<char>(0xff);
  require_protocol_error([&] { (void)parse_client_message(invalid_utf8); },
                         "invalid UTF-8 protocol body was accepted");

  require_protocol_error(
      [] { (void)parse_client_message(std::string(kMaxFrameBytes + 1, 'x')); },
      "oversized JSON body was accepted");
}

void test_nonce_range_full_space_and_boundaries() {
  const auto full_space = request(1, 0, 0, 0, kNonceSpace);
  const auto full_response = complete_for(full_space);
  const auto full_decoded = parse_engine_message(encode_search_response(full_response));
  const auto* parsed_full = std::get_if<SearchResponse>(&full_decoded);
  require(parsed_full != nullptr, "full nonce-space result parsed as the wrong type");
  validate_response_for_request(full_space, *parsed_full);
  (void)request(1, 0, 0, UINT32_MAX, 1);
  require_protocol_error(
      [] { (void)request(1, 0, 0, UINT32_MAX, 2); },
      "nonce range wrapping beyond uint32 space was accepted");
  require_protocol_error(
      [] { (void)request(1, 0, 0, 0, 0); },
      "empty nonce range was accepted");
}

void test_large_batch_frame_and_nonce_boundary() {
  for (const std::uint32_t batch : {512U, 1024U}) {
    const auto sent = request(17, 4, 9, UINT32_MAX - batch + 1U, batch);
    auto response = complete_for(sent);
    response.candidates.clear();
    for (std::uint32_t offset = 0; offset < batch; ++offset)
      response.candidates.push_back(Candidate{sent.work().nonce_start() + offset, {}});
    const auto encoded = encode_search_response(response);
    require(encoded.size() < kMaxFrameBytes, "large batch exceeds frame budget");
    const auto message = parse_engine_message(encoded);
    const auto* parsed = std::get_if<SearchResponse>(&message);
    require(parsed && parsed->candidates.size() == batch &&
                parsed->candidates.back().nonce == UINT32_MAX,
            "large batch lost boundary candidates");
    validate_response_for_request(sent, *parsed);
    auto wrong_generation = *parsed;
    ++wrong_generation.job_generation;
    require_protocol_error([&] { validate_response_for_request(sent, wrong_generation); },
                           "large batch accepted a different generation");
  }
}

void test_response_correlation_and_candidate_bounds() {
  const auto sent = request(7);
  const auto original = complete_for(sent);
  const auto encoded = encode_search_response(original);
  const auto decoded = parse_engine_message(encoded);
  const auto* parsed = std::get_if<SearchResponse>(&decoded);
  require(parsed != nullptr, "search response parsed as the wrong message type");
  validate_response_for_request(sent, *parsed);

  auto wrong_request = original;
  ++wrong_request.request_id;
  require_protocol_error([&] { validate_response_for_request(sent, wrong_request); },
                         "mismatched request ID was accepted");

  auto duplicate_candidate = original;
  duplicate_candidate.candidates.push_back(duplicate_candidate.candidates.front());
  require_protocol_error(
      [&] { validate_response_for_request(sent, duplicate_candidate); },
      "duplicate candidate nonce was accepted");

  auto candidate_outside_processed = original;
  candidate_outside_processed.processed_nonce_count = 1;
  require_protocol_error(
      [&] { validate_response_for_request(sent, candidate_outside_processed); },
      "candidate outside processed nonce prefix was accepted");

  auto partial_found = original;
  partial_found.processed_nonce_count = 2;
  const auto partial_found_body = encode_search_response(partial_found);
  const auto partial_found_message = parse_engine_message(partial_found_body);
  const auto* parsed_partial = std::get_if<SearchResponse>(&partial_found_message);
  require(parsed_partial != nullptr,
          "partial-prefix candidate response parsed as the wrong type");
  validate_response_for_request(sent, *parsed_partial);
  require(parsed_partial->processed_nonce_count == 2 &&
              parsed_partial->candidates.size() == 1,
          "valid early candidate did not retain its processed-prefix count");

  auto incomplete_exhaustion = original;
  incomplete_exhaustion.candidates.clear();
  incomplete_exhaustion.processed_nonce_count -= 1;
  require_protocol_error(
      [&] { validate_response_for_request(sent, incomplete_exhaustion); },
      "candidate-free partial nonce range was reported as exhausted");
}

void test_optional_persistent_timing_extension() {
  const PersistentCudaStartupTimings startup{11, 12, 13, 14};
  const auto ready_body = encode_ready_message(ReadyMessage{startup});
  const auto ready_message = parse_engine_message(ready_body);
  const auto* ready = std::get_if<ReadyMessage>(&ready_message);
  require(ready && ready->persistent_startup_timings &&
              ready->persistent_startup_timings->context_init_wall_us == 12,
          "persistent startup timing extension did not round-trip");

  const auto legacy_ready = parse_engine_message(
      "{\"protocol_version\":1,\"type\":\"ready\"}");
  const auto* old_ready = std::get_if<ReadyMessage>(&legacy_ready);
  require(old_ready && !old_ready->persistent_startup_timings,
          "legacy ready message did not remain valid with timing unavailable");
  require_protocol_error(
      [] { (void)parse_engine_message(
          "{\"protocol_version\":1,\"type\":\"ready\",\"unknown\":0}"); },
      "ready message accepted an unspecified extension field");

  const auto sent = request(31);
  auto response = complete_for(sent);
  response.persistent_timings = PersistentCudaRequestTimings{
      true, 21, 22, 23, 24, 25, 26, 1};
  const auto response_body = encode_search_response(response);
  const auto parsed_message = parse_engine_message(response_body);
  const auto* parsed = std::get_if<SearchResponse>(&parsed_message);
  require(parsed && parsed->persistent_timings &&
              parsed->persistent_timings->matrix_cache_hit &&
              parsed->persistent_timings->gpu_kernel_cuda_event_us == 23 &&
              parsed->persistent_timings->helper_verified_candidate_count == 1,
          "persistent request timing extension did not round-trip");
  validate_response_for_request(sent, *parsed);

  const auto legacy_result = parse_engine_message(encode_search_response(complete_for(sent)));
  const auto* legacy_response = std::get_if<SearchResponse>(&legacy_result);
  require(legacy_response && !legacy_response->persistent_timings,
          "legacy search result did not remain valid with timing unavailable");

  auto cancelled = SearchResponse{
      sent.engine_instance_id(), sent.request_id(),
      sent.work().connection_generation(), sent.work().job_generation(),
      sent.work().job_id(), TerminalStatus::Cancelled, 0, {}, std::nullopt,
      PersistentCudaRequestTimings{false, 0, 0, 0, 0, 0, 0, 0}};
  const auto cancelled_message = parse_engine_message(encode_search_response(cancelled));
  const auto* cancelled_response = std::get_if<SearchResponse>(&cancelled_message);
  require(cancelled_response && cancelled_response->persistent_timings &&
              !cancelled_response->persistent_timings->matrix_cache_hit,
          "cancelled response dropped its bounded-search timing payload");

  const ShutdownAck shutdown{"engine-teardown",
                             PersistentCudaTeardownTimings{51, 52}};
  const auto shutdown_message = parse_engine_message(encode_shutdown_ack(shutdown));
  const auto* shutdown_ack = std::get_if<ShutdownAck>(&shutdown_message);
  require(shutdown_ack && shutdown_ack->persistent_teardown_timings &&
              shutdown_ack->persistent_teardown_timings->device_buffer_cleanup_wall_us == 51 &&
              shutdown_ack->persistent_teardown_timings->cuda_event_cleanup_wall_us == 52,
          "persistent teardown timing extension did not round-trip");
  const auto legacy_shutdown = parse_engine_message(
      "{\"protocol_version\":1,\"type\":\"shutdown_ack\","
      "\"engine_instance_id\":\"engine-teardown\"}");
  const auto* legacy_shutdown_ack = std::get_if<ShutdownAck>(&legacy_shutdown);
  require(legacy_shutdown_ack && !legacy_shutdown_ack->persistent_teardown_timings,
          "legacy shutdown acknowledgement did not remain valid");
}

void test_strict_terminal_and_error_semantics() {
  auto response = complete_for(request(1));
  response.status = TerminalStatus::Error;
  response.candidates.clear();
  response.error_code = EngineErrorCode::CudaRuntime;
  const auto encoded = encode_search_response(response);
  const auto decoded = parse_engine_message(encoded);
  const auto* parsed = std::get_if<SearchResponse>(&decoded);
  require(parsed && parsed->status == TerminalStatus::Error &&
              parsed->error_code == EngineErrorCode::CudaRuntime,
          "engine error lost its terminal error semantics");

  response.error_code.reset();
  require_protocol_error([&] { (void)encode_search_response(response); },
                         "error terminal without an error code was serialized");

  response.status = TerminalStatus::Cancelled;
  response.candidates.clear();
  response.error_code.reset();
  response.processed_nonce_count = 0;
  (void)encode_search_response(response);

  response.candidates.push_back(Candidate{40, {}});
  require_protocol_error([&] { (void)encode_search_response(response); },
                         "cancelled terminal carrying candidates was serialized");
}

void test_one_in_flight_cancel_and_late_result_fencing() {
  OneInFlightSearch supervisor("engine-a");
  const auto first = request(10, 4, 9);
  supervisor.begin(first);
  bool blocked = false;
  try {
    supervisor.begin(request(11));
  } catch (const BackpressureError&) {
    blocked = true;
  }
  require(blocked, "a second in-flight search bypassed backpressure");

  const auto cancel = supervisor.request_cancel();
  require(cancel.engine_instance_id == "engine-a" && cancel.request_id == 10,
          "cancel request did not correlate to the active search");
  bool cancel_blocked = false;
  try {
    (void)supervisor.request_cancel();
  } catch (const BackpressureError&) {
    cancel_blocked = true;
  }
  require(cancel_blocked, "duplicate cancellation request was accepted");
  require(supervisor.accept_cancel_ack(CancelAck{"engine-a", 10}),
          "matching cancellation acknowledgement was ignored");
  require(!supervisor.accept_cancel_ack(CancelAck{"engine-a", 10}),
          "duplicate cancellation acknowledgement was counted twice");
  const auto cancelled_result = supervisor.finish(complete_for(first), 4, 9);
  require(cancelled_result.kind == CompletionKind::CancelledResultDiscarded &&
              cancelled_result.candidates.empty(),
          "late successful result after cancellation was not discarded");

  const auto second = request(11, 4, 10);
  supervisor.begin(second);
  require(!supervisor.accept_cancel_ack(CancelAck{"engine-a", 10}),
          "late cancellation acknowledgement failed after the next request began");
  const auto stale = supervisor.finish(complete_for(second), 4, 11);
  require(stale.kind == CompletionKind::StaleDiscarded && stale.candidates.empty(),
          "result from an old job generation was not discarded");
  require_protocol_error(
      [&] { (void)supervisor.accept_cancel_ack(CancelAck{"engine-a", 11}); },
      "unsolicited cancel acknowledgement after normal completion was accepted");
}

void test_protocol_error_is_terminal_engine_failure() {
  OneInFlightSearch supervisor("engine-a");
  const auto active = request(22);
  supervisor.begin(active);
  require_protocol_error(
      [&] { (void)supervisor.fail(ProtocolErrorMessage{"other-engine", 22,
                                                       EngineErrorCode::Busy}); },
      "protocol error with mismatched engine identity was accepted");
  require(supervisor.has_in_flight_request(),
          "correlation failure incorrectly cleared the active request");
  const auto failed = supervisor.fail(ProtocolErrorMessage{"engine-a", 22,
                                                             EngineErrorCode::Busy});
  require(failed.kind == CompletionKind::EngineError &&
              failed.error_code == EngineErrorCode::Busy && failed.candidates.empty(),
          "protocol error was reported as successful empty search");
  require(!supervisor.has_in_flight_request(),
          "terminal protocol error did not clear the in-flight request");
}

void test_control_message_schema_and_serialization() {
  const auto cancel_body = encode_cancel_request(CancelRequest{"engine-a", 8});
  const auto cancel = parse_client_message(cancel_body);
  const auto* parsed_cancel = std::get_if<CancelRequest>(&cancel);
  require(parsed_cancel && parsed_cancel->request_id == 8,
          "cancel message did not round-trip");

  const auto shutdown_body = encode_shutdown_request(ShutdownRequest{"engine-a"});
  const auto shutdown = parse_client_message(shutdown_body);
  require(std::holds_alternative<ShutdownRequest>(shutdown),
          "shutdown message did not round-trip");
  validate_shutdown_ack(ShutdownRequest{"engine-a"}, ShutdownAck{"engine-a"});
  require_protocol_error(
      [] { validate_shutdown_ack(ShutdownRequest{"engine-a"}, ShutdownAck{"engine-b"}); },
      "shutdown acknowledgement with the wrong engine ID was accepted");

  require_protocol_error(
      [] { (void)encode_cancel_request(CancelRequest{"bad\nengine", 8}); },
      "control-message serializer accepted an invalid engine ID");
}

}  // namespace

int main() {
  try {
    test_search_message_round_trip_and_strict_schema();
    test_nonce_range_full_space_and_boundaries();
    test_large_batch_frame_and_nonce_boundary();
    test_response_correlation_and_candidate_bounds();
    test_optional_persistent_timing_extension();
    test_strict_terminal_and_error_semantics();
    test_one_in_flight_cancel_and_late_result_fencing();
    test_protocol_error_is_terminal_engine_failure();
    test_control_message_schema_and_serialization();
    std::cout << "C++ IPC message protocol contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "C++ IPC message protocol contract failed: " << error.what() << '\n';
    return 1;
  }
}
