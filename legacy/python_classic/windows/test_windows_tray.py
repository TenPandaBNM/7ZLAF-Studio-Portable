"""Focused Windows optical tray control tests for windows/src/7zlaf_player.py.

No physical optical drive is required or actuated.
Run on Windows: python -m unittest discover -s windows -p test_windows_tray.py -v
"""

import ast
import ctypes
import ctypes.wintypes as wt
import glob
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import threading
import time
import types
import unittest
from unittest import mock


SOURCE = Path(__file__).parent / "src" / "7zlaf_player.py"
TREE = ast.parse(SOURCE.read_text(encoding="utf-8"), filename=str(SOURCE))

IOCTL_STORAGE_MEDIA_REMOVAL = 0x002D4804
IOCTL_STORAGE_EJECT_MEDIA = 0x002D4808
IOCTL_STORAGE_LOAD_MEDIA = 0x002D480C
IOCTL_STORAGE_LOAD_MEDIA2 = 0x002D080C
HIGH_64BIT_HANDLE = 0x000001A2B3C4D5E0


def load_tray_namespace():
    """Load production Windows tray definitions from windows/src/7zlaf_player.py without GUI init."""
    target_assigns = {
        "_WIN_IOCTL_SCSI_PASS_THROUGH_DIRECT",
        "_WIN_SCSI_IOCTL_DATA_IN",
    }
    target_classes = {
        "_WinScsiPassThroughDirect",
        "_WinScsiPassThroughDirectWithSense",
    }
    target_funcs = {
        "_win_kernel32",
        "_win_cd_open",
        "_win_sptd_exec",
        "detect_optical_drives",
        "_normalize_optical_dev",
        "_control_tray_windows",
        "control_optical_tray",
        "close_optical_tray",
    }
    body = []
    eject_defs = []
    found = set()
    for node in TREE.body:
        if isinstance(node, ast.Assign):
            names = {t.id for t in node.targets if isinstance(t, ast.Name)}
            if names & target_assigns:
                body.append(node)
                found |= (names & target_assigns)
        elif isinstance(node, ast.ClassDef) and node.name in target_classes:
            body.append(node)
            found.add(node.name)
        elif isinstance(node, ast.FunctionDef):
            if node.name in target_funcs:
                body.append(node)
                found.add(node.name)
            elif node.name == "eject_optical_drive":
                eject_defs.append(node)
    if not eject_defs:
        raise RuntimeError("Missing eject_optical_drive definition")
    body.append(eject_defs[-1])
    found.add("eject_optical_drive")
    expected = target_assigns | target_classes | target_funcs | {"eject_optical_drive"}
    missing = expected - found
    if missing:
        raise RuntimeError(f"Missing tray definitions in {SOURCE}: {sorted(missing)}")

    namespace = {
        "ctypes": ctypes,
        "_z7_ct": ctypes,
        "os": os,
        "_z7_os": os,
        "re": re,
        "glob": glob,
        "_z7_glob": glob,
        "shutil": shutil,
        "_z7_shutil": shutil,
        "subprocess": subprocess,
        "_z7_subp": subprocess,
        "time": time,
        "_z7_t": time,
        "threading": threading,
        "_z7_threading": threading,
        "_z7_fcntl": None,
        "_win_k32": None,
    }
    module = ast.Module(body=body, type_ignores=[])
    exec(compile(ast.fix_missing_locations(module), str(SOURCE), "exec"), namespace)
    return namespace


@unittest.skipUnless(sys.platform == "win32", "Windows native optical tray tests")
class WindowsTrayControlTests(unittest.TestCase):
    def setUp(self):
        self.ns = load_tray_namespace()

    def test_64bit_win32_dll_signatures_and_pointer_width(self):
        self.assertEqual(ctypes.sizeof(ctypes.c_void_p), 8)
        self.assertEqual(ctypes.c_void_p(-1).value, 0xFFFFFFFFFFFFFFFF)

        captured_winmm = []
        real_windll = ctypes.WinDLL

        def capture_windll(name, *args, **kwargs):
            dll = real_windll(name, *args, **kwargs)
            if name == "winmm":
                captured_winmm.append(dll)
            return dll

        real_k32 = self.ns["_win_kernel32"]()
        fake_k32 = mock.Mock()
        fake_k32.GetDriveTypeW.return_value = 5
        fake_k32.CreateFileW.return_value = ctypes.c_void_p(-1).value

        # Verify real kernel32 typing when _control_tray_windows inspects a real WinDLL on a safe missing drive.
        unused = next(
            (f"{chr(65 + i)}:" for i in range(25, 2, -1)
             if not (ctypes.windll.kernel32.GetLogicalDrives() & (1 << i))),
            None,
        )
        if unused is not None:
            ok, detail = self.ns["_control_tray_windows"](unused, True)
            self.assertFalse(ok)
            self.assertIn(f"Optical drive {unused} not found", detail)

        self.assertIs(real_k32.CreateFileW.restype, wt.HANDLE)
        self.assertEqual(real_k32.DeviceIoControl.argtypes[0], wt.HANDLE)
        self.assertIs(real_k32.CloseHandle.argtypes[0], wt.HANDLE)
        if unused is not None:
            self.assertIs(real_k32.DeviceIoControl.restype, wt.BOOL)
            self.assertIs(real_k32.CloseHandle.restype, wt.BOOL)
            self.assertIs(real_k32.GetDriveTypeW.restype, wt.UINT)
            self.assertEqual(real_k32.GetDriveTypeW.argtypes, [wt.LPCWSTR])

        # Verify real winmm DLL typing and live mciGetErrorStringW formatting on an unassigned drive letter.
        if unused is not None:
            with mock.patch.dict(self.ns, {"_win_kernel32": lambda: fake_k32}), \
                 mock.patch.object(ctypes, "WinDLL", side_effect=capture_windll):
                ok, detail = self.ns["_control_tray_windows"](unused, True)
            self.assertFalse(ok)
            self.assertEqual(len(captured_winmm), 1)
            real_winmm = captured_winmm[0]
            self.assertIs(real_winmm.mciSendStringW.restype, wt.DWORD)
            self.assertEqual(
                real_winmm.mciSendStringW.argtypes,
                [wt.LPCWSTR, wt.LPWSTR, wt.UINT, wt.HANDLE],
            )
            self.assertIs(real_winmm.mciGetErrorStringW.restype, wt.BOOL)
            self.assertEqual(
                real_winmm.mciGetErrorStringW.argtypes,
                [wt.DWORD, wt.LPWSTR, wt.UINT],
            )
            self.assertIn(f"Win32 MCI open {unused} error ", detail)
            self.assertRegex(detail, rf"Win32 MCI open {re.escape(unused)} error \d+ \(.+\)")

    def test_64bit_high_handles_marshaled_via_winfunctype_for_eject_and_load(self):
        create_proto = ctypes.WINFUNCTYPE(
            wt.HANDLE, wt.LPCWSTR, wt.DWORD, wt.DWORD, wt.LPVOID, wt.DWORD, wt.DWORD, wt.HANDLE
        )
        ioctl_proto = ctypes.WINFUNCTYPE(
            wt.BOOL, wt.HANDLE, wt.DWORD, wt.LPVOID, wt.DWORD,
            wt.LPVOID, wt.DWORD, ctypes.POINTER(wt.DWORD), wt.LPVOID,
        )
        close_proto = ctypes.WINFUNCTYPE(wt.BOOL, wt.HANDLE)
        dtype_proto = ctypes.WINFUNCTYPE(wt.UINT, wt.LPCWSTR)

        for open_tray, expected_code, expected_label in (
            (True, IOCTL_STORAGE_EJECT_MEDIA, "Win32 DeviceIoControl (EJECT)"),
            (False, IOCTL_STORAGE_LOAD_MEDIA, "Win32 DeviceIoControl (LOAD)"),
        ):
            with self.subTest(open_tray=open_tray):
                events = []

                @dtype_proto
                def fake_drive_type(root):
                    events.append(("dtype", root))
                    return 5

                @create_proto
                def fake_create(path, access, share, sec, disp, flags, template):
                    events.append(("open", path, access, share, disp))
                    return HIGH_64BIT_HANDLE

                @ioctl_proto
                def fake_ioctl(handle, code, in_buf, in_size, out_buf, out_size, bytes_ret, overlapped):
                    payload = ctypes.string_at(in_buf, in_size) if (in_buf and in_size) else b""
                    events.append(("ioctl", handle, code, payload))
                    bytes_ret[0] = 0
                    return 1

                @close_proto
                def fake_close(handle):
                    events.append(("close", handle))
                    return 1

                k32 = types.SimpleNamespace(
                    GetDriveTypeW=fake_drive_type,
                    CreateFileW=fake_create,
                    DeviceIoControl=fake_ioctl,
                    CloseHandle=fake_close,
                )
                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
                     mock.patch.object(ctypes, "WinDLL") as windll_mock:
                    fn = self.ns["eject_optical_drive"] if open_tray else self.ns["close_optical_tray"]
                    ok, detail = fn("e:\\")

                self.assertTrue(ok)
                self.assertEqual(detail, expected_label)
                windll_mock.assert_not_called()
                self.assertEqual(
                    events,
                    [
                        ("dtype", "E:\\"),
                        ("open", "\\\\.\\E:", 0x80000000, 0x03, 3),
                        ("ioctl", HIGH_64BIT_HANDLE, IOCTL_STORAGE_MEDIA_REMOVAL, b"\x00"),
                        ("ioctl", HIGH_64BIT_HANDLE, expected_code, b""),
                        ("close", HIGH_64BIT_HANDLE),
                    ],
                )

    def test_invalid_64bit_handles_skip_ioctl_and_closehandle(self):
        for bad_handle in (ctypes.c_void_p(-1).value, None, 0, -1):
            with self.subTest(bad_handle=bad_handle):
                k32 = mock.Mock()
                k32.GetDriveTypeW.return_value = 5
                k32.CreateFileW.return_value = bad_handle
                winmm = mock.Mock()
                winmm.mciSendStringW.side_effect = [0, 0, 0]

                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
                     mock.patch.object(ctypes, "get_last_error", return_value=2), \
                     mock.patch.object(ctypes, "WinDLL", return_value=winmm):
                    ok, detail = self.ns["_control_tray_windows"]("F:", True)

                self.assertFalse(ok)
                self.assertIn("Win32 MCI set F: door open could not be verified", detail)
                self.assertIn("CHECK_VERIFY2 open \\\\.\\F: failed", detail)
                k32.DeviceIoControl.assert_not_called()
                k32.CloseHandle.assert_not_called()

    def test_drive_selection_parsing_blank_detection_and_invalid_inputs(self):
        valid_inputs = [
            ("g:", "G:"),
            ("G:\\", "G:"),
            ("g:/", "G:"),
            ("\\\\.\\g:", "G:"),
            ("\\\\?\\G:\\", "G:"),
            ("g", "G:"),
            ("G: [BD-ROM]", "G:"),
            ("USB Optical Drive (G:)", "G:"),
        ]
        for raw, expected_drive in valid_inputs:
            with self.subTest(raw=raw):
                k32 = mock.Mock()
                k32.GetDriveTypeW.return_value = 5
                k32.CreateFileW.return_value = HIGH_64BIT_HANDLE
                k32.DeviceIoControl.return_value = 1
                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}):
                    ok, _ = self.ns["_control_tray_windows"](raw, True)
                self.assertTrue(ok)
                k32.CreateFileW.assert_called_once_with(
                    f"\\\\.\\{expected_drive}", 0x80000000, 3, None, 3, 0, None
                )

        # Blank input uses detect_optical_drives() rather than hardcoding D:
        k32 = mock.Mock()
        k32.GetDriveTypeW.return_value = 5
        k32.CreateFileW.return_value = HIGH_64BIT_HANDLE
        k32.DeviceIoControl.return_value = 1
        with mock.patch.dict(self.ns, {
            "_win_kernel32": lambda: k32,
            "detect_optical_drives": lambda: ["H:"],
        }):
            ok, detail = self.ns["control_optical_tray"]("", open_tray=False)
        self.assertTrue(ok)
        self.assertEqual(detail, "Win32 DeviceIoControl (LOAD)")
        k32.CreateFileW.assert_called_once_with("\\\\.\\H:", 0x80000000, 3, None, 3, 0, None)

        # Blank input when no optical drive exists returns clear error without touching D:
        k32_unused = mock.Mock()
        with mock.patch.dict(self.ns, {
            "_win_kernel32": lambda: k32_unused,
            "detect_optical_drives": lambda: [],
        }):
            ok, detail = self.ns["_control_tray_windows"]("   ", True)
        self.assertFalse(ok)
        self.assertEqual(detail, "No optical drive detected")
        k32_unused.CreateFileW.assert_not_called()

        # Malformed / non-Windows paths never silently fall back to D:
        for invalid in ("invalid", "/dev/sr0", "9:", "C:\\Users\\Public", "\\\\.\\PhysicalDrive0"):
            with self.subTest(invalid=invalid):
                k32_bad = mock.Mock()
                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_bad}), \
                     mock.patch.object(ctypes, "WinDLL") as windll_mock:
                    ok, detail = self.ns["_control_tray_windows"](invalid, True)
                self.assertFalse(ok)
                self.assertIn("Invalid Windows optical drive", detail)
                k32_bad.CreateFileW.assert_not_called()
                windll_mock.assert_not_called()

    def test_non_optical_and_missing_drives_rejected_safely(self):
        for dtype, expected_fragment in (
            (0, "not found"),
            (1, "not found"),
            (2, "not an optical drive"),
            (3, "not an optical drive"),
            (4, "not an optical drive"),
            (6, "not an optical drive"),
        ):
            with self.subTest(dtype=dtype):
                k32 = mock.Mock()
                k32.GetDriveTypeW.return_value = dtype
                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
                     mock.patch.object(ctypes, "WinDLL") as windll_mock:
                    ok, detail = self.ns["_control_tray_windows"]("D:", True)
                self.assertFalse(ok)
                self.assertIn(expected_fragment, detail)
                k32.CreateFileW.assert_not_called()
                windll_mock.assert_not_called()

        # Safe live check against real Windows system drive C: (DRIVE_FIXED == 3)
        for open_tray in (True, False):
            ok, detail = self.ns["_control_tray_windows"]("C:", open_tray)
            self.assertFalse(ok)
            self.assertIn("Drive C: is not an optical drive", detail)

    def test_load_uses_file_read_attributes_and_load_media2_when_generic_read_blocked(self):
        secondary_handle = HIGH_64BIT_HANDLE + 0x20
        for win_err in (5, 32):
            with self.subTest(win_err=win_err):
                k32 = mock.Mock()
                k32.GetDriveTypeW.return_value = 5
                k32.CreateFileW.side_effect = [ctypes.c_void_p(-1).value, secondary_handle]
                k32.DeviceIoControl.return_value = 1

                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
                     mock.patch.object(ctypes, "get_last_error", return_value=win_err), \
                     mock.patch.object(ctypes, "WinDLL") as windll_mock:
                    ok, detail = self.ns["_control_tray_windows"]("E:", False)

                self.assertTrue(ok)
                self.assertEqual(detail, "Win32 DeviceIoControl (LOAD)")
                windll_mock.assert_not_called()
                self.assertEqual(k32.CreateFileW.call_count, 2)
                self.assertEqual(k32.CreateFileW.call_args_list[0].args[:3], ("\\\\.\\E:", 0x80000000, 3))
                self.assertEqual(k32.CreateFileW.call_args_list[1].args[:3], ("\\\\.\\E:", 0x80, 7))
                self.assertEqual(k32.DeviceIoControl.call_args.args[:2], (secondary_handle, IOCTL_STORAGE_LOAD_MEDIA2))
                k32.CloseHandle.assert_called_once_with(secondary_handle)

    def test_selected_drive_mci_fallback_for_eject_and_load_closes_alias(self):
        tid = threading.get_ident()
        expected_alias = f"zlaf_cd_J_{tid}"

        for open_tray, door_word, expected_detail in (
            (True, "open", "Win32 MCI (EJECT)"),
            (False, "closed", "Win32 MCI (LOAD)"),
        ):
            with self.subTest(open_tray=open_tray):
                opened_handles = []
                closed_handles = []
                mci_done = [False]
                last_err = [1]
                k32 = mock.Mock()
                k32.GetDriveTypeW.return_value = 5

                def fake_open(_path, _access, _share, _sec, _disp, _flags, _tmpl):
                    h_val = HIGH_64BIT_HANDLE + len(opened_handles) * 0x10
                    opened_handles.append(h_val)
                    return h_val

                def fake_ioctl(_h, code, in_buf, in_size, *_rest):
                    if code == IOCTL_STORAGE_MEDIA_REMOVAL:
                        last_err[0] = 0
                        return 1
                    if code == 0x002D0800:  # IOCTL_STORAGE_CHECK_VERIFY2
                        if open_tray:
                            if not mci_done[0]:
                                last_err[0] = 0
                                return 1
                            last_err[0] = 21
                            return 0
                        last_err[0] = 21
                        return 0
                    if code == 0x0004D014 and in_buf and in_size:
                        req_ptr = ctypes.cast(in_buf, ctypes.POINTER(self.ns["_WinScsiPassThroughDirectWithSense"]))
                        if req_ptr.contents.sptd.Cdb[0] == 0x4A and req_ptr.contents.sptd.DataBuffer:
                            door_byte = (0x01 if mci_done[0] else 0x02) if open_tray else (0x00 if mci_done[0] else 0x01)
                            gesn_resp = bytes((0x00, 0x06, 0x04, 0x54, 0x00, door_byte, 0x00, 0x00))
                            ctypes.memmove(req_ptr.contents.sptd.DataBuffer, gesn_resp, len(gesn_resp))
                            req_ptr.contents.sptd.ScsiStatus = 0
                            last_err[0] = 0
                            return 1
                    last_err[0] = 1
                    return 0

                k32.CreateFileW.side_effect = fake_open
                k32.DeviceIoControl.side_effect = fake_ioctl
                k32.CloseHandle.side_effect = lambda h: (closed_handles.append(h) or 1)

                mci_cmds = []
                winmm = mock.Mock()

                def fake_mci(cmd, ret_buf, ret_len, hwnd):
                    mci_cmds.append((cmd, ret_buf, ret_len, hwnd))
                    if cmd.startswith("set "):
                        mci_done[0] = True
                    return 0

                winmm.mciSendStringW.side_effect = fake_mci

                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
                     mock.patch.object(ctypes, "get_last_error", side_effect=lambda: last_err[0]), \
                     mock.patch.object(ctypes, "WinDLL", return_value=winmm):
                    ok, detail = self.ns["_control_tray_windows"]("j:\\", open_tray)

                self.assertTrue(ok)
                self.assertEqual(detail, expected_detail)
                self.assertEqual(closed_handles, opened_handles)
                self.assertEqual(
                    mci_cmds,
                    [
                        (f"open J: type cdaudio alias {expected_alias} shareable wait", None, 0, None),
                        (f"set {expected_alias} door {door_word} wait", None, 0, None),
                        (f"close {expected_alias} wait", None, 0, None),
                    ],
                )

    def test_combined_win32_and_mci_errors_reported_and_handles_cleaned_up(self):
        tid = threading.get_ident()
        expected_alias = f"zlaf_cd_K_{tid}"

        # Case 1: DeviceIoControl + SCSI SPTD fail + MCI set door closed fails (e.g. manual slimline tray)
        opened_handles = []
        closed_handles = []
        k32 = mock.Mock()
        k32.GetDriveTypeW.return_value = 5

        def fake_open(_path, _access, _share, _sec, _disp, _flags, _tmpl):
            h_val = HIGH_64BIT_HANDLE + len(opened_handles) * 0x10
            opened_handles.append(h_val)
            return h_val

        k32.CreateFileW.side_effect = fake_open
        k32.DeviceIoControl.side_effect = lambda _h, code, *_r: (1 if code == IOCTL_STORAGE_MEDIA_REMOVAL else 0)
        k32.CloseHandle.side_effect = lambda h: (closed_handles.append(h) or 1)

        mci_cmds = []
        winmm = mock.Mock()

        def fake_mci_fail_set(cmd, _buf, _len, _hwnd):
            mci_cmds.append(cmd)
            if cmd.startswith("set "):
                return 274  # MCIERR_UNSUPPORTED_FUNCTION
            return 0

        def fake_mci_err_text(code, buf, buf_len):
            text = "Unsupported function." if code == 274 else ""
            if text and buf_len > len(text):
                buf.value = text
                return 1
            return 0

        winmm.mciSendStringW.side_effect = fake_mci_fail_set
        winmm.mciGetErrorStringW.side_effect = fake_mci_err_text

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
             mock.patch.object(ctypes, "get_last_error", return_value=1), \
             mock.patch.object(ctypes, "WinDLL", return_value=winmm):
            ok, detail = self.ns["_control_tray_windows"]("K:", False)

        self.assertFalse(ok)
        self.assertIn("Win32 DeviceIoControl LOAD failed on K: (WinError 1", detail)
        self.assertIn("Win32 SCSI START_STOP_UNIT LOAD failed on K: (WinError 1", detail)
        self.assertIn("Win32 MCI set K: door closed error 274 (Unsupported function.)", detail)
        self.assertEqual(closed_handles, opened_handles)
        self.assertEqual(
            mci_cmds,
            [
                f"open K: type cdaudio alias {expected_alias} shareable wait",
                f"set {expected_alias} door closed wait",
                f"close {expected_alias} wait",
            ],
        )

        # Case 2: CreateFileW fails + winmm DLL unavailable
        k32_fail_open = mock.Mock()
        k32_fail_open.GetDriveTypeW.return_value = 5
        k32_fail_open.CreateFileW.return_value = ctypes.c_void_p(-1).value

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_fail_open}), \
             mock.patch.object(ctypes, "get_last_error", return_value=21), \
             mock.patch.object(ctypes, "WinDLL", side_effect=OSError("winmm load error")):
            ok, detail = self.ns["_control_tray_windows"]("K:", True)

        self.assertFalse(ok)
        self.assertIn("Win32 CreateFileW \\\\.\\K: failed (WinError 21", detail)
        self.assertIn("Win32 MCI unavailable: winmm load error", detail)
        k32_fail_open.CloseHandle.assert_not_called()

    def test_eject_firmware_lock_cycle_recovers_after_initial_winerror_1(self):
        # Simulates WSL/firmware PREVENT ALLOW MEDIUM REMOVAL (Prevent=1) where cdrom.sys LockCount==0:
        # first IOCTL_STORAGE_EJECT_MEDIA fails (WinError 1), then MEDIA_REMOVAL(1)->(0) unlocks and ejects.
        calls = []
        eject_attempts = [0]
        k32 = mock.Mock()
        k32.GetDriveTypeW.return_value = 5
        k32.CreateFileW.return_value = HIGH_64BIT_HANDLE

        def fake_ioctl(handle, code, in_buf, in_size, *_rest):
            payload = ctypes.string_at(ctypes.cast(in_buf, ctypes.c_void_p).value, in_size) if (in_buf and in_size) else b""
            calls.append((handle, code, payload))
            if code == IOCTL_STORAGE_MEDIA_REMOVAL:
                return 1
            if code == IOCTL_STORAGE_EJECT_MEDIA:
                eject_attempts[0] += 1
                return 1 if eject_attempts[0] >= 2 else 0
            return 0

        k32.DeviceIoControl.side_effect = fake_ioctl
        k32.CloseHandle.return_value = 1

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
             mock.patch.object(ctypes, "get_last_error", return_value=1), \
             mock.patch.object(ctypes, "WinDLL") as windll_mock:
            ok, detail = self.ns["_control_tray_windows"]("F:", True)

        self.assertTrue(ok)
        self.assertEqual(detail, "Win32 DeviceIoControl (EJECT)")
        windll_mock.assert_not_called()
        self.assertEqual(
            calls,
            [
                (HIGH_64BIT_HANDLE, IOCTL_STORAGE_MEDIA_REMOVAL, b"\x00"),
                (HIGH_64BIT_HANDLE, IOCTL_STORAGE_EJECT_MEDIA, b""),
                (HIGH_64BIT_HANDLE, IOCTL_STORAGE_MEDIA_REMOVAL, b"\x01"),
                (HIGH_64BIT_HANDLE, IOCTL_STORAGE_MEDIA_REMOVAL, b"\x00"),
                (HIGH_64BIT_HANDLE, IOCTL_STORAGE_EJECT_MEDIA, b""),
            ],
        )
        k32.CloseHandle.assert_called_once_with(HIGH_64BIT_HANDLE)

    def test_eject_volume_dismount_requires_fsctl_lock_volume_success(self):
        # 1. Safety guard: when FSCTL_LOCK_VOLUME (0x00090018) fails, FSCTL_DISMOUNT_VOLUME (0x00090020)
        #    and FSCTL_UNLOCK_VOLUME (0x0009001C) MUST NOT be called.
        unlocked_codes = []
        k32_nolock = mock.Mock()
        k32_nolock.GetDriveTypeW.return_value = 5
        k32_nolock.CreateFileW.side_effect = [
            HIGH_64BIT_HANDLE, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value,
        ]
        k32_nolock.DeviceIoControl.side_effect = lambda _h, code, *_r: (
            unlocked_codes.append(code) or (1 if code == IOCTL_STORAGE_MEDIA_REMOVAL else 0)
        )
        k32_nolock.CloseHandle.return_value = 1

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_nolock}), \
             mock.patch.object(ctypes, "get_last_error", return_value=5), \
             mock.patch.object(ctypes, "WinDLL", side_effect=OSError("no mci")):
            ok_nl, detail_nl = self.ns["_control_tray_windows"]("F:", True)

        self.assertFalse(ok_nl)
        self.assertIn(0x00090018, unlocked_codes)
        self.assertNotIn(0x00090020, unlocked_codes)
        self.assertNotIn(0x0009001C, unlocked_codes)
        self.assertIn("Win32 FSCTL_LOCK_VOLUME failed on F:", detail_nl)
        k32_nolock.CloseHandle.assert_called_once_with(HIGH_64BIT_HANDLE)

        # 2. When FSCTL_LOCK_VOLUME succeeds, FSCTL_DISMOUNT_VOLUME + EJECT retry run, and FSCTL_UNLOCK_VOLUME cleans up.
        locked_codes = []
        k32_locked = mock.Mock()
        k32_locked.GetDriveTypeW.return_value = 5
        k32_locked.CreateFileW.side_effect = [
            HIGH_64BIT_HANDLE, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value,
        ]

        def fake_locked_ioctl(_h, code, *_rest):
            locked_codes.append(code)
            if code in (IOCTL_STORAGE_MEDIA_REMOVAL, 0x00090018, 0x00090020, 0x0009001C):
                return 1
            return 0

        k32_locked.DeviceIoControl.side_effect = fake_locked_ioctl
        k32_locked.CloseHandle.return_value = 1

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_locked}), \
             mock.patch.object(ctypes, "get_last_error", return_value=5), \
             mock.patch.object(ctypes, "WinDLL", side_effect=OSError("no mci")):
            ok_lk, _ = self.ns["_control_tray_windows"]("F:", True)

        self.assertFalse(ok_lk)
        self.assertIn(0x00090018, locked_codes)
        self.assertIn(0x00090020, locked_codes)
        self.assertEqual(locked_codes[-1], 0x0009001C)
        k32_locked.CloseHandle.assert_called_once_with(HIGH_64BIT_HANDLE)

    def test_scsi_sptd_start_stop_unit_fallback_for_eject_and_load(self):
        for open_tray, expected_loej, expected_detail in (
            (True, 0x02, "Win32 SCSI START_STOP_UNIT (EJECT)"),
            (False, 0x03, "Win32 SCSI START_STOP_UNIT (LOAD)"),
        ):
            with self.subTest(open_tray=open_tray):
                cdbs = []
                data_dirs = []
                k32 = mock.Mock()
                k32.GetDriveTypeW.return_value = 5
                k32.CreateFileW.side_effect = [HIGH_64BIT_HANDLE, HIGH_64BIT_HANDLE + 0x40]
                k32.CloseHandle.return_value = 1

                def fake_ioctl(handle, code, in_buf, in_size, *_rest):
                    if code == self.ns["_WIN_IOCTL_SCSI_PASS_THROUGH_DIRECT"]:
                        raw = ctypes.string_at(ctypes.cast(in_buf, ctypes.c_void_p).value, in_size)
                        self.assertEqual(int.from_bytes(raw[0:2], "little"), 56)
                        cdb_len = raw[6]
                        data_dirs.append(raw[8])
                        cdbs.append((handle, raw[36:36 + cdb_len]))
                        return 1
                    return 0

                k32.DeviceIoControl.side_effect = fake_ioctl

                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32}), \
                     mock.patch.object(ctypes, "get_last_error", return_value=1), \
                     mock.patch.object(ctypes, "WinDLL") as windll_mock:
                    ok, detail = self.ns["_control_tray_windows"]("F:", open_tray)

                self.assertTrue(ok)
                self.assertEqual(detail, expected_detail)
                windll_mock.assert_not_called()
                self.assertEqual(data_dirs, [2, 2])
                self.assertEqual(
                    cdbs,
                    [
                        (HIGH_64BIT_HANDLE + 0x40, bytes((0x1E, 0x00, 0x00, 0x00, 0x00, 0x00))),
                        (HIGH_64BIT_HANDLE + 0x40, bytes((0x1B, 0x00, 0x00, 0x00, expected_loej, 0x00))),
                    ],
                )
                self.assertEqual(
                    [c.args[0] for c in k32.CloseHandle.call_args_list],
                    [HIGH_64BIT_HANDLE, HIGH_64BIT_HANDLE + 0x40],
                )

    def test_mci_false_and_unverified_success_rejected(self):
        winmm_ok = mock.Mock()
        winmm_ok.mciSendStringW.return_value = 0

        def open_only_attr(_path, access, *_rest):
            return HIGH_64BIT_HANDLE if access == 0x80 else ctypes.c_void_p(-1).value

        # 1. Eject false-positive guard: mcicda returns 0, but IOCTL_STORAGE_CHECK_VERIFY2 (0x002D0800) stays ready (1).
        k32_false_ej = mock.Mock()
        k32_false_ej.GetDriveTypeW.return_value = 5
        k32_false_ej.CreateFileW.side_effect = open_only_attr
        k32_false_ej.DeviceIoControl.side_effect = lambda _h, code, *_r: (1 if code == 0x002D0800 else 0)
        k32_false_ej.CloseHandle.return_value = 1

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_false_ej}), \
             mock.patch.object(ctypes, "get_last_error", return_value=5), \
             mock.patch.object(ctypes, "WinDLL", return_value=winmm_ok), \
             mock.patch.object(time, "sleep"):
            ok, detail = self.ns["_control_tray_windows"]("F:", True)

        self.assertFalse(ok)
        self.assertIn("Win32 MCI set F: door open reported success without ejecting media", detail)

        # 2. Unverified MCI guard (both EJECT and LOAD): when probes cannot verify tray/media state, MCI 0 is rejected.
        for open_tray, door_word in ((True, "open"), (False, "closed")):
            with self.subTest(unverified_open_tray=open_tray):
                k32_unverified = mock.Mock()
                k32_unverified.GetDriveTypeW.return_value = 5
                k32_unverified.CreateFileW.side_effect = open_only_attr
                k32_unverified.DeviceIoControl.return_value = 0
                k32_unverified.CloseHandle.return_value = 1

                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_unverified}), \
                     mock.patch.object(ctypes, "get_last_error", return_value=5), \
                     mock.patch.object(ctypes, "WinDLL", return_value=winmm_ok), \
                     mock.patch.object(time, "sleep"):
                    ok_u, detail_u = self.ns["_control_tray_windows"]("F:", open_tray)

                self.assertFalse(ok_u)
                self.assertIn(f"Win32 MCI set F: door {door_word} could not be verified", detail_u)
                self.assertIn("CHECK_VERIFY2 failed on F:", detail_u)

        # 3. Eject verified success: CHECK_VERIFY2 transitions from ready (1) before MCI to not-ready (0, WinError 21) after MCI.
        cv2_states = [1, 0]
        last_err = [5]
        k32_real_ej = mock.Mock()
        k32_real_ej.GetDriveTypeW.return_value = 5
        k32_real_ej.CreateFileW.side_effect = open_only_attr
        k32_real_ej.CloseHandle.return_value = 1

        def ioctl_transition(_h, code, *_r):
            if code == 0x002D0800:
                val = cv2_states.pop(0) if cv2_states else 0
                last_err[0] = 0 if val else 21
                return val
            return 0

        k32_real_ej.DeviceIoControl.side_effect = ioctl_transition

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_real_ej}), \
             mock.patch.object(ctypes, "get_last_error", side_effect=lambda: last_err[0]), \
             mock.patch.object(ctypes, "WinDLL", return_value=winmm_ok):
            ok2, detail2 = self.ns["_control_tray_windows"]("F:", True)

        self.assertTrue(ok2)
        self.assertEqual(detail2, "Win32 MCI (EJECT)")

    def test_cleanup_errors_explicitly_reported_for_closehandle_unlock_and_mci_close(self):
        # 1. CloseHandle failure on primary volume handle is explicitly surfaced rather than swallowed.
        k32_bad_close = mock.Mock()
        k32_bad_close.GetDriveTypeW.return_value = 5
        k32_bad_close.CreateFileW.side_effect = [
            HIGH_64BIT_HANDLE, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value,
        ]
        k32_bad_close.DeviceIoControl.return_value = 1
        k32_bad_close.CloseHandle.return_value = 0

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_bad_close}), \
             mock.patch.object(ctypes, "get_last_error", return_value=6), \
             mock.patch.object(ctypes, "WinDLL", side_effect=OSError("no mci")):
            ok_ch, detail_ch = self.ns["_control_tray_windows"]("F:", True)

        self.assertFalse(ok_ch)
        self.assertIn("Win32 CloseHandle (volume) failed on F: (WinError 6", detail_ch)

        # 2. FSCTL_UNLOCK_VOLUME failure (non-158) is explicitly reported, while WinError 158 after dismount is tolerated.
        for unlk_err, expect_ok in ((5, False), (158, True)):
            with self.subTest(unlk_err=unlk_err):
                ej_calls = [0]
                k32_unlk = mock.Mock()
                k32_unlk.GetDriveTypeW.return_value = 5
                k32_unlk.CreateFileW.side_effect = [
                    HIGH_64BIT_HANDLE, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value, ctypes.c_void_p(-1).value,
                ]
                k32_unlk.CloseHandle.return_value = 1

                def fake_unlk_ioctl(_h, code, *_r):
                    if code in (IOCTL_STORAGE_MEDIA_REMOVAL, 0x00090018, 0x00090020):
                        return 1
                    if code == IOCTL_STORAGE_EJECT_MEDIA:
                        ej_calls[0] += 1
                        return 1 if ej_calls[0] >= 3 else 0
                    return 0  # 0x0009001C returns 0 with unlk_err

                k32_unlk.DeviceIoControl.side_effect = fake_unlk_ioctl
                with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_unlk}), \
                     mock.patch.object(ctypes, "get_last_error", return_value=unlk_err), \
                     mock.patch.object(ctypes, "WinDLL", side_effect=OSError("no mci")):
                    ok_ul, detail_ul = self.ns["_control_tray_windows"]("F:", True)

                self.assertEqual(ok_ul, expect_ok)
                if expect_ok:
                    self.assertEqual(detail_ul, "Win32 DeviceIoControl (EJECT)")
                else:
                    self.assertIn("Win32 FSCTL_UNLOCK_VOLUME failed on F: (WinError 5", detail_ul)

        # 3. MCI close failure (nonzero error code) is explicitly reported and prevents false MCI success.
        k32_mci_close = mock.Mock()
        k32_mci_close.GetDriveTypeW.return_value = 5
        k32_mci_close.CreateFileW.return_value = ctypes.c_void_p(-1).value

        winmm_bad_close = mock.Mock()
        winmm_bad_close.mciSendStringW.side_effect = [0, 0, 263]
        winmm_bad_close.mciGetErrorStringW.return_value = 0

        with mock.patch.dict(self.ns, {"_win_kernel32": lambda: k32_mci_close}), \
             mock.patch.object(ctypes, "get_last_error", return_value=5), \
             mock.patch.object(ctypes, "WinDLL", return_value=winmm_bad_close):
            ok_mc, detail_mc = self.ns["_control_tray_windows"]("F:", True)

        self.assertFalse(ok_mc)
        self.assertIn("Win32 MCI close F: error 263", detail_mc)


if __name__ == "__main__":
    unittest.main()
