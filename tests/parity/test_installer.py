import ast
import os
from pathlib import Path
import re
import sys
import types
import unittest
from unittest import mock


@unittest.skipUnless(sys.platform == "win32", "Windows installer preference tests are win32-only")
class OutputDefaultTests(unittest.TestCase):
    SOURCE = Path(__file__).resolve().parent.parent.parent / "legacy" / "python_classic" / "windows" / "src" / "7zlaf_player.py"
    TREE = None

    @classmethod
    def setUpClass(cls):
        if not cls.SOURCE.is_file():
            raise unittest.SkipTest(f"Legacy Windows player source missing: {cls.SOURCE}")
        cls.TREE = ast.parse(cls.SOURCE.read_text(encoding="utf-8"))

    def load_function(self, name, namespace):
        node = next(n for n in ast.walk(self.TREE) if isinstance(n, ast.FunctionDef) and n.name == name)
        code = ast.fix_missing_locations(ast.Module(body=[node], type_ignores=[]))
        exec(compile(code, str(self.SOURCE), "exec"), namespace)
        return namespace[name]

    def setUp(self):
        self.fallback = os.path.join("C:\\Users", "Example", "Music")
        self.warning = mock.Mock()
        self.function = self.load_function("get_default_output_dir", {
            "os": os, "re": re, "_warn_output_preference": self.warning,
            "get_user_music_dir": lambda: self.fallback,
        })

    def registry(self, value, kind=1):
        key = mock.MagicMock()
        registry = types.SimpleNamespace(
            HKEY_CURRENT_USER=1, REG_SZ=1, REG_EXPAND_SZ=2,
            OpenKey=mock.Mock(return_value=key),
            QueryValueEx=mock.Mock(return_value=(value, kind)),
        )
        return registry

    def test_valid_preference_and_missing_directory(self):
        registry = self.registry("C:\\Some Folder\\Not Yet Created\\")
        with mock.patch.dict(sys.modules, {"winreg": registry}):
            self.assertEqual(self.function(), "C:\\Some Folder\\Not Yet Created")
            registry.OpenKey.assert_called_once_with(1, r"Software\TenPandaBNM\7ZLAFStudio")

    def test_missing_invalid_and_non_string_preferences_fall_back(self):
        for value, kind in [("", 1), ("relative\\folder", 1), (123, 1), ("C:\\Music", 4), ("C:\\Invalid?", 1)]:
            self.warning.reset_mock()
            with self.subTest(value=value), mock.patch.dict(sys.modules, {"winreg": self.registry(value, kind)}):
                self.assertEqual(self.function(), self.fallback)
                self.warning.assert_called_once()
        for missing in ("OpenKey", "QueryValueEx"):
            self.warning.reset_mock()
            registry = self.registry("")
            getattr(registry, missing).side_effect = FileNotFoundError()
            with mock.patch.dict(sys.modules, {"winreg": registry}):
                self.assertEqual(self.function(), self.fallback)
                self.warning.assert_not_called()

    def test_registry_access_failure_is_reported(self):
        registry = self.registry("")
        registry.OpenKey.side_effect = PermissionError("access denied")
        with mock.patch.dict(sys.modules, {"winreg": registry}):
            self.assertEqual(self.function(), self.fallback)
        self.warning.assert_called_once()
        self.assertIn("access denied", self.warning.call_args.args[0])

    def test_expanded_registry_preference(self):
        with mock.patch.dict(os.environ, {"Z7_TEST_ROOT": "C:\\Music"}), \
             mock.patch.dict(sys.modules, {"winreg": self.registry(r"%Z7_TEST_ROOT%\Output", 2)}):
            self.assertEqual(self.function(), "C:\\Music\\Output")

    def test_system_music_known_folder(self):
        import ctypes
        shell = mock.Mock()
        def resolve(_window, _folder, _token, _flags, buffer):
            buffer.value = "D:\\Redirected Music"
            return 0
        shell.SHGetFolderPathW.side_effect = resolve
        fake_ctypes = types.SimpleNamespace(create_unicode_buffer=ctypes.create_unicode_buffer,
                                            windll=types.SimpleNamespace(shell32=shell))
        fn = self.load_function("get_user_music_dir", {"os": os, "ctypes": fake_ctypes})
        self.assertEqual(fn(), "D:\\Redirected Music")
        shell.SHGetFolderPathW.assert_called_once()
        shell.SHGetFolderPathW.side_effect = None
        shell.SHGetFolderPathW.return_value = -1
        self.assertEqual(fn(), os.path.join(os.path.expanduser("~"), "Music"))

    def test_cd_metadata_does_not_replace_manual_output(self):
        fn = self.load_function("_on_discid_result", {
            "os": os, "get_default_output_dir": lambda: "C:\\Default",
            "sanitize_filename": lambda text: text,
        })
        app = types.SimpleNamespace(
            cd_artist_var=Value(), cd_album_var=Value(), cd_year_var=Value(),
            cd_out_var=Value("C:\\Custom"), cd_tracks=[],
            _refresh_cd_tree=lambda: None, cd_status_lbl=mock.Mock(),
        )
        fn(app, {"artist": "Artist", "album": "Album", "track_titles": {}}, b"", True)
        self.assertEqual(app.cd_out_var.get(), "C:\\Custom")
        app.cd_out_var.set("C:\\Default")
        fn(app, {"artist": "Artist", "album": "Album", "track_titles": {}}, b"", True)
        self.assertEqual(app.cd_out_var.get(), "C:\\Default\\Artist - Album")

    def test_all_output_paths_use_preference_but_input_browsing_does_not(self):
        for name in ("_reset_cd_fields", "_on_discid_result", "_open_cd_manual_lookup", "_start_cd_rip",
                     "_reset_batch_fields", "_select_batch_input", "_start_batch_convert", "_start_encode", "_export_wav"):
            node = next(n for n in ast.walk(self.TREE) if isinstance(n, ast.FunctionDef) and n.name == name)
            calls = [n.func.id for n in ast.walk(node) if isinstance(n, ast.Call) and isinstance(n.func, ast.Name)]
            with self.subTest(method=name):
                self.assertIn("get_default_output_dir", calls)
        node = next(n for n in ast.walk(self.TREE) if isinstance(n, ast.FunctionDef) and n.name == "_select_batch_input")
        self.assertIn("get_user_music_dir", [n.func.id for n in ast.walk(node) if isinstance(n, ast.Call) and isinstance(n.func, ast.Name)])


class Value:
    def __init__(self, value=""):
        self.value = value

    def get(self):
        return self.value

    def set(self, value):
        self.value = value


class NativeInstallerAndStudioContractTests(unittest.TestCase):
    """Cross-platform packaging & C++23 Studio output-folder contract tests (run on Windows & Linux CI)."""

    REPO = Path(__file__).resolve().parent.parent.parent

    def test_wix_msi_unplugged_drive_safety_and_vcredist_guard(self):
        msi_wxs = (self.REPO / "packaging" / "windows" / "build_msi.wxs").read_text(encoding="utf-8")
        ui_wxs = (self.REPO / "packaging" / "windows" / "installer_ui.wxs").read_text(encoding="utf-8")
        self.assertIn('UpgradeCode="6C9F0F19-76AF-4B10-8AE5-14654E2CB56C"', msi_wxs)
        self.assertNotIn('<Directory Id="OUTPUTFOLDER"', msi_wxs)
        self.assertIn('<Directory Id="OUTPUTBROWSEDIR"', msi_wxs)
        self.assertIn('MinVersion="14.44.35207.0"', msi_wxs)
        self.assertIn('VCREDIST_X64_OK', msi_wxs)
        self.assertIn('Type="Edit"', ui_wxs)
        self.assertNotIn('Event="SetTargetPath" Value="[OUTPUTDIRPROPERTY]"', ui_wxs)

    def test_flatpak_manifest_builds_offline_with_pinned_xz_v585(self):
        flatpak_yaml = (self.REPO / "packaging" / "linux" / "linux-flatpak.yaml").read_text(encoding="utf-8")
        self.assertNotIn("build-args:\n        - --share=network", flatpak_yaml)
        self.assertIn("-DFETCHCONTENT_FULLY_DISCONNECTED=ON", flatpak_yaml)
        self.assertIn("4ff438ec456af147cd881dc2e168c7d555ef5b51", flatpak_yaml)
        self.assertIn("com.github.TenPandaBNM.ZLAFStudio.metainfo.xml", flatpak_yaml)

    def test_cpp_studio_honors_msi_and_linux_default_output_folder(self):
        settings_cpp = (self.REPO / "apps" / "studio" / "logic" / "studio_settings.cpp").read_text(encoding="utf-8")
        upp_pages_cpp = (self.REPO / "apps" / "studio" / "upp" / "zlaf_upp_pages.cpp").read_text(encoding="utf-8")
        qt_pages_cpp = (self.REPO / "apps" / "studio" / "zlaf_qt_pages.cpp").read_text(encoding="utf-8")
        self.assertIn("Software\\\\TenPandaBNM\\\\7ZLAFStudio", settings_cpp)
        self.assertIn("OutputDirectory", settings_cpp)
        self.assertIn("has_configured_default_output_folder", settings_cpp)
        self.assertGreaterEqual(upp_pages_cpp.count("has_configured_default_output_folder("), 3)
        self.assertGreaterEqual(qt_pages_cpp.count("has_configured_default_output_folder()"), 3)


if __name__ == "__main__":
    unittest.main()
