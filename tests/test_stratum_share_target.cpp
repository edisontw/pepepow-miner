#include "pepepow/stratum_share_target.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include "pepepow/uint256_target.h"

namespace {
std::string encode_big_endian_hex(const pepepow::Digest& little_endian) {
  constexpr char digits[] = "0123456789abcdef";
  std::string result;
  result.reserve(64);
  for (auto byte = little_endian.rbegin(); byte != little_endian.rend(); ++byte) {
    result.push_back(digits[*byte >> 4U]);
    result.push_back(digits[*byte & 0x0fU]);
  }
  return result;
}

// Keep the pre-extraction implementation as a test-only differential oracle.
std::optional<pepepow::Digest> legacy_share_target(double difficulty) {
  if (!std::isfinite(difficulty) || difficulty <= 0.0) return std::nullopt;
  constexpr double diff1 = 0xffffp224;
  auto value = diff1 / difficulty;
  if (!std::isfinite(value)) return std::nullopt;
  pepepow::Digest target{};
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
int fail(std::string_view message) {
  std::cerr << message << '\n';
  return 1;
}

pepepow::Digest decrement(pepepow::Digest value) {
  for (auto& byte : value) {
    if (byte != 0U) {
      --byte;
      break;
    }
    byte = 0xffU;
  }
  return value;
}

pepepow::Digest increment(pepepow::Digest value) {
  for (auto& byte : value) {
    ++byte;
    if (byte != 0U) break;
  }
  return value;
}
}  // namespace

int main() {
  // Pool vectors: tests/test_stratum_ingress.py::test_pepepow_share_target_from_representative_difficulties
  // at pool-pepepow commit 7c5307f362c99156ad2732ad7224426a7c7eb25e.
  struct Vector {
    double difficulty;
    std::string_view expected_target_be;
  };
  constexpr std::array<Vector, 3> vectors{{
      {0.1, "0009fff600000000000000000000000000000000000000000000000000000000"},
      {0.2, "0004fffb00000000000000000000000000000000000000000000000000000000"},
      {3.2, "00004fffb0000000000000000000000000000000000000000000000000000000"},
  }};
  for (const auto& vector : vectors) {
    const auto target = pepepow::pool_share_target_from_difficulty(vector.difficulty);
    if (!target || encode_big_endian_hex(*target) != vector.expected_target_be)
      return fail("pinned pool difficulty-to-target vector mismatch");
  }

  const auto maximum_target = pepepow::pool_share_target_from_difficulty(1.0e-30);
  if (!maximum_target || encode_big_endian_hex(*maximum_target) != std::string(64, 'f'))
    return fail("maximum uint256 target clamp mismatch");
  const auto minimum_integer_target = pepepow::pool_share_target_from_difficulty(1.0e300);
  pepepow::Digest expected_one{};
  expected_one[0] = 1U;
  if (!minimum_integer_target || *minimum_integer_target != expected_one)
    return fail("minimum integer target clamp mismatch");

  const std::array<double, 9> differential_difficulties{{
      0.1, 0.2, 3.2, 1.0e-30, 1.0e300, 0.0, -1.0,
      std::numeric_limits<double>::infinity(),
      std::numeric_limits<double>::quiet_NaN()}};
  for (const double difficulty : differential_difficulties) {
    if (legacy_share_target(difficulty) !=
        pepepow::pool_share_target_from_difficulty(difficulty))
      return fail("target helper refactor changed existing conversion behavior");
  }

  const std::array<double, 4> invalid_difficulties{{
      0.0, -1.0, std::numeric_limits<double>::infinity(),
      std::numeric_limits<double>::quiet_NaN()}};
  for (const double invalid : invalid_difficulties) {
    if (pepepow::pool_share_target_from_difficulty(invalid))
      return fail("invalid difficulty produced a share target");
  }

  const auto target = pepepow::pool_share_target_from_difficulty(0.1);
  if (!target) return fail("target boundary fixture could not create target");
  const auto below = decrement(*target);
  const auto above = increment(*target);
  if (!pepepow_uint256_meets_target_le(below.data(), target->data()) ||
      !pepepow_uint256_meets_target_le(target->data(), target->data()) ||
      pepepow_uint256_meets_target_le(above.data(), target->data()))
    return fail("little-endian target comparison boundary mismatch");

  std::cout << "PASS: pinned pool difficulty-to-target and comparison boundaries\n";
  return 0;
}