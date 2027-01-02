$Mode = "editor"
$Map = "/Game/Maps/L_Station"
$PrintOnly = $false
$ExtraArgs = @()
$PositionalIndex = 0
$ParsingExtra = $false
$RawArgs = @()
foreach ($Arg in $args) {
    if ($Arg -is [System.Array]) {
        $RawArgs += @($Arg | ForEach-Object { [string]$_ })
    } else {
        $RawArgs += [string]$Arg
    }
}

# Parse directly so Unreal switches such as -ResX and -windowed work after -ExtraArgs.
for ($Index = 0; $Index -lt $RawArgs.Count; ++$Index) {
    $Arg = $RawArgs[$Index]
    if ($ParsingExtra) {
        $ExtraArgs += $Arg
        continue
    }
    $Lower = $Arg.ToLowerInvariant()
    if ($Lower -eq "-printonly") {
        $PrintOnly = $true
    }
    elseif ($Lower -eq "-extraargs") {
        $ParsingExtra = $true
    }
    elseif ($Lower -eq "-mode" -or $Lower -eq "-map") {
        if ($Index + 1 -ge $RawArgs.Count) {
            Write-Error "Missing value for $Arg."
            exit 2
        }
        ++$Index
        if ($Lower -eq "-mode") {
            $Mode = $RawArgs[$Index]
        } else {
            $Map = $RawArgs[$Index]
        }
    }
    elseif ($Arg.StartsWith("-") -or $PositionalIndex -ge 2) {
        $ParsingExtra = $true
        $ExtraArgs += $Arg
    }
    elseif ($PositionalIndex -eq 0) {
        $Mode = $Arg
        ++$PositionalIndex
    } else {
        $Map = $Arg
        ++$PositionalIndex
    }
}

if ($Mode -notin @("editor", "game", "cmd")) {
    Write-Error "Unknown mode '$Mode'. Use editor, game or cmd."
    exit 2
}
$Mode = $Mode.ToLowerInvariant()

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
