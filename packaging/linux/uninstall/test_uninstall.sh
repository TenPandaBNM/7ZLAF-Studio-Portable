#!/usr/bin/env bash
# Hermetic tests for 7ZLAF-Studio-Uninstall.sh: a fake HOME, fake /opt and /usr/local,
# and a fake flatpak that records every call. Nothing outside a temp folder is touched.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOOL="$HERE/7ZLAF-Studio-Uninstall.sh"
APP_ID="com.github.TenPandaBNM.ZLAFStudio"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/zlaf-uninstall-test.XXXXXX")"
trap 'rm -rf -- "$WORK"' EXIT

FAILURES=0
pass() { printf 'ok   %s\n' "$1"; }
fail() {
  printf 'FAIL %s\n' "$1" >&2
  FAILURES=$((FAILURES + 1))
}
check() { # DESCRIPTION COMMAND...
  local what=$1
  shift
  if "$@"; then pass "$what"; else fail "$what"; fi
}
exists() { [[ -e $1 || -L $1 ]]; }
missing() { ! exists "$1"; }
installed() { grep -q "^$1 " "$FAKE/flatpak-state"; }
not_installed() { ! installed "$1"; }
has_remote() { grep -qxF "$1" "$FAKE/flatpak-remotes"; }
no_remote() { ! has_remote "$1"; }
contains() { grep -qF -- "$2" "$1"; }
lacks() { ! grep -qF -- "$2" "$1"; }
output_has() { grep -qF -- "$1" <<<"$OUT"; }
output_lacks() { ! output_has "$1"; }

fake_appimage() { # PATH: ELF header with the AppImage type 2 magic
  mkdir -p "$(dirname "$1")"
  printf '\177ELF\002\001\001\000AI\002' >"$1"
  head -c 256 /dev/zero >>"$1"
  chmod +x "$1"
}

desktop() { # PATH NAME EXEC [EXTRA_LINE]
  mkdir -p "$(dirname "$1")"
  printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\n%s\n' "$2" "$3" "${4:-}" >"$1"
}

setup() {
  rm -rf -- "$WORK/case"
  ROOT="$WORK/case"
  H="$ROOT/home/tester"
  SYS="$ROOT/sys"
  FAKE="$ROOT/fake"
  mkdir -p "$H" "$SYS/opt" "$SYS/usr/local/bin" "$SYS/usr/local/share/applications" "$FAKE/bin" "$ROOT/tmp"

  cat >"$FAKE/bin/flatpak" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
printf '%s\n' "$*" >>"$FAKE_DIR/flatpak-calls"
cmd=$1
shift
scope=user kind="" columns=application args=()
for a in "$@"; do
  case $a in
    --user) scope=user ;;
    --system) scope=system ;;
    --app) kind=app ;;
    --runtime) kind=runtime ;;
    --columns=*) columns=${a#--columns=} ;;
    -y | --*) ;;
    *) args+=("$a") ;;
  esac
done
# state lines: SCOPE KIND ID ARCH BRANCH ORIGIN
state="$FAKE_DIR/flatpak-state" remotes="$FAKE_DIR/flatpak-remotes"
case $cmd in
  list)
    awk -v s="$scope" -v k="$kind" -v cols="$columns" '
      BEGIN { n = split(cols, c, ","); f["application"] = 3; f["arch"] = 4; f["branch"] = 5; f["origin"] = 6 }
      $1 == s && (k == "" || $2 == k) {
        out = ""; for (i = 1; i <= n; i++) out = out (i > 1 ? "\t" : "") $(f[c[i]]); print out
      }' "$state"
    ;;
  remotes) awk -v s="$scope" '$1 == s { print $2 }' "$remotes" ;;
  uninstall)
    for ref in "${args[@]}"; do
      IFS=/ read -r k id arch branch <<<"$ref"
      line=$(awk -v s="$scope" -v k="$k" -v id="$id" -v a="$arch" -v b="$branch" \
        '$1 == s && $2 == k && $3 == id && $4 == a && $5 == b' "$state")
      [[ -n $line ]] || { echo "error: $ref not installed" >&2; exit 1; }
      origin=${line##* }
      awk -v s="$scope" -v id="$id" -v a="$arch" -v b="$branch" \
        '!($1 == s && ($3 == id || $3 == id ".Locale") && $4 == a && $5 == b)' "$state" >"$state.new"
      mv "$state.new" "$state"
      # Like flatpak, prune a bundle origin remote once nothing installed uses it.
      if [[ $origin == *-origin ]] && ! awk -v s="$scope" -v o="$origin" '$1 == s && $6 == o { f = 1 } END { exit !f }' "$state"; then
        awk -v r="$scope $origin" '$0 != r' "$remotes" >"$remotes.new" && mv "$remotes.new" "$remotes"
      fi
    done
    ;;
  remote-delete)
    awk -v r="$scope ${args[0]}" '$0 != r' "$remotes" >"$remotes.new" && mv "$remotes.new" "$remotes"
    ;;
  *) echo "fake flatpak: unsupported command $cmd" >&2; exit 1 ;;
esac
EOF
  printf '#!/bin/sh\nexit 1\n' >"$FAKE/bin/pgrep"
  chmod +x "$FAKE/bin/flatpak" "$FAKE/bin/pgrep"

  cat >"$FAKE/flatpak-state" <<EOF
user app $APP_ID x86_64 stable zlafstudio-origin
user runtime $APP_ID.Locale x86_64 stable zlafstudio-origin
user app org.example.Unrelated x86_64 stable unrelated-origin
user app ${APP_ID}Beta x86_64 stable flathub
user app org.thirdparty.ZLAFStudio x86_64 stable zlafstudio-2-origin
system app $APP_ID x86_64 beta flathub
system runtime $APP_ID.Debug x86_64 beta flathub
system runtime org.freedesktop.Platform x86_64 25.08 flathub
EOF
  # zlafstudio-1-origin is left over from a failed bundle install; zlafstudio-2-origin belongs
  # to another vendor's app that happens to end in .ZLAFStudio.
  cat >"$FAKE/flatpak-remotes" <<EOF
user flathub
user zlafstudio-origin
user unrelated-origin
user zlafstudio-2-origin
system flathub
system zlafstudio-1-origin
EOF
  : >"$FAKE/flatpak-calls"

  local apps="$H/.local/share/applications"
  DL_APPIMAGE="$H/Downloads/7ZLAF-Studio-0.0.6.2-b4-x86_64.AppImage"
  AIL_APPIMAGE="$H/Applications/7ZLAF-Studio-0.0.6.1-beta6-x86_64_abc123.AppImage"
  OPT_APPIMAGE="$SYS/opt/7zlaf/7ZLAF-Studio.AppImage"
  fake_appimage "$DL_APPIMAGE"
  fake_appimage "$AIL_APPIMAGE"
  fake_appimage "$OPT_APPIMAGE"
  fake_appimage "$H/Downloads/7ZLAF-Studio-0.0.6.0-x86_64.AppImage"
  fake_appimage "$H/Applications/Other-Tool.AppImage"
  printf 'not an appimage\n' >"$H/Applications/7zlaf-readme.AppImage"
  mkdir -p "$H/.local/bin"
  ln -s "$AIL_APPIMAGE" "$H/.local/bin/7zlaf-studio"
  ln -s "$H/Applications/Other-Tool.AppImage" "$H/.local/bin/other-tool"

  desktop "$apps/$APP_ID.desktop" "7ZLAF Studio" "\"$DL_APPIMAGE\" %F" "StartupWMClass=$APP_ID"
  desktop "$apps/appimagekit_abc123-7ZLAF_Studio.desktop" "7ZLAF Studio" "$AIL_APPIMAGE %U" \
    "Icon=appimagekit_abc123_$APP_ID"
  desktop "$apps/7zlaf-notes.desktop" "My 7zlaf listening notes" "gedit %F"
  desktop "$apps/org.example.Unrelated.desktop" "Unrelated" "unrelated %F"
  desktop "$H/Desktop/7ZLAF Studio.desktop" "7ZLAF Studio" "\"$DL_APPIMAGE\" %F"
  desktop "$SYS/usr/local/share/applications/7zlaf-studio.desktop" "7ZLAF Studio" "$OPT_APPIMAGE %F"

  mkdir -p "$H/.local/share/mime/packages" "$H/.local/share/icons/hicolor/256x256/apps"
  printf '<mime-info><mime-type type="application/x-7zlaf"/></mime-info>\n' \
    >"$H/.local/share/mime/packages/$APP_ID.xml"
  printf '<mime-info><mime-type type="application/x-example"/></mime-info>\n' \
    >"$H/.local/share/mime/packages/org.example.Unrelated.xml"
  for icon in "$APP_ID.png" "appimagekit_abc123_$APP_ID.png" "org.example.Unrelated.png"; do
    printf 'png' >"$H/.local/share/icons/hicolor/256x256/apps/$icon"
  done

  mkdir -p "$H/.config"
  cat >"$H/.config/mimeapps.list" <<EOF
[Default Applications]
application/x-7zlaf=$APP_ID.desktop;
audio/flac=org.example.Unrelated.desktop;$APP_ID.desktop;

[Added Associations]
audio/ogg=appimagekit_abc123-7ZLAF_Studio.desktop;org.example.Unrelated.desktop;
text/plain=org.example.Unrelated.desktop;
EOF
  cat >"$H/.config/unrelated-only.expected" <<EOF
[Default Applications]
audio/flac=org.example.Unrelated.desktop;

[Added Associations]
audio/ogg=org.example.Unrelated.desktop;
text/plain=org.example.Unrelated.desktop;
EOF
  printf '[Default Applications]\ntext/plain=org.example.Unrelated.desktop;\n' >"$apps/mimeapps.list"

  mkdir -p "$H/.config/7zlaf" "$H/.config/7ZLAF Studio" "$H/.config/unrelated" "$H/.cache/7zlaf-hwinfo" \
    "$H/.var/app/$APP_ID/config" "$H/.var/app/org.example.Unrelated" "$H/Music"
  printf '{}' >"$H/.config/7zlaf/settings.json"
  printf '[General]\n' >"$H/.config/7ZLAF Studio/Qt Preview.conf"
  printf 'x' >"$H/.var/app/$APP_ID/config/state"
  printf 'pcm' >"$H/Music/song.7zlaf"

  chmod 0640 "$H/.config/mimeapps.list"
}

run_tool() { # ARGS... -> sets RC and OUT
  set +e
  OUT=$(env -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_CACHE_HOME -u XDG_STATE_HOME -u SUDO_USER \
    -u APPIMAGE -u APPDIR -u ZLAF_UNINSTALL_FORCE_TUI HOME="$H" TMPDIR="$ROOT/tmp" PATH="$FAKE/bin:$PATH" FAKE_DIR="$FAKE" \
    ZLAF_UNINSTALL_SYSROOT="$SYS" bash "$TOOL" "$@" </dev/null 2>&1)
  RC=$?
  set -e
  printf '%s\n' "$OUT" >>"$WORK/output.log"
}

run_tui() { # KEYS [ARGS...] -> drives the interactive TUI with KEYS on stdin; sets RC and OUT
  local keys=$1
  shift
  set +e
  OUT=$(printf '%s' "$keys" | env -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_CACHE_HOME -u XDG_STATE_HOME -u SUDO_USER \
    -u APPIMAGE -u APPDIR HOME="$H" TMPDIR="$ROOT/tmp" PATH="$FAKE/bin:$PATH" FAKE_DIR="$FAKE" \
    ZLAF_UNINSTALL_SYSROOT="$SYS" ZLAF_UNINSTALL_FORCE_TUI=1 NO_COLOR=1 LANG=C \
    bash "$TOOL" "$@" 2>&1)
  RC=$?
  set -e
  printf '%s\n' "$OUT" >>"$WORK/output.log"
}

snapshot() {
  (cd "$ROOT" && find home sys fake/flatpak-state fake/flatpak-remotes -print0 | sort -z | xargs -0 ls -ld --time-style=+%s 2>/dev/null &&
    find home sys -type f -print0 | sort -z | xargs -0 cat | cksum)
}

kept_unrelated() {
  check "unrelated Flatpak app kept" installed "user app org.example.Unrelated x86_64 stable"
  check "look-alike Flatpak app ID kept" installed "user app ${APP_ID}Beta x86_64 stable"
  check "shared Flatpak runtime kept" installed "system runtime org.freedesktop.Platform x86_64 25.08"
  check "flathub remotes kept" has_remote "user flathub"
  check "unrelated app's origin remote kept" has_remote "user unrelated-origin"
  check "look-alike app's zlafstudio-2-origin remote kept" has_remote "user zlafstudio-2-origin"
  check "look-alike app with the same ID suffix kept" installed "user app org.thirdparty.ZLAFStudio x86_64 stable"
  check "no uninstall of unrelated refs" lacks "$FAKE/flatpak-calls" "org.example.Unrelated"
  check "no uninstall of look-alike refs" lacks "$FAKE/flatpak-calls" "${APP_ID}Beta"
  check "unrelated desktop entry kept" exists "$H/.local/share/applications/org.example.Unrelated.desktop"
  check "desktop entry merely named 7zlaf kept" exists "$H/.local/share/applications/7zlaf-notes.desktop"
  check "unrelated MIME package kept" exists "$H/.local/share/mime/packages/org.example.Unrelated.xml"
  check "unrelated icon kept" exists "$H/.local/share/icons/hicolor/256x256/apps/org.example.Unrelated.png"
  check "unregistered AppImage outside install folders kept" exists "$H/Downloads/7ZLAF-Studio-0.0.6.0-x86_64.AppImage"
  check "unrelated AppImage kept" exists "$H/Applications/Other-Tool.AppImage"
  check "unrelated symlink kept" exists "$H/.local/bin/other-tool"
  check "non-AppImage file named like one kept" exists "$H/Applications/7zlaf-readme.AppImage"
  check "unrelated settings kept" exists "$H/.config/unrelated"
  check "build caches kept" exists "$H/.cache/7zlaf-hwinfo"
  check "other Flatpak app data kept" exists "$H/.var/app/org.example.Unrelated"
  check "music kept" exists "$H/Music/song.7zlaf"
}

# ---- argument handling -------------------------------------------------------------------
setup
run_tool --bogus
check "unknown option exits 2" test "$RC" -eq 2
run_tool --version
check "--version prints the version" test "$RC" -eq 0 -a -n "$(grep -E '^7ZLAF-Studio-Uninstall [0-9]' <<<"$OUT")"
run_tool --help
check "--help documents --purge" grep -q -- '--purge' <<<"$OUT"

# ---- dry run changes nothing -------------------------------------------------------------
setup
before=$(snapshot)
run_tool --dry-run --yes --purge
check "dry run exits 0" test "$RC" -eq 0
check "dry run changes nothing" test "$before" == "$(snapshot)"
check "dry run makes no mutating flatpak calls" bash -c "! grep -Eq '^(uninstall|remote-delete)' '$FAKE/flatpak-calls'"
check "dry run lists the Flatpak" grep -q "Flatpak       app/$APP_ID/x86_64/stable (user installation)" <<<"$OUT"
check "dry run lists the AppImageLauncher entry" grep -q "appimagekit_abc123-7ZLAF_Studio.desktop" <<<"$OUT"
check "dry run lists AppImages" grep -q "AppImage      ~/Downloads/7ZLAF-Studio-0.0.6.2-b4-x86_64.AppImage" <<<"$OUT"
check "dry run writes the log" contains "$ROOT/tmp/7zlaf-uninstall.log" "[dry-run] would run: flatpak uninstall --user app/$APP_ID/x86_64/stable"

# ---- unattended run without --yes refuses ------------------------------------------------
before=$(snapshot)
run_tool
check "no terminal and no --yes exits 2" test "$RC" -eq 2
check "no terminal and no --yes changes nothing" test "$before" == "$(snapshot)"

# ---- default: unregister, keep AppImages and settings ------------------------------------
setup
run_tool --yes
check "default run exits 0" test "$RC" -eq 0
check "user Flatpak uninstalled" not_installed "user app $APP_ID x86_64 stable"
check "Flatpak .Locale removed" not_installed "user runtime $APP_ID.Locale x86_64 stable"
check "system Flatpak uninstalled" not_installed "system app $APP_ID x86_64 beta"
check "leftover .Debug extension uninstalled" not_installed "system runtime $APP_ID.Debug x86_64 beta"
check "bundle origin remote removed" no_remote "user zlafstudio-origin"
check "leftover numbered bundle origin remote removed" no_remote "system zlafstudio-1-origin"
check "leftover remote deleted by the tool" contains "$FAKE/flatpak-calls" "remote-delete --system zlafstudio-1-origin"
check "app-written desktop entry removed" missing "$H/.local/share/applications/$APP_ID.desktop"
check "AppImageLauncher desktop entry removed" missing "$H/.local/share/applications/appimagekit_abc123-7ZLAF_Studio.desktop"
check "desktop shortcut removed" missing "$H/Desktop/7ZLAF Studio.desktop"
check "system desktop entry removed" missing "$SYS/usr/local/share/applications/7zlaf-studio.desktop"
check "MIME package removed" missing "$H/.local/share/mime/packages/$APP_ID.xml"
check "icon removed" missing "$H/.local/share/icons/hicolor/256x256/apps/$APP_ID.png"
check "AppImageLauncher icon removed" missing "$H/.local/share/icons/hicolor/256x256/apps/appimagekit_abc123_$APP_ID.png"
check "mimeapps.list keeps only other apps" cmp -s "$H/.config/mimeapps.list" "$H/.config/unrelated-only.expected"
check "mimeapps.list keeps its permissions" test "$(stat -c %a "$H/.config/mimeapps.list")" == 640
check "untouched mimeapps.list unchanged" test "$(cat "$H/.local/share/applications/mimeapps.list")" == \
  "$(printf '[Default Applications]\ntext/plain=org.example.Unrelated.desktop;')"
check "original mimeapps.list backed up" bash -c "grep -l 'application/x-7zlaf' '$ROOT'/tmp/7zlaf-uninstall-backup.*/*mimeapps.list >/dev/null"
check "AppImages kept without --purge" exists "$DL_APPIMAGE"
check "AppImage link kept without --purge" exists "$H/.local/bin/7zlaf-studio"
check "settings kept without --purge" exists "$H/.config/7zlaf/settings.json"
check "Flatpak data kept without --purge" exists "$H/.var/app/$APP_ID"
check "kept AppImages are reported" grep -q "Kept 3 AppImage file(s)" <<<"$OUT"
kept_unrelated

run_tool --yes
check "second run exits 0" test "$RC" -eq 0
check "second run has nothing to clean" grep -q "Nothing to clean up" <<<"$OUT"

# ---- purge: also AppImages and settings --------------------------------------------------
setup
run_tool --yes --purge
check "purge run exits 0" test "$RC" -eq 0
check "registered AppImage in Downloads removed" missing "$DL_APPIMAGE"
check "AppImageLauncher AppImage removed" missing "$AIL_APPIMAGE"
check "/opt AppImage removed" missing "$OPT_APPIMAGE"
check "link to removed AppImage removed" missing "$H/.local/bin/7zlaf-studio"
check "settings.json removed" missing "$H/.config/7zlaf"
check "legacy Qt settings removed" missing "$H/.config/7ZLAF Studio"
check "Flatpak data removed" missing "$H/.var/app/$APP_ID"
check "purge verification finds no leftovers" output_lacks "Still present"
kept_unrelated

# ---- refuses to delete outside the cleaned folders ----------------------------------------
setup
OUTSIDE="$ROOT/elsewhere/7ZLAF-Studio.AppImage"
fake_appimage "$OUTSIDE"
desktop "$H/.local/share/applications/$APP_ID.desktop" "7ZLAF Studio" "\"$OUTSIDE\" %F"
run_tool --yes --remove-appimages
check "AppImage outside home and /opt kept" exists "$OUTSIDE"
check "remove-appimages alone keeps settings" exists "$H/.config/7zlaf/settings.json"

# ---- interactive terminal GUI (TUI) ------------------------------------------------------
setup
before=$(snapshot)
run_tui "q"
check "TUI quit with q exits 0" test "$RC" -eq 0
check "TUI quit changes nothing" test "$before" == "$(snapshot)"
check "TUI renders header and shortcuts" output_has "7ZLAF Studio Uninstaller (Linux)"
check "TUI cancel message printed" output_has "Cancelled; nothing was changed."

setup
before=$(snapshot)
run_tui "123u"
check "TUI toggle 1+2+3 (dry-run purge) exits 0" test "$RC" -eq 0
check "TUI dry-run changes nothing" test "$before" == "$(snapshot)"
check "TUI dry-run previews AppImages" output_has "AppImage      ~/Downloads/7ZLAF-Studio-0.0.6.2-b4-x86_64.AppImage"
check "TUI dry-run completes cleanly" output_has "Dry run complete; nothing was changed."

setup
before=$(snapshot)
run_tui "lqq"
check "TUI preview list (l) then quit exits 0" test "$RC" -eq 0
check "TUI preview list shows exact items" output_has "Exact Items Selected for Removal"
check "TUI preview list changes nothing" test "$before" == "$(snapshot)"

setup
before=$(snapshot)
run_tui "$(printf '\033OPq\033[21~')"
check "TUI F1 help then F10 quit exits 0" test "$RC" -eq 0
check "TUI F1 help screen displayed" output_has "F1 or ?          This help screen"
check "TUI F1/F10 changes nothing" test "$before" == "$(snapshot)"

setup
before=$(snapshot)
run_tui "aunq"
check "TUI confirm cancel (n) then quit exits 0" test "$RC" -eq 0
check "TUI confirm screen displayed" output_has "Confirm Uninstall"
check "TUI confirm cancel changes nothing" test "$before" == "$(snapshot)"

setup
run_tui "auy"
check "TUI Select All (a) + Uninstall (u) + Confirm (y) exits 0" test "$RC" -eq 0
check "TUI full clean removed user Flatpak" not_installed "user app $APP_ID x86_64 stable"
check "TUI full clean removed AppImage" missing "$DL_APPIMAGE"
check "TUI full clean removed settings" missing "$H/.config/7zlaf"
kept_unrelated

run_tui "q"
check "TUI on already-clean account exits 0" test "$RC" -eq 0
check "TUI reports nothing found on clean account" output_has "Nothing was found to remove."

if ((FAILURES)); then
  printf '\n%d check(s) failed. Tool output: %s\n' "$FAILURES" "$WORK/output.log" >&2
  cat "$WORK/output.log" >&2
  exit 1
fi
printf '\nAll 7ZLAF-Studio-Uninstall.sh checks passed.\n'
