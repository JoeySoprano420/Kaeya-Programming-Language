# Native Windows host build; requires LLVM/Clang, CMake and a MSVC Windows SDK.
# Run: powershell -ExecutionPolicy Bypass -File .\build.ps1
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$target = Join-Path $PSScriptRoot 'build/native'
$compiler = if ($env:CXX) { $env:CXX } else { 'clang++' }
cmake -S . -B $target -DCMAKE_CXX_COMPILER=$compiler -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { throw 'Kaeya CMake configuration failed' }
cmake --build $target --config Release --target kaeya
if ($LASTEXITCODE -ne 0) { throw 'Kaeya Windows host compilation failed' }
$built = Join-Path $target 'Release/kaeya.exe'
if (!(Test-Path $built)) { $built = Join-Path $target 'kaeya.exe' }
if (!(Test-Path $built)) { throw 'Cannot locate compiled kaeya.exe' }
New-Item -ItemType Directory -Force -Path (Join-Path $PSScriptRoot 'build') | Out-Null
Copy-Item -Force $built (Join-Path $PSScriptRoot 'build/kaeya.exe')
Write-Host 'Kaeya Windows host compiler built: build/kaeya.exe'
