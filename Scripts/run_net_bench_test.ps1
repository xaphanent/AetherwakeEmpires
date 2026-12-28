# Two-player weapon bench flow and crate search network test under latency and packet loss.
# The client sends real E, B, 1-6, Z, V, F, U and G keys to a listen host on L_Station.
# Host and client copies check:
#  - the station generator collision geometry replicates so the client stands on the floor,
#  - starter inventory, station crates and the weapon bench replicate,
#  - two crate searches replicate loose parts, one duplicate weapon salvage (+15 alloy),
#    one new weapon unlock (+0 alloy, owned +1) and opened crates,
#  - bench open, slot selection, part swap in, next swap, previous swap, fitted upgrade,
#    loose selection, loose upgrade, second loose selection, scrap and bench close,
#  - bench panel notices replicate to the client and match on both copies,
#  - loose part serials, fitted parts, alloy and opened crate state agree on both copies.
param(
    [int]$LagMs = 150,
    [int]$HostLagMs = 150,
    [int]$LossPct = 30,
    [int]$HostLossPct = 30,
    [int]$ClientStartDelayMs = 14000
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$Cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetBenchHost.log"
$ClientLog = Join-Path $Logs "NetBenchClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetBenchHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetBenchClientReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetBenchCheck.txt"

if (-not (Test-Path $UBT) -or -not (Test-Path $Project)) {
    Write-Host "Build tool or project not found. The bench and crate network test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the bench and crate network test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The bench and crate network test did not start."
    exit $LASTEXITCODE
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $HostReport, $ClientReport, $HostLog, $ClientLog -ErrorAction SilentlyContinue

$ServerArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_Station?listen`"", "-game", "-nullrhi", "-SRNetBenchTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)
if ($HostLossPct -gt 0) { $ServerArgs += "-SRHostLoss=$HostLossPct" }
if ($HostLagMs -gt 0) { $ServerArgs += "-SRHostLag=$HostLagMs" }

# Cap the headless client frame rate: without the renderer it runs about 2000 frames a
# second, which fills the engine's 96 saved-move limit and floods the log with
# "CreateSavedMove: Hit limit of 96 saved moves" warnings.
$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-ExecCmds=`"t.MaxFPS 30`"", "-SRNetBenchObserver",
    "-log", "-abslog=`"$ClientLog`""
)
if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }

Write-Host "client latency: $LagMs ms; host latency: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent"
$Server = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ServerArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$Client = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(220)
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
if (-not (Has-Line $HostLines '^RESULT:\s*PASS \(10 checks, 0 failed\)')) { $Problems += "host report was not PASS (10 checks, 0 failed)" }
if (-not (Has-Line $ClientLines '^RESULT:\s*PASS \(14 checks, 0 failed\)')) { $Problems += "client report was not PASS (14 checks, 0 failed)" }

$HostCases = @(
    "^PASS\s+Case 1 server: starter kit, crates and bench replicate to both copies\s+bench=1 crates=2 searchableCrates=\d+ openedCrates=0 \| fixturesOk=1 parts=6 alloy=30 owned=5 \| starterOk=1 sig=\S+",
    "^PASS\s+Case 2 server: E searches crate 1 and grants parts, alloy and notice\s+crate='[^']+' opened=1 openedCrates=1 parts=8 allLoose=8 alloy=45 owned=5 notice='FOUND WEAPON: .* \(OWNED, \+15 ALLOY\)  \|  PARTS: .*' noticeLeft=[0-9.]+ \| crateOk=1 partsOk=1 alloyOk=1 ownedOk=1 openedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 3 server: E searches crate 2, unlocks a weapon and grants parts and notice\s+crate='[^']+' opened=1 openedCrates=2 parts=10 allLoose=10 alloy=45 owned=6 notice='FOUND WEAPON: .*PARTS: .*' noticeLeft=[0-9.]+ \| crateOk=1 partsOk=1 alloyOk=1 ownedOk=1 openedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 4 server: B opens the bench panel on the standard rifle\s+weapon=standard_assault_rifle slot=\w+ fitted=.* loose=10 alloy=45 notice='WEAPON BENCH OPEN  \|  1-6 SLOT  E/Z SWAP  V UPGRADE FITTED  F LOOSE  U UPGRADE LOOSE  G SCRAP' noticeLeft=[0-9.]+ \| partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 6 server: E swaps a loose part into the selected bench slot\s+looseBefore=\d+ hadFittedBefore=\d fromLoose=1 \| weapon=standard_assault_rifle slot=\w+ fitted=\w+#\d+@L\d+ loose=\d+ alloy=45 notice='SWAPPED \w+: .* LV\d+' noticeLeft=[0-9.]+ \| partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 7 server: E again swaps to the next loose part\s+fittedSerial=\d+ -> \d+ changed=1 \| weapon=standard_assault_rifle .*notice='SWAPPED \w+: .* LV\d+' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 8 server: Z swaps back to the previous loose part\s+fittedSerial=\d+ -> \d+ expectedPart=\w+ \| weapon=standard_assault_rifle .*notice='SWAPPED \w+: .* LV\d+' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 9 server: V upgrades the fitted part and spends alloy\s+level=\d+ -> \d+ alloy=\d+ -> \d+ cost=\d+ \| weapon=standard_assault_rifle .*notice='UPGRADED .* TO LV\d+ \(-\d+ ALLOY\)' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 11 server: U upgrades the selected loose part and spends alloy\s+upgradedSerial=\d+ level=\d+->\d+ alloy=\d+->\d+ cost=\d+ sameSerials=1 \| weapon=standard_assault_rifle .*notice='UPGRADED LOOSE .* TO LV\d+ \(-\d+ ALLOY\)' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 13 server: G scraps the selected loose part for alloy\s+removedSerial=\d+ part=\w+ yield=\d+ alloy=\d+->\d+ otherOk=1 \| weapon=standard_assault_rifle .*notice='SCRAPPED .* \(\+\d+ ALLOY\)' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+"
)
$ClientCases = @(
    "^PASS\s+Case 1 client: starter kit, crates and bench replicate to both copies\s+bench=1 crates=2 searchableCrates=\d+ openedCrates=0 \| fixturesOk=1 parts=6 alloy=30 owned=5 \| starterOk=1 sig=\S+",
    "^PASS\s+Case 2 client: E searches crate 1 and grants parts, alloy and notice\s+crate='[^']+' opened=1 openedCrates=1 parts=8 allLoose=8 alloy=45 owned=5 notice='FOUND WEAPON: .* \(OWNED, \+15 ALLOY\)  \|  PARTS: .*' noticeLeft=[0-9.]+ \| crateOk=1 partsOk=1 alloyOk=1 ownedOk=1 openedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 3 client: E searches crate 2, unlocks a weapon and grants parts and notice\s+crate='[^']+' opened=1 openedCrates=2 parts=10 allLoose=10 alloy=45 owned=6 notice='FOUND WEAPON: .*PARTS: .*' noticeLeft=[0-9.]+ \| crateOk=1 partsOk=1 alloyOk=1 ownedOk=1 openedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 4 client: B opens the bench panel on the standard rifle\s+panelOpen=1 \| weapon=standard_assault_rifle slot=\w+ fitted=.* loose=10 alloy=45 notice='WEAPON BENCH OPEN  \|  1-6 SLOT  E/Z SWAP  V UPGRADE FITTED  F LOOSE  U UPGRADE LOOSE  G SCRAP' noticeLeft=[0-9.]+ \| partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 5 client: 1-6 selects a bench weapon slot\s+selectedSlot=\d+ slotOk=1 \| notice='BENCH SLOT \d+: .*' expectedNotice='BENCH SLOT \d+: .*' noticeLeft=[0-9.]+ \| noticeOk=1 sig=\S+",
    "^PASS\s+Case 6 client: E swaps a loose part into the selected bench slot\s+looseBefore=\d+ hadFittedBefore=\d fromLoose=1 \| weapon=standard_assault_rifle .*notice='SWAPPED \w+: .* LV\d+' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 7 client: E again swaps to the next loose part\s+fittedSerial=\d+ -> \d+ changed=1 \| weapon=standard_assault_rifle .*notice='SWAPPED \w+: .* LV\d+' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 8 client: Z swaps back to the previous loose part\s+fittedSerial=\d+ -> \d+ expectedPart=\w+ \| weapon=standard_assault_rifle .*notice='SWAPPED \w+: .* LV\d+' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 9 client: V upgrades the fitted part and spends alloy\s+level=\d+ -> \d+ alloy=\d+ -> \d+ cost=\d+ \| weapon=standard_assault_rifle .*notice='UPGRADED .* TO LV\d+ \(-\d+ ALLOY\)' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 10 client: F selects a loose part for bench actions\s+selectedLoose=\d+ part=\w+ level=\d+ \| notice='LOOSE PART: .* LV\d+' expectedNotice='LOOSE PART: .* LV\d+' noticeLeft=[0-9.]+ \| noticeOk=1 sig=\S+",
    "^PASS\s+Case 11 client: U upgrades the selected loose part and spends alloy\s+upgradedSerial=\d+ selectedSerial=\d+ selectedUpgraded=1 level=\d+->\d+ alloy=\d+->\d+ cost=\d+ sameSerials=1 \| weapon=standard_assault_rifle .*notice='UPGRADED LOOSE .* TO LV\d+ \(-\d+ ALLOY\)' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 12 client: F advances to another loose part for scrapping\s+scrapSerial=\d+ previousSerial=\d+ part=\w+ level=\d+ \| notice='LOOSE PART: .* LV\d+' expectedNotice='LOOSE PART: .* LV\d+' noticeLeft=[0-9.]+ \| noticeOk=1 sig=\S+",
    "^PASS\s+Case 13 client: G scraps the selected loose part for alloy\s+removedSerial=\d+ selectedSerial=\d+ selectedScrapped=1 part=\w+ yield=\d+ alloy=\d+->\d+ otherOk=1 \| weapon=standard_assault_rifle .*notice='SCRAPPED .* \(\+\d+ ALLOY\)' .*partsOk=1 alloyOk=1 weaponOk=1 fittedOk=1 noticeOk=1 sig=\S+",
    "^PASS\s+Case 14 client: B closes the bench panel\s+panelOpen=0 \| notice='WEAPON BENCH CLOSED' expectedNotice='WEAPON BENCH CLOSED' noticeLeft=[0-9.]+ \| noticeOk=1 sig=\S+"
)

foreach ($Case in @(1, 2, 3, 4, 6, 7, 8, 9, 11, 13)) {
    if (-not (Has-Line $HostLines ("^PASS\s+Case " + $Case + " server: "))) { $Problems += "missing host PASS for case $Case" }
}
foreach ($Case in 1..14) {
    if (-not (Has-Line $ClientLines ("^PASS\s+Case " + $Case + " client: "))) { $Problems += "missing client PASS for case $Case" }
}
foreach ($Pattern in $HostCases) {
    if (-not (Has-Line $HostLines $Pattern)) { $Problems += "missing host check: $Pattern" }
}
foreach ($Pattern in $ClientCases) {
    if (-not (Has-Line $ClientLines $Pattern)) { $Problems += "missing client check: $Pattern" }
}

function Get-CaseSig([string[]]$Lines, [int]$Case, [string]$Side) {
    foreach ($Line in $Lines) {
        if ($Line -match ("^PASS\s+Case " + $Case + " " + $Side + ":.*sig=(\S+)")) { return $Matches[1] }
    }
    return ""
}
foreach ($Case in @(1, 2, 3, 4, 6, 7, 8, 9, 11, 13)) {
    $HostSig = Get-CaseSig $HostLines $Case 'server'
    $ClientSig = Get-CaseSig $ClientLines $Case 'client'
    if (-not $HostSig) { $Problems += "host report missing signature for case $Case" }
    if (-not $ClientSig) { $Problems += "client report missing signature for case $Case" }
    if ($HostSig -and $ClientSig -and $HostSig -ne $ClientSig) {
        $Problems += "case $Case host and client state signatures differ: host=$HostSig client=$ClientSig"
    }
}

if ($HostLagMs -gt 0 -and -not (Has-Line $HostLogLines ("\[BenchNetHost\] host link latency " + $HostLagMs + " ms:"))) {
    $Problems += "host log did not show host latency $HostLagMs ms"
}
if ($HostLossPct -gt 0 -and -not (Has-Line $HostLogLines ("\[BenchNetHost\] host link packet loss " + $HostLossPct + " percent"))) {
    $Problems += "host log did not show host packet loss $HostLossPct percent"
}
if ($LagMs -gt 0 -and -not (Has-Line $ClientLogLines ("\[BenchNetObserve\] client latency " + $LagMs + " ms:"))) {
    $Problems += "client log did not show client latency $LagMs ms"
}
if ($LossPct -gt 0 -and -not (Has-Line $ClientLogLines ("\[BenchNetObserve\] client packet loss " + $LossPct + " percent"))) {
    $Problems += "client log did not show client packet loss $LossPct percent"
}
if (-not (Has-Line $HostLogLines '\[Station\] built seed 100 .* \d+ parts')) {
    $Problems += "host log did not show the station generator building its parts on L_Station"
}
if (-not (Has-Line $ClientLogLines '\[Station\] client rebuilt \d+ collision parts from replicated geometry \(seed 100,')) {
    $Problems += "client log did not show the station floor and wall geometry replicating to the client"
}

Write-Host ""
Write-Host "=== host report ==="
if ($HostLines.Count -gt 0) { $HostLines | Write-Host } else { Write-Host "no host report" }
Write-Host ""
Write-Host "=== client report ==="
if ($ClientLines.Count -gt 0) { $ClientLines | Write-Host } else { Write-Host "no client report" }

$Saved = @()
foreach ($Pair in @(
    @{ Src = $HostReport; Dst = Join-Path $ProjectRoot "Saved\NetBenchCheck_HostReport.txt" },
    @{ Src = $ClientReport; Dst = Join-Path $ProjectRoot "Saved\NetBenchCheck_ClientReport.txt" },
    @{ Src = $HostLog; Dst = Join-Path $ProjectRoot "Saved\NetBenchCheck_Host.log" },
    @{ Src = $ClientLog; Dst = Join-Path $ProjectRoot "Saved\NetBenchCheck_Client.log" }
)) {
    if (Test-Path $Pair.Src) {
        Copy-Item $Pair.Src $Pair.Dst -Force
        $Saved += $Pair.Dst
    }
}

$Ok = $Problems.Count -eq 0
$Summary = @(
    "Two-player weapon bench flow and crate search network test on L_Station",
    "client lag: $LagMs ms; host lag: $HostLagMs ms; client loss: $LossPct percent; host loss: $HostLossPct percent",
    "host result: $HostResult; client result: $ClientResult; expectation: $(if ($Ok) { 'PASS' } else { 'FAIL' })",
    "checked: replicated station collision geometry on L_Station, two crate searches (duplicate salvage and new weapon unlock), replicated loose parts, fitted parts, alloy, owned weapons and opened crates, bench open, slot selection, part swap in, next and previous swap, fitted upgrade, loose selection, loose upgrade, second loose selection, scrap and close, bench panel notices on host and client, host and client state signature agreement",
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
