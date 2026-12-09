#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$ROOT/../.." && pwd)"
BUILD_DIR_NATIVE="${ZLAF_BUILD_DIR:-$REPO_ROOT/build}"
BUILD_ROOT="${ZLAF_BUILD_ROOT:-$HOME/.cache/7zlaf-flatpak}"
APP_ID="com.github.TenPandaBNM.ZLAFStudio"
BRANCH="stable"

for tool in flatpak flatpak-builder python3 cmake ninja; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "Missing required tool: $tool" >&2
    exit 1
  fi
done

ICON_PNG="$REPO_ROOT/assets/7zlaf-studio-icon.png"
CHANGELOG_HTML="$REPO_ROOT/assets/full-changelog.html"
DEFAULT_ART_PNG="$REPO_ROOT/assets/default-album-art.png"
if [[ ! -f "$ICON_PNG" || ! -f "$CHANGELOG_HTML" || ! -f "$DEFAULT_ART_PNG" ]]; then
  echo "Required application assets are missing under $REPO_ROOT/assets." >&2
  exit 1
fi

if [[ ! -x "$BUILD_DIR_NATIVE/7zlaf-studio" || ! -x "$BUILD_DIR_NATIVE/7zlaf-cli" ]]; then
  python3 "$REPO_ROOT/scripts/build.py" --build-dir "$BUILD_DIR_NATIVE" --test
fi

HWINFO_LIC_DIR="$REPO_ROOT/third_party/hwinfo/prebuilt/licenses"
THIRD_PARTY_LIC_DIR="$REPO_ROOT/third_party/licenses"
for req in \
  "$REPO_ROOT/NOTICE" \
  "$THIRD_PARTY_LIC_DIR/liblzma-COPYING.0BSD.txt" \
  "$THIRD_PARTY_LIC_DIR/LGPL-3.0.txt" \
  "$THIRD_PARTY_LIC_DIR/GPL-3.0.txt" \
  "$THIRD_PARTY_LIC_DIR/Qt6-LGPL-NOTICE.txt" \
  "$HWINFO_LIC_DIR/lfreist-hwinfo-MIT.txt" \
  "$HWINFO_LIC_DIR/PCI-IDS-LICENSE.txt" \
  "$HWINFO_LIC_DIR/pci.ids-source.txt"; do
  if [[ ! -f "$req" ]]; then
    echo "Missing required license or attribution notice: $req" >&2
    exit 1
  fi
done

INPUT="$ROOT/build/linux-flatpak-input"
rm -rf "$INPUT"
mkdir -p "$INPUT/bin" "$INPUT/share" "$INPUT/licenses"

install -Dm755 "$BUILD_DIR_NATIVE/7zlaf-studio" "$INPUT/bin/7zlaf-studio"
install -Dm755 "$BUILD_DIR_NATIVE/7zlaf-cli" "$INPUT/bin/7zlaf-cli"
install -Dm644 "$CHANGELOG_HTML" "$INPUT/share/full-changelog.html"
install -Dm644 "$DEFAULT_ART_PNG" "$INPUT/share/default-album-art.png"
install -Dm755 "$ROOT/flatpak/zlaf-studio-launcher" "$INPUT/zlaf-studio-launcher"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.desktop" "$INPUT/com.github.TenPandaBNM.ZLAFStudio.desktop"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.xml" "$INPUT/com.github.TenPandaBNM.ZLAFStudio.xml"
sed -i 's/\r$//' "$INPUT/zlaf-studio-launcher" "$INPUT/com.github.TenPandaBNM.ZLAFStudio.desktop" "$INPUT/com.github.TenPandaBNM.ZLAFStudio.xml"
install -Dm644 "$ICON_PNG" "$INPUT/zlaf-studio-icon.png"

install -Dm644 "$REPO_ROOT/NOTICE" "$INPUT/licenses/NOTICE.txt"
for lic in liblzma-COPYING.0BSD.txt LGPL-3.0.txt GPL-3.0.txt Qt6-LGPL-NOTICE.txt; do
  install -Dm644 "$THIRD_PARTY_LIC_DIR/$lic" "$INPUT/licenses/$lic"
done
for lic in lfreist-hwinfo-MIT.txt PCI-IDS-LICENSE.txt pci.ids-source.txt; do
  install -Dm644 "$HWINFO_LIC_DIR/$lic" "$INPUT/licenses/$lic"
done

REPO="$BUILD_ROOT/ostree-repo"
FLATPAK_BUILD="$BUILD_ROOT/flatpak-build"
STATE_DIR="$BUILD_ROOT/flatpak-state"
mkdir -p "$BUILD_ROOT"
cd "$ROOT"
flatpak-builder --force-clean --default-branch="$BRANCH" --state-dir="$STATE_DIR" --repo="$REPO" "$FLATPAK_BUILD" "$ROOT/linux-flatpak.yaml"

OUTPUT="${ZLAF_FLATPAK_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.6.1-beta1-cpp-x86_64.flatpak}"
mkdir -p "$(dirname "$OUTPUT")"
flatpak build-bundle "$REPO" "$OUTPUT" "$APP_ID" "$BRANCH"
flatpak build-update-repo "$REPO"
printf 'Built: %s\n' "$OUTPUT"
