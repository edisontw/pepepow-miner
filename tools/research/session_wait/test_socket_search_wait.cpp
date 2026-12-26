#include "pepepow/socket_search_wait.hpp"

#include <chrono>
#include <thread>

using namespace pepepow::socket_io;
using namespace std::chrono_literals;

int main() {
  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data)) return 1;
  const Socket listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int size = sizeof(address);
  if (listener == invalid_socket || bind(listener, reinterpret_cast<sockaddr*>(&address), size) ||
      listen(listener, 1) || getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size)) return 2;
  const Socket reader = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (reader == invalid_socket || connect(reader, reinterpret_cast<sockaddr*>(&address), size)) return 3;
  Socket peer = accept(listener, nullptr, nullptr);
  if (peer == invalid_socket) return 4;
  int status = 0;
  {
    pepepow::SocketSearchWait wait(reader);
    if (!wait.valid() || !wait.begin()) return 5;
    std::jthread finish([&] { std::this_thread::sleep_for(5ms); wait.finish(); });
    const auto deadline = Clock::now() + 2s;
    while (!wait.finished() && Clock::now() < deadline)
      if (wait.wait() == Readiness::Error) { status = 6; break; }
    finish.join();
    if (!wait.finished() || Clock::now() >= deadline || !wait.begin()) status = 7;
    bool sent = false;
    std::jthread network([&] {
      std::this_thread::sleep_for(5ms);
      sent = send(peer, "x", 1, 0) == 1;
    });
    bool ready = false;
    const auto network_deadline = Clock::now() + 2s;
    while (Clock::now() < network_deadline) {
      const auto result = wait.wait();
      if (result == Readiness::Error) { status = 8; break; }
      if (result == Readiness::Ready) { ready = true; break; }
    }
    network.join();
    char byte = 0;
    if (!sent || !ready || recv(reader, &byte, 1, 0) != 1 || byte != 'x') status = 9;
    // Session code may consume a frame before the next event wait.
    if (send(peer, "y", 1, 0) != 1) status = 10;
    const auto drain_deadline = Clock::now() + 2s;
    while (socket_ready(reader, 0) == Readiness::Timeout && Clock::now() < drain_deadline)
      std::this_thread::sleep_for(1ms);
    if (socket_ready(reader, 0) != Readiness::Ready || recv(reader, &byte, 1, 0) != 1 || byte != 'y')
      status = 11;
    for (int i = 0; i < 3; ++i)
      if (wait.wait() != Readiness::Timeout) status = 12;
    // A graceful peer close must wake the waiter and remain observable.
    close_socket(peer);
    peer = invalid_socket;
    Readiness closed = Readiness::Timeout;
    const auto close_deadline = Clock::now() + 2s;
    while (closed == Readiness::Timeout && Clock::now() < close_deadline) closed = wait.wait();
    if (closed != Readiness::Ready || recv(reader, &byte, 1, 0) != 0) status = 13;
  }
  close_socket(peer);
  close_socket(reader);
  close_socket(listener);
  WSACleanup();
  return status;
}
