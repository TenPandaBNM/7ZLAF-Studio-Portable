import json
import os
from pathlib import Path
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

from system_info import (
    collect_system_info, cpu_capability_report, find_hwinfo, hwinfo_inventory, linux_inventory,
    parse_hwinfo_report, run_command, windows_inventory,
)


class SystemInfoTests(unittest.TestCase):
    def test_helper_execution_denied_is_actionable_without_changing_permissions(self):
        diagnostics = []
        with patch("system_info.subprocess.Popen", side_effect=PermissionError("permission denied")), \
             patch("system_info.os.chmod") as chmod:
            self.assertIsNone(run_command(["bundled-helper"], diagnostics, lambda: False))
        report = " ".join(diagnostics)
        self.assertIn("noexec", report)
        self.assertIn("SELinux/AppArmor", report)
        self.assertIn("no permissions", report)
        chmod.assert_not_called()

    def test_cpu_capabilities_report_baseline_and_no_inferred_zero_copy(self):
        from numpy._core import _multiarray_umath
        features = {"SSE2": True, "AVX": False, "AVX2": False, "AVX512F": False}
        with patch.object(_multiarray_umath, "__cpu_features__", features):
            report = cpu_capability_report()
        self.assertIn("SSE2=yes", report)
        self.assertIn("AVX2=no", report)
        self.assertIn("AVX512F=no", report)
        self.assertIn("AVX512BW=unknown", report)
        self.assertIn("baseline native CPU path", report)
        self.assertIn("not inferred", report)

    def test_bundled_hwinfo_protocol_retains_cpu_ram_and_all_gpus(self):
        text = "7ZLAF-HWINFO/1\r\nProvider: lfreist/hwinfo\r\nCPU: Test CPU\r\nRAM: 32 GiB\r\nGPU: Adapter A\r\nGPU: Adapter B\r\n"
        report = parse_hwinfo_report(text)
        for value in ("lfreist/hwinfo", "Test CPU", "32 GiB", "Adapter A", "Adapter B"):
            self.assertIn(value, report)
        self.assertNotIn("7ZLAF-HWINFO/1", report)

    def test_bundled_hwinfo_rejects_malformed_or_gpu_less_reports(self):
        for text in ("", "7ZLAF-HWINFO/2\nGPU: Test", "GPU: No protocol", "7ZLAF-HWINFO/1\nCPU: Test", "7ZLAF-HWINFO/1\nGPU:   "):
            with self.subTest(text=text), self.assertRaises(ValueError):
                parse_hwinfo_report(text)
            diagnostics = []
            with patch("system_info.run_command", return_value=text):
                self.assertIsNone(hwinfo_inventory("helper", diagnostics, lambda: False))
            self.assertIn("Using OS fallback", " ".join(diagnostics))

    def test_both_platforms_invoke_only_bundled_helper_without_commercial_arguments(self):
        for os_name in ("win32", "linux"):
            with self.subTest(os=os_name), patch("system_info.sys.platform", os_name), patch("system_info.run_command", return_value="7ZLAF-HWINFO/1\nGPU: Example GPU\n") as run:
                self.assertIn("Example GPU", hwinfo_inventory("bundled-helper", [], lambda: False))
                self.assertEqual(run.call_args.args[0], ["bundled-helper"])
        with patch("system_info.run_command", return_value=None):
            self.assertIsNone(hwinfo_inventory("helper", [], lambda: False))

    def test_windows_native_inventory_includes_all_gpus_and_drivers(self):
        data = {"Manufacturer": "Example", "Model": "Test PC", "Memory": 32 * 1024**3,
                "CPUs": [{"Name": "Test CPU", "NumberOfCores": 8, "NumberOfLogicalProcessors": 16}],
                "GPUs": [{"Name": "Integrated GPU", "DriverVersion": "1.2", "Status": "OK"},
                         {"Name": "Discrete GPU", "DriverVersion": "3.4", "Status": "OK"}]}
        with patch("system_info.run_command", return_value=json.dumps(data)):
            report = windows_inventory([], lambda: False)
        for value in ("Test CPU", "32.00 GiB", "Integrated GPU", "Discrete GPU", "1.2", "3.4"):
            self.assertIn(value, report)
        diagnostics = []
        with patch("system_info.run_command", return_value="not JSON"):
            report = windows_inventory(diagnostics, lambda: False)
        self.assertIn("could not be read", report)
        self.assertIn("Invalid Windows", diagnostics[0])

    def test_linux_native_inventory_filters_non_display_devices(self):
        pci = "00:01.0 VGA compatible controller: Integrated [1234:0001]\n\tKernel driver in use: first\n00:02.0 3D controller: Discrete [5678:0002]\n\tKernel driver in use: second\n00:03.0 Network controller: DO NOT INCLUDE\n\tKernel driver in use: network\n"
        def read(path, diagnostics):
            return "model name : Test CPU" if path.name == "cpuinfo" else "MemTotal: 33554432 kB"
        with patch("system_info.read_system_file", side_effect=read), patch("system_info.shutil.which", return_value="lspci"), patch("system_info.run_command", return_value=pci):
            report = linux_inventory([], lambda: False)
        for value in ("Test CPU", "32.00 GiB", "Integrated", "Discrete", "first", "second"):
            self.assertIn(value, report)
        self.assertNotIn("DO NOT INCLUDE", report)
        self.assertNotIn("network", report)

    def test_linux_sysfs_fallback_without_optional_tools(self):
        with tempfile.TemporaryDirectory() as folder:
            device = Path(folder) / "pci-display-0"
            device.mkdir()
            for name, value in (("class", "0x030000"), ("vendor", "0x10de"), ("device", "0x1234")):
                (device / name).write_text(value, encoding="utf-8")
            def read(path, diagnostics):
                if path.name == "cpuinfo":
                    return "model name: Test CPU"
                if path.name == "meminfo":
                    return "MemTotal: 1048576 kB"
                return path.read_text(encoding="utf-8")
            with patch("system_info.read_system_file", side_effect=read), patch("system_info.shutil.which", return_value=None), patch("system_info.Path.iterdir", return_value=iter([device])):
                report = linux_inventory([], lambda: False)
        self.assertIn("vendor 0x10de", report)
        self.assertIn("device 0x1234", report)
        self.assertIn("driver not bound", report)

    def test_hwinfo_missing_or_failed_uses_os_provider_with_diagnostics(self):
        for os_name, provider, source in (("win32", "windows_inventory", "Windows CIM"), ("linux", "linux_inventory", "Linux /proc")):
            with self.subTest(os=os_name), patch("system_info.sys.platform", os_name), patch("system_info.find_hwinfo", return_value=None), patch(f"system_info.{provider}", return_value="GPU: native adapter"):
                report = collect_system_info()
                self.assertIn(source, report)
                self.assertIn("not found", report)
                self.assertIn("native adapter", report)
            with self.subTest(os=os_name, provider_failure=True), patch("system_info.sys.platform", os_name), patch("system_info.find_hwinfo", return_value="hwinfo"), patch("system_info.hwinfo_inventory", return_value=None), patch(f"system_info.{provider}", return_value="GPU: fallback") as native:
                self.assertIn("fallback", collect_system_info())
                native.assert_called_once()

    def test_working_hwinfo_is_preferred_over_os_fallback(self):
        with patch("system_info.find_hwinfo", return_value="hwinfo"), patch("system_info.hwinfo_inventory", return_value="GPU: detected"), patch("system_info.windows_inventory") as windows, patch("system_info.linux_inventory") as linux:
            self.assertIn("GPU: detected", collect_system_info())
            windows.assert_not_called()
            linux.assert_not_called()

    def test_discovers_only_bundle_relative_helper_not_path_or_program_files(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            (root / "hardware").mkdir()
            for os_name, name in (("win32", "zlaf-hwinfo.exe"), ("linux", "zlaf-hwinfo")):
                executable = root / "hardware" / name
                with self.subTest(os=os_name), patch("system_info.__file__", str(root / "system_info.py")), patch("system_info.sys.platform", os_name), patch("system_info.shutil.which") as which:
                    self.assertIsNone(find_hwinfo())
                    executable.touch()
                    self.assertEqual(find_hwinfo(), str(executable))
                    which.assert_not_called()

    def test_commands_timeout_cancel_and_report_failure(self):
        for timeout, cancelled, expected in ((0.15, lambda: False, "Timed out"), (10, lambda: True, "cancelled")):
            diagnostics = []
            started = time.monotonic()
            result = run_command([sys.executable, "-c", "import time; time.sleep(10)"], diagnostics, cancelled, timeout)
            self.assertIsNone(result)
            self.assertLess(time.monotonic() - started, 3)
            self.assertIn(expected, " ".join(diagnostics))
        diagnostics = []
        result = run_command([sys.executable, "-c", "import sys; sys.stderr.write('test failure'); sys.exit(7)"], diagnostics, lambda: False)
        self.assertIsNone(result)
        self.assertIn("Exit code 7: test failure", " ".join(diagnostics))
        with patch("system_info.subprocess.Popen", side_effect=OSError("not permitted")):
            self.assertIsNone(run_command(["hwinfo"], diagnostics, lambda: False))
        self.assertIn("not permitted", " ".join(diagnostics))

    def test_linux_subprocesses_do_not_receive_x11_environment(self):
        with patch("system_info.sys.platform", "linux"), patch.dict(os.environ, {"DISPLAY": ":0"}), patch("system_info.subprocess.Popen") as popen:
            popen.return_value.__enter__.return_value.communicate.return_value = (b"ok", b"")
            popen.return_value.__enter__.return_value.returncode = 0
            self.assertEqual(run_command(["hwinfo"], [], lambda: False), "ok")
            self.assertNotIn("DISPLAY", popen.call_args.kwargs["env"])

    def test_frozen_linux_tools_use_original_library_path(self):
        for original in (None, "/original/libraries"):
            env = {"LD_LIBRARY_PATH": "/bundled/qt"}
            if original is not None:
                env["LD_LIBRARY_PATH_ORIG"] = original
            with self.subTest(original=original), patch("system_info.sys.platform", "linux"), patch("system_info.sys.frozen", True, create=True), patch.dict(os.environ, env, clear=True), patch("system_info.subprocess.Popen") as popen:
                popen.return_value.__enter__.return_value.communicate.return_value = (b"ok", b"")
                popen.return_value.__enter__.return_value.returncode = 0
                self.assertEqual(run_command(["hwinfo"], [], lambda: False), "ok")
                self.assertEqual(popen.call_args.kwargs["env"].get("LD_LIBRARY_PATH"), original)


if __name__ == "__main__":
    unittest.main()
