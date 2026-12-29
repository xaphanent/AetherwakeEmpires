# Generates art assets listed in Scripts/asset_manifest.json with the Meshy API (v2).
# The task id and status of every asset are kept in Saved/AssetGen/state.json, so a rerun
# resumes and never pays twice for the same asset.
#
# API key: the MESHY_API_KEY environment variable, or Saved/AssetGen/meshy.key.
#
# Examples:
#   .\Scripts\generate_assets.ps1 -Validate
#   .\Scripts\generate_assets.ps1 -List
#   .\Scripts\generate_assets.ps1 -Balance
#   .\Scripts\generate_assets.ps1 -Plan
#   .\Scripts\generate_assets.ps1 -Category marine_armor
#   .\Scripts\generate_assets.ps1 -Id marine_armor_light
#   .\Scripts\generate_assets.ps1 -Category cover -MeshOnly
param(
    [string]$Category = "",
    [string]$Id = "",
    [switch]$Validate,
    [switch]$List,
    [switch]$Balance,
    [switch]$Plan,
    [switch]$MeshOnly,
    [int]$PollSeconds = 5,
    [int]$TimeoutMinutes = 45
)
$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$OutRoot = Join-Path $ProjectRoot "Saved\AssetGen"
$StatePath = Join-Path $OutRoot "state.json"
$KeyPath = Join-Path $OutRoot "meshy.key"
$ManifestPath = Join-Path $PSScriptRoot "asset_manifest.json"
$ApiBase = "https://api.meshy.ai/openapi/v2"

New-Item -ItemType Directory -Force -Path $OutRoot | Out-Null

try {
    $Manifest = Get-Content -Raw $ManifestPath | ConvertFrom-Json
}
catch {
    Write-Host "Manifest validation FAILED: cannot read JSON from $ManifestPath`: $($_.Exception.Message)"
    exit 1
}
$Defaults = $Manifest.defaults

function Test-AssetManifest {
    $Errors = New-Object System.Collections.Generic.List[string]
    if (-not $Manifest -or $Manifest -isnot [psobject]) {
        $Errors.Add("manifest root must be a JSON object")
        return $Errors
    }
    $TopNames = @($Manifest.PSObject.Properties.Name)
    if ($TopNames -notcontains "defaults") { $Errors.Add("missing defaults") }
    if ($TopNames -notcontains "categories") { $Errors.Add("missing categories") }
    if ($TopNames -notcontains "assets") { $Errors.Add("missing assets") }

    $CategoryNames = @()
    if ($Defaults) {
        foreach ($Name in @("ai_model", "target_formats", "origin_at", "credits")) {
            if (@($Defaults.PSObject.Properties.Name) -notcontains $Name -or $null -eq $Defaults.$Name -or "$($Defaults.$Name)" -eq "") {
                $Errors.Add("defaults.$Name is missing or empty")
            }
        }
        if ($Defaults.target_formats -and @($Defaults.target_formats).Count -eq 0) {
            $Errors.Add("defaults.target_formats must not be empty")
        }
        if ($null -ne $Defaults.credits) {
            $CreditValue = 0
            if (-not [int]::TryParse("$($Defaults.credits)", [ref]$CreditValue) -or $CreditValue -le 0) {
                $Errors.Add("defaults.credits must be a positive integer")
            }
        }
        if ($Defaults.should_texture -eq $true) {
            foreach ($Name in @("texture_model", "texture_resolution")) {
                if (@($Defaults.PSObject.Properties.Name) -notcontains $Name -or $null -eq $Defaults.$Name -or "$($Defaults.$Name)" -eq "") {
                    $Errors.Add("defaults.$Name is required when should_texture is true")
                }
            }
        }
    }

    if ($Manifest.categories) {
        $CategoryNames = @($Manifest.categories.PSObject.Properties.Name)
        if ($CategoryNames.Count -eq 0) { $Errors.Add("categories must not be empty") }
        foreach ($C in $Manifest.categories.PSObject.Properties) {
            if (-not $C.Value -or "$($C.Value)".Trim() -eq "") {
                $Errors.Add("categories.$($C.Name) must have a description")
            }
        }
    }

    $Assets = @($Manifest.assets)
    if ($Assets.Count -eq 0) { $Errors.Add("assets must not be empty") }
    $SeenIds = @{}
    $CategoryCounts = @{}
    $Index = 0
    foreach ($A in $Assets) {
        $Index++
        $AssetId = if ($A.id) { "$($A.id)" } else { "" }
        $Label = if ($AssetId) { $AssetId } else { "asset #$Index" }
        if (-not $AssetId) {
            $Errors.Add("$Label has no id")
        }
        elseif ($SeenIds.ContainsKey($AssetId)) {
            $Errors.Add("duplicate asset id '$AssetId'")
        }
        else {
            $SeenIds[$AssetId] = $true
        }
        $AssetCategory = if ($A.category) { "$($A.category)" } else { "" }
        if (-not $AssetCategory) {
            $Errors.Add("$Label has no category")
        }
        elseif ($CategoryNames -notcontains $AssetCategory) {
            $Errors.Add("$Label uses unknown category '$AssetCategory'")
        }
        else {
            $CategoryCounts[$AssetCategory] = 1 + [int]$CategoryCounts[$AssetCategory]
        }
        if (-not $A.prompt -or "$($A.prompt)".Trim() -eq "") {
            $Errors.Add("$Label has no prompt")
        }
        if (@($A.PSObject.Properties.Name) -contains "pose_mode" -and $null -ne $A.pose_mode -and "$($A.pose_mode)".Trim() -eq "") {
            $Errors.Add("$Label has an empty pose_mode")
        }
    }
    foreach ($C in $CategoryNames) {
        if ([int]$CategoryCounts[$C] -eq 0) {
            $Errors.Add("category '$C' has no assets")
        }
    }
    return $Errors
}

$ManifestErrors = @(Test-AssetManifest)
if ($ManifestErrors.Count -gt 0) {
    Write-Host "Manifest validation FAILED: $($ManifestErrors.Count) error(s) in $ManifestPath"
    foreach ($E in $ManifestErrors) { Write-Host "  - $E" }
    exit 1
}
if ($Validate) {
    Write-Host "Manifest validation PASS: $(@($Manifest.assets).Count) assets in $(@($Manifest.categories.PSObject.Properties.Name).Count) categories"
    exit 0
}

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
        $Resp = $_.Exception.Response
        if ($Resp) {
            $Code = [int]$Resp.StatusCode
            $Detail = ""
            try {
                $Reader = New-Object System.IO.StreamReader($Resp.GetResponseStream())
                $Detail = $Reader.ReadToEnd()
            }
            catch {}
            throw "Meshy $Method $Path failed with HTTP $Code`: $Detail"
        }
        throw
    }
}

function Get-Balance {
    $B = Invoke-Meshy -Method "GET" -Path "/balance"
    return $B
}

if ($Balance) {
    $ApiKey = Get-ApiKey
    $B = Get-Balance
    Write-Host "Meshy balance: $($B.balance) credits (monthly $($B.monthly_credits), permanent $($B.permanent_credits))"
    exit 0
}

$Selected = @()
foreach ($A in $Manifest.assets) {
    if ($Category -and $A.category -ne $Category) { continue }
    if ($Id -and $A.id -ne $Id) { continue }
    $Selected += $A
}
if ($Selected.Count -eq 0) {
    Write-Host "No assets match the filter. Use -List to see the manifest."
    exit 1
}

if ($List) {
    Write-Host "Manifest validation PASS: $($Manifest.assets.Count) assets, $($Manifest.categories.PSObject.Properties.Name.Count) categories"
    Write-Host "Manifest: $($Manifest.assets.Count) assets in $($Manifest.categories.PSObject.Properties.Name.Count) categories"
    foreach ($C in $Manifest.categories.PSObject.Properties) {
        $Names = @($Manifest.assets | Where-Object { $_.category -eq $C.Name } | ForEach-Object { $_.id })
        Write-Host ("{0,-16} {1} ({2})" -f $C.Name, $C.Value, $Names.Count)
        foreach ($N in $Names) { Write-Host "    $N" }
    }
    exit 0
}

$CostEach = if ($MeshOnly) { 20 } else { [int]$Defaults.credits }

# Load saved task state.
$State = @{}
if (Test-Path $StatePath) {
    $Raw = Get-Content -Raw $StatePath | ConvertFrom-Json
    if ($Raw.assets) {
        foreach ($P in $Raw.assets.PSObject.Properties) { $State[$P.Name] = $P.Value }
    }
}
function Save-State {
    $Obj = [ordered]@{ updated = (Get-Date).ToString("s"); assets = $State }
    [System.IO.File]::WriteAllText($StatePath, ($Obj | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding($false)))
}

function Test-Succeeded($R) {
    return $R -and ($R.status -eq "SUCCEEDED")
}

$ToSubmit = @()
$NeedDownload = @()
foreach ($A in $Selected) {
    $R = $State[$A.id]
    if (-not $R) { $ToSubmit += $A; continue }
    if ($R.status -eq "SUCCEEDED") {
        if (-not $R.downloaded) { $NeedDownload += $A }
        continue
    }
    if ($R.status -eq "FAILED" -or $R.status -eq "CANCELED") { $ToSubmit += $A; continue }
}

$ApiKey = Get-ApiKey
$NeededCredits = $ToSubmit.Count * $CostEach
$BalanceNow = (Get-Balance).balance

if ($Plan) {
    Write-Host "Plan: $($Selected.Count) selected, $($ToSubmit.Count) to submit, $($NeedDownload.Count) to download"
    Write-Host "Cost: $($ToSubmit.Count) x $CostEach = $NeededCredits credits; balance $BalanceNow credits"
    foreach ($A in $Selected) {
        $R = $State[$A.id]
        $Act = if (-not $R) { "submit" } elseif (Test-Succeeded $R) { if ($R.downloaded) { "done" } else { "download" } } elseif ($R.status -eq "FAILED" -or $R.status -eq "CANCELED") { "resubmit" } else { "wait ($($R.status))" }
        Write-Host ("  {0,-24} {1}" -f $A.id, $Act)
    }
    if ($NeededCredits -gt $BalanceNow) { Write-Host "NOT ENOUGH CREDITS: add $($NeededCredits - $BalanceNow) credits before submitting." }
    exit 0
}

if ($ToSubmit.Count -gt 0 -and $BalanceNow -lt $NeededCredits) {
    Write-Host "Not enough Meshy credits: need $NeededCredits for $($ToSubmit.Count) task(s), balance is $BalanceNow. Nothing was submitted."
    exit 2
}

# Submit new tasks.
foreach ($A in $ToSubmit) {
    $Body = [ordered]@{
        prompt = $A.prompt
        ai_model = $Defaults.ai_model
        should_texture = (-not $MeshOnly)
        target_formats = @($Defaults.target_formats)
        origin_at = $Defaults.origin_at
    }
    if (-not $MeshOnly) {
        $Body.texture_model = $Defaults.texture_model
        $Body.texture_resolution = $Defaults.texture_resolution
    }
    if ($A.PSObject.Properties.Name -contains "pose_mode" -and $A.pose_mode) { $Body.pose_mode = $A.pose_mode }
    $Task = Invoke-Meshy -Method "POST" -Path "/text-to-3d" -Body $Body
    $State[$A.id] = [ordered]@{
        id = $A.id
        category = $A.category
        taskId = $Task.id
        status = $Task.status
        progress = 0
        submittedAt = (Get-Date).ToString("s")
        glb = ""
        fbx = ""
        thumbnail = ""
        downloaded = $false
        error = ""
    }
    Save-State
    Write-Host "Submitted $($A.id) -> task $($Task.id) ($($Task.status))"
}

function Save-Url {
    param([string]$Url, [string]$Path)
    if (-not $Url) { return $false }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    Invoke-WebRequest -Uri $Url -OutFile $Path -UseBasicParsing | Out-Null
    return (Test-Path $Path)
}

function Get-Pending {
    $Pending = @()
    foreach ($A in $Selected) {
        $R = $State[$A.id]
        if ($R -and $R.taskId -and $R.status -ne "SUCCEEDED" -and $R.status -ne "FAILED" -and $R.status -ne "CANCELED") { $Pending += $A }
    }
    return $Pending
}

# Poll running tasks and download results.
$Deadline = (Get-Date).AddMinutes($TimeoutMinutes)
while ($true) {
    $Pending = @(Get-Pending)
    if ($Pending.Count -eq 0) { break }
    foreach ($A in $Pending) {
        $R = $State[$A.id]
        $T = Invoke-Meshy -Method "GET" -Path "/tasks/$($R.taskId)"
        $R.status = $T.status
        $R.progress = $T.progress
        if ($T.status -eq "SUCCEEDED") {
            $Dir = Join-Path $OutRoot $A.category
            $Urls = $T.output.model_urls
            if ($Urls.glb) {
                $Path = Join-Path $Dir "$($A.id).glb"
                if (Save-Url $Urls.glb $Path) { $R.glb = $Path }
            }
            if ($Urls.fbx) {
                $Path = Join-Path $Dir "$($A.id).fbx"
                if (Save-Url $Urls.fbx $Path) { $R.fbx = $Path }
            }
            if ($T.output.thumbnail_url) {
                $Path = Join-Path $Dir "$($A.id).png"
                if (Save-Url $T.output.thumbnail_url $Path) { $R.thumbnail = $Path }
            }
            $R.downloaded = [bool]($R.glb -or $R.fbx)
            $R.error = ""
            Write-Host "Done $($A.id): $(if ($R.glb) { Split-Path -Leaf $R.glb } else { 'no glb' }), $(if ($R.fbx) { Split-Path -Leaf $R.fbx } else { 'no fbx' })"
        }
        elseif ($T.status -eq "FAILED" -or $T.status -eq "CANCELED") {
            $R.error = if ($T.task_error) { "$($T.task_error.code): $($T.task_error.message)" } else { $T.status }
            Write-Host "Failed $($A.id): $($R.error)"
        }
        else {
            Write-Host "Waiting $($A.id): $($T.status) $($T.progress)%"
        }
        Save-State
    }
    if ((Get-Date) -gt $Deadline) {
        Write-Host "Timed out after $TimeoutMinutes minutes; task ids are saved in $StatePath, rerun later to continue."
        break
    }
    $Still = @(Get-Pending)
    if ($Still.Count -gt 0) { Start-Sleep -Seconds $PollSeconds }
}

Write-Host ""
Write-Host "=== asset generation summary ==="
$Ok = 0
foreach ($A in $Selected) {
    $R = $State[$A.id]
    if (-not $R) { Write-Host ("{0,-24} not started" -f $A.id); continue }
    $File = if ($R.glb) { Split-Path -Leaf $R.glb } elseif ($R.error) { $R.error } else { "no file" }
    Write-Host ("{0,-24} {1,-10} {2}" -f $A.id, $R.status, $File)
    if ($R.status -eq "SUCCEEDED") { $Ok++ }
}
Write-Host "$Ok of $($Selected.Count) selected assets finished."
if ($Ok -lt $Selected.Count) { exit 1 }
