import os
import time
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QCoreApplication, QEvent
from PySide6.QtWidgets import QApplication

from audio_devices import AudioDeviceMonitor


APP = QApplication.instance() or QApplication([])


def device(key, index=0):
    return {"hw_id": key, "name": key, "index": index}


class AudioDeviceMonitorTests(unittest.TestCase):
    def setUp(self):
        self.key_patch = patch("audio_devices.output_device_key", side_effect=lambda item: item["hw_id"])
        self.key_patch.start()
        self.addCleanup(self.key_patch.stop)
        self.monitor = AudioDeviceMonitor(enumerate_devices=lambda: [device("initial")])
        self.addCleanup(self.close_monitor)
        self.added = []
        self.errors = []
        self.inventories = []
        self.monitor.device_added.connect(self.added.append)
        self.monitor.failed.connect(self.errors.append)
        self.monitor.inventory_changed.connect(self.inventories.append)

    def wait_for_idle(self):
        deadline = time.monotonic() + 5
        while self.monitor._worker is not None and time.monotonic() < deadline:
            APP.processEvents()
            time.sleep(0.005)
        self.assertIsNone(self.monitor._worker, "audio inventory worker failed to finish")

    def close_monitor(self):
        self.monitor.stop()
        self.wait_for_idle()
        self.monitor.deleteLater()
        QCoreApplication.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def test_start_scans_without_prompting_for_existing_devices(self):
        self.monitor.start()
        self.wait_for_idle()
        self.assertEqual(self.monitor.devices, [device("initial")])
        self.assertEqual(len(self.inventories), 1)
        self.assertEqual(self.added, [])

    def test_additions_prompt_once_and_reconnect_prompts_again(self):
        self.monitor._receive([device("initial")])
        self.monitor._receive([device("initial", 1), device("usb", 2)])
        self.monitor._receive([device("initial", 3), device("usb", 4)])
        self.assertEqual([item["hw_id"] for item in self.added], ["usb"])
        self.monitor._receive([device("initial")])
        self.monitor._receive([device("initial"), device("usb")])
        self.assertEqual([item["hw_id"] for item in self.added], ["usb", "usb"])

    def test_empty_startup_still_detects_first_connected_device(self):
        self.monitor._receive([])
        self.monitor._receive([device("usb")])
        self.assertEqual(self.added, [device("usb")])

    def test_windows_prefers_wasapi_notifications_without_hiding_other_routes(self):
        wasapi = dict(device("wasapi-usb", 1), is_wasapi=True)
        mme = device("mme-usb", 2)
        directsound = device("directsound-usb", 3)
        with patch("audio_devices.sys.platform", "win32"):
            self.monitor._receive([])
            self.monitor._receive([mme, wasapi, directsound])
        self.assertEqual(self.added, [wasapi])
        self.assertEqual(len(self.monitor.devices), 3)

    def test_duplicate_identity_is_reported_not_offered(self):
        self.monitor._receive([])
        self.monitor._receive([device("ambiguous", 1), device("ambiguous", 2)])
        self.assertEqual(self.added, [])
        self.assertIn("ambiguous", self.errors[0])

    def test_failure_retains_inventory_and_recovers_without_false_additions(self):
        self.monitor.start()
        self.wait_for_idle()
        def fail():
            raise RuntimeError("device backend unavailable")
        self.monitor.enumerate_devices = fail
        self.monitor.scan()
        self.wait_for_idle()
        self.assertEqual(self.monitor.devices, [device("initial")])
        self.assertIn("device backend unavailable", self.errors[0])
        self.monitor.enumerate_devices = lambda: [device("initial"), device("new")]
        self.monitor.scan()
        self.wait_for_idle()
        self.assertEqual(self.added, [device("new")])

    def test_stop_discards_late_results(self):
        self.monitor._receive([])
        self.assertTrue(self.monitor.stop())
        self.monitor._receive([device("late")])
        self.assertEqual(self.added, [])
        self.assertEqual(self.monitor.devices, [])
        with self.assertRaises(RuntimeError):
            self.monitor.start()


if __name__ == "__main__":
    unittest.main()
