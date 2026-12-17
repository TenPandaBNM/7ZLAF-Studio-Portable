#!/usr/bin/env bash
# Runs inside the zlaf-linux-builder image (see Dockerfile / README.md).
#
# Source selection:
#   ZLAF_GIT_REF=<branch|tag>  clone that ref from ZLAF_GIT_URL (default: public GitHub repo)
#   otherwise                  copy the working tree mounted read-only at /src
# Outputs (binary, AppImage, logs) are copied to /out.
set -euo pipefail

GIT_URL="${ZLAF_GIT_URL:-https://github.com/TenPandaBNM/7ZLAF-Studio-Portable.git}"
SRC=/work/src
BUILD=/work/build-slint-linux
OUT=/out
mkdir -p "$OUT"

if [[ -n "${ZLAF_GIT_REF:-}" ]]; then
  if [[ -d "$SRC/.git" ]]; then
    git -C "$SRC" fetch --depth 1 origin "$ZLAF_GIT_REF"
    git -C "$SRC" checkout -f FETCH_HEAD
  else
    rm -rf "$SRC"
    git clone --depth 1 --branch "$ZLAF_GIT_REF" "$GIT_URL" "$SRC"
  fi
  echo "Source: $GIT_URL @ $ZLAF_GIT_REF ($(git -C "$SRC" rev-parse --short HEAD))"
else
  [[ -d /src ]] || { echo "Mount a source tree at /src or set ZLAF_GIT_REF." >&2; exit 2; }
  mkdir -p "$SRC"
  tar -C /src \
      --exclude='./.git' --exclude='./build' --exclude='./build-*' \
      --exclude='./packaging/*/dist' --exclude='./packaging/*/build' \
      --exclude='./android' --exclude='./.flatpak-builder' \
      -cf - . | tar -C "$SRC" -xf -
  # Windows checkouts (core.autocrlf) carry CRLF in files .gitattributes does not pin.
  find "$SRC" -type f \( -name '*.py' -o -name '*.cmake' -o -name 'CMakeLists.txt' \) \
      -exec sed -i 's/\r$//' {} +
  echo "Source: /src working tree snapshot"
fi

cd "$SRC"
xvfb-run -a python3 scripts/build.py --ui slint --test --build-dir "$BUILD" 2>&1 | tee "$OUT/linux-build.log"

"$BUILD/7zlaf-studio" --version 2>&1 | tee "$OUT/linux-version.txt" || true
xvfb-run -a "$BUILD/7zlaf-studio" --self-test 2>&1 | tee "$OUT/linux-self-test.log"
install -Dm755 "$BUILD/7zlaf-studio" "$OUT/7zlaf-studio"
install -Dm755 "$BUILD/7zlaf-cli" "$OUT/7zlaf-cli"

if [[ "${ZLAF_SKIP_APPIMAGE:-0}" != "1" ]]; then
  ZLAF_BUILD_DIR="$BUILD" ZLAF_AUDIT_OUT_DIR="$OUT/linux-audit" \
    APPIMAGETOOL=/usr/local/bin/appimagetool \
    bash packaging/linux/build_linux_appimage.sh 2>&1 | tee "$OUT/linux-appimage.log"
  cp -f packaging/linux/dist/*.AppImage "$OUT/"
  APPIMAGE="$(ls -1 "$OUT"/*.AppImage | head -n 1)"
  xvfb-run -a "$APPIMAGE" --self-test 2>&1 | tee "$OUT/linux-appimage-self-test.log"
  (cd "$OUT" && sha256sum ./*.AppImage > SHA256SUMS-linux.txt)
fi
echo "Artifacts in $OUT:"
ls -la "$OUT"
