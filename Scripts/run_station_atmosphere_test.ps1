# Station atmosphere check: creepy lights, corporate power, battery pickups, and the
# helmet flashlight with its battery drain. Starts a headless game on L_Station and prints
# the report.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "StationAtmosphere.log"
$Report = Join-Path $ProjectRoot "Saved\StationAtmosphereReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue

$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
    "`"$Project`"", "`"/Game/Maps/L_Station`"", "-game", "-nullrhi", "-SRStationAtmosphereTest",
    "-log", "-abslog=`"$Log`""
)

if (-not $Process.WaitForExit(120000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
if ($Process.HasExited -and $Process.ExitCode -ne 0) { exit $Process.ExitCode }
if (-not (Test-Path $Report)) { exit 1 }
if (-not (Select-String -Path $Report -Pattern '^RESULT:\s*PASS' -Quiet)) { exit 1 }
