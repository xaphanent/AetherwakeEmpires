# Focused check for the firing client's weapon actor channel at projectile impact.
# Normal projectile impacts now use the firing Marine's actor channel. The server closes the
# client's weapon channel and clears its owner/instigator just before the impact, while the
# Marine channel stays open.
# Both cases (with and without -WeaponAlwaysRelevantTest) must deliver the client's impact through
# the client Marine channel: the client executes the Marine impact on its own weapon and sees the
# impact or spawn latch. Both reports must pass.
# No MulticastProjectileImpact RPC may use either weapon channel, and the host shot must also use
# the host Marine channel SRTestMarineCharacter_0 instead of the host weapon channel
# SRTestProjectileWeapon_0.
# The client's own weapon and Marine names are read from its impact watch start line because
# actor instance suffixes can swap across runs. The server names are stable: server
# SRTestProjectileWeapon_1 / SRTestMarineCharacter_1 belong to the client, and server
# SRTestProjectileWeapon_0 / SRTestMarineCharacter_0 belong to the host.
# -EndImpactBeforeScan ends each impact actor right after spawn. The client must then pass the
# impact check through the weapon's spawn latch, with no impact actor seen.
param(
    [int]$LagMs = 0,
    [int]$HostLagMs = 0,
    [int]$LossPct = 0,
    [int]$HostLossPct = 0,
    [int]$ClientStartDelayMs = 14000,
    [switch]$EndImpactBeforeScan
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Runner = Join-Path $PSScriptRoot "run_net_projectile_test.ps1"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetProjectileHost.log"
$ClientLog = Join-Path $Logs "NetProjectileClient.log"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileWeaponChannelCheck.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The weapon channel test did not start."
    exit 1
}

$HostClientWeaponRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestProjectileWeapon /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestProjectileWeapon_1::MulticastProjectileImpact '
$HostHostWeaponRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestProjectileWeapon /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestProjectileWeapon_0::MulticastProjectileImpact '
$HostClientMarineRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestMarineCharacter /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestMarineCharacter_1::MulticastProjectileImpact '
$HostHostMarineRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestMarineCharacter /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestMarineCharacter_0::MulticastProjectileImpact '
$HostClientChannelClose = '^.*LogNetTraffic: UActorChannel::Close: ChIndex: \d+, Actor: SRTestProjectileWeapon /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestProjectileWeapon_1, Reason: Dormancy'
$ClientWaitEnd = '^.*\[NetProjectileObserve\] one-miss impact wait end: '
$ClientImpactPassActor = '^PASS\s+client sees the bolt impact\s+client weapon impact actor seen\s*$'
$ClientImpactPassLatch = '^PASS\s+client sees the bolt impact\s+client weapon impact effect spawned on the client\s*$'

function Get-ReportResult([string]$Path) {
    if (-not (Test-Path $Path)) { return "MISSING" }
    $Lines = @(Get-Content $Path)
    $Pass = @($Lines | Where-Object { $_ -match '^RESULT: PASS' }).Count
    $Fail = @($Lines | Where-Object { $_ -match '^RESULT: FAIL' }).Count
    if ($Pass -gt 0 -and $Fail -eq 0) { return "PASS" }
    if ($Fail -gt 0) { return "FAIL" }
    return "MISSING"
}

function Has-Line([string[]]$Lines, [string]$Pattern) {
    return @($Lines | Where-Object { $_ -match $Pattern }).Count -gt 0
}

function Get-LineCount([string[]]$Lines, [string]$Pattern) {
    return @($Lines | Where-Object { $_ -match $Pattern }).Count
}

function Get-LineIndex([string[]]$Lines, [string]$Pattern) {
    for ($i = 0; $i -lt $Lines.Count; $i++) {
        if ($Lines[$i] -match $Pattern) { return $i }
    }
    return -1
}

function Save-CaseFiles([string]$Slug) {
    $Prefix = Join-Path $ProjectRoot "Saved\WeaponChannelCheck_${Slug}"
    $Saved = @()
    foreach ($Pair in @(
        @{ Src = $HostReport; Dst = "${Prefix}_HostReport.txt" },
        @{ Src = $ClientReport; Dst = "${Prefix}_ClientReport.txt" },
        @{ Src = $HostLog; Dst = "${Prefix}_Host.log" },
        @{ Src = $ClientLog; Dst = "${Prefix}_Client.log" }
    )) {
        if (Test-Path $Pair.Src) {
            Copy-Item $Pair.Src $Pair.Dst -Force
            $Saved += $Pair.Dst
        }
    }
    return $Saved
}

function Run-ChannelCase([string]$Label, [string]$Slug, [string]$ExpectedAlwaysRelevant, [string[]]$ExtraArgs) {
    Write-Host ("=== weapon channel case: {0} ===" -f $Label)
    Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
    $ChildArgs = @(
        "-ExactAim", "-MissOne", "-WeaponChannelImpactTest",
        "-LagMs", "$LagMs", "-LossPct", "$LossPct", "-HostLossPct", "$HostLossPct",
        "-ClientStartDelayMs", "$ClientStartDelayMs"
    )
    if ($HostLagMs -gt 0) { $ChildArgs += @("-HostLagMs", "$HostLagMs") }
    if ($EndImpactBeforeScan) { $ChildArgs += "-EndImpactBeforeScan" }
    $ChildArgs += $ExtraArgs
    $null = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $Runner @ChildArgs 2>&1
    $Exit = $LASTEXITCODE

    $HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
    $ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
    $HostLogLines = if (Test-Path $HostLog) { @(Get-Content $HostLog) } else { @() }
    $ClientLogLines = if (Test-Path $ClientLog) { @(Get-Content $ClientLog) } else { @() }
    $HostResult = Get-ReportResult $HostReport
    $ClientResult = Get-ReportResult $ClientReport
    $Problems = @()

    # Read the client's own weapon and Marine names from the observer line; suffixes can swap.
    $ClientOwnWeapon = 'SRTestProjectileWeapon_0'
    $ClientOwnMarine = 'SRTestMarineCharacter_0'
    foreach ($Line in $ClientLogLines) {
        if ($Line -match '^.*\[NetProjectileObserve\] impact watch start: weapon=(\S+) .* owner=(\S+) ') {
            $ClientOwnWeapon = $Matches[1]
            $ClientOwnMarine = $Matches[2]
            break
        }
    }
    $ClientHostWeapon = if ($ClientOwnWeapon -eq 'SRTestProjectileWeapon_0') { 'SRTestProjectileWeapon_1' } else { 'SRTestProjectileWeapon_0' }
    $ClientHostMarine = if ($ClientOwnMarine -eq 'SRTestMarineCharacter_0') { 'SRTestMarineCharacter_1' } else { 'SRTestMarineCharacter_0' }
    $EscapedOwnWeapon = [regex]::Escape($ClientOwnWeapon)
    $EscapedHostWeapon = [regex]::Escape($ClientHostWeapon)
    $EscapedOwnMarine = [regex]::Escape($ClientOwnMarine)
    $EscapedHostMarine = [regex]::Escape($ClientHostMarine)
    $ClientWeaponOwnExecute = '^.*\[SRImpactNet\] multicast execute: weapon=' + $EscapedOwnWeapon + ' '
    $ClientWeaponHostExecute = '^.*\[SRImpactNet\] multicast execute: weapon=' + $EscapedHostWeapon + ' '
    $ClientOwnMarineExecute = '^.*\[SRImpactNet\] marine multicast execute: marine=' + $EscapedOwnMarine + ' .* weapon=' + $EscapedOwnWeapon + ' '
    $ClientHostMarineExecute = '^.*\[SRImpactNet\] marine multicast execute: marine=' + $EscapedHostMarine + ' .* weapon=' + $EscapedHostWeapon + ' '
    $ClientOwnSpawn = '^.*\[SRImpactNet\] impact effect spawned: weapon=' + $EscapedOwnWeapon + ' '
    $ClientOwnActorSeen = '^.*\[NetProjectileObserve\] impact actor seen: weapon=' + $EscapedOwnWeapon + ' effect=SRImpactEffect_'

    $HostClientWeaponRpcCount = Get-LineCount $HostLogLines $HostClientWeaponRpc
    $HostHostWeaponRpcCount = Get-LineCount $HostLogLines $HostHostWeaponRpc
    $HostClientMarineRpcCount = Get-LineCount $HostLogLines $HostClientMarineRpc
    $HostHostMarineRpcCount = Get-LineCount $HostLogLines $HostHostMarineRpc
    $HostClientCloseCount = Get-LineCount $HostLogLines $HostClientChannelClose
    $ClientWeaponOwnExecuteCount = Get-LineCount $ClientLogLines $ClientWeaponOwnExecute
    $ClientWeaponHostExecuteCount = Get-LineCount $ClientLogLines $ClientWeaponHostExecute
    $ClientOwnMarineExecuteCount = Get-LineCount $ClientLogLines $ClientOwnMarineExecute
    $ClientHostMarineExecuteCount = Get-LineCount $ClientLogLines $ClientHostMarineExecute
    $ClientOwnSpawnCount = Get-LineCount $ClientLogLines $ClientOwnSpawn
    $ClientOwnActorSeenCount = Get-LineCount $ClientLogLines $ClientOwnActorSeen

    if ($HostResult -ne "PASS") { $Problems += "host report $HostResult" }
    if ($ClientResult -ne "PASS") { $Problems += "client report $ClientResult" }
    if ($Exit -ne 0) { $Problems += "runner exit $Exit" }
    if ($HostClientCloseCount -lt 1) { $Problems += "host log did not show the client weapon actor channel close" }
    $ExpectedTestLine = 'weapon channel impact test: weapon=SRTestProjectileWeapon_1 closed=1 alwaysRelevant=' + $ExpectedAlwaysRelevant + ' '
    if (-not (Has-Line $HostLogLines $ExpectedTestLine)) {
        $Problems += "host log did not show closed weapon channel with alwaysRelevant=$ExpectedAlwaysRelevant"
    }
    if (-not (Has-Line $HostLogLines '\[SRImpactNet\] weapon channel impact test restored: weapon=SRTestProjectileWeapon_1 t=')) {
        $Problems += "host log did not show the weapon channel impact test restored"
    }
    if ($HostClientWeaponRpcCount -ne 0) { $Problems += "host sent impact RPC on the client weapon channel $HostClientWeaponRpcCount time(s), expected 0" }
    if ($HostHostWeaponRpcCount -ne 0) { $Problems += "host sent impact RPC on the host weapon channel $HostHostWeaponRpcCount time(s), expected 0" }
    if ($HostClientMarineRpcCount -ne 1) { $Problems += "host Sent RPC count for client Marine was $HostClientMarineRpcCount, expected 1" }
    if ($HostHostMarineRpcCount -ne 1) { $Problems += "host Sent RPC count for host Marine was $HostHostMarineRpcCount, expected 1" }
    $CloseIndex = Get-LineIndex $HostLogLines $HostClientChannelClose
    $MarineRpcIndex = Get-LineIndex $HostLogLines $HostClientMarineRpc
    if ($CloseIndex -lt 0 -or $MarineRpcIndex -lt 0 -or $MarineRpcIndex -lt $CloseIndex) {
        $Problems += "host did not send the client Marine impact RPC after the weapon channel close"
    }
    if ($ClientWeaponOwnExecuteCount -ne 0) { $Problems += "client executed weapon multicast on its own weapon $ClientWeaponOwnExecuteCount time(s), expected 0" }
    if ($ClientWeaponHostExecuteCount -ne 0) { $Problems += "client executed weapon multicast on the host weapon replica $ClientWeaponHostExecuteCount time(s), expected 0" }
    if ($ClientOwnMarineExecuteCount -lt 1) { $Problems += "client never executed the Marine impact multicast on its own Marine" }
    if ($ClientOwnSpawnCount -lt 1) { $Problems += "client never spawned impact effect on its own weapon" }
    if ($ClientHostMarineExecuteCount -ne 1) { $Problems += "client executed host-shot Marine multicast $ClientHostMarineExecuteCount time(s), expected 1" }
    if ($EndImpactBeforeScan) {
        if ($ClientOwnActorSeenCount -ne 0) { $Problems += "client saw its own impact actor $ClientOwnActorSeenCount time(s), expected 0 with -EndImpactBeforeScan" }
        if (-not (Has-Line $ClientLogLines ($ClientWaitEnd + '.*waited=\d+\.\d+ sawImpact=1 actor=0 spawnLatch=1 weapon=' + $EscapedOwnWeapon + ' '))) {
            $Problems += "client wait end did not show recovered spawn latch with no actor (sawImpact=1 actor=0 spawnLatch=1)"
        }
        if (-not (Has-Line $ClientLines $ClientImpactPassLatch)) {
            $Problems += "client report did not pass client sees the bolt impact with client weapon impact effect spawned on the client"
        }
        if (Has-Line $ClientLines 'client weapon impact actor seen') {
            $Problems += "client report claimed the impact actor was seen with -EndImpactBeforeScan"
        }
    } else {
        if ($ClientOwnActorSeenCount -lt 1) { $Problems += "client never saw its own impact actor" }
        if (-not (Has-Line $ClientLogLines ($ClientWaitEnd + '.*waited=\d+\.\d+ sawImpact=1 actor=1 spawnLatch=1 weapon=' + $EscapedOwnWeapon + ' '))) {
            $Problems += "client wait end did not show impact actor and spawn latch (sawImpact=1 actor=1 spawnLatch=1)"
        }
        if (-not (Has-Line $ClientLines $ClientImpactPassActor)) {
            $Problems += "client report did not pass client sees the bolt impact with client weapon impact actor seen"
        }
    }

    $Saved = @(Save-CaseFiles $Slug)
    $Ok = $Problems.Count -eq 0
    Write-Host ("case result: {0} - host {1}, client {2}, exit {3}, expectation {4}{5}" -f `
        $Label, $HostResult, $ClientResult, $Exit, $(if ($Ok) { "PASS" } else { "FAIL" }), `
        $(if ($Ok) { "" } else { ": " + ($Problems -join "; ") }))
    return [pscustomobject]@{
        Case = $Label
        Exit = $Exit
        Host = $HostResult
        Client = $ClientResult
        Expectation = if ($Ok) { "PASS" } else { "FAIL" }
        Problems = if ($Problems.Count -eq 0) { "none" } else { $Problems -join "; " }
        SavedFiles = $Saved
    }
}

$SlugPrefix = if ($EndImpactBeforeScan) { "EndImpactBeforeScan_" } else { "" }
$Rows = @()
$Rows += Run-ChannelCase "with always-relevant" "${SlugPrefix}WithAlwaysRelevant" "1" @("-WeaponAlwaysRelevantTest")
$Rows += Run-ChannelCase "without always-relevant" "${SlugPrefix}WithoutAlwaysRelevant" "0" @()

$Failed = @($Rows | Where-Object { $_.Expectation -ne "PASS" }).Count
$TableText = $Rows | Select-Object Case, Exit, Host, Client, Expectation, Problems | Format-Table -AutoSize | Out-String -Width 240
$SavedLines = @()
foreach ($Row in $Rows) {
    foreach ($File in $Row.SavedFiles) {
        $SavedLines += ("  {0}: {1}" -f $Row.Case, $File)
    }
}
Write-Host ""
Write-Host $TableText
$Summary = @(
    "Focused weapon actor channel impact test",
    "client lag: $LagMs ms; host lag: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent; client start delay: $ClientStartDelayMs ms",
    ("client flag: {0}" -f $(if ($EndImpactBeforeScan) { "-EndImpactBeforeScan" } else { "none" })),
    "condition: weapon actor channel closed and weapon owner/instigator cleared just before the impact through the normal Marine actor channel",
    "full-run check: both cases deliver the client impact through the client Marine channel; no MulticastProjectileImpact RPC uses either weapon channel; the host shot also uses the host Marine channel",
    "",
    $TableText.TrimEnd(),
    "",
    "saved case files:"
) + $SavedLines + @(
    "",
    ("cases run: {0}, failed: {1}" -f $Rows.Count, $Failed)
)
$Summary | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host "summary written to $SummaryPath"
if ($Failed -gt 0) { exit 1 }
exit 0
