"""Conversion and optical-disc pages for the Qt migration."""

from pathlib import Path

from PySide6.QtCore import QSettings, QStandardPaths, Qt
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QFileDialog, QFormLayout, QHBoxLayout, QLabel,
    QLineEdit, QPushButton, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget,
)

from media_services import classic_core, convert_folder, convert_track, rip_tracks


def music_folder():
    return QStandardPaths.writableLocation(QStandardPaths.StandardLocation.MusicLocation) or str(Path.home())


class LinuxPlaybackSettings(QWidget):
    def __init__(self, media, settings, exclusive):
        super().__init__()
        self.media, self.settings, self.exclusive = media, settings, exclusive
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        self.devices = QComboBox()
        self.devices.setAccessibleName("Bit-perfect ALSA hardware device")
        self.devices.addItem("Select an ALSA hardware device...", "")
        saved = settings.value("audio/hw_id", "", type=str)
        if saved:
            self.devices.addItem(f"Saved ALSA {saved} (refresh to confirm)", saved)
            self.devices.setCurrentIndex(1)
        layout.addWidget(self.devices)
        self.refresh = QPushButton("Refresh audio devices")
        self.refresh.clicked.connect(self.refresh_devices)
        layout.addWidget(self.refresh)
        media.configure_output(exclusive.isChecked(), saved)
        self.output = QLabel(media.last_output_status)
        self.output.setTextFormat(Qt.TextFormat.PlainText)
        self.output.setWordWrap(True)
        layout.addWidget(self.output)
        notice = QLabel("Shared output uses the desktop PipeWire/PulseAudio route. Bit-perfect requires direct ALSA hw access at the source rate; volume, EQ, fades and resampling are bypassed. It can take the selected DAC away from desktop audio. If unavailable, playback fails rather than falling back to shared output.")
        notice.setWordWrap(True)
        layout.addWidget(notice)
        media.output_changed.connect(self.output.setText)
        exclusive.toggled.connect(self.apply)
        self.devices.currentIndexChanged.connect(self.apply)
        media.changed.connect(self.update_controls)
        self.update_controls()

    def update_controls(self):
        busy = "Decode" in self.media.jobs or "OutputDevices" in self.media.jobs or self.media.closing
        self.exclusive.setEnabled(not busy)
        self.devices.setEnabled(self.exclusive.isChecked() and not busy)
        self.refresh.setEnabled(not busy)

    def refresh_devices(self):
        def complete(devices):
            previous = self.devices.currentData()
            self.devices.blockSignals(True)
            self.devices.clear()
            self.devices.addItem("Select an ALSA hardware device...", "")
            for device in devices:
                if device.get("is_alsa_hw"):
                    self.devices.addItem(device["label"], device["hw_id"])
            index = self.devices.findData(previous)
            if index < 0 and previous:
                self.devices.addItem(f"Unavailable: {previous}", previous)
                index = self.devices.count() - 1
            self.devices.setCurrentIndex(max(0, index))
            self.devices.blockSignals(False)
            count = sum(bool(device.get("is_alsa_hw")) for device in devices)
            self.media.status.emit(f"Found {count} direct ALSA output devices. Desktop shared output does not require an ALSA device.")
        self.media.run_job("OutputDevices", lambda cancel, progress: classic_core().list_audio_output_devices(), complete)

    def apply(self):
        hw_id = self.devices.currentData() or ""
        self.settings.setValue("audio/exclusive", self.exclusive.isChecked())
        self.settings.setValue("audio/hw_id", hw_id)
        self.settings.sync()
        if self.settings.status() != QSettings.Status.NoError:
            self.media.status.emit("Audio settings could not be saved. Check settings storage permissions.")
        self.media.configure_output(self.exclusive.isChecked(), hw_id)
        self.update_controls()

    def reset(self):
        self.devices.setCurrentIndex(0)
        self.apply()


def path_field(layout, label, callback):
    row = QHBoxLayout()
    entry = QLineEdit()
    entry.setReadOnly(True)
    row.addWidget(entry, 1)
    button = QPushButton("Browse...")
    button.clicked.connect(callback)
    row.addWidget(button)
    layout.addRow(label, row)
    return entry


class ConversionPage(QWidget):
    def __init__(self, media, batch=False):
        super().__init__()
        self.media, self.batch = media, batch
        layout = QVBoxLayout(self)
        title = QLabel("Batch album conversion" if batch else "Single-track conversion")
        title.setObjectName("title")
        layout.addWidget(title)
        notice = QLabel("Uses the classic v5 encoder with SHA-256 lossless verification. Existing files are never overwritten.\n"
                        "Cancellation takes effect at codec stage boundaries; completed files are retained.")
        notice.setWordWrap(True)
        layout.addWidget(notice)
        form = QFormLayout()
        layout.addLayout(form)
        self.source = path_field(form, "Source folder" if batch else "Audio file", self.browse_source)
        self.output = path_field(form, "Output folder" if batch else "Output .7ZLAF file", self.browse_output)
        self.profile = QComboBox()
        self.profile.addItems(("Fast", "Aggressive", "Insane"))
        form.addRow("Compression profile", self.profile)
        self.recursive = QCheckBox("Include subfolders (existing outputs are skipped)")
        self.recursive.setChecked(True)
        if batch:
            layout.addWidget(self.recursive)
        self.title_entry, self.artist_entry = QLineEdit(), QLineEdit()
        if not batch:
            form.addRow("Title override (optional)", self.title_entry)
            form.addRow("Artist override (optional)", self.artist_entry)
        description = QLabel("Existing tags and artwork are copied automatically. No online lookups are performed.")
        description.setWordWrap(True)
        layout.addWidget(description)
        self.start = QPushButton("Start conversion" if batch else "Encode to .7ZLAF")
        self.start.setObjectName("startBatchConversion" if batch else "startSingleConversion")
        self.start.clicked.connect(self.convert)
        layout.addWidget(self.start)
        self.cancel = QPushButton("Cancel operation")
        self.cancel.clicked.connect(media.cancel_jobs)
        layout.addWidget(self.cancel)
        layout.addStretch()
        media.changed.connect(self.update_buttons)
        self.update_buttons()

    def update_buttons(self):
        self.start.setEnabled("Task" not in self.media.jobs)
        self.cancel.setEnabled("Task" in self.media.jobs)

    def browse_source(self):
        if self.batch:
            value = QFileDialog.getExistingDirectory(self, "Source album folder", music_folder())
        else:
            value, _ = QFileDialog.getOpenFileName(self, "Source audio file", music_folder(), "Audio files (*)")
        if value:
            self.source.setText(value)

    def browse_output(self):
        if self.batch:
            value = QFileDialog.getExistingDirectory(self, "Output folder", music_folder())
        else:
            value, _ = QFileDialog.getSaveFileName(self, "Save encoded audio", str(Path(music_folder()) / "Track.7ZLAF"), "7ZLAF audio (*.7ZLAF)")
        if value:
            self.output.setText(value)

    def convert(self):
        source, output, profile = self.source.text(), self.output.text(), self.profile.currentText()
        if not source or not output:
            self.media.job_failed("Select a source and output location first.")
            return
        if self.batch:
            recursive = self.recursive.isChecked()
            operation = lambda cancel, progress: convert_folder(source, output, profile, recursive, cancel, progress)
        else:
            tags = {"title": self.title_entry.text(), "artist": self.artist_entry.text()}
            operation = lambda cancel, progress: convert_track(source, output, profile, cancel, progress, tags)
        self.media.run_job("Task", operation, lambda result: self.media.status.emit(f"Conversion complete: {result}"))


class DiscPage(QWidget):
    def __init__(self, media):
        super().__init__()
        self.media, self.toc = media, None
        layout = QVBoxLayout(self)
        title = QLabel("CD ripper")
        title.setObjectName("title")
        layout.addWidget(title)
        notice = QLabel("Initial migration: scan an audio CD and securely rip selected tracks to WAV.\n"
                        "CTDB repair, C2 configuration, online metadata, direct CD playback and automatic ejection are not enabled.")
        notice.setWordWrap(True)
        layout.addWidget(notice)
        self.drives = QComboBox()
        layout.addWidget(self.drives)
        form = QFormLayout()
        self.output = path_field(form, "Save WAV tracks to", self.browse_output)
        self.output.setText(str(Path(music_folder()) / "7ZLAF CD Rips"))
        layout.addLayout(form)
        row = QHBoxLayout()
        self.buttons = []
        for text, callback in (("Refresh drives", self.refresh_drives), ("Scan audio CD", self.scan),
                               ("Eject", self.eject), ("Rip selected tracks to WAV", self.rip)):
            button = QPushButton(text)
            button.clicked.connect(callback)
            row.addWidget(button)
            self.buttons.append(button)
        layout.addLayout(row)
        self.table = QTableWidget(0, 3)
        self.table.setHorizontalHeaderLabels(("Rip", "Track", "Duration"))
        self.table.horizontalHeader().setStretchLastSection(True)
        self.table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        layout.addWidget(self.table)
        cancel = QPushButton("Cancel operation")
        cancel.clicked.connect(media.cancel_jobs)
        layout.addWidget(cancel)
        media.changed.connect(self.update_buttons)
        self.drives.currentIndexChanged.connect(self.clear_disc)

    def update_buttons(self):
        for button in self.buttons:
            button.setEnabled("Task" not in self.media.jobs)
        self.drives.setEnabled("Task" not in self.media.jobs)

    def clear_disc(self):
        self.toc = None
        self.table.setRowCount(0)

    def browse_output(self):
        folder = QFileDialog.getExistingDirectory(self, "Save ripped tracks", music_folder())
        if folder:
            self.output.setText(folder)

    def refresh_drives(self):
        def completed(drives):
            self.drives.clear()
            self.drives.addItems(drives)
            self.clear_disc()
            self.media.status.emit(f"Found {len(drives)} optical drives.")
        self.media.run_job("Task", lambda cancel, progress: classic_core().detect_optical_drives(), completed)

    def scan(self):
        device = self.drives.currentText()
        if not device:
            self.media.job_failed("Refresh and select an optical drive first.")
            return
        self.clear_disc()
        self.media.run_job("Task", lambda cancel, progress: classic_core().read_cd_toc(device), self.disc_loaded)

    def disc_loaded(self, toc):
        self.toc = toc
        self.table.setRowCount(len(toc["tracks"]))
        for row, track in enumerate(toc["tracks"]):
            check = QTableWidgetItem()
            check.setFlags(Qt.ItemFlag.ItemIsEnabled | Qt.ItemFlag.ItemIsUserCheckable)
            check.setCheckState(Qt.CheckState.Checked)
            self.table.setItem(row, 0, check)
            self.table.setItem(row, 1, QTableWidgetItem(str(track["track"])))
            seconds = int(track["duration"])
            self.table.setItem(row, 2, QTableWidgetItem(f"{seconds // 60}:{seconds % 60:02d}"))
        self.media.status.emit(f"Scanned {len(toc['tracks'])} audio tracks.")

    def eject(self):
        device = self.drives.currentText()
        if not device:
            self.media.job_failed("Select an optical drive first.")
            return
        self.media.run_job("Task", lambda cancel, progress: classic_core().eject_optical_drive(device), lambda result: self.clear_disc())

    def rip(self):
        if self.toc is None:
            self.media.job_failed("Scan an audio CD first.")
            return
        tracks = [track for row, track in enumerate(self.toc["tracks"])
                  if self.table.item(row, 0).checkState() == Qt.CheckState.Checked]
        if not tracks:
            self.media.job_failed("Select at least one audio track.")
            return
        toc, output = self.toc, self.output.text()
        if not output:
            self.media.job_failed("Choose an output folder first.")
            return
        self.media.run_job("Task", lambda cancel, progress: rip_tracks(toc, tracks, output, cancel, progress), self.media.status.emit)
