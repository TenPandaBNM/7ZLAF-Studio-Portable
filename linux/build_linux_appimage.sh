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
if [[ -e "$INPUT/qt-preview" ]]; then
  echo "Stale dual-bundle directory $INPUT/qt-preview found. Rebuild the Qt-only Flatpak input first." >&2
  exit 1
fi
if [[ ! -d "$INPUT/app/_internal/PySide6" ]]; then
  echo "Missing Qt runtime in $INPUT/app/_internal/PySide6. Classic builds cannot be packaged; rebuild with build_linux_flatpak.sh." >&2
  exit 1
fi
for file in "$INPUT/app/7ZLAF Studio" "$INPUT/zlaf-studio-icon.png" \
  "$INPUT/app/_internal/full-changelog.html" \
  "$INPUT/app/_internal/default-album-art.png" \
  "$INPUT/app/_internal/hardware/zlaf-hwinfo" \
  "$INPUT/app/_internal/libs/_7zlaf_fast.so" \
  "$INPUT/app/_internal/hardware/licenses/lfreist-hwinfo-MIT.txt" \
  "$INPUT/app/_internal/hardware/licenses/PCI-IDS-LICENSE.txt" \
  "$INPUT/app/_internal/hardware/licenses/pci.ids-source.txt"; do
  if [[ ! -f "$file" ]]; then
	echo "Missing $file. Build the Flatpak first to prepare the current Qt application bundle." >&2
	exit 1
  fi
done

STAGE=""
CREATED_DEFAULT_STAGE_PARENT=0
STAGE_PARENT_RAW="${ZLAF_APPIMAGE_STAGE:-}"
if [[ -z "$STAGE_PARENT_RAW" ]]; then
  STAGE_PARENT_RAW="$ROOT/build"
  if [[ ! -e "$STAGE_PARENT_RAW" && ! -L "$STAGE_PARENT_RAW" ]]; then
    CREATED_DEFAULT_STAGE_PARENT=1
  fi
fi
if { [[ -e "$STAGE_PARENT_RAW" ]] || [[ -L "$STAGE_PARENT_RAW" ]]; } && [[ ! -d "$STAGE_PARENT_RAW" ]]; then
  echo "Staging parent $STAGE_PARENT_RAW exists and is not a directory." >&2
  exit 1
fi
mkdir -p -- "$STAGE_PARENT_RAW"
STAGE_PARENT="$(cd "$STAGE_PARENT_RAW" && pwd -P)"
STAGE_PARENT="${STAGE_PARENT%/}"
if [[ -z "$STAGE_PARENT" ]]; then
  echo "Refusing to create AppImage staging directory directly under /." >&2
  exit 1
fi

cleanup_stage() {
  if [[ -n "${STAGE:-}" && ! -L "$STAGE" && -d "$STAGE" ]]; then
    case "$STAGE" in
      "$STAGE_PARENT"/appimage-stage.*)
        rm -rf -- "$STAGE"
        ;;
    esac
  fi
  if [[ "$CREATED_DEFAULT_STAGE_PARENT" -eq 1 && -d "$STAGE_PARENT" && ! -L "$STAGE_PARENT" ]]; then
    rmdir "$STAGE_PARENT" 2>/dev/null || true
  fi
}
trap cleanup_stage EXIT

for attempt in $(seq 1 1000); do
  candidate="$STAGE_PARENT/appimage-stage.$$.$attempt.${RANDOM:-0}"
  if [[ ! -e "$candidate" && ! -L "$candidate" ]] && (umask 077 && mkdir -- "$candidate") 2>/dev/null; then
    STAGE="$candidate"
    break
  fi
done
if [[ -z "$STAGE" ]]; then
  echo "Failed to create a unique AppImage staging directory in $STAGE_PARENT." >&2
  exit 1
fi

mkdir -p -- "$(dirname "$OUTPUT")"
APPDIR="$STAGE/7ZLAF.AppDir"
mkdir -p -- "$APPDIR/usr/lib/zlaf-studio"
cp -a "$INPUT/app/." "$APPDIR/usr/lib/zlaf-studio/"
install -m 755 "$ROOT/appimage/AppRun" "$APPDIR/AppRun"
install -m 644 "$ROOT/appimage/com.github.TenPandaBNM.ZLAFStudio.desktop" "$APPDIR/com.github.TenPandaBNM.ZLAFStudio.desktop"
sed -i 's/\r$//' "$APPDIR/AppRun" "$APPDIR/com.github.TenPandaBNM.ZLAFStudio.desktop"
install -m 644 "$INPUT/zlaf-studio-icon.png" "$APPDIR/com.github.TenPandaBNM.ZLAFStudio.png"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" "$APPDIR" "$OUTPUT"
printf 'Built: %s\n' "$OUTPUT"
