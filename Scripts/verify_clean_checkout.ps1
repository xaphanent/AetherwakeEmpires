# Clean-checkout verification for AetherwakeEmpires.
# Creates a fresh tracked-only worktree at HEAD, builds it, runs the station impact check,
# the station corridor capture, and the Light, Medium, and Heavy headless weapon hold captures.
# Fails if any command, report, or log shows a failure, or a material, Nanite, C4459, or C4996 warning.
$ErrorActionPreference = "Continue"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$TempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("ae-verify-" + [guid]::NewGuid().ToString("N"))
$Worktree = Join-Path $TempRoot "worktree"
$LogDir = Join-Path $TempRoot "logs"
$Failures = New-Object System.Collections.Generic.List[string]
$ScannedLogs = New-Object System.Collections.Generic.List[string]
$WarningPatterns = @(
    '(?i)\b(?:warning|error)\s+C4459\b',
    '(?i)\b(?:warning|error)\s+C4996\b',
    '(?i)LogMaterial:\s*(?:Warning|Error)\b',
    '(?i)LogNanite\w*:\s*(?:Warning|Error)\b',
    '(?i)missing usage flag',
    '(?i)needed to set usage flag',
    '(?i)Log(?!AetherwakeEmpires\b|ConsoleManager\b|Config\b)\w*:\s*(?:Warning|Error):.*\b(?:material|nanite)\b'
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

function Test-PassReport([string]$Label, [string]$ReportPath) {
    if (-not (Test-Path $ReportPath)) {
        Add-Failure "$Label report missing: $ReportPath"
        return
    }
    $Text = Get-Content -Path $ReportPath -Raw
    if ($Text -notmatch 'RESULT:\s*PASS') {
        Add-Failure "$Label report has no RESULT: PASS"
    }
    if ($Text -match '(?m)^\s*FAIL(?:\s|:)') {
        Add-Failure "$Label report has FAIL lines"
    }
}

function Test-CorridorReport([string]$ReportPath) {
    if (-not (Test-Path $ReportPath)) {
        Add-Failure "Station corridor report missing: $ReportPath"
        return
    }
    $Text = Get-Content -Path $ReportPath -Raw
    if ($Text -match '(?m)^\s*FAIL(?:\s|:)') {
        Add-Failure "Station corridor report has FAIL lines"
    }
    if ($Text -notmatch 'Audit failures:\s*0\b') {
        Add-Failure "Station corridor report has no Audit failures: 0"
    }
    if ($Text -match '(?i)\bfailures?\s+[1-9]\d*\b') {
        Add-Failure "Station corridor report has a non-zero failure count"
    }
}

function Find-WarningLines([string]$LogPath) {
    if (-not (Test-Path $LogPath)) { return @() }
    $Hits = New-Object System.Collections.Generic.List[string]
    foreach ($Line in (Get-Content -Path $LogPath)) {
        foreach ($Pattern in $WarningPatterns) {
            if ($Line -match $Pattern) {
                $Hits.Add($Line)
                break
            }
        }
    }
    return $Hits
}

$WorktreeAdded = $false
try {
    New-Item -ItemType Directory -Force -Path $TempRoot, $LogDir | Out-Null
    Write-Host "Creating detached tracked-only worktree at HEAD: $Worktree"
    & git -C $ProjectRoot worktree add --detach $Worktree HEAD
    if ($LASTEXITCODE -ne 0) {
        throw "git worktree add failed with exit $LASTEXITCODE"
    }
    $WorktreeAdded = $true

    $BuildScript = Join-Path $Worktree "Scripts\build.ps1"
    Invoke-CommandStep "Build tracked-only worktree" $BuildScript @() (Join-Path $LogDir "build.log")
    $BuildText = Get-Content -Path (Join-Path $LogDir "build.log") -Raw
    if ($BuildText -notmatch 'Result:\s*Succeeded') {
        Add-Failure "Build did not report Result: Succeeded"
    }

    $ImpactScript = Join-Path $Worktree "Scripts\run_station_impact_check.ps1"
    Invoke-CommandStep "Station impact check" $ImpactScript @() (Join-Path $LogDir "station_impact.log")
    Test-PassReport "Station impact" (Join-Path $Worktree "Saved\StationImpactReport.txt")

    $CorridorScript = Join-Path $Worktree "Scripts\run_station_corridor_capture.ps1"
    Invoke-CommandStep "Station corridor capture" $CorridorScript @() (Join-Path $LogDir "station_corridor.log")
    Test-CorridorReport (Join-Path $Worktree "Saved\StationCorridorShots\StationCorridorReport.txt")

    $HoldScript = Join-Path $Worktree "Scripts\run_weapon_hold_capture.ps1"
    Invoke-CommandStep "Headless weapon hold captures" $HoldScript @("-Tiers", "Light,Medium,Heavy", "-Headless") (Join-Path $LogDir "weapon_hold.log")
    foreach ($Tier in @("Light", "Medium", "Heavy")) {
        Test-PassReport "$Tier headless hold" (Join-Path $Worktree "Saved\WeaponHoldCapture_${Tier}Report.txt")
    }

    foreach ($EngineLog in @(
        (Join-Path $Worktree "Saved\Logs\StationImpactCheck.log"),
        (Join-Path $Worktree "Saved\Logs\StationCorridorCapture.log"),
        (Join-Path $Worktree "Saved\Logs\WeaponHoldCapture_Light.log"),
        (Join-Path $Worktree "Saved\Logs\WeaponHoldCapture_Medium.log"),
        (Join-Path $Worktree "Saved\Logs\WeaponHoldCapture_Heavy.log")
    )) {
        if (Test-Path $EngineLog) {
            $ScannedLogs.Add($EngineLog)
        } else {
            Add-Failure "Engine log missing: $EngineLog"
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
            foreach ($LogName in @("StationImpactCheck.log", "StationCorridorCapture.log", "WeaponHoldCapture_Light.log", "WeaponHoldCapture_Medium.log", "WeaponHoldCapture_Heavy.log")) {
                $SourceLog = Join-Path $Worktree "Saved\Logs\$LogName"
                if (Test-Path $SourceLog) {
                    Copy-Item -Path $SourceLog -Destination (Join-Path $LogDir $LogName) -Force
                }
            }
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
