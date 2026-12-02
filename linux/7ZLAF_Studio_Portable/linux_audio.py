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
        import errno
        import math
        import re

        if not re.fullmatch(r"hw:(?:\d+,\d+|CARD=[A-Za-z0-9_-]+,DEV=\d+)", str(device)):
            raise ValueError("Direct ALSA requires an explicit hw device, never plug/default/dmix.")
        formats = {"int16": ("S16_LE", 2), "int24": ("S24_3LE", 3),
                   "int24_32": ("S24_LE", 4), "int32": ("S32_LE", 4)}
        valid_ints = all(isinstance(v, int) and not isinstance(v, bool) for v in (samplerate, channels, blocksize))
        valid_latency = isinstance(latency, (int, float)) and not isinstance(latency, bool) and math.isfinite(latency) and latency > 0
        if dtype not in formats or not valid_ints or not valid_latency or not 1 <= channels <= 32 or not 1 <= samplerate <= 768000 or blocksize < 1:
            raise ValueError("Invalid direct ALSA PCM format.")
        self.device, self.samplerate, self.channels = str(device), samplerate, channels
        self.format_name = formats[dtype][0]
        self._frame_bytes = channels * formats[dtype][1]
        self._eintr = -errno.EINTR
        self._pcm = ctypes.c_void_p()
        self._lib = ctypes.CDLL("libasound.so.2")
        pointer = ctypes.c_void_p
        signatures = {
            "snd_pcm_open": ([ctypes.POINTER(pointer), ctypes.c_char_p, ctypes.c_int, ctypes.c_int], ctypes.c_int),
            "snd_pcm_close": ([pointer], ctypes.c_int),
            "snd_pcm_drop": ([pointer], ctypes.c_int),
            "snd_pcm_prepare": ([pointer], ctypes.c_int),
            "snd_pcm_format_value": ([ctypes.c_char_p], ctypes.c_int),
            "snd_pcm_hw_params_malloc": ([ctypes.POINTER(pointer)], ctypes.c_int),
            "snd_pcm_hw_params_free": ([pointer], None),
            "snd_pcm_hw_params_any": ([pointer, pointer], ctypes.c_int),
            "snd_pcm_hw_params_set_rate_resample": ([pointer, pointer, ctypes.c_uint], ctypes.c_int),
            "snd_pcm_hw_params_set_access": ([pointer, pointer, ctypes.c_int], ctypes.c_int),
            "snd_pcm_hw_params_set_format": ([pointer, pointer, ctypes.c_int], ctypes.c_int),
            "snd_pcm_hw_params_set_channels": ([pointer, pointer, ctypes.c_uint], ctypes.c_int),
            "snd_pcm_hw_params_set_rate": ([pointer, pointer, ctypes.c_uint, ctypes.c_int], ctypes.c_int),
            "snd_pcm_hw_params_set_period_size_near": ([pointer, pointer, ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
            "snd_pcm_hw_params_set_buffer_size_near": ([pointer, pointer, ctypes.POINTER(ctypes.c_ulong)], ctypes.c_int),
            "snd_pcm_hw_params": ([pointer, pointer], ctypes.c_int),
            "snd_pcm_hw_params_current": ([pointer, pointer], ctypes.c_int),
            "snd_pcm_hw_params_get_rate": ([pointer, ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
            "snd_pcm_hw_params_get_channels": ([pointer, ctypes.POINTER(ctypes.c_uint)], ctypes.c_int),
            "snd_pcm_hw_params_get_format": ([pointer, ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
            "snd_pcm_writei": ([pointer, pointer, ctypes.c_ulong], ctypes.c_long),
            "snd_strerror": ([ctypes.c_int], ctypes.c_char_p),
        }
        optional_signatures = {
            "snd_pcm_hw_params_test_format": ([pointer, pointer, ctypes.c_int], ctypes.c_int),
            "snd_pcm_hw_params_get_channels_min": ([pointer, ctypes.POINTER(ctypes.c_uint)], ctypes.c_int),
            "snd_pcm_hw_params_get_channels_max": ([pointer, ctypes.POINTER(ctypes.c_uint)], ctypes.c_int),
            "snd_pcm_hw_params_get_rate_min": ([pointer, ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
            "snd_pcm_hw_params_get_rate_max": ([pointer, ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_int)], ctypes.c_int),
        }
        for name, (args, result) in signatures.items():
            fn = getattr(self._lib, name)
            fn.argtypes, fn.restype = args, result
        for name, (args, result) in optional_signatures.items():
            fn = getattr(self._lib, name, None)
            if fn is not None:
                fn.argtypes, fn.restype = args, result
        try:
            open_rc = self._lib.snd_pcm_open(ctypes.byref(self._pcm), self.device.encode("ascii"), 0, 0)
            if open_rc < 0:
                self._pcm = ctypes.c_void_p()
                self._check(open_rc, "open")
            fmt = self._lib.snd_pcm_format_value(formats[dtype][0].encode("ascii"))
            if fmt < 0:
                raise RuntimeError(f"ALSA does not recognize {dtype}.")
            params = pointer()
            self._check(self._lib.snd_pcm_hw_params_malloc(ctypes.byref(params)), "allocate hardware parameters")
            try:
                def apply_exact_constraints():
                    self._check(self._lib.snd_pcm_hw_params_any(self._pcm, params), "initialize hardware constraints")
                    self._check(self._lib.snd_pcm_hw_params_set_rate_resample(self._pcm, params, 0), "disable resampling")
                    self._check(self._lib.snd_pcm_hw_params_set_access(self._pcm, params, 3), "set interleaved access")
                    rc_fmt = self._lib.snd_pcm_hw_params_set_format(self._pcm, params, fmt)
                    if rc_fmt < 0:
                        self._check(rc_fmt, "set integer sample format", self._probe_supported_formats(params, formats))
                    rc_ch = self._lib.snd_pcm_hw_params_set_channels(self._pcm, params, channels)
                    if rc_ch < 0:
                        self._check(rc_ch, "set exact channel count", self._probe_channel_bounds(params, fmt))
                    rc_rate = self._lib.snd_pcm_hw_params_set_rate(self._pcm, params, samplerate, 0)
                    if rc_rate < 0:
                        self._check(rc_rate, "set exact source rate", self._probe_rate_bounds(params, fmt, channels))

                apply_exact_constraints()
                # Only buffering may adapt to hardware limits; never rate, channels or sample precision.
                min_buffer_frames = int(samplerate * max(0.02, float(latency)))
                period, period_direction = ctypes.c_ulong(blocksize), ctypes.c_int()
                rc = self._lib.snd_pcm_hw_params_set_period_size_near(
                    self._pcm, params, ctypes.byref(period), ctypes.byref(period_direction))
                stage = "set hardware period size"
                if rc >= 0:
                    buffer_size = ctypes.c_ulong(max(period.value * 3, min_buffer_frames))
                    rc = self._lib.snd_pcm_hw_params_set_buffer_size_near(
                        self._pcm, params, ctypes.byref(buffer_size))
                    stage = "set hardware buffer size"
                if rc >= 0:
                    rc = self._lib.snd_pcm_hw_params(self._pcm, params)
                    stage = "apply hardware parameters"
                if rc < 0 and stage != "set hardware period size":
                    # Retry buffer-first when locking period first over-constrains aligned DMA buffers.
                    apply_exact_constraints()
                    buffer_size = ctypes.c_ulong(max(blocksize * 3, min_buffer_frames))
                    if self._lib.snd_pcm_hw_params_set_buffer_size_near(self._pcm, params, ctypes.byref(buffer_size)) >= 0:
                        period = ctypes.c_ulong(min(blocksize, max(1, buffer_size.value // 2)))
                        period_direction = ctypes.c_int()
                        if self._lib.snd_pcm_hw_params_set_period_size_near(
                                self._pcm, params, ctypes.byref(period), ctypes.byref(period_direction)) >= 0:
                            if self._lib.snd_pcm_hw_params(self._pcm, params) >= 0:
                                rc = 0
                self._check(rc, stage)
                rate, actual_channels, actual_format, direction = ctypes.c_uint(), ctypes.c_uint(), ctypes.c_int(), ctypes.c_int()
                self._check(self._lib.snd_pcm_hw_params_current(self._pcm, params), "read hardware parameters")
                self._check(self._lib.snd_pcm_hw_params_get_rate(params, ctypes.byref(rate), ctypes.byref(direction)), "read rate")
                self._check(self._lib.snd_pcm_hw_params_get_channels(params, ctypes.byref(actual_channels)), "read channels")
                self._check(self._lib.snd_pcm_hw_params_get_format(params, ctypes.byref(actual_format)), "read format")
                if (rate.value, actual_channels.value, actual_format.value, direction.value) != (samplerate, channels, fmt, 0):
                    raise RuntimeError(f"ALSA hardware format mismatch: requested {samplerate} Hz/{channels} ch/{self.format_name}, "
                                       f"opened {rate.value} Hz/{actual_channels.value} ch/format {actual_format.value} (rate direction {direction.value}).")
            finally:
                if params:
                    self._lib.snd_pcm_hw_params_free(params)
        except Exception as error:
            try:
                self.close()
            except Exception as cleanup_error:
                raise RuntimeError(f"{error} ALSA cleanup also failed: {cleanup_error}") from error
            raise

    def _probe_supported_formats(self, params, formats):
        test_fn = getattr(self._lib, "snd_pcm_hw_params_test_format", None)
        if test_fn is None:
            return ""
        if (self._lib.snd_pcm_hw_params_any(self._pcm, params) < 0
                or self._lib.snd_pcm_hw_params_set_rate_resample(self._pcm, params, 0) < 0
                or self._lib.snd_pcm_hw_params_set_access(self._pcm, params, 3) < 0):
            return ""
        accepted, checked = [], 0
        for name, _ in formats.values():
            code = self._lib.snd_pcm_format_value(name.encode("ascii"))
            if type(code) is int and code >= 0:
                res = test_fn(self._pcm, params, code)
                if type(res) is int:
                    checked += 1
                    if res == 0:
                        accepted.append(name)
        if not checked:
            return ""
        return f"hardware integer formats: {', '.join(accepted) if accepted else 'none of S16_LE/S24_3LE/S24_LE/S32_LE'}"

    def _probe_channel_bounds(self, params, fmt):
        min_fn = getattr(self._lib, "snd_pcm_hw_params_get_channels_min", None)
        max_fn = getattr(self._lib, "snd_pcm_hw_params_get_channels_max", None)
        if min_fn is None or max_fn is None:
            return ""
        if (self._lib.snd_pcm_hw_params_any(self._pcm, params) < 0
                or self._lib.snd_pcm_hw_params_set_rate_resample(self._pcm, params, 0) < 0
                or self._lib.snd_pcm_hw_params_set_access(self._pcm, params, 3) < 0
                or self._lib.snd_pcm_hw_params_set_format(self._pcm, params, fmt) < 0):
            return ""
        cmin, cmax = ctypes.c_uint(), ctypes.c_uint()
        rc_min, rc_max = min_fn(params, ctypes.byref(cmin)), max_fn(params, ctypes.byref(cmax))
        if type(rc_min) is int and type(rc_max) is int and rc_min == 0 and rc_max == 0 and cmin.value > 0 and cmax.value >= cmin.value:
            return f"hardware channels: {cmin.value}" if cmin.value == cmax.value else f"hardware channels: {cmin.value}-{cmax.value}"
        return ""

    def _probe_rate_bounds(self, params, fmt, channels):
        min_fn = getattr(self._lib, "snd_pcm_hw_params_get_rate_min", None)
        max_fn = getattr(self._lib, "snd_pcm_hw_params_get_rate_max", None)
        if min_fn is None or max_fn is None:
            return ""
        if (self._lib.snd_pcm_hw_params_any(self._pcm, params) < 0
                or self._lib.snd_pcm_hw_params_set_rate_resample(self._pcm, params, 0) < 0
                or self._lib.snd_pcm_hw_params_set_access(self._pcm, params, 3) < 0
                or self._lib.snd_pcm_hw_params_set_format(self._pcm, params, fmt) < 0
                or self._lib.snd_pcm_hw_params_set_channels(self._pcm, params, channels) < 0):
            return ""
        rmin, rmax, dmin, dmax = ctypes.c_uint(), ctypes.c_uint(), ctypes.c_int(), ctypes.c_int()
        rc_min = min_fn(params, ctypes.byref(rmin), ctypes.byref(dmin))
        rc_max = max_fn(params, ctypes.byref(rmax), ctypes.byref(dmax))
        if type(rc_min) is int and type(rc_max) is int and rc_min == 0 and rc_max == 0 and rmin.value > 0 and rmax.value >= rmin.value:
            return f"hardware rate range: {rmin.value} Hz" if rmin.value == rmax.value else f"hardware rate range: {rmin.value}-{rmax.value} Hz"
        return ""

    def _check(self, result, operation, capability_hint=""):
        if result < 0:
            detail = self._lib.snd_strerror(result).decode("utf-8", errors="replace")
            if operation == "set exact source rate":
                advice = "The selected hardware does not accept this exact source rate with the requested format/channels (or a duplex stream locks the card clock). Choose a compatible output, or explicitly disable Bit-perfect for shared playback."
            elif operation == "set integer sample format":
                advice = "The selected hardware does not accept this integer container with the current constraints."
            elif operation == "set exact channel count":
                advice = "The selected hardware does not accept this exact channel count without upmixing/downmixing."
            elif result == -16:
                advice = "The device is busy. Release it from desktop audio or other applications and retry."
            else:
                advice = "Check this hardware constraint and the selected output; the device may not support the requested combination."
            hint_suffix = f" [{capability_hint}]" if capability_hint else ""
            raise RuntimeError(f"Direct ALSA {self.device} [{self.samplerate} Hz, {self.channels} ch, {self.format_name}] "
                               f"{operation} failed: {detail} ({result}){hint_suffix}. {advice} "
                               "no shared fallback is used; resampling is disabled.")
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
        if not payload:
            return False
        raw = bytes(payload)
        buffer = ctypes.create_string_buffer(raw, len(raw))
        frames = len(raw) // self._frame_bytes
        written = 0
        eintr_retries = 0
        while written < frames:
            rc = self._lib.snd_pcm_writei(
                self._pcm, ctypes.byref(buffer, written * self._frame_bytes), frames - written)
            if rc == self._eintr and eintr_retries < 8:
                eintr_retries += 1
                continue
            count = self._check(rc, "write")
            if count == 0:
                raise RuntimeError("Direct ALSA write made no progress; playback stopped.")
            eintr_retries = 0
            written += count
        return False

    def stop(self):
        if self._pcm:
            self._check(self._lib.snd_pcm_drop(self._pcm), "stop")

    def close(self):
        if self._pcm:
            pcm, self._pcm = self._pcm, ctypes.c_void_p()
            self._check(self._lib.snd_pcm_close(pcm), "close")
