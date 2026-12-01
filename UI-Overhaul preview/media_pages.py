"""Conversion and optical-disc pages for the Qt migration."""

from pathlib import Path
import sys

from PySide6.QtCore import QSettings, QStandardPaths, Qt, QTimer
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QFileDialog, QFormLayout, QHBoxLayout, QLabel,
    QLineEdit, QPushButton, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget,
)

from media_services import classic_core, convert_folder, convert_track, disc_presence, disc_signature, eject_disc, read_v5_metadata, rip_tracks, save_v5_metadata_copy


def music_folder():
    return QStandardPaths.writableLocation(QStandardPaths.StandardLocation.MusicLocation) or str(Path.home())


class LinuxPlaybackSettings(QWidget):
    def __init__(self, media, settings, exclusive):
        super().__init__()
        self.media, self.settings, self.exclusive = media, settings, exclusive
        self.windows = sys.platform == "win32"
        self.backend = "WASAPI" if self.windows else "ALSA"
        self.device_flag = "is_wasapi" if self.windows else "is_alsa_hw"
        self.device_key = "audio/wasapi_id" if self.windows else "audio/hw_id"
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        self.devices = QComboBox()
        self.devices.setAccessibleName(f"Bit-perfect {self.backend} device")
        self.devices.addItem(f"Select a {self.backend} output device...", "")
        saved = settings.value(self.device_key, "", type=str)
        if saved:
            self.devices.addItem(f"Saved {self.backend} {saved} (refresh to confirm)", saved)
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
        notice_text = ("Shared output uses the Windows audio mixer. Bit-perfect requires an exclusive WASAPI endpoint at the source format; volume, EQ and fades are bypassed. The device may be unavailable to other applications. If unavailable, playback fails rather than falling back to shared output." if self.windows else "Shared output uses the desktop PipeWire/PulseAudio route. Bit-perfect requires direct ALSA hw access at the source rate; volume, EQ, fades and resampling are bypassed. It can take the selected DAC away from desktop audio. If unavailable, playback fails rather than falling back to shared output.")
        notice = QLabel(notice_text)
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
            self.devices.addItem(f"Select a {self.backend} output device...", "")
            for device in devices:
                if device.get(self.device_flag):
                    self.devices.addItem(device["label"], device["hw_id"])
            index = self.devices.findData(previous)
            if index < 0 and previous:
                self.devices.addItem(f"Unavailable: {previous}", previous)
                index = self.devices.count() - 1
            self.devices.setCurrentIndex(max(0, index))
            self.devices.blockSignals(False)
            count = sum(bool(device.get(self.device_flag)) for device in devices)
            self.media.status.emit(f"Found {count} {self.backend} output devices. Shared output does not require selecting one.")
        self.media.run_job("OutputDevices", lambda cancel, progress: classic_core().list_audio_output_devices(), complete)

    def apply(self):
        hw_id = self.devices.currentData() or ""
        self.settings.setValue("audio/exclusive", self.exclusive.isChecked())
        self.settings.setValue(self.device_key, hw_id)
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
    def __init__(self, media, batch=False, embed_art=None, override_tags=None, autoload=None, add_to_queue=None):
        super().__init__()
        self.media, self.batch, self.embed_art, self.override_tags = media, batch, embed_art, override_tags
        self.autoload, self.add_to_queue = autoload, add_to_queue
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
        else:
            self.album_entry, self.year_entry = QLineEdit(), QLineEdit()
            for label, entry in (("Artist override", self.artist_entry), ("Album override", self.album_entry), ("Year override", self.year_entry)):
                form.addRow(label, entry)
                entry.setEnabled(bool(override_tags and override_tags.isChecked()))
                if override_tags is not None:
                    override_tags.toggled.connect(entry.setEnabled)
        description = QLabel("Existing tags are copied. Artwork embedding is controlled in Settings; no online lookups are performed.")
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
        embed_art = self.embed_art.isChecked() if self.embed_art is not None else True
        if self.batch:
            recursive = self.recursive.isChecked()
            tags = None
            if self.override_tags is not None and self.override_tags.isChecked():
                tags = {"artist": self.artist_entry.text().strip(), "album": self.album_entry.text().strip(), "year": self.year_entry.text().strip()}
                if not any(tags.values()):
                    self.media.job_failed("Enter at least one batch tag override or disable the override setting.")
                    return
            autoload = self.autoload is not None and self.autoload.isChecked()
            operation = lambda cancel, progress: convert_folder(source, output, profile, recursive, cancel, progress, embed_art=embed_art, tags=tags, return_outputs=True)
            def completed(result):
                summary, outputs = result
                if autoload and outputs and self.add_to_queue is not None:
                    self.add_to_queue(outputs)
                self.media.status.emit(f"Conversion complete: {summary}")
        else:
            tags = {"title": self.title_entry.text(), "artist": self.artist_entry.text()}
            operation = lambda cancel, progress: convert_track(source, output, profile, cancel, progress, tags, embed_art=embed_art)
            completed = lambda result: self.media.status.emit(f"Conversion complete: {result}")
        self.media.run_job("Task", operation, completed)


class MetadataPage(QWidget):
    def __init__(self, media, apply_tags, apply_art):
        super().__init__()
        self.media, self.apply_tags, self.apply_art = media, apply_tags, apply_art
        self.loaded_source = ""
        layout = QVBoxLayout(self)
        title = QLabel("Metadata editor (.7ZLAF v5)")
        title.setObjectName("title")
        layout.addWidget(title)
        notice = QLabel("Writes a verified new file; the source is never modified. Enable tags or artwork in Settings > Metadata. Empty tag fields remove those tags.")
        notice.setWordWrap(True)
        layout.addWidget(notice)
        form = QFormLayout()
        layout.addLayout(form)
        self.source = path_field(form, "Source .7ZLAF file", self.browse_source)
        self.output = path_field(form, "New .7ZLAF file", self.browse_output)
        self.entries = {}
        for key in ("title", "artist", "album", "year"):
            self.entries[key] = QLineEdit()
            self.entries[key].setEnabled(apply_tags.isChecked())
            apply_tags.toggled.connect(self.entries[key].setEnabled)
            form.addRow(key.title(), self.entries[key])
        self.artwork = path_field(form, "Replacement artwork (optional)", self.browse_artwork)
        self.remove_art = QCheckBox("Remove embedded artwork")
        layout.addWidget(self.remove_art)
        self.art_status = QLabel("Load a v5 file to inspect its embedded artwork.")
        self.art_status.setWordWrap(True)
        layout.addWidget(self.art_status)
        self.save = QPushButton("Save edited copy")
        self.save.clicked.connect(self.save_copy)
        layout.addWidget(self.save)
        self.cancel = QPushButton("Cancel operation")
        self.cancel.clicked.connect(media.cancel_jobs)
        layout.addWidget(self.cancel)
        layout.addStretch()
        media.changed.connect(self.update_buttons)
        self.update_buttons()

    def update_buttons(self):
        busy = "Task" in self.media.jobs
        self.save.setEnabled(not busy)
        self.cancel.setEnabled(busy)

    def browse_source(self):
        path, _ = QFileDialog.getOpenFileName(self, "Open .7ZLAF v5 file", music_folder(), "7ZLAF audio (*.7ZLAF)")
        if path:
            self.load_source(path)

    def load_source(self, path):
        def completed(result):
            tags, art = result
            self.loaded_source = path
            self.source.setText(path)
            self.output.clear()
            self.artwork.clear()
            self.remove_art.setChecked(False)
            for key, entry in self.entries.items():
                entry.setText(str(tags.get(key, "")))
            self.art_status.setText("Embedded artwork present." if art else "No embedded artwork.")
            self.media.status.emit("Metadata loaded. Choose a new output file.")
        self.media.run_job("Task", lambda cancel, progress: read_v5_metadata(path, cancel, progress), completed)

    def browse_output(self):
        path, _ = QFileDialog.getSaveFileName(self, "Save edited copy", str(Path(music_folder()) / "Edited.7ZLAF"), "7ZLAF audio (*.7ZLAF)")
        if path:
            self.output.setText(path)

    def browse_artwork(self):
        path, _ = QFileDialog.getOpenFileName(self, "Select replacement artwork", music_folder(), "Images (*.png *.jpg *.jpeg *.webp *.bmp)")
        if path:
            self.artwork.setText(path)
            self.remove_art.setChecked(False)

    def save_copy(self):
        if not self.loaded_source or not self.output.text():
            self.media.job_failed("Load a v5 source and choose a new output file first.")
            return
        source, output = self.loaded_source, self.output.text()
        tags = {key: entry.text() for key, entry in self.entries.items()}
        artwork = self.artwork.text()
        remove_art = self.remove_art.isChecked()
        apply_tags, apply_art = self.apply_tags.isChecked(), self.apply_art.isChecked()
        operation = lambda cancel, progress: save_v5_metadata_copy(source, output, tags, apply_tags, artwork, remove_art, apply_art, cancel, progress)
        self.media.run_job("Task", operation, lambda result: self.media.status.emit(f"Saved verified metadata copy: {result}"))


class DiscPage(QWidget):
    def __init__(self, media, save_log=None, autoload=None, add_to_queue=None, c2=None, auto_eject=None, auto_detect=None):
        super().__init__()
        self.media, self.toc, self.save_log = media, None, save_log
        self.autoload, self.add_to_queue = autoload, add_to_queue
        self.c2, self.auto_eject, self.auto_detect = c2, auto_eject, auto_detect
        self.detected_signature = None
        self.monitor_error = ""
        layout = QVBoxLayout(self)
        title = QLabel("CD ripper")
        title.setObjectName("title")
        layout.addWidget(title)
        notice = QLabel("Scan an audio CD and securely rip selected tracks to WAV. C2 reads require Linux SG_IO and a compatible drive.\n"
                        "Auto-detect scans inserted CDs and sends disc information to external metadata providers; results are displayed only. Disable it in Settings > CD ripper. CTDB repair and direct CD playback are not enabled.")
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
                               ("Look up disc online", self.lookup_metadata), ("Eject", self.eject), ("Rip selected tracks to WAV", self.rip)):
            button = QPushButton(text)
            button.clicked.connect(callback)
            row.addWidget(button)
            self.buttons.append(button)
        layout.addLayout(row)
        self.disc_metadata = QLabel("No online disc metadata loaded.")
        self.disc_metadata.setTextFormat(Qt.TextFormat.PlainText)
        self.disc_metadata.setWordWrap(True)
        layout.addWidget(self.disc_metadata)
        self.table = QTableWidget(0, 4)
        self.table.setHorizontalHeaderLabels(("Rip", "Track", "Duration", "Online title"))
        self.table.horizontalHeader().setStretchLastSection(True)
        self.table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        layout.addWidget(self.table)
        cancel = QPushButton("Cancel operation")
        cancel.clicked.connect(media.cancel_jobs)
        layout.addWidget(cancel)
        media.changed.connect(self.update_buttons)
        self.drives.currentIndexChanged.connect(self.drive_changed)
        self.monitor_timer = QTimer(self)
        self.monitor_timer.setInterval(5000)
        self.monitor_timer.timeout.connect(self.poll_disc)
        self.monitor_timer.start()
        if auto_detect is not None:
            auto_detect.toggled.connect(self.auto_detection_changed)

    def update_buttons(self):
        busy = "Task" in self.media.jobs or "DiscMonitor" in self.media.jobs
        for button in self.buttons:
            button.setEnabled(not busy)
        self.drives.setEnabled(not busy)

    def drive_changed(self):
        self.detected_signature = None
        self.monitor_error = ""
        self.clear_disc()

    def auto_detection_changed(self, enabled):
        if enabled:
            self.detected_signature = None
            self.poll_disc()

    def poll_disc(self):
        if self.auto_detect is None or not self.auto_detect.isChecked() or self.media.closing or self.media.jobs:
            return
        device, previous = self.drives.currentText(), self.detected_signature
        def operation(cancel, progress):
            cancel.check()
            if not device:
                return "drives", classic_core().detect_optical_drives(), None, ""
            try:
                state = disc_presence(device)
                if state != "ready":
                    return state, None, None, ""
                toc = classic_core().read_cd_toc(device)
                signature = disc_signature(toc)
                if signature == previous:
                    return "unchanged", None, None, ""
                progress(f"New audio CD detected in {device}; looking up metadata online.")
                metadata = classic_core().fetch_cd_metadata_and_art_full(toc["tracks"], toc["leadout_lba"])
                cancel.check()
                if disc_presence(device) != "ready" or disc_signature(classic_core().read_cd_toc(device)) != signature:
                    return "changed", None, None, ""
                error = "No CD metadata was returned by the online providers." if not isinstance(metadata, dict) else ""
                return "new", toc, metadata, error
            except (OSError, RuntimeError, ValueError) as error:
                return "error", None, None, str(error)
        def completed(result):
            state, toc, metadata, error = result
            if not self.auto_detect.isChecked() or self.drives.currentText() != device:
                return
            if state == "drives":
                if toc:
                    self.drives.addItems(toc)
                    self.media.status.emit(f"Found {len(toc)} optical drives; monitoring {toc[0]}.")
                return
            if state == "error":
                if error != self.monitor_error:
                    self.monitor_error = error
                    self.media.status.emit(f"Automatic CD detection failed: {error}")
                return
            self.monitor_error = ""
            if state == "empty":
                if self.detected_signature is not None:
                    self.detected_signature = None
                    self.clear_disc()
                    self.media.status.emit("Audio CD removed.")
            elif state == "new":
                self.detected_signature = disc_signature(toc)
                self.disc_loaded(toc)
                if error:
                    self.media.job_failed(error)
                else:
                    self.display_metadata(toc, metadata)
        self.media.run_job("DiscMonitor", operation, completed)

    def clear_disc(self):
        self.toc = None
        self.table.setRowCount(0)
        self.disc_metadata.setText("No online disc metadata loaded.")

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
        self.disc_metadata.setText("No online disc metadata loaded.")
        self.media.status.emit(f"Scanned {len(toc['tracks'])} audio tracks.")

    def lookup_metadata(self):
        if self.toc is None:
            self.media.job_failed("Scan an audio CD before looking up its metadata.")
            return
        toc = self.toc
        def operation(cancel, progress):
            cancel.check()
            progress("Looking up disc metadata online; provider requests may continue until their timeouts.")
            result = classic_core().fetch_cd_metadata_and_art_full(toc["tracks"], toc["leadout_lba"])
            cancel.check()
            if not isinstance(result, dict):
                raise RuntimeError("No CD metadata was returned by the online providers.")
            return result
        self.media.run_job("Task", operation, lambda result: self.display_metadata(toc, result))

    def display_metadata(self, toc, result):
        if self.toc is not toc:
            self.media.job_failed("The disc changed during lookup; metadata was not applied.")
            return
        fields = [str(result.get(key) or "") for key in ("artist", "album", "year")]
        source = str(result.get("source") or "online provider")
        self.disc_metadata.setText(" - ".join(value for value in fields if value) or "No album information returned")
        titles = result.get("tracks") or []
        for row in range(self.table.rowCount()):
            self.table.setItem(row, 3, QTableWidgetItem(""))
        if len(titles) != len(toc["tracks"]):
            self.media.status.emit(f"Metadata from {source}: track count differs; titles were not applied.")
            return
        for row, item in enumerate(titles):
            title = str(item.get("title") or "") if isinstance(item, dict) else ""
            self.table.setItem(row, 3, QTableWidgetItem(title))
        self.media.status.emit(f"Metadata loaded from {source}. Results are not written to ripped WAV files.")

    def eject(self):
        device = self.drives.currentText()
        if not device:
            self.media.job_failed("Select an optical drive first.")
            return
        def completed(detail):
            self.clear_disc()
            self.media.status.emit(f"Ejected {device}: {detail}")
        self.media.run_job("Task", lambda cancel, progress: eject_disc(device), completed)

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
        save_log = self.save_log.isChecked() if self.save_log is not None else False
        autoload = self.autoload is not None and self.autoload.isChecked()
        use_c2 = self.c2 is not None and self.c2.isChecked()
        auto_eject = self.auto_eject is not None and self.auto_eject.isChecked()
        def operation(cancel, progress):
            summary = rip_tracks(toc, tracks, output, cancel, progress, save_log=save_log, use_c2=use_c2)
            cancel.check()
            if not auto_eject:
                return summary, False, ""
            try:
                detail = eject_disc(toc["device"])
            except (OSError, RuntimeError) as error:
                return summary, False, str(error)
            return f"{summary} Ejected drive: {detail}", True, ""
        def completed(result):
            summary, ejected, error = result
            if autoload and self.add_to_queue is not None:
                paths = [Path(output).absolute() / f"Track {int(track['track']):02d}.wav" for track in tracks]
                self.add_to_queue(paths)
            if ejected:
                self.clear_disc()
            self.media.status.emit(summary)
            if error:
                self.media.job_failed(f"Rip completed, but automatic ejection failed: {error}")
        self.media.run_job("Task", operation, completed)
