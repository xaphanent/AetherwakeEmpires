# Focused check that hitscan shots and projectiles stop on a wall and on cover, and that
# each hit spawns a bullet mark. Runs headless on L_CoverTest and prints the report.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "ImpactSurfaceCheck.log"
$Report = Join-Path $ProjectRoot "Saved\ImpactSurfaceReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue

$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest`"", "-game", "-nullrhi", "-SRImpactSurfaceCheck",
    "-log", "-abslog=`"$Log`""
)

if (-not $Process.WaitForExit(60000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
Write-Host ""

if (-not (Test-Path $Report)) { exit 1 }
if ((Get-Content $Report -Raw) -notmatch "RESULT: PASS") { exit 1 }
exit 0
