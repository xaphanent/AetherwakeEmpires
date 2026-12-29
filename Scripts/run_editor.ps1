param(
    [string]$Map = "/Game/Maps/L_CoverTest"
)

$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Editor = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"

& $Editor $Project $Map -game -log
exit $LASTEXITCODE
