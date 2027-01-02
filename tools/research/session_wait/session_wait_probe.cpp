// CPU-only loopback probe of socket polling and worker completion notification.
#include "pepepow/stratum_socket_io.hpp"
#include "pepepow/search_completion.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace pepepow::socket_io;

namespace {
struct Loopback {
  Socket listener = invalid_socket, reader = invalid_socket, peer = invalid_socket;
  Loopback() {
#ifdef _WIN32
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("WSAStartup failed");
#endif
    try {
      listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      if (listener == invalid_socket) throw std::runtime_error("socket failed");
      sockaddr_in address{};
      address.sin_family = AF_INET;
      address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      address.sin_port = 0;
      if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) || listen(listener, 1))
        throw std::runtime_error("loopback listen failed");
#ifdef _WIN32
      int size = sizeof(address);
#else
      socklen_t size = sizeof(address);
#endif
      if (getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size))
        throw std::runtime_error("getsockname failed");
      reader = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      if (reader == invalid_socket || connect(reader, reinterpret_cast<sockaddr*>(&address), sizeof(address)))
        throw std::runtime_error("loopback connect failed");
      peer = accept(listener, nullptr, nullptr);
      if (peer == invalid_socket) throw std::runtime_error("accept failed");
    } catch (...) {
      close_all();
      throw;
    }
  }
  void close_all() {
    close_socket(peer);
    close_socket(reader);
    close_socket(listener);
#ifdef _WIN32
    WSACleanup();
#endif
  }
  ~Loopback() { close_all(); }
};

double sample(Socket socket, int delay_ms, bool notify) {
  pepepow::SearchCompletion completion;
  Clock::time_point finished_at;
  std::thread worker([&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
    finished_at = Clock::now();
    completion.finish();
  });
  bool failed = false;
  while (!completion.finished()) {
    if (notify) {
      if (socket_ready(socket, 0) != Readiness::Timeout) { failed = true; break; }
      completion.wait_for(std::chrono::milliseconds(1));
    } else {
      if (socket_ready(socket, 1) != Readiness::Timeout) { failed = true; break; }
    }
  }
  const auto observed_at = Clock::now();
  worker.join();
  if (failed) throw std::runtime_error("unexpected loopback socket readiness");
  return std::chrono::duration<double, std::milli>(observed_at - finished_at).count();
}

void report(int delay, bool notify, std::vector<double> values) {
  std::sort(values.begin(), values.end());
  const auto n = values.size();
  const double median = (values[(n - 1) / 2] + values[n / 2]) / 2;
  const auto p95 = values[static_cast<std::size_t>(std::ceil(0.95 * n)) - 1];
  std::cout << "{\"delay_ms\":" << delay << ",\"mode\":\""
            << (notify ? "completion_notification" : "socket_poll") << "\",\"samples\":" << n
            << ",\"median_observation_delay_ms\":" << median << ",\"p95_observation_delay_ms\":" << p95 << "}";
}
}  // namespace

int main() {
  try {
    Loopback loopback;
    std::cout << "{\"scope\":\"CPU-only synthetic worker, idle localhost socket\",\"groups\":[";
    bool first = true;
    for (const int delay : {5, 25, 100}) {
      std::vector<double> poll, notify;
      for (int i = 0; i < 12; ++i) {
        // Reverse order on alternate iterations to reduce order effects.
        if (i % 2 == 0) {
          poll.push_back(sample(loopback.reader, delay, false));
          notify.push_back(sample(loopback.reader, delay, true));
        } else {
          notify.push_back(sample(loopback.reader, delay, true));
          poll.push_back(sample(loopback.reader, delay, false));
        }
      }
      if (!first) std::cout << ',';
      first = false;
      report(delay, false, poll);
      std::cout << ',';
      report(delay, true, notify);
    }
    std::cout << "]}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
