#include "atl/blood_translation_backend.h"

#include <array>
#include <cstdlib>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void put32(std::vector<std::uint8_t>& bytes, std::size_t off, std::uint32_t value) {
  for (unsigned i = 0; i < 4; ++i)
    bytes.at(off + i) = static_cast<std::uint8_t>(value >> (i * 8));
}
void put64(std::vector<std::uint8_t>& bytes, std::size_t off, std::uint64_t value) {
  for (unsigned i = 0; i < 8; ++i)
    bytes.at(off + i) = static_cast<std::uint8_t>(value >> (i * 8));
}
std::uint64_t get64(const std::vector<std::uint8_t>& bytes, std::size_t off) {
  std::uint64_t value = 0;
  for (unsigned i = 0; i < 8; ++i)
    value |= static_cast<std::uint64_t>(bytes.at(off + i)) << (i * 8);
  return value;
}
void require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
}

int main() {
  std::string module;
#ifdef _WIN32
  char* environment_value = nullptr;
  std::size_t environment_size = 0;
  if (_dupenv_s(&environment_value, &environment_size, "ATL_BLOOD_RUNTIME_DLL") == 0 &&
      environment_value != nullptr) {
    module = environment_value;
    std::free(environment_value);
  }
#else
  const char* environment_value = std::getenv("ATL_BLOOD_RUNTIME_DLL");
  if (environment_value != nullptr) module = environment_value;
#endif
  if (module.empty()) {
    std::cout << "Blood runtime module not configured; skipping dynamic ABI test\n";
    return 77;
  }
  try {
    atl::blood::TranslationBackend backend;
    backend.load(module);
    require(backend.loaded(), "Blood runtime did not load");
    require(backend.abi_version() == atl::blood::kAbiVersion, "ABI version mismatch");

    constexpr std::uint64_t base = 0x10000000ull;
    std::vector<std::uint8_t> state(atl::blood::kGuestStateBytes, 0);
    std::vector<std::uint8_t> memory(256, 0);
    put64(state, 256, base);
    put32(memory, 0, 0xD2800540u);  // MOVZ X0, #42
    put32(memory, 4, 0x91002001u);  // ADD X1, X0, #8
    put32(memory, 8, 0xD4000001u);  // SVC stop boundary

    const auto retired = backend.run(state, memory, base, 16);
    require(retired == 3, "Blood interpreter did not retire three instructions");
    require(get64(state, 0) == 42, "MOVZ result mismatch");
    require(get64(state, 8) == 50, "ADD result mismatch");
    require(get64(state, 272) == 3, "retired instruction counter mismatch");
    require(get64(state, 256) == base + 12, "program counter mismatch");

    std::vector<std::uint8_t> second_memory(256, 0);
    put32(second_memory, 0, 0xD2800540u);
    put32(second_memory, 4, 0x91002001u);
    put32(second_memory, 8, 0xD4000001u);
    atl::arm64::CpuState cpu{};
    cpu.pc = base;
    const auto cpu_result = backend.run(cpu, second_memory, base, 16);
    require(cpu_result.halted && cpu_result.instructions == 3,
            "Blood CpuState adapter did not halt after three instructions");
    require(cpu.x[0] == 42 && cpu.x[1] == 50,
            "Blood CpuState adapter register conversion mismatch");
    require(cpu.instructions_executed == 3 && cpu.pc == base + 12,
            "Blood CpuState adapter state conversion mismatch");

    std::vector<std::uint8_t> reference_memory(256, 0);
    put32(reference_memory, 0, 0xD2800540u);
    put32(reference_memory, 4, 0x91002001u);
    put32(reference_memory, 8, 0xD4000001u);
    atl::arm64::Interpreter reference(base, reference_memory);
    const auto reference_result = reference.run(16);
    require(reference_result.halted && reference_result.instructions == cpu_result.instructions,
            "Blood and C++ reference interpreter stop conditions differ");
    require(reference.state().x[0] == cpu.x[0] && reference.state().x[1] == cpu.x[1] &&
            reference.state().pc == cpu.pc &&
            reference.state().instructions_executed == cpu.instructions_executed,
            "Blood and C++ reference interpreter state diverged");
    std::vector<std::uint8_t> extended_memory(512, 0);
    put32(extended_memory, 0, 0xD28ACF00u);  // MOVZ X0, #0x5678
    put32(extended_memory, 4, 0xF2A24680u);  // MOVK X0, #0x1234, LSL #16
    put32(extended_memory, 8, 0x10000081u);  // ADR X1, +16
    put32(extended_memory, 12, 0x39000883u); // STRB W3, [X4, #2]
    put32(extended_memory, 16, 0x39400885u); // LDRB W5, [X4, #2]
    put32(extended_memory, 20, 0xB9000885u); // STR W5, [X4, #8]
    put32(extended_memory, 24, 0xB9400886u); // LDR W6, [X4, #8]
    put32(extended_memory, 28, 0xD4000001u); // SVC
    atl::arm64::CpuState extended_cpu{};
    extended_cpu.pc = base;
    extended_cpu.x[3] = 0xA5;
    extended_cpu.x[4] = base + 0x100;
    const auto extended_result = backend.run(extended_cpu, extended_memory, base, 32);
    require(extended_result.halted && extended_result.instructions == 8,
            "Blood extended instruction sequence did not halt after eight instructions");

    std::vector<std::uint8_t> extended_reference_memory(512, 0);
    put32(extended_reference_memory, 0, 0xD28ACF00u);
    put32(extended_reference_memory, 4, 0xF2A24680u);
    put32(extended_reference_memory, 8, 0x10000081u);
    put32(extended_reference_memory, 12, 0x39000883u);
    put32(extended_reference_memory, 16, 0x39400885u);
    put32(extended_reference_memory, 20, 0xB9000885u);
    put32(extended_reference_memory, 24, 0xB9400886u);
    put32(extended_reference_memory, 28, 0xD4000001u);
    atl::arm64::Interpreter extended_reference(base, extended_reference_memory);
    extended_reference.state().x[3] = 0xA5;
    extended_reference.state().x[4] = base + 0x100;
    const auto extended_reference_result = extended_reference.run(32);
    require(extended_reference_result.halted &&
            extended_reference_result.instructions == extended_result.instructions,
            "Blood and C++ extended instruction stop conditions differ");
    require(extended_reference.state().x[0] == extended_cpu.x[0] &&
            extended_reference.state().x[1] == extended_cpu.x[1] &&
            extended_reference.state().x[5] == extended_cpu.x[5] &&
            extended_reference.state().x[6] == extended_cpu.x[6] &&
            extended_reference.state().pc == extended_cpu.pc &&
            extended_reference_memory == extended_memory,
            "Blood and C++ extended instruction states or guest memory diverged");

    std::vector<std::uint8_t> flags_memory(64, 0);
    put32(flags_memory, 0, 0xB1000402u); // ADDS X2, X0, #1
    put32(flags_memory, 4, 0xF1000443u); // SUBS X3, X2, #1
    put32(flags_memory, 8, 0xD4000001u); // SVC
    atl::arm64::CpuState flags_cpu{};
    flags_cpu.pc = base;
    flags_cpu.x[0] = UINT64_MAX;
    const auto flags_result = backend.run(flags_cpu, flags_memory, base, 16);
    require(flags_result.halted && flags_result.instructions == 3,
            "Blood flag-setting arithmetic sequence did not halt");
    std::vector<std::uint8_t> flags_reference_memory(64, 0);
    put32(flags_reference_memory, 0, 0xB1000402u);
    put32(flags_reference_memory, 4, 0xF1000443u);
    put32(flags_reference_memory, 8, 0xD4000001u);
    atl::arm64::Interpreter flags_reference(base, flags_reference_memory);
    flags_reference.state().x[0] = UINT64_MAX;
    const auto flags_reference_result = flags_reference.run(16);
    require(flags_reference_result.halted &&
            flags_reference_result.instructions == flags_result.instructions &&
            flags_reference.state().x[2] == flags_cpu.x[2] &&
            flags_reference.state().x[3] == flags_cpu.x[3] &&
            flags_reference.state().n == flags_cpu.n &&
            flags_reference.state().z == flags_cpu.z &&
            flags_reference.state().c == flags_cpu.c &&
            flags_reference.state().v == flags_cpu.v,
            "Blood and C++ NZCV arithmetic semantics diverged");

    // Differential proof for the expanded integer ISA in the actual Blood DLL.
    // This includes shifted-register arithmetic, ROR, inverted logical operands,
    // logical flag updates and the SVC host boundary.
    constexpr std::uint64_t integer_base = base + 0x1000;
    std::vector<std::uint8_t> integer_memory(128, 0);
    put32(integer_memory, 0, 0xD28000E1u); // MOVZ X1, #7
    put32(integer_memory, 4, 0xD2800062u); // MOVZ X2, #3
    put32(integer_memory, 8, 0x8B020423u); // ADD X3, X1, X2, LSL #1
    put32(integer_memory, 12, 0x4B420864u); // SUB W4, W3, W2, LSR #2
    put32(integer_memory, 16, 0xCAC207E5u); // EOR X5, XZR, X2, ROR #1
    put32(integer_memory, 20, 0x4A220426u); // EON W6, W1, W2, LSL #1
    put32(integer_memory, 24, 0xEA0203E7u); // ANDS X7, XZR, X2
    put32(integer_memory, 28, 0xD4000001u); // SVC

    atl::arm64::CpuState integer_cpu{};
    integer_cpu.pc = integer_base;
    const auto integer_result = backend.run(integer_cpu, integer_memory, integer_base, 16);
    require(integer_result.halted && integer_result.instructions == 8,
            "Blood expanded integer ISA sequence did not halt after eight instructions");

    std::vector<std::uint8_t> integer_reference_memory(128, 0);
    put32(integer_reference_memory, 0, 0xD28000E1u);
    put32(integer_reference_memory, 4, 0xD2800062u);
    put32(integer_reference_memory, 8, 0x8B020423u);
    put32(integer_reference_memory, 12, 0x4B420864u);
    put32(integer_reference_memory, 16, 0xCAC207E5u);
    put32(integer_reference_memory, 20, 0x4A220426u);
    put32(integer_reference_memory, 24, 0xEA0203E7u);
    put32(integer_reference_memory, 28, 0xD4000001u);
    atl::arm64::Interpreter integer_reference(integer_base, integer_reference_memory);
    const auto integer_reference_result = integer_reference.run(16);
    require(integer_reference_result.halted &&
            integer_reference_result.instructions == integer_result.instructions,
            "Blood and C++ shifted/logical instruction stop conditions diverged");
    require(integer_cpu.x[3] == 13u &&
            integer_cpu.x[4] == 13u &&
            integer_cpu.x[5] == 0x8000000000000001ull &&
            integer_cpu.x[6] == 0xFFFFFFFEull &&
            integer_cpu.x[7] == 0u,
            "Blood shifted/logical instruction known-answer values are incorrect");
    require(integer_reference.state().x[3] == integer_cpu.x[3] &&
            integer_reference.state().x[4] == integer_cpu.x[4] &&
            integer_reference.state().x[5] == integer_cpu.x[5] &&
            integer_reference.state().x[6] == integer_cpu.x[6] &&
            integer_reference.state().x[7] == integer_cpu.x[7] &&
            integer_reference.state().n == integer_cpu.n &&
            integer_reference.state().z == integer_cpu.z &&
            integer_reference.state().c == integer_cpu.c &&
            integer_reference.state().v == integer_cpu.v &&
            integer_reference.state().pc == integer_cpu.pc &&
            integer_reference.state().halted == integer_cpu.halted &&
            integer_reference.state().instructions_executed == integer_cpu.instructions_executed,
            "Blood and C++ expanded integer CPU state diverged");

    // Conditional-control-flow differential test: SUBS sets Z, B.EQ skips one instruction.
    constexpr std::uint64_t branch_base = base + 0x2000;
    std::vector<std::uint8_t> branch_memory(64, 0);
    put32(branch_memory, 0, 0xD28000E0u);
    put32(branch_memory, 4, 0xF1001C1Fu);
    put32(branch_memory, 8, 0x54000040u);
    put32(branch_memory, 12, 0xD2800021u);
    put32(branch_memory, 16, 0xD2800042u);
    put32(branch_memory, 20, 0xD4000001u);
    atl::arm64::CpuState branch_cpu{};
    branch_cpu.pc = branch_base;
    const auto branch_result = backend.run(branch_cpu, branch_memory, branch_base, 16);
    std::vector<std::uint8_t> branch_reference_memory(64, 0);
    put32(branch_reference_memory, 0, 0xD28000E0u);
    put32(branch_reference_memory, 4, 0xF1001C1Fu);
    put32(branch_reference_memory, 8, 0x54000040u);
    put32(branch_reference_memory, 12, 0xD2800021u);
    put32(branch_reference_memory, 16, 0xD2800042u);
    put32(branch_reference_memory, 20, 0xD4000001u);
    atl::arm64::Interpreter branch_reference(branch_base, branch_reference_memory);
    const auto branch_reference_result = branch_reference.run(16);
    require(branch_result.halted && branch_result.instructions == 5 &&
            branch_reference_result.halted &&
            branch_reference_result.instructions == branch_result.instructions &&
            branch_cpu.x[1] == 0u && branch_cpu.x[2] == 2u && branch_cpu.z && branch_cpu.c &&
            branch_cpu.pc == branch_base + 24u &&
            branch_reference.state().x[1] == branch_cpu.x[1] &&
            branch_reference.state().x[2] == branch_cpu.x[2] &&
            branch_reference.state().z == branch_cpu.z &&
            branch_reference.state().c == branch_cpu.c &&
            branch_reference.state().pc == branch_cpu.pc &&
            branch_reference.state().instructions_executed == branch_cpu.instructions_executed,
            "Blood and C++ B.cond/NZCV control-flow states diverged");

    // TBZ taken followed by TBNZ not-taken; compare Blood DLL and reference interpreter.
    constexpr std::uint64_t test_branch_base = base + 0x3000;
    std::vector<std::uint8_t> test_branch_memory(64, 0);
    put32(test_branch_memory, 0, 0x36000040u);
    put32(test_branch_memory, 4, 0xD2800021u);
    put32(test_branch_memory, 8, 0x37080040u);
    put32(test_branch_memory, 12, 0xD2800042u);
    put32(test_branch_memory, 16, 0xD4000001u);
    atl::arm64::CpuState test_branch_cpu{};
    test_branch_cpu.pc = test_branch_base;
    const auto test_branch_result = backend.run(test_branch_cpu, test_branch_memory, test_branch_base, 16);
    std::vector<std::uint8_t> test_branch_reference_memory(64, 0);
    put32(test_branch_reference_memory, 0, 0x36000040u);
    put32(test_branch_reference_memory, 4, 0xD2800021u);
    put32(test_branch_reference_memory, 8, 0x37080040u);
    put32(test_branch_reference_memory, 12, 0xD2800042u);
    put32(test_branch_reference_memory, 16, 0xD4000001u);
    atl::arm64::Interpreter test_branch_reference(test_branch_base, test_branch_reference_memory);
    const auto test_branch_reference_result = test_branch_reference.run(16);
    require(test_branch_result.halted && test_branch_result.instructions == 4 &&
            test_branch_reference_result.halted &&
            test_branch_reference_result.instructions == test_branch_result.instructions &&
            test_branch_cpu.x[1] == 0u && test_branch_cpu.x[2] == 2u &&
            test_branch_cpu.pc == test_branch_base + 20u &&
            test_branch_reference.state().x[1] == test_branch_cpu.x[1] &&
            test_branch_reference.state().x[2] == test_branch_cpu.x[2] &&
            test_branch_reference.state().pc == test_branch_cpu.pc,
            "Blood and C++ TBZ/TBNZ control-flow states diverged");


    // Actual Blood DLL differential test for conditional select, data-processing
    // two-source operations and multiply-accumulate instructions.
    constexpr std::uint64_t extended_integer_base = base + 0x4000;
    std::vector<std::uint8_t> extended_integer_memory(128, 0);
    const std::uint32_t extended_integer_ops[] = {
      0xF100001Fu, 0xD2800101u, 0xD2800042u, 0xD2800032u, 0x9A820023u, 0x9A821424u,
      0xDA820025u, 0xDA821426u, 0x9AC20827u, 0x9AC20C28u, 0x9AC22029u,
      0x9AC2242Au, 0x9AC2282Bu, 0x9AC22E4Cu, 0x9B020C2Du, 0x9B028C2Eu,
      0x5280000Fu, 0x510021EFu, 0x1AC20DF0u, 0x1AC209F1u, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(extended_integer_ops); ++i)
      put32(extended_integer_memory, i * 4, extended_integer_ops[i]);
    auto extended_integer_reference_memory = extended_integer_memory;
    atl::arm64::Interpreter extended_integer_reference(extended_integer_base, extended_integer_reference_memory);
    const auto extended_integer_reference_result = extended_integer_reference.run(32);
    atl::arm64::CpuState extended_integer_cpu{};
    extended_integer_cpu.pc = extended_integer_base;
    const auto extended_integer_result = backend.run(extended_integer_cpu, extended_integer_memory,
                                                      extended_integer_base, 32);
    require(extended_integer_result.halted && extended_integer_reference_result.halted &&
            extended_integer_result.instructions == 21 &&
            extended_integer_result.instructions == extended_integer_reference_result.instructions,
            "Blood conditional-select/multiply/divide/variable-shift sequence did not retire 21 instructions");
    const std::uint64_t expected_registers[] = {
      8u, 3u, 8u, 0xfffffffffffffffeull, 4u, 4u, 32u, 2u, 2u,
      0x4000000000000000ull, 24u, 0xfffffffffffffff8ull,
      0xfffffff8ull, 0xfffffffcull, 0x7ffffffcull, 1u
    };
    const unsigned register_ids[] = {3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18};
    for (std::size_t i = 0; i < std::size(expected_registers); ++i) {
      const auto reg = register_ids[i];
      if (extended_integer_cpu.x[reg] != expected_registers[i] ||
          extended_integer_reference.state().x[reg] != expected_registers[i]) {
        std::cerr << "extended instruction mismatch: x" << reg
                  << " Blood=" << extended_integer_cpu.x[reg]
                  << " C++=" << extended_integer_reference.state().x[reg]
                  << " expected=" << expected_registers[i] << '\n';
      }
      require(extended_integer_cpu.x[reg] == expected_registers[i],
              "Blood extended ARM64 integer instruction known-answer mismatch");
      require(extended_integer_reference.state().x[reg] == expected_registers[i],
              "C++ reference extended ARM64 integer instruction known-answer mismatch");
    }
    require(extended_integer_cpu.n == extended_integer_reference.state().n &&
            extended_integer_cpu.z == extended_integer_reference.state().z &&
            extended_integer_cpu.c == extended_integer_reference.state().c &&
            extended_integer_cpu.v == extended_integer_reference.state().v &&
            extended_integer_cpu.pc == extended_integer_reference.state().pc &&
            extended_integer_cpu.instructions_executed == extended_integer_reference.state().instructions_executed,
            "Blood and C++ extended ARM64 integer state diverged");

    std::vector<std::uint8_t> divide_zero_memory(16, 0);
    put32(divide_zero_memory, 0, 0x9AC20820u); // UDIV X0, X1, X2
    put32(divide_zero_memory, 4, 0xD4000001u);
    atl::arm64::CpuState divide_zero_cpu{};
    divide_zero_cpu.pc = base + 0x5000;
    divide_zero_cpu.x[1] = 99;
    auto divide_zero_reference_memory = divide_zero_memory;
    atl::arm64::Interpreter divide_zero_reference(base + 0x5000, divide_zero_reference_memory);
    divide_zero_reference.state().x[1] = 99;
    const auto divide_zero_result = backend.run(divide_zero_cpu, divide_zero_memory, base + 0x5000, 4);
    const auto divide_zero_expected = divide_zero_reference.run(4);
    require(divide_zero_result.halted && divide_zero_expected.halted &&
            divide_zero_cpu.x[0] == 0 && divide_zero_reference.state().x[0] == 0,
            "Blood and C++ divide-by-zero behavior diverged");

    // Blood DLL differential test for logical-immediate bitmask operations.
    constexpr std::uint64_t logical_immediate_base = base + 0x6000;
    std::vector<std::uint8_t> logical_immediate_memory(32, 0);
    const std::uint32_t logical_immediate_ops[] = {
      0x92089C20u, 0xB2009C23u, 0xD2407C24u, 0x52800001u, 0x72001C25u, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(logical_immediate_ops); ++i)
      put32(logical_immediate_memory, i * 4, logical_immediate_ops[i]);
    auto logical_immediate_reference_memory = logical_immediate_memory;
    atl::arm64::Interpreter logical_immediate_reference(logical_immediate_base, logical_immediate_reference_memory);
    logical_immediate_reference.state().x[1] = 0x123456789ABCDEF0ull;
    logical_immediate_reference.state().n = true;
    logical_immediate_reference.state().z = false;
    logical_immediate_reference.state().c = true;
    logical_immediate_reference.state().v = true;
    const auto logical_immediate_expected = logical_immediate_reference.run(8);
    atl::arm64::CpuState logical_immediate_cpu{};
    logical_immediate_cpu.pc = logical_immediate_base;
    logical_immediate_cpu.x[1] = 0x123456789ABCDEF0ull;
    logical_immediate_cpu.n = true;
    logical_immediate_cpu.z = false;
    logical_immediate_cpu.c = true;
    logical_immediate_cpu.v = true;
    const auto logical_immediate_result = backend.run(logical_immediate_cpu, logical_immediate_memory,
                                                       logical_immediate_base, 8);
    require(logical_immediate_result.halted && logical_immediate_expected.halted &&
            logical_immediate_result.instructions == 6 &&
            logical_immediate_result.instructions == logical_immediate_expected.instructions &&
            logical_immediate_cpu.x[0] == 0x120056009A00DE00ull &&
            logical_immediate_cpu.x[3] == 0x12FF56FF9AFFDEFFull &&
            logical_immediate_cpu.x[4] == 0x123456786543210Full &&
            logical_immediate_cpu.x[5] == 0 &&
            logical_immediate_cpu.n == logical_immediate_reference.state().n &&
            logical_immediate_cpu.z == logical_immediate_reference.state().z &&
            logical_immediate_cpu.c == logical_immediate_reference.state().c &&
            logical_immediate_cpu.v == logical_immediate_reference.state().v &&
            logical_immediate_cpu.pc == logical_immediate_reference.state().pc &&
            logical_immediate_cpu.instructions_executed == logical_immediate_reference.state().instructions_executed,
            "Blood logical-immediate bitmask execution diverged from C++ reference");

    // Blood DLL differential test for extended-register arithmetic and SP addressing.
    constexpr std::uint64_t extended_register_base = base + 0x7000;
    std::vector<std::uint8_t> extended_register_memory(32, 0);
    const std::uint32_t extended_register_ops[] = {
      0x8B224020u, 0xAB25C883u, 0xCB2804E6u, 0x6B2BA149u, 0x8B2C4FFFu, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(extended_register_ops); ++i)
      put32(extended_register_memory, i * 4, extended_register_ops[i]);
    auto extended_register_reference_memory = extended_register_memory;
    atl::arm64::Interpreter extended_register_reference(extended_register_base, extended_register_reference_memory);
    atl::arm64::CpuState extended_register_cpu{};
    extended_register_cpu.pc = extended_register_base;
    for (auto* state : {&extended_register_reference.state(), &extended_register_cpu}) {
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
    const auto extended_register_result = backend.run(extended_register_cpu, extended_register_memory,
                                                       extended_register_base, 8);
    require(extended_register_result.halted && extended_register_expected.halted &&
            extended_register_result.instructions == 6 &&
            extended_register_result.instructions == extended_register_expected.instructions &&
            extended_register_cpu.x[0] == 0x10000000Full &&
            extended_register_cpu.x[3] == 1u &&
            extended_register_cpu.x[6] == 0xFFFFFFFFFFFFFE16ull &&
            extended_register_cpu.x[9] == 32867u &&
            extended_register_cpu.sp == 1024u &&
            extended_register_cpu.n == extended_register_reference.state().n &&
            extended_register_cpu.z == extended_register_reference.state().z &&
            extended_register_cpu.c == extended_register_reference.state().c &&
            extended_register_cpu.v == extended_register_reference.state().v &&
            extended_register_cpu.pc == extended_register_reference.state().pc &&
            extended_register_cpu.instructions_executed == extended_register_reference.state().instructions_executed,
            "Blood extended-register arithmetic diverged from C++ reference");

    // Blood DLL differential test for ADC/ADCS/SBC/SBCS carry propagation.
    constexpr std::uint64_t carry_arithmetic_base = base + 0x8000;
    std::vector<std::uint8_t> carry_arithmetic_memory(24, 0);
    const std::uint32_t carry_arithmetic_ops[] = {
      0x9A020020u, 0xBA050083u, 0xDA0800E6u, 0x7A0B0149u, 0xD4000001u
    };
    for (std::size_t i = 0; i < std::size(carry_arithmetic_ops); ++i)
      put32(carry_arithmetic_memory, i * 4, carry_arithmetic_ops[i]);
    auto carry_reference_memory = carry_arithmetic_memory;
    atl::arm64::Interpreter carry_reference(carry_arithmetic_base, carry_reference_memory);
    atl::arm64::CpuState carry_cpu{};
    carry_cpu.pc = carry_arithmetic_base;
    carry_reference.state().c = true;
    carry_cpu.c = true;
    for (auto* state : {&carry_reference.state(), &carry_cpu}) {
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
    const auto carry_result = backend.run(carry_cpu, carry_arithmetic_memory, carry_arithmetic_base, 8);
    require(carry_result.halted && carry_expected.halted &&
            carry_result.instructions == 5 && carry_result.instructions == carry_expected.instructions &&
            carry_cpu.x[0] == 4u &&
            carry_cpu.x[3] == 0x8000000000000000ull &&
            carry_cpu.x[6] == 6u && carry_cpu.x[9] == 0xFFFFFFFFu &&
            carry_cpu.n == carry_reference.state().n &&
            carry_cpu.z == carry_reference.state().z &&
            carry_cpu.c == carry_reference.state().c &&
            carry_cpu.v == carry_reference.state().v &&
            carry_cpu.pc == carry_reference.state().pc &&
            carry_cpu.instructions_executed == carry_reference.state().instructions_executed,
            "Blood ADC/SBC carry propagation diverged from C++ reference");

    std::cout << "Blood AArch64 ABI, adapter and differential smoke tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
