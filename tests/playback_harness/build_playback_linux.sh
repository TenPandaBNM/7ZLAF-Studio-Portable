#!/usr/bin/env bash
set -euo pipefail

HARNESS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HARNESS_DIR/../.." && pwd)"
BUILD="$ROOT/build/playback-harness"
PYTHON="${PYTHON:-python3}"
CMAKE="${CMAKE:-cmake}"
CC_BIN="${CC:-cc}"
APPIMAGETOOL="${APPIMAGETOOL:-appimagetool}"
ARCH="${ARCH:-$(uname -m)}"
SOURCE="$ROOT/legacy/python_classic/linux/7zlaf_player.py"
FAST_SRC="$ROOT/legacy/python_classic/codec/_7zlaf_fast.c"
HWBUILD="$BUILD/hwinfo"
APPDIR="$BUILD/7ZLAF-Playback-Harness.AppDir"

command -v "$CMAKE" >/dev/null || { echo 'CMake is required (or set CMAKE to its path).' >&2; exit 1; }
command -v "$APPIMAGETOOL" >/dev/null || { echo 'appimagetool is required (or set APPIMAGETOOL to its path).' >&2; exit 1; }
"$PYTHON" -c 'import PySide6, _tkinter, tkinter, numpy, PyInstaller, _sounddevice; tkinter.Tcl()' 2>/dev/null || {
  echo 'Python requires PySide6, a working Tcl/Tk installation (used by the player module), numpy, sounddevice and PyInstaller. Check TCL_LIBRARY and TK_LIBRARY.' >&2
  exit 1
}

PORTAUDIO="$("$PYTHON" -c '
import ctypes.util, os, pathlib
try:
    from PyInstaller.depend.utils import _resolveCtypesImports
except Exception:
    _resolveCtypesImports = None
n = ctypes.util.find_library("portaudio")
resolved = ""
if n and _resolveCtypesImports is not None:
    r = _resolveCtypesImports([os.path.basename(n)])
    if r:
        resolved = r[0][1]
if not resolved:
    for cand in (
        "/usr/lib/x86_64-linux-gnu/libportaudio.so.2",
        "/usr/lib/aarch64-linux-gnu/libportaudio.so.2",
        "/usr/lib64/libportaudio.so.2",
        "/usr/lib/libportaudio.so.2",
    ):
        if pathlib.Path(cand).is_file():
            resolved = cand
            break
print(resolved)
')"
test -n "$PORTAUDIO" && test -f "$PORTAUDIO" || {
  echo 'PortAudio shared library (libportaudio.so.2) is required; install libportaudio2.' >&2
  exit 1
}

if [[ -f "$HWBUILD/CMakeCache.txt" ]] && ! grep -qF "CMAKE_HOME_DIRECTORY:INTERNAL=$ROOT/third_party/hwinfo" "$HWBUILD/CMakeCache.txt"; then
  rm -rf "$HWBUILD"
fi
"$CMAKE" -S "$ROOT/third_party/hwinfo" -B "$HWBUILD" -DCMAKE_BUILD_TYPE=Release -DZLAF_HWINFO_BUILD_EXAMPLES=ON
"$CMAKE" --build "$HWBUILD" --config Release --target system_info
HELPER="$HWBUILD/system_info"
LICENSE="$ROOT/third_party/licenses/lfreist-hwinfo-MIT.txt"
if [[ ! -f "$LICENSE" ]]; then
  LICENSE="$HWBUILD/_deps/hwinfo-src/LICENSE"
fi
test -f "$HELPER" && test -f "$LICENSE" || { echo 'hwinfo helper or MIT license missing.' >&2; exit 1; }

ARGS=(--noconfirm --clean --onedir --name playback-harness
  --paths "$(dirname "$SOURCE")" --paths "$HARNESS_DIR"
  --hidden-import 7zlaf_player --hidden-import linux_audio --hidden-import PySide6.QtWidgets
  --add-data "$SOURCE:legacy/python_classic/linux"
  --add-data "$LICENSE:hwinfo" --add-binary "$HELPER:hwinfo"
  --add-binary "$PORTAUDIO:libs"
  --distpath "$BUILD/dist" --workpath "$BUILD/work" --specpath "$BUILD")

FAST="${ZLAF_FAST_SO:-$BUILD/native-codec/_7zlaf_fast.so}"
if [[ ! -f "$FAST" && -f "$FAST_SRC" ]]; then
  command -v "$CC_BIN" >/dev/null || { echo "C compiler ($CC_BIN) is required to build _7zlaf_fast.so." >&2; exit 1; }
  mkdir -p "$(dirname "$FAST")"
  "$CC_BIN" -std=c11 -O3 -fPIC -shared -pthread "$FAST_SRC" -o "$FAST"
fi
if [[ -f "$FAST" ]]; then
  ARGS+=(--add-binary "$FAST:.")
elif [[ "$ARCH" == "x86_64" ]]; then
  echo 'Native x86_64 decoder _7zlaf_fast.so could not be built or located.' >&2
  exit 1
else
  echo "WARNING: no native decoder built for $ARCH; playback will use the Python fallback." >&2
fi
"$PYTHON" -m PyInstaller "${ARGS[@]}" "$HARNESS_DIR/playback_app.py"

rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/256x256/apps"
cp -a "$BUILD/dist/playback-harness/." "$APPDIR/usr/bin/"
chmod 755 "$APPDIR/usr/bin/_internal/hwinfo/system_info"
tr -d '\r' < "$HARNESS_DIR/playback_appimage_run.sh" > "$APPDIR/AppRun"
chmod 755 "$APPDIR/AppRun"
tr -d '\r' < "$HARNESS_DIR/playback-harness.desktop" > "$APPDIR/7zlaf-playback-harness.desktop"
chmod 644 "$APPDIR/7zlaf-playback-harness.desktop"
"$PYTHON" - "$ROOT/assets/7zlaf-studio.ico" "$APPDIR/7zlaf-playback-harness.png" <<'PY'
import pathlib, struct, sys
ico = pathlib.Path(sys.argv[1]).read_bytes()
count = struct.unpack_from("<H", ico, 4)[0]
entries = [struct.unpack_from("<BBBBHHII", ico, 6 + 16 * i) for i in range(count)]
w, h, _, _, _, _, size, offset = next(e for e in entries if e[0] == 0 and e[1] == 0)
png = ico[offset : offset + size]
assert png.startswith(b"\x89PNG\r\n\x1a\n"), "Expected 256x256 PNG frame in .ico"
pathlib.Path(sys.argv[2]).write_bytes(png)
PY
chmod 644 "$APPDIR/7zlaf-playback-harness.png"
cp "$APPDIR/7zlaf-playback-harness.desktop" "$APPDIR/usr/share/applications/"
cp "$APPDIR/7zlaf-playback-harness.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/"
APPIMAGE_ARGS=()
if [[ "$(stat -c '%a' "$APPDIR/usr/bin/_internal/hwinfo/system_info")" != 755 ]]; then
  "$APPIMAGETOOL" --help | grep -q -- --mksquashfs-opt || {
    echo 'The filesystem did not preserve helper mode 755; build on a Linux filesystem or use appimagetool with --mksquashfs-opt.' >&2
    exit 1
  }
  APPIMAGE_ARGS+=(--mksquashfs-opt=-p --mksquashfs-opt='usr/bin/_internal/hwinfo/system_info m 755 0 0')
fi
ARCH="$ARCH" "$APPIMAGETOOL" "${APPIMAGE_ARGS[@]}" "$APPDIR" "$BUILD/7ZLAF-Playback-Harness-${ARCH}.AppImage"
echo "Built $BUILD/7ZLAF-Playback-Harness-${ARCH}.AppImage"
