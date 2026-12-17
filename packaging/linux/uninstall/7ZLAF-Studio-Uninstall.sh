#!/usr/bin/env bash
# 7ZLAF Studio cleanup utility for Linux: removes the Flatpak, the desktop integration
# registered for AppImages, and (on request) AppImage files and saved settings.
set -uo pipefail
shopt -s nullglob

if ((BASH_VERSINFO[0] < 4 || (BASH_VERSINFO[0] == 4 && BASH_VERSINFO[1] < 4))); then
  echo "7ZLAF-Studio-Uninstall.sh needs bash 4.4 or newer." >&2
  exit 1
fi

readonly TOOL_VERSION="0.0.6.1-beta8"
readonly APP_ID="com.github.TenPandaBNM.ZLAFStudio"
readonly APP_ID_RE="${APP_ID//./\\.}"
readonly ORIGIN_PREFIX="${APP_ID##*.}"
readonly STUDIO_PROCESS="7zlaf-studio"
readonly LOG_NAME="7zlaf-uninstall.log"
readonly EXIT_OK=0 EXIT_FAILURE=1 EXIT_USAGE=2
# Test hook: relocates /opt and /usr/local so the test suite never touches the real ones.
readonly SYS_ROOT="${ZLAF_UNINSTALL_SYSROOT:-}"

DRY_RUN=0 ASSUME_YES=0 REMOVE_APPIMAGES=0 REMOVE_SETTINGS=0
LOG_FILE=/dev/null BACKUP_DIR="" ERRORS=0 CHANGES=0
TARGET_USER="" TARGET_HOME="" RUN_AS_TARGET=0
CONFIG_HOME="" DATA_HOME="" CACHE_HOME="" STATE_HOME="" DESKTOP_DIR=""

FLATPAK_REFS=() FLATPAK_REMOTES=() DESKTOP_FILES=() MIME_FILES=() ICON_FILES=() MIMEAPPS_FILES=()
APPIMAGES=() APPIMAGE_LINKS=() SETTINGS_PATHS=() RUNNING_PIDS=() KEPT_APPIMAGES=() KEPT_SETTINGS=()
declare -A DROP_IDS=(["$APP_ID.desktop"]=1)
declare -A SEEN=()

usage() {
  cat <<EOF
Usage: 7ZLAF-Studio-Uninstall.sh [options]
       ./7ZLAF-Studio-*.AppImage --uninstall [options]

Removes 7ZLAF Studio from this Linux account: the Flatpak (user and system
installations), and the menu entries, file associations and icons registered
for the AppImage. AppImage files, saved settings and your music files are kept
unless you ask for them to be removed.

Options:
  --dry-run            Show what would be removed without changing anything.
  -y, --yes            Do not ask for confirmation (for scripts and unattended use).
  --purge              Same as --remove-appimages --remove-settings.
  --remove-appimages   Also delete 7ZLAF Studio AppImage files: the ones its menu
                       entries start, and *7zlaf*.AppImage files in ~/Applications,
                       ~/AppImages, ~/.local/bin, ~/bin, /opt and /usr/local/bin.
  --remove-settings    Also delete saved settings and app data (~/.config/7zlaf,
                       ~/.var/app/$APP_ID, ...).
  --version            Print the tool version.
  -h, --help           Show this help.

Only items identified as 7ZLAF Studio are touched: the Flatpak app ID
$APP_ID (and its .Locale/.Debug
extensions), and files named or labelled as 7ZLAF Studio. Shared Flatpak
runtimes and other applications are never removed.

The system Flatpak installation and files under /opt and /usr/local need root:
flatpak asks for your password, or run the tool with sudo (the account that ran
sudo is still the one cleaned).

Exit codes: 0 success, 1 failure, 2 bad arguments.
Log file: \${TMPDIR:-/tmp}/$LOG_NAME
EOF
}

parse_args() {
  while (($#)); do
    case $1 in
      --dry-run) DRY_RUN=1 ;;
      -y | --yes) ASSUME_YES=1 ;;
      --purge) REMOVE_APPIMAGES=1 REMOVE_SETTINGS=1 ;;
      --remove-appimages) REMOVE_APPIMAGES=1 ;;
      --remove-settings) REMOVE_SETTINGS=1 ;;
      --version)
        printf '7ZLAF-Studio-Uninstall %s\n' "$TOOL_VERSION"
        exit "$EXIT_OK"
        ;;
      -h | --help)
        usage
        exit "$EXIT_OK"
        ;;
      *)
        printf 'Unknown option: %s\n\n' "$1" >&2
        usage >&2
        exit "$EXIT_USAGE"
        ;;
    esac
    shift
  done
}

# ---- Logging: concise console output, full detail in the log file ------------------------

open_log() {
  local dir=${TMPDIR:-/tmp}
  local f="$dir/$LOG_NAME"
  [[ -e $f || -L $f ]] || (set -C && : >"$f") 2>/dev/null
  if [[ ! -f $f || -L $f || ! -O $f || ! -w $f ]]; then
    f=$(mktemp "$dir/7zlaf-uninstall.XXXXXX.log" 2>/dev/null) || f=/dev/null
  fi
  LOG_FILE=$f
  exec 3>>"$LOG_FILE"
}

log_line() { printf '%s %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" >&3; }
detail() { log_line "        $*"; }
info() {
  printf '%s\n' "$*"
  log_line "INFO    $*"
}
warn() {
  printf 'Warning: %s\n' "$*" >&2
  log_line "WARNING $*"
}
error() {
  ERRORS=$((ERRORS + 1))
  printf 'Error: %s\n' "$*" >&2
  log_line "ERROR   $*"
}

pretty() {
  local p=$1
  [[ $p == "$TARGET_HOME"/* ]] && p=\~/"${p#"$TARGET_HOME"/}"
  printf '%s' "$p"
}

# ---- Target account ----------------------------------------------------------------------

xdg_dir() { # VAR DEFAULT_RELATIVE_TO_HOME
  local v=${!1:-}
  v=${v%/}
  if [[ $v == /?* ]] && { ((!RUN_AS_TARGET)) || [[ $v == "$TARGET_HOME"/* ]]; }; then
    printf '%s' "$v"
  else
    printf '%s/%s' "$TARGET_HOME" "$2"
  fi
}

user_dir() { # NAME DEFAULT_RELATIVE_TO_HOME, from user-dirs.dirs
  local line v
  line=$(grep -E "^XDG_$1_DIR=" "$CONFIG_HOME/user-dirs.dirs" 2>/dev/null | tail -n 1)
  v=${line#*=}
  v=${v#\"}
  v=${v%\"}
  v=${v//\$HOME/$TARGET_HOME}
  v=${v%/}
  if [[ $v == /?* && $v != "$TARGET_HOME" ]]; then printf '%s' "$v"; else printf '%s/%s' "$TARGET_HOME" "$2"; fi
}

resolve_target() {
  if ((EUID == 0)) && [[ -n ${SUDO_USER:-} && $SUDO_USER != root ]]; then
    TARGET_USER=$SUDO_USER
    TARGET_HOME=$(getent passwd "$TARGET_USER" | cut -d: -f6)
    RUN_AS_TARGET=1
  else
    TARGET_USER=$(id -un)
    TARGET_HOME=${HOME:-}
  fi
  TARGET_HOME=${TARGET_HOME%/}
  if [[ $TARGET_HOME != /?* || ! -d $TARGET_HOME ]]; then
    error "Could not determine the home folder of $TARGET_USER."
    exit "$EXIT_FAILURE"
  fi
  CONFIG_HOME=$(xdg_dir XDG_CONFIG_HOME .config)
  DATA_HOME=$(xdg_dir XDG_DATA_HOME .local/share)
  CACHE_HOME=$(xdg_dir XDG_CACHE_HOME .cache)
  STATE_HOME=$(xdg_dir XDG_STATE_HOME .local/state)
  DESKTOP_DIR=$(user_dir DESKTOP Desktop)
}

as_user() {
  if ((RUN_AS_TARGET)); then
    sudo -u "$TARGET_USER" -H -- env "XDG_CONFIG_HOME=$CONFIG_HOME" "XDG_DATA_HOME=$DATA_HOME" \
      "XDG_CACHE_HOME=$CACHE_HOME" "$@"
  else
    "$@"
  fi
}

# ---- Discovery ---------------------------------------------------------------------------

have() { command -v "$1" >/dev/null 2>&1; }

flatpak_cmd() { # SCOPE SUBCOMMAND ARGS...
  local scope=$1 sub=$2
  shift 2
  if [[ $scope == user ]]; then as_user flatpak "$sub" --user "$@"; else flatpak "$sub" --system "$@"; fi
}

flatpak_refs() { # SCOPE -> kind/id/arch/branch for the app and its extensions only
  local kind
  for kind in app runtime; do
    flatpak_cmd "$1" list "--$kind" --all --columns=application,arch,branch 2>/dev/null |
      awk -v id="$APP_ID" -v kind="$kind" '$1 == id || index($1, id ".") == 1 { print kind "/" $1 "/" $2 "/" $3 }'
  done
}

flatpak_origin_remotes() { # SCOPE -> remotes flatpak created when a 7ZLAF Studio bundle was installed
  local name app origin
  local -A foreign=()
  while read -r app origin; do
    [[ -n $origin && $app != "$APP_ID" && $app != "$APP_ID".* ]] && foreign[$origin]=$app
  done < <(flatpak_cmd "$1" list --all --columns=application,origin 2>/dev/null)
  # Bundle remotes are named after the last part of the app ID ("zlafstudio-origin", "zlafstudio-1-origin").
  while IFS= read -r name; do
    [[ ${name,,} =~ ^(${ORIGIN_PREFIX,,}|${APP_ID_RE,,})(-[0-9]+)?-origin$ ]] || continue
    if [[ -n ${foreign[$name]:-} ]]; then
      detail "kept Flatpak remote $name ($1): ${foreign[$name]} was installed from it"
      continue
    fi
    printf '%s\n' "$name"
  done < <(flatpak_cmd "$1" remotes --show-disabled --columns=name 2>/dev/null | awk '{ print $1 }')
}

discover_flatpak() {
  if ! have flatpak; then
    detail "flatpak is not installed; skipping Flatpak checks"
    return
  fi
  local scope line
  for scope in user system; do
    while IFS= read -r line; do FLATPAK_REFS+=("$scope $line"); done < <(flatpak_refs "$scope")
    while IFS= read -r line; do FLATPAK_REMOTES+=("$scope $line"); done < <(flatpak_origin_remotes "$scope")
  done
}

is_our_desktop_entry() {
  local f=$1 base=${1##*/}
  base=${base,,}
  [[ $base == *.desktop ]] || return 1
  if [[ -e $f ]]; then
    grep -Eqs "^(StartupWMClass|X-Flatpak)=${APP_ID_RE}[[:space:]]*\$" "$f" && return 0
    grep -Eqs "^Icon=(.*[/_])?$APP_ID_RE(\.(png|svg|xpm))?[[:space:]]*\$" "$f" && return 0
    grep -Eqs '^Name=7ZLAF Studio([^[:alnum:]].*)?$' "$f" && return 0
    grep -Eiqs '^(Exec|TryExec)=.*7zlaf[^/]*\.appimage' "$f" && return 0
  fi
  [[ $base == "${APP_ID,,}.desktop" ]]
}

scan_desktop_dir() { # DIR MAXDEPTH
  local f
  [[ -d $1 ]] || return 0
  while IFS= read -r -d '' f; do
    [[ -z ${SEEN[$f]:-} ]] || continue
    SEEN[$f]=1
    if is_our_desktop_entry "$f"; then
      DESKTOP_FILES+=("$f")
    elif [[ ${f##*/} == *[7][zZ][lL][aA][fF]* ]]; then
      detail "kept $f: its name mentions 7ZLAF but it is not a 7ZLAF Studio entry"
    fi
  done < <(find "$1" -maxdepth "$2" \( -type f -o -type l \) -name '*.desktop' -print0 2>/dev/null)
}

discover_desktop_entries() {
  local apps="$DATA_HOME/applications" sys_apps="$SYS_ROOT/usr/local/share/applications" f rel
  scan_desktop_dir "$apps" 2
  scan_desktop_dir "$DESKTOP_DIR" 1
  scan_desktop_dir "$CONFIG_HOME/autostart" 1
  scan_desktop_dir "$sys_apps" 1
  for f in "${DESKTOP_FILES[@]}"; do
    case $f in
      "$apps"/*) rel=${f#"$apps"/} ;;
      "$sys_apps"/*) rel=${f#"$sys_apps"/} ;;
      *) continue ;;
    esac
    DROP_IDS[${rel//\//-}]=1
  done
}

discover_mime_and_icons() {
  local f base
  while IFS= read -r -d '' f; do
    base=${f##*/}
    base=${base,,}
    if [[ $base == "${APP_ID,,}.xml" ]] || { [[ $base == *7zlaf* ]] && grep -qs 'type="application/x-7zlaf"' "$f"; }; then
      MIME_FILES+=("$f")
    fi
  done < <(find "$DATA_HOME/mime/packages" "$SYS_ROOT/usr/local/share/mime/packages" -maxdepth 1 \
    \( -type f -o -type l \) -name '*.xml' -print0 2>/dev/null)
  while IFS= read -r -d '' f; do ICON_FILES+=("$f"); done < <(
    find "$DATA_HOME/icons" "$SYS_ROOT/usr/local/share/icons" \( -type f -o -type l \) \
      \( -iname "*$APP_ID*" -o -iname '7zlaf-studio.*' \) -print0 2>/dev/null
  )
}

filter_mimeapps() { # FILE -> its content without 7ZLAF Studio desktop IDs
  local ids
  ids=$(IFS=$'\037' && printf '%s' "${!DROP_IDS[*]}")
  awk -v ids="$ids" '
    BEGIN { n = split(ids, list, "\037"); for (i = 1; i <= n; i++) if (list[i] != "") drop[list[i]] = 1 }
    /^[ \t]*(#|\[)/ || index($0, "=") == 0 { print; next }
    {
      eq = index($0, "="); key = substr($0, 1, eq - 1)
      n = split(substr($0, eq + 1), parts, ";"); out = ""; changed = 0
      for (i = 1; i <= n; i++) {
        p = parts[i]; gsub(/^[ \t]+|[ \t\r]+$/, "", p)
        if (p in drop) { changed = 1; continue }
        if (p != "") out = out p ";"
      }
      if (!changed) print
      else if (out != "") print key "=" out
    }' "$1"
}

discover_mimeapps() {
  local f
  for f in "$CONFIG_HOME/mimeapps.list" "$CONFIG_HOME"/*-mimeapps.list "$DATA_HOME/applications/mimeapps.list" \
    "$DATA_HOME/applications"/*-mimeapps.list "$DATA_HOME/applications/defaults.list"; do
    [[ -f $f && ! -L $f && -z ${SEEN[$f]:-} ]] || continue
    SEEN[$f]=1
    [[ "$(cat -- "$f")" == "$(filter_mimeapps "$f")" ]] || MIMEAPPS_FILES+=("$f")
  done
}

is_appimage() { # ELF with the AppImage type 1/2 magic at offset 8
  [[ -f $1 && -r $1 ]] || return 1
  [[ $(od -An -tx1 -N4 -- "$1" 2>/dev/null | tr -d ' \n') == 7f454c46 ]] || return 1
  [[ $(od -An -tx1 -j8 -N3 -- "$1" 2>/dev/null | tr -d ' \n') == 41490[12] ]]
}

is_allowed_path() {
  local p=$1 root
  [[ $p == /?* && /$p/ != */../* && /$p/ != */./* ]] || return 1
  for root in "$TARGET_HOME" "$CONFIG_HOME" "$DATA_HOME" "$CACHE_HOME" "$STATE_HOME" "$DESKTOP_DIR" \
    "$SYS_ROOT/opt" "$SYS_ROOT/usr/local"; do
    [[ $root == /?* ]] || continue
    [[ $p == "$root"/?* ]] && return 0
  done
  return 1
}

discover_appimages() {
  local f real
  local -a candidates=()
  local -A found=()
  for f in "${DESKTOP_FILES[@]}"; do
    [[ -f $f ]] || continue
    while IFS= read -r real; do candidates+=("$real"); done < <(
      grep -E '^(Exec|TryExec)=' "$f" 2>/dev/null | grep -oiE '/[^"]*\.appimage'
    )
  done
  if [[ -n ${APPIMAGE:-} && -n ${APPDIR:-} && ${BASH_SOURCE[0]} == "$APPDIR"/* ]]; then
    candidates+=("$APPIMAGE")
  fi
  while IFS= read -r -d '' f; do candidates+=("$f"); done < <(
    find "$TARGET_HOME/Applications" "$TARGET_HOME/AppImages" "$TARGET_HOME/.local/bin" "$TARGET_HOME/bin" \
      "$SYS_ROOT/usr/local/bin" -maxdepth 1 -type f -iname '*7zlaf*.appimage' -print0 2>/dev/null
    find "$SYS_ROOT/opt" -maxdepth 2 -type f -iname '*7zlaf*.appimage' -print0 2>/dev/null
  )
  for f in "${candidates[@]}"; do
    [[ ${f,,} == *.appimage ]] || continue
    is_appimage "$f" || continue
    real=$(readlink -f -- "$f") || continue
    [[ -z ${found[$real]:-} ]] || continue
    found[$real]=1
    if is_allowed_path "$real"; then
      APPIMAGES+=("$real")
    else
      detail "kept $real: outside the folders this tool cleans"
    fi
  done
  ((${#APPIMAGES[@]})) || return 0
  while IFS= read -r -d '' f; do
    real=$(readlink -f -- "$f" 2>/dev/null) || continue
    [[ -n ${found[$real]:-} ]] && APPIMAGE_LINKS+=("$f")
  done < <(find "$TARGET_HOME/.local/bin" "$TARGET_HOME/bin" "$TARGET_HOME/Applications" "$SYS_ROOT/usr/local/bin" \
    -maxdepth 1 -type l -print0 2>/dev/null)
}

discover_settings() {
  local base name p
  for base in "$CONFIG_HOME" "$DATA_HOME" "$CACHE_HOME" "$STATE_HOME"; do
    for name in 7zlaf "7ZLAF Studio" 7zlaf-studio "$APP_ID"; do
      p="$base/$name"
      [[ (-e $p || -L $p) && -z ${SEEN[$p]:-} ]] || continue
      SEEN[$p]=1
      SETTINGS_PATHS+=("$p")
    done
  done
  p="$TARGET_HOME/.var/app/$APP_ID"
  [[ -e $p || -L $p ]] && SETTINGS_PATHS+=("$p")
}

discover_running() {
  have pgrep || return 0
  mapfile -t RUNNING_PIDS < <(pgrep -u "$TARGET_USER" -x "$STUDIO_PROCESS" 2>/dev/null)
}

discover() {
  FLATPAK_REFS=() FLATPAK_REMOTES=() DESKTOP_FILES=() MIME_FILES=() ICON_FILES=() MIMEAPPS_FILES=()
  APPIMAGES=() APPIMAGE_LINKS=() SETTINGS_PATHS=() RUNNING_PIDS=()
  SEEN=()
  discover_flatpak
  discover_desktop_entries
  discover_mime_and_icons
  discover_mimeapps
  discover_appimages
  discover_settings
  discover_running
}

pending_count() {
  local n=$((${#FLATPAK_REFS[@]} + ${#FLATPAK_REMOTES[@]} + ${#DESKTOP_FILES[@]} + ${#MIME_FILES[@]} +
    ${#ICON_FILES[@]} + ${#MIMEAPPS_FILES[@]}))
  ((REMOVE_APPIMAGES)) && n=$((n + ${#APPIMAGES[@]} + ${#APPIMAGE_LINKS[@]}))
  ((REMOVE_SETTINGS)) && n=$((n + ${#SETTINGS_PATHS[@]}))
  printf '%s' "$n"
}

report() {
  local e
  for e in "${FLATPAK_REFS[@]}"; do info "  Flatpak       ${e#* } (${e%% *} installation)"; done
  for e in "${FLATPAK_REMOTES[@]}"; do info "  Flatpak repo  ${e#* } (${e%% *} installation)"; done
  for e in "${DESKTOP_FILES[@]}"; do info "  Menu entry    $(pretty "$e")"; done
  for e in "${MIME_FILES[@]}"; do info "  File type     $(pretty "$e")"; done
  for e in "${ICON_FILES[@]}"; do info "  Icon          $(pretty "$e")"; done
  for e in "${MIMEAPPS_FILES[@]}"; do info "  Associations  $(pretty "$e") (7ZLAF Studio lines only)"; done
  if ((REMOVE_APPIMAGES)); then
    for e in "${APPIMAGES[@]}"; do info "  AppImage      $(pretty "$e")"; done
    for e in "${APPIMAGE_LINKS[@]}"; do info "  Link          $(pretty "$e")"; done
  fi
  if ((REMOVE_SETTINGS)); then
    for e in "${SETTINGS_PATHS[@]}"; do info "  Settings      $(pretty "$e")"; done
  fi
  for e in "${RUNNING_PIDS[@]}"; do info "  Running       $STUDIO_PROCESS (PID $e) will be closed"; done
}

report_kept() {
  local e
  if ((${#KEPT_APPIMAGES[@]})); then
    info "Kept ${#KEPT_APPIMAGES[@]} AppImage file(s) (use --remove-appimages or --purge to delete them):"
    for e in "${KEPT_APPIMAGES[@]}"; do info "  $(pretty "$e")"; done
  fi
  if ((${#KEPT_SETTINGS[@]})); then
    info "Kept saved settings (use --remove-settings or --purge to delete them):"
    for e in "${KEPT_SETTINGS[@]}"; do info "  $(pretty "$e")"; done
  fi
}

# ---- Removal -----------------------------------------------------------------------------

remove_path() {
  local p=$1
  if ! is_allowed_path "$p"; then
    error "Refusing to delete $p: outside the folders this tool cleans."
    return 1
  fi
  if ((DRY_RUN)); then
    detail "[dry-run] would delete $p"
    return 0
  fi
  if rm -rf -- "$p" 2>&3 && [[ ! -e $p && ! -L $p ]]; then
    detail "deleted $p"
    CHANGES=$((CHANGES + 1))
    return 0
  fi
  if ((EUID != 0)) && [[ ! -w ${p%/*} ]]; then
    error "Could not delete $(pretty "$p"): permission denied (run the tool with sudo)."
  else
    error "Could not delete $(pretty "$p")."
  fi
  return 1
}

close_running() {
  ((${#RUNNING_PIDS[@]})) || return 0
  if ((DRY_RUN)); then
    detail "[dry-run] would close $STUDIO_PROCESS (PID ${RUNNING_PIDS[*]})"
    return 0
  fi
  info "Closing 7ZLAF Studio..."
  kill -TERM "${RUNNING_PIDS[@]}" 2>&3
  local i pid alive
  for ((i = 0; i < 20; i++)); do
    alive=()
    for pid in "${RUNNING_PIDS[@]}"; do kill -0 "$pid" 2>/dev/null && alive+=("$pid"); done
    ((${#alive[@]})) || return 0
    sleep 0.5
  done
  warn "7ZLAF Studio is still running (PID ${alive[*]}); its files are removed anyway."
}

flatpak_exec() { # SCOPE SUBCOMMAND ARGS...; polkit may prompt on the terminal for the system installation
  local scope=$1 rc
  shift
  detail "run: flatpak $1 --$scope ${*:2}"
  if [[ $scope == system ]] && ((EUID != 0)) && [[ -t 0 ]]; then
    flatpak "$1" --system "${@:2}"
    rc=$?
  else
    flatpak_cmd "$scope" "$@" >&3 2>&3
    rc=$?
  fi
  detail "exit code $rc"
  return "$rc"
}

flatpak_uninstall() { # SCOPE REF
  local scope=$1 ref=$2
  local -a opts=(-y)
  if ((DRY_RUN)); then
    detail "[dry-run] would run: flatpak uninstall --$scope $ref"
    return 0
  fi
  [[ $scope == user ]] || ((EUID == 0)) || [[ ! -t 0 ]] && opts+=(--noninteractive)
  info "  Uninstalling Flatpak $ref ($scope installation)..."
  if flatpak_exec "$scope" uninstall "${opts[@]}" "$ref"; then
    CHANGES=$((CHANGES + 1))
    return 0
  fi
  if [[ $scope == system ]] && ((EUID != 0)); then
    error "flatpak could not uninstall $ref from the system installation (run the tool with sudo)."
  else
    error "flatpak could not uninstall $ref from the $scope installation."
  fi
  return 1
}

remove_flatpaks() {
  local scope e ref name
  local -a refs
  for scope in user system; do
    refs=()
    for e in "${FLATPAK_REFS[@]}"; do [[ ${e%% *} == "$scope" ]] && refs+=("${e#* }"); done
    # Apps first: flatpak removes their .Locale extensions along with them.
    for ref in "${refs[@]}"; do [[ $ref == app/* ]] && flatpak_uninstall "$scope" "$ref"; done
    if ((DRY_RUN)); then
      for ref in "${refs[@]}"; do [[ $ref == app/* ]] || flatpak_uninstall "$scope" "$ref"; done
    elif ((${#refs[@]})); then
      mapfile -t refs < <(flatpak_refs "$scope")
      for ref in "${refs[@]}"; do [[ $ref == app/* ]] || flatpak_uninstall "$scope" "$ref"; done
    fi
  done

  local -a remotes=("${FLATPAK_REMOTES[@]}")
  if ((!DRY_RUN && ${#FLATPAK_REMOTES[@]})); then
    # flatpak usually prunes a bundle's origin remote together with its last app.
    remotes=()
    for scope in user system; do
      while IFS= read -r name; do remotes+=("$scope $name"); done < <(flatpak_origin_remotes "$scope")
    done
  fi
  for e in "${remotes[@]}"; do
    scope=${e%% *} name=${e#* }
    if ((DRY_RUN)); then
      detail "[dry-run] would run: flatpak remote-delete --$scope $name"
    elif flatpak_exec "$scope" remote-delete "$name"; then
      CHANGES=$((CHANGES + 1))
    else
      error "flatpak could not delete the $name remote from the $scope installation."
    fi
  done
}

backup_file() {
  if [[ -z $BACKUP_DIR ]]; then
    BACKUP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/7zlaf-uninstall-backup.XXXXXX") || {
      error "Could not create a backup folder; $(pretty "$1") was not changed."
      return 1
    }
  fi
  local dest
  dest="$BACKUP_DIR/$(date +%s%N)-${1##*/}"
  if cp -p -- "$1" "$dest" 2>&3; then
    detail "backed up $1 to $dest"
    return 0
  fi
  error "Could not back up $(pretty "$1"); it was not changed."
  return 1
}

rewrite_mimeapps() {
  local f new
  for f in "${MIMEAPPS_FILES[@]}"; do
    if ((DRY_RUN)); then
      detail "[dry-run] would drop 7ZLAF Studio associations from $f"
      continue
    fi
    new=$(filter_mimeapps "$f") || {
      error "Could not read $(pretty "$f")."
      continue
    }
    backup_file "$f" || continue
    # Rewrite in place so the file keeps its owner and permissions under sudo.
    if printf '%s\n' "$new" >"$f"; then
      detail "dropped 7ZLAF Studio associations from $f"
      CHANGES=$((CHANGES + 1))
    else
      error "Could not update $(pretty "$f")."
    fi
  done
}

refresh_caches() {
  ((DRY_RUN)) && return 0
  local dir
  if ((${#DESKTOP_FILES[@]} + ${#MIMEAPPS_FILES[@]})) && have update-desktop-database; then
    for dir in "$DATA_HOME/applications" "$SYS_ROOT/usr/local/share/applications"; do
      [[ -d $dir && -w $dir ]] || continue
      if [[ $dir == "$DATA_HOME"/* ]]; then
        as_user update-desktop-database -q "$dir" >&3 2>&3
      else
        update-desktop-database -q "$dir" >&3 2>&3
      fi
    done
  fi
  if ((${#MIME_FILES[@]})) && have update-mime-database; then
    for dir in "$DATA_HOME/mime" "$SYS_ROOT/usr/local/share/mime"; do
      [[ -d $dir/packages && -w $dir ]] || continue
      if [[ $dir == "$DATA_HOME"/* ]]; then
        as_user update-mime-database "$dir" >&3 2>&3
      else
        update-mime-database "$dir" >&3 2>&3
      fi
    done
  fi
  if ((${#ICON_FILES[@]})); then
    dir="$DATA_HOME/icons/hicolor"
    [[ -d $dir ]] && as_user touch -- "$dir" 2>&3
    if [[ -f $dir/icon-theme.cache ]] && have gtk-update-icon-cache; then
      as_user gtk-update-icon-cache -q -t -f "$dir" >&3 2>&3
    fi
  fi
  return 0
}

verify() {
  discover
  local e
  for e in "${FLATPAK_REFS[@]}"; do error "Still installed: Flatpak ${e#* } (${e%% *} installation)"; done
  for e in "${FLATPAK_REMOTES[@]}"; do error "Still configured: Flatpak remote ${e#* } (${e%% *} installation)"; done
  for e in "${DESKTOP_FILES[@]}" "${MIME_FILES[@]}" "${ICON_FILES[@]}"; do error "Still present: $(pretty "$e")"; done
  for e in "${MIMEAPPS_FILES[@]}"; do error "Still lists 7ZLAF Studio: $(pretty "$e")"; done
  if ((REMOVE_APPIMAGES)); then
    for e in "${APPIMAGES[@]}" "${APPIMAGE_LINKS[@]}"; do error "Still present: $(pretty "$e")"; done
  fi
  if ((REMOVE_SETTINGS)); then
    for e in "${SETTINGS_PATHS[@]}"; do error "Still present: $(pretty "$e")"; done
  fi
}

# ------------------------------------------------------------------------------------------

main() {
  parse_args "$@"
  open_log
  log_line "=================================================================="
  log_line "7ZLAF-Studio-Uninstall $TOOL_VERSION (${BASH_SOURCE[0]})"
  log_line "arguments: ${*:-(none)}"
  printf '7ZLAF Studio cleanup utility %s\nLog: %s\n\n' "$TOOL_VERSION" "$LOG_FILE"

  resolve_target
  detail "user $TARGET_USER, home $TARGET_HOME, euid $EUID, dry-run=$DRY_RUN, remove-appimages=$REMOVE_APPIMAGES, remove-settings=$REMOVE_SETTINGS"
  detail "config $CONFIG_HOME, data $DATA_HOME, cache $CACHE_HOME, state $STATE_HOME, desktop $DESKTOP_DIR"
  detail "targets: Flatpak $APP_ID (+ extensions), desktop entries named or labelled 7ZLAF Studio"

  discover
  local had_flatpak=${#FLATPAK_REFS[@]}
  ((REMOVE_APPIMAGES)) || KEPT_APPIMAGES=("${APPIMAGES[@]}")
  ((REMOVE_SETTINGS)) || KEPT_SETTINGS=("${SETTINGS_PATHS[@]}")
  if (($(pending_count) == 0)); then
    info "Nothing to clean up. 7ZLAF Studio is not installed or registered for $TARGET_USER."
    report_kept
    detail "exit code $EXIT_OK"
    return "$EXIT_OK"
  fi

  info "Found 7ZLAF Studio items for $TARGET_USER:"
  report
  report_kept
  echo

  if ((!DRY_RUN && !ASSUME_YES)); then
    if [[ ! -t 0 ]]; then
      error "No terminal to confirm on. Re-run with --yes for unattended use."
      return "$EXIT_USAGE"
    fi
    local answer=""
    read -r -p "Remove 7ZLAF Studio and the items listed above? [y/N] " answer
    if [[ ${answer,,} != y && ${answer,,} != yes ]]; then
      info "Cancelled; nothing was changed."
      return "$EXIT_OK"
    fi
    echo
  fi

  close_running
  remove_flatpaks

  local e
  for e in "${DESKTOP_FILES[@]}" "${MIME_FILES[@]}" "${ICON_FILES[@]}"; do remove_path "$e"; done
  rewrite_mimeapps
  if ((REMOVE_APPIMAGES)); then
    for e in "${APPIMAGE_LINKS[@]}" "${APPIMAGES[@]}"; do remove_path "$e"; done
  fi
  if ((REMOVE_SETTINGS)); then
    for e in "${SETTINGS_PATHS[@]}"; do remove_path "$e"; done
  fi
  refresh_caches

  local removed_items=$CHANGES
  ((DRY_RUN)) || verify

  local exit_code=$EXIT_OK
  if ((ERRORS > 0)); then
    error "Cleanup finished with $ERRORS error(s). See $LOG_FILE"
    exit_code=$EXIT_FAILURE
  elif ((DRY_RUN)); then
    info "Dry run complete; nothing was changed. Details: $LOG_FILE"
  else
    info "7ZLAF Studio was removed ($removed_items change(s))."
    [[ -n $BACKUP_DIR ]] && info "Previous file-association lists were saved to $BACKUP_DIR"
    ((had_flatpak)) && info "Shared Flatpak runtimes were kept; 'flatpak uninstall --unused' removes ones no app needs."
    ((${#KEPT_APPIMAGES[@]} + ${#KEPT_SETTINGS[@]})) && info "AppImage files and settings listed as kept above were not deleted."
  fi
  detail "exit code $exit_code"
  return "$exit_code"
}

main "$@"
exit $?
