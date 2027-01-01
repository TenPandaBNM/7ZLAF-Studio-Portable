#!/usr/bin/env python3
"""Live verifier sequentially opening BOTH standalone .xd documents in Adobe XD 61.0.12.1."""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import zipfile

from PIL import ImageGrab

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))
from scripts.export_ui_xd import invalidate_stale_xd_localstate_cache
XD_LOG = Path(r"C:\Users\TenPa\AppData\Local\Packages\Adobe.XD_pc75e8sa7ep4e\LocalState\AdobeXD.log")
XD_PFN = "Adobe.XD_pc75e8sa7ep4e"
ARTIFACT_DIR = Path(
    r"C:\Users\TenPa\.gemini\antigravity\brain\4675d0db-8cb6-42c5-ace4-8cb759205233"
)

ERROR_PATTERNS = (
    "deserializeAGC",
    "Artboard with ref",
    "Interaction.deserialize",
    "InteractionsModel.deserialize",
    "jsconsole | Error:",
    "Error Code",
)

TARGETS = [
    {
        "xd": REPO_ROOT / "exports" / "adobe-xd" / "7ZLAF-Studio-UI.xd",
        "expected_artboards": 63,
        "overview_src": REPO_ROOT / "exports" / "adobe-xd" / "7ZLAF-Studio-All-Artboards.png",
        "live_shot": ARTIFACT_DIR / "adobe-xd-live-desktop-blurs-menus.png",
        "overview_copy": ARTIFACT_DIR / "xd-desktop-overview.png",
    },
    {
        "xd": REPO_ROOT / "exports" / "adobe-xd" / "7ZLAF-Player-Android-UI.xd",
        "expected_artboards": 16,
        "overview_src": REPO_ROOT / "exports" / "adobe-xd" / "7ZLAF-Player-Android-All-Artboards.png",
        "live_shot": ARTIFACT_DIR / "adobe-xd-live-android-split.png",
        "overview_copy": ARTIFACT_DIR / "xd-android-overview.png",
    },
]


def _stop_running_xd() -> None:
    subprocess.run(
        [
            "powershell",
            "-NoProfile",
            "-Command",
            "Get-Process -ErrorAction SilentlyContinue | "
            "Where-Object { $_.ProcessName -in @('XD','Adobe.XD') } | "
            "ForEach-Object { $_ | Stop-Process -Force -ErrorAction SilentlyContinue }",
        ],
        check=False,
        capture_output=True,
    )
    time.sleep(1.5)


def _launch_xd_with_file(xd_path: Path) -> str:
    ps_script = f"""
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$asTaskGeneric = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {{
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
}})[0]
Function Await($WinRtTask, $ResultType) {{
    $asTask = $asTaskGeneric.MakeGenericMethod($ResultType)
    $netTask = $asTask.Invoke($null, @($WinRtTask))
    $netTask.Wait(-1) | Out-Null
    $netTask.Result
}}
[Windows.Storage.StorageFile,Windows.Storage,ContentType=WindowsRuntime] | Out-Null
[Windows.System.Launcher,Windows.System,ContentType=WindowsRuntime] | Out-Null
[Windows.System.LauncherOptions,Windows.System,ContentType=WindowsRuntime] | Out-Null
$file = Await ([Windows.Storage.StorageFile]::GetFileFromPathAsync('{str(xd_path)}')) ([Windows.Storage.StorageFile])
$opts = New-Object Windows.System.LauncherOptions
$opts.TargetApplicationPackageFamilyName = '{XD_PFN}'
$ok = Await ([Windows.System.Launcher]::LaunchFileAsync($file, $opts)) ([bool])
Write-Output "WinRT_LAUNCH=$ok"
"""
    res = subprocess.run(
        ["powershell", "-NoProfile", "-Command", ps_script],
        capture_output=True,
        text=True,
        check=False,
    )
    if res.returncode == 0 and "WinRT_LAUNCH=True" in res.stdout:
        return "WinRT Launcher"
    os.startfile(str(xd_path))  # type: ignore[attr-defined]
    return "os.startfile"


def _focus_and_fit_xd(doc_stem: str) -> tuple[int, int, int, int] | None:
    user32 = ctypes.windll.user32
    user32.SetProcessDPIAware()
    found: list[tuple[int, int]] = []
    EnumWindowsProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def _cb(hwnd: int, _lp: int) -> bool:
        if user32.IsWindowVisible(hwnd):
            n = user32.GetWindowTextLengthW(hwnd)
            if n > 0:
                buf = ctypes.create_unicode_buffer(n + 1)
                user32.GetWindowTextW(hwnd, buf, n + 1)
                if "Adobe XD" in buf.value and doc_stem in buf.value:
                    rect = wintypes.RECT()
                    if user32.GetWindowRect(hwnd, ctypes.byref(rect)):
                        found.append(((rect.right - rect.left) * (rect.bottom - rect.top), hwnd))
        return True

    user32.EnumWindows(EnumWindowsProc(_cb), 0)
    if not found:
        return None
    found.sort(reverse=True)
    hwnd = found[0][1]
    user32.ShowWindow(hwnd, 3)  # SW_MAXIMIZE
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.5)
    # Ctrl+0 = Zoom to Fit All
    user32.keybd_event(0x11, 0, 0, 0)
    user32.keybd_event(0x30, 0, 0, 0)
    time.sleep(0.1)
    user32.keybd_event(0x30, 0, 2, 0)
    user32.keybd_event(0x11, 0, 2, 0)
    time.sleep(1.0)
    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    return (max(0, rect.left), max(0, rect.top), rect.right, rect.bottom)


def _verify_one(target: dict) -> int:
    xd_path: Path = target["xd"]
    marker = f"{xd_path.name} | _onDocumentLoadComplete(): Enabling the canvas"
    print(f"\n=== Live Verifying: {xd_path.name} ===")
    if not xd_path.exists():
        print(f"ERROR: Missing {xd_path}", file=sys.stderr)
        return 1

    _stop_running_xd()
    cache_res = invalidate_stale_xd_localstate_cache(xd_path)
    if cache_res["preserved_user_edits"]:
        print(f"WARNING: Preserved LocalState cache due to user edits: {cache_res['preserved_user_edits']}")
    start_offset = XD_LOG.stat().st_size if XD_LOG.exists() else 0
    method = _launch_xd_with_file(xd_path)
    print(f"Launched via {method} (log offset={start_offset})")

    deadline = time.time() + 50.0
    loaded = False
    tail_text = ""
    while time.time() < deadline:
        time.sleep(0.5)
        try:
            cur_size = XD_LOG.stat().st_size
        except OSError:
            continue
        if cur_size < start_offset:
            start_offset = 0
        if cur_size > start_offset:
            with XD_LOG.open("rb") as f:
                f.seek(start_offset)
                tail_text = f.read().decode("utf-8", errors="replace")
            if marker in tail_text:
                loaded = True
                break

    if not loaded:
        print(f"ERROR: Timed out waiting for {marker}", file=sys.stderr)
        return 2

    time.sleep(3.5)
    with XD_LOG.open("rb") as f:
        f.seek(start_offset)
        tail_text = f.read().decode("utf-8", errors="replace")

    appended = tail_text.splitlines()
    errors = [l for l in appended if any(p in l for p in ERROR_PATTERNS)]
    print(f"Canvas loaded! Appended log lines: {len(appended)} | Matching errors: {len(errors)}")

    # Print manifest identity IDs from the .xd archive
    with zipfile.ZipFile(xd_path, "r") as zf:
        m = json.loads(zf.read("manifest").decode("utf-8"))
    print(
        f"Manifest IDs: id={m.get('id')} | uxdesign#id={m.get('uxdesign#id')} "
        f"| compositeID={m.get('uxdesign#compositeID')} | serializationId={m.get('uxdesign#serializationId')}"
    )

    # Parse 'After loading local document: node count = <N>, component count = <C>'
    exp_abs = int(target["expected_artboards"])
    exp_nodes = 2 * exp_abs + 7
    node_matches = [
        (int(mt.group(1)), int(mt.group(2)))
        for l in appended
        if (mt := re.search(r"After loading local document:\s*node count\s*=\s*(\d+),\s*component count\s*=\s*(\d+)", l))
    ]
    print(f"Expected artboards={exp_abs} (expected node count={exp_nodes}) | Observed log node/comp counts: {node_matches}")

    # Log whether XD opened a snapshot composite or fresh document
    for l in appended:
        if "opened composite" in l or "Invalidating current branch" in l or "Incompatible hash" in l:
            print(f"  DCX: {l.split('|', 2)[-1].strip()[:180]}")

    # Capture live zoomed-to-fit screenshot + copy overview PNG
    rect = _focus_and_fit_xd(xd_path.stem)
    img = ImageGrab.grab(bbox=rect, all_screens=True) if rect else ImageGrab.grab(all_screens=True)
    target["live_shot"].parent.mkdir(parents=True, exist_ok=True)
    img.save(target["live_shot"])
    print(f"Saved live screenshot: {target['live_shot']}")

    if target["overview_src"].exists():
        shutil.copy2(target["overview_src"], target["overview_copy"])
        print(f"Copied overview PNG: {target['overview_copy']}")

    if errors:
        print(f"FAIL: Errors detected in AdobeXD.log for {xd_path.name}:", file=sys.stderr)
        for line in errors[:40]:
            print(f"  {line}", file=sys.stderr)
        return 3

    if not node_matches or node_matches[-1][0] != exp_nodes:
        print(
            f"FAIL: {xd_path.name} loaded stale/wrong node count! "
            f"Expected {exp_nodes} ({exp_abs} artboards), got {node_matches}",
            file=sys.stderr,
        )
        return 4

    print(
        f"PASS: {xd_path.name} loaded in Adobe XD 61.0.12.1 with node count={node_matches[-1][0]} "
        f"(component count={node_matches[-1][1]}, {exp_abs} artboards) and ZERO errors!"
    )
    return 0


def main() -> int:
    for target in TARGETS:
        rc = _verify_one(target)
        if rc != 0:
            return rc
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
