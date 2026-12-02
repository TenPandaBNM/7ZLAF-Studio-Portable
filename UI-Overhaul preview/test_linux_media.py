import os
import socket
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

from media_services import Cancellation, classic_core, decode_track


@unittest.skipUnless(sys.platform.startswith("linux"), "Linux audio backend")
class LinuxAudioTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.core = classic_core()

    def engine(self):
        engine = self.core.AudioEngine()
        engine.close_stream()
        self.addCleanup(engine._close_stream_internal, True)
        return engine

    def test_native_codec_is_available_and_missing_codec_is_explicit(self):
        self.assertIsNotNone(self.core._FAST_LIB)
        with tempfile.TemporaryDirectory() as directory, patch.object(self.core, "_FAST_LIB", None):
            source = Path(directory) / "test.7ZLAF"
            source.write_bytes(self.core.MAGIC_V5)
            with self.assertRaisesRegex(RuntimeError, "native .7ZLAF v5 decoder"):
                decode_track(source, Cancellation(), lambda message: None)
            self.assertIsNone(self.core._DECODE_TLS.cancel_flag)
            source.write_bytes(self.core.MAGIC_V1)
            expected = ({"channels": 1, "sample_width": 2, "sample_rate": 44100}, b"\x00\x00")
            with patch.object(self.core, "decode_any_audio", return_value=expected) as decode:
                self.assertEqual(decode_track(source, Cancellation(), lambda message: None), expected)
                decode.assert_called_once()
        self.assertIsNone(self.core._DECODE_TLS.cancel_flag)

    def test_failed_stream_cleanup_is_reported_without_killing_the_writer(self):
        engine = self.engine()
        stream = Mock()
        stream.stop.side_effect = OSError("flush failure")
        stream.close.side_effect = OSError("close failure")
        engine.stream = stream
        engine.output_is_bitperfect = True
        engine._close_stream_internal(True)
        stream.stop.assert_called_once()
        stream.close.assert_called_once()
        self.assertIsNone(engine.stream)
        self.assertFalse(engine.get_output_status()[1])
        self.assertIn("close failure", engine.consume_error())

    def test_shared_prefers_pulse_even_with_no_portaudio_devices(self):
        engine = self.engine()
        with patch.object(self.core, "PulseOutputStream") as pulse, patch.object(self.core.sd, "OutputStream") as alsa:
            engine._open_stream_internal(48000, 2, 3, 1024, False, {})
            pulse.assert_called_once_with(samplerate=48000, channels=2, blocksize=1024, dtype="float32")
            alsa.assert_not_called()
            self.assertFalse(engine.get_output_status()[1])
            self.assertIn("PipeWire/PulseAudio", engine.get_output_status()[0])

    def test_shared_fallback_reports_original_error_and_keeps_source_rate(self):
        engine = self.engine()
        with patch.object(self.core, "PulseOutputStream", side_effect=RuntimeError("server unavailable")), \
             patch.object(self.core.sd, "OutputStream") as alsa:
            engine._open_stream_internal(96000, 2, 3, 1024, False, {})
            self.assertEqual(alsa.call_args.kwargs["samplerate"], 96000)
            self.assertIn("server unavailable", engine.get_output_status()[0])
            self.assertFalse(engine.get_output_status()[1])

    def test_exclusive_default_is_rejected_without_shared_fallback_or_clock_changes(self):
        engine = self.engine()
        with patch.object(self.core, "PulseOutputStream") as pulse, \
             patch.object(self.core.sd, "RawOutputStream") as raw, \
             patch.object(self.core.sd, "OutputStream") as shared, \
             patch.object(engine._pw_guard, "set_pipewire_force_rate") as clock:
            with self.assertRaisesRegex(RuntimeError, "explicit ALSA hw"):
                engine._open_stream_internal(44100, 2, 2, 1024, True, {})
            pulse.assert_not_called()
            raw.assert_not_called()
            shared.assert_not_called()
            clock.assert_not_called()
        self.assertFalse(engine.get_output_status()[1])

    def test_rejected_dac_rate_does_not_fall_back_to_shared(self):
        engine = self.engine()
        device = {"index": 3, "is_alsa_hw": True, "hw_id": "hw:1,0", "card_idx": 1}
        with patch.object(engine._pw_guard, "suspend_for_alsa_card"), \
             patch.object(self.core.sd, "RawOutputStream", side_effect=RuntimeError("unsupported sample rate")), \
             patch.object(self.core.sd, "OutputStream") as shared, patch.object(self.core, "PulseOutputStream") as pulse:
            with self.assertRaisesRegex(RuntimeError, "unsupported sample rate"):
                engine._open_stream_internal(192000, 2, 3, 1024, True, device)
            shared.assert_not_called()
            pulse.assert_not_called()
        self.assertFalse(engine.get_output_status()[1])

    def test_selected_shared_endpoint_never_falls_back_to_default(self):
        engine = self.engine()
        with patch.object(self.core.sd, "OutputStream", side_effect=RuntimeError("unsupported rate")) as output, \
             patch.object(self.core, "PulseOutputStream") as pulse:
            with self.assertRaisesRegex(RuntimeError, "unsupported rate"):
                engine._open_stream_internal(44100, 2, 2, 1024, False, {"index": 4, "label": "DAC"})
            self.assertEqual(output.call_count, 1)
            self.assertEqual(output.call_args.kwargs["device"], 4)
            pulse.assert_not_called()

    def test_actual_device_and_rate_mismatch_are_rejected_before_start(self):
        for actual_device, actual_rate in ((8, 44100), (4, 48000)):
            with self.subTest(device=actual_device, rate=actual_rate):
                engine = self.engine()
                stream = Mock(device=actual_device, samplerate=actual_rate)
                with patch.object(self.core.sd, "OutputStream", return_value=stream):
                    with self.assertRaisesRegex(RuntimeError, "but.*opened"):
                        engine._open_stream_internal(44100, 2, 2, 1024, False, {"index": 4})
                stream.start.assert_not_called()
                stream.close.assert_called_once()
                self.assertFalse(engine.get_output_status()[1])

    def test_default_reports_actual_portaudio_device_without_bitperfect_claim(self):
        engine = self.engine()
        stream = Mock(device=6, samplerate=44100)
        with patch.object(self.core, "PulseOutputStream", side_effect=RuntimeError("no server")), \
             patch.object(self.core.sd, "OutputStream", return_value=stream):
            engine._open_stream_internal(44100, 2, 2, 1024, False, {})
        self.assertEqual(engine.stream_dev_idx, 6)
        self.assertIn("PortAudio device 6", engine.get_output_status()[0])
        self.assertFalse(engine.get_output_status()[1])

    def test_legacy_cd_requires_hardware_and_never_uses_default_fallback(self):
        from unittest.mock import Mock
        engine = self.core.DirectCDStreamEngine()
        backend = Mock()
        with self.assertRaisesRegex(RuntimeError, "explicit ALSA hw"):
            engine._open_output_stream(backend, None)
        backend.OutputStream.assert_not_called()
        backend.query_devices.return_value = {"hostapi": 0, "name": "DAC (hw:1,0)"}
        backend.query_hostapis.return_value = {"name": "ALSA"}
        backend.OutputStream.side_effect = RuntimeError("device busy")
        with self.assertRaisesRegex(RuntimeError, "No fallback"):
            engine._open_output_stream(backend, 4)
        self.assertEqual(backend.OutputStream.call_count, 1)
        self.assertEqual(backend.OutputStream.call_args.kwargs["device"], 4)
        self.assertTrue(backend.OutputStream.call_args.kwargs["dither_off"])

    def test_exact_integer_output_bypasses_volume_eq_and_fades(self):
        import numpy as np
        device = {"index": 3, "is_alsa_hw": True, "hw_id": "hw:1,0", "card_idx": 1}
        for width in (2, 3, 4):
            with self.subTest(width=width):
                engine = self.engine()
                maximum = (1 << (width * 8 - 1)) - 1
                samples = np.array([[-maximum - 1, maximum], [1, -1], [123, -456]], dtype=np.int64)
                original = self.core.int64_to_pcm(samples, width)
                with patch.object(engine._pw_guard, "suspend_for_alsa_card"), patch.object(self.core.sd, "RawOutputStream") as raw:
                    engine.set_output_config(True, device)
                    engine._open_stream_internal(96000, 2, width, 1024, True, device)
                    engine.set_volume(0)
                    engine.set_eq(True, [12] * 10, 12)
                    engine.load({"sample_rate": 96000, "channels": 2, "sample_width": width}, original, autoplay=True)
                    self.assertEqual(engine._render_raw_bitperfect_block(3), original)
                    self.assertTrue(engine.get_output_status()[1])
                    self.assertTrue(raw.call_args.kwargs["clip_off"])
                    self.assertTrue(raw.call_args.kwargs["dither_off"])
                    self.assertEqual(raw.call_args.kwargs["device"], 3)

    def test_flac_does_not_spawn_ffmpeg_and_preserves_24bit_pcm(self):
        import numpy as np
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "test.flac"
            samples = np.array([[-8388608, 8388607], [54321, -12345]], dtype=np.int32)
            self.core.sf.write(str(path), samples << 8, 48000, subtype="PCM_24")
            with patch.object(self.core.subprocess, "Popen", side_effect=AssertionError("Unexpected codec subprocess")):
                metadata, pcm = decode_track(path, Cancellation(), lambda message: None)
            self.assertEqual(metadata["sample_width"], 3)
            np.testing.assert_array_equal(self.core.pcm_to_int64(pcm, 3, 2), samples)

    def test_pulse_ffi_writes_float_bytes_and_closes_after_flush_failure(self):
        import numpy as np
        from linux_audio import PulseOutputStream
        library = Mock()
        library.pa_simple_new.return_value = 123
        library.pa_simple_write.return_value = 0
        library.pa_simple_flush.return_value = 0
        with patch("linux_audio.ctypes.CDLL", return_value=library):
            stream = PulseOutputStream(samplerate=48000, channels=2)
            samples = np.zeros((1024, 2), dtype=np.float32)
            stream.write(samples)
            self.assertEqual(library.pa_simple_write.call_args.args[1], samples.tobytes())
            self.assertEqual(library.pa_simple_write.call_args.args[2], 8192)
            stream.stop()
            stream.close()
            stream.close()
            library.pa_simple_free.assert_called_once_with(123)


@unittest.skipUnless(sys.platform.startswith("linux"), "Native Unix Wayland sockets")
class WaylandStartupTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.environment = patch.dict(os.environ, {"XDG_RUNTIME_DIR": str(self.root), "WAYLAND_DISPLAY": "gamescope-3", "WAYLAND_SOCKET": "", "DISPLAY": ":9", "SteamAppId": "12345"})
        self.environment.start()
        self.addCleanup(self.environment.stop)

    def listen(self, name):
        listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        listener.bind(str(self.root / name))
        listener.listen(4)
        self.addCleanup(listener.close)
        return listener

    def test_gamescope_named_socket_and_steam_app_id_are_preserved(self):
        from linux_runtime import prepare_wayland
        self.listen("gamescope-3")
        self.assertEqual(prepare_wayland(), "steam_app_12345")
        self.assertEqual(os.environ["WAYLAND_DISPLAY"], "gamescope-3")
        self.assertEqual(os.environ["QT_QPA_PLATFORM"], "wayland")
        self.assertNotIn("DISPLAY", os.environ)

    def test_missing_gamescope_socket_is_actionable_without_parent_fallback(self):
        from linux_runtime import prepare_wayland
        self.listen("wayland-0")
        with self.assertRaisesRegex(RuntimeError, "--expose-wayland"):
            prepare_wayland()
        self.assertEqual(os.environ["WAYLAND_DISPLAY"], "gamescope-3")

    def test_unset_display_selects_only_socket_not_hardcoded_wayland_zero(self):
        from linux_runtime import prepare_wayland
        del os.environ["WAYLAND_DISPLAY"]
        self.listen("gamescope-7")
        prepare_wayland()
        self.assertEqual(os.environ["WAYLAND_DISPLAY"], "gamescope-7")

    def test_ambiguous_endpoints_fail_instead_of_escaping_gamescope(self):
        from linux_runtime import prepare_wayland
        del os.environ["WAYLAND_DISPLAY"]
        self.listen("gamescope-7")
        self.listen("wayland-0")
        with self.assertRaisesRegex(RuntimeError, "unambiguous"):
            prepare_wayland()

    def test_startup_error_is_written_to_user_state_directory(self):
        from linux_runtime import report_startup_error
        with patch.dict(os.environ, {"XDG_STATE_HOME": str(self.root)}):
            report_startup_error(RuntimeError("missing gamescope socket"))
        self.assertIn("missing gamescope socket", (self.root / "7zlaf-studio" / "startup.log").read_text())


if __name__ == "__main__":
    unittest.main()
