#!/usr/bin/env bash
# Build the native playback harness (7zlaf-cli with --headless-playback-test).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${ZLAF_BUILD_DIR:-$ROOT/build}"
PYTHON="${PYTHON:-python3}"

cd "$ROOT"
"$PYTHON" "$ROOT/scripts/build.py" --build-dir "$BUILD" --ui slint

CLI="$BUILD/7zlaf-cli"
if [[ ! -x "$CLI" ]]; then
  echo "Native 7zlaf-cli was not produced at $CLI" >&2
  exit 1
fi
echo "Native playback harness ready: $CLI"
echo "Run: python3 -m unittest discover -s tests/playback_harness -p 'test_playback.py' -v"
