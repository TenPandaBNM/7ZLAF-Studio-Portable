"""Opt-in audible playback tests and PortAudio interaction tracing."""

import traceback


class TracedStream:
    def __init__(self, stream, record):
        self._stream = stream
        self._record = record

    def __getattr__(self, name):
        return getattr(self._stream, name)

    def start(self):
        self._record("  stream.start()")
        try:
            result = self._stream.start()
        except Exception as exc:
            self._record(f"  stream.start FAILED: {type(exc).__name__}: {exc}")
            raise
        self._record(f"  stream started: samplerate={self._stream.samplerate}, "
                     f"channels={self._stream.channels}, latency={self._stream.latency}, "
                     f"dtype={self._stream.dtype}")
        return result

    def write(self, data):
        try:
            result = self._stream.write(data)
        except Exception as exc:
            self._record(f"  stream.write FAILED: {type(exc).__name__}: {exc}")
            raise
        self._record(f"  stream.write: {len(data)} {'bytes' if isinstance(data, bytes) else 'frames'}, underflow={bool(result)}")
        return result

    def stop(self):
        self._record("  stream.stop()")
        try:
            return self._stream.stop()
        except Exception as exc:
            self._record(f"  stream.stop FAILED: {type(exc).__name__}: {exc}")
            raise

    def close(self):
        self._record("  stream.close()")
        try:
            return self._stream.close()
        except Exception as exc:
            self._record(f"  stream.close FAILED: {type(exc).__name__}: {exc}")
            raise


class TracedBackend:
    def __init__(self, backend, record):
        self.backend = backend
        self.record = record

    def __getattr__(self, name):
        return getattr(self.backend, name)

    def WasapiSettings(self, **kwargs):
        self.record(f"  WasapiSettings: {kwargs}")
        try:
            return self.backend.WasapiSettings(**kwargs)
        except Exception as exc:
            self.record(f"  WasapiSettings FAILED: {type(exc).__name__}: {exc}")
            raise

    def _open(self, kind, kwargs):
        self.record(f"  {kind} open request: {kwargs}")
        try:
            return TracedStream(getattr(self.backend, kind)(**kwargs), self.record)
        except Exception as exc:
            self.record(f"  {kind} open FAILED: {type(exc).__name__}: {exc}")
            raise

    def RawOutputStream(self, **kwargs):
        return self._open("RawOutputStream", kwargs)

    def OutputStream(self, **kwargs):
        return self._open("OutputStream", kwargs)


class TracedGuard:
    def __init__(self, guard, record):
        self.guard = guard
        self.record = record

    def __getattr__(self, name):
        return getattr(self.guard, name)

    def suspend_for_alsa_card(self, card):
        self.record(f"  suspend PipeWire sinks for ALSA card {card}")
        result = self.guard.suspend_for_alsa_card(card)
        self.record(f"  suspended sinks: {getattr(self.guard, 'suspended_sinks', 'unknown')}")
        return result

    def set_pipewire_force_rate(self, rate):
        self.record(f"  request PipeWire force-rate {rate}")
        result = self.guard.set_pipewire_force_rate(rate)
        self.record(f"  PipeWire force-rate accepted: {result}")
        return result

    def release_all(self):
        self.record(f"  release guard: sinks={getattr(self.guard, 'suspended_sinks', 'unknown')}, "
                    f"forced_rate={getattr(self.guard, 'forced_rate', 'unknown')}")
        return self.guard.release_all()


def list_devices(player):
    return player.list_audio_output_devices()


def run_hardware_test(player, path, device_index, record):
    backend = player.sd
    devices = list_devices(player)
    selected = next((device for device in devices if device.get("index") == device_index), None)
    if selected is None:
        raise ValueError(f"Output device index {device_index} is not available")
    record(f"HARDWARE: selected device: {selected}")
    record(f"HARDWARE: PortAudio version: {backend.get_portaudio_version()}")
    actual_index = device_index if device_index is not None else backend.default.device[1]
    record(f"HARDWARE: resolved initial output index: {actual_index}")
    record(f"HARDWARE: device properties: {dict(backend.query_devices(actual_index))}")
    meta, pcm = player.decode_any_audio(str(path))
    sr, channels, width, frames = (int(meta[key]) for key in ("sample_rate", "channels", "sample_width", "num_frames"))
    if sr <= 0 or channels <= 0 or width not in (1, 2, 3, 4) or frames <= 0 or len(pcm) != frames * channels * width:
        raise ValueError("Invalid decoded PCM for hardware playback")
    record(f"HARDWARE: source: {sr} Hz, {channels} channels, {width * 8}-bit, {frames} frames")
    record("HARDWARE: bit-perfect is the player's status only; DAC output is not independently measured")
    failures = 0

    class ManualEngine(player.AudioEngine):
        def _writer_loop(self):
            pass

    player.sd = TracedBackend(backend, record)
    try:
        for exclusive in (False, True):
            mode = "exclusive/bit-perfect requested" if exclusive else "shared/non-bit-perfect requested"
            record(f"HARDWARE MODE: {mode}")
            engine = ManualEngine()
            engine._pw_guard = TracedGuard(engine._pw_guard, record)
            try:
                engine.load(meta, pcm)
                engine._open_stream_internal(sr, channels, width, 2048, exclusive, selected)
                record(f"  player status: {engine.output_status_text}; bit-perfect={engine.output_is_bitperfect}")
                actual = getattr(engine.stream, "device", None)
                if isinstance(actual, (tuple, list)):
                    actual = actual[-1]
                record(f"  actual stream device index: {actual if actual is not None else 'unavailable (non-PortAudio route)'}")
                if actual is None and device_index is not None:
                    raise RuntimeError(f"Cannot verify selected output index {actual_index}")
                if actual is not None and actual != actual_index:
                    raise RuntimeError(f"Selected output index {actual_index} differs from actual stream output {actual}")
                engine.playing = True
                engine.volume = 0.25
                if exclusive and not engine.output_is_bitperfect:
                    failures += 1
                    record("  RESULT: exclusive/bit-perfect not established; shared fallback is not a pass")
                count = min(sr, frames)
                written = 0
                underflows = 0
                while written < count:
                    block = min(2048, count - written)
                    data = engine._render_raw_bitperfect_block(block) if engine.stream_is_raw else engine._render_block(block)
                    underflows += bool(engine.stream.write(data))
                    written += block
                record(f"  RESULT: wrote {written} frames ({written / sr:.3f}s), underflows={underflows}")
                if underflows:
                    failures += 1
                    record("  RESULT: FAIL due to output underflow")
            except Exception as exc:
                failures += 1
                record(f"  player status after failure: {engine.output_status_text}; bit-perfect={engine.output_is_bitperfect}")
                record(f"  RESULT: FAIL {type(exc).__name__}: {exc}")
                record(traceback.format_exc())
            finally:
                try:
                    engine._close_stream_internal(release_hw=True)
                    engine.close_stream()
                except Exception as exc:
                    failures += 1
                    record(f"  CLEANUP FAILED: {type(exc).__name__}: {exc}")
    finally:
        player.sd = backend
    return failures
