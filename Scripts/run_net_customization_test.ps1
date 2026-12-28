# Two-player runtime Marine outfit check.
# The client requests a palette change and then an outfit change on its Marine while the
# host and client copies are live. Both sides check that the copy switches to the matching
# manifest mesh and keeps the selected palette material on every slot.
# Writes Saved/NetCustomizationCheck.txt and copies the reports and logs to Saved/.
param(
    [int]$ClientStartDelayMs = 14000
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$Cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostLog = Join-Path $Logs "NetCustomizationHost.log"
$ClientLog = Join-Path $Logs "NetCustomizationClient.log"
$HostReport = Join-Path $ProjectRoot "Saved\NetCustomizationHostReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetCustomizationClientReport.txt"
$SummaryPath = Join-Path $ProjectRoot "Saved\NetCustomizationCheck.txt"

if (-not (Test-Path $UBT) -or -not (Test-Path $Project)) {
    Write-Host "Build tool or project not found. The runtime outfit test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the runtime outfit test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The runtime outfit test did not start."
    exit $LASTEXITCODE
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
Remove-Item $HostReport, $ClientReport, $HostLog, $ClientLog -ErrorAction SilentlyContinue

$ServerArgs = @(
    "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-nullrhi", "-SRNetCustomizationTest",
    "-port=7777", "-log", "-abslog=`"$HostLog`""
)

$ClientArgs = @(
    "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-SRNetCustomizationObserver",
    "-log", "-abslog=`"$ClientLog`""
)

Write-Host "starting the two-player runtime outfit check"
$Server = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ServerArgs
Start-Sleep -Milliseconds $ClientStartDelayMs
$Client = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

$Deadline = (Get-Date).AddSeconds(120)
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
if (-not (Has-Line $HostLines '^RESULT:\s*PASS \(6 checks, 0 failed\)')) { $Problems += "host report was not PASS (6 checks, 0 failed)" }
if (-not (Has-Line $ClientLines '^RESULT:\s*PASS \(4 checks, 0 failed\)')) { $Problems += "client report was not PASS (4 checks, 0 failed)" }

$RequiredHost = @(
    '^PASS\s+client copy starts on the starter medium loadout\s+outfit marine_armor_medium, palette StandardIssue, mesh SK_Chr_Marine_Medium, material MI_MarineColor_StandardIssue, all slots match 1, slot count \d+',
    '^PASS\s+host unlocks the selected palette for the client\s+palette EmberGuard, granted 1, unlocked 1',
    '^PASS\s+server copy applies the client palette request\s+outfit marine_armor_medium, palette EmberGuard, material MI_MarineColor_EmberGuard, mesh SK_Chr_Marine_Medium, all slots match 1, slot count \d+',
    '^PASS\s+server copy switches to the matching heavy mesh\s+outfit marine_armor_heavy, mesh SK_Chr_Marine_Heavy \(expected SK_Chr_Marine_Heavy\), previous SK_Chr_Marine_Medium',
    '^PASS\s+server copy keeps the selected palette material after the outfit switch\s+palette EmberGuard, material MI_MarineColor_EmberGuard \(expected MI_MarineColor_EmberGuard\), all slots match 1, slot count \d+',
    '^PASS\s+client confirmed both runtime changes\s+ack seq 2 \(command seq 2\)'
)
$RequiredClient = @(
    '^PASS\s+client copy applies the selected palette material\s+palette EmberGuard, material MI_MarineColor_EmberGuard \(expected MI_MarineColor_EmberGuard\), slot0 match 1, all slots match 1, slots 1 / \d+',
    '^PASS\s+client copy keeps the starter medium mesh after the palette change\s+outfit marine_armor_medium, mesh SK_Chr_Marine_Medium \(expected SK_Chr_Marine_Medium\)',
    '^PASS\s+client copy switches to the matching heavy mesh\s+outfit marine_armor_heavy, mesh SK_Chr_Marine_Heavy \(expected SK_Chr_Marine_Heavy\), previous SK_Chr_Marine_Medium',
    '^PASS\s+client copy keeps the selected palette material after the outfit switch\s+palette EmberGuard, material MI_MarineColor_EmberGuard \(expected MI_MarineColor_EmberGuard\), all slots match 1, slots 1 / \d+'
)

foreach ($Pattern in $RequiredHost) {
    if (-not (Has-Line $HostLines $Pattern)) { $Problems += "missing host check: $Pattern" }
}
foreach ($Pattern in $RequiredClient) {
    if (-not (Has-Line $ClientLines $Pattern)) { $Problems += "missing client check: $Pattern" }
}

if (-not (Has-Line $HostLogLines '\[CustomizationHost\] command seq 1: client palette EmberGuard')) {
    $Problems += "host log did not show the palette command"
}
if (-not (Has-Line $HostLogLines '\[CustomizationHost\] command seq 2: client outfit marine_armor_heavy')) {
    $Problems += "host log did not show the outfit command"
}
if (-not (Has-Line $ClientLogLines '\[CustomizationObserve\] step 1 palette EmberGuard requested \(accepted 1\)')) {
    $Problems += "client log did not show the palette request"
}
if (-not (Has-Line $ClientLogLines '\[CustomizationObserve\] step 2 outfit marine_armor_heavy requested \(accepted 1\)')) {
    $Problems += "client log did not show the outfit request"
}

Write-Host ""
Write-Host "=== host report ==="
if ($HostLines.Count -gt 0) { $HostLines | Write-Host } else { Write-Host "no host report" }
Write-Host ""
Write-Host "=== client report ==="
if ($ClientLines.Count -gt 0) { $ClientLines | Write-Host } else { Write-Host "no client report" }

$Saved = @()
foreach ($Pair in @(
    @{ Src = $HostReport; Dst = Join-Path $ProjectRoot "Saved\NetCustomizationCheck_HostReport.txt" },
    @{ Src = $ClientReport; Dst = Join-Path $ProjectRoot "Saved\NetCustomizationCheck_ClientReport.txt" },
    @{ Src = $HostLog; Dst = Join-Path $ProjectRoot "Saved\NetCustomizationCheck_Host.log" },
    @{ Src = $ClientLog; Dst = Join-Path $ProjectRoot "Saved\NetCustomizationCheck_Client.log" }
)) {
    if (Test-Path $Pair.Src) {
        Copy-Item $Pair.Src $Pair.Dst -Force
        $Saved += $Pair.Dst
    }
}

$Ok = $Problems.Count -eq 0
$Summary = @(
    "Two-player runtime Marine outfit check",
    "host result: $HostResult; client result: $ClientResult; expectation: $(if ($Ok) { 'PASS' } else { 'FAIL' })",
    "checked: client runtime palette and outfit changes, both copies switch to the matching manifest mesh, both copies keep EmberGuard material on every slot after the outfit switch",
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
