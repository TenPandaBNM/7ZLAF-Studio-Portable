"""Conversion and optical-disc pages for the Qt migration."""

from pathlib import Path
import sys

from PySide6.QtCore import QSettings, QStandardPaths, Qt, QTimer
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QFileDialog, QFormLayout, QHBoxLayout, QLabel,
    QLineEdit, QPushButton, QSpinBox, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget,
)

from media_services import (
    DEFAULT_ENCODER_BACKEND,
    ENCODER_BACKEND_LOW_END,
    classic_core,
    convert_folder,
    convert_track,
    disc_presence,
    disc_signature,
    eject_disc,
    normalize_encoder_backend,
    optical_drive_owner,
    output_device_key,
    read_v5_metadata,
    rip_tracks,
    save_v5_metadata_copy,
)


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
        self.devices.setAccessibleName("Audio output device")
        self.devices.addItem("System Default (Shared)", "")
        saved = settings.value(self.device_key, "", type=str)
        if saved:
            self.devices.addItem(f"Saved output {saved} (refresh to confirm)", saved)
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
        notice_text = ("Shared output honors the selected endpoint and allows Windows mixer conversion to the endpoint's format. It is not bit-perfect. Bit-perfect requires an explicit exclusive WASAPI endpoint at the source format; volume, EQ and fades are bypassed. No fallback to a different device is used." if self.windows else "System Default (Shared) uses desktop PipeWire/PulseAudio; other selections use the named PortAudio endpoint. Shared output is not bit-perfect. Bit-perfect requires explicit direct ALSA hw access at the source rate; volume, EQ, fades and resampling are bypassed. No shared or different-device fallback is used.")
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
        self.devices.setEnabled(not busy)
        self.refresh.setEnabled(not busy)

    def refresh_devices(self):
        def complete(devices):
            previous = self.devices.currentData()
            self.devices.blockSignals(True)
            self.devices.clear()
            self.devices.addItem("System Default (Shared)", "")
            for device in devices:
                if device.get("index") is not None:
                    self.devices.addItem(device["label"], output_device_key(device))
            index = self.devices.findData(previous)
            if index < 0 and previous:
                self.devices.addItem(f"Unavailable: {previous}", previous)
                index = self.devices.count() - 1
            self.devices.setCurrentIndex(max(0, index))
            self.devices.blockSignals(False)
            count = sum(device.get("index") is not None for device in devices)
            self.media.status.emit(f"Found {count} output devices. Shared playback honors the selection; bit-perfect requires a unique {self.backend} hardware endpoint.")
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
    def __init__(self, media, batch=False, embed_art=None, override_tags=None, autoload=None, add_to_queue=None, online_missing=None, encoder_backend=None):
        super().__init__()
        self.media, self.batch, self.embed_art, self.override_tags = media, batch, embed_art, override_tags
        self.autoload, self.add_to_queue, self.online_missing = autoload, add_to_queue, online_missing
        self.encoder_backend = encoder_backend
        layout = QVBoxLayout(self)
        title = QLabel("Batch album conversion" if batch else "Single-track conversion")
        title.setObjectName("title")
        layout.addWidget(title)
        self.notice = QLabel()
        self.notice.setObjectName("conversionBackendNotice")
        self.notice.setWordWrap(True)
        layout.addWidget(self.notice)
        if hasattr(encoder_backend, "currentIndexChanged"):
            encoder_backend.currentIndexChanged.connect(self.refresh_encoder_notice)
        self.refresh_encoder_notice()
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
        description = QLabel("Existing tags are copied. Artwork embedding is controlled in Settings. "
                             + ("Optional batch lookup sends track title and artist to iTunes; it requires an unambiguous match." if batch else "No online lookup is performed."))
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

    def selected_encoder_backend(self):
        if self.encoder_backend is None:
            return DEFAULT_ENCODER_BACKEND
        if hasattr(self.encoder_backend, "currentData"):
            return normalize_encoder_backend(self.encoder_backend.currentData())
        if callable(self.encoder_backend):
            return normalize_encoder_backend(self.encoder_backend())
        return normalize_encoder_backend(self.encoder_backend)

    def refresh_encoder_notice(self):
        try:
            backend = self.selected_encoder_backend()
        except ValueError:
            backend = DEFAULT_ENCODER_BACKEND
        if backend == ENCODER_BACKEND_LOW_END:
            self.notice.setText(
                "Uses the opt-in low-end v5 encoder (1 worker, zero worker subprocesses, 256K-frame decode chunks, "
                "bounded 4-8 MiB LZMA2 dictionary, lower memory; whole-track residuals and SHA-256 verification scale with duration). "
                "Existing files are never overwritten.\n"
                "Cancellation takes effect at streaming block/chunk boundaries; completed files are retained."
            )
        else:
            self.notice.setText(
                "Uses the classic v5 encoder with SHA-256 lossless verification. Existing files are never overwritten.\n"
                "Cancellation takes effect at codec stage boundaries; completed files are retained."
            )

    def convert(self):
        source, output, profile = self.source.text(), self.output.text(), self.profile.currentText()
        if not source or not output:
            self.media.job_failed("Select a source and output location first.")
            return
        try:
            encoder_backend = self.selected_encoder_backend()
        except ValueError as error:
            self.media.job_failed(str(error))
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
            online_missing = self.online_missing is not None and self.online_missing.isChecked()
            operation = lambda cancel, progress: convert_folder(source, output, profile, recursive, cancel, progress, embed_art=embed_art, tags=tags, return_outputs=True, online_missing=online_missing, encoder_backend=encoder_backend)
            def completed(result):
                summary, outputs = result
                if autoload and outputs and self.add_to_queue is not None:
                    self.add_to_queue(outputs)
                self.media.status.emit(f"Conversion complete: {summary}")
        else:
            tags = {"title": self.title_entry.text(), "artist": self.artist_entry.text()}
            operation = lambda cancel, progress: convert_track(source, output, profile, cancel, progress, tags, embed_art=embed_art, encoder_backend=encoder_backend)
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
    def __init__(
        self,
        media,
        save_log=None,
        autoload=None,
        add_to_queue=None,
        c2=None,
        auto_eject=None,
        auto_detect=None,
        embed_art=None,
        ctdb=None,
        play_cd_tracks=None,
        drive_busy=None,
        release_drive=None,
        settings=None,
    ):
        super().__init__()
        self.media, self.toc, self.save_log = media, None, save_log
        self.autoload, self.add_to_queue = autoload, add_to_queue
        self.c2, self.auto_eject, self.auto_detect, self.embed_art = c2, auto_eject, auto_detect, embed_art
        self.ctdb = ctdb
        self.play_cd_tracks = play_cd_tracks
        self.drive_busy = drive_busy
        self.release_drive = release_drive
        self._settings = settings
        self.disc_artwork = b""
        self.disc_meta_result = None
        self.detected_signature = None
        self.monitor_error = ""
        layout = QVBoxLayout(self)
        title = QLabel("CD ripper & direct CD")
        title.setObjectName("title")
        layout.addWidget(title)
        notice = QLabel(
            "Scan an audio CD to play selected tracks directly or securely rip them to WAV. "
            "C2 error-pointer reads use Windows SCSI pass-through or Linux SG_IO on compatible drives, and unrecoverable sector errors stop without concealment.\n"
            "Auto-detect and CTDB verification/repair send disc TOC data to external providers when enabled in Settings > CD ripper. "
            "Available artwork can be embedded in WAV rips; text metadata is shown in the UI and live CD queue."
        )
        notice.setWordWrap(True)
        layout.addWidget(notice)
        self.drives = QComboBox()
        layout.addWidget(self.drives)
        form = QFormLayout()
        self.output = path_field(form, "Save WAV tracks to", self.browse_output)
        self.output.setText(str(Path(music_folder()) / "7ZLAF CD Rips"))
        self.read_offset_spin = QSpinBox()
        self.read_offset_spin.setObjectName("cdReadOffset")
        self.read_offset_spin.setRange(-4096, 4096)
        self.read_offset_spin.setSuffix(" samples")
        saved_offset = settings.value("cd/read_offset_samples", 0, type=int) if settings is not None else 0
        self.read_offset_spin.setValue(int(saved_offset))
        if settings is not None:
            self.read_offset_spin.valueChanged.connect(
                lambda val: settings.setValue("cd/read_offset_samples", int(val))
            )
        form.addRow("Drive read offset", self.read_offset_spin)
        layout.addLayout(form)
        row = QHBoxLayout()
        self.buttons = []
        button_specs = [
            ("Refresh drives", self.refresh_drives, ""),
            ("Scan audio CD", self.scan, ""),
            ("Look up disc online", self.lookup_metadata, ""),
            ("Play selected CD tracks", self.play_selected, "playSelectedCdTracks"),
            ("Eject", self.eject, ""),
            ("Rip selected tracks to WAV", self.rip, ""),
        ]
        for text, callback, obj_name in button_specs:
            button = QPushButton(text)
            if obj_name:
                button.setObjectName(obj_name)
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

    def _is_drive_busy_for_playback(self, device: str) -> bool:
        if not device:
            return False
        if self.drive_busy is not None and self.drive_busy(device):
            return True
        return optical_drive_owner(device) == "direct CD playback"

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
        if device and (optical_drive_owner(device) or self._is_drive_busy_for_playback(device)):
            return
        def operation(cancel, progress):
            cancel.check()
            if not device:
                return "drives", classic_core().detect_optical_drives(), None, ""
            if optical_drive_owner(device):
                return "busy", None, None, ""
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
            if state == "busy" or not self.auto_detect.isChecked() or self.drives.currentText() != device:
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
        self.disc_artwork = b""
        self.disc_meta_result = None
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
        if self._is_drive_busy_for_playback(device):
            self.media.job_failed(f"Stop direct CD playback on {device} before rescanning the disc.")
            return
        self.clear_disc()
        self.media.run_job("Task", lambda cancel, progress: classic_core().read_cd_toc(device), self.disc_loaded)

    def disc_loaded(self, toc):
        self.toc = toc
        self.disc_artwork = b""
        self.disc_meta_result = None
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
        if self._is_drive_busy_for_playback(toc["device"]):
            self.media.job_failed(f"Stop direct CD playback on {toc['device']} before checking disc metadata.")
            return
        def operation(cancel, progress):
            cancel.check()
            signature = disc_signature(toc)
            device = toc["device"]
            if disc_presence(device) != "ready" or disc_signature(classic_core().read_cd_toc(device)) != signature:
                raise RuntimeError("The disc changed since scanning; scan it again before lookup.")
            progress("Looking up disc metadata online; provider requests may continue until their timeouts.")
            result = classic_core().fetch_cd_metadata_and_art_full(toc["tracks"], toc["leadout_lba"])
            cancel.check()
            if disc_presence(device) != "ready" or disc_signature(classic_core().read_cd_toc(device)) != signature:
                raise RuntimeError("The disc changed during lookup; metadata was not applied.")
            if not isinstance(result, dict):
                raise RuntimeError("No CD metadata was returned by the online providers.")
            return result
        self.media.run_job("Task", operation, lambda result: self.display_metadata(toc, result))

    def display_metadata(self, toc, result):
        if self.toc is not toc:
            self.media.job_failed("The disc changed during lookup; metadata was not applied.")
            return
        artwork = result.get("art_bytes") or b""
        if not isinstance(artwork, bytes):
            self.media.job_failed("The online provider returned invalid artwork data.")
            return
        self.disc_artwork = b""
        self.disc_meta_result = None
        fields = [str(result.get(key) or "") for key in ("artist", "album", "year")]
        source = str(result.get("source") or "online provider")
        self.disc_metadata.setText(" - ".join(value for value in fields if value) or "No album information returned")
        titles = result.get("tracks") or []
        for row in range(self.table.rowCount()):
            self.table.setItem(row, 3, QTableWidgetItem(""))
        if len(titles) != len(toc["tracks"]):
            self.media.status.emit(f"Metadata from {source}: track count differs; titles and artwork were not applied.")
            return
        self.disc_artwork = artwork
        self.disc_meta_result = result
        for row, item in enumerate(titles):
            title = str(item.get("title") or "") if isinstance(item, dict) else ""
            self.table.setItem(row, 3, QTableWidgetItem(title))
        self.media.status.emit(f"Metadata loaded from {source}. Text is not written to ripped WAV files; available artwork can be embedded.")

    def _selected_tracks(self):
        if self.toc is None:
            return []
        return [
            track for row, track in enumerate(self.toc["tracks"])
            if self.table.item(row, 0) is not None and self.table.item(row, 0).checkState() == Qt.CheckState.Checked
        ]

    def play_selected(self):
        if self.toc is None:
            self.media.job_failed("Scan an audio CD first.")
            return
        tracks = self._selected_tracks()
        if not tracks:
            self.media.job_failed("Select at least one audio track.")
            return
        if self.play_cd_tracks is None:
            self.media.job_failed("Direct CD playback is not connected in this view.")
            return
        self.play_cd_tracks(self.toc, tracks, metadata=self.disc_meta_result, artwork=self.disc_artwork)

    def eject(self):
        device = self.drives.currentText()
        if not device:
            self.media.job_failed("Select an optical drive first.")
            return
        if self._is_drive_busy_for_playback(device) and self.release_drive is not None:
            self.release_drive(device)
        def completed(detail):
            self.clear_disc()
            self.media.status.emit(f"Ejected {device}: {detail}")
        self.media.run_job("Task", lambda cancel, progress: eject_disc(device), completed)

    def rip(self):
        if self.toc is None:
            self.media.job_failed("Scan an audio CD first.")
            return
        tracks = self._selected_tracks()
        if not tracks:
            self.media.job_failed("Select at least one audio track.")
            return
        toc, output = self.toc, self.output.text()
        if not output:
            self.media.job_failed("Choose an output folder first.")
            return
        if self._is_drive_busy_for_playback(toc["device"]):
            self.media.job_failed(f"Stop direct CD playback on {toc['device']} before starting a CD rip.")
            return
        save_log = self.save_log.isChecked() if self.save_log is not None else False
        autoload = self.autoload is not None and self.autoload.isChecked()
        use_c2 = self.c2 is not None and self.c2.isChecked()
        use_ctdb = self.ctdb is not None and self.ctdb.isChecked()
        read_offset = int(self.read_offset_spin.value())
        auto_eject = self.auto_eject is not None and self.auto_eject.isChecked()
        embed_art = self.embed_art is not None and self.embed_art.isChecked()
        artwork = self.disc_artwork if embed_art else b""
        def operation(cancel, progress):
            if embed_art and not artwork:
                progress("No CD artwork is available; ripping WAV tracks without artwork.")
            summary = rip_tracks(
                toc,
                tracks,
                output,
                cancel,
                progress,
                save_log=save_log,
                use_c2=use_c2,
                artwork=artwork,
                use_ctdb=use_ctdb,
                read_offset=read_offset,
            )
            if embed_art and not artwork:
                summary += " No artwork was available; tracks were ripped without artwork."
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
