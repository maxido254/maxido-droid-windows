#include "atl/arm64_x64_jit.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace atl::arm64 {
namespace {
using Entry = std::uint64_t (*)(CpuState*);

std::uint32_t read32(std::span<const std::uint8_t> memory, std::size_t offset) {
  return static_cast<std::uint32_t>(memory[offset]) |
         (static_cast<std::uint32_t>(memory[offset + 1]) << 8) |
         (static_cast<std::uint32_t>(memory[offset + 2]) << 16) |
         (static_cast<std::uint32_t>(memory[offset + 3]) << 24);
}
std::int64_t sign_extend(std::uint64_t value, unsigned bits) {
  const auto sign = std::uint64_t{1} << (bits - 1);
  return static_cast<std::int64_t>((value ^ sign) - sign);
}
bool range_contains(std::uint64_t base, std::size_t size,
                    std::uint64_t address, std::size_t bytes) {
  if (address < base) return false;
  const auto offset = address - base;
  return offset <= size && bytes <= size - static_cast<std::size_t>(offset);
}
std::size_t state_offset(unsigned reg, bool sp_allowed) {
  if (reg == 31) return sp_allowed ? offsetof(CpuState, sp) : 0;
  return offsetof(CpuState, x) + reg * sizeof(std::uint64_t);
}
void put32(std::vector<std::uint8_t>& out, std::uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
}
void put64(std::vector<std::uint8_t>& out, std::uint64_t value) {
  for (unsigned i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
}
void mov_rax_imm64(std::vector<std::uint8_t>& out, std::uint64_t value) {
  out.push_back(0x48); out.push_back(0xB8); put64(out, value);
}
void mov_rdx_imm64(std::vector<std::uint8_t>& out, std::uint64_t value) {
  out.push_back(0x48); out.push_back(0xBA); put64(out, value);
}
void store_rax(std::vector<std::uint8_t>& out, std::size_t offset) {
  out.insert(out.end(), {0x48, 0x89, 0x81}); put32(out, static_cast<std::uint32_t>(offset));
}
void load_rax(std::vector<std::uint8_t>& out, std::size_t offset) {
  out.insert(out.end(), {0x48, 0x8B, 0x81}); put32(out, static_cast<std::uint32_t>(offset));
}
void load_eax(std::vector<std::uint8_t>& out, std::size_t offset) {
  out.insert(out.end(), {0x8B, 0x81}); put32(out, static_cast<std::uint32_t>(offset));
}
void write_pc(std::vector<std::uint8_t>& out, std::uint64_t pc) {
  mov_rax_imm64(out, pc); store_rax(out, offsetof(CpuState, pc));
}
void write_retired(std::vector<std::uint8_t>& out, std::uint32_t count) {
  mov_rax_imm64(out, count);
  out.push_back(0xC3);
}
}  // namespace

struct X64Jit::CodeBlock {
  void* memory = nullptr;
  std::size_t allocation = 0;
  std::uint32_t instructions = 0;
  Entry entry = nullptr;

  CodeBlock() = default;
  CodeBlock(const CodeBlock&) = delete;
  CodeBlock& operator=(const CodeBlock&) = delete;
  CodeBlock(CodeBlock&& other) noexcept
      : memory(std::exchange(other.memory, nullptr)),
        allocation(std::exchange(other.allocation, 0)),
        instructions(std::exchange(other.instructions, 0)),
        entry(std::exchange(other.entry, nullptr)) {}
  ~CodeBlock() {
    if (!memory) return;
#ifdef _WIN32
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, allocation);
#endif
  }
};

X64Jit::X64Jit(std::size_t max_block_instructions)
    : max_block_instructions_(std::clamp<std::size_t>(max_block_instructions, 1, 256)) {}
X64Jit::~X64Jit() = default;

X64Jit::CodeBlock X64Jit::compile(std::uint64_t pc,
                                  std::span<const std::uint8_t> memory,
                                  std::uint64_t base) const {
  CodeBlock block;
#if !defined(_WIN32) || !defined(_M_X64)
  (void)pc; (void)memory; (void)base;
  return block;
#else
  if ((pc & 3u) != 0) return block;
  std::vector<std::uint8_t> code;
  std::uint64_t current = pc;
  std::uint32_t count = 0;
  bool terminal = false;
  while (count < max_block_instructions_ && !terminal &&
         range_contains(base, memory.size(), current, 4)) {
    const auto offset = static_cast<std::size_t>(current - base);
    const auto insn = read32(memory, offset);
    const unsigned rd = insn & 31u;
    const unsigned rn = (insn >> 5) & 31u;
    const bool is64 = (insn >> 31) != 0;
    const auto next = current + 4;

    if (insn == 0xD503201Fu) { // NOP
      ++count; current = next; continue;
    }
    if ((insn & 0x7F800000u) == 0x52800000u) { // MOVZ
      const unsigned shift = ((insn >> 21) & 3u) * 16u;
      const std::uint64_t imm = static_cast<std::uint64_t>((insn >> 5) & 0xffffu) << shift;
      if (rd != 31) {
        mov_rax_imm64(code, is64 ? imm : static_cast<std::uint32_t>(imm));
        store_rax(code, state_offset(rd, false));
      }
      ++count; current = next; continue;
    }
    if ((insn & 0x7F800000u) == 0x72800000u) { // MOVK
      const unsigned shift = ((insn >> 21) & 3u) * 16u;
      if (!is64 && shift >= 32) break;
      if (rd != 31) {
        const auto mask = ~(std::uint64_t{0xffff} << shift);
        load_rax(code, state_offset(rd, false));
        mov_rdx_imm64(code, mask);
        code.insert(code.end(), {0x48, 0x21, 0xD0}); // and rax, rdx
        mov_rdx_imm64(code, static_cast<std::uint64_t>((insn >> 5) & 0xffffu) << shift);
        code.insert(code.end(), {0x48, 0x09, 0xD0}); // or rax, rdx
        if (!is64) code.insert(code.end(), {0x89, 0xC0}); // mov eax,eax zero-extends
        store_rax(code, state_offset(rd, false));
      }
      ++count; current = next; continue;
    }
    if ((insn & 0x1F000000u) == 0x11000000u) { // ADD/SUB immediate, non-flag-setting
      if ((insn & (1u << 29)) != 0) break;
      const bool sub = (insn & (1u << 30)) != 0;
      const unsigned shift = (insn & (1u << 22)) ? 12u : 0u;
      const std::uint32_t imm = ((insn >> 10) & 0xfffu) << shift;
      const auto source = state_offset(rn, true);
      if (is64) {
        if (rn == 31) load_rax(code, offsetof(CpuState, sp));
        else load_rax(code, source);
        code.push_back(0x48); code.push_back(sub ? 0x2D : 0x05); put32(code, imm);
      } else {
        if (rn == 31) load_eax(code, offsetof(CpuState, sp));
        else load_eax(code, source);
        code.push_back(sub ? 0x2D : 0x05); put32(code, imm);
      }
      if (rd != 31) {
        if (is64) store_rax(code, state_offset(rd, false));
        else store_rax(code, state_offset(rd, false));
      } else {
        store_rax(code, offsetof(CpuState, sp));
      }
      ++count; current = next; continue;
    }
    if ((insn & 0x1F200000u) == 0x0B000000u &&
        (insn & (1u << 29)) == 0 && ((insn >> 22) & 3u) != 3u) { // ADD/SUB shifted register, no flags
      const unsigned rm = (insn >> 16) & 31u;
      const unsigned shift = (insn >> 22) & 3u;
      const unsigned amount = (insn >> 10) & 0x3fu;
      if (is64 || amount < 32u) {
        if (rn == 31) code.insert(code.end(), {0x31, 0xC0});
        else if (is64) load_rax(code, state_offset(rn, false));
        else load_eax(code, state_offset(rn, false));
        if (rm == 31) code.insert(code.end(), {0x31, 0xD2});
        else if (is64) { code.insert(code.end(), {0x48, 0x8B, 0x91}); put32(code, static_cast<std::uint32_t>(state_offset(rm, false))); }
        else { code.insert(code.end(), {0x8B, 0x91}); put32(code, static_cast<std::uint32_t>(state_offset(rm, false))); }
        if (amount != 0u) {
          if (is64) code.push_back(0x48);
          code.insert(code.end(), {0xC1, static_cast<std::uint8_t>(0xE2u | (shift == 0u ? 0x00u : shift == 1u ? 0x08u : 0x18u)), static_cast<std::uint8_t>(amount)});
        }
        if (is64) code.insert(code.end(), {0x48, static_cast<std::uint8_t>((insn & (1u << 30)) ? 0x29 : 0x01), 0xD0});
        else code.insert(code.end(), {static_cast<std::uint8_t>((insn & (1u << 30)) ? 0x29 : 0x01), 0xD0});
        if (rd != 31) store_rax(code, state_offset(rd, false));
        ++count; current = next; continue;
      }
    }
    if ((insn & 0x1F000000u) == 0x0A000000u &&
        ((insn >> 29) & 3u) != 3u) { // AND/ORR/EOR shifted register, no flags
      const unsigned rm = (insn >> 16) & 31u;
      const unsigned shift = (insn >> 22) & 3u;
      const unsigned amount = (insn >> 10) & 0x3fu;
      const unsigned opc = (insn >> 29) & 3u;
      const bool invert = (insn & (1u << 21)) != 0;
      if (is64 || amount < 32u) {
        if (rn == 31) code.insert(code.end(), {0x31, 0xC0});
        else if (is64) load_rax(code, state_offset(rn, false));
        else load_eax(code, state_offset(rn, false));
        if (rm == 31) code.insert(code.end(), {0x31, 0xD2});
        else if (is64) { code.insert(code.end(), {0x48, 0x8B, 0x91}); put32(code, static_cast<std::uint32_t>(state_offset(rm, false))); }
        else { code.insert(code.end(), {0x8B, 0x91}); put32(code, static_cast<std::uint32_t>(state_offset(rm, false))); }
        if (amount != 0u) {
          if (is64) code.push_back(0x48);
          const auto shift_opcode = static_cast<std::uint8_t>(
              shift == 0u ? 0xE2u : shift == 1u ? 0xEAu : shift == 2u ? 0xFAu : 0xCAu);
          code.insert(code.end(), {0xC1, shift_opcode, static_cast<std::uint8_t>(amount)});
        }
        if (invert) {
          if (is64) code.insert(code.end(), {0x48, 0xF7, 0xD2}); // not rdx
          else code.insert(code.end(), {0xF7, 0xD2}); // not edx
        }
        if (is64) code.insert(code.end(), {0x48, static_cast<std::uint8_t>(opc == 0u ? 0x21 : opc == 1u ? 0x09 : 0x31), 0xD0});
        else code.insert(code.end(), {static_cast<std::uint8_t>(opc == 0u ? 0x21 : opc == 1u ? 0x09 : 0x31), 0xD0});
        if (rd != 31) store_rax(code, state_offset(rd, false));
        ++count; current = next; continue;
      }
    }
    if ((insn & 0x7C000000u) == 0x14000000u) { // B / BL
      const auto displacement = sign_extend(insn & 0x03ffffffu, 26) * 4;
      const auto target = static_cast<std::uint64_t>(static_cast<std::int64_t>(current) + displacement);
      if ((insn & 0x80000000u) != 0) {
        mov_rax_imm64(code, next); store_rax(code, offsetof(CpuState, x) + 30 * 8);
      }
      write_pc(code, target);
      ++count; terminal = true; current = target; break;
    }
    if ((insn & 0x9F000000u) == 0x10000000u ||
        (insn & 0x9F000000u) == 0x90000000u) { // ADR / ADRP
      const auto immlo = (insn >> 29) & 3u;
      const auto immhi = (insn >> 5) & 0x7ffffu;
      const auto immediate = sign_extend((immhi << 2) | immlo, 21);
      const bool page_relative = (insn & 0x80000000u) != 0;
      const auto origin = page_relative ? (current & ~std::uint64_t{0xfff}) : current;
      const auto target = static_cast<std::uint64_t>(
          static_cast<std::int64_t>(origin) + (page_relative ? immediate * 4096 : immediate));
      if (rd != 31) {
        mov_rax_imm64(code, target);
        store_rax(code, state_offset(rd, false));
      }
      ++count; current = next; continue;
    }
    if ((insn & 0x7E000000u) == 0x34000000u) { // CBZ / CBNZ
      const bool nonzero = (insn & (1u << 24)) != 0;
      const auto value_offset = state_offset(rd, false);
      if (rd == 31) code.insert(code.end(), {0x31, 0xC0});
      else if (is64) load_rax(code, value_offset);
      else load_eax(code, value_offset);
      code.insert(code.end(), {0x48, 0x85, 0xC0}); // test rax,rax
      code.insert(code.end(), {0x0F, static_cast<std::uint8_t>(nonzero ? 0x85 : 0x84)});
      const auto branch_patch = code.size(); put32(code, 0);
      write_pc(code, next);
      code.push_back(0xB8); put32(code, count + 1); code.push_back(0xC3);
      const auto target = static_cast<std::uint64_t>(
          static_cast<std::int64_t>(current) + sign_extend((insn >> 5) & 0x7ffffu, 19) * 4);
      const auto taken = code.size();
      const auto rel = static_cast<std::int32_t>(taken - (branch_patch + 4));
      std::memcpy(code.data() + branch_patch, &rel, sizeof(rel));
      write_pc(code, target);
      code.push_back(0xB8); put32(code, count + 1); code.push_back(0xC3);
      ++count; terminal = true; current = target; break;
    }
    if ((insn & 0xFFE0001Fu) == 0xD4000001u ||
        (insn & 0xFFE0001Fu) == 0xD4200000u) { // SVC / BRK
      write_pc(code, next);
      mov_rax_imm64(code, 1); // bool halted = true
      code.insert(code.end(), {0x88, 0x81}); put32(code, offsetof(CpuState, halted));
      code.push_back(0xB8); put32(code, count + 1); code.push_back(0xC3);
      ++count; terminal = true; current = next; break;
    }
    break; // interpreter fallback begins at this instruction
  }
  if (count == 0) return block;
  if (!terminal) {
    write_pc(code, current);
    write_retired(code, count);
  }
#ifdef _WIN32
  block.memory = VirtualAlloc(nullptr, code.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!block.memory) throw CpuError("VirtualAlloc failed for x64 JIT block");
  std::memcpy(block.memory, code.data(), code.size());
  DWORD old_protect = 0;
  if (!VirtualProtect(block.memory, code.size(), PAGE_EXECUTE_READ, &old_protect)) {
    VirtualFree(block.memory, 0, MEM_RELEASE); block.memory = nullptr;
    throw CpuError("VirtualProtect failed for x64 JIT block");
  }
  FlushInstructionCache(GetCurrentProcess(), block.memory, code.size());
  block.allocation = code.size();
#else
  const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
  block.allocation = ((code.size() + page - 1) / page) * page;
  block.memory = mmap(nullptr, block.allocation, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (block.memory == MAP_FAILED) { block.memory = nullptr; throw CpuError("mmap failed for x64 JIT block"); }
  std::memcpy(block.memory, code.data(), code.size());
  if (mprotect(block.memory, block.allocation, PROT_READ | PROT_EXEC) != 0) {
    munmap(block.memory, block.allocation); block.memory = nullptr;
    throw CpuError("mprotect failed for x64 JIT block");
  }
#endif
  block.instructions = count;
  block.entry = reinterpret_cast<Entry>(block.memory);
  return block;
#endif
}

RunResult X64Jit::run(CpuState& state, std::span<std::uint8_t> memory,
                      std::uint64_t base, std::uint64_t budget) {
  if (memory.empty() || base > std::numeric_limits<std::uint64_t>::max() - memory.size())
    throw CpuError("x64 JIT requires a non-empty, non-overflowing guest memory range");
  if (budget == 0) throw CpuError("instruction budget must be nonzero");
  const auto start = state.instructions_executed;
  while (!state.halted && state.instructions_executed - start < budget) {
    auto block = compile(state.pc, memory, base);
    if (block.entry) {
      const auto remaining = budget - (state.instructions_executed - start);
      if (block.instructions <= remaining) {
        const auto retired = block.entry(&state);
        if (retired != block.instructions) throw CpuError("x64 JIT block retired-count mismatch");
        state.instructions_executed += retired;
        ++compiled_blocks_;
        translated_instructions_ += retired;
        continue;
      }
    }
    Interpreter fallback(base, memory);
    fallback.state() = state;
    fallback.step();
    state = fallback.state();
  }
  const auto executed = state.instructions_executed - start;
  return RunResult{executed, state.halted,
                   state.halted ? "guest trap/exit instruction" : "instruction budget exhausted"};
}

}  // namespace atl::arm64
