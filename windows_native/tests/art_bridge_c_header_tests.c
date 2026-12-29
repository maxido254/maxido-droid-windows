#include "atl/art_bridge_contract.h"

int main(void) {
  AtlArtHostApiV1 host = {0};
  AtlArtBridgeV1 bridge = {0};
  AtlArtLaunchRequestV1 request = {0};
  AtlArtGraphicsApiV1 graphics = {0};
  host.abi_version = ATL_ART_BRIDGE_ABI_VERSION;
  bridge.abi_version = ATL_ART_BRIDGE_ABI_VERSION;
  request.struct_size = (uint32_t)sizeof(request);
  host.tcp_connect = 0;
  host.tcp_send = 0;
  host.tcp_receive = 0;
  host.tcp_close = 0;
  host.read_asset = 0;
  host.graphics = &graphics;
  graphics.abi_version = ATL_ART_BRIDGE_ABI_VERSION;
  host.wall_time_millis = 0;
  host.notify_lifecycle = 0;
  return (host.abi_version == bridge.abi_version && request.struct_size != 0 &&
          ATL_ART_INPUT_TOUCH == 2 && ATL_ART_HOST_BUFFER_TOO_SMALL == -2 && ATL_ART_HOST_PERMISSION_DENIED == -4 &&
          graphics.abi_version == ATL_ART_BRIDGE_ABI_VERSION) ? 0 : 1;
}
