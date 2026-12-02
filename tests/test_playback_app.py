from pathlib import Path
import struct
import tempfile
import types
import unittest
from unittest import mock

import playback_app
import playback_hardware
import playback_system
import test_playback


class TracedFakeStream(test_playback.FakeStream):
    def __init__(self, backend, kind, kwargs):
        super().__init__(backend, kind, kwargs)
        self.samplerate = kwargs["samplerate"]
        self.channels = kwargs["channels"]
        self.latency = kwargs.get("latency", 0.1)
        self.dtype = kwargs["dtype"]
        self.device = kwargs.get("device", 4)


class HardwareBackend(test_playback.FakeBackend):
    def __init__(self):
        super().__init__()
        self.default = types.SimpleNamespace(device=(-1, 4))

    def get_portaudio_version(self):
        return (1, "fake")

    def query_devices(self, index=None):
        if index is None:
            return [{"name": "DAC", "hostapi": 0, "max_output_channels": 2}]
        return {"name": "DAC", "index": index, "hostapi": 0, "max_output_channels": 2}

    def query_hostapis(self, index=None):
        result = [{"name": "Windows WASAPI"}]
        return result if index is None else result[index]

    def RawOutputStream(self, **kwargs):
        if self.raw_error:
            raise self.raw_error
        stream = TracedFakeStream(self, "raw", kwargs)
        self.streams.append(stream)
        return stream

    def OutputStream(self, **kwargs):
        stream = TracedFakeStream(self, "shared", kwargs)
        self.streams.append(stream)
        return stream


class PlayerProxy:
    def __init__(self, namespace):
        object.__setattr__(self, "namespace", namespace)

    def __getattr__(self, name):
        return self.namespace[name]

    def __setattr__(self, name, value):
        self.namespace[name] = value


class HarnessAppTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.code = test_playback.load_playback_code(test_playback.SOURCES["Windows"])

    def setUp(self):
        self.backend = HardwareBackend()
        self.code["sd"] = self.backend
        self.player = PlayerProxy(self.code)
        self.player.decode_any_audio = lambda path: (
            {"sample_rate": 100, "channels": 2, "sample_width": 2, "num_frames": 100},
            struct.pack("<200h", *([42] * 200)))

    def test_hardware_shared_and_exclusive_are_traced(self):
        lines = []
        # The production functions retain their module globals, as with a real loaded module.
        self.player.list_audio_output_devices = lambda: [
            {"index": 0, "label": "DAC", "hw_id": "DAC", "is_wasapi": True, "is_alsa_hw": False}]
        result = playback_hardware.run_hardware_test(self.player, Path("fixture"), 0, lines.append)
        self.assertEqual(result, 0)
        self.assertEqual([stream.kind for stream in self.backend.streams], ["shared", "raw"])
        self.assertTrue(all(stream.closed for stream in self.backend.streams))
        text = "\n".join(lines)
        self.assertIn("shared/non-bit-perfect requested", text)
        self.assertIn("exclusive/bit-perfect requested", text)
        self.assertIn("stream.write", text)
        self.assertIn("bit-perfect=True", text)

    def test_unavailable_exclusive_mode_is_reported_as_failure(self):
        self.backend.raw_error = RuntimeError("busy")
        self.player.list_audio_output_devices = lambda: [
            {"index": 0, "label": "DAC", "hw_id": "DAC", "is_wasapi": True, "is_alsa_hw": False}]
        lines = []
        result = playback_hardware.run_hardware_test(self.player, Path("fixture"), 0, lines.append)
        self.assertEqual(result, 1)
        self.assertIn("RESULT: FAIL", "\n".join(lines))
        self.assertIn("busy", "\n".join(lines))

    def test_actual_endpoint_mismatch_fails_both_modes(self):
        self.player.list_audio_output_devices = lambda: [
            {"index": 0, "label": "DAC", "hw_id": "DAC", "is_wasapi": True}]
        original_shared = self.backend.OutputStream
        original_raw = self.backend.RawOutputStream
        def mismatch(factory):
            def open_stream(**kwargs):
                stream = factory(**kwargs)
                stream.device = 9
                return stream
            return open_stream
        self.backend.OutputStream = mismatch(original_shared)
        self.backend.RawOutputStream = mismatch(original_raw)
        lines = []
        self.assertEqual(playback_hardware.run_hardware_test(self.player, Path("fixture"), 0, lines.append), 2)
        self.assertIn("device 9", "\n".join(lines))
        self.assertTrue(all(not stream.writes and stream.closed for stream in self.backend.streams))

    def test_harness_rejects_mismatch_even_if_player_accepts_it(self):
        class PermissiveEngine:
            def __init__(self):
                self._pw_guard = types.SimpleNamespace()
                self.output_status_text = "opened"
                self.output_is_bitperfect = True
                self.stream = None
            def load(self, meta, pcm):
                pass
            def _open_stream_internal(self, *args):
                self.stream = types.SimpleNamespace(device=9)
            def _close_stream_internal(self, release_hw=False):
                pass
            def close_stream(self):
                pass
        player = types.SimpleNamespace(sd=self.backend, AudioEngine=PermissiveEngine,
            list_audio_output_devices=lambda: [{"index": 0, "label": "DAC"}],
            decode_any_audio=self.player.decode_any_audio)
        lines = []
        self.assertEqual(playback_hardware.run_hardware_test(player, Path("fixture"), 0, lines.append), 2)
        self.assertIn("Selected output index 0 differs from actual stream output 9", "\n".join(lines))
        self.assertIs(player.sd, self.backend)

    def test_guard_delegates_new_player_attributes(self):
        guard = types.SimpleNamespace(new_player_attribute=42)
        self.assertEqual(playback_hardware.TracedGuard(guard, lambda _: None).new_player_attribute, 42)

    def test_native_accelerator_inventory_reports_loaded_and_missing(self):
        fake = types.SimpleNamespace(sd=self.backend, list_audio_output_devices=lambda: [],
                                     _FAST_LIB=types.SimpleNamespace(_name="native-codec"))
        self.assertIn("native accelerator loaded: native-codec", "\n".join(playback_system.system_details(fake)))
        fake._FAST_LIB = None
        self.assertIn("using Python fallback", "\n".join(playback_system.system_details(fake)))

    def test_hwinfo_permission_error_is_actionable(self):
        with tempfile.TemporaryDirectory() as folder:
            helper = Path(folder) / "system_info"
            helper.write_text("helper", encoding="utf-8")
            with mock.patch.dict(playback_system.os.environ, {"Z7_HWINFO_BIN": str(helper)}), \
                 mock.patch.object(playback_system.os, "access", return_value=False), \
                 mock.patch.object(playback_system.subprocess, "run") as run:
                message = playback_system.hwinfo_details()[0]
            self.assertIn("not executable", message)
            self.assertIn("chmod 755", message)
            run.assert_not_called()

    def test_linux_gui_rejects_non_wayland_without_qt(self):
        with mock.patch.object(playback_app.sys, "platform", "linux"), \
             mock.patch.dict(playback_app.os.environ, {}, clear=True):
            self.assertEqual(playback_app.run_gui(desktop=Path(".")), 2)

    def test_headless_does_not_invoke_gui(self):
        with tempfile.TemporaryDirectory() as folder, \
             mock.patch.object(playback_app, "run_gui", side_effect=AssertionError("GUI invoked")), \
             mock.patch.object(playback_app, "run_test", return_value=(0, Path(folder) / "report")):
            self.assertEqual(playback_app.main(["--headless", "fixture.7zlaf", "--log-dir", folder]), 0)

    def test_benchmark_selects_nonsilent_bounded_excerpt_and_skips_silence(self):
        rate, frames = 10, 900
        pcm = struct.pack("<300h", *([42] * 300)) + bytes(1200)
        captured = {}
        def encode(src, dest, profile):
            import wave
            with wave.open(src, "rb") as wav:
                captured["pcm"] = wav.readframes(wav.getnframes())
            Path(dest).write_bytes(b"encoded")
            return {"lossless_ok": True}
        player = types.SimpleNamespace(PROFILES={"Fast v5 test": {}},
            decode_any_audio=lambda _: ({"channels": 1, "sample_width": 2, "sample_rate": rate, "num_frames": frames}, pcm),
            encode_audio_to_7zlaf_v5=encode, decode_7zlaf=lambda _: ({}, captured["pcm"]))
        result = playback_app.benchmark_encoder(player, Path("fixture"))
        self.assertEqual((result[1], result[5], result[6]), (300, rate, 0))
        self.assertEqual(captured["pcm"], pcm[:600])
        pcm = bytes(len(pcm))
        self.assertIsNone(playback_app.benchmark_encoder(player, Path("fixture")))

    def test_report_export_and_setup_failure(self):
        with tempfile.TemporaryDirectory() as folder:
            desktop = Path(folder)
            failures, report = playback_app.run_test(desktop / "missing.7zlaf", None, desktop)
            self.assertEqual(failures, 1)
            self.assertEqual(report.parent, desktop)
            self.assertIn("0.0.6.0beta4", report.read_text(encoding="utf-8"))
            self.assertIn("SETUP FAILED", report.read_text(encoding="utf-8"))
            self.assertIn("Finished:", report.read_text(encoding="utf-8"))

    def test_missing_hwinfo_is_explicit(self):
        with mock.patch.dict(playback_system.os.environ, {"Z7_HWINFO_BIN": "nonexistent-hwinfo"}):
            self.assertIn("incomplete", playback_system.hwinfo_details()[0])

    def test_linux_desktop_resolution_and_disabled_desktop(self):
        with tempfile.TemporaryDirectory() as folder:
            response = types.SimpleNamespace(stdout=folder + "\n")
            with mock.patch.object(playback_app.sys, "platform", "linux"), \
                 mock.patch.object(playback_app.subprocess, "run", return_value=response):
                self.assertEqual(playback_app.desktop_directory(), Path(folder))
                response.stdout = str(Path.home())
                with self.assertRaisesRegex(OSError, "disabled"):
                    playback_app.desktop_directory()

    def test_benchmark_result_must_match_pcm(self):
        pcm = struct.pack("<4h", 1, 2, 3, 4)
        fake = types.SimpleNamespace(
            PROFILES={"Fast v5 test": {}},
            decode_any_audio=lambda path: ({"channels": 1, "sample_width": 2, "sample_rate": 44100, "num_frames": 4}, pcm),
            encode_audio_to_7zlaf_v5=lambda src, dest, profile: (Path(dest).write_bytes(b"encoded") or {"lossless_ok": True}),
            decode_7zlaf=lambda path: ({}, pcm),
        )
        def encode(src, dest, profile):
            Path(dest).write_bytes(b"encoded")
            return {"lossless_ok": True}
        fake.encode_audio_to_7zlaf_v5 = encode
        profile, frames, original, size, seconds, rate, start = playback_app.benchmark_encoder(fake, Path("fixture"))
        self.assertEqual((profile, frames, original, size), ("Fast v5 test", 4, len(pcm), 7))
        fake.decode_7zlaf = lambda path: ({}, b"wrong")
        with self.assertRaisesRegex(ValueError, "round-trip"):
            playback_app.benchmark_encoder(fake, Path("fixture"))


if __name__ == "__main__":
    unittest.main()
