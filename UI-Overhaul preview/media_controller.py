"""Shared playback state for the main, mini and full-screen Qt views."""

import random
import sys

from PySide6.QtCore import QObject, QTimer, Qt, Signal

from media_services import (
    MediaWorker,
    classic_core,
    decode_track,
    normalize_optical_device,
    open_direct_cd_track,
    optical_drive_owner,
    output_device_key,
)


LOOP_MODES = ("off", "all", "one")


class MediaController(QObject):
    changed = Signal()
    loaded = Signal(object, object)
    status = Signal(str)
    error = Signal(str)
    spectrum = Signal(object, int)
    output_changed = Signal(str)

    def __init__(self, queue, parent=None, *, rng=None):
        super().__init__(parent)
        self.queue = queue
        self._rng = rng if rng is not None else random.Random()
        self.engine = None
        self.path = None
        self.pending_path = None
        self.meta = {}
        self.playback_state = "stopped"
        self.jobs = {}
        self.volume = 0.7
        self.eq_enabled = True
        self.eq_gains = [0.0] * 10
        self.closing = False
        self.exclusive = False
        self.output_hw_id = ""
        self.last_output_status = "Shared desktop output; not bit-perfect"
        self.loop_mode = "off"
        self.shuffle = False
        self._shuffle_order = []
        self.cd_use_c2 = False
        self.cd_dsp_bypass = True
        self.timer = QTimer(self)
        self.timer.setInterval(150)
        self.timer.timeout.connect(self.poll)
        self.timer.start()
        self.visual_timer = QTimer(self)
        self.visual_timer.setTimerType(Qt.TimerType.PreciseTimer)
        self.visual_timer.setInterval(33)
        self.visual_timer.timeout.connect(self.update_spectrum)
        self.visual_timer.start()

    def set_loop_mode(self, mode: str):
        normalized = str(mode or "off").strip().lower()
        if normalized not in LOOP_MODES:
            raise ValueError(f"Unsupported loop mode: {mode}")
        self.loop_mode = normalized
        if self.engine is not None and hasattr(self.engine, "set_loop_track"):
            self.engine.set_loop_track(normalized == "one")
        self.changed.emit()

    def cycle_loop_mode(self) -> str:
        nxt = LOOP_MODES[(LOOP_MODES.index(self.loop_mode) + 1) % len(LOOP_MODES)]
        self.set_loop_mode(nxt)
        return nxt

    def set_shuffle(self, enabled: bool):
        flag = bool(enabled)
        if self.shuffle == flag:
            return
        self.shuffle = flag
        if flag:
            anchor = self.path if self.path in self.queue.paths else None
            self._rebuild_shuffle_order(anchor_item=anchor)
        else:
            self._shuffle_order = []
        self.changed.emit()

    def toggle_shuffle(self) -> bool:
        self.set_shuffle(not self.shuffle)
        return self.shuffle

    def _rebuild_shuffle_order(self, *, anchor_item=None, avoid_first_item=None):
        items = list(self.queue.paths)
        if not items:
            self._shuffle_order = []
            return
        if anchor_item is not None and anchor_item in items:
            rest = [item for item in items if item != anchor_item]
            self._rng.shuffle(rest)
            self._shuffle_order = [anchor_item] + rest
            return
        order = list(items)
        self._rng.shuffle(order)
        if len(order) > 1 and avoid_first_item is not None and order[0] == avoid_first_item:
            order[0], order[1] = order[1], order[0]
        self._shuffle_order = order

    def _sync_shuffle_order(self):
        if not self.shuffle:
            self._shuffle_order = []
            return
        paths = list(self.queue.paths)
        if not paths:
            self._shuffle_order = []
            return
        kept = [item for item in self._shuffle_order if item in paths]
        existing = set(kept)
        added = [item for item in paths if item not in existing]
        if added:
            self._rng.shuffle(added)
            if not kept and self.path in added:
                added.remove(self.path)
                kept = [self.path] + added
            else:
                kept.extend(added)
        self._shuffle_order = kept

    def set_cd_playback_options(self, *, use_c2=None, dsp_bypass=None):
        if use_c2 is not None:
            self.cd_use_c2 = bool(use_c2)
        if dsp_bypass is not None:
            self.cd_dsp_bypass = bool(dsp_bypass)
            if self.engine is not None and getattr(self.path, "is_cd_track", False):
                if hasattr(self.engine, "set_dsp_bypass"):
                    self.engine.set_dsp_bypass(self.cd_dsp_bypass)
                    output, _ = self.engine.get_output_status()
                    if output != self.last_output_status:
                        self.last_output_status = output
                        self.output_changed.emit(output)
        self.changed.emit()

    def uses_cd_device(self, device=None) -> bool:
        target = normalize_optical_device(device) if device else None
        if self.pending_path is not None and getattr(self.pending_path, "is_cd_track", False):
            if target is None or normalize_optical_device(self.pending_path.device) == target:
                return True
        if self.path is not None and getattr(self.path, "is_cd_track", False) and self.playback_state in ("playing", "paused"):
            if target is None or normalize_optical_device(self.path.device) == target:
                return True
        if target and optical_drive_owner(target) == "direct CD playback":
            return True
        return False

    def release_cd_device(self, device=None):
        if self.uses_cd_device(device):
            self.stop()
            if self.path is not None and getattr(self.path, "is_cd_track", False):
                target = normalize_optical_device(device) if device else None
                if target is None or normalize_optical_device(self.path.device) == target:
                    self.path = None
                    self.meta = {}
                    self.changed.emit()

    def resolve_output(self):
        if not self.exclusive and not self.output_hw_id:
            return {"index": None, "hw_id": "", "is_alsa_hw": False, "is_wasapi": False}
        is_windows = sys.platform == "win32"
        kind = "is_wasapi" if is_windows else "is_alsa_hw"
        backend = "WASAPI" if is_windows else "ALSA"
        devices = classic_core().list_audio_output_devices()
        matches = [item for item in devices if (item.get("index") is not None or item.get("direct_alsa"))
                   and output_device_key(item) == self.output_hw_id
                   and (not self.exclusive or item.get(kind))]
        if len(matches) != 1:
            mode = f"Bit-perfect {backend}" if self.exclusive else "Shared output"
            raise RuntimeError(f"{mode} device '{self.output_hw_id}' is unavailable or ambiguous. Refresh Settings > Playback and select a unique output; no default/shared fallback is used.")
        return matches[0]

    def configure_output(self, exclusive, hw_id=""):
        if not (sys.platform.startswith("linux") or sys.platform == "win32"):
            raise RuntimeError("Output selection is currently available on Windows and Linux only.")
        self.exclusive, self.output_hw_id = bool(exclusive), str(hw_id)
        if self.engine is not None:
            self.engine.stop()
        self.playback_state = "stopped"
        self.path, self.meta = None, {}
        backend = "WASAPI" if sys.platform == "win32" else "ALSA"
        shared_route = "selected endpoint" if self.output_hw_id else "desktop default"
        self.last_output_status = f"Bit-perfect requested; select/play a track to open the {backend} DAC" if self.exclusive else f"Shared {shared_route}; not bit-perfect (OS mixer may resample)"
        self.output_changed.emit(self.last_output_status)
        self.changed.emit()

    def update_spectrum(self):
        if self.engine is not None and not self.closing:
            samples, sample_rate = self.engine.get_spectrum_window()
            self.spectrum.emit(samples, sample_rate)

    def run_job(self, name, operation, completed):
        if self.closing:
            self.status.emit("The player is shutting down; close the window when workers have stopped.")
            return False
        if name in self.jobs:
            self.status.emit(f"{name} is already running. Wait or cancel it first.")
            return False
        worker = MediaWorker(operation, self)
        self.jobs[name] = worker
        worker.progress.connect(self.status)
        worker.failed.connect(self.job_failed)
        worker.succeeded.connect(lambda result: self.job_succeeded(completed, result))
        worker.finished.connect(lambda: self.job_finished(name))
        worker.start()
        self.changed.emit()
        return True

    def _cleanup_abandoned_result(self, result):
        if isinstance(result, tuple) and len(result) >= 3 and result[0] == "cd_stream":
            src = result[2]
            if hasattr(src, "close"):
                src.close()

    def job_succeeded(self, completed, result):
        if self.closing:
            self._cleanup_abandoned_result(result)
            return
        try:
            completed(result)
        except Exception as error:
            self._cleanup_abandoned_result(result)
            self.job_failed(str(error) or type(error).__name__)

    def job_failed(self, message):
        self.status.emit(message)
        if not self.closing:
            self.error.emit(message)

    def job_finished(self, name):
        worker = self.jobs.pop(name)
        if name == "Decode":
            self.pending_path = None
        worker.deleteLater()
        self.changed.emit()

    def cancel_jobs(self):
        for worker in self.jobs.values():
            worker.cancel()
        if self.jobs:
            self.status.emit("Cancellation requested; waiting for the current codec/device operation to finish.")

    def play_index(self, index, *, _preserve_shuffle=False):
        if not 0 <= index < len(self.queue.paths):
            self.status.emit("Add or select an audio file first.")
            return
        if "Decode" in self.jobs:
            self.status.emit("Audio is still decoding. Wait or cancel it first.")
            return
        path = self.queue.paths[index]
        if self.engine is not None:
            self.engine.stop()
        self.path = None
        self.pending_path = path
        self.meta = {}
        self.playback_state = "stopped"
        if self.shuffle:
            if not _preserve_shuffle:
                self._rebuild_shuffle_order(anchor_item=path)
            elif path not in self._shuffle_order:
                self._sync_shuffle_order()
        self.changed.emit()

        def decoded(result):
            kind, meta, payload, device = result
            if path not in self.queue.paths or self.closing:
                if kind == "cd_stream" and hasattr(payload, "close"):
                    payload.close()
                self.status.emit("The decoded track was removed from the queue.")
                return
            if self.engine is None:
                self.engine = classic_core().AudioEngine()
                self.engine.set_volume(self.volume)
                self.engine.set_eq(self.eq_enabled, self.eq_gains)
            if hasattr(self.engine, "set_loop_track"):
                self.engine.set_loop_track(self.loop_mode == "one")
            if sys.platform.startswith("linux") or sys.platform == "win32":
                if self.engine.exclusive_mode != self.exclusive or self.engine.selected_device != device:
                    self.engine.set_output_config(self.exclusive, device)
            if kind == "cd_stream":
                self.engine.load_stream(meta, payload, autoplay=True, dsp_bypass=self.cd_dsp_bypass)
            else:
                self.engine.load(meta, payload, autoplay=True)
            output, _ = self.engine.get_output_status()
            if output != self.last_output_status:
                self.last_output_status = output
                self.output_changed.emit(output)
            self.path, self.meta = path, meta
            self.playback_state = "playing"
            self.loaded.emit(path, meta)
            self.status.emit(f"Playing {path.name}")
            self.changed.emit()

        def prepare(cancel, progress):
            device = self.resolve_output() if sys.platform.startswith("linux") or sys.platform == "win32" else None
            if getattr(path, "is_cd_track", False):
                meta, source = open_direct_cd_track(path, cancel, progress, use_c2=self.cd_use_c2)
                return "cd_stream", meta, source, device
            meta, pcm = decode_track(path, cancel, progress)
            return "pcm_buffer", meta, pcm, device

        self.run_job("Decode", prepare, decoded)

    def toggle_play(self):
        if self.closing:
            self.status.emit("The player is shutting down.")
            return
        if self.engine is not None and self.path is not None:
            if getattr(self.path, "is_cd_track", False) and self.playback_state == "stopped":
                if self.path in self.queue.paths:
                    self.play_index(self.queue.paths.index(self.path))
                    return
            self.playback_state = "playing" if self.engine.play_pause() else "paused"
            self.changed.emit()
        elif self.queue.paths:
            start_index = 0
            if self.shuffle:
                self._sync_shuffle_order()
                if not self._shuffle_order:
                    self._rebuild_shuffle_order()
                if self._shuffle_order:
                    start_index = self.queue.paths.index(self._shuffle_order[0])
            self.play_index(start_index, _preserve_shuffle=True)
        else:
            self.status.emit("Add audio files to the queue first.")

    def _resolve_next_index(self, offset: int, *, manual: bool):
        paths = self.queue.paths
        if not paths:
            return None
        step = 1 if offset >= 0 else -1
        allow_wrap = self.loop_mode == "all" or (manual and self.loop_mode == "one")

        if self.shuffle:
            self._sync_shuffle_order()
            if not self._shuffle_order:
                self._rebuild_shuffle_order(anchor_item=self.path if self.path in paths else None)
            if self.path not in self._shuffle_order:
                return paths.index(self._shuffle_order[0 if step > 0 else -1])
            pos = self._shuffle_order.index(self.path)
            nxt_pos = pos + step
            if 0 <= nxt_pos < len(self._shuffle_order):
                return paths.index(self._shuffle_order[nxt_pos])
            if not allow_wrap:
                if step < 0:
                    return paths.index(self._shuffle_order[0])
                return None
            if step > 0:
                last_item = self.path
                self._rebuild_shuffle_order(avoid_first_item=last_item)
                return paths.index(self._shuffle_order[0])
            return paths.index(self._shuffle_order[-1])

        if self.path not in paths:
            return 0 if step > 0 else len(paths) - 1
        cur_idx = paths.index(self.path)
        nxt_idx = cur_idx + step
        if 0 <= nxt_idx < len(paths):
            return nxt_idx
        if not allow_wrap:
            return 0 if step < 0 else None
        return nxt_idx % len(paths)

    def skip(self, offset):
        if not self.queue.paths:
            self.status.emit("The queue is empty.")
            return
        next_idx = self._resolve_next_index(offset, manual=True)
        if next_idx is None:
            self.stop()
            self.status.emit("Reached end of play queue.")
            return
        self.play_index(next_idx, _preserve_shuffle=True)

    def stop(self):
        if "Decode" in self.jobs:
            self.jobs["Decode"].cancel()
        self.pending_path = None
        if self.engine is not None:
            self.engine.stop()
        self.playback_state = "stopped"
        self.changed.emit()

    def queue_changed(self):
        self._sync_shuffle_order()
        if self.pending_path is not None and self.pending_path not in self.queue.paths:
            if "Decode" in self.jobs:
                self.jobs["Decode"].cancel()
            self.pending_path = None
            self.playback_state = "stopped"
            self.changed.emit()
        if self.path is not None and self.path not in self.queue.paths:
            self.stop()
            self.path = None
            self.meta = {}
            self.changed.emit()

    def set_volume(self, value):
        self.volume = value / 100
        if self.engine is not None:
            self.engine.set_volume(self.volume)
        self.changed.emit()

    def set_equalizer(self, enabled, gains):
        if len(gains) != 10:
            raise ValueError("Equalizer requires ten band gains.")
        self.eq_enabled = bool(enabled)
        self.eq_gains = [float(gain) for gain in gains]
        if self.engine is not None:
            self.engine.set_eq(self.eq_enabled, self.eq_gains)
        self.changed.emit()

    def seek(self, milliseconds):
        if self.engine is not None and self.path is not None:
            self.engine.seek(milliseconds / 1000)
            self.changed.emit()

    def poll(self):
        if self.engine is None:
            return
        output, _ = self.engine.get_output_status()
        if output != self.last_output_status:
            self.last_output_status = output
            self.output_changed.emit(output)
        error = self.engine.consume_error()
        if error:
            if getattr(self.path, "is_cd_track", False):
                self.engine.stop()
            self.playback_state = "stopped"
            self.job_failed(f"Audio output failed: {error}")
        if self.engine.consume_track_ended() and self.path in self.queue.paths:
            self.playback_state = "stopped"
            if self.loop_mode == "one":
                self.play_index(self.queue.paths.index(self.path), _preserve_shuffle=True)
                return
            next_idx = self._resolve_next_index(1, manual=False)
            if next_idx is not None:
                self.play_index(next_idx, _preserve_shuffle=True)
            elif getattr(self.path, "is_cd_track", False):
                self.engine.stop()
        self.changed.emit()

    def shutdown(self):
        self.closing = True
        self.cancel_jobs()
        self.stop()
        if self.jobs:
            return False
        self.timer.stop()
        self.visual_timer.stop()
        if self.engine is not None:
            self.engine.close_stream()
        return True
