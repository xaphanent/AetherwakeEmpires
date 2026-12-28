# Focused regression run for the host shot miss and retry cases.
# 1. -HostShotMissOnce: the first host shot attempt misses, the retry hits. All checks
#    pass, the host reports 2 rounds used over 2 attempts, and client marker 1 passes.
# 2. -HostShotMiss: every host shot attempt misses. The host reports 3 rounds over 3
#    attempts and fails only the hit checks, and the client fails only its four shot checks.
param(
    [int]$LagMs = 0,
    [int]$Runs = 1
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $PSScriptRoot "run_net_projectile_test.ps1"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileHostShotRegression.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The host shot regression did not start."
    exit 1
}
if ($Runs -lt 1) {
    Write-Host "Runs must be 1 or more."
    exit 1
}

$ExpectedClientFailures = @(
    '^FAIL\s+client sees replicated host shot hit count\s+replicated host shot hit count was lost:',
    '^FAIL\s+client sees the host shot hit flash\s+host shot hit flash was lost:',
    '^FAIL\s+client sees the host shot hit flash white\s+host shot hit flash did not play white:',
    '^FAIL\s+client sees the host shot rock the board\s+host shot rock was lost:'
)
$ExpectedHostFailures = @(
    '^FAIL\s+host shot fires exactly one round, one bolt and one board hit\s+',
    '^FAIL\s+host shot board pivot exceeds 3 deg on the server\s+',
    '^FAIL\s+host shot leaves the exact remaining board health on the server\s+'
)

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

function Test-ExactFailures([string[]]$Lines, [string[]]$Patterns) {
    $FailLines = @($Lines | Where-Object { $_ -match '^FAIL\s' } | Select-Object -Unique)
    if ($FailLines.Count -ne $Patterns.Count) { return $false }
    foreach ($Pattern in $Patterns) {
        if (@($FailLines | Where-Object { $_ -match $Pattern }).Count -ne 1) { return $false }
    }
    return $true
}

$Rows = @()
$Failed = 0
foreach ($Run in 1..$Runs) {
    # Single-miss retry case: the first host shot attempt misses, the retry hits.
    Write-Host ("=== {0} ms case: single-miss retry, run {1}/{2} ===" -f $LagMs, $Run, $Runs)
    $RetryArgs = @("-LagMs", "$LagMs", "-ExactAim", "-HostShotMissOnce", "-SkipMissOne", "-SkipMissAll")
    $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @RetryArgs 2>&1
    $RetryExit = $LASTEXITCODE

    $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
    $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
    $RetryHost = Get-ReportResult $HostLines
    $RetryClient = Get-ReportResult $ClientLines
    $RetryAmmoOk = Has-Line $HostLines '^PASS\s+host shot ammo use matches all burst attempts\s+host ammo 16 to 14 \(2 used\), 2 rounds fired over 2 attempt\(s\), expected 2 rounds'
    $RetryMarkerOk = Has-Line $ClientLines '^PASS\s+client sees marker 1 hit flash'
    $RetryOk = ($RetryExit -eq 0) -and ($RetryHost -eq "PASS") -and ($RetryClient -eq "PASS") -and $RetryAmmoOk -and $RetryMarkerOk
    if (-not $RetryOk) { $Failed++ }

    $Rows += [pscustomobject]@{
        Run = $Run
        Case = "single-miss retry"
        Exit = $RetryExit
        Host = $RetryHost
        Client = $RetryClient
        HostAmmo = if ($RetryAmmoOk) { "PASS" } else { "FAIL" }
        Marker1 = if ($RetryMarkerOk) { "PASS" } else { "FAIL" }
        ExpectedFailures = "n/a"
        Result = if ($RetryOk) { "PASS" } else { "FAIL" }
    }

    # All-miss failure case: every host shot attempt misses.
    Write-Host ("=== {0} ms case: all-miss failure, run {1}/{2} ===" -f $LagMs, $Run, $Runs)
    $AllMissArgs = @("-LagMs", "$LagMs", "-ExactAim", "-HostShotMiss", "-SkipMissOne", "-SkipMissAll")
    $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @AllMissArgs 2>&1
    $AllMissExit = $LASTEXITCODE

    $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
    $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
    $AllMissHost = Get-ReportResult $HostLines
    $AllMissClient = Get-ReportResult $ClientLines
    $AllMissAmmoOk = Has-Line $HostLines '^PASS\s+host shot ammo use matches all burst attempts\s+host ammo 16 to 13 \(3 used\), 3 rounds fired over 3 attempt\(s\), expected 3 rounds'
    $AllMissMarkerOk = Has-Line $ClientLines '^PASS\s+client sees marker 1 hit flash'
    $AllMissHostFailuresOk = Test-ExactFailures $HostLines $ExpectedHostFailures
    $AllMissClientFailuresOk = Test-ExactFailures $ClientLines $ExpectedClientFailures
    $AllMissOk = ($AllMissExit -eq 1) -and ($AllMissHost -eq "FAIL") -and ($AllMissClient -eq "FAIL") -and
        $AllMissAmmoOk -and $AllMissMarkerOk -and $AllMissHostFailuresOk -and $AllMissClientFailuresOk
    if (-not $AllMissOk) { $Failed++ }

    $Rows += [pscustomobject]@{
        Run = $Run
        Case = "all-miss failure"
        Exit = $AllMissExit
        Host = $AllMissHost
        Client = $AllMissClient
        HostAmmo = if ($AllMissAmmoOk) { "PASS" } else { "FAIL" }
        Marker1 = if ($AllMissMarkerOk) { "PASS" } else { "FAIL" }
        ExpectedFailures = if ($AllMissHostFailuresOk -and $AllMissClientFailuresOk) { "PASS" } else { "FAIL" }
        Result = if ($AllMissOk) { "PASS" } else { "FAIL" }
    }
}

$TableText = $Rows | Format-Table -AutoSize | Out-String -Width 220
Write-Host ""
Write-Host $TableText
Write-Host ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
$Summary = @(
    "Projectile host shot regression",
    "lag: $LagMs ms, runs: $Runs",
    "",
    $TableText.TrimEnd(),
    "",
    ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
)
$Summary | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host "summary written to $SummaryPath"
if ($Failed -gt 0) { exit 1 }
exit 0
