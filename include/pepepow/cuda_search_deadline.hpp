#pragma once

#include <chrono>

namespace pepepow::cuda_search_detail {

using SearchDeadlineClock = std::chrono::steady_clock;

inline SearchDeadlineClock::time_point make_search_deadline(
    SearchDeadlineClock::time_point started,
    std::chrono::milliseconds timeout,
    bool parent_manages_deadline) noexcept {
  if (parent_manages_deadline) return SearchDeadlineClock::time_point::max();
  return started + std::chrono::duration_cast<SearchDeadlineClock::duration>(timeout);
}

}  // namespace pepepow::cuda_search_detail
