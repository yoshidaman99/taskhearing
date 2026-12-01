# One-command setup for a fresh TaskHearing checkout: downloads only what the app needs.
#
#   .\setup.ps1                 Models + libraries (about 6.5 GB of downloads)
#   .\setup.ps1 -Build          ...then build the GPU engine and the app (needs VS 2022 + CUDA)
#   .\setup.ps1 -Build -Vulkan  ...the same for AMD or Intel GPUs (needs VS 2022 + the Vulkan SDK)
#   .\setup.ps1 -ModelsOnly     Just the three AI models (about 4.3 GB)
#   .\setup.ps1 -NoSafeModel    Skip Qwen3-1.7B, the fallback for GPUs under 6 GB (saves 1.3 GB)
#   .\setup.ps1 -NoQt           Skip Qt (2 GB): builds the tools and tests, not TaskHearing.exe
#
# Safe to run again: anything already there is skipped, and a broken download resumes.
# Downloads come only from Hugging Face, GitHub, NuGet and the Qt mirrors. Nothing is uploaded.
param([switch]$Build, [switch]$Vulkan, [switch]$ModelsOnly, [switch]$NoSafeModel, [switch]$NoQt)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = $PSScriptRoot
$tp = Join-Path $root 'third_party'

# Run a native program and return its exit code. Windows PowerShell 5.1 turns anything a program
# writes to stderr (curl's messages, git's notes) into an error, and 'Stop' would end the script
# on it, so relax that here and judge by the exit code instead.
function Run($exe) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try {
        & $exe @args 2>&1 | ForEach-Object {
            $line = if ($_ -is [System.Management.Automation.ErrorRecord]) { $_.Exception.Message } else { "$_" }
            if ($line -and $line.Trim() -and $line -ne 'System.Management.Automation.RemoteException') { Write-Host "   $line" }
        }
    } finally { $ErrorActionPreference = $old }
    return $LASTEXITCODE
}

function Step($text) { Write-Host "`n== $text" -ForegroundColor Cyan }
function Have($text) { Write-Host "   already there: $text" -ForegroundColor DarkGray }

# curl.exe ships with Windows 10 1803+: resumable (-C -), follows redirects, fails on HTTP errors.
function Get-File($url, $dest, [long]$size = 0) {
    if ((Test-Path $dest) -and ($size -eq 0 -or (Get-Item $dest).Length -eq $size)) { Have (Split-Path $dest -Leaf); return }
    New-Item -ItemType Directory -Force -Path (Split-Path $dest) | Out-Null
    $part = "$dest.part"
    Write-Host "   downloading $(Split-Path $dest -Leaf)$(if ($size) { ' ({0:N1} GB)' -f ($size / 1GB) })"
    if (Run curl.exe --fail --location --retry 5 --continue-at - --silent --show-error --output $part $url) { throw "Download failed: $url (run .\setup.ps1 again to resume)" }
    if ($size -and (Get-Item $part).Length -ne $size) { throw "$(Split-Path $dest -Leaf) has the wrong size. Delete $part and run again." }
    Move-Item -Force $part $dest
}

function Get-NuGet($id, $version, $dest) {
    if (Test-Path (Join-Path $dest 'build')) { Have "$id $version"; return }
    $pkg = Join-Path $env:TEMP "$id.$version.zip"
    Get-File "https://api.nuget.org/v3-flatcontainer/$($id.ToLower())/$version/$($id.ToLower()).$version.nupkg" $pkg
    Expand-Archive -Force $pkg $dest
    Remove-Item $pkg
}

function Get-Source($repo, $tag, $dest) {
    if (Test-Path (Join-Path $dest 'CMakeLists.txt')) { Have "$repo $tag"; return }
    Write-Host "   cloning $repo $tag"
    if (Run git -c advice.detachedHead=false clone --quiet --depth 1 --branch $tag "https://github.com/$repo.git" $dest) { throw "git clone of $repo failed" }
}

if (-not (Get-Command curl.exe -ErrorAction SilentlyContinue)) { throw 'curl.exe not found (needs Windows 10 1803 or newer).' }

# --- 1. AI models -------------------------------------------------------------------------------
# The app looks in models\<name>\ first (src/laya/app_setup.cpp). Sizes are checked byte for byte.
Step 'AI models (Hugging Face)'
$hf = 'https://huggingface.co'
Get-File "$hf/ggerganov/whisper.cpp/resolve/main/ggml-large-v3-turbo-q5_0.bin" `
         "$root\models\whisper-turbo-q5\ggml-large-v3-turbo-q5_0.bin" 574041195
Get-File "$hf/unsloth/Qwen3.5-4B-GGUF/resolve/main/Qwen3.5-4B-IQ4_XS.gguf" `
         "$root\models\qwen3.5-4b\Qwen3.5-4B-IQ4_XS.gguf" 2477053088
if (-not $NoSafeModel) {
    Get-File "$hf/unsloth/Qwen3-1.7B-GGUF/resolve/main/Qwen3-1.7B-Q5_K_M.gguf" `
             "$root\models\qwen3-1.7b\Qwen3-1.7B-Q5_K_M.gguf" 1257880128
}
if ($ModelsOnly) { Write-Host "`nModels ready in $root\models" -ForegroundColor Green; exit 0 }

# --- 2. C++ libraries ---------------------------------------------------------------------------
Step 'llama.cpp + whisper.cpp source (GitHub, pinned tags)'
if (-not (Get-Command git -ErrorAction SilentlyContinue)) { throw 'git not found. Install Git for Windows first.' }
Get-Source 'ggml-org/llama.cpp' 'b12738' "$tp\src\llama.cpp"
Get-Source 'ggml-org/whisper.cpp' 'b5907' "$tp\src\whisper.cpp"

Step 'ONNX Runtime + DirectML (NuGet)'
Get-NuGet 'Microsoft.ML.OnnxRuntime.DirectML' '1.24.4' "$tp\onnxruntime"
Get-NuGet 'Microsoft.AI.DirectML' '1.15.4' "$tp\directml"

if (-not $NoQt) {
    Step 'Qt 6.8.3 for the desktop app (about 2 GB)'
    if (Test-Path "$tp\qt\6.8.3\msvc2022_64\lib\cmake\Qt6") { Have 'Qt 6.8.3' }
    else {
        # aqtinstall goes in a small private venv, so your own Python stays untouched.
        $venv = Join-Path $root '.venv-setup'
        if (-not (Test-Path "$venv\Scripts\python.exe")) {
            $rc = if (Get-Command py -ErrorAction SilentlyContinue) { Run py -3 -m venv $venv } else { Run python -m venv $venv }
            if ($rc) { throw 'Could not make a Python venv. Install Python 3.10 or newer.' }
        }
        if (Run "$venv\Scripts\python.exe" -m pip install --quiet --disable-pip-version-check aqtinstall) { throw 'pip install aqtinstall failed.' }
        if (Run "$venv\Scripts\python.exe" -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O "$tp\qt") { throw 'Qt install failed.' }
    }
}

# --- 3. Build (optional) ------------------------------------------------------------------------
if ($Build) {
    if ($Vulkan) {
        if (-not (Test-Path "$tp\engine_vulkan\include\llama.h")) {
            Step 'GPU engine: llama.cpp + whisper.cpp with Vulkan (about 20 minutes, once)'
            & "$tp\build_engine_deps.ps1" -Vulkan
        }
    } elseif (-not (Test-Path "$tp\engine\include\llama.h")) {
        Step 'GPU engine: llama.cpp + whisper.cpp with CUDA (1-2 hours, once)'
        & "$tp\build_engine_deps.ps1"
    }
    Step 'TaskHearing + tests'
    & "$root\build.ps1" -Vulkan:$Vulkan
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
} else {
    Write-Host "`nDownloads done. Next: .\setup.ps1 -Build  (or .\third_party\build_engine_deps.ps1, then .\build.ps1)" -ForegroundColor Green
}
