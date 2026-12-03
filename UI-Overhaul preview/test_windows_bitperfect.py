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
                stream = Mock(samplerate=96000, device=7)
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
        stream = Mock(samplerate=44100, device=7)
        stream.start.side_effect = RuntimeError("device busy")
        with patch.object(self.core.sd, "WasapiSettings"), patch.object(self.core.sd, "RawOutputStream", return_value=stream):
            with self.assertRaisesRegex(RuntimeError, "device busy"):
                self.engine._open_stream_internal(44100, 2, 2, 1024, True, self.device)
        stream.close.assert_called_once()
        self.assertFalse(self.engine.get_output_status()[1])

    def test_shared_wasapi_uses_conversion_on_selected_endpoint(self):
        stream = Mock(samplerate=44100, device=7)
        extra = object()
        with patch.object(self.core.sd, "WasapiSettings", return_value=extra) as wasapi, \
             patch.object(self.core.sd, "OutputStream", return_value=stream) as output:
            self.engine._open_stream_internal(44100, 2, 2, 1024, False, self.device)
        wasapi.assert_called_once_with(exclusive=False, auto_convert=True)
        self.assertEqual(output.call_args.kwargs["device"], 7)
        self.assertEqual(output.call_args.kwargs["samplerate"], 44100)
        self.assertIs(output.call_args.kwargs["extra_settings"], extra)
        self.assertEqual(self.engine.stream_dev_idx, 7)
        self.assertEqual(self.engine.stream_sr, 44100)
        status, bitperfect = self.engine.get_output_status()
        self.assertFalse(bitperfect)
        self.assertIn("device 7", status)
        self.assertIn("not bit-perfect", status)

    def test_shared_failure_never_tries_another_device(self):
        streams = [Mock(samplerate=44100, device=7) for _ in range(3)]
        for stream in streams:
            stream.start.side_effect = RuntimeError("unsupported")
        with patch.object(self.core.sd, "WasapiSettings"), \
             patch.object(self.core.sd, "OutputStream", side_effect=streams) as output:
            with self.assertRaisesRegex(RuntimeError, "unsupported.*No other device"):
                self.engine._open_stream_internal(44100, 2, 2, 1024, False, self.device)
        self.assertEqual([call.kwargs["device"] for call in output.call_args_list], [7, 7, 7])
        for stream in streams:
            stream.close.assert_called_once()
        self.assertFalse(self.engine.get_output_status()[1])

    def test_mismatched_opened_device_or_rate_is_rejected(self):
        for rate, device in ((44100, 8), (48000, 7)):
            with self.subTest(rate=rate, device=device):
                streams = [Mock(samplerate=rate, device=device) for _ in range(3)]
                with patch.object(self.core.sd, "WasapiSettings"), \
                     patch.object(self.core.sd, "OutputStream", side_effect=streams):
                    with self.assertRaisesRegex(RuntimeError, "instead of requested device"):
                        self.engine._open_stream_internal(44100, 2, 2, 1024, False, self.device)
                self.assertIsNone(self.engine.stream)
                for stream in streams:
                    stream.close.assert_called_once()
                    stream.start.assert_not_called()
                raw_stream = Mock(samplerate=rate, device=device)
                with patch.object(self.core.sd, "WasapiSettings"), \
                     patch.object(self.core.sd, "RawOutputStream", return_value=raw_stream):
                    with self.assertRaisesRegex(RuntimeError, "does not match"):
                        self.engine._open_stream_internal(44100, 2, 2, 1024, True, self.device)
                raw_stream.start.assert_not_called()
                self.assertFalse(self.engine.get_output_status()[1])

    def test_default_wasapi_is_resolved_and_uses_conversion(self):
        stream = Mock(samplerate=44100, device=9)
        default = Mock(device=(-1, 9))
        with patch.object(self.core.sd, "default", default), \
             patch.object(self.core.sd, "query_devices", return_value={"name": "Default DAC", "hostapi": 2}), \
             patch.object(self.core.sd, "query_hostapis", return_value={"name": "Windows WASAPI"}), \
             patch.object(self.core.sd, "WasapiSettings") as wasapi, \
             patch.object(self.core.sd, "OutputStream", return_value=stream) as output:
            self.engine._open_stream_internal(44100, 2, 2, 1024, False, {"index": None})
        self.assertEqual(output.call_args.kwargs["device"], 9)
        wasapi.assert_called_once_with(exclusive=False, auto_convert=True)
        self.assertIn("Default DAC [device 9]", self.engine.get_output_status()[0])

    def test_direct_cd_uses_selected_endpoint_and_strict_exclusive(self):
        cd = self.core.DirectCDStreamEngine()
        stream = Mock(samplerate=44100, device=7)
        with patch.object(self.core.sd, "WasapiSettings") as wasapi, \
             patch.object(self.core.sd, "OutputStream", return_value=stream) as output:
            self.assertIs(cd._open_output_stream(self.core.sd, self.device), stream)
            wasapi.assert_called_once_with(exclusive=True, auto_convert=False, explicit_sample_format=True)
            self.assertEqual(output.call_args.kwargs["device"], 7)
            self.assertEqual(output.call_args.kwargs["dtype"], "int16")
            self.assertIn("exclusive bit-perfect", cd.output_mode_desc)
        with patch.object(self.core.sd, "OutputStream") as output:
            with self.assertRaisesRegex(RuntimeError, "explicitly selected WASAPI"):
                cd._open_output_stream(self.core.sd, None)
            output.assert_not_called()
            self.assertNotIn("bit-perfect", cd.output_mode_desc)
        cd.set_bit_perfect(False)
        with patch.object(self.core.sd, "WasapiSettings") as wasapi, \
             patch.object(self.core.sd, "OutputStream", return_value=stream) as output:
            cd._open_output_stream(self.core.sd, self.device)
            wasapi.assert_called_once_with(exclusive=False, auto_convert=True)
            self.assertEqual(output.call_args.kwargs["device"], 7)
            self.assertIn("not bit-perfect", cd.output_mode_desc)
        with patch.object(self.core.sd, "WasapiSettings"), \
             patch.object(self.core.sd, "OutputStream", side_effect=RuntimeError("busy")) as output:
            with self.assertRaisesRegex(RuntimeError, "busy.*No other device"):
                cd._open_output_stream(self.core.sd, self.device)
            self.assertEqual(output.call_count, 1)
            self.assertEqual(output.call_args.kwargs["device"], 7)
        failed_stream = Mock(samplerate=44100, device=7)
        failed_stream.start.side_effect = RuntimeError("device busy")
        cd.set_bit_perfect(True)
        with patch.object(self.core.sd, "WasapiSettings"), \
             patch.object(self.core.sd, "OutputStream", return_value=failed_stream) as output:
            with self.assertRaisesRegex(RuntimeError, "device busy.*No other device"):
                cd._open_output_stream(self.core.sd, self.device)
            self.assertEqual(output.call_count, 1)
            failed_stream.close.assert_called_once()
            self.assertNotIn("bit-perfect", cd.output_mode_desc)

    def test_direct_cd_mismatched_route_is_closed_without_starting_callback(self):
        cd = self.core.DirectCDStreamEngine()
        for rate, device in ((48000, 7), (44100, 8)):
            with self.subTest(rate=rate, device=device):
                stream = Mock(samplerate=rate, device=device)
                with patch.object(self.core.sd, "WasapiSettings"), \
                     patch.object(self.core.sd, "OutputStream", return_value=stream):
                    with self.assertRaisesRegex(RuntimeError, "does not match"):
                        cd._open_output_stream(self.core.sd, self.device)
                stream.start.assert_not_called()
                stream.close.assert_called_once()
                self.assertNotIn("bit-perfect", cd.output_mode_desc)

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
