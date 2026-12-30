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
