$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Report = Join-Path $ProjectRoot "Saved\TestReports"

& $Cmd $Project -ExecCmds="Automation RunTests SR; Quit" -unattended -nopause -nosplash -nullrhi -log -ReportExportPath="$Report"
exit $LASTEXITCODE
