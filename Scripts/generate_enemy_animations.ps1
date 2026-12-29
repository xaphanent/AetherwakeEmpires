# Builds a shared enemy locomotion and combat animation set on the Meshy enemy rig.
# All enemy models are rigged with the ue5_mannequin template, so this one clip set
# plays on every Alien Robot and Space Pirate skeleton. State is saved in
# Saved/AssetGen/enemy_animations/state.json so a rerun resumes.
param(
    [string]$RigId = "alien_robot_trooper",
    [switch]$Status,
    [int]$PollSeconds = 8,
    [int]$TimeoutMinutes = 45
)
$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutRoot = Join-Path $ProjectRoot "Saved\AssetGen\enemy_animations"
$StatePath = Join-Path $OutRoot "state.json"
$RigStatePath = Join-Path $ProjectRoot "Saved\AssetGen\enemy_rigs\$($RigId)_state.json"
$KeyPath = Join-Path $ProjectRoot "Saved\AssetGen\meshy.key"
$ApiBase = "https://api.meshy.ai/openapi/v2"
$AnimationFps = 30
New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null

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

function Save-State {
    $Obj = [ordered]@{ updated = (Get-Date).ToString("s"); rigId = $RigId; actions = $Actions; task = $TaskInfo }
    [System.IO.File]::WriteAllText($StatePath, ($Obj | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))
}

function Save-Url {
    param([string]$Url, [string]$Path)
    if (-not $Url) { return $false }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing | Out-Null
    return (Test-Path $Path)
}

$TaskInfo = $null
if (Test-Path $StatePath) {
    $Raw = Get-Content -Raw $StatePath | ConvertFrom-Json
    if ($Raw.task) {
        $TaskInfo = @{
            taskId = $Raw.task.taskId
            status = $Raw.task.status
            rigTaskId = $Raw.task.rigTaskId
            animationGlb = $Raw.task.animationGlb
            animationFbx = $Raw.task.animationFbx
            error = $Raw.task.error
        }
    }
}

if ($Status) {
    if ($TaskInfo) { Write-Host "task=$($TaskInfo.taskId) status=$($TaskInfo.status) glb=$($TaskInfo.animationGlb)" }
    else { Write-Host "not started" }
    exit 0
}

if (-not (Test-Path $RigStatePath)) { throw "Missing enemy rig state $RigStatePath; run generate_enemy_rigs.ps1 first." }
$RigState = Get-Content -Raw $RigStatePath | ConvertFrom-Json
$RigTaskId = $RigState.rig.taskId
if (-not $RigTaskId -or $RigState.rig.status -ne "SUCCEEDED") { throw "Enemy rig $RigId is not ready in $RigStatePath" }

$GlbPath = Join-Path $OutRoot "enemy_animations.glb"
$FbxPath = Join-Path $OutRoot "enemy_animations.fbx"

if ($TaskInfo -and $TaskInfo.rigTaskId -ne $RigTaskId) {
    Write-Host "Enemy rig task changed ($($TaskInfo.rigTaskId) -> $RigTaskId); retargeting animation task."
    $TaskInfo = $null
}

if (-not $TaskInfo -or -not $TaskInfo.taskId -or $TaskInfo.status -eq "FAILED" -or $TaskInfo.status -eq "CANCELED") {
    $Body = [ordered]@{
        rig_task_id = $RigTaskId
        action_ids = @($Actions | ForEach-Object { $_.id })
        post_process = [ordered]@{ operation_type = "change_fps"; fps = $AnimationFps }
    }
    $Task = Invoke-Meshy -Method POST -Path "/animations" -Body $Body
    $TaskInfo = @{
        taskId = $Task.id; status = $Task.status; rigTaskId = $RigTaskId
        animationGlb = ""; animationFbx = ""; error = ""
    }
    Save-State
    Write-Host "Submitted enemy animation task $($Task.id) ($($Task.status))"
}

if ($TaskInfo.status -ne "SUCCEEDED" -or -not (Test-Path $GlbPath)) {
    $Deadline = (Get-Date).AddMinutes($TimeoutMinutes)
    while ($true) {
        $T = Invoke-Meshy -Method GET -Path "/tasks/$($TaskInfo.taskId)"
        $TaskInfo.status = $T.status
        if ($T.status -eq "SUCCEEDED") {
            if (-not (Save-Url $T.output.animation_glb_url $GlbPath)) { throw "Enemy animation produced no GLB" }
            Save-Url $T.output.animation_fbx_url $FbxPath | Out-Null
            $TaskInfo.animationGlb = $GlbPath
            $TaskInfo.animationFbx = $FbxPath
            Save-State
            break
        }
        if ($T.status -eq "FAILED" -or $T.status -eq "CANCELED") {
            $Detail = if ($T.task_error) { "$($T.task_error.code): $($T.task_error.message)" } else { $T.status }
            $TaskInfo.error = $Detail
            Save-State
            throw "Enemy animation $($T.status): $Detail"
        }
        Write-Host "Enemy animation $($T.status) $($T.progress)%"
        if ((Get-Date) -gt $Deadline) { throw "Enemy animation timed out; task $($TaskInfo.taskId) saved in $StatePath" }
        Start-Sleep -Seconds $PollSeconds
    }
}

Write-Host "Enemy animation task: $($TaskInfo.status) $($TaskInfo.taskId)"
Write-Host "Files: $GlbPath, $FbxPath"
exit 0
