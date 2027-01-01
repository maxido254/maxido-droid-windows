cmake_minimum_required(VERSION 3.24)
project(apk_runner_windows_native VERSION 0.7.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(ZLIB REQUIRED)

# APK container/manifest inspection is portable C++ and is unit-tested on every
# CI host. It does not execute DEX or provide Android framework semantics.
add_library(atl_apk_inspector STATIC
  src/apk_inspector.cpp
)
target_include_directories(atl_apk_inspector PUBLIC include)
target_link_libraries(atl_apk_inspector PUBLIC ZLIB::ZLIB)
target_compile_definitions(atl_apk_inspector PRIVATE NOMINMAX)

add_executable(apk-inspect src/apk_inspect_main.cpp)
target_link_libraries(apk-inspect PRIVATE atl_apk_inspector)

add_executable(apk-package src/apk_package_main.cpp)
target_link_libraries(apk-package PRIVATE atl_apk_inspector)

# Portable runtime foundations: ELF metadata inspection, app-private storage,
# permission gating, lifecycle validation and Windows-to-Android input mapping.
add_library(atl_runtime_foundations STATIC
  src/elf_inspector.cpp
  src/android_services.cpp
  src/audio_service.cpp
  src/apk_asset_service.cpp
  src/input_adapter.cpp
  src/art_bridge_contract.cpp
  src/art_host_services.cpp
  src/network_service.cpp
  src/native_library_service.cpp
  src/package_manager.cpp
  src/elf_loader.cpp
  src/arm64_interpreter.cpp
  src/arm64_linux_syscalls.cpp
  src/arm64_x64_jit.cpp
  src/blood_translation_backend.cpp
  src/binder.cpp
  src/framework_services.cpp
  src/runtime_loader.cpp
  src/jni_invocation.cpp
)
target_include_directories(atl_runtime_foundations PUBLIC include)
target_link_libraries(atl_runtime_foundations PUBLIC atl_apk_inspector ${CMAKE_DL_LIBS})
target_link_libraries(apk-package PRIVATE atl_runtime_foundations)

add_executable(apk-run src/apk_run_main.cpp)
target_link_libraries(apk-run PRIVATE atl_runtime_foundations)

# Standalone AArch64 ELF entry-point runner using the Blood translation backend.
# This is a native-code diagnostic path, not a complete Android linker or syscall runtime.
add_executable(arm64-elf-run src/arm64_elf_run_main.cpp)
target_link_libraries(arm64-elf-run PRIVATE atl_runtime_foundations)

add_executable(elf-inspect src/elf_inspect_main.cpp)
target_link_libraries(elf-inspect PRIVATE atl_runtime_foundations)

add_executable(apk-native-audit src/apk_native_audit_main.cpp)
target_link_libraries(apk-native-audit PRIVATE atl_apk_inspector atl_runtime_foundations)

add_executable(apk-native-install src/native_library_install_main.cpp)
target_link_libraries(apk-native-install PRIVATE atl_apk_inspector atl_runtime_foundations)

include(CTest)
if(BUILD_TESTING)
  add_executable(apk-inspector-tests tests/apk_inspector_tests.cpp)
  target_link_libraries(apk-inspector-tests PRIVATE atl_apk_inspector atl_runtime_foundations ZLIB::ZLIB)
  add_test(NAME apk-inspector-tests COMMAND apk-inspector-tests)

  add_executable(elf-inspector-tests tests/elf_inspector_tests.cpp)
  target_link_libraries(elf-inspector-tests PRIVATE atl_runtime_foundations)
  add_test(NAME elf-inspector-tests COMMAND elf-inspector-tests)

  add_executable(android-services-tests tests/android_services_tests.cpp)
  target_link_libraries(android-services-tests PRIVATE atl_runtime_foundations)
  add_test(NAME android-services-tests COMMAND android-services-tests)

  add_executable(input-adapter-tests tests/input_adapter_tests.cpp)
  target_link_libraries(input-adapter-tests PRIVATE atl_runtime_foundations)
  add_test(NAME input-adapter-tests COMMAND input-adapter-tests)

  add_executable(art-bridge-contract-tests tests/art_bridge_contract_tests.cpp)
  target_link_libraries(art-bridge-contract-tests PRIVATE atl_runtime_foundations)
  add_test(NAME art-bridge-contract-tests COMMAND art-bridge-contract-tests)

  add_executable(art-host-services-tests tests/art_host_services_tests.cpp)
  target_link_libraries(art-host-services-tests PRIVATE atl_runtime_foundations)
  add_test(NAME art-host-services-tests COMMAND art-host-services-tests)

  add_executable(native-library-service-tests tests/native_library_service_tests.cpp)
  target_link_libraries(native-library-service-tests PRIVATE atl_runtime_foundations ZLIB::ZLIB)
  add_test(NAME native-library-service-tests COMMAND native-library-service-tests)

  add_executable(network-service-tests tests/network_service_tests.cpp)
  target_link_libraries(network-service-tests PRIVATE atl_runtime_foundations)
  if(WIN32)
    target_link_libraries(network-service-tests PRIVATE ws2_32)
  endif()
  add_test(NAME network-service-tests COMMAND network-service-tests)


  add_executable(elf-loader-tests tests/elf_loader_tests.cpp)
  target_link_libraries(elf-loader-tests PRIVATE atl_runtime_foundations)
  add_test(NAME elf-loader-tests COMMAND elf-loader-tests)

  add_executable(arm64-interpreter-tests tests/arm64_interpreter_tests.cpp)
  target_link_libraries(arm64-interpreter-tests PRIVATE atl_runtime_foundations)
  add_test(NAME arm64-interpreter-tests COMMAND arm64-interpreter-tests)

  add_executable(arm64-x64-jit-tests tests/arm64_x64_jit_tests.cpp)
  target_link_libraries(arm64-x64-jit-tests PRIVATE atl_runtime_foundations)
  add_test(NAME arm64-x64-jit-tests COMMAND arm64-x64-jit-tests)

  add_executable(arm64-linux-syscall-tests tests/arm64_linux_syscall_tests.cpp)
  target_link_libraries(arm64-linux-syscall-tests PRIVATE atl_runtime_foundations)
  add_test(NAME arm64-linux-syscall-tests COMMAND arm64-linux-syscall-tests)

  add_executable(blood-translation-backend-tests tests/blood_translation_backend_tests.cpp)
  target_link_libraries(blood-translation-backend-tests PRIVATE atl_runtime_foundations)
  add_test(NAME blood-translation-backend-tests COMMAND blood-translation-backend-tests)
  set_tests_properties(blood-translation-backend-tests PROPERTIES SKIP_RETURN_CODE 77)

  add_executable(audio-service-tests tests/audio_service_tests.cpp)
  target_link_libraries(audio-service-tests PRIVATE atl_runtime_foundations)
  add_test(NAME audio-service-tests COMMAND audio-service-tests)

  add_executable(binder-tests tests/binder_tests.cpp)
  target_link_libraries(binder-tests PRIVATE atl_runtime_foundations)
  add_test(NAME binder-tests COMMAND binder-tests)

  add_executable(framework-services-tests tests/framework_services_tests.cpp)
  target_link_libraries(framework-services-tests PRIVATE atl_runtime_foundations)
  add_test(NAME framework-services-tests COMMAND framework-services-tests)

  add_library(mock-art-runtime SHARED tests/mock_art_runtime.cpp)
  target_include_directories(mock-art-runtime PRIVATE include)
  set_target_properties(mock-art-runtime PROPERTIES OUTPUT_NAME "atl_art_runtime_mock")

  add_executable(runtime-integration-tests tests/runtime_integration_tests.cpp)
  target_link_libraries(runtime-integration-tests PRIVATE atl_runtime_foundations)
  add_dependencies(runtime-integration-tests mock-art-runtime)
  add_test(NAME runtime-integration-tests COMMAND runtime-integration-tests $<TARGET_FILE:mock-art-runtime>)

  add_executable(art-bridge-c-header-tests tests/art_bridge_c_header_tests.c)
  target_include_directories(art-bridge-c-header-tests PRIVATE include)
  add_test(NAME art-bridge-c-header-tests COMMAND art-bridge-c-header-tests)
endif()

if(WIN32)
  if(NOT MSVC)
    message(WARNING "MSVC is the primary supported Windows toolchain; other native Windows compilers are experimental.")
  endif()

  add_library(atl_windows_platform STATIC
    src/windows_platform.cpp
    src/win_media.cpp
    src/win_graphics.cpp
  )
  target_link_libraries(atl_runtime_foundations PUBLIC ws2_32 bcrypt)

  target_include_directories(atl_windows_platform PUBLIC include)
  target_compile_definitions(atl_windows_platform PUBLIC
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    WINVER=0x0A00 _WIN32_WINNT=0x0A00
  )
  target_link_libraries(atl_windows_platform PUBLIC ws2_32 d3d11 dxgi xaudio2 ole32 uuid)

  # apk-run uses the audio pumps in win_media.cpp
  target_link_libraries(apk-run PRIVATE atl_windows_platform)

  add_executable(apk-runner WIN32 src/winmain.cpp)
  target_link_libraries(apk-runner PRIVATE atl_windows_platform atl_apk_inspector atl_runtime_foundations comdlg32)

  if(BUILD_TESTING)
    add_executable(windows-platform-tests tests/platform_tests.cpp)
    target_link_libraries(windows-platform-tests PRIVATE atl_windows_platform)
    add_test(NAME windows-platform-tests COMMAND windows-platform-tests)
  endif()

  foreach(target atl_apk_inspector apk-inspect apk-package atl_runtime_foundations elf-inspect apk-native-audit apk-native-install
                 apk-inspector-tests elf-inspector-tests android-services-tests input-adapter-tests
                 apk-run art-bridge-contract-tests art-host-services-tests network-service-tests native-library-service-tests elf-loader-tests arm64-interpreter-tests arm64-x64-jit-tests arm64-linux-syscall-tests binder-tests audio-service-tests framework-services-tests
                 mock-art-runtime runtime-integration-tests blood-translation-backend-tests atl_windows_platform apk-runner windows-platform-tests)
    if(TARGET ${target})
      # Windows SDK headers define min/max macros unless disabled. Keep these
      # definitions consistent across runtime sources and their test consumers.
      target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
      if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /EHsc /Zc:__cplusplus)
      else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
      endif()
    endif()
  endforeach()

  if(TARGET art-bridge-c-header-tests)
    target_compile_definitions(art-bridge-c-header-tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    if(MSVC)
      target_compile_options(art-bridge-c-header-tests PRIVATE /W4)
    else()
      target_compile_options(art-bridge-c-header-tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
  endif()
else()
  message(STATUS "Non-Windows build: building only the portable APK inspector and its tests; no Windows runtime is produced.")
endif()
