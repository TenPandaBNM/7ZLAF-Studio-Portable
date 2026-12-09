#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$ROOT/../.." && pwd)"
BUILD_DIR_NATIVE="${ZLAF_BUILD_DIR:-$REPO_ROOT/build}"
OUTPUT="${ZLAF_APPIMAGE_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.6.1-beta1-cpp-x86_64.AppImage}"
APPIMAGETOOL="${APPIMAGETOOL:-appimagetool}"

if [[ "$(uname -m)" != x86_64 ]]; then
  echo "This AppImage build requires x86_64 Linux." >&2
  exit 1
fi
if ! command -v "$APPIMAGETOOL" >/dev/null 2>&1; then
  echo "appimagetool not found; set APPIMAGETOOL to its executable path." >&2
  exit 1
fi

if [[ ! -x "$BUILD_DIR_NATIVE/7zlaf-studio" || ! -x "$BUILD_DIR_NATIVE/7zlaf-cli" ]]; then
  python3 "$REPO_ROOT/scripts/build.py" --build-dir "$BUILD_DIR_NATIVE" --test
fi

HWINFO_LIC_DIR="$REPO_ROOT/third_party/hwinfo/prebuilt/licenses"
THIRD_PARTY_LIC_DIR="$REPO_ROOT/third_party/licenses"
for file in \
  "$BUILD_DIR_NATIVE/7zlaf-studio" \
  "$BUILD_DIR_NATIVE/7zlaf-cli" \
  "$REPO_ROOT/assets/7zlaf-studio-icon.png" \
  "$REPO_ROOT/assets/full-changelog.html" \
  "$REPO_ROOT/assets/default-album-art.png" \
  "$REPO_ROOT/NOTICE" \
  "$THIRD_PARTY_LIC_DIR/liblzma-COPYING.0BSD.txt" \
  "$THIRD_PARTY_LIC_DIR/LGPL-3.0.txt" \
  "$THIRD_PARTY_LIC_DIR/GPL-3.0.txt" \
  "$THIRD_PARTY_LIC_DIR/Qt6-LGPL-NOTICE.txt" \
  "$HWINFO_LIC_DIR/lfreist-hwinfo-MIT.txt" \
  "$HWINFO_LIC_DIR/PCI-IDS-LICENSE.txt" \
  "$HWINFO_LIC_DIR/pci.ids-source.txt"; do
  if [[ ! -f "$file" ]]; then
    echo "Missing required AppImage input or license notice: $file" >&2
    exit 1
  fi
done

mkdir -p "$(dirname "$OUTPUT")"
STAGE="$(mktemp -d "${TMPDIR:-/tmp}/zlaf-appimage.XXXXXXXX")"
trap 'rm -rf -- "$STAGE"' EXIT
APPDIR="$STAGE/7ZLAF.AppDir"
mkdir -p \
  "$APPDIR/usr/bin" \
  "$APPDIR/usr/share/zlaf-studio" \
  "$APPDIR/usr/share/applications" \
  "$APPDIR/usr/share/mime/packages" \
  "$APPDIR/usr/share/icons/hicolor/512x512/apps" \
  "$APPDIR/usr/share/licenses/7zlaf-studio"

install -Dm755 "$BUILD_DIR_NATIVE/7zlaf-studio" "$APPDIR/usr/bin/7zlaf-studio"
install -Dm755 "$BUILD_DIR_NATIVE/7zlaf-cli" "$APPDIR/usr/bin/7zlaf-cli"
install -Dm644 "$REPO_ROOT/assets/full-changelog.html" "$APPDIR/usr/share/zlaf-studio/full-changelog.html"
install -Dm644 "$REPO_ROOT/assets/default-album-art.png" "$APPDIR/usr/share/zlaf-studio/default-album-art.png"

install -Dm755 "$ROOT/appimage/AppRun" "$APPDIR/AppRun"
install -Dm644 "$ROOT/appimage/7zlaf-studio-preview.desktop" "$APPDIR/7zlaf-studio.desktop"
install -Dm644 "$ROOT/appimage/7zlaf-studio-preview.desktop" "$APPDIR/usr/share/applications/7zlaf-studio.desktop"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.xml" "$APPDIR/usr/share/mime/packages/com.github.TenPandaBNM.ZLAFStudio.xml"
sed -i 's/\r$//' "$APPDIR/AppRun" "$APPDIR/7zlaf-studio.desktop" "$APPDIR/usr/share/applications/7zlaf-studio.desktop"
install -Dm644 "$REPO_ROOT/assets/7zlaf-studio-icon.png" "$APPDIR/7zlaf-studio.png"
install -Dm644 "$REPO_ROOT/assets/7zlaf-studio-icon.png" "$APPDIR/usr/share/icons/hicolor/512x512/apps/7zlaf-studio.png"

install -Dm644 "$REPO_ROOT/NOTICE" "$APPDIR/usr/share/licenses/7zlaf-studio/NOTICE.txt"
for lic in liblzma-COPYING.0BSD.txt LGPL-3.0.txt GPL-3.0.txt Qt6-LGPL-NOTICE.txt; do
  install -Dm644 "$THIRD_PARTY_LIC_DIR/$lic" "$APPDIR/usr/share/licenses/7zlaf-studio/$lic"
done
for lic in lfreist-hwinfo-MIT.txt PCI-IDS-LICENSE.txt pci.ids-source.txt; do
  install -Dm644 "$HWINFO_LIC_DIR/$lic" "$APPDIR/usr/share/licenses/7zlaf-studio/$lic"
done

# Ensure no X11/XWayland or GPL-only QtVirtualKeyboard modules are bundled if optional Qt runtime staging was provided
if [[ -n "${ZLAF_QT_RUNTIME_DIR:-}" && -d "${ZLAF_QT_RUNTIME_DIR}" ]]; then
  mkdir -p "$APPDIR/usr/lib" "$APPDIR/usr/plugins"
  cp -a "$ZLAF_QT_RUNTIME_DIR"/lib/libQt6*.so* "$APPDIR/usr/lib/" 2>/dev/null || true
  cp -a "$ZLAF_QT_RUNTIME_DIR"/plugins/* "$APPDIR/usr/plugins/" 2>/dev/null || true
  rm -f "$APPDIR"/usr/lib/*VirtualKeyboard* "$APPDIR"/usr/plugins/platforms/libqxcb.so
  rm -rf "$APPDIR"/usr/plugins/platforminputcontexts/*qtvirtualkeyboard*
fi

ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" "$APPDIR" "$OUTPUT"
printf 'Built: %s\n' "$OUTPUT"
