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
