#include "pepepow/cuda_engine_ipc_frame.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <csignal>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace {

using namespace pepepow::cuda_engine_ipc;

std::size_t read_stdin(std::uint8_t* destination, std::size_t size) {
  const auto count = std::fread(destination, 1, size, stdin);
  if (count == 0 && std::ferror(stdin)) {
    throw FrameError("stdin read failed");
  }
  return count;
}

std::size_t write_stdout(const std::uint8_t* source, std::size_t size,
                         bool partial) {
  const auto chunk = partial ? std::size_t{1} : size;
  const auto count = std::fwrite(source, 1, chunk, stdout);
  if (count == 0 || (count < chunk && std::ferror(stdout))) {
    throw FrameError("stdout write failed");
  }
  if (partial && std::fflush(stdout) != 0) {
    throw FrameError("partial stdout flush failed");
  }
  return count;
}

void write_frame_to_stdout(std::string_view body, bool partial) {
  write_frame([partial](const std::uint8_t* source, std::size_t size) {
    return write_stdout(source, size, partial);
  }, body);
  if (std::fflush(stdout) != 0) throw FrameError("stdout flush failed");
}

void flood_stderr(std::size_t count) {
  constexpr std::size_t chunk_size = 4096;
  const std::string chunk(chunk_size, 'D');
  while (count != 0) {
    const auto requested = std::min(count, chunk.size());
    if (std::fwrite(chunk.data(), 1, requested, stderr) != requested) {
      throw FrameError("stderr flood write failed");
    }
    count -= requested;
  }
  if (std::fflush(stderr) != 0) throw FrameError("stderr flood flush failed");
}

void spawn_grandchild(const char* executable) {
#ifdef _WIN32
  (void)executable;
  wchar_t path[32768]{};
  const auto length = GetModuleFileNameW(nullptr, path, 32768);
  if (length == 0 || length >= 32768) throw FrameError("could not locate fake child image");
  std::wstring command = L"\"" + std::wstring(path, length) + L"\" --grandchild-helper";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(path, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                      nullptr, nullptr, &startup, &process)) {
    throw FrameError("could not create fake grandchild");
  }
  std::fprintf(stderr, "engine_pid=%lu grandchild_pid=%lu\n",
               static_cast<unsigned long>(GetCurrentProcessId()),
               static_cast<unsigned long>(process.dwProcessId));
  (void)std::fflush(stderr);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
#else
  (void)executable;
  const pid_t child = fork();
  if (child < 0) throw FrameError("could not fork fake grandchild");
  if (child == 0) {
    (void)signal(SIGTERM, SIG_IGN);
    for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
  }
  std::fprintf(stderr, "engine_pid=%ld grandchild_pid=%ld\n",
               static_cast<long>(getpid()), static_cast<long>(child));
  (void)std::fflush(stderr);
#endif
}

bool is_mode(int argc, char** argv, const char* mode) {
  return argc > 1 && std::strcmp(argv[1], mode) == 0;
}

int run(int argc, char** argv) {
  if (is_mode(argc, argv, "--grandchild-helper")) {
    for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
  }

#ifdef _WIN32
  if (_setmode(_fileno(stdin), _O_BINARY) == -1 ||
      _setmode(_fileno(stdout), _O_BINARY) == -1) {
    throw FrameError("failed to set binary standard streams");
  }
#endif

  const bool partial = is_mode(argc, argv, "--partial");
  const bool crash = is_mode(argc, argv, "--crash");
  const bool broken_pipe = is_mode(argc, argv, "--broken-pipe");
  const bool truncate = is_mode(argc, argv, "--truncate");
  const bool ignore_shutdown = is_mode(argc, argv, "--ignore-shutdown");
  const bool grandchild = is_mode(argc, argv, "--grandchild");
  const bool cancel_race = is_mode(argc, argv, "--cancel-race");
  const bool burst = is_mode(argc, argv, "--burst");

  for (int index = 1; index + 1 < argc; ++index) {
    if (std::strcmp(argv[index], "--stderr-flood") == 0) {
      char* end = nullptr;
      const auto count = std::strtoull(argv[index + 1], &end, 10);
      if (end == argv[index + 1] || *end != '\0') {
        throw FrameError("invalid stderr flood size");
      }
      flood_stderr(static_cast<std::size_t>(count));
    }
  }
  if (grandchild) spawn_grandchild(argv[0]);
  if (truncate) {
    const std::uint8_t prefix[] = {0, 0};
    (void)std::fwrite(prefix, 1, sizeof(prefix), stdout);
    (void)std::fflush(stdout);
    return 0;
  }
  if (broken_pipe) {
    (void)std::fclose(stdin);
    std::cerr << "fake persistent child: stdin closed\n";
    (void)std::fflush(stderr);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    return 0;
  }
#ifndef _WIN32
  if (ignore_shutdown) (void)signal(SIGTERM, SIG_IGN);
#endif

  for (;;) {
    auto request = read_frame(read_stdin);
    if (!request) return 0;
    if (crash) return 23;
    if (cancel_race && *request == "search:41") continue;
    if (cancel_race && *request == "cancel:41") {
      write_frame_to_stdout("cancel_ack:41", partial);
      std::this_thread::sleep_for(std::chrono::milliseconds(25));
      write_frame_to_stdout("late_result:41", partial);
      continue;
    }
    if (burst && *request == "burst") {
      const std::string large_frame(900 * 1024, 'x');
      for (int index = 0; index < 8; ++index) {
        write_frame_to_stdout(large_frame, partial);
      }
      continue;
    }
    if (*request == "{\"protocol_version\":1,\"type\":\"shutdown\"}") {
      if (ignore_shutdown) {
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
      }
      write_frame_to_stdout(
          "{\"protocol_version\":1,\"type\":\"shutdown_ack\"}", partial);
      return 0;
    }
    write_frame_to_stdout(*request, partial);
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    std::cerr << "fake persistent child: protocol channel ready\n";
    return run(argc, argv);
  } catch (const std::exception& error) {
    std::cerr << "fake persistent child: " << error.what() << '\n';
    return 2;
  }
}
