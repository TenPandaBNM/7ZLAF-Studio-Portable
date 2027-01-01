#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$ROOT/../.." && pwd)"
BUILD_ROOT="${ZLAF_BUILD_ROOT:-$HOME/.cache/7zlaf-flatpak}"
APP_ID="com.github.TenPandaBNM.ZLAFStudio"
BRANCH="stable"

for tool in flatpak flatpak-builder; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "Missing required tool: $tool" >&2
    exit 1
  fi
done

ICON_PNG="$REPO_ROOT/assets/7zlaf-studio-icon-512.png"
CHANGELOG_HTML="$REPO_ROOT/assets/full-changelog.html"
DEFAULT_ART_PNG="$REPO_ROOT/assets/default-album-art.png"
if [[ ! -f "$ICON_PNG" || ! -f "$CHANGELOG_HTML" || ! -f "$DEFAULT_ART_PNG" ]]; then
  echo "Required application assets are missing under $REPO_ROOT/assets." >&2
  exit 1
fi

THIRD_PARTY_LIC_DIR=$REPO_ROOT/third_party/licenses
PANDACO_LIC=$THIRD_PARTY_LIC_DIR/libbamboozmr-MIT.txt
for req in \
  "$ROOT/flatpak/zlaf-studio-launcher" \
  "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.desktop" \
  "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.appdata.xml" \
  "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.xml" \
  "$REPO_ROOT/LICENSE" \
  "$REPO_ROOT/NOTICE" \
  $PANDACO_LIC \
  "$THIRD_PARTY_LIC_DIR/lzma-sdk-26.07-PUBLIC-DOMAIN.txt" \
  "$THIRD_PARTY_LIC_DIR/Slint-Royalty-Free-2.0.txt" \
  "$THIRD_PARTY_LIC_DIR/SVGRepo-Orchid-MIT.txt" \
  "$THIRD_PARTY_LIC_DIR/lfreist-hwinfo-MIT.txt" \
  "$REPO_ROOT/third_party/hwinfo/PCI-IDS-LICENSE.txt"; do
  if [[ ! -f "$req" ]]; then
    echo "Missing required Flatpak input or license notice: $req" >&2
    exit 1
  fi
done

# Remove any legacy host-binary staging directory from pre-in-SDK builds
rm -rf "$ROOT/build/linux-flatpak-input"

REPO="$BUILD_ROOT/ostree-repo"
FLATPAK_BUILD="$BUILD_ROOT/flatpak-build"
STATE_DIR="$BUILD_ROOT/flatpak-state"
mkdir -p "$BUILD_ROOT"
cd "$ROOT"
FB_ARGS=(--force-clean --default-branch="$BRANCH" --state-dir="$STATE_DIR" --repo="$REPO" --jobs="${ZLAF_FLATPAK_JOBS:-2}")
if [[ "${ZLAF_FLATPAK_USER:-0}" == "1" ]]; then
  FB_ARGS+=(--user)
fi
if [[ "${ZLAF_FLATPAK_DISABLE_ROFILES:-0}" == "1" ]] || ! command -v rofiles-fuse >/dev/null 2>&1; then
  FB_ARGS+=(--disable-rofiles-fuse)
fi
flatpak-builder "${FB_ARGS[@]}" "$FLATPAK_BUILD" "$ROOT/linux-flatpak.yaml"

OUTPUT="${ZLAF_FLATPAK_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.7.0-b3-x86_64.flatpak}"
mkdir -p "$(dirname "$OUTPUT")"
flatpak build-bundle "$REPO" "$OUTPUT" "$APP_ID" "$BRANCH"
flatpak build-update-repo "$REPO"
printf 'Built: %s\n' "$OUTPUT"
