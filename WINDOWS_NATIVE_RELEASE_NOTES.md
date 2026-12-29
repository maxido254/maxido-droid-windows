# Windows-native foundation release notes

## Included

- Added `windows_native/`, a dedicated native Windows x64 CMake project.
- Added a Win32 desktop host with APK file selection and truthful runtime status.
- Added explicit ART 32-bit PID type with checked conversion from Win32 `DWORD`.
- Added native virtual memory, aligned allocation, CRT-aware thread, TLS, DLL
  loader and Winsock adapters.
- Added native Windows API smoke tests.
- Added `.github/workflows/windows-native.yml` to build/test with MSVC on
  `windows-2022`.
- Demoted the Linux ART/MinGW cross-probe to manual-only legacy diagnostics.
- Updated the project README and milestone table to make Windows-native support
  the hard requirement.

## Validation in this environment

- Existing Python/Dex prototype tests: 8 unit tests passed; 5 interpreter regression cases passed.
- Native Windows C++ build: not run; this environment is Linux and has no
  Windows SDK/MSVC or MinGW compiler installed.
- Windows CI: workflow is configured but no result is available in this session.

## Not claimed

This release does not contain ART, Android framework APIs, ELF/JNI loading,
ARM translation, Android graphics/audio/media, Android storage/permissions,
or successful APK execution. The file picker is host UI only, not Android UI.
