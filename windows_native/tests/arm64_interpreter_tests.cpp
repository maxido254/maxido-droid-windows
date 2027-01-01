#include "atl/arm64_interpreter.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void put32(std::vector<std::uint8_t>& memory, std::size_t at, std::uint32_t value) {
  for (unsigned i=0;i<4;++i) memory.at(at+i)=static_cast<std::uint8_t>(value>>(8*i));
}
void require(bool v,const char* m){if(!v)throw std::runtime_error(m);}
}
int main(){
  try{
    constexpr std::uint64_t base=0x10000000;
    std::vector<std::uint8_t> memory(512,0);
    put32(memory,0,0xD2800540); // MOVZ X0, #42
    put32(memory,4,0x91002001); // ADD X1, X0, #8
    put32(memory,8,0xF9000041); // STR X1, [X2]
    put32(memory,12,0xF9400043); // LDR X3, [X2]
    put32(memory,16,0xD4000001); // SVC #0, stop boundary
    atl::arm64::Interpreter cpu(base,memory);
    cpu.state().x[2]=base+0x100;
    const auto result=cpu.run(20);
    require(result.halted && result.instructions==5,"guest did not halt after five instructions");
    require(cpu.state().x[0]==42 && cpu.state().x[1]==50 && cpu.state().x[3]==50,"register execution mismatch");
    require(cpu.state().instructions_executed==5,"instruction count mismatch");

    std::vector<std::uint8_t> branch_mem(64,0);
    put32(branch_mem,0,0xB4000040); // CBZ X0, +8 (skip next instruction)
    put32(branch_mem,4,0xD2800021); // MOVZ X1, #1 (skipped)
    put32(branch_mem,8,0xD2800042); // MOVZ X2, #2
    put32(branch_mem,12,0xD4000001);
    atl::arm64::Interpreter branch_cpu(base,branch_mem);
    const auto branch_result=branch_cpu.run(10);
    require(branch_result.halted && branch_cpu.state().x[1]==0 && branch_cpu.state().x[2]==2,"CBZ control flow failed");

    std::vector<std::uint8_t> conditional_mem(64,0);
    put32(conditional_mem,0,0xD28000E0u); // MOVZ X0, #7
    put32(conditional_mem,4,0xF1001C1Fu); // SUBS XZR, X0, #7 (Z=1)
    put32(conditional_mem,8,0x54000040u); // B.EQ +8
    put32(conditional_mem,12,0xD2800021u); // MOVZ X1, #1 (skipped)
    put32(conditional_mem,16,0xD2800042u); // MOVZ X2, #2
    put32(conditional_mem,20,0xD4000001u);
    atl::arm64::Interpreter conditional_cpu(base,conditional_mem);
    const auto conditional_result=conditional_cpu.run(10);
    require(conditional_result.halted && conditional_result.instructions==5 &&
            conditional_cpu.state().x[1]==0 && conditional_cpu.state().x[2]==2 &&
            conditional_cpu.state().z && conditional_cpu.state().c && conditional_cpu.state().pc==base+24,
            "B.cond failed to follow the NZCV flags");

    std::vector<std::uint8_t> test_branch_mem(64,0);
    put32(test_branch_mem,0,0x36000040); // TBZ X0, #0, +8 (taken for zero)
    put32(test_branch_mem,4,0xD2800021); // MOVZ X1, #1 (skipped)
    put32(test_branch_mem,8,0x37080040); // TBNZ X0, #1, +8 (not taken for zero)
    put32(test_branch_mem,12,0xD2800042); // MOVZ X2, #2
    put32(test_branch_mem,16,0xD4000001);
    atl::arm64::Interpreter test_branch_cpu(base,test_branch_mem);
    const auto test_branch_result=test_branch_cpu.run(10);
    require(test_branch_result.halted && test_branch_result.instructions==4 &&
            test_branch_cpu.state().x[1]==0 && test_branch_cpu.state().x[2]==2,
            "TBZ/TBNZ register-bit branch behavior failed");

    std::vector<std::uint8_t> bad(4,0);
    put32(bad,0,0xFFFFFFFF);
    atl::arm64::Interpreter bad_cpu(base,bad);
    bool rejected=false;try{bad_cpu.step();}catch(const atl::arm64::CpuError&){rejected=true;}
    require(rejected,"unsupported instruction must be rejected");
    std::cout<<"AArch64 interpreter subset tests passed\n";return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
