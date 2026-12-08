# Generates a Visual Studio solution with CMake for the newest Visual Studio installed, found
# with vswhere: build/vs2026/C64Emu.slnx for 2026, build/vs2022/C64Emu.sln for 2022.
# Open it, pick Debug or Release, and build or debug c64emu (the startup project).
# Release writes dist/c64emu.exe, Debug dist/debug/c64emu.exe, as tools/build-windows.ps1.
# The wxWidgets libraries are projects in the "Libraries" and "Third Party Libraries" folders.
#
# Run it again after adding or removing source files (CMakeLists.txt changes regenerate the
# solution on the next build by themselves). -Open opens the solution afterwards.
param([switch]$Open)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
if (!(Test-Path -LiteralPath (Join-Path $repo 'vendor/wxWidgets/CMakeLists.txt'))) {
    throw 'wxWidgets is missing: run git submodule update --init --recursive'
}
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$major = [int]((& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion) -split '\.')[0]
$generators = @{ 18 = @('Visual Studio 18 2026', 'vs2026'); 17 = @('Visual Studio 17 2022', 'vs2022') }
if (!$generators.ContainsKey($major)) { throw "No supported Visual Studio with C++ tools found (got major version '$major')" }
$generator, $dir = $generators[$major]
$build = Join-Path $repo "build/$dir"
cmake -S $repo -B $build -G $generator -A x64
if ($LASTEXITCODE) { throw 'Generating the solution failed' }
$sln = Get-ChildItem -LiteralPath $build -Filter 'C64Emu.sln*' | Sort-Object LastWriteTime | Select-Object -Last 1 -ExpandProperty FullName
Write-Host "Solution: $sln"
if ($Open) { Invoke-Item -LiteralPath $sln }
