#include "atl/android_services.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char* message) {
  if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
template <typename F> void require_throws(F&& fn, const char* message) {
  bool threw = false;
  try { fn(); } catch (const atl::android::ServiceError&) { threw = true; }
  require(threw, message);
}
}

int main() {
  const auto root = std::filesystem::temp_directory_path() / "atl-service-tests";
  std::error_code ec;
  std::filesystem::remove_all(root, ec);

  require(atl::android::AppSandbox::valid_package_name("com.example.demo"), "valid package name accepted");
  require(!atl::android::AppSandbox::valid_package_name("../escape"), "traversal package rejected");
  require(!atl::android::AppSandbox::valid_package_name("com..example"), "empty package segment rejected");
  atl::android::AppSandbox sandbox(root, "com.example.demo");
  const std::vector<std::uint8_t> payload{0, 1, 2, 3, 255};
  sandbox.write_file("files/sample.bin", payload);
  require(sandbox.read_file("files/sample.bin") == payload, "private file write/read roundtrip");
  require(sandbox.remove_file("files/sample.bin"), "private file removal");
  require_throws([&] { (void)sandbox.resolve("../outside.txt"); }, "path traversal rejected");
  require_throws([&] { (void)sandbox.resolve("C:\\Windows\\win.ini"); }, "drive-rooted path rejected");
  require_throws([&] { sandbox.write_file("", payload); }, "empty write target rejected");

  atl::android::PermissionService permissions;
  permissions.register_manifest_permissions("com.example.demo", {
      "android.permission.INTERNET", "android.permission.CAMERA"});
  require(permissions.is_granted("com.example.demo", "android.permission.INTERNET"), "declared normal permission auto-granted at install");
  require(!permissions.is_granted("com.example.demo", "android.permission.CAMERA"), "dangerous permission denied by default");
  require(!permissions.grant("com.example.demo", "android.permission.RECORD_AUDIO"), "undeclared permission cannot be granted");
  require(permissions.grant("com.example.demo", "android.permission.CAMERA"), "declared permission can be granted");
  require(permissions.is_granted("com.example.demo", "android.permission.CAMERA"), "granted permission observable");
  require(permissions.revoke("com.example.demo", "android.permission.CAMERA"), "permission revoke succeeds");
  require(!permissions.is_granted("com.example.demo", "android.permission.CAMERA"), "revoked permission denied");

  const auto wall_before = atl::android::SystemClock::wall_time_millis();
  const auto elapsed_before = atl::android::SystemClock::elapsed_realtime_nanos();
  require(wall_before > 0 && elapsed_before > 0, "system clock services return positive timestamps");

  atl::android::AppLifecycle lifecycle;
  require(lifecycle.state() == atl::android::LifecycleState::stopped, "initial lifecycle state");
  lifecycle.start(); lifecycle.resume(); lifecycle.pause(); lifecycle.resume(); lifecycle.pause(); lifecycle.stop();
  require(lifecycle.state() == atl::android::LifecycleState::destroyed, "valid lifecycle transition sequence");
  require_throws([&] { lifecycle.resume(); }, "invalid lifecycle transition rejected");

  std::filesystem::remove_all(root, ec);
  std::puts("PASS: app sandbox, permission gate, system clocks and lifecycle transitions");
  return 0;
}
