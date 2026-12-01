#pragma once

#include <array>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <string>
#include <system_error>

namespace pepepow {

// Format a finite double as a locale-independent JSON number using the
// shortest decimal representation that round-trips to the same value.
inline std::string json_number(double value) {
  if (!std::isfinite(value)) {
    throw std::invalid_argument("JSON number must be finite");
  }
  std::array<char, 64> buffer{};
  const auto converted = std::to_chars(
      buffer.data(), buffer.data() + buffer.size(), value,
      std::chars_format::general);
  if (converted.ec != std::errc{}) {
    throw std::runtime_error("could not format JSON number");
  }
  return std::string(buffer.data(), converted.ptr);
}

}  // namespace pepepow
