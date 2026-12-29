# Builds rigged Medium and Heavy Marine armor meshes with the Meshy API (v2).
# Each armor model is remeshed to 120,000 triangles, then rigged with the
# ue5_mannequin skeleton at 1.85 m so it can share the Marine skeleton and vault clip.
# Task ids and status are saved in Saved/AssetGen/marine_armor_rigs/<armor>_state.json,
# so a rerun resumes and never pays twice for the same step.
#
# API key: the MESHY_API_KEY environment variable, or Saved/AssetGen/meshy.key.
#
# Examples:
#   .\Scripts\generate_marine_armor_rigs.ps1 -Plan
#   .\Scripts\generate_marine_armor_rigs.ps1
#   .\Scripts\generate_marine_armor_rigs.ps1 -ArmorId marine_armor_medium
param(
    [string[]]$ArmorId = @("marine_armor_medium", "marine_armor_heavy"),
    [switch]$Plan,
    [switch]$ForceRig,
    [switch]$Status,
    [int]$PollSeconds = 5,
    [int]$TimeoutMinutes = 30
)
$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutRoot = Join-Path $ProjectRoot "Saved\AssetGen\marine_armor_rigs"
$AssetStatePath = Join-Path $ProjectRoot "Saved\AssetGen\state.json"
$KeyPath = Join-Path $ProjectRoot "Saved\AssetGen\meshy.key"
$ApiBase = "https://api.meshy.ai/openapi/v2"

$SkeletonTemplate = "ue5_mannequin"
$HeightMeters = 1.85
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
    param([string]$StatePath, [System.Collections.Specialized.OrderedDictionary]$Steps)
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
            throw "$Label timed out after $TimeoutMinutes minutes; task $TaskId is saved in state"
        }
        Start-Sleep -Seconds $PollSeconds
    }
}

$AssetState = Get-Content -Raw $AssetStatePath | ConvertFrom-Json
$ApiKey = $null

foreach ($Id in $ArmorId) {
    if ($Id -notin @("marine_armor_medium", "marine_armor_heavy")) {
        throw "Unsupported armor id '$Id'; expected marine_armor_medium or marine_armor_heavy."
    }
    $SourceTaskId = $AssetState.assets.$Id.taskId
    if (-not $SourceTaskId) { throw "No Meshy task id for $Id in $AssetStatePath" }
    $StatePath = Join-Path $OutRoot ($Id + "_state.json")

    $Steps = [ordered]@{}
    if (Test-Path $StatePath) {
        $Raw = Get-Content -Raw $StatePath | ConvertFrom-Json
        if ($Raw.steps) {
            foreach ($P in $Raw.steps.PSObject.Properties) { $Steps[$P.Name] = $P.Value }
        }
    }

    # A rig made before finger bones existed must be rebuilt. The remesh task is reused.
    if ($Steps["rig"] -and ($Steps["rig"].includeFingers -ne $true -or $ForceRig)) {
        Write-Host "Existing rig for $Id has no finger-bone flag (or -ForceRig); rebuilding rig."
        $Steps.Remove("rig")
    }

    if ($Status) {
        Write-Host "=== $Id ($SourceTaskId) ==="
        foreach ($Name in @("remesh", "rig")) {
            $S = $Steps[$Name]
            if ($S) {
                Write-Host ("{0}: task={1} status={2} rig={3}" -f $Name, $S.taskId, $S.status, $S.riggedGlb)
            }
            else {
                Write-Host "${Name}: not started"
            }
        }
        continue
    }

    if ($Plan) {
        Write-Host "Plan for ${Id}: remesh ($SourceTaskId) to $TargetPolycount triangles (5 credits), rig with $SkeletonTemplate + finger bones at $HeightMeters m (5 credits)"
        Write-Host "Output folder: $OutRoot"
        continue
    }

    if (-not $ApiKey) {
        $ApiKey = Get-ApiKey
        $Balance = (Invoke-Meshy -Method "GET" -Path "/balance").balance
        Write-Host "Meshy balance: $Balance credits"
    }

    # Step 1: remesh the armor model so Meshy can rig it.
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
        Save-State $StatePath $Steps
        Write-Host "Submitted remesh task $($Task.id) for $Id ($($Task.status))"
    }
    if ($Remesh.status -ne "SUCCEEDED" -or -not (Test-Path $Remesh.remeshedGlb)) {
        $T = Wait-Task -TaskId $Remesh.taskId -Label "$Id remesh"
        $Remesh.status = $T.status
        $Remesh.remeshedGlb = Join-Path $OutRoot ($Id + "_remesh" + $TargetPolycount + ".glb")
        if (-not (Save-Url $T.output.model_urls.glb $Remesh.remeshedGlb)) { throw "$Id remesh produced no GLB" }
        Save-State $StatePath $Steps
        Write-Host "Remesh file: $($Remesh.remeshedGlb)"
    }

    # Step 2: rig the remeshed armor with the shared ue5_mannequin skeleton.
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
        Save-State $StatePath $Steps
        Write-Host "Submitted rig task $($Task.id) for $Id ($($Task.status))"
    }
    if ($Rig.status -ne "SUCCEEDED" -or -not (Test-Path $Rig.riggedGlb)) {
        $T = Wait-Task -TaskId $Rig.taskId -Label "$Id rig"
        $Rig.status = $T.status
        $Out = $T.output
        $Rig.riggedGlb = Join-Path $OutRoot ($Id + "_rigged_" + $SkeletonTemplate + ".glb")
        $Rig.riggedFbx = Join-Path $OutRoot ($Id + "_rigged_" + $SkeletonTemplate + ".fbx")
        if (-not (Save-Url $Out.rigged_character_glb_url $Rig.riggedGlb)) { throw "$Id rig produced no GLB" }
        Save-Url $Out.rigged_character_fbx_url $Rig.riggedFbx | Out-Null
        Save-State $StatePath $Steps
        Write-Host "Rig files: $($Rig.riggedGlb), $($Rig.riggedFbx)"
    }
}
exit 0
