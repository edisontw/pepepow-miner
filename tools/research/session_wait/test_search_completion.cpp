#include "pepepow/search_completion.hpp"

#include <chrono>
#include <thread>

int main() {
  using namespace std::chrono_literals;
  pepepow::SearchCompletion early;
  early.finish();
  early.wait_for(1s);
  if (!early.finished()) return 1;

  pepepow::SearchCompletion pending;
  pending.wait_for(1ms);
  if (pending.finished()) return 2;
  std::thread worker([&] {
    std::this_thread::sleep_for(2ms);
    pending.finish();
  });
  pending.wait_for(1s);
  const bool observed = pending.finished();
  worker.join();
  return observed ? 0 : 3;
}
