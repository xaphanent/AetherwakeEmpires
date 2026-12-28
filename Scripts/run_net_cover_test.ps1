# Two-player cover replication check.
# Runs three cases: the normal dash; a blocker dropped on the client's dash line after the
# dash starts; and a gentle ramp and a step on the dash line, to show whether the dash keeps
# its fixed line over the ramp and stops at the step. The tall-wall case snaps onto Cover_Wall_D,
# so the tall-cover crouch and stand-back run over the link too; -SkipTall skips it. In every case
# the host then snaps onto Cover_Wall_D again and dashes from the tall wall to Cover_C2C_G. The wall-snap case
# makes the client snap onto Cover_Wall_D instead of Cover_High_B; -SkipWallSnap skips it. -LagMs delays the client's packets;
# -LossPct and -HostLossPct set packet loss percent on the client outgoing and host outgoing
# links; -StallMs freezes the client for that long mid-dash. -SkipBlocked and -SkipGround skip the
# extra cases. -Mismatch runs only the deliberate slide mismatch case: the server slide
# midpoint is offset by 10 cm and the fixed 2 cm progress check must fail.
# -OldSlideStart runs only the normal dash with the old server start path and a forced
# -OldSlideStartCm gap behind the owner's slide start. The slide-end agreement and
# reported-start checks must fail. -SlideStartAhead runs only the normal dash with the server copy started
# -SlideStartAheadCm ahead of the owner's slide start; the copy sweeps back to the reported start.
# -StartGapOver200 runs only the normal dash with the server copy started 250 cm ahead, above
# the old 200 cm limit. -OldSlideStartLimit restores the old 200 cm limit so that check fails.
# -StaleSnap runs only the deterministic stale None test: the server holds the client's enter
# result while the client receives a stale None cover state, then releases the real result.
# -StaleExitCorrection runs only the deterministic stale cover-exit correction test at the
# requested lag: a stale None and a 72 cm stale server correction arrive during the slide.
# -StaleExitCorrectionNet runs that case with the 72 cm stale correction sent by the host
# over the real network link through a packed movement response.
# -SnapSlideRace runs the snap-to-slide race test: a stale None arrives during the snap,
# then a delayed false server sprint update arrives during the client's slide start.
# -EndMismatch runs only the deliberate slide-end disagreement case: the server's observed end
# pose is shifted -SlideEndDriftCm behind the owner's, past the fixed 25 cm limit.
# -SweepBlockedStart runs only the normal dash with a test blocker placed between the server
# copy's own start and the owner's reported slide start. The server sweep must stop, keep its
# own origin, and stay out of geometry.
# -SweepBlockedStartNegative runs that same case with the old teleport path that ignores the
# blocker. The sweep-block and own-origin checks must fail.
# -SlideStopEarly puts a test blocker just past the server copy's slide end target. The slide
# end-target check must fail on the client.
# -ObserverStartStall runs only the normal dash and stalls the observer at the slide, vault and
# dash starts; the start-latency checks must still pass. -StartDelayNegative runs only the normal
# dash with a real delayed press across those three starts; the three start-latency checks must
# fail, and no other check may fail.
# -Windowed runs only the normal dash in a real 1280x720 window and adds -SRNetCoverCapture
# on the client, so the observer saves Saved/NetCover_RemoteVaultIdle.png for the two-player
# visual pose check.
# Normal runs exit 1 when any report has a FAIL result or is missing. -Mismatch, -EndMismatch,
# -OldSlideStart, -SweepBlockedStartNegative, -SlideStopEarly and -StartDelayNegative exit 0 only
# when their expected checks are the only failures.
param([int]$LagMs = 0, [int]$LossPct = 0, [int]$StallMs = 0, [int]$SlideStallMs = 0, [int]$HostLagMs = 0, [int]$HostLossPct = 0, [int]$HostStallMs = 0, [string]$Preset = "", [switch]$SkipBlocked, [switch]$SkipGround, [switch]$SkipClientBlock, [switch]$SkipTall, [switch]$SkipWallSnap, [switch]$Mismatch, [switch]$OldSlideStart, [int]$OldSlideStartCm = 45, [switch]$SlideStartAhead, [int]$SlideStartAheadCm = 55, [switch]$SweepBlockedStart, [switch]$SweepBlockedStartNegative, [switch]$SlideStopEarly, [switch]$StaleSnap, [switch]$StaleExitCorrection, [switch]$StaleExitCorrectionNet, [switch]$SnapSlideRace, [switch]$EndMismatch, [int]$SlideEndDriftCm = 30, [switch]$RejectFirstSlideStart, [int]$DelayFirstSlideStartMs = 0, [switch]$StartGapOver200, [switch]$OldSlideStartLimit, [switch]$ObserverStartStall, [int]$ObserverStartStallMs = 150, [switch]$StartDelayNegative, [int]$StartDelayMs = 150, [switch]$Windowed)
$script:HadUnexpectedFailure = $false
$script:ExpectedServerFailurePatterns = @()
$script:ExpectedClientFailurePatterns = @()
if ($Mismatch) {
    $script:ExpectedClientFailurePatterns = @('client and server agree at the same slide progress')
} elseif ($EndMismatch) {
    $script:ExpectedClientFailurePatterns = @('both copies agree where the slide ended')
} elseif ($OldSlideStart) {
    $script:ExpectedClientFailurePatterns = @('both copies agree where the slide ended', 'server slide used the reported start')
} elseif ($SweepBlockedStartNegative) {
    $script:ExpectedServerFailurePatterns = @('server slide start sweep is blocked', 'server copy stays at its own slide start')
    $script:ExpectedClientFailurePatterns = @('server slide end keeps its own-origin offset', 'blocked sweep keeps the server copy at its own start')
} elseif ($SlideStopEarly) {
    $script:ExpectedClientFailurePatterns = @('slide reaches its end target without a blocker stop')
} elseif ($StartDelayNegative) {
    $script:ExpectedClientFailurePatterns = @('client slide starts at once', 'client vault starts at once', 'client dash moves at once')
}
$script:HasExpectedFailures = @($script:ExpectedServerFailurePatterns).Count -gt 0 -or @($script:ExpectedClientFailurePatterns).Count -gt 0
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$Cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Logs = Join-Path $ProjectRoot "Saved\Logs"
$ServerReport = Join-Path $ProjectRoot "Saved\NetCoverTestReport.txt"
$ClientReport = Join-Path $ProjectRoot "Saved\NetObserveReport.txt"
$Binary = Join-Path $ProjectRoot "Binaries\Win64\UnrealEditor-AetherwakeEmpires.dll"
$SourceDir = Join-Path $ProjectRoot "Source"

if (-not (Test-Path $UBT)) {
    Write-Host "UnrealBuildTool not found: $UBT. The cover test did not start."
    exit 1
}
if (-not (Test-Path $Project)) {
    Write-Host "Project file not found: $Project. The cover test did not start."
    exit 1
}

Write-Host "Building AetherwakeEmpiresEditor Win64 Development before the cover test"
& $UBT AetherwakeEmpiresEditor Win64 Development -project="$Project" -waitmutex -NoHotReload
if ($LASTEXITCODE -ne 0) {
    Write-Host "Editor build failed (exit $LASTEXITCODE). The cover test did not start."
    exit $LASTEXITCODE
}
if (-not (Test-Path $Binary)) {
    Write-Host "Editor binary not found after the build: $Binary. The cover test did not start."
    exit 1
}
$NewestSource = Get-ChildItem -Path $SourceDir -Recurse -File | Sort-Object LastWriteTime -Descending | Select-Object -First 1
$BinaryTime = (Get-Item $Binary).LastWriteTime
if ($NewestSource -and $BinaryTime -lt $NewestSource.LastWriteTime) {
    Write-Host "Editor binary is older than the newest source file. The cover test did not start."
    Write-Host "  binary: $BinaryTime $Binary"
    Write-Host "  source: $($NewestSource.LastWriteTime) $($NewestSource.FullName)"
    exit 1
}

New-Item -ItemType Directory -Force -Path $Logs | Out-Null

function Get-ReportResult([string]$ReportPath) {
    if (-not (Test-Path $ReportPath)) { return "MISSING" }
    $ReportLines = @(Get-Content $ReportPath)
    $Results = @($ReportLines | Where-Object { $_ -match '^RESULT: ' })
    if ($Results.Count -eq 0) { return "MISSING" }
    $FailedChecks = @($ReportLines | Where-Object { $_ -match '^FAIL ' })
    if ($Results[-1] -match '^RESULT: FAIL') { return "FAIL" }
    if ($Results[-1] -match '^RESULT: PASS' -and $FailedChecks.Count -eq 0) { return "PASS" }
    return "UNKNOWN"
}

function Get-FailedCheckLines([string]$ReportPath) {
    if (-not (Test-Path $ReportPath)) { return @() }
    @(Get-Content $ReportPath | Where-Object { $_ -match '^FAIL ' } | Select-Object -Unique)
}

function Add-FailingSummary([string]$ReportPath, [string]$LogPath, [string]$ErrorTag, [string]$ErrorLabel) {
    if (-not (Test-Path $ReportPath)) { return }
    $ReportLines = @(Get-Content $ReportPath)
    $Failed = @($ReportLines | Where-Object { $_ -match '^RESULT: FAIL' })
    if ($Failed.Count -eq 0) { return }

    $Summary = @("", "=== FAILING RUN SUMMARY ===")
    $FailedChecks = @($ReportLines | Where-Object { $_ -match '^FAIL ' })
    if ($FailedChecks.Count -gt 0) { $Summary += $FailedChecks }
    $Summary += $Failed[-1]
    if (Test-Path $LogPath) {
        $LogLines = @(Get-Content $LogPath |
            Where-Object { $_.Contains("LogAetherwakeEmpires: Error: $ErrorTag") -and -not $_.Contains("] FAIL  ") } |
            Select-Object -Unique | Select-Object -First 6)
        if ($LogLines.Count -gt 0) { $Summary += $ErrorLabel; $Summary += $LogLines }
    }
    Add-Content -Path $ReportPath -Value $Summary
}

function Test-ExpectedFailures([string]$Result, [string[]]$FailedChecks, [string[]]$Patterns) {
    if ($Patterns.Count -eq 0) { return $Result -eq "PASS" -and @($FailedChecks | Select-Object -Unique).Count -eq 0 }
    if ($Result -ne "FAIL") { return $false }
    $UniqueFailed = @($FailedChecks | Select-Object -Unique)
    if ($UniqueFailed.Count -ne $Patterns.Count) { return $false }
    foreach ($Pattern in $Patterns) {
        $Regex = '^FAIL[ ]+' + [regex]::Escape($Pattern) + '([ ]|$)'
        if (@($UniqueFailed | Where-Object { $_ -match $Regex }).Count -ne 1) { return $false }
    }
    return $true
}

function Run-Case([string]$Mode) {
    Remove-Item $ServerReport, $ClientReport -ErrorAction SilentlyContinue
    $CaptureFile = Join-Path $ProjectRoot "Saved\NetCover_RemoteVaultIdle.png"
    if ($Windowed -and $Mode -eq "normal") { Remove-Item $CaptureFile -ErrorAction SilentlyContinue }

    $ServerLog = Join-Path $Logs "NetHost.log"
    $ClientLog = Join-Path $Logs "NetClient.log"

    $RenderArgs = if ($Windowed) { @("-windowed", "-ResX=1280", "-ResY=720", "-nosplash") } else { @("-nullrhi") }
    $ServerArgs = @(
        "`"$Project`"", "`"/Game/Maps/L_CoverTest?listen`"", "-game", "-SRNetCoverTest",
        "-port=7777", "-log", "-abslog=`"$ServerLog`""
    ) + $RenderArgs
    if ($Mode -eq "blocked") { $ServerArgs += "-SRBlockDash" }
    if ($Mode -eq "ground") { $ServerArgs += "-SRGroundDash" }
    if ($Mode -eq "clientblock") { $ServerArgs += "-SRClientBlock" }
    if ($Mode -eq "tall") { $ServerArgs += "-SRTallCover" }
    if ($Mode -eq "wallsnap") { $ServerArgs += "-SRWallSnap" }
    if ($Mode -eq "mismatch") { $ServerArgs += "-SRSlideDrift" }
    if ($Mode -eq "stalesnap") { $ServerArgs += "-SRStaleSnap" }
    if ($Mode -eq "staleexitcorrectionnet") { $ServerArgs += "-SRStaleExitCorrectionNet" }
    if ($Mode -eq "snapsliderace") { $ServerArgs += "-SRSnapSlideRace" }
    if ($Mode -eq "normal" -and $OldSlideStart) {
        $ServerArgs += "-SROldSlideStart"
        $ServerArgs += "-SROldSlideStartCm=$OldSlideStartCm"
    }
    if ($OldSlideStartLimit) { $ServerArgs += "-SROldSlideStartLimit" }
    if ($Mode -eq "endmismatch") { $ServerArgs += "-SRSlideEndDriftCm=$SlideEndDriftCm" }
    $StartAheadCm = if ($StartGapOver200) { 250 } else { $SlideStartAheadCm }
    if ($Mode -eq "normal" -and ($SlideStartAhead -or $StartGapOver200)) {
        $ServerArgs += "-SRSlideStartAheadCm=$StartAheadCm"
    }
    if ($Mode -eq "normal" -and ($SweepBlockedStart -or $SweepBlockedStartNegative)) { $ServerArgs += "-SRSweepBlockedStart" }
    if ($Mode -eq "normal" -and $SweepBlockedStartNegative) { $ServerArgs += "-SRSweepBlockedStartOld" }
    if ($Mode -eq "normal" -and $SlideStopEarly) { $ServerArgs += "-SRSlideStopEarly" }
    if ($Mode -eq "normal" -and $ObserverStartStall) { $ServerArgs += "-SRStartStall=$ObserverStartStallMs" }
    if ($Mode -eq "normal" -and $StartDelayNegative) { $ServerArgs += "-SRStartDelay=$StartDelayMs" }
    if ($HostLagMs -gt 0) { $ServerArgs += "-SRLag=$HostLagMs" }
    if ($HostLossPct -gt 0) { $ServerArgs += "-SRHostLoss=$HostLossPct" }
    if ($HostStallMs -gt 0) { $ServerArgs += "-SRHostStall=$HostStallMs" }
    if ($RejectFirstSlideStart) { $ServerArgs += "-SRRejectFirstSlideStart" }
    if ($DelayFirstSlideStartMs -gt 0) { $ServerArgs += "-SRDelayFirstSlideStartMs=$DelayFirstSlideStartMs" }
    if ($Preset) { $ServerArgs += "-SRLoadoutPreset=$Preset" }
    $Server = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ServerArgs

    Start-Sleep -Seconds 14

    $ClientArgs = @(
        "`"$Project`"", "127.0.0.1:7777", "-game", "-SRNetObserver",
        "-log", "-abslog=`"$ClientLog`""
    ) + $RenderArgs
    if ($Windowed -and $Mode -eq "normal") { $ClientArgs += "-SRNetCoverCapture" }
    if ($Mode -eq "ground") { $ClientArgs += "-SRGroundDash" }
    if ($Mode -eq "clientblock") { $ClientArgs += "-SRClientBlock" }
    if ($Mode -eq "tall") { $ClientArgs += "-SRTallCover" }
    if ($Mode -eq "wallsnap") { $ClientArgs += "-SRWallSnap" }
    if ($LagMs -gt 0) { $ClientArgs += "-SRLag=$LagMs" }
    if ($LossPct -gt 0) { $ClientArgs += "-SRLoss=$LossPct" }
    if ($StallMs -gt 0) { $ClientArgs += "-SRStall=$StallMs" }
    if ($SlideStallMs -gt 0) { $ClientArgs += "-SRSlideStall=$SlideStallMs" }
    if ($Mode -eq "normal" -and ($SweepBlockedStart -or $SweepBlockedStartNegative)) { $ClientArgs += "-SRSweepBlockedStart" }
    if ($Mode -eq "normal" -and $ObserverStartStall) { $ClientArgs += "-SRStartStall=$ObserverStartStallMs" }
    if ($Mode -eq "normal" -and $StartDelayNegative) { $ClientArgs += "-SRStartDelay=$StartDelayMs" }
    if ($Mode -eq "stalesnap") { $ClientArgs += "-SRStaleSnap" }
    if ($Mode -eq "staleexitcorrection") { $ClientArgs += "-SRStaleExitCorrection" }
    if ($Mode -eq "staleexitcorrectionnet") { $ClientArgs += "-SRStaleExitCorrectionNet" }
    if ($Mode -eq "snapsliderace") { $ClientArgs += "-SRSnapSlideRace" }
    if ($Preset) { $ClientArgs += "-SRLoadoutPreset=$Preset" }
    $Client = Start-Process -FilePath $Cmd -PassThru -ArgumentList $ClientArgs

    $Deadline = (Get-Date).AddSeconds(90)
    while ((Get-Date) -lt $Deadline) {
        if ($Server.HasExited -and $Client.HasExited) { break }
        Start-Sleep -Seconds 2
    }

    foreach ($Process in @($Server, $Client)) {
        if (-not $Process.HasExited) { Stop-Process -Id $Process.Id -Force }
    }

    if ($Windowed -and $Mode -eq "normal") {
        if (Test-Path $CaptureFile) {
            Write-Host "Visual capture saved: $CaptureFile"
        } else {
            Write-Host "Visual capture missing: $CaptureFile"
            $script:HadUnexpectedFailure = $true
        }
    }

    Add-FailingSummary $ServerReport $ServerLog "[NetTest]" "server errors:"
    Add-FailingSummary $ClientReport $ClientLog "[NetObserve]" "client errors:"

    $ServerResult = Get-ReportResult $ServerReport
    $ClientResult = Get-ReportResult $ClientReport
    $ServerChecks = @(Get-FailedCheckLines $ServerReport)
    $ClientChecks = @(Get-FailedCheckLines $ClientReport)
    $CaseFailed = $ServerResult -ne "PASS" -or $ClientResult -ne "PASS"
    if ($script:HasExpectedFailures) {
        $ExpectedMatched = (Test-ExpectedFailures $ServerResult $ServerChecks $script:ExpectedServerFailurePatterns) -and (Test-ExpectedFailures $ClientResult $ClientChecks $script:ExpectedClientFailurePatterns)
        if ($ExpectedMatched) {
            $ExpectedLabel = (@($script:ExpectedServerFailurePatterns) + @($script:ExpectedClientFailurePatterns)) -join '; '
            Write-Host "Expected negative check failed as intended: $ExpectedLabel"
            $CaseFailed = $false
        } else {
            Write-Host "The deliberate negative case did not fail only in the expected way."
            $CaseFailed = $true
        }
    }
    if ($CaseFailed) { $script:HadUnexpectedFailure = $true }

    # Keep the logs from a failed case. The next case overwrites the shared log files.
    if ($CaseFailed) {
        $Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
        $FailPrefix = Join-Path $Logs "NetFail_${Stamp}_${Mode}"
        if (Test-Path $ServerLog) { Copy-Item $ServerLog "$FailPrefix`_NetHost.log" -Force }
        if (Test-Path $ClientLog) { Copy-Item $ClientLog "$FailPrefix`_NetClient.log" -Force }
        if (Test-Path $ServerReport) { Copy-Item $ServerReport "$FailPrefix`_NetCoverTestReport.txt" -Force }
        if (Test-Path $ClientReport) { Copy-Item $ClientReport "$FailPrefix`_NetObserveReport.txt" -Force }
        Write-Host "Failure logs saved: $FailPrefix*"
    }

    $Label = switch ($Mode) {
        "blocked" { "blocker dropped mid-dash" }
        "ground" { "ramp and step on the dash line" }
        "clientblock" { "blocker on the client's side only" }
        "tall" { "tall wall cover (Cover_Wall_D snap, crouch and stand-back)" }
        "wallsnap" { "client snap onto the tall wall (Cover_Wall_D)" }
        "mismatch" { "deliberate slide mismatch (10 cm drift vs 2 cm progress limit)" }
        "stalesnap" { "deterministic stale None while the client snap waits for confirmation" }
        "staleexitcorrection" { "deterministic stale cover-exit correction during the slide" }
        "staleexitcorrectionnet" { "stale cover-exit correction sent over the real network link during the slide" }
        "snapsliderace" { "stale cover state during the snap and delayed sprint update at slide start" }
        "endmismatch" { "deliberate slide-end disagreement ($SlideEndDriftCm cm real difference vs 25 cm limit)" }
        default {
            if ($OldSlideStart) { "normal dash (old server start path, $OldSlideStartCm cm lag gap)" }
            elseif ($SweepBlockedStart) { "focused regression (server sweep to reported slide start blocked)" }
            elseif ($SweepBlockedStartNegative) { "negative regression (reported slide start sweep ignores blocker)" }
            elseif ($SlideStopEarly) { "negative regression (server slide stops early on a blocker)" }
            elseif ($ObserverStartStall) { "focused start latency (observer stalls $ObserverStartStallMs ms across slide, vault and dash starts)" }
            elseif ($StartDelayNegative) { "negative start latency (real $StartDelayMs ms delayed press on slide, vault and dash starts)" }
            elseif ($StartGapOver200) { "normal dash (server starts 250 cm ahead, above the old 200 cm limit)" }
            elseif ($SlideStartAhead) { "normal dash (server starts $SlideStartAheadCm cm ahead)" }
            else { "normal dash" }
        }
    }
    Write-Host ""
    Write-Host "########## case: $Label ##########"
    Write-Host "=== server (driver) ==="
    if ($ServerResult -ne "MISSING") { Get-Content $ServerReport } else { Write-Host "no server report" }
    Write-Host ""
    Write-Host "=== client (what the other player saw) ==="
    if ($ClientResult -ne "MISSING") { Get-Content $ClientReport } else { Write-Host "no client report" }
    Write-Host "case status: server $ServerResult, client $ClientResult, exit status $(if ($CaseFailed) { 1 } else { 0 })"
}

Write-Host "client latency: $LagMs ms, client packet loss: $LossPct percent, frame stall: $StallMs ms, slide stall: $SlideStallMs ms; host latency: $HostLagMs ms, host packet loss: $HostLossPct percent, slide stall: $HostStallMs ms; observer start stall: $ObserverStartStallMs ms, real start delay: $StartDelayMs ms; windowed capture: $(if ($Windowed) { 'yes' } else { 'no' }); preset: $(if ($Preset) { $Preset } else { 'default' })"
if ($Windowed) {
    Run-Case "normal"
} elseif ($OldSlideStart -or $SlideStartAhead -or $StartGapOver200 -or $SweepBlockedStart -or $SweepBlockedStartNegative -or $SlideStopEarly -or $ObserverStartStall -or $StartDelayNegative) {
    Run-Case "normal"
} elseif ($Mismatch) {
    Run-Case "mismatch"
} elseif ($StaleSnap) {
    Run-Case "stalesnap"
} elseif ($StaleExitCorrection) {
    Run-Case "staleexitcorrection"
} elseif ($StaleExitCorrectionNet) {
    Run-Case "staleexitcorrectionnet"
} elseif ($SnapSlideRace) {
    Run-Case "snapsliderace"
} elseif ($EndMismatch) {
    Run-Case "endmismatch"
} else {
    Run-Case "normal"
    if (-not $SkipBlocked) { Run-Case "blocked" }
    if (-not $SkipGround) { Run-Case "ground" }
    if (-not $SkipClientBlock) { Run-Case "clientblock" }
    if (-not $SkipTall) { Run-Case "tall" }
    if (-not $SkipWallSnap) { Run-Case "wallsnap" }
}

if ($script:HadUnexpectedFailure) {
    Write-Host "Cover test failed: at least one report has a FAIL check, is missing, or the negative case did not fail as expected."
    exit 1
}
Write-Host "Cover test passed: no unexpected FAIL checks."
exit 0
