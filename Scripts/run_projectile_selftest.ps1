param(
    [switch]$Plasma,
    [switch]$RecoilWrap
)

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Report = Join-Path $ProjectRoot "Saved\$(if ($RecoilWrap) { 'RecoilWrapTestReport.txt' } else { 'ProjectileTestReport.txt' })"

if (Test-Path $Report) {
    Remove-Item $Report
}

$WeaponFlag = if ($Plasma) { "-SRPlasmaWeapon" } else { "-SRProjectileWeapon" }
$RunArgs = @($Project, "/Game/Maps/L_CoverTest", "-game", "-nullrhi", $WeaponFlag, "-SRProjectileSelfTest")
if ($RecoilWrap) { $RunArgs += "-SRRecoilWrapTest" }
$RunArgs += @("-unattended", "-nopause", "-nosplash", "-log")

& $Cmd @RunArgs

if (Test-Path $Report) {
    Write-Host ""
    Get-Content $Report
} else {
    Write-Host "No report was written. Check Saved\Logs for the run log."
}
