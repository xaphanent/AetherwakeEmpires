# Focused check for the firing client's Marine actor channel at projectile impact.
# Normal projectile impacts now use this Marine actor channel route. The server closes the
# client's Marine channel, clears its owner/instigator, sets bOnlyRelevantToOwner = true and
# enables the test-only irrelevance flag just before ASRMarineCharacter::MulticastProjectileImpact.
# Case 1 (with always-relevant test switch): the server must send the impact RPC on the client's
# server-side Marine SRTestMarineCharacter_1, and the client must receive and apply the impact on
# its own weapon. Both reports must pass.
# Case 2 (without the switch): the server must never send that Marine impact RPC during the whole
# run, and the client must never execute the Marine impact or spawn its own impact during the whole
# run. The host report must pass, and the client report must fail only "client sees the bolt
# impact" after its 20 s wait.
# In both cases the host shot uses the normal route through the host Marine channel
# SRTestMarineCharacter_0, and no MulticastProjectileImpact RPC uses either weapon channel.
# Actor suffixes on the client can swap across runs, so the client's own weapon and Marine names
# are read from its impact watch start line.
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
$SummaryPath = Join-Path $ProjectRoot "Saved\NetProjectileMarineChannelCheck.txt"

if (-not (Test-Path $Runner)) {
    Write-Host "Projectile test runner not found: $Runner. The Marine channel test did not start."
    exit 1
}

$HostClientMarineRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestMarineCharacter /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestMarineCharacter_1::MulticastProjectileImpact '
$HostHostMarineRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestMarineCharacter /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestMarineCharacter_0::MulticastProjectileImpact '
$HostClientWeaponRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestProjectileWeapon /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestProjectileWeapon_1::MulticastProjectileImpact '
$HostHostWeaponRpc = '^.*LogNetTraffic:\s+Sent RPC: SRTestProjectileWeapon /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestProjectileWeapon_0::MulticastProjectileImpact '
$HostMarineChannelClose = '^.*LogNetTraffic: UActorChannel::Close: ChIndex: \d+, Actor: SRTestMarineCharacter /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.SRTestMarineCharacter_1, Reason: Dormancy'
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
    $Prefix = Join-Path $ProjectRoot "Saved\MarineChannelCheck_${Slug}"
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

function Run-ChannelCase([string]$Label, [string]$Slug, [bool]$ExpectClientImpact, [string[]]$ExtraArgs) {
    Write-Host ("=== Marine channel case: {0} ===" -f $Label)
    Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue
    $ChildArgs = @(
        "-ExactAim", "-MissOne", "-MarineChannelImpactTest",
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

    $ClientMarineChannelCleanup = '^.*LogNetTraffic: UActorChannel::CleanUp \(ChIndex: \d+\): SRTestMarineCharacter /Game/Maps/L_CoverTest\.L_CoverTest:PersistentLevel\.' + $EscapedOwnMarine + ' \| NetGuid: \d+ \| Reason: Dormancy'
    $ClientOwnMarineExecute = '^.*\[SRImpactNet\] marine multicast execute: marine=' + $EscapedOwnMarine + ' .* weapon=' + $EscapedOwnWeapon + ' '
    $ClientHostMarineExecute = '^.*\[SRImpactNet\] marine multicast execute: marine=' + $EscapedHostMarine + ' .* weapon=' + $EscapedHostWeapon + ' '
    $ClientOwnWeaponExecute = '^.*\[SRImpactNet\] multicast execute: weapon=' + $EscapedOwnWeapon + ' '
    $ClientHostWeaponExecute = '^.*\[SRImpactNet\] multicast execute: weapon=' + $EscapedHostWeapon + ' '
    $ClientOwnSpawn = '^.*\[SRImpactNet\] impact effect spawned: weapon=' + $EscapedOwnWeapon + ' '
    $ClientOwnActorSeen = '^.*\[NetProjectileObserve\] impact actor seen: weapon=' + $EscapedOwnWeapon + ' effect=SRImpactEffect_'

    $HostClientMarineRpcCount = Get-LineCount $HostLogLines $HostClientMarineRpc
    $HostHostMarineRpcCount = Get-LineCount $HostLogLines $HostHostMarineRpc
    $HostClientWeaponRpcCount = Get-LineCount $HostLogLines $HostClientWeaponRpc
    $HostHostWeaponRpcCount = Get-LineCount $HostLogLines $HostHostWeaponRpc
    $HostMarineCloseCount = Get-LineCount $HostLogLines $HostMarineChannelClose
    $ClientMarineCleanupCount = Get-LineCount $ClientLogLines $ClientMarineChannelCleanup
    $ClientOwnMarineExecuteCount = Get-LineCount $ClientLogLines $ClientOwnMarineExecute
    $ClientHostMarineExecuteCount = Get-LineCount $ClientLogLines $ClientHostMarineExecute
    $ClientOwnWeaponExecuteCount = Get-LineCount $ClientLogLines $ClientOwnWeaponExecute
    $ClientHostWeaponExecuteCount = Get-LineCount $ClientLogLines $ClientHostWeaponExecute
    $ClientOwnSpawnCount = Get-LineCount $ClientLogLines $ClientOwnSpawn
    $ClientOwnActorSeenCount = Get-LineCount $ClientLogLines $ClientOwnActorSeen

    if ($HostResult -ne "PASS") { $Problems += "host report $HostResult" }
    if ($HostMarineCloseCount -lt 1) { $Problems += "host log did not show the client Marine actor channel close" }
    if ($ClientMarineCleanupCount -lt 1) { $Problems += "client log did not show the Marine actor channel cleanup" }
    if ($HostClientWeaponRpcCount -ne 0) { $Problems += "host sent the client weapon impact RPC $HostClientWeaponRpcCount time(s), expected 0" }
    if ($HostHostWeaponRpcCount -ne 0) { $Problems += "host sent the host weapon impact RPC $HostHostWeaponRpcCount time(s), expected 0" }
    if ($HostHostMarineRpcCount -ne 1) { $Problems += "host Sent RPC count for host Marine was $HostHostMarineRpcCount, expected 1" }
    if ($ClientOwnWeaponExecuteCount -ne 0) { $Problems += "client executed weapon multicast on its own weapon $ClientOwnWeaponExecuteCount time(s), expected 0" }
    if ($ClientHostWeaponExecuteCount -ne 0) { $Problems += "client executed weapon multicast on the host weapon replica $ClientHostWeaponExecuteCount time(s), expected 0" }
    if ($ClientHostMarineExecuteCount -ne 1) { $Problems += "client executed host-shot Marine multicast $ClientHostMarineExecuteCount time(s), expected 1" }
    $WaitEndIndex = Get-LineIndex $ClientLogLines $ClientWaitEnd
    $HostShotExecuteIndex = Get-LineIndex $ClientLogLines $ClientHostMarineExecute
    if ($WaitEndIndex -lt 0 -or $HostShotExecuteIndex -lt 0 -or $HostShotExecuteIndex -lt $WaitEndIndex) {
        $Problems += "client host-shot Marine multicast did not follow the 20 s impact wait as expected"
    }
    if (-not (Has-Line $HostLogLines '^.*\[SRImpactNet\] marine channel impact test restored: marine=SRTestMarineCharacter_1 weapon=SRTestProjectileWeapon_1 t=')) {
        $Problems += "host log did not show the Marine channel impact test restored"
    }

    if ($ExpectClientImpact) {
        if ($Exit -ne 0) { $Problems += "runner exit $Exit" }
        if ($ClientResult -ne "PASS") { $Problems += "client report $ClientResult" }
        if (-not (Has-Line $HostLogLines '^.*\[SRImpactNet\] marine channel impact test: marine=SRTestMarineCharacter_1 weapon=SRTestProjectileWeapon_1 closed=1 alwaysRelevant=1 onlyRelevantToOwner=1 owner=none instigator=none t=')) {
            $Problems += "host log did not show closed Marine channel with alwaysRelevant=1"
        }
        if ($HostClientMarineRpcCount -ne 1) { $Problems += "host Sent RPC count for client Marine was $HostClientMarineRpcCount, expected 1" }
        $CloseIndex = Get-LineIndex $HostLogLines $HostMarineChannelClose
        $RpcIndex = Get-LineIndex $HostLogLines $HostClientMarineRpc
        if ($CloseIndex -lt 0 -or $RpcIndex -lt 0 -or $RpcIndex -lt $CloseIndex) {
            $Problems += "host did not send the client Marine impact RPC after the channel close"
        }
        if ($ClientOwnMarineExecuteCount -lt 1) { $Problems += "client never executed the Marine impact multicast" }
        if ($ClientOwnSpawnCount -lt 1) { $Problems += "client never spawned impact effect on its own weapon" }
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
    } else {
        if ($Exit -ne 1) { $Problems += "runner exit $Exit (expected 1)" }
        if ($ClientResult -ne "FAIL") { $Problems += "client report $ClientResult (expected FAIL)" }
        if (-not (Has-Line $HostLogLines '^.*\[SRImpactNet\] marine channel impact test: marine=SRTestMarineCharacter_1 weapon=SRTestProjectileWeapon_1 closed=1 alwaysRelevant=0 onlyRelevantToOwner=1 owner=none instigator=none t=')) {
            $Problems += "host log did not show closed Marine channel with alwaysRelevant=0"
        }
        $FailLines = @($ClientLines | Where-Object { $_ -match '^FAIL\s' } | Select-Object -Unique)
        $ExpectedFailure = '^FAIL\s+client sees the bolt impact\s+no client weapon impact actor or spawned effect latch seen after 20\.0 s'
        if ($FailLines.Count -ne 1 -or -not (Has-Line $FailLines $ExpectedFailure)) {
            $Problems += "client failures did not match only client sees the bolt impact after 20.0 s"
        }
        if (Has-Line $ClientLines '^PASS\s+client sees the bolt impact') {
            $Problems += "client report passed client sees the bolt impact without always-relevant"
        }
        if ($HostClientMarineRpcCount -ne 0) { $Problems += "host sent the client Marine impact RPC $HostClientMarineRpcCount time(s), expected 0" }
        if ($ClientOwnMarineExecuteCount -ne 0) { $Problems += "client executed the client Marine impact multicast $ClientOwnMarineExecuteCount time(s), expected 0" }
        if ($ClientOwnSpawnCount -ne 0) { $Problems += "client spawned impact effect on its own weapon $ClientOwnSpawnCount time(s), expected 0" }
        if ($ClientOwnActorSeenCount -ne 0) { $Problems += "client saw its own impact actor $ClientOwnActorSeenCount time(s), expected 0" }
        if (-not (Has-Line $ClientLogLines ($ClientWaitEnd + '.*waited=20\.\d+ sawImpact=0 actor=0 spawnLatch=0 weapon=' + $EscapedOwnWeapon + ' '))) {
            $Problems += "client wait end did not show the missing impact actor and latch after 20 s (sawImpact=0 actor=0 spawnLatch=0)"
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
$Rows += Run-ChannelCase "with always-relevant" "${SlugPrefix}WithAlwaysRelevant" $true @("-MarineAlwaysRelevantTest")
$Rows += Run-ChannelCase "without always-relevant" "${SlugPrefix}WithoutAlwaysRelevant" $false @()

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
    "Focused Marine actor channel impact test",
    "client lag: $LagMs ms; host lag: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent; client start delay: $ClientStartDelayMs ms",
    ("client flag: {0}" -f $(if ($EndImpactBeforeScan) { "-EndImpactBeforeScan" } else { "none" })),
    "condition: firing client Marine actor channel closed; Marine owner/instigator cleared, onlyRelevantToOwner set and test irrelevance enabled just before the normal Marine-channel impact multicast",
    "full-run check: without always-relevant, server sends no Marine impact RPC for the client Marine and the client never executes the Marine impact, spawns its own weapon impact or sees its own impact actor; the host shot uses the host Marine channel in both cases and no weapon impact RPC is sent",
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
