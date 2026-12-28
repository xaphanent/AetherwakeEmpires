# Windowed projectile capture.
# Fires the projectile weapon in the normal third-person view and saves a frame while a bolt is in
# flight. The frame goes to Saved/ProjectileCapture.png.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\ProjectileCapture.log"
$Report = Join-Path $ProjectRoot "Saved\ProjectileTestReport.txt"
$Shot = Join-Path $ProjectRoot "Saved\ProjectileCapture.png"

Remove-Item $Shot -ErrorAction SilentlyContinue
Remove-Item $Report -ErrorAction SilentlyContinue

& $Cmd "`"$Project`"" "`"/Game/Maps/L_CoverTest`"" -game -windowed -ResX=1280 -ResY=720 -SRProjectileWeapon -SRProjectileSelfTest -SRProjectileCapture -log "-abslog=`"$Log`""

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
Write-Host ""
if (Test-Path $Shot) { Write-Host "frame saved to $Shot" } else { Write-Host "no frame saved" }
