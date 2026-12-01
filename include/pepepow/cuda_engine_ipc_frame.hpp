#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace pepepow::cuda_engine_ipc {

// Matches tools/v014_mock_ipc/protocol.py. The frame layer deliberately treats
// the body as opaque bytes; JSON/UTF-8 and protocol-version validation belong
// to the message codec above this transport boundary.
inline constexpr std::size_t kMaxFrameBytes = 1'048'576;
inline constexpr std::uint32_t kProtocolVersion = 1;

using ReadSome = std::function<std::size_t(std::uint8_t*, std::size_t)>;
using WriteSome = std::function<std::size_t(const std::uint8_t*, std::size_t)>;

class FrameError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

inline void write_frame(const WriteSome& write_some, std::string_view body) {
  if (!write_some) throw FrameError("frame writer is not configured");
  if (body.empty() || body.size() > kMaxFrameBytes) {
    throw FrameError("frame size is outside the permitted bound");
  }

  const auto size = static_cast<std::uint32_t>(body.size());
  std::array<std::uint8_t, 4> prefix{
      static_cast<std::uint8_t>((size >> 24) & 0xff),
      static_cast<std::uint8_t>((size >> 16) & 0xff),
      static_cast<std::uint8_t>((size >> 8) & 0xff),
      static_cast<std::uint8_t>(size & 0xff),
  };

  const auto write_all = [&write_some](const std::uint8_t* data,
                                       std::size_t length) {
    std::size_t offset = 0;
    while (offset < length) {
      const auto written = write_some(data + offset, length - offset);
      if (written == 0 || written > length - offset) {
        throw FrameError("frame write made no valid progress");
      }
      offset += written;
    }
  };

  write_all(prefix.data(), prefix.size());
  write_all(reinterpret_cast<const std::uint8_t*>(body.data()), body.size());
}

// Returns nullopt only for EOF before any byte of a new prefix. EOF after a
// partial prefix/body is a protocol error, never an empty successful result.
inline std::optional<std::string> read_frame(const ReadSome& read_some) {
  if (!read_some) throw FrameError("frame reader is not configured");

  std::array<std::uint8_t, 4> prefix{};
  const auto read_exact = [&read_some](std::uint8_t* destination,
                                       std::size_t length,
                                       bool allow_initial_eof) {
    std::size_t offset = 0;
    while (offset < length) {
      const auto received = read_some(destination + offset, length - offset);
      if (received > length - offset) {
        throw FrameError("frame reader returned more bytes than requested");
      }
      if (received == 0) {
        if (allow_initial_eof && offset == 0) return false;
        throw FrameError("truncated frame");
      }
      offset += received;
    }
    return true;
  };

  if (!read_exact(prefix.data(), prefix.size(), true)) return std::nullopt;
  const std::uint32_t size =
      (static_cast<std::uint32_t>(prefix[0]) << 24) |
      (static_cast<std::uint32_t>(prefix[1]) << 16) |
      (static_cast<std::uint32_t>(prefix[2]) << 8) |
      static_cast<std::uint32_t>(prefix[3]);
  if (size == 0 || size > kMaxFrameBytes) {
    throw FrameError("frame size is outside the permitted bound");
  }

  std::string body(size, '\0');
  if (!read_exact(reinterpret_cast<std::uint8_t*>(body.data()), body.size(),
                  false)) {
    throw FrameError("truncated frame body");
  }
  return body;
}

}  // namespace pepepow::cuda_engine_ipc
