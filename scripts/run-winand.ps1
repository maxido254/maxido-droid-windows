[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateScript({ Test-Path $_ -PathType Leaf })]
    [string]$ApkPath,

    [string]$RuntimeDirectory = "",

    [string[]]$AppArguments = @()
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if ($env:OS -ne "Windows_NT") {
    throw "The WinAnd backend requires native Windows 10/11 x64."
}
if ([System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString() -ne "X64") {
    throw "The pinned WinAnd backend currently targets Windows x64."
}

$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))
$buildRoot = Join-Path $repoRoot "build\winand-backend\build"
$winandExe = Join-Path $buildRoot "winand\bin\winand.exe"

if ([string]::IsNullOrWhiteSpace($RuntimeDirectory)) {
    $RuntimeDirectory = Join-Path $buildRoot "winandsys\bin"
}
$RuntimeDirectory = [System.IO.Path]::GetFullPath($RuntimeDirectory)
$ApkPath = (Resolve-Path -LiteralPath $ApkPath).Path

if (-not (Test-Path $winandExe -PathType Leaf)) {
    throw "WinAnd CLI was not found at '$winandExe'. First run .\scripts\build-winand.ps1 from the repository root."
}
if (-not (Test-Path (Join-Path $RuntimeDirectory "winandsys.exe") -PathType Leaf)) {
    throw "WinAndSys was not found in '$RuntimeDirectory'. Build the full backend and Android system image first."
}
if (-not (Test-Path (Join-Path $RuntimeDirectory "android\framework-bundle.bin") -PathType Leaf)) {
    throw "The Android framework bundle is missing from '$RuntimeDirectory\android'. A source-only build cannot launch APKs."
}

Write-Host "APK:       $ApkPath"
Write-Host "WinAnd:    $winandExe"
Write-Host "WinAndSys: $RuntimeDirectory"
Write-Host "Guest ABI: Android x86-64"
Write-Host ""
Write-Warning "WinAnd's documented compatibility remains partial. A successful startup is not guaranteed for every APK; this does not imply ARM64 guest support."

$arguments = @("app", "run", $ApkPath, "--winandsys", $RuntimeDirectory)
if ($AppArguments.Count -gt 0) {
    $arguments += "--"
    $arguments += $AppArguments
}

& $winandExe @arguments
$exitCode = $LASTEXITCODE
if ($exitCode -ne 0) {
    throw "WinAnd exited with code $exitCode. Preserve the console output above for diagnosis."
}
