#include "atl/arm64_x64_jit.h"

#include <cstdint>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

using namespace atl::arm64;

namespace {
void put32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) bytes.at(at + i) = static_cast<std::uint8_t>(value >> (i * 8));
}
void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
}

int main() {
  try {
    constexpr std::uint64_t base = 0x41000000;
    std::vector<std::uint8_t> memory(128, 0);
    put32(memory, 0, 0xD2800540u); // MOVZ X0, #42
    put32(memory, 4, 0x91002001u); // ADD X1, X0, #8
    put32(memory, 8, 0xF2A24680u); // MOVK X0, #0x1234, LSL #16
    put32(memory, 12, 0xD4000001u); // SVC

    auto reference_memory = memory;
    Interpreter reference(base, reference_memory);
    const auto expected = reference.run(16);

    X64Jit jit;
    CpuState actual_state{};
    actual_state.pc = base;
    const auto actual = jit.run(actual_state, memory, base, 16);
    require(actual.halted && expected.halted, "JIT/reference did not halt");
    require(actual.instructions == expected.instructions, "JIT/reference retired count differs");
    require(actual_state.x[0] == reference.state().x[0] &&
            actual_state.x[1] == reference.state().x[1] &&
            actual_state.pc == reference.state().pc &&
            actual_state.halted == reference.state().halted,
            "JIT state differs from reference interpreter");
#ifdef _WIN32
    require(jit.compiled_blocks() > 0, "Windows x64 did not compile a native block");
    require(jit.translated_instructions() >= 4, "Windows x64 translated no useful instructions");
#endif

    std::vector<std::uint8_t> integer_memory(128, 0);
    put32(integer_memory, 0, 0xD28000E1u); // MOVZ X1, #7
    put32(integer_memory, 4, 0xD2800062u); // MOVZ X2, #3
    put32(integer_memory, 8, 0x8B020423u); // ADD X3, X1, X2, LSL #1
    put32(integer_memory, 12, 0x4B420864u); // SUB W4, W3, W2, LSR #2
    put32(integer_memory, 16, 0x8A040065u); // AND X5, X3, X4
    put32(integer_memory, 20, 0xAA0208A6u); // ORR X6, X5, X2, LSL #2
    put32(integer_memory, 24, 0xCA0100C7u); // EOR X7, X6, X1
    put32(integer_memory, 28, 0xCAC207E8u); // EOR X8, XZR, X2, ROR #1
    put32(integer_memory, 32, 0x4A220429u); // EON W9, W1, W2, LSL #1
    put32(integer_memory, 36, 0xD4000001u); // SVC
    auto integer_reference_memory = integer_memory;
    Interpreter integer_reference(base, integer_reference_memory);
    const auto integer_expected = integer_reference.run(16);
    CpuState integer_actual_state{};
    integer_actual_state.pc = base;
    const auto integer_actual = jit.run(integer_actual_state, integer_memory, base, 16);
    require(integer_actual.halted && integer_expected.halted, "integer JIT/reference did not halt");
    require(integer_actual.instructions == integer_expected.instructions, "integer JIT retired count differs");
    for (unsigned reg = 1; reg <= 9; ++reg)
      require(integer_actual_state.x[reg] == integer_reference.state().x[reg],
              "shifted-register arithmetic/logical result differs from interpreter");
    require(integer_actual_state.x[3] == 13 && integer_actual_state.x[4] == 13 &&
            integer_actual_state.x[5] == 13 && integer_actual_state.x[6] == 13 &&
            integer_actual_state.x[7] == 10 &&
            integer_actual_state.x[8] == 0x8000000000000001ull &&
            integer_actual_state.x[9] == 0xfffffffeull,
            "shifted-register arithmetic/logical known-answer values are incorrect");

    std::vector<std::uint8_t> wide_shift_memory(64, 0);
    put32(wide_shift_memory, 0, 0xD2E00021u); // MOVZ X1, #1, LSL #48
    put32(wide_shift_memory, 4, 0x8B4107E3u); // ADD X3, XZR, X1, LSR #1
    put32(wide_shift_memory, 8, 0xAA4107E4u); // ORR X4, XZR, X1, LSR #1
    put32(wide_shift_memory, 12, 0xD4000001u); // SVC
    auto wide_reference_memory = wide_shift_memory;
    Interpreter wide_reference(base, wide_reference_memory);
    const auto wide_expected = wide_reference.run(8);
    CpuState wide_actual_state{};
    wide_actual_state.pc = base;
    const auto wide_actual = jit.run(wide_actual_state, wide_shift_memory, base, 8);
    require(wide_actual.halted && wide_expected.halted, "64-bit shift JIT/reference did not halt");
    require(wide_actual_state.x[3] == 0x0000800000000000ull &&
            wide_actual_state.x[4] == 0x0000800000000000ull &&
            wide_actual_state.x[3] == wide_reference.state().x[3] &&
            wide_actual_state.x[4] == wide_reference.state().x[4],
            "64-bit shifted operands were truncated");

    std::vector<std::uint8_t> branch_memory(64, 0);
    put32(branch_memory, 0, 0xB4000040u); // CBZ X0, +8
    put32(branch_memory, 4, 0xD2800021u); // MOVZ X1, #1 (skipped)
    put32(branch_memory, 8, 0xD2800042u); // MOVZ X2, #2
    put32(branch_memory, 12, 0xD4000001u);
    CpuState branch_state{};
    branch_state.pc = base;
    const auto branch_result = jit.run(branch_state, branch_memory, base, 16);
    require(branch_result.halted && branch_state.x[1] == 0 && branch_state.x[2] == 2,
            "JIT conditional branch semantics failed");
    // Branch families not yet emitted by the first-tier compiler must take the
    // reference-interpreter fallback path without changing guest control flow.
    std::vector<std::uint8_t> branch_fallback_memory(128, 0);
    put32(branch_fallback_memory, 0, 0xD28000E0u); // MOVZ X0, #7
    put32(branch_fallback_memory, 4, 0xF1001C1Fu); // SUBS XZR, X0, #7 (Z=1)
    put32(branch_fallback_memory, 8, 0x54000040u); // B.EQ +8
    put32(branch_fallback_memory, 12, 0xD2800021u); // MOVZ X1, #1 (skipped)
    put32(branch_fallback_memory, 16, 0x36000042u); // TBZ X2, #0, +8 (taken)
    put32(branch_fallback_memory, 20, 0xD2800063u); // MOVZ X3, #1 (skipped)
    put32(branch_fallback_memory, 24, 0x37080040u); // TBNZ X0, #1, +8 (taken)
    put32(branch_fallback_memory, 28, 0xD2800084u); // MOVZ X4, #1 (skipped)
    put32(branch_fallback_memory, 32, 0xD2800045u); // MOVZ X5, #2
    put32(branch_fallback_memory, 36, 0xD4000001u); // SVC
    auto branch_reference_memory = branch_fallback_memory;
    Interpreter branch_reference(base, branch_reference_memory);
    const auto branch_expected = branch_reference.run(16);
    CpuState branch_actual_state{};
    branch_actual_state.pc = base;
    const auto branch_actual = jit.run(branch_actual_state, branch_fallback_memory, base, 16);
    require(branch_actual.halted && branch_expected.halted &&
            branch_actual.instructions == branch_expected.instructions &&
            branch_actual_state.x[1] == 0u && branch_actual_state.x[3] == 0u &&
            branch_actual_state.x[4] == 0u && branch_actual_state.x[5] == 2u &&
            branch_actual_state.pc == branch_reference.state().pc &&
            branch_actual_state.z == branch_reference.state().z &&
            branch_actual_state.instructions_executed == branch_reference.state().instructions_executed,
            "JIT fallback for B.cond/TBZ/TBNZ diverged from the reference interpreter");

    // Newer integer families deliberately use the safe reference fallback.
    std::vector<std::uint8_t> extended_integer(128, 0);
    const std::uint32_t extended_ops[] = {
      0xF100001Fu, 0xD2800101u, 0xD2800042u, 0xD2800032u, 0x9A820023u, 0x9A821424u,
      0xDA820025u, 0xDA821426u, 0x9AC20827u, 0x9AC20C28u, 0x9AC22029u,
      0x9AC2242Au, 0x9AC2282Bu, 0x9AC22E4Cu, 0x9B020C2Du, 0x9B028C2Eu,
      0x5280000Fu, 0x510021EFu, 0x1AC20DF0u, 0x1AC209F1u, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(extended_ops); ++i)
      put32(extended_integer, i * 4, extended_ops[i]);
    auto extended_reference_memory = extended_integer;
    Interpreter extended_reference(base, extended_reference_memory);
    const auto extended_expected = extended_reference.run(32);
    CpuState extended_actual_state{};
    extended_actual_state.pc = base;
    const auto extended_actual = jit.run(extended_actual_state, extended_integer, base, 32);
    require(extended_actual.halted && extended_expected.halted &&
            extended_actual.instructions == 21 &&
            extended_actual.instructions == extended_expected.instructions,
            "JIT reference fallback did not execute the extended integer sequence");
    require(extended_actual_state.x[3] == 8u && extended_actual_state.x[4] == 3u &&
            extended_actual_state.x[5] == 8u && extended_actual_state.x[6] == 0xfffffffffffffffeull &&
            extended_actual_state.x[7] == 4u && extended_actual_state.x[8] == 4u &&
            extended_actual_state.x[9] == 32u && extended_actual_state.x[10] == 2u &&
            extended_actual_state.x[11] == 2u &&
            extended_actual_state.x[12] == 0x4000000000000000ull &&
            extended_actual_state.x[13] == 24u &&
            extended_actual_state.x[14] == 0xfffffffffffffff8ull &&
            extended_actual_state.x[15] == 0xfffffff8ull &&
            extended_actual_state.x[16] == 0xfffffffcull &&
            extended_actual_state.x[17] == 0x7ffffffcull &&
            extended_actual_state.x[18] == 1u &&
            extended_actual_state.z == extended_reference.state().z &&
            extended_actual_state.c == extended_reference.state().c &&
            extended_actual_state.v == extended_reference.state().v,
            "JIT reference fallback diverged on conditional select/multiply/divide/variable shifts");

    // Logical-immediate operations currently use the reference fallback.
    std::vector<std::uint8_t> logical_immediate(32, 0);
    const std::uint32_t logical_ops[] = {
      0x92089C20u, 0xB2009C23u, 0xD2407C24u, 0x52800001u, 0x72001C25u, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(logical_ops); ++i)
      put32(logical_immediate, i * 4, logical_ops[i]);
    auto logical_reference_memory = logical_immediate;
    Interpreter logical_reference(base, logical_reference_memory);
    logical_reference.state().x[1] = 0x123456789ABCDEF0ull;
    logical_reference.state().n = true;
    logical_reference.state().z = false;
    logical_reference.state().c = true;
    logical_reference.state().v = true;
    const auto logical_expected = logical_reference.run(8);
    CpuState logical_actual_state{};
    logical_actual_state.pc = base;
    logical_actual_state.x[1] = 0x123456789ABCDEF0ull;
    logical_actual_state.n = true;
    logical_actual_state.z = false;
    logical_actual_state.c = true;
    logical_actual_state.v = true;
    const auto logical_actual = jit.run(logical_actual_state, logical_immediate, base, 8);
    require(logical_actual.halted && logical_expected.halted &&
            logical_actual.instructions == 6 &&
            logical_actual.instructions == logical_expected.instructions &&
            logical_actual_state.x[0] == 0x120056009A00DE00ull &&
            logical_actual_state.x[3] == 0x12FF56FF9AFFDEFFull &&
            logical_actual_state.x[4] == 0x123456786543210Full &&
            logical_actual_state.x[5] == 0 &&
            logical_actual_state.n == logical_reference.state().n &&
            logical_actual_state.z == logical_reference.state().z &&
            logical_actual_state.c == logical_reference.state().c &&
            logical_actual_state.v == logical_reference.state().v,
            "JIT logical-immediate fallback diverged from reference interpreter");

    // Extended-register operations deliberately use interpreter fallback.
    std::vector<std::uint8_t> extended_register_memory(32, 0);
    const std::uint32_t extended_register_ops[] = {
      0x8B224020u, 0xAB25C883u, 0xCB2804E6u, 0x6B2BA149u, 0x8B2C4FFFu, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(extended_register_ops); ++i)
      put32(extended_register_memory, i * 4, extended_register_ops[i]);
    auto extended_register_reference_memory = extended_register_memory;
    Interpreter extended_register_reference(base, extended_register_reference_memory);
    CpuState extended_register_actual_state{};
    extended_register_actual_state.pc = base;
    for (auto* state : {&extended_register_reference.state(), &extended_register_actual_state}) {
      state->x[1] = 0x10u;
      state->x[2] = 0xFFFFFFFFu;
      state->x[4] = 5u;
      state->x[5] = 0xFFFFFFFFu;
      state->x[7] = 20u;
      state->x[8] = 0xFFu;
      state->x[10] = 100u;
      state->x[11] = 0xFFFF8001u;
      state->sp = 1000u;
      state->x[12] = 3u;
    }
    const auto extended_register_expected = extended_register_reference.run(8);
    const auto extended_register_actual = jit.run(extended_register_actual_state,
                                                   extended_register_memory, base, 8);
    require(extended_register_actual.halted && extended_register_expected.halted &&
            extended_register_actual.instructions == 6 &&
            extended_register_actual.instructions == extended_register_expected.instructions &&
            extended_register_actual_state.x[0] == 0x10000000Full &&
            extended_register_actual_state.x[3] == 1u &&
            extended_register_actual_state.x[6] == 0xFFFFFFFFFFFFFE16ull &&
            extended_register_actual_state.x[9] == 32867u &&
            extended_register_actual_state.sp == 1024u &&
            extended_register_actual_state.n == extended_register_reference.state().n &&
            extended_register_actual_state.z == extended_register_reference.state().z &&
            extended_register_actual_state.c == extended_register_reference.state().c &&
            extended_register_actual_state.v == extended_register_reference.state().v &&
            extended_register_actual_state.pc == extended_register_reference.state().pc,
            "JIT extended-register fallback diverged from reference interpreter");

    // ADC/SBC families use the reference fallback and carry chained NZCV state.
    std::vector<std::uint8_t> carry_arithmetic_memory(24, 0);
    const std::uint32_t carry_arithmetic_ops[] = {
      0x9A020020u, 0xBA050083u, 0xDA0800E6u, 0x7A0B0149u, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(carry_arithmetic_ops); ++i)
      put32(carry_arithmetic_memory, i * 4, carry_arithmetic_ops[i]);
    auto carry_reference_memory = carry_arithmetic_memory;
    Interpreter carry_reference(base, carry_reference_memory);
    CpuState carry_actual_state{};
    carry_actual_state.pc = base;
    carry_reference.state().c = true;
    carry_actual_state.c = true;
    for (auto* state : {&carry_reference.state(), &carry_actual_state}) {
      state->x[1] = 1u;
      state->x[2] = 2u;
      state->x[4] = 0x7FFFFFFFFFFFFFFFull;
      state->x[5] = 0u;
      state->x[7] = 10u;
      state->x[8] = 3u;
      state->x[10] = 0u;
      state->x[11] = 0u;
    }
    const auto carry_expected = carry_reference.run(8);
    const auto carry_actual = jit.run(carry_actual_state, carry_arithmetic_memory, base, 8);
    require(carry_actual.halted && carry_expected.halted &&
            carry_actual.instructions == 5 && carry_actual.instructions == carry_expected.instructions &&
            carry_actual_state.x[0] == 4u &&
            carry_actual_state.x[3] == 0x8000000000000000ull &&
            carry_actual_state.x[6] == 6u && carry_actual_state.x[9] == 0xFFFFFFFFu &&
            carry_actual_state.n == carry_reference.state().n &&
            carry_actual_state.z == carry_reference.state().z &&
            carry_actual_state.c == carry_reference.state().c &&
            carry_actual_state.v == carry_reference.state().v &&
            carry_actual_state.pc == carry_reference.state().pc,
            "JIT ADC/SBC fallback diverged from reference interpreter");

    std::cout << "ARM64 x64 JIT differential tests passed; compiled blocks="
              << jit.compiled_blocks() << ", translated instructions="
              << jit.translated_instructions() << '\n';
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
