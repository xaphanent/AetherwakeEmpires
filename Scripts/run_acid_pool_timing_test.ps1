# Acid Pool marker timing check on L_Station with a real MiniBoss and the default 1.1 s warning.
# Runs windowed at 2560x1080 so the warning frames are saved for inspection.
param(
    [int]$ResX = 2560,
    [int]$ResY = 1080
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "AcidPoolTimingTest.log"
$Report = Join-Path $ProjectRoot "Saved\AcidPoolTimingReport.txt"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report -ErrorAction SilentlyContinue

$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
    "`"$Project`"", "`"/Game/Maps/L_Station`"", "-game", "-SRAcidPoolTimingTest",
    "-windowed", "-ResX=$ResX", "-ResY=$ResY", "-SRAcidPoolTimingCapture",
    "-unattended", "-nopause", "-nosplash", "-log", "-abslog=`"$Log`""
)

$TimedOut = -not $Process.WaitForExit(120000)
if ($TimedOut) {
    Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue
    Write-Host "Acid Pool timing test timed out after 120 s."
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
if ($TimedOut) { exit 1 }
if ($Process.ExitCode -ne 0) {
    Write-Host "Unreal exited with code $($Process.ExitCode)."
    exit 1
}
if (-not (Test-Path $Report) -or -not (Select-String -Path $Report -Pattern '^RESULT:\s*PASS' -Quiet)) {
    exit 1
}
exit 0
