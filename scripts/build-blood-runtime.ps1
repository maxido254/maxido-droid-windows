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
}
Write-Host "Blood runtime build completed: $dll"
