# In-game placement check and capture: Biome_Reactor inside Station_ReactorRoomShell (800 x 800 x 400).
# Runs windowed on L_AssetImportTest and saves shots plus ReactorFitReport.txt in Saved/ReactorFitShots.
param(
    [double]$Scale = 0,
    [double]$OffsetX = 0,
    [double]$OffsetY = 0,
    [double]$OffsetZ = 0,
    [switch]$RoomOnly,
    [switch]$Scan
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\ReactorFitCapture.log"
$Shots = Join-Path $ProjectRoot "Saved\ReactorFitShots"
$Report = Join-Path $Shots "ReactorFitReport.txt"

if (Test-Path $Shots) {
    Remove-Item (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue
    Remove-Item $Report -ErrorAction SilentlyContinue
} else {
    New-Item -ItemType Directory -Path $Shots | Out-Null
}

$Extra = @()
if ($Scale -gt 0) { $Extra += "-SRReactorFitScale=$Scale" }
if ($OffsetX -ne 0) { $Extra += "-SRReactorFitX=$OffsetX" }
if ($OffsetY -ne 0) { $Extra += "-SRReactorFitY=$OffsetY" }
if ($OffsetZ -ne 0) { $Extra += "-SRReactorFitZ=$OffsetZ" }
if ($RoomOnly) { $Extra += "-SRReactorFitRoomOnly" }
if ($Scan) { $Extra += "-SRReactorFitScan" }

$Args = @("`"$Project`"", "`"/Game/Maps/L_AssetImportTest`"", "-game", "-windowed", "-ResX=1600", "-ResY=900",
    "-SRReactorFitCapture") + $Extra + @("-log", "-abslog=`"$Log`"")
& $Cmd @Args
Write-Host "run exit: $LASTEXITCODE"
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report written; see $Log" }
if (Test-Path $Shots) {
    Get-ChildItem (Join-Path $Shots "*.png") -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "frame saved: $($_.FullName)" }
}
