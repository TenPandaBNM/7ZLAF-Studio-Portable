import sys
import unittest
from unittest.mock import call, patch

from media_services import classic_core


@unittest.skipUnless(sys.platform.startswith("linux"), "Linux optical drive controls")
class LinuxDiscTrayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.core = classic_core()

    def test_selected_drive_uses_open_and_close_ioctls(self):
        core = self.core
        for opening, expected in ((True, core._LINUX_CDROMEJECT), (False, core._LINUX_CDROMCLOSETRAY)):
            with self.subTest(opening=opening), \
                 patch.object(core._z7_os.path, "exists", return_value=True), \
                 patch.object(core._z7_os, "open", return_value=123) as open_device, \
                 patch.object(core._z7_os, "close") as close_device, \
                 patch.object(core._z7_fcntl, "ioctl") as ioctl, \
                 patch.object(core, "_linux_scsi_send_cdb", return_value=(True, "OK")):
                ok, detail = core.control_optical_tray("/dev/sr7", open_tray=opening)
            self.assertTrue(ok, detail)
            self.assertEqual(open_device.call_args.args[0], "/dev/sr7")
            self.assertEqual(ioctl.call_args_list, [call(123, core._LINUX_CDROM_LOCKDOOR, 0), call(123, expected)])
            close_device.assert_called_once_with(123)

    def test_scsi_fallback_uses_correct_command_for_both_directions(self):
        core = self.core
        for opening, command in ((True, 2), (False, 3)):
            def ioctl(fd, code, *args):
                if code != core._LINUX_CDROM_LOCKDOOR:
                    raise OSError("ioctl not supported")
            with self.subTest(opening=opening), \
                 patch.object(core._z7_os.path, "exists", return_value=True), \
                 patch.object(core._z7_os, "open", return_value=123), \
                 patch.object(core._z7_os, "close"), \
                 patch.object(core._z7_fcntl, "ioctl", side_effect=ioctl), \
                 patch.object(core, "_linux_scsi_send_cdb", return_value=(True, "OK")) as scsi:
                ok, detail = core.control_optical_tray("/dev/sr7", open_tray=opening)
            self.assertTrue(ok, detail)
            self.assertEqual(scsi.call_args.args[1], bytes((0x1B, 0, 0, 0, command, 0)))

    def test_missing_selected_drive_never_redirects_to_another_drive(self):
        core = self.core
        with patch.object(core._z7_os.path, "exists", return_value=False), \
             patch.object(core._z7_os.path, "isfile", return_value=False), \
             patch.object(core._z7_shutil, "which", return_value=None), \
             patch.object(core, "_normalize_optical_dev", return_value="/dev/sr0") as normalize:
            ok, detail = core.close_optical_tray("/dev/sr7")
        self.assertFalse(ok)
        self.assertIn("/dev/sr7", detail)
        normalize.assert_not_called()


if __name__ == "__main__":
    unittest.main()
