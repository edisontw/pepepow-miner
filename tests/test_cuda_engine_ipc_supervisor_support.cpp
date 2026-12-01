#include "pepepow/cuda_engine_ipc_supervisor_support.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace pepepow::cuda_engine_ipc;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

template <typename Function>
void require_configuration_error(Function&& action, const char* message) {
  bool threw = false;
  try {
    action();
  } catch (const SupervisorConfigurationError&) {
    threw = true;
  }
  require(threw, message);
}

void test_bounded_diagnostic_tail() {
  BoundedDiagnosticTail tail(8);
  tail.append("abc");
  tail.append("defgh");
  require(tail.snapshot() == "abcdefgh", "stderr tail changed bytes without overflow");
  require(tail.dropped_bytes() == 0, "stderr tail reported unexpected dropped bytes");

  tail.append("XYZ");
  require(tail.snapshot() == "defghXYZ", "stderr tail did not retain the newest bytes");
  require(tail.dropped_bytes() == 3, "stderr tail dropped-byte count is incorrect");

  tail.append("0123456789");
  require(tail.snapshot() == "23456789", "oversized stderr chunk did not retain its bounded tail");
  require(tail.dropped_bytes() == 13,
          "stderr tail did not account for evicted and truncated bytes");
  require(tail.size() == tail.capacity() && tail.capacity() == 8,
          "stderr capture exceeded its configured capacity");
}

void test_bounded_diagnostic_tail_preserves_binary_bytes_and_is_thread_safe() {
  BoundedDiagnosticTail binary(4);
  const std::array<char, 3> bytes{'a', '\0', 'b'};
  binary.append(std::string_view(bytes.data(), bytes.size()));
  require(binary.snapshot() == std::string(bytes.data(), bytes.size()),
          "stderr tail did not preserve binary bytes");

  BoundedDiagnosticTail concurrent(64);
  std::vector<std::thread> writers;
  for (char label = 'a'; label < 'i'; ++label) {
    writers.emplace_back([&concurrent, label] {
      const std::string chunk(1000, label);
      for (int i = 0; i < 8; ++i) concurrent.append(chunk);
    });
  }
  for (auto& writer : writers) writer.join();
  require(concurrent.size() == concurrent.capacity(),
          "concurrent stderr capture exceeded or missed its fixed bound");
  require(concurrent.dropped_bytes() > 0,
          "concurrent stderr overflow was not recorded");
}

void test_diagnostic_capacity_fails_before_large_allocation() {
  require_configuration_error([] { (void)BoundedDiagnosticTail(0); },
                              "zero-capacity stderr tail was accepted");
  require_configuration_error(
      [] { (void)BoundedDiagnosticTail(kMaxCapturedStderrBytes + 1); },
      "stderr tail exceeded the global memory cap");
  require_configuration_error(
      [] { (void)BoundedDiagnosticTail(std::numeric_limits<std::size_t>::max()); },
      "unbounded stderr capacity was allocated or accepted");
}

void test_bounded_restart_budget_and_backoff() {
  using namespace std::chrono_literals;
  BoundedRestartBudget budget(3, 100ms, 250ms);
  const auto first = budget.consume();
  const auto second = budget.consume();
  const auto third = budget.consume();
  require(first == 100ms && second == 200ms && third == 250ms,
          "restart budget did not apply bounded exponential backoff");
  require(!budget.consume() && budget.exhausted() && budget.attempts() == 3,
          "restart budget allowed an attempt after exhaustion");

  BoundedRestartBudget no_restarts(0, 50ms, 100ms);
  require(!no_restarts.consume() && no_restarts.exhausted(),
          "zero-restart policy did not fail closed");
  require_configuration_error(
      [] { (void)BoundedRestartBudget(1, 100ms, 50ms); },
      "restart maximum below the initial delay was accepted");
  require_configuration_error(
      [] { (void)BoundedRestartBudget(kMaxChildRestarts + 1, 1ms, 2ms); },
      "restart count exceeded its global bound");
}

}  // namespace

int main() {
  try {
    test_bounded_diagnostic_tail();
    test_bounded_diagnostic_tail_preserves_binary_bytes_and_is_thread_safe();
    test_diagnostic_capacity_fails_before_large_allocation();
    test_bounded_restart_budget_and_backoff();
    std::cout << "C++ IPC supervisor support contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "C++ IPC supervisor support contract failed: " << error.what() << '\n';
    return 1;
  }
}
