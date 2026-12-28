# Runs the normal projectile burst over a lag and packet-loss matrix and writes a summary table.
# Each case runs Scripts/run_net_projectile_test.ps1 with only the normal burst.
# -Cases takes comma-separated entries in the form lagMs:clientLossPct:hostLossPct.
# The client loss is client-to-host; the host loss is host-to-client.
# -Runs repeats the whole matrix for a stability check.
# The table is written to Saved/NetProjectileMatrix.txt.
param(
    [string]$Cases = "0:0:0,150:0:0,250:0:0,250:10:0,250:0:10,150:15:15",
    [int]$Runs = 1
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $PSScriptRoot "run_net_projectile_test.ps1"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileMatrix.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The matrix did not start."
    exit 1
}
if ($Runs -lt 1) {
    Write-Host "Runs must be 1 or more."
    exit 1
}

function Get-ReportResult([string[]]$Lines) {
    foreach ($Line in $Lines) {
        if ($Line -match '^RESULT: (PASS|FAIL) \((\d+) checks, (\d+) failed\)') {
            $Passed = [int]$Matches[2] - [int]$Matches[3]
            return "{0} {1}/{2}" -f $Matches[1], $Passed, $Matches[2]
        }
    }
    return "NO REPORT"
}

function Get-FirstMatch([string[]]$Lines, [string]$Pattern) {
    foreach ($Line in $Lines) {
        if ($Line -match $Pattern) {
            return $Matches[1]
        }
    }
    return "?"
}

function Get-PairMatch([string[]]$Lines, [string]$Pattern) {
    foreach ($Line in $Lines) {
        if ($Line -match $Pattern) {
            return "{0}/{1}" -f $Matches[1], $Matches[2]
        }
    }
    return "?"
}

$Rows = @()
$CaseIndex = 0
$Entries = @($Cases -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne '' })
if ($Entries.Count -eq 0) {
    Write-Host "No cases given."
    exit 1
}
$TotalCases = $Entries.Count * $Runs

for ($Run = 1; $Run -le $Runs; $Run++) {
    foreach ($Entry in $Entries) {
        $Parts = $Entry.Split(':')
        if ($Parts.Count -lt 2 -or $Parts.Count -gt 3) {
            Write-Host "Bad case '$Entry'. Use lagMs:clientLossPct:hostLossPct."
            exit 1
        }
        $LagMs = [int]$Parts[0]
        $ClientLoss = [int]$Parts[1]
        $HostLoss = if ($Parts.Count -ge 3) { [int]$Parts[2] } else { 0 }
        $CaseIndex++

        Write-Host ("[{0}/{1}] run {2}: lag {3} ms, client loss {4} percent, host loss {5} percent" -f `
            $CaseIndex, $TotalCases, $Run, $LagMs, $ClientLoss, $HostLoss)

        $ChildArgs = @("-LagMs", "$LagMs", "-SkipMissOne", "-SkipMissAll")
        if ($ClientLoss -gt 0) { $ChildArgs += @("-LossPct", "$ClientLoss") }
        if ($HostLoss -gt 0) { $ChildArgs += @("-HostLossPct", "$HostLoss") }
        Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
        $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ChildArgs 2>&1
        $RunnerExit = $LASTEXITCODE

        $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
        $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }

        $HostResult = Get-ReportResult $HostLines
        $ClientResult = Get-ReportResult $ClientLines
        # Rounds: server and client round counts from the current host check text.
        $Rounds = Get-PairMatch $HostLines 'server (\d+) rounds.*?client reported (\d+) rounds'
        if ($Rounds -eq '?') {
            $HostRounds = Get-FirstMatch $HostLines 'server (\d+) rounds'
            $ClientRounds = Get-FirstMatch $ClientLines 'reported ammo \d+ to \d+ \((\d+) rounds'
            if ($HostRounds -ne '?' -and $ClientRounds -ne '?') {
                $Rounds = "$HostRounds/$ClientRounds"
            }
        }
        # Hit-flash messages: host sent and client received counts. Current wording:
        # "hit-flash messages: host sent N, client received M, shown S, missed X".
        $Flashes = Get-PairMatch $ClientLines 'hit-flash messages:\s*host sent (\d+),\s*client received (\d+)'
        if ($Flashes -eq '?') {
            $Flashes = Get-PairMatch $ClientLines 'hit-flash messages:.*?sent (\d+).*?received (\d+)'
        }
        if ($Flashes -eq '?') {
            $Flashes = Get-PairMatch $ClientLines '\(last seen (\d+),.*?received (\d+)\)'
        }
        if ($Flashes -eq '?') {
            $Flashes = Get-PairMatch $ClientLines '\(shown messages \d+,\s*received messages (\d+),\s*last message seen (\d+)\)'
            if ($Flashes -ne '?') {
                $Parts = $Flashes.Split('/')
                $Flashes = "{0}/{1}" -f $Parts[1], $Parts[0]
            }
        }
        if ($Flashes -eq '?') {
            $Flashes = Get-PairMatch $ClientLines 'client sees the host shot hit flash.*?\(last seen (\d+),\s*shown \d+,\s*received (\d+)\)'
        }
        # Burst flash: white flashes from the client's own burst, host report then client report.
        # Current host wording: 'flash colour R 1.00 G 1.00 B 1.00, N flashes, ...'.
        $HostFlash = Get-FirstMatch $HostLines 'flash colour R [0-9.]+ G [0-9.]+ B [0-9.]+,\s*(\d+)\s+flashes?'
        if ($HostFlash -eq '?') {
            $HostFlash = Get-FirstMatch $HostLines 'client hit flashes the board white.*?(\d+)\s+flashes?'
        }
        if ($HostFlash -eq '?') {
            $HostFlash = Get-FirstMatch $HostLines 'flashes the board white.*?(\d+)\s+flashes?'
        }
        if ($HostFlash -eq '?') {
            $HostFlash = Get-FirstMatch $HostLines '(\d+)\s+flashes?\b'
        }
        # Current client white-flash check: 'client counts at least one board hit flash'
        # with detail 'visible white hit flash seen N times, longest ... s; CAUSE
        # (shown messages S, received messages R, last message seen L)'.
        $ClientFlash = Get-FirstMatch $ClientLines 'client counts at least one board hit flash\s+visible white hit flash seen (\d+) times'
        if ($ClientFlash -eq '?') {
            $ClientFlash = Get-FirstMatch $ClientLines 'visible white hit flash seen (\d+) times'
        }
        $ClientFlashCause = Get-FirstMatch $ClientLines 'visible white hit flash seen \d+ times,.*?;\s*(.+?)\s*\(shown messages'
        if ($ClientFlashCause -eq '?') {
            $ClientFlashCause = Get-FirstMatch $ClientLines 'visible white hit flash.*?;\s*(.+?)\s*\(shown messages'
        }
        # Host shot rock: current host wording has 'host shot board pivot exceeds
        # 3 deg on the server' and the detail 'pivot pitch reached N deg on the server's copy'.
        $HostRock = Get-FirstMatch $HostLines 'host shot board pivot exceeds 3 deg on the server.*?pivot pitch reached ([0-9.-]+)\s*deg'
        if ($HostRock -eq '?') {
            $HostRock = Get-FirstMatch $HostLines 'server board pivot exceeds 3 deg after a hit.*?pivot pitch reached ([0-9.-]+)\s*deg'
        }
        if ($HostRock -eq '?') {
            $HostRock = Get-FirstMatch $HostLines 'board pivot exceeds 3 deg.*?([0-9.-]+)\s*deg'
        }
        if ($HostRock -eq '?') {
            $HostRock = Get-FirstMatch $HostLines 'pivot pitch reached ([0-9.-]+)\s*deg while the board was up'
        }
        # Client host shot rock: current wording is 'client sees the host shot
        # rock the board' with 'host shot rock pitch reached N deg' in the detail.
        $ClientRock = Get-FirstMatch $ClientLines 'client sees the host shot rock the board.*?host shot rock pitch reached ([0-9.-]+)\s*deg'
        if ($ClientRock -eq '?') {
            $ClientRock = Get-FirstMatch $ClientLines 'host shot rock.*?([0-9.-]+)\s*deg'
        }
        if ($ClientRock -eq '?') {
            $ClientRock = Get-FirstMatch $ClientLines 'board rock.*?([0-9.-]+)\s*deg'
        }
        if ($ClientRock -eq '?') {
            $ClientRock = Get-FirstMatch $ClientLines 'rock pitch reached ([0-9.-]+)\s*deg'
        }

        $Rows += [pscustomobject]@{
            Run = $Run
            LagMs = $LagMs
            ClientLoss = $ClientLoss
            HostLoss = $HostLoss
            Exit = $RunnerExit
            Host = $HostResult
            Client = $ClientResult
            Rounds = $Rounds
            Flashes = $Flashes
            BurstFlash = "$HostFlash/$ClientFlash"
            FlashCause = $ClientFlashCause
            RockPitch = "$HostRock/$ClientRock"
        }
    }
}

$TableFormat = '{0,3} {1,5} {2,10} {3,8} {4,4} {5,-10} {6,-10} {7,-6} {8,-7} {9,-10} {10,-62} {11,-9}'
$TableLines = @(
    ($TableFormat -f 'Run', 'LagMs', 'ClientLoss', 'HostLoss', 'Exit', 'Host', 'Client', 'Rounds', 'Flashes', 'BurstFlash', 'FlashCause', 'RockPitch'),
    ($TableFormat -f '---', '-----', '----------', '--------', '----', '----', '------', '------', '-------', '----------', '----------', '---------')
)
foreach ($Row in $Rows) {
    $TableLines += ($TableFormat -f $Row.Run, $Row.LagMs, $Row.ClientLoss, $Row.HostLoss, $Row.Exit, $Row.Host, $Row.Client, $Row.Rounds, $Row.Flashes, $Row.BurstFlash, $Row.FlashCause, $Row.RockPitch)
}
$TableText = $TableLines -join "`r`n"
$FailedRows = @($Rows | Where-Object { $_.Exit -ne 0 -or $_.Host -notmatch '^PASS' -or $_.Client -notmatch '^PASS' })
$FirstBuild = if (Test-Path $HostReport) { Get-Content $HostReport -TotalCount 1 } else { "BUILD: no report" }

Write-Host ""
Write-Host $TableText
Write-Host ("cases run: {0}, failed: {1}" -f $Rows.Count, $FailedRows.Count)

$SummaryLines = @(
    "Projectile test matrix",
    "cases: $Cases, runs: $Runs",
    $FirstBuild,
    "",
    $TableText.TrimEnd(),
    "",
    ("cases run: {0}, failed: {1}" -f $Rows.Count, $FailedRows.Count)
)
$SummaryLines | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host "summary written to $SummaryPath"

if ($FailedRows.Count -gt 0) {
    exit 1
}
exit 0
