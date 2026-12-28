# Two-player projectile check.
# Both processes equip the projectile weapon. The client fires a bolt with real input and
# the host must see the bolt, the impact and the target damage.
# By default the script runs three cases: the normal burst, -MissOne (one bolt misses and the
# board stays up), and -MissAll (both bolts miss, the negative case). -SkipMissOne and
# -SkipMissAll skip those cases. Passing -MissOne, -MissAll, -RockingMiss, -FlyingMiss or -SingleShot runs
# only the selected case or cases.
# -LagMs adds simulated latency to the client's network packets, in milliseconds.
# -HostLagMs adds simulated latency to the host's network packets, in milliseconds.
# -ClientStartDelayMs sets how long the runner waits before it starts the client (default 14000).
# -LossPct sets packet loss percent on the client's outgoing link (client to host).
# -HostLossPct sets packet loss percent on the host's outgoing link (host to client).
# -RockingMiss is the one-miss case with a long rock time, so the second bolt ends with no
# hit while the board is still rocking from the first hit.
# -FlyingMiss is the negative case where the missed bolt is still flying when the phase ends.
# -HostShotMiss forces all host shot attempts to miss; -HostShotMissOnce forces only the first.
# The default uses the game's normal spread and spread-aware checks.
# -ExactAim (or -NoSpread) turns spread off and runs the exact-aim checks.
# -RapidRePress makes the rifle stage release quickly and re-press, to check that a
# stale stop cannot end the new burst and the rifle rounds still match.
# -RifleMiss runs only the normal burst with the client rifle aimed off the board. Both
# copies must fail their rifle board damage check. The client detail must say
# "SHOT MISSED:" and "1 burst(s)". This negative self-test exits 0 only when those
# expected failures and the detail match.
# -EndImpactBeforeScan ends each client impact actor right after it spawns, before the
# observer can scan it. The client must still find the impact through the spawn latch.
# -SwitchAfterShot (use with -SingleShot) switches the client weapon after its bolt spawns,
# before the bolt hits. The client must still show the impact without the old weapon.
param([int]$LagMs = 0, [int]$HostLagMs = 0, [int]$ClientStartDelayMs = 14000, [switch]$ShotLog, [int]$LossPct = 0, [int]$HostLossPct = 0, [switch]$SingleShot, [switch]$SwitchAfterShot, [switch]$MissOne, [switch]$MissAll, [switch]$RockingMiss, [switch]$FlyingMiss, [switch]$HostShotMiss, [switch]$HostShotMissOnce, [switch]$SkipMissOne, [switch]$SkipMissAll, [switch]$ExactAim, [switch]$NoSpread, [switch]$RapidRePress, [switch]$RifleMiss, [switch]$EndImpactBeforeScan, [switch]$WeaponChannelImpactTest, [switch]$WeaponAlwaysRelevantTest, [switch]$MarineChannelImpactTest, [switch]$MarineAlwaysRelevantTest)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$Cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$HostReport = Join-Path $ProjectRoot "Saved\NetProjectileTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetProjectileObserveReport.txt"
$Binary = Join-Path $ProjectRoot "Binaries\Win64\UnrealEditor-AetherwakeEmpires.dll"
$SourceDir = Join-Path $ProjectRoot "Source"

if (-not (Test-Path $UBT)) {
    Write-Host "UnrealBuildTool not found: $UBT. The projectile test did not start."
    exit 1
}
if (-not (Test-Path $Project)) {
    Write-Host "Project file not found: $Project. The projectile test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the projectile test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The projectile test did not start."
    exit $LASTEXITCODE
}
if (-not (Test-Path $Binary)) {
    Write-Host "Editor binary not found after the build: $Binary. The projectile test did not start."
    exit 1
}
$NewestSource = Get-ChildItem -Path $SourceDir -Recurse -File | Sort-Object LastWriteTime -Descending | Select-Object -First 1
$BinaryTime = (Get-Item $Binary).LastWriteTime
Write-Host "Build freshness check before launching the projectile test"
Write-Host "  Expected build time (newest Source file): $(if ($NewestSource) { $NewestSource.LastWriteTime } else { 'none' })$(if ($NewestSource) { ' ' + $NewestSource.FullName } else { '' })"
Write-Host "  Editor binary time: $BinaryTime $Binary"
if (-not $NewestSource -or $BinaryTime -lt $NewestSource.LastWriteTime) {
    Write-Host "  Checker result: FAIL - the editor binary is older than the newest Source file (or no Source files were found). The projectile test did not start."
    exit 1
}
Write-Host "  Checker result: PASS - the editor binary is not older than any file under Source."

New-Item -ItemType Directory -Force -Path $Logs | Out-Null
$ExactAimMode = $ExactAim -or $NoSpread
$script:FailedCases = @()
$script:ExitCode = 0
$script:ExpectedServerFailurePatterns = @()
$script:ExpectedClientFailurePatterns = @()
if ($RifleMiss) {
    $script:ExpectedServerFailurePatterns = @('rifle fire lowers board health on the server')
    $script:ExpectedClientFailurePatterns = @('rifle fire lowers board health on the client')
}
$script:HasExpectedFailures = $script:ExpectedServerFailurePatterns.Count -gt 0 -or $script:ExpectedClientFailurePatterns.Count -gt 0

function Get-ReportResult([string]$ReportPath) {
    if (-not (Test-Path $ReportPath)) { return "MISSING" }
    $ReportLines = @(Get-Content $ReportPath)
    $FailedChecks = @($ReportLines | Where-Object { $_ -match '^\s*FAIL(?:\s|:)' })
    $FailedResults = @($ReportLines | Where-Object { $_ -match '^\s*RESULT:\s*FAIL' })
    if ($FailedResults.Count -gt 0 -or $FailedChecks.Count -gt 0) { return "FAIL" }
    $ResultLines = @($ReportLines | Where-Object { $_ -match '^RESULT:\s' })
    if ($ResultLines.Count -eq 0) { return "MISSING" }
    $LastResult = $ResultLines[-1]
    if ($LastResult -match '^RESULT:\s*PASS') {
        if ($LastResult -match '(\d+)\s+failed') {
            if ([int]$Matches[1] -gt 0) { return "FAIL" }
        }
        return "PASS"
    }
    return "UNKNOWN"
}

function Get-FailedCheckLines([string]$ReportPath) {
    if (-not (Test-Path $ReportPath)) { return @() }
    @(Get-Content $ReportPath | Where-Object { $_ -match '^FAIL\s' } | Select-Object -Unique)
}

function Test-ExpectedFailures([string]$Result, [string[]]$FailedChecks, [string[]]$Patterns) {
    if ($Patterns.Count -eq 0) { return $Result -eq "PASS" -and @($FailedChecks | Select-Object -Unique).Count -eq 0 }
    if ($Result -ne "FAIL") { return $false }
    $UniqueFailed = @($FailedChecks | Select-Object -Unique)
    if ($UniqueFailed.Count -ne $Patterns.Count) { return $false }
    foreach ($Pattern in $Patterns) {
        $Regex = '^FAIL\s+' + [regex]::Escape($Pattern) + '(\s|$)'
        if (@($UniqueFailed | Where-Object { $_ -match $Regex }).Count -ne 1) { return $false }
    }
    return $true
}

function Test-RifleMissDetail {
    if (-not (Test-Path $ClientReport)) { return $false }
    $DamageLines = @(Get-Content $ClientReport | Where-Object { $_ -match '^FAIL\s+rifle fire lowers board health on the client(\s|$)' })
    if ($DamageLines.Count -ne 1) { return $false }
    return $DamageLines[0] -match 'SHOT MISSED: forced off-board aim offset P=\+30\.0 Y=\+20\.0 deg;' -and $DamageLines[0] -match '1 burst\(s\)'
}

function Add-FailingSummary([string]$ReportPath, [string]$LogPath) {
    if (-not (Test-Path $ReportPath)) { return }
    $ReportLines = @(Get-Content $ReportPath)
    $Failed = @($ReportLines | Where-Object { $_ -match '^\s*RESULT:\s*FAIL' })
    if ($Failed.Count -eq 0) { return }

    $Summary = @("", "=== FAILING RUN SUMMARY ===")
    $FailedChecks = @($ReportLines | Where-Object { $_ -match '^FAIL\s' })
    if ($FailedChecks.Count -gt 0) { $Summary += $FailedChecks }
    $Summary += $Failed[-1]
    if (Test-Path $LogPath) {
        $FailedCheckKeys = @($FailedChecks | ForEach-Object { ($_ -replace '\s+', ' ').Trim() })
        $LogLines = @(Get-Content $LogPath |
            Where-Object { $_.Contains("LogAetherwakeEmpires: Error: [NetProjectile]") } |
            Where-Object {
                $Message = if ($_ -match '\[NetProjectile\]\s*(.*)$') { $Matches[1] } else { $_ }
                $Key = ($Message -replace '\s+', ' ').Trim()
                $FailedCheckKeys -notcontains $Key
            } |
            Select-Object -Unique | Select-Object -First 6)
        if ($LogLines.Count -gt 0) { $Summary += "host errors:"; $Summary += $LogLines }
    }
    $Summary += "client bolts:"
    $BoltRows = @($ReportLines | Where-Object { $_ -match '^(bolt \d+ \(client round|rounds fired )' })
    if ($BoltRows.Count -gt 0) { $Summary += $BoltRows } else { $Summary += "none" }
    Add-Content -Path $ReportPath -Value $Summary
}

function Run-Case([string]$Mode) {
    Remove-Item $HostReport, $ClientReport -ErrorAction SilentlyContinue

    $ServerLog = Join-Path $Logs "NetProjectileHost.log"
    $ClientLog = Join-Path $Logs "NetProjectileClient.log"

    $ServerArgs = @(
        "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-nullrhi", "-SRNetProjectileTest",
        "-SRProjectileWeapon", "-port=7777", "-log", "-abslog=`"$ServerLog`""
    )
    if ($ShotLog) { $ServerArgs += "-SRShotLog" }
    # The default uses the game's normal spread; -ExactAim turns spread off.
    # The rock reaches the client on the host's outgoing link, so the host needs the loss.
    if ($HostLossPct -gt 0) { $ServerArgs += "-SRHostLoss=$HostLossPct" }
    if ($HostLagMs -gt 0) { $ServerArgs += "-SRHostLag=$HostLagMs" }
    # Keep a spent bolt actor briefly so its replicated spawn reaches the client under lag and loss.
    $ServerArgs += "-SRBoltActorHold=1.0"
    if ($ExactAimMode) { $ServerArgs += "-SRExactAim" }
    if ($WeaponChannelImpactTest) {
        $ServerArgs += "-SRWeaponChannelImpactTest"
        $ServerArgs += '-LogCmds="LogNetTraffic Log"'
    }
    if ($WeaponAlwaysRelevantTest) { $ServerArgs += "-SRWeaponAlwaysRelevantTest" }
    if ($MarineChannelImpactTest) {
        $ServerArgs += "-SRMarineChannelImpactTest"
        $ServerArgs += '-LogCmds="LogNetTraffic Log"'
    }
    if ($MarineAlwaysRelevantTest) { $ServerArgs += "-SRMarineAlwaysRelevantTest" }
    if ($RapidRePress) { $ServerArgs += "-SRRapidRePress" }
    if ($RifleMiss) { $ServerArgs += "-SRRifleMiss" }
    if ($HostShotMiss) { $ServerArgs += "-SRHostShotMiss" }
    if ($HostShotMissOnce) { $ServerArgs += "-SRHostShotMissOnce" }
    if ($Mode -eq "single") { $ServerArgs += "-SRSingleShot" }
    if ($SwitchAfterShot) { $ServerArgs += "-SRSwitchAfterShot" }
    if ($Mode -eq "missone") { $ServerArgs += "-SRMissOne" }
    if ($Mode -eq "missall") { $ServerArgs += "-SRMissAll" }
    if ($Mode -eq "rocking") { $ServerArgs += "-SRRockingMiss" }
    if ($Mode -eq "flying") { $ServerArgs += "-SRFlyingMiss" }

    $Server = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ServerArgs

    Start-Sleep -Milliseconds $ClientStartDelayMs

    $ClientArgs = @(
        "`"$Project`"", "127.0.0.1:7777", "-game", "-nullrhi", "-SRNetProjectileObserver",
        "-SRProjectileWeapon", "-log", "-abslog=`"$ClientLog`""
    )
    if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
    if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }
    if ($ExactAimMode) { $ClientArgs += "-SRExactAim" }
    if ($WeaponChannelImpactTest) {
        $ClientArgs += "-SRWeaponChannelImpactTest"
        $ClientArgs += '-LogCmds="LogNetTraffic Log"'
    }
    if ($WeaponAlwaysRelevantTest) { $ClientArgs += "-SRWeaponAlwaysRelevantTest" }
    if ($MarineChannelImpactTest) {
        $ClientArgs += "-SRMarineChannelImpactTest"
        $ClientArgs += '-LogCmds="LogNetTraffic Log"'
    }
    if ($MarineAlwaysRelevantTest) { $ClientArgs += "-SRMarineAlwaysRelevantTest" }
    if ($RapidRePress) { $ClientArgs += "-SRRapidRePress" }
    if ($RifleMiss) { $ClientArgs += "-SRRifleMiss" }
    if ($EndImpactBeforeScan) { $ClientArgs += "-SREndImpactBeforeScan" }
    if ($ShotLog) { $ClientArgs += "-SRShotLog" }
    if ($Mode -eq "single") { $ClientArgs += "-SRSingleShot" }
    if ($SwitchAfterShot) { $ClientArgs += "-SRSwitchAfterShot" }
    if ($Mode -eq "missone") { $ClientArgs += "-SRMissOne" }
    if ($Mode -eq "missall") { $ClientArgs += "-SRMissAll" }
    if ($Mode -eq "rocking") { $ClientArgs += "-SRRockingMiss" }
    if ($Mode -eq "flying") { $ClientArgs += "-SRFlyingMiss" }
    $Client = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

    $Deadline = (Get-Date).AddSeconds(120)
    while ((Get-Date) -lt $Deadline) {
        if ($Server.HasExited -and $Client.HasExited) { break }
        Start-Sleep -Seconds 2
    }

    foreach ($Process in @($Server, $Client)) {
        if (-not $Process.HasExited) { Stop-Process -Id $Process.Id -Force }
    }

    Add-FailingSummary $HostReport $ServerLog

    $Label = switch ($Mode) {
        "missone" { "one miss" }
        "missall" { "all miss (negative case)" }
        "rocking" { "rocking miss" }
        "flying" { "flying miss (negative case)" }
        "single" { "single shot" }
        default { if ($RifleMiss) { "forced rifle miss (negative case)" } else { "normal burst" } }
    }
    Write-Host ""
    Write-Host "########## case: $Label ##########"
    Write-Host "=== host (what the server saw) ==="
    if (Test-Path $HostReport) { Get-Content $HostReport } else { Write-Host "no host report" }
    Write-Host ""
    Write-Host "=== client (what the acting player saw) ==="
    if (Test-Path $ClientReport) { Get-Content $ClientReport } else { Write-Host "no client report" }
    $HostResult = Get-ReportResult $HostReport
    $ClientResult = Get-ReportResult $ClientReport
    $ServerChecks = @(Get-FailedCheckLines $HostReport)
    $ClientChecks = @(Get-FailedCheckLines $ClientReport)
    $CaseFailed = $HostResult -ne "PASS" -or $ClientResult -ne "PASS"
    if ($script:HasExpectedFailures) {
        $ExpectedMatched = (Test-ExpectedFailures $HostResult $ServerChecks $script:ExpectedServerFailurePatterns) -and (Test-ExpectedFailures $ClientResult $ClientChecks $script:ExpectedClientFailurePatterns)
        if ($RifleMiss -and $ExpectedMatched -and -not (Test-RifleMissDetail)) {
            Write-Host "Forced rifle miss failed in the expected checks, but the client detail did not show SHOT MISSED, the forced off-board aim offset, and 1 burst(s)."
            $ExpectedMatched = $false
        }
        if ($ExpectedMatched) {
            Write-Host "Expected negative check failed as intended: rifle fire lowers board health on the server and client; client detail shows SHOT MISSED, the forced off-board aim offset, and 1 burst(s)"
            $CaseFailed = $false
        } else {
            Write-Host "The forced rifle miss did not fail only in the expected way."
            $CaseFailed = $true
        }
    }
    $CaseExit = if ($CaseFailed) { 1 } else { 0 }
    if ($CaseFailed) {
        $script:FailedCases += $Label
        $script:ExitCode = [Math]::Max($script:ExitCode, $CaseExit)
    }
    Write-Host "case status: $Label - host $HostResult, client $ClientResult, exit status $CaseExit"
}

Write-Host "client latency: $LagMs ms, client packet loss: $LossPct percent, host latency: $HostLagMs ms, host packet loss: $HostLossPct percent, client start delay: $ClientStartDelayMs ms"
Write-Host ("spread: {0}" -f $(if ($ExactAimMode) { "off (exact aim checks)" } else { "normal game spread (spread-aware checks)" }))
if ($RapidRePress) { Write-Host "fire input: rapid release and re-press" }
if ($RifleMiss) { Write-Host "fire input: forced rifle miss (negative self-test)" }
$ExplicitCase = $SingleShot -or $SwitchAfterShot -or $MissOne -or $MissAll -or $RockingMiss -or $FlyingMiss -or $RifleMiss
if ($ExplicitCase) {
    if ($RifleMiss) { Run-Case "normal" }
    if ($SingleShot) { Run-Case "single" }
    if ($MissOne) { Run-Case "missone" }
    if ($MissAll) { Run-Case "missall" }
    if ($RockingMiss) { Run-Case "rocking" }
    if ($FlyingMiss) { Run-Case "flying" }
} else {
    Run-Case "normal"
    if (-not $SkipMissOne) { Run-Case "missone" }
    if (-not $SkipMissAll) { Run-Case "missall" }
}

if ($script:ExitCode -ne 0 -or $script:FailedCases.Count -gt 0) {
    Write-Host "projectile test failed: $($script:FailedCases -join ', ')"
    Write-Host "script exit status: 1"
    exit 1
}
Write-Host "script exit status: 0"
exit 0
