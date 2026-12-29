#include "atl/art_bridge_contract.h"
#include "atl/jni_invocation.h"

#include <cstring>

#ifdef _WIN32
#define ATL_EXPORT extern "C" __declspec(dllexport)
#else
#define ATL_EXPORT extern "C" __attribute__((visibility("default")))
#endif
namespace {
int g_initialized=0, g_started=0, g_stopped=0, g_shutdown=0;
AtlArtStatus ATL_ART_CALL init(const AtlArtHostApiV1* api,const char* root,char* error,std::uint64_t cap){
 if(!api||api->abi_version!=ATL_ART_BRIDGE_ABI_VERSION||!root||!*root){ if(error&&cap>0)std::strncpy(error,"bad initialize args",static_cast<std::size_t>(cap-1)); return -1; }
 ++g_initialized;return 0;
}
AtlArtStatus ATL_ART_CALL start(const AtlArtLaunchRequestV1* request,char*,std::uint64_t){if(!request||!request->package_name_utf8||!request->activity_name_utf8)return -2;++g_started;return 0;}
AtlArtStatus ATL_ART_CALL stop(const char* package,char*,std::uint64_t){if(!package)return -3;++g_stopped;return 0;}
void ATL_ART_CALL shutdown(){++g_shutdown;}
const AtlArtBridgeV1 g_api{sizeof(AtlArtBridgeV1),ATL_ART_BRIDGE_ABI_VERSION,init,start,stop,shutdown};
}
ATL_EXPORT const AtlArtBridgeV1* ATL_ART_CALL AtlGetArtBridgeV1(std::uint32_t version){return version==ATL_ART_BRIDGE_ABI_VERSION?&g_api:nullptr;}
ATL_EXPORT int MockArtGetCounts(int* a,int* b,int* c,int* d){if(!a||!b||!c||!d)return -1;*a=g_initialized;*b=g_started;*c=g_stopped;*d=g_shutdown;return 0;}
ATL_EXPORT int ATL_JNI_CALL JNI_CreateJavaVM(void** vm,void** env,void* args){if(!vm||!env||!args)return -1;*vm=reinterpret_cast<void*>(0x1234);*env=reinterpret_cast<void*>(0x5678);return 0;}
ATL_EXPORT int ATL_JNI_CALL JNI_GetCreatedJavaVMs(void** vms,int capacity,int* count){if(!count||capacity<0||(capacity>0&&!vms))return -1;*count=1;if(capacity>0)vms[0]=reinterpret_cast<void*>(0x1234);return 0;}
