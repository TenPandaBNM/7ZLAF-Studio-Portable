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
        for dtype, bytes_per_sample in (("int16", 2), ("int24", 3), ("int32", 4)):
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
                    self.assertEqual(lib.snd_pcm_set_params.call_args.args[5], 0)
                    with self.assertRaisesRegex(ValueError, "Incomplete"):
                        stream.write(b"x")
                    stream.stop()
                    stream.close()
                    stream.close()
                    lib.snd_pcm_close.assert_called_once()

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

    @unittest.skipUnless(sys.platform.startswith("linux"), "Real Linux libasound")
    def test_real_libasound_rejects_nonexistent_card_without_audio_or_fallback(self):
        with self.assertRaisesRegex(RuntimeError, "Direct ALSA.*open failed.*no shared fallback"):
            AlsaRawOutputStream(device="hw:CARD=ZLAFNonexistentTestCard,DEV=0",
                                samplerate=44100, channels=2, dtype="int16")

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
