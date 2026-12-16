#!/usr/bin/env bash
# Native C11/C++23 desktop build entry point (delegates to scripts/build.py).
set -euo pipefail
cd "$(dirname "$0")"
exec python3 scripts/build.py "$@"
