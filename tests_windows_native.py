"""Static contract checks for the native Windows host target.

These checks complement (but do not replace) the CMake/CTest MSVC run on Windows.
"""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parent


class WindowsNativeContractTests(unittest.TestCase):
    def test_portable_inspector_is_separate_from_windows_host(self):
        cmake = (ROOT / "windows_native/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("project(apk_runner_windows_native", cmake)
        self.assertIn("find_package(ZLIB REQUIRED)", cmake)
        self.assertIn("add_library(atl_apk_inspector", cmake)
        self.assertIn("if(WIN32)", cmake)
        self.assertIn("add_executable(apk-runner WIN32", cmake)
        self.assertIn("Non-Windows build", cmake)

    def test_platform_layer_uses_real_windows_apis_and_matched_allocators(self):
        source = (ROOT / "windows_native/src/windows_platform.cpp").read_text(encoding="utf-8")
        for api in ("GetCurrentProcessId", "_aligned_malloc", "_aligned_free",
                    "VirtualAlloc", "VirtualFree", "_beginthreadex", "WaitForSingleObject",
                    "TlsAlloc", "TlsSetValue", "LoadLibraryExW", "GetProcAddress", "WSAStartup"):
            with self.subTest(api=api):
                self.assertIn(api, source)

    def test_host_inspects_but_does_not_claim_to_execute_apks(self):
        source = (ROOT / "windows_native/src/winmain.cpp").read_text(encoding="utf-8")
        self.assertIn("GetOpenFileNameW", source)
        self.assertIn("inspect_apk", source)
        self.assertIn("ART and Android framework are not integrated", source)
        self.assertIn("does not mean the app can execute", source)
        self.assertIn("thread_start(inspect_worker", source)
        self.assertIn("thread_join(g_inspection_thread)", source)
        self.assertIn("stage_apk", source)
        self.assertIn("Stage APK (not launch)", source)
        self.assertIn("PostMessageW", source)

    def test_apk_inspector_checks_zip_manifest_dex_and_abi(self):
        source = (ROOT / "windows_native/src/apk_inspector.cpp").read_text(encoding="utf-8")
        for marker in ("kEocdSignature", "inflateInit2", "crc32", "AndroidManifest.xml",
                       "stage_apk", "uninstall_staged_package", "package.ini",
                       "parse_binary_xml", "adler32", "DEX 041", "dex\\n", "lib/"):
            with self.subTest(marker=marker):
                self.assertIn(marker, source)

    def test_native_workflow_uses_windows_msvc_and_vcpkg(self):
        workflow = (ROOT / ".github/workflows/windows-native.yml").read_text(encoding="utf-8")
        self.assertIn("runs-on: windows-2022", workflow)
        self.assertIn("cmake -S windows_native", workflow)
        self.assertIn("VCPKG_ROOT", workflow)
        self.assertIn("ctest --test-dir build/windows-native", workflow)


    def test_runtime_foundations_have_real_elf_storage_permission_and_input_code(self):
        cmake = (ROOT / "windows_native/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("src/elf_inspector.cpp", cmake)
        self.assertIn("src/android_services.cpp", cmake)
        self.assertIn("src/input_adapter.cpp", cmake)
        self.assertIn("src/apk_asset_service.cpp", cmake)
        self.assertIn("src/network_service.cpp", cmake)
        self.assertIn("apk-native-audit", cmake)
        elf = (ROOT / "windows_native/src/elf_inspector.cpp").read_text(encoding="utf-8")
        for marker in ("kDtNeeded", "kDtSoname", "kPtLoad", "183"):
            self.assertIn(marker, elf)
        services = (ROOT / "windows_native/src/android_services.cpp").read_text(encoding="utf-8")
        self.assertIn("O_NOFOLLOW", services)
        self.assertIn("MOVEFILE_REPLACE_EXISTING", services)
        self.assertIn("register_manifest_permissions", services)
        host = (ROOT / "windows_native/src/art_host_services.cpp").read_text(encoding="utf-8")
        self.assertIn("read_file_callback", host)
        self.assertIn("permission_callback", host)
        self.assertIn("input_callback", host)
        self.assertIn("tcp_connect_callback", host)
        self.assertIn("read_asset_callback", host)
        self.assertIn("lifecycle_callback", host)

    def test_windows_media_and_art_bridge_are_explicit_components(self):
        cmake = (ROOT / "windows_native/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("src/win_media.cpp", cmake)
        self.assertIn("d3d11 dxgi xaudio2", cmake)
        media = (ROOT / "windows_native/src/win_media.cpp").read_text(encoding="utf-8")
        self.assertIn("D3D11CreateDeviceAndSwapChain", media)
        self.assertIn("XAudio2Create", media)
        bridge = (ROOT / "windows_native/include/atl/art_bridge_contract.h").read_text(encoding="utf-8")
        self.assertIn("ATL_ART_BRIDGE_ABI_VERSION", bridge)
        self.assertIn("AtlArtStartAppFn", bridge)
        self.assertIn("AtlArtTcpConnectFn", bridge)
        self.assertIn("AtlArtReadAssetFn", bridge)
        self.assertIn("AtlArtLifecycleFn", bridge)

    def test_legacy_linux_cross_probe_is_not_push_acceptance(self):
        workflow = (ROOT / ".github/workflows/probe.yml").read_text(encoding="utf-8")
        self.assertIn("manual only", workflow)
        self.assertIn("on: workflow_dispatch", workflow)
        self.assertNotIn("on: [push", workflow)


if __name__ == "__main__":
    unittest.main()
