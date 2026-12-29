#include "atl/network_service.h"

#include <algorithm>
#include <climits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <WinSock2.h>
#include <WS2tcpip.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace atl::android {
namespace {
#ifdef _WIN32
using NativeSocket = SOCKET;
using SocketLength = int;
constexpr NativeSocket kInvalidSocket = INVALID_SOCKET;
void close_native_socket(NativeSocket socket) noexcept { if (socket != kInvalidSocket) closesocket(socket); }
std::string socket_error(const char* operation, int code = WSAGetLastError()) {
  return std::string(operation) + " failed (Winsock error " + std::to_string(code) + ")";
}
#else
using NativeSocket = int;
using SocketLength = socklen_t;
constexpr NativeSocket kInvalidSocket = -1;
void close_native_socket(NativeSocket socket) noexcept { if (socket != kInvalidSocket) ::close(socket); }
std::string socket_error(const char* operation, int code = errno) {
  return std::string(operation) + " failed: " + std::string(std::strerror(code));
}
#endif

bool set_io_timeout(NativeSocket socket, std::uint32_t timeout_ms) {
#ifdef _WIN32
  const DWORD timeout = timeout_ms;
  return setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0 &&
         setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) == 0;
#else
  timeval timeout{};
  timeout.tv_sec = static_cast<time_t>(timeout_ms / 1000U);
  timeout.tv_usec = static_cast<suseconds_t>((timeout_ms % 1000U) * 1000U);
  return setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
         setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0;
#endif
}

bool connect_with_timeout(NativeSocket socket, const sockaddr* address, SocketLength address_length,
                          std::uint32_t timeout_ms) {
#ifdef _WIN32
  u_long nonblocking = 1;
  if (ioctlsocket(socket, FIONBIO, &nonblocking) != 0) return false;
  int result = ::connect(socket, address, static_cast<int>(address_length));
  if (result == SOCKET_ERROR) {
    const int code = WSAGetLastError();
    if (code != WSAEWOULDBLOCK && code != WSAEINPROGRESS) {
      nonblocking = 0; (void)ioctlsocket(socket, FIONBIO, &nonblocking); return false;
    }
    fd_set write_set; FD_ZERO(&write_set); FD_SET(socket, &write_set);
    timeval timeout{}; timeout.tv_sec = timeout_ms / 1000U;
    timeout.tv_usec = static_cast<long>((timeout_ms % 1000U) * 1000U);
    result = select(0, nullptr, &write_set, nullptr, &timeout);
    if (result <= 0) { nonblocking = 0; (void)ioctlsocket(socket, FIONBIO, &nonblocking); return false; }
    int socket_error_code = 0; int error_size = sizeof(socket_error_code);
    if (getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&socket_error_code), &error_size) != 0 ||
        socket_error_code != 0) {
      nonblocking = 0; (void)ioctlsocket(socket, FIONBIO, &nonblocking); return false;
    }
  }
  nonblocking = 0;
  if (ioctlsocket(socket, FIONBIO, &nonblocking) != 0) return false;
  return true;
#else
  const int original_flags = fcntl(socket, F_GETFL, 0);
  if (original_flags < 0 || fcntl(socket, F_SETFL, original_flags | O_NONBLOCK) < 0) return false;
  int result = ::connect(socket, address, address_length);
  if (result != 0 && errno != EINPROGRESS && errno != EWOULDBLOCK) {
    (void)fcntl(socket, F_SETFL, original_flags); return false;
  }
  if (result != 0) {
    fd_set write_set; FD_ZERO(&write_set); FD_SET(socket, &write_set);
    timeval timeout{}; timeout.tv_sec = static_cast<time_t>(timeout_ms / 1000U);
    timeout.tv_usec = static_cast<suseconds_t>((timeout_ms % 1000U) * 1000U);
    result = select(socket + 1, nullptr, &write_set, nullptr, &timeout);
    if (result <= 0) { (void)fcntl(socket, F_SETFL, original_flags); return false; }
    int socket_error_code = 0; socklen_t error_size = sizeof(socket_error_code);
    if (getsockopt(socket, SOL_SOCKET, SO_ERROR, &socket_error_code, &error_size) != 0 || socket_error_code != 0) {
      (void)fcntl(socket, F_SETFL, original_flags); return false;
    }
  }
  if (fcntl(socket, F_SETFL, original_flags) < 0) return false;
  return true;
#endif
}

}  // namespace

struct NetworkService::Impl {
  mutable std::mutex mutex;
  std::map<SocketId, NativeSocket> sockets;
  SocketId next_id = 1;
  bool winsock_started = false;

  Impl() {
#ifdef _WIN32
    WSADATA data{};
    const int status = WSAStartup(MAKEWORD(2, 2), &data);
    if (status != 0) throw NetworkError(socket_error("WSAStartup", status));
    winsock_started = true;
#endif
  }
  ~Impl() {
    for (const auto& [id, socket] : sockets) { (void)id; close_native_socket(socket); }
#ifdef _WIN32
    if (winsock_started) WSACleanup();
#endif
  }
};

NetworkService::NetworkService() : impl_(std::make_unique<Impl>()) {}
NetworkService::~NetworkService() = default;
NetworkService::NetworkService(NetworkService&&) noexcept = default;
NetworkService& NetworkService::operator=(NetworkService&&) noexcept = default;

NetworkService::SocketId NetworkService::connect_tcp(std::string_view host, std::uint16_t port,
                                                      std::uint32_t connect_timeout_ms,
                                                      std::uint32_t io_timeout_ms) {
  if (!impl_) throw NetworkError("network service is not initialized");
  if (host.empty() || host.size() > 253 || port == 0 || connect_timeout_ms == 0 || io_timeout_ms == 0) {
    throw NetworkError("TCP connect requires a hostname, valid port and nonzero timeouts");
  }
  const std::string host_name(host);
  const std::string service = std::to_string(port);
  addrinfo hints{}; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM; hints.ai_protocol = IPPROTO_TCP;
  addrinfo* addresses = nullptr;
  const int resolve_status = getaddrinfo(host_name.c_str(), service.c_str(), &hints, &addresses);
  if (resolve_status != 0) {
#ifdef _WIN32
    throw NetworkError("DNS lookup failed (Winsock error " + std::to_string(resolve_status) + ")");
#else
    throw NetworkError(std::string("DNS lookup failed: ") + gai_strerror(resolve_status));
#endif
  }

  NativeSocket connected = kInvalidSocket;
  for (addrinfo* address = addresses; address != nullptr; address = address->ai_next) {
    NativeSocket candidate = ::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (candidate == kInvalidSocket) continue;
    if (connect_with_timeout(candidate, address->ai_addr,
                             static_cast<SocketLength>(address->ai_addrlen), connect_timeout_ms) &&
        set_io_timeout(candidate, io_timeout_ms)) {
      connected = candidate;
      break;
    }
    close_native_socket(candidate);
  }
  freeaddrinfo(addresses);
  if (connected == kInvalidSocket) throw NetworkError(socket_error("TCP connection"));

  std::lock_guard lock(impl_->mutex);
  SocketId id = impl_->next_id++;
  if (id == 0) id = impl_->next_id++;
  while (impl_->sockets.contains(id)) { id = impl_->next_id++; if (id == 0) id = impl_->next_id++; }
  impl_->sockets.emplace(id, connected);
  return id;
}

std::size_t NetworkService::send(SocketId id, std::span<const std::uint8_t> bytes) {
  if (!impl_) throw NetworkError("network service is not initialized");
  if (bytes.empty()) return 0;
  const auto max_send = static_cast<std::size_t>(INT_MAX);
  const int count = static_cast<int>(std::min(bytes.size(), max_send));
  std::lock_guard lock(impl_->mutex);
  const auto it = impl_->sockets.find(id);
  if (it == impl_->sockets.end()) throw NetworkError("unknown TCP socket identifier");
#ifdef _WIN32
  const int sent = ::send(it->second, reinterpret_cast<const char*>(bytes.data()), count, 0);
  if (sent == SOCKET_ERROR) throw NetworkError(socket_error("TCP send"));
#else
  const auto sent = ::send(it->second, bytes.data(), static_cast<std::size_t>(count), MSG_NOSIGNAL);
  if (sent < 0) throw NetworkError(socket_error("TCP send"));
#endif
  return static_cast<std::size_t>(sent);
}

std::vector<std::uint8_t> NetworkService::receive(SocketId id, std::size_t max_bytes) {
  if (!impl_) throw NetworkError("network service is not initialized");
  if (max_bytes == 0) return {};
  const int count = static_cast<int>(std::min(max_bytes, static_cast<std::size_t>(INT_MAX)));
  std::vector<std::uint8_t> result(static_cast<std::size_t>(count));
  std::lock_guard lock(impl_->mutex);
  const auto it = impl_->sockets.find(id);
  if (it == impl_->sockets.end()) throw NetworkError("unknown TCP socket identifier");
#ifdef _WIN32
  const int received = ::recv(it->second, reinterpret_cast<char*>(result.data()), count, 0);
  if (received == SOCKET_ERROR) throw NetworkError(socket_error("TCP receive"));
#else
  const auto received = ::recv(it->second, result.data(), result.size(), 0);
  if (received < 0) throw NetworkError(socket_error("TCP receive"));
#endif
  result.resize(static_cast<std::size_t>(received));
  return result;
}

bool NetworkService::close(SocketId id) noexcept {
  if (!impl_) return false;
  std::lock_guard lock(impl_->mutex);
  const auto it = impl_->sockets.find(id);
  if (it == impl_->sockets.end()) return false;
  close_native_socket(it->second);
  impl_->sockets.erase(it);
  return true;
}

std::size_t NetworkService::open_socket_count() const noexcept {
  if (!impl_) return 0;
  std::lock_guard lock(impl_->mutex);
  return impl_->sockets.size();
}

}  // namespace atl::android
