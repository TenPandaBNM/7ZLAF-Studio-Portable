#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$ROOT/../.." && pwd)"
BUILD_DIR_NATIVE="${ZLAF_BUILD_DIR:-$REPO_ROOT/build}"
OUTPUT="${ZLAF_APPIMAGE_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.7.0-b3-x86_64.AppImage}"
APPIMAGETOOL="${APPIMAGETOOL:-appimagetool}"

if [[ -z "${SOURCE_DATE_EPOCH:-}" ]]; then
  SOURCE_DATE_EPOCH="$(git -C "$REPO_ROOT" log -1 --format=%ct -- \
    CMakeLists.txt cmake include src apps third_party \
    assets/7zlaf-studio-icon-512.png assets/full-changelog.html assets/default-album-art.png \
    LICENSE NOTICE scripts/build.py packaging/linux 2>/dev/null || true)"
fi
if [[ -z "${SOURCE_DATE_EPOCH:-}" ]]; then
  SOURCE_DATE_EPOCH="$(git -C "$REPO_ROOT" log -1 --format=%ct 2>/dev/null || date -u +%s)"
fi
if [[ ! "$SOURCE_DATE_EPOCH" =~ ^[0-9]+$ ]]; then
  echo "Invalid non-numeric SOURCE_DATE_EPOCH: $SOURCE_DATE_EPOCH" >&2
  exit 1
fi
export SOURCE_DATE_EPOCH TZ=UTC LC_ALL=C

if [[ "$(uname -m)" != x86_64 ]]; then
  echo "This AppImage build requires x86_64 Linux." >&2
  exit 1
fi
if ! command -v "$APPIMAGETOOL" >/dev/null 2>&1; then
  echo "appimagetool not found; set APPIMAGETOOL to its executable path." >&2
  exit 1
fi

if [[ ! -x "$BUILD_DIR_NATIVE/7zlaf-studio" || ! -x "$BUILD_DIR_NATIVE/7zlaf-cli" ]]; then
  python3 "$REPO_ROOT/scripts/build.py" --ui slint --build-dir "$BUILD_DIR_NATIVE" --test
fi

HWINFO_LIC_DIR="$REPO_ROOT/third_party/hwinfo/prebuilt/licenses"
THIRD_PARTY_LIC_DIR="$REPO_ROOT/third_party/licenses"
HWINFO_MIT_LIC="$THIRD_PARTY_LIC_DIR/lfreist-hwinfo-MIT.txt"
if [[ ! -f "$HWINFO_MIT_LIC" && -f "$HWINFO_LIC_DIR/lfreist-hwinfo-MIT.txt" ]]; then
  HWINFO_MIT_LIC="$HWINFO_LIC_DIR/lfreist-hwinfo-MIT.txt"
fi
PCI_IDS_LIC="$REPO_ROOT/third_party/hwinfo/PCI-IDS-LICENSE.txt"
if [[ ! -f "$PCI_IDS_LIC" && -f "$HWINFO_LIC_DIR/PCI-IDS-LICENSE.txt" ]]; then
  PCI_IDS_LIC="$HWINFO_LIC_DIR/PCI-IDS-LICENSE.txt"
fi
PCI_IDS_SRC="$HWINFO_LIC_DIR/pci.ids-source.txt"
if [[ ! -f "$PCI_IDS_SRC" && -f "$HOME/.cache/7zlaf-hwinfo/licenses/pci.ids-source.txt" ]]; then
  PCI_IDS_SRC="$HOME/.cache/7zlaf-hwinfo/licenses/pci.ids-source.txt"
fi
for file in \
  "$BUILD_DIR_NATIVE/7zlaf-studio" \
  "$BUILD_DIR_NATIVE/7zlaf-cli" \
  "$REPO_ROOT/assets/7zlaf-studio-icon-512.png" \
  "$REPO_ROOT/assets/full-changelog.html" \
  "$REPO_ROOT/assets/default-album-art.png" \
  "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.appdata.xml" \
  "$ROOT/uninstall/7ZLAF-Studio-Uninstall.sh" \
  "$REPO_ROOT/LICENSE" \
  "$REPO_ROOT/NOTICE" \
  $THIRD_PARTY_LIC_DIR/libbamboozmr-MIT.txt \
  $THIRD_PARTY_LIC_DIR/lzma-sdk-26.07-PUBLIC-DOMAIN.txt \
  "$THIRD_PARTY_LIC_DIR/Slint-Royalty-Free-2.0.txt" \
  "$THIRD_PARTY_LIC_DIR/SVGRepo-Orchid-MIT.txt" \
  "$HWINFO_MIT_LIC" \
  "$PCI_IDS_LIC" \
  "$PCI_IDS_SRC"; do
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
  "$APPDIR/usr/share/metainfo" \
  "$APPDIR/usr/share/mime/packages" \
  "$APPDIR/usr/share/icons/hicolor/512x512/apps" \
  "$APPDIR/usr/share/licenses/7zlaf-studio"

install -Dm755 "$BUILD_DIR_NATIVE/7zlaf-studio" "$APPDIR/usr/bin/7zlaf-studio"
install -Dm755 "$BUILD_DIR_NATIVE/7zlaf-cli" "$APPDIR/usr/bin/7zlaf-cli"
install -Dm755 "$ROOT/uninstall/7ZLAF-Studio-Uninstall.sh" "$APPDIR/usr/bin/7zlaf-studio-uninstall"
install -Dm644 "$REPO_ROOT/assets/full-changelog.html" "$APPDIR/usr/share/zlaf-studio/full-changelog.html"
install -Dm644 "$REPO_ROOT/assets/default-album-art.png" "$APPDIR/usr/share/zlaf-studio/default-album-art.png"

if command -v "${CC:-cc}" >/dev/null 2>&1 && [[ -f "$ROOT/appimage/apprun.c" ]]; then
  "${CC:-cc}" -std=c11 -O2 -g0 -fno-ident -Wl,--build-id=none -Wall -Wextra \
    "$ROOT/appimage/apprun.c" -o "$APPDIR/AppRun"
  chmod 0755 "$APPDIR/AppRun"
else
  install -Dm755 "$ROOT/appimage/AppRun" "$APPDIR/AppRun"
  sed -i 's/\r$//' "$APPDIR/AppRun"
fi
install -Dm644 "$ROOT/appimage/7zlaf-studio-preview.desktop" "$APPDIR/com.github.TenPandaBNM.ZLAFStudio.desktop"
install -Dm644 "$ROOT/appimage/7zlaf-studio-preview.desktop" "$APPDIR/usr/share/applications/com.github.TenPandaBNM.ZLAFStudio.desktop"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.appdata.xml" \
  "$APPDIR/usr/share/metainfo/com.github.TenPandaBNM.ZLAFStudio.metainfo.xml"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.xml" "$APPDIR/usr/share/mime/packages/com.github.TenPandaBNM.ZLAFStudio.xml"
sed -i 's/\r$//' \
  "$APPDIR/usr/bin/7zlaf-studio-uninstall" \
  "$APPDIR/com.github.TenPandaBNM.ZLAFStudio.desktop" \
  "$APPDIR/usr/share/applications/com.github.TenPandaBNM.ZLAFStudio.desktop" \
  "$APPDIR/usr/share/metainfo/com.github.TenPandaBNM.ZLAFStudio.metainfo.xml" \
  "$APPDIR/usr/share/mime/packages/com.github.TenPandaBNM.ZLAFStudio.xml"
install -Dm644 "$REPO_ROOT/assets/7zlaf-studio-icon-512.png" "$APPDIR/com.github.TenPandaBNM.ZLAFStudio.png"
install -Dm644 "$REPO_ROOT/assets/7zlaf-studio-icon-512.png" "$APPDIR/7zlaf-studio.png"
ln -sf com.github.TenPandaBNM.ZLAFStudio.png "$APPDIR/.DirIcon"
install -Dm644 "$REPO_ROOT/assets/7zlaf-studio-icon-512.png" "$APPDIR/usr/share/icons/hicolor/512x512/apps/7zlaf-studio.png"
install -Dm644 "$REPO_ROOT/assets/7zlaf-studio-icon-512.png" "$APPDIR/usr/share/icons/hicolor/512x512/apps/com.github.TenPandaBNM.ZLAFStudio.png"

install -Dm644 "$REPO_ROOT/LICENSE" "$APPDIR/usr/share/licenses/7zlaf-studio/LICENSE.txt"
install -Dm644 "$REPO_ROOT/NOTICE" "$APPDIR/usr/share/licenses/7zlaf-studio/NOTICE.txt"
install -Dm644 "$THIRD_PARTY_LIC_DIR/libbamboozmr-MIT.txt" "$APPDIR/usr/share/licenses/7zlaf-studio/libbamboozmr-MIT.txt"
install -Dm644 "$THIRD_PARTY_LIC_DIR/lzma-sdk-26.07-PUBLIC-DOMAIN.txt" "$APPDIR/usr/share/licenses/7zlaf-studio/lzma-sdk-26.07-PUBLIC-DOMAIN.txt"
for lic in Slint-Royalty-Free-2.0.txt SVGRepo-Orchid-MIT.txt; do
  install -Dm644 "$THIRD_PARTY_LIC_DIR/$lic" "$APPDIR/usr/share/licenses/7zlaf-studio/$lic"
done
install -Dm644 "$HWINFO_MIT_LIC" "$APPDIR/usr/share/licenses/7zlaf-studio/lfreist-hwinfo-MIT.txt"
install -Dm644 "$PCI_IDS_LIC" "$APPDIR/usr/share/licenses/7zlaf-studio/PCI-IDS-LICENSE.txt"
install -Dm644 "$PCI_IDS_SRC" "$APPDIR/usr/share/licenses/7zlaf-studio/pci.ids-source.txt"

if command -v strip >/dev/null 2>&1; then
  strip --strip-unneeded -R .comment "$APPDIR/usr/bin/7zlaf-studio" "$APPDIR/usr/bin/7zlaf-cli"
  if file "$APPDIR/AppRun" | grep -q ELF; then
    strip --strip-unneeded -R .comment "$APPDIR/AppRun"
  fi
fi

if [[ "${ZLAF_AUDIT_STAGE:-1}" == "1" ]]; then
  python3 "$REPO_ROOT/scripts/audit_artifacts.py" \
    --linux-stage "$APPDIR" \
    --allow-missing \
    --out-dir "${ZLAF_AUDIT_OUT_DIR:-${RUNNER_TEMP:-$STAGE}/linux-audit}"
fi

if command -v appstreamcli >/dev/null 2>&1; then
  appstreamcli validate --no-net "$APPDIR/usr/share/metainfo/com.github.TenPandaBNM.ZLAFStudio.metainfo.xml"
fi

find "$APPDIR" -exec touch -h -d "@${SOURCE_DATE_EPOCH}" {} +
rm -f "$OUTPUT"

# appimagetool 1.9.1 injects `-mkfs-time 0`, and mksquashfs aborts if SOURCE_DATE_EPOCH
# is also present in its environment alongside CLI timestamp flags.
env -u SOURCE_DATE_EPOCH ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" \
  --comp zstd \
  --mksquashfs-opt -Xcompression-level \
  --mksquashfs-opt 19 \
  --mksquashfs-opt -b \
  --mksquashfs-opt 1048576 \
  --mksquashfs-opt -all-time \
  --mksquashfs-opt "${SOURCE_DATE_EPOCH}" \
  --mksquashfs-opt -processors \
  --mksquashfs-opt 1 \
  "$APPDIR" "$OUTPUT"
printf 'Built: %s (SOURCE_DATE_EPOCH=%s)\n' "$OUTPUT" "$SOURCE_DATE_EPOCH"
