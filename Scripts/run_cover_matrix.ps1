# Runs the cover self-test and the full net cover check at five client lag values.
# The full net cover check runs all four cases: normal, blocked, ground and client-block.
# Prints one pass/fail summary and writes it to Saved/CoverMatrix.txt.
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$SelfTestRunner = Join-Path $PSScriptRoot "run_cover_selftest.ps1"
$NetRunner = Join-Path $PSScriptRoot "run_net_cover_test.ps1"
$SelfTestReport = Join-Path $ProjectRoot "Saved\SelfTestReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\CoverMatrix.txt"
$Lags = @(0, 50, 100, 150, 250)

if (-not (Test-Path $SelfTestRunner)) {
    Write-Host "Cover self-test runner not found: $SelfTestRunner. The cover matrix did not start."
    exit 1
}
if (-not (Test-Path $NetRunner)) {
    Write-Host "Net cover runner not found: $NetRunner. The cover matrix did not start."
    exit 1
}

function Get-ReportSummary([string[]]$Lines) {
    foreach ($Line in $Lines) {
        if ($Line -match '^RESULT: (PASS|FAIL) \((\d+) checks, (\d+) failed\)') {
            $Passed = [int]$Matches[2] - [int]$Matches[3]
            return [pscustomobject]@{
                Result = $Matches[1]
                Passed = $Passed
                Total = [int]$Matches[2]
            }
        }
    }
    return [pscustomobject]@{ Result = "MISSING"; Passed = 0; Total = 0 }
}

$Rows = @()
$TotalSteps = 1 + $Lags.Count
$Step = 0

$Step++
Write-Host ("[{0}/{1}] cover self-test" -f $Step, $TotalSteps)
Remove-Item $SelfTestReport -ErrorAction SilentlyContinue
$null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $SelfTestRunner 2>&1
$SelfExit = $LASTEXITCODE
$SelfLines = if (Test-Path $SelfTestReport) { @(Get-Content $SelfTestReport) } else { @() }
$SelfSummary = Get-ReportSummary $SelfLines
$SelfFailedLines = @($SelfLines | Where-Object { $_ -match '^FAIL\s' })
$SelfOk = ($SelfExit -eq 0) -and ($SelfSummary.Result -eq "PASS") -and ($SelfFailedLines.Count -eq 0)
$Rows += [pscustomobject]@{
    Check = "cover self-test"
    LagMs = "-"
    Result = if ($SelfOk) { "PASS" } else { "FAIL" }
    Detail = if ($SelfSummary.Result -eq "MISSING") { "no report" } else { "{0}/{1} checks" -f $SelfSummary.Passed, $SelfSummary.Total }
}

foreach ($LagMs in $Lags) {
    $Step++
    Write-Host ("[{0}/{1}] full net cover check at {2} ms lag" -f $Step, $TotalSteps, $LagMs)
    $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $NetRunner -LagMs $LagMs 2>&1
    $NetExit = $LASTEXITCODE
    $Rows += [pscustomobject]@{
        Check = "net cover"
        LagMs = "$LagMs ms"
        Result = if ($NetExit -eq 0) { "PASS" } else { "FAIL" }
        Detail = if ($NetExit -eq 0) { "4 cases passed" } else { "exit $NetExit; see Saved\Logs\NetFail_*" }
    }
}

$TableText = $Rows | Format-Table -AutoSize | Out-String -Width 160
$FailedRows = @($Rows | Where-Object { $_.Result -ne "PASS" })
Write-Host ""
Write-Host $TableText.TrimEnd()
Write-Host ("overall: {0} ({1} of {2} checks passed)" -f `
    $(if ($FailedRows.Count -eq 0) { "PASS" } else { "FAIL" }), ($Rows.Count - $FailedRows.Count), $Rows.Count)

$SummaryLines = @(
    "Cover matrix",
    "",
    $TableText.TrimEnd(),
    "",
    ("overall: {0} ({1} of {2} checks passed)" -f `
        $(if ($FailedRows.Count -eq 0) { "PASS" } else { "FAIL" }), ($Rows.Count - $FailedRows.Count), $Rows.Count)
)
$SummaryLines | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host "summary written to $SummaryPath"

if ($FailedRows.Count -gt 0) {
    exit 1
}
exit 0
