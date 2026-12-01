# Phase 8 "done when": an update installs without touching Laya or the base models.
# Phase 10: Setup always carries the models and repairs missing or damaged ones.
#
#   .\installer\update_test.ps1          (build the release and the installers first)
#
# Everything happens in a throwaway folder (%TEMP%\th_update), never in your real data folder:
#   1. Setup v1 (per-user with /CURRENTUSER, no admin): program + models in <app>\models\base,
#      read-only, VERIFY.txt says OK, nothing in the data folder
#   2. your data: encrypted database + key + a Laya adapter (from a Phase 7 run); th_laya try runs
#      Laya on the GPU with the installed root model and that adapter
#   3. Update v2 (program only) over v1 -> same folder, new version, the data folder and the
#      models byte-for-byte the same (SHA-256 of every file), the app still works
#   4. one model deleted, one damaged, Setup v1 run again -> both restored, the good ones kept
#   5. uninstall -> program and its models gone, data folder (database, key, adapters) all there
# Firewall rules need an elevated install: .\installer\firewall_check.ps1 checks them.
param([string]$Adapters = "$env:TEMP\claude\d25472fa631ba04b\23f43a9f-53a2-4379-8a69-c25b1430d618\scratchpad\data7\adapters")
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$T = "$env:TEMP\th_update"
$data = "$T\data"
$app = "$T\app"
$pass = 0
function Ok($cond, $what) {
    if (-not $cond) { Write-Host "FAIL: $what" -ForegroundColor Red; exit 1 }
    $script:pass++
    Write-Host "  ok  $what"
}
function Hashes($dir) {
    $h = @{}
    Get-ChildItem $dir -Recurse -File | Where-Object { $_.FullName -notlike "*\logs\*" } | ForEach-Object {
        $h[$_.FullName.Substring($dir.Length)] = (Get-FileHash $_.FullName -Algorithm SHA256).Hash
    }
    return $h
}
function Same($a, $b) {
    if ($a.Count -ne $b.Count) { return $false }
    foreach ($k in $a.Keys) { if ($b[$k] -ne $a[$k]) { return $false } }
    return $true
}
function Run-Setup($exe, [string[]]$extra) {
    $p = Start-Process $exe -ArgumentList (@('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=$T\setup-$([IO.Path]::GetFileNameWithoutExtension($exe)).log") + $extra) -Wait -PassThru
    return $p.ExitCode
}
function Laya-Try($exe) {
    $out = & $exe try "um so we should uh ship the the build on friday" --data $data 2>&1 | Out-String
    return @{ ok = ($LASTEXITCODE -eq 0); text = $out }
}

$ver = (Select-String "$root\CMakeLists.txt" -Pattern 'project\(TaskHearing VERSION ([0-9.]+)').Matches[0].Groups[1].Value
$v1 = "$root\dist\TaskHearing-Setup-$ver.exe"
if (-not (Test-Path $v1)) { throw "Build the installer first: .\installer\build_installer.ps1" }
# v2: the same program with a higher version number (an update as you would get it).
$parts = $ver.Split('.'); $ver2 = "$($parts[0]).$($parts[1]).$([int]$parts[2] + 1)"
& "$PSScriptRoot\build_installer.ps1" -AppOnly -Version $ver2 | Out-Null
$v2 = "$root\dist\TaskHearing-Update-$ver2.exe"
Ok (Test-Path $v2) "update installer built ($ver -> $ver2)"

if (Test-Path "$app\unins000.exe") { Start-Process "$app\unins000.exe" -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES' -Wait }
if (Test-Path $T) { Get-ChildItem $T -Recurse -File | ForEach-Object { $_.IsReadOnly = $false }; Remove-Item -Recurse -Force $T }
New-Item -ItemType Directory -Force $T | Out-Null
$M = "$app\models\base"
$setupLog = "$T\setup-TaskHearing-Setup-$ver.log"

Write-Host "1. Setup $ver (program + models)"
Ok ((Run-Setup $v1 @('/CURRENTUSER', "/DIR=$app")) -eq 0) "Setup installed (per-user test mode)"
Ok (Test-Path "$app\TaskHearing.exe") "TaskHearing.exe in the install folder"
Ok (Test-Path "$M\whisper-turbo-q5\ggml-large-v3-turbo-q5_0.bin") "the models are in the program folder (models\base)"
$verify = Get-Content "$M\VERIFY.txt" -Raw
Ok ($verify -like 'OK*') "hash check: $($verify.Trim())"
Ok (Get-Item "$M\qwen3.5-4b\Qwen3.5-4B-IQ4_XS.gguf").IsReadOnly "model files are read-only"
Ok (-not (Test-Path "$data\models")) "nothing written to the data folder"

Write-Host "2. Your data"
& "$app\th_db.exe" --data $data sql "SELECT count(*) FROM sqlite_master" | Out-Null
Ok ($LASTEXITCODE -eq 0) "encrypted database + DPAPI key created"
$st = & "$app\th_db.exe" --data $data status | Out-String
Ok ($st -match 'encrypted') "database is encrypted on disk"
Copy-Item -Recurse $Adapters "$data\adapters"
Ok (Test-Path "$data\adapters\laya\active.txt") "Laya adapters in place (active: $((Get-Content "$data\adapters\laya\active.txt").Trim()))"
$r = Laya-Try "$app\th_laya.exe"
Ok $r.ok "installed Laya runs with the installed root model + the adapter"
Write-Host ($r.text.Trim().Split("`n") | Select-Object -Last 3 | Out-String).TrimEnd()
$before = Hashes $data
$modelsBefore = Hashes $M

Write-Host "3. Update to $ver2 (program only)"
Ok ((Run-Setup $v2 @('/CURRENTUSER', "/DIR=$app")) -eq 0) "update installed over the old version"
$reg = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{6F1E3B52-7C1D-4A8E-9B57-2D4C8E1A0F31}_is1'
Ok ($reg.DisplayVersion -eq $ver2) "Windows lists version $($reg.DisplayVersion)"
Ok (@(Get-ChildItem $T -Filter 'unins*.exe' -Recurse).Count -eq 1) "one copy installed (updated in place)"
Ok (Same $before (Hashes $data)) "data folder unchanged by the update ($($before.Count) files: database, key, adapters)"
Ok (Same $modelsBefore (Hashes $M)) "models kept by the update ($($modelsBefore.Count) files)"
$r = Laya-Try "$app\th_laya.exe"
Ok $r.ok "the updated program works with the same models and adapter"

Write-Host "4. Setup $ver again, with two models damaged"
Remove-Item -Force "$M\audio\silero_vad.onnx"
$cfg = Get-Item "$M\audio\dfn3\config.ini"; $cfg.IsReadOnly = $false; Add-Content $cfg.FullName "damaged"
Ok ((Run-Setup $v1 @('/CURRENTUSER', "/DIR=$app")) -eq 0) "Setup ran again"
Ok (Same $modelsBefore (Hashes $M)) "the missing and the damaged model are restored; all $($modelsBefore.Count) files match"
$log = Get-Content $setupLog -Raw
Ok ($log -match 'Model replaced \(damaged or different\): audio\\dfn3\\config.ini') "the damaged file was found by its hash"
Ok ($log -match 'Model already in place: qwen3.5-4b\\Qwen3.5-4B-IQ4_XS.gguf') "the good 2.5 GB model was kept, not copied again"
Ok ((Get-Content "$M\VERIFY.txt" -Raw) -like 'OK*') "hash check OK again"

Write-Host "5. Uninstall"
Start-Process "$app\unins000.exe" -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES' -Wait
Ok (-not (Test-Path "$app\TaskHearing.exe")) "program removed"
Ok (-not (Test-Path "$M\qwen3.5-4b\Qwen3.5-4B-IQ4_XS.gguf")) "its models removed with it"
$left = Hashes $data
$kept = ($before.Keys | Where-Object { $left[$_] -eq $before[$_] }).Count
Ok ($kept -eq $before.Count) "data folder kept: $kept of $($before.Count) files (database, key, adapters)"

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { Write-Host "  --  firewall rules: run .\installer\firewall_check.ps1 as administrator to check them" }
Remove-Item -Force $v2 -ErrorAction SilentlyContinue  # a test build: keep dist\ to the real installers
Write-Host "$pass/$pass update checks passed"
