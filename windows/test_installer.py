import ast
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import types
import unittest
from unittest import mock
import xml.etree.ElementTree as ET


WINDOWS_DIR = Path(__file__).resolve().parent
REPO_ROOT = WINDOWS_DIR.parent
SOURCE = Path(__file__).parent / "src" / "7zlaf_player.py"
TREE = ast.parse(SOURCE.read_text(encoding="utf-8"))
MEDIA_PAGES = Path(__file__).parent.parent / "UI-Overhaul preview" / "media_pages.py"
MEDIA_PAGES_TREE = ast.parse(MEDIA_PAGES.read_text(encoding="utf-8"))


def load_function(name, namespace):
    node = next(n for n in ast.walk(TREE) if isinstance(n, ast.FunctionDef) and n.name == name)
    code = ast.fix_missing_locations(ast.Module(body=[node], type_ignores=[]))
    exec(compile(code, str(SOURCE), "exec"), namespace)
    return namespace[name]


class Value:
    def __init__(self, value=""):
        self.value = value

    def get(self):
        return self.value

    def set(self, value):
        self.value = value


class OutputDefaultTests(unittest.TestCase):
    def setUp(self):
        self.fallback = os.path.join("C:\\Users", "Example", "Music")
        self.warning = mock.Mock()
        self.function = load_function("get_default_output_dir", {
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
        fn = load_function("get_user_music_dir", {"os": os, "ctypes": fake_ctypes})
        self.assertEqual(fn(), "D:\\Redirected Music")
        shell.SHGetFolderPathW.assert_called_once()
        shell.SHGetFolderPathW.side_effect = None
        shell.SHGetFolderPathW.return_value = -1
        self.assertEqual(fn(), os.path.join(os.path.expanduser("~"), "Music"))

    def test_windows_backend_has_no_tkinter_or_classic_ui_classes(self):
        class_names = {n.name for n in ast.walk(TREE) if isinstance(n, ast.ClassDef)}
        self.assertTrue(
            class_names.isdisjoint(
                {"SevenZLAFStudioApp", "OnlineLookupDialog", "SpectrumVisualizer", "VerboseTerminalDock", "AeroGPURenderer"}
            )
        )
        for node in ast.walk(TREE):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    self.assertFalse(alias.name.startswith("tkinter"))
            elif isinstance(node, ast.ImportFrom):
                self.assertFalse((node.module or "").startswith("tkinter"))

    def test_cd_metadata_does_not_replace_manual_output(self):
        disc_cls = next(n for n in MEDIA_PAGES_TREE.body if isinstance(n, ast.ClassDef) and n.name == "DiscPage")
        display_meta = next(n for n in disc_cls.body if isinstance(n, ast.FunctionDef) and n.name == "display_metadata")
        output_mutations = [
            n for n in ast.walk(display_meta)
            if isinstance(n, ast.Attribute)
            and isinstance(n.value, ast.Attribute)
            and isinstance(n.value.value, ast.Name)
            and n.value.value.id == "self"
            and n.value.attr == "output"
        ]
        self.assertEqual(output_mutations, [])

    def test_all_output_paths_use_preference_but_input_browsing_does_not(self):
        out_fn = next(n for n in MEDIA_PAGES_TREE.body if isinstance(n, ast.FunctionDef) and n.name == "output_folder")
        attr_names = {n.attr for n in ast.walk(out_fn) if isinstance(n, ast.Attribute)}
        const_strs = {n.value for n in ast.walk(out_fn) if isinstance(n, ast.Constant) and isinstance(n.value, str)}
        self.assertIn("OpenKey", attr_names)
        self.assertIn(r"Software\TenPandaBNM\7ZLAFStudio", const_strs)
        self.assertIn("get_default_output_dir", const_strs)

        classes = {n.name: n for n in MEDIA_PAGES_TREE.body if isinstance(n, ast.ClassDef)}
        for cls_name, method_name in (
            ("ConversionPage", "browse_output"),
            ("MetadataPage", "browse_output"),
            ("DiscPage", "__init__"),
            ("DiscPage", "browse_output"),
        ):
            method = next(n for n in classes[cls_name].body if isinstance(n, ast.FunctionDef) and n.name == method_name)
            calls = {n.func.id for n in ast.walk(method) if isinstance(n, ast.Call) and isinstance(n.func, ast.Name)}
            with self.subTest(cls=cls_name, method=method_name):
                self.assertIn("output_folder", calls)

        for cls_name, method_name in (
            ("ConversionPage", "browse_source"),
            ("ConversionPage", "browse_artwork"),
            ("MetadataPage", "browse_source"),
            ("MetadataPage", "browse_artwork"),
        ):
            method = next(n for n in classes[cls_name].body if isinstance(n, ast.FunctionDef) and n.name == method_name)
            calls = {n.func.id for n in ast.walk(method) if isinstance(n, ast.Call) and isinstance(n.func, ast.Name)}
            with self.subTest(cls=cls_name, method=method_name):
                self.assertIn("music_folder", calls)
                self.assertNotIn("output_folder", calls)


class QtOnlyPackagingTests(unittest.TestCase):
    def test_windows_msi_wxs_is_qt_only_and_preserves_upgrade_identity(self):
        wxs_path = WINDOWS_DIR / "build_msi.wxs"
        wxs_text = wxs_path.read_text(encoding="utf-8-sig")
        self.assertNotIn("PREVIEWFOLDER", wxs_text)
        self.assertNotIn("PreviewFeature", wxs_text)
        self.assertNotIn("PreviewFiles", wxs_text)
        self.assertNotIn("PreviewShortcut", wxs_text)
        self.assertNotIn("PreviewInstalled", wxs_text)
        self.assertNotIn("PublishDir", wxs_text)
        self.assertNotIn("7ZLAF Qt Preview", wxs_text)
        self.assertIn('AppExeName = "7ZLAF Studio.exe"', wxs_text)
        self.assertIn("AppDir", wxs_text)
        self.assertIn("AppExeName", wxs_text)

        root = ET.fromstring(wxs_text)
        ns = {"wix": "http://wixtoolset.org/schemas/v4/wxs"}
        pkg = root.find("wix:Package", ns)
        self.assertIsNotNone(pkg)
        self.assertEqual(pkg.attrib["Name"], "7ZLAF Studio 0.0.6.0-rc1")
        self.assertEqual(pkg.attrib["Version"], "0.6.8")
        self.assertEqual(pkg.attrib["UpgradeCode"], "6C9F0F19-76AF-4B10-8AE5-14654E2CB56C")
        self.assertEqual(pkg.attrib["Scope"], "perUser")

        install_dir = root.find(".//wix:Directory[@Id='INSTALLFOLDER']", ns)
        self.assertIsNotNone(install_dir)
        self.assertEqual(install_dir.attrib["Name"], r"Programs\7ZLAF Studio")

        shortcuts = root.findall(".//wix:Shortcut", ns)
        self.assertEqual(len(shortcuts), 1)
        self.assertEqual(shortcuts[0].attrib["Id"], "AppStartMenuShortcut")
        self.assertEqual(shortcuts[0].attrib["Name"], "7ZLAF Studio")
        self.assertEqual(shortcuts[0].attrib["Target"], "[INSTALLFOLDER]$(var.AppExeName)")

        reg_values = {
            elem.attrib.get("Name"): elem.attrib.get("Value")
            for elem in root.findall(".//wix:RegistryValue", ns)
            if "Name" in elem.attrib
        }
        self.assertEqual(reg_values.get("Installed"), "1")
        self.assertEqual(reg_values.get("InstallDirectory"), "[INSTALLFOLDER]")
        self.assertEqual(reg_values.get("OutputDirectory"), "[OUTPUTFOLDER]")

    def test_windows_msi_scripts_package_qt_only_bundle(self):
        qt_build_ps1 = (REPO_ROOT / "UI-Overhaul preview" / "build_qt_preview.ps1").read_text(encoding="utf-8")
        self.assertIn("--name '7ZLAF Studio'", qt_build_ps1)
        self.assertNotIn("7ZLAF Qt Preview", qt_build_ps1)
        for excl in ("tkinter", "PIL.ImageTk", "PIL._tkinter_finder"):
            self.assertIn(f"--exclude-module {excl}", qt_build_ps1)

        build_ps1 = (WINDOWS_DIR / "build_msi.ps1").read_text(encoding="utf-8")
        self.assertNotIn("build_windows.ps1", build_ps1)
        self.assertNotIn("PublishDir", build_ps1)
        self.assertNotIn("PreviewFeature", build_ps1)
        self.assertIn("7ZLAF Studio.exe", build_ps1)
        self.assertIn("_internal\\PySide6", build_ps1)
        self.assertIn("7zlaf_player", build_ps1)
        self.assertIn("media_services", build_ps1)
        self.assertIn("'tkinter', '_tkinter', 'PIL.ImageTk', 'PIL._tkinter_finder'", build_ps1)
        self.assertIn("7ZLAF-Studio-0.0.6.0-rc1-x64.msi", build_ps1)

        test_ps1 = (WINDOWS_DIR / "test_msi.ps1").read_text(encoding="utf-8")
        self.assertIn("7ZLAF Studio 0.0.6.0-rc1", test_ps1)
        self.assertIn("{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}", test_ps1)
        self.assertIn("[INSTALLFOLDER]7ZLAF Studio.exe", test_ps1)
        self.assertIn("Unexpected legacy PREVIEWFOLDER directory", test_ps1)
        self.assertIn("Unexpected legacy PreviewFeature", test_ps1)
        self.assertIn("Missing PySide6 runtime directory in Windows installer", test_ps1)
        self.assertIn("Unexpected Tcl/Tk runtime bundled in Windows installer", test_ps1)

    def test_linux_packaging_is_qt_only_and_wayland_enforced(self):
        linux_dir = REPO_ROOT / "linux"
        flatpak_sh = (linux_dir / "build_linux_flatpak.sh").read_text(encoding="utf-8")
        self.assertNotIn("7ZLAF_Studio_Portable/7zlaf_player.py", flatpak_sh)
        self.assertNotIn("qt-preview", flatpak_sh)
        self.assertIn("--hidden-import 7zlaf_player", flatpak_sh)
        self.assertIn("--name '7ZLAF Studio'", flatpak_sh)
        self.assertIn('"$PREVIEW_ROOT/qt_preview.py"', flatpak_sh)
        for excl in ("tkinter", "PIL.ImageTk", "PIL._tkinter_finder"):
            self.assertIn(f"--exclude-module {excl}", flatpak_sh)
        self.assertIn('"tkinter", "_tkinter", "PIL.ImageTk", "PIL._tkinter_finder"', flatpak_sh)

        flatpak_yaml = (linux_dir / "linux-flatpak.yaml").read_text(encoding="utf-8")
        self.assertNotIn("zlaf-qt-preview", flatpak_yaml)
        self.assertIn("test ! -e qt-preview", flatpak_yaml)
        self.assertIn("app/_internal/PySide6", flatpak_yaml)
        self.assertIn("--socket=wayland", flatpak_yaml)
        self.assertNotIn("--socket=x11", flatpak_yaml)
        self.assertNotIn("--socket=fallback-x11", flatpak_yaml)

        appimage_sh = (linux_dir / "build_linux_appimage.sh").read_text(encoding="utf-8")
        self.assertIn('if [[ -e "$INPUT/qt-preview" ]]', appimage_sh)
        self.assertNotIn("zlaf-qt-preview", appimage_sh)
        self.assertNotIn("7zlaf-studio-preview.desktop", appimage_sh)
        self.assertIn("com.github.TenPandaBNM.ZLAFStudio.desktop", appimage_sh)
        self.assertFalse((linux_dir / "appimage" / "7zlaf-studio-preview.desktop").exists())
        self.assertTrue((linux_dir / "appimage" / "com.github.TenPandaBNM.ZLAFStudio.desktop").exists())

        for launcher_rel, target_bin in (
            ("flatpak/zlaf-studio-launcher", '/app/lib/zlaf-studio/7ZLAF Studio'),
            ("appimage/AppRun", '/usr/lib/zlaf-studio/7ZLAF Studio'),
        ):
            launcher_text = (linux_dir / launcher_rel).read_text(encoding="utf-8")
            self.assertNotIn("--classic", launcher_text)
            self.assertNotIn("zlaf-qt-preview", launcher_text)
            self.assertIn("unset DISPLAY", launcher_text)
            self.assertIn("export QT_QPA_PLATFORM=wayland", launcher_text)
            self.assertIn(target_bin, launcher_text)

        for desktop_rel in (
            "flatpak/com.github.TenPandaBNM.ZLAFStudio.desktop",
            "appimage/com.github.TenPandaBNM.ZLAFStudio.desktop",
        ):
            desktop_text = (linux_dir / desktop_rel).read_text(encoding="utf-8")
            self.assertIn("Name=7ZLAF Studio\n", desktop_text)
            self.assertNotIn("Preview", desktop_text)

    def test_linux_scripts_use_safe_non_clobbering_staging_and_cleanup(self):
        linux_dir = REPO_ROOT / "linux"
        appimage_sh = (linux_dir / "build_linux_appimage.sh").read_text(encoding="utf-8")
        self.assertIn('(umask 077 && mkdir -- "$candidate")', appimage_sh)
        self.assertIn('"$STAGE_PARENT"/appimage-stage.*)', appimage_sh)
        self.assertNotIn("trap 'rm -rf -- \"$STAGE\"' EXIT", appimage_sh)
        self.assertEqual(appimage_sh.count("rm -rf"), 1)

        launcher_test_sh = (linux_dir / "test_wayland_launcher.sh").read_text(encoding="utf-8")
        self.assertIn('(umask 077 && mkdir -- "$candidate")', launcher_test_sh)
        self.assertIn('"$STAGE_PARENT"/.zlaf-launcher-test.*)', launcher_test_sh)
        self.assertNotIn("trap 'rm -rf -- \"$STAGE\"' EXIT", launcher_test_sh)
        self.assertEqual(launcher_test_sh.count("rm -rf"), 1)

        flatpak_sh = (linux_dir / "build_linux_flatpak.sh").read_text(encoding="utf-8")
        self.assertIn("validate_build_root_path", flatpak_sh)
        self.assertIn('(umask 022 && mkdir -- "$candidate")', flatpak_sh)
        self.assertIn('"$ROOT_CANON"/build/linux-flatpak-input.stage.*)', flatpak_sh)
        self.assertNotIn('rm -rf "$INPUT"\n', flatpak_sh)
        self.assertNotIn('rm -rf "$BUILD_ROOT/pyinstaller"\n', flatpak_sh)

        if os.name == "nt":
            git_bash = Path(r"C:\Program Files\Git\bin\bash.exe")
            bash_bin = str(git_bash) if git_bash.is_file() else None
        else:
            bash_bin = shutil.which("bash")
        if not bash_bin:
            self.skipTest("bash is not available for behavioral staging verification")

        build_parent = WINDOWS_DIR / "build"
        created_build_parent = not build_parent.exists()
        build_parent.mkdir(parents=True, exist_ok=True)
        stage_parent = None
        for attempt in range(1, 1001):
            candidate = build_parent / f"py-staging-test.{os.getpid()}.{attempt}"
            try:
                candidate.mkdir(mode=0o700, parents=False, exist_ok=False)
                stage_parent = candidate
                break
            except FileExistsError:
                continue
        self.assertIsNotNone(stage_parent)
        try:
            sentinel = stage_parent / "keep-user-file.txt"
            sentinel.write_text("do-not-delete\n", encoding="utf-8")
            env = os.environ.copy()
            env["ZLAF_LAUNCHER_TEST_STAGE"] = stage_parent.as_posix()
            script_arg = "linux/test_wayland_launcher.sh"
            proc = subprocess.run(
                [bash_bin, script_arg],
                cwd=str(REPO_ROOT),
                env=env,
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc.returncode, 0, msg=f"stdout={proc.stdout}\nstderr={proc.stderr}")
            self.assertTrue(sentinel.is_file(), "User file in ZLAF_LAUNCHER_TEST_STAGE was deleted")
            self.assertEqual(sentinel.read_text(encoding="utf-8"), "do-not-delete\n")
            remaining = [p.name for p in stage_parent.iterdir()]
            self.assertEqual(remaining, ["keep-user-file.txt"])
        finally:
            if stage_parent is not None and stage_parent.is_dir() and not stage_parent.is_symlink():
                shutil.rmtree(stage_parent)
            if created_build_parent and build_parent.is_dir() and not any(build_parent.iterdir()):
                build_parent.rmdir()


if __name__ == "__main__":
    unittest.main()
