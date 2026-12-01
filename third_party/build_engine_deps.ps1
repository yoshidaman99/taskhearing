# Builds llama.cpp + whisper.cpp (shared ggml, CUDA sm_86) once and installs them to
# third_party\engine. Takes 20-40 minutes the first time (CUDA kernels). Re-run only when the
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
$ErrorActionPreference = 'Stop'
$env:CUDA_PATH = "${env:ProgramFiles}\NVIDIA GPU Computing Toolkit\CUDA\v13.4"
$env:PATH = "$env:CUDA_PATH\bin;$env:PATH"

cmake -S $src -B $bld -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$dst" `
    -DCMAKE_CUDA_COMPILER="$env:CUDA_PATH\bin\nvcc.exe"
if ($LASTEXITCODE) { throw "configure failed" }
cmake --build $bld --parallel
if ($LASTEXITCODE) { throw "build failed" }
cmake --install $bld
if ($LASTEXITCODE) { throw "install failed" }
Write-Host "Installed to $dst"
