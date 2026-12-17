#!/usr/bin/env bash
# GUI smoke test for the 7ZLAF Studio AppImage inside a running linuxserver/webtop
# desktop container (KDE / GNOME). Run as the desktop user, e.g.:
#   docker cp webtop_smoke.sh linux-kubuntu:/tmp/
#   docker cp 7ZLAF-Studio-*.AppImage linux-kubuntu:/tmp/zlaf.AppImage
#   docker exec -u abc linux-kubuntu bash /tmp/webtop_smoke.sh /tmp/zlaf.AppImage /tmp/zlaf-smoke
# Settings are isolated under the output dir (XDG_CONFIG_HOME), never the desktop user's.
set -u
APP="${1:?usage: webtop_smoke.sh <AppImage> [out-dir] [pages...]}"
OUT="${2:-/tmp/zlaf-smoke}"
shift 2 2>/dev/null || shift $#
PAGES=("$@")
[[ ${#PAGES[@]} -gt 0 ]] || PAGES=(player settings add-files)
mkdir -p "$OUT"
chmod +x "$APP" 2>/dev/null || true
export APPIMAGE_EXTRACT_AND_RUN=1 XDG_CONFIG_HOME="$OUT/config"

# Adopt the live desktop session's environment (display, Wayland socket, D-Bus).
for proc in plasmashell gnome-shell kwin_wayland kwin_x11 labwc xfce4-session openbox selkies-desktop Xwayland; do
  pid="$(pgrep -u "$(id -u)" -x "$proc" | head -n 1)"
  [[ -z "$pid" ]] && pid="$(pgrep -x "$proc" | head -n 1)"
  [[ -n "$pid" && -r "/proc/$pid/environ" ]] || continue
  while IFS= read -r -d '' kv; do
    case "$kv" in
      DISPLAY=*|WAYLAND_DISPLAY=*|XDG_RUNTIME_DIR=*|DBUS_SESSION_BUS_ADDRESS=*|XDG_CURRENT_DESKTOP=*|XDG_SESSION_TYPE=*|XAUTHORITY=*)
        export "$kv" ;;
    esac
  done < "/proc/$pid/environ"
  SESSION_PROC="$proc"
  break
done

shot() {
  local file="$1"
  if command -v spectacle >/dev/null; then spectacle -b -n -f -o "$file" >/dev/null 2>&1 && return 0; fi
  if command -v gnome-screenshot >/dev/null; then gnome-screenshot -f "$file" >/dev/null 2>&1 && return 0; fi
  if [[ -n "${WAYLAND_DISPLAY:-}" ]] && command -v grim >/dev/null; then grim "$file" >/dev/null 2>&1 && return 0; fi
  if command -v import >/dev/null; then import -display "${DISPLAY:-:1}" -window root "$file" >/dev/null 2>&1 && return 0; fi
  if command -v xwd >/dev/null && command -v convert >/dev/null; then
    xwd -display "${DISPLAY:-:1}" -root -silent | convert xwd:- "$file" >/dev/null 2>&1 && return 0
  fi
  return 1
}

{
  echo "=== $(. /etc/os-release; echo "$PRETTY_NAME") host=$(cat /etc/hostname) $(date -Is)"
  echo "session_proc=${SESSION_PROC:-none} XDG_CURRENT_DESKTOP=${XDG_CURRENT_DESKTOP:-} XDG_SESSION_TYPE=${XDG_SESSION_TYPE:-}"
  echo "DISPLAY=${DISPLAY:-} WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-} XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-}"
  printf 'picker helpers:'; for t in kdialog zenity yad qarma; do command -v "$t" >/dev/null && printf ' %s' "$t"; done; echo
  printf 'screenshot tools:'; for t in spectacle gnome-screenshot grim import xwd; do command -v "$t" >/dev/null && printf ' %s' "$t"; done; echo

  echo "--- --self-test"
  timeout 120s "$APP" --self-test > "$OUT/self-test.log" 2>&1
  echo "self_test_exit=$?"; tail -n 3 "$OUT/self-test.log"

  for page in "${PAGES[@]}"; do
    echo "--- GUI page=$page"
    ZLAF_SCREENSHOT_PAGE="$page" "$APP" > "$OUT/gui-$page.log" 2>&1 &
    app_pid=$!
    sleep "${ZLAF_SMOKE_WAIT:-12}"
    if kill -0 "$app_pid" 2>/dev/null; then
      echo "alive_after_wait=yes"
      if shot "$OUT/$page.png"; then echo "screenshot=$OUT/$page.png"; else echo "screenshot=unavailable"; fi
      pgrep -a -f 'kdialog|zenity|yad|qarma' | grep -v pgrep | sed 's/^/picker_process: /'
      pkill -f 'kdialog --get|zenity --file-selection|yad --file|qarma --file' 2>/dev/null
      kill "$app_pid" 2>/dev/null; sleep 1; kill -9 "$app_pid" 2>/dev/null
    else
      wait "$app_pid"; echo "alive_after_wait=no exit=$?"
    fi
    pkill -f 'squashfs-root|appimage_extracted' 2>/dev/null
    grep -iE 'panic|error|fail|picker|glass|compositor|wayland|x11' "$OUT/gui-$page.log" | head -n 15
  done
  echo "DONE"
} 2>&1 | tee "$OUT/summary.txt"
