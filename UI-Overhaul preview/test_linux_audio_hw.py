import ctypes
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "linux" / "7ZLAF_Studio_Portable"))
from linux_audio import AlsaRawOutputStream, list_alsa_hardware_outputs


class LinuxHardwareOutputTests(unittest.TestCase):
    def test_kernel_inventory_lists_busy_analog_usb_and_hdmi_but_not_capture(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "pcm").write_text(
                "00-00: ALC Analog : ALC Analog : playback 1 : capture 1\n"
                "00-03: HDMI 0 : HDMI 0 : playback 1\n"
                "01-00: USB Audio : USB Audio : playback 1 : capture 1\n"
                "02-00: Microphone : Microphone : capture 1\n", encoding="utf-8")
            for card, identity in ((0, "Generic"), (1, "DAC"), (2, "Mic")):
                (root / f"card{card}").mkdir()
                (root / f"card{card}" / "id").write_text(identity, encoding="utf-8")
            devices = list_alsa_hardware_outputs(directory)
            self.assertEqual([item["hw_id"] for item in devices],
                             ["hw:CARD=Generic,DEV=0", "hw:CARD=Generic,DEV=3", "hw:CARD=DAC,DEV=0"])
            self.assertTrue(all(item["direct_alsa"] and item["index"] is None for item in devices))
            self.assertEqual(list_alsa_hardware_outputs(str(root / "missing")), [])

    def library(self, *, rate=44100, channels=2, fmt=2):
        lib = Mock()
        for name in ("open", "close", "drop", "prepare", "set_params", "hw_params_malloc",
                     "hw_params_any", "hw_params_set_rate_resample", "hw_params_set_access",
                     "hw_params_set_format", "hw_params_set_channels", "hw_params_set_rate",
                     "hw_params_set_period_size_near", "hw_params_set_buffer_size_near", "hw_params",
                     "hw_params_current", "hw_params_get_rate", "hw_params_get_channels", "hw_params_get_format"):
            getattr(lib, "snd_pcm_" + name).return_value = 0
        lib.snd_pcm_open.side_effect = lambda pointer, *args: setattr(pointer._obj, "value", 1) or 0
        lib.snd_pcm_hw_params_malloc.side_effect = lambda pointer: setattr(pointer._obj, "value", 2) or 0
        lib.snd_pcm_format_value.return_value = fmt
        lib.snd_pcm_hw_params_get_rate.side_effect = lambda params, pointer, direction: setattr(pointer._obj, "value", rate) or 0
        lib.snd_pcm_hw_params_get_channels.side_effect = lambda params, pointer: setattr(pointer._obj, "value", channels) or 0
        lib.snd_pcm_hw_params_get_format.side_effect = lambda params, pointer: setattr(pointer._obj, "value", fmt) or 0
        lib.snd_strerror.return_value = b"hardware error"
        return lib

    def test_exact_hardware_format_and_partial_writes_preserve_bytes(self):
        for dtype, bytes_per_sample in (("int16", 2), ("int24", 3), ("int24_32", 4), ("int32", 4)):
            with self.subTest(dtype=dtype):
                lib = self.library()
                actual = bytearray()
                def write(pcm, data, frames):
                    count = min(frames, 2)
                    actual.extend(ctypes.string_at(data, count * 2 * bytes_per_sample))
                    return count
                lib.snd_pcm_writei.side_effect = write
                with patch("linux_audio.ctypes.CDLL", return_value=lib):
                    stream = AlsaRawOutputStream(device="hw:CARD=DAC,DEV=0", samplerate=44100,
                                                 channels=2, dtype=dtype)
                    stream.start()
                    source = bytes(range(6 * 2 * bytes_per_sample))
                    self.assertFalse(stream.write(source))
                    self.assertEqual(actual, source)
                    lib.snd_pcm_set_params.assert_not_called()
                    self.assertEqual(lib.snd_pcm_hw_params_set_rate_resample.call_args.args[2], 0)
                    self.assertEqual(lib.snd_pcm_hw_params_set_rate.call_args.args[2:], (44100, 0))
                    with self.assertRaisesRegex(ValueError, "Incomplete"):
                        stream.write(b"x")
                    stream.stop()
                    stream.close()
                    stream.close()
                    lib.snd_pcm_close.assert_called_once()

    def test_96khz_all_depths_negotiate_only_buffering_when_helper_would_reject(self):
        for dtype, name in (("int16", b"S16_LE"), ("int24", b"S24_3LE"),
                            ("int24_32", b"S24_LE"), ("int32", b"S32_LE")):
            with self.subTest(dtype=dtype):
                lib = self.library(rate=96000)
                lib.snd_pcm_set_params.return_value = -22
                lib.snd_pcm_hw_params_set_period_size_near.side_effect = (
                    lambda pcm, params, period, direction: setattr(period._obj, "value", 4096) or 0)
                buffers = []
                lib.snd_pcm_hw_params_set_buffer_size_near.side_effect = (
                    lambda pcm, params, size: buffers.append(size._obj.value) or 0)
                with patch("linux_audio.ctypes.CDLL", return_value=lib):
                    stream = AlsaRawOutputStream(device="hw:CARD=Generic_1,DEV=0", samplerate=96000,
                                                 channels=2, dtype=dtype)
                    stream.close()
                lib.snd_pcm_format_value.assert_called_once_with(name)
                self.assertEqual(lib.snd_pcm_hw_params_set_rate.call_args.args[2:], (96000, 0))
                self.assertEqual(lib.snd_pcm_hw_params_set_channels.call_args.args[2], 2)
                self.assertGreaterEqual(buffers[0], 4096 * 3)
                lib.snd_pcm_set_params.assert_not_called()
                lib.snd_pcm_hw_params.assert_called_once()

    def test_constraint_failures_identify_stage_and_always_release_resources(self):
        for function, message in (("hw_params_set_format", "set integer sample format"),
                                  ("hw_params_set_channels", "set exact channel count"),
                                  ("hw_params_set_rate", "set exact source rate"),
                                  ("hw_params_set_period_size_near", "set hardware period size"),
                                  ("hw_params_set_buffer_size_near", "set hardware buffer size"),
                                  ("hw_params", "apply hardware parameters")):
            with self.subTest(stage=function):
                lib = self.library(rate=96000)
                getattr(lib, "snd_pcm_" + function).return_value = -22
                with patch("linux_audio.ctypes.CDLL", return_value=lib):
                    with self.assertRaisesRegex(RuntimeError, message) as failure:
                        AlsaRawOutputStream(device="hw:1,0", samplerate=96000, channels=2, dtype="int32")
                self.assertIn("96000 Hz, 2 ch, S32_LE", str(failure.exception))
                self.assertIn("no shared fallback", str(failure.exception))
                lib.snd_pcm_close.assert_called_once()
                lib.snd_pcm_hw_params_free.assert_called_once()
                lib.snd_pcm_prepare.assert_not_called()

    def test_busy_open_is_distinct_from_unsupported_format(self):
        lib = self.library()
        lib.snd_pcm_open.side_effect = None
        lib.snd_pcm_open.return_value = -16
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            with self.assertRaisesRegex(RuntimeError, "device is busy"):
                AlsaRawOutputStream(device="hw:1,0", samplerate=44100, channels=2, dtype="int16")
        lib.snd_pcm_hw_params_malloc.assert_not_called()

    def test_mismatched_rate_is_rejected_before_start_and_handle_is_closed(self):
        lib = self.library(rate=48000)
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            with self.assertRaisesRegex(RuntimeError, "hardware format mismatch"):
                AlsaRawOutputStream(device="hw:1,0", samplerate=44100, channels=2, dtype="int16")
        lib.snd_pcm_prepare.assert_not_called()
        lib.snd_pcm_close.assert_called_once()
        lib.snd_pcm_hw_params_free.assert_called_once()

    def test_alsa_errors_and_no_progress_are_not_concealed(self):
        lib = self.library()
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            stream = AlsaRawOutputStream(device="hw:1,0", samplerate=44100, channels=2, dtype="int16")
            self.addCleanup(stream.close)
            lib.snd_pcm_writei.return_value = -32
            with self.assertRaisesRegex(RuntimeError, "no shared fallback"):
                stream.write(b"\x01\x02\x03\x04")
            lib.snd_pcm_writei.return_value = 0
            with self.assertRaisesRegex(RuntimeError, "no progress"):
                stream.write(b"\x01\x02\x03\x04")
        for device in ("default", "plughw:1,0", "hw:1,0,0", "dmix"):
            with self.assertRaisesRegex(ValueError, "explicit hw"):
                AlsaRawOutputStream(device=device, samplerate=44100, channels=2, dtype="int16")
        for bad_kwargs in ({"samplerate": True}, {"channels": False}, {"blocksize": True}, {"latency": 0}, {"latency": float("nan")}):
            kwargs = {"device": "hw:1,0", "samplerate": 44100, "channels": 2, "dtype": "int16"}
            kwargs.update(bad_kwargs)
            with self.assertRaisesRegex(ValueError, "Invalid direct ALSA PCM format"):
                AlsaRawOutputStream(**kwargs)

    def test_buffer_first_retry_recovers_aligned_dma_without_relaxing_exact_format(self):
        for dtype in ("int16", "int24", "int24_32", "int32"):
            with self.subTest(dtype=dtype):
                lib = self.library(rate=96000)
                order = []

                def set_period(pcm, params, period, direction):
                    order.append("period")
                    period._obj.value = 960 if len(order) == 1 else 1024
                    return 0

                def set_buffer(pcm, params, size):
                    order.append("buffer")
                    if order == ["period", "buffer"]:
                        return -22
                    size._obj.value = 4096
                    return 0

                lib.snd_pcm_hw_params_set_period_size_near.side_effect = set_period
                lib.snd_pcm_hw_params_set_buffer_size_near.side_effect = set_buffer
                with patch("linux_audio.ctypes.CDLL", return_value=lib):
                    stream = AlsaRawOutputStream(device="hw:CARD=Generic_1,DEV=0", samplerate=96000,
                                                 channels=2, dtype=dtype)
                    stream.close()
                self.assertEqual(order, ["period", "buffer", "buffer", "period"])
                self.assertEqual(lib.snd_pcm_hw_params_set_rate_resample.call_count, 2)
                self.assertTrue(all(call.args[2] == 0 for call in lib.snd_pcm_hw_params_set_rate_resample.call_args_list))
                self.assertEqual(lib.snd_pcm_hw_params_set_rate.call_count, 2)
                self.assertTrue(all(call.args[2:] == (96000, 0) for call in lib.snd_pcm_hw_params_set_rate.call_args_list))

    def test_capability_diagnostics_report_hardware_rates_formats_and_channels_on_rejection(self):
        lib = self.library(rate=96000)
        lib.snd_pcm_hw_params_set_rate.return_value = -22
        lib.snd_pcm_hw_params_get_rate_min.side_effect = lambda params, val, d: setattr(val._obj, "value", 44100) or 0
        lib.snd_pcm_hw_params_get_rate_max.side_effect = lambda params, val, d: setattr(val._obj, "value", 48000) or 0
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            with self.assertRaisesRegex(RuntimeError, r"hardware rate range: 44100-48000 Hz"):
                AlsaRawOutputStream(device="hw:CARD=Generic_1,DEV=0", samplerate=96000, channels=2, dtype="int32")

        lib = self.library(rate=96000)
        code_map = {b"S16_LE": 2, b"S24_3LE": 32, b"S24_LE": 6, b"S32_LE": 10}
        lib.snd_pcm_format_value.side_effect = lambda name: code_map[name]
        lib.snd_pcm_hw_params_set_format.return_value = -22
        lib.snd_pcm_hw_params_test_format.side_effect = lambda pcm, params, code: 0 if code in (2, 10) else -22
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            with self.assertRaisesRegex(RuntimeError, r"hardware integer formats: S16_LE, S32_LE"):
                AlsaRawOutputStream(device="hw:CARD=Generic_1,DEV=0", samplerate=96000, channels=2, dtype="int24")

        lib = self.library(rate=96000)
        lib.snd_pcm_hw_params_set_channels.return_value = -22
        lib.snd_pcm_hw_params_get_channels_min.side_effect = lambda params, val: setattr(val._obj, "value", 2) or 0
        lib.snd_pcm_hw_params_get_channels_max.side_effect = lambda params, val: setattr(val._obj, "value", 2) or 0
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            with self.assertRaisesRegex(RuntimeError, r"hardware channels: 2"):
                AlsaRawOutputStream(device="hw:CARD=Generic_1,DEV=0", samplerate=96000, channels=1, dtype="int32")

    def test_open_and_cleanup_errors_never_close_garbage_handle_or_mask_setup_failure_and_eintr_retries(self):
        import errno
        lib = self.library()
        lib.snd_pcm_open.side_effect = lambda pointer, *args: setattr(pointer._obj, "value", 99) or -16
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            with self.assertRaisesRegex(RuntimeError, "device is busy"):
                AlsaRawOutputStream(device="hw:1,0", samplerate=44100, channels=2, dtype="int16")
        lib.snd_pcm_close.assert_not_called()

        lib = self.library()
        lib.snd_pcm_hw_params_set_rate.return_value = -22
        lib.snd_pcm_close.return_value = -5
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            with self.assertRaisesRegex(RuntimeError, "set exact source rate"):
                AlsaRawOutputStream(device="hw:1,0", samplerate=96000, channels=2, dtype="int16")
        lib.snd_pcm_close.assert_called_once()

        lib = self.library()
        calls = []

        def write_with_eintr(pcm, data, frames):
            calls.append(frames)
            return -errno.EINTR if len(calls) == 1 else frames

        lib.snd_pcm_writei.side_effect = write_with_eintr
        with patch("linux_audio.ctypes.CDLL", return_value=lib):
            stream = AlsaRawOutputStream(device="hw:1,0", samplerate=44100, channels=2, dtype="int16")
            self.addCleanup(stream.close)
            self.assertFalse(stream.write(b""))
            self.assertFalse(stream.write(b"\x01\x02\x03\x04"))
        self.assertEqual(calls, [1, 1])

    @unittest.skipUnless(sys.platform.startswith("linux"), "Real Linux libasound")
    def test_real_libasound_rejects_nonexistent_card_without_audio_or_fallback(self):
        with self.assertRaisesRegex(RuntimeError, "Direct ALSA.*open failed.*no shared fallback"):
            AlsaRawOutputStream(device="hw:CARD=ZLAFNonexistentTestCard,DEV=0",
                                samplerate=44100, channels=2, dtype="int16")

    @unittest.skipUnless(sys.platform.startswith("linux"), "Real Linux libasound ABI")
    def test_real_libasound_configuration_abi_using_test_only_null_sink(self):
        for rate in (44100, 48000, 96000):
            for dtype, width in (("int16", 2), ("int24", 3), ("int24_32", 4), ("int32", 4)):
                with self.subTest(rate=rate, dtype=dtype):
                    lib = ctypes.CDLL("libasound.so.2")
                    native_open = lib.snd_pcm_open
                    native_open.argtypes = [ctypes.POINTER(ctypes.c_void_p), ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
                    native_open.restype = ctypes.c_int
                    # Exercise the real ABI without accessing hardware or emitting sound.
                    def open_null(pointer, device, direction, mode):
                        return native_open(pointer, b"null", direction, mode)
                    lib.snd_pcm_open = open_null
                    with patch("linux_audio.ctypes.CDLL", return_value=lib):
                        stream = AlsaRawOutputStream(device="hw:999,0", samplerate=rate, channels=2, dtype=dtype)
                        try:
                            stream.start()
                            stream.write(bytes(128 * 2 * width))
                            stream.stop()
                        finally:
                            stream.close()

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux engine")
    def test_engine_uses_direct_kernel_output_and_never_shared_default(self):
        from media_services import classic_core
        core = classic_core()
        engine = core.AudioEngine()
        engine.close_stream()
        self.addCleanup(engine._close_stream_internal, True)
        device = {"index": None, "hw_id": "hw:CARD=DAC,DEV=0", "is_alsa_hw": True,
                  "direct_alsa": True, "card_idx": 1}
        stream = Mock(device=device["hw_id"], samplerate=44100)
        with patch.object(core, "AlsaRawOutputStream", return_value=stream) as raw, \
             patch.object(core.sd, "RawOutputStream") as pa, \
             patch.object(core, "PulseOutputStream") as pulse, \
             patch.object(engine._pw_guard, "suspend_for_alsa_card"):
            engine._open_stream_internal(44100, 2, 2, 1024, True, device)
            self.assertEqual(raw.call_args.kwargs["device"], device["hw_id"])
            self.assertTrue(engine.get_output_status()[1])
            pa.assert_not_called()
            pulse.assert_not_called()
        with self.assertRaisesRegex(RuntimeError, "requires Bit-perfect"):
            engine._open_stream_internal(44100, 2, 2, 1024, False, device)

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux discovery and UI")
    def test_kernel_endpoint_appears_in_settings_and_resolves_without_pa_index(self):
        from media_services import classic_core
        from media_controller import MediaController
        from media_pages import LinuxPlaybackSettings
        from PySide6.QtCore import QSettings
        from PySide6.QtWidgets import QApplication, QCheckBox
        app = QApplication.instance() or QApplication([])
        core = classic_core()
        device = {"label": "USB DAC", "index": None, "hw_id": "hw:CARD=DAC,DEV=0",
                  "card_idx": 1, "pcm_device": 0, "direct_alsa": True,
                  "is_alsa_hw": True, "is_wasapi": False, "hostapi": "ALSA"}
        with patch.object(core.sd, "query_hostapis", return_value=[{"name": "ALSA"}]), \
             patch.object(core.sd, "query_devices", return_value=[]), \
             patch.object(core, "list_alsa_hardware_outputs", return_value=[device]):
            self.assertEqual(core.list_audio_output_devices()[1], device)
            media = MediaController(None)
            media.timer.stop()
            media.visual_timer.stop()
            with tempfile.TemporaryDirectory() as directory:
                settings = QSettings(str(Path(directory) / "test.ini"), QSettings.Format.IniFormat)
                exclusive = QCheckBox()
                exclusive.setChecked(True)
                widget = LinuxPlaybackSettings(media, settings, exclusive)
                with patch.object(media, "run_job", side_effect=lambda name, operation, complete: complete(operation(None, None))):
                    widget.refresh_devices()
                widget.devices.setCurrentIndex(widget.devices.findData(device["hw_id"]))
                self.assertEqual(media.resolve_output(), device)
                self.assertEqual(settings.value("audio/hw_id"), device["hw_id"],
                                 repr({key: settings.value(key) for key in settings.allKeys()}))
                widget.close()
                widget.deleteLater()
            media.deleteLater()
            app.processEvents()


if __name__ == "__main__":
    unittest.main()
