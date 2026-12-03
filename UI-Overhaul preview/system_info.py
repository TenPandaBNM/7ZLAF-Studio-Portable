"""Local, on-demand hardware inventory. No renderer or acceleration claims."""

import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import time

from PySide6.QtCore import QThread, Signal


WINDOWS_QUERY = """
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$system = Get-CimInstance -ClassName Win32_ComputerSystem -Property Manufacturer,Model,TotalPhysicalMemory
$cpus = @(Get-CimInstance -ClassName Win32_Processor -Property Name,NumberOfCores,NumberOfLogicalProcessors | Select-Object Name,NumberOfCores,NumberOfLogicalProcessors)
$gpus = @(Get-CimInstance -ClassName Win32_VideoController -Property Name,DriverVersion,Status | Select-Object Name,DriverVersion,Status)
[pscustomobject]@{Manufacturer=$system.Manufacturer; Model=$system.Model; Memory=$system.TotalPhysicalMemory; CPUs=$cpus; GPUs=$gpus} | ConvertTo-Json -Depth 4 -Compress
"""


def run_command(args, diagnostics, cancelled, timeout=20):
    diagnostics.append(f"Trying: {args[0]}")
    env = dict(os.environ)
    if sys.platform.startswith("linux"):
        env.pop("DISPLAY", None)
        env["LC_ALL"] = "C"
        if getattr(sys, "frozen", False):
            original = env.get("LD_LIBRARY_PATH_ORIG")
            if original is None:
                env.pop("LD_LIBRARY_PATH", None)
            else:
                env["LD_LIBRARY_PATH"] = original
    options = {"creationflags": subprocess.CREATE_NO_WINDOW} if sys.platform == "win32" else {}
    try:
        with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env, **options) as process:
            deadline = time.monotonic() + timeout
            while True:
                if cancelled() or time.monotonic() >= deadline:
                    diagnostics.append("Detection cancelled." if cancelled() else f"Timed out after {timeout} seconds.")
                    process.kill()
                    process.communicate()
                    return None
                try:
                    stdout, stderr = process.communicate(timeout=0.1)
                    break
                except subprocess.TimeoutExpired:
                    continue
            if process.returncode:
                diagnostics.append(f"Exit code {process.returncode}: {stderr.decode('utf-8', errors='replace').strip()[:500]}")
                return None
            if stderr.strip():
                diagnostics.append(f"Provider warning: {stderr.decode('utf-8', errors='replace').strip()[:500]}")
            return stdout.decode("utf-8-sig")
    except PermissionError as error:
        diagnostics.append(f"Provider execution denied: {error}. Check the helper's executable permissions, the filesystem noexec mount option, and SELinux/AppArmor policy. Extract on an executable filesystem or reinstall the official package; no permissions or security policy were changed.")
        return None
    except (OSError, UnicodeError) as error:
        diagnostics.append(f"Provider failed: {error}")
        return None


def find_hwinfo():
    name = "zlaf-hwinfo.exe" if sys.platform == "win32" else "zlaf-hwinfo"
    helper = Path(__file__).resolve().parent / "hardware" / name
    return str(helper) if helper.is_file() else None


def parse_hwinfo_report(text):
    lines = text.splitlines()
    if not lines or lines[0] != "7ZLAF-HWINFO/1":
        raise ValueError("Bundled hwinfo returned an unsupported report format")
    if not any(line.startswith("GPU: ") and line[5:].strip() for line in lines):
        raise ValueError("Bundled hwinfo did not expose any GPU entries")
    return "\n".join(lines[1:])


def hwinfo_inventory(executable, diagnostics, cancelled):
    text = run_command([executable], diagnostics, cancelled)
    if text is None:
        return None
    try:
        return parse_hwinfo_report(text)
    except ValueError as error:
        diagnostics.append(f"Bundled lfreist/hwinfo report unavailable: {error}. Using OS fallback.")
        return None


def windows_inventory(diagnostics, cancelled):
    system_root = Path(os.environ.get("SystemRoot", r"C:\Windows"))
    powershell = system_root / "System32" / "WindowsPowerShell" / "v1.0" / "powershell.exe"
    text = run_command([str(powershell), "-NoProfile", "-NonInteractive", "-Command", WINDOWS_QUERY], diagnostics, cancelled)
    if text is None:
        return "Windows hardware query failed. See detection diagnostics below."
    try:
        data = json.loads(text)
        if not isinstance(data, dict) or not isinstance(data.get("CPUs"), list) or not isinstance(data.get("GPUs"), list):
            raise ValueError("Unexpected CIM report structure")
        lines = [f"System: {data.get('Manufacturer', '')} {data.get('Model', '')}".strip()]
        if data.get("Memory") is not None:
            lines.append(f"RAM: {int(data['Memory']) / 1024**3:.2f} GiB")
        for cpu in data["CPUs"]:
            if not isinstance(cpu, dict) or not cpu.get("Name"):
                raise ValueError("CIM returned an invalid CPU entry")
            lines.append(f"CPU: {cpu['Name']} | cores: {cpu.get('NumberOfCores')} | logical: {cpu.get('NumberOfLogicalProcessors')}")
        for gpu in data["GPUs"]:
            if not isinstance(gpu, dict) or not gpu.get("Name"):
                raise ValueError("CIM returned an invalid GPU entry")
            lines.append(f"GPU: {gpu['Name']} | driver: {gpu.get('DriverVersion') or 'not reported'} | status: {gpu.get('Status') or 'not reported'}")
        if not data["GPUs"]:
            lines.append("GPU: Windows did not expose any video controllers.")
        return "\n".join(lines)
    except (ValueError, TypeError) as error:
        diagnostics.append(f"Invalid Windows hardware report: {error}")
        return "Windows hardware report could not be read. See detection diagnostics below."


def read_system_file(path, diagnostics):
    try:
        return path.read_text(encoding="utf-8").strip()
    except (OSError, UnicodeError) as error:
        diagnostics.append(f"Cannot read {path}: {error}")
        return ""


def linux_inventory(diagnostics, cancelled):
    lines = []
    cpu = read_system_file(Path("/proc/cpuinfo"), diagnostics)
    model = re.search(r"^(?:model name|Hardware|Processor)\s*:\s*(.+)$", cpu, re.MULTILINE)
    lines.append(f"CPU: {model.group(1) if model else 'not exposed by /proc/cpuinfo'}")
    memory = read_system_file(Path("/proc/meminfo"), diagnostics)
    total = re.search(r"^MemTotal:\s*(\d+)\s+kB", memory, re.MULTILINE)
    lines.append(f"RAM: {int(total.group(1)) / 1024**2:.2f} GiB" if total else "RAM: not exposed by /proc/meminfo")
    lspci = shutil.which("lspci")
    if lspci:
        text = run_command([lspci, "-nnk"], diagnostics, cancelled)
        if text:
            display = False
            for line in text.splitlines():
                if line and not line[0].isspace():
                    display = bool(re.search(r"(?:VGA compatible|3D|Display) controller", line, re.IGNORECASE))
                    if display:
                        lines.append(f"GPU: {line}")
                elif display and "Kernel driver in use:" in line:
                    lines.append(line.strip())
    else:
        diagnostics.append("lspci not found; checking Linux PCI sysfs.")
    if not any(line.startswith("GPU:") for line in lines):
        try:
            for device in sorted(Path("/sys/bus/pci/devices").iterdir()):
                device_class = read_system_file(device / "class", diagnostics)
                if not device_class or int(device_class, 16) >> 16 != 0x03:
                    continue
                vendor = read_system_file(device / "vendor", diagnostics)
                model_id = read_system_file(device / "device", diagnostics)
                driver = (device / "driver").resolve().name if (device / "driver").exists() else "not bound"
                lines.append(f"GPU: PCI {device.name} | vendor {vendor} | device {model_id} | driver {driver}")
        except (OSError, ValueError) as error:
            diagnostics.append(f"PCI sysfs query failed: {error}")
    if not any(line.startswith("GPU:") for line in lines):
        if Path("/dev/dxg").exists():
            lines.append("GPU: WSL /dev/dxg paravirtualization is present; physical adapter names are not exposed by this PCI inventory.")
        else:
            lines.append("GPU: No display-class adapter exposed by the available Linux interfaces. Sandbox/VM permissions may restrict detection.")
    return "\n".join(lines)


def cpu_capability_report():
    try:
        from numpy._core._multiarray_umath import __cpu_features__ as features
    except (ImportError, AttributeError) as error:
        return f"CPU feature report unavailable: {error}. The decoder uses its baseline build."
    names = ("SSE2", "AVX", "AVX2", "AVX512F", "AVX512BW", "AVX512DQ", "AVX512VL")
    values = ", ".join(f"{name}={'yes' if features[name] else 'no'}" if name in features else f"{name}=unknown" for name in names)
    return (f"CPU features usable by NumPy: {values}\n"
            "Decoder build: baseline native CPU path; no AVX-512 or shared GPU memory required.\n"
            "GPU zero-copy capability is not inferred from CPU or GPU model.")


def collect_system_info(cancelled=lambda: False):
    diagnostics = []
    base = [f"OS: {platform.system()} {platform.release()}", f"Architecture: {platform.machine()}",
            f"Logical CPUs: {os.cpu_count()}", cpu_capability_report()]
    executable = find_hwinfo()
    inventory = None
    source = "Bundled lfreist/hwinfo (MIT, native OS helper)"
    if executable and not cancelled():
        inventory = hwinfo_inventory(executable, diagnostics, cancelled)
    else:
        diagnostics.append("Bundled lfreist/hwinfo helper not found; using operating-system defaults. Rebuild/install the current preview to include it.")
    if cancelled():
        return "Hardware detection cancelled."
    if not inventory:
        if sys.platform == "win32":
            source = "Windows CIM (Win32_ComputerSystem, Win32_Processor, Win32_VideoController)"
            inventory = windows_inventory(diagnostics, cancelled)
        elif sys.platform.startswith("linux"):
            source = "Linux /proc, lspci and PCI sysfs"
            inventory = linux_inventory(diagnostics, cancelled)
        else:
            source = "Python platform"
            inventory = "Detailed GPU detection is currently supported on Windows and Linux only."
    diagnostics.append(f"Selected source: {source}")
    return "\n".join([*base, f"Hardware source: {source}", "", inventory, "", "Detection diagnostics:", *diagnostics])


class SystemInfoWorker(QThread):
    report_ready = Signal(str)

    def __init__(self, parent=None):
        super().__init__(parent)
        self.report = None

    def run(self):
        self.report = collect_system_info(self.isInterruptionRequested)
        self.report_ready.emit(self.report)
