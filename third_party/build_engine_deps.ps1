# Builds llama.cpp + whisper.cpp (shared ggml; CUDA for RTX 20/30/40/50, AVX2 CPU baseline) once
# and installs them to third_party\engine. Takes 1-2 hours the first time (CUDA kernels for four
# GPU generations; see engine_deps\CMakeLists.txt). Re-run only when the
# pinned sources in third_party\src change.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$src = Join-Path $PSScriptRoot 'engine_deps'
$bld = Join-Path $root 'build\engine_deps'
$dst = Join-Path $PSScriptRoot 'engine'

$installer = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$env:PATH = "$installer;$env:PATH"
$vs = & "$installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$ErrorActionPreference = 'Continue'
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($matches[1])" $matches[2] }
}
$env:CUDA_PATH = "${env:ProgramFiles}\NVIDIA GPU Computing Toolkit\CUDA\v13.4"
$env:PATH = "$env:CUDA_PATH\bin;$env:PATH"
if (-not (Test-Path "$env:CUDA_PATH\bin\nvcc.exe")) { throw "CUDA 13.4 not found in $env:CUDA_PATH (edit this script for another version)" }

# Stay on 'Continue' from here: CMake and nvcc print warnings to stderr, and Windows PowerShell 5.1
# turns those into errors that 'Stop' would end the script on (silently, when output is redirected).
# Success is judged by each step's exit code instead.
cmake -S $src -B $bld -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$dst" `
    -DCMAKE_CUDA_COMPILER="$env:CUDA_PATH\bin\nvcc.exe"
if ($LASTEXITCODE) { throw "configure failed" }
cmake --build $bld --parallel
if ($LASTEXITCODE) { throw "build failed" }
cmake --install $bld
if ($LASTEXITCODE) { throw "install failed" }
Write-Host "Installed to $dst"
