#include "atl/arm64_interpreter.h"

#include <limits>
#include <bit>

namespace atl::arm64 {
namespace {
std::int64_t sign_extend(std::uint64_t value, unsigned bits) {
  const std::uint64_t sign = std::uint64_t{1} << (bits - 1);
  return static_cast<std::int64_t>((value ^ sign) - sign);
}
bool matches(std::uint32_t insn, std::uint32_t mask, std::uint32_t value) {
  return (insn & mask) == value;
}
bool condition_holds(const CpuState& state, unsigned condition) {
  if (condition >= 14u) return true;
  bool result = false;
  switch (condition >> 1u) {
    case 0: result = state.z; break;                     // EQ
    case 1: result = state.c; break;                     // CS
    case 2: result = state.n; break;                     // MI
    case 3: result = state.v; break;                     // VS
    case 4: result = state.c && !state.z; break;         // HI
    case 5: result = state.n == state.v; break;          // GE
    case 6: result = !state.z && state.n == state.v; break; // GT
    default: result = true; break;                       // AL/NV
  }
  return (condition & 1u) != 0u ? !result : result;
}

bool decode_logical_immediate(bool is64, unsigned n, unsigned immr, unsigned imms,
                              std::uint64_t& result) {
  const unsigned width = is64 ? 64U : 32U;
  const unsigned selector = (n << 6U) | ((~imms) & 0x3fU);
  if (selector == 0U) return false;
  const unsigned len = std::bit_width(selector) - 1U;
  if (len == 0U) return false;
  const unsigned element_size = 1U << len;
  if (element_size > width) return false;

  const unsigned levels = element_size - 1U;
  if ((imms & levels) == levels) return false; // Reserved all-ones element.
  const unsigned s = imms & levels;
  const unsigned r = immr & levels;
  const unsigned ones = s + 1U;
  const std::uint64_t element_mask = element_size == 64U
      ? std::numeric_limits<std::uint64_t>::max()
      : ((std::uint64_t{1} << element_size) - 1U);
  const std::uint64_t ones_mask = ones == 64U
      ? std::numeric_limits<std::uint64_t>::max()
      : ((std::uint64_t{1} << ones) - 1U);
  const std::uint64_t element = r == 0U
      ? ones_mask
      : ((ones_mask >> r) | (ones_mask << (element_size - r))) & element_mask;

  result = 0;
  for (unsigned shift = 0; shift < width; shift += element_size)
    result |= element << shift;
  return true;
}
}

Interpreter::Interpreter(std::uint64_t memory_base, std::span<std::uint8_t> memory)
    : memory_base_(memory_base), memory_(memory) {
  if (memory.empty() || memory_base > std::numeric_limits<std::uint64_t>::max() - memory.size()) {
    throw CpuError("ARM64 interpreter requires a non-empty, non-overflowing guest memory range");
  }
  state_.pc = memory_base;
}

std::size_t Interpreter::offset_of(std::uint64_t address, std::size_t bytes) const {
  if (address < memory_base_) throw CpuError("guest memory access precedes mapped region");
  const auto offset = address - memory_base_;
  if (offset > memory_.size() || bytes > memory_.size() - static_cast<std::size_t>(offset)) {
    throw CpuError("guest memory access exceeds mapped region");
  }
  return static_cast<std::size_t>(offset);
}
std::uint32_t Interpreter::fetch32(std::uint64_t address) const {
  if ((address & 3U) != 0) throw CpuError("unaligned AArch64 instruction fetch");
  const auto p = offset_of(address, 4);
  return static_cast<std::uint32_t>(memory_[p]) |
      (static_cast<std::uint32_t>(memory_[p + 1]) << 8) |
      (static_cast<std::uint32_t>(memory_[p + 2]) << 16) |
      (static_cast<std::uint32_t>(memory_[p + 3]) << 24);
}
std::uint64_t Interpreter::read_memory(std::uint64_t address, unsigned bytes) const {
  if (bytes != 1 && bytes != 2 && bytes != 4 && bytes != 8) throw CpuError("unsupported guest load width");
  const auto p = offset_of(address, bytes);
  std::uint64_t value = 0;
  for (unsigned i = 0; i < bytes; ++i) value |= static_cast<std::uint64_t>(memory_[p + i]) << (i * 8);
  return value;
}
void Interpreter::write_memory(std::uint64_t address, std::uint64_t value, unsigned bytes) {
  if (bytes != 1 && bytes != 2 && bytes != 4 && bytes != 8) throw CpuError("unsupported guest store width");
  const auto p = offset_of(address, bytes);
  for (unsigned i = 0; i < bytes; ++i) memory_[p + i] = static_cast<std::uint8_t>(value >> (i * 8));
}
std::uint64_t Interpreter::reg(unsigned index, bool sp_allowed) const {
  if (index > 31) throw CpuError("invalid AArch64 register index");
  if (index == 31) return sp_allowed ? state_.sp : 0; // XZR/WZR or SP depending on instruction class.
  return state_.x[index];
}
void Interpreter::set_reg(unsigned index, std::uint64_t value, bool sp_allowed) {
  if (index > 31) throw CpuError("invalid AArch64 register index");
  if (index == 31) { if (sp_allowed) state_.sp = value; return; }
  state_.x[index] = value;
}

void Interpreter::step() {
  if (state_.halted) return;
  const auto pc = state_.pc;
  const auto insn = fetch32(pc);
  state_.pc += 4;
  const unsigned rd = insn & 31U;
  const unsigned rn = (insn >> 5) & 31U;

  if (insn == 0xD503201FU) { // NOP
  } else if (matches(insn, 0x7F800000U, 0x52800000U) || matches(insn, 0x7F800000U, 0xD2800000U)) { // MOVZ W/X
    const bool is64 = (insn >> 31) != 0;
    const unsigned shift = ((insn >> 21) & 3U) * 16U;
    const std::uint64_t imm = static_cast<std::uint64_t>((insn >> 5) & 0xffffU) << shift;
    set_reg(rd, is64 ? imm : static_cast<std::uint32_t>(imm));
  } else if (matches(insn, 0x7F800000U, 0x72800000U) || matches(insn, 0x7F800000U, 0xF2800000U)) { // MOVK W/X
    const bool is64 = (insn >> 31) != 0;
    const unsigned shift = ((insn >> 21) & 3U) * 16U;
    if (!is64 && shift >= 32) throw CpuError("MOVK shift exceeds W register width");
    const std::uint64_t mask = std::uint64_t{0xffff} << shift;
    std::uint64_t value = (reg(rd) & ~mask) | (static_cast<std::uint64_t>((insn >> 5) & 0xffffU) << shift);
    if (!is64) value = static_cast<std::uint32_t>(value);
    set_reg(rd, value);
  } else if (matches(insn, 0x1F800000U, 0x12000000U)) { // AND/ORR/EOR/ANDS logical immediate
    const bool is64 = (insn >> 31) != 0;
    const unsigned opc = (insn >> 29) & 3U;
    const unsigned n = (insn >> 22) & 1U;
    const unsigned immr = (insn >> 16) & 0x3fU;
    const unsigned imms = (insn >> 10) & 0x3fU;
    std::uint64_t immediate = 0;
    if (!decode_logical_immediate(is64, n, immr, imms, immediate))
      throw CpuError("invalid AArch64 logical-immediate bitmask");
    const std::uint64_t mask = is64 ? std::numeric_limits<std::uint64_t>::max() : 0xffffffffULL;
    const std::uint64_t left = reg(rn) & mask;
    std::uint64_t result = 0;
    if (opc == 0U || opc == 3U) result = left & immediate;
    else if (opc == 1U) result = left | immediate;
    else result = left ^ immediate;
    result &= mask;
    set_reg(rd, result);
    if (opc == 3U) {
      const unsigned width = is64 ? 64U : 32U;
      state_.n = ((result >> (width - 1U)) & 1U) != 0;
      state_.z = result == 0;
      state_.c = false;
      state_.v = false;
    }
  } else if (matches(insn, 0x1F200000U, 0x0B200000U)) { // ADD/SUB extended register W/X
    const bool is64 = (insn >> 31) != 0;
    const bool sub = (insn & (1U << 30)) != 0;
    const bool set_flags = (insn & (1U << 29)) != 0;
    const unsigned option = (insn >> 13) & 7U;
    const unsigned amount = (insn >> 10) & 7U;
    const unsigned rm = (insn >> 16) & 31U;
    if (amount > 4U || (!is64 && (option == 3U || option == 7U)))
      throw CpuError("invalid ADD/SUB extended-register option or shift");
    const unsigned source_width = (option & 3U) == 0U ? 8U :
                                  (option & 3U) == 1U ? 16U :
                                  (option & 3U) == 2U ? 32U : 64U;
    const bool sign_extend = (option & 4U) != 0U;
    const std::uint64_t source_mask = source_width == 64U
        ? std::numeric_limits<std::uint64_t>::max()
        : ((std::uint64_t{1} << source_width) - 1U);
    const std::uint64_t width_mask = is64
        ? std::numeric_limits<std::uint64_t>::max() : 0xffffffffULL;
    const std::uint64_t raw = reg(rm) & source_mask;
    std::uint64_t extended = raw;
    if (sign_extend && source_width < 64U && (raw & (std::uint64_t{1} << (source_width - 1U))) != 0U)
      extended |= ~source_mask;
    const std::uint64_t operand = (extended << amount) & width_mask;
    const std::uint64_t left = reg(rn, !set_flags) & width_mask;
    const std::uint64_t result = sub ? left - operand : left + operand;
    const std::uint64_t masked = result & width_mask;
    set_reg(rd, masked, !set_flags);
    if (set_flags) {
      const unsigned width = is64 ? 64U : 32U;
      const auto sign = std::uint64_t{1} << (width - 1U);
      state_.n = (masked & sign) != 0;
      state_.z = masked == 0;
      if (sub) {
        state_.c = left >= operand;
        state_.v = (((left ^ operand) & (left ^ masked)) & sign) != 0;
      } else {
        state_.c = masked < left;
        state_.v = (((~(left ^ operand)) & (left ^ masked)) & sign) != 0;
      }
    }
  } else if (matches(insn, 0x1F200000U, 0x0B000000U)) { // ADD/SUB shifted register W/X
    const bool is64 = (insn >> 31) != 0;
    const bool sub = (insn & (1U << 30)) != 0;
    const bool set_flags = (insn & (1U << 29)) != 0;
    const unsigned shift_type = (insn >> 22) & 3U;
    const unsigned amount = (insn >> 10) & 0x3fU;
    const unsigned rm = (insn >> 16) & 31U;
    if (shift_type == 3U || (!is64 && amount >= 32U)) throw CpuError("invalid ADD/SUB shifted-register shift");
    const std::uint64_t raw = is64 ? reg(rm) : static_cast<std::uint32_t>(reg(rm));
    std::uint64_t operand = raw;
    const unsigned width = is64 ? 64U : 32U;
    if (shift_type == 0U) operand = raw << amount;
    else if (shift_type == 1U) operand = raw >> amount;
    else if (amount != 0U) {
      if (is64) operand = static_cast<std::uint64_t>(static_cast<std::int64_t>(raw) >> amount);
      else operand = static_cast<std::uint32_t>(static_cast<std::int32_t>(raw) >> amount);
    }
    const std::uint64_t left = is64 ? reg(rn) : static_cast<std::uint32_t>(reg(rn));
    const std::uint64_t result = sub ? left - operand : left + operand;
    const std::uint64_t masked = is64 ? result : static_cast<std::uint32_t>(result);
    set_reg(rd, masked);
    if (set_flags) {
      const auto sign = std::uint64_t{1} << (width - 1U);
      state_.n = (masked & sign) != 0;
      state_.z = masked == 0;
      if (sub) {
        state_.c = left >= operand;
        state_.v = (((left ^ operand) & (left ^ masked)) & sign) != 0;
      } else {
        state_.c = (masked < left);
        state_.v = (((~(left ^ operand)) & (left ^ masked)) & sign) != 0;
      }
    }
  } else if (matches(insn, 0x1F000000U, 0x0A000000U)) { // Logical shifted register W/X
    const bool is64 = (insn >> 31) != 0;
    const unsigned opc = (insn >> 29) & 3U;
    const unsigned shift_type = (insn >> 22) & 3U;
    const unsigned amount = (insn >> 10) & 0x3fU;
    const unsigned rm = (insn >> 16) & 31U;
    const bool invert = (insn & (1U << 21)) != 0;
    if (!is64 && amount >= 32U) throw CpuError("invalid logical shifted-register shift");
    const std::uint64_t raw = is64 ? reg(rm) : static_cast<std::uint32_t>(reg(rm));
    const unsigned width = is64 ? 64U : 32U;
    std::uint64_t operand = raw;
    if (shift_type == 0U) operand = raw << amount;
    else if (shift_type == 1U) operand = raw >> amount;
    else if (shift_type == 2U && amount != 0U) {
      if (is64) operand = static_cast<std::uint64_t>(static_cast<std::int64_t>(raw) >> amount);
      else operand = static_cast<std::uint32_t>(static_cast<std::int32_t>(raw) >> amount);
    } else if (shift_type == 3U && amount != 0U) {
      operand = is64 ? ((raw >> amount) | (raw << (width - amount)))
                     : static_cast<std::uint32_t>((static_cast<std::uint32_t>(raw) >> amount) |
                         (static_cast<std::uint32_t>(raw) << (width - amount)));
    }
    if (invert) operand = ~operand;
    const std::uint64_t left = is64 ? reg(rn) : static_cast<std::uint32_t>(reg(rn));
    std::uint64_t result = 0;
    if (opc == 0U || opc == 3U) result = left & operand;
    else if (opc == 1U) result = left | operand;
    else result = left ^ operand;
    if (!is64) result = static_cast<std::uint32_t>(result);
    set_reg(rd, result);
    if (opc == 3U) {
      state_.n = ((result >> (width - 1U)) & 1U) != 0;
      state_.z = result == 0;
      state_.c = false;
      state_.v = false;
    }
  } else if (matches(insn, 0x1FE0FC00U, 0x1A000000U)) { // ADC / ADCS / SBC / SBCS
    const bool is64 = (insn >> 31) != 0;
    const bool sub = (insn & (1U << 30)) != 0;
    const bool set_flags = (insn & (1U << 29)) != 0;
    const unsigned rm = (insn >> 16) & 31U;
    const std::uint64_t width_mask = is64
        ? std::numeric_limits<std::uint64_t>::max() : 0xffffffffULL;
    const unsigned width = is64 ? 64U : 32U;
    const std::uint64_t left = reg(rn) & width_mask;
    const std::uint64_t right = reg(rm) & width_mask;
    const std::uint64_t operand = sub ? (right ^ width_mask) : right;
    const std::uint64_t carry_in = state_.c ? 1U : 0U;
    std::uint64_t result = 0;
    bool carry_out = false;
    if (is64) {
      const auto partial = left + operand;
      const bool carry_first = partial < left;
      result = partial + carry_in;
      const bool carry_second = result < partial;
      carry_out = carry_first || carry_second;
    } else {
      const auto wide = left + operand + carry_in;
      result = wide & width_mask;
      carry_out = wide > width_mask;
    }
    set_reg(rd, result & width_mask);
    if (set_flags) {
      const auto sign = std::uint64_t{1} << (width - 1U);
      state_.n = ((result & sign) != 0U);
      state_.z = ((result & width_mask) == 0U);
      state_.c = carry_out;
      state_.v = (((~(left ^ operand)) & (left ^ result)) & sign) != 0U;
    }
  } else if (matches(insn, 0x1FE00000U, 0x1A800000U)) { // CSEL / CSINC / CSINV / CSNEG
    const bool is64 = (insn >> 31) != 0;
    const auto mask = is64 ? std::numeric_limits<std::uint64_t>::max() : 0xffffffffULL;
    const unsigned condition = (insn >> 12) & 0xfU;
    const unsigned rm = (insn >> 16) & 31U;
    const unsigned mode = (((insn >> 30) & 1U) << 1) | ((insn >> 10) & 1U);
    const auto left = reg(rn) & mask;
    const auto right = reg(rm) & mask;
    std::uint64_t result = left;
    if (!condition_holds(state_, condition)) {
      if (mode == 0U) result = right;
      else if (mode == 1U) result = (right + 1U) & mask;
      else if (mode == 2U) result = (~right) & mask;
      else result = (std::uint64_t{0} - right) & mask;
    }
    set_reg(rd, result);
  } else if (matches(insn, 0x7FE00000U, 0x1AC00000U)) { // UDIV / SDIV / variable shifts
    const bool is64 = (insn >> 31) != 0;
    const unsigned operation = (insn >> 10) & 0x3fU;
    const unsigned rm = (insn >> 16) & 31U;
    const unsigned width = is64 ? 64U : 32U;
    const std::uint64_t mask = is64 ? std::numeric_limits<std::uint64_t>::max() : 0xffffffffULL;
    const std::uint64_t left = reg(rn) & mask;
    const std::uint64_t right = reg(rm) & mask;
    const unsigned amount = static_cast<unsigned>(right & (width - 1U));
    std::uint64_t result = 0;
    if (operation == 0x02U) { // UDIV
      result = right == 0 ? 0 : left / right;
    } else if (operation == 0x03U) { // SDIV
      if (right != 0) {
        if (is64) {
          const auto numerator = std::bit_cast<std::int64_t>(left);
          const auto denominator = std::bit_cast<std::int64_t>(right);
          const auto quotient = numerator == std::numeric_limits<std::int64_t>::min() && denominator == -1
              ? numerator : numerator / denominator;
          result = static_cast<std::uint64_t>(quotient);
        } else {
          const auto numerator = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(left));
          const auto denominator = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(right));
          const auto quotient = numerator == std::numeric_limits<std::int32_t>::min() && denominator == -1
              ? numerator : numerator / denominator;
          result = static_cast<std::uint32_t>(quotient);
        }
      }
    } else if (operation == 0x08U) { // LSLV
      result = (left << amount) & mask;
    } else if (operation == 0x09U) { // LSRV
      result = left >> amount;
    } else if (operation == 0x0AU) { // ASRV
      if (is64) result = static_cast<std::uint64_t>(std::bit_cast<std::int64_t>(left) >> amount);
      else result = static_cast<std::uint32_t>(std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(left)) >> amount);
    } else if (operation == 0x0BU) { // RORV
      result = amount == 0U ? left : ((left >> amount) | (left << (width - amount))) & mask;
    } else {
      throw CpuError("unsupported AArch64 two-source operation");
    }
    set_reg(rd, result & mask);
  } else if (matches(insn, 0x7FE00000U, 0x1B000000U)) { // MADD / MSUB
    const bool is64 = (insn >> 31) != 0;
    const unsigned rm = (insn >> 16) & 31U;
    const unsigned ra = (insn >> 10) & 31U;
    const std::uint64_t mask = is64 ? std::numeric_limits<std::uint64_t>::max() : 0xffffffffULL;
    const auto lhs = reg(rn) & mask;
    const auto rhs = reg(rm) & mask;
    const auto addend = reg(ra) & mask;
    const auto product = (lhs * rhs) & mask;
    const auto result = (insn & (1U << 15)) != 0
        ? (addend - product) & mask
        : (product + addend) & mask;
    set_reg(rd, result);
  } else if (matches(insn, 0x1F000000U, 0x11000000U)) { // ADD/SUB immediate W/X
    const bool is64 = (insn >> 31) != 0;
    const bool sub = (insn & (1U << 30)) != 0;
    const bool set_flags = (insn & (1U << 29)) != 0;
    const unsigned shift = (insn & (1U << 22)) ? 12U : 0U;
    const std::uint64_t immediate = static_cast<std::uint64_t>((insn >> 10) & 0xfffU) << shift;
    const auto left = reg(rn, !set_flags);
    const std::uint64_t result = sub ? left - immediate : left + immediate;
    const std::uint64_t masked = is64 ? result : static_cast<std::uint32_t>(result);
    set_reg(rd, masked, !set_flags);
    if (set_flags) {
      const auto a = is64 ? left : static_cast<std::uint32_t>(left);
      const auto b = is64 ? immediate : static_cast<std::uint32_t>(immediate);
      state_.z = masked == 0;
      state_.n = is64 ? ((masked >> 63) != 0) : ((masked >> 31) != 0);
      if (sub) {
        state_.c = a >= b;
        state_.v = (((a ^ b) & (a ^ masked)) >> (is64 ? 63 : 31)) != 0;
      } else {
        state_.c = masked < a;
        state_.v = (((~(a ^ b)) & (a ^ masked)) >> (is64 ? 63 : 31)) != 0;
      }
    }
  } else if (matches(insn, 0xFF000010U, 0x54000000U)) { // B.cond
    const unsigned condition = insn & 0xfu;
    if (condition_holds(state_, condition)) {
      const auto displacement = sign_extend((insn >> 5) & 0x7ffffu, 19) * 4;
      state_.pc = static_cast<std::uint64_t>(static_cast<std::int64_t>(pc) + displacement);
    }
  } else if (matches(insn, 0x7E000000U, 0x36000000U)) { // TBZ / TBNZ
    const bool nonzero = (insn & (1u << 24)) != 0;
    const unsigned bit = ((insn >> 26) & 0x20u) | ((insn >> 19) & 0x1fu);
    const bool set = (reg(rd) & (std::uint64_t{1} << bit)) != 0;
    if (set == nonzero) {
      const auto displacement = sign_extend((insn >> 5) & 0x3fffu, 14) * 4;
      state_.pc = static_cast<std::uint64_t>(static_cast<std::int64_t>(pc) + displacement);
    }
  } else if (matches(insn, 0x7C000000U, 0x14000000U)) { // B / BL
    const auto displacement = sign_extend(insn & 0x03ffffffU, 26) << 2;
    if ((insn & 0x80000000U) != 0) state_.x[30] = pc + 4;
    state_.pc = static_cast<std::uint64_t>(static_cast<std::int64_t>(pc) + displacement);
  } else if (matches(insn, 0xFFFFFC1FU, 0xD65F0000U)) { // RET Xn
    state_.pc = reg(rn);
  } else if (matches(insn, 0xFFFFFC1FU, 0xD61F0000U)) { // BR Xn
    state_.pc = reg(rn);
  } else if (matches(insn, 0x7E000000U, 0x34000000U)) { // CBZ/CBNZ W/X
    const bool is64 = (insn >> 31) != 0;
    const bool nonzero = (insn & (1U << 24)) != 0;
    const auto value = is64 ? reg(rd) : static_cast<std::uint32_t>(reg(rd));
    if ((value == 0) != nonzero) {
      const std::uint64_t imm19 = (insn >> 5) & 0x7ffffU;
      const auto displacement = sign_extend(imm19, 19) << 2;
      state_.pc = static_cast<std::uint64_t>(static_cast<std::int64_t>(pc) + displacement);
    }
  } else if (matches(insn, 0x9F000000U, 0x10000000U)) { // ADR
    const std::uint64_t immlo = (insn >> 29) & 3U;
    const std::uint64_t immhi = (insn >> 5) & 0x7ffffU;
    const auto imm = sign_extend((immhi << 2) | immlo, 21);
    set_reg(rd, static_cast<std::uint64_t>(static_cast<std::int64_t>(pc) + imm));
  } else if (matches(insn, 0x9F000000U, 0x90000000U)) { // ADRP
    const std::uint64_t immlo = (insn >> 29) & 3U;
    const std::uint64_t immhi = (insn >> 5) & 0x7ffffU;
    const auto imm = sign_extend((immhi << 2) | immlo, 21) << 12;
    const auto page = pc & ~std::uint64_t{0xfff};
    set_reg(rd, static_cast<std::uint64_t>(static_cast<std::int64_t>(page) + imm));
  } else if (matches(insn, 0x3B000000U, 0x39000000U)) { // unsigned immediate LDR/STR B/H/W/X
    const unsigned size_log2 = (insn >> 30) & 3U;
    const unsigned bytes = 1U << size_log2;
    const bool load = (insn & (1U << 22)) != 0;
    const std::uint64_t imm12 = (insn >> 10) & 0xfffU;
    const auto address = reg(rn, true) + (imm12 << size_log2);
    if (load) set_reg(rd, read_memory(address, bytes));
    else write_memory(address, reg(rd), bytes);
  } else if ((insn & 0xFFE0001FU) == 0xD4000001U || (insn & 0xFFE0001FU) == 0xD4200000U) { // SVC/BRK host boundary
    state_.halted = true;
  } else {
    throw CpuError("unsupported AArch64 instruction 0x" + [] (std::uint32_t value) {
      constexpr char hex[] = "0123456789abcdef"; std::string out(8, '0');
      for (int i = 7; i >= 0; --i) { out[static_cast<std::size_t>(i)] = hex[value & 0xfU]; value >>= 4; }
      return out;
    }(insn) + " at guest PC 0x" + std::to_string(pc));
  }
  ++state_.instructions_executed;
}

RunResult Interpreter::run(std::uint64_t instruction_budget) {
  if (instruction_budget == 0) throw CpuError("instruction budget must be nonzero");
  const auto start = state_.instructions_executed;
  while (!state_.halted && state_.instructions_executed - start < instruction_budget) step();
  const auto executed = state_.instructions_executed - start;
  return RunResult{executed, state_.halted, state_.halted ? "guest trap/exit instruction" : "instruction budget exhausted"};
}

}  // namespace atl::arm64
