# Blockout weapon switch check.
# The Marine fires the rifle, presses Q for the projectile weapon, fires that, presses Q
# again and fires the rifle. All firing uses real key input.
# -PlasmaStart adds -SRPlasmaWeapon: the blockout starts on plasma, presses Q once and checks
# that the cycle wraps back to the rifle.
param([switch]$PlasmaStart)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\WeaponSwitchTest.log"
$Report = Join-Path $ProjectRoot "Saved\WeaponSwitchReport.txt"

Remove-Item $Report -ErrorAction SilentlyContinue

$Args = @("`"$Project`"", "`"/Game/Maps/L_CoverTest`"", "-game", "-nullrhi", "-SRWeaponSwitchTest", "-log", "-abslog=`"$Log`"")
if ($PlasmaStart) { $Args += "-SRPlasmaWeapon" }
& $Cmd @Args

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
