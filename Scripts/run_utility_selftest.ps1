param(
    [string]$ReportCopy = ""
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Report = Join-Path $ProjectRoot "Saved\UtilityIntelligenceTestReport.txt"

if (Test-Path $Report) {
    Remove-Item $Report
}

$GameArgs = @(
    $Project, "/Game/Maps/L_CoverTest", "-game", "-nullrhi", "-SRUtilitySelfTest",
    "-unattended", "-nopause", "-nosplash", "-log"
)

& $Cmd @GameArgs

if (Test-Path $Report) {
    if ($ReportCopy) {
        $CopyPath = if ([System.IO.Path]::IsPathRooted($ReportCopy)) { $ReportCopy } else { Join-Path $ProjectRoot $ReportCopy }
        Copy-Item $Report $CopyPath -Force
        Write-Host "Report copied to $CopyPath"
    }
    Write-Host ""
    Get-Content $Report
} else {
    Write-Host "No report was written. Check Saved\Logs for the run log."
}
