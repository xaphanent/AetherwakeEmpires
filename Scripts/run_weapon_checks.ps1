# Run the weapon clip capture and the weapon hold capture for one armor tier in one
# command, so a hold target change that breaks a clip check is also checked by the hold
# capture (and the reverse). Both captures always run; the script exits 1 when either
# report is missing or does not end with a passing result.
#   Saved/WeaponClipCaptureReport.txt
#   Saved/WeaponHoldCapture_<Tier>Report.txt
# Use -Headless to run the same checks with no window and no screenshots.
param(
    [ValidateSet("Light", "Medium", "Heavy")]
    [string]$Tier = "Medium",
    [switch]$Headless
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$ClipScript = Join-Path $PSScriptRoot "run_weapon_clip_capture.ps1"
$HoldScript = Join-Path $PSScriptRoot "run_weapon_hold_capture.ps1"
$ClipReport = Join-Path $ProjectRoot "Saved\WeaponClipCaptureReport.txt"
$HoldReport = Join-Path $ProjectRoot "Saved\WeaponHoldCapture_${Tier}Report.txt"

Write-Host "=== Weapon checks: $Tier $(if ($Headless) { '[headless]' } else { '[windowed screenshots]' }) ==="
Write-Host "--- weapon clip capture: $Tier ---"
& $ClipScript -Tier $Tier -Headless:$Headless
$ClipExit = $LASTEXITCODE
$ClipText = if (Test-Path $ClipReport) { Get-Content $ClipReport -Raw } else { "" }
$ClipOk = ($ClipExit -eq 0) -and ($ClipText -match "RESULT: PASS")
Write-Host "clip capture: $(if ($ClipOk) { 'PASS' } else { 'FAIL' }) (run exit $ClipExit)"

Write-Host "--- weapon hold capture: $Tier ---"
& $HoldScript -Tiers $Tier -Headless:$Headless
$HoldExit = $LASTEXITCODE
$HoldText = if (Test-Path $HoldReport) { Get-Content $HoldReport -Raw } else { "" }
$HoldOk = ($HoldExit -eq 0) -and ($HoldText -match "RESULT: PASS")
Write-Host "hold capture: $(if ($HoldOk) { 'PASS' } else { 'FAIL' }) (run exit $HoldExit)"

if ($ClipOk -and $HoldOk) {
    Write-Host ""
    Write-Host "Weapon checks ${Tier}: PASS"
    exit 0
}
Write-Host ""
Write-Host "Weapon checks ${Tier}: FAIL"
exit 1
