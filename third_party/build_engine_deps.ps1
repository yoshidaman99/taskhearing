# Builds llama.cpp + whisper.cpp (shared ggml, AVX2 CPU baseline) once and installs them:
#   .\third_party\build_engine_deps.ps1           CUDA for NVIDIA RTX 20/30/40/50 -> third_party\engine
#                                                 (1-2 hours the first time: CUDA kernels for four
#                                                 GPU generations; see engine_deps\CMakeLists.txt)
#   .\third_party\build_engine_deps.ps1 -Vulkan   Vulkan for AMD Radeon (RX 400 and newer), Intel Arc
#                                                 and other Vulkan GPUs -> third_party\engine_vulkan
#                                                 (about 20 minutes; needs the Vulkan SDK)
# Re-run only when the pinned sources in third_party\src change.
param([switch]$Vulkan)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$src = Join-Path $PSScriptRoot 'engine_deps'
$gpu = if ($Vulkan) { 'vulkan' } else { 'cuda' }
$bld = Join-Path $root $(if ($Vulkan) { 'build\engine_deps_vulkan' } else { 'build\engine_deps' })
$dst = Join-Path $PSScriptRoot $(if ($Vulkan) { 'engine_vulkan' } else { 'engine' })

$installer = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$env:PATH = "$installer;$env:PATH"
$vs = & "$installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$ErrorActionPreference = 'Continue'
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($matches[1])" $matches[2] }
}
$extra = @()
if ($Vulkan) {
    # The SDK installer sets VULKAN_SDK for new shells; this one may predate it.
    if (-not $env:VULKAN_SDK) {
        $env:VULKAN_SDK = [Environment]::GetEnvironmentVariable('VULKAN_SDK', 'Machine')
        if (-not $env:VULKAN_SDK) {
            $env:VULKAN_SDK = Get-ChildItem 'C:\VulkanSDK' -Directory -ErrorAction SilentlyContinue |
                Sort-Object Name | Select-Object -Last 1 -ExpandProperty FullName
        }
    }
    if (-not $env:VULKAN_SDK -or -not (Test-Path "$env:VULKAN_SDK\Bin\glslc.exe")) {
        throw 'Vulkan SDK not found. Install it: winget install KhronosGroup.VulkanSDK'
    }
    $env:PATH = "$env:VULKAN_SDK\Bin;$env:PATH"
} else {
    $env:CUDA_PATH = "${env:ProgramFiles}\NVIDIA GPU Computing Toolkit\CUDA\v13.4"
    $env:PATH = "$env:CUDA_PATH\bin;$env:PATH"
    if (-not (Test-Path "$env:CUDA_PATH\bin\nvcc.exe")) { throw "CUDA 13.4 not found in $env:CUDA_PATH (edit this script for another version)" }
    $extra += "-DCMAKE_CUDA_COMPILER=$env:CUDA_PATH\bin\nvcc.exe"
}

# Stay on 'Continue' from here: CMake and nvcc print warnings to stderr, and Windows PowerShell 5.1
# turns those into errors that 'Stop' would end the script on (silently, when output is redirected).
# Success is judged by each step's exit code instead.
cmake -S $src -B $bld -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$dst" "-DTH_GPU=$gpu" @extra
if ($LASTEXITCODE) { throw "configure failed" }
cmake --build $bld --parallel
if ($LASTEXITCODE) { throw "build failed" }
cmake --install $bld
if ($LASTEXITCODE) { throw "install failed" }
Write-Host "Installed to $dst"
