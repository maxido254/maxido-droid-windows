#pragma once

#include "atl/art_bridge_contract.h"

#include <filesystem>
#include <stdexcept>
#include <string>

namespace atl::runtime {

class RuntimeLoadError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Loads an ART implementation supplied as a native Windows DLL (or a shared
// object on non-Windows hosts for integration testing). The host contract is
// real; this repository does not ship the ART implementation DLL itself.
class ArtRuntimeHost final {
 public:
  ArtRuntimeHost() = default;
  ~ArtRuntimeHost();
  ArtRuntimeHost(const ArtRuntimeHost&) = delete;
  ArtRuntimeHost& operator=(const ArtRuntimeHost&) = delete;
  ArtRuntimeHost(ArtRuntimeHost&&) noexcept;
  ArtRuntimeHost& operator=(ArtRuntimeHost&&) noexcept;

  void load(const std::filesystem::path& runtime_module,
            const AtlArtHostApiV1& host_api,
            const std::filesystem::path& runtime_root);
  void start_app(const AtlArtLaunchRequestV1& request);
  void stop_app(const std::string& package_name);
  void shutdown() noexcept;

  [[nodiscard]] bool loaded() const noexcept;
  [[nodiscard]] const std::filesystem::path& module_path() const noexcept;

 private:
  struct Impl;
  Impl* impl_ = nullptr;
};

}  // namespace atl::runtime
