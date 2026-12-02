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

    def test_direct_alsa_s24_le_preserves_extrema_and_never_uses_portaudio(self):
        import numpy as np
        device = {"index": None, "direct_alsa": True, "is_alsa_hw": True,
                  "hw_id": "hw:CARD=Generic_1,DEV=0", "card_idx": 1}
        for width in (1, 2, 3):
            with self.subTest(width=width):
                maximum = (1 << (width * 8 - 1)) - 1
                samples = np.array([[-maximum - 1, maximum], [1, -1], [0, 123]], dtype=np.int64)
                original = self.core.int64_to_pcm(samples, width)
                seg = np.frombuffer(original, dtype=np.uint8).reshape(-1, 2, 3) if width == 3 else np.frombuffer(
                    original, dtype=np.uint8 if width == 1 else "<i2").reshape(-1, 2)
                packed = self.core._pack_pcm_bitperfect(seg, width, "int24_32")
                values = np.frombuffer(packed, dtype="<i4").reshape(-1, 2)
                np.testing.assert_array_equal(values, samples << ((3 - width) * 8))
                engine = self.engine()
                stream = Mock(device=device["hw_id"], samplerate=96000)
                attempts = []
                def open_raw(**kwargs):
                    attempts.append(kwargs["dtype"])
                    if kwargs["dtype"] != "int24_32":
                        raise RuntimeError("unsupported integer container")
                    return stream
                with patch.object(engine._pw_guard, "suspend_for_alsa_card"), \
                     patch.object(self.core, "AlsaRawOutputStream", side_effect=open_raw), \
                     patch.object(self.core.sd, "RawOutputStream") as pa, \
                     patch.object(self.core, "PulseOutputStream") as pulse:
                    engine._open_stream_internal(96000, 2, width, 1024, True, device)
                    self.assertEqual(engine.stream_dtype, "int24_32")
                    self.assertTrue(engine.get_output_status()[1])
                    pa.assert_not_called()
                    pulse.assert_not_called()
                self.assertEqual(attempts[-1], "int24_32")
        with self.assertRaises(ValueError):
            self.core._pack_pcm_bitperfect(np.zeros((1, 2), dtype=np.int32), 4, "int24_32")

    def test_failed_alsa_candidates_report_distinct_containers_without_shared_fallback(self):
        engine = self.engine()
        device = {"index": None, "direct_alsa": True, "is_alsa_hw": True,
                  "hw_id": "hw:CARD=Generic_1,DEV=0", "card_idx": 1}
        with patch.object(engine._pw_guard, "suspend_for_alsa_card"), \
             patch.object(self.core, "AlsaRawOutputStream", side_effect=RuntimeError("rejected")), \
             patch.object(self.core, "PulseOutputStream") as pulse:
            with self.assertRaises(RuntimeError) as failure:
                engine._open_stream_internal(96000, 2, 3, 1024, True, device)
        for dtype in ("int24", "int32", "int24_32"):
            self.assertIn(f"[{dtype}]", str(failure.exception))
        self.assertIn("No output was opened", str(failure.exception))
        self.assertFalse(engine.get_output_status()[1])
        pulse.assert_not_called()

    def test_idle_portaudio_alsa_endpoint_merges_kernel_direct_alsa_while_preserving_shared_option(self):
        kernel = {"label": "[ALSA HW] Generic_1: ALC Analog (hw:CARD=Generic_1,DEV=0)",
                  "index": None, "hw_id": "hw:CARD=Generic_1,DEV=0", "card_idx": 1,
                  "pcm_device": 0, "direct_alsa": True, "is_alsa_hw": True,
                  "is_wasapi": False, "hostapi": "ALSA"}
        pa_devs = [{"name": "ALC Analog (hw:1,0)", "hostapi": 0, "max_output_channels": 2}]
        with patch.object(self.core.sd, "query_hostapis", return_value=[{"name": "ALSA"}]), \
             patch.object(self.core.sd, "query_devices", return_value=pa_devs), \
             patch.object(self.core, "list_alsa_hardware_outputs", return_value=[kernel]):
            merged = self.core.list_audio_output_devices()[1]
        self.assertEqual(merged["index"], 0)
        self.assertEqual(merged["hw_id"], "hw:CARD=Generic_1,DEV=0")
        self.assertTrue(merged["direct_alsa"])

        engine = self.engine()
        raw_stream = Mock(device=merged["hw_id"], samplerate=96000)
        with patch.object(engine._pw_guard, "suspend_for_alsa_card"), \
             patch.object(self.core, "AlsaRawOutputStream", return_value=raw_stream) as direct_raw, \
             patch.object(self.core.sd, "RawOutputStream") as pa_raw:
            engine._open_stream_internal(96000, 2, 3, 1024, True, merged)
            direct_raw.assert_called_once()
            self.assertEqual(direct_raw.call_args.kwargs["device"], "hw:CARD=Generic_1,DEV=0")
            pa_raw.assert_not_called()
            self.assertNotIn("PortAudio device", engine.get_output_status()[0])

        shared_stream = Mock(device=0, samplerate=96000)
        with patch.object(self.core.sd, "OutputStream", return_value=shared_stream) as pa_shared:
            engine._open_stream_internal(96000, 2, 3, 1024, False, merged)
            pa_shared.assert_called_once()
            self.assertEqual(pa_shared.call_args.kwargs["device"], 0)

    def test_pipewire_guard_suspends_and_restores_sinks_and_duplex_sources_under_c_locale_and_retries_busy_once(self):
        sinks_out = (
            "Sink #41\n\tName: alsa_output.pci-0000_04_00.6.analog-stereo\n\tProperties:\n\t\talsa.card = \"1\"\n"
            "Sink #42\n\tName: alsa_output.usb-DAC-00.analog-stereo\n\tProperties:\n\t\talsa.card = \"2\"\n"
        )
        sources_out = (
            "Source #51\n\tName: alsa_output.pci-0000_04_00.6.analog-stereo.monitor\n\tProperties:\n\t\talsa.card = \"1\"\n"
            "Source #52\n\tName: alsa_input.pci-0000_04_00.6.analog-stereo\n\tProperties:\n\t\talsa.card = \"1\"\n"
        )
        calls = []

        def fake_run(cmd, **kwargs):
            calls.append((tuple(cmd[1:]), kwargs.get("env", {}).get("LC_ALL")))
            if cmd[1:] == ["list", "sinks"]:
                return Mock(returncode=0, stdout=sinks_out)
            if cmd[1:] == ["list", "sources"]:
                return Mock(returncode=0, stdout=sources_out)
            return Mock(returncode=0, stdout="")

        guard = self.core._PipeWireExclusiveGuard()
        with patch.object(self.core, "PACTL_BIN", "/usr/bin/pactl"), \
             patch.object(self.core.subprocess, "run", side_effect=fake_run), \
             patch.object(self.core.time, "sleep"):
            guard.suspend_for_alsa_card(1)
            self.assertEqual(guard.suspended_sinks, ["alsa_output.pci-0000_04_00.6.analog-stereo"])
            self.assertEqual(guard.suspended_sources, ["alsa_input.pci-0000_04_00.6.analog-stereo"])
            guard.release_all()
            self.assertEqual(guard.suspended_sinks, [])
            self.assertEqual(guard.suspended_sources, [])
        self.assertTrue(all(locale == "C" for _, locale in calls))
        self.assertIn((("suspend-source", "alsa_input.pci-0000_04_00.6.analog-stereo", "1"), "C"), calls)
        self.assertIn((("suspend-source", "alsa_input.pci-0000_04_00.6.analog-stereo", "0"), "C"), calls)

        engine = self.engine()
        device = {"index": None, "direct_alsa": True, "is_alsa_hw": True,
                  "hw_id": "hw:CARD=Generic_1,DEV=0", "card_idx": 1}
        stream = Mock(device=device["hw_id"], samplerate=96000)
        attempts = []

        def flaky_open(**kwargs):
            attempts.append(kwargs["dtype"])
            if len(attempts) == 1:
                raise RuntimeError("Direct ALSA open failed: Device or resource busy (-16).")
            return stream

        def mark_suspended(card):
            engine._pw_guard.suspended_sinks = ["alsa_output.pci-0000_04_00.6.analog-stereo"]

        with patch.object(engine._pw_guard, "suspend_for_alsa_card", side_effect=mark_suspended), \
             patch.object(engine._pw_guard, "release_all"), \
             patch.object(self.core.time, "sleep") as sleep_mock, \
             patch.object(self.core, "AlsaRawOutputStream", side_effect=flaky_open):
            engine._open_stream_internal(96000, 2, 2, 1024, True, device)
        self.assertEqual(attempts, ["int16", "int16"])
        sleep_mock.assert_called_once()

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
