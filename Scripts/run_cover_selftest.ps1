$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Report = Join-Path $ProjectRoot "Saved\SelfTestReport.txt"

if (Test-Path $Report) {
    Remove-Item $Report
}

& $Cmd $Project "/Game/Maps/L_CoverTest" -game -nullrhi -SRCoverSelfTest -unattended -nopause -nosplash -log

if (Test-Path $Report) {
    Write-Host ""
    Get-Content $Report
} else {
    Write-Host "No report was written. Check Saved\Logs for the run log."
}
