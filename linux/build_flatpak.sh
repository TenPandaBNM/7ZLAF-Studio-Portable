#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
APP_ID="com.github.tenpandabnm.Z7lafStudio"
ARCHIVE="$ROOT/../dependencies/archives/7ZLAF_Studio_Portable 0-0-5-31.7z"
WORK="$ROOT/build-flatpak"
APPDIR="$WORK/app"
REPO="$WORK/repo"
BUNDLE="$ROOT/7ZLAF-Studio-5.31.flatpak"

if [[ ! -f "$ARCHIVE" ]]; then
  echo "Missing 5.31 archive: $ARCHIVE" >&2
  exit 1
fi

if [[ ! -x /usr/bin/python3.15 ]]; then
  echo "This build requires host Python 3.15 at /usr/bin/python3.15" >&2
  exit 1
fi

mkdir -p "$WORK"
rm -rf "$APPDIR" "$REPO"
mkdir -p "$WORK/source" "$REPO"

7z x -y "-o$WORK/source" "$ARCHIVE" >/dev/null

flatpak build-init --writable-sdk \
  "$APPDIR" "$APP_ID" \
  org.freedesktop.Sdk org.freedesktop.Platform 26.08

mkdir -p \
  "$APPDIR/files/7ZLAF_Studio_Portable" \
  "$APPDIR/files/python/bin" \
  "$APPDIR/files/python/lib" \
  "$APPDIR/files/share" \
  "$APPDIR/share/applications" \
  "$APPDIR/share/icons/hicolor/scalable/apps"

cp -a "$WORK/source/7ZLAF_Studio_Portable/." "$APPDIR/files/7ZLAF_Studio_Portable/"
cat > "$APPDIR/files/7ZLAF_Studio_Portable/vendor/typing_extensions.py" <<'PY'
from typing import Self
PY
cp -a /usr/bin/python3.15 "$APPDIR/files/python/bin/python3.15"
cp -a /usr/lib64/libpython3.15.so.1.0 "$APPDIR/files/python/lib/"
cp -a /usr/lib64/python3.15 "$APPDIR/files/python/lib/"
cp -a /usr/lib64/libtcl9.0.so /usr/lib64/libtcl9tk9.0.so "$APPDIR/files/python/lib/"
cp -a /usr/share/tcl9 /usr/share/tcl9.0 /usr/share/tk9.0 "$APPDIR/files/share/"
ln -s lib "$APPDIR/files/python/lib64"
ln -s ../../7ZLAF_Studio_Portable/libs/libportaudio.so.2 "$APPDIR/files/python/lib/libportaudio.so"
ln -s ../../7ZLAF_Studio_Portable/libs/libsndfile.so.1 "$APPDIR/files/python/lib/libsndfile.so"

python3 - <<PY
from pathlib import Path
path = Path("$APPDIR/files/7ZLAF_Studio_Portable/vendor/sounddevice.py")
text = path.read_text()
needle = "from ctypes.util import find_library as _find_library\n"
replacement = (
    needle
    + "_orig_find_library = _find_library\n"
    + "def _find_library(name):\n"
    + "    if name == 'portaudio':\n"
    + "        bundled = '/app/7ZLAF_Studio_Portable/libs/libportaudio.so.2'\n"
    + "        if _os.path.isfile(bundled):\n"
    + "            return bundled\n"
    + "    return _orig_find_library(name)\n"
)
if needle not in text:
    raise RuntimeError("Could not patch bundled sounddevice.py")
path.write_text(text.replace(needle, replacement, 1))
PY

for native in \
  /usr/lib64/libpython3.15.so.1.0 \
  /usr/lib64/libtcl9.0.so \
  /usr/lib64/libtcl9tk9.0.so \
  /usr/lib64/python3.15/lib-dynload/_tkinter.cpython-315-x86_64-linux-gnu.so
do
  ldd "$native" 2>/dev/null | awk '/=> \// {print $3}' | while read -r lib; do
    cp -L "$lib" "$APPDIR/files/python/lib/"
  done
done

cat > "$APPDIR/files/7ZLAF_Studio_Portable/7ZLAF_Studio.flatpak" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
export PYTHONHOME="/app/python"
export LD_LIBRARY_PATH="/app/python/lib:$HERE/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export PYTHONPATH="$HERE/vendor${PYTHONPATH:+:$PYTHONPATH}"
export TCL_LIBRARY="/app/share/tcl9.0"
export TK_LIBRARY="/app/share/tk9.0"
export PATH="$HERE/bin:$PATH"
exec /app/python/bin/python3.15 "$HERE/7zlaf_player.py" "$@"
EOF
chmod 0755 "$APPDIR/files/7ZLAF_Studio_Portable/7ZLAF_Studio.flatpak"

cat > "$APPDIR/share/applications/$APP_ID.desktop" <<EOF
[Desktop Entry]
Name=7ZLAF Studio
Comment=Portable VSync audio player
Exec=7ZLAF_Studio.flatpak
Icon=$APP_ID
Terminal=false
Type=Application
Categories=AudioVideo;Audio;Player;
EOF

cp "$APPDIR/files/7ZLAF_Studio_Portable/7zlaf-studio.svg" \
  "$APPDIR/share/icons/hicolor/scalable/apps/$APP_ID.svg"

mkdir -p "$APPDIR/bin"
ln -s "../7ZLAF_Studio_Portable/7ZLAF_Studio.flatpak" \
  "$APPDIR/bin/7ZLAF_Studio.flatpak"

flatpak build-finish "$APPDIR" \
  --command=7ZLAF_Studio.flatpak \
  --require-version=1.18.0 \
  --socket=x11 \
  --socket=wayland \
  --socket=pulseaudio \
  --share=network \
  --share=ipc \
  --device=dri \
  --device=all \
  --filesystem=host \
  --talk-name=org.freedesktop.Notifications

flatpak build-export "$REPO" "$APPDIR" stable
flatpak build-bundle "$REPO" "$BUNDLE" "$APP_ID" stable

echo "Created $BUNDLE"
