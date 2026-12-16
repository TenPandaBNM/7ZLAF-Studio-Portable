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

# 2. Install system packages (C++23 toolchain, Slint/X11/audio, JDK 17, packaging tools)
APT_PACKAGES=(
  openjdk-17-jdk-headless
  gcc-14
  g++-14
  cmake
  ninja-build
  pkg-config
  libfontconfig1-dev
  libfreetype-dev
  libxkbcommon-dev
  libxkbcommon-x11-dev
  libxcb-shape0-dev
  libxcb-xfixes0-dev
  libxcb-render0-dev
  libxcb1-dev
  libx11-dev
  libasound2-dev
  libcurl4-openssl-dev
  liblzma-dev
  ffmpeg
  p7zip-full
  flatpak
  flatpak-builder
  python3
  python3-numpy
  python3-pil
  xvfb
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

# 2b. Install Rust (required for Slint FetchContent / --ui slint|auto)
if ! command -v rustc >/dev/null 2>&1 || ! command -v cargo >/dev/null 2>&1; then
  curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y
  # shellcheck disable=SC1090
  source "$HOME/.cargo/env" 2>/dev/null || export PATH="$HOME/.cargo/bin:$PATH"
fi
add_bashrc_line 'export PATH="$HOME/.cargo/bin:$PATH"'

# 3. Install Python 3.15.2 via uv and provision project virtualenv (stdlib + test runner)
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

# Lightweight test helpers (no legacy/python_classic requirements / mutagen)
uv pip install --python "$VENV_DIR/bin/python" numpy pillow

# 4. Pre-build C++23 lfreist/hwinfo helper cache outside the git working tree
HWINFO_BUILDER="$REPO_ROOT/third_party/hwinfo/build_hwinfo.py"
if [[ -f "$HWINFO_BUILDER" && ! -x "$HOME/.cache/7zlaf-hwinfo/zlaf-hwinfo" ]]; then
  CC=gcc-14 CXX=g++-14 "$VENV_DIR/bin/python" "$HWINFO_BUILDER" \
    --build-dir "$HOME/.cache/7zlaf-hwinfo-build" \
    --output-dir "$HOME/.cache/7zlaf-hwinfo"
fi

# 5. Configure Android SDK & Gradle Maven Central GCS mirror (avoids repo.maven.apache.org HTTP 429s)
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

# 6. Persist toolchain exports idempotently in ~/.bashrc
add_bashrc_line 'export CC=gcc-14'
add_bashrc_line 'export CXX=g++-14'
add_bashrc_line 'export PATH="$HOME/.venvs/7zlaf/bin:$HOME/.local/bin:$PATH"'

# 7. Fast changelog JSON sanity check (Phase 5.1)
"$VENV_DIR/bin/python" "$REPO_ROOT/scripts/sync_changelog.py" --ref HEAD --check
