"""Shared playback state for the main, mini and full-screen Qt views."""

from PySide6.QtCore import QObject, QTimer, Signal

from media_services import MediaWorker, classic_core, decode_track


class MediaController(QObject):
    changed = Signal()
    loaded = Signal(object, object)
    status = Signal(str)
    error = Signal(str)

    def __init__(self, queue, parent=None):
        super().__init__(parent)
        self.queue = queue
        self.engine = None
        self.path = None
        self.meta = {}
        self.jobs = {}
        self.volume = 0.7
        self.closing = False
        self.timer = QTimer(self)
        self.timer.setInterval(150)
        self.timer.timeout.connect(self.poll)
        self.timer.start()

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
        self.changed.emit()

        def decoded(result):
            if path not in self.queue.paths:
                self.status.emit("The decoded track was removed from the queue.")
                return
            meta, pcm = result
            if self.engine is None:
                self.engine = classic_core().AudioEngine()
                self.engine.set_volume(self.volume)
            self.engine.load(meta, pcm, autoplay=True)
            self.path, self.meta = path, meta
            self.loaded.emit(path, meta)
            self.status.emit(f"Playing {path.name}")
            self.changed.emit()

        self.run_job("Decode", lambda cancel, progress: decode_track(path, cancel, progress), decoded)

    def toggle_play(self):
        if self.closing:
            self.status.emit("The player is shutting down.")
            return
        if self.engine is not None and self.path is not None:
            self.engine.play_pause()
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

    def seek(self, milliseconds):
        if self.engine is not None and self.path is not None:
            self.engine.seek(milliseconds / 1000)
            self.changed.emit()

    def poll(self):
        if self.engine is None:
            return
        error = self.engine.consume_error()
        if error:
            self.job_failed(f"Audio output failed: {error}")
        if self.engine.consume_track_ended() and self.path in self.queue.paths:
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
        if self.engine is not None:
            self.engine.close_stream()
        return True
