# Builds the installer into dist\ (Phase 8; models inside since Phase 10):
#   TaskHearing-Setup-<ver>.exe + -1.bin   the program and the root models (4.8 GB; Windows caps one
#                                  .exe at 4.2 GB, so keep the two files together). All a
#                                  new PC needs; also repairs missing or damaged models
#   TaskHearing-Update-<ver>.exe   the program only, for a PC that already has the models
#
#   .\installer\build_installer.ps1                 the Setup (build the release first: .\build.ps1)
#   TaskHearing-Setup-<ver>-web-auto.exe the program + small models; Setup downloads Whisper and Qwen
#                                  (SHA-256 checked). One file under 2 GB, for GitHub releases
#
#   .\installer\build_installer.ps1 -AppOnly        just the Update
#   .\installer\build_installer.ps1 -Web            just the web installer
#   .\installer\build_installer.ps1 -WithTrain      Setup also carries the training base (8.8 GB)
#   .\installer\build_installer.ps1 -Version 0.9.2  override the version from CMakeLists.txt
#
# Every installer carries both GPU engines and installs the one that fits the PC (see TaskHearing.iss):
# the CUDA build in build\release plus third_party\engine_vulkan (.\third_party\build_engine_deps.ps1 -Vulkan).
param([switch]$AppOnly, [switch]$Web, [switch]$WithTrain, [string]$Version)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
          "$env:ProgramFiles\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 not found (https://jrsoftware.org/isdl.php).' }
if (-not $Version) {
    $m = Select-String -Path "$root\CMakeLists.txt" -Pattern 'project\(TaskHearing VERSION ([0-9.]+)'
    $Version = $m.Matches[0].Groups[1].Value
}
if (-not (Test-Path "$root\build\release\src\app\TaskHearing.exe")) { throw 'Build the release first: .\build.ps1' }
if (-not (Test-Path "$root\build\release\src\app\ggml-cuda.dll")) { throw 'build\release has no CUDA engine: build it with the CUDA engine (.\build.ps1)' }
if (-not (Test-Path "$root\third_party\engine_vulkan\bin\ggml-vulkan.dll")) {
    throw 'The Vulkan engine (for AMD/Intel PCs) is missing: .\third_party\build_engine_deps.ps1 -Vulkan'
}
New-Item -ItemType Directory -Force "$root\dist" | Out-Null
$defs = @("/DAppVersion=$Version", "/DRoot=$root")

if ($AppOnly) {
    & $iscc /Q @defs "$PSScriptRoot\TaskHearing.iss"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    Write-Host "dist\TaskHearing-Update-$Version.exe"
    return
}

# Made at build time, kept out of dist (only the installers go there).
$gen = "$root\build\installer"
New-Item -ItemType Directory -Force $gen | Out-Null

# Every root model: where it comes from and where it goes (relative to models\base).
$files = @()
Get-ChildItem "$root\models\audio" -Recurse -File | ForEach-Object { $files += ,@($_.FullName, ('audio\' + $_.FullName.Substring("$root\models\audio\".Length))) }
# The big models: from models\ (setup.ps1) or bakeoff\models\ (older checkouts). The URLs are what
# the web installer downloads; the hashes come from these local copies, so they must be the same files.
$big = [ordered]@{
    'whisper-turbo-q5\ggml-large-v3-turbo-q5_0.bin' = 'https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-large-v3-turbo-q5_0.bin'
    'qwen3.5-4b\Qwen3.5-4B-IQ4_XS.gguf'             = 'https://huggingface.co/unsloth/Qwen3.5-4B-GGUF/resolve/main/Qwen3.5-4B-IQ4_XS.gguf'
    'qwen3-1.7b\Qwen3-1.7B-Q5_K_M.gguf'             = 'https://huggingface.co/unsloth/Qwen3-1.7B-GGUF/resolve/main/Qwen3-1.7B-Q5_K_M.gguf'
}
foreach ($f in $big.Keys) {
    $src = @("$root\models\$f", "$root\bakeoff\models\$f") | Where-Object { Test-Path $_ } | Select-Object -First 1
    $files += ,@($(if ($src) { $src } else { "$root\models\$f" }), $f)
}
foreach ($f in $files) { if (-not (Test-Path $f[0])) { throw "Model missing in the checkout: $($f[0])" } }

# The SHA-256 list (installed as SHA256SUMS.txt, checked after installing) and the [Files] lines
# Setup includes: each model is copied only if the PC's copy is missing or has another hash.
$sums = @()
$iss = @('; Made by build_installer.ps1. Do not edit.')
foreach ($f in $files) {
    $h = (Get-FileHash $f[0] -Algorithm SHA256).Hash.ToLower()
    $sums += "$h  $($f[1])"
    $dir = Split-Path $f[1] -Parent
    $dest = if ($dir) { "{app}\models\base\$dir" } else { "{app}\models\base" }
    $iss += "Source: `"$($f[0])`"; DestDir: `"$dest`"; Flags: ignoreversion overwritereadonly uninsremovereadonly nocompression; Attribs: readonly; Check: NeedModel('$($f[1])', '$h')"
}
$iss += "Source: `"$gen\models-sha256.txt`"; DestDir: `"{app}\models\base`"; DestName: `"SHA256SUMS.txt`"; Flags: ignoreversion"
if ($WithTrain) {
    # The training copy goes to the data folder (Settings > Training uses it); copied once.
    $iss += "Source: `"$root\models\train\Qwen3.5-4B-small\*`"; DestDir: `"{code:TrainDir}\Qwen3.5-4B-small`"; Flags: onlyifdoesntexist uninsneveruninstall recursesubdirs createallsubdirs nocompression; Attribs: readonly"
}
[IO.File]::WriteAllLines("$gen\models-sha256.txt", [string[]]$sums)
[IO.File]::WriteAllLines("$gen\models_files.iss", [string[]]$iss)
Write-Host "Hashed $($sums.Count) model files"

if ($Web) {
    # Small models inside the exe; big ones come from {tmp}, where the download page put them.
    $webFiles = @('; Made by build_installer.ps1 -Web. Do not edit.')
    $downloads = @('  // Made by build_installer.ps1 -Web. Do not edit.')
    foreach ($line in $iss) {
        if ($line -notmatch "Check: NeedModel\('([^']+)', '([0-9a-f]+)'\)") { if ($line -notmatch '^;') { $webFiles += $line }; continue }
        $rel = $matches[1]; $h = $matches[2]
        if (-not $big.Contains($rel)) { $webFiles += $line; continue }
        $name = Split-Path $rel -Leaf
        $dest = "{app}\models\base\$(Split-Path $rel -Parent)"
        $webFiles += "Source: `"{tmp}\$name`"; DestDir: `"$dest`"; Flags: external ignoreversion overwritereadonly uninsremovereadonly skipifsourcedoesntexist; Attribs: readonly"
        $call = "AddModel('$rel', '$($big[$rel])', '$h');"
        $downloads += $(if ($rel -like 'qwen3-1.7b*') { "  if WizardIsTaskSelected('safemodel') then $call" } else { "  $call" })
    }
    [IO.File]::WriteAllLines("$gen\models_files_web.iss", [string[]]$webFiles)
    [IO.File]::WriteAllLines("$gen\models_downloads_web.iss", [string[]]$downloads)
    $out = "TaskHearing-Setup-$Version-web-auto.exe"
    Remove-Item "$root\dist\$out" -ErrorAction SilentlyContinue
    & $iscc /Q @defs '/DWEB_MODELS' "$PSScriptRoot\TaskHearing.iss"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    $size = (Get-Item "$root\dist\$out").Length / 1MB
    Write-Host ("dist\$out ({0:N0} MB; downloads the models while installing)" -f $size)
    return
}

Remove-Item "$root\dist\TaskHearing-Setup-$Version.exe", "$root\dist\TaskHearing-Setup-$Version-*.bin" -ErrorAction SilentlyContinue
& $iscc /Q @defs '/DWITH_MODELS' "$PSScriptRoot\TaskHearing.iss"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$size = (Get-ChildItem "$root\dist\TaskHearing-Setup-$Version.exe", "$root\dist\TaskHearing-Setup-$Version-*.bin" | Measure-Object Length -Sum).Sum / 1GB
Write-Host ("dist\TaskHearing-Setup-$Version.exe + its -1.bin ({0:N1} GB with the models): keep them together" -f $size)
