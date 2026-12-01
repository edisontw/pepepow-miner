#include "pepepow/json_number.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

double parse_number(const std::string& text) {
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0') {
    throw std::runtime_error("formatted value is not one JSON number");
  }
  return value;
}

bool relative_close(double actual, double expected, double tolerance) {
  return std::abs(actual - expected) <= tolerance * std::abs(expected);
}

void test_short_session_rounding_regressions() {
  struct Sample {
    double elapsed_seconds;
    const char* old_elapsed;
    const char* old_rate;
  };
  constexpr std::array<Sample, 2> samples{{
      {0.0385054, "0.038505", "51.940767"},
      {0.0390694, "0.039069", "51.190958"},
  }};

  for (const auto& sample : samples) {
    const double exact_rate = 2.0 / sample.elapsed_seconds;

    // Pin the old six-decimal std::to_string outputs from the two failed
    // Windows loopback jobs, then prove their independently rounded values
    // violate the existing 1e-5 summary-rate contract.
    const auto old_elapsed_text = std::to_string(sample.elapsed_seconds);
    const auto old_rate_text = std::to_string(exact_rate);
    require(old_elapsed_text == sample.old_elapsed &&
                old_rate_text == sample.old_rate,
            "known six-decimal failure sample changed unexpectedly");
    const auto reconstructed_rate = 2.0 / parse_number(old_elapsed_text);
    require(!relative_close(parse_number(old_rate_text), reconstructed_rate,
                            1e-5),
            "known lossy summary sample no longer reproduces the failure");

    const auto elapsed_text = pepepow::json_number(sample.elapsed_seconds);
    const auto rate_text = pepepow::json_number(exact_rate);
    require(relative_close(parse_number(rate_text),
                           2.0 / parse_number(elapsed_text), 1e-12),
            "round-trip JSON summary values disagree for a short session");
  }
}

void test_non_finite_values_are_not_json_numbers() {
  for (const double value : {INFINITY, -INFINITY, NAN}) {
    bool threw = false;
    try {
      (void)pepepow::json_number(value);
    } catch (const std::invalid_argument&) {
      threw = true;
    }
    require(threw, "non-finite value was formatted as JSON");
  }
}

}  // namespace

int main() {
  try {
    test_short_session_rounding_regressions();
    test_non_finite_values_are_not_json_numbers();
    std::cout << "summary metric precision contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "summary metric precision contract failed: " << error.what()
              << '\n';
    return 1;
  }
}
