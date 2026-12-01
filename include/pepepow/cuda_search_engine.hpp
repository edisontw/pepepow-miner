#pragma once

#include "pepepow/cuda_search_process.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace pepepow {

// Common interface for the default one-shot process and the explicit
// persistent-process follow-up. Engine selection remains opt-in at the caller.
// An owned snapshot separates engine work from mutable Stratum/controller state.
// Persistent engines use generations to fence stale results. The one-shot
// adapter is synchronously joined by its caller and does not interpret them.
struct CudaSearchWorkSnapshot final {
  const Header header{};
  const Digest target_le{};
  const std::uint32_t nonce_start = 0;
  const std::uint32_t nonce_count = 0;
  const std::uint64_t connection_generation = 0;
  const std::uint64_t job_generation = 0;
  const std::string job_id{};
  const std::atomic<std::uint64_t>* current_connection_generation = nullptr;
  const std::atomic<std::uint64_t>* current_job_generation = nullptr;
};

class ICudaSearchEngine {
 public:
  virtual ~ICudaSearchEngine() = default;

  // Implementations may return Found only with a candidate that has passed a
  // complete canonical CPU digest and target recheck. A raw device candidate
  // is never a valid SearchResult crossing this boundary.
  virtual SearchResult search(
      const CudaSearchWorkSnapshot& work,
      SearchClock::time_point deadline,
      const std::atomic_bool* cancel = nullptr,
      std::string* diagnostic = nullptr,
      CudaSearchProcessTimings* timings = nullptr) = 0;

  virtual std::string_view engine_kind() const noexcept = 0;
};

// Thin adapter over the existing process-per-search implementation. It keeps
// the one-shot lifecycle and both helper-side and parent-side full CPU checks.
class OneShotCudaSearchEngine final : public ICudaSearchEngine {
 public:
  OneShotCudaSearchEngine(CpuWorkerPool& cpu,
                          CudaSearchProcessOptions options)
      : cpu_(cpu), options_(std::move(options)) {}

  SearchResult search(
      const CudaSearchWorkSnapshot& work,
      SearchClock::time_point deadline,
      const std::atomic_bool* cancel = nullptr,
      std::string* diagnostic = nullptr,
      CudaSearchProcessTimings* timings = nullptr) override {
    return search_cuda_with_process(
        cpu_, options_, work.header, work.target_le, work.nonce_start,
        work.nonce_count, deadline, cancel, diagnostic, timings);
  }

  std::string_view engine_kind() const noexcept override {
    return "cuda-one-shot-process";
  }

 private:
  CpuWorkerPool& cpu_;
  CudaSearchProcessOptions options_;
};

}  // namespace pepepow
