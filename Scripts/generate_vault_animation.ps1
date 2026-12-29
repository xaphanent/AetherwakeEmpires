# Builds the real rigged Marine vault animation with the Meshy API (v2).
# Step 1: remesh marine_armor_light to 120,000 triangles so it can be rigged (5 credits).
# Step 2: rig the remeshed model with the ue5_mannequin skeleton at 1.85 m (5 credits).
# Step 3: apply animation 425 Vault_with_Rifle to that rig at 30 fps (3 credits).
# Task ids and status are saved to Saved/AssetGen/vault_animation_state.json, so a rerun
# resumes and never pays twice for the same asset.
#
# API key: the MESHY_API_KEY environment variable, or Saved/AssetGen/meshy.key.
#
# Examples:
#   .\Scripts\generate_vault_animation.ps1 -Plan
#   .\Scripts\generate_vault_animation.ps1
#   .\Scripts\generate_vault_animation.ps1 -Status
param(
    [switch]$Plan,
    [switch]$ForceRig,
    [switch]$Status,
    [int]$PollSeconds = 5,
    [int]$TimeoutMinutes = 30
)
$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutRoot = Join-Path $ProjectRoot "Saved\AssetGen\vault_animation"
$StatePath = Join-Path $OutRoot "state.json"
$AssetStatePath = Join-Path $ProjectRoot "Saved\AssetGen\state.json"
$KeyPath = Join-Path $ProjectRoot "Saved\AssetGen\meshy.key"
$ApiBase = "https://api.meshy.ai/openapi/v2"

$SourceAsset = "marine_armor_light"
$SkeletonTemplate = "ue5_mannequin"
$HeightMeters = 1.85
$AnimationActionId = 425
$AnimationKey = "Vault_with_Rifle"
$AnimationFps = 30
$TargetPolycount = 120000
$IncludeFingers = $true

New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null

function Get-ApiKey {
    if ($env:MESHY_API_KEY) { return $env:MESHY_API_KEY.Trim() }
    if (Test-Path $KeyPath) { return (Get-Content -Raw $KeyPath).Trim() }
    throw "No Meshy API key. Set MESHY_API_KEY or write the key to Saved\AssetGen\meshy.key."
}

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
        $Detail = ""
        if ($_.ErrorDetails -and $_.ErrorDetails.Message) { $Detail = $_.ErrorDetails.Message }
        $Resp = $_.Exception.Response
        if ($Resp) {
            $Code = [int]$Resp.StatusCode
            if (-not $Detail) {
                try {
                    $Reader = New-Object System.IO.StreamReader($Resp.GetResponseStream())
                    $Detail = $Reader.ReadToEnd()
                }
                catch {}
            }
            throw "Meshy $Method $Path failed with HTTP $Code`: $Detail"
        }
        throw
    }
}

function Save-State {
    $Obj = [ordered]@{ updated = (Get-Date).ToString("s"); steps = $Steps }
    [System.IO.File]::WriteAllText($StatePath, ($Obj | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))
}

function Save-Url {
    param([string]$Url, [string]$Path)
    if (-not $Url) { return $false }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing | Out-Null
    return (Test-Path $Path)
}

function Wait-Task {
    param([string]$TaskId, [string]$Label)
    $Deadline = (Get-Date).AddMinutes($TimeoutMinutes)
    while ($true) {
        $T = Invoke-Meshy -Method "GET" -Path "/tasks/$TaskId"
        if ($T.status -eq "SUCCEEDED") {
            Write-Host "$Label SUCCEEDED ($TaskId)"
            return $T
        }
        if ($T.status -eq "FAILED" -or $T.status -eq "CANCELED") {
            $Detail = if ($T.task_error) { "$($T.task_error.code): $($T.task_error.message)" } else { $T.status }
            throw "$Label $($T.status): $Detail"
        }
        Write-Host "$Label $($T.status) $($T.progress)%"
        if ((Get-Date) -gt $Deadline) {
            throw "$Label timed out after $TimeoutMinutes minutes; task $TaskId is saved in $StatePath"
        }
        Start-Sleep -Seconds $PollSeconds
    }
}

$Steps = [ordered]@{}
if (Test-Path $StatePath) {
    $Raw = Get-Content -Raw $StatePath | ConvertFrom-Json
    if ($Raw.steps) {
        foreach ($P in $Raw.steps.PSObject.Properties) { $Steps[$P.Name] = $P.Value }
    }
}

$AssetState = Get-Content -Raw $AssetStatePath | ConvertFrom-Json
$SourceTaskId = $AssetState.assets.$SourceAsset.taskId
if (-not $SourceTaskId) { throw "No Meshy task id for $SourceAsset in $AssetStatePath" }
$SourceModel = $OutRoot + "\" + $SourceAsset + ".glb"

# A rig made before finger bones existed must be rebuilt. The remesh task is reused.
if ($Steps["rig"] -and ($Steps["rig"].includeFingers -ne $true -or $ForceRig)) {
    Write-Host "Existing rig has no finger-bone flag (or -ForceRig); rebuilding rig and animation."
    $Steps.Remove("rig")
    $Steps.Remove("animation")
}

if ($Status) {
    foreach ($Name in @("remesh", "rig", "animation")) {
        $S = $Steps[$Name]
        if ($S) {
            Write-Host ("{0}: task={1} status={2} rig={3} animation={4}" -f $Name, $S.taskId, $S.status, $S.riggedGlb, $S.animationGlb)
        }
        else {
            Write-Host "${Name}: not started"
        }
    }
    exit 0
}

if ($Plan) {
    Write-Host "Plan: remesh $SourceAsset ($SourceTaskId) to $TargetPolycount triangles (5 credits)"
    Write-Host "      rig the remeshed model with $SkeletonTemplate + finger bones at $HeightMeters m (5 credits)"
    Write-Host "      apply action $AnimationActionId $AnimationKey at $AnimationFps fps (3 credits)"
    Write-Host "Output folder: $OutRoot"
    exit 0
}

$ApiKey = Get-ApiKey
$Balance = (Invoke-Meshy -Method "GET" -Path "/balance").balance
Write-Host "Meshy balance: $Balance credits"

# Step 1: remesh the Marine model so Meshy can rig it.
$Remesh = $Steps["remesh"]
if (-not $Remesh -or -not $Remesh.taskId -or $Remesh.status -eq "FAILED" -or $Remesh.status -eq "CANCELED") {
    $Body = [ordered]@{
        input_task_id = $SourceTaskId
        topology = "triangle"
        target_polycount = $TargetPolycount
        target_formats = @("glb")
    }
    $Task = Invoke-Meshy -Method "POST" -Path "/remesh" -Body $Body
    $Remesh = [ordered]@{
        taskId = $Task.id
        status = $Task.status
        sourceTaskId = $SourceTaskId
        targetPolycount = $TargetPolycount
        remeshedGlb = ""
        error = ""
    }
    $Steps["remesh"] = $Remesh
    Save-State
    Write-Host "Submitted remesh task $($Task.id) ($($Task.status))"
}
if ($Remesh.status -ne "SUCCEEDED" -or -not (Test-Path $Remesh.remeshedGlb)) {
    $T = Wait-Task -TaskId $Remesh.taskId -Label "Remesh"
    $Remesh.status = $T.status
    $Remesh.remeshedGlb = Join-Path $OutRoot ($SourceAsset + "_remesh" + $TargetPolycount + ".glb")
    if (-not (Save-Url $T.output.model_urls.glb $Remesh.remeshedGlb)) { throw "Remesh produced no GLB" }
    Save-State
    Write-Host "Remesh file: $($Remesh.remeshedGlb)"
}

# Step 2: rig the remeshed Marine model.
$Rig = $Steps["rig"]
if (-not $Rig -or -not $Rig.taskId -or $Rig.status -eq "FAILED" -or $Rig.status -eq "CANCELED") {
    $Body = [ordered]@{
        input_task_id = $Remesh.taskId
        animation_type = "biped"
        height_meters = $HeightMeters
        skeleton_template = $SkeletonTemplate
        include_fingers = $IncludeFingers
    }
    $Task = Invoke-Meshy -Method "POST" -Path "/rigging" -Body $Body
    $Rig = [ordered]@{
        taskId = $Task.id
        status = $Task.status
        sourceTaskId = $Remesh.taskId
        skeletonTemplate = $SkeletonTemplate
        heightMeters = $HeightMeters
        includeFingers = $IncludeFingers
        riggedGlb = ""
        riggedFbx = ""
        error = ""
    }
    $Steps["rig"] = $Rig
    Save-State
    Write-Host "Submitted rig task $($Task.id) ($($Task.status))"
}
if ($Rig.status -ne "SUCCEEDED" -or -not (Test-Path $Rig.riggedGlb)) {
    $T = Wait-Task -TaskId $Rig.taskId -Label "Rig"
    $Rig.status = $T.status
    $Out = $T.output
    $Rig.riggedGlb = Join-Path $OutRoot ($SourceAsset + "_rigged_" + $SkeletonTemplate + ".glb")
    $Rig.riggedFbx = Join-Path $OutRoot ($SourceAsset + "_rigged_" + $SkeletonTemplate + ".fbx")
    if (-not (Save-Url $Out.rigged_character_glb_url $Rig.riggedGlb)) { throw "Rig produced no GLB" }
    Save-Url $Out.rigged_character_fbx_url $Rig.riggedFbx | Out-Null
    Save-State
    Write-Host "Rig files: $($Rig.riggedGlb), $($Rig.riggedFbx)"
}

# Step 3: apply the vault animation to the rig.
$Anim = $Steps["animation"]
if (-not $Anim -or -not $Anim.taskId -or $Anim.status -eq "FAILED" -or $Anim.status -eq "CANCELED") {
    $Body = [ordered]@{
        rig_task_id = $Rig.taskId
        action_id = $AnimationActionId
        post_process = [ordered]@{ operation_type = "change_fps"; fps = $AnimationFps }
    }
    $Task = Invoke-Meshy -Method "POST" -Path "/animations" -Body $Body
    $Anim = [ordered]@{
        taskId = $Task.id
        status = $Task.status
        rigTaskId = $Rig.taskId
        actionId = $AnimationActionId
        animationKey = $AnimationKey
        fps = $AnimationFps
        animationGlb = ""
        animationFbx = ""
        animationFpsFbx = ""
        error = ""
    }
    $Steps["animation"] = $Anim
    Save-State
    Write-Host "Submitted animation task $($Task.id) ($($Task.status))"
}
if ($Anim.status -ne "SUCCEEDED" -or -not (Test-Path $Anim.animationFpsFbx)) {
    $T = Wait-Task -TaskId $Anim.taskId -Label "Animation"
    $Anim.status = $T.status
    $Out = $T.output
    $Anim.animationGlb = Join-Path $OutRoot ($SourceAsset + "_" + $AnimationKey + ".glb")
    $Anim.animationFbx = Join-Path $OutRoot ($SourceAsset + "_" + $AnimationKey + ".fbx")
    $Anim.animationFpsFbx = Join-Path $OutRoot ($SourceAsset + "_" + $AnimationKey + "_" + $AnimationFps + "fps.fbx")
    if (-not (Save-Url $Out.animation_glb_url $Anim.animationGlb)) { throw "Animation produced no GLB" }
    Save-Url $Out.animation_fbx_url $Anim.animationFbx | Out-Null
    Save-Url $Out.processed_animation_fps_fbx_url $Anim.animationFpsFbx | Out-Null
    Save-State
    Write-Host "Animation files: $($Anim.animationGlb), $($Anim.animationFbx), $($Anim.animationFpsFbx)"
}

Write-Host ""
Write-Host "Rig: $($Rig.status) $($Rig.taskId)"
Write-Host "Animation: $($Anim.status) $($Anim.taskId) action $AnimationActionId $AnimationKey"
exit 0
