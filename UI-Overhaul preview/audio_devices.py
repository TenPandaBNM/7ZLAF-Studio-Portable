"""Asynchronous audio-output inventory and hot-plug notifications."""

import sys

from PySide6.QtCore import QObject, QTimer, Signal, Slot

from media_services import MediaWorker, classic_core, output_device_key


class AudioDeviceMonitor(QObject):
    inventory_changed = Signal(object)
    device_added = Signal(object)
    failed = Signal(str)
    stopped = Signal()

    def __init__(self, parent=None, *, enumerate_devices=None, interval_ms=3000):
        super().__init__(parent)
        self.enumerate_devices = enumerate_devices or self._enumerate
        self.devices = []
        self._known_keys = None
        self._worker = None
        self._closing = False
        self._last_error = ""
        self.timer = QTimer(self)
        self.timer.setInterval(interval_ms)
        self.timer.timeout.connect(self.scan)

    @staticmethod
    def _enumerate():
        return classic_core().list_audio_output_devices()

    def start(self):
        if self._closing:
            raise RuntimeError("The audio-device monitor has already stopped.")
        self.scan()
        self.timer.start()

    def scan(self):
        if self._closing or self._worker is not None:
            return
        self._worker = MediaWorker(lambda cancel, progress: self.enumerate_devices(), self)
        self._worker.succeeded.connect(self._receive)
        self._worker.failed.connect(self._scan_failed)
        self._worker.finished.connect(self._finished)
        self._worker.start()

    @Slot(object)
    def _receive(self, devices):
        if self._closing:
            return
        grouped = {}
        for device in devices:
            key = output_device_key(device)
            if key:
                grouped.setdefault(key, []).append(device)
        keys = set(grouped)
        added = set() if self._known_keys is None else keys - self._known_keys
        self._known_keys = keys
        self._last_error = ""
        self.devices = list(devices)
        self.inventory_changed.emit(self.devices)
        preferred = {
            key for key, entries in grouped.items()
            if any(device.get("is_wasapi") for device in entries)
        } if sys.platform == "win32" else set()
        for key in sorted(added):
            if preferred and key not in preferred:
                continue
            if len(grouped[key]) != 1:
                self._scan_failed(f"New audio output '{key}' is ambiguous; select a unique output in Settings > Playback.")
            else:
                self.device_added.emit(grouped[key][0])

    @Slot(str)
    def _scan_failed(self, message):
        if not self._closing and message != self._last_error:
            self._last_error = message
            self.failed.emit(f"Audio-device scan: {message}")

    @Slot()
    def _finished(self):
        worker = self._worker
        worker.wait()
        self._worker = None
        worker.deleteLater()
        if self._closing:
            self.stopped.emit()

    def stop(self):
        self._closing = True
        self.timer.stop()
        if self._worker is not None:
            self._worker.cancel()
            return False
        return True
