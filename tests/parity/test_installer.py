"""Native packaging / Studio output-folder contract tests (Phase 5.2 — no legacy/ reads)."""

from pathlib import Path
import re
import sys
import unittest


class NativeInstallerAndStudioContractTests(unittest.TestCase):
    """Cross-platform packaging & C++23 Studio output-folder contract tests."""

    REPO = Path(__file__).resolve().parent.parent.parent

    def _require_file(self, path: Path) -> Path:
        if not path.is_file():
            self.fail(f"Required packaging/source file missing: {path}")
        return path

    def test_wix_msi_unplugged_drive_safety_and_vcredist_guard(self):
        msi_wxs = self._require_file(self.REPO / "packaging" / "windows" / "build_msi.wxs").read_text(encoding="utf-8")
        ui_wxs = self._require_file(self.REPO / "packaging" / "windows" / "installer_ui.wxs").read_text(encoding="utf-8")
        self.assertIn('UpgradeCode="6C9F0F19-76AF-4B10-8AE5-14654E2CB56C"', msi_wxs)
        self.assertNotIn('<Directory Id="OUTPUTFOLDER"', msi_wxs)
        self.assertIn('<Directory Id="OUTPUTBROWSEDIR"', msi_wxs)
        self.assertIn('MinVersion="14.44.35207.0"', msi_wxs)
        self.assertIn("VCREDIST_X64_OK", msi_wxs)
        self.assertIn('Type="Edit"', ui_wxs)
        self.assertNotIn('Event="SetTargetPath" Value="[OUTPUTDIRPROPERTY]"', ui_wxs)

    def test_windows_uninstall_utility_is_elevated_wix_synced_and_shipped(self):
        tool = self.REPO / "packaging" / "windows" / "uninstall"
        ps1 = self._require_file(tool / "7ZLAF-Studio-Uninstall.ps1").read_text(encoding="utf-8")
        self._require_file(tool / "test_uninstall.ps1")
        for removed in (
            "CMakeLists.txt",
            "zlaf_uninstall.cpp",
            "zlaf_uninstall.manifest",
            "zlaf_uninstall.rc.in",
            "zlaf_uninstall_codes.hpp.in",
            "zlaf_uninstall_guid.hpp",
            "test_uninstall_guid.cpp",
        ):
            self.assertFalse((tool / removed).exists(), f"Legacy C++ uninstaller file still exists: {removed}")

        root_cmake = self._require_file(self.REPO / "CMakeLists.txt").read_text(encoding="utf-8")
        build_msi = self._require_file(self.REPO / "packaging" / "windows" / "build_msi.ps1").read_text(encoding="utf-8")
        build_msi_wxs = self._require_file(self.REPO / "packaging" / "windows" / "build_msi.wxs").read_text(encoding="utf-8")
        build_bundle_wxs = self._require_file(self.REPO / "packaging" / "windows" / "build_bundle.wxs").read_text(encoding="utf-8")
        test_msi = self._require_file(self.REPO / "packaging" / "windows" / "test_msi.ps1").read_text(encoding="utf-8")
        release = self._require_file(self.REPO / ".github" / "workflows" / "release-packages.yml").read_text(encoding="utf-8")
        ci = self._require_file(self.REPO / ".github" / "workflows" / "ci-build-self-test.yml").read_text(encoding="utf-8")

        self.assertNotIn("packaging/windows/uninstall", root_cmake)
        msi_uc = re.search(r'<Package[^>]*UpgradeCode="([^"]+)"', build_msi_wxs).group(1)
        bundle_uc = re.search(r'<Bundle[^>]*UpgradeCode="([^"]+)"', build_bundle_wxs).group(1)
        self.assertIn(msi_uc, ps1)
        self.assertIn(bundle_uc, ps1)
        self.assertIn("7zlaf-uninstall.log", ps1)
        for flag in ("-DryRun", "-Yes", "-Purge", "-AllUsers", "-Version", "-Help", "-Verb RunAs", "msiexec.exe"):
            self.assertIn(flag, ps1)

        # Plain-text PowerShell hygiene: no obfuscation, dynamic execution, or P/Invoke.
        for forbidden_api in (
            "Invoke-Expression",
            "EncodedCommand",
            "Add-Type",
            "DllImport",
            "TerminateProcess",
            "PROCESS_TERMINATE",
            "relaunch_from_temp",
            "MOVEFILE_DELAY_UNTIL_REBOOT",
            "CREATE_NO_WINDOW",
        ):
            self.assertNotIn(forbidden_api, ps1)

        # Shipped beside the MSI as a standalone release asset and excluded from the MSI payload / File table.
        self.assertIn("7ZLAF-Studio-Uninstall.ps1", build_msi)
        self.assertIn("@('7ZLAF-Studio.exe', '7zlaf_core.dll', '7zlaf-cli.exe')", build_msi)
        self.assertIn("Copy-Item -LiteralPath $uninstallScriptSrc -Destination $uninstallAsset", build_msi)
        self.assertIn('<Exclude Files="$(var.AppDir)\\7ZLAF-Studio-Uninstall.ps1" />', build_msi_wxs)
        self.assertIn("7ZLAF-Studio-Uninstall\\.(exe|ps1)", test_msi)
        self.assertIn("-not ($files -match '(^|\\|)7ZLAF-Studio-Uninstall\\.(exe|ps1)$')", test_msi)
        self.assertIn("7ZLAF-Studio-Uninstall.ps1", release)
        self.assertNotIn("7ZLAF-Studio-Uninstall.exe", release)
        self.assertNotIn("Setup.exe", release)
        self.assertIn("test_uninstall.ps1", ci)
        self.assertIn("7ZLAF-Studio-Uninstall.ps1", ci)
        self.assertNotIn("7ZLAF-Studio-Uninstall.exe", ci)

    def test_linux_uninstall_utility_is_flatpak_synced_and_shipped(self):
        linux = self.REPO / "packaging" / "linux"
        tool = self._require_file(linux / "uninstall" / "7ZLAF-Studio-Uninstall.sh").read_text(encoding="utf-8")
        self._require_file(linux / "uninstall" / "test_uninstall.sh")
        flatpak_yaml = self._require_file(linux / "linux-flatpak.yaml").read_text(encoding="utf-8")
        build_appimage = self._require_file(linux / "build_linux_appimage.sh").read_text(encoding="utf-8")
        apprun = self._require_file(linux / "appimage" / "AppRun").read_text(encoding="utf-8")
        release = self._require_file(self.REPO / ".github" / "workflows" / "release-packages.yml").read_text(encoding="utf-8")
        ci = self._require_file(self.REPO / ".github" / "workflows" / "ci-build-self-test.yml").read_text(encoding="utf-8")

        app_id = re.search(r"^app-id:\s*(\S+)", flatpak_yaml, re.MULTILINE).group(1)
        self.assertIn(f'readonly APP_ID="{app_id}"', tool)
        version = re.search(r'readonly TOOL_VERSION="([^"]+)"', tool).group(1)
        self.assertIn(f"7ZLAF-Studio-{version}-x86_64.AppImage", build_appimage)
        for flag in ("--dry-run", "--yes", "--purge", "--remove-appimages", "--remove-settings"):
            self.assertIn(flag, tool)
        self.assertIn("7zlaf-uninstall.log", tool)
        self.assertNotIn("\r\n", tool)

        self.assertIn("uninstall/7ZLAF-Studio-Uninstall.sh", build_appimage)
        self.assertIn("usr/bin/7zlaf-studio-uninstall", build_appimage)
        self.assertIn("--uninstall", apprun)
        self.assertIn("usr/bin/7zlaf-studio-uninstall", apprun)

        self.assertIn("packaging/linux/dist/7ZLAF-Studio-Uninstall.sh", release)
        self.assertIn("LINUX_UNINSTALL_FILE", release)
        self.assertIn("test_uninstall.sh", release)
        self.assertIn("test_uninstall.sh", ci)
        self.assertNotIn("Setup.exe", release)

    def test_flatpak_manifest_builds_offline_vendored_codec(self):
        flatpak_yaml = self._require_file(self.REPO / "packaging" / "linux" / "linux-flatpak.yaml").read_text(encoding="utf-8")
        flatpak_sh = self._require_file(self.REPO / "packaging" / "linux" / "build_linux_flatpak.sh").read_text(encoding="utf-8")
        # CMake FetchContent stays offline; only the Slint module's Cargo crate fetch may use the network.
        # Since Phase 2 the codec is vendored (third_party/pandaco-lzma) - no xz FetchContent staging.
        self.assertNotIn("--share=network", flatpak_sh)
        self.assertEqual(flatpak_yaml.count("build-args:"), 1)
        studio_module = flatpak_yaml[flatpak_yaml.index("- name: zlaf-studio"):]
        self.assertIn("build-args:\n        - --share=network", studio_module)
        self.assertIn("-DFETCHCONTENT_FULLY_DISCONNECTED=ON", flatpak_yaml)
        self.assertIn("-DFETCHCONTENT_SOURCE_DIR_SLINT=", flatpak_yaml)
        self.assertIn("-DFETCHCONTENT_SOURCE_DIR_CORROSION=", flatpak_yaml)
        self.assertNotIn("tukaani-project/xz.git", flatpak_yaml)
        self.assertNotIn("-DZLAF_USE_SYSTEM_LZMA=", flatpak_yaml)
        self.assertIn("libbamboozmr-MIT.txt", flatpak_yaml)
        self.assertIn("com.github.TenPandaBNM.ZLAFStudio.metainfo.xml", flatpak_yaml)

    def test_cpp_studio_honors_msi_and_linux_default_output_folder(self):
        settings_cpp = self._require_file(self.REPO / "apps" / "studio" / "logic" / "studio_settings.cpp").read_text(encoding="utf-8")
        qt_pages = self.REPO / "apps" / "studio" / "zlaf_qt_pages.cpp"
        slint_main = self.REPO / "apps" / "studio" / "slint" / "zlaf_slint_main.cpp"
        self.assertIn("Software\\\\TenPandaBNM\\\\7ZLAFStudio", settings_cpp)
        self.assertIn("OutputDirectory", settings_cpp)
        self.assertIn("has_configured_default_output_folder", settings_cpp)
        self.assertTrue(slint_main.is_file(), "Slint Studio frontend missing under apps/studio/slint/")
        self.assertFalse(
            (self.REPO / "apps" / "studio" / "upp").is_dir(),
            "Ultimate++ frontend must be removed (apps/studio/upp)",
        )
        if qt_pages.is_file():
            qt_pages_cpp = qt_pages.read_text(encoding="utf-8")
            self.assertGreaterEqual(qt_pages_cpp.count("has_configured_default_output_folder()"), 3)

    def test_cmake_project_version_matches_native_release_line(self):
        cmake = self._require_file(self.REPO / "CMakeLists.txt").read_text(encoding="utf-8")
        match = re.search(r"project\s*\(\s*zlaf_c_major\s+VERSION\s+([0-9.]+)", cmake)
        self.assertIsNotNone(match, "CMake project VERSION missing")
        self.assertEqual(match.group(1), "0.0.7.0")
        self.assertIn("ZLAF_BUILD_CLI", cmake)
        self.assertIn("7zlaf-cli", cmake)

    def test_changelog_history_asset_and_full_changelog_present(self):
        history = self._require_file(self.REPO / "assets" / "changelog_history.json")
        full = self._require_file(self.REPO / "assets" / "full-changelog.html")
        text = history.read_text(encoding="utf-8")
        self.assertIn('"schema_version"', text)
        self.assertIn('"windows"', text)
        self.assertIn('"linux"', text)
        self.assertIn("v5.37", text)
        html = full.read_text(encoding="utf-8")
        self.assertIn("7ZLAF Studio - Full change log", html)
        self.assertIn("<h3>0.0.7.0-b4</h3>", html)
        self.assertIn("<h3>0.0.7.0-b3</h3>", html)
        self.assertIn("<h3>0.0.7.0-b2</h3>", html)
        self.assertIn("<h3>0.0.7.0-b1</h3>", html)
        self.assertIn("<h3>0.0.6.2-b5</h3>", html)
        self.assertIn("<h3>0.0.6.2-b4</h3>", html)
        self.assertIn("<h3>0.0.6.2-b3</h3>", html)
        self.assertIn("<h3>0.0.6.2-b2</h3>", html)
        self.assertIn("<h3>0.0.6.2-b1</h3>", html)
        self.assertIn("<h3>0.0.6.1</h3>", html)
        self.assertLess(html.index("<h3>0.0.7.0-b4</h3>"), html.index("<h3>0.0.7.0-b3</h3>"))
        self.assertLess(html.index("<h3>0.0.7.0-b3</h3>"), html.index("<h3>0.0.7.0-b2</h3>"))
        self.assertLess(html.index("<h3>0.0.7.0-b2</h3>"), html.index("<h3>0.0.7.0-b1</h3>"))
        self.assertLess(html.index("<h3>0.0.7.0-b1</h3>"), html.index("<h3>0.0.6.2-b5</h3>"))
        self.assertLess(html.index("<h3>0.0.6.2-b5</h3>"), html.index("<h3>0.0.6.2-b4</h3>"))
        self.assertLess(html.index("<h3>0.0.6.2-b4</h3>"), html.index("<h3>0.0.6.2-b3</h3>"))
        self.assertLess(html.index("<h3>0.0.6.2-b3</h3>"), html.index("<h3>0.0.6.2-b2</h3>"))
        self.assertLess(html.index("<h3>0.0.6.2-b2</h3>"), html.index("<h3>0.0.6.2-b1</h3>"))
        self.assertLess(html.index("<h3>0.0.6.2-b1</h3>"), html.index("<h3>0.0.6.1</h3>"))
        self.assertNotIn("0.0.6.1-beta" "9", html)
        self.assertIn("0.0.6.1-beta8", html)
        self.assertIn("0.0.6.1-beta7", html)

    def test_windows_registry_output_preference_contract_in_native_settings(self):
        """Native Studio reads the same HKCU output preference key the MSI documents."""
        settings_h = self._require_file(self.REPO / "apps" / "studio" / "logic" / "studio_settings.hpp").read_text(encoding="utf-8")
        settings_cpp = self._require_file(self.REPO / "apps" / "studio" / "logic" / "studio_settings.cpp").read_text(encoding="utf-8")
        self.assertRegex(settings_cpp, r"TenPandaBNM.+7ZLAFStudio")
        self.assertIn("OutputDirectory", settings_cpp)
        self.assertIn("has_configured_default_output_folder", settings_h)
        self.assertIn("default_output_folder", settings_h)
        self.assertIn("setup/default_output_dir", settings_cpp)


if __name__ == "__main__":
    unittest.main()
