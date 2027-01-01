param(
    [ValidateSet("editor", "game", "cmd")]
    [string]$Mode = "editor",
    [string]$Map = "/Game/Maps/L_Station",
    [switch]$PrintOnly,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ExtraArgs
)

$EngineRoot = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64"
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"

# Restore /Game/Maps/... when Git Bash or another launcher already rewrote it
# into a Windows path under the Git folder.
$MapPath = $Map -replace '\\', '/'
if ($MapPath -match '(?i)(?:^|/)Game/Maps/(.+)$') {
    $Map = "/Game/Maps/$($Matches[1])"
}

$Executable = switch ($Mode) {
    "editor" { Join-Path $EngineRoot "UnrealEditor.exe" }
    "game" { Join-Path $EngineRoot "UnrealEditor.exe" }
    "cmd" { Join-Path $EngineRoot "UnrealEditor-Cmd.exe" }
}

$LaunchArgs = @($Project, $Map)
if ($Mode -eq "game" -or $Mode -eq "cmd") {
    $LaunchArgs += "-game"
}
if ($ExtraArgs) {
    $LaunchArgs += $ExtraArgs
}

if ($PrintOnly) {
    Write-Output $Executable
    $LaunchArgs | ForEach-Object { Write-Output $_ }
    exit 0
}

& $Executable @LaunchArgs
exit $LASTEXITCODE
