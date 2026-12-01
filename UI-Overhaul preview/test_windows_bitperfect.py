import sys
import unittest
from unittest.mock import Mock, patch

from media_services import classic_core


@unittest.skipUnless(sys.platform == "win32", "Windows WASAPI output")
class WindowsBitPerfectTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.core = classic_core()

    def setUp(self):
        self.engine = self.core.AudioEngine()
        self.engine.close_stream()
        self.addCleanup(self.engine._close_stream_internal, True)
        self.device = {"index": 7, "hw_id": "Test DAC", "is_wasapi": True}

    def test_exact_formats_use_wasapi_exclusive_and_bypass_dsp(self):
        import numpy as np
        for width, dtype in ((1, "int16"), (2, "int16"), (3, "int24"), (4, "int32")):
            with self.subTest(width=width):
                values = np.array([[-127, 127], [1, -1], [0, 42]], dtype=np.int64)
                original = self.core.int64_to_pcm(values, width)
                stream = Mock()
                extra = object()
                with patch.object(self.core.sd, "WasapiSettings", return_value=extra) as wasapi, \
                     patch.object(self.core.sd, "RawOutputStream", return_value=stream) as raw, \
                     patch.object(self.core.sd, "OutputStream") as shared:
                    self.engine.set_output_config(True, self.device)
                    self.engine._open_stream_internal(96000, 2, width, 1024, True, self.device)
                    wasapi.assert_called_once_with(exclusive=True, auto_convert=False, explicit_sample_format=True)
                    self.assertEqual(raw.call_args.kwargs, {"samplerate": 96000, "channels": 2, "dtype": dtype,
                                     "blocksize": 1024, "device": 7, "extra_settings": extra,
                                     "clip_off": True, "dither_off": True})
                    shared.assert_not_called()
                    self.engine.set_volume(0)
                    self.engine.set_eq(True, [12] * 10, 12)
                    self.engine.load({"sample_rate": 96000, "channels": 2, "sample_width": width}, original, autoplay=True)
                    expected = original if width != 1 else ((values.astype(np.int16)) << 8).astype('<i2').tobytes()
                    self.assertEqual(self.engine._render_raw_bitperfect_block(3), expected)
                    self.assertTrue(self.engine.get_output_status()[1])
                    self.engine._close_stream_internal(True)
                    self.assertFalse(self.engine.get_output_status()[1])
                    stream.stop.assert_called_once()
                    stream.close.assert_called_once()

    def test_exclusive_failure_never_opens_shared_or_reports_success(self):
        with patch.object(self.core.sd, "WasapiSettings"), \
             patch.object(self.core.sd, "RawOutputStream", side_effect=RuntimeError("unsupported format")), \
             patch.object(self.core.sd, "OutputStream") as shared:
            with self.assertRaisesRegex(RuntimeError, "unsupported format.*No shared fallback"):
                self.engine._open_stream_internal(44100, 2, 2, 1024, True, self.device)
            self.assertFalse(self.engine.get_output_status()[1])
            shared.assert_not_called()
        with patch.object(self.core.sd, "RawOutputStream") as raw:
            with self.assertRaisesRegex(RuntimeError, "explicitly selected WASAPI"):
                self.engine._open_stream_internal(44100, 2, 2, 1024, True, {"index": None})
            raw.assert_not_called()

    def test_failed_stream_start_is_closed(self):
        stream = Mock()
        stream.start.side_effect = RuntimeError("device busy")
        with patch.object(self.core.sd, "WasapiSettings"), patch.object(self.core.sd, "RawOutputStream", return_value=stream):
            with self.assertRaisesRegex(RuntimeError, "device busy"):
                self.engine._open_stream_internal(44100, 2, 2, 1024, True, self.device)
        stream.close.assert_called_once()
        self.assertFalse(self.engine.get_output_status()[1])

    def test_endpoint_selection_rejects_missing_or_ambiguous_names(self):
        from audio_queue import AudioQueue
        from media_controller import MediaController
        from PySide6.QtWidgets import QApplication
        app = QApplication.instance() or QApplication([])
        controller = MediaController(AudioQueue())
        self.addCleanup(controller.shutdown)
        controller.configure_output(True, "Test DAC")
        with patch.object(self.core, "list_audio_output_devices", return_value=[self.device]):
            self.assertEqual(controller.resolve_output(), self.device)
        for devices in ([], [self.device, dict(self.device, index=8)]):
            with patch.object(self.core, "list_audio_output_devices", return_value=devices):
                with self.assertRaisesRegex(RuntimeError, "unavailable or ambiguous"):
                    controller.resolve_output()
        self.assertIsNotNone(app)


if __name__ == "__main__":
    unittest.main()
