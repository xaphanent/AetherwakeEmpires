param(
    [string]$Map = "/Game/Maps/L_CoverTest"
)

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Editor = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"

# Git Bash rewrites /Game/Maps/... into its own Windows folder before PowerShell
# sees the argument. Restore the Unreal package path when that happens.
$MapPath = $Map -replace '\\', '/'
if ($MapPath -match '(?i)(?:^|/)Game/Maps/(.+)$') {
    $Map = "/Game/Maps/$($Matches[1])"
}

& $Editor $Project $Map -game -log
exit $LASTEXITCODE
