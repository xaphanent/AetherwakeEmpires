# Saved-loadout restart check: launches the game twice on L_Station. The first start
# saves a non-default Marine loadout. The second start checks that the pre-deploy screen
# opens with that saved loadout instead of the default one. Starts headless games and
# prints the report. Restores the previous MarineProfile.txt after the run.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Saved = Join-Path $ProjectRoot "Saved"
$Logs = Join-Path $Saved "Logs"
$Profile = Join-Path $Saved "MarineProfile.txt"
$PrepareReport = Join-Path $Saved "LoadoutRestartPrepareReport.txt"
$Report = Join-Path $Saved "LoadoutRestartReport.txt"
$Backup = Join-Path ([System.IO.Path]::GetTempPath()) ("ae-loadout-restart-" + [guid]::NewGuid().ToString("N") + ".bak")

function Invoke-RestartRun([string]$Flag, [string]$LogPath) {
    $Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
        "`"$Project`"", "`"/Game/Maps/L_Station`"", "-game", "-nullrhi", $Flag,
        "-unattended", "-nopause", "-nosplash", "-log", "-abslog=`"$LogPath`""
    )
    if (-not $Process.WaitForExit(120000)) {
        Stop-Process -Id $Process.Id -Force
    }
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
$HadProfile = Test-Path -LiteralPath $Profile
if ($HadProfile) {
    Copy-Item -LiteralPath $Profile -Destination $Backup -Force
}
Remove-Item $PrepareReport, $Report -ErrorAction SilentlyContinue

$ExitCode = 0
try {
    Invoke-RestartRun "-SRLoadoutRestartPrepare" (Join-Path $Logs "SavedLoadoutRestartPrepare.log")
    if (-not (Test-Path $PrepareReport) -or -not (Select-String -Path $PrepareReport -Pattern 'RESULT:\s*PASS' -Quiet)) {
        Write-Host "Prepare run failed."
        if (Test-Path $PrepareReport) { Get-Content $PrepareReport }
        $ExitCode = 1
    } else {
        Invoke-RestartRun "-SRLoadoutRestartCheck" (Join-Path $Logs "SavedLoadoutRestartCheck.log")
        Write-Host ""
        if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
        if (-not (Test-Path $Report) -or -not (Select-String -Path $Report -Pattern 'RESULT:\s*PASS' -Quiet)) {
            $ExitCode = 1
        }
    }
}
finally {
    if ($HadProfile) {
        Copy-Item -LiteralPath $Backup -Destination $Profile -Force
    } else {
        Remove-Item -LiteralPath $Profile -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $Backup -ErrorAction SilentlyContinue
}
exit $ExitCode
