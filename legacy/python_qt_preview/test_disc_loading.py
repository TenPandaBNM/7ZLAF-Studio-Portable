import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

from media_services import Cancellation, OperationCancelled, load_audio_disc, optical_drive_owner


class DiscLoadingTests(unittest.TestCase):
    def test_closes_then_waits_and_retries_toc_before_returning(self):
        events = []
        toc = {"device": "drive", "tracks": [1]}
        core = SimpleNamespace(
            close_optical_tray=Mock(side_effect=lambda device: (events.append("close") or (True, "closed"))),
            read_cd_toc=Mock(side_effect=[RuntimeError("not ready"), toc]),
        )
        states = iter(["empty", "pending", "ready", "ready"])
        def presence(device):
            state = next(states)
            events.append(state)
            return state
        with patch("media_services.classic_core", return_value=core), \
             patch("media_services.disc_presence", side_effect=presence):
            self.assertIs(load_audio_disc("drive", Cancellation(), lambda message: None, poll_interval=0), toc)
        self.assertEqual(events, ["empty", "close", "pending", "ready", "ready"])
        self.assertEqual(core.read_cd_toc.call_count, 2)
        self.assertEqual(optical_drive_owner("drive"), "")

    def test_ready_disc_is_not_forced_closed(self):
        toc = {"device": "drive", "tracks": [1]}
        core = SimpleNamespace(close_optical_tray=Mock(), read_cd_toc=Mock(return_value=toc))
        with patch("media_services.classic_core", return_value=core), \
             patch("media_services.disc_presence", return_value="ready"):
            self.assertIs(load_audio_disc("drive", Cancellation(), lambda message: None), toc)
        core.close_optical_tray.assert_not_called()

    def test_close_failure_and_timeout_are_reported_and_claim_released(self):
        core = SimpleNamespace(close_optical_tray=Mock(return_value=(False, "unsupported")), read_cd_toc=Mock())
        with patch("media_services.classic_core", return_value=core), \
             patch("media_services.disc_presence", return_value="empty"):
            with self.assertRaisesRegex(RuntimeError, "unsupported.*manually"):
                load_audio_disc("drive", Cancellation(), lambda message: None)
            core.close_optical_tray.return_value = (True, "closed")
            with self.assertRaisesRegex(RuntimeError, "Timed out.*No disc became ready"):
                load_audio_disc("drive", Cancellation(), lambda message: None, timeout=0)
        core.read_cd_toc.assert_not_called()
        self.assertEqual(optical_drive_owner("drive"), "")

    def test_toc_error_and_cancel_are_reported(self):
        core = SimpleNamespace(close_optical_tray=Mock(), read_cd_toc=Mock(side_effect=RuntimeError("TOC failed")))
        with patch("media_services.classic_core", return_value=core), \
             patch("media_services.disc_presence", return_value="ready"):
            with self.assertRaisesRegex(RuntimeError, "Last TOC error: TOC failed"):
                load_audio_disc("drive", Cancellation(), lambda message: None, timeout=0)
        cancellation = Cancellation()
        core.close_optical_tray.return_value = (True, "closed")
        def on_progress(message):
            if message.startswith("Waiting"):
                cancellation.cancel()
        with patch("media_services.classic_core", return_value=core), \
             patch("media_services.disc_presence", return_value="empty"):
            with self.assertRaises(OperationCancelled):
                load_audio_disc("drive", cancellation, on_progress)
        self.assertEqual(optical_drive_owner("drive"), "")


if __name__ == "__main__":
    unittest.main()
