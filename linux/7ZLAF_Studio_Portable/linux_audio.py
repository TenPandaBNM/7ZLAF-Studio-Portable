"""Blocking PulseAudio output for PipeWire/Pulse desktops and Flatpak sandboxes."""

import ctypes


class SampleSpec(ctypes.Structure):
    _fields_ = [("format", ctypes.c_int), ("rate", ctypes.c_uint32), ("channels", ctypes.c_uint8)]


class BufferAttr(ctypes.Structure):
    _fields_ = [(name, ctypes.c_uint32) for name in ("maxlength", "tlength", "prebuf", "minreq", "fragsize")]


class PulseOutputStream:
    def __init__(self, *, samplerate, channels, blocksize=1024, dtype="float32"):
        if dtype != "float32" or not 1 <= channels <= 32 or not 1 <= samplerate <= 384000:
            raise ValueError("Invalid PulseAudio output format.")
        self.samplerate = samplerate
        self.channels = channels
        self._stream = None
        self._lib = ctypes.CDLL("libpulse-simple.so.0")
        self._pulse = ctypes.CDLL("libpulse.so.0")
        self._lib.pa_simple_new.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p,
                                           ctypes.c_char_p, ctypes.POINTER(SampleSpec), ctypes.c_void_p,
                                           ctypes.POINTER(BufferAttr), ctypes.POINTER(ctypes.c_int)]
        self._lib.pa_simple_new.restype = ctypes.c_void_p
        self._lib.pa_simple_write.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_int)]
        self._lib.pa_simple_write.restype = ctypes.c_int
        self._lib.pa_simple_flush.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_int)]
        self._lib.pa_simple_flush.restype = ctypes.c_int
        self._lib.pa_simple_free.argtypes = [ctypes.c_void_p]
        self._lib.pa_simple_free.restype = None
        self._pulse.pa_strerror.argtypes = [ctypes.c_int]
        self._pulse.pa_strerror.restype = ctypes.c_char_p
        spec = SampleSpec(5, samplerate, channels)  # PA_SAMPLE_FLOAT32LE
        frame_bytes = channels * 4
        default = 0xffffffff
        attr = BufferAttr(default, max(blocksize * 2, samplerate // 20) * frame_bytes,
                          default, blocksize * frame_bytes, default)
        error = ctypes.c_int()
        self._stream = self._lib.pa_simple_new(None, b"7ZLAF Studio", 1, None, b"Music playback",
                                               ctypes.byref(spec), None, ctypes.byref(attr), ctypes.byref(error))
        if not self._stream:
            raise RuntimeError(f"PulseAudio connection failed: {self._error(error)}")

    def _error(self, error):
        return self._pulse.pa_strerror(error.value).decode("utf-8", errors="replace")

    def start(self):
        if not self._stream:
            raise RuntimeError("PulseAudio stream is closed.")

    def write(self, samples):
        if not self._stream:
            raise RuntimeError("PulseAudio stream is closed.")
        payload = samples.astype("<f4", copy=False).tobytes()
        if len(payload) % (self.channels * 4):
            raise ValueError("Incomplete PulseAudio frame.")
        error = ctypes.c_int()
        if self._lib.pa_simple_write(self._stream, payload, len(payload), ctypes.byref(error)) < 0:
            raise RuntimeError(f"PulseAudio write failed: {self._error(error)}")
        return False

    def stop(self):
        if self._stream:
            error = ctypes.c_int()
            if self._lib.pa_simple_flush(self._stream, ctypes.byref(error)) < 0:
                raise RuntimeError(f"PulseAudio flush failed: {self._error(error)}")

    def close(self):
        if self._stream:
            self._lib.pa_simple_free(self._stream)
            self._stream = None


def list_alsa_hardware_outputs(proc_root="/proc/asound"):
    """Read kernel playback endpoints even when PipeWire owns them at discovery time."""
    from pathlib import Path
    import re

    root = Path(proc_root)
    pcm_file = root / "pcm"
    if not pcm_file.exists():
        return []
    devices = []
    for line in pcm_file.read_text(encoding="utf-8").splitlines():
        match = re.match(r"(\d+)-(\d+):\s*(.*?)\s*:\s*.*\bplayback\s+([1-9]\d*)", line)
        if not match:
            continue
        card, device = int(match[1]), int(match[2])
        identity_file = root / f"card{card}" / "id"
        card_id = identity_file.read_text(encoding="utf-8").strip() if identity_file.exists() else str(card)
        if not re.fullmatch(r"[A-Za-z0-9_-]+", card_id):
            raise RuntimeError(f"Invalid ALSA card identity for card {card}.")
        hw_id = f"hw:CARD={card_id},DEV={device}"
        devices.append({"label": f"[ALSA HW] {card_id}: {match[3]} ({hw_id})",
                        "index": None, "hw_id": hw_id, "card_idx": card,
                        "pcm_device": device, "direct_alsa": True,
                        "is_alsa_hw": True, "is_wasapi": False, "hostapi": "ALSA"})
    return devices


class AlsaRawOutputStream:
    """Exact-format blocking libasound hardware output, independent of PortAudio probing."""

    def __init__(self, *, device, samplerate, channels, dtype, blocksize=1024, latency=0.05,
                 clip_off=True, dither_off=True):
        import re

        if not re.fullmatch(r"hw:(?:\d+,\d+|CARD=[A-Za-z0-9_-]+,DEV=\d+)", str(device)):
            raise ValueError("Direct ALSA requires an explicit hw device, never plug/default/dmix.")
        formats = {"int16": ("S16_LE", 2), "int24": ("S24_3LE", 3), "int32": ("S32_LE", 4)}
        if dtype not in formats or not 1 <= channels <= 32 or not 1 <= samplerate <= 768000:
            raise ValueError("Invalid direct ALSA PCM format.")
        self.device, self.samplerate, self.channels = device, samplerate, channels
        self._frame_bytes = channels * formats[dtype][1]
        self._pcm = ctypes.c_void_p()
        self._lib = ctypes.CDLL("libasound.so.2")
        pointer = ctypes.c_void_p
        signatures = {
            "snd_pcm_open": ([ctypes.POINTER(pointer), ctypes.c_char_p, ctypes.c_int, ctypes.c_int], ctypes.c_int),
            "snd_pcm_close": ([pointer], ctypes.c_int),
            "snd_pcm_drop": ([pointer], ctypes.c_int),
            "snd_pcm_prepare": ([pointer], ctypes.c_int),
            "snd_pcm_format_value": ([ctypes.c_char_p], ctypes.c_int),
            "snd_pcm_set_params": ([pointer, ctypes.c_int, ctypes.c_int, ctypes.c_uint, ctypes.c_uint,
                                    ctypes.c_int, ctypes.c_uint], ctypes.c_int),
            "snd_pcm_hw_params_malloc": ([ctypes.POINTER(pointer)], ctypes.c_int),
            "snd_pcm_hw_params_free": ([pointer], None),
            "snd_pcm_hw_params_current": ([pointer, pointer], ctypes.c_int),
            "snd_pcm_hw_params_get_rate": ([pointer, ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
            "snd_pcm_hw_params_get_channels": ([pointer, ctypes.POINTER(ctypes.c_uint)], ctypes.c_int),
            "snd_pcm_hw_params_get_format": ([pointer, ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
            "snd_pcm_writei": ([pointer, pointer, ctypes.c_ulong], ctypes.c_long),
            "snd_strerror": ([ctypes.c_int], ctypes.c_char_p),
        }
        for name, (args, result) in signatures.items():
            fn = getattr(self._lib, name)
            fn.argtypes, fn.restype = args, result
        try:
            self._check(self._lib.snd_pcm_open(ctypes.byref(self._pcm), device.encode("ascii"), 0, 0), "open")
            fmt = self._lib.snd_pcm_format_value(formats[dtype][0].encode("ascii"))
            if fmt < 0:
                raise RuntimeError(f"ALSA does not recognize {dtype}.")
            # RW_INTERLEAVED and soft_resample=0: no ALSA conversion plugins or resampling.
            self._check(self._lib.snd_pcm_set_params(self._pcm, fmt, 3, channels, samplerate, 0,
                                                   max(20000, int(latency * 1000000))), "set exact format")
            params = pointer()
            self._check(self._lib.snd_pcm_hw_params_malloc(ctypes.byref(params)), "allocate hardware parameters")
            try:
                rate, actual_channels, actual_format, direction = ctypes.c_uint(), ctypes.c_uint(), ctypes.c_int(), ctypes.c_int()
                self._check(self._lib.snd_pcm_hw_params_current(self._pcm, params), "read hardware parameters")
                self._check(self._lib.snd_pcm_hw_params_get_rate(params, ctypes.byref(rate), ctypes.byref(direction)), "read rate")
                self._check(self._lib.snd_pcm_hw_params_get_channels(params, ctypes.byref(actual_channels)), "read channels")
                self._check(self._lib.snd_pcm_hw_params_get_format(params, ctypes.byref(actual_format)), "read format")
                if (rate.value, actual_channels.value, actual_format.value) != (samplerate, channels, fmt):
                    raise RuntimeError(f"ALSA hardware format mismatch: requested {samplerate} Hz/{channels} ch/{dtype}, "
                                       f"opened {rate.value} Hz/{actual_channels.value} ch/format {actual_format.value}.")
            finally:
                self._lib.snd_pcm_hw_params_free(params)
        except Exception:
            self.close()
            raise

    def _check(self, result, operation):
        if result < 0:
            detail = self._lib.snd_strerror(result).decode("utf-8", errors="replace")
            raise RuntimeError(f"Direct ALSA {self.device} {operation} failed: {detail}. "
                               "Check the selected DAC, its supported source rate and desktop audio ownership; no shared fallback is used.")
        return result

    def start(self):
        if not self._pcm:
            raise RuntimeError("Direct ALSA stream is closed.")
        self._check(self._lib.snd_pcm_prepare(self._pcm), "prepare")

    def write(self, payload):
        if not self._pcm:
            raise RuntimeError("Direct ALSA stream is closed.")
        if len(payload) % self._frame_bytes:
            raise ValueError("Incomplete direct ALSA PCM frame.")
        buffer = ctypes.create_string_buffer(payload)
        frames = len(payload) // self._frame_bytes
        written = 0
        while written < frames:
            count = self._check(self._lib.snd_pcm_writei(self._pcm,
                                ctypes.byref(buffer, written * self._frame_bytes), frames - written), "write")
            if count == 0:
                raise RuntimeError("Direct ALSA write made no progress; playback stopped.")
            written += count
        return False

    def stop(self):
        if self._pcm:
            self._check(self._lib.snd_pcm_drop(self._pcm), "stop")

    def close(self):
        if self._pcm:
            pcm, self._pcm = self._pcm, ctypes.c_void_p()
            self._check(self._lib.snd_pcm_close(pcm), "close")
