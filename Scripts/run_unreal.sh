#!/usr/bin/env bash
# Start Unreal from Git Bash without the message "The map specified on the commandline
# '.../resources/git/Game/Maps/L_Station' could not be found".
#
# Git Bash (MSYS) turns an argument that starts with "/" into a Windows path, so
# "/Game/Maps/L_Station" reaches Unreal as "<Git folder>/Game/Maps/L_Station". This script
# turns that rewrite off for the Unreal call, so the /Game/... map stays as typed.
#
# Usage:
#   Scripts/run_unreal.sh editor [/Game/Maps/Map] [extra Unreal arguments...]
#       Open the Unreal editor on the map.
#   Scripts/run_unreal.sh game [/Game/Maps/Map] [extra Unreal arguments...]
#       Play the map in a window (UnrealEditor.exe, -game).
#   Scripts/run_unreal.sh cmd [/Game/Maps/Map] [extra Unreal arguments...]
#       Run the map from the console (UnrealEditor-Cmd.exe, -game).
# The map defaults to /Game/Maps/L_Station, the project default map.
set -euo pipefail

Engine="C:/Program Files/Epic Games/UE_5.8/Engine/Binaries/Win64"
ProjectRoot="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -W)"
Project="$ProjectRoot/AetherwakeEmpires.uproject"
DefaultMap="/Game/Maps/L_Station"

# Restore a /Game/Maps/... path if Git Bash or another launcher already rewrote it
# into a Windows path under its own folder.
normalize_map() {
  local value="${1//\\//}"
  if [[ "$value" =~ (^|/)Game/Maps/(.+)$ ]]; then
    printf '/Game/Maps/%s' "${BASH_REMATCH[2]}"
  else
    printf '%s' "$1"
  fi
}

Mode="${1:-game}"
if [ $# -gt 0 ]; then
  shift
fi

Map="$DefaultMap"
if [ $# -gt 0 ]; then
  FirstArg="${1//\\//}"
  if [ "${FirstArg#/}" != "$FirstArg" ] || [[ "$FirstArg" == */Game/Maps/* ]]; then
    Map="$(normalize_map "$1")"
    shift
  fi
fi

# Stop Git Bash from rewriting /Game/... and other slash arguments.
export MSYS2_ARG_CONV_EXCL='*'
export MSYS_NO_PATHCONV=1

case "$Mode" in
  editor)
    exec "$Engine/UnrealEditor.exe" "$Project" "$Map" "$@"
    ;;
  game)
    exec "$Engine/UnrealEditor.exe" "$Project" "$Map" -game "$@"
    ;;
  cmd)
    exec "$Engine/UnrealEditor-Cmd.exe" "$Project" "$Map" -game "$@"
    ;;
  *)
    echo "Unknown mode '$Mode'. Use editor, game or cmd." >&2
    exit 2
    ;;
esac
