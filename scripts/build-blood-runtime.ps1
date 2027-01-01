[CmdletBinding()]
param(
    [string]$BloodExe = "blood",
    [string]$OutDir = "",
    [switch]$SkipHostSmoke
)
Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $root "build\blood-runtime"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
if (Test-Path $BloodExe) {
    $blood = (Resolve-Path $BloodExe).Path
} else {
    $cmd = Get-Command $BloodExe -ErrorAction Stop
    $blood = $cmd.Source
}
$package = Join-Path $root "blood_runtime"
$header = Join-Path $OutDir "atl_blood_runtime.h"
$dll = Join-Path $OutDir "atl_blood_runtime.dll"
Write-Host "Blood compiler: $blood"
& $blood --version
if ($LASTEXITCODE -ne 0) { throw "Blood compiler version check failed" }
Push-Location $package
try {
    & $blood test
    if ($LASTEXITCODE -ne 0) { throw "Blood runtime package tests failed" }
    & $blood build . --emit cdylib --target windows-x64 --emit-header $header -o $dll
    if ($LASTEXITCODE -ne 0) { throw "Blood runtime DLL build failed" }
} finally {
    Pop-Location
}
if (-not (Test-Path $dll)) { throw "Blood runtime DLL was not produced: $dll" }
if (-not (Test-Path $header)) { throw "Blood runtime C header was not produced: $header" }
if (-not $SkipHostSmoke) {
    $clang = Get-Command clang++ -ErrorAction Stop
    $smoke = Join-Path $OutDir "blood-runtime-smoke.exe"
    $args = @(
        "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", (Join-Path $root "windows_native\include"),
        (Join-Path $root "windows_native\src\blood_translation_backend.cpp"),
        (Join-Path $root "windows_native\src\arm64_interpreter.cpp"),
        (Join-Path $root "windows_native\tests\blood_translation_backend_tests.cpp"),
        "-o", $smoke
    )
    & $clang.Source @args
    if ($LASTEXITCODE -ne 0) { throw "Blood runtime host smoke-test compilation failed" }
    $env:ATL_BLOOD_RUNTIME_DLL = $dll
    & $smoke
    if ($LASTEXITCODE -ne 0) { throw "Blood runtime host ABI smoke test failed" }

    # Compile and exercise the actual ELF-to-Blood entry-point path with a tiny
    # synthetic AArch64 ET_DYN image. This validates ELF mapping, stack setup,
    # DLL loading and execution without pretending to boot Android/Bionic.
    $elfRunner = Join-Path $OutDir "arm64-elf-run.exe"
    $runnerArgs = @(
        "-std=c++20", "-Wall", "-Wextra", "-Werror",
        "-I", (Join-Path $root "windows_native\\include"),
        (Join-Path $root "windows_native\\src\\blood_translation_backend.cpp"),
        (Join-Path $root "windows_native\\src\\arm64_interpreter.cpp"),
        (Join-Path $root "windows_native\\src\\arm64_x64_jit.cpp"),
        (Join-Path $root "windows_native\\src\\arm64_linux_syscalls.cpp"),
        (Join-Path $root "windows_native\\src\\elf_loader.cpp"),
        (Join-Path $root "windows_native\\src\\arm64_elf_run_main.cpp"),
        "-lbcrypt",
        "-o", $elfRunner
    )
    & $clang.Source @runnerArgs
    if ($LASTEXITCODE -ne 0) { throw "Blood-backed AArch64 ELF runner compilation failed" }

    $fixturePath = Join-Path $OutDir "blood-elf-smoke.so"
    $stream = [System.IO.File]::Open($fixturePath, [System.IO.FileMode]::Create)
    $writer = [System.IO.BinaryWriter]::new($stream)
    try {
        $writer.Write([byte[]](0x7f, 0x45, 0x4c, 0x46, 2, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0))
        $writer.Write([UInt16]3)       # ET_DYN
        $writer.Write([UInt16]183)     # EM_AARCH64
        $writer.Write([UInt32]1)
        $writer.Write([UInt64]0x1000)  # entry
        $writer.Write([UInt64]64)      # program-header offset
        $writer.Write([UInt64]0)       # section-header offset
        $writer.Write([UInt32]0)
        $writer.Write([UInt16]64)
        $writer.Write([UInt16]56)
        $writer.Write([UInt16]1)
        $writer.Write([UInt16]64)
        $writer.Write([UInt16]0)
        $writer.Write([UInt16]0)
        $writer.Write([UInt32]1)       # PT_LOAD
        $writer.Write([UInt32]5)       # PF_R | PF_X
        $writer.Write([UInt64]0x1000)
        $writer.Write([UInt64]0x1000)
        $writer.Write([UInt64]0)
        $writer.Write([UInt64]56)       # 14 AArch64 instructions
        $writer.Write([UInt64]4096)
        $writer.Write([UInt64]4096)
        while ($stream.Position -lt 0x1000) { $writer.Write([byte]0) }
        # MOVZ X8,#222; MOVZ X1,#4096; MOVZ X2,#3; MOVZ X3,#34;
        # MOVZ X4,#0; SUB X4,X4,#1; MOVZ X5,#0; SVC #0 (mmap).
        # MOVZ X1,#4096; MOVZ X8,#215; SVC #0 (munmap).
        # MOVZ X8,#93; MOVZ X0,#0; SVC #0 (exit).
        # This exercises bounded allocation, unmapping, SVC resume, and guest exit.
        $writer.Write([byte[]](
            0xC8, 0x1B, 0x80, 0xD2,
            0x01, 0x00, 0x82, 0xD2,
            0x62, 0x00, 0x80, 0xD2,
            0x43, 0x04, 0x80, 0xD2,
            0x04, 0x00, 0x80, 0xD2,
            0x84, 0x04, 0x00, 0xD1,
            0x05, 0x00, 0x80, 0xD2,
            0x01, 0x00, 0x00, 0xD4,
            0x01, 0x00, 0x82, 0xD2,
            0xE8, 0x1A, 0x80, 0xD2,
            0x01, 0x00, 0x00, 0xD4,
            0xA8, 0x0B, 0x80, 0xD2,
            0x00, 0x00, 0x80, 0xD2,
            0x01, 0x00, 0x00, 0xD4
        ))
    } finally {
        $writer.Dispose()
        $stream.Dispose()
    }
    $elfOutput = & $elfRunner $fixturePath $dll --linux-syscalls 16 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Blood-backed AArch64 ELF entry-point smoke test failed: $elfOutput" }
    $elfText = ($elfOutput | Out-String)
    if ($elfText -notmatch "retired 14 instructions" -or $elfText -notmatch "halted=yes" -or
        $elfText -notmatch "guest exit/exit_group syscall" -or
        $elfText -notmatch "Guest exit status: 0") {
        throw "Blood-backed AArch64 ELF runner did not execute the fixture as expected: $elfText"
    }
    Write-Host $elfText
    $jitOutput = & $elfRunner $fixturePath --jit --linux-syscalls 16 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Windows x64 JIT ELF smoke test failed: $jitOutput" }
    $jitText = ($jitOutput | Out-String)
    if ($jitText -notmatch "x64 JIT retired 14 instructions" -or
        $jitText -notmatch "halted=yes" -or
        $jitText -notmatch "guest exit/exit_group syscall" -or
        $jitText -notmatch "Guest exit status: 0" -or
        $jitText -notmatch "translated instructions=14") {
        throw "Windows x64 JIT did not execute the fixture natively: $jitText"
    }
    Write-Host $jitText
}
Write-Host "Blood runtime build completed: $dll"
