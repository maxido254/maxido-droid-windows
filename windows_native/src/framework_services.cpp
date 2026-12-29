#include "atl/framework_services.h"

#include <memory>
#include <cstring>
#include <utility>

namespace atl::android {
namespace {

class PackageInfoService final : public binder::Service {
 public:
  explicit PackageInfoService(apk::ApkSummary package) : package_(std::move(package)) {}
  std::string descriptor() const override { return "atl.framework.PackageInfo"; }
  void transact(const binder::Transaction& request, binder::Parcel& reply) override {
    if (request.code != framework_txn::kGetPackageInfo || !request.data.exhausted()) {
      throw binder::BinderError("invalid package-info transaction");
    }
    reply.write_i32(0);
    reply.write_string(package_.package_name);
    reply.write_string(package_.application_label);
    reply.write_string(package_.version_name);
    reply.write_u32(package_.version_code.value_or(0));
    reply.write_u32(package_.min_sdk.value_or(0));
    reply.write_u32(package_.target_sdk.value_or(0));
    reply.write_u32(static_cast<std::uint32_t>(package_.permissions.size()));
    for (const auto& permission : package_.permissions) reply.write_string(permission);
  }
 private:
  apk::ApkSummary package_;
};

class PermissionInfoService final : public binder::Service {
 public:
  PermissionInfoService(std::string package, PermissionService& permissions)
      : package_(std::move(package)), permissions_(permissions) {}
  std::string descriptor() const override { return "atl.framework.PermissionManager"; }
  void transact(const binder::Transaction& request, binder::Parcel& reply) override {
    if (request.code != framework_txn::kCheckPermission) throw binder::BinderError("unknown permission transaction");
    auto data = request.data;
    const auto permission = data.read_string();
    if (!data.exhausted()) throw binder::BinderError("trailing permission transaction data");
    reply.write_i32(0);
    reply.write_u32(permissions_.is_granted(package_, permission) ? 1U : 0U);
  }
 private:
  std::string package_;
  PermissionService& permissions_;
};

class ClockService final : public binder::Service {
 public:
  std::string descriptor() const override { return "atl.framework.SystemClock"; }
  void transact(const binder::Transaction& request, binder::Parcel& reply) override {
    if (request.code != framework_txn::kReadClock || !request.data.exhausted()) {
      throw binder::BinderError("invalid clock transaction");
    }
    reply.write_i32(0);
    reply.write_u64(SystemClock::elapsed_realtime_nanos());
    reply.write_u64(SystemClock::wall_time_millis());
  }
};

class ConnectivityService final : public binder::Service {
 public:
  ConnectivityService(std::string package, PermissionService& permissions)
      : package_(std::move(package)), permissions_(permissions) {}
  std::string descriptor() const override { return "atl.framework.Connectivity"; }
  void transact(const binder::Transaction& request, binder::Parcel& reply) override {
    if (request.code != framework_txn::kGetConnectivity || !request.data.exhausted()) {
      throw binder::BinderError("invalid connectivity transaction");
    }
    reply.write_i32(0);
    reply.write_u32(permissions_.is_granted(package_, "android.permission.INTERNET") ? 1U : 0U);
    reply.write_u32(permissions_.is_granted(package_, "android.permission.ACCESS_NETWORK_STATE") ? 1U : 0U);
  }
 private:
  std::string package_;
  PermissionService& permissions_;
};

class InputService final : public binder::Service {
 public:
  explicit InputService(input::EventQueue& events) : events_(events) {}
  std::string descriptor() const override { return "atl.framework.InputQueue"; }
  void transact(const binder::Transaction& request, binder::Parcel& reply) override {
    if (request.code != framework_txn::kPollInput || !request.data.exhausted()) {
      throw binder::BinderError("invalid input transaction");
    }
    input::Event event;
    reply.write_i32(0);
    if (!events_.try_pop(event)) { reply.write_u32(0); return; }
    reply.write_u32(1);
    reply.write_u32(static_cast<std::uint32_t>(event.action));
    reply.write_u32(static_cast<std::uint32_t>(event.source));
    reply.write_i32(event.android_keycode);
    reply.write_u32(event.pointer_id);
    // Parcel v1 has no float primitive; preserve IEEE-754 bits explicitly.
    std::uint32_t x = 0, y = 0;
    static_assert(sizeof(x) == sizeof(event.x));
    std::memcpy(&x, &event.x, sizeof(x));
    std::memcpy(&y, &event.y, sizeof(y));
    reply.write_u32(x); reply.write_u32(y); reply.write_u32(event.meta_state);
  }
 private:
  input::EventQueue& events_;
};

class AudioService final : public binder::Service {
 public:
  AudioService(AudioOutputQueue& output, AudioInputQueue& input) : output_(output), input_(input) {}
  std::string descriptor() const override { return "atl.framework.AudioQueue"; }
  void transact(const binder::Transaction& request, binder::Parcel& reply) override {
    if (request.code != framework_txn::kGetAudioQueueState || !request.data.exhausted()) {
      throw binder::BinderError("invalid audio transaction");
    }
    reply.write_i32(0);
    reply.write_u64(output_.queued_bytes());
    reply.write_u64(input_.queued_bytes());
  }
 private:
  AudioOutputQueue& output_;
  AudioInputQueue& input_;
};

}  // namespace

HostFrameworkServices::HostFrameworkServices(binder::ServiceManager& manager,
    const apk::ApkSummary& package, PermissionService& permissions,
    input::EventQueue& input_events, AudioOutputQueue& audio_output,
    AudioInputQueue& audio_input) {
  if (!AppSandbox::valid_package_name(package.package_name)) {
    throw ServiceError("cannot register framework services for invalid package identity");
  }
  manager.add_service("package", std::make_shared<PackageInfoService>(package));
  manager.add_service("permission", std::make_shared<PermissionInfoService>(package.package_name, permissions));
  manager.add_service("clock", std::make_shared<ClockService>());
  manager.add_service("connectivity", std::make_shared<ConnectivityService>(package.package_name, permissions));
  manager.add_service("input", std::make_shared<InputService>(input_events));
  manager.add_service("audio", std::make_shared<AudioService>(audio_output, audio_input));
}

}  // namespace atl::android
