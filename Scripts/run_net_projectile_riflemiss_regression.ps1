# Focused negative test for the forced rifle miss.
# Runs only the -RifleMiss case. The client rifle fires one burst off the board, the board
# stays at 100 health, and the client failure detail must say "SHOT MISSED:" with
# the forced off-board aim offset and "1 burst(s)". The server detail must also show
# the forced off-board cause and zero board hits. The runner must exit 0 because the
# failure is the expected one.
# The client log must show one rifle burst press and no second press or re-press, so a
# retry cannot hide the miss.
param(
    [int]$LagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0,
    [int]$Runs = 1
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $PSScriptRoot "run_net_projectile_test.ps1"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$HostLog = Join-Path $ProjectRoot "Saved\Logs\NetProjectileHost.log"
$ClientLog = Join-Path $ProjectRoot "Saved\Logs\NetProjectileClient.log"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileRifleMissRegression.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The rifle-miss regression did not start."
    exit 1
}
if ($Runs -lt 1) {
    Write-Host "Runs must be 1 or more."
    exit 1
}

$ExpectedHostFailure = '^FAIL\s+rifle fire lowers board health on the server\s+'
$ExpectedClientFailure = '^FAIL\s+rifle fire lowers board health on the client\s+'

function Get-ReportResult([string[]]$Lines) {
    if (@($Lines | Where-Object { $_ -match '^RESULT: PASS' }).Count -gt 0 -and
        @($Lines | Where-Object { $_ -match '^RESULT: FAIL' }).Count -eq 0) {
        return "PASS"
    }
    if (@($Lines | Where-Object { $_ -match '^RESULT: FAIL' }).Count -gt 0) {
        return "FAIL"
    }
    return "MISSING"
}

function Has-Line([string[]]$Lines, [string]$Pattern) {
    return @($Lines | Where-Object { $_ -match $Pattern }).Count -gt 0
}

function Test-ExactFailures([string[]]$Lines, [string]$Pattern) {
    $FailLines = @($Lines | Where-Object { $_ -match '^FAIL\s' } | Select-Object -Unique)
    return $FailLines.Count -eq 1 -and $FailLines[0] -match $Pattern
}

$Rows = @()
$Failed = 0
foreach ($Run in 1..$Runs) {
    Write-Host ("=== forced rifle miss, run {0}/{1}, lag {2} ms, client loss {3}%, host loss {4}% ===" -f $Run, $Runs, $LagMs, $LossPct, $HostLossPct)
    Remove-Item $HostReport, $ClientReport, $HostLog, $ClientLog -ErrorAction SilentlyContinue
    $ChildArgs = @("-RifleMiss")
    if ($LagMs -gt 0) { $ChildArgs += @("-LagMs", "$LagMs") }
    if ($LossPct -gt 0) { $ChildArgs += @("-LossPct", "$LossPct") }
    if ($HostLossPct -gt 0) { $ChildArgs += @("-HostLossPct", "$HostLossPct") }
    $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ChildArgs 2>&1
    $RunnerExit = $LASTEXITCODE

    $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
    $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
    $ClientLogLines = if (Test-Path $ClientLog) { @(Get-Content $ClientLog) } else { @() }
    $HostResult = Get-ReportResult $HostLines
    $ClientResult = Get-ReportResult $ClientLines
    $HostFailureOk = Test-ExactFailures $HostLines $ExpectedHostFailure
    $ClientFailureOk = Test-ExactFailures $ClientLines $ExpectedClientFailure

    $HostDamageLine = @($HostLines | Where-Object { $_ -match $ExpectedHostFailure } | Select-Object -First 1)
    $ClientDamageLine = @($ClientLines | Where-Object { $_ -match $ExpectedClientFailure } | Select-Object -First 1)
    $HostMissOk = $HostDamageLine -match 'board health 100 to 100, alive yes; miss cause: forced off-board rifle aim; server rifle shots resolved [1-9]\d*, board hits 0,'
    $ClientDetailOk = $ClientDamageLine -match 'SHOT MISSED: forced off-board aim offset P=\+30\.0 Y=\+20\.0 deg; board health stayed 100, alive yes, pitch 0\.0, 1 burst\(s\),' -and $ClientDamageLine -match 'press aim P=-?\d+\.\d+ Y=-?\d+\.\d+ vs board aim P=-?\d+\.\d+ Y=-?\d+\.\d+'
    $RifleFiredOk = Has-Line $ClientLines '^PASS\s+client fires the rifle after the switch\s+'
    $BurstPressCount = @($ClientLogLines | Where-Object { $_ -match '\[NetProjectileObserve\] rifle burst \d+ press:' }).Count
    $LaterBurstCount = @($ClientLogLines | Where-Object { $_ -match '\[NetProjectileObserve\] rifle burst ([2-9]|\d{2,}) press:|\[NetProjectileObserve\] rifle rapid re-press:' }).Count
    $NoRetryOk = ($BurstPressCount -eq 1) -and ($LaterBurstCount -eq 0)

    $Problems = @()
    if ($RunnerExit -ne 0) { $Problems += "runner exit $RunnerExit" }
    if ($HostResult -ne "FAIL" -or -not $HostFailureOk) { $Problems += "host failures" }
    if ($ClientResult -ne "FAIL" -or -not $ClientFailureOk) { $Problems += "client failures" }
    if (-not $HostMissOk) { $Problems += "host miss detail" }
    if (-not $ClientDetailOk) { $Problems += "client SHOT MISSED detail" }
    if (-not $RifleFiredOk) { $Problems += "rifle fire check" }
    if (-not $NoRetryOk) { $Problems += "burst press count $BurstPressCount, later press or re-press $LaterBurstCount" }
    $CaseOk = $Problems.Count -eq 0
    if (-not $CaseOk) { $Failed++ }

    $Rows += [pscustomobject]@{
        Run = $Run
        LagMs = $LagMs
        ClientLoss = "$LossPct%"
        HostLoss = "$HostLossPct%"
        Exit = $RunnerExit
        Host = $HostResult
        Client = $ClientResult
        ShotMissedDetail = if ($ClientDetailOk) { "PASS" } else { "FAIL" }
        BurstPresses = $BurstPressCount
        NoRetry = if ($NoRetryOk) { "PASS" } else { "FAIL" }
        Result = if ($CaseOk) { "PASS" } else { "FAIL: $($Problems -join ', ')" }
    }
}

$TableText = $Rows | Format-Table -AutoSize | Out-String -Width 220
Write-Host ""
Write-Host $TableText
Write-Host ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
$Summary = @(
    "Projectile forced rifle miss regression",
    "lag: $LagMs ms, client loss: $LossPct percent, host loss: $HostLossPct percent, runs: $Runs",
    "",
    $TableText.TrimEnd(),
    "",
    ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
)
$Summary | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host "summary written to $SummaryPath"
if ($Failed -gt 0) { exit 1 }
exit 0
