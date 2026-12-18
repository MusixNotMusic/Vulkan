#!/usr/bin/env bash
# Git Bash / MSYS2 launcher for creating the Windows x64 release package.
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

script="$root/tools/package_release.ps1"
if command -v cygpath >/dev/null 2>&1; then
    script="$(cygpath -w "$script")"
fi

exec "$powershell" -NoProfile -ExecutionPolicy Bypass -File "$script" "$@"
