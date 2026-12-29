#include "atl/elf_loader.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void put16(std::vector<std::uint8_t>& b, std::size_t o, std::uint16_t v) { b[o]=v&255; b[o+1]=(v>>8)&255; }
void put32(std::vector<std::uint8_t>& b, std::size_t o, std::uint32_t v) { for (unsigned i=0;i<4;++i)b[o+i]=(v>>(8*i))&255; }
void put64(std::vector<std::uint8_t>& b, std::size_t o, std::uint64_t v) { for (unsigned i=0;i<8;++i)b[o+i]=(v>>(8*i))&255; }
std::vector<std::uint8_t> make_arm64_elf() {
  std::vector<std::uint8_t> b(0x600, 0);
  b[0]=0x7f;b[1]='E';b[2]='L';b[3]='F';b[4]=2;b[5]=1;b[6]=1;
  put16(b,16,3); put16(b,18,183); put32(b,20,1); put64(b,24,0x1100); put64(b,32,64);
  put16(b,52,64); put16(b,54,56); put16(b,56,2);
  // PT_LOAD maps the entire file at guest VA 0x1000.
  put32(b,64,1); put32(b,68,7); put64(b,72,0); put64(b,80,0x1000); put64(b,96,b.size()); put64(b,104,0x700); put64(b,112,0x1000);
  // PT_DYNAMIC.
  put32(b,120,2); put64(b,128,0x200); put64(b,136,0x1200); put64(b,152,0x200); put64(b,160,0x200); put64(b,168,8);
  std::size_t d=0x200;
  auto dyn=[&](std::int64_t tag,std::uint64_t val){put64(b,d,static_cast<std::uint64_t>(tag));put64(b,d+8,val);d+=16;};
  dyn(5,0x1400); dyn(10,0x80); dyn(6,0x1480); dyn(11,24); dyn(7,0x1500); dyn(8,48); dyn(9,24); dyn(1,1); dyn(14,15); dyn(0,0);
  const std::string strings("\0libandroid.so\0libhost.so\0host_symbol\0", 38);
  std::copy(strings.begin(), strings.end(), b.begin()+0x400);
  // dynsym[1]: undefined global host_symbol.
  put32(b,0x498,26); b[0x49c]=0x10; put16(b,0x49e,0); put64(b,0x4a0,0); put64(b,0x4a8,0);
  // Rela[0]: R_AARCH64_GLOB_DAT host_symbol into VA 0x1600.
  put64(b,0x500,0x1600); put64(b,0x508,(1ULL<<32)|1025); put64(b,0x510,0);
  // Rela[1]: R_AARCH64_RELATIVE at VA 0x1608.
  put64(b,0x518,0x1608); put64(b,0x520,1027); put64(b,0x528,0x1234);
  return b;
}
void require(bool v, const char* m) { if (!v) throw std::runtime_error(m); }
}
int main() {
  try {
    auto bytes=make_arm64_elf();
    atl::elf::LoadOptions options;
    options.guest_base=0x50000000;
    options.resolve_symbol=[](const std::string& name)->std::optional<std::uint64_t>{
      if(name=="host_symbol") return 0x7fff12340000ULL;
      return std::nullopt;
    };
    const auto image=atl::elf::load_elf64_image(bytes,options);
    require(image.abi==atl::elf::Abi::arm64,"wrong guest ABI");
    require(image.entry_point==0x50000100,"entry point relocation wrong");
    require(image.soname=="libhost.so","SONAME parse failed");
    require(image.needed_libraries.size()==1 && image.needed_libraries[0]=="libandroid.so","DT_NEEDED parse failed");
    require(image.relocations_applied==2,"expected two applied relocations");
    require(image.read_u64(image.address_of(0x1600))==0x7fff12340000ULL,"GLOB_DAT relocation wrong");
    require(image.read_u64(image.address_of(0x1608))==0x50000234ULL,"RELATIVE relocation wrong");
    auto bad=bytes; put64(bad,0x508,(1ULL<<32)|9999);
    bool rejected=false; try{(void)atl::elf::load_elf64_image(bad,options);}catch(const atl::elf::LoaderError&){rejected=true;}
    require(rejected,"unsupported relocation must be rejected");
    std::cout<<"ELF guest mapping/relocation tests passed\n";
    return 0;
  } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
