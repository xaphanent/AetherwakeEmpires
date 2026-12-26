# Station vault check: windowed normal play on L_Station. The real player pawn walks to a
# Bridge low-cover piece with W, enters cover with Space and vaults over it with Space again.
# The harness saves close frames of the hands while the vault clip plays (Saved/StationVault_*.png),
# samples the finger curl of both hands on every vault tick, and writes Saved/StationVaultReport.txt.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "StationVaultCheck.log"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item (Join-Path $ProjectRoot "Saved\StationVaultReport.txt") -ErrorAction SilentlyContinue
Remove-Item (Join-Path $ProjectRoot "Saved\StationVault_*.png") -ErrorAction SilentlyContinue

# 1280x720 keeps each screenshot short enough to fit the six vault frames (four wide,
# two hand closeups) into the 0.8 s vault clip.
& $Cmd "`"$Project`"" "`"/Game/Maps/L_Station`"" -game -windowed -ResX=1280 -ResY=720 -SRStationVaultCheck -log "`"-abslog=`"$Log`""

Write-Host ""
$Report = Join-Path $ProjectRoot "Saved\StationVaultReport.txt"
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
Write-Host ("frames: " + (Get-ChildItem (Join-Path $ProjectRoot "Saved\StationVault_*.png") -ErrorAction SilentlyContinue).Count)
