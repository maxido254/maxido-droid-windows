#include "atl/art_bridge_contract.h"

namespace atl::runtime {

bool validate_art_bridge(const AtlArtBridgeV1* bridge, const char** reason) noexcept {
  if (reason != nullptr) *reason = nullptr;
  if (bridge == nullptr) {
    if (reason != nullptr) *reason = "ART bridge returned a null API table";
    return false;
  }
  if (bridge->abi_version != ATL_ART_BRIDGE_ABI_VERSION) {
    if (reason != nullptr) *reason = "ART bridge ABI version mismatch";
    return false;
  }
  if (bridge->struct_size < sizeof(AtlArtBridgeV1)) {
    if (reason != nullptr) *reason = "ART bridge API table is smaller than version 1";
    return false;
  }
  if (bridge->initialize == nullptr || bridge->start_app == nullptr ||
      bridge->stop_app == nullptr || bridge->shutdown == nullptr) {
    if (reason != nullptr) *reason = "ART bridge is missing a required lifecycle function";
    return false;
  }
  return true;
}

}  // namespace atl::runtime
