param(
  [ValidateSet('Debug', 'Release')]
  [string]$Configuration = 'Release'
)

$ErrorActionPreference = 'Stop'
$projectDir = $PSScriptRoot
$buildDir = Join-Path $projectDir '..\build\windows-native'
$vcpkgRoot = $env:VCPKG_ROOT
if (-not $vcpkgRoot) { $vcpkgRoot = $env:VCPKG_INSTALLATION_ROOT }
if (-not $vcpkgRoot) { $vcpkgRoot = 'C:\vcpkg' }
$toolchain = Join-Path $vcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
if (-not (Test-Path $toolchain)) {
  throw "vcpkg toolchain not found at $toolchain. Install vcpkg and set VCPKG_ROOT."
}

cmake -S $projectDir -B $buildDir -A x64 `
  -DCMAKE_TOOLCHAIN_FILE="$toolchain" `
  -DVCPKG_TARGET_TRIPLET=x64-windows `
  -DBUILD_TESTING=ON
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $buildDir --config $Configuration --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

ctest --test-dir $buildDir -C $Configuration --output-on-failure
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "Native Windows application: $buildDir\$Configuration\apk-runner.exe"
Write-Host "APK inspector CLI: $buildDir\$Configuration\apk-inspect.exe"
Write-Host "APK package staging CLI: $buildDir\$Configuration\apk-package.exe"
Write-Host "ELF inspector CLI: $buildDir\$Configuration\elf-inspect.exe"
Write-Host "APK native audit CLI: $buildDir\$Configuration\apk-native-audit.exe"
Write-Host "APK native library installer: $buildDir\$Configuration\apk-native-install.exe"
