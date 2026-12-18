#!/usr/bin/env bash
# Git Bash / MSYS2 launcher: build and run once.
# Extra arguments are passed to the executable, e.g. ./run.sh --frames 180
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$root/build.sh" -Run "$@"
