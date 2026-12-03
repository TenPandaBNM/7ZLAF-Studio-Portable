#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
STAGE=""
CREATED_DEFAULT_STAGE_PARENT=0
STAGE_PARENT_RAW="${ZLAF_LAUNCHER_TEST_STAGE:-}"
if [[ -z "$STAGE_PARENT_RAW" ]]; then
  STAGE_PARENT_RAW="$ROOT/build"
  if [[ ! -e "$STAGE_PARENT_RAW" && ! -L "$STAGE_PARENT_RAW" ]]; then
    CREATED_DEFAULT_STAGE_PARENT=1
  fi
fi
if { [[ -e "$STAGE_PARENT_RAW" ]] || [[ -L "$STAGE_PARENT_RAW" ]]; } && [[ ! -d "$STAGE_PARENT_RAW" ]]; then
  echo "Launcher test staging parent $STAGE_PARENT_RAW exists and is not a directory." >&2
  exit 1
fi
mkdir -p -- "$STAGE_PARENT_RAW"
STAGE_PARENT="$(cd "$STAGE_PARENT_RAW" && pwd -P)"
STAGE_PARENT="${STAGE_PARENT%/}"
if [[ -z "$STAGE_PARENT" ]]; then
  echo "Refusing to create launcher test staging directory directly under /." >&2
  exit 1
fi

cleanup_stage() {
  if [[ -n "${STAGE:-}" && ! -L "$STAGE" && -d "$STAGE" ]]; then
    case "$STAGE" in
      "$STAGE_PARENT"/.zlaf-launcher-test.*)
        rm -rf -- "$STAGE"
        ;;
    esac
  fi
  if [[ "$CREATED_DEFAULT_STAGE_PARENT" -eq 1 && -d "$STAGE_PARENT" && ! -L "$STAGE_PARENT" ]]; then
    rmdir "$STAGE_PARENT" 2>/dev/null || true
  fi
}
trap cleanup_stage EXIT

for attempt in $(seq 1 1000); do
  candidate="$STAGE_PARENT/.zlaf-launcher-test.$$.$attempt.${RANDOM:-0}"
  if [[ ! -e "$candidate" && ! -L "$candidate" ]] && (umask 077 && mkdir -- "$candidate") 2>/dev/null; then
    STAGE="$candidate"
    break
  fi
done
if [[ -z "$STAGE" ]]; then
  echo "Failed to create a unique launcher test staging directory in $STAGE_PARENT." >&2
  exit 1
fi
mkdir -p -- "$STAGE/usr/lib/zlaf-studio" "$STAGE/flatpak-root/app/lib/zlaf-studio"
cp "$ROOT/appimage/AppRun" "$STAGE/AppRun"
chmod +x "$STAGE/AppRun"
sed "s|/app/lib/zlaf-studio/7ZLAF Studio|$STAGE/flatpak-root/app/lib/zlaf-studio/7ZLAF Studio|g" "$ROOT/flatpak/zlaf-studio-launcher" > "$STAGE/zlaf-studio-launcher"
chmod +x "$STAGE/zlaf-studio-launcher"

for stub in "$STAGE/usr/lib/zlaf-studio/7ZLAF Studio" "$STAGE/flatpak-root/app/lib/zlaf-studio/7ZLAF Studio"; do
  printf '%s\n' '#!/bin/sh' 'set -eu' 'test "${QT_QPA_PLATFORM:-}" = wayland' 'if [ -z "${WAYLAND_DISPLAY:-}${WAYLAND_SOCKET:-}" ]; then test -S "${XDG_RUNTIME_DIR:-/nonexistent}/wayland-0"; fi' 'test -z "${DISPLAY:-}"' 'for a in "$@"; do case "$a" in -*) exit 3 ;; esac; done' > "$stub"
  chmod +x "$stub"
done

for launcher in "$STAGE/AppRun" "$STAGE/zlaf-studio-launcher"; do
  for option in '' --qt-preview; do
    if [[ -z "$option" ]]; then
      WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher"
    else
      WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher" "$option"
    fi
  done
  WAYLAND_DISPLAY=wayland-test DISPLAY=:99 QT_QPA_PLATFORM=xcb "$launcher" "$STAGE/example.7zlaf"
  if [[ -S "${XDG_RUNTIME_DIR:-/nonexistent}/wayland-0" ]]; then
    env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET "$launcher"
  fi
  if env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET XDG_RUNTIME_DIR="$STAGE" "$launcher" >/dev/null 2>&1; then
    echo "Launcher $launcher accepted a missing Wayland session." >&2
    exit 1
  fi
  if WAYLAND_DISPLAY=wayland-test "$launcher" --classic >/dev/null 2>&1; then
    echo "Launcher $launcher accepted the X11 classic app." >&2
    exit 1
  fi
  if WAYLAND_DISPLAY=wayland-test "$launcher" -platform xcb >/dev/null 2>&1; then
    echo "Launcher $launcher accepted an X11 platform override." >&2
    exit 1
  fi
  if WAYLAND_DISPLAY=wayland-test "$launcher" "$STAGE/example.7zlaf" -platform xcb >/dev/null 2>&1; then
    echo "Launcher $launcher accepted a trailing X11 platform override." >&2
    exit 1
  fi
done

if [[ "${ZLAF_SKIP_NESTED_STAGE_TEST:-0}" != 1 ]]; then
  NESTED_PARENT="$STAGE/nested-launcher-parent"
  mkdir -p -- "$NESTED_PARENT/.zlaf-launcher-test.preexisting"
  printf '%s\n' 'keep-launcher-parent' > "$NESTED_PARENT/keep.txt"
  printf '%s\n' 'keep-launcher-sibling' > "$NESTED_PARENT/.zlaf-launcher-test.preexisting/sibling.txt"
  ZLAF_SKIP_NESTED_STAGE_TEST=1 ZLAF_LAUNCHER_TEST_STAGE="$NESTED_PARENT" bash "$ROOT/test_wayland_launcher.sh" >/dev/null
  test -f "$NESTED_PARENT/keep.txt"
  test -f "$NESTED_PARENT/.zlaf-launcher-test.preexisting/sibling.txt"
  nested_count="$(find "$NESTED_PARENT" -mindepth 1 -maxdepth 1 | wc -l | tr -d '[:space:]')"
  if [[ "$nested_count" != 2 ]]; then
    echo "Launcher test leaked or deleted entries in ZLAF_LAUNCHER_TEST_STAGE (count=$nested_count)." >&2
    exit 1
  fi

  NOT_A_DIR="$STAGE/not-a-dir.txt"
  printf '%s\n' 'precious-file' > "$NOT_A_DIR"
  if ZLAF_SKIP_NESTED_STAGE_TEST=1 ZLAF_LAUNCHER_TEST_STAGE="$NOT_A_DIR" bash "$ROOT/test_wayland_launcher.sh" >/dev/null 2>&1; then
    echo "Launcher test accepted a regular file as ZLAF_LAUNCHER_TEST_STAGE." >&2
    exit 1
  fi
  test "$(cat "$NOT_A_DIR")" = "precious-file"

  if ZLAF_BUILD_ROOT="$NOT_A_DIR" bash "$ROOT/build_linux_flatpak.sh" >/dev/null 2>&1; then
    echo "Flatpak build accepted a regular file as ZLAF_BUILD_ROOT." >&2
    exit 1
  fi
  test "$(cat "$NOT_A_DIR")" = "precious-file"
  for unsafe_build_root in / "$ROOT" "$ROOT/.."; do
    if ZLAF_BUILD_ROOT="$unsafe_build_root" bash "$ROOT/build_linux_flatpak.sh" >/dev/null 2>&1; then
      echo "Flatpak build accepted unsafe ZLAF_BUILD_ROOT=$unsafe_build_root." >&2
      exit 1
    fi
  done

  if [[ "$(uname -m)" == x86_64 ]]; then
    MOCK_INPUT="$STAGE/mock-flatpak-input"
    mkdir -p -- \
      "$MOCK_INPUT/app/_internal/PySide6" \
      "$MOCK_INPUT/app/_internal/hardware/licenses" \
      "$MOCK_INPUT/app/_internal/libs"
    printf '%s\n' '#!/bin/sh' 'exit 0' > "$MOCK_INPUT/app/7ZLAF Studio"
    chmod +x "$MOCK_INPUT/app/7ZLAF Studio"
    printf '%s\n' 'icon' > "$MOCK_INPUT/zlaf-studio-icon.png"
    printf '%s\n' '<html></html>' > "$MOCK_INPUT/app/_internal/full-changelog.html"
    printf '%s\n' 'art' > "$MOCK_INPUT/app/_internal/default-album-art.png"
    printf '%s\n' '#!/bin/sh' 'exit 0' > "$MOCK_INPUT/app/_internal/hardware/zlaf-hwinfo"
    chmod +x "$MOCK_INPUT/app/_internal/hardware/zlaf-hwinfo"
    printf '%s\n' 'so' > "$MOCK_INPUT/app/_internal/libs/_7zlaf_fast.so"
    printf '%s\n' 'mit' > "$MOCK_INPUT/app/_internal/hardware/licenses/lfreist-hwinfo-MIT.txt"
    printf '%s\n' 'bsd' > "$MOCK_INPUT/app/_internal/hardware/licenses/PCI-IDS-LICENSE.txt"
    printf '%s\n' 'src' > "$MOCK_INPUT/app/_internal/hardware/licenses/pci.ids-source.txt"

    APPIMAGE_STAGE_PARENT="$STAGE/custom-appimage-stage"
    mkdir -p -- "$APPIMAGE_STAGE_PARENT/appimage-stage.keep"
    printf '%s\n' 'keep-parent-file' > "$APPIMAGE_STAGE_PARENT/keep.txt"
    printf '%s\n' 'keep-sibling-stage' > "$APPIMAGE_STAGE_PARENT/appimage-stage.keep/nested.txt"

    MOCK_TOOL="$STAGE/mock-appimagetool"
    printf '%s\n' \
      '#!/usr/bin/env bash' \
      'set -euo pipefail' \
      'appdir="$1"' \
      'out="$2"' \
      'stage_parent_canon="$(cd "$EXPECTED_STAGE_PARENT" && pwd -P)"' \
      'stage_dir="$(dirname "$appdir")"' \
      'case "$stage_dir" in "$stage_parent_canon"/appimage-stage.*) ;; *) echo "Unexpected stage_dir: $stage_dir" >&2; exit 11 ;; esac' \
      'test "$stage_dir" != "$stage_parent_canon/appimage-stage.keep"' \
      'test -f "$EXPECTED_STAGE_PARENT/keep.txt"' \
      'test -f "$EXPECTED_STAGE_PARENT/appimage-stage.keep/nested.txt"' \
      'test -x "$appdir/usr/lib/zlaf-studio/7ZLAF Studio"' \
      'test ! -e "$appdir/usr/lib/zlaf-qt-preview"' \
      'test -x "$appdir/AppRun"' \
      'test -f "$appdir/com.github.TenPandaBNM.ZLAFStudio.desktop"' \
      'test -f "$appdir/com.github.TenPandaBNM.ZLAFStudio.png"' \
      'if [[ "${MOCK_APPIMAGETOOL_FAIL:-0}" == 1 ]]; then exit 17; fi' \
      'printf "%s\n" "mock-appimage-binary" > "$out"' \
      > "$MOCK_TOOL"
    chmod +x "$MOCK_TOOL"

    MOCK_OUT="$APPIMAGE_STAGE_PARENT/out/test.AppImage"
    EXPECTED_STAGE_PARENT="$APPIMAGE_STAGE_PARENT" \
      ZLAF_APPIMAGE_INPUT="$MOCK_INPUT" \
      ZLAF_APPIMAGE_STAGE="$APPIMAGE_STAGE_PARENT" \
      ZLAF_APPIMAGE_OUTPUT="$MOCK_OUT" \
      APPIMAGETOOL="$MOCK_TOOL" \
      bash "$ROOT/build_linux_appimage.sh" >/dev/null
    test "$(cat "$MOCK_OUT")" = "mock-appimage-binary"
    test "$(cat "$APPIMAGE_STAGE_PARENT/keep.txt")" = "keep-parent-file"
    test "$(cat "$APPIMAGE_STAGE_PARENT/appimage-stage.keep/nested.txt")" = "keep-sibling-stage"
    stage_entries="$(find "$APPIMAGE_STAGE_PARENT" -mindepth 1 -maxdepth 1 | wc -l | tr -d '[:space:]')"
    if [[ "$stage_entries" != 3 ]]; then
      echo "AppImage build leaked or deleted entries in ZLAF_APPIMAGE_STAGE on success (count=$stage_entries)." >&2
      exit 1
    fi

    if EXPECTED_STAGE_PARENT="$APPIMAGE_STAGE_PARENT" \
      MOCK_APPIMAGETOOL_FAIL=1 \
      ZLAF_APPIMAGE_INPUT="$MOCK_INPUT" \
      ZLAF_APPIMAGE_STAGE="$APPIMAGE_STAGE_PARENT" \
      ZLAF_APPIMAGE_OUTPUT="$STAGE/fail.AppImage" \
      APPIMAGETOOL="$MOCK_TOOL" \
      bash "$ROOT/build_linux_appimage.sh" >/dev/null 2>&1; then
      echo "AppImage build unexpectedly succeeded when appimagetool failed." >&2
      exit 1
    fi
    test ! -e "$STAGE/fail.AppImage"
    test "$(cat "$APPIMAGE_STAGE_PARENT/keep.txt")" = "keep-parent-file"
    test "$(cat "$APPIMAGE_STAGE_PARENT/appimage-stage.keep/nested.txt")" = "keep-sibling-stage"
    stage_entries_after_fail="$(find "$APPIMAGE_STAGE_PARENT" -mindepth 1 -maxdepth 1 | wc -l | tr -d '[:space:]')"
    if [[ "$stage_entries_after_fail" != 3 ]]; then
      echo "AppImage build leaked or deleted entries in ZLAF_APPIMAGE_STAGE on failure (count=$stage_entries_after_fail)." >&2
      exit 1
    fi

    if ZLAF_APPIMAGE_INPUT="$MOCK_INPUT" \
      ZLAF_APPIMAGE_STAGE="$NOT_A_DIR" \
      ZLAF_APPIMAGE_OUTPUT="$STAGE/file-stage.AppImage" \
      APPIMAGETOOL="$MOCK_TOOL" \
      bash "$ROOT/build_linux_appimage.sh" >/dev/null 2>&1; then
      echo "AppImage build accepted a regular file as ZLAF_APPIMAGE_STAGE." >&2
      exit 1
    fi
    test "$(cat "$NOT_A_DIR")" = "precious-file"
  fi
fi

echo 'Wayland-only launcher and safe staging checks passed.'
