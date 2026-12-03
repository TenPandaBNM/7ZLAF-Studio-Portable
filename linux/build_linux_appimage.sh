#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
INPUT="${ZLAF_APPIMAGE_INPUT:-$ROOT/build/linux-flatpak-input}"
OUTPUT="${ZLAF_APPIMAGE_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.6.0-rc1-x86_64.AppImage}"
APPIMAGETOOL="${APPIMAGETOOL:-appimagetool}"

if [[ "$(uname -m)" != x86_64 ]]; then
  echo "This AppImage build requires x86_64 Linux." >&2
  exit 1
fi
if ! command -v "$APPIMAGETOOL" >/dev/null 2>&1; then
  echo "appimagetool not found; set APPIMAGETOOL to its executable path." >&2
  exit 1
fi
for file in "$INPUT/app/7ZLAF Studio" "$INPUT/app/_internal/libs/_7zlaf_fast.so" \
  "$INPUT/qt-preview/7ZLAF Qt Preview" "$INPUT/zlaf-studio-icon.png" \
  "$INPUT/qt-preview/_internal/hardware/zlaf-hwinfo" \
  "$INPUT/qt-preview/_internal/libs/_7zlaf_fast.so" \
  "$INPUT/qt-preview/_internal/hardware/licenses/lfreist-hwinfo-MIT.txt" \
  "$INPUT/qt-preview/_internal/hardware/licenses/PCI-IDS-LICENSE.txt" \
  "$INPUT/qt-preview/_internal/hardware/licenses/pci.ids-source.txt"; do
  if [[ ! -f "$file" ]]; then
	echo "Missing $file. Build the Flatpak first to prepare current application bundles." >&2
	exit 1
  fi
done

mkdir -p "$(dirname "$OUTPUT")"
STAGE="$(mktemp -d "${TMPDIR:-/tmp}/zlaf-appimage.XXXXXXXX")"
trap 'rm -rf -- "$STAGE"' EXIT
APPDIR="$STAGE/7ZLAF.AppDir"
mkdir -p "$APPDIR/usr/lib/zlaf-studio" "$APPDIR/usr/lib/zlaf-qt-preview"
cp -a "$INPUT/app/." "$APPDIR/usr/lib/zlaf-studio/"
cp -a "$INPUT/qt-preview/." "$APPDIR/usr/lib/zlaf-qt-preview/"
install -m 755 "$ROOT/appimage/AppRun" "$APPDIR/AppRun"
install -m 644 "$ROOT/appimage/7zlaf-studio-preview.desktop" "$APPDIR/7zlaf-studio-preview.desktop"
sed -i 's/\r$//' "$APPDIR/AppRun" "$APPDIR/7zlaf-studio-preview.desktop"
install -m 644 "$INPUT/zlaf-studio-icon.png" "$APPDIR/7zlaf-studio-preview.png"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" "$APPDIR" "$OUTPUT"
printf 'Built: %s\n' "$OUTPUT"
