#include "atl/art_bridge_contract.h"

#include <cstdio>
#include <cstdlib>

namespace {
AtlArtStatus ATL_ART_CALL initialize(const AtlArtHostApiV1*, const char*, char*, uint64_t) { return 0; }
AtlArtStatus ATL_ART_CALL start_app(const AtlArtLaunchRequestV1*, char*, uint64_t) { return 0; }
AtlArtStatus ATL_ART_CALL stop_app(const char*, char*, uint64_t) { return 0; }
void ATL_ART_CALL shutdown(void) {}
void require(bool condition, const char* message) {
  if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
}

int main() {
  const char* reason = nullptr;
  require(!atl::runtime::validate_art_bridge(nullptr, &reason) && reason != nullptr,
          "null bridge rejected with reason");
  AtlArtBridgeV1 api{sizeof(AtlArtBridgeV1), ATL_ART_BRIDGE_ABI_VERSION,
                     initialize, start_app, stop_app, shutdown};
  require(atl::runtime::validate_art_bridge(&api, &reason), "complete v1 ART bridge accepted");
  api.abi_version++;
  require(!atl::runtime::validate_art_bridge(&api, &reason), "incompatible bridge ABI rejected");
  api.abi_version = ATL_ART_BRIDGE_ABI_VERSION;
  api.start_app = nullptr;
  require(!atl::runtime::validate_art_bridge(&api, &reason), "missing launch entry point rejected");
  std::puts("PASS: versioned ART bridge ABI contract validation");
  return 0;
}
