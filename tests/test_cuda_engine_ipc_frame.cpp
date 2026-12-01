#include "pepepow/cuda_engine_ipc_frame.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

class PartialStream final {
 public:
  explicit PartialStream(std::size_t max_chunk) : max_chunk_(max_chunk) {}

  std::size_t write(const std::uint8_t* data, std::size_t size) {
    const auto count = std::min(size, max_chunk_);
    bytes_.insert(bytes_.end(), data, data + count);
    return count;
  }

  std::size_t read(std::uint8_t* destination, std::size_t size) {
    if (offset_ == bytes_.size()) return 0;
    const auto count = std::min({size, max_chunk_, bytes_.size() - offset_});
    std::copy_n(bytes_.data() + offset_, count, destination);
    offset_ += count;
    return count;
  }

  std::vector<std::uint8_t> bytes_;

 private:
  std::size_t max_chunk_;
  std::size_t offset_ = 0;
};

void test_partial_reads_and_writes() {
  PartialStream stream(2);
  const std::string payload =
      "{\"protocol_version\":1,\"type\":\"search\",\"text\":\"" "\xce\xbb" "\"}";
  pepepow::cuda_engine_ipc::write_frame(
      [&stream](const std::uint8_t* data, std::size_t size) {
        return stream.write(data, size);
      },
      payload);
  const auto decoded = pepepow::cuda_engine_ipc::read_frame(
      [&stream](std::uint8_t* data, std::size_t size) {
        return stream.read(data, size);
      });
  require(decoded.has_value() && *decoded == payload,
          "partial frame I/O did not round-trip");
}

void test_empty_oversized_and_stalled_frames() {
  using namespace pepepow::cuda_engine_ipc;
  bool threw = false;
  try {
    write_frame([](const std::uint8_t*, std::size_t size) { return size; }, "");
  } catch (const FrameError&) {
    threw = true;
  }
  require(threw, "empty frame was accepted");

  threw = false;
  try {
    const std::string oversized(kMaxFrameBytes + 1, 'x');
    write_frame([](const std::uint8_t*, std::size_t size) { return size; },
                oversized);
  } catch (const FrameError&) {
    threw = true;
  }
  require(threw, "oversized frame was accepted");

  threw = false;
  try {
    write_frame([](const std::uint8_t*, std::size_t) { return 0; }, "{} ");
  } catch (const FrameError&) {
    threw = true;
  }
  require(threw, "stalled frame writer was accepted");

  const std::string maximum(kMaxFrameBytes, 'm');
  PartialStream boundary(kMaxFrameBytes + 4);
  write_frame(
      [&boundary](const std::uint8_t* data, std::size_t size) {
        return boundary.write(data, size);
      },
      maximum);
  const auto decoded = read_frame(
      [&boundary](std::uint8_t* data, std::size_t size) {
        return boundary.read(data, size);
      });
  require(decoded.has_value() && *decoded == maximum,
          "maximum permitted frame size was rejected");
}

void test_bad_and_truncated_lengths() {
  using namespace pepepow::cuda_engine_ipc;
  auto rejects = [](std::vector<std::uint8_t> bytes) {
    std::size_t offset = 0;
    try {
      (void)read_frame([&bytes, &offset](std::uint8_t* destination,
                                        std::size_t size) {
        const auto count = std::min(size, bytes.size() - offset);
        std::copy_n(bytes.data() + offset, count, destination);
        offset += count;
        return count;
      });
    } catch (const FrameError&) {
      return true;
    }
    return false;
  };

  require(rejects({0, 0, 0, 0}), "zero-length frame was accepted");
  require(rejects({0, 0x10, 0, 1}),
          "oversized frame prefix was accepted");
  require(rejects({0, 0}), "truncated length prefix was accepted");
  require(rejects({0, 0, 0, 3, '{', '}'}),
          "truncated frame body was accepted");

  std::size_t calls = 0;
  const auto eof = read_frame([&calls](std::uint8_t*, std::size_t) {
    ++calls;
    return std::size_t{0};
  });
  require(!eof.has_value() && calls == 1,
          "clean EOF was not distinguished from a truncated frame");
}

}  // namespace

int main() {
  try {
    test_partial_reads_and_writes();
    test_empty_oversized_and_stalled_frames();
    test_bad_and_truncated_lengths();
    std::cout << "C++ bounded IPC frame contract passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "C++ bounded IPC frame contract failed: " << error.what()
              << '\n';
    return 1;
  }
}
