# Phase 10: checks the "no network" firewall rules of an elevated (normal) install.
#
#   Run in a PowerShell opened with "Run as administrator":
#   .\installer\firewall_check.ps1
#
# If TaskHearing is already installed for all users, only its rules are checked (nothing is
# changed). Otherwise the program installer is run into a throwaway folder (%TEMP%\th_fw), checked
# and uninstalled again; your data folder is never touched.
#
# Checks: 12 rules (in + out for each of the 6 programs), enabled, blocking, pointing at the
# installed files; a program at an installed path really cannot reach the internet while the same
# program elsewhere can (Windows' own curl.exe is copied over th_db.exe for this, in the throwaway
# install only); uninstalling removes all the rules.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$programs = 'TaskHearing.exe', 'th_native_host.exe', 'th_db.exe', 'th_train.exe', 'th_laya.exe', 'th_tasks.exe'
$prefix = 'TaskHearing: no network '
$pass = 0
function Ok($cond, $what) {
    if (-not $cond) { Write-Host "  FAIL $what" -ForegroundColor Red; exit 1 }
    $script:pass++
    Write-Host "  ok   $what"
}
function Rules { @(Get-NetFirewallRule -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -like "$prefix*" }) }
function Check-Rules($app) {
    $rules = Rules
    Ok ($rules.Count -eq 12) "$($rules.Count) firewall rules (in + out for 6 programs)"
    foreach ($p in $programs) {
        foreach ($dir in 'Inbound', 'Outbound') {
            $r = $rules | Where-Object { $_.Direction -eq $dir -and $_.DisplayName -like "*$p" }
            $f = if ($r) { $r | Get-NetFirewallApplicationFilter } else { $null }
            $good = $r -and $r.Enabled -eq 'True' -and $r.Action -eq 'Block' -and $r.Profile -eq 'Any' -and
                    $f -and ($f.Program -eq (Join-Path $app $p))
            Ok $good "$($dir.ToLower()) blocked: $p"
        }
    }
}
function Reach($exe) {
    & $exe -s -o NUL -m 8 -w '%{http_code}' 'http://www.msftconnecttest.com/connecttest.txt' 2>$null
}

$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { Write-Host 'Run this in a PowerShell opened with "Run as administrator".' -ForegroundColor Yellow; exit 2 }

$key = 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{6F1E3B52-7C1D-4A8E-9B57-2D4C8E1A0F31}_is1'
if (Test-Path $key) {
    $app = (Get-ItemProperty $key).InstallLocation.TrimEnd('\')
    Write-Host "TaskHearing is installed in $app : checking its rules only"
    Check-Rules $app
    Write-Host "$pass/$pass firewall checks passed"
    exit 0
}

$ver = (Select-String "$root\CMakeLists.txt" -Pattern 'project\(TaskHearing VERSION ([0-9.]+)').Matches[0].Groups[1].Value
$setup = "$root\dist\TaskHearing-Update-$ver.exe"  # the program only: the rules don't involve the models
if (-not (Test-Path $setup)) { throw "Build the installer first: .\installer\build_installer.ps1 -AppOnly" }
$T = "$env:TEMP\th_fw"
$app = "$T\app"
if (Test-Path $T) { Remove-Item -Recurse -Force $T }
New-Item -ItemType Directory -Force $T | Out-Null
if ((Rules).Count) { Write-Host "  --  removing $((Rules).Count) leftover rules from an earlier test"; Rules | Remove-NetFirewallRule }

Write-Host "1. Install $ver for all users (throwaway folder)"
$p = Start-Process $setup -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/ALLUSERS', "/DIR=$app", "/LOG=$T\setup.log" -Wait -PassThru
Ok ($p.ExitCode -eq 0) "installed into $app"
Check-Rules $app

Write-Host "2. Traffic is really blocked"
$curl = "$env:SystemRoot\System32\curl.exe"
$control = Reach $curl
if ($control -ne '200') {
    Write-Host "  --  this PC is offline (control request: '$control'), so the block test is skipped"
} else {
    Ok $true "curl.exe in System32 reaches the internet (control)"
    Copy-Item -Force $curl "$app\th_db.exe"
    $blocked = Reach "$app\th_db.exe"
    Ok ($blocked -ne '200') "the same curl.exe saved as $app\th_db.exe cannot ('$blocked')"
}

Write-Host "3. Uninstall"
Start-Process "$app\unins000.exe" -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES' -Wait
Ok (-not (Test-Path "$app\TaskHearing.exe")) "program removed"
Ok ((Rules).Count -eq 0) "all firewall rules removed"
Remove-Item -Recurse -Force $T -ErrorAction SilentlyContinue
Write-Host "$pass/$pass firewall checks passed"
