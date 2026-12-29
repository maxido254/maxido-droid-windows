#include "atl/art_host_services.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <WinSock2.h>
#include <WS2tcpip.h>
using TestSocket = SOCKET;
constexpr TestSocket kInvalidTestSocket = INVALID_SOCKET;
static void close_test_socket(TestSocket value) { if (value != kInvalidTestSocket) closesocket(value); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using TestSocket = int;
constexpr TestSocket kInvalidTestSocket = -1;
static void close_test_socket(TestSocket value) { if (value != kInvalidTestSocket) ::close(value); }
#endif

namespace {
void require(bool condition, const char* message) {
  if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

bool receive_exact(TestSocket socket, char* output, std::size_t length) {
  std::size_t offset = 0;
  while (offset < length) {
#ifdef _WIN32
    const int count = ::recv(socket, output + offset, static_cast<int>(length - offset), 0);
    if (count <= 0) return false;
#else
    const auto count = ::recv(socket, output + offset, length - offset, 0);
    if (count <= 0) return false;
#endif
    offset += static_cast<std::size_t>(count);
  }
  return true;
}

bool send_exact(TestSocket socket, const char* input, std::size_t length) {
  std::size_t offset = 0;
  while (offset < length) {
#ifdef _WIN32
    const int count = ::send(socket, input + offset, static_cast<int>(length - offset), 0);
    if (count <= 0) return false;
#else
    const auto count = ::send(socket, input + offset, length - offset, MSG_NOSIGNAL);
    if (count <= 0) return false;
#endif
    offset += static_cast<std::size_t>(count);
  }
  return true;
}
}  // namespace

int main() {
#ifdef _WIN32
  WSADATA startup{};
  require(WSAStartup(MAKEWORD(2, 2), &startup) == 0, "test Winsock startup");
#endif
  TestSocket listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  require(listener != kInvalidTestSocket, "create loopback listener");
  int reuse = 1;
  (void)setsockopt(listener, SOL_SOCKET, SO_REUSEADDR,
#ifdef _WIN32
      reinterpret_cast<const char*>(&reuse), sizeof(reuse)
#else
      &reuse, sizeof(reuse)
#endif
  );
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0;
  require(::bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0,
          "bind loopback listener");
#ifdef _WIN32
  int address_size = sizeof(address);
#else
  socklen_t address_size = sizeof(address);
#endif
  require(getsockname(listener, reinterpret_cast<sockaddr*>(&address), &address_size) == 0,
          "get ephemeral loopback port");
  require(::listen(listener, 1) == 0, "listen on loopback socket");

  std::atomic<bool> server_ok{false};
  std::thread server([&] {
    sockaddr_in peer{};
#ifdef _WIN32
    int peer_size = sizeof(peer);
#else
    socklen_t peer_size = sizeof(peer);
#endif
    const TestSocket accepted = ::accept(listener, reinterpret_cast<sockaddr*>(&peer), &peer_size);
    if (accepted == kInvalidTestSocket) return;
    char request[4]{};
    const bool got_request = receive_exact(accepted, request, sizeof(request));
    const bool request_matches = std::memcmp(request, "ping", sizeof(request)) == 0;
    const bool sent_response = got_request && request_matches && send_exact(accepted, "pong", 4);
    server_ok.store(sent_response, std::memory_order_release);
    close_test_socket(accepted);
  });

  bool client_ok = false;
  const auto sandbox_root = std::filesystem::temp_directory_path() / "atl-network-host-test";
  std::error_code filesystem_error;
  std::filesystem::remove_all(sandbox_root, filesystem_error);
  {
    atl::android::AppSandbox sandbox(sandbox_root, "com.example.network");
    atl::android::PermissionService permissions;
    permissions.register_manifest_permissions("com.example.network", {"android.permission.CAMERA"});
    atl::input::EventQueue input_events;
    atl::android::NetworkService network;
    atl::android::ApkAssetService assets(sandbox_root / "fixture.apk", "com.example.network");
    atl::runtime::ArtHostServices host("com.example.network", sandbox, permissions, input_events, network, assets);
    const auto* api = host.api();
    std::uint64_t id = 0;
    require(api->tcp_connect(api->context, "com.example.network", "127.0.0.1",
              ntohs(address.sin_port), 3000, 3000, &id) == ATL_ART_HOST_PERMISSION_DENIED && id == 0,
            "network callback denies undelegated INTERNET permission");
    permissions.register_manifest_permissions("com.example.network", {"android.permission.INTERNET"});
    require(permissions.is_granted("com.example.network", "android.permission.INTERNET"),
            "declared normal INTERNET permission is auto-granted at install");
    try {
      const auto connected = api->tcp_connect(api->context, "com.example.network", "127.0.0.1",
          ntohs(address.sin_port), 3000, 3000, &id);
      const std::array<std::uint8_t, 4> request{'p', 'i', 'n', 'g'};
      std::uint64_t sent = 0;
      const bool connected_ok = connected == ATL_ART_HOST_OK && id != 0;
      const bool revoked = permissions.revoke("com.example.network", "android.permission.INTERNET");
      const auto denied_send = api->tcp_send(api->context, "com.example.network", id,
          request.data(), request.size(), &sent);
      const bool send_blocked = denied_send == ATL_ART_HOST_PERMISSION_DENIED && sent == 0;
      std::uint64_t oversized_read = 0;
      const auto oversized_status = api->tcp_receive(api->context, "com.example.network", id,
          nullptr, 16ULL * 1024ULL * 1024ULL + 1ULL, &oversized_read);
      const bool oversized_rejected = oversized_status == ATL_ART_HOST_INVALID_ARGUMENT;
      permissions.register_manifest_permissions("com.example.network", {"android.permission.INTERNET"});
      sent = 0;
      const auto send_status = api->tcp_send(api->context, "com.example.network", id,
          request.data(), request.size(), &sent);
      std::array<std::uint8_t, 4> response{};
      std::uint64_t received = 0;
      const auto receive_status = api->tcp_receive(api->context, "com.example.network", id,
          response.data(), response.size(), &received);
      (void)permissions.revoke("com.example.network", "android.permission.INTERNET");
      const auto close_status = api->tcp_close(api->context, "com.example.network", id);
      client_ok = connected_ok && revoked && send_blocked && oversized_rejected &&
          send_status == ATL_ART_HOST_OK && sent == 4 &&
          receive_status == ATL_ART_HOST_OK && received == 4 &&
          std::memcmp(response.data(), "pong", 4) == 0 && close_status == ATL_ART_HOST_OK &&
          network.open_socket_count() == 0;
    } catch (const std::exception& error) {
      std::fprintf(stderr, "ART host network callback error: %s\n", error.what());
    }
  }
  std::filesystem::remove_all(sandbox_root, filesystem_error);
  server.join();
  close_test_socket(listener);
#ifdef _WIN32
  WSACleanup();
#endif
  require(server_ok.load(std::memory_order_acquire), "loopback server received ping and sent pong");
  require(client_ok, "NetworkService TCP connect/send/receive/close round trip");
  std::puts("PASS: ART C ABI TCP callbacks, INTERNET permission gate, loopback send/receive and close");
  return 0;
}
