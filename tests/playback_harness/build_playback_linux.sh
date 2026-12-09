#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$ROOT/linux/build/playback-harness"
PYTHON="${PYTHON:-python3}"
CMAKE="${CMAKE:-cmake}"
APPIMAGETOOL="${APPIMAGETOOL:-appimagetool}"
ARCH="${ARCH:-$(uname -m)}"
SOURCE="$ROOT/linux/7ZLAF_Studio_Portable/7zlaf_player.py"
HWBUILD="$BUILD/hwinfo"
APPDIR="$BUILD/7ZLAF-Playback-Harness.AppDir"

command -v "$CMAKE" >/dev/null || { echo 'CMake is required (or set CMAKE to its path).' >&2; exit 1; }
command -v "$APPIMAGETOOL" >/dev/null || { echo 'appimagetool is required (or set APPIMAGETOOL to its path).' >&2; exit 1; }
"$PYTHON" -c 'import PySide6, _tkinter, tkinter, numpy, PyInstaller, _sounddevice; tkinter.Tcl()' 2>/dev/null || {
  echo 'Python requires PySide6, a working Tcl/Tk installation (used by the player module), numpy, sounddevice and PyInstaller. Check TCL_LIBRARY and TK_LIBRARY.' >&2
  exit 1
}

PORTAUDIO=""
if [[ "$ARCH" == "x86_64" && -f "$ROOT/dependencies/linux-portable/libs/libportaudio.so.2" ]]; then
  PORTAUDIO="$ROOT/dependencies/linux-portable/libs/libportaudio.so.2"
else
  PORTAUDIO="$("$PYTHON" -c 'import ctypes.util, os; from PyInstaller.depend.utils import _resolveCtypesImports; n = ctypes.util.find_library("portaudio"); r = _resolveCtypesImports([os.path.basename(n)]) if n else []; print(r[0][1] if r else "")')"
fi
test -n "$PORTAUDIO" && test -f "$PORTAUDIO" || {
  echo 'PortAudio shared library (libportaudio.so.2) is required; install libportaudio2.' >&2
  exit 1
}

if [[ -f "$HWBUILD/CMakeCache.txt" ]] && ! grep -qF "CMAKE_HOME_DIRECTORY:INTERNAL=$ROOT/dependencies/native/hwinfo" "$HWBUILD/CMakeCache.txt"; then
  rm -rf "$HWBUILD"
fi
"$CMAKE" -S "$ROOT/dependencies/native/hwinfo" -B "$HWBUILD" -DCMAKE_BUILD_TYPE=Release -DZLAF_HWINFO_BUILD_EXAMPLES=ON
"$CMAKE" --build "$HWBUILD" --config Release --target system_info
HELPER="$HWBUILD/system_info"
LICENSE="$HWBUILD/_deps/hwinfo-src/LICENSE"
test -f "$HELPER" && test -f "$LICENSE" || { echo 'hwinfo helper or MIT license missing.' >&2; exit 1; }

ARGS=(--noconfirm --clean --onedir --name playback-harness
  --paths "$(dirname "$SOURCE")" --hidden-import 7zlaf_player --hidden-import linux_audio --hidden-import PySide6.QtWidgets
  --add-data "$SOURCE:linux/7ZLAF_Studio_Portable"
  --add-data "$LICENSE:hwinfo" --add-binary "$HELPER:hwinfo"
  --add-binary "$PORTAUDIO:libs"
  --distpath "$BUILD/dist" --workpath "$BUILD/work" --specpath "$BUILD")
FAST="$ROOT/dependencies/linux-portable/_7zlaf_fast.so"
if [[ "$ARCH" == "x86_64" ]]; then
  test -f "$FAST" || { echo 'Native x86_64 decoder _7zlaf_fast.so is required.' >&2; exit 1; }
  ARGS+=(--add-binary "$FAST:.")
else
  echo "WARNING: no prebuilt native decoder for $ARCH; playback will use the Python fallback." >&2
fi
"$PYTHON" -m PyInstaller "${ARGS[@]}" "$ROOT/tests/playback_app.py"

rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/256x256/apps"
cp -a "$BUILD/dist/playback-harness/." "$APPDIR/usr/bin/"
chmod 755 "$APPDIR/usr/bin/_internal/hwinfo/system_info"
tr -d '\r' < "$ROOT/tests/playback_appimage_run.sh" > "$APPDIR/AppRun"
chmod 755 "$APPDIR/AppRun"
tr -d '\r' < "$ROOT/tests/playback-harness.desktop" > "$APPDIR/7zlaf-playback-harness.desktop"
chmod 644 "$APPDIR/7zlaf-playback-harness.desktop"
"$PYTHON" - "$ROOT/dependencies/assets/7zlaf-studio.ico" "$APPDIR/7zlaf-playback-harness.png" <<'PY'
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
