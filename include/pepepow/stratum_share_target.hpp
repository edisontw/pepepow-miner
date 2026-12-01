#pragma once

#include "pepepow/bounded_cpu_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace pepepow {

// Matches pool-pepepow at 7c5307f362c99156ad2732ad7224426a7c7eb25e:
// stratum_ingress.py::_share_target_from_difficulty. The pool computes
// int(STRATUM_DIFF1_TARGET / difficulty) using binary64, then clamps to
// [1, 2^256 - 1]. The returned digest uses the miner's little-endian encoding.
inline std::optional<Digest> pool_share_target_from_difficulty(
    double difficulty) {
  if (!std::isfinite(difficulty) || difficulty <= 0.0) return std::nullopt;

  constexpr double pool_diff1_target = 0xffffp224;
  double value = pool_diff1_target / difficulty;
  if (!std::isfinite(value)) return std::nullopt;

  Digest target{};
  if (value >= 0x1p256) {
    target.fill(0xffU);
  } else {
    value = std::floor((std::max)(1.0, value));
    for (auto& byte : target) {
      byte = static_cast<std::uint8_t>(std::fmod(value, 256.0));
      value = std::floor(value / 256.0);
    }
  }
  return target;
}

}  // namespace pepepow