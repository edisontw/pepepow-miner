#include "pepepow/cuda_persistent_search_engine.hpp"
#include "pepepow/cuda_search_deadline.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

std::atomic<std::uint64_t>* generation_during_recheck = nullptr;

extern "C" void hoohashv110(const void*, std::size_t, std::uint8_t output[32]) {
  std::fill_n(output, 32U, std::uint8_t{0});
  if (generation_during_recheck) generation_during_recheck->store(10U);
}

namespace {

using namespace std::chrono_literals;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

void search_deadline_policy_keeps_parent_managed_requests_open() {
  using DeadlineClock = pepepow::cuda_search_detail::SearchDeadlineClock;
  const auto started = DeadlineClock::time_point{} + 3s;
  const auto one_shot = pepepow::cuda_search_detail::make_search_deadline(
      started, 60s, false);
  const auto persistent = pepepow::cuda_search_detail::make_search_deadline(
      started, 60s, true);
  require(one_shot == started + 60s,
          "one-shot CUDA search must retain its bounded helper deadline");
  require(persistent == DeadlineClock::time_point::max(),
          "persistent CUDA search must be bounded by parent cancellation/deadline");
}

std::filesystem::path counter_path() {
  return std::filesystem::temp_directory_path() /
      ("pepepow-persistent-adapter-starts-" +
       std::to_string(pepepow::SearchClock::now().time_since_epoch().count()) + ".txt");
}

pepepow::CudaSearchProcessOptions options_for(
    const std::filesystem::path& engine,
    const std::filesystem::path& counter,
    int argc, char** argv,
    bool mismatch_digest = false,
    bool wait_for_cancel = true,
    std::uint32_t delay_search_ms = 0U,
    bool engine_error_after_cancel = false) {
  pepepow::CudaSearchProcessOptions options;
  options.engine = engine;
  options.cpu_oracle = "synthetic-test-oracle";
  options.batch_size = 8U;
  options.cancellation_grace = 1s;
  options.engine_prefix_arguments = {"--candidate-on-search"};
  if (mismatch_digest)
    options.engine_prefix_arguments.push_back("--mismatch-candidate-digest");
  else if (wait_for_cancel)
    options.engine_prefix_arguments.push_back("--wait-for-cancel");
  if (engine_error_after_cancel) {
    options.engine_prefix_arguments.push_back("--engine-error-after-cancel");
    options.engine_prefix_arguments.push_back("--cancel-ack-delay-ms");
    options.engine_prefix_arguments.push_back("100");
  }
  if (delay_search_ms != 0U) {
    options.engine_prefix_arguments.push_back("--delay-search-ms");
    options.engine_prefix_arguments.push_back(std::to_string(delay_search_ms));
  }
  options.engine_prefix_arguments.push_back("--fail-second-ready");
  options.engine_prefix_arguments.push_back(counter.string());
#ifndef _WIN32
  require(argc >= 3, "POSIX test requires the process guard argument");
  options.process_guard_executable = argv[2];
#else
  (void)argc;
  (void)argv;
#endif
  return options;
}

pepepow::CudaSearchWorkSnapshot work_for(std::uint32_t nonce) {
  pepepow::Header header{};
  header[0] = 0x71U;
  pepepow::Digest target{};
  target.fill(0xffU);
  return pepepow::CudaSearchWorkSnapshot{
      header, target, nonce, 1U, 4U, 9U, "persistent-adapter-job"};
}

void persistent_session_reuses_child_and_rechecks_candidates(
    const std::filesystem::path& fake_engine,
    const std::filesystem::path& counter, int argc, char** argv) {
  pepepow::CpuWorkerPool cpu(1U);
  {
    pepepow::PersistentCudaSearchEngine engine(
        cpu, options_for(fake_engine, counter, argc, argv));
    require(engine.engine_kind() == "cuda-persistent-process",
            "persistent engine identity must be stable");

    std::atomic_bool cancel{false};
    std::jthread cancel_after_delay([&](std::stop_token stop) {
      std::this_thread::sleep_for(30ms);
      if (!stop.stop_requested()) cancel.store(true, std::memory_order_release);
    });
    const auto cancelled = engine.search(
        work_for(10U), pepepow::SearchClock::now() + 2s, &cancel);
    cancel_after_delay.request_stop();
    require(cancelled.status == pepepow::SearchStatus::Cancelled,
            "a bounded cancel must return without publishing candidates");

    pepepow::CudaSearchProcessTimings first_timings;
    pepepow::CudaSearchProcessTimings second_timings;
    const auto first = engine.search(
        work_for(11U), pepepow::SearchClock::now() + 2s, nullptr, nullptr,
        &first_timings);
    const auto second = engine.search(
        work_for(12U), pepepow::SearchClock::time_point::max(), nullptr,
        nullptr, &second_timings);
    require(first.status == pepepow::SearchStatus::Found && first.candidate &&
                first.candidate->nonce == 11U && first.candidate->digest[0] == 0U,
            "first persistent candidate must pass the parent full-digest recheck");
    require(second.status == pepepow::SearchStatus::Found && second.candidate &&
                second.candidate->nonce == 12U,
            "second persistent candidate must pass the parent full-digest recheck");
    require(first_timings.engine_timings_available &&
                first_timings.gpu_kernel_us == 23U &&
                first_timings.job_prepare_us == 21U &&
                first_timings.host_to_device_us == 24U &&
                first_timings.device_to_host_us == 25U &&
                first_timings.cpu_candidate_recheck_us == 26U &&
                first_timings.persistent_startup_timings &&
                first_timings.persistent_startup_timings->context_init_wall_us == 12U &&
                first_timings.persistent_request_timings &&
                first_timings.persistent_ipc_timings,
            "persistent child timings were not mapped to active-search telemetry");
    require(second_timings.engine_timings_available &&
                !second_timings.persistent_startup_timings &&
                second_timings.persistent_request_timings &&
                second_timings.persistent_ipc_timings,
            "reused child timing telemetry was not scoped to its request");
  }
  std::ifstream counter_input(counter);
  unsigned starts = 0U;
  counter_input >> starts;
  require(starts == 1U,
          "three requests must reuse one child instead of launching a second process");
  std::error_code ignored;
  std::filesystem::remove(counter, ignored);
}

void mismatched_candidate_digest_is_rejected(
    const std::filesystem::path& fake_engine,
    const std::filesystem::path& counter, int argc, char** argv) {
  pepepow::CpuWorkerPool cpu(1U);
  pepepow::PersistentCudaSearchEngine engine(
      cpu, options_for(fake_engine, counter, argc, argv, true));
  const auto result = engine.search(
      work_for(33U), pepepow::SearchClock::now() + 2s);
  require(result.status == pepepow::SearchStatus::Invalid && !result.candidate,
          "parent full-digest mismatch must discard a persistent device candidate");
  std::error_code ignored;
  std::filesystem::remove(counter, ignored);
}

void cancellation_watcher_finishes_before_engine_error_resets_session(
    const std::filesystem::path& fake_engine,
    const std::filesystem::path& counter, int argc, char** argv) {
  pepepow::CpuWorkerPool cpu(1U);
  pepepow::PersistentCudaSearchEngine engine(
      cpu, options_for(fake_engine, counter, argc, argv, false, false, 0U, true));
  std::atomic_bool cancel{false};
  std::jthread request_cancel([&](std::stop_token stop) {
    std::this_thread::sleep_for(40ms);
    if (!stop.stop_requested()) cancel.store(true, std::memory_order_release);
  });
  const auto result = engine.search(
      work_for(34U), pepepow::SearchClock::now() + 2s, &cancel);
  request_cancel.request_stop();
  require(result.status == pepepow::SearchStatus::Invalid && !result.candidate,
          "engine error during cancellation must reset only after its watcher joins");
  std::error_code ignored;
  std::filesystem::remove(counter, ignored);
}

void changed_job_generation_discards_late_result(
    const std::filesystem::path& fake_engine,
    const std::filesystem::path& counter, int argc, char** argv) {
  pepepow::CpuWorkerPool cpu(1U);
  pepepow::PersistentCudaSearchEngine engine(
      cpu, options_for(fake_engine, counter, argc, argv, false, false, 100U));
  auto work = work_for(21U);
  std::atomic<std::uint64_t> current_connection{4U};
  std::atomic<std::uint64_t> current_job{9U};
  const pepepow::CudaSearchWorkSnapshot fenced_work{
      work.header, work.target_le, work.nonce_start, work.nonce_count,
      work.connection_generation, work.job_generation, work.job_id,
      &current_connection, &current_job};
  std::jthread advance_generation([&](std::stop_token stop) {
    std::this_thread::sleep_for(20ms);
    if (!stop.stop_requested()) current_job.store(10U, std::memory_order_release);
  });
  const auto result = engine.search(
      fenced_work, pepepow::SearchClock::now() + 2s);
  advance_generation.request_stop();
  require(result.status == pepepow::SearchStatus::Cancelled && !result.candidate,
          "late candidates must be discarded after a job generation transition");
  std::error_code ignored;
  std::filesystem::remove(counter, ignored);
}

void generation_change_during_parent_recheck_is_discarded(
    const std::filesystem::path& fake_engine, int argc, char** argv) {
  pepepow::CpuWorkerPool cpu(1U);
  const auto counter = counter_path();
  pepepow::PersistentCudaSearchEngine engine(
      cpu, options_for(fake_engine, counter, argc, argv, false, false));
  const auto work = work_for(21U);
  std::atomic<std::uint64_t> generation{9U};
  const pepepow::CudaSearchWorkSnapshot fenced{
      work.header, work.target_le, work.nonce_start, work.nonce_count,
      work.connection_generation, work.job_generation, work.job_id, nullptr, &generation};
  generation_during_recheck = &generation;
  const auto result = engine.search(fenced, pepepow::SearchClock::now() + 2s);
  generation_during_recheck = nullptr;
  require(result.status == pepepow::SearchStatus::Cancelled && !result.candidate,
          "generation changed during parent recheck but candidate was published");
  std::error_code ignored;
  std::filesystem::remove(counter, ignored);
}

void cpu_mock_ipc_benchmark(const std::filesystem::path& helper, int argc, char** argv) {
  pepepow::CpuWorkerPool cpu(1U);
  const auto counter = counter_path();
  std::vector<double> wall, wait, residual;
  {
    pepepow::PersistentCudaSearchEngine engine(
        cpu, options_for(helper, counter, argc, argv, false, false));
    for (unsigned i = 0; i < 63; ++i) {
      pepepow::CudaSearchProcessTimings timings;
      const auto start = pepepow::SearchClock::now();
      const auto result = engine.search(work_for(100U + i), start + 5s, nullptr, nullptr, &timings);
      const auto elapsed = std::chrono::duration<double, std::micro>(pepepow::SearchClock::now() - start).count();
      require(result.status == pepepow::SearchStatus::Found && result.candidate &&
                  result.candidate->nonce == 100U + i && elapsed >= timings.cuda_child_wait_us,
              "mock IPC benchmark failed or timing bounds invalid");
      if (i >= 3) {
        wall.push_back(elapsed);
        wait.push_back(static_cast<double>(timings.cuda_child_wait_us));
        residual.push_back(elapsed - timings.cuda_child_wait_us);
      }
    }
    (void)engine.shutdown_with_timings();
  }
  std::error_code ignored;
  std::filesystem::remove(counter, ignored);
  const auto stats = [](std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const auto n = values.size();
    std::cout << "{\"median\":" << (values[(n - 1) / 2] + values[n / 2]) / 2
              << ",\"p95\":" << values[(95 * n + 99) / 100 - 1]
              << ",\"max\":" << values.back() << '}';
  };
  std::cout << "{\"samples\":" << wall.size() << ",\"wall_us\":"; stats(wall);
  std::cout << ",\"child_wait_us\":"; stats(wait);
  std::cout << ",\"outside_child_wait_us\":"; stats(residual); std::cout << "}\n";
}

void native_cuda_child_adapter_roundtrip(
    const std::filesystem::path& engine_path,
    const std::filesystem::path& oracle_path) {
  pepepow::CpuWorkerPool cpu(1U);
  pepepow::CudaSearchProcessOptions options;
  options.engine = engine_path;
  options.cpu_oracle = oracle_path;
  options.batch_size = 128U;
  pepepow::PersistentCudaSearchEngine engine(cpu, std::move(options));

  pepepow::Header header{};
  pepepow::Digest target{};
  for (std::uint32_t request = 0U; request < 8U; ++request) {
    const pepepow::CudaSearchWorkSnapshot work{
        header, target, 123U + request * 512U, 512U,
        10U, 1U, "native-adapter-probe"};
    std::string diagnostic;
    pepepow::CudaSearchProcessTimings timings;
    const auto result = engine.search(
        work, pepepow::SearchClock::now() + 30s, nullptr, &diagnostic, &timings);
    require(result.status == pepepow::SearchStatus::Exhausted && result.hashes == 512U,
            diagnostic.empty() ?
                "native CUDA child adapter did not complete a bounded nonce range" :
                diagnostic.c_str());
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    require(argc >= 2, "test requires the fake persistent engine path");
    if (argc == 4 && std::string(argv[3]) == "--cpu-bench") {
      cpu_mock_ipc_benchmark(argv[1], argc, argv);
      return 0;
    }
    search_deadline_policy_keeps_parent_managed_requests_open();
    const std::filesystem::path fake_engine(argv[1]);
    const auto reuse_counter = counter_path();
    persistent_session_reuses_child_and_rechecks_candidates(
        fake_engine, reuse_counter, argc, argv);
    mismatched_candidate_digest_is_rejected(
        fake_engine, counter_path(), argc, argv);
    cancellation_watcher_finishes_before_engine_error_resets_session(
        fake_engine, counter_path(), argc, argv);
    changed_job_generation_discards_late_result(
        fake_engine, counter_path(), argc, argv);
    generation_change_during_parent_recheck_is_discarded(fake_engine, argc, argv);
    if (argc >= 4) {
      native_cuda_child_adapter_roundtrip(argv[2], argv[3]);
      std::cout << "native CUDA child adapter roundtrip passed\n";
    }
    std::cout << "persistent CUDA search adapter contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "persistent CUDA search adapter contract failed: "
              << error.what() << '\n';
    return 1;
  }
}
