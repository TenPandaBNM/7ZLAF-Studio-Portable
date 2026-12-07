#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# 1. Allow non-interactive shells (BASH_ENV=~/.bashrc) to pick up environment exports
if [[ -f "$HOME/.bashrc" ]]; then
  sed -i '/case \$- in/,/esac/d' "$HOME/.bashrc" 2>/dev/null || true
else
  touch "$HOME/.bashrc"
fi

add_bashrc_line() {
  local line="$1"
  grep -qxF "$line" "$HOME/.bashrc" || echo "$line" >> "$HOME/.bashrc"
}

# 2. Install system packages (C++23 toolchain, audio/Qt/Wayland libs, JDK 17, packaging tools)
APT_PACKAGES=(
  openjdk-17-jdk-headless
  gcc-14
  g++-14
  libportaudio2
  portaudio19-dev
  libasound2-dev
  libgl-dev
  libxcb-cursor0
  libxcb-xinerama0
  libxkbcommon-x11-0
  libwayland-egl1
  libwayland-cursor0
  ffmpeg
  p7zip-full
  cdparanoia
  flatpak
  flatpak-builder
  python3-tk
)

MISSING_APT=()
for pkg in "${APT_PACKAGES[@]}"; do
  if ! dpkg -s "$pkg" >/dev/null 2>&1; then
    MISSING_APT+=("$pkg")
  fi
done

if (( ${#MISSING_APT[@]} > 0 )); then
  sudo DEBIAN_FRONTEND=noninteractive apt-get update -y
  sudo DEBIAN_FRONTEND=noninteractive apt-get install -y "${MISSING_APT[@]}"
fi

# 3. Install Python 3.15.2 via uv and provision project virtualenv
if ! command -v uv >/dev/null 2>&1; then
  export PATH="$HOME/.local/bin:$PATH"
fi
if ! command -v uv >/dev/null 2>&1; then
  curl -LsSf https://astral.sh/uv/install.sh | sh
  export PATH="$HOME/.local/bin:$PATH"
fi

uv python install 3.15.2

VENV_DIR="$HOME/.venvs/7zlaf"
if [[ ! -x "$VENV_DIR/bin/python" ]]; then
  mkdir -p "$(dirname "$VENV_DIR")"
  uv venv --python 3.15.2 "$VENV_DIR"
fi

if [[ -f "$REPO_ROOT/dependencies/python/requirements-linux.txt" ]]; then
  uv pip install --python "$VENV_DIR/bin/python" -r "$REPO_ROOT/dependencies/python/requirements-linux.txt"
elif [[ -f "$REPO_ROOT/linux/requirements-linux.txt" ]]; then
  uv pip install --python "$VENV_DIR/bin/python" -r "$REPO_ROOT/linux/requirements-linux.txt"
elif [[ -f "$REPO_ROOT/dependencies/python/requirements-qt-preview.txt" ]]; then
  uv pip install --python "$VENV_DIR/bin/python" -r "$REPO_ROOT/dependencies/python/requirements-qt-preview.txt"
elif [[ -f "$REPO_ROOT/UI-Overhaul preview/requirements-qt-preview.txt" ]]; then
  uv pip install --python "$VENV_DIR/bin/python" -r "$REPO_ROOT/UI-Overhaul preview/requirements-qt-preview.txt"
fi

# 4. Install non-intrusive compatibility hooks in venv site-packages:
#    - Pre-compile baseline x86_64 _7zlaf_fast.so into ~/.cache/7zlaf-native/ so cloud CPUs
#      without AVX-512 do not hit SIGILL on the prebuilt portable .so while keeping git clean.
#    - Prefer virtualenv wheels over Ubuntu 26.04 glibc-2.40 portable vendor wheels on older hosts.
VENV_SITE_PACKAGES="$("$VENV_DIR/bin/python" -c 'import site; print(site.getsitepackages()[0])')"
cat << 'EOF' > "$VENV_SITE_PACKAGES/zlaf_fast_compat.py"
import ctypes
import hashlib
import importlib.abc
import importlib.machinery
import os
import subprocess
import sys

_VENDOR_PKGS = frozenset({
    "numpy", "cffi", "_cffi_backend", "sounddevice", "_sounddevice",
    "soundfile", "_soundfile", "_soundfile_data", "PIL",
    "moderngl", "_moderngl", "glcontext", "mutagen", "pycparser",
})

class _SkipIncompatiblePortableVendorFinder(importlib.abc.MetaPathFinder):
    def find_spec(self, fullname, path, target=None):
        if path is not None or fullname.split(".", 1)[0] not in _VENDOR_PKGS:
            return None
        filtered = [
            p for p in sys.path
            if not os.path.normpath(p).replace("\\", "/").endswith(("/7ZLAF_Studio_Portable/vendor", "/dependencies/linux-portable/vendor"))
        ]
        if len(filtered) == len(sys.path):
            return None
        return importlib.machinery.PathFinder.find_spec(fullname, filtered, target)

def _install_hooks():
    if not sys.platform.startswith("linux"):
        return
    if not any(isinstance(f, _SkipIncompatiblePortableVendorFinder) for f in sys.meta_path):
        sys.meta_path.insert(0, _SkipIncompatiblePortableVendorFinder())

    has_avx512 = False
    try:
        with open("/proc/cpuinfo", "r", encoding="utf-8", errors="ignore") as f:
            has_avx512 = "avx512f" in f.read().split()
    except OSError:
        pass
    if has_avx512:
        return

    orig_cdll = ctypes.CDLL

    class _CompatCDLL(orig_cdll):
        def __init__(self, name, *args, **kwargs):
            if isinstance(name, (str, os.PathLike)):
                path_str = os.fspath(name)
                if os.path.basename(path_str) == "_7zlaf_fast.so" and os.path.isfile(path_str):
                    so_dir = os.path.dirname(path_str)
                    c_src = next((c for c in (
                        os.path.join(so_dir, "_7zlaf_fast.c"),
                        os.path.normpath(os.path.join(so_dir, "..", "native", "codec", "_7zlaf_fast.c")),
                    ) if os.path.isfile(c)), "")
                    if c_src:
                        cache_dir = os.path.expanduser("~/.cache/7zlaf-native")
                        with open(c_src, "rb") as cf:
                            digest = hashlib.sha256(cf.read()).hexdigest()[:16]
                        target = os.path.join(cache_dir, f"_7zlaf_fast-{digest}.so")
                        if not os.path.isfile(target):
                            os.makedirs(cache_dir, exist_ok=True)
                            tmp = f"{target}.{os.getpid()}.tmp"
                            subprocess.run(
                                ["cc", "-O3", "-fPIC", "-shared", "-pthread", c_src, "-o", tmp],
                                check=True,
                            )
                            os.replace(tmp, target)
                        name = target
            super().__init__(name, *args, **kwargs)

    ctypes.CDLL = _CompatCDLL

_install_hooks()
EOF
echo "import zlaf_fast_compat" > "$VENV_SITE_PACKAGES/zlaf_fast_compat.pth"

FAST_C_SRC=""
if [[ -f "$REPO_ROOT/dependencies/native/codec/_7zlaf_fast.c" ]]; then
  FAST_C_SRC="$REPO_ROOT/dependencies/native/codec/_7zlaf_fast.c"
elif [[ -f "$REPO_ROOT/linux/7ZLAF_Studio_Portable/_7zlaf_fast.c" ]]; then
  FAST_C_SRC="$REPO_ROOT/linux/7ZLAF_Studio_Portable/_7zlaf_fast.c"
fi
if [[ -n "$FAST_C_SRC" ]]; then
  mkdir -p "$HOME/.cache/7zlaf-native"
  FAST_HASH="$(sha256sum "$FAST_C_SRC" | cut -c1-16)"
  FAST_CACHE="$HOME/.cache/7zlaf-native/_7zlaf_fast-${FAST_HASH}.so"
  if [[ ! -f "$FAST_CACHE" ]]; then
    gcc-14 -O3 -fPIC -shared -pthread "$FAST_C_SRC" -o "$FAST_CACHE"
  fi
fi

# 5. Pre-build C++23 lfreist/hwinfo helper cache outside the git working tree
HWINFO_BUILDER=""
if [[ -f "$REPO_ROOT/dependencies/native/hwinfo/build_hwinfo.py" ]]; then
  HWINFO_BUILDER="$REPO_ROOT/dependencies/native/hwinfo/build_hwinfo.py"
elif [[ -f "$REPO_ROOT/UI-Overhaul preview/build_hwinfo.py" ]]; then
  HWINFO_BUILDER="$REPO_ROOT/UI-Overhaul preview/build_hwinfo.py"
fi
if [[ -n "$HWINFO_BUILDER" && ! -x "$HOME/.cache/7zlaf-hwinfo/zlaf-hwinfo" ]]; then
  CC=gcc-14 CXX=g++-14 "$VENV_DIR/bin/python" "$HWINFO_BUILDER" \
    --build-dir "$HOME/.cache/7zlaf-hwinfo-build" \
    --output-dir "$HOME/.cache/7zlaf-hwinfo"
fi

# 6. Configure Android SDK & Gradle Maven Central GCS mirror (avoids repo.maven.apache.org HTTP 429s)
ANDROID_SDK_DIR="${ANDROID_HOME:-/opt/android-sdk}"
if [[ -d "$ANDROID_SDK_DIR" ]]; then
  add_bashrc_line "export ANDROID_HOME=\"$ANDROID_SDK_DIR\""
  export PATH="$ANDROID_SDK_DIR/cmdline-tools/latest/bin:$ANDROID_SDK_DIR/platform-tools:$PATH"
fi

if command -v sdkmanager >/dev/null 2>&1; then
  NEED_SDK=()
  [[ -d "$ANDROID_SDK_DIR/platforms/android-37.2" ]] || NEED_SDK+=("platforms;android-37.2")
  [[ -d "$ANDROID_SDK_DIR/build-tools/37.0.0" ]] || NEED_SDK+=("build-tools;37.0.0")
  [[ -d "$ANDROID_SDK_DIR/build-tools/36.0.0" ]] || NEED_SDK+=("build-tools;36.0.0")
  if (( ${#NEED_SDK[@]} > 0 )); then
    yes | sdkmanager --licenses >/dev/null 2>&1 || true
    sdkmanager "${NEED_SDK[@]}"
  fi
fi

mkdir -p "$HOME/.gradle/init.d"
cat << 'EOF' > "$HOME/.gradle/init.d/maven-central-mirror.init.gradle.kts"
beforeSettings {
    pluginManagement.repositories.configureEach {
        if (this is MavenArtifactRepository && url.host == "repo.maven.apache.org") {
            setUrl("https://maven-central.storage-download.googleapis.com/maven2/")
        }
    }
    dependencyResolutionManagement.repositories.configureEach {
        if (this is MavenArtifactRepository && url.host == "repo.maven.apache.org") {
            setUrl("https://maven-central.storage-download.googleapis.com/maven2/")
        }
    }
}
EOF

if [[ -x "$REPO_ROOT/android/gradlew" ]]; then
  (cd "$REPO_ROOT/android" && ./gradlew --version --no-daemon >/dev/null)
fi

# 7. Persist toolchain exports idempotently in ~/.bashrc
add_bashrc_line 'export CC=gcc-14'
add_bashrc_line 'export CXX=g++-14'
add_bashrc_line 'export PATH="$HOME/.venvs/7zlaf/bin:$HOME/.local/bin:$PATH"'
