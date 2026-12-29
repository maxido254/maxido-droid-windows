#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace atl::binder {

class BinderError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Bounded little-endian parcel used by the Windows host's local Binder-like
// service broker. It preserves the basic transaction model but is not wire- or
// kernel-compatible with Android's /dev/binder protocol.
class Parcel final {
 public:
  explicit Parcel(std::size_t max_size = 4U * 1024U * 1024U) : max_size_(max_size) {}
  [[nodiscard]] static Parcel from_bytes(std::span<const std::uint8_t> bytes, std::size_t max_size = 4U * 1024U * 1024U);
  void write_u32(std::uint32_t value);
  void write_u64(std::uint64_t value);
  void write_i32(std::int32_t value);
  void write_string(const std::string& utf8);
  void write_bytes(std::span<const std::uint8_t> bytes);
  [[nodiscard]] std::uint32_t read_u32();
  [[nodiscard]] std::uint64_t read_u64();
  [[nodiscard]] std::int32_t read_i32();
  [[nodiscard]] std::string read_string();
  [[nodiscard]] std::vector<std::uint8_t> read_bytes();
  [[nodiscard]] bool exhausted() const noexcept { return cursor_ == data_.size(); }
  [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept { return data_; }
  void reset_read() noexcept { cursor_ = 0; }
 private:
  void ensure_write(std::size_t amount);
  void ensure_read(std::size_t amount) const;
  std::size_t max_size_;
  std::size_t cursor_ = 0;
  std::vector<std::uint8_t> data_;
};

struct Transaction {
  std::uint32_t code = 0;
  std::uint32_t flags = 0;
  std::uint64_t caller_id = 0;
  Parcel data;
};

class Service {
 public:
  virtual ~Service() = default;
  [[nodiscard]] virtual std::string descriptor() const = 0;
  virtual void transact(const Transaction& request, Parcel& reply) = 0;
};

class ServiceManager final {
 public:
  void add_service(std::string name, std::shared_ptr<Service> service);
  [[nodiscard]] std::shared_ptr<Service> get_service(const std::string& name) const;
  [[nodiscard]] std::vector<std::string> list_services() const;
  [[nodiscard]] Parcel transact(const std::string& service_name, const Transaction& request) const;
 private:
  mutable std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Service>> services_;
};

// A minimal service usable to validate Binder-style request/reply sequencing.
class EchoService final : public Service {
 public:
  [[nodiscard]] std::string descriptor() const override { return "atl.host.EchoService"; }
  void transact(const Transaction& request, Parcel& reply) override;
};

}  // namespace atl::binder
