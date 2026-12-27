# Rebuilds the edited Marine animation GLBs in Saved/AssetGen/marine_animations
# from the raw Meshy clip file marine_animations.glb:
#   marine_animations_holds.glb             weapon holds on both arms
#   marine_animations_pistol.glb            pistol-only two-hand hold clips
#   marine_animations_grip.glb              closed finger grip
#   marine_animations_shared.glb            shared 52-bone skeleton
#   kubold_rifle.glb                       Kubold rifle and cover clips on the shared skeleton (retarget_kubold_rifle.js), with the rifle hold and closed finger grip
# Low cover and tall walls the raised hold cannot clear use the low-ready crouch. Tall cover
# within the raised limit gets the raised standing hold (CoverStanding): the Marine stands at
# the wall and aims over the rim.
# Run this after Scripts/generate_marine_animations.ps1 and before the import.
# Example:
#   .\Scripts\build_marine_animations.ps1
#   .\Scripts\build_marine_animations.ps1 -CoverOnly
param(
    [string]$RawGlb = "",
    [switch]$CoverOnly
)
$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutRoot = Join-Path $ProjectRoot "Saved\AssetGen\marine_animations"
$ScriptRoot = Join-Path $ProjectRoot "Scripts\Python"

if (-not $RawGlb) {
    $RawGlb = Join-Path $OutRoot "marine_animations.glb"
}
elseif (-not [System.IO.Path]::IsPathRooted($RawGlb)) {
    $RawGlb = Join-Path $ProjectRoot $RawGlb
}
$RawGlb = [System.IO.Path]::GetFullPath($RawGlb)

$HoldsGlb = Join-Path $OutRoot "marine_animations_holds.glb"
$PistolGlb = Join-Path $OutRoot "marine_animations_pistol.glb"
$PistolTempGlb = Join-Path $OutRoot "marine_animations_pistol.tmp.glb"
$GripGlb = Join-Path $OutRoot "marine_animations_grip.glb"
$SharedGlb = Join-Path $OutRoot "marine_animations_shared.glb"
$KuboldGlb = Join-Path $OutRoot "kubold_rifle.glb"
$CoverGlb = Join-Path $OutRoot "cover_shooter.glb"
$GroundScript = Join-Path $ScriptRoot "ground_animations.js"

function Find-JsRuntime {
    foreach ($Name in @("node", "bun")) {
        $Command = Get-Command $Name -ErrorAction SilentlyContinue
        if ($Command -and $Command.Source) { return $Command.Source }
    }
    foreach ($Candidate in @($env:FREEBUFF_BUN, "C:\Program Files\nodejs\node.exe")) {
        if ($Candidate -and (Test-Path -LiteralPath $Candidate)) { return $Candidate }
    }
    throw "No JavaScript runtime found. Install Node.js or Bun."
}

function Invoke-Js {
    param([string]$Label, [string]$Script, [string[]]$Arguments)
    Write-Host "== $Label"
    & $JsRuntime $Script @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Label failed with exit code $LASTEXITCODE"
    }
}

function Assert-Output {
    param([string]$Path)
    $Item = Get-Item -LiteralPath $Path -ErrorAction SilentlyContinue
    if (-not $Item -or $Item.Length -le 0) {
        throw "Expected output was not written: $Path"
    }
    Write-Host ("   wrote {0} ({1:N0} bytes)" -f $Item.Name, $Item.Length)
}

function Invoke-Grounded {
    param([string]$Path)
    $Temp = "$Path.ground.tmp.glb"
    try {
        Invoke-Js ("feet grounding " + [System.IO.Path]::GetFileName($Path)) $GroundScript @($Path, $Temp)
        Assert-Output $Temp
        Move-Item -LiteralPath $Temp -Destination $Path -Force
    }
    finally {
        if (Test-Path -LiteralPath $Temp) { Remove-Item -LiteralPath $Temp -Force -ErrorAction SilentlyContinue }
    }
}

New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null
$JsRuntime = Find-JsRuntime

if ($CoverOnly) {
    if (-not (Test-Path -LiteralPath $GripGlb)) {
        throw "Missing $GripGlb. Run Scripts\build_marine_animations.ps1 without -CoverOnly first."
    }
}
else {
    if (-not (Test-Path -LiteralPath $RawGlb)) {
        throw "Missing raw animation GLB: $RawGlb. Run Scripts\generate_marine_animations.ps1 first."
    }
    Invoke-Js "weapon holds" (Join-Path $ScriptRoot "edit_weapon_holds.js") @($RawGlb, $HoldsGlb, $PistolGlb)
    Assert-Output $HoldsGlb
    Assert-Output $PistolGlb
    Invoke-Js "closed finger grip" (Join-Path $ScriptRoot "close_hands_on_weapon.js") @($HoldsGlb, $GripGlb)
    Assert-Output $GripGlb
    Invoke-Js "shared skeleton clips" (Join-Path $ScriptRoot "normalize_shared_skeleton.js") @($GripGlb, $SharedGlb)
    Assert-Output $SharedGlb
    Invoke-Grounded $SharedGlb
    foreach ($Step in @(
        @("pistol closed finger grip", "close_hands_on_weapon.js"),
        @("pistol shared skeleton clips", "normalize_shared_skeleton.js"))) {
        try {
            Invoke-Js $Step[0] (Join-Path $ScriptRoot $Step[1]) @($PistolGlb, $PistolTempGlb)
            Assert-Output $PistolTempGlb
            Move-Item -LiteralPath $PistolTempGlb -Destination $PistolGlb -Force
        }
        finally {
            if (Test-Path -LiteralPath $PistolTempGlb) { Remove-Item -LiteralPath $PistolTempGlb -Force -ErrorAction SilentlyContinue }
        }
    }
    Invoke-Grounded $PistolGlb
}

Invoke-Js "Kubold rifle clips" (Join-Path $ScriptRoot "retarget_kubold_rifle.js") @($SharedGlb, $KuboldGlb)
Assert-Output $KuboldGlb

# The Kubold idle, walk and run clips keep their retargeted body and legs, but their arms
# are re-solved to the shared rifle hold so the barrel aims along the facing and the left
# hand stays on the weapon. The sprint and low-cover aim clips keep their Kubold arms.
$KuboldTempGlb = Join-Path $OutRoot "kubold_rifle.tmp.glb"
try {
    Invoke-Js "Kubold rifle holds" (Join-Path $ScriptRoot "edit_weapon_holds.js") @($KuboldGlb, $KuboldTempGlb, "--kubold")
    Assert-Output $KuboldTempGlb
    Move-Item -LiteralPath $KuboldTempGlb -Destination $KuboldGlb -Force
}
finally {
    if (Test-Path -LiteralPath $KuboldTempGlb) { Remove-Item -LiteralPath $KuboldTempGlb -Force -ErrorAction SilentlyContinue }
}

# The Kubold clips carry the retargeted Kubold finger pose, which leaves the fingers
# straight or spread (bend 3-61 degrees instead of the closed 95-106). Close every finger
# to the same solved grip as the Meshy clips, so both hands wrap the rifle in normal play.
$KuboldTempGlb = Join-Path $OutRoot "kubold_rifle.tmp.glb"
try {
    Invoke-Js "Kubold closed finger grip" (Join-Path $ScriptRoot "close_hands_on_weapon.js") @($KuboldGlb, $KuboldTempGlb)
    Assert-Output $KuboldTempGlb
    Move-Item -LiteralPath $KuboldTempGlb -Destination $KuboldGlb -Force
}
finally {
    if (Test-Path -LiteralPath $KuboldTempGlb) { Remove-Item -LiteralPath $KuboldTempGlb -Force -ErrorAction SilentlyContinue }
}
Invoke-Grounded $KuboldGlb

# CoverShooter Unity walk and backward-run clips on the shared skeleton (retarget_cover_shooter.js),
# followed by the shared long-gun hold, pistol wrap and closed finger grip.
Invoke-Js "CoverShooter clips" (Join-Path $ScriptRoot "retarget_cover_shooter.js") @($SharedGlb, $CoverGlb)
Assert-Output $CoverGlb
$CoverTempGlb = Join-Path $OutRoot "cover_shooter.tmp.glb"
try {
    Invoke-Js "CoverShooter holds" (Join-Path $ScriptRoot "edit_weapon_holds.js") @($CoverGlb, $CoverTempGlb, "--cover")
    Assert-Output $CoverTempGlb
    Move-Item -LiteralPath $CoverTempGlb -Destination $CoverGlb -Force
    Invoke-Js "CoverShooter closed finger grip" (Join-Path $ScriptRoot "close_hands_on_weapon.js") @($CoverGlb, $CoverTempGlb)
    Assert-Output $CoverTempGlb
    Move-Item -LiteralPath $CoverTempGlb -Destination $CoverGlb -Force
}
finally {
    if (Test-Path -LiteralPath $CoverTempGlb) { Remove-Item -LiteralPath $CoverTempGlb -Force -ErrorAction SilentlyContinue }
}
Invoke-Grounded $CoverGlb

# Guard the final shared GLB after every animation build step, so a later step cannot
# change the arm line unguarded.
Invoke-Js "shared level-hold guard" (Join-Path $ScriptRoot "edit_weapon_holds.js") @($SharedGlb, "--check")
Invoke-Js "shared level-hold check regression" (Join-Path $ScriptRoot "test_edit_weapon_holds_check.js") @($SharedGlb)

foreach ($GroundedGlb in @($SharedGlb, $PistolGlb, $KuboldGlb, $CoverGlb)) {
    Invoke-Js ("feet grounding check " + [System.IO.Path]::GetFileName($GroundedGlb)) $GroundScript @("--check", $GroundedGlb)
}

Write-Host "Marine animation GLBs are ready:"
Write-Host "  $HoldsGlb"
Write-Host "  $PistolGlb"
Write-Host "  $GripGlb"
Write-Host "  $SharedGlb"
Write-Host "  $KuboldGlb"
Write-Host "  $CoverGlb"
exit 0
