#pragma once

#include "atl/elf_inspector.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace atl::elf {

class LoaderError final : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

struct LoadOptions {
  // Address assigned to the lowest page-aligned PT_LOAD virtual address.
  std::uint64_t guest_base = 0x10000000ULL;
  std::uint64_t max_image_bytes = 256ULL * 1024ULL * 1024ULL;
  bool allow_unresolved_weak_symbols = true;
  std::function<std::optional<std::uint64_t>(const std::string&)> resolve_symbol;
};

struct LoadedImage {
  Abi abi = Abi::unknown;
  std::uint64_t guest_base = 0;
  std::uint64_t guest_load_bias = 0;
  std::uint64_t entry_point = 0;
  std::uint64_t lowest_virtual_address = 0;
  std::vector<std::uint8_t> memory;
  std::vector<std::string> needed_libraries;
  std::string soname;
  std::vector<std::string> unresolved_symbols;
  std::uint32_t relocations_applied = 0;

  [[nodiscard]] std::uint64_t address_of(std::uint64_t virtual_address) const;
  [[nodiscard]] std::uint64_t read_u64(std::uint64_t guest_address) const;
};

// Maps PT_LOAD data into a bounded guest address-space image and applies a
// deliberately limited ELF64 relocation set. This is NOT a complete Android
// dynamic linker: it does not implement TLS, IFUNC/IRELATIVE, RELRO, symbol
// versioning, linker namespaces, constructors, unwind registration or all
// architecture relocations. AArch64 code remains guest code for the ARM64
// interpreter/translator; it is never executed as an x64 Windows function.
[[nodiscard]] LoadedImage load_elf64_image(const std::vector<std::uint8_t>& file,
                                           const LoadOptions& options = {});

}  // namespace atl::elf
