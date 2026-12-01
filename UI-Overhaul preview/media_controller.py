"""Shared playback state for the main, mini and full-screen Qt views."""

import sys

from PySide6.QtCore import QObject, QTimer, Qt, Signal

from media_services import MediaWorker, classic_core, decode_track


class MediaController(QObject):
    changed = Signal()
    loaded = Signal(object, object)
    status = Signal(str)
    error = Signal(str)
    spectrum = Signal(object, int)
    output_changed = Signal(str)

    def __init__(self, queue, parent=None):
        super().__init__(parent)
        self.queue = queue
        self.engine = None
        self.path = None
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
        self.timer = QTimer(self)
        self.timer.setInterval(150)
        self.timer.timeout.connect(self.poll)
        self.timer.start()
        self.visual_timer = QTimer(self)
        self.visual_timer.setTimerType(Qt.TimerType.PreciseTimer)
        self.visual_timer.setInterval(33)
        self.visual_timer.timeout.connect(self.update_spectrum)
        self.visual_timer.start()

    def resolve_output(self):
        if not self.exclusive:
            return {"index": None, "hw_id": "", "is_alsa_hw": False, "is_wasapi": False}
        is_windows = sys.platform == "win32"
        kind = "is_wasapi" if is_windows else "is_alsa_hw"
        backend = "WASAPI" if is_windows else "ALSA"
        devices = classic_core().list_audio_output_devices()
        matches = [item for item in devices if item.get(kind) and item.get("hw_id") == self.output_hw_id]
        if len(matches) != 1:
            raise RuntimeError(f"Bit-perfect {backend} device '{self.output_hw_id}' is unavailable or ambiguous. Refresh Settings > Playback and select a unique DAC; no shared fallback is used.")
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
        self.last_output_status = f"Bit-perfect requested; select/play a track to open the {backend} DAC" if self.exclusive else "Shared desktop output; not bit-perfect"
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

    def job_succeeded(self, completed, result):
        if self.closing:
            return
        try:
            completed(result)
        except Exception as error:
            self.job_failed(str(error) or type(error).__name__)

    def job_failed(self, message):
        self.status.emit(message)
        if not self.closing:
            self.error.emit(message)

    def job_finished(self, name):
        worker = self.jobs.pop(name)
        worker.deleteLater()
        self.changed.emit()

    def cancel_jobs(self):
        for worker in self.jobs.values():
            worker.cancel()
        if self.jobs:
            self.status.emit("Cancellation requested; waiting for the current codec/device operation to finish.")

    def play_index(self, index):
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
        self.meta = {}
        self.playback_state = "stopped"
        self.changed.emit()

        def decoded(result):
            if path not in self.queue.paths:
                self.status.emit("The decoded track was removed from the queue.")
                return
            meta, pcm, device = result
            if self.engine is None:
                self.engine = classic_core().AudioEngine()
                self.engine.set_volume(self.volume)
                self.engine.set_eq(self.eq_enabled, self.eq_gains)
            if sys.platform.startswith("linux") or sys.platform == "win32":
                if self.engine.exclusive_mode != self.exclusive or self.engine.selected_device != device:
                    self.engine.set_output_config(self.exclusive, device)
            self.engine.load(meta, pcm, autoplay=True)
            self.path, self.meta = path, meta
            self.playback_state = "playing"
            self.loaded.emit(path, meta)
            self.status.emit(f"Playing {path.name}")
            self.changed.emit()

        def prepare(cancel, progress):
            device = self.resolve_output() if sys.platform.startswith("linux") or sys.platform == "win32" else None
            meta, pcm = decode_track(path, cancel, progress)
            return meta, pcm, device

        self.run_job("Decode", prepare, decoded)

    def toggle_play(self):
        if self.closing:
            self.status.emit("The player is shutting down.")
            return
        if self.engine is not None and self.path is not None:
            self.playback_state = "playing" if self.engine.play_pause() else "paused"
            self.changed.emit()
        elif self.queue.paths:
            self.play_index(0)
        else:
            self.status.emit("Add audio files to the queue first.")

    def skip(self, offset):
        if not self.queue.paths:
            self.status.emit("The queue is empty.")
            return
        index = self.queue.paths.index(self.path) if self.path in self.queue.paths else -1
        self.play_index(max(0, min(len(self.queue.paths) - 1, index + offset)))

    def stop(self):
        if "Decode" in self.jobs:
            self.jobs["Decode"].cancel()
        if self.engine is not None:
            self.engine.stop()
        self.playback_state = "stopped"
        self.changed.emit()

    def queue_changed(self):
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
            self.playback_state = "stopped"
            self.job_failed(f"Audio output failed: {error}")
        if self.engine.consume_track_ended() and self.path in self.queue.paths:
            self.playback_state = "stopped"
            index = self.queue.paths.index(self.path) + 1
            if index < len(self.queue.paths):
                self.play_index(index)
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
