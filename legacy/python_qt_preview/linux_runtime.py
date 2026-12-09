"""Validate the native Wayland endpoint before Qt can abort during startup."""

import os
import socket
import sys
from pathlib import Path


WAYLAND_HELP = "For gamescope, launch with 'gamescope --expose-wayland -- <application>' so native xdg-shell clients are allowed. X11/XWayland fallback is disabled."


def prepare_wayland():
    runtime = Path(os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}")
    inherited = os.environ.get("WAYLAND_SOCKET")
    if inherited:
        try:
            with socket.socket(fileno=os.dup(int(inherited))) as connection:
                connection.getpeername()
        except (ValueError, OSError) as error:
            raise RuntimeError(f"Invalid inherited WAYLAND_SOCKET: {error}. {WAYLAND_HELP}") from error
    else:
        display = os.environ.get("WAYLAND_DISPLAY")
        if display:
            endpoint = Path(display) if Path(display).is_absolute() else runtime / display
        else:
            sockets = [path for path in runtime.glob("*") if path.name.startswith(("wayland-", "gamescope-")) and path.is_socket()]
            if len(sockets) != 1:
                raise RuntimeError(f"No unambiguous native Wayland display in {runtime}. Set WAYLAND_DISPLAY to the compositor socket. {WAYLAND_HELP}")
            endpoint = sockets[0]
            os.environ["WAYLAND_DISPLAY"] = endpoint.name
        if not endpoint.is_socket():
            raise RuntimeError(f"Wayland socket is missing: {endpoint}. {WAYLAND_HELP}")
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
            connection.settimeout(2)
            try:
                connection.connect(str(endpoint))
            except OSError as error:
                raise RuntimeError(f"Cannot connect to Wayland socket {endpoint}: {error}. {WAYLAND_HELP}") from error
    os.environ["XDG_RUNTIME_DIR"] = str(runtime)
    os.environ["QT_QPA_PLATFORM"] = "wayland"
    os.environ.pop("DISPLAY", None)
    app_id = os.environ.get("SteamAppId", "")
    if app_id.isdecimal() and 0 < int(app_id) < 2 ** 32:
        return f"steam_app_{app_id}"
    return os.environ.get("FLATPAK_ID", "com.github.TenPandaBNM.ZLAFStudio")


def report_startup_error(error):
    message = f"7ZLAF Linux startup failed: {error}\n"
    print(message, file=sys.stderr, end="")
    state = Path(os.environ.get("XDG_STATE_HOME", str(Path.home() / ".local" / "state"))) / "7zlaf-studio"
    try:
        state.mkdir(parents=True, exist_ok=True)
        with (state / "startup.log").open("a", encoding="utf-8") as output:
            output.write(message)
    except OSError as log_error:
        print(f"Could not write startup.log: {log_error}", file=sys.stderr)
