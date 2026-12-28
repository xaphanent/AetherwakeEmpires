# Focused check for the client impact check when the impact actor ends before the
# observer scans it (-EndImpactBeforeScan ends each actor right after spawn).
# 1. Normal burst: the client impact check must pass through the spawn latch, and the
#    report must show the actor was not seen.
# 2. All-miss negative case: the client must still see no impact and the report must
#    still pass the no-impact check.
param(
    [int]$LagMs = 0
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $PSScriptRoot "run_net_projectile_test.ps1"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileImpactLifetimeCheck.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The impact lifetime check did not start."
    exit 1
}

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

$Rows = @()
$Failed = 0

# Normal burst: impact actor ends before the observer scan, so the check must pass
# from the spawn latch and the report must not claim the actor was seen.
Write-Host ("=== {0} ms case: normal burst with impact actor ending before scan ===" -f $LagMs)
Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
$ArgsNormal = @("-LagMs", "$LagMs", "-ExactAim", "-EndImpactBeforeScan", "-SkipMissOne", "-SkipMissAll")
$null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ArgsNormal 2>&1
$NormalExit = $LASTEXITCODE
$HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
$ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
$NormalHost = Get-ReportResult $HostLines
$NormalClient = Get-ReportResult $ClientLines
$NormalImpactOk = Has-Line $ClientLines '^PASS\s+client sees the bolt impact\s+client weapon impact effect spawned on the client'
$NormalActorNotSeen = -not (Has-Line $ClientLines 'client weapon impact actor seen')
$NormalOk = ($NormalExit -eq 0) -and ($NormalHost -eq "PASS") -and ($NormalClient -eq "PASS") -and $NormalImpactOk -and $NormalActorNotSeen
if (-not $NormalOk) { $Failed++ }
$Rows += [pscustomobject]@{
    Case = "normal burst"
    Exit = $NormalExit
    Host = $NormalHost
    Client = $NormalClient
    ImpactCheck = if ($NormalImpactOk) { "PASS (spawn latch)" } else { "FAIL" }
    ActorNotSeen = if ($NormalActorNotSeen) { "PASS" } else { "FAIL" }
    Result = if ($NormalOk) { "PASS" } else { "FAIL" }
}

# All-miss negative case: no hit means no impact evidence, so the no-impact check must
# pass and no positive impact check may appear.
Write-Host ("=== {0} ms case: all-miss with impact actor ending before scan ===" -f $LagMs)
Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
$ArgsMissAll = @("-LagMs", "$LagMs", "-ExactAim", "-EndImpactBeforeScan", "-MissAll")
$null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ArgsMissAll 2>&1
$MissAllExit = $LASTEXITCODE
$HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
$ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
$MissAllHost = Get-ReportResult $HostLines
$MissAllClient = Get-ReportResult $ClientLines
$MissAllNoImpactOk = Has-Line $ClientLines '^PASS\s+client sees no bolt impact on an all-miss burst\s+no client weapon impact actor seen'
$MissAllNoPositiveImpact = -not (Has-Line $ClientLines '^PASS\s+client sees the bolt impact')
$MissAllOk = ($MissAllExit -eq 0) -and ($MissAllHost -eq "PASS") -and ($MissAllClient -eq "PASS") -and $MissAllNoImpactOk -and $MissAllNoPositiveImpact
if (-not $MissAllOk) { $Failed++ }
$Rows += [pscustomobject]@{
    Case = "all-miss negative"
    Exit = $MissAllExit
    Host = $MissAllHost
    Client = $MissAllClient
    ImpactCheck = if ($MissAllNoImpactOk -and $MissAllNoPositiveImpact) { "PASS (no impact)" } else { "FAIL" }
    ActorNotSeen = if ($MissAllNoPositiveImpact) { "PASS" } else { "FAIL" }
    Result = if ($MissAllOk) { "PASS" } else { "FAIL" }
}

$TableText = $Rows | Format-Table -AutoSize | Out-String -Width 220
Write-Host ""
Write-Host $TableText
Write-Host ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
$Summary = @(
    "Projectile impact actor lifetime check",
    "lag: $LagMs ms; client flag: -EndImpactBeforeScan",
    "",
    $TableText.TrimEnd(),
    "",
    ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
)
$Summary | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host "summary written to $SummaryPath"
if ($Failed -gt 0) { exit 1 }
exit 0
