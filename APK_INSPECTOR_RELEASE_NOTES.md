# APK Runner — native APK inspection milestone

## Added

- C++20 APK ZIP reader with bounds checks, duplicate-name detection, stored and
  raw-DEFLATE entry decoding, local/central version/flag/size validation, data
  descriptor verification, central-directory boundary checks and CRC checks.
- Correct handling of zero-length DEFLATE entries.
- Android binary manifest parser for UTF-8 and UTF-16 string pools, with strict
  encoding validation and malformed-surrogate rejection.
- Package/launcher activity, min/target SDK, literal application label and
  permissions extraction.
- DEX entry enumeration and header/version/endian/file-size/map/data bounds
  validation with Adler-32 checksums, including DEX 041 multi-logical-header container traversal.
- Native library inventory by ABI.
- Windows GUI `Inspect APK` action running on a native CRT worker thread, plus
  the `apk-inspect` CLI.
- vcpkg manifest zlib dependency and an MSVC Windows CI workflow.
- Synthetic APK tests including UTF-16, compressed manifest, bad ZIP, bad DEX,
  CRC corruption and duplicate ZIP entries.

## Validation performed here

- GCC 14 Release build with `-Werror` and strict conversion warnings: passed.
- Clang 17 Release build with `-Werror` and strict conversion warnings: passed.
- CTest Release with GCC and Clang: 1/1 passed on each compiler.
- CTest with AddressSanitizer and UndefinedBehaviorSanitizer: 1/1 passed.
- Python unittest discovery: 14/14 passed.
- DEX interpreter regression samples: 5/5 passed.
- Synthetic APK cases cover UTF-8/UTF-16 manifests, descriptor-based ZIP entries,
  empty DEFLATE entries, CRC corruption, duplicate ZIP names, invalid DEX,
  DEX 041 single/multi-header containers and ABI inventory.

## Not included / not claimed

No Windows MSVC execution was possible in this session. The reader does not
validate DEX SHA-1 signatures or all DEX map invariants. No ART VM, Android
framework, ELF/JNI loader, ARM translator, Android graphics/audio/input/media,
PackageManager, permission services or APK execution is included. The new
inspector reads package metadata only; it does not run TikTok, Payback 3 or other
Android apps.
