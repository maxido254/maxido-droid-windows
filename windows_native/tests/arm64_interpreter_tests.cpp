#include "atl/arm64_interpreter.h"

#include <cstdint>
#include <iostream>
#include <iterator>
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


    // Conditional select, multiply-accumulate, divide and variable-shift coverage.
    std::vector<std::uint8_t> extended_integer(128, 0);
    const std::uint32_t extended_ops[] = {
      0xF100001Fu, // CMP X0, #0 => Z=1, C=1
      0xD2800101u, // MOVZ X1, #8
      0xD2800042u, // MOVZ X2, #2
      0xD2800032u, // MOVZ X18, #1
      0x9A820023u, // CSEL X3, X1, X2, EQ
      0x9A821424u, // CSINC X4, X1, X2, NE
      0xDA820025u, // CSINV X5, X1, X2, EQ
      0xDA821426u, // CSNEG X6, X1, X2, NE
      0x9AC20827u, // UDIV X7, X1, X2
      0x9AC20C28u, // SDIV X8, X1, X2
      0x9AC22029u, // LSLV X9, X1, X2
      0x9AC2242Au, // LSRV X10, X1, X2
      0x9AC2282Bu, // ASRV X11, X1, X2
      0x9AC22E4Cu, // RORV X12, X18, X2
      0x9B020C2Du, // MADD X13, X1, X2, X3
      0x9B028C2Eu, // MSUB X14, X1, X2, X3
      0x5280000Fu, // MOVZ W15, #0
      0x510021EFu, // SUB W15, W15, #8
      0x1AC20DF0u, // SDIV W16, W15, W2
      0x1AC209F1u, // UDIV W17, W15, W2
      0xD4000001u  // SVC
    };
    for (std::size_t i = 0; i < std::size(extended_ops); ++i)
      put32(extended_integer, i * 4, extended_ops[i]);
    atl::arm64::Interpreter extended_integer_cpu(base, extended_integer);
    const auto extended_integer_result = extended_integer_cpu.run(32);
    const std::uint64_t known[] = {
      8u, 3u, 8u, 0xfffffffffffffffeull, 4u, 4u, 32u, 2u, 2u,
      0x4000000000000000ull, 24u, 0xfffffffffffffff8ull,
      0xfffffff8ull, 0xfffffffcull, 0x7ffffffcull, 1u
    };
    const unsigned registers[] = {3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18};
    require(extended_integer_result.halted && extended_integer_result.instructions == 21,
            "extended ARM64 integer sequence did not retire 21 instructions");
    for (std::size_t i = 0; i < std::size(known); ++i)
      require(extended_integer_cpu.state().x[registers[i]] == known[i],
              "extended ARM64 integer instruction known-answer mismatch");
    require(extended_integer_cpu.state().z && extended_integer_cpu.state().c &&
            !extended_integer_cpu.state().n && !extended_integer_cpu.state().v,
            "conditional-select and data-processing operations unexpectedly changed NZCV");

    std::vector<std::uint8_t> divide_zero(16, 0);
    put32(divide_zero, 0, 0x9AC20820u); // UDIV X0, X1, X2
    put32(divide_zero, 4, 0xD4000001u);
    atl::arm64::Interpreter divide_zero_cpu(base, divide_zero);
    divide_zero_cpu.state().x[1] = 99;
    divide_zero_cpu.state().x[2] = 0;
    require(divide_zero_cpu.run(4).halted && divide_zero_cpu.state().x[0] == 0,
            "AArch64 divide-by-zero must produce zero");

    // Logical-immediate bitmask decode: replicated, rotated and 32-bit masks.
    std::vector<std::uint8_t> logical_immediate(32, 0);
    const std::uint32_t logical_ops[] = {
      0x92089C20u, // AND X0, X1, #0xff00ff00ff00ff00
      0xB2009C23u, // ORR X3, X1, #0x00ff00ff00ff00ff
      0xD2407C24u, // EOR X4, X1, #0x00000000ffffffff
      0x52800001u, // MOVZ W1, #0
      0x72001C25u, // ANDS W5, W1, #0xff
      0xD4000001u  // SVC
    };
    for (std::size_t i = 0; i < std::size(logical_ops); ++i)
      put32(logical_immediate, i * 4, logical_ops[i]);
    atl::arm64::Interpreter logical_cpu(base, logical_immediate);
    logical_cpu.state().x[1] = 0x123456789ABCDEF0ull;
    logical_cpu.state().n = true;
    logical_cpu.state().z = false;
    logical_cpu.state().c = true;
    logical_cpu.state().v = true;
    const auto logical_result = logical_cpu.run(8);
    require(logical_result.halted && logical_result.instructions == 6 &&
            logical_cpu.state().x[0] == 0x120056009A00DE00ull &&
            logical_cpu.state().x[3] == 0x12FF56FF9AFFDEFFull &&
            logical_cpu.state().x[4] == 0x123456786543210Full &&
            logical_cpu.state().x[5] == 0 &&
            !logical_cpu.state().n && logical_cpu.state().z &&
            !logical_cpu.state().c && !logical_cpu.state().v,
            "logical-immediate mask decoding or ANDS NZCV update failed");

    std::vector<std::uint8_t> invalid_logical_immediate(8, 0);
    put32(invalid_logical_immediate, 0, 0x9240FC20u); // Reserved all-ones logical-immediate mask.
    atl::arm64::Interpreter invalid_logical_cpu(base, invalid_logical_immediate);
    bool invalid_logical_rejected = false;
    try { invalid_logical_cpu.step(); }
    catch (const atl::arm64::CpuError&) { invalid_logical_rejected = true; }
    require(invalid_logical_rejected, "reserved logical-immediate mask must fail closed");

    // Extended-register ADD/SUB: UXTB, UXTW, SXTH, SXTW and shifted SP form.
    std::vector<std::uint8_t> extended_register_memory(32, 0);
    const std::uint32_t extended_register_ops[] = {
      0x8B224020u, // ADD X0, X1, W2, UXTW
      0xAB25C883u, // ADDS X3, X4, W5, SXTW #2
      0xCB2804E6u, // SUB X6, X7, W8, UXTB #1
      0x6B2BA149u, // SUBS W9, W10, W11, SXTH
      0x8B2C4FFFu, // ADD SP, SP, W12, UXTW #3
      0xD4000001u  // SVC
    };
    for (std::size_t i = 0; i < std::size(extended_register_ops); ++i)
      put32(extended_register_memory, i * 4, extended_register_ops[i]);
    atl::arm64::Interpreter extended_register_cpu(base, extended_register_memory);
    extended_register_cpu.state().x[1] = 0x10u;
    extended_register_cpu.state().x[2] = 0xFFFFFFFFu;
    extended_register_cpu.state().x[4] = 5u;
    extended_register_cpu.state().x[5] = 0xFFFFFFFFu;
    extended_register_cpu.state().x[7] = 20u;
    extended_register_cpu.state().x[8] = 0xFFu;
    extended_register_cpu.state().x[10] = 100u;
    extended_register_cpu.state().x[11] = 0xFFFF8001u;
    extended_register_cpu.state().sp = 1000u;
    extended_register_cpu.state().x[12] = 3u;
    const auto extended_register_result = extended_register_cpu.run(8);
    require(extended_register_result.halted && extended_register_result.instructions == 6 &&
            extended_register_cpu.state().x[0] == 0x10000000Full &&
            extended_register_cpu.state().x[3] == 1u &&
            extended_register_cpu.state().x[6] == 0xFFFFFFFFFFFFFE16ull &&
            extended_register_cpu.state().x[9] == 32867u &&
            extended_register_cpu.state().sp == 1024u &&
            !extended_register_cpu.state().n && !extended_register_cpu.state().z &&
            !extended_register_cpu.state().c && !extended_register_cpu.state().v,
            "extended-register ADD/SUB extension, shift, SP or NZCV semantics failed");

    std::vector<std::uint8_t> invalid_extended_register(8, 0);
    put32(invalid_extended_register, 0, (0x8B224020u & ~(7u << 10u)) | (5u << 10u));
    atl::arm64::Interpreter invalid_extended_cpu(base, invalid_extended_register);
    bool invalid_extended_rejected = false;
    try { invalid_extended_cpu.step(); }
    catch (const atl::arm64::CpuError&) { invalid_extended_rejected = true; }
    require(invalid_extended_rejected, "extended-register shift greater than four must fail closed");

    // ADC/ADCS/SBC/SBCS chain the architectural carry flag between operations.
    std::vector<std::uint8_t> carry_arithmetic_memory(24, 0);
    const std::uint32_t carry_arithmetic_ops[] = {
      0x9A020020u, // ADC X0, X1, X2
      0xBA050083u, // ADCS X3, X4, X5
      0xDA0800E6u, // SBC X6, X7, X8
      0x7A0B0149u, // SBCS W9, W10, W11
      0xD4000001u  // SVC
    };
    for (std::size_t i = 0; i < std::size(carry_arithmetic_ops); ++i)
      put32(carry_arithmetic_memory, i * 4, carry_arithmetic_ops[i]);
    atl::arm64::Interpreter carry_arithmetic_cpu(base, carry_arithmetic_memory);
    carry_arithmetic_cpu.state().c = true;
    carry_arithmetic_cpu.state().x[1] = 1u;
    carry_arithmetic_cpu.state().x[2] = 2u;
    carry_arithmetic_cpu.state().x[4] = 0x7FFFFFFFFFFFFFFFull;
    carry_arithmetic_cpu.state().x[5] = 0u;
    carry_arithmetic_cpu.state().x[7] = 10u;
    carry_arithmetic_cpu.state().x[8] = 3u;
    carry_arithmetic_cpu.state().x[10] = 0u;
    carry_arithmetic_cpu.state().x[11] = 0u;
    const auto carry_arithmetic_result = carry_arithmetic_cpu.run(8);
    require(carry_arithmetic_result.halted && carry_arithmetic_result.instructions == 5 &&
            carry_arithmetic_cpu.state().x[0] == 4u &&
            carry_arithmetic_cpu.state().x[3] == 0x8000000000000000ull &&
            carry_arithmetic_cpu.state().x[6] == 6u &&
            carry_arithmetic_cpu.state().x[9] == 0xFFFFFFFFu &&
            carry_arithmetic_cpu.state().n && !carry_arithmetic_cpu.state().z &&
            !carry_arithmetic_cpu.state().c && !carry_arithmetic_cpu.state().v,
            "ADC/ADCS/SBC/SBCS carry propagation or NZCV semantics failed");

    std::vector<std::uint8_t> reserved_carry_encoding(8, 0);
    put32(reserved_carry_encoding, 0, 0x9A020420u); // ADC with reserved bit 10 set.
    atl::arm64::Interpreter reserved_carry_cpu(base, reserved_carry_encoding);
    bool reserved_carry_rejected = false;
    try { reserved_carry_cpu.step(); }
    catch (const atl::arm64::CpuError&) { reserved_carry_rejected = true; }
    require(reserved_carry_rejected, "ADC/SBC reserved encoding bits must fail closed");

    std::vector<std::uint8_t> bad(4,0);
    put32(bad,0,0xFFFFFFFF);
    atl::arm64::Interpreter bad_cpu(base,bad);
    bool rejected=false;try{bad_cpu.step();}catch(const atl::arm64::CpuError&){rejected=true;}
    require(rejected,"unsupported instruction must be rejected");
    std::cout<<"AArch64 interpreter subset tests passed\n";return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
