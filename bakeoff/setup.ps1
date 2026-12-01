# Creates bakeoff\.venv (Python 3.12) and installs the bake-off packages.
# Usage:  .\setup.ps1            (core: whisper.cpp, Parakeet, llama.cpp tests)
#         .\setup.ps1 -WithTorch (also PyTorch CUDA + transformers for Qwen3-ASR / Granite)
param([switch]$WithTorch)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

if (-not (Test-Path .venv)) { py -3.12 -m venv .venv }
$py = Join-Path $PSScriptRoot '.venv\Scripts\python.exe'
& $py -m pip install --upgrade pip
& $py -m pip install -r requirements.txt
if ($WithTorch) {
    & $py -m pip install torch torchaudio --index-url https://download.pytorch.org/whl/cu128
    & $py -m pip install transformers accelerate
}
Write-Host "`nDone. Use: .\.venv\Scripts\python.exe <script>.py"
