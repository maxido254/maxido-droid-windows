#include "atl/binder.h"

#include <iostream>
#include <memory>
#include <stdexcept>

namespace { void require(bool v,const char* m){if(!v)throw std::runtime_error(m);} }
int main(){
 try{
  atl::binder::Parcel parcel(128); parcel.write_u32(0x12345678); parcel.write_i32(-9); parcel.write_string("Android");
  parcel.reset_read(); require(parcel.read_u32()==0x12345678,"u32 parcel roundtrip failed");
  require(parcel.read_i32()==-9,"i32 parcel roundtrip failed");
  require(parcel.read_string()=="Android" && parcel.exhausted(),"string parcel roundtrip failed");
  atl::binder::ServiceManager services; services.add_service("echo",std::make_shared<atl::binder::EchoService>());
  atl::binder::Transaction txn; txn.code=1; txn.caller_id=77; txn.data.write_string("hello binder");
  auto reply=services.transact("echo",txn);
  require(reply.read_i32()==0 && reply.read_string()=="hello binder" && reply.read_u64()==77,"Binder-style transaction failed");
  bool unknown=false;try{(void)services.transact("missing",txn);}catch(const atl::binder::BinderError&){unknown=true;}
  require(unknown,"unknown services must fail");
  atl::binder::Parcel tiny(4); bool limit=false;try{tiny.write_string("too big");}catch(const atl::binder::BinderError&){limit=true;}
  require(limit,"parcel size limit was not enforced");
  std::cout<<"Binder parcel/service broker tests passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
