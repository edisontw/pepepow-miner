#pragma once

#include <cstdint>

namespace pepepow {

inline constexpr std::uint32_t default_persistent_cuda_batch = 256U;

// Larger physical batches are explicit Windows persistent-engine opt-ins.
// One-shot searches retain their existing 256-nonce limit.
inline constexpr bool valid_persistent_cuda_batch(std::uint32_t size) noexcept {
  if (size >= 1U && size <= default_persistent_cuda_batch) return true;
#ifdef _WIN32
  return size == 512U || size == 1024U;
#else
  return false;
#endif
}

}  // namespace pepepow
