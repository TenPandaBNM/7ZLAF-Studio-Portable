"""Local system information for playback test reports."""

import os
import platform
from pathlib import Path
import shutil
import subprocess
import sys


def system_details(player):
    details = [f"SYSTEM: OS={platform.platform()}",
               f"SYSTEM: architecture={platform.machine()}, CPU={platform.processor() or os.environ.get('PROCESSOR_IDENTIFIER', 'unknown')}, logical CPUs={os.cpu_count()}"]
    if platform.system() == "Linux":
        try:
            with Path("/proc/cpuinfo").open(encoding="utf-8") as source:
                model = next((line.split(":", 1)[1].strip() for line in source if line.startswith("model name")), None)
            if model:
                details.append(f"SYSTEM: CPU model={model}")
            with Path("/proc/meminfo").open(encoding="utf-8") as source:
                memory = next((line.split(":", 1)[1].strip() for line in source if line.startswith("MemTotal:")), None)
            if memory:
                details.append(f"SYSTEM: RAM={memory}")
        except OSError as exc:
            details.append(f"SYSTEM: hardware details unavailable: {exc}")
    native = getattr(player, "_FAST_LIB", None)
    if native is None:
        details.append("DECODER WARNING: native accelerator unavailable; using Python fallback")
    else:
        details.append(f"DECODER: native accelerator loaded: {getattr(native, '_name', 'unknown path')}")
    details.append(f"SYSTEM: PortAudio={player.sd.get_portaudio_version()}")
    details.append(f"SYSTEM: default input/output={player.sd.default.device}")
    for device in player.list_audio_output_devices():
        details.append(f"AUDIO DEVICE: index={device.get('index')}; name={device.get('label')}; "
                       f"hostapi={device.get('hostapi')}; hardware_id={device.get('hw_id')}")
    return details


def hwinfo_details():
    name = "system_info.exe" if sys.platform == "win32" else "system_info"
    if getattr(sys, "frozen", False):
        executable = Path(sys._MEIPASS) / "hwinfo" / name
    elif os.environ.get("Z7_HWINFO_BIN"):
        executable = Path(os.environ["Z7_HWINFO_BIN"])
    else:
        found = shutil.which("7zlaf-hwinfo")
        executable = Path(found) if found else None
    if executable is None or not executable.is_file():
        return ["HWINFO WARNING: hwinfo helper not found; system inventory is incomplete"]
    if not os.access(executable, os.X_OK):
        return [f"HWINFO ERROR: helper is not executable: {executable}; check file permissions and mount options. "
                "On Linux, ask the file owner to run chmod 755 on the helper; no privileged changes were made."]
    try:
        result = subprocess.run([str(executable)], capture_output=True, text=True, encoding="utf-8",
                                errors="replace", timeout=60)
    except (OSError, subprocess.SubprocessError) as exc:
        return [f"HWINFO ERROR: {type(exc).__name__}: {exc}"]
    lines = ["HWINFO INVENTORY BEGIN"] + result.stdout.splitlines()
    if result.stderr.strip():
        lines.extend(["HWINFO STDERR:", *result.stderr.splitlines()])
    if result.returncode:
        lines.append(f"HWINFO ERROR: helper exited with status {result.returncode}")
    lines.append("HWINFO INVENTORY END")
    return lines
