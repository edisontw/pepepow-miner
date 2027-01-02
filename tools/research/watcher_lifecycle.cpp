// CPU-only synthetic request/response channel. No CUDA, sockets or miner startup.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <iostream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Time = Clock::time_point;

static double us(Time a, Time b) {
  return std::chrono::duration<double, std::micro>(b - a).count();
}

enum class Scenario { Normal, Cancel, CancelError, Replace, Shutdown, Error, Race };
enum class Status { Complete, Cancelled, Closed, Error };
struct Frame { unsigned request; unsigned generation; Status status; };

// A single immutable request and one terminal frame, like the serialized IPC path.
struct Channel {
  std::mutex mutex;
  std::condition_variable cv;
  bool active = true, cancel = false, closed = false, ready = false, go = false;
  Frame response{1, 1, Status::Error};
  Time cancel_observed{};

  void cancel_if_active(bool close = false, bool fail = false) {
    std::lock_guard lock(mutex);
    if (!active) return;
    if (fail) throw std::runtime_error("injected cancel transport failure");
    cancel = true;
    closed = close;
    cancel_observed = Clock::now();
    cv.notify_all();
  }
  void serve(Scenario scenario) {
    std::unique_lock lock(mutex);
    cv.wait(lock, [&] { return go; });
    // Simulate a bounded remote response. Cancellation can wake the mock child.
    const auto delay = scenario == Scenario::Cancel || scenario == Scenario::CancelError || scenario == Scenario::Shutdown ? 100ms :
                       scenario == Scenario::Normal || scenario == Scenario::Error ? 300us : 4ms;
    cv.wait_for(lock, delay,
                [&] { return cancel; });
    response.status = closed ? Status::Closed : cancel ? Status::Cancelled :
                      scenario == Scenario::Error ? Status::Error : Status::Complete;
    active = false;
    ready = true;
    cv.notify_all();
  }
  Frame receive() {
    std::unique_lock lock(mutex);
    cv.wait(lock, [&] { return ready; });
    return response;
  }
};

struct Result {
  double join_us, operation_us, replacement_us, cancel_observed_us;
  bool stale_discarded, accepted;
};

static Result trial(bool stop_aware, Scenario scenario, unsigned iteration) {
  Channel channel;
  std::atomic_bool completed{false}, cancel_requested{false}, close_requested{false};
  std::mutex sleep_mutex, start_mutex;
  std::condition_variable_any sleep_cv;
  std::condition_variable start_cv;
  bool started = false;
  std::jthread watcher([&](std::stop_token stop) {
    {
      std::lock_guard lock(start_mutex);
      started = true;
    }
    start_cv.notify_one();
    while (!stop.stop_requested() && !completed.load(std::memory_order_acquire)) {
      if (cancel_requested.load(std::memory_order_acquire)) {
        try {
          channel.cancel_if_active(close_requested.load(std::memory_order_acquire), scenario == Scenario::CancelError);
        } catch (...) {
          channel.cancel_if_active(true);  // Stop the mock session after cancel failure.
        }
        return;
      }
      if (stop_aware) {
        std::unique_lock lock(sleep_mutex);
        sleep_cv.wait_for(lock, stop, 2ms, [] { return false; });
      } else {
        std::this_thread::sleep_for(2ms);
      }
    }
  });
  {
    std::unique_lock lock(start_mutex);
    start_cv.wait(lock, [&] { return started; });
  }
  auto operation_start = Clock::now();
  {
    std::lock_guard lock(channel.mutex);
    channel.go = true;
    channel.cv.notify_all();
  }
  std::jthread child([&] { channel.serve(scenario); });
  unsigned current_generation = 1;
  std::jthread injector;
  if (scenario == Scenario::Race) {
    injector = std::jthread([&] {
      std::this_thread::sleep_for(iteration % 2 ? 5ms : 150us);
      cancel_requested.store(true, std::memory_order_release);
    });
  } else if (scenario == Scenario::Cancel || scenario == Scenario::CancelError || scenario == Scenario::Shutdown) {
    std::this_thread::sleep_for(150us);
    close_requested.store(scenario == Scenario::Shutdown, std::memory_order_release);
    cancel_requested.store(true, std::memory_order_release);
  } else if (scenario == Scenario::Replace) {
    ++current_generation;  // New job arrives while the old response is outstanding.
  }
  const Frame frame = channel.receive();
  completed.store(true, std::memory_order_release);
  const auto join_start = Clock::now();
  watcher.request_stop();
  watcher.join();
  const auto joined = Clock::now();
  child.join();
  const bool stale = frame.request != 1 || frame.generation != current_generation;
  const bool accepted = frame.status == Status::Complete && !stale &&
                        !cancel_requested.load(std::memory_order_acquire);
  if ((scenario == Scenario::Normal && !accepted) ||
      (scenario == Scenario::Replace && (!stale || accepted)) ||
      (scenario == Scenario::Error && (frame.status != Status::Error || accepted)) ||
      ((scenario == Scenario::Cancel || scenario == Scenario::CancelError || scenario == Scenario::Shutdown) && accepted))
    throw std::runtime_error("invalid terminal or stale acceptance");
  if (scenario == Scenario::Shutdown && frame.status != Status::Closed)
    throw std::runtime_error("shutdown was not observed");
  if (scenario == Scenario::CancelError && frame.status != Status::Closed)
    throw std::runtime_error("cancel failure did not close the session");
  if (scenario == Scenario::Cancel && frame.status != Status::Cancelled)
    throw std::runtime_error("cancellation was not observed");
  double replacement_us = 0;
  if (scenario == Scenario::Replace) {
    Channel replacement;
    replacement.response = {2, 2, Status::Error};
    replacement.go = true;
    std::jthread next([&] { replacement.serve(Scenario::Normal); });
    const auto next_frame = replacement.receive();
    next.join();
    if (next_frame.request != 2 || next_frame.generation != current_generation ||
        next_frame.status != Status::Complete) throw std::runtime_error("replacement rejected");
    replacement_us = us(operation_start, Clock::now());
  }
  const double observed = channel.cancel_observed == Time{} ? 0 : us(operation_start, channel.cancel_observed);
  return {us(join_start, joined), us(operation_start, joined), replacement_us, observed, stale && !accepted, accepted};
}

// Exercise stack unwinding when the parent search throws before request_stop().
static Result exception_trial(bool stop_aware) {
  std::mutex mutex, start_mutex;
  std::condition_variable_any cv;
  std::condition_variable started_cv;
  bool started = false;
  const auto begin = Clock::now();
  auto unwind = begin;
  try {
    std::jthread watcher([&](std::stop_token stop) {
      { std::lock_guard lock(start_mutex); started = true; }
      started_cv.notify_one();
      while (!stop.stop_requested()) {
        if (stop_aware) { std::unique_lock lock(mutex); cv.wait_for(lock, stop, 2ms, [] { return false; }); }
        else std::this_thread::sleep_for(2ms);
      }
    });
    { std::unique_lock lock(start_mutex); started_cv.wait(lock, [&] { return started; }); }
    unwind = Clock::now();
    throw std::runtime_error("injected parent failure");
  } catch (const std::runtime_error&) {
    const auto end = Clock::now();
    return {us(unwind, end), us(begin, end), 0, 0, false, false};
  }
}

static void report(const std::string& mode, const std::string& scenario,
                   const std::vector<Result>& results) {
  std::vector<double> joins, operations, replacements, cancellations;
  unsigned stale = 0, accepted = 0;
  for (const auto& r : results) { joins.push_back(r.join_us); operations.push_back(r.operation_us); if (r.replacement_us) replacements.push_back(r.replacement_us); if (r.cancel_observed_us) cancellations.push_back(r.cancel_observed_us); stale += r.stale_discarded; accepted += r.accepted; }
  const auto stats = [](std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const auto n = values.size();
    std::cout << "{\"median\":" << (values[(n-1)/2] + values[n/2])/2
              << ",\"p95\":" << values[(95*n+99)/100-1] << ",\"max\":" << values.back() << '}';
  };
  std::cout << "{\"mode\":\"" << mode << "\",\"scenario\":\"" << scenario << "\",\"count\":" << results.size()
            << ",\"stale_discarded\":" << stale << ",\"accepted\":" << accepted << ",\"join_us\":";
  stats(joins); std::cout << ",\"operation_us\":"; stats(operations);
  if (!replacements.empty()) { std::cout << ",\"replacement_us\":"; stats(replacements); }
  if (!cancellations.empty()) { std::cout << ",\"cancel_observed_us\":"; stats(cancellations); }
  std::cout << "}\n";
}

int main(int argc, char** argv) {
  try {
    unsigned rounds = 40;
    if (argc == 2) rounds = static_cast<unsigned>(std::stoul(argv[1]));
    if (argc > 2 || rounds == 0 || rounds > 200) throw std::runtime_error("rounds must be 1..200");
    const std::vector<std::pair<Scenario, std::string>> scenarios = {
      {Scenario::Normal, "normal"}, {Scenario::Cancel, "cancel"}, {Scenario::CancelError, "cancel_error"}, {Scenario::Replace, "replace"},
      {Scenario::Shutdown, "shutdown"}, {Scenario::Error, "error"}, {Scenario::Race, "race"}};
    for (const auto& [scenario, name] : scenarios) {
      std::vector<Result> legacy, wake;
      for (unsigned i = 0; i < rounds; ++i) {
        for (unsigned order = 0; order < 2; ++order) {
          const bool aware = (i + order) % 2 != 0;
          (aware ? wake : legacy).push_back(trial(aware, scenario, i));
        }
      }
      report("sleep", name, legacy); report("stop_aware", name, wake);
    }
    std::vector<Result> legacy, wake;
    for (unsigned i = 0; i < rounds; ++i) {
      for (unsigned order = 0; order < 2; ++order) {
        const bool aware = (i + order) % 2 != 0;
        (aware ? wake : legacy).push_back(exception_trial(aware));
      }
    }
    report("sleep", "parent_exception", legacy); report("stop_aware", "parent_exception", wake);
  } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
