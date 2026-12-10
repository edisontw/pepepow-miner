#include <cuda_runtime.h>

#include "cuda_hoohash_fp64_diagnostic.cuh"

#if defined(PEPEPOW_CUDA_BOUNDED_SEARCH_ENGINE)
#define NOMINMAX
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <atomic>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <variant>
#include <limits>
#include "pepepow/cuda_matrix_cache_key.hpp"
#include "pepepow/cuda_engine_ipc_frame.hpp"
#include "pepepow/cuda_engine_ipc_protocol.hpp"
#include "pepepow/bounded_cpu_search.hpp"
#include "pepepow/cuda_search_deadline.hpp"
#include "pepepow/cuda_search_result_decoder.hpp"
#include "pepepow/uint256_target.h"
#endif
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

[[maybe_unused]] constexpr std::uint32_t kMaximumBatch = 10000;
constexpr char kOutputMagic[8] = {'P', 'P', 'W', 'D', 'I', 'G', '1', '\0'};
constexpr std::size_t kMatrixEntryCount = 4096U;
constexpr std::size_t kSimpleLookupEntryCount = 4096U * 16U;

#if defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28)
constexpr std::size_t kSimpleLookupCount = 2U;
#elif defined(PEPEPOW_CUDA_FP64_SIMPLE_LUT)
constexpr std::size_t kSimpleLookupCount = 1U;
#elif defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
constexpr std::size_t kSimpleLookupCount = 1U;
#else
constexpr std::size_t kSimpleLookupCount = 0U;
#endif

std::size_t matrixAllocationBytes() {
  return kMatrixEntryCount * sizeof(double) +
         kSimpleLookupCount * kSimpleLookupEntryCount * sizeof(std::uint64_t);
}

std::uint64_t *simpleLookupPointer(double *matrix, std::size_t slot) {
  if (matrix == nullptr || slot >= kSimpleLookupCount) return nullptr;
  auto *bytes = reinterpret_cast<std::uint8_t *>(matrix);
  auto *lookup = reinterpret_cast<std::uint64_t *>(
      bytes + kMatrixEntryCount * sizeof(double));
  return lookup + slot * kSimpleLookupEntryCount;
}

double *simpleDoubleLookupPointer(double *matrix, std::size_t slot) {
  return reinterpret_cast<double *>(simpleLookupPointer(matrix, slot));
}

#if defined(PEPEPOW_CUDA_Q22_MOD32_RNE)
constexpr unsigned int kFixedPointBits = 22U;
constexpr std::uint64_t kFixedAccumulatorMask = 0xffffffffULL;
constexpr double kFixedQuantizationScale = 4194304.0;
constexpr double kFixedSelectorScale = 0x1p-32;
#elif defined(PEPEPOW_CUDA_Q24_RNE)
constexpr unsigned int kFixedPointBits = 24U;
constexpr std::uint64_t kFixedAccumulatorMask =
    (std::uint64_t{1024} << kFixedPointBits) - 1U;
constexpr double kFixedQuantizationScale = 16777216.0;
constexpr double kFixedSelectorScale = 0x1p-34;
#elif defined(PEPEPOW_CUDA_Q28_RNE)
constexpr unsigned int kFixedPointBits = 28U;
constexpr std::uint64_t kFixedAccumulatorMask =
    (std::uint64_t{1024} << kFixedPointBits) - 1U;
constexpr double kFixedQuantizationScale = 268435456.0;
constexpr double kFixedSelectorScale = 0x1p-38;
#endif

__device__ __constant__ std::uint32_t kBlake3Iv[8] = {
    0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
    0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U};
__device__ __constant__ std::uint8_t kBlake3Permutation[16] = {
    2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8};

enum class ErrorCode {
  no_device,
  driver_unavailable,
  initialization_failed,
  cuda_failure,
  output_failure,
  invalid_arguments,
};

__device__ __forceinline__ std::uint32_t rotateRight32(
    std::uint32_t value, unsigned int amount) {
  return (value >> amount) | (value << (32U - amount));
}

__device__ __forceinline__ std::uint32_t load32LittleEndian(
    const std::uint8_t *bytes) {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8U) |
         (static_cast<std::uint32_t>(bytes[2]) << 16U) |
         (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

__device__ __forceinline__ void blake3Mix(std::uint32_t state[16], int a,
                                          int b, int c, int d,
                                          std::uint32_t x,
                                          std::uint32_t y) {
  state[a] = state[a] + state[b] + x;
  state[d] = rotateRight32(state[d] ^ state[a], 16U);
  state[c] += state[d];
  state[b] = rotateRight32(state[b] ^ state[c], 12U);
  state[a] = state[a] + state[b] + y;
  state[d] = rotateRight32(state[d] ^ state[a], 8U);
  state[c] += state[d];
  state[b] = rotateRight32(state[b] ^ state[c], 7U);
}

__device__ void blake3Compress(const std::uint32_t chaining_value[8],
                               const std::uint8_t block[64],
                               std::uint32_t block_length,
                               std::uint32_t flags,
                               std::uint32_t output[16]) {
  std::uint32_t state[16];
  std::uint32_t message[16];
  for (int index = 0; index < 8; ++index) state[index] = chaining_value[index];
  for (int index = 0; index < 4; ++index) state[8 + index] = kBlake3Iv[index];
  state[12] = 0;
  state[13] = 0;
  state[14] = block_length;
  state[15] = flags;
  for (int index = 0; index < 16; ++index) {
    message[index] = load32LittleEndian(block + 4 * index);
  }

  for (int round = 0; round < 7; ++round) {
    blake3Mix(state, 0, 4, 8, 12, message[0], message[1]);
    blake3Mix(state, 1, 5, 9, 13, message[2], message[3]);
    blake3Mix(state, 2, 6, 10, 14, message[4], message[5]);
    blake3Mix(state, 3, 7, 11, 15, message[6], message[7]);
    blake3Mix(state, 0, 5, 10, 15, message[8], message[9]);
    blake3Mix(state, 1, 6, 11, 12, message[10], message[11]);
    blake3Mix(state, 2, 7, 8, 13, message[12], message[13]);
    blake3Mix(state, 3, 4, 9, 14, message[14], message[15]);
    if (round != 6) {
      std::uint32_t permuted[16];
      for (int index = 0; index < 16; ++index) {
        permuted[index] = message[kBlake3Permutation[index]];
      }
      for (int index = 0; index < 16; ++index) message[index] = permuted[index];
    }
  }

  for (int index = 0; index < 8; ++index) {
    output[index] = state[index] ^ state[index + 8];
    output[index + 8] = state[index + 8] ^ chaining_value[index];
  }
}

__device__ __forceinline__ void store32LittleEndian(
    std::uint32_t value, std::uint8_t *bytes) {
  bytes[0] = static_cast<std::uint8_t>(value);
  bytes[1] = static_cast<std::uint8_t>(value >> 8U);
  bytes[2] = static_cast<std::uint8_t>(value >> 16U);
  bytes[3] = static_cast<std::uint8_t>(value >> 24U);
}

__device__ void blake3Hash80(const std::uint8_t input[80],
                             std::uint8_t output[32]) {
  std::uint8_t block[64];
  std::uint32_t chaining_value[8];
  std::uint32_t compressed[16];
  for (int index = 0; index < 64; ++index) block[index] = input[index];
  for (int index = 0; index < 8; ++index) chaining_value[index] = kBlake3Iv[index];
  blake3Compress(chaining_value, block, 64U, 1U, compressed);
  for (int index = 0; index < 8; ++index) chaining_value[index] = compressed[index];
  for (int index = 0; index < 64; ++index) {
    block[index] = index < 16 ? input[64 + index] : 0U;
  }
  blake3Compress(chaining_value, block, 16U, 2U | 8U, compressed);
  for (int index = 0; index < 8; ++index) {
    store32LittleEndian(compressed[index], output + 4 * index);
  }
}

#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
__global__ void prepareJobBlake3Midstate(const std::uint8_t *header,
                                         std::uint32_t *midstate,
                                         std::uint8_t *matrix_seed) {
  if (blockIdx.x != 0U || threadIdx.x != 0U) return;
  std::uint8_t first_block[64];
  for (unsigned int index = 0; index < 64U; ++index) {
    first_block[index] = header[index];
  }
  std::uint32_t compressed[16];
  blake3Compress(kBlake3Iv, first_block, 64U, 1U, compressed);
  for (unsigned int index = 0; index < 8U; ++index) {
    midstate[index] = compressed[index];
  }

  std::uint8_t second_block[64]{};
  for (unsigned int index = 0; index < 12U; ++index) {
    second_block[index] = header[64U + index];
  }
  blake3Compress(midstate, second_block, 16U, 2U | 8U, compressed);
  for (unsigned int index = 0; index < 8U; ++index) {
    store32LittleEndian(compressed[index], matrix_seed + 4U * index);
  }
}

__global__ void prepareHashInputsMidstate(const std::uint8_t *header,
                                          const std::uint32_t *midstate,
                                          std::uint32_t nonce_start,
                                          std::uint32_t count,
                                          std::uint8_t *first_passes) {
  const std::uint32_t index = blockIdx.x * blockDim.x + threadIdx.x;
  if (index >= count) return;
  std::uint8_t second_block[64]{};
  for (unsigned int byte = 0; byte < 12U; ++byte) {
    second_block[byte] = header[64U + byte];
  }
  const std::uint32_t nonce = nonce_start + index;
  store32LittleEndian(nonce, second_block + 12U);
  std::uint32_t compressed[16];
  blake3Compress(midstate, second_block, 16U, 2U | 8U, compressed);
  std::uint8_t *output = first_passes + static_cast<std::size_t>(index) * 32U;
  for (unsigned int word = 0; word < 8U; ++word) {
    store32LittleEndian(compressed[word], output + word * 4U);
  }
}
#endif

__device__ void blake3Hash32(const std::uint8_t input[32],
                             std::uint8_t output[32]) {
  std::uint8_t block[64]{};
  std::uint32_t compressed[16];
  for (int index = 0; index < 32; ++index) block[index] = input[index];
  blake3Compress(kBlake3Iv, block, 32U, 1U | 2U | 8U, compressed);
  for (int index = 0; index < 8; ++index) {
    store32LittleEndian(compressed[index], output + 4 * index);
  }
}

__device__ __forceinline__ std::uint32_t read32BigEndian(
    const std::uint8_t *bytes) {
  return (static_cast<std::uint32_t>(bytes[0]) << 24U) |
         (static_cast<std::uint32_t>(bytes[1]) << 16U) |
         (static_cast<std::uint32_t>(bytes[2]) << 8U) |
         static_cast<std::uint32_t>(bytes[3]);
}

__device__ __forceinline__ std::uint64_t read64LittleEndian(
    const std::uint8_t *bytes) {
  std::uint64_t value = 0;
  for (unsigned int index = 0; index < 8; ++index) {
    value |= static_cast<std::uint64_t>(bytes[index]) << (index * 8U);
  }
  return value;
}

__device__ __forceinline__ std::uint64_t rotateLeft64(
    std::uint64_t value, unsigned int amount) {
  return (value << amount) | (value >> (64U - amount));
}

__global__ void prepareHashInputs(const std::uint8_t *header,
                                 std::uint32_t nonce_start,
                                 std::uint32_t count,
                                 std::uint8_t *first_passes,
                                 std::uint8_t *matrix_seed) {
  const std::uint32_t index = blockIdx.x * blockDim.x + threadIdx.x;
  if (index >= count) return;

  std::uint8_t candidate[80];
  for (int byte = 0; byte < 80; ++byte) candidate[byte] = header[byte];
  const std::uint32_t nonce = nonce_start + index;
  candidate[76] = static_cast<std::uint8_t>(nonce);
  candidate[77] = static_cast<std::uint8_t>(nonce >> 8U);
  candidate[78] = static_cast<std::uint8_t>(nonce >> 16U);
  candidate[79] = static_cast<std::uint8_t>(nonce >> 24U);
  blake3Hash80(candidate, first_passes + static_cast<std::size_t>(index) * 32U);

  if (index == 0U) {
    candidate[76] = 0U;
    candidate[77] = 0U;
    candidate[78] = 0U;
    candidate[79] = 0U;
    blake3Hash80(candidate, matrix_seed);
  }
}

__global__ void generateMatrix(const std::uint8_t *matrix_seed,
                               double *matrix) {
  if (blockIdx.x != 0U || threadIdx.x != 0U) return;
  std::uint64_t s0 = read64LittleEndian(matrix_seed);
  std::uint64_t s1 = read64LittleEndian(matrix_seed + 8);
  std::uint64_t s2 = read64LittleEndian(matrix_seed + 16);
  std::uint64_t s3 = read64LittleEndian(matrix_seed + 24);
  for (std::uint32_t element = 0; element < 64U * 64U; ++element) {
    const std::uint64_t value = rotateLeft64(s0 + s3, 23U) + s0;
    const std::uint64_t transition = s1 << 17U;
    s2 ^= s0;
    s3 ^= s1;
    s1 ^= s2;
    s0 ^= s3;
    s2 ^= transition;
    s3 = rotateLeft64(s3, 45U);
    const std::uint32_t lower = static_cast<std::uint32_t>(value);
    const double normalized = __ddiv_rn(static_cast<double>(lower),
                                        static_cast<double>(0xffffffffU));
    matrix[element] = normalized * 1000000.0;
  }
}

#if defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28) || \
    defined(PEPEPOW_CUDA_FP64_SIMPLE_LUT) || \
    defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
template <unsigned int FractionBits>
__global__ void generateSimpleLookup(const double *matrix,
                                     std::uint64_t *lookup) {
  const std::size_t index = static_cast<std::size_t>(blockIdx.x) *
                                blockDim.x + threadIdx.x;
  if (index >= kSimpleLookupEntryCount) return;
  const std::size_t cell = index >> 4U;
  const std::uint32_t vector_value = static_cast<std::uint32_t>(index & 0x0fU);
  const double term = matrix[cell] * 0.0001 * static_cast<double>(vector_value);
  constexpr double scale = static_cast<double>(std::uint64_t{1} << FractionBits);
  lookup[index] = __double2ull_rn(term * scale);
}

#if defined(PEPEPOW_CUDA_FP64_SIMPLE_LUT)
__global__ void generateSimpleDoubleLookup(const double *matrix,
                                           double *lookup) {
  const std::size_t index = static_cast<std::size_t>(blockIdx.x) *
                                blockDim.x + threadIdx.x;
  if (index >= kSimpleLookupEntryCount) return;
  const std::size_t cell = index >> 4U;
  const std::uint32_t vector_value = static_cast<std::uint32_t>(index & 0x0fU);
  lookup[index] = matrix[cell] * 0.0001 * static_cast<double>(vector_value);
}
#endif

cudaError_t generateSimpleLookups(double *matrix) {
  constexpr unsigned int threads = 256U;
  constexpr unsigned int blocks = static_cast<unsigned int>(
      (kSimpleLookupEntryCount + threads - 1U) / threads);
#if defined(PEPEPOW_CUDA_FP64_SIMPLE_LUT)
  generateSimpleDoubleLookup<<<blocks, threads>>>(
      matrix, simpleDoubleLookupPointer(matrix, 0U));
  return cudaGetLastError();
#else
  std::uint64_t *first = simpleLookupPointer(matrix, 0U);
#if defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28)
  generateSimpleLookup<22U><<<blocks, threads>>>(matrix, first);
  cudaError_t error = cudaGetLastError();
  if (error != cudaSuccess) return error;
  generateSimpleLookup<28U><<<blocks, threads>>>(
      matrix, simpleLookupPointer(matrix, 1U));
  return cudaGetLastError();
#elif defined(PEPEPOW_CUDA_Q22_MOD32_RNE)
  generateSimpleLookup<22U><<<blocks, threads>>>(matrix, first);
  return cudaGetLastError();
#elif defined(PEPEPOW_CUDA_Q24_RNE)
  generateSimpleLookup<24U><<<blocks, threads>>>(matrix, first);
  return cudaGetLastError();
#else
  generateSimpleLookup<28U><<<blocks, threads>>>(matrix, first);
  return cudaGetLastError();
#endif
#endif
}
#endif

#if defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28)
__device__ __forceinline__ bool classifyFixedSelector(
    std::uint64_t selector, std::uint64_t error, std::uint64_t mask,
    std::uint64_t limit, bool &complex_branch) {
  if (error > selector || error > mask - selector) return false;
  if (selector + error <= limit) {
    complex_branch = true;
    return true;
  }
  if (selector - error > limit) {
    complex_branch = false;
    return true;
  }
  return false;
}

template <unsigned int FractionBits, bool Modulo32>
__device__ bool calculateCertifiedMixed(
    const double *matrix, const std::uint8_t vector[64],
    const std::uint64_t *simple_lookup, std::uint32_t hash_xor,
    double nonce_mod, std::uint8_t scaled_values[32]) {
  constexpr std::uint64_t accumulator_mask = Modulo32
      ? 0xffffffffULL
      : (std::uint64_t{1024} << FractionBits) - 1U;
  constexpr std::uint64_t scale = std::uint64_t{1} << FractionBits;
  constexpr std::uint64_t limit = static_cast<std::uint64_t>(
      0.02 * static_cast<double>(std::uint64_t{1} << (FractionBits + 10U)));
  constexpr double quantization_scale = static_cast<double>(scale);
  std::uint64_t selector = 0U;
  std::uint64_t selector_error = 0U;
  std::uint64_t even_product = 0U;

  for (unsigned int row = 0; row < 64U; ++row) {
    std::uint64_t sum = 0U;
    std::uint64_t error = 0U;
    for (unsigned int column = 0; column < 64U; ++column) {
      const unsigned int cell = row * 64U + column;
      bool complex_branch = false;
      if (!classifyFixedSelector(selector, selector_error, accumulator_mask,
                                 limit, complex_branch)) {
        return false;
      }

      const std::uint8_t vector_byte = vector[column];
      const double vector_value = static_cast<double>(vector_byte);
      std::uint64_t quantized = 0U;
      if (vector_byte != 0U) {
        if (complex_branch) {
          const double input = matrix[cell] * static_cast<double>(hash_xor) *
                               vector_value + nonce_mod;
          const double output_value = pepepow_cuda_v110::safeComplexTransform(input) *
                                      vector_value * 1234.0;
          if (!(output_value >= 0.0 && output_value < 80000.0)) return false;
          quantized = __double2ull_rn(output_value * quantization_scale);
        } else {
          quantized = simple_lookup[cell * 16U + vector_byte];
        }
        ++error;
      }

      if constexpr (Modulo32) {
        sum = static_cast<std::uint32_t>(
            static_cast<std::uint32_t>(sum) +
            static_cast<std::uint32_t>(quantized));
      } else {
        sum = (sum + quantized) & accumulator_mask;
      }
      selector = sum;
      selector_error = error;
    }

    const std::uint64_t fraction = sum & (scale - 1U);
    if (error > fraction || error >= scale - fraction) return false;
    const std::uint64_t integer = sum >> FractionBits;
    if ((row & 1U) == 0U) {
      even_product = integer;
    } else {
      scaled_values[row / 2U] = static_cast<std::uint8_t>(
          (even_product + integer) & 0xffU);
    }
  }
  return true;
}

__device__ void calculateStrictMixed(const double *matrix,
                                     const std::uint8_t vector[64],
                                     std::uint32_t hash_xor, double nonce_mod,
                                     std::uint8_t scaled_values[32]) {
#if defined(PEPEPOW_CUDA_INTEGER_SELECTOR)
  bool complex_branch = true;
#else
  double selector = 0.0;
#endif
  std::uint64_t even_product = 0U;
  for (unsigned int row = 0; row < 64U; ++row) {
    double product = 0.0;
    for (unsigned int column = 0; column < 64U; ++column) {
      const unsigned int cell = row * 64U + column;
      const double vector_value = static_cast<double>(vector[column]);
      double output_value = 0.0;
#if defined(PEPEPOW_CUDA_INTEGER_SELECTOR)
      if (complex_branch) {
#else
      if (selector <= 0.02) {
#endif
        const double input = matrix[cell] * static_cast<double>(hash_xor) *
                             vector_value + nonce_mod;
        output_value = pepepow_cuda_v110::safeComplexTransform(input) *
                       vector_value * 1234.0;
      } else {
        output_value = matrix[cell] * 0.0001 * vector_value;
      }
      product += output_value;
#if defined(PEPEPOW_CUDA_INTEGER_SELECTOR)
      if (!(product >= 0.0) || !isfinite(product)) {
        complex_branch = pepepow_cuda_v110::transformFactor(product) <= 0.02;
      } else {
        const std::uint64_t bits = static_cast<std::uint64_t>(__double_as_longlong(product));
        const unsigned int exponent_bits = static_cast<unsigned int>((bits >> 52U) & 0x7ffU);
        const int exponent = static_cast<int>(exponent_bits) - 1023;
        // Division by 1024 is exact binary scaling here. For exponents 10..61,
        // the selector fraction is the low (62 - exponent) significand bits.
        if (exponent < 10) {
          complex_branch = product <= 20.48;
        } else if (exponent >= 62) {
          complex_branch = true;
        } else {
          const unsigned int shift = static_cast<unsigned int>(62 - exponent);
          const std::uint64_t significand = (bits & 0x000fffffffffffffULL) |
                                            0x0010000000000000ULL;
          const std::uint64_t fraction =
              significand & ((std::uint64_t{1} << shift) - 1U);
          // Binary64 0.02 equals this numerator times 2^-58.
          constexpr std::uint64_t kSelectorThresholdNumerator =
              0x147ae147ae147bULL;
          const std::uint64_t threshold =
              kSelectorThresholdNumerator >> (58U - shift);
          complex_branch = fraction <= threshold;
        }
      }
#else
      selector = pepepow_cuda_v110::transformFactor(product);
#endif
    }
    const std::uint64_t integer = __double2ull_rz(product);
    if ((row & 1U) == 0U) {
      even_product = integer;
    } else {
      scaled_values[row / 2U] = static_cast<std::uint8_t>(
          (even_product + integer) & 0xffU);
    }
  }
}
#endif

__global__ void calculateDigests(const std::uint8_t *first_passes,
                                 const double *matrix,
                                 const std::uint64_t *simple_lookup_q22,
                                 const std::uint64_t *simple_lookup_q28,
                                 const double *simple_lookup_fp64,
                                 std::uint32_t nonce_start,
                                 std::uint32_t count,
                                 std::uint8_t *digests) {
  const std::uint32_t index = blockIdx.x * blockDim.x + threadIdx.x;
  if (index >= count) return;
  const std::uint8_t *first_pass = first_passes +
      static_cast<std::size_t>(index) * 32U;

  std::uint32_t hash_xor = 0U;
  for (unsigned int word = 0; word < 8; ++word) {
    hash_xor ^= read32BigEndian(first_pass + word * 4U);
  }
  std::uint8_t vector[64];
  for (unsigned int byte = 0; byte < 32; ++byte) {
    vector[2U * byte] = static_cast<std::uint8_t>(first_pass[byte] >> 4U);
    vector[2U * byte + 1U] = static_cast<std::uint8_t>(first_pass[byte] & 0x0fU);
  }

  const std::uint32_t nonce = nonce_start + index;
  const double nonce_mod = static_cast<double>(nonce & 0xffU);
  std::uint8_t scaled_values[32];
#if !defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28)
  double sw = 0.0;
  std::uint64_t even_product = 0U;
#endif
#if defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28)
  bool certified = calculateCertifiedMixed<22U, true>(
      matrix, vector, simple_lookup_q22, hash_xor, nonce_mod, scaled_values);
  if (!certified) {
    certified = calculateCertifiedMixed<28U, false>(
        matrix, vector, simple_lookup_q28, hash_xor, nonce_mod, scaled_values);
  }
  if (!certified) {
    calculateStrictMixed(matrix, vector, hash_xor, nonce_mod, scaled_values);
  }
#else
#if defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
  std::uint64_t fixed_product = 0U;
#endif
  for (unsigned int row = 0; row < 64U; ++row) {
#if defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
    fixed_product = 0U;
#else
    double product = 0.0;
#endif
    for (unsigned int column = 0; column < 64U; ++column) {
      const double matrix_value = matrix[row * 64U + column];
      const double vector_value = static_cast<double>(vector[column]);
      const bool complex_branch = sw <= 0.02;
      double output_value = 0.0;
#if defined(PEPEPOW_CUDA_ZERO_VECTOR_SKIP)
      if (vector_value == 0.0) {
        output_value = 0.0;
      } else
#endif
      if (complex_branch) {
        const double input = matrix_value * static_cast<double>(hash_xor) *
                            vector_value + nonce_mod;
        output_value = pepepow_cuda_v110::safeComplexTransform(input) *
                       vector_value * 1234.0;
      } else {
#if defined(PEPEPOW_CUDA_FP64_SIMPLE_LUT)
        output_value = simple_lookup_fp64[
            row * 64U * 16U + column * 16U + vector[column]];
#elif !defined(PEPEPOW_CUDA_Q22_MOD32_RNE) && !defined(PEPEPOW_CUDA_Q24_RNE) && \
    !defined(PEPEPOW_CUDA_Q28_RNE)
        output_value = matrix_value * 0.0001 * vector_value;
#endif
      }
#if defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
      const std::uint32_t vector_byte = vector[column];
      const std::uint64_t quantized_term = vector_byte == 0U
          ? 0U
          : complex_branch
              ? __double2ull_rn(output_value * kFixedQuantizationScale)
              : simple_lookup_q22[row * 64U * 16U + column * 16U + vector_byte];
#if defined(PEPEPOW_CUDA_Q22_MOD32_RNE)
      fixed_product = static_cast<std::uint32_t>(
          static_cast<std::uint32_t>(fixed_product) +
          static_cast<std::uint32_t>(quantized_term));
#else
      fixed_product += quantized_term;
#endif
      sw = static_cast<double>(fixed_product & kFixedAccumulatorMask) *
           kFixedSelectorScale;
#else
      product += output_value;
      sw = pepepow_cuda_v110::transformFactor(product);
#endif
    }
#if defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
    const std::uint64_t row_integer = fixed_product >> kFixedPointBits;
#else
    const std::uint64_t row_integer = __double2ull_rz(product);
#endif
    if ((row & 1U) == 0U) {
      even_product = row_integer;
    } else {
      scaled_values[row / 2U] = static_cast<std::uint8_t>(
          (even_product + row_integer) & 0xffU);
    }
  }
#endif

  std::uint8_t result[32];
  for (unsigned int byte = 0; byte < 32U; ++byte) {
    result[byte] = static_cast<std::uint8_t>(first_pass[byte] ^ scaled_values[byte]);
  }
  std::uint8_t digest[32];
  blake3Hash32(result, digest);
  std::uint8_t *candidate_digest = digests + static_cast<std::size_t>(index) * 32U;
  for (unsigned int byte = 0; byte < 32U; ++byte) {
    candidate_digest[byte] = digest[31U - byte];
  }
}

#if defined(PEPEPOW_CUDA_BOUNDED_SEARCH_ENGINE)
__global__ void collectTargetCandidates(const std::uint8_t *digests,
                                        std::uint8_t *target,
                                        std::uint32_t nonce_start,
                                        std::uint32_t count,
                                        std::uint32_t *candidate_count,
                                        std::uint32_t *candidate_nonces,
                                        std::uint8_t *candidate_digests) {
  const std::uint32_t index = blockIdx.x * blockDim.x + threadIdx.x;
  if (index >= count) return;
  const std::uint8_t *digest = digests + static_cast<std::size_t>(index) * 32U;
  bool meets_target = true;
  // Core's uint256 target helpers interpret the hash and target as
  // little-endian integers, comparing the most-significant byte first.
  for (int byte = 31; byte >= 0; --byte) {
    if (digest[byte] < target[byte]) break;
    if (digest[byte] > target[byte]) {
      meets_target = false;
      break;
    }
  }
  if (!meets_target) return;

  const std::uint32_t slot = atomicAdd(candidate_count, 1U);
  candidate_nonces[slot] = nonce_start + index;
  std::uint8_t *output = candidate_digests + static_cast<std::size_t>(slot) * 32U;
  for (unsigned int byte = 0; byte < 32U; ++byte) output[byte] = digest[byte];
}
#endif

struct KernelResources {
  int threads_per_block = 0;
  int grid_blocks = 0;
  int registers_per_thread = 0;
  std::size_t local_memory_bytes_per_thread = 0;
  std::size_t static_shared_memory_bytes_per_block = 0;
  int warps_per_block = 0;
  int theoretical_max_active_blocks_per_sm = 0;
  int theoretical_active_warps_per_sm = 0;
  int max_warps_per_sm = 0;
  double theoretical_warp_occupancy_percent = 0.0;
};

template <typename Kernel>
cudaError_t queryKernelResources(Kernel kernel, int threads_per_block,
                                 int grid_blocks,
                                 const cudaDeviceProp &properties,
                                 KernelResources &resources) {
  if (threads_per_block <= 0 || grid_blocks <= 0 ||
      properties.warpSize <= 0 ||
      properties.maxThreadsPerMultiProcessor <= 0) {
    return cudaErrorInvalidConfiguration;
  }
  cudaFuncAttributes attributes{};
  cudaError_t error = cudaFuncGetAttributes(&attributes, kernel);
  if (error != cudaSuccess) return error;
  int max_active_blocks = 0;
  error = cudaOccupancyMaxActiveBlocksPerMultiprocessor(
      &max_active_blocks, kernel, threads_per_block, 0U);
  if (error != cudaSuccess) return error;

  const int max_warps = properties.maxThreadsPerMultiProcessor /
                        properties.warpSize;
  const int warps_per_block =
      (threads_per_block + properties.warpSize - 1) / properties.warpSize;
  const int theoretical_active_warps =
      max_active_blocks * warps_per_block < max_warps
          ? max_active_blocks * warps_per_block : max_warps;
  resources.threads_per_block = threads_per_block;
  resources.grid_blocks = grid_blocks;
  resources.registers_per_thread = attributes.numRegs;
  resources.local_memory_bytes_per_thread = attributes.localSizeBytes;
  resources.static_shared_memory_bytes_per_block = attributes.sharedSizeBytes;
  resources.warps_per_block = warps_per_block;
  resources.theoretical_max_active_blocks_per_sm = max_active_blocks;
  resources.theoretical_active_warps_per_sm = theoretical_active_warps;
  resources.max_warps_per_sm = max_warps;
  resources.theoretical_warp_occupancy_percent =
      100.0 * static_cast<double>(theoretical_active_warps) /
      static_cast<double>(max_warps);
  return cudaSuccess;
}

void writeKernelResources(std::ostream &output,
                          const KernelResources &resources) {
  output << "{\"threads_per_block\":" << resources.threads_per_block
         << ",\"grid_blocks\":" << resources.grid_blocks
         << ",\"registers_per_thread\":" << resources.registers_per_thread
         << ",\"local_memory_bytes_per_thread\":"
         << resources.local_memory_bytes_per_thread
         << ",\"static_shared_memory_bytes_per_block\":"
         << resources.static_shared_memory_bytes_per_block
         << ",\"warps_per_block\":" << resources.warps_per_block
         << ",\"theoretical_max_active_blocks_per_sm\":"
         << resources.theoretical_max_active_blocks_per_sm
         << ",\"theoretical_active_warps_per_sm\":"
         << resources.theoretical_active_warps_per_sm
         << ",\"max_warps_per_sm\":" << resources.max_warps_per_sm
         << ",\"theoretical_warp_occupancy_percent\":"
         << resources.theoretical_warp_occupancy_percent << '}';
}

const char *errorName(ErrorCode error) {
  switch (error) {
    case ErrorCode::no_device: return "no_device";
    case ErrorCode::driver_unavailable: return "driver_unavailable";
    case ErrorCode::initialization_failed: return "initialization_failed";
    case ErrorCode::cuda_failure: return "cuda_failure";
    case ErrorCode::output_failure: return "output_failure";
    case ErrorCode::invalid_arguments: return "invalid_arguments";
  }
  return "cuda_failure";
}

int exitCode(ErrorCode error) {
  switch (error) {
    case ErrorCode::no_device: return 2;
    case ErrorCode::driver_unavailable: return 3;
    case ErrorCode::initialization_failed: return 4;
    case ErrorCode::cuda_failure: return 5;
    case ErrorCode::output_failure: return 6;
    case ErrorCode::invalid_arguments: return 64;
  }
  return 5;
}

ErrorCode classify(cudaError_t error) {
  switch (error) {
    case cudaErrorNoDevice: return ErrorCode::no_device;
    case cudaErrorInsufficientDriver: return ErrorCode::driver_unavailable;
    case cudaErrorInitializationError: return ErrorCode::initialization_failed;
    default: return ErrorCode::cuda_failure;
  }
}

const char *cudaErrorName(cudaError_t error) {
  switch (error) {
    case cudaSuccess: return "cudaSuccess";
    case cudaErrorNoDevice: return "cudaErrorNoDevice";
    case cudaErrorInsufficientDriver: return "cudaErrorInsufficientDriver";
    case cudaErrorInitializationError: return "cudaErrorInitializationError";
    case cudaErrorMemoryAllocation: return "cudaErrorMemoryAllocation";
    default: return "cudaErrorOther";
  }
}

void emitError(ErrorCode code, cudaError_t cuda_error) {
  std::cout << "{\"schema_version\":1,\"status\":\"error\","
            << "\"stage\":\"hoohash_v110_full_digest_experiment\","
            << "\"nonce_start\":null,\"nonce_count\":null,"
            << "\"error\":{\"code\":\"" << errorName(code)
            << "\",\"cuda_error\":\"" << cudaErrorName(cuda_error)
            << "\",\"exit_code\":" << exitCode(code) << "}}\n";
}

bool decodeHeader(std::string_view text, std::uint8_t output[80]) {
  if (text.size() != 160U) return false;
  auto nibble = [](char value) -> int {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
  };
  for (std::size_t index = 0; index < 80U; ++index) {
    const int high = nibble(text[index * 2U]);
    const int low = nibble(text[index * 2U + 1U]);
    if (high < 0 || low < 0) return false;
    output[index] = static_cast<std::uint8_t>((high << 4) | low);
  }
  return true;
}

bool parseUint32(std::string_view text, std::uint32_t &value) {
  if (text.empty()) return false;
  const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
  return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

void writeLittleEndian32(std::ostream &output, std::uint32_t value) {
  const char bytes[4] = {static_cast<char>(value),
                         static_cast<char>(value >> 8U),
                         static_cast<char>(value >> 16U),
                         static_cast<char>(value >> 24U)};
  output.write(bytes, sizeof(bytes));
}

std::string jsonEscape(std::string_view value) {
  std::string escaped;
  for (const unsigned char character : value) {
    if (character == '"' || character == '\\') {
      escaped.push_back('\\');
      escaped.push_back(static_cast<char>(character));
    } else if (character < 0x20U) {
      constexpr char digits[] = "0123456789abcdef";
      escaped.append("\\u00");
      escaped.push_back(digits[character >> 4U]);
      escaped.push_back(digits[character & 0x0fU]);
    } else {
      escaped.push_back(static_cast<char>(character));
    }
  }
  return escaped;
}

bool writeTranscript(const std::string &path, std::uint32_t count,
                     const std::vector<std::uint8_t> &digests) {
  std::ofstream output(path, std::ios::binary);
  if (!output.write(kOutputMagic, sizeof(kOutputMagic))) return false;
  writeLittleEndian32(output, count);
  output.write(reinterpret_cast<const char *>(digests.data()),
               static_cast<std::streamsize>(digests.size()));
  return output.good();
}

[[maybe_unused]] int run(const std::uint8_t header[80], std::uint32_t nonce_start,
                         std::uint32_t count, const std::string &output_path) {
  int device_count = 0;
  cudaError_t error = cudaGetDeviceCount(&device_count);
  if (error != cudaSuccess) {
    const ErrorCode code = classify(error);
    emitError(code, error);
    return exitCode(code);
  }
  if (device_count <= 0) {
    emitError(ErrorCode::no_device, cudaErrorNoDevice);
    return exitCode(ErrorCode::no_device);
  }

  std::uint8_t *device_header = nullptr;
  std::uint8_t *device_first_passes = nullptr;
  std::uint8_t *device_matrix_seed = nullptr;
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
  std::uint32_t *device_midstate = nullptr;
#endif
  double *device_matrix = nullptr;
  std::uint8_t *device_digests = nullptr;
  cudaEvent_t pipeline_begin = nullptr;
  cudaEvent_t prepare_end = nullptr;
  cudaEvent_t matrix_end = nullptr;
  cudaEvent_t pipeline_end = nullptr;
  float pipeline_elapsed_ms = 0.0F;
  float prepare_elapsed_ms = 0.0F;
  float matrix_elapsed_ms = 0.0F;
  float digest_elapsed_ms = 0.0F;
  const std::size_t digest_bytes = static_cast<std::size_t>(count) * 32U;
  error = cudaMalloc(reinterpret_cast<void **>(&device_header), 80U);
  if (error == cudaSuccess) {
    error = cudaMalloc(reinterpret_cast<void **>(&device_first_passes), digest_bytes);
  }
  if (error == cudaSuccess) {
    error = cudaMalloc(reinterpret_cast<void **>(&device_matrix_seed), 32U);
  }
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
  if (error == cudaSuccess) {
    error = cudaMalloc(reinterpret_cast<void **>(&device_midstate),
                       8U * sizeof(std::uint32_t));
  }
#endif
  if (error == cudaSuccess) {
    error = cudaMalloc(reinterpret_cast<void **>(&device_matrix),
                       matrixAllocationBytes());
  }
  if (error == cudaSuccess) {
    error = cudaMalloc(reinterpret_cast<void **>(&device_digests), digest_bytes);
  }
  if (error == cudaSuccess) {
    error = cudaMemcpy(device_header, header, 80U, cudaMemcpyHostToDevice);
  }
  if (error == cudaSuccess) error = cudaEventCreate(&pipeline_begin);
  if (error == cudaSuccess) error = cudaEventCreate(&prepare_end);
  if (error == cudaSuccess) error = cudaEventCreate(&matrix_end);
  if (error == cudaSuccess) error = cudaEventCreate(&pipeline_end);
  if (error == cudaSuccess) error = cudaEventRecord(pipeline_begin);

  if (error == cudaSuccess) {
    constexpr unsigned int threads = 128U;
    const unsigned int blocks = (count + threads - 1U) / threads;
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
    prepareJobBlake3Midstate<<<1, 1>>>(device_header, device_midstate,
                                       device_matrix_seed);
    error = cudaGetLastError();
    if (error == cudaSuccess) {
      prepareHashInputsMidstate<<<blocks, threads>>>(
          device_header, device_midstate, nonce_start, count,
          device_first_passes);
      error = cudaGetLastError();
    }
#else
    prepareHashInputs<<<blocks, threads>>>(device_header, nonce_start, count,
                                           device_first_passes,
                                           device_matrix_seed);
    error = cudaGetLastError();
#endif
    if (error == cudaSuccess) error = cudaEventRecord(prepare_end);
  }
  if (error == cudaSuccess) {
    generateMatrix<<<1, 1>>>(device_matrix_seed, device_matrix);
    error = cudaGetLastError();
#if defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28) || \
    defined(PEPEPOW_CUDA_FP64_SIMPLE_LUT) || \
    defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
    if (error == cudaSuccess) error = generateSimpleLookups(device_matrix);
#endif
    if (error == cudaSuccess) error = cudaEventRecord(matrix_end);
  }
  if (error == cudaSuccess) {
    constexpr unsigned int threads = 128U;
    const unsigned int blocks = (count + threads - 1U) / threads;
    calculateDigests<<<blocks, threads>>>(
        device_first_passes, device_matrix,
        simpleLookupPointer(device_matrix, 0U),
        simpleLookupPointer(device_matrix, 1U),
        simpleDoubleLookupPointer(device_matrix, 0U),
        nonce_start, count, device_digests);
    error = cudaGetLastError();
  }
  if (error == cudaSuccess) error = cudaEventRecord(pipeline_end);
  if (error == cudaSuccess) error = cudaEventSynchronize(pipeline_end);
  if (error == cudaSuccess) {
    error = cudaEventElapsedTime(&pipeline_elapsed_ms,
                                 pipeline_begin, pipeline_end);
  }
  if (error == cudaSuccess) {
    error = cudaEventElapsedTime(&prepare_elapsed_ms, pipeline_begin,
                                 prepare_end);
  }
  if (error == cudaSuccess) {
    error = cudaEventElapsedTime(&matrix_elapsed_ms, prepare_end, matrix_end);
  }
  if (error == cudaSuccess) {
    error = cudaEventElapsedTime(&digest_elapsed_ms, matrix_end, pipeline_end);
  }

  std::vector<std::uint8_t> host_digests(digest_bytes);
  if (error == cudaSuccess) {
    error = cudaMemcpy(host_digests.data(), device_digests, digest_bytes,
                       cudaMemcpyDeviceToHost);
  }
  const cudaError_t free_digests = device_digests == nullptr
      ? cudaSuccess : cudaFree(device_digests);
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
  const cudaError_t free_midstate = device_midstate == nullptr
      ? cudaSuccess : cudaFree(device_midstate);
#endif
  const cudaError_t free_matrix = device_matrix == nullptr
      ? cudaSuccess : cudaFree(device_matrix);
  const cudaError_t free_seed = device_matrix_seed == nullptr
      ? cudaSuccess : cudaFree(device_matrix_seed);
  const cudaError_t free_first_passes = device_first_passes == nullptr
      ? cudaSuccess : cudaFree(device_first_passes);
  const cudaError_t free_header = device_header == nullptr
      ? cudaSuccess : cudaFree(device_header);
  const cudaError_t destroy_pipeline_end = pipeline_end == nullptr
      ? cudaSuccess : cudaEventDestroy(pipeline_end);
  const cudaError_t destroy_matrix_end = matrix_end == nullptr
      ? cudaSuccess : cudaEventDestroy(matrix_end);
  const cudaError_t destroy_prepare_end = prepare_end == nullptr
      ? cudaSuccess : cudaEventDestroy(prepare_end);
  const cudaError_t destroy_pipeline_begin = pipeline_begin == nullptr
      ? cudaSuccess : cudaEventDestroy(pipeline_begin);
  if (error == cudaSuccess && free_digests != cudaSuccess) error = free_digests;
  if (error == cudaSuccess && free_matrix != cudaSuccess) error = free_matrix;
  if (error == cudaSuccess && free_seed != cudaSuccess) error = free_seed;
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
  if (error == cudaSuccess && free_midstate != cudaSuccess) error = free_midstate;
#endif
  if (error == cudaSuccess && free_first_passes != cudaSuccess) error = free_first_passes;
  if (error == cudaSuccess && free_header != cudaSuccess) error = free_header;
  if (error == cudaSuccess && destroy_pipeline_end != cudaSuccess) {
    error = destroy_pipeline_end;
  }
  if (error == cudaSuccess && destroy_matrix_end != cudaSuccess) {
    error = destroy_matrix_end;
  }
  if (error == cudaSuccess && destroy_prepare_end != cudaSuccess) {
    error = destroy_prepare_end;
  }
  if (error == cudaSuccess && destroy_pipeline_begin != cudaSuccess) {
    error = destroy_pipeline_begin;
  }
  if (error != cudaSuccess) {
    const ErrorCode code = classify(error);
    emitError(code, error);
    return exitCode(code);
  }
  if (!(pipeline_elapsed_ms > 0.0F) || !std::isfinite(pipeline_elapsed_ms)) {
    emitError(ErrorCode::cuda_failure, cudaErrorUnknown);
    return exitCode(ErrorCode::cuda_failure);
  }
  if (prepare_elapsed_ms < 0.0F || !std::isfinite(prepare_elapsed_ms) ||
      matrix_elapsed_ms < 0.0F || !std::isfinite(matrix_elapsed_ms) ||
      digest_elapsed_ms < 0.0F || !std::isfinite(digest_elapsed_ms)) {
    emitError(ErrorCode::cuda_failure, cudaErrorUnknown);
    return exitCode(ErrorCode::cuda_failure);
  }

  if (!writeTranscript(output_path, count, host_digests)) {
    emitError(ErrorCode::output_failure, cudaSuccess);
    return exitCode(ErrorCode::output_failure);
  }

  cudaDeviceProp properties{};
  error = cudaGetDeviceProperties(&properties, 0);
  if (error != cudaSuccess) {
    const ErrorCode code = classify(error);
    emitError(code, error);
    return exitCode(code);
  }
  constexpr int digest_threads = 128;
  const int digest_blocks = static_cast<int>(
      (count + static_cast<std::uint32_t>(digest_threads) - 1U) /
      static_cast<std::uint32_t>(digest_threads));
  KernelResources prepare_resources{};
  KernelResources matrix_resources{};
  KernelResources digest_resources{};
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
  error = queryKernelResources(prepareHashInputsMidstate, digest_threads,
                               digest_blocks, properties, prepare_resources);
#else
  error = queryKernelResources(prepareHashInputs, digest_threads,
                               digest_blocks, properties, prepare_resources);
#endif
  if (error == cudaSuccess) {
    error = queryKernelResources(generateMatrix, 1, 1, properties,
                                 matrix_resources);
  }
  if (error == cudaSuccess) {
    error = queryKernelResources(calculateDigests, digest_threads,
                                 digest_blocks, properties, digest_resources);
  }
  if (error != cudaSuccess) {
    const ErrorCode code = classify(error);
    emitError(code, error);
    return exitCode(code);
  }
  int driver_version = 0;
  int runtime_version = 0;
  error = cudaDriverGetVersion(&driver_version);
  if (error == cudaSuccess) error = cudaRuntimeGetVersion(&runtime_version);
  if (error != cudaSuccess) {
    const ErrorCode code = classify(error);
    emitError(code, error);
    return exitCode(code);
  }
  std::cout << "{\"schema_version\":1,\"status\":\"ok\","
            << std::setprecision(17)
            << "\"stage\":\"hoohash_v110_full_digest_experiment\","
            << "\"nonce_start\":" << nonce_start
            << ",\"nonce_count\":" << count
            << ",\"digest_count\":" << count
            << ",\"gpu_pipeline_ms\":" << pipeline_elapsed_ms
            << ",\"gpu_pipeline_digests_per_second\":"
            << (static_cast<double>(count) * 1000.0 /
                static_cast<double>(pipeline_elapsed_ms))
            << ",\"gpu_pipeline_timing_scope\":\"CUDA event intervals bracket "
               "the three ordered kernels; exclude host setup, allocation, "
               "transfer, oracle, and output; intervals may include device idle "
               "time while the host queues launches; not miner hashrate\""
            << ",\"kernel_event_intervals_ms\":{"
            << "\"prepare_hash_inputs\":" << prepare_elapsed_ms
            << ",\"matrix_generation\":" << matrix_elapsed_ms
            << ",\"digest_calculation\":" << digest_elapsed_ms << '}'
            << ",\"kernel_resource_model\":\"CUDA Runtime function attributes "
               "and max-active-block calculation; theoretical per-SM occupancy, "
               "not measured achieved occupancy\""
            << ",\"warp_size\":" << properties.warpSize
            << ",\"kernel_resources\":{\"prepareHashInputs\":";
  writeKernelResources(std::cout, prepare_resources);
  std::cout << ",\"generateMatrix\":";
  writeKernelResources(std::cout, matrix_resources);
  std::cout << ",\"calculateDigests\":";
  writeKernelResources(std::cout, digest_resources);
  std::cout << '}'
            << ",\"device\":{\"index\":0,\"name\":\""
            << jsonEscape(properties.name) << "\",\"compute_capability\":\""
            << properties.major << '.' << properties.minor << "\"},"
            << "\"cuda_versions\":{\"driver_api\":" << driver_version
            << ",\"runtime_api\":" << runtime_version
            << ",\"toolkit_build\":\"" << PEPEPOW_CUDA_TOOLKIT_VERSION
            << "\"},\"error\":null}\n";
  return 0;
}

#if defined(PEPEPOW_CUDA_BOUNDED_SEARCH_ENGINE)
constexpr std::uint32_t kMaximumSearchBatch = 256U;
constexpr std::uint64_t kNonceSpaceSize = std::uint64_t{1} << 32U;
constexpr std::uint32_t kMaximumSearchTimeoutMs = 60000U;
volatile std::sig_atomic_t g_search_cancel_requested = 0;
std::string g_search_cancel_file;
std::atomic_bool *g_search_cancel_atomic = nullptr;

void requestSearchCancellation(int) { g_search_cancel_requested = 1; }

bool searchCancellationRequested() {
  if (g_search_cancel_requested != 0) return true;
  if (g_search_cancel_atomic != nullptr &&
      g_search_cancel_atomic->load(std::memory_order_acquire)) return true;
  if (g_search_cancel_file.empty()) return false;
  std::error_code error;
  const bool exists = std::filesystem::exists(g_search_cancel_file, error);
  return error || exists;
}

const char *searchCancellationReason() {
  if (g_search_cancel_requested != 0) return "signal";
  if (g_search_cancel_atomic != nullptr &&
      g_search_cancel_atomic->load(std::memory_order_acquire)) return "cancelled";
  return "cancel_file";
}

std::uint32_t readLittleEndian32Host(const std::uint8_t *data) {
  return static_cast<std::uint32_t>(data[0]) |
         (static_cast<std::uint32_t>(data[1]) << 8U) |
         (static_cast<std::uint32_t>(data[2]) << 16U) |
         (static_cast<std::uint32_t>(data[3]) << 24U);
}

bool decodeTarget(std::string_view text, std::uint8_t output[32]) {
  if (text.size() != 64U) return false;
  auto nibble = [](char value) -> int {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
  };
  for (std::size_t index = 0; index < 32U; ++index) {
    const int high = nibble(text[index * 2U]);
    const int low = nibble(text[index * 2U + 1U]);
    if (high < 0 || low < 0) return false;
    output[index] = static_cast<std::uint8_t>((high << 4) | low);
  }
  return true;
}

bool parseUint64(std::string_view text, std::uint64_t &value) {
  if (text.empty()) return false;
  const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
  return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

std::string encodeHex(const std::uint8_t *data, std::size_t size) {
  constexpr char digits[] = "0123456789abcdef";
  std::string output(size * 2U, '0');
  for (std::size_t index = 0; index < size; ++index) {
    output[index * 2U] = digits[data[index] >> 4U];
    output[index * 2U + 1U] = digits[data[index] & 0x0fU];
  }
  return output;
}

enum class SearchError {
  no_device,
  driver_unavailable,
  initialization_failed,
  cuda_failure,
  verifier_unavailable,
  gpu_digest_mismatch,
  cpu_target_reject,
  candidate_contract_failure,
  invalid_arguments,
};

struct SearchLifecycleTimings {
  // Host-side elapsed intervals use std::chrono::steady_clock. They are
  // diagnostic boundaries and may enclose CUDA work measured separately.
  std::uint64_t cuda_device_discovery_wall_us = 0U;
  std::uint64_t cuda_context_init_wall_us = 0U;
  std::uint64_t device_buffer_allocation_wall_us = 0U;
  std::uint64_t cuda_event_creation_wall_us = 0U;
  std::uint64_t job_prepare_wall_us = 0U;
  std::uint64_t matrix_prepare_cuda_event_us = 0U;
  std::uint64_t gpu_kernel_cuda_event_us = 0U;
  std::uint64_t host_to_device_wall_us = 0U;
  std::uint64_t device_to_host_wall_us = 0U;
  std::uint64_t helper_cpu_candidate_recheck_wall_us = 0U;
  std::uint64_t device_buffer_cleanup_wall_us = 0U;
  std::uint64_t cuda_event_cleanup_wall_us = 0U;
};

const char *searchErrorName(SearchError error) {
  switch (error) {
    case SearchError::no_device: return "no_device";
    case SearchError::driver_unavailable: return "driver_unavailable";
    case SearchError::initialization_failed: return "initialization_failed";
    case SearchError::cuda_failure: return "cuda_failure";
    case SearchError::verifier_unavailable: return "verifier_unavailable";
    case SearchError::gpu_digest_mismatch: return "gpu_digest_mismatch";
    case SearchError::cpu_target_reject: return "cpu_target_reject";
    case SearchError::candidate_contract_failure: return "candidate_contract_failure";
    case SearchError::invalid_arguments: return "invalid_arguments";
  }
  return "cuda_failure";
}

int searchErrorExitCode(SearchError error) {
  switch (error) {
    case SearchError::no_device: return 2;
    case SearchError::driver_unavailable: return 3;
    case SearchError::initialization_failed: return 4;
    case SearchError::cuda_failure: return 5;
    case SearchError::verifier_unavailable: return 6;
    case SearchError::gpu_digest_mismatch: return 7;
    case SearchError::cpu_target_reject: return 8;
    case SearchError::candidate_contract_failure: return 9;
    case SearchError::invalid_arguments: return 64;
  }
  return 5;
}

SearchError classifySearchCudaError(cudaError_t error) {
  switch (error) {
    case cudaErrorNoDevice: return SearchError::no_device;
    case cudaErrorInsufficientDriver: return SearchError::driver_unavailable;
    case cudaErrorInitializationError: return SearchError::initialization_failed;
    default: return SearchError::cuda_failure;
  }
}

void emitSearchError(SearchError code, cudaError_t cuda_error,
                     std::uint64_t nonce_start, std::uint64_t nonce_count,
                     std::uint64_t processed_count,
                     std::uint32_t failed_nonce = 0U,
                     std::string_view gpu_digest = {},
                     std::string_view cpu_digest = {}) {
  std::cout << "{\"schema_version\":1,\"status\":\"error\","
            << "\"engine\":\"cuda_hoohash_v110_bounded_search\","
            << "\"nonce_start\":" << nonce_start
            << ",\"nonce_count\":" << nonce_count
            << ",\"processed_count\":" << processed_count
            << ",\"error\":{\"code\":\"" << searchErrorName(code)
            << "\",\"cuda_error\":\"" << cudaErrorName(cuda_error)
            << "\",\"exit_code\":" << searchErrorExitCode(code);
  if (code == SearchError::gpu_digest_mismatch ||
      code == SearchError::cpu_target_reject) {
    std::cout << ",\"nonce\":" << failed_nonce
              << ",\"gpu_digest_hex\":\"" << gpu_digest
              << "\",\"cpu_digest_hex\":\"" << cpu_digest << '"';
  }
  std::cout << "}}\n";
}

#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
unsigned int configured_cuda_failure_index(const char *name) {
  const char *value = std::getenv(name);
  if (value == nullptr || value[0] == '\0') return 0U;
  unsigned int result = 0U;
  const char *end = value + std::strlen(value);
  const auto parsed = std::from_chars(value, end, result);
  return parsed.ec == std::errc{} && parsed.ptr == end ? result : 0U;
}

bool cuda_resource_failure_requested(const char *name, unsigned int index) {
  if (configured_cuda_failure_index(name) != index || index == 0U) return false;
  std::cerr << "cuda_test_fault " << name << " index=" << index << '\n';
  return true;
}

bool cuda_resource_cleanup_report_requested() {
  const char *value = std::getenv("PEPEPOW_CUDA_TEST_RESOURCE_CLEANUP_REPORT");
  return value != nullptr && std::string_view(value) == "1";
}
#endif

struct SearchDeviceBuffers {
  std::uint8_t *header = nullptr;
  std::uint8_t *target = nullptr;
  std::uint8_t *first_passes = nullptr;
  std::uint8_t *matrix_seed = nullptr;
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
  std::uint32_t *midstate = nullptr;
#endif
  double *matrix = nullptr;
  std::uint8_t *digests = nullptr;
  std::uint32_t *candidate_count = nullptr;
  std::uint32_t *candidate_nonces = nullptr;
  std::uint8_t *candidate_digests = nullptr;
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
  std::size_t released_count = 0U;
#endif

  SearchDeviceBuffers() = default;
  SearchDeviceBuffers(const SearchDeviceBuffers &) = delete;
  SearchDeviceBuffers &operator=(const SearchDeviceBuffers &) = delete;

  cudaError_t allocate(std::uint32_t batch_capacity) {
    const std::size_t digest_bytes = static_cast<std::size_t>(batch_capacity) * 32U;
    unsigned int allocation_index = 0U;
    const auto allocate_buffer = [&allocation_index](auto **buffer,
                                                     std::size_t bytes) {
      ++allocation_index;
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
      if (cuda_resource_failure_requested(
              "PEPEPOW_CUDA_TEST_FAIL_ALLOCATION_AT", allocation_index))
        return cudaErrorMemoryAllocation;
#endif
      return cudaMalloc(reinterpret_cast<void **>(buffer), bytes);
    };
    cudaError_t error = allocate_buffer(&header, 80U);
    if (error == cudaSuccess) error = allocate_buffer(&target, 32U);
    if (error == cudaSuccess) {
      error = allocate_buffer(&first_passes, digest_bytes);
    }
    if (error == cudaSuccess) {
      error = allocate_buffer(&matrix_seed, 32U);
    }
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
    if (error == cudaSuccess) {
      error = allocate_buffer(&midstate, 8U * sizeof(std::uint32_t));
    }
#endif
    if (error == cudaSuccess) {
      error = allocate_buffer(&matrix, matrixAllocationBytes());
    }
    if (error == cudaSuccess) error = allocate_buffer(&digests, digest_bytes);
    if (error == cudaSuccess) {
      error = allocate_buffer(&candidate_count, sizeof(std::uint32_t));
    }
    if (error == cudaSuccess) {
      error = allocate_buffer(
          &candidate_nonces,
          static_cast<std::size_t>(batch_capacity) * sizeof(std::uint32_t));
    }
    if (error == cudaSuccess) {
      error = allocate_buffer(&candidate_digests, digest_bytes);
    }
    return error;
  }

  cudaError_t release() {
    cudaError_t first_error = cudaSuccess;
    auto free_buffer = [this, &first_error](auto *&buffer) {
      if (buffer == nullptr) return;
      const cudaError_t error = cudaFree(buffer);
      if (first_error == cudaSuccess && error != cudaSuccess) first_error = error;
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
      if (error == cudaSuccess) ++released_count;
#endif
      buffer = nullptr;
    };
    free_buffer(candidate_digests);
    free_buffer(candidate_nonces);
    free_buffer(candidate_count);
    free_buffer(digests);
    free_buffer(matrix);
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
    free_buffer(midstate);
#endif
    free_buffer(matrix_seed);
    free_buffer(first_passes);
    free_buffer(target);
    free_buffer(header);
    return first_error;
  }

#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
  std::size_t released_buffer_count() const noexcept { return released_count; }
#endif

  ~SearchDeviceBuffers() { (void)release(); }
};

struct SearchKernelEvents {
  cudaEvent_t started = nullptr;
  cudaEvent_t finished = nullptr;
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
  std::size_t destroyed_count = 0U;
#endif

  SearchKernelEvents() = default;
  SearchKernelEvents(const SearchKernelEvents &) = delete;
  SearchKernelEvents &operator=(const SearchKernelEvents &) = delete;

  cudaError_t create() {
    unsigned int event_index = 0U;
    const auto create_event = [&event_index](cudaEvent_t *event) {
      ++event_index;
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
      if (cuda_resource_failure_requested("PEPEPOW_CUDA_TEST_FAIL_EVENT_AT",
                                          event_index))
        return cudaErrorMemoryAllocation;
#endif
      return cudaEventCreate(event);
    };
    cudaError_t error = create_event(&started);
    if (error == cudaSuccess) error = create_event(&finished);
    if (error != cudaSuccess) (void)release();
    return error;
  }

  cudaError_t release() {
    cudaError_t first_error = cudaSuccess;
    if (finished != nullptr) {
      const cudaError_t error = cudaEventDestroy(finished);
      if (first_error == cudaSuccess && error != cudaSuccess) first_error = error;
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
      if (error == cudaSuccess) ++destroyed_count;
#endif
      finished = nullptr;
    }
    if (started != nullptr) {
      const cudaError_t error = cudaEventDestroy(started);
      if (first_error == cudaSuccess && error != cudaSuccess) first_error = error;
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
      if (error == cudaSuccess) ++destroyed_count;
#endif
      started = nullptr;
    }
    return first_error;
  }

#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
  std::size_t destroyed_event_count() const noexcept { return destroyed_count; }
#endif

  ~SearchKernelEvents() { (void)release(); }
};

#ifndef PEPEPOW_CUDA_BUILD_ID
#define PEPEPOW_CUDA_BUILD_ID "unversioned-cuda-build"
#endif

// Owns all CUDA allocations and events used by bounded search. A one-shot
// invocation keeps this object on its stack; the persistent child retains one
// instance across requests with a fixed batch capacity.
class SearchDeviceResources final {
 public:
  SearchDeviceResources() = default;
  SearchDeviceResources(const SearchDeviceResources &) = delete;
  SearchDeviceResources &operator=(const SearchDeviceResources &) = delete;
  ~SearchDeviceResources() {
    (void)release();
#if defined(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
    if (cuda_resource_cleanup_report_requested()) {
      std::cerr << "cuda_test_resource_cleanup buffers_released="
                << buffers_.released_buffer_count()
                << " events_destroyed=" << events_.destroyed_event_count() << '\n';
    }
#endif
  }

  cudaError_t initialize(std::uint32_t batch_capacity,
                         SearchLifecycleTimings &timings) {
    if (initialized_) {
      if (batch_capacity != batch_capacity_) return cudaErrorInvalidValue;
      return cudaSetDevice(device_);
    }

    const auto elapsed_us = [](const auto &start, const auto &end) {
      return static_cast<std::uint64_t>(std::chrono::duration_cast<
          std::chrono::microseconds>(end - start).count());
    };
    int device_count = 0;
    const auto discovery_started = std::chrono::steady_clock::now();
    cudaError_t error = cudaGetDeviceCount(&device_count);
    timings.cuda_device_discovery_wall_us = elapsed_us(
        discovery_started, std::chrono::steady_clock::now());
    if (error == cudaSuccess && device_count <= 0) error = cudaErrorNoDevice;
    if (error != cudaSuccess) return error;

    device_ = 0;
    const auto context_started = std::chrono::steady_clock::now();
    error = cudaSetDevice(device_);
    if (error == cudaSuccess) error = cudaFree(nullptr);
    timings.cuda_context_init_wall_us = elapsed_us(
        context_started, std::chrono::steady_clock::now());
    if (error == cudaSuccess) error = cudaGetDeviceProperties(&properties_, device_);
    if (error == cudaSuccess) device_uuid_ = properties_.uuid;
    if (error != cudaSuccess) return error;

    const auto allocation_started = std::chrono::steady_clock::now();
    error = buffers_.allocate(batch_capacity);
    timings.device_buffer_allocation_wall_us = elapsed_us(
        allocation_started, std::chrono::steady_clock::now());
    const auto event_creation_started = std::chrono::steady_clock::now();
    if (error == cudaSuccess) error = events_.create();
    timings.cuda_event_creation_wall_us = elapsed_us(
        event_creation_started, std::chrono::steady_clock::now());
    if (error != cudaSuccess) {
      (void)release();
      return error;
    }

    batch_capacity_ = batch_capacity;
    initialized_ = true;
    return cudaSuccess;
  }

  SearchDeviceBuffers &buffers() noexcept { return buffers_; }
  SearchKernelEvents &events() noexcept { return events_; }
  const cudaDeviceProp &properties() const noexcept { return properties_; }
  int device() const noexcept { return device_; }

  bool matrix_cache_matches(const std::uint8_t header[pepepow::kCudaHeaderBytes],
                            std::uint64_t connection_generation,
                            std::uint64_t job_generation) const {
    if (!initialized_) return false;
    std::array<std::uint8_t, pepepow::kCudaHeaderBytes> full_header{};
    std::copy_n(header, full_header.size(), full_header.begin());
    return matrix_cache_.matches(pepepow::make_cuda_matrix_cache_key(
        full_header, "hoohash-v110-cuda-fp64-v1", PEPEPOW_CUDA_BUILD_ID,
        device_identity(), connection_generation, job_generation));
  }

  void remember_matrix(const std::uint8_t header[pepepow::kCudaHeaderBytes],
                       std::uint64_t connection_generation,
                       std::uint64_t job_generation) {
    std::array<std::uint8_t, pepepow::kCudaHeaderBytes> full_header{};
    std::copy_n(header, full_header.size(), full_header.begin());
    matrix_cache_.remember(pepepow::make_cuda_matrix_cache_key(
        full_header, "hoohash-v110-cuda-fp64-v1", PEPEPOW_CUDA_BUILD_ID,
        device_identity(), connection_generation, job_generation));
  }

  void invalidate_matrix() noexcept { matrix_cache_.invalidate(); }

  cudaError_t release_buffers() { return buffers_.release(); }
  cudaError_t release_events() { return events_.release(); }

  void mark_released() noexcept {
    initialized_ = false;
    batch_capacity_ = 0;
    invalidate_matrix();
  }

  cudaError_t release() {
    cudaError_t first_error = events_.release();
    const cudaError_t buffer_error = buffers_.release();
    if (first_error == cudaSuccess) first_error = buffer_error;
    mark_released();
    return first_error;
  }

 private:
  std::string device_identity() const {
    constexpr char digits[] = "0123456789abcdef";
    std::string result = "cuda-device-" + std::to_string(device_) + ";uuid=";
    result.reserve(result.size() + sizeof(device_uuid_.bytes) * 2U);
    for (const unsigned char byte : device_uuid_.bytes) {
      result.push_back(digits[byte >> 4U]);
      result.push_back(digits[byte & 0x0fU]);
    }
    return result;
  }

  SearchDeviceBuffers buffers_;
  SearchKernelEvents events_;
  cudaDeviceProp properties_{};
  cudaUUID_t device_uuid_{};
  pepepow::CudaMatrixCacheIdentity matrix_cache_;
  std::uint32_t batch_capacity_ = 0;
  int device_ = 0;
  bool initialized_ = false;
};

struct SearchCandidate {
  std::uint32_t nonce = 0;
  std::array<std::uint8_t, 32> digest{};
};

class TemporaryTranscript {
 public:
  TemporaryTranscript() {
#ifdef _WIN32
    char directory[MAX_PATH + 1U]{};
    const DWORD length = GetTempPathA(static_cast<DWORD>(sizeof(directory)), directory);
    if (length == 0U || length >= sizeof(directory)) return;
    if (GetTempFileNameA(directory, "ppw", 0U, path_) == 0U) path_[0] = '\0';
#else
    char pattern[] = "/tmp/pepepow-cuda-search-XXXXXX";
    const int descriptor = mkstemp(pattern);
    if (descriptor < 0) return;
    close(descriptor);
    path_ = pattern;
#endif
  }

  TemporaryTranscript(const TemporaryTranscript &) = delete;
  TemporaryTranscript &operator=(const TemporaryTranscript &) = delete;

  ~TemporaryTranscript() {
#ifdef _WIN32
    if (path_[0] != '\0') DeleteFileA(path_);
#else
    if (!path_.empty()) std::remove(path_.c_str());
#endif
  }

  bool valid() const {
#ifdef _WIN32
    return path_[0] != '\0';
#else
    return !path_.empty();
#endif
  }

  const char *path() const {
#ifdef _WIN32
    return path_;
#else
    return path_.c_str();
#endif
  }

 private:
#ifdef _WIN32
  char path_[MAX_PATH + 1U]{};
#else
  std::string path_;
#endif
};

std::string quoteWindowsArgument(std::string_view argument) {
  std::string quoted("\"");
  std::size_t backslashes = 0U;
  for (const char character : argument) {
    if (character == '\\') {
      ++backslashes;
      continue;
    }
    if (character == '"') {
      quoted.append(backslashes * 2U + 1U, '\\');
      quoted.push_back('"');
      backslashes = 0U;
      continue;
    }
    quoted.append(backslashes, '\\');
    backslashes = 0U;
    quoted.push_back(character);
  }
  quoted.append(backslashes * 2U, '\\');
  quoted.push_back('"');
  return quoted;
}

bool runCoreOracle(const std::string &oracle_path, const std::string &header_hex,
                   std::uint32_t nonce_start, std::uint32_t nonce_count,
                   const char *output_path) {
  const std::string start_text = std::to_string(nonce_start);
  const std::string count_text = std::to_string(nonce_count);
#ifdef _WIN32
  const std::vector<std::string> arguments = {
      oracle_path, "--header-hex", header_hex, "--nonce-start", start_text,
      "--nonce-count", count_text, "--output", output_path};
  std::string command_line;
  for (const auto &argument : arguments) {
    if (!command_line.empty()) command_line.push_back(' ');
    command_line.append(quoteWindowsArgument(argument));
  }
  HANDLE null_output = CreateFileA("NUL", GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                                  nullptr);
  if (null_output == INVALID_HANDLE_VALUE) return false;
  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  startup.hStdOutput = null_output;
  startup.hStdError = null_output;
  PROCESS_INFORMATION process{};
  const BOOL created = CreateProcessA(
      oracle_path.c_str(), command_line.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
  CloseHandle(null_output);
  if (!created) return false;
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(10);
  DWORD wait_result = WAIT_TIMEOUT;
  while (std::chrono::steady_clock::now() < deadline) {
    wait_result = WaitForSingleObject(process.hProcess, 10U);
    if (wait_result == WAIT_OBJECT_0 || wait_result == WAIT_FAILED) break;
    if (searchCancellationRequested()) break;
  }
  if (wait_result != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, 124U);
    (void)WaitForSingleObject(process.hProcess, 1000U);
  }
  DWORD exit_code = 1U;
  const BOOL got_exit_code = GetExitCodeProcess(process.hProcess, &exit_code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return wait_result == WAIT_OBJECT_0 && got_exit_code != FALSE && exit_code == 0U;
#else
  const std::vector<std::string> arguments = {
      oracle_path, "--header-hex", header_hex, "--nonce-start", start_text,
      "--nonce-count", count_text, "--output", output_path};
  std::vector<char *> argv;
  argv.reserve(arguments.size() + 1U);
  for (const auto &argument : arguments) {
    argv.push_back(const_cast<char *>(argument.c_str()));
  }
  argv.push_back(nullptr);
  const pid_t child = fork();
  if (child < 0) return false;
  if (child == 0) {
    const int null_output = open("/dev/null", O_WRONLY);
    if (null_output >= 0) {
      (void)dup2(null_output, STDOUT_FILENO);
      (void)dup2(null_output, STDERR_FILENO);
      if (null_output > STDERR_FILENO) close(null_output);
    }
    execv(oracle_path.c_str(), argv.data());
    _exit(127);
  }
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::seconds(10);
  int status = 0;
  while (std::chrono::steady_clock::now() < deadline) {
    const pid_t waited = waitpid(child, &status, WNOHANG);
    if (waited == child) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (waited < 0 && errno != EINTR) return false;
    if (searchCancellationRequested()) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  (void)kill(child, SIGKILL);
  (void)waitpid(child, &status, 0);
  return false;
#endif
}

enum class RecheckStatus {
  ok,
  oracle_unavailable,
  transcript_invalid,
  digest_mismatch,
  target_reject,
};

class CoreOracleRechecker {
 public:
  explicit CoreOracleRechecker(std::string path) : path_(std::move(path)) {}

  bool available() const {
    std::error_code error;
    return std::filesystem::is_regular_file(path_, error) && !error;
  }

  RecheckStatus recheck(const std::uint8_t header[80],
                        const std::uint8_t target[32],
                        const std::vector<SearchCandidate> &candidates,
                        std::uint32_t &failed_nonce,
                        std::string &gpu_digest_hex,
                        std::string &cpu_digest_hex) const {
    if (candidates.empty()) return RecheckStatus::ok;
    const auto bounds = std::minmax_element(
        candidates.begin(), candidates.end(),
        [](const SearchCandidate &lhs, const SearchCandidate &rhs) {
          return lhs.nonce < rhs.nonce;
        });
    const std::uint32_t first_nonce = bounds.first->nonce;
    const std::uint32_t last_nonce = bounds.second->nonce;
    const std::uint32_t count = last_nonce - first_nonce + 1U;
    TemporaryTranscript transcript;
    if (!transcript.valid()) return RecheckStatus::oracle_unavailable;
    if (!runCoreOracle(path_, encodeHex(header, 80U), first_nonce, count,
                       transcript.path())) {
      return RecheckStatus::oracle_unavailable;
    }

    std::ifstream input(transcript.path(), std::ios::binary);
    char magic[8]{};
    std::uint8_t count_bytes[4]{};
    input.read(magic, sizeof(magic));
    input.read(reinterpret_cast<char *>(count_bytes), sizeof(count_bytes));
    const std::uint32_t transcript_count = readLittleEndian32Host(count_bytes);
    if (!input || std::memcmp(magic, kOutputMagic, sizeof(kOutputMagic)) != 0 ||
        transcript_count != count) {
      return RecheckStatus::transcript_invalid;
    }
    std::vector<std::uint8_t> digests(static_cast<std::size_t>(count) * 32U);
    input.read(reinterpret_cast<char *>(digests.data()),
               static_cast<std::streamsize>(digests.size()));
    if (!input || input.peek() != std::char_traits<char>::eof()) {
      return RecheckStatus::transcript_invalid;
    }

    for (const auto &candidate : candidates) {
      const std::size_t offset =
          static_cast<std::size_t>(candidate.nonce - first_nonce) * 32U;
      const std::uint8_t *cpu_digest = digests.data() + offset;
      if (std::memcmp(cpu_digest, candidate.digest.data(), 32U) != 0) {
        failed_nonce = candidate.nonce;
        gpu_digest_hex = encodeHex(candidate.digest.data(), 32U);
        cpu_digest_hex = encodeHex(cpu_digest, 32U);
        return RecheckStatus::digest_mismatch;
      }
      if (!pepepow_uint256_meets_target_le(cpu_digest, target)) {
        failed_nonce = candidate.nonce;
        gpu_digest_hex = encodeHex(candidate.digest.data(), 32U);
        cpu_digest_hex = encodeHex(cpu_digest, 32U);
        return RecheckStatus::target_reject;
      }
    }
    return RecheckStatus::ok;
  }

 private:
  std::string path_;
};

void emitSearchSuccess(const char *search_status, const char *stop_reason,
                       std::uint32_t nonce_start, std::uint64_t nonce_count,
                       std::uint64_t processed_count, std::uint32_t batch_size,
                       std::uint64_t batch_count,
                       bool matrix_cache_hit,
                       const std::vector<SearchCandidate> &candidates,
                       std::uint64_t job_prepare_us,
                       std::uint64_t gpu_kernel_us,
                       std::uint64_t host_to_device_us,
                       std::uint64_t device_to_host_us,
                       std::uint64_t cpu_candidate_recheck_us,
                       const SearchLifecycleTimings& lifecycle_timings,
                       const cudaDeviceProp &properties, int driver_version,
                       int runtime_version) {
  std::cout << "{\"schema_version\":1,\"status\":\""
            << (std::string_view(search_status) == "cancelled" ? "cancelled" : "ok")
            << "\",\"engine\":\"cuda_hoohash_v110_bounded_search\","
            << "\"search_status\":\"" << search_status << '"'
            << ",\"stop_reason\":";
  if (stop_reason == nullptr) std::cout << "null";
  else std::cout << '"' << stop_reason << '"';
  std::cout << ",\"nonce_start\":" << nonce_start
            << ",\"nonce_count\":" << nonce_count
            << ",\"processed_count\":" << processed_count
            << ",\"next_nonce\":" << (static_cast<std::uint64_t>(nonce_start) + processed_count)
            << ",\"batch_size\":" << batch_size
            << ",\"batch_count\":" << batch_count
            << ",\"timing\":{\"job_prepare_us\":" << job_prepare_us
            << ",\"gpu_kernel_us\":" << gpu_kernel_us
            << ",\"host_to_device_us\":" << host_to_device_us
            << ",\"device_to_host_us\":" << device_to_host_us
            << ",\"cpu_candidate_recheck_us\":" << cpu_candidate_recheck_us
            << ",\"host_clock\":\"steady_clock_wall_us\""
            << ",\"cuda_device_discovery_wall_us\":"
            << lifecycle_timings.cuda_device_discovery_wall_us
            << ",\"cuda_context_init_wall_us\":"
            << lifecycle_timings.cuda_context_init_wall_us
            << ",\"device_buffer_allocation_wall_us\":"
            << lifecycle_timings.device_buffer_allocation_wall_us
            << ",\"cuda_event_creation_wall_us\":"
            << lifecycle_timings.cuda_event_creation_wall_us
            << ",\"job_prepare_wall_us\":"
            << lifecycle_timings.job_prepare_wall_us
            << ",\"matrix_prepare_cuda_event_us\":"
            << lifecycle_timings.matrix_prepare_cuda_event_us
            << ",\"gpu_kernel_cuda_event_us\":"
            << lifecycle_timings.gpu_kernel_cuda_event_us
            << ",\"host_to_device_wall_us\":"
            << lifecycle_timings.host_to_device_wall_us
            << ",\"device_to_host_wall_us\":"
            << lifecycle_timings.device_to_host_wall_us
            << ",\"helper_cpu_candidate_recheck_wall_us\":"
            << lifecycle_timings.helper_cpu_candidate_recheck_wall_us
            << ",\"device_buffer_cleanup_wall_us\":"
            << lifecycle_timings.device_buffer_cleanup_wall_us
            << ",\"cuda_event_cleanup_wall_us\":"
            << lifecycle_timings.cuda_event_cleanup_wall_us << '}'
            << ",\"matrix_cache\":{\"builds\":"
            << (matrix_cache_hit ? 0U : 1U) << ",\"reuses\":"
            << (matrix_cache_hit ? batch_count :
                (batch_count == 0U ? 0U : batch_count - 1U))
            << ",\"key\":\"80-byte header with nonce bytes 76..79 zeroed\"}"
            << ",\"target_encoding\":\"little_endian_uint256\""
            << ",\"cpu_recheck\":\"pinned_core_full_digest_and_target\""
            << ",\"candidates\":[";
  for (std::size_t index = 0; index < candidates.size(); ++index) {
    if (index != 0U) std::cout << ',';
    std::cout << "{\"nonce\":" << candidates[index].nonce
              << ",\"digest_hex\":\""
              << encodeHex(candidates[index].digest.data(), 32U) << "\"}";
  }
  std::cout << "],\"device\":{\"index\":0,\"name\":\""
            << jsonEscape(properties.name) << "\",\"compute_capability\":\""
            << properties.major << '.' << properties.minor << "\"}"
            << ",\"cuda_versions\":{\"driver_api\":" << driver_version
            << ",\"runtime_api\":" << runtime_version
            << ",\"toolkit_build\":\"" << PEPEPOW_CUDA_TOOLKIT_VERSION
            << "\"},\"error\":null}\n";
}

int runBoundedSearch(const std::uint8_t header[80],
                     const std::uint8_t target[32], std::uint32_t nonce_start,
                     std::uint64_t nonce_count, std::uint32_t batch_size,
                     std::uint32_t timeout_ms, const char *cpu_oracle_path,
                     const char *cancel_file_path,
                     SearchDeviceResources *retained_resources = nullptr,
                     std::uint64_t connection_generation = 0U,
                     std::uint64_t job_generation = 0U,
                     std::atomic_bool *external_cancel = nullptr) {
  CoreOracleRechecker verifier(cpu_oracle_path);
  const bool verifier_available = verifier.available();
  if (!verifier_available) {
    emitSearchError(SearchError::verifier_unavailable, cudaSuccess, nonce_start,
                    nonce_count, 0U);
    return searchErrorExitCode(SearchError::verifier_unavailable);
  }

  std::signal(SIGINT, requestSearchCancellation);
  std::signal(SIGTERM, requestSearchCancellation);
#ifdef SIGBREAK
  std::signal(SIGBREAK, requestSearchCancellation);
#endif
  g_search_cancel_requested = 0;
  g_search_cancel_file = cancel_file_path != nullptr ? cancel_file_path : "";
  g_search_cancel_atomic = external_cancel;

  const auto elapsed_us = [](const auto& start, const auto& end) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<
        std::chrono::microseconds>(end - start).count());
  };
  SearchLifecycleTimings lifecycle_timings;
  SearchDeviceResources temporary_resources;
  SearchDeviceResources &resources = retained_resources != nullptr
      ? *retained_resources : temporary_resources;
  cudaError_t error = resources.initialize(batch_size, lifecycle_timings);
  if (error != cudaSuccess) {
    resources.invalidate_matrix();
    const SearchError code = classifySearchCudaError(error);
    emitSearchError(code, error, nonce_start, nonce_count, 0U);
    return searchErrorExitCode(code);
  }
  SearchDeviceBuffers &buffers = resources.buffers();
  SearchKernelEvents &kernel_events = resources.events();
  std::uint64_t job_prepare_us = 0U;
  std::uint64_t gpu_kernel_us = 0U;
  std::uint64_t host_to_device_us = 0U;
  std::uint64_t device_to_host_us = 0U;
  std::uint64_t cpu_candidate_recheck_us = 0U;
  if (error == cudaSuccess) {
    const auto transfer_started = std::chrono::steady_clock::now();
    error = cudaMemcpy(buffers.header, header, 80U, cudaMemcpyHostToDevice);
    host_to_device_us += elapsed_us(transfer_started, std::chrono::steady_clock::now());
  }
  if (error == cudaSuccess) {
    const auto transfer_started = std::chrono::steady_clock::now();
    error = cudaMemcpy(buffers.target, target, 32U, cudaMemcpyHostToDevice);
    host_to_device_us += elapsed_us(transfer_started, std::chrono::steady_clock::now());
  }
  const auto prepare_started = std::chrono::steady_clock::now();
  const bool matrix_cache_hit = resources.matrix_cache_matches(
      header, connection_generation, job_generation);
  if (error == cudaSuccess && !matrix_cache_hit) {
    // The zero-nonce header seed and its 32 KiB FP64 matrix are invariant for
    // this immutable job. Build once, then reuse them across every bounded batch.
    error = cudaEventRecord(kernel_events.started);
    if (error == cudaSuccess) {
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
      prepareJobBlake3Midstate<<<1, 1>>>(buffers.header, buffers.midstate,
                                        buffers.matrix_seed);
#else
      prepareHashInputs<<<1, 1>>>(buffers.header, nonce_start, 1U,
                                  buffers.first_passes, buffers.matrix_seed);
#endif
      error = cudaGetLastError();
    }
    if (error == cudaSuccess) {
      generateMatrix<<<1, 1>>>(buffers.matrix_seed, buffers.matrix);
      error = cudaGetLastError();
    }
#if defined(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28) || \
    defined(PEPEPOW_CUDA_FP64_SIMPLE_LUT) || \
    defined(PEPEPOW_CUDA_Q22_MOD32_RNE) || defined(PEPEPOW_CUDA_Q24_RNE) || \
    defined(PEPEPOW_CUDA_Q28_RNE)
    if (error == cudaSuccess) error = generateSimpleLookups(buffers.matrix);
#endif
    if (error == cudaSuccess) error = cudaEventRecord(kernel_events.finished);
    if (error == cudaSuccess) error = cudaEventSynchronize(kernel_events.finished);
    if (error == cudaSuccess) {
      float matrix_elapsed_ms = 0.0F;
      error = cudaEventElapsedTime(&matrix_elapsed_ms, kernel_events.started,
                                   kernel_events.finished);
      if (error == cudaSuccess && matrix_elapsed_ms > 0.0F) {
        lifecycle_timings.matrix_prepare_cuda_event_us =
            static_cast<std::uint64_t>(matrix_elapsed_ms * 1000.0F + 0.5F);
      }
    }
  }
  if (error == cudaSuccess && !matrix_cache_hit) {
    job_prepare_us = elapsed_us(prepare_started, std::chrono::steady_clock::now());
    lifecycle_timings.job_prepare_wall_us = job_prepare_us;
    resources.remember_matrix(header, connection_generation, job_generation);
  }

  const auto started = std::chrono::steady_clock::now();
  // Persistent requests are bounded by their owning parent, which sends the
  // external cancellation flag at the session deadline. Keep the helper-local
  // 60-second cap for one-shot calls, where no parent can resume a timeout.
  const bool parent_manages_deadline =
      retained_resources != nullptr && external_cancel != nullptr;
  const auto deadline = pepepow::cuda_search_detail::make_search_deadline(
      started, std::chrono::milliseconds(timeout_ms), parent_manages_deadline);
  std::uint64_t processed_count = 0U;
  std::uint64_t batch_count = 0U;
  std::vector<SearchCandidate> verified_candidates;
  const cudaDeviceProp properties = resources.properties();
  int driver_version = 0;
  int runtime_version = 0;
  if (error == cudaSuccess) error = cudaDriverGetVersion(&driver_version);
  if (error == cudaSuccess) error = cudaRuntimeGetVersion(&runtime_version);

  const char *search_status = "exhausted";
  const char *stop_reason = nullptr;
  while (error == cudaSuccess && processed_count < nonce_count) {
    if (searchCancellationRequested()) {
      search_status = "cancelled";
      stop_reason = searchCancellationReason();
      break;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      search_status = "cancelled";
      stop_reason = "timeout";
      break;
    }

    const std::uint32_t count = static_cast<std::uint32_t>(std::min<std::uint64_t>(
        nonce_count - processed_count, batch_size));
    const std::uint32_t batch_start = static_cast<std::uint32_t>(
        static_cast<std::uint64_t>(nonce_start) + processed_count);
    const unsigned int blocks = (count + 127U) / 128U;
    error = cudaEventRecord(kernel_events.started);
    if (error != cudaSuccess) break;
#if defined(PEPEPOW_CUDA_BLAKE3_MIDSTATE)
    prepareHashInputsMidstate<<<blocks, 128>>>(
        buffers.header, buffers.midstate, batch_start, count,
        buffers.first_passes);
#else
    prepareHashInputs<<<blocks, 128>>>(buffers.header, batch_start, count,
                                       buffers.first_passes, buffers.matrix_seed);
#endif
    error = cudaGetLastError();
    if (error == cudaSuccess) {
      calculateDigests<<<blocks, 128>>>(
          buffers.first_passes, buffers.matrix,
          simpleLookupPointer(buffers.matrix, 0U),
          simpleLookupPointer(buffers.matrix, 1U),
          simpleDoubleLookupPointer(buffers.matrix, 0U),
          batch_start, count, buffers.digests);
      error = cudaGetLastError();
    }
    if (error == cudaSuccess) error = cudaMemset(buffers.candidate_count, 0,
                                                  sizeof(std::uint32_t));
    if (error == cudaSuccess) {
      collectTargetCandidates<<<blocks, 128>>>(
          buffers.digests, buffers.target, batch_start, count,
          buffers.candidate_count, buffers.candidate_nonces,
          buffers.candidate_digests);
      error = cudaGetLastError();
    }
    if (error == cudaSuccess) error = cudaEventRecord(kernel_events.finished);

    std::uint32_t candidate_count = 0U;
    if (error == cudaSuccess) {
      const auto transfer_started = std::chrono::steady_clock::now();
      error = cudaMemcpy(&candidate_count, buffers.candidate_count,
                         sizeof(candidate_count), cudaMemcpyDeviceToHost);
      device_to_host_us += elapsed_us(transfer_started, std::chrono::steady_clock::now());
    }
    if (error == cudaSuccess && candidate_count > count) {
      error = cudaErrorUnknown;
    }
    std::vector<std::uint32_t> candidate_nonces(candidate_count);
    std::vector<std::uint8_t> candidate_digests(
        static_cast<std::size_t>(candidate_count) * 32U);
    if (error == cudaSuccess && candidate_count != 0U) {
      const auto transfer_started = std::chrono::steady_clock::now();
      error = cudaMemcpy(candidate_nonces.data(), buffers.candidate_nonces,
                         candidate_nonces.size() * sizeof(std::uint32_t),
                         cudaMemcpyDeviceToHost);
      device_to_host_us += elapsed_us(transfer_started, std::chrono::steady_clock::now());
    }
    if (error == cudaSuccess && candidate_count != 0U) {
      const auto transfer_started = std::chrono::steady_clock::now();
      error = cudaMemcpy(candidate_digests.data(), buffers.candidate_digests,
                         candidate_digests.size(), cudaMemcpyDeviceToHost);
      device_to_host_us += elapsed_us(transfer_started, std::chrono::steady_clock::now());
    }
    if (error != cudaSuccess) break;
    error = cudaEventSynchronize(kernel_events.finished);
    float kernel_elapsed_ms = 0.0F;
    if (error == cudaSuccess)
      error = cudaEventElapsedTime(&kernel_elapsed_ms, kernel_events.started,
                                   kernel_events.finished);
    if (error != cudaSuccess) break;
    if (kernel_elapsed_ms > 0.0F)
      gpu_kernel_us += static_cast<std::uint64_t>(kernel_elapsed_ms * 1000.0F + 0.5F);
    lifecycle_timings.gpu_kernel_cuda_event_us = gpu_kernel_us;

    processed_count += count;
    ++batch_count;
    if (searchCancellationRequested()) {
      search_status = "cancelled";
      stop_reason = searchCancellationReason();
      break;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      search_status = "cancelled";
      stop_reason = "timeout";
      break;
    }

    std::vector<SearchCandidate> batch_candidates;
    batch_candidates.reserve(candidate_count);
    for (std::uint32_t index = 0; index < candidate_count; ++index) {
      SearchCandidate candidate{};
      candidate.nonce = candidate_nonces[index];
      std::copy_n(candidate_digests.data() + static_cast<std::size_t>(index) * 32U,
                  32U, candidate.digest.begin());
      batch_candidates.push_back(candidate);
    }
    std::sort(batch_candidates.begin(), batch_candidates.end(),
              [](const SearchCandidate &lhs, const SearchCandidate &rhs) {
                return lhs.nonce < rhs.nonce;
              });
    bool candidate_contract_failure = false;
    for (std::size_t index = 0; index < batch_candidates.size(); ++index) {
      if (searchCancellationRequested()) {
        search_status = "cancelled";
        stop_reason = searchCancellationReason();
        break;
      }
      if (std::chrono::steady_clock::now() >= deadline) {
        search_status = "cancelled";
        stop_reason = "timeout";
        break;
      }
      const auto &candidate = batch_candidates[index];
      if (candidate.nonce < batch_start ||
          static_cast<std::uint64_t>(candidate.nonce) >=
              static_cast<std::uint64_t>(batch_start) + count ||
          (index != 0U && batch_candidates[index - 1U].nonce == candidate.nonce)) {
        candidate_contract_failure = true;
        break;
      }
    }
    if (error != cudaSuccess) break;
    if (candidate_contract_failure) {
      resources.invalidate_matrix();
      emitSearchError(SearchError::candidate_contract_failure, cudaSuccess,
                      nonce_start, nonce_count, processed_count);
      return searchErrorExitCode(SearchError::candidate_contract_failure);
    }
    if (searchCancellationRequested() || stop_reason != nullptr) {
      verified_candidates.clear();
      search_status = "cancelled";
      if (searchCancellationRequested()) stop_reason = searchCancellationReason();
      else if (stop_reason == nullptr) stop_reason = "timeout";
      break;
    }
    if (!batch_candidates.empty()) {
      std::uint32_t failed_nonce = 0U;
      std::string gpu_digest_hex;
      std::string cpu_digest_hex;
      const auto recheck_started = std::chrono::steady_clock::now();
      const RecheckStatus recheck = verifier.recheck(
          header, target, batch_candidates, failed_nonce, gpu_digest_hex,
          cpu_digest_hex);
      cpu_candidate_recheck_us += elapsed_us(recheck_started,
                                               std::chrono::steady_clock::now());
      lifecycle_timings.helper_cpu_candidate_recheck_wall_us =
          cpu_candidate_recheck_us;
      if (recheck != RecheckStatus::ok) {
        if (searchCancellationRequested()) {
          search_status = "cancelled";
          stop_reason = searchCancellationReason();
          break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
          search_status = "cancelled";
          stop_reason = "timeout";
          break;
        }
        SearchError code = SearchError::verifier_unavailable;
        if (recheck == RecheckStatus::transcript_invalid) {
          code = SearchError::candidate_contract_failure;
        } else if (recheck == RecheckStatus::digest_mismatch) {
          code = SearchError::gpu_digest_mismatch;
        } else if (recheck == RecheckStatus::target_reject) {
          code = SearchError::cpu_target_reject;
        }
        resources.invalidate_matrix();
        emitSearchError(code, cudaSuccess, nonce_start, nonce_count,
                        processed_count, failed_nonce, gpu_digest_hex,
                        cpu_digest_hex);
        return searchErrorExitCode(code);
      }
      if (searchCancellationRequested()) {
        verified_candidates.clear();
        search_status = "cancelled";
        stop_reason = searchCancellationReason();
        break;
      }
      if (std::chrono::steady_clock::now() >= deadline) {
        verified_candidates.clear();
        search_status = "cancelled";
        stop_reason = "timeout";
        break;
      }
      verified_candidates = std::move(batch_candidates);
    }
    if (!verified_candidates.empty()) {
      search_status = "found";
      break;
    }
  }

  cudaError_t release_error = cudaSuccess;
  if (retained_resources == nullptr) {
    const auto buffer_cleanup_started = std::chrono::steady_clock::now();
    release_error = resources.release_buffers();
    lifecycle_timings.device_buffer_cleanup_wall_us = elapsed_us(
        buffer_cleanup_started, std::chrono::steady_clock::now());
    const auto event_cleanup_started = std::chrono::steady_clock::now();
    const cudaError_t event_error = resources.release_events();
    lifecycle_timings.cuda_event_cleanup_wall_us = elapsed_us(
        event_cleanup_started, std::chrono::steady_clock::now());
    if (release_error == cudaSuccess) release_error = event_error;
    resources.mark_released();
  }
  if (error == cudaSuccess && release_error != cudaSuccess) error = release_error;
  if (error != cudaSuccess) {
    resources.invalidate_matrix();
    const SearchError code = classifySearchCudaError(error);
    emitSearchError(code, error, nonce_start, nonce_count, processed_count);
    return searchErrorExitCode(code);
  }
  // Candidate JSON is the publication boundary. Recheck after cleanup too,
  // since CPU verification or resource release can cross the deadline.
  if (std::string_view(search_status) == "found") {
    if (searchCancellationRequested()) {
      verified_candidates.clear();
      search_status = "cancelled";
      stop_reason = searchCancellationReason();
    } else if (std::chrono::steady_clock::now() >= deadline) {
      verified_candidates.clear();
      search_status = "cancelled";
      stop_reason = "timeout";
    }
  }
  lifecycle_timings.host_to_device_wall_us = host_to_device_us;
  lifecycle_timings.device_to_host_wall_us = device_to_host_us;
  emitSearchSuccess(search_status, stop_reason, nonce_start, nonce_count,
                    processed_count, batch_size, batch_count, matrix_cache_hit,
                    verified_candidates, job_prepare_us, gpu_kernel_us,
                    host_to_device_us, device_to_host_us,
                    cpu_candidate_recheck_us, lifecycle_timings, properties,
                    driver_version, runtime_version);
  return std::string_view(search_status) == "cancelled" ? 130 : 0;
}

using pepepow::cuda_engine_ipc::CancelAck;
using pepepow::cuda_engine_ipc::CancelRequest;
using pepepow::cuda_engine_ipc::ClientMessage;
using pepepow::cuda_engine_ipc::EngineErrorCode;
using pepepow::cuda_engine_ipc::ImmutableWorkSnapshot;
using pepepow::cuda_engine_ipc::SearchRequest;
using pepepow::cuda_engine_ipc::SearchResponse;
using pepepow::cuda_engine_ipc::ShutdownAck;
using pepepow::cuda_engine_ipc::ShutdownRequest;
using pepepow::cuda_engine_ipc::TerminalStatus;

std::size_t readPersistentStdin(std::uint8_t *destination, std::size_t size) {
  const std::size_t count = std::fread(destination, 1U, size, stdin);
  if (count == 0U && std::ferror(stdin)) {
    throw pepepow::cuda_engine_ipc::FrameError("persistent stdin read failed");
  }
  return count;
}

std::size_t writePersistentStdout(const std::uint8_t *source,
                                  std::size_t size) {
  const std::size_t count = std::fwrite(source, 1U, size, stdout);
  if (count == 0U || (count < size && std::ferror(stdout))) {
    throw pepepow::cuda_engine_ipc::FrameError("persistent stdout write failed");
  }
  return count;
}

int runPersistentStdio(std::uint32_t batch_size, const char *cpu_oracle_path,
                       bool timing_telemetry_enabled) {
  using namespace pepepow::cuda_engine_ipc;
#ifndef _WIN32
  (void)std::signal(SIGPIPE, SIG_IGN);
#endif
#ifdef _WIN32
  if (_setmode(_fileno(stdin), _O_BINARY) == -1 ||
      _setmode(_fileno(stdout), _O_BINARY) == -1) {
    std::cerr << "could not set persistent IPC streams to binary mode\n";
    return 2;
  }
#endif
  if (cpu_oracle_path == nullptr || cpu_oracle_path[0] == '\0' ||
      batch_size == 0U || batch_size > kMaximumSearchBatch) {
    std::cerr << "invalid persistent CUDA engine configuration\n";
    return 2;
  }
  const CoreOracleRechecker startup_verifier(cpu_oracle_path);
  if (!startup_verifier.available()) {
    std::cerr << "pinned-Core CPU rechecker is unavailable\n";
    return searchErrorExitCode(SearchError::verifier_unavailable);
  }

  SearchLifecycleTimings initialization_timings;
  SearchDeviceResources resources;
  const cudaError_t initialization = resources.initialize(
      batch_size, initialization_timings);
  if (initialization != cudaSuccess) {
    std::cerr << "persistent CUDA resource initialization failed: "
              << cudaGetErrorString(initialization) << '\n';
    return searchErrorExitCode(classifySearchCudaError(initialization));
  }

  std::mutex output_mutex;
  const auto send_body = [&output_mutex](std::string_view body) {
    std::lock_guard lock(output_mutex);
    write_frame(writePersistentStdout, body);
    if (std::fflush(stdout) != 0) {
      throw FrameError("persistent stdout flush failed");
    }
  };
  if (timing_telemetry_enabled) {
    send_body(encode_ready_message(ReadyMessage{
        PersistentCudaStartupTimings{
            initialization_timings.cuda_device_discovery_wall_us,
            initialization_timings.cuda_context_init_wall_us,
            initialization_timings.device_buffer_allocation_wall_us,
            initialization_timings.cuda_event_creation_wall_us}}));
  } else {
    send_body("{\"protocol_version\":1,\"type\":\"ready\"}");
  }

  std::mutex state_mutex;
  std::condition_variable state_changed;
  std::optional<SearchRequest> pending_request;
  std::string engine_instance_id;
  std::uint64_t active_request_id = 0U;
  bool request_active = false;
  bool shutdown_requested = false;
  bool input_closed = false;
  bool protocol_failed = false;
  std::atomic_bool cancel_requested{false};

  const auto send_protocol_error = [&send_body](std::string_view engine_id,
                                                 std::uint64_t request_id,
                                                 EngineErrorCode code) {
    using pepepow::cuda_engine_ipc::protocol_detail::decimal;
    using pepepow::cuda_engine_ipc::protocol_detail::quote_json;
    send_body("{\"protocol_version\":1,\"type\":\"protocol_error\","
              "\"engine_instance_id\":" + quote_json(engine_id) +
              ",\"request_id\":" + decimal(request_id) +
              ",\"code\":\"" +
              pepepow::cuda_engine_ipc::protocol_detail::error_code_name(code) +
              "\"}");
  };

  std::thread input_thread([&] {
    try {
      for (;;) {
        const auto body = read_frame(readPersistentStdin);
        if (!body) {
          std::lock_guard lock(state_mutex);
          input_closed = true;
          cancel_requested.store(true, std::memory_order_release);
          state_changed.notify_all();
          return;
        }
        ClientMessage message = parse_client_message(*body);
        if (std::holds_alternative<SearchRequest>(message)) {
          auto request = std::get<SearchRequest>(std::move(message));
          bool busy = false;
          bool wrong_engine = false;
          {
            std::lock_guard lock(state_mutex);
            if (engine_instance_id.empty())
              engine_instance_id = request.engine_instance_id();
            wrong_engine = request.engine_instance_id() != engine_instance_id;
            busy = request_active;
            if (!wrong_engine && !busy) {
              active_request_id = request.request_id();
              request_active = true;
              cancel_requested.store(false, std::memory_order_release);
              pending_request.emplace(std::move(request));
              state_changed.notify_all();
            }
          }
          if (wrong_engine) {
            send_protocol_error(request.engine_instance_id(), request.request_id(),
                                EngineErrorCode::ProtocolFailure);
          } else if (busy) {
            send_protocol_error(request.engine_instance_id(), request.request_id(),
                                EngineErrorCode::Busy);
          }
          continue;
        }
        if (std::holds_alternative<CancelRequest>(message)) {
          const auto request = std::get<CancelRequest>(std::move(message));
          bool accepted = false;
          {
            std::lock_guard lock(state_mutex);
            accepted = request.engine_instance_id == engine_instance_id &&
                       request_active && request.request_id == active_request_id;
            if (accepted) cancel_requested.store(true, std::memory_order_release);
          }
          if (accepted) {
            send_body("{\"protocol_version\":1,\"type\":\"cancel_ack\","
                      "\"engine_instance_id\":" +
                      protocol_detail::quote_json(request.engine_instance_id) +
                      ",\"request_id\":" + protocol_detail::decimal(request.request_id) +
                      "}");
          } else {
            send_protocol_error(request.engine_instance_id, request.request_id,
                                EngineErrorCode::InvalidCancel);
          }
          continue;
        }

        const auto request = std::get<ShutdownRequest>(std::move(message));
        bool busy = false;
        bool wrong_engine = false;
        {
          std::lock_guard lock(state_mutex);
          if (engine_instance_id.empty()) engine_instance_id = request.engine_instance_id;
          wrong_engine = request.engine_instance_id != engine_instance_id;
          busy = request_active;
          if (!wrong_engine && !busy) {
            shutdown_requested = true;
            state_changed.notify_all();
          }
        }
        if (wrong_engine) {
          send_protocol_error(request.engine_instance_id, 0U,
                              EngineErrorCode::ProtocolFailure);
          continue;
        }
        if (busy) {
          send_protocol_error(request.engine_instance_id, 0U, EngineErrorCode::Busy);
          continue;
        }
        return;
      }
    } catch (const std::exception &error) {
      std::cerr << "persistent IPC input failed: " << error.what() << '\n';
      std::lock_guard lock(state_mutex);
      protocol_failed = true;
      input_closed = true;
      cancel_requested.store(true, std::memory_order_release);
      state_changed.notify_all();
    }
  });

  bool graceful_shutdown = false;
  for (;;) {
    std::optional<SearchRequest> request;
    {
      std::unique_lock lock(state_mutex);
      state_changed.wait(lock, [&] {
        return pending_request || shutdown_requested || input_closed;
      });
      if (pending_request) {
        request.emplace(std::move(*pending_request));
        pending_request.reset();
      } else if (shutdown_requested) {
        graceful_shutdown = true;
        break;
      } else if (input_closed) {
        break;
      }
    }
    if (!request) continue;

    const auto &work = request->work();
    std::array<std::uint8_t, pepepow::kCudaHeaderBytes> header = work.header();
    const std::uint32_t nonce = work.nonce_start();
    header[pepepow::kCudaNonceOffset] = static_cast<std::uint8_t>(nonce & 0xffU);
    header[pepepow::kCudaNonceOffset + 1U] = static_cast<std::uint8_t>((nonce >> 8U) & 0xffU);
    header[pepepow::kCudaNonceOffset + 2U] = static_cast<std::uint8_t>((nonce >> 16U) & 0xffU);
    header[pepepow::kCudaNonceOffset + 3U] = static_cast<std::uint8_t>((nonce >> 24U) & 0xffU);
    const bool persistent_matrix_cache_hit = resources.matrix_cache_matches(
        header.data(), work.connection_generation(), work.job_generation());
    std::ostringstream captured_output;
    auto *original_buffer = std::cout.rdbuf(captured_output.rdbuf());
    int search_exit = 2;
    try {
      search_exit = runBoundedSearch(
          header.data(), work.target().data(), work.nonce_start(),
          work.nonce_count(), batch_size, kMaximumSearchTimeoutMs,
          cpu_oracle_path, nullptr, &resources, work.connection_generation(),
          work.job_generation(), &cancel_requested);
    } catch (const std::exception &error) {
      std::cerr << "persistent CUDA search failed: " << error.what() << '\n';
    }
    std::cout.rdbuf(original_buffer);

    SearchResponse response;
    response.engine_instance_id = request->engine_instance_id();
    response.request_id = request->request_id();
    response.connection_generation = work.connection_generation();
    response.job_generation = work.job_generation();
    response.job_id = work.job_id();
    const pepepow::Header decoder_header = [&header] {
      pepepow::Header result{};
      std::copy(header.begin(), header.end(), result.begin());
      return result;
    }();
    pepepow::detail::CudaSearchEngineTimings decoded_timings;
    std::size_t helper_verified_candidate_count = 0U;
    const auto decoded = pepepow::decode_cuda_search_result(
        captured_output.str(), decoder_header, work.nonce_start(),
        work.nonce_count(), &decoded_timings, &helper_verified_candidate_count);
    std::cerr << "persistent_cuda_request request_id=" << request->request_id()
              << " matrix_cache=" << (persistent_matrix_cache_hit ? "hit" : "miss")
              << '\n';
    const bool cancelled = cancel_requested.load(std::memory_order_acquire) ||
                           search_exit == 130;
    if (cancelled) {
      response.status = TerminalStatus::Cancelled;
      response.processed_nonce_count = decoded ? decoded->hashes : 0U;
    } else if ((search_exit == 0) && decoded &&
                   (decoded->status == pepepow::SearchStatus::Found ||
                    decoded->status == pepepow::SearchStatus::Exhausted)) {
      response.status = TerminalStatus::Complete;
      response.processed_nonce_count = decoded->hashes;
      if (decoded->status == pepepow::SearchStatus::Found && decoded->candidate) {
        response.candidates.push_back(Candidate{
            decoded->candidate->nonce, decoded->candidate->digest});
      }
    } else {
      response.status = TerminalStatus::Error;
      response.error_code = EngineErrorCode::CudaRuntime;
      response.processed_nonce_count = 0U;
      resources.invalidate_matrix();
      std::cerr << "persistent CUDA search returned no valid bounded result\n";
    }
    if (timing_telemetry_enabled && decoded && decoded_timings.lifecycle_available) {
      response.persistent_timings = PersistentCudaRequestTimings{
          persistent_matrix_cache_hit,
          decoded_timings.job_prepare_wall_us,
          decoded_timings.matrix_prepare_cuda_event_us,
          decoded_timings.gpu_kernel_cuda_event_us,
          decoded_timings.host_to_device_wall_us,
          decoded_timings.device_to_host_wall_us,
          decoded_timings.helper_cpu_candidate_recheck_wall_us,
          static_cast<std::uint64_t>(helper_verified_candidate_count)};
    }

    try {
      const std::string encoded_response = encode_search_response(response);
      {
        // Keep the input thread from observing an idle engine until the
        // terminal frame is visible to the parent. A client that reads this
        // frame can then send its next request without racing this transition.
        std::lock_guard lock(state_mutex);
        send_body(encoded_response);
        request_active = false;
        active_request_id = 0U;
        if (response.status == TerminalStatus::Error) protocol_failed = true;
      }
    } catch (const std::exception &error) {
      std::cerr << "persistent IPC response failed: " << error.what() << '\n';
      std::lock_guard lock(state_mutex);
      request_active = false;
      active_request_id = 0U;
      protocol_failed = true;
      input_closed = true;
      cancel_requested.store(true, std::memory_order_release);
      state_changed.notify_all();
    }
    if (response.status == TerminalStatus::Error) break;
  }

  if (graceful_shutdown) {
    const auto elapsed_us = [](const auto& started, const auto& finished) {
      return static_cast<std::uint64_t>(std::chrono::duration_cast<
          std::chrono::microseconds>(finished - started).count());
    };
    PersistentCudaTeardownTimings teardown_timings;
    const auto event_cleanup_started = std::chrono::steady_clock::now();
    cudaError_t release_error = resources.release_events();
    teardown_timings.cuda_event_cleanup_wall_us = elapsed_us(
        event_cleanup_started, std::chrono::steady_clock::now());
    const auto buffer_cleanup_started = std::chrono::steady_clock::now();
    const cudaError_t buffer_release_error = resources.release_buffers();
    teardown_timings.device_buffer_cleanup_wall_us = elapsed_us(
        buffer_cleanup_started, std::chrono::steady_clock::now());
    if (release_error == cudaSuccess) release_error = buffer_release_error;
    resources.mark_released();
    if (release_error != cudaSuccess) {
      std::cerr << "persistent CUDA cleanup failed: "
                << cudaGetErrorString(release_error) << '\n';
      if (input_thread.joinable()) input_thread.join();
      return searchErrorExitCode(classifySearchCudaError(release_error));
    }
    std::string shutdown_engine_id;
    {
      std::lock_guard lock(state_mutex);
      shutdown_engine_id = engine_instance_id;
    }
    if (timing_telemetry_enabled) {
      send_body(encode_shutdown_ack(ShutdownAck{shutdown_engine_id,
                                               teardown_timings}));
    } else {
      send_body("{\"protocol_version\":1,\"type\":\"shutdown_ack\","
                "\"engine_instance_id\":" +
                protocol_detail::quote_json(shutdown_engine_id) + "}");
    }
  }
  if (input_thread.joinable()) input_thread.join();
  return protocol_failed ? 2 : 0;
}
#endif

}  // namespace

int main(int argc, char **argv) {
#if defined(PEPEPOW_CUDA_BOUNDED_SEARCH_ENGINE)
  if ((argc == 6 ||
       (argc == 7 && std::string_view(argv[6]) == "--timing-telemetry")) &&
      std::string_view(argv[1]) == "--persistent-stdio") {
    std::uint32_t persistent_batch_size = 0U;
    if (std::string_view(argv[2]) != "--batch-size" ||
        !parseUint32(argv[3], persistent_batch_size) ||
        persistent_batch_size == 0U ||
        persistent_batch_size > kMaximumSearchBatch ||
        std::string_view(argv[4]) != "--cpu-oracle" || argv[5][0] == '\0') {
      std::cerr << "invalid persistent CUDA engine arguments\n";
      return 2;
    }
    return runPersistentStdio(persistent_batch_size, argv[5], argc == 7);
  }
  std::uint8_t header[80]{};
  std::uint8_t target[32]{};
  std::uint32_t nonce_start = 0U;
  std::uint32_t batch_size = 128U;
  std::uint32_t timeout_ms = 30000U;
  std::uint64_t nonce_count = 0U;
  const char *cpu_oracle_path = nullptr;
  const char *cancel_file_path = nullptr;
  if (argc != 17 || std::string_view(argv[1]) != "--header-hex" ||
      !decodeHeader(argv[2], header) ||
      std::string_view(argv[3]) != "--nonce-start" ||
      !parseUint32(argv[4], nonce_start) ||
      std::string_view(argv[5]) != "--nonce-count" ||
      !parseUint64(argv[6], nonce_count) || nonce_count == 0U ||
      nonce_count > kNonceSpaceSize - nonce_start ||
      readLittleEndian32Host(header + 76U) != nonce_start ||
      std::string_view(argv[7]) != "--target-hex" ||
      !decodeTarget(argv[8], target) ||
      std::string_view(argv[9]) != "--batch-size" ||
      !parseUint32(argv[10], batch_size) || batch_size == 0U ||
      batch_size > kMaximumSearchBatch ||
      std::string_view(argv[11]) != "--timeout-ms" ||
      !parseUint32(argv[12], timeout_ms) || timeout_ms == 0U ||
      timeout_ms > kMaximumSearchTimeoutMs ||
      std::string_view(argv[13]) != "--cpu-oracle" || argv[14][0] == '\0' ||
      std::string_view(argv[15]) != "--cancel-file" || argv[16][0] == '\0') {
    emitSearchError(SearchError::invalid_arguments, cudaSuccess, nonce_start,
                    nonce_count, 0U);
    return searchErrorExitCode(SearchError::invalid_arguments);
  }
  cpu_oracle_path = argv[14];
  cancel_file_path = argv[16];
  return runBoundedSearch(header, target, nonce_start, nonce_count, batch_size,
                          timeout_ms, cpu_oracle_path, cancel_file_path);
#else
  std::uint8_t header[80]{};
  std::uint32_t nonce_start = 0;
  std::uint32_t count = 0;
  if (argc != 9 || std::string_view(argv[1]) != "--header-hex" ||
      !decodeHeader(argv[2], header) ||
      std::string_view(argv[3]) != "--nonce-start" ||
      !parseUint32(argv[4], nonce_start) ||
      std::string_view(argv[5]) != "--nonce-count" ||
      !parseUint32(argv[6], count) || count == 0U ||
      count > kMaximumBatch ||
      static_cast<std::uint64_t>(nonce_start) + count - 1U > UINT32_MAX ||
      std::string_view(argv[7]) != "--output" || argv[8][0] == '\0') {
    emitError(ErrorCode::invalid_arguments, cudaSuccess);
    return exitCode(ErrorCode::invalid_arguments);
  }
  return run(header, nonce_start, count, argv[8]);
#endif
}
