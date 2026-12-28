# Armor visual capture for the Light, Medium, and Heavy Marine presets.
# Runs the game windowed on L_CoverTest once per preset and saves:
#   Saved/Armor_<Tag>_Front.png, Armor_<Tag>_Side.png
#   Saved/Armor_<Tag>_VaultStart.png, _VaultEarly.png, _VaultMid.png, _VaultLate.png,
#   _VaultLanding.png, _VaultIdle.png
# and Saved/ArmorCapture_<Tag>Report.txt. Tag is <Tier> for the default palette, or
# <Tier>_<Palette> when -Palette is set. Use -Tiers to limit the presets, for example
# -Palette EmberGuard -Tiers Medium,Heavy. Add -Headless to run the same checks and
# vault phases with no window and no screenshot requests, for example
# -Headless -Tiers Heavy.
param(
    [string]$Palette = "",
    [string]$Tiers = "Light,Medium,Heavy",
    [switch]$Headless
)
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$Cmd = "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = Join-Path $ProjectRoot "AetherwakeEmpires.uproject"
$Map = "/Game/Maps/L_CoverTest"
$Presets = @(
    @{ Id = "light_recon"; Tier = "Light" },
    @{ Id = "line_marine"; Tier = "Medium" },
    @{ Id = "siege_breaker"; Tier = "Heavy" }
)
$WantedTiers = @($Tiers.Split(',') | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne "" })
$Shots = @("Front", "Side", "VaultStart", "VaultEarly", "VaultMid", "VaultLate", "VaultLanding", "VaultIdle")

foreach ($Preset in $Presets) {
    $Tier = $Preset.Tier
    if ($WantedTiers -notcontains $Tier) { continue }
    $Tag = if ($Palette) { "${Tier}_${Palette}" } else { $Tier }
    $Log = Join-Path $ProjectRoot "Saved\Logs\ArmorCapture_$Tag.log"
    $Report = Join-Path $ProjectRoot "Saved\ArmorCapture_${Tag}Report.txt"
    Remove-Item $Report -ErrorAction SilentlyContinue
    if (-not $Headless) {
        foreach ($Shot in $Shots) {
            Remove-Item (Join-Path $ProjectRoot "Saved\Armor_${Tag}_${Shot}.png") -ErrorAction SilentlyContinue
        }
    }

    Write-Host "=== Armor capture: $Tag ($($Preset.Id)) $(if ($Headless) { '[headless]' } else { '[windowed screenshots]' }) ==="
    $RenderArgs = if ($Headless) { @("-nullrhi") } else { @("-windowed", "-ResX=1280", "-ResY=720") }
    $CaptureArgs = @(
        "`"$Project`"", $Map, "-game"
    ) + $RenderArgs + @(
        "-SRArmorCapture", "-SRLoadoutPreset=$($Preset.Id)"
    )
    if ($Palette) { $CaptureArgs += "-SRArmorPalette=$Palette" }
    if ($Headless) { $CaptureArgs += "-SRArmorHeadless" }
    $CaptureArgs += @("-log", "-abslog=`"$Log`"")
    & $Cmd @CaptureArgs
    $Exit = $LASTEXITCODE
    Write-Host "run exit: $Exit"
    if (Test-Path $Report) {
        Get-Content $Report
    } else {
        Write-Host "no report written for $Tag"
    }
    if ($Headless) {
        Write-Host "headless mode: screenshots skipped"
    } else {
        foreach ($Shot in $Shots) {
            $File = Join-Path $ProjectRoot "Saved\Armor_${Tag}_${Shot}.png"
            if (Test-Path $File) { Write-Host "frame saved: $File" } else { Write-Host "frame missing: $File" }
        }
    }
    Write-Host ""
}
