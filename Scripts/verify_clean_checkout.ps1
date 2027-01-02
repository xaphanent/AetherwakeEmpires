# Clean-checkout verification for AetherwakeEmpires.
# Creates a fresh tracked-only worktree at HEAD, builds it, runs the Utility Intelligence
# self-test, the station seed gate, the L_Sector default map check, the sector flow check
# (L_Sector map, station select, room objectives and the live MiniBoss Acid Pool HUD and
# ground marker check), the L_Station Acid Pool floor marker render timing check (real MiniBoss,
# default 1.1 s warning, marker pixels rendered by 0.95 s remaining), the two-player co-op
# sector flow check (L_Sector to L_Station and
# back for a listen host and a real client), the saved-loadout restart check (a fresh mission
# start opens the pre-deploy screen with the saved Marine loadout), the station impact check,
# the station corridor capture, the two-player join/leave co-op scaling check, the two-player
# boss check, the two-client boss and encounter check, and the Light, Medium, and Heavy
# headless weapon hold captures.
# Fails if any command, report, or log shows a failure, or a material, Nanite, C4459, or C4996 warning.
# On failure, keeps the command logs and every saved test report file in one folder for upload.
$ErrorActionPreference = "Continue"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$TempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ae-verify-" + [guid]::NewGuid().ToString("N"))
$Worktree = Join-Path $TempRoot "worktree"
$LogDir = Join-Path $TempRoot "logs"
$Failures = New-Object System.Collections.Generic.List[string]
$ScannedLogs = New-Object System.Collections.Generic.List[string]
$WarningPatterns = @(
    '(?i)\b(?:warning|error)\s*:?\s*C4459\b',
    '(?i)\b(?:warning|error)\s*:?\s*C4996\b',
    '(?i)\bC4459\s*:',
    '(?i)\bC4996\s*:',
    '(?i)\bLogMaterial\s*:\s*(?:Warning|Error)\b',
    '(?i)\bLogNanite\w*\s*:\s*(?:Warning|Error)\b',
    '(?i)missing usage flag',
    '(?i)needed to set usage flag',
    '(?i)\bLog(?!AetherwakeEmpires\b|ConsoleManager\b|Config\b|EditorDataStorageUI\b)\w*\s*:\s*(?:Warning|Error)\s*:.*\b(?:material|nanite)\b'
)
$EngineLogNames = @(
    "StationSeeds.log",
    "SectorFlowTest.log",
    "AcidPoolTimingTest.log",
    "NetSectorFlowHost.log",
    "NetSectorFlowClient.log",
    "SavedLoadoutRestartPrepare.log",
    "SavedLoadoutRestartCheck.log",
    "AetherwakeEmpires.log",
    "StationImpactCheck.log",
    "StationCorridorCapture.log",
    "WeaponHoldCapture_Light.log",
    "WeaponHoldCapture_Medium.log",
    "WeaponHoldCapture_Heavy.log",
    "NetCoopScaleHost.log",
    "NetCoopScaleClient.log",
    "NetCoopScaleClient4.log",
    "NetCoopScaleClient5.log",
    "NetBossHost.log",
    "NetBossClient.log",
    "NetBossTwoClientHost.log",
    "NetBossTwoClient1.log",
    "NetBossTwoClient2.log"
)

function Add-Failure([string]$Message) {
    $script:Failures.Add($Message)
    Write-Host "FAIL: $Message"
}

function Invoke-CommandStep([string]$Label, [string]$ScriptPath, [string[]]$ScriptArgs, [string]$LogPath) {
    Write-Host ""
    Write-Host "=== $Label ==="
    $Output = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $ScriptPath @ScriptArgs 2>&1
    $ExitCode = $LASTEXITCODE
    $Text = @($Output | ForEach-Object { "$_" })
    if ($Text.Count -gt 0) {
        $Text | Set-Content -Path $LogPath
        $Text | ForEach-Object { Write-Host $_ }
    } else {
        Set-Content -Path $LogPath -Value ""
    }
    $script:ScannedLogs.Add($LogPath)
    if ($ExitCode -ne 0) {
        Add-Failure "$Label exited with $ExitCode"
    }
}

function Copy-FailedReport([string]$Label, [string]$ReportPath) {
    if (-not $ReportPath -or -not (Test-Path -LiteralPath $ReportPath)) {
        return
    }
    $FileName = Split-Path -Path $ReportPath -Leaf
    $Destination = Join-Path $LogDir $FileName
    if (Test-Path -LiteralPath $Destination) {
        $SafeLabel = $Label -replace '[^A-Za-z0-9._-]', '_'
        $Destination = Join-Path $LogDir ("${SafeLabel}_${FileName}")
    }
    Copy-Item -LiteralPath $ReportPath -Destination $Destination -Force
    Write-Host "Kept failed report: $Destination"
}

function Copy-SavedReports([string]$SavedRoot) {
    if (-not $SavedRoot -or -not (Test-Path -LiteralPath $SavedRoot)) {
        return
    }
    $Reports = @(Get-ChildItem -LiteralPath $SavedRoot -Recurse -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Extension -ieq '.txt' -and $_.Name -match '(?i)report' })
    foreach ($Report in $Reports) {
        $Destination = Join-Path $LogDir $Report.Name
        if (Test-Path -LiteralPath $Destination) {
            $DestinationHash = (Get-FileHash -LiteralPath $Destination -Algorithm SHA256).Hash
            $ReportHash = (Get-FileHash -LiteralPath $Report.FullName -Algorithm SHA256).Hash
            if ($DestinationHash -eq $ReportHash) {
                continue
            }
            $Relative = $Report.FullName.Substring($SavedRoot.Length) -replace '^[\\/]+', ''
            $SafeRelative = $Relative -replace '[^A-Za-z0-9._-]', '_'
            $BaseName = "Saved_${SafeRelative}"
            $Destination = Join-Path $LogDir $BaseName
            $Counter = 2
            while (Test-Path -LiteralPath $Destination) {
                $Destination = Join-Path $LogDir ("${Counter}_${BaseName}")
                ++$Counter
            }
        }
        Copy-Item -LiteralPath $Report.FullName -Destination $Destination -Force
        Write-Host "Kept report: $Destination"
    }
}

function Test-PassReport([string]$Label, [string]$ReportPath, [int]$ExpectedChecks = 0) {
    if (-not (Test-Path $ReportPath)) {
        Add-Failure "$Label report missing: $ReportPath"
        return
    }
    $HadFailure = $false
    $Text = Get-Content -Path $ReportPath -Raw
    if ($Text -notmatch 'RESULT:\s*PASS') {
        Add-Failure "$Label report has no RESULT: PASS"
        $HadFailure = $true
    }
    if ($ExpectedChecks -gt 0 -and $Text -notmatch ("RESULT:\s*PASS\s*\(" + $ExpectedChecks + " checks, 0 failed\)")) {
        Add-Failure "$Label report does not report RESULT: PASS ($ExpectedChecks checks, 0 failed)"
        $HadFailure = $true
    }
    if ($Text -match '(?m)^\s*FAIL(?:\s|:)') {
        Add-Failure "$Label report has FAIL lines"
        $HadFailure = $true
    }
    if ($HadFailure) {
        Copy-FailedReport $Label $ReportPath
    }
}

function Test-CorridorReport([string]$ReportPath) {
    if (-not (Test-Path $ReportPath)) {
        Add-Failure "Station corridor report missing: $ReportPath"
        return
    }
    $HadFailure = $false
    $Text = Get-Content -Path $ReportPath -Raw
    if ($Text -match '(?m)^\s*FAIL(?:\s|:)') {
        Add-Failure "Station corridor report has FAIL lines"
        $HadFailure = $true
    }
    if ($Text -notmatch 'Audit failures:\s*0\b') {
        Add-Failure "Station corridor report has no Audit failures: 0"
        $HadFailure = $true
    }
    if ($Text -match '(?i)\bfailures?\s+[1-9]\d*\b') {
        Add-Failure "Station corridor report has a non-zero failure count"
        $HadFailure = $true
    }
    if ($HadFailure) {
        Copy-FailedReport "Station corridor" $ReportPath
    }
}

function Test-SectorFlowReport([string]$ReportPath) {
    Test-PassReport "Sector flow" $ReportPath 28
    if (-not (Test-Path -LiteralPath $ReportPath)) {
        return
    }
    $Text = Get-Content -Path $ReportPath -Raw
    $RequiredChecks = @(
        'PASS: real MiniBoss AI uses Acid Pool during a live fight on L_Sector',
        'PASS: Acid Pool warning shows on the HUD during a live MiniBoss fight on L_Sector',
        'PASS: Acid Pool ground marker shows the danger area on the L_Sector floor',
        'PASS: Acid Pool warning hurts the Marine and clears the marker on L_Sector'
    )
    foreach ($RequiredCheck in $RequiredChecks) {
        if ($Text -notmatch [regex]::Escape($RequiredCheck)) {
            Add-Failure "Sector flow report is missing check: $RequiredCheck"
        }
    }
}

function Test-AcidPoolTimingReport([string]$ReportPath) {
    Test-PassReport "Acid Pool marker timing" $ReportPath 18
    if (-not (Test-Path -LiteralPath $ReportPath)) {
        return
    }
    $Text = Get-Content -Path $ReportPath -Raw
    $RequiredChecks = @(
        'PASS: Acid timing check starts on L_Station',
        'PASS: real MiniBoss spawns on L_Station',
        'PASS: real MiniBoss AI uses Acid Pool on L_Station',
        'PASS: Acid Pool warning uses the default 1.1 s duration on L_Station',
        'PASS: Acid Pool floor marker is visible on the first warning frame before impact',
        'PASS: Acid Pool floor marker is visible early in the warning before impact',
        'PASS: Acid Pool floor marker is visible mid-way through the warning before impact',
        'PASS: Acid Pool floor marker is visible near the end of the warning before impact',
        'PASS: Acid Pool floor marker stays visible through the 1.1 s warning before impact',
        'PASS: Acid Pool floor marker is rendered by 0.95 s remaining at the default 1.1 s warning',
        'PASS: Acid Pool impact damages the Marine and clears the marker on L_Station'
    )
    foreach ($RequiredCheck in $RequiredChecks) {
        if ($Text -notmatch [regex]::Escape($RequiredCheck)) {
            Add-Failure "Acid Pool timing report is missing check: $RequiredCheck"
        }
    }
}

function Test-NetSectorFlowReport([string]$Label, [string]$ReportPath, [int]$ExpectedChecks, [string[]]$RequiredChecks) {
    Test-PassReport $Label $ReportPath $ExpectedChecks
    if (-not (Test-Path -LiteralPath $ReportPath)) {
        return
    }
    $Text = Get-Content -Path $ReportPath -Raw
    foreach ($RequiredCheck in $RequiredChecks) {
        if ($Text -notmatch [regex]::Escape($RequiredCheck)) {
            Add-Failure "$Label report is missing check: $RequiredCheck"
        }
    }
}

function Test-LoadoutRestartReport([string]$ReportPath) {
    Test-PassReport "Saved loadout restart" $ReportPath 4
    if (-not (Test-Path -LiteralPath $ReportPath)) {
        return
    }
    $Text = Get-Content -Path $ReportPath -Raw
    $RequiredChecks = @(
        'PASS: pre-deploy screen opens after restart',
        'PASS: Marine restores saved loadout after restart',
        'PASS: pre-deploy screen starts from saved loadout',
        'PASS: pre-deploy screen is not reset to default loadout'
    )
    foreach ($RequiredCheck in $RequiredChecks) {
        if ($Text -notmatch [regex]::Escape($RequiredCheck)) {
            Add-Failure "Saved loadout restart report is missing check: $RequiredCheck"
        }
    }
    $RequiredSavedValues = @(
        'PASS: pre-deploy screen starts from saved loadout \(preset=(\d+) expectedPreset=\1 outfit=marine_armor_heavy expectedOutfit=marine_armor_heavy palette=AzureVanguard expectedPalette=AzureVanguard weapon=scout_carbine expectedWeapon=scout_carbine\)',
        'PASS: pre-deploy screen is not reset to default loadout \(default preset=\d+ outfit=\S+ palette=\S+ weapon=\S+; saved preset=\d+ outfit=marine_armor_heavy palette=AzureVanguard weapon=scout_carbine\)'
    )
    foreach ($RequiredValue in $RequiredSavedValues) {
        if ($Text -notmatch $RequiredValue) {
            Add-Failure "Saved loadout restart report has wrong saved loadout values"
            break
        }
    }
}

function Test-SectorDefaultMap([string]$Root) {
    $MapAsset = Join-Path $Root "Content\Maps\L_Sector.umap"
    if (-not (Test-Path -LiteralPath $MapAsset)) {
        Add-Failure "L_Sector map asset missing: $MapAsset"
    }
    $EngineConfig = Join-Path $Root "Config\DefaultEngine.ini"
    if (-not (Test-Path -LiteralPath $EngineConfig)) {
        Add-Failure "Engine config missing: $EngineConfig"
        return
    }
    $Match = Select-String -LiteralPath $EngineConfig -Pattern '^\s*GameDefaultMap\s*=\s*(.+?)\s*$' | Select-Object -First 1
    $DefaultMap = if ($Match -and $Match.Matches.Count -gt 0) { $Match.Matches[0].Groups[1].Value.Trim() } else { "" }
    if ($DefaultMap -ne "/Game/Maps/L_Sector") {
        Add-Failure "GameDefaultMap is not /Game/Maps/L_Sector (found: '$DefaultMap')"
        return
    }
    Write-Host "PASS: L_Sector default map is set in Config/DefaultEngine.ini and Content/Maps/L_Sector.umap exists."
}

function Test-WarningLine([string]$Line) {
    foreach ($Pattern in $WarningPatterns) {
        if ($Line -match $Pattern) {
            return $true
        }
    }
    return $false
}

function Find-WarningLines([string]$LogPath) {
    if (-not (Test-Path $LogPath)) { return @() }
    $Hits = New-Object System.Collections.Generic.List[string]
    foreach ($Line in (Get-Content -Path $LogPath)) {
        if (Test-WarningLine $Line) {
            $Hits.Add($Line)
        }
    }
    return $Hits
}

# Real warning lines must match, so a broken pattern cannot hide a warning.
function Test-WarningPatterns {
    $Samples = @(
        'SRFile.cpp(42): warning C4459: declaration hides global declaration',
        'SRFile.cpp(77): error C4996: deprecated API',
        'warning: C4459: declaration hides global declaration',
        'C4996: deprecated API',
        '[2026.12.30-10.00.00:000][  0]LogMaterial: Warning: Material /Game/Materials/MI_Foo missing usage flag Nanite!',
        '[2026.12.30-10.00.00:000][  0]LogNanite: Warning: Fallback mesh is used',
        '[2026.12.30-10.00.00:000][  0]LogRenderer: Error: Material slot has no texture',
        '[2026.12.30-10.00.00:000][  0]LogMaterial: Display: Material /Game/Materials/MI_Foo needed to set usage flag Nanite'
    )
    $Missed = @($Samples | Where-Object { -not (Test-WarningLine $_) })
    if ($Missed.Count -gt 0) {
        Add-Failure "Warning scan self-test missed $($Missed.Count) real warning sample(s)"
    }
    $Benign = @(
        '[2026.12.30-10.00.00:000][  0]LogAetherwakeEmpires: Warning: [StationAtmosphere] PASS clean material check',
        '[2026.12.30-10.00.00:000][  0]LogEditorDataStorageUI: Warning: Unable to register widget factory'
    )
    $FalseHits = @($Benign | Where-Object { Test-WarningLine $_ })
    if ($FalseHits.Count -gt 0) {
        Add-Failure "Warning scan self-test matched $($FalseHits.Count) benign line(s)"
    }
}

$WorktreeAdded = $false
Test-WarningPatterns
try {
    New-Item -ItemType Directory -Force -Path $TempRoot, $LogDir | Out-Null
    Write-Host "Creating detached tracked-only worktree at HEAD: $Worktree"
    & git -C $ProjectRoot worktree add --detach $Worktree HEAD
    if ($LASTEXITCODE -ne 0) {
        throw "git worktree add failed with exit $LASTEXITCODE"
    }
    $WorktreeAdded = $true

    Write-Host ""
    Write-Host "=== L_Sector default map check ==="
    Test-SectorDefaultMap $Worktree

    $BuildLog = Join-Path $LogDir "build.log"
    $FailuresBeforeBuild = $Failures.Count
    $BuildScript = Join-Path $Worktree "Scripts\build.ps1"
    Invoke-CommandStep "Build tracked-only worktree" $BuildScript @() $BuildLog
    $BuildText = Get-Content -Path $BuildLog -Raw
    if ($BuildText -notmatch 'Result:\s*Succeeded') {
        Add-Failure "Build did not report Result: Succeeded"
    }
    $BuildFailed = $Failures.Count -gt $FailuresBeforeBuild

    if ($BuildFailed) {
        Write-Host ""
        Write-Host "Skipping runtime checks because the build failed."
    } else {
        $ImpactScript = Join-Path $Worktree "Scripts\run_station_impact_check.ps1"
        Invoke-CommandStep "Station impact check" $ImpactScript @() (Join-Path $LogDir "station_impact.log")
        Test-PassReport "Station impact" (Join-Path $Worktree "Saved\StationImpactReport.txt")

        $CorridorScript = Join-Path $Worktree "Scripts\run_station_corridor_capture.ps1"
        Invoke-CommandStep "Station corridor capture" $CorridorScript @() (Join-Path $LogDir "station_corridor.log")
        Test-CorridorReport (Join-Path $Worktree "Saved\StationCorridorShots\StationCorridorReport.txt")

        $UtilityScript = Join-Path $Worktree "Scripts\run_utility_selftest.ps1"
        Invoke-CommandStep "Utility Intelligence self-test" $UtilityScript @() (Join-Path $LogDir "utility_selftest.log")
        Test-PassReport "Utility Intelligence self-test" (Join-Path $Worktree "Saved\UtilityIntelligenceTestReport.txt") 114

        $SeedScript = Join-Path $Worktree "Scripts\run_station_seeds.ps1"
        Invoke-CommandStep "Station seed gate" $SeedScript @() (Join-Path $LogDir "station_seeds.log")
        Test-PassReport "Station seed gate" (Join-Path $Worktree "Saved\StationSeedReport.txt")

        $SectorFlowScript = Join-Path $Worktree "Scripts\run_sector_flow_test.ps1"
        Invoke-CommandStep "Sector flow check" $SectorFlowScript @() (Join-Path $LogDir "sector_flow.log")
        Test-SectorFlowReport (Join-Path $Worktree "Saved\SectorFlowReport.txt")

        $AcidPoolTimingScript = Join-Path $Worktree "Scripts\run_acid_pool_timing_test.ps1"
        Invoke-CommandStep "Acid Pool marker render timing" $AcidPoolTimingScript @() (Join-Path $LogDir "acid_pool_timing.log")
        Test-AcidPoolTimingReport (Join-Path $Worktree "Saved\AcidPoolTimingReport.txt")

        $NetSectorFlowScript = Join-Path $Worktree "Scripts\run_net_sector_flow_test.ps1"
        Invoke-CommandStep "Two-player co-op sector flow" $NetSectorFlowScript @() (Join-Path $LogDir "net_sector_flow.log")
        Test-NetSectorFlowReport "Co-op sector flow host" (Join-Path $Worktree "Saved\NetSectorFlowHostReport.txt") 22 @(
            'PASS  station deploy opens L_Station for the host',
            'PASS  both players are connected on L_Station after travel',
            'PASS  host places the client Marine near a room objective',
            'PASS  client completes a room objective and host sees completion',
            'PASS  host completes every generated station room objective for the mission',
            'PASS  mission returns the host to L_Sector',
            'PASS  both players are connected on L_Sector after return travel'
        )
        Test-NetSectorFlowReport "Co-op sector flow client" (Join-Path $Worktree "Saved\NetSectorFlowClientReport.txt") 16 @(
            'PASS  client arrives on L_Station after deploy travel',
            'PASS  client sees the active mission selected corporate station on L_Station',
            'PASS  client sees every replicated station objective actor on L_Station',
            'PASS  client completes a room objective and sees its completion',
            'PASS  client returns to L_Sector after mission travel',
            'PASS  client sees the completed mission and objectives on return'
        )

        $LoadoutRestartScript = Join-Path $Worktree "Scripts\run_loadout_restart_test.ps1"
        Invoke-CommandStep "Saved loadout restart check" $LoadoutRestartScript @() (Join-Path $LogDir "loadout_restart.log")
        Test-LoadoutRestartReport (Join-Path $Worktree "Saved\LoadoutRestartReport.txt")

        $CoopScaleScript = Join-Path $Worktree "Scripts\run_net_coop_scale_test.ps1"
        Invoke-CommandStep "Two-player join/leave co-op scaling" $CoopScaleScript @() (Join-Path $LogDir "net_coop_scale.log")
        Test-PassReport "Co-op scaling host" (Join-Path $Worktree "Saved\NetCoopScaleHostReport.txt")
        foreach ($ClientIndex in 1..5) {
            $CoopClientReport = "NetCoopScaleClient${ClientIndex}Report.txt"
            Test-PassReport "Co-op scaling client $ClientIndex" (Join-Path $Worktree "Saved\$CoopClientReport")
        }

        $BossScript = Join-Path $Worktree "Scripts\run_net_boss_test.ps1"
        Invoke-CommandStep "Two-player boss and Drone adds" $BossScript @() (Join-Path $LogDir "net_boss.log")
        Test-PassReport "Two-player boss host" (Join-Path $Worktree "Saved\NetBossHostReport.txt")
        Test-PassReport "Two-player boss client" (Join-Path $Worktree "Saved\NetBossClientReport.txt")

        $BossTwoClientScript = Join-Path $Worktree "Scripts\run_net_boss_two_client_test.ps1"
        Invoke-CommandStep "Two-client boss and encounter" $BossTwoClientScript @() (Join-Path $LogDir "net_boss_two_client.log")
        Test-PassReport "Two-client boss host" (Join-Path $Worktree "Saved\NetBossHostReport.txt")
        Test-PassReport "Two-client boss client 1" (Join-Path $Worktree "Saved\NetBossClient1Report.txt")
        Test-PassReport "Two-client boss client 2" (Join-Path $Worktree "Saved\NetBossClient2Report.txt")

        $HoldScript = Join-Path $Worktree "Scripts\run_weapon_hold_capture.ps1"
        Invoke-CommandStep "Headless weapon hold captures" $HoldScript @("-Tiers", "Light,Medium,Heavy", "-Headless") (Join-Path $LogDir "weapon_hold.log")
        foreach ($Tier in @("Light", "Medium", "Heavy")) {
            Test-PassReport "$Tier headless hold" (Join-Path $Worktree "Saved\WeaponHoldCapture_${Tier}Report.txt")
        }

        foreach ($LogName in $EngineLogNames) {
            $EngineLog = Join-Path $Worktree "Saved\Logs\$LogName"
            if (Test-Path $EngineLog) {
                $ScannedLogs.Add($EngineLog)
            } else {
                Add-Failure "Engine log missing: $EngineLog"
            }
        }
    }

    Write-Host ""
    Write-Host "=== Warning scan ==="
    foreach ($ScanLog in $ScannedLogs) {
        $Hits = Find-WarningLines $ScanLog
        if ($Hits.Count -gt 0) {
            Add-Failure "Warning lines found in $ScanLog"
            foreach ($Hit in ($Hits | Select-Object -First 10)) {
                Write-Host "  $Hit"
            }
        }
    }
}
catch {
    Add-Failure $_.Exception.Message
}
finally {
    $HadFailures = $Failures.Count -gt 0
    if ($WorktreeAdded) {
        if ($HadFailures) {
            foreach ($LogName in $EngineLogNames) {
                $SourceLog = Join-Path $Worktree "Saved\Logs\$LogName"
                if (Test-Path $SourceLog) {
                    Copy-Item -Path $SourceLog -Destination (Join-Path $LogDir $LogName) -Force
                }
            }
            Copy-SavedReports (Join-Path $Worktree "Saved")
        }
        & git -C $ProjectRoot worktree remove --force $Worktree 2>$null | Out-Null
    }
    if (-not $HadFailures -and (Test-Path $TempRoot)) {
        Remove-Item -Recurse -Force $TempRoot -ErrorAction SilentlyContinue
    }
}

Write-Host ""
if ($Failures.Count -gt 0) {
    Write-Host "VERIFY FAILED ($($Failures.Count) failure(s))"
    if (Test-Path $LogDir) {
        Write-Host "Logs kept: $LogDir"
    }
    exit 1
}
Write-Host "No material, Nanite, C4459, or C4996 warnings found."
Write-Host "VERIFY PASSED"
exit 0
