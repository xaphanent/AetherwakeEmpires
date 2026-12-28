# 30-second firing range data run.
# Starts a headless game with one static target, then prints the report and the first shots.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$Log = Join-Path $Logs "FiringRange.log"
$Report = Join-Path $ProjectRoot "Saved\FiringRangeReport.txt"
$Csv = Join-Path $ProjectRoot "Saved\FiringRange.csv"

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $Report, $Csv -ErrorAction SilentlyContinue

$Process = Start-Process -FilePath $Cmd -PassThru -ArgumentList @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest`"", "-game", "-nullrhi", "-SRFiringRange",
    "-log", "-abslog=`"$Log`""
)

if (-not $Process.WaitForExit(80000)) {
    Stop-Process -Id $Process.Id -Force
}

Write-Host ""
if (Test-Path $Report) { Get-Content $Report } else { Write-Host "no report" }
Write-Host ""
Write-Host "first shots:"
if (Test-Path $Csv) { Get-Content $Csv -TotalCount 7 } else { Write-Host "no csv" }

Write-Host ""
if (-not (Test-Path $Csv)) {
    Write-Host "shake_played check: FAIL (no csv)"
    exit 1
}
$CsvRows = @(Import-Csv $Csv)
$NoPlayed = 0
$PlayedAtZero = 0
$BadExamples = @()
foreach ($Row in $CsvRows) {
    $Scale = [double]::Parse($Row.shake_scale, [Globalization.CultureInfo]::InvariantCulture)
    $Played = [int]$Row.shake_played
    if (($Scale -gt 0.0 -and $Played -eq 0) -or ($Scale -le 0.0 -and $Played -ne 0)) {
        if ($Scale -gt 0.0 -and $Played -eq 0) { $NoPlayed++ } else { $PlayedAtZero++ }
        if ($BadExamples.Count -lt 5) {
            $BadExamples += "shot $($Row.shot): shake_scale=$($Row.shake_scale), shake_played=$($Row.shake_played)"
        }
    }
}
if ($NoPlayed -eq 0 -and $PlayedAtZero -eq 0) {
    Write-Host "shake_played check: PASS ($($CsvRows.Count) rows; scale above zero with no shake played: 0; played flag with zero scale: 0)"
}
else {
    Write-Host "shake_played check: FAIL ($($CsvRows.Count) rows; scale above zero with no shake played: $NoPlayed; played flag with zero scale: $PlayedAtZero)"
    foreach ($Example in $BadExamples) { Write-Host "  $Example" }
    exit 1
}
