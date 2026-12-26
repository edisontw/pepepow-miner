#include "pepepow/cuda_persistent_search_engine.hpp"
#include "pepepow/cuda_engine_ipc_protocol.hpp"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}

template <std::size_t Size>
std::array<std::uint8_t, Size> decode(const char* hex) {
  using namespace pepepow::cuda_engine_ipc::protocol_detail;
  return decode_hex<Size>(JsonParser(quote_json(hex)).parse());
}
}  // namespace

int main(int argc, char** argv) {
  try {
    require(argc == 6, "expected fake helper, guard, header, independent digest and nonce");
    const auto header = decode<80>(argv[3]);
    const auto expected = decode<32>(argv[4]);
    const auto nonce = static_cast<std::uint32_t>(std::stoull(argv[5]));
    require(nonce >= 1023U, "KAT nonce must allow a full logical window");
    pepepow::Digest target{};
    target.fill(0xffU);
    pepepow::CpuWorkerPool cpu(1U);
    for (const std::uint32_t batch : {256U, 512U, 1024U, 257U, 1025U}) {
      pepepow::CudaSearchProcessOptions options;
      options.engine = argv[1];
      options.process_guard_executable = argv[2];
      options.cpu_oracle = "unused-by-synthetic-helper";
      options.batch_size = batch;
      options.engine_prefix_arguments = {"--candidate-on-search", "--candidate-last",
                                         "--candidate-digest-hex", argv[4]};
      pepepow::PersistentCudaSearchEngine engine(cpu, options);
      for (std::uint64_t generation = 1; generation <= 3; ++generation) {
        const pepepow::CudaSearchWorkSnapshot work{
            header, target, nonce - 1023U, 1024U, 1U, generation, "batch-core-kat"};
        const auto result = engine.search(work, pepepow::SearchClock::now() +
                                                  std::chrono::seconds(10));
        if (!pepepow::valid_persistent_cuda_batch(batch)) {
          require(result.status == pepepow::SearchStatus::Invalid && !result.candidate,
                  "invalid batch was accepted");
          break;
        }
        require(result.status == pepepow::SearchStatus::Found && result.candidate &&
                    result.candidate->nonce == nonce && result.candidate->digest == expected,
                "independent full-digest candidate failed parent Core recheck");
      }
      (void)engine.shutdown_with_timings();
    }
    // A change in only the final byte must fail the parent-side full recheck.
    std::string corrupted(argv[4]);
    corrupted.back() = corrupted.back() == '0' ? '1' : '0';
    pepepow::CudaSearchProcessOptions bad;
    bad.engine = argv[1];
    bad.process_guard_executable = argv[2];
    bad.cpu_oracle = "unused-by-synthetic-helper";
    bad.batch_size = 256U;
    bad.engine_prefix_arguments = {"--candidate-on-search", "--candidate-last",
                                   "--candidate-digest-hex", corrupted};
    pepepow::PersistentCudaSearchEngine rejected(cpu, bad);
    const pepepow::CudaSearchWorkSnapshot work{
        header, target, nonce - 1023U, 1024U, 1U, 1U, "corrupt-kat"};
    const auto result = rejected.search(work, pepepow::SearchClock::now() +
                                                std::chrono::seconds(10));
    require(result.status == pepepow::SearchStatus::Invalid && !result.candidate,
            "last-byte digest corruption was accepted");
    pepepow::CudaSearchProcessOptions delayed = bad;
    delayed.engine_prefix_arguments = {"--candidate-on-search", "--candidate-last",
        "--candidate-digest-hex", argv[4], "--delay-search-ms", "80"};
    pepepow::PersistentCudaSearchEngine fenced(cpu, delayed);
    std::atomic<std::uint64_t> generation{1U};
    const pepepow::CudaSearchWorkSnapshot old_work{
        header, target, nonce - 1023U, 1024U, 1U, 1U, "old-job", nullptr, &generation};
    std::jthread replace([&] {
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
      generation.store(2U, std::memory_order_release);
    });
    const auto stale = fenced.search(old_work, pepepow::SearchClock::now() +
                                             std::chrono::seconds(10));
    replace.join();
    require(stale.status == pepepow::SearchStatus::Cancelled && !stale.candidate,
            "replaced job published a stale candidate");
    pepepow::CudaSearchProcessOptions failed = bad;
    failed.engine_prefix_arguments = {"--bad-version"};
    pepepow::PersistentCudaSearchEngine unavailable(cpu, failed);
    const auto failure = unavailable.search(work, pepepow::SearchClock::now() +
                                                   std::chrono::seconds(10));
    require(failure.status == pepepow::SearchStatus::Invalid && !failure.candidate,
            "failed helper startup was accepted");
    std::cout << "CPU-only batch adapter independent KAT passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
