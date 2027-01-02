// Windows CPU-only experiment for waiting on socket readiness and worker completion.
#include "pepepow/stratum_socket_io.hpp"
#include "pepepow/search_completion.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace pepepow::socket_io;

namespace {
struct Loopback {
  Socket listener = invalid_socket, reader = invalid_socket, peer = invalid_socket;
  bool initialized = false;
  Loopback() {
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("WSAStartup failed");
    initialized = true;
    try {
      listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      sockaddr_in address{};
      address.sin_family = AF_INET;
      address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      int size = sizeof(address);
      if (listener == invalid_socket || bind(listener, reinterpret_cast<sockaddr*>(&address), size) ||
          listen(listener, 1) || getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size))
        throw std::runtime_error("Loopback listener failed");
      reader = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      if (reader == invalid_socket || connect(reader, reinterpret_cast<sockaddr*>(&address), size))
        throw std::runtime_error("Loopback connect failed");
      peer = accept(listener, nullptr, nullptr);
      if (peer == invalid_socket) throw std::runtime_error("Loopback accept failed");
      const int no_delay = 1;
      if (setsockopt(peer, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&no_delay), sizeof(no_delay)))
        throw std::runtime_error("TCP_NODELAY failed");
      // The miner already uses a nonblocking socket.
      u_long nonblocking = 1;
      if (ioctlsocket(reader, FIONBIO, &nonblocking)) throw std::runtime_error("Nonblocking setup failed");
    } catch (...) { close_all(); throw; }
  }
  void close_all() {
    close_socket(peer); close_socket(reader); close_socket(listener);
    if (initialized) WSACleanup();
  }
  ~Loopback() { close_all(); }
};

enum class Mode { Poll, Condition, SocketEvent };
enum class Trigger { Completion, Network };

const char* name(Mode mode) {
  switch (mode) {
    case Mode::Poll: return "socket_poll";
    case Mode::Condition: return "condition_wait";
    case Mode::SocketEvent: return "socket_event";
  }
  return "unknown";
}

struct Events {
  WSAEVENT completion = WSA_INVALID_EVENT, readable = WSA_INVALID_EVENT;
  Socket socket = invalid_socket;
  explicit Events(Socket s) : socket(s) {
    completion = WSACreateEvent();
    readable = WSACreateEvent();
    if (completion == WSA_INVALID_EVENT || readable == WSA_INVALID_EVENT ||
        WSAEventSelect(socket, readable, FD_READ | FD_CLOSE)) {
      close_all();
      throw std::runtime_error("Socket event setup failed");
    }
  }
  void close_all() {
    if (socket != invalid_socket) WSAEventSelect(socket, nullptr, 0);
    if (completion != WSA_INVALID_EVENT) WSACloseEvent(completion);
    if (readable != WSA_INVALID_EVENT) WSACloseEvent(readable);
  }
  ~Events() { close_all(); }
};

double sample(Loopback& loopback, Mode mode, Trigger trigger, int delay_ms) {
  std::unique_ptr<Events> events;
  if (mode == Mode::SocketEvent) events = std::make_unique<Events>(loopback.reader);
  pepepow::SearchCompletion completion;
  std::atomic_bool produced{false}, failed{false};
  Clock::time_point sent_at;
  std::jthread producer([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
    sent_at = Clock::now();
    produced.store(true, std::memory_order_release);
    if (trigger == Trigger::Network) {
      if (send(loopback.peer, "x", 1, 0) != 1) failed.store(true);
    } else if (mode == Mode::SocketEvent) {
      if (!WSASetEvent(events->completion)) failed.store(true);
    } else {
      completion.finish();
    }
  });
  bool observed = false;
  const auto deadline = Clock::now() + std::chrono::seconds(2);
  while (Clock::now() < deadline && !failed.load()) {
    if (mode == Mode::SocketEvent) {
      const WSAEVENT handles[] = {events->completion, events->readable};
      const auto result = WSAWaitForMultipleEvents(2, handles, FALSE, 100, FALSE);
      if (result == WSA_WAIT_EVENT_0 && trigger == Trigger::Completion) { observed = true; break; }
      if (result == WSA_WAIT_EVENT_0 + 1 && trigger == Trigger::Network) {
        WSANETWORKEVENTS network{};
        if (WSAEnumNetworkEvents(loopback.reader, events->readable, &network) ||
            !(network.lNetworkEvents & FD_READ)) break;
        observed = true; break;
      }
      if (result == WSA_WAIT_FAILED) break;
    } else {
      if (trigger == Trigger::Completion && completion.finished()) { observed = true; break; }
      const auto ready = socket_ready(loopback.reader, mode == Mode::Poll ? 1 : 0);
      if (ready == Readiness::Error) break;
      if (ready == Readiness::Ready && trigger == Trigger::Network) { observed = true; break; }
      if (mode == Mode::Condition) completion.wait_for(std::chrono::milliseconds(1));
    }
  }
  const auto observed_at = Clock::now();
  producer.join();
  if (!observed || failed.load() || !produced.load(std::memory_order_acquire))
    throw std::runtime_error("Wakeup failed or timed out");
  if (trigger == Trigger::Network) {
    char byte = 0;
    if (recv(loopback.reader, &byte, 1, 0) != 1 || byte != 'x')
      throw std::runtime_error("Loopback byte missing");
  }
  return std::chrono::duration<double, std::milli>(observed_at - sent_at).count();
}
}  // namespace

int main(int argc, char**) {
  try {
    Loopback loopback;
    const int count = argc > 1 ? 2 : 20;
    std::cout << "{\"scope\":\"Windows CPU-only synthetic loopback\",\"groups\":[";
    bool first = true;
    for (const auto trigger : {Trigger::Completion, Trigger::Network}) {
      for (const int delay : {5, 25}) {
        std::vector<double> values[3];
        for (int i = 0; i < count; ++i) {
          for (int j = 0; j < 3; ++j) {
            const int index = (j + i) % 3;
            values[index].push_back(sample(loopback, static_cast<Mode>(index), trigger, delay));
          }
        }
        for (int index = 0; index < 3; ++index) {
          auto& data = values[index];
          std::sort(data.begin(), data.end());
          if (!first) std::cout << ',';
          first = false;
          std::cout << "{\"trigger\":\"" << (trigger == Trigger::Completion ? "completion" : "network")
                    << "\",\"mode\":\"" << name(static_cast<Mode>(index)) << "\",\"delay_ms\":" << delay
                    << ",\"samples\":" << count << ",\"median_ms\":"
                    << (data[(count-1)/2] + data[count/2])/2 << ",\"p95_ms\":"
                    << data[static_cast<std::size_t>(std::ceil(.95*count))-1] << '}';
        }
      }
    }
    std::cout << "]}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
