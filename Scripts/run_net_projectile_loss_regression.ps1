# Focused regression run for the projectile test under host-link loss.
# For each host-loss case it runs the normal burst, the forced single-miss retry
# of the host shot (-HostShotMissOnce), and the forced all-miss failure (-HostShotMiss).
# The normal and retry cases must pass all required checks. The all-miss case must
# pass host ammo accounting and client marker 1, and fail only its expected checks.
param(
    [int]$LagMs = 250,
    [string]$HostLossCases = "20,35",
    [int]$Runs = 1
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $PSScriptRoot "run_net_projectile_test.ps1"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetProjectileHost.log"
$ClientLog = Join-Path $Logs "NetProjectileClient.log"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileLossRegression.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The loss regression did not start."
    exit 1
}
if ($Runs -lt 1) {
    Write-Host "Runs must be 1 or more."
    exit 1
}

$Losses = @($HostLossCases -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' } | ForEach-Object { [int]$_ })
if ($Losses.Count -eq 0) {
    Write-Host "No host loss cases given."
    exit 1
}

$RequiredChecks = @(
    @{ Name = "host shot counts"; Report = "host"; Pattern = '^PASS\s+host shot fires exactly one round, one bolt and one board hit' },
    @{ Name = "host shot rock"; Report = "host"; Pattern = '^PASS\s+host shot board pivot exceeds 3 deg on the server' },
    @{ Name = "host shot health"; Report = "host"; Pattern = '^PASS\s+host shot leaves the exact remaining board health on the server' },
    @{ Name = "host shot aim"; Report = "host"; Pattern = '^PASS\s+host shot uses the live control aim' },
    @{ Name = "client replicated host shot hits"; Report = "client"; Pattern = '^PASS\s+client sees replicated host shot hit count' },
    @{ Name = "client host shot flash"; Report = "client"; Pattern = '^PASS\s+client sees the host shot hit flash\s+client received host shot hit-flash message' },
    @{ Name = "client host shot white flash"; Report = "client"; Pattern = '^PASS\s+client sees the host shot hit flash white\s+host shot hit-flash message' },
    @{ Name = "client host shot rock"; Report = "client"; Pattern = '^PASS\s+client sees the host shot rock the board' },
    @{ Name = "client marker 1 flash"; Report = "client"; Pattern = '^PASS\s+client sees marker 1 hit flash' }
)

$RetryAmmoPattern = '^PASS\s+host shot ammo use matches all burst attempts\s+host ammo 16 to 14 \(2 used\), 2 rounds fired over 2 attempt\(s\), expected 2 rounds'
$AllMissAmmoPattern = '^PASS\s+host shot ammo use matches all burst attempts\s+host ammo 16 to 13 \(3 used\), 3 rounds fired over 3 attempt\(s\), expected 3 rounds'
$ExpectedClientFailures = @(
    '^FAIL\s+client sees replicated host shot hit count\s+',
    '^FAIL\s+client sees the host shot hit flash\s+host shot hit flash was lost:',
    '^FAIL\s+client sees the host shot hit flash white\s+host shot hit flash did not play white:',
    '^FAIL\s+client sees the host shot rock the board\s+'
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

function Test-RequiredChecks([string[]]$HostLines, [string[]]$ClientLines, [string[]]$ExtraPatterns) {
    $Missing = @()
    foreach ($Check in $RequiredChecks) {
        $Lines = if ($Check.Report -eq "host") { $HostLines } else { $ClientLines }
        if (-not (Has-Line $Lines $Check.Pattern)) {
            $Missing += $Check.Name
        }
    }
    foreach ($Entry in $ExtraPatterns) {
        $Lines = if ($Entry.Report -eq "host") { $HostLines } else { $ClientLines }
        if (-not (Has-Line $Lines $Entry.Pattern)) {
            $Missing += $Entry.Name
        }
    }
    return $Missing
}

function Save-FailedCaseFiles([string]$CaseSlug, [int]$Run, [int]$Loss, [int]$ExitCode,
    [string]$HostResult, [string]$ClientResult, [string]$ProblemText) {
    # The next case overwrites the shared reports and logs, so copy them now.
    $Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $FailPrefix = Join-Path $Logs "NetFail_${Stamp}_loss${Loss}_run${Run}_${CaseSlug}"
    $SavedFiles = @()
    if (Test-Path $HostReport) {
        $Target = "$FailPrefix`_NetProjectileTestReport.txt"
        Copy-Item $HostReport $Target -Force
        $SavedFiles += $Target
    }
    if (Test-Path $ClientReport) {
        $Target = "$FailPrefix`_NetProjectileObserveReport.txt"
        Copy-Item $ClientReport $Target -Force
        $SavedFiles += $Target
    }
    if (Test-Path $HostLog) {
        $Target = "$FailPrefix`_NetHost.log"
        Copy-Item $HostLog $Target -Force
        $SavedFiles += $Target
    }
    if (Test-Path $ClientLog) {
        $Target = "$FailPrefix`_NetClient.log"
        Copy-Item $ClientLog $Target -Force
        $SavedFiles += $Target
    }
    $Status = @(
        "Projectile loss regression failure",
        "lag: $LagMs ms, host loss: $Loss percent, run: $Run/$Runs",
        "case: $CaseSlug",
        "runner exit: $ExitCode",
        "host report result: $HostResult",
        "client report result: $ClientResult",
        "problems: $ProblemText",
        "host report existed: $(Test-Path $HostReport)",
        "client report existed: $(Test-Path $ClientReport)",
        "saved files:"
    ) + @($SavedFiles | ForEach-Object { "  $_" })
    $StatusPath = "$FailPrefix`_Status.txt"
    $Status | Set-Content -Path $StatusPath -Encoding ASCII
    Write-Host "Failure files saved: $FailPrefix*"
}

$Rows = @()
$Failed = 0
foreach ($Run in 1..$Runs) {
    foreach ($Loss in $Losses) {
        # Normal burst.
        Write-Host ("=== {0} ms case: host loss {1} percent, normal burst, run {2}/{3} ===" -f $LagMs, $Loss, $Run, $Runs)
        Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
        $ChildArgs = @("-LagMs", "$LagMs", "-ExactAim", "-HostLossPct", "$Loss", "-SkipMissOne", "-SkipMissAll")
        $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ChildArgs 2>&1
        $RunnerExit = $LASTEXITCODE

        $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
        $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
        $HostResult = Get-ReportResult $HostLines
        $ClientResult = Get-ReportResult $ClientLines
        $Missing = @(Test-RequiredChecks $HostLines $ClientLines @())
        $CaseOk = ($RunnerExit -eq 0) -and ($HostResult -eq "PASS") -and ($ClientResult -eq "PASS") -and ($Missing.Count -eq 0)
        if (-not $CaseOk) {
            $Failed++
            $ProblemText = if ($Missing.Count -eq 0) { "normal burst case failed" } else { "missing required checks: $($Missing -join ', ')" }
            Save-FailedCaseFiles "normal" $Run $Loss $RunnerExit $HostResult $ClientResult $ProblemText
        }

        $Rows += [pscustomobject]@{
            Run = $Run
            HostLoss = "$Loss%"
            Case = "normal burst"
            Exit = $RunnerExit
            Host = $HostResult
            Client = $ClientResult
            Checks = if ($Missing.Count -eq 0) { "required PASS" } else { "MISSING: $($Missing -join ', ')" }
            Result = if ($CaseOk) { "PASS" } else { "FAIL" }
        }

        # Forced single-miss retry: first host shot attempt misses, the retry hits.
        Write-Host ("=== {0} ms case: host loss {1} percent, single-miss retry, run {2}/{3} ===" -f $LagMs, $Loss, $Run, $Runs)
        Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
        $ChildArgs = @("-LagMs", "$LagMs", "-ExactAim", "-HostLossPct", "$Loss", "-HostShotMissOnce", "-SkipMissOne", "-SkipMissAll")
        $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ChildArgs 2>&1
        $RunnerExit = $LASTEXITCODE

        $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
        $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
        $HostResult = Get-ReportResult $HostLines
        $ClientResult = Get-ReportResult $ClientLines
        $ExtraRetry = @(@{ Name = "host shot ammo retry"; Report = "host"; Pattern = $RetryAmmoPattern })
        $Missing = @(Test-RequiredChecks $HostLines $ClientLines $ExtraRetry)
        $CaseOk = ($RunnerExit -eq 0) -and ($HostResult -eq "PASS") -and ($ClientResult -eq "PASS") -and ($Missing.Count -eq 0)
        if (-not $CaseOk) {
            $Failed++
            $ProblemText = if ($Missing.Count -eq 0) { "single-miss retry case failed" } else { "missing required checks: $($Missing -join ', ')" }
            Save-FailedCaseFiles "retry" $Run $Loss $RunnerExit $HostResult $ClientResult $ProblemText
        }

        $Rows += [pscustomobject]@{
            Run = $Run
            HostLoss = "$Loss%"
            Case = "single-miss retry"
            Exit = $RunnerExit
            Host = $HostResult
            Client = $ClientResult
            Checks = if ($Missing.Count -eq 0) { "required and ammo PASS" } else { "MISSING: $($Missing -join ', ')" }
            Result = if ($CaseOk) { "PASS" } else { "FAIL" }
        }

        # Forced all-miss failure: every host shot attempt misses.
        Write-Host ("=== {0} ms case: host loss {1} percent, all-miss failure, run {2}/{3} ===" -f $LagMs, $Loss, $Run, $Runs)
        Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
        $ChildArgs = @("-LagMs", "$LagMs", "-ExactAim", "-HostLossPct", "$Loss", "-HostShotMiss", "-SkipMissOne", "-SkipMissAll")
        $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ChildArgs 2>&1
        $RunnerExit = $LASTEXITCODE

        $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
        $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
        $HostResult = Get-ReportResult $HostLines
        $ClientResult = Get-ReportResult $ClientLines
        $AllMissAmmoOk = Has-Line $HostLines $AllMissAmmoPattern
        $AllMissMarkerOk = Has-Line $ClientLines '^PASS\s+client sees marker 1 hit flash'
        $AllMissHostFailuresOk = Test-ExactFailures $HostLines $ExpectedHostFailures
        $AllMissClientFailuresOk = Test-ExactFailures $ClientLines $ExpectedClientFailures
        $AllMissProblems = @()
        if (-not $AllMissAmmoOk) { $AllMissProblems += "host ammo" }
        if (-not $AllMissMarkerOk) { $AllMissProblems += "client marker 1" }
        if (-not $AllMissHostFailuresOk) { $AllMissProblems += "host failures" }
        if (-not $AllMissClientFailuresOk) { $AllMissProblems += "client failures" }
        $CaseOk = ($RunnerExit -eq 1) -and ($HostResult -eq "FAIL") -and ($ClientResult -eq "FAIL") -and ($AllMissProblems.Count -eq 0)
        if (-not $CaseOk) {
            $Failed++
            $ProblemText = if ($AllMissProblems.Count -eq 0) { "all-miss failure case did not match its expected failures" } else { "bad expected-failure checks: $($AllMissProblems -join ', ')" }
            Save-FailedCaseFiles "allmiss" $Run $Loss $RunnerExit $HostResult $ClientResult $ProblemText
        }

        $Rows += [pscustomobject]@{
            Run = $Run
            HostLoss = "$Loss%"
            Case = "all-miss failure"
            Exit = $RunnerExit
            Host = $HostResult
            Client = $ClientResult
            Checks = if ($AllMissProblems.Count -eq 0) { "expected failures PASS" } else { "BAD: $($AllMissProblems -join ', ')" }
            Result = if ($CaseOk) { "PASS" } else { "FAIL" }
        }
    }
}

$TableText = $Rows | Format-Table -AutoSize | Out-String -Width 220
Write-Host ""
Write-Host $TableText
Write-Host ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
$Summary = @(
    "Projectile loss regression",
    "lag: $LagMs ms, host loss: $HostLossCases percent, runs: $Runs",
    "cases per loss: normal burst, single-miss retry, all-miss failure",
    "",
    $TableText.TrimEnd(),
    "",
    ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
)
$Summary | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host "summary written to $SummaryPath"
if ($Failed -gt 0) { exit 1 }
exit 0
