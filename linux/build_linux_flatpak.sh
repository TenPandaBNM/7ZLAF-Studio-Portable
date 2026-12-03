#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_ROOT="$ROOT/7ZLAF_Studio_Portable"
PREVIEW_ROOT="$(cd "$ROOT/../UI-Overhaul preview" && pwd)"
BUILD_ROOT="${ZLAF_BUILD_ROOT:-$HOME/.cache/7zlaf-flatpak}"
PYTHON="${PYTHON:-$(command -v python3.15 || true)}"
APP_ID="com.github.TenPandaBNM.ZLAFStudio"
BRANCH="stable"

validate_build_root_path() {
  local candidate_canon="$1"
  candidate_canon="${candidate_canon%/}"
  local root_canon repo_canon app_canon preview_canon home_canon
  root_canon="$(cd "$ROOT" && pwd -P)"
  repo_canon="$(cd "$ROOT/.." && pwd -P)"
  app_canon="$(cd "$APP_ROOT" && pwd -P)"
  preview_canon="$(cd "$PREVIEW_ROOT" && pwd -P)"
  home_canon="$(cd "$HOME" && pwd -P)"
  if [[ -z "$candidate_canon" || "$candidate_canon" == "$home_canon" || "$candidate_canon" == "$repo_canon" || "$candidate_canon" == "$root_canon" || "$candidate_canon" == "$app_canon" || "$candidate_canon" == "$preview_canon" ]]; then
    echo "Refusing unsafe ZLAF_BUILD_ROOT: ${candidate_canon:-/}" >&2
    exit 1
  fi
}

if { [[ -e "$BUILD_ROOT" ]] || [[ -L "$BUILD_ROOT" ]]; } && [[ ! -d "$BUILD_ROOT" ]]; then
  echo "Build root $BUILD_ROOT exists and is not a directory." >&2
  exit 1
fi
if [[ -d "$BUILD_ROOT" ]]; then
  validate_build_root_path "$(cd "$BUILD_ROOT" && pwd -P)"
fi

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
for required_preview_file in qt_preview.py default-album-art.png full-changelog.html low_end_encoder.py encoder_benchmark.py linux_runtime.py; do
  if [[ ! -f "$PREVIEW_ROOT/$required_preview_file" ]]; then
    echo "Missing required Qt/shared source file: $PREVIEW_ROOT/$required_preview_file" >&2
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
ROOT_CANON="$(pwd -P)"
mkdir -p -- "$BUILD_ROOT"
BUILD_ROOT="$(cd "$BUILD_ROOT" && pwd -P)"
BUILD_ROOT="${BUILD_ROOT%/}"
validate_build_root_path "$BUILD_ROOT"

INPUT_STAGE=""
cleanup_flatpak_stage() {
  if [[ -n "${INPUT_STAGE:-}" && ! -L "$INPUT_STAGE" && -d "$INPUT_STAGE" ]]; then
    case "$INPUT_STAGE" in
      "$ROOT_CANON"/build/linux-flatpak-input.stage.*)
        rm -rf -- "$INPUT_STAGE"
        ;;
    esac
  fi
}
trap cleanup_flatpak_stage EXIT

mkdir -p -- "$BUILD_ROOT/native-codec"
cc -O3 -fPIC -shared -pthread "$APP_ROOT/_7zlaf_fast.c" -o "$BUILD_ROOT/native-codec/_7zlaf_fast.so"
VENV="$BUILD_ROOT/venv"
"$PYTHON" -m venv "$VENV"
"$VENV/bin/python" -m pip install --upgrade pip
"$VENV/bin/python" -m pip install -r "$ROOT/requirements-linux.txt"

"$VENV/bin/python" "$PREVIEW_ROOT/build_hwinfo.py" --build-dir "$BUILD_ROOT/native-hwinfo" --output-dir "$BUILD_ROOT/hardware"

PYI_ROOT="$BUILD_ROOT/pyinstaller"
if [[ -L "$PYI_ROOT" ]] || { [[ -e "$PYI_ROOT" ]] && [[ ! -d "$PYI_ROOT" ]]; }; then
  echo "Refusing to overwrite non-directory PyInstaller build path: $PYI_ROOT" >&2
  exit 1
fi
if [[ -d "$PYI_ROOT" ]]; then
  case "$PYI_ROOT" in
    "$BUILD_ROOT"/pyinstaller)
      rm -rf -- "$PYI_ROOT"
      ;;
  esac
fi
mkdir -p -- "$PYI_ROOT"
"$VENV/bin/python" -m PyInstaller \
  --noconfirm --clean --onedir --windowed --name '7ZLAF Studio' \
  --specpath "$BUILD_ROOT/pyinstaller" \
  --paths "$PREVIEW_ROOT" \
  --paths "$APP_ROOT" \
  --hidden-import 7zlaf_player \
  --hidden-import low_end_encoder \
  --hidden-import encoder_benchmark \
  --hidden-import linux_audio \
  --hidden-import linux_runtime \
  --exclude-module tkinter \
  --exclude-module PIL.ImageTk \
  --exclude-module PIL._tkinter_finder \
  --add-data "$APP_ROOT/7zlaf-studio.ico:." \
  --add-data "$APP_ROOT/7zlaf-studio-icon.png:." \
  --add-data "$PREVIEW_ROOT/default-album-art.png:." \
  --add-data "$PREVIEW_ROOT/full-changelog.html:." \
  --add-binary "$BUILD_ROOT/hardware/zlaf-hwinfo:hardware" \
  --add-data "$BUILD_ROOT/hardware/licenses:hardware/licenses" \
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
  "$PREVIEW_ROOT/qt_preview.py"
"$VENV/bin/python" -c 'import sys; from PyInstaller.archive.readers import CArchiveReader; pkg = CArchiveReader(sys.argv[1]); missing_pkg = [m for m in ("qt_preview", "pyi_rth_pyside6") if m not in pkg.toc]; pyz = pkg.open_embedded_archive(next(k for k in pkg.toc if k.endswith(".pyz"))); missing_pyz = [m for m in ("7zlaf_player", "media_services", "low_end_encoder", "encoder_benchmark", "linux_audio", "linux_runtime") if m not in pyz.toc]; present_tk = [m for m in ("tkinter", "_tkinter", "PIL.ImageTk", "PIL._tkinter_finder") if m in pkg.toc or m in pyz.toc]; errs = (["Missing Qt entrypoint/hooks: " + ", ".join(missing_pkg)] if missing_pkg else []) + (["Missing bundled Qt/backend modules: " + ", ".join(missing_pyz)] if missing_pyz else []) + (["Unexpected Tk modules bundled: " + ", ".join(present_tk)] if present_tk else []); sys.exit("; ".join(errs) if errs else 0)' "$BUILD_ROOT/pyinstaller/dist/7ZLAF Studio/7ZLAF Studio"

BUILD_PARENT="$ROOT_CANON/build"
if [[ -L "$BUILD_PARENT" ]] || { [[ -e "$BUILD_PARENT" ]] && [[ ! -d "$BUILD_PARENT" ]]; }; then
  echo "Refusing to use non-directory Flatpak staging parent: $BUILD_PARENT" >&2
  exit 1
fi
mkdir -p -- "$BUILD_PARENT"
INPUT="$BUILD_PARENT/linux-flatpak-input"
if [[ -L "$INPUT" ]] || { [[ -e "$INPUT" ]] && [[ ! -d "$INPUT" ]]; }; then
  echo "Refusing to overwrite non-directory Flatpak input path: $INPUT" >&2
  exit 1
fi
for attempt in $(seq 1 1000); do
  candidate="$BUILD_PARENT/linux-flatpak-input.stage.$$.$attempt.${RANDOM:-0}"
  if [[ ! -e "$candidate" && ! -L "$candidate" ]] && (umask 022 && mkdir -- "$candidate") 2>/dev/null; then
    INPUT_STAGE="$candidate"
    break
  fi
done
if [[ -z "$INPUT_STAGE" ]]; then
  echo "Failed to create a unique Flatpak input staging directory in $BUILD_PARENT." >&2
  exit 1
fi
cp -a "$BUILD_ROOT/pyinstaller/dist/7ZLAF Studio" "$INPUT_STAGE/app"
install -Dm755 "$ROOT/flatpak/zlaf-studio-launcher" "$INPUT_STAGE/zlaf-studio-launcher"
install -Dm644 "$ROOT/flatpak/com.github.TenPandaBNM.ZLAFStudio.desktop" "$INPUT_STAGE/com.github.TenPandaBNM.ZLAFStudio.desktop"
sed -i 's/\r$//' "$INPUT_STAGE/zlaf-studio-launcher" "$INPUT_STAGE/com.github.TenPandaBNM.ZLAFStudio.desktop"
"$VENV/bin/python" -c 'from PIL import Image; import sys; image = Image.open(sys.argv[1]).convert("RGBA"); image.thumbnail((512, 512), Image.Resampling.LANCZOS); image.save(sys.argv[2], format="PNG", optimize=True)' "$APP_ROOT/7zlaf-studio-icon.png" "$INPUT_STAGE/zlaf-studio-icon.png"
if [[ -d "$INPUT" && ! -L "$INPUT" ]]; then
  case "$INPUT" in
    "$ROOT_CANON"/build/linux-flatpak-input)
      rm -rf -- "$INPUT"
      ;;
  esac
fi
mv -- "$INPUT_STAGE" "$INPUT"
INPUT_STAGE=""

REPO="$BUILD_ROOT/ostree-repo"
BUILD_DIR="$BUILD_ROOT/flatpak-build"
STATE_DIR="$BUILD_ROOT/flatpak-state"
for dir_var in "$REPO" "$BUILD_DIR" "$STATE_DIR"; do
  if [[ -L "$dir_var" ]] || { [[ -e "$dir_var" ]] && [[ ! -d "$dir_var" ]]; }; then
    echo "Refusing to use non-directory Flatpak build path: $dir_var" >&2
    exit 1
  fi
done
flatpak-builder --force-clean --default-branch="$BRANCH" --state-dir="$STATE_DIR" --repo="$REPO" "$BUILD_DIR" "$ROOT/linux-flatpak.yaml"

OUTPUT="${ZLAF_FLATPAK_OUTPUT:-$ROOT/dist/7ZLAF-Studio-0.0.6.0-rc1-x86_64.flatpak}"
mkdir -p -- "$(dirname "$OUTPUT")"
flatpak build-bundle "$REPO" "$OUTPUT" "$APP_ID" "$BRANCH"
flatpak build-update-repo "$REPO"
printf 'Built: %s\n' "$OUTPUT"
