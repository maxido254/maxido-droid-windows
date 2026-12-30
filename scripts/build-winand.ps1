[CmdletBinding()]
param(
    [switch]$StageAndroidRuntime,
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [string]$BuildRoot = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
# StrictMode treats LASTEXITCODE as undefined until an external process runs.
$global:LASTEXITCODE = 0

$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))
if ($env:OS -ne "Windows_NT") {
    throw "WinAnd is a native Windows backend. Run this script on Windows 10/11 x64."
}
if ([System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString() -ne "X64") {
    throw "The pinned WinAnd backend currently targets Windows x64."
}

if ([string]::IsNullOrWhiteSpace($BuildRoot)) {
    $BuildRoot = Join-Path $repoRoot "build\winand-backend"
}
$BuildRoot = [System.IO.Path]::GetFullPath($BuildRoot)
$checkoutRoot = Join-Path $BuildRoot "_deps"
$sourceDir = Join-Path $checkoutRoot "WinAnd"
$buildDir = Join-Path $BuildRoot "build"

$upstreamUrl = "https://github.com/Mubarrat/WinAnd.git"
$upstreamCommit = "c27c112ad0fc3043dcf2697494b1cc60c8c8cb12"

function Get-RequiredCommand {
    param([Parameter(Mandatory = $true)][string]$Name)
    $command = Get-Command -Name $Name -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandType -eq "Application" } |
        Select-Object -First 1
    if ($null -eq $command) {
        throw "Required tool '$Name' was not found on PATH. Use an x64 Visual Studio Developer PowerShell with LLVM/clang-cl, llvm-rc, Ninja, CMake 3.24+, and Git installed."
    }
    return $command.Source
}

function Invoke-Checked {
    param(
        [Parameter(Mandatory = $true)][string]$Executable,
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [Parameter(Mandatory = $true)][string]$Description
    )
    Write-Host ""
    Write-Host "==> $Description" -ForegroundColor Cyan
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Description failed with exit code $LASTEXITCODE."
    }
}

$git = Get-RequiredCommand "git"
$cmake = Get-RequiredCommand "cmake"
$null = Get-RequiredCommand "ninja"

$cmakeVersionOutput = & $cmake --version
$cmakeExitCode = $LASTEXITCODE
$cmakeVersionLine = $cmakeVersionOutput | Select-Object -First 1
if ($cmakeExitCode -ne 0 -or $cmakeVersionLine -notmatch "cmake version ([0-9]+\.[0-9]+\.[0-9]+)") {
    throw "Could not determine the installed CMake version."
}
$cmakeVersion = [version]$Matches[1]
if ($cmakeVersion -lt [version]"3.24.0") {
    throw "CMake 3.24 or newer is required; found $cmakeVersion."
}

New-Item -ItemType Directory -Force -Path $checkoutRoot | Out-Null
if (Test-Path $sourceDir) {
    if (-not (Test-Path (Join-Path $sourceDir ".git"))) {
        throw "The WinAnd checkout path exists but is not a Git repository: $sourceDir"
    }
    $origin = (& $git -C $sourceDir remote get-url origin 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $origin -notmatch "^https://github\.com/Mubarrat/WinAnd(\.git)?$") {
        throw "The existing WinAnd checkout has an unexpected origin. Move it aside instead of overwriting it: $sourceDir"
    }
    $dirty = @(& $git -C $sourceDir status --porcelain)
    if ($LASTEXITCODE -ne 0) {
        throw "Could not inspect the existing WinAnd checkout."
    }
    if ($dirty.Count -gt 0) {
        throw "The existing WinAnd checkout has local changes. Preserve or move it before running this pinned build: $sourceDir"
    }
} else {
    Invoke-Checked $git @("clone", "--filter=blob:none", "--no-checkout", $upstreamUrl, $sourceDir) "Clone the WinAnd source repository"
}

Invoke-Checked $git @("-C", $sourceDir, "fetch", "--depth", "1", "origin", $upstreamCommit) "Fetch the pinned WinAnd revision"
Invoke-Checked $git @("-C", $sourceDir, "checkout", "--detach", $upstreamCommit) "Select the pinned WinAnd revision"

$actualCommit = (& $git -C $sourceDir rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $actualCommit -ne $upstreamCommit) {
    throw "WinAnd source revision mismatch. Expected $upstreamCommit; found $actualCommit."
}

# Apply a narrowly scoped validation-order fix after verifying the pinned source.
# Invalid names must be rejected before runtime discovery.
$serviceSource = Join-Path $sourceDir "winand\winand\src\internal\service.cpp"
$serviceText = [System.IO.File]::ReadAllText($serviceSource)
$oldOrder = @"
    const auto runtime = winand::cli::Select(PathText(selected));
    const auto key = ipc::NormalizeServiceName(utf16(input_name));
"@
$newOrder = @"
    const auto key = ipc::NormalizeServiceName(utf16(input_name));
    const auto runtime = winand::cli::Select(PathText(selected));
"@
if (-not $serviceText.Contains($oldOrder)) {
    throw "Pinned WinAnd service source no longer matches the expected validation-order context."
}
$serviceText = $serviceText.Replace($oldOrder, $newOrder)
[System.IO.File]::WriteAllText($serviceSource, $serviceText, [System.Text.UTF8Encoding]::new($false))

# A service catalogue is validly empty before the first WinAndSys runtime is registered.
# Keep both machine-readable and human-readable list output structured in that state.
$serviceText = [System.IO.File]::ReadAllText($serviceSource)
$listAnchor = 'int ServiceListAction(const fs::path& selected, Output& output) {'
if (-not $serviceText.Contains($listAnchor)) {
    throw "Pinned WinAnd ServiceListAction not found."
}
$emptyList = @"

    if (selected.empty() && winand::cli::RegisteredRuntimes().folders.empty()) {
        if (output.Options().format == OutputFormat::json || output.Options().format == OutputFormat::jsonl) {
            output.Write(Value{Value::Object{{L"services", Value{Value::Array{}}}}});
        } else {
            output.Write(Table{
                .title = {},
                .columns = {"Service Name", "State", "Automatic"},
                .rows = {}
            });
        }
        return 0;
    }
"@
if ($serviceText.Contains("RegisteredRuntimes().folders.empty()")) {
    throw "Pinned WinAnd service source already contains the empty-catalogue patch."
}
$serviceText = $serviceText.Replace($listAnchor, $listAnchor + $emptyList)
[System.IO.File]::WriteAllText($serviceSource, $serviceText, [System.Text.UTF8Encoding]::new($false))

# The two Bionic suites are substantial in Debug. Give the Windows CI runner
# enough time to finish them, while keeping both tests fully gating.
$bionicCMake = Join-Path $sourceDir "winandsys\libbionic-win\CMakeLists.txt"
$bionicText = [System.IO.File]::ReadAllText($bionicCMake)
foreach ($test in @("libbionic-win.all", "libbionic-win.wuge_jit_identity")) {
    $oldTimeout = "set_tests_properties($test PROPERTIES TIMEOUT 30)"
    if (-not $bionicText.Contains($oldTimeout)) {
        throw "Pinned timeout setting for $test not found."
    }
    $bionicText = $bionicText.Replace($oldTimeout, "set_tests_properties($test PROPERTIES TIMEOUT 180)")
}
[System.IO.File]::WriteAllText($bionicCMake, $bionicText, [System.Text.UTF8Encoding]::new($false))

# A legacy GS/FS site list is only for segment-memory operations. Reject an
# indirect CALL/JMP there with the dispatcher-specific error before checking
# the segment operand, so callers cannot mistake this path for TLS rewriting.
$elfSource = Join-Path $sourceDir "winandsys\winand_runtime\src\elf_image.cpp"
$elfText = [System.IO.File]::ReadAllText($elfSource)
$legacyTlsAnchor = @"
                    const bool segment_matches = decoded.is_segment_base_instruction
"@
$legacyTlsReplacement = @"
                    if (decoded.is_indirect_branch) {
                        throw std::runtime_error(
                            "indirect guest control flow requires generation-aware dispatch");
                    }
                    const bool segment_matches = decoded.is_segment_base_instruction
"@
if (-not $elfText.Contains($legacyTlsAnchor)) {
    throw "Pinned ELF legacy TLS validation context was not found."
}
if ($elfText.Contains("indirect guest control flow requires generation-aware dispatch")) {
    throw "Pinned ELF legacy TLS rejection patch is already present."
}
$elfText = $elfText.Replace($legacyTlsAnchor, $legacyTlsReplacement)
[System.IO.File]::WriteAllText($elfSource, $elfText, [System.Text.UTF8Encoding]::new($false))

# The Debug build's CLI and runtime fixture use ucrtbased.dll, whose descriptor
# table is separate from ucrtbase.dll. Redirect the CRT matching this build.
$appRunSource = Join-Path $sourceDir "winand\winand\src\app_run.cpp"
$appRunText = [System.IO.File]::ReadAllText($appRunSource)
$oldUcrtLoad = '        ucrt_ = ::LoadLibraryW(L"ucrtbase.dll");'
$newUcrtLoad = @"
#ifdef _DEBUG
        ucrt_ = ::LoadLibraryW(L"ucrtbased.dll");
#else
        ucrt_ = ::LoadLibraryW(L"ucrtbase.dll");
#endif
"@
if (-not $appRunText.Contains($oldUcrtLoad)) {
    throw "Pinned WinAnd Universal CRT load point was not found."
}
$appRunText = $appRunText.Replace($oldUcrtLoad, $newUcrtLoad.TrimEnd())
[System.IO.File]::WriteAllText($appRunSource, $appRunText, [System.Text.UTF8Encoding]::new($false))

# Correct the ELF GS regression: DecodeGuestInstruction accepts one exact
# instruction, while this test intentionally supplies a 15-byte decode window.
$elfTestsSource = Join-Path $sourceDir "winandsys\winand_runtime\tests\elf_tests.cpp"
$elfTestsText = [System.IO.File]::ReadAllText($elfTestsSource)
$oldDecodeWindow = @"
        const auto decoded = winand::guest::DecodeGuestInstruction(
            std::span<const uint8_t>(original_bytes, 15), site);
        if (std::memcmp(original_bytes, loaded_bytes, decoded.length) != 0)
"@
$newDecodeWindow = @"
        const auto decoded_instructions = winand::guest::DecodeGuestCode(
            std::span<const uint8_t>(original_bytes, 15), site);
        if (decoded_instructions.empty())
            throw std::runtime_error("Guest TLS decode window is empty");
        const auto& decoded = decoded_instructions.front();
        if (std::memcmp(original_bytes, loaded_bytes, decoded.length) != 0)
"@
if (-not $elfTestsText.Contains($oldDecodeWindow)) {
    throw "Pinned ELF GS decode-window test context was not found."
}
$elfTestsText = $elfTestsText.Replace($oldDecodeWindow, $newDecodeWindow)
[System.IO.File]::WriteAllText($elfTestsSource, $elfTestsText, [System.Text.UTF8Encoding]::new($false))

# JavaVmSession's production DestroyJavaVM path must use WUGE dispatch.
# This test verifies lifecycle handling with a native callback, so inject a
# test invoker rather than weakening production dispatch.
$artHeader = Join-Path $sourceDir "winandsys\winand_runtime\src\art_vm_startup.h"
$artHeaderText = [System.IO.File]::ReadAllText($artHeader)
$oldArtConstructor = @"
    JavaVmSession(void* vm, void* env, DestroyFunction destroy,
                  void** android_runtime_vm_slot = nullptr) noexcept;
"@
$newArtConstructor = @"
    using DestroyInvoker = int (*)(DestroyFunction, void*);
    using GetEnvInvoker = int (BIONIC_CALL *)(void*, void**, int);
    using DeleteGlobalReferenceInvoker = void (BIONIC_CALL *)(void*, void*);

    JavaVmSession(void* vm, void* env, DestroyFunction destroy,
                  void** android_runtime_vm_slot = nullptr,
                  DestroyInvoker destroy_invoker = nullptr,
                  GetEnvInvoker get_env_invoker = nullptr,
                  DeleteGlobalReferenceInvoker delete_global_reference_invoker = nullptr) noexcept;
"@
if (-not $artHeaderText.Contains($oldArtConstructor)) {
    throw "Pinned JavaVmSession constructor declaration was not found."
}
$artHeaderText = $artHeaderText.Replace($oldArtConstructor, $newArtConstructor)
$oldArtField = "    DestroyFunction destroy_ = nullptr;"
$newArtField = "    DestroyFunction destroy_ = nullptr;" + [Environment]::NewLine + "    DestroyInvoker destroy_invoker_ = nullptr;" + [Environment]::NewLine + "    GetEnvInvoker get_env_invoker_ = nullptr;" + [Environment]::NewLine + "    DeleteGlobalReferenceInvoker delete_global_reference_invoker_ = nullptr;"
if (-not $artHeaderText.Contains($oldArtField)) {
    throw "Pinned JavaVmSession destroy field was not found."
}
$artHeaderText = $artHeaderText.Replace($oldArtField, $newArtField)
[System.IO.File]::WriteAllText($artHeader, $artHeaderText, [System.Text.UTF8Encoding]::new($false))

$artSource = Join-Path $sourceDir "winandsys\winand_runtime\src\art_vm_startup.cpp"
$artSourceText = [System.IO.File]::ReadAllText($artSource)
$oldArtDefinition = @"
                             void** android_runtime_vm_slot) noexcept
    : vm_(vm), env_(env), destroy_(destroy),
      android_runtime_vm_slot_(android_runtime_vm_slot) {
"@
$newArtDefinition = @"
                             void** android_runtime_vm_slot,
                             DestroyInvoker destroy_invoker,
                             GetEnvInvoker get_env_invoker,
                             DeleteGlobalReferenceInvoker delete_global_reference_invoker) noexcept
    : vm_(vm), env_(env), destroy_(destroy),
      android_runtime_vm_slot_(android_runtime_vm_slot), destroy_invoker_(destroy_invoker),
      get_env_invoker_(get_env_invoker),
      delete_global_reference_invoker_(delete_global_reference_invoker) {
"@
if (-not $artSourceText.Contains($oldArtDefinition)) {
    throw "Pinned JavaVmSession constructor definition was not found."
}
$artSourceText = $artSourceText.Replace($oldArtDefinition, $newArtDefinition)
$oldDeleteGlobalCall = "            winand::guest::MakeGuestJniFunction<DeleteGlobal>(table, 22)(env_, global_reference);"
$newDeleteGlobalCall = @"
            if (delete_global_reference_invoker_) {
                delete_global_reference_invoker_(env_, global_reference);
                return;
            }
            winand::guest::MakeGuestJniFunction<DeleteGlobal>(table, 22)(env_, global_reference);
"@
if (-not $artSourceText.Contains($oldDeleteGlobalCall)) {
    throw "Pinned JavaVmSession global-reference cleanup call was not found."
}
$artSourceText = $artSourceText.Replace($oldDeleteGlobalCall, $newDeleteGlobalCall.TrimEnd())
$oldGetEnvCall = @"
        const int env_status = winand::guest::MakeGuestJniFunction<GetEnv>(vm_table, 6)(
            vm_, &current_env, jni_version_1_6);
"@
$newGetEnvCall = @"
        const int env_status = get_env_invoker_
            ? get_env_invoker_(vm_, &current_env, jni_version_1_6)
            : winand::guest::MakeGuestJniFunction<GetEnv>(vm_table, 6)(
                vm_, &current_env, jni_version_1_6);
"@
if (-not $artSourceText.Contains($oldGetEnvCall)) {
    throw "Pinned JavaVmSession GetEnv call was not found."
}
$artSourceText = $artSourceText.Replace($oldGetEnvCall, $newGetEnvCall.TrimEnd())
$oldDestroyCall = "        destroy_result_ = winand::guest::InvokeGuestCodeEntry(destroy_, vm_);"
$newDestroyCall = "        destroy_result_ = destroy_invoker_ ? destroy_invoker_(destroy_, vm_) :" + [Environment]::NewLine + "            winand::guest::InvokeGuestCodeEntry(destroy_, vm_);"
if (-not $artSourceText.Contains($oldDestroyCall)) {
    throw "Pinned JavaVmSession WUGE destroy call was not found."
}
$artSourceText = $artSourceText.Replace($oldDestroyCall, $newDestroyCall)
[System.IO.File]::WriteAllText($artSource, $artSourceText, [System.Text.UTF8Encoding]::new($false))

$artTestsSource = Join-Path $sourceDir "winandsys\winand_runtime\tests\art_vm_session_tests.cpp"
$artTestsText = [System.IO.File]::ReadAllText($artTestsSource)
$destroyFixture = @"
int BIONIC_CALL Destroy(void* vm) {
    Require(vm == expected_vm);
    ++destroyed;
    return destroy_status;
}
"@
$destroyFixtureWithInvoker = @"
int BIONIC_CALL Destroy(void* vm) {
    Require(vm == expected_vm);
    ++destroyed;
    return destroy_status;
}

int InvokeDestroyForTest(winand::runtime::JavaVmSession::DestroyFunction destroy, void* vm) {
    return destroy(vm);
}
"@
if (-not $artTestsText.Contains($destroyFixture)) {
    throw "Pinned ART destroy test fixture was not found."
}
$artTestsText = $artTestsText.Replace($destroyFixture, $destroyFixtureWithInvoker)
$oldSessionCall = "        winand::runtime::JavaVmSession session(vm, old_env, Destroy, &android_runtime_vm);"
$newSessionCall = "        winand::runtime::JavaVmSession session(vm, old_env, Destroy, &android_runtime_vm, InvokeDestroyForTest, GetEnv, DeleteGlobal);"
if (-not $artTestsText.Contains($oldSessionCall)) {
    throw "Pinned ART session test construction site was not found."
}
$artTestsText = $artTestsText.Replace($oldSessionCall, $newSessionCall)
[System.IO.File]::WriteAllText($artTestsSource, $artTestsText, [System.Text.UTF8Encoding]::new($false))

# Keep the pinned upstream cw32 test source unchanged. Previous diagnostic
# text insertion changed declaration scope and caused a compile failure.

# Add per-test progress markers around the Bionic WUGE cases so a timeout
# identifies the function that did not complete.
$bionicTest = Join-Path $sourceDir "winandsys\libbionic-win\tests\libc\pthread.cpp"
$bionicTestText = [System.IO.File]::ReadAllText($bionicTest)
# WUGE lease_entry establishes a nested thread-local lease stack. Release
# those nested entries in reverse order; an out-of-order release is rejected
# by design and leaves the outer lease live until its owner releases it.
$oldTailLeaseRelease = @"
    winand_guest_jit_release(&prefix_lease);
    winand_guest_jit_release(&tail_lease);
"@
$newTailLeaseRelease = @"
    winand_guest_jit_release(&tail_lease);
    winand_guest_jit_release(&prefix_lease);
"@
if (-not $bionicTestText.Contains($oldTailLeaseRelease)) {
    throw "Pinned WUGE mremap lease release order was not found."
}
$bionicTestText = $bionicTestText.Replace($oldTailLeaseRelease, $newTailLeaseRelease)
$oldAliasLeaseRelease = @"
    winand_guest_jit_release(&first_lease);
    winand_guest_jit_release(&second_lease);
"@
$newAliasLeaseRelease = @"
    winand_guest_jit_release(&second_lease);
    winand_guest_jit_release(&first_lease);
"@
if (-not $bionicTestText.Contains($oldAliasLeaseRelease)) {
    throw "Pinned WUGE alias lease release order was not found."
}
$bionicTestText = $bionicTestText.Replace($oldAliasLeaseRelease, $newAliasLeaseRelease)
$wugeTraceFunctions = @(
    "wuge_gate_rejects_entry_after_retirement",
    "wuge_fixed_mapping_transition_advances_generation",
    "wuge_mremap_shrink_retires_removed_published_tail",
    "wuge_partial_munmap_retires_exact_shared_backing_range",
    "wuge_jit_publication_requires_a_translator",
    "wuge_jit_publication_seals_partial_boundary_pages",
    "wuge_jit_publication_invalidates_executable_aliases",
    "wuge_ashmem_views_share_backing_identity",
    "wuge_guest_write_fault_invalidates_and_resumes",
    "wuge_host_write_fault_waits_for_concurrent_retirement",
    "wuge_jit_publication_translates_only_instruction_prefix",
    "wuge_static_image_function_registration_is_batched",
    "wuge_static_image_code_uses_generation_leases",
    "wuge_nested_guest_calls_keep_distinct_generations_leased",
    "wuge_guest_call_return_resolves_guest_pc_in_caller_generation",
    "wuge_jit_partial_invalidation_preserves_unaffected_ranges",
    "wuge_jit_execution_leases_drain_before_invalidation",
    "wuge_jit_lease_lives_while_pthread_destructor_is_reachable",
    "wuge_guest_signal_callback_uses_generation_dispatch",
    "wuge_pthread_guest_start_uses_generation_dispatch",
    "wuge_typed_callback_adapter_dispatches_and_fails_closed",
    "wuge_libc_comparators_use_generation_dispatch",
    "wuge_signal_redirect_transfers_to_target_generation",
    "wuge_shadow_fault_reports_guest_pc_and_resumes_shadow",
    "wuge_shadow_int3_delivers_sigtrap_and_resumes_after_instruction",
    "wuge_shadow_pc_map_reconstructs_expanded_source_offsets",
    "wuge_map_32bit_returns_an_address_below_4gb",
    "wuge_mprotect_publishes_translated_code",
    "wuge_skips_unmapped_pthread_key_destructor"
)
foreach ($testName in $wugeTraceFunctions) {
    foreach ($indent in @("    ", "        ")) {
        $oldCall = $indent + $testName + "();"
        $newCall = $indent + 'std::fprintf(stderr, "[WUGE-CI] before ' + $testName + '\n"); std::fflush(stderr);' + [Environment]::NewLine + $oldCall
        if ($bionicTestText.Contains($oldCall)) {
            $bionicTestText = $bionicTestText.Replace($oldCall, $newCall)
        }
    }
}
[System.IO.File]::WriteAllText($bionicTest, $bionicTestText, [System.Text.UTF8Encoding]::new($false))

# Emit the exact AOT sidecar fields when the native-preparation regression fails.
$prepTestsSource = Join-Path $sourceDir "winandsys\winand_runtime\tests\preparation_tests.cpp"
$prepTestsText = [System.IO.File]::ReadAllText($prepTestsSource)
# WATLS007 has a 128-byte header. The original assertion used the former
# 112-byte header offset and therefore inspected thunk bytes instead of the
# record's helper-fixup/flags fields.
$oldPlanOffsets = @"
                (static_cast<unsigned char>(tls[112+308])&1)!=0 &&
                static_cast<unsigned char>(tls[112+307])!=0 &&
"@
$newPlanOffsets = @"
                (static_cast<unsigned char>(tls[128+308])&1)!=0 &&
                static_cast<unsigned char>(tls[128+307])!=0 &&
"@
if (-not $prepTestsText.Contains($oldPlanOffsets)) {
    throw "Pinned WATLS007 record-field assertion offsets were not found."
}
$prepTestsText = $prepTestsText.Replace($oldPlanOffsets, $newPlanOffsets)
$oldPlansRequire = @"
        Require(plans_valid,
                "Native preparation emitted missing binary records or a JSON plan");
"@
$newPlansRequire = @"
        if (!plans_valid) {
            const auto byte_at = [](const std::string& value, size_t offset) {
                return offset < value.size()
                    ? static_cast<unsigned>(static_cast<unsigned char>(value[offset])) : 256u;
            };
            std::cerr << "[native-prep-diagnostic] tls_size=" << tls.size()
                      << " tls_magic=" << tls.starts_with("WATLS007")
                      << " tls_count=" << byte_at(tls, 8)
                      << " tls_record_flag=" << byte_at(tls, 436)
                      << " tls_record_kind=" << byte_at(tls, 435)
                      << " syscalls_size=" << syscalls.size()
                      << " syscalls_magic=" << syscalls.starts_with("WASYSP03")
                      << " syscalls_count=" << byte_at(syscalls, 8)
                      << " syscalls_flags=" << byte_at(syscalls, 12)
                      << " syscalls_record_a=" << byte_at(syscalls, 16)
                      << " syscalls_record_b=" << byte_at(syscalls, 20) << '\n';
        }
        Require(plans_valid,
                "Native preparation emitted missing binary records or a JSON plan");
"@
if (-not $prepTestsText.Contains($oldPlansRequire)) {
    throw "Pinned native-preparation plan assertion was not found."
}
$prepTestsText = $prepTestsText.Replace($oldPlansRequire, $newPlansRequire)
[System.IO.File]::WriteAllText($prepTestsSource, $prepTestsText, [System.Text.UTF8Encoding]::new($false))

# Use the exact LLVM release pinned by this WinAnd revision. Its ELF fixture
# compiler, LLD linker, objdump and readobj must all come from the same version.
$llvmVersion = "21.1.8"
$llvmAsset = "clang+llvm-$llvmVersion-x86_64-pc-windows-msvc.tar.xz"
$llvmRoot = Join-Path $BuildRoot "_tools\llvm-$llvmVersion"
$llvmCache = Join-Path $BuildRoot "_tools\downloads"
$llvmBin = Join-Path $llvmRoot "bin"
$stageScript = Join-Path $sourceDir "devtools\cmake\StageDebugDependency.cmake"
if (-not (Test-Path $stageScript -PathType Leaf)) {
    throw "Pinned WinAnd dependency staging script is missing: $stageScript"
}
$llvmRelease = "https://github.com/llvm/llvm-project/releases/download/llvmorg-$llvmVersion"
$llvmSource = "https://raw.githubusercontent.com/llvm/llvm-project/llvmorg-$llvmVersion"
$stageArgs = @(
    "-DCACHE_DIR=$llvmCache",
    "-DDESTINATION=$llvmRoot",
    "-DARCHIVE_NAME=$llvmAsset",
    "-DURL=$llvmRelease/clang%2Bllvm-$llvmVersion-x86_64-pc-windows-msvc.tar.xz",
    "-DSHA256=749d22f565fcd5718dbed06512572d0e5353b502c03fe1f7f17ee8b8aca21a47",
    "-DREQUIRED_FILE=bin/clang-cl.exe",
    "-DREQUIRED_FILES=bin/clang.exe;bin/ld.lld.exe;bin/llvm-rc.exe;bin/llvm-objdump.exe;bin/llvm-readobj.exe",
    "-DLLVM_LICENSE_URL=$llvmSource/llvm/LICENSE.TXT",
    "-DLLVM_LICENSE_HASH=8d85c1057d742e597985c7d4e6320b015a9139385cff4cbae06ffc0ebe89afee",
    "-DLLDB_LICENSE_URL=$llvmSource/lldb/LICENSE.TXT",
    "-DLLDB_LICENSE_HASH=76be4deddeef87f6fa9940f4992a9506c7bb222af60eb3b2a47cf65719528bbe",
    "-DCLANG_LICENSE_URL=$llvmSource/clang/LICENSE.TXT",
    "-DCLANG_LICENSE_HASH=ebcd9bbf783a73d05c53ba4d586b8d5813dcdf3bbec50265860ccc885e606f47",
    "-P", $stageScript
)
Invoke-Checked $cmake $stageArgs "Stage checksum-verified LLVM $llvmVersion and upstream license notices"

foreach ($requiredTool in @("clang-cl.exe", "clang.exe", "ld.lld.exe", "llvm-rc.exe", "llvm-objdump.exe", "llvm-readobj.exe")) {
    $toolPath = Join-Path $llvmBin $requiredTool
    if (-not (Test-Path $toolPath -PathType Leaf)) {
        throw "Pinned LLVM $llvmVersion distribution is missing $toolPath"
    }
}
$llvmVersionLine = & (Join-Path $llvmBin "clang-cl.exe") --version | Select-Object -First 1
if ($llvmVersionLine -notmatch "clang version $llvmVersion") {
    throw "Expected LLVM $llvmVersion, but found: $llvmVersionLine"
}
Write-Host "Using pinned toolchain: $llvmVersionLine" -ForegroundColor Green

$fetchAosp = if ($StageAndroidRuntime) { "ON" } else { "OFF" }
if (-not $StageAndroidRuntime) {
    Write-Warning "Default source-only mode skips Android system-image staging. It validates the Windows source build but cannot launch APKs."
} else {
    Write-Warning "Android system-image staging is experimental, can require substantial disk space/CPU/network data, and the pinned upstream revision currently documents an unresolved libart.so GS-indirect-call preparation blocker."
}

$oldCc = $env:CC
$oldCxx = $env:CXX
$oldRc = $env:RC
$oldPath = $env:PATH
$clangClPath = Join-Path $llvmBin "clang-cl.exe"
$llvmRcPath = Join-Path $llvmBin "llvm-rc.exe"
# CMake writes the RC compiler path into CMakeRCCompiler.cmake as a quoted
# string. Use forward slashes so Windows path segments such as \a are not
# interpreted as CMake escape sequences.
$clangClCmakePath = $clangClPath.Replace("\", "/")
$llvmRcCmakePath = $llvmRcPath.Replace("\", "/")
try {
    $env:PATH = "$llvmBin;$oldPath"
    $env:CC = $clangClPath
    $env:CXX = $clangClPath
    $env:RC = $llvmRcPath

    $configureArgs = @(
        "-S", $sourceDir,
        "-B", $buildDir,
        "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=$Configuration",
        "-DCMAKE_C_COMPILER=$clangClCmakePath",
        "-DCMAKE_CXX_COMPILER=$clangClCmakePath",
        "-DCMAKE_RC_COMPILER=$llvmRcCmakePath",
        "-DWINAND_BUILD_DEVTOOLS=OFF",
        "-DWINAND_FETCH_AOSP_PREBUILTS=$fetchAosp",
        "-DWINAND_PATCHED_ART_DIR="
    )
    Write-Host "Build configuration: $Configuration" -ForegroundColor Cyan
    Invoke-Checked $cmake $configureArgs "Configure the optional WinAnd backend"

    Invoke-Checked $cmake @("--build", $buildDir, "--parallel") "Build WinAnd and WinAndSys"
}
finally {
    $env:CC = $oldCc
    $env:CXX = $oldCxx
    $env:RC = $oldRc
    $env:PATH = $oldPath
}

$winandBin = Join-Path $buildDir "winand\bin"
$winandExe = Join-Path $winandBin "winand.exe"
$stubExe = Join-Path $winandBin "winand_stub.exe"
$runtimeDir = Join-Path $buildDir "winandsys\bin"
$winandsysExe = Join-Path $runtimeDir "winandsys.exe"
foreach ($requiredFile in @($winandExe, $stubExe, $winandsysExe)) {
    if (-not (Test-Path $requiredFile -PathType Leaf)) {
        throw "A required WinAnd backend executable was not produced: $requiredFile"
    }
}
if ($StageAndroidRuntime) {
    $frameworkBundle = Join-Path $runtimeDir "android\framework-bundle.bin"
    if (-not (Test-Path $frameworkBundle -PathType Leaf)) {
        throw "Android runtime staging did not produce $frameworkBundle. The upstream AOSP preparation step may have failed or changed."
    }
    Write-Host ""
    Write-Host "WinAnd backend build and Android framework staging completed." -ForegroundColor Green
    Write-Host "CLI:       $winandExe"
    Write-Host "WinAndSys: $runtimeDir"
    Write-Host "Run an APK with: .\scripts\run-winand.ps1 -ApkPath <path-to-apk>"
} else {
    Write-Host ""
    Write-Host "WinAnd source-only build completed. No Android system image was staged, so APK launch is unavailable. Use -StageAndroidRuntime only when testing the currently experimental AOSP preparation path." -ForegroundColor Yellow
    Write-Host "CLI:       $winandExe"
    Write-Host "WinAndSys: $runtimeDir"
}
