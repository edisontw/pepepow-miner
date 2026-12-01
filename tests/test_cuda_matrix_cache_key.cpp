#include "pepepow/cuda_matrix_cache_key.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

pepepow::CudaMatrixCacheKey key_for(
    const std::array<std::uint8_t, pepepow::kCudaHeaderBytes>& header,
    std::uint64_t connection_generation = 4,
    std::uint64_t job_generation = 9,
    std::string_view algorithm = "hoohash-v110-cuda-fp64-v1",
    std::string_view build = "miner-commit-cuda13.3-sm86",
    std::string_view device = "cuda-uuid-3060-test") {
  return pepepow::make_cuda_matrix_cache_key(
      header, algorithm, build, device, connection_generation, job_generation);
}

void nonce_is_normalized_but_all_other_header_bytes_are_identity() {
  std::array<std::uint8_t, pepepow::kCudaHeaderBytes> first{};
  for (std::size_t index = 0; index < first.size(); ++index)
    first[index] = static_cast<std::uint8_t>(index * 3U + 1U);
  auto second = first;
  second[76] ^= 0x5aU;
  second[77] ^= 0xa5U;
  second[78] ^= 0x33U;
  second[79] ^= 0xccU;
  require(key_for(first) == key_for(second),
          "nonce bytes must be normalized before cache comparison");

  second[75] ^= 1U;
  require(key_for(first) != key_for(second),
          "a non-nonce header change must invalidate the matrix key");
}

void execution_identity_and_generations_are_fenced() {
  std::array<std::uint8_t, pepepow::kCudaHeaderBytes> header{};
  const auto base = key_for(header);
  require(base != key_for(header, 5, 9), "connection generation must fence reuse");
  require(base != key_for(header, 4, 10), "job generation must fence reuse");
  require(base != key_for(header, 4, 9, "hoohash-v110-cuda-fp64-v2"),
          "algorithm identity must fence reuse");
  require(base != key_for(header, 4, 9, "hoohash-v110-cuda-fp64-v1",
                          "miner-next-build"),
          "build identity must fence reuse");
  require(base != key_for(header, 4, 9, "hoohash-v110-cuda-fp64-v1",
                          "miner-commit-cuda13.3-sm86", "cuda-other-device"),
          "device identity must fence reuse");
}

void cache_is_single_entry_and_invalidatable() {
  std::array<std::uint8_t, pepepow::kCudaHeaderBytes> first_header{};
  auto second_header = first_header;
  second_header[0] = 1U;
  const auto first = key_for(first_header);
  const auto second = key_for(second_header);
  pepepow::CudaMatrixCacheIdentity cache;
  require(!cache.valid() && !cache.matches(first), "new cache must be empty");
  cache.remember(first);
  require(cache.valid() && cache.matches(first), "remembered key must hit");
  cache.remember(second);
  require(cache.matches(second) && !cache.matches(first),
          "remember must replace the previous single cache entry");
  cache.invalidate();
  require(!cache.valid() && !cache.matches(second), "invalidate must clear the key");
}

void identity_strings_are_bounded() {
  std::array<std::uint8_t, pepepow::kCudaHeaderBytes> header{};
  bool rejected = false;
  try {
    (void)key_for(header, 4, 9, "", "build", "device");
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "empty algorithm identity must be rejected");

  rejected = false;
  try {
    (void)key_for(header, 4, 9, "algorithm", std::string(97, 'b'), "device");
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "oversized build identity must be rejected");
}

}  // namespace

int main() {
  try {
    nonce_is_normalized_but_all_other_header_bytes_are_identity();
    execution_identity_and_generations_are_fenced();
    cache_is_single_entry_and_invalidatable();
    identity_strings_are_bounded();
    std::cout << "CUDA matrix cache identity contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "CUDA matrix cache identity contract failed: " << error.what() << '\n';
    return 1;
  }
}
