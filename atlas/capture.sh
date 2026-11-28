#!/usr/bin/env bash
set -euo pipefail
umask 077
export PATH="$HOME/.local/share/mise/shims:$HOME/.local/bin:/opt/homebrew/bin:$PATH"
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Library/Developer/CommandLineTools}
exec python3 "$(dirname "$0")/capture.py" "$@"
