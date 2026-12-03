#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_ROOT="$ROOT/7ZLAF_Studio_Portable"
PREVIEW_ROOT="$(cd "$ROOT/../UI-Overhaul preview" && pwd)"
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
if [[ ! -f "$APP_ROOT/7zlaf-studio-icon.png" || ! -f "$APP_ROOT/7zlaf-studio.ico" ]]; then
  echo "Application icon assets are missing." >&2
  exit 1
fi
for shared_module in low_end_encoder.py encoder_benchmark.py; do
  if [[ ! -f "$PREVIEW_ROOT/$shared_module" ]]; then
    echo "Missing shared V6 encoder module: $PREVIEW_ROOT/$shared_module" >&2
    exit 1
  fi
done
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
cc -O3 -fPIC -shared -pthread "$APP_ROOT/_7zlaf_fast.c" -o "$BUILD_ROOT/native-codec/_7zlaf_fast.so"
VENV="$BUILD_ROOT/venv"
"$PYTHON" -m venv "$VENV"
"$VENV/bin/python" -m pip install --upgrade pip
"$VENV/bin/python" -m pip install -r "$ROOT/requirements-linux.txt"

rm -rf "$BUILD_ROOT/pyinstaller"
mkdir -p "$BUILD_ROOT/pyinstaller"
"$VENV/bin/python" -m PyInstaller \
  --noconfirm --clean --onedir --windowed --name '7ZLAF Studio' \
  --specpath "$BUILD_ROOT/pyinstaller" \
  --paths "$APP_ROOT" \
  --paths "$PREVIEW_ROOT" \
  --hidden-import low_end_encoder \
  --hidden-import encoder_benchmark \
  --hidden-import linux_audio \
  --add-data "$APP_ROOT/7zlaf-studio-icon.png:." \
  --add-binary "$BUILD_ROOT/native-codec/_7zlaf_fast.so:libs" \
  --add-data "$APP_ROOT/bin:bin" \
  --add-data "$APP_ROOT/libs:libs" \
  --add-binary "$DB_LIBRARY:libs" \
  --add-data "$DB_LICENSE:licenses/BerkeleyDB-copyright.txt" \
  --collect-all numpy \
  --collect-all sounddevice \
  --collect-all PIL \
  --collect-all soundfile \
  --collect-all mutagen \
  --collect-all moderngl \
  --collect-all glcontext \
  --distpath "$BUILD_ROOT/pyinstaller/dist" \
  --workpath "$BUILD_ROOT/pyinstaller/work" \
  "$APP_ROOT/7zlaf_player.py"
"$VENV/bin/python" -c 'import sys; from PyInstaller.archive.readers import CArchiveReader; pkg = CArchiveReader(sys.argv[1]); pyz = pkg.open_embedded_archive(next(k for k in pkg.toc if k.endswith(".pyz"))); missing = [m for m in ("low_end_encoder", "encoder_benchmark", "linux_audio") if m not in pyz.toc]; sys.exit("Missing bundled classic modules: " + ", ".join(missing) if missing else 0)' "$BUILD_ROOT/pyinstaller/dist/7ZLAF Studio/7ZLAF Studio"

"$VENV/bin/python" "$PREVIEW_ROOT/build_hwinfo.py" --build-dir "$BUILD_ROOT/native-hwinfo" --output-dir "$BUILD_ROOT/hardware"
"$VENV/bin/python" -m PyInstaller \
  --noconfirm --clean --onedir --windowed --name '7ZLAF Qt Preview' \
  --specpath "$BUILD_ROOT/pyinstaller" \
  --add-data "$APP_ROOT/7zlaf-studio.ico:." \
  --add-data "$PREVIEW_ROOT/default-album-art.png:." \
  --add-data "$PREVIEW_ROOT/full-changelog.html:." \
  --add-binary "$BUILD_ROOT/hardware/zlaf-hwinfo:hardware" \
  --add-data "$BUILD_ROOT/hardware/licenses:hardware/licenses" \
  --paths "$APP_ROOT" --hidden-import 7zlaf_player \
  --add-binary "$BUILD_ROOT/native-codec/_7zlaf_fast.so:libs" \
  --add-data "$APP_ROOT/bin:bin" --add-data "$APP_ROOT/libs:libs" \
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
"$VENV/bin/python" -c 'from PIL import Image; import sys; image = Image.open(sys.argv[1]).convert("RGBA"); image.thumbnail((512, 512), Image.Resampling.LANCZOS); image.save(sys.argv[2], format="PNG", optimize=True)' "$APP_ROOT/7zlaf-studio-icon.png" "$INPUT/zlaf-studio-icon.png"

REPO="$BUILD_ROOT/ostree-repo"
BUILD_DIR="$BUILD_ROOT/flatpak-build"
STATE_DIR="$BUILD_ROOT/flatpak-state"
flatpak-builder --force-clean --default-branch="$BRANCH" --state-dir="$STATE_DIR" --repo="$REPO" "$BUILD_DIR" "$ROOT/linux-flatpak.yaml"

OUTPUT="${ZLAF_FLATPAK_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.6.0-rc1-x86_64.flatpak}"
mkdir -p "$(dirname "$OUTPUT")"
flatpak build-bundle "$REPO" "$OUTPUT" "$APP_ID" "$BRANCH"
flatpak build-update-repo "$REPO"
printf 'Built: %s\n' "$OUTPUT"
