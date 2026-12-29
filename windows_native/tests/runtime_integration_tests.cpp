#include "atl/runtime_loader.h"
#include "atl/jni_invocation.h"

#include <cstring>
#include <iostream>
#include <stdexcept>

namespace { void require(bool v,const char* m){if(!v)throw std::runtime_error(m);} }
int main(int argc,char** argv){
 try{
  if(argc!=2)throw std::runtime_error("mock runtime module path required");
  AtlArtHostApiV1 host{}; host.struct_size=sizeof(host); host.abi_version=ATL_ART_BRIDGE_ABI_VERSION;
  atl::runtime::ArtRuntimeHost runtime;
  runtime.load(argv[1],host,"runtime-root");
  require(runtime.loaded(),"mock ART bridge did not load");
  atl::jni::JniInvocation jni; jni.load(argv[1]);
  require(jni.loaded(),"JNI Invocation API exports were not resolved from the ART module");
  AtlArtLaunchRequestV1 request{}; request.struct_size=sizeof(request); request.apk_path_utf8="demo.apk";
  request.package_name_utf8="org.example.demo"; request.activity_name_utf8="org.example.demo.MainActivity";
  request.app_data_directory_utf8="data/org.example.demo"; request.target_sdk=35;
  runtime.start_app(request);
  atl::jni::JavaVM* vms[1]{}; atl::jni::JSize count=0;
  require(jni.get_created_vms(vms,1,&count)==atl::jni::JNI_OK&&count==1&&vms[0]!=nullptr,
          "runtime launch must expose a JavaVM through JNI_GetCreatedJavaVMs");
  runtime.stop_app("org.example.demo");
  runtime.shutdown();
  atl::jni::JavaVM* vm=nullptr; atl::jni::JNIEnv* env=nullptr;
  atl::jni::JavaVMInitArgs args{}; args.version=atl::jni::JNI_VERSION_1_8; args.option_count=0;
  require(jni.create_vm(&vm,&env,args)==atl::jni::JNI_OK,"JNI_CreateJavaVM mock call failed");
  require(vm==reinterpret_cast<void*>(0x1234)&&env==reinterpret_cast<void*>(0x5678),"JNI pointers not returned");
  std::cout<<"ART bridge dynamic loading and JNI Invocation API tests passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
