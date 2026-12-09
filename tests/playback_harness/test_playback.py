"""Headless playback regression harness for both platform source copies.

Run from the repository root with: python -m unittest discover -s tests/playback_harness -p "test_*.py" -v
Requires NumPy; no GUI, audio device, or encoder is used.
"""

import ast
import lzma
import os
from pathlib import Path
import re
import struct
import tempfile
import threading
import time
import types
import unittest
import wave

import numpy as np


ROOT = Path(__file__).resolve().parents[2]
SOURCES = {
    "Windows": ROOT / "legacy" / "python_classic" / "windows" / "src" / "7zlaf_player.py",
    "Linux": ROOT / "legacy" / "python_classic" / "linux" / "7zlaf_player.py",
}


def load_playback_code(path):
    """Load production playback definitions without starting the GUI or bootstrap."""
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    names = {"decode_any_audio", "decode_7zlaf", "_decode_v1", "list_audio_output_devices",
             "_pack_pcm_bitperfect", "AudioEngine"}
    constants = {"MAGIC_V1", "MAGIC_V2", "MAGIC_V3", "MAGIC_V4", "MAGIC_V5",
                 "HDR_V1_FMT", "HDR_V1_SIZE", "FLAG_DELTA"}
    nodes = [node for node in tree.body
             if (isinstance(node, (ast.FunctionDef, ast.ClassDef)) and node.name in names)
             or (isinstance(node, ast.Assign) and len(node.targets) == 1
                 and isinstance(node.targets[0], ast.Name) and node.targets[0].id in constants)]
    found = {node.name for node in nodes if isinstance(node, (ast.FunctionDef, ast.ClassDef))}
    found_constants = {node.targets[0].id for node in nodes if isinstance(node, ast.Assign)}
    if found != names or found_constants != constants:
        raise RuntimeError(f"Missing playback definitions in {path}: {sorted((names - found) | (constants - found_constants))}")
    optional = {"_output_device_info", "_stream_output_index"}
    nodes.extend(node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name in optional)
    module = ast.Module(body=nodes, type_ignores=[])
    namespace = {
        "np": np, "os": os, "re": re, "wave": wave, "threading": threading,
        "time": time, "struct": struct, "lzma": lzma, "_v_log": lambda *args: None,
        "_check_decode_cancelled": lambda: None,
        "extract_any_metadata_and_art": lambda path: ({}, b"", ""),
        "find_folder_cover_art": lambda path: (None, ""),
        "_PipeWireExclusiveGuard": FakeGuard,
    }
    exec(compile(ast.fix_missing_locations(module), str(path), "exec"), namespace)
    return namespace


class FakeGuard:
    def __init__(self):
        self.rate_locked = False
        self.suspended = []
        self.release_count = 0

    def suspend_for_alsa_card(self, card):
        self.suspended.append(card)

    def set_pipewire_force_rate(self, rate):
        return self.rate_locked

    def release_all(self):
        self.release_count += 1


class FakeStream:
    def __init__(self, backend, kind, kwargs):
        self.backend = backend
        self.kind = kind
        self.kwargs = kwargs
        self.started = False
        self.closed = False
        self.writes = []
        self.samplerate = kwargs.get("samplerate")
        self.channels = kwargs.get("channels")
        self.dtype = kwargs.get("dtype")
        self.latency = kwargs.get("latency", 0.1)
        self.device = kwargs.get("device", backend.default.device[1])

    def start(self):
        self.started = True

    def write(self, data):
        self.writes.append(data.copy() if isinstance(data, np.ndarray) else bytes(data))
        self.backend.written.set()
        time.sleep(0.001)
        return False

    def stop(self):
        pass

    def close(self):
        self.closed = True


class FakeBackend:
    def __init__(self):
        self.hostapis = [{"name": "Fake"}]
        self.devices = []
        self.default = types.SimpleNamespace(device=(-1, 0))
        self.streams = []
        self.raw_error = None
        self.shared_error = None
        self.written = threading.Event()

    def query_hostapis(self, index=None):
        return self.hostapis if index is None else self.hostapis[index]

    def query_devices(self, index=None):
        if index is None:
            return self.devices
        if 0 <= index < len(self.devices):
            return self.devices[index]
        return {"name": f"Device {index}", "hostapi": 0, "max_output_channels": 2}

    def WasapiSettings(self, exclusive, **kwargs):
        return types.SimpleNamespace(exclusive=exclusive, **kwargs)

    def RawOutputStream(self, **kwargs):
        if self.raw_error:
            raise self.raw_error
        stream = FakeStream(self, "raw", kwargs)
        self.streams.append(stream)
        return stream

    def OutputStream(self, **kwargs):
        if self.shared_error:
            raise self.shared_error
        stream = FakeStream(self, "shared", kwargs)
        self.streams.append(stream)
        return stream


class PlaybackCases:
    @classmethod
    def setUpClass(cls):
        cls.code = load_playback_code(SOURCES[cls.platform])

    def setUp(self):
        self.backend = FakeBackend()
        self.code["sd"] = self.backend
        self.code["PulseOutputStream"] = self.backend.OutputStream
        engine_class = self.code["AudioEngine"]

        class ManualEngine(engine_class):
            def _writer_loop(self):
                pass

        self.engine = ManualEngine()
        self.addCleanup(self.engine.close_stream)

    def load_pcm(self, samples, width=2, channels=1, rate=1000):
        meta = {"sample_rate": rate, "channels": channels, "sample_width": width}
        self.engine.load(meta, samples)
        return meta

    def test_wav_decoder_preserves_pcm_and_metadata(self):
        samples = {
            1: bytes([0, 128, 255, 64]),
            2: struct.pack("<4h", -32768, 0, 32767, 123),
            3: bytes.fromhex("000080 000000 ffff7f 341200"),
            4: struct.pack("<4i", -2147483648, 0, 2147483647, 123),
        }
        with tempfile.TemporaryDirectory() as directory:
            for width, pcm in samples.items():
                with self.subTest(width=width):
                    path = os.path.join(directory, f"{width}.wav")
                    with wave.open(path, "wb") as wf:
                        wf.setnchannels(2)
                        wf.setsampwidth(width)
                        wf.setframerate(48000)
                        wf.writeframes(pcm)
                    meta, decoded = self.code["decode_any_audio"](path)
                    self.assertEqual(decoded, pcm)
                    self.assertEqual((meta["channels"], meta["sample_width"], meta["sample_rate"], meta["num_frames"]),
                                     (2, width, 48000, 2))
                    self.assertEqual(meta["pcm_uncompressed_bytes"], len(pcm))

    def test_legacy_7zlaf_decodes_and_renders_exact_pcm(self):
        pcm = struct.pack("<4h", -32768, -1, 0, 32767)
        fixture = b"7ZLAF\x01" + struct.pack("<HHIQB", 1, 2, 44100, 4, 0) + lzma.compress(pcm)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "fixture.7zlaf"
            path.write_bytes(fixture)
            meta, decoded = self.code["decode_any_audio"](str(path))
        self.assertEqual((meta["version"], meta["sample_rate"], meta["num_frames"]), (1, 44100, 4))
        self.assertEqual(decoded, pcm)
        self.engine.load(meta, decoded)
        self.engine.stream_ch = 1
        self.engine.stream_dtype = "int16"
        self.engine.playing = True
        self.assertEqual(self.engine._render_raw_bitperfect_block(4), pcm)

    def test_invalid_7zlaf_header_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "invalid.7zlaf"
            path.write_bytes(b"not a 7ZLAF file")
            with self.assertRaisesRegex(ValueError, "unrecognized .7ZLAF header"):
                self.code["decode_any_audio"](str(path))

    def test_device_enumeration_filters_inputs_and_classifies_backends(self):
        self.backend.hostapis = [{"name": "ALSA"}, {"name": "Windows WASAPI"}, {"name": "PulseAudio"}]
        self.backend.devices = [
            {"name": "Input", "hostapi": 0, "max_output_channels": 0},
            {"name": "DAC (hw:2,1)", "hostapi": 0, "max_output_channels": 2},
            {"name": "Speakers", "hostapi": 1, "max_output_channels": 2},
            {"name": "Headphones (hw:3,0)", "hostapi": 2, "max_output_channels": 2},
        ]
        devices = self.code["list_audio_output_devices"]()
        self.assertEqual([device["index"] for device in devices], [None, 1, 2, 3])
        self.assertEqual(devices[1]["hw_id"], "hw:2,1")
        self.assertTrue(devices[1]["is_alsa_hw"])
        self.assertTrue(devices[2]["is_wasapi"])
        self.assertFalse(devices[3]["is_alsa_hw"])

    def test_shared_stream_and_selected_device(self):
        self.engine._open_stream_internal(48000, 2, 2, 256, False, {"index": 7, "hw_id": "DAC"})
        stream = self.backend.streams[0]
        self.assertEqual((stream.kind, stream.kwargs["device"], stream.kwargs["dtype"]), ("shared", 7, "float32"))
        self.assertTrue(stream.started)
        self.assertFalse(self.engine.output_is_bitperfect)
        self.assertEqual(self.engine.stream_dev_idx, 7)

    def test_exclusive_opens_raw_integer_stream(self):
        if self.platform == "Windows":
            selected = {"index": 4, "is_wasapi": True, "hw_id": "DAC"}
        else:
            selected = {"index": 4, "is_alsa_hw": True, "hw_id": "hw:2,1", "card_idx": 2}
        self.engine._open_stream_internal(44100, 2, 2, 256, True, selected)
        stream = self.backend.streams[0]
        self.assertEqual((stream.kind, stream.kwargs["device"], stream.kwargs["dtype"]), ("raw", 4, "int16"))
        self.assertTrue(self.engine.output_is_bitperfect)
        if self.platform == "Windows":
            self.assertTrue(stream.kwargs["extra_settings"].exclusive)
        else:
            self.assertEqual(self.engine._pw_guard.suspended, [2])

    def test_exclusive_failure_never_falls_back_to_shared(self):
        self.backend.raw_error = RuntimeError("device busy")
        selected = ({"index": 4, "is_wasapi": True, "hw_id": "DAC"} if self.platform == "Windows" else
                    {"index": 4, "is_alsa_hw": True, "hw_id": "hw:2,1", "card_idx": 2})
        with self.assertRaisesRegex(RuntimeError, "device busy"):
            self.engine._open_stream_internal(44100, 2, 2, 256, True, selected)
        self.assertFalse(self.backend.streams)
        self.assertFalse(self.engine.output_is_bitperfect)

    def test_unknown_backend_rejected_for_exclusive(self):
        with self.assertRaisesRegex(RuntimeError, "requires"):
            self.engine._open_stream_internal(44100, 2, 2, 256, True, {"index": 5})
        self.assertFalse(self.backend.streams)
        self.assertFalse(self.engine.output_is_bitperfect)

    def test_stream_open_failure_is_not_reported_as_success(self):
        self.backend.shared_error = RuntimeError("output unavailable")
        with self.assertRaisesRegex(RuntimeError, "output unavailable"):
            self.engine._open_stream_internal(44100, 2, 2, 256, False, {"index": 5})
        self.assertIsNone(self.engine.stream)

    def test_raw_render_preserves_pcm_and_pads_end_with_silence(self):
        pcm = struct.pack("<4h", -32768, -1, 0, 32767)
        self.load_pcm(pcm)
        self.engine.stream_ch = 1
        self.engine.stream_dtype = "int16"
        self.engine.playing = True
        rendered = self.engine._render_raw_bitperfect_block(6)
        self.assertEqual(rendered, pcm + bytes(4))
        self.assertEqual(self.engine.position, 4)
        self.assertFalse(self.engine.playing)
        self.assertTrue(self.engine.consume_track_ended())
        self.assertFalse(self.engine.consume_track_ended())

    def test_integer_packing_promotes_without_losing_samples(self):
        pcm = struct.pack("<3h", -32768, -1, 32767)
        seg = np.frombuffer(pcm, dtype="<i2").reshape(-1, 1)
        pack = self.code["_pack_pcm_bitperfect"]
        self.assertEqual(pack(seg, 2, "int16"), pcm)
        self.assertEqual(pack(seg, 2, "int24"), bytes.fromhex("000080 00ffff 00ff7f"))
        self.assertEqual(pack(seg, 2, "int32"), struct.pack("<3i", -2147483648, -65536, 2147418112))

    def test_shared_render_normalizes_pcm_and_applies_volume(self):
        self.load_pcm(struct.pack("<4h", -32768, 0, 16384, 32767))
        self.engine.playing = True
        self.engine.fade_len = 0
        self.engine.volume = 0.5
        actual = self.engine._render_block(4)[:, 0]
        np.testing.assert_allclose(actual, [-0.5, 0.0, 0.25, 32767 / 65536], atol=1e-7)
        self.assertEqual(self.engine.position, 4)

    def test_shared_render_handles_unsigned_8_and_signed_24_bit_pcm(self):
        cases = [(1, bytes([0, 128, 255]), [-1.0, 0.0, 127 / 128]),
                 (3, bytes.fromhex("000080 000000 ffff7f"), [-1.0, 0.0, 8388607 / 8388608])]
        for width, pcm, expected in cases:
            with self.subTest(width=width):
                self.load_pcm(pcm, width=width)
                self.engine.playing = True
                self.engine.fade_len = 0
                self.engine.volume = 1.0
                np.testing.assert_allclose(self.engine._render_block(3)[:, 0], expected, atol=1e-7)

    def test_seek_loop_mute_pause_and_stop(self):
        pcm = struct.pack("<3h", 100, 200, 300)
        self.load_pcm(pcm, rate=10)
        self.engine.stream_ch = 1
        self.engine.stream_dtype = "int16"
        self.engine.set_loop_track(True)
        self.engine.seek(0.2)
        self.assertEqual(self.engine.position, 2)
        self.assertTrue(self.engine.play_pause())
        self.assertEqual(self.engine._render_raw_bitperfect_block(4), struct.pack("<4h", 300, 100, 200, 300))
        self.engine.set_muted(True)
        self.assertEqual(self.engine._render_raw_bitperfect_block(2), bytes(4))
        self.assertFalse(self.engine.play_pause())
        self.assertEqual(self.engine._render_raw_bitperfect_block(2), bytes(4))
        self.engine.stop()
        self.assertEqual(self.engine.position, 0)
        self.assertFalse(self.engine.playing)

    def test_writer_thread_sends_generated_audio_to_fake_backend(self):
        engine = self.code["AudioEngine"]()
        self.addCleanup(engine.close_stream)
        engine.BLOCKSIZE = 16
        engine.load({"sample_rate": 1000, "channels": 1, "sample_width": 2},
                    struct.pack("<128h", *([16384] * 128)), autoplay=True)
        self.assertTrue(self.backend.written.wait(3), "writer did not send data")
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            if any(np.any(block) for stream in self.backend.streams for block in stream.writes):
                break
            time.sleep(0.005)
        else:
            self.fail("writer never sent non-silent audio")
        engine.close_stream()
        self.assertFalse(engine._writer_thread.is_alive())
        self.assertTrue(self.backend.streams[0].closed)


class WindowsPlaybackTests(PlaybackCases, unittest.TestCase):
    platform = "Windows"


class LinuxPlaybackTests(PlaybackCases, unittest.TestCase):
    platform = "Linux"


if __name__ == "__main__":
    unittest.main()
