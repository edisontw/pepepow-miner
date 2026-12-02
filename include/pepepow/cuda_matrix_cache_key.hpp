#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace pepepow {

inline constexpr std::size_t kCudaHeaderBytes = 80;
inline constexpr std::size_t kCudaNonceOffset = 76;
inline constexpr std::size_t kCudaAlgorithmIdentityMaxBytes = 64;
inline constexpr std::size_t kCudaBuildIdentityMaxBytes = 96;
inline constexpr std::size_t kCudaDeviceIdentityMaxBytes = 128;

// One-entry matrix cache identity. The target is intentionally absent: it
// affects candidate filtering, not the matrix derived from the header.
struct CudaMatrixCacheKey final {
  std::array<std::uint8_t, kCudaHeaderBytes> normalized_header{};
  std::string algorithm_identity;
  std::string build_identity;
  std::string device_identity;
  std::uint64_t connection_generation = 0;
  std::uint64_t job_generation = 0;

  bool operator==(const CudaMatrixCacheKey& other) const noexcept {
    return normalized_header == other.normalized_header &&
           algorithm_identity == other.algorithm_identity &&
           build_identity == other.build_identity &&
           device_identity == other.device_identity &&
           connection_generation == other.connection_generation &&
           job_generation == other.job_generation;
  }

  bool operator!=(const CudaMatrixCacheKey& other) const noexcept {
    return !(*this == other);
  }
};

inline CudaMatrixCacheKey make_cuda_matrix_cache_key(
    const std::array<std::uint8_t, kCudaHeaderBytes>& header,
    std::string_view algorithm_identity, std::string_view build_identity,
    std::string_view device_identity, std::uint64_t connection_generation,
    std::uint64_t job_generation) {
  if (algorithm_identity.empty() ||
      algorithm_identity.size() > kCudaAlgorithmIdentityMaxBytes ||
      build_identity.empty() ||
      build_identity.size() > kCudaBuildIdentityMaxBytes ||
      device_identity.empty() ||
      device_identity.size() > kCudaDeviceIdentityMaxBytes) {
    throw std::invalid_argument("CUDA matrix cache identity is outside its bounds");
  }

  CudaMatrixCacheKey key;
  key.normalized_header = header;
  std::fill(key.normalized_header.begin() + kCudaNonceOffset,
            key.normalized_header.end(), std::uint8_t{0});
  key.algorithm_identity.assign(algorithm_identity);
  key.build_identity.assign(build_identity);
  key.device_identity.assign(device_identity);
  key.connection_generation = connection_generation;
  key.job_generation = job_generation;
  return key;
}

// The persistent engine starts with a single bounded entry. Replacing a key
// evicts the previous one; callers must invalidate after context/device loss.
class CudaMatrixCacheIdentity final {
 public:
  bool matches(const CudaMatrixCacheKey& key) const noexcept {
    return key_ && *key_ == key;
  }

  void remember(CudaMatrixCacheKey key) { key_ = std::move(key); }
  void invalidate() noexcept { key_.reset(); }
  bool valid() const noexcept { return key_.has_value(); }

 private:
  std::optional<CudaMatrixCacheKey> key_;
};

}  // namespace pepepow
