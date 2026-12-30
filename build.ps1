param(
    [ValidateSet("all", "x64", "x86")]
    [string]$Arch = "all",
    [string]$BuildType = "Release"
)

$ErrorActionPreference = "Stop"

# Auto-discover portable toolchains (w64devkit, CMake, Ninja) if not already on PATH
$extraBins = @(
    "C:\tools\w64devkit\bin",
    "C:\tools\ninja",
    "C:\Program Files\CMake\bin"
)
if (Test-Path "C:\tools\cmake") {
    $cmakeDir = Get-ChildItem "C:\tools\cmake" -Directory -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending | Select-Object -First 1
    if ($cmakeDir -and (Test-Path (Join-Path $cmakeDir.FullName "bin\cmake.exe"))) {
        $extraBins += (Join-Path $cmakeDir.FullName "bin")
    }
}
$validExtra = $extraBins | Where-Object { Test-Path $_ }
if ($validExtra.Count -gt 0) {
    $env:PATH = (($validExtra -join ';') + ';' + $env:PATH)
}
$root = $PSScriptRoot

function Build-One([string]$a, [string]$toolchain) {
    $bdir = Join-Path $root "build\$a"
    Write-Host "=== Configuring $a ($BuildType) ===" -ForegroundColor Cyan
    cmake -S $root -B $bdir -G Ninja `
        -DCMAKE_TOOLCHAIN_FILE="$toolchain" `
        -DCMAKE_BUILD_TYPE="$BuildType"
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for $a" }

    Write-Host "=== Building $a ===" -ForegroundColor Cyan
    cmake --build $bdir
    if ($LASTEXITCODE -ne 0) { throw "Build failed for $a" }
}

if ($Arch -eq "all" -or $Arch -eq "x64") {
    Build-One "x64" (Join-Path $root "cmake\toolchain-mingw64.cmake")
}
if ($Arch -eq "all" -or $Arch -eq "x86") {
    Build-One "x86" (Join-Path $root "cmake\toolchain-mingw32.cmake")
}

# Stage unified dist/ bundle containing both x64 and x86 runtimes, proxies, injectors, CLI, GUI, companions & samples
$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force -Path "$dist\proxy\x64","$dist\proxy\x86","$dist\samples","$dist\ultraview2\x64","$dist\ultraview2\x86" | Out-Null

# Stage lightweight companion bridges (VoidTools Everything SDK + UltraView2 loaders)
if (Test-Path "$root\third_party\everything\Everything64.dll") {
    Copy-Item "$root\third_party\everything\Everything64.dll" "$dist\" -Force
}
if (Test-Path "$root\third_party\everything\Everything32.dll") {
    Copy-Item "$root\third_party\everything\Everything32.dll" "$dist\" -Force
}
if (Test-Path "$root\third_party\ultraview2") {
    Copy-Item "$root\third_party\ultraview2\*" "$dist\ultraview2\" -Recurse -Force
}

if (Test-Path "$root\build\x64\fastredirect.exe") {
    Copy-Item "$root\build\x64\fastredirect.exe" "$dist\" -Force
    Copy-Item "$root\build\x64\fastredirect_ui.exe" "$dist\" -Force
    Copy-Item "$root\build\x64\fr_runtime64.dll" "$dist\" -Force
    Copy-Item "$root\build\x64\fr_inject64.exe" "$dist\" -Force
    Copy-Item "$root\build\x64\proxy\version.dll" "$dist\proxy\x64\" -Force
    Copy-Item "$root\build\x64\legacy_gdi_app64.exe" "$dist\samples\" -Force
    Copy-Item "$root\build\x64\hardcoded_white_app64.exe" "$dist\samples\" -Force
    Copy-Item "$root\build\x64\legacy_console_app64.exe" "$dist\samples\" -Force
    if (Test-Path "$root\build\x64\avx2_sample_app64.exe") {
        Copy-Item "$root\build\x64\avx2_sample_app64.exe" "$dist\samples\" -Force
    }
}

if (Test-Path "$root\build\x86\fastredirect32.exe") {
    Copy-Item "$root\build\x86\fastredirect32.exe" "$dist\" -Force
    Copy-Item "$root\build\x86\fastredirect_ui32.exe" "$dist\" -Force
    Copy-Item "$root\build\x86\fr_runtime32.dll" "$dist\" -Force
    Copy-Item "$root\build\x86\fr_inject32.exe" "$dist\" -Force
    Copy-Item "$root\build\x86\proxy\version.dll" "$dist\proxy\x86\" -Force
    Copy-Item "$root\build\x86\legacy_gdi_app32.exe" "$dist\samples\" -Force
    Copy-Item "$root\build\x86\hardcoded_white_app32.exe" "$dist\samples\" -Force
    Copy-Item "$root\build\x86\legacy_console_app32.exe" "$dist\samples\" -Force
    if (Test-Path "$root\build\x86\avx2_sample_app32.exe") {
        Copy-Item "$root\build\x86\avx2_sample_app32.exe" "$dist\samples\" -Force
    }
}

if (Test-Path "$dist\fastredirect.exe") {
    & "$dist\fastredirect.exe" init-config "$dist\fastredirect.json" | Out-Null
}

Write-Host "=== Build and dist/ staging completed successfully ===" -ForegroundColor Green
