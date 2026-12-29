#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace atl::android {

class NetworkError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Basic synchronous TCP/DNS service for one host process. It does not yet
// implement UDP, TLS, Android NetworkCapabilities, VPN routing or async IO.
class NetworkService final {
 public:
  using SocketId = std::uint64_t;

  NetworkService();
  ~NetworkService();
  NetworkService(const NetworkService&) = delete;
  NetworkService& operator=(const NetworkService&) = delete;
  NetworkService(NetworkService&&) noexcept;
  NetworkService& operator=(NetworkService&&) noexcept;

  [[nodiscard]] SocketId connect_tcp(std::string_view host, std::uint16_t port,
                                     std::uint32_t connect_timeout_ms = 10000,
                                     std::uint32_t io_timeout_ms = 15000);
  [[nodiscard]] std::size_t send(SocketId socket, std::span<const std::uint8_t> bytes);
  [[nodiscard]] std::vector<std::uint8_t> receive(SocketId socket, std::size_t max_bytes);
  [[nodiscard]] bool close(SocketId socket) noexcept;
  [[nodiscard]] std::size_t open_socket_count() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace atl::android
