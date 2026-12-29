$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Script = Join-Path $ProjectRoot "Scripts\Python\build_customization_assets.py"

& $Cmd $Project -run=pythonscript -script="$Script" -unattended -nopause -nosplash -nullrhi -log
exit $LASTEXITCODE
