#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$ROOT/../.." && pwd)"
BUILD_DIR_NATIVE="${ZLAF_BUILD_DIR:-$REPO_ROOT/build}"
OUTPUT="${ZLAF_APPIMAGE_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.6.1-beta5-x86_64.AppImage}"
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
  "$REPO_ROOT/LICENSE" \
  "$REPO_ROOT/NOTICE" \
  "$THIRD_PARTY_LIC_DIR/liblzma-COPYING.0BSD.txt" \
  "$THIRD_PARTY_LIC_DIR/LGPL-3.0.txt" \
  "$THIRD_PARTY_LIC_DIR/GPL-3.0.txt" \
  "$THIRD_PARTY_LIC_DIR/Qt6-LGPL-NOTICE.txt" \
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
install -Dm644 "$REPO_ROOT/assets/full-changelog.html" "$APPDIR/usr/share/zlaf-studio/full-changelog.html"
install -Dm644 "$REPO_ROOT/assets/default-album-art.png" "$APPDIR/usr/share/zlaf-studio/default-album-art.png"

install -Dm755 "$ROOT/appimage/AppRun" "$APPDIR/AppRun"
install -Dm644 "$ROOT/appimage/7zlaf-studio-preview.desktop" "$APPDIR/com.github.TenPandaBNM.ZLAFStudio.desktop"
install -Dm644 "$ROOT/appimage/7zlaf-studio-preview.desktop" "$APPDIR/usr/share/applications/com.github.TenPandaBNM.ZLAFStudio.desktop"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.appdata.xml" \
  "$APPDIR/usr/share/metainfo/com.github.TenPandaBNM.ZLAFStudio.metainfo.xml"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.xml" "$APPDIR/usr/share/mime/packages/com.github.TenPandaBNM.ZLAFStudio.xml"
sed -i 's/\r$//' \
  "$APPDIR/AppRun" \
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
for lic in liblzma-COPYING.0BSD.txt LGPL-3.0.txt GPL-3.0.txt Qt6-LGPL-NOTICE.txt; do
  install -Dm644 "$THIRD_PARTY_LIC_DIR/$lic" "$APPDIR/usr/share/licenses/7zlaf-studio/$lic"
done
install -Dm644 "$HWINFO_MIT_LIC" "$APPDIR/usr/share/licenses/7zlaf-studio/lfreist-hwinfo-MIT.txt"
install -Dm644 "$PCI_IDS_LIC" "$APPDIR/usr/share/licenses/7zlaf-studio/PCI-IDS-LICENSE.txt"
install -Dm644 "$PCI_IDS_SRC" "$APPDIR/usr/share/licenses/7zlaf-studio/pci.ids-source.txt"

# Ensure no X11/XWayland or GPL-only QtVirtualKeyboard/jbig modules are bundled if optional Qt runtime staging was provided
if [[ -n "${ZLAF_QT_RUNTIME_DIR:-}" && -d "${ZLAF_QT_RUNTIME_DIR}" ]]; then
  mkdir -p "$APPDIR/usr/lib" "$APPDIR/usr/plugins"
  cp -a "$ZLAF_QT_RUNTIME_DIR"/lib/*.so* "$APPDIR/usr/lib/" 2>/dev/null || true
  cp -a "$ZLAF_QT_RUNTIME_DIR"/plugins/* "$APPDIR/usr/plugins/" 2>/dev/null || true
  rm -f \
    "$APPDIR"/usr/lib/*VirtualKeyboard* \
    "$APPDIR"/usr/lib/*XcbQpa* \
    "$APPDIR"/usr/lib/libjbig* \
    "$APPDIR"/usr/plugins/platforms/libqxcb.so \
    "$APPDIR"/usr/plugins/imageformats/libqtiff.so
  rm -rf \
    "$APPDIR"/usr/plugins/platforminputcontexts/*qtvirtualkeyboard* \
    "$APPDIR"/usr/plugins/xcbglintegrations
  for spdx_dir in "$ZLAF_QT_RUNTIME_DIR/sbom" "$ZLAF_QT_RUNTIME_DIR/licenses" "$ZLAF_QT_RUNTIME_DIR"; do
    if [[ -d "$spdx_dir" ]]; then
      for spdx_file in "$spdx_dir"/qt*-*.spdx; do
        if [[ -f "$spdx_file" && "$spdx_file" != *.source.spdx ]]; then
          install -Dm644 "$spdx_file" "$APPDIR/usr/share/licenses/7zlaf-studio/$(basename "$spdx_file")"
        fi
      done
    fi
  done
  if ! compgen -G "$APPDIR/usr/share/licenses/7zlaf-studio/qtbase-*.spdx" >/dev/null; then
    echo "Bundled Qt runtime requires qtbase-*.spdx in ZLAF_QT_RUNTIME_DIR/sbom (or licenses/)." >&2
    exit 1
  fi
  if command -v dpkg >/dev/null 2>&1; then
    mkdir -p "$APPDIR/usr/share/licenses/7zlaf-studio/system-libs"
    for so_file in "$APPDIR"/usr/lib/*.so*; do
      [[ -f "$so_file" ]] || continue
      so_base="$(basename "$so_file")"
      [[ "$so_base" == libQt6* ]] && continue
      pkg_name="$(dpkg -S "$so_base" 2>/dev/null | head -n 1 | cut -d: -f1 || true)"
      if [[ -n "$pkg_name" && -f "/usr/share/doc/$pkg_name/copyright" ]]; then
        install -Dm644 "/usr/share/doc/$pkg_name/copyright" \
          "$APPDIR/usr/share/licenses/7zlaf-studio/system-libs/${pkg_name}.copyright.txt"
      fi
    done
  fi
fi

if command -v appstreamcli >/dev/null 2>&1; then
  appstreamcli validate --no-net "$APPDIR/usr/share/metainfo/com.github.TenPandaBNM.ZLAFStudio.metainfo.xml"
fi

ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" "$APPDIR" "$OUTPUT"
printf 'Built: %s\n' "$OUTPUT"
