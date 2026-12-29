param(
    [ValidateSet("Development", "DebugGame", "Shipping")]
    [string]$Configuration = "Development"
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$EngineRoot = "C:\Program Files\Epic Games\UE_5.8"
$UBT = Join-Path $EngineRoot "Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"

if (-not (Test-Path $UBT)) {
    Write-Error "UnrealBuildTool not found: $UBT"
}
if (-not (Test-Path $Project)) {
    Write-Error "Project file not found: $Project"
}

Write-Host "Building AetherwakeEmpiresEditor Win64 $Configuration"
& $UBT AetherwakeEmpiresEditor Win64 $Configuration -project="$Project" -waitmutex -NoHotReload -NoHotReloadFromIDE -CompilerArguments=/wd4459
exit $LASTEXITCODE
