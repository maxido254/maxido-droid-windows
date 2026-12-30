#include "atl/blood_translation_backend.h"

#include <array>
#include <cstdlib>
#include <cstdint>
#include <iostream>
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
    std::cout << "Blood AArch64 ABI, adapter and differential smoke tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
