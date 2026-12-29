# Builds real Marine locomotion and cover clips on the existing Meshy Marine rig.
# Uses one animation task with action_ids (max 10) so the output has one clip per action.
# State is saved to Saved/AssetGen/marine_animations/state.json, so a rerun resumes.
param(
    [switch]$Status,
    [int]$PollSeconds = 5,
    [int]$TimeoutMinutes = 30
)
$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutRoot = Join-Path $ProjectRoot "Saved\AssetGen\marine_animations"
$StatePath = Join-Path $OutRoot "state.json"
$VaultStatePath = Join-Path $ProjectRoot "Saved\AssetGen\vault_animation\state.json"
$KeyPath = Join-Path $ProjectRoot "Saved\AssetGen\meshy.key"
$ApiBase = "https://api.meshy.ai/openapi/v2"
$AnimationFps = 30
New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null

# id|key
$Actions = @(
    @{ id = 0; key = "Idle" },
    @{ id = 89; key = "Combat_Stance" },
    @{ id = 404; key = "Crouch_and_Step_Back" },
    @{ id = 615; key = "Cautious_Crouch_Walk_Backward_inplace" },
    @{ id = 616; key = "Cautious_Crouch_Walk_Forward_inplace" },
    @{ id = 623; key = "Crouch_Walk_Left_with_Gun_inplace" },
    @{ id = 654; key = "Rifle_Charge_inplace" },
    @{ id = 685; key = "Walk_Backward_with_Gun_inplace" },
    @{ id = 689; key = "Walk_Fight_Forward_inplace" },
    @{ id = 690; key = "Walk_Forward_While_Shooting_inplace" }
)

function Get-ApiKey {
    if ($env:MESHY_API_KEY) { return $env:MESHY_API_KEY.Trim() }
    if (Test-Path $KeyPath) { return (Get-Content -Raw $KeyPath).Trim() }
    throw "No Meshy API key. Set MESHY_API_KEY or write the key to Saved\AssetGen\meshy.key."
}

$ApiKey = Get-ApiKey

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
        throw "Meshy $Method $Path failed: $Detail"
    }
}

function Save-State {
    $Obj = [ordered]@{ updated = (Get-Date).ToString("s"); actions = $Actions; task = $TaskInfo }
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
    param([string]$TaskId)
    $Deadline = (Get-Date).AddMinutes($TimeoutMinutes)
    while ($true) {
        $T = Invoke-Meshy -Method "GET" -Path "/tasks/$TaskId"
        if ($T.status -eq "SUCCEEDED") { return $T }
        if ($T.status -eq "FAILED" -or $T.status -eq "CANCELED") {
            $Detail = if ($T.task_error) { "$($T.task_error.code): $($T.task_error.message)" } else { $T.status }
            throw "Animation task $($T.status): $Detail"
        }
        Write-Host "Animation $($T.status) $($T.progress)%"
        if ((Get-Date) -gt $Deadline) { throw "Animation task timed out; task $TaskId saved in $StatePath" }
        Start-Sleep -Seconds $PollSeconds
    }
}

$TaskInfo = $null
if (Test-Path $StatePath) {
    $Raw = Get-Content -Raw $StatePath | ConvertFrom-Json
    if ($Raw.task) {
        $TaskInfo = @{
            taskId = $Raw.task.taskId
            status = $Raw.task.status
            rigTaskId = $Raw.task.rigTaskId
            actionIds = @($Raw.task.actionIds)
            animationGlb = $Raw.task.animationGlb
            animationFbx = $Raw.task.animationFbx
            animationFpsFbx = $Raw.task.animationFpsFbx
        }
    }
}
$VaultState = Get-Content -Raw $VaultStatePath | ConvertFrom-Json
$RigTaskId = $VaultState.steps.rig.taskId
if (-not $RigTaskId) { throw "No rig task id in $VaultStatePath" }
$GlbPath = Join-Path $OutRoot "marine_animations.glb"
$FbxPath = Join-Path $OutRoot "marine_animations.fbx"
$FpsFbxPath = Join-Path $OutRoot "marine_animations_${AnimationFps}fps.fbx"

if ($Status) {
    if ($TaskInfo) { Write-Host ("task={0} status={1} glb={2}" -f $TaskInfo.taskId, $TaskInfo.status, $TaskInfo.animationGlb) }
    else { Write-Host "not started" }
    exit 0
}

if ($TaskInfo -and $TaskInfo.rigTaskId -ne $RigTaskId) {
    Write-Host "Marine rig task changed ($($TaskInfo.rigTaskId) -> $RigTaskId); retargeting animation task."
    $TaskInfo = $null
}

if (-not $TaskInfo -or -not $TaskInfo.taskId -or $TaskInfo.status -eq "FAILED" -or $TaskInfo.status -eq "CANCELED") {
    $Body = [ordered]@{
        rig_task_id = $RigTaskId
        action_ids = @($Actions | ForEach-Object { $_.id })
        post_process = [ordered]@{ operation_type = "change_fps"; fps = $AnimationFps }
    }
    $Task = Invoke-Meshy -Method "POST" -Path "/animations" -Body $Body
    $TaskInfo = @{
        taskId = $Task.id
        status = $Task.status
        rigTaskId = $RigTaskId
        actionIds = @($Actions | ForEach-Object { $_.id })
        animationGlb = ""
        animationFbx = ""
        animationFpsFbx = ""
        error = ""
    }
    Save-State
    Write-Host "Submitted animation task $($Task.id) ($($Task.status))"
}

if ($TaskInfo.status -ne "SUCCEEDED" -or -not (Test-Path $GlbPath)) {
    $T = Wait-Task -TaskId $TaskInfo.taskId
    $TaskInfo.status = $T.status
    $Out = $T.output
    $TaskInfo.animationGlb = $GlbPath
    $TaskInfo.animationFbx = $FbxPath
    $TaskInfo.animationFpsFbx = $FpsFbxPath
    if (-not (Save-Url $Out.animation_glb_url $GlbPath)) { throw "Animation produced no GLB (fields: $($Out.PSObject.Properties.Name -join ', '))" }
    Save-Url $Out.animation_fbx_url $FbxPath | Out-Null
    Save-Url $Out.processed_animation_fps_fbx_url $FpsFbxPath | Out-Null
    Save-State
    Write-Host "Animation files: $GlbPath, $FbxPath, $FpsFbxPath"
}

Write-Host "Animation task: $($TaskInfo.status) $($TaskInfo.taskId)"
exit 0
