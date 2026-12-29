# Builds rigged Alien Robot and Space Pirate meshes with the Meshy API (v2).
# Every enemy model is remeshed, then rigged with the ue5_mannequin skeleton.
# All humanoid enemies share the same skeleton template, so one enemy animation
# set works on every rig. State is saved per enemy in Saved/AssetGen/enemy_rigs,
# so a rerun resumes and never pays twice for the same step.
#
# Examples:
#   .\Scripts\generate_enemy_rigs.ps1 -Plan
#   .\Scripts\generate_enemy_rigs.ps1
#   .\Scripts\generate_enemy_rigs.ps1 -Ids alien_robot_trooper,pirate_raider
param(
    [string[]]$Ids = @(
        "alien_robot_trooper", "alien_robot_marksman", "alien_robot_drone",
        "alien_robot_heavy", "alien_robot_miniboss", "alien_robot_boss",
        "pirate_raider", "pirate_gunner", "pirate_brute", "pirate_captain"
    ),
    [switch]$Plan,
    [switch]$ForceRig,
    [switch]$ForceRemesh,
    [switch]$Status,
    [int]$TargetPolycount = 60000,
    [int]$PollSeconds = 8,
    [int]$TimeoutMinutes = 45
)
$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutRoot = Join-Path $ProjectRoot "Saved\AssetGen\enemy_rigs"
$AssetStatePath = Join-Path $ProjectRoot "Saved\AssetGen\state.json"
$KeyPath = Join-Path $ProjectRoot "Saved\AssetGen\meshy.key"
$ApiBase = "https://api.meshy.ai/openapi/v2"
$SkeletonTemplate = "ue5_mannequin"
$IncludeFingers = $true
# The Heavy Alien Robot is a walker mech with a gun arm and no hands, so Meshy cannot
# add finger bones to it. It keeps the base ue5_mannequin hand bones and is mounted on
# the shared finger-capable enemy skeleton like the other enemies.
$NoFingerIds = @("alien_robot_heavy")

$Heights = @{
    alien_robot_drone = 0.95
    alien_robot_trooper = 1.95
    alien_robot_marksman = 2.1
    alien_robot_heavy = 2.8
    alien_robot_miniboss = 2.8
    alien_robot_boss = 3.8
    pirate_raider = 1.85
    pirate_gunner = 2.0
    pirate_brute = 2.15
    pirate_captain = 2.0
}

New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null
$AssetState = Get-Content -Raw $AssetStatePath | ConvertFrom-Json
$ApiKey = if ($env:MESHY_API_KEY) { $env:MESHY_API_KEY.Trim() } else { (Get-Content -Raw $KeyPath).Trim() }

function Invoke-Meshy {
    param([string]$Method, [string]$Path, $Body)
    $Uri = "$ApiBase$Path"
    try {
        if ($null -ne $Body) {
            $Json = $Body | ConvertTo-Json -Depth 8 -Compress
            return Invoke-RestMethod -Method $Method -Uri $Uri -Headers @{ Authorization = "Bearer $ApiKey" } -ContentType "application/json" -Body $Json
        }
        return Invoke-RestMethod -Method $Method -Uri $Uri -Headers @{ Authorization = "Bearer $ApiKey" }
    }
    catch {
        $Detail = if ($_.ErrorDetails -and $_.ErrorDetails.Message) { $_.ErrorDetails.Message } else { $_.Exception.Message }
        throw "Meshy $Method $Path failed: $Detail"
    }
}

function Save-Url {
    param([string]$Url, [string]$Path)
    if (-not $Url) { return $false }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing | Out-Null
    return (Test-Path $Path)
}

function State-Path([string]$Id) { return Join-Path $OutRoot ($Id + "_state.json") }

function Load-State([string]$Id) {
    $P = State-Path $Id
    if (-not (Test-Path $P)) { return $null }
    return Get-Content -Raw $P | ConvertFrom-Json
}

function Save-State([string]$Id, $Obj) {
    $Obj.updated = (Get-Date).ToString("s")
    [System.IO.File]::WriteAllText((State-Path $Id), ($Obj | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))
}

function New-State([string]$Id, [string]$SourceTaskId) {
    $H = $Heights[$Id]
    return [ordered]@{
        updated = (Get-Date).ToString("s")
        id = $Id
        sourceTaskId = $SourceTaskId
        skeletonTemplate = $SkeletonTemplate
        heightMeters = $H
        includeFingers = $IncludeFingers
        remesh = $null
        rig = $null
        error = ""
    }
}

$Tasks = @{}
foreach ($Id in $Ids) {
    $SourceTaskId = $AssetState.assets.$Id.taskId
    if (-not $SourceTaskId) { throw "No Meshy task id for $Id in $AssetStatePath" }
    $S = Load-State $Id
    if (-not $S) { $S = [pscustomobject](New-State $Id $SourceTaskId) }
    $WantFingers = $Id -notin $NoFingerIds
    # A rig made before finger bones existed must be rebuilt. The remesh task is reused
    # unless -ForceRemesh is set (for models whose hands need a finer mesh to rig fingers).
    if ($ForceRemesh -and $S.remesh) {
        $S.remesh = $null
        $S.rig = $null
        Save-State $Id $S
    }
    if ($S.rig -and (($WantFingers -and $S.rig.includeFingers -ne $true) -or $ForceRig)) {
        $S.rig = $null
        Save-State $Id $S
    }
    $Tasks[$Id] = $S
}

if ($Status) {
    foreach ($Id in $Ids) {
        $S = $Tasks[$Id]
        $R = if ($S.remesh) { "$($S.remesh.status) ($($S.remesh.taskId))" } else { "not started" }
        $G = if ($S.rig) { "$($S.rig.status) ($($S.rig.taskId))" } else { "not started" }
        Write-Host ("{0,-24} remesh={1} rig={2}" -f $Id, $R, $G)
    }
    exit 0
}

if ($Plan) {
    $Balance = (Invoke-Meshy -Method GET -Path "/balance").balance
    Write-Host "Enemy rig plan for $($Ids.Count) models; balance $Balance credits"
    foreach ($Id in $Ids) {
        $S = $Tasks[$Id]
        $Act = if (-not $S.remesh) { "remesh+rig" } elseif ($S.remesh.status -ne "SUCCEEDED") { "wait remesh" } elseif (-not $S.rig) { "rig" } elseif ($S.rig.status -ne "SUCCEEDED") { "wait rig" } else { "done" }
        Write-Host ("  {0,-24} height={1} m  {2}" -f $Id, $Heights[$Id], $Act)
    }
    exit 0
}

$Deadline = (Get-Date).AddMinutes($TimeoutMinutes)

# Submit missing remesh tasks.
foreach ($Id in $Ids) {
    $S = $Tasks[$Id]
    if (-not $S.remesh -or $S.remesh.status -eq "FAILED" -or $S.remesh.status -eq "CANCELED") {
        $Body = [ordered]@{
            input_task_id = $S.sourceTaskId
            topology = "triangle"
            target_polycount = $TargetPolycount
            target_formats = @("glb")
        }
        $T = Invoke-Meshy -Method POST -Path "/remesh" -Body $Body
        $S.remesh = [ordered]@{
            taskId = $T.id; status = $T.status; sourceTaskId = $S.sourceTaskId
            glb = ""; error = ""
        }
        Save-State $Id $S
        Write-Host "Submitted remesh $Id -> $($T.id)"
    }
}

$RigSubmitted = @{}
while ($true) {
    $Pending = $false
    foreach ($Id in $Ids) {
        $S = $Tasks[$Id]
        # Poll remesh.
        if ($S.remesh -and $S.remesh.status -ne "SUCCEEDED" -and $S.remesh.status -ne "FAILED" -and $S.remesh.status -ne "CANCELED") {
            $Pending = $true
            $T = Invoke-Meshy -Method GET -Path "/tasks/$($S.remesh.taskId)"
            $S.remesh.status = $T.status
            if ($T.status -eq "SUCCEEDED") {
                $Path = Join-Path $OutRoot ($Id + "_remesh" + $TargetPolycount + ".glb")
                if (-not (Save-Url $T.output.model_urls.glb $Path)) { throw "$Id remesh produced no GLB" }
                $S.remesh.glb = $Path
                Save-State $Id $S
                Write-Host "Remesh done $Id"
            }
            elseif ($T.status -eq "FAILED" -or $T.status -eq "CANCELED") {
                $S.error = "remesh $($T.status)"
                Save-State $Id $S
                Write-Host "Remesh FAILED $Id"
            }
            else {
                Write-Host "Remesh $Id $($T.status) $($T.progress)%"
            }
        }
        # Submit rig once remesh succeeded.
        if ($S.remesh -and $S.remesh.status -eq "SUCCEEDED" -and (-not $S.rig -or $S.rig.status -eq "FAILED" -or $S.rig.status -eq "CANCELED") -and -not $RigSubmitted.ContainsKey($Id)) {
            $RigSubmitted[$Id] = $true
            $Body = [ordered]@{
                input_task_id = $S.remesh.taskId
                animation_type = "biped"
                height_meters = [double]$Heights[$Id]
                skeleton_template = $SkeletonTemplate
                include_fingers = ($Id -notin $NoFingerIds)
            }
            try {
                $T = Invoke-Meshy -Method POST -Path "/rigging" -Body $Body
                $S.rig = [ordered]@{ taskId = $T.id; status = $T.status; includeFingers = ($Id -notin $NoFingerIds); glb = ""; fbx = ""; error = "" }
                Save-State $Id $S
                Write-Host "Submitted rig $Id -> $($T.id)"
            }
            catch {
                $S.rig = [ordered]@{ taskId = ""; status = "FAILED"; glb = ""; fbx = ""; error = "$($_.Exception.Message)" }
                Save-State $Id $S
                Write-Host "Rig submit FAILED $Id`: $($_.Exception.Message)"
            }
        }
        # Poll rig.
        if ($S.rig -and $S.rig.taskId -and $S.rig.status -ne "SUCCEEDED" -and $S.rig.status -ne "FAILED" -and $S.rig.status -ne "CANCELED") {
            $Pending = $true
            $T = Invoke-Meshy -Method GET -Path "/tasks/$($S.rig.taskId)"
            $S.rig.status = $T.status
            if ($T.status -eq "SUCCEEDED") {
                $Out = $T.output
                $Glb = Join-Path $OutRoot ($Id + "_rigged.glb")
                $Fbx = Join-Path $OutRoot ($Id + "_rigged.fbx")
                if (-not (Save-Url $Out.rigged_character_glb_url $Glb)) { throw "$Id rig produced no GLB" }
                Save-Url $Out.rigged_character_fbx_url $Fbx | Out-Null
                $S.rig.glb = $Glb
                $S.rig.fbx = $Fbx
                Save-State $Id $S
                Write-Host "Rig done $Id"
            }
            elseif ($T.status -eq "FAILED" -or $T.status -eq "CANCELED") {
                $Detail = if ($T.task_error) { "$($T.task_error.code): $($T.task_error.message)" } else { $T.status }
                $S.rig.error = $Detail
                Save-State $Id $S
                Write-Host "Rig FAILED $Id`: $Detail"
            }
            else {
                Write-Host "Rig $Id $($T.status) $($T.progress)%"
            }
        }
        $S = $Tasks[$Id]
        if ($S.remesh -and $S.remesh.status -ne "SUCCEEDED" -and $S.remesh.status -ne "FAILED" -and $S.remesh.status -ne "CANCELED") { $Pending = $true }
        if ($S.rig -and $S.rig.taskId -and $S.rig.status -ne "SUCCEEDED" -and $S.rig.status -ne "FAILED" -and $S.rig.status -ne "CANCELED") { $Pending = $true }
    }
    if (-not $Pending) { break }
    if ((Get-Date) -gt $Deadline) {
        Write-Host "Timed out; task ids are saved in $OutRoot. Rerun later to continue."
        break
    }
    Start-Sleep -Seconds $PollSeconds
}

Write-Host ""
$Ok = 0
foreach ($Id in $Ids) {
    $S = $Tasks[$Id]
    $RigState = if ($S.rig) { $S.rig.status } else { "none" }
    $Err = if ($S.rig -and $S.rig.error) { $S.rig.error } elseif ($S.error) { $S.error } else { "" }
    Write-Host ("{0,-24} rig={1,-10} {2}" -f $Id, $RigState, $Err)
    if ($RigState -eq "SUCCEEDED") { $Ok++ }
}
Write-Host "$Ok of $($Ids.Count) enemy rigs succeeded."
if ($Ok -eq $Ids.Count) { exit 0 } else { exit 1 }
