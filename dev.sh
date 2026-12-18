#!/usr/bin/env bash
# Git Bash / MSYS2 launcher for the hot-reload development loop.
# Use: ./dev.sh [--project <id>] [app args...]
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if command -v powershell.exe >/dev/null 2>&1; then
    powershell=powershell.exe
elif command -v powershell >/dev/null 2>&1; then
    powershell=powershell
else
    echo "error: powershell.exe was not found. Run this from Git Bash on Windows." >&2
    exit 1
fi

# Translate the Git Bash-style project option to the PowerShell parameter.
ps_args=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        --project|-p)
            if [[ $# -lt 2 ]]; then
                echo "error: $1 expects a project id." >&2
                exit 1
            fi
            ps_args+=("-Project" "$2")
            shift 2
            ;;
        --project=*)
            ps_args+=("-Project" "${1#*=}")
            shift
            ;;
        *)
            ps_args+=("$1")
            shift
            ;;
    esac
done

script="$root/tools/dev.ps1"
if command -v cygpath >/dev/null 2>&1; then
    script="$(cygpath -w "$script")"
fi

exec "$powershell" -NoProfile -ExecutionPolicy Bypass -File "$script" "${ps_args[@]}"
