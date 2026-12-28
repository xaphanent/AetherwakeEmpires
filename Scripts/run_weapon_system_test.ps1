# Weapon system integration checks: catalog, armor penalty, parts, upgrades,
# scrap, inventory, firing, audio and holding poses for all 12 weapons.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\WeaponSystemTest.log"
$Report = Join-Path $ProjectRoot "Saved\WeaponSystemReport.txt"

Remove-Item $Report -ErrorAction SilentlyContinue

$Args = @("`"$Project`"", "`"/Game/Maps/L_CoverTest`"", "-game", "-nullrhi", "-SRWeaponSystemTest", "-log", "-abslog=`"$Log`"")
& $Cmd @Args

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report; see $Log" }
