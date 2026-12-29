#include "atl/binder.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace atl::binder {

Parcel Parcel::from_bytes(std::span<const std::uint8_t> bytes, std::size_t max_size) {
  if (bytes.size() > max_size) throw BinderError("incoming parcel exceeds configured size limit");
  Parcel p(max_size); p.data_.assign(bytes.begin(), bytes.end()); return p;
}

void Parcel::ensure_write(std::size_t amount) {
  if (amount > max_size_ || data_.size() > max_size_ - amount) throw BinderError("parcel exceeds configured size limit");
}
void Parcel::ensure_read(std::size_t amount) const {
  if (cursor_ > data_.size() || amount > data_.size() - cursor_) throw BinderError("parcel read exceeds available data");
}
void Parcel::write_u32(std::uint32_t v) {
  ensure_write(4);
  for (unsigned i = 0; i < 4; ++i) data_.push_back(static_cast<std::uint8_t>(v >> (i * 8)));
}
void Parcel::write_u64(std::uint64_t v) {
  ensure_write(8);
  for (unsigned i = 0; i < 8; ++i) data_.push_back(static_cast<std::uint8_t>(v >> (i * 8)));
}
void Parcel::write_i32(std::int32_t v) { write_u32(static_cast<std::uint32_t>(v)); }
void Parcel::write_string(const std::string& s) {
  if (s.size() > std::numeric_limits<std::uint32_t>::max()) throw BinderError("parcel string is too large");
  write_u32(static_cast<std::uint32_t>(s.size()));
  ensure_write(s.size());
  data_.insert(data_.end(), s.begin(), s.end());
}
void Parcel::write_bytes(std::span<const std::uint8_t> b) {
  if (b.size() > std::numeric_limits<std::uint32_t>::max()) throw BinderError("parcel byte array is too large");
  write_u32(static_cast<std::uint32_t>(b.size()));
  ensure_write(b.size());
  data_.insert(data_.end(), b.begin(), b.end());
}
std::uint32_t Parcel::read_u32() {
  ensure_read(4); std::uint32_t v = 0;
  for (unsigned i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(data_[cursor_++]) << (i * 8);
  return v;
}
std::uint64_t Parcel::read_u64() {
  ensure_read(8); std::uint64_t v = 0;
  for (unsigned i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(data_[cursor_++]) << (i * 8);
  return v;
}
std::int32_t Parcel::read_i32() { return static_cast<std::int32_t>(read_u32()); }
std::string Parcel::read_string() {
  const auto n = read_u32(); ensure_read(n);
  std::string s(reinterpret_cast<const char*>(data_.data() + cursor_), n); cursor_ += n; return s;
}
std::vector<std::uint8_t> Parcel::read_bytes() {
  const auto n = read_u32(); ensure_read(n);
  std::vector<std::uint8_t> out(data_.begin() + static_cast<std::ptrdiff_t>(cursor_),
                                data_.begin() + static_cast<std::ptrdiff_t>(cursor_ + n));
  cursor_ += n; return out;
}

void ServiceManager::add_service(std::string name, std::shared_ptr<Service> service) {
  if (name.empty() || !service) throw BinderError("service name and implementation are required");
  std::lock_guard lock(mutex_);
  if (!services_.emplace(std::move(name), std::move(service)).second) throw BinderError("service is already registered");
}
std::shared_ptr<Service> ServiceManager::get_service(const std::string& name) const {
  std::lock_guard lock(mutex_);
  const auto it = services_.find(name);
  return it == services_.end() ? nullptr : it->second;
}
std::vector<std::string> ServiceManager::list_services() const {
  std::lock_guard lock(mutex_);
  std::vector<std::string> result; result.reserve(services_.size());
  for (const auto& [name, unused] : services_) { (void)unused; result.push_back(name); }
  return result;
}
Parcel ServiceManager::transact(const std::string& name, const Transaction& request) const {
  const auto service = get_service(name);
  if (!service) throw BinderError("Binder service is not registered: " + name);
  Parcel reply;
  service->transact(request, reply);
  return reply;
}
void EchoService::transact(const Transaction& request, Parcel& reply) {
  if (request.code != 1) throw BinderError("unknown EchoService transaction code");
  auto input = request.data; // bounded copy gives the service its own read cursor.
  const auto message = input.read_string();
  if (!input.exhausted()) throw BinderError("unexpected trailing data in EchoService request");
  reply.write_i32(0);
  reply.write_string(message);
  reply.write_u64(request.caller_id);
}

}  // namespace atl::binder
