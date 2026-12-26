# Live capture of the remaining shared weapon clips: walk backward, walking fight,
# cautious crouch walks, crouch step back, crouch walk left, walk while shooting and
# rifle charge. Each clip is frozen mid-stride on the Marine (Rifle and Pistol) and on
# two enemies, with a close frame of the hands. The Boss and Miniboss hold-override rigs
# are frozen in their walk, run, cover and reload clips, and then fire at a target board.
# Saves:
#   Saved/WeaponClip_<Who>_<Clip>.png and Saved/WeaponClipCaptureReport.txt.
param(
    [ValidateSet("Light", "Medium", "Heavy")]
    [string]$Tier = "Medium",
    [switch]$Headless
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$PresetIds = @{ Light = "light_recon"; Medium = "line_marine"; Heavy = "siege_breaker" }
$PresetId = $PresetIds[$Tier]
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Log = Join-Path $ProjectRoot "Saved\Logs\WeaponClipCapture.log"
$Report = Join-Path $ProjectRoot "Saved\WeaponClipCaptureReport.txt"
Remove-Item $Report -ErrorAction SilentlyContinue
Get-ChildItem (Join-Path $ProjectRoot "Saved") -Filter "WeaponClip_*.png" -ErrorAction SilentlyContinue | Remove-Item -ErrorAction SilentlyContinue
$RenderArgs = if ($Headless) { @("-nullrhi") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
$RunArgs = @("`"$Project`"", "`"/Game/Maps/L_CoverTest`"", "-game") + $RenderArgs + @(
    "-SRWeaponClipCapture", "-SRLoadoutPreset=$PresetId", "-log", "-abslog=`"$Log`""
)
& $Cmd @RunArgs
$RunExit = $LASTEXITCODE
Write-Host "run exit: $RunExit"
$ReportText = ""
if (Test-Path $Report) {
    Get-Content $Report
    $ReportText = Get-Content $Report -Raw
} else {
    Write-Host "no report written"
}
if ($RunExit -ne 0 -or $ReportText -notmatch "RESULT: PASS") { exit 1 }
exit 0
