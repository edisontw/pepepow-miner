#include "pepepow/cuda_engine_ipc_frame.hpp"

#include <cstdio>
#include <iostream>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

std::size_t read_stdin(std::uint8_t* destination, std::size_t size) {
  const auto count = std::fread(destination, 1, size, stdin);
  if (count == 0 && std::ferror(stdin)) {
    throw pepepow::cuda_engine_ipc::FrameError("stdin read failed");
  }
  return count;
}

std::size_t write_stdout(const std::uint8_t* source, std::size_t size) {
  const auto count = std::fwrite(source, 1, size, stdout);
  if (count == 0 || (count < size && std::ferror(stdout))) {
    throw pepepow::cuda_engine_ipc::FrameError("stdout write failed");
  }
  return count;
}

}  // namespace

int main() {
  try {
#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) == -1 ||
        _setmode(_fileno(stdout), _O_BINARY) == -1) {
      throw pepepow::cuda_engine_ipc::FrameError(
          "failed to set binary standard streams");
    }
#endif
    std::cerr << "fake persistent child: protocol channel ready\n";
    for (;;) {
      auto request = pepepow::cuda_engine_ipc::read_frame(read_stdin);
      if (!request) return 0;
      if (*request == "{\"protocol_version\":1,\"type\":\"shutdown\"}") {
        pepepow::cuda_engine_ipc::write_frame(
            write_stdout,
            "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}");
        if (std::fflush(stdout) != 0) {
          throw pepepow::cuda_engine_ipc::FrameError("stdout flush failed");
        }
        return 0;
      }
      // Echo each opaque frame so the integration fixture can verify that the
      // child remains alive and preserves request correlation across frames.
      pepepow::cuda_engine_ipc::write_frame(write_stdout, *request);
      if (std::fflush(stdout) != 0) {
        throw pepepow::cuda_engine_ipc::FrameError("stdout flush failed");
      }
    }
  } catch (const std::exception& error) {
    std::cerr << "fake persistent child: " << error.what() << '\n';
    return 2;
  }
}
