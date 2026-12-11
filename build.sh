#!/usr/bin/env bash
# CodeQL default-setup autobuild entry point (Android Gradle lives under android/).
set -euo pipefail
cd "$(dirname "$0")/android"
chmod +x ./gradlew
exec ./gradlew assembleDebug -x test --no-daemon