# Two-player catalog weapon, part and inventory network test under latency and packet loss.
# The client sends real weapon switch keys (E, Z), part cycle keys (1-6) and movement/crouch keys
# to a listen host. The 14 weapon and inventory steps check:
#  - starter inventory replication: 5 owned weapons, 6 loose parts, 30 alloy,
#  - next and previous catalog weapon switching and wrap-around,
#  - server part equip replicating the fitted part, loose inventory and saved build,
#  - optic and barrel slot cycling through owned loose parts, with replaced parts returned,
#  - saved build retained while switched away and restored with the same part serials,
#  - client and server agree on equipped weapon, attachment count, parts, loose inventory, build and stats,
#  - stress step 13: 13 weapon and part keys sent back to back under the same latency and loss,
#    then both copies settle on the same final weapon, saved builds, loose inventory and stats,
#  - overlap stress step 14: overlapping weapon and part keys sent while the case 13 secondary
#    acknowledgement is still in flight, with the case 14 command crossing that burst, then both
#    copies converge on the same final weapon, saved builds, empty loose inventory and stats.
# Cases 15..34 check the looping body montage on both host and client copies:
#  - Idle, Run, Sprint, Walk and Crouch (CoverCrouching) for Pistol, Rifle, Shotgun and Sniper,
#  - montage AM_<State>_<Family> plays on the Marine skeleton, advances in time and matches the
#    equipped weapon family on the server copy and the client copy.
param(
    [int]$LagMs = 150,
    [int]$HostLagMs = 150,
    [int]$LossPct = 30,
    [int]$HostLossPct = 30,
    [int]$ClientStartDelayMs = 14000,
    [int]$LaneHoldSeconds = 0
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$Cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetWeaponHost.log"
$ClientLog = Join-Path $Logs "NetWeaponClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetWeaponHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetWeaponClientReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetWeaponCheck.txt"

if (-not (Test-Path $UBT) -or -not (Test-Path $Project)) {
    Write-Host "Build tool or project not found. The catalog weapon network test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the catalog weapon network test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The catalog weapon network test did not start."
    exit $LASTEXITCODE
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $HostReport, $ClientReport, $HostLog, $ClientLog -ErrorAction SilentlyContinue

$ServerArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-nullrhi", "-SRNetWeaponTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)
if ($HostLossPct -gt 0) { $ServerArgs += "-SRHostLoss=$HostLossPct" }
if ($HostLagMs -gt 0) { $ServerArgs += "-SRHostLag=$HostLagMs" }
if ($LaneHoldSeconds -gt 0) { $ServerArgs += "-SRLaneHold=$LaneHoldSeconds" }

# Cap the headless client frame rate: without the renderer it runs about 2000 frames a
# second, which fills the engine's 96 saved-move limit and floods the log with
# "CreateSavedMove: Hit limit of 96 saved moves" warnings.
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetWeaponObserver",
    "-log", "-abslog=`"$ClientLog`""
)
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }

Write-Host "client latency: $LagMs ms; host latency: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent"
$Server = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ServerArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$Client = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(300 + 12 * $LaneHoldSeconds)
while ((Get-Date) -lt $Deadline) {
    if ($Server.HasExited -and $Client.HasExited) { break }
    Start-Sleep -Seconds 1
}
foreach ($Process in @($Server, $Client)) {
    if (-not $Process.HasExited) { Stop-Process -Id $Process.Id -Force }
}

$HostLines = if (Test-Path $HostReport) { @(Get-Content $HostReport) } else { @() }
$ClientLines = if (Test-Path $ClientReport) { @(Get-Content $ClientReport) } else { @() }
$HostLogLines = if (Test-Path $HostLog) { @(Get-Content $HostLog) } else { @() }
$ClientLogLines = if (Test-Path $ClientLog) { @(Get-Content $ClientLog) } else { @() }

function Has-Line([string[]]$Lines, [string]$Pattern) {
    return @($Lines | Where-Object { $_ -match $Pattern }).Count -gt 0
}

function Get-Result([string[]]$Lines) {
    $ResultLine = @($Lines | Where-Object { $_ -match '^RESULT:\s' })
    if ($ResultLine.Count -eq 0) { return "MISSING" }
    if ($ResultLine[-1] -match '^RESULT:\s*PASS') { return "PASS" }
    if ($ResultLine[-1] -match '^RESULT:\s*FAIL') { return "FAIL" }
    return "UNKNOWN"
}

$HostResult = Get-Result $HostLines
$ClientResult = Get-Result $ClientLines
$Problems = @()

if ($HostResult -ne "PASS") { $Problems += "host report $HostResult" }
if ($ClientResult -ne "PASS") { $Problems += "client report $ClientResult" }
if (-not (Has-Line $HostLines '^RESULT:\s*PASS \(34 checks, 0 failed\)')) { $Problems += "host report was not PASS (34 checks, 0 failed)" }
if (-not (Has-Line $ClientLines '^RESULT:\s*PASS \(34 checks, 0 failed\)')) { $Problems += "client report was not PASS (34 checks, 0 failed)" }

$HostCases = @(
    'Case 1 server: client inventory starts with the replicated starter kit.*owned 5 \(5 unique 1, starter 1\).*loose 6 .*alloy 30.*viper build empty 1',
    'Case 2 server: next weapon key switches the client to viper_compact.*weapon=viper_compact attached=1 owner=1',
    'Case 3 server: next weapon key switches the client to service_mag_pistol.*weapon=service_mag_pistol attached=1 owner=1',
    'Case 4 server: previous weapon key switches the client back to viper_compact.*weapon=viper_compact attached=1 owner=1',
    'Case 5 server: previous weapon key wraps the client to breach_shotgun.*weapon=breach_shotgun attached=1 owner=1',
    'Case 6 server: server switch and part equip update the client optic and inventory.*weapon=viper_compact.*optic_long_scope#.*loose 7',
    'Case 7 server: optic slot key cycles to optic_compact_reddot.*optic_compact_reddot#.*loose 7',
    'Case 8 server: barrel slot key equips barrel_long_marksman.*barrel_long_marksman#.*optic_compact_reddot#.*loose 6',
    'Case 9 server: barrel slot key cycles to barrel_heavy_siege.*barrel_heavy_siege#.*optic_compact_reddot#.*loose 6',
    'Case 10 server: barrel slot key wraps back to barrel_long_marksman.*barrel_long_marksman#.*optic_compact_reddot#.*loose 6',
    'Case 11 server: switching away keeps the saved viper build.*weapon=service_mag_pistol.*build=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,.*loose 6',
    'Case 12 server: switching back restores the saved viper build.*weapon=viper_compact.*loose 6 .*serialsPreserved=1',
    'Case 13 server: stress weapon and part key burst settles both copies.*weapon=crusher_magnum attached=1 owner=1.*settledSig=weapon=crusher_magnum;current=\[barrel_heavy_siege#\d+,-,-,-,-,-\];viper=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];service=\[-,optic_long_scope#\d+,-,-,-,-\];crusher=\[barrel_heavy_siege#\d+,-,-,-,-,-\];loose=\[.*\];owned=5;alloy=30',
    'Case 14 server: overlapping weapon and part keys during prior ack settle both copies.*weapon=viper_compact attached=1 owner=1.*settledSig=weapon=viper_compact;current=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];viper=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];service=\[-,optic_long_scope#\d+,-,-,-,core_tuned#\d+\];crusher=\[barrel_heavy_siege#\d+,-,mag_extended#\d+,-,-,-\];assault=\[-,-,-,stock_light_foregrip#\d+,-,-\];shotgun=\[-,-,-,-,muzzle_suppressor#\d+,-\];loose=\[\];owned=5;alloy=30'
)
$ClientCases = @(
    'Case 1 client: client inventory starts with the replicated starter kit.*owned 5 \(5 unique 1, starter 1\).*loose 6 .*alloy 30.*viper build empty 1',
    'Case 2 client: next weapon key switches the client to viper_compact.*weapon=viper_compact attached=1 owner=1',
    'Case 3 client: next weapon key switches the client to service_mag_pistol.*weapon=service_mag_pistol attached=1 owner=1',
    'Case 4 client: previous weapon key switches the client back to viper_compact.*weapon=viper_compact attached=1 owner=1',
    'Case 5 client: previous weapon key wraps the client to breach_shotgun.*weapon=breach_shotgun attached=1 owner=1',
    'Case 6 client: server switch and part equip update the client optic and inventory.*weapon=viper_compact.*optic_long_scope#.*loose 7',
    'Case 7 client: optic slot key cycles to optic_compact_reddot.*optic_compact_reddot#.*loose 7',
    'Case 8 client: barrel slot key equips barrel_long_marksman.*barrel_long_marksman#.*optic_compact_reddot#.*loose 6',
    'Case 9 client: barrel slot key cycles to barrel_heavy_siege.*barrel_heavy_siege#.*optic_compact_reddot#.*loose 6',
    'Case 10 client: barrel slot key wraps back to barrel_long_marksman.*barrel_long_marksman#.*optic_compact_reddot#.*loose 6',
    'Case 11 client: switching away keeps the saved viper build.*weapon=service_mag_pistol.*build=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,.*loose 6',
    'Case 12 client: switching back restores the saved viper build.*weapon=viper_compact.*loose 6 .*serialsPreserved=1',
    'Case 13 client: stress weapon and part key burst settles both copies.*weapon=crusher_magnum attached=1 owner=1.*settledSig=weapon=crusher_magnum;current=\[barrel_heavy_siege#\d+,-,-,-,-,-\];viper=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];service=\[-,optic_long_scope#\d+,-,-,-,-\];crusher=\[barrel_heavy_siege#\d+,-,-,-,-,-\];loose=\[.*\];owned=5;alloy=30',
    'Case 14 client: overlapping weapon and part keys during prior ack settle both copies.*weapon=viper_compact attached=1 owner=1.*settledSig=weapon=viper_compact;current=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];viper=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];service=\[-,optic_long_scope#\d+,-,-,-,core_tuned#\d+\];crusher=\[barrel_heavy_siege#\d+,-,mag_extended#\d+,-,-,-\];assault=\[-,-,-,stock_light_foregrip#\d+,-,-\];shotgun=\[-,-,-,-,muzzle_suppressor#\d+,-\];loose=\[\];owned=5;alloy=30.*overlapOk=1 keysBeforeCommand=[1-9]\d*'
)

$AnimFamilies = @(
    @{ Family = 'Pistol'; Weapon = 'service_mag_pistol' },
    @{ Family = 'Rifle'; Weapon = 'standard_assault_rifle' },
    @{ Family = 'Shotgun'; Weapon = 'breach_shotgun' },
    @{ Family = 'Sniper'; Weapon = 'bolt_action_sniper' }
)
$AnimStates = @('Idle', 'Run', 'Sprint', 'Walk', 'CoverCrouching')
$AnimCase = 15
foreach ($Fam in $AnimFamilies) {
    foreach ($State in $AnimStates) {
        $Title = "body montage plays $State / $($Fam.Family) for both copies"
        $DetailPattern = ".*weapon=$($Fam.Weapon).*bodyState=$State.*bodyMontage=AM_${State}_$($Fam.Family).*bodyFamily=$($Fam.Family).*playing=1.*skeletonMatch=1.*weaponFamilyOk=1.*weaponIdOk=1"
        $HostCases += "Case $AnimCase server: $Title$DetailPattern"
        $ClientCases += "Case $AnimCase client: $Title$DetailPattern"
        $AnimCase++
    }
}

for ($i = 1; $i -le 34; $i++) {
    if (-not (Has-Line $HostLines ("^PASS\s+Case " + $i + " server: "))) { $Problems += "missing host PASS for case $i" }
    if (-not (Has-Line $ClientLines ("^PASS\s+Case " + $i + " client: "))) { $Problems += "missing client PASS for case $i" }
}
foreach ($Pattern in $HostCases) {
    if (-not (Has-Line $HostLines $Pattern)) { $Problems += "missing host check: $Pattern" }
}
foreach ($Pattern in $ClientCases) {
    if (-not (Has-Line $ClientLines $Pattern)) { $Problems += "missing client check: $Pattern" }
}

# The stress steps must settle the host copy and the client copy on the exact same
# weapon, current parts, saved builds (with serials), loose inventory and alloy.
function Get-SettledSig([string[]]$Lines, [int]$CaseNum) {
    foreach ($Line in $Lines) {
        if ($Line -match ("^PASS\s+Case " + $CaseNum + " (?:server|client):.*settledSig=(\S+)")) { return $Matches[1] }
    }
    return ""
}
function Get-LooseIds([string]$Sig) {
    if ($Sig -notmatch ';loose=\[([^\]]*)\];') { return "" }
    if (-not $Matches[1]) { return "" }
    return (($Matches[1] -split ',' | ForEach-Object { ($_ -split '#')[0] } | Sort-Object) -join ',')
}
$HostSig = Get-SettledSig $HostLines 13
$ClientSig = Get-SettledSig $ClientLines 13
$ExpectedSigPattern = '^weapon=crusher_magnum;current=\[barrel_heavy_siege#\d+,-,-,-,-,-\];viper=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];service=\[-,optic_long_scope#\d+,-,-,-,-\];crusher=\[barrel_heavy_siege#\d+,-,-,-,-,-\];loose=\[.*\];owned=5;alloy=30$'
$ExpectedLooseIds = 'core_tuned,mag_extended,muzzle_suppressor,stock_light_foregrip'
if (-not $HostSig) { $Problems += "host report missing stress settled signature" }
elseif ($HostSig -notmatch $ExpectedSigPattern) { $Problems += "host stress settled signature does not match expected state: $HostSig" }
if (-not $ClientSig) { $Problems += "client report missing stress settled signature" }
elseif ($ClientSig -notmatch $ExpectedSigPattern) { $Problems += "client stress settled signature does not match expected state: $ClientSig" }
if ($HostSig -and $ClientSig -and $HostSig -ne $ClientSig) { $Problems += "stress settled signature differs between host and client" }
if ((Get-LooseIds $HostSig) -ne $ExpectedLooseIds) { $Problems += "host stress loose inventory ids do not match expected: $HostSig" }
if ((Get-LooseIds $ClientSig) -ne $ExpectedLooseIds) { $Problems += "client stress loose inventory ids do not match expected: $ClientSig" }

# The overlap stress step must also converge host and client, and the client must prove
# that it sent overlap keys while the case 13 acknowledgement was still in flight.
$HostOverlapSig = Get-SettledSig $HostLines 14
$ClientOverlapSig = Get-SettledSig $ClientLines 14
$ExpectedOverlapSigPattern = '^weapon=viper_compact;current=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];viper=\[barrel_long_marksman#\d+,optic_compact_reddot#\d+,-,-,-,-\];service=\[-,optic_long_scope#\d+,-,-,-,core_tuned#\d+\];crusher=\[barrel_heavy_siege#\d+,-,mag_extended#\d+,-,-,-\];assault=\[-,-,-,stock_light_foregrip#\d+,-,-\];shotgun=\[-,-,-,-,muzzle_suppressor#\d+,-\];loose=\[\];owned=5;alloy=30$'
if (-not $HostOverlapSig) { $Problems += "host report missing overlap stress settled signature" }
elseif ($HostOverlapSig -notmatch $ExpectedOverlapSigPattern) { $Problems += "host overlap stress settled signature does not match expected state: $HostOverlapSig" }
if (-not $ClientOverlapSig) { $Problems += "client report missing overlap stress settled signature" }
elseif ($ClientOverlapSig -notmatch $ExpectedOverlapSigPattern) { $Problems += "client overlap stress settled signature does not match expected state: $ClientOverlapSig" }
if ($HostOverlapSig -and $ClientOverlapSig -and $HostOverlapSig -ne $ClientOverlapSig) { $Problems += "overlap stress settled signature differs between host and client" }
if ((Get-LooseIds $HostOverlapSig) -ne '') { $Problems += "host overlap stress loose inventory ids should be empty: $HostOverlapSig" }
if ((Get-LooseIds $ClientOverlapSig) -ne '') { $Problems += "client overlap stress loose inventory ids should be empty: $ClientOverlapSig" }
if (-not (Has-Line $ClientLogLines '\[WeaponNetObserve\] case 14 overlap key \d+/\d+ sends .*priorAckInFlight=1')) {
    $Problems += "client log did not show an overlap key sent while the case 13 acknowledgement was in flight"
}
if (-not (Has-Line $ClientLogLines '\[WeaponNetObserve\] case 14 overlap command arrived')) {
    $Problems += "client log did not show the case 14 command arriving during the overlap test"
}

if ($HostLagMs -gt 0 -and -not (Has-Line $HostLogLines ("\[WeaponNetHost\] host link latency " + $HostLagMs + " ms:"))) {
    $Problems += "host log did not show host latency $HostLagMs ms"
}
if ($HostLossPct -gt 0 -and -not (Has-Line $HostLogLines ("\[WeaponNetHost\] host link packet loss " + $HostLossPct + " percent"))) {
    $Problems += "host log did not show host packet loss $HostLossPct percent"
}
if ($LagMs -gt 0 -and -not (Has-Line $ClientLogLines ("\[WeaponNetObserve\] client latency " + $LagMs + " ms:"))) {
    $Problems += "client log did not show client latency $LagMs ms"
}
if ($LossPct -gt 0 -and -not (Has-Line $ClientLogLines ("\[WeaponNetObserve\] client packet loss " + $LossPct + " percent"))) {
    $Problems += "client log did not show client packet loss $LossPct percent"
}

Write-Host ""
Write-Host "=== host report ==="
if ($HostLines.Count -gt 0) { $HostLines | Write-Host } else { Write-Host "no host report" }
Write-Host ""
Write-Host "=== client report ==="
if ($ClientLines.Count -gt 0) { $ClientLines | Write-Host } else { Write-Host "no client report" }

$Saved = @()
foreach ($Pair in @(
    @{ Src = $HostReport; Dst = Join-Path $ProjectRoot "Saved\NetWeaponCheck_HostReport.txt" },
    @{ Src = $ClientReport; Dst = Join-Path $ProjectRoot "Saved\NetWeaponCheck_ClientReport.txt" },
    @{ Src = $HostLog; Dst = Join-Path $ProjectRoot "Saved\NetWeaponCheck_Host.log" },
    @{ Src = $ClientLog; Dst = Join-Path $ProjectRoot "Saved\NetWeaponCheck_Client.log" }
)) {
    if (Test-Path $Pair.Src) {
        Copy-Item $Pair.Src $Pair.Dst -Force
        $Saved += $Pair.Dst
    }
}

$Ok = $Problems.Count -eq 0
$Summary = @(
    "Two-player catalog weapon, part and inventory network test",
    "client lag: $LagMs ms; host lag: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent; lane hold: $LaneHoldSeconds s per moving case",
    "host result: $HostResult; client result: $ClientResult; expectation: $(if ($Ok) { 'PASS' } else { 'FAIL' })",
    "checked: starter inventory replication, next and previous catalog weapon switching, server part equip, optic and barrel part cycling, build retention and restore across weapon switch, loose inventory and stats agreement, 13-key stress burst settling both copies on the same weapon, parts and inventory, overlapping weapon and part key burst during the prior acknowledgement settling both copies on the same converged weapon, builds and empty loose inventory, looping body montage state and weapon-family checks on host and client for Idle, Run, Sprint, Walk and Crouch across Pistol, Rifle, Shotgun and Sniper",
    ""
)
if ($Ok) {
    $Summary += "problems: none"
} else {
    $Summary += "problems:"
    $Problems | ForEach-Object { $Summary += "  $_" }
}
$Summary += ""
$Summary += "saved files:"
$Saved | ForEach-Object { $Summary += "  $_" }
$Summary | Set-Content -Path $SummaryPath -Encoding ASCII
Write-Host ""
Write-Host ($Summary -join "`n")
Write-Host "summary written to $SummaryPath"
if (-not $Ok) { exit 1 }
Write-Host "script exit status: 0"
exit 0
