# Repeated one-miss projectile check at 150 ms lag and 30% loss on both links.
# Varies host-side latency and the client start delay. Saves host/client reports,
# logs, and a status file for every failing run before the next run rotates them.
param(
    [int]$LagMs = 150,
    [int]$HostLossPct = 30,
    [int]$LossPct = 30,
    [string]$HostLagCases = "0,75,150,250",
    [string]$StartDelayCases = "8000,11000,14000,17000,20000",
    [int]$Rounds = 1,
    [switch]$StopOnFailure
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $PSScriptRoot "run_net_projectile_test.ps1"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetProjectileHost.log"
$ClientLog = Join-Path $Logs "NetProjectileClient.log"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileOneMissRepro.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The reproduction did not start."
    exit 1
}
if ($Rounds -lt 1) {
    Write-Host "Rounds must be 1 or more."
    exit 1
}
$HostLags = @($HostLagCases -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' } | ForEach-Object { [int]$_ })
$StartDelays = @($StartDelayCases -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' } | ForEach-Object { [int]$_ })
if ($HostLags.Count -eq 0 -or $StartDelays.Count -eq 0) {
    Write-Host "Host lag cases and start delay cases must not be empty."
    exit 1
}

function Get-ReportResult([string]$Path) {
    if (-not (Test-Path $Path)) { return "MISSING" }
    $Lines = @(Get-Content $Path)
    $Pass = @($Lines | Where-Object { $_ -match '^RESULT: PASS' }).Count
    $Fail = @($Lines | Where-Object { $_ -match '^RESULT: FAIL' }).Count
    if ($Pass -gt 0 -and $Fail -eq 0) { return "PASS" }
    if ($Fail -gt 0) { return "FAIL" }
    return "MISSING"
}

function Save-Failure([int]$Run, [int]$HostLag, [int]$StartDelayMs, [int]$Exit,
    [string]$HostResult, [string]$ClientResult) {
    $Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $Prefix = Join-Path $Logs "NetRepro_${Stamp}_run${Run}_hl${HostLag}_sd${StartDelayMs}"
    $Saved = @()
    foreach ($Pair in @(
        @{ Src = $HostReport; Dst = "${Prefix}_NetProjectileTestReport.txt" },
        @{ Src = $ClientReport; Dst = "${Prefix}_NetProjectileObserveReport.txt" },
        @{ Src = $HostLog; Dst = "${Prefix}_NetHost.log" },
        @{ Src = $ClientLog; Dst = "${Prefix}_NetClient.log" }
    )) {
        if (Test-Path $Pair.Src) {
            Copy-Item $Pair.Src $Pair.Dst -Force
            $Saved += $Pair.Dst
        }
    }
    $Status = @(
        "Projectile one-miss reproduction failure",
        "run: $Run, client lag: $LagMs ms, client loss: $LossPct percent, host lag: $HostLag ms, host loss: $HostLossPct percent, client start delay: $StartDelayMs ms",
        "runner exit: $Exit",
        "host report: $HostResult",
        "client report: $ClientResult",
        "saved files:"
    ) + @($Saved | ForEach-Object { "  $_" })
    $StatusPath = "${Prefix}_Status.txt"
    $Status | Set-Content -Path $StatusPath -Encoding ASCII
    Write-Host "Failure files saved: $Prefix*"
    return $StatusPath
}

$Rows = @()
$Failed = 0
$Index = 0
$StopLoop = $false
foreach ($Round in 1..$Rounds) {
    if ($StopLoop) { break }
    foreach ($HostLag in $HostLags) {
        foreach ($StartDelayMs in $StartDelays) {
            $Index++
            Write-Host ("=== one-miss repro {0}: client lag {1} ms, loss {2}/{3} percent, host lag {4} ms, client start delay {5} ms ===" -f `
                $Index, $LagMs, $LossPct, $HostLossPct, $HostLag, $StartDelayMs)
            Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
            $ChildArgs = @(
                "-ExactAim", "-MissOne",
                "-LagMs", "$LagMs", "-LossPct", "$LossPct", "-HostLossPct", "$HostLossPct",
                "-HostLagMs", "$HostLag", "-ClientStartDelayMs", "$StartDelayMs"
            )
            $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ChildArgs 2>&1
            $Exit = $LASTEXITCODE
            $HostResult = Get-ReportResult $HostReport
            $ClientResult = Get-ReportResult $ClientReport
            $Ok = ($Exit -eq 0) -and ($HostResult -eq "PASS") -and ($ClientResult -eq "PASS")
            $SavedStatus = ""
            if (-not $Ok) {
                $Failed++
                $SavedStatus = Save-Failure $Index $HostLag $StartDelayMs $Exit $HostResult $ClientResult
            }
            $Row = [pscustomobject]@{
                Run = $Index
                HostLagMs = $HostLag
                ClientStartMs = $StartDelayMs
                Exit = $Exit
                Host = $HostResult
                Client = $ClientResult
                Result = if ($Ok) { "PASS" } else { "FAIL" }
                SavedStatus = $SavedStatus
            }
            $Rows += $Row
            $TableText = $Rows | Format-Table -AutoSize | Out-String -Width 220
            $Summary = @(
                "Projectile one-miss reproduction",
                "client lag: $LagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent; host lag cases: $HostLagCases; start delay cases: $StartDelayCases; rounds: $Rounds",
                "",
                $TableText.TrimEnd(),
                "",
                ("runs completed: {0}, failed: {1}" -f $Rows.Count, $Failed)
            )
            $Summary | Set-Content -Path $SummaryPath -Encoding ASCII
            if ($StopOnFailure -and -not $Ok) {
                $StopLoop = $true
                break
            }
        }
        if ($StopLoop) { break }
    }
    if ($StopLoop) { break }
}

$TableText = $Rows | Format-Table -AutoSize | Out-String -Width 220
Write-Host ""
Write-Host $TableText
Write-Host ("runs completed: {0}, failed: {1}" -f $Rows.Count, $Failed)
Write-Host "summary written to $SummaryPath"
if ($Failed -gt 0) { exit 1 }
exit 0
