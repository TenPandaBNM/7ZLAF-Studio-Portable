#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$ROOT/.." && pwd)"
DEPS_ROOT="$REPO_ROOT/dependencies"
PORTABLE_DEPS="$DEPS_ROOT/linux-portable"
ICON_PNG="$DEPS_ROOT/assets/7zlaf-studio-icon.png"
ICON_ICO="$DEPS_ROOT/assets/7zlaf-studio.ico"
APP_ROOT="$ROOT/7ZLAF_Studio_Portable"
BUILD_ROOT="${ZLAF_BUILD_ROOT:-$HOME/.cache/7zlaf-flatpak}"
PYTHON="${PYTHON:-$(command -v python3.15 || true)}"
APP_ID="com.github.TenPandaBNM.ZLAFStudio"
BRANCH="stable"

if [[ -z "$PYTHON" && -x "$HOME/.local/share/uv/python/cpython-3.15.2-linux-x86_64-gnu/bin/python3.15" ]]; then
  PYTHON="$HOME/.local/share/uv/python/cpython-3.15.2-linux-x86_64-gnu/bin/python3.15"
fi
if [[ -z "$PYTHON" ]]; then
  echo "Python 3.15 is required to match the bundled native-extension ABI." >&2
  exit 1
fi
for tool in flatpak flatpak-builder cc; do
  if ! command -v "$tool" >/dev/null 2>&1; then
	echo "Missing required tool: $tool" >&2
	exit 1
  fi
done
if [[ ! -f "$ICON_PNG" || ! -f "$ICON_ICO" ]]; then
  echo "Application icon assets are missing." >&2
  exit 1
fi
DB_LIBRARY="$(ldconfig -p | awk '$1 == "libdb-5.3.so" { print $NF; exit }')"
if [[ -z "$DB_LIBRARY" || ! -f "$DB_LIBRARY" ]]; then
  echo "The system libdb-5.3.so runtime dependency for bundled PortAudio was not found." >&2
  exit 1
fi
DB_LICENSE="$(find /usr/share/doc -maxdepth 3 -path '*/libdb*/copyright' -type f -print -quit)"
if [[ -z "$DB_LICENSE" ]]; then
  echo "The Berkeley DB copyright/license file was not found." >&2
  exit 1
fi

cd "$ROOT"
mkdir -p "$BUILD_ROOT/native-codec"
cc -O3 -fPIC -shared -pthread "$DEPS_ROOT/native/codec/_7zlaf_fast.c" -o "$BUILD_ROOT/native-codec/_7zlaf_fast.so"
VENV="$BUILD_ROOT/venv"
"$PYTHON" -m venv "$VENV"
"$VENV/bin/python" -m pip install --upgrade pip
"$VENV/bin/python" -m pip install -r "$DEPS_ROOT/python/requirements-linux.txt"

rm -rf "$BUILD_ROOT/pyinstaller"
mkdir -p "$BUILD_ROOT/pyinstaller"
"$VENV/bin/python" -m PyInstaller \
  --noconfirm --clean --onedir --windowed --name '7ZLAF Studio' \
  --specpath "$BUILD_ROOT/pyinstaller" \
  --add-data "$ICON_PNG:." \
  --add-binary "$BUILD_ROOT/native-codec/_7zlaf_fast.so:libs" \
  --add-data "$PORTABLE_DEPS/bin:bin" \
  --add-data "$PORTABLE_DEPS/libs:libs" \
  --add-binary "$DB_LIBRARY:libs" \
  --add-data "$DB_LICENSE:licenses/BerkeleyDB-copyright.txt" \
  --collect-all sounddevice \
  --collect-all PIL \
  --collect-all soundfile \
  --collect-all mutagen \
  --collect-all moderngl \
  --collect-all glcontext \
  --distpath "$BUILD_ROOT/pyinstaller/dist" \
  --workpath "$BUILD_ROOT/pyinstaller/work" \
  "$APP_ROOT/7zlaf_player.py"

PREVIEW_ROOT="$REPO_ROOT/UI-Overhaul preview"
"$VENV/bin/python" "$DEPS_ROOT/native/hwinfo/build_hwinfo.py" --build-dir "$BUILD_ROOT/native-hwinfo" --output-dir "$BUILD_ROOT/hardware"
"$VENV/bin/python" -m PyInstaller \
  --noconfirm --clean --onedir --windowed --name '7ZLAF Qt Preview' \
  --specpath "$BUILD_ROOT/pyinstaller" \
  --add-data "$ICON_ICO:." \
  --add-data "$PREVIEW_ROOT/default-album-art.png:." \
  --add-data "$PREVIEW_ROOT/full-changelog.html:." \
  --add-binary "$BUILD_ROOT/hardware/zlaf-hwinfo:hardware" \
  --add-data "$BUILD_ROOT/hardware/licenses:hardware/licenses" \
  --paths "$APP_ROOT" --hidden-import 7zlaf_player \
  --add-binary "$BUILD_ROOT/native-codec/_7zlaf_fast.so:libs" \
  --add-data "$PORTABLE_DEPS/bin:bin" --add-data "$PORTABLE_DEPS/libs:libs" \
  --add-binary "$DB_LIBRARY:libs" --add-data "$DB_LICENSE:licenses/BerkeleyDB-copyright.txt" \
  --collect-all sounddevice --collect-all PIL --collect-all soundfile --collect-all mutagen \
  --collect-all moderngl --collect-all glcontext \
  --distpath "$BUILD_ROOT/pyinstaller/dist" \
  --workpath "$BUILD_ROOT/pyinstaller/work" \
  "$PREVIEW_ROOT/qt_preview.py"

INPUT="$ROOT/build/linux-flatpak-input"
rm -rf "$INPUT"
mkdir -p "$INPUT"
cp -a "$BUILD_ROOT/pyinstaller/dist/7ZLAF Studio" "$INPUT/app"
cp -a "$BUILD_ROOT/pyinstaller/dist/7ZLAF Qt Preview" "$INPUT/qt-preview"
install -Dm755 "$ROOT/flatpak/zlaf-studio-launcher" "$INPUT/zlaf-studio-launcher"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.desktop" "$INPUT/com.github.TenPandaBNM.ZLAFStudio.desktop"
sed -i 's/\r$//' "$INPUT/zlaf-studio-launcher" "$INPUT/com.github.TenPandaBNM.ZLAFStudio.desktop"
"$VENV/bin/python" -c 'from PIL import Image; import sys; image = Image.open(sys.argv[1]).convert("RGBA"); image.thumbnail((512, 512), Image.Resampling.LANCZOS); image.save(sys.argv[2], format="PNG", optimize=True)' "$ICON_PNG" "$INPUT/zlaf-studio-icon.png"

REPO="$BUILD_ROOT/ostree-repo"
BUILD_DIR="$BUILD_ROOT/flatpak-build"
STATE_DIR="$BUILD_ROOT/flatpak-state"
flatpak-builder --force-clean --default-branch="$BRANCH" --state-dir="$STATE_DIR" --repo="$REPO" "$BUILD_DIR" "$ROOT/linux-flatpak.yaml"

OUTPUT="${ZLAF_FLATPAK_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.6.1-beta1-cpp-x86_64.flatpak}"
mkdir -p "$(dirname "$OUTPUT")"
flatpak build-bundle "$REPO" "$OUTPUT" "$APP_ID" "$BRANCH"
flatpak build-update-repo "$REPO"
printf 'Built: %s\n' "$OUTPUT"
