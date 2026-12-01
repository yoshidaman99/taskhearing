# Builds TaskHearing with the Visual Studio 2022 Build Tools (MSVC + bundled CMake/Ninja).
#   .\build.ps1              Release build + run tests
#   .\build.ps1 -Debug       Debug build with AddressSanitizer
#   .\build.ps1 -NoTests
#   .\build.ps1 -Vulkan      the AMD/Intel build: Vulkan engine, into build\release-vulkan
param([switch]$Debug, [switch]$NoTests, [switch]$Vulkan)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * `
      -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ build tools not found.' }
$config = if ($Debug) { 'Debug' } else { 'Release' }
$build = Join-Path $root "build\$($config.ToLower())$(if ($Vulkan) { '-vulkan' })"
$gpu = if ($Vulkan) { 'vulkan' } else { 'cuda' }
$asan = if ($Debug) { 'ON' } else { 'OFF' }

# Load the MSVC environment (vcvars64) into this PowerShell session. vcvars needs vswhere on PATH.
$env:PATH = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer;$env:PATH"
$ErrorActionPreference = 'Continue'
$envDump = cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>&1 && set"
$ErrorActionPreference = 'Stop'
if (-not ($envDump -match '^VCToolsInstallDir=')) { throw 'vcvars64.bat failed to set up MSVC.' }
foreach ($line in $envDump) { if ($line -match '^([^=]+)=(.*)$') { Set-Item "env:$($matches[1])" $matches[2] } }

cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$config" "-DTH_ASAN=$asan" "-DTH_GPU=$gpu"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
# Two jobs: more runs the compiler out of heap on this PC.
cmake --build $build -j 2
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if (-not $NoTests) {
    # Tests use throwaway keys: keep them out of the registry.
    $env:TH_KEY_REGISTRY = 'off'
    foreach ($t in 'th_tests', 'th_laya_tests', 'th_tasks_tests', 'th_focus_tests', 'th_summary_tests', 'th_voice_tests', 'th_engine_tests') {
        if (-not (Test-Path "$build\tests\$t.exe")) { continue }   # th_engine_tests needs the GPU engine
        & "$build\tests\$t.exe"
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
}
Write-Host "`nBuilt: $build\src\app\TaskHearing.exe"
