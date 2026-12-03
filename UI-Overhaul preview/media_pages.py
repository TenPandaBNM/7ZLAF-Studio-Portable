"""Conversion and optical-disc pages for the Qt migration."""

import os
from pathlib import Path
import sys

import low_end_encoder as _low_end_encoder
from low_end_encoder import encoder_backend_notice_text
from PySide6.QtCore import QSettings, QStandardPaths, Qt, QTimer
from PySide6.QtGui import QPixmap
from PySide6.QtWidgets import (
    QCheckBox, QComboBox, QFileDialog, QFormLayout, QGridLayout, QHBoxLayout, QLabel,
    QLineEdit, QPushButton, QSpinBox, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget,
)

from media_services import (
    DEFAULT_ENCODER_BACKEND,
    ENCODER_BACKEND_CLASSIC,
    ENCODER_BACKEND_LOW_END,
    _cd_track_tags,
    classic_core,
    convert_folder,
    convert_track,
    disc_presence,
    disc_signature,
    eject_disc,
    load_audio_disc,
    lookup_conversion_metadata,
    normalize_encoder_backend,
    normalize_optical_device,
    optical_drive_owner,
    output_device_key,
    read_v5_metadata,
    rip_tracks,
    save_v5_metadata_copy,
)


def _backend_supports_profile_selection(backend: str | None) -> bool:
    fn = getattr(_low_end_encoder, "backend_supports_profile_selection", None)
    if callable(fn):
        return bool(fn(backend))
    try:
        return normalize_encoder_backend(backend) == ENCODER_BACKEND_CLASSIC
    except ValueError:
        return False


def _resolve_effective_encoder_profile(backend: str | None, stored_profile: str | None) -> str:
    fn = getattr(_low_end_encoder, "resolve_effective_encoder_profile", None)
    if callable(fn):
        return str(fn(backend, stored_profile))
    chosen = str(stored_profile or "Fast").strip() or "Fast"
    return chosen if _backend_supports_profile_selection(backend) else "Fast"


def music_folder():
    return QStandardPaths.writableLocation(QStandardPaths.StandardLocation.MusicLocation) or str(Path.home())


def output_folder():
    if os.name == "nt":
        try:
            import winreg
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\TenPandaBNM\7ZLAFStudio"):
                pass
        except FileNotFoundError:
            return music_folder()
        except OSError:
            pass
        get_default = getattr(classic_core(), "get_default_output_dir", None)
        if callable(get_default):
            return get_default()
    return music_folder()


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

    def set_device_inventory(self, devices):
        previous = self.devices.currentData()
        self.devices.blockSignals(True)
        self.devices.clear()
        self.devices.addItem("System Default (Shared)", "")
        count = 0
        for device in devices:
            if device.get("index") is not None or device.get("direct_alsa"):
                key = output_device_key(device)
                label = str(device.get("label") or device.get("name") or key)
                self.devices.addItem(label, key)
                count += 1
        index = self.devices.findData(previous)
        if index < 0 and previous:
            self.devices.addItem(f"Unavailable: {previous}", previous)
            index = self.devices.count() - 1
        self.devices.setCurrentIndex(max(0, index))
        self.devices.blockSignals(False)
        self.update_controls()
        return count

    def refresh_devices(self):
        def complete(devices):
            count = self.set_device_inventory(devices)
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


from PySide6.QtCore import QSignalBlocker
from PySide6.QtWidgets import QListWidget, QListWidgetItem
from media_services import (
    CD_READ_MODE_FAST,
    CD_READ_MODE_SECURE,
    CD_RIP_FORMAT_7ZLAF,
    CD_RIP_FORMAT_WAV,
    DEFAULT_CD_READ_MODE,
    DEFAULT_CD_RIP_FORMAT,
    OperationCancelled,
    cd_rip_output_filename,
    fetch_manual_result_artwork,
    get_encoder_backend_spec,
    normalize_cd_read_mode,
    normalize_cd_rip_format,
    search_online_metadata,
)


class ManualMetadataSearchWidget(QWidget):
    """Shared manual online metadata & cover-art search + preview + explicit chooser."""

    def __init__(
        self,
        media,
        *,
        mode: str,
        on_apply,
        default_query_fn=None,
        toc_fn=None,
        embed_art_fn=None,
        context_token_fn=None,
        prefix: str = "manual",
    ):
        super().__init__()
        self.media = media
        self.mode = mode
        self._on_apply = on_apply
        self._default_query_fn = default_query_fn
        self._toc_fn = toc_fn
        self._embed_art_fn = embed_art_fn
        self._context_token_fn = context_token_fn
        self.candidates: list[dict] = []
        self._results_context_token = None
        self._preview_token = 0
        self._pending_preview = None

        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 4, 0, 4)

        info = QLabel(
            "Manual online search queries metadata/artwork catalogues only (never uploads audio) "
            "and never applies the first hit automatically. Select a result to preview, then click Apply selected result."
        )
        info.setWordWrap(True)
        layout.addWidget(info)

        query_row = QHBoxLayout()
        self.query_edit = QLineEdit()
        self.query_edit.setObjectName(f"{prefix}ManualSearchQuery")
        self.query_edit.setPlaceholderText("Enter artist, album, or track title to search online...")
        self.query_edit.returnPressed.connect(self.run_search)
        query_row.addWidget(self.query_edit, 1)

        self.provider_combo = QComboBox()
        self.provider_combo.setObjectName(f"{prefix}ManualSearchProvider")
        if mode == "cd":
            self.provider_combo.addItem("iTunes + CD TOC Sources", "all")
            self.provider_combo.addItem("iTunes Albums", "itunes")
            self.provider_combo.addItem("MusicBrainz + Cover Art Archive", "musicbrainz")
            self.provider_combo.addItem("CD TOC Providers", "cd_sources")
        else:
            self.provider_combo.addItem("iTunes", "itunes")
            self.provider_combo.addItem("MusicBrainz + Cover Art Archive", "musicbrainz")
        query_row.addWidget(self.provider_combo)

        self.search_button = QPushButton("Search online")
        self.search_button.setObjectName(f"{prefix}ManualSearchButton")
        self.search_button.clicked.connect(self.run_search)
        query_row.addWidget(self.search_button)
        layout.addLayout(query_row)

        self.results_list = QListWidget()
        self.results_list.setObjectName(f"{prefix}ManualSearchResults")
        self.results_list.setMaximumHeight(130)
        self.results_list.currentRowChanged.connect(self._on_selection_changed)
        layout.addWidget(self.results_list)

        preview_row = QHBoxLayout()
        self.preview_art = QLabel("No cover preview loaded.")
        self.preview_art.setObjectName(f"{prefix}ManualSearchPreviewArt")
        self.preview_art.setMinimumSize(96, 96)
        self.preview_art.setMaximumSize(120, 120)
        self.preview_art.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.preview_art.setWordWrap(True)
        preview_row.addWidget(self.preview_art)

        self.preview_text = QLabel("No result selected.")
        self.preview_text.setObjectName(f"{prefix}ManualSearchPreviewText")
        self.preview_text.setTextFormat(Qt.TextFormat.PlainText)
        self.preview_text.setWordWrap(True)
        preview_row.addWidget(self.preview_text, 1)
        layout.addLayout(preview_row)

        self.apply_button = QPushButton("Apply selected result")
        self.apply_button.setObjectName(f"{prefix}ManualSearchApply")
        self.apply_button.setEnabled(False)
        self.apply_button.clicked.connect(self.apply_selected)
        layout.addWidget(self.apply_button)

        media.changed.connect(self._on_media_changed)
        self.update_buttons()

    def seed_default_query_if_empty(self):
        if not self.query_edit.text().strip() and self._default_query_fn is not None:
            suggested = str(self._default_query_fn() or "").strip()
            if suggested:
                self.query_edit.setText(suggested)

    def _embed_art_enabled(self) -> bool:
        if self._embed_art_fn is None:
            return True
        return bool(self._embed_art_fn())

    def _current_context_token(self):
        if self._context_token_fn is not None:
            return self._context_token_fn()
        if self.mode == "cd" and self._toc_fn is not None:
            toc = self._toc_fn()
            if isinstance(toc, dict) and toc.get("tracks"):
                return (str(toc.get("device") or ""), disc_signature(toc))
            return None
        return ""

    def clear_results(self, message: str = "No result selected."):
        self._preview_token += 1
        self._pending_preview = None
        self.candidates = []
        self._results_context_token = None
        with QSignalBlocker(self.results_list):
            self.results_list.clear()
            self.results_list.setCurrentRow(-1)
        self.preview_art.clear()
        self.preview_art.setText("No cover preview loaded.")
        self.preview_text.setText(message)
        self.update_buttons()

    def _on_media_changed(self):
        self.update_buttons()
        if self._pending_preview is not None and "ManualArtPreview" not in self.media.jobs and not self.media.closing:
            row, candidate, token = self._pending_preview
            self._pending_preview = None
            if token == self._preview_token and self.results_list.currentRow() == row:
                self._launch_preview_job(row, candidate, token)

    def update_buttons(self):
        busy = "Task" in self.media.jobs or "DiscMonitor" in self.media.jobs
        self.search_button.setEnabled(not busy)
        self.query_edit.setEnabled(not busy)
        self.provider_combo.setEnabled(not busy)
        self.results_list.setEnabled(not busy)
        has_selection = 0 <= self.results_list.currentRow() < len(self.candidates)
        self.apply_button.setEnabled((not busy) and has_selection)

    def selected_candidate(self) -> dict | None:
        row = self.results_list.currentRow()
        if 0 <= row < len(self.candidates):
            return self.candidates[row]
        return None

    @staticmethod
    def _format_candidate_row(candidate: dict, mode: str) -> str:
        artist = str(candidate.get("artist") or "Unknown artist")
        title = str(candidate.get("title") or "")
        album = str(candidate.get("album") or "Unknown album")
        year = str(candidate.get("year") or "Unknown year")
        source = str(candidate.get("source") or "Online")
        tracks = candidate.get("tracks") or []
        if mode == "single" and title:
            return f"{artist} - {title} | {album} ({year}) [{source}]"
        suffix = f" ({len(tracks)} tracks)" if tracks else ""
        return f"{artist} - {album} ({year}) [{source}]{suffix}"

    @staticmethod
    def _format_candidate_preview(candidate: dict, mode: str) -> str:
        lines = [f"Artist: {candidate.get('artist') or '(none)'}"]
        if mode == "single":
            lines.append(f"Title: {candidate.get('title') or '(none)'}")
        lines.append(f"Album: {candidate.get('album') or '(none)'}")
        lines.append(f"Year: {candidate.get('year') or '(none)'}")
        lines.append(f"Source: {candidate.get('source') or 'Online'}")
        tracks = candidate.get("tracks") or []
        if mode == "cd":
            if tracks:
                sample_titles = ", ".join(
                    str(t.get("title") or "") for t in tracks[:3] if isinstance(t, dict) and t.get("title")
                )
                extra = f" ({sample_titles}{'...' if len(tracks) > 3 else ''})" if sample_titles else ""
                lines.append(f"Tracklist: {len(tracks)} track titles{extra}")
            else:
                lines.append("Tracklist: Album-level metadata & artwork only")
        elif mode == "batch":
            lines.append("Batch apply: Overrides common Artist / Album / Year and cover art; preserves per-track titles.")
        return "\n".join(lines)

    def _render_preview_art(self, art_bytes: bytes, fallback_text: str):
        self.preview_art.clear()
        if art_bytes:
            pixmap = QPixmap()
            if pixmap.loadFromData(art_bytes):
                self.preview_art.setPixmap(
                    pixmap.scaled(
                        108,
                        108,
                        Qt.AspectRatioMode.KeepAspectRatio,
                        Qt.TransformationMode.SmoothTransformation,
                    )
                )
                return
        self.preview_art.setText(fallback_text)

    def run_search(self):
        query = self.query_edit.text().strip()
        if not query and self._default_query_fn is not None:
            query = str(self._default_query_fn() or "").strip()
            if query:
                self.query_edit.setText(query)
        provider = str(self.provider_combo.currentData() or "itunes")
        toc = self._toc_fn() if self._toc_fn is not None else None
        if not query and not (self.mode == "cd" and provider == "cd_sources" and toc is not None):
            self.media.job_failed("Enter an artist, album, or title search query first.")
            return

        self._preview_token += 1
        self._pending_preview = None
        expected_context = self._current_context_token()
        progress_warnings: list[str] = []

        def operation(cancel, progress):
            def _progress(msg):
                text = str(msg or "")
                if text.startswith("Warning:"):
                    progress_warnings.append(text)
                progress(text)

            return search_online_metadata(
                query,
                mode=self.mode,
                provider=provider,
                toc=toc,
                cancellation=cancel,
                progress=_progress,
            )

        def completed(results):
            if self._current_context_token() != expected_context:
                self.clear_results("Source or disc changed during manual search; run Search online again.")
                self.media.status.emit("Source or disc changed during manual search; stale results were ignored.")
                return
            self._results_context_token = expected_context
            self.candidates = []
            for raw in results or ():
                cand = dict(raw)
                cand["_context_token"] = expected_context
                self.candidates.append(cand)
            with QSignalBlocker(self.results_list):
                self.results_list.clear()
                for item in self.candidates:
                    self.results_list.addItem(QListWidgetItem(self._format_candidate_row(item, self.mode)))
                self.results_list.setCurrentRow(-1)
            self.preview_art.clear()
            self.preview_art.setText("Select a result to preview cover art.")
            warn_suffix = f" ({progress_warnings[-1]})" if progress_warnings else ""
            if self.candidates:
                self.preview_text.setText(
                    f"Found {len(self.candidates)} result(s). Select a result to preview metadata and cover art, "
                    f"then click Apply selected result.{warn_suffix}"
                )
                self.media.status.emit(
                    f"Manual search returned {len(self.candidates)} result(s). Select one and click Apply selected result.{warn_suffix}"
                )
            else:
                self.preview_text.setText(f"No matching online results were found.{warn_suffix}")
                self.media.status.emit(f"No matching online results were found.{warn_suffix}")
            self.update_buttons()

        self.media.run_job("Task", operation, completed)

    def _on_selection_changed(self, row: int):
        self._preview_token += 1
        token = self._preview_token
        self._pending_preview = None
        if not (0 <= row < len(self.candidates)):
            self.preview_text.setText("No result selected.")
            self.preview_art.clear()
            self.preview_art.setText("No cover preview loaded.")
            self.update_buttons()
            return

        candidate = self.candidates[row]
        self.preview_text.setText(self._format_candidate_preview(candidate, self.mode))
        self.update_buttons()

        if candidate.get("_art_fetched"):
            self._render_preview_art(
                candidate.get("_fetched_art") or b"",
                candidate.get("_art_note") or "No cover art available for this result.",
            )
            return

        has_art_source = bool(
            candidate.get("art_bytes")
            or candidate.get("art_urls")
            or candidate.get("art_url")
            or candidate.get("mb_release_id")
        )
        if not has_art_source:
            candidate["_art_fetched"] = True
            candidate["_fetched_art"] = b""
            candidate["_art_note"] = "No cover art listed for this result."
            self._render_preview_art(b"", candidate["_art_note"])
            return

        self._render_preview_art(b"", "Loading cover art preview...")
        if "ManualArtPreview" in self.media.jobs:
            self._pending_preview = (row, candidate, token)
            self.media.jobs["ManualArtPreview"].cancel()
            return
        self._launch_preview_job(row, candidate, token)

    def _launch_preview_job(self, row: int, candidate: dict, token: int):
        expected_context = candidate.get("_context_token", self._results_context_token)

        def operation(cancel, progress):
            try:
                art = fetch_manual_result_artwork(candidate, cancel, progress)
                return art, ""
            except OperationCancelled:
                raise
            except (OSError, RuntimeError, ValueError) as exc:
                return b"", str(exc)

        def completed(outcome):
            art_bytes, err_note = outcome
            candidate["_art_fetched"] = True
            candidate["_fetched_art"] = art_bytes or b""
            candidate["_art_error"] = err_note or ""
            candidate["_art_note"] = (
                f"Cover art unavailable ({err_note})"
                if err_note
                else "No valid cover art available for this result."
            )
            if (
                self._current_context_token() != expected_context
                or token != self._preview_token
                or self.results_list.currentRow() != row
            ):
                return
            self._render_preview_art(candidate["_fetched_art"], candidate["_art_note"])
            if err_note:
                self.media.status.emit(
                    f"Cover art preview failed ({err_note}); applying this result will apply text metadata only."
                )

        self.media.run_job("ManualArtPreview", operation, completed)

    def apply_selected(self):
        candidate = self.selected_candidate()
        if candidate is None:
            self.media.job_failed("Select a search result before clicking Apply selected result.")
            return
        expected_context = candidate.get("_context_token", self._results_context_token)
        if self._current_context_token() != expected_context:
            self.clear_results("Source or disc changed; run Search online again before applying.")
            self.media.job_failed("Source or disc changed since searching; stale manual result was not applied.")
            return
        embed_art = self._embed_art_enabled()
        if not embed_art:
            self._on_apply(dict(candidate), b"")
            return
        if candidate.get("_art_fetched"):
            art_err = str(candidate.get("_art_error") or "").strip()
            if art_err:
                warn_msg = f"Cover art preview failed ({art_err}); applied text metadata without online cover art."
                self.media.job_failed(warn_msg)
                self._on_apply(dict(candidate), b"")
                self.media.status.emit(warn_msg)
                return
            self._on_apply(dict(candidate), bytes(candidate.get("_fetched_art") or b""))
            return

        def operation(cancel, progress):
            try:
                return fetch_manual_result_artwork(candidate, cancel, progress), ""
            except OperationCancelled:
                raise
            except (OSError, RuntimeError, ValueError) as exc:
                return b"", str(exc)

        def completed(outcome):
            if self._current_context_token() != expected_context:
                self.clear_results("Source or disc changed during cover art download; stale result was not applied.")
                self.media.job_failed(
                    "Source or disc changed while downloading cover art; stale manual result was not applied."
                )
                return
            art_bytes, err_note = outcome
            candidate["_art_fetched"] = True
            candidate["_fetched_art"] = art_bytes or b""
            candidate["_art_error"] = err_note or ""
            candidate["_art_note"] = (
                f"Cover art unavailable ({err_note})"
                if err_note
                else "No valid cover art available for this result."
            )
            if self.selected_candidate() is candidate:
                self._render_preview_art(candidate["_fetched_art"], candidate["_art_note"])
            if err_note:
                warn_msg = f"Cover art download failed ({err_note}); applied text metadata without online cover art."
                self.media.job_failed(warn_msg)
                self._on_apply(dict(candidate), b"")
                self.media.status.emit(warn_msg)
                return
            self._on_apply(dict(candidate), bytes(art_bytes or b""))

        self.media.run_job("Task", operation, completed)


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
        form = QFormLayout()
        layout.addLayout(form)
        self.source = path_field(form, "Source folder" if batch else "Audio file", self.browse_source)
        self.output = path_field(form, "Output folder" if batch else "Output .7ZLAF file", self.browse_output)
        self.profile_label = QLabel("Compression profile")
        self.profile = QComboBox()
        self.profile.setObjectName("batchCompressionProfile" if batch else "singleCompressionProfile")
        self.profile.addItems(("Fast", "Aggressive", "Insane"))
        form.addRow(self.profile_label, self.profile)
        if hasattr(encoder_backend, "currentIndexChanged"):
            encoder_backend.currentIndexChanged.connect(self.refresh_encoder_notice)
        self.refresh_encoder_notice()
        self.recursive = QCheckBox("Include subfolders (existing outputs are skipped)")
        self.recursive.setChecked(True)
        if batch:
            layout.addWidget(self.recursive)
        self.title_entry, self.artist_entry = QLineEdit(), QLineEdit()
        self.album_entry, self.year_entry = QLineEdit(), QLineEdit()
        if not batch:
            form.addRow("Title override (optional)", self.title_entry)
            form.addRow("Artist override (optional)", self.artist_entry)
            form.addRow("Album override (optional)", self.album_entry)
            form.addRow("Year override (optional)", self.year_entry)
        else:
            for label, entry in (("Artist override", self.artist_entry), ("Album override", self.album_entry), ("Year override", self.year_entry)):
                form.addRow(label, entry)
                entry.setEnabled(bool(override_tags and override_tags.isChecked()))
                if override_tags is not None:
                    override_tags.toggled.connect(entry.setEnabled)
        self.artwork = path_field(form, "Album artwork (optional)", self.browse_artwork)
        self.lookup_artwork = None
        self.art_preview = QLabel("No replacement artwork selected; embedded/source-folder artwork is preserved.")
        self.art_preview.setWordWrap(True)
        layout.addWidget(self.art_preview)
        lookup_row = QHBoxLayout()
        self.lookup = QPushButton("Look up missing metadata and album art online")
        self.lookup.setObjectName("lookupBatchMetadata" if batch else "lookupSingleMetadata")
        self.lookup.clicked.connect(self.lookup_metadata)
        lookup_row.addWidget(self.lookup)
        self.manual_search_toggle = QPushButton("Manual online search...")
        self.manual_search_toggle.setObjectName("toggleBatchManualSearch" if batch else "toggleSingleManualSearch")
        self.manual_search_toggle.setCheckable(True)
        self.manual_search_toggle.toggled.connect(self._toggle_manual_search)
        lookup_row.addWidget(self.manual_search_toggle)
        layout.addLayout(lookup_row)
        self.manual_search = ManualMetadataSearchWidget(
            media,
            mode="batch" if batch else "single",
            on_apply=self.apply_manual_metadata,
            default_query_fn=self._default_manual_query,
            embed_art_fn=lambda: self.embed_art.isChecked() if self.embed_art is not None else True,
            context_token_fn=lambda: self.source.text().strip(),
            prefix="batch" if batch else "single",
        )
        self.manual_search.setVisible(False)
        layout.addWidget(self.manual_search)
        self.source.textChanged.connect(self._on_source_changed)
        self.artwork.textChanged.connect(self.clear_lookup_artwork)
        description = QLabel("Existing tags and artwork are copied when enabled in Settings. Choose a replacement cover, use exact missing-tag lookup, "
                             "or open Manual online search to preview multiple candidates and explicitly replace metadata/cover art. "
                             + ("Batch lookup and manual apply set common Artist/Album/Year and cover art while preserving per-track titles." if batch else "Single-track lookup fills missing album/year; manual search lets you choose any track/album match."))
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

    def _toggle_manual_search(self, checked: bool):
        self.manual_search.setVisible(checked)
        if checked:
            self.manual_search.seed_default_query_if_empty()

    def _default_manual_query(self) -> str:
        parts = [self.artist_entry.text().strip()]
        if self.batch:
            parts.append(self.album_entry.text().strip())
        else:
            parts.append(self.title_entry.text().strip() or self.album_entry.text().strip())
        joined = " ".join(p for p in parts if p).strip()
        if joined:
            return joined
        src = self.source.text().strip()
        if src:
            p = Path(src)
            return p.name if self.batch else p.stem
        return ""

    def apply_manual_metadata(self, candidate: dict, artwork: bytes):
        if self.batch:
            if self.override_tags is not None:
                self.override_tags.setChecked(True)
            for key, entry in (
                ("artist", self.artist_entry),
                ("album", self.album_entry),
                ("year", self.year_entry),
            ):
                entry.setText(str(candidate.get(key) or ""))
        else:
            for key, entry in (
                ("title", self.title_entry),
                ("artist", self.artist_entry),
                ("album", self.album_entry),
                ("year", self.year_entry),
            ):
                entry.setText(str(candidate.get(key) or ""))

        embed_art = self.embed_art.isChecked() if self.embed_art is not None else True
        if embed_art and artwork:
            if self.artwork.text():
                with QSignalBlocker(self.artwork):
                    self.artwork.clear()
            self.lookup_artwork = artwork
            pixmap = QPixmap()
            if pixmap.loadFromData(artwork):
                self.art_preview.setPixmap(
                    pixmap.scaled(
                        160,
                        160,
                        Qt.AspectRatioMode.KeepAspectRatio,
                        Qt.TransformationMode.SmoothTransformation,
                    )
                )
            else:
                self.art_preview.setText("Selected online cover art ready to embed.")
        else:
            self.lookup_artwork = None
            self.art_preview.clear()
            self.art_preview.setText(
                "Applied selected metadata without online cover art; local artwork path or source artwork will be used."
            )
        source = str(candidate.get("source") or "online search")
        if self.batch:
            self.media.status.emit(
                f"Applied manual metadata from {source} (per-track titles preserved). Review fields before conversion."
            )
        else:
            self.media.status.emit(f"Applied manual metadata from {source}. Review fields before conversion.")

    def update_buttons(self):
        self.start.setEnabled("Task" not in self.media.jobs)
        self.lookup.setEnabled("Task" not in self.media.jobs)
        self.manual_search.update_buttons()
        self.cancel.setEnabled("Task" in self.media.jobs or "ManualArtPreview" in self.media.jobs)

    def _on_source_changed(self):
        self.clear_lookup_artwork()
        self.manual_search.clear_results("Source changed; run Search online for the selected source.")

    def clear_lookup_artwork(self):
        self.lookup_artwork = None
        self.art_preview.clear()
        self.art_preview.setText("No downloaded cover selected; local artwork path or source artwork will be used.")

    def browse_artwork(self):
        value, _ = QFileDialog.getOpenFileName(self, "Select album artwork", music_folder(), "Images (*.png *.jpg *.jpeg *.webp *.bmp)")
        if value:
            self.artwork.setText(value)

    def conversion_tags(self):
        tags = {"artist": self.artist_entry.text().strip(), "album": self.album_entry.text().strip(), "year": self.year_entry.text().strip()}
        if not self.batch:
            tags["title"] = self.title_entry.text().strip()
        return tags

    def lookup_metadata(self):
        source = self.source.text().strip()
        if not source:
            self.media.job_failed("Select the source audio file or album folder before lookup.")
            return
        tags = self.conversion_tags()
        embed_art = self.embed_art.isChecked() if self.embed_art is not None else True
        def completed(result):
            if self.source.text().strip() != source:
                self.media.status.emit("Source changed during lookup; the result was not applied. Run lookup again.")
                return
            metadata, artwork = result
            if self.batch and self.override_tags is not None:
                self.override_tags.setChecked(True)
            for key, entry in (("artist", self.artist_entry), ("album", self.album_entry), ("year", self.year_entry)):
                entry.setText(str(metadata.get(key) or ""))
            if not self.batch:
                self.title_entry.setText(str(metadata.get("title") or ""))
            self.lookup_artwork = artwork or None
            if artwork:
                pixmap = QPixmap()
                if pixmap.loadFromData(artwork):
                    self.art_preview.setPixmap(pixmap.scaled(160, 160, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation))
            self.media.status.emit("Metadata/artwork lookup complete. Review the fields before conversion.")
        self.media.run_job("Task", lambda cancel, progress: lookup_conversion_metadata(source, self.batch, tags, embed_art, cancel, progress), completed)

    def browse_source(self):
        if self.batch:
            value = QFileDialog.getExistingDirectory(self, "Source album folder", music_folder())
        else:
            value, _ = QFileDialog.getOpenFileName(self, "Source audio file", music_folder(), "Audio files (*)")
        if value:
            self.source.setText(value)

    def browse_output(self):
        if self.batch:
            value = QFileDialog.getExistingDirectory(self, "Output folder", output_folder())
        else:
            value, _ = QFileDialog.getSaveFileName(self, "Save encoded audio", str(Path(output_folder()) / "Track.7ZLAF"), "7ZLAF audio (*.7ZLAF)")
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
        self.notice.setText(encoder_backend_notice_text(backend))
        supports_profile = _backend_supports_profile_selection(backend)
        if hasattr(self, "profile"):
            self.profile.setEnabled(supports_profile)
            self.profile.setToolTip(
                ""
                if supports_profile
                else "Compression profile selection applies only to Standard v5 (multi-core)."
            )
        if hasattr(self, "profile_label"):
            self.profile_label.setEnabled(supports_profile)

    def convert(self):
        source, output = self.source.text(), self.output.text()
        if not source or not output:
            self.media.job_failed("Select a source and output location first.")
            return
        try:
            encoder_backend = self.selected_encoder_backend()
        except ValueError as error:
            self.media.job_failed(str(error))
            return
        profile = _resolve_effective_encoder_profile(encoder_backend, self.profile.currentText())
        embed_art = self.embed_art.isChecked() if self.embed_art is not None else True
        artwork_path = self.artwork.text().strip()
        downloaded_art = self.lookup_artwork
        def artwork_bytes(cancel):
            cancel.check()
            return Path(artwork_path).read_bytes() if artwork_path and embed_art else downloaded_art if embed_art else None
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
            operation = lambda cancel, progress: convert_folder(source, output, profile, recursive, cancel, progress, embed_art=embed_art, tags=tags, return_outputs=True, online_missing=online_missing, encoder_backend=encoder_backend, **({"artwork_bytes": artwork_bytes(cancel)} if artwork_path or downloaded_art else {}))
            def completed(result):
                summary, outputs = result
                if autoload and outputs and self.add_to_queue is not None:
                    self.add_to_queue(outputs)
                self.media.status.emit(f"Conversion complete: {summary}")
        else:
            tags = self.conversion_tags()
            operation = lambda cancel, progress: convert_track(source, output, profile, cancel, progress, tags, embed_art=embed_art, encoder_backend=encoder_backend, **({"artwork_bytes": artwork_bytes(cancel)} if artwork_path or downloaded_art else {}))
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
        path, _ = QFileDialog.getSaveFileName(self, "Save edited copy", str(Path(output_folder()) / "Edited.7ZLAF"), "7ZLAF audio (*.7ZLAF)")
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
        auto_metadata=None,
        embed_art=None,
        ctdb=None,
        play_cd_tracks=None,
        sync_cd_queue=None,
        remove_cd_queue=None,
        drive_busy=None,
        release_drive=None,
        settings=None,
        encoder_backend=None,
        on_disc_state_changed=None,
    ):
        super().__init__()
        self.media, self.toc, self.save_log = media, None, save_log
        self.autoload, self.add_to_queue = autoload, add_to_queue
        self.c2, self.auto_eject, self.auto_detect, self.embed_art = c2, auto_eject, auto_detect, embed_art
        self.auto_metadata = auto_metadata
        self.ctdb = ctdb
        self.play_cd_tracks = play_cd_tracks
        self.sync_cd_queue = sync_cd_queue
        self.remove_cd_queue = remove_cd_queue
        self.drive_busy = drive_busy
        self.release_drive = release_drive
        self._settings = settings
        self.encoder_backend = encoder_backend
        self.on_disc_state_changed = on_disc_state_changed
        self.disc_artwork = b""
        self.disc_meta_result = None
        self.detected_signature = None
        self.monitor_error = ""
        self._disc_epoch = 0
        self._metadata_generation = 0
        self._metadata_source = "none"
        self._updating_metadata_ui = False
        layout = QVBoxLayout(self)
        title = QLabel("CD ripper")
        title.setObjectName("title")
        layout.addWidget(title)
        notice = QLabel(
            "Scan an audio CD to rip selected tracks to WAV or .7ZLAF v5 (direct CD playback is available in Media Player). "
            "Secure mode (default) re-reads and verifies sectors; Fast / Burst mode reads in one pass with no redundant re-reads (unverified). "
            "C2 error-pointer reads use Windows SCSI pass-through or Linux SG_IO on compatible drives, and unrecoverable sector errors stop without concealment.\n"
            "Online disc lookup and CTDB verification/repair send disc TOC data to external providers when enabled in Settings. "
            "Both WAV and .7ZLAF v5 rips apply resolved or manually edited track metadata, sanitized track filenames, and optional cover art."
        )
        notice.setWordWrap(True)
        layout.addWidget(notice)
        self.drives = QComboBox()
        layout.addWidget(self.drives)
        form = QFormLayout()
        self.read_mode = QComboBox()
        self.read_mode.setObjectName("cdReadMode")
        self.read_mode.addItem("Secure (re-read & verify sectors)", CD_READ_MODE_SECURE)
        self.read_mode.addItem("Fast / Burst (1-pass, no re-reads - not verified)", CD_READ_MODE_FAST)
        if settings is not None:
            saved_mode = settings.value("cd/read_mode", DEFAULT_CD_READ_MODE, type=str)
            try:
                norm_mode = normalize_cd_read_mode(saved_mode)
            except ValueError:
                norm_mode = DEFAULT_CD_READ_MODE
            mode_idx = self.read_mode.findData(norm_mode)
            if mode_idx >= 0:
                self.read_mode.setCurrentIndex(mode_idx)
        form.addRow("CD read mode", self.read_mode)
        self.output_format = QComboBox()
        self.output_format.setObjectName("cdOutputFormat")
        self.output_format.addItem("WAV (uncompressed PCM)", CD_RIP_FORMAT_WAV)
        self.output_format.addItem(".7ZLAF v5 (verified lossless)", CD_RIP_FORMAT_7ZLAF)
        if settings is not None:
            saved_fmt = settings.value("cd/output_format", DEFAULT_CD_RIP_FORMAT, type=str)
            try:
                norm_fmt = normalize_cd_rip_format(saved_fmt)
            except ValueError:
                norm_fmt = DEFAULT_CD_RIP_FORMAT
            fmt_idx = self.output_format.findData(norm_fmt)
            if fmt_idx >= 0:
                self.output_format.setCurrentIndex(fmt_idx)
        form.addRow("Output format", self.output_format)
        self.profile_label = QLabel("Compression profile (.7ZLAF)")
        self.profile = QComboBox()
        self.profile.setObjectName("cdCompressionProfile")
        self.profile.addItems(("Fast", "Aggressive", "Insane"))
        if settings is not None:
            saved_profile = settings.value("cd/compression_profile", "Fast", type=str)
            prof_idx = self.profile.findText(str(saved_profile or "Fast"))
            if prof_idx >= 0:
                self.profile.setCurrentIndex(prof_idx)
        form.addRow(self.profile_label, self.profile)
        self.output_label = QLabel("Save WAV tracks to")
        self.output = path_field(form, self.output_label, self.browse_output)
        self.output.setText(str(Path(output_folder()) / "7ZLAF CD Rips"))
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
            self.read_mode.currentIndexChanged.connect(
                lambda _idx: settings.setValue("cd/read_mode", self.selected_read_mode())
            )
            self.output_format.currentIndexChanged.connect(
                lambda _idx: settings.setValue("cd/output_format", self.selected_output_format())
            )
            self.profile.currentIndexChanged.connect(
                lambda _idx: settings.setValue("cd/compression_profile", self.profile.currentText())
            )
        form.addRow("Drive read offset", self.read_offset_spin)
        layout.addLayout(form)
        self.format_notice = QLabel()
        self.format_notice.setObjectName("cdFormatNotice")
        self.format_notice.setWordWrap(True)
        layout.addWidget(self.format_notice)
        row = QGridLayout()
        self.buttons = []
        self.rip_button = None
        button_specs = [
            ("Refresh drives", self.refresh_drives, ""),
            ("Load / scan audio CD", self.scan, "loadRipperCd"),
            ("Look up disc online", self.lookup_metadata, ""),
            ("Eject", self.eject, "ejectRipperCd"),
            ("Rip selected tracks to WAV", self.rip, "ripSelectedCdTracks"),
        ]
        for index, (text, callback, obj_name) in enumerate(button_specs):
            button = QPushButton(text)
            if obj_name:
                button.setObjectName(obj_name)
            if callback == self.rip:
                self.rip_button = button
            button.clicked.connect(callback)
            row.addWidget(button, index // 3, index % 3)
            self.buttons.append(button)
        self.manual_search_toggle = QPushButton("Manual online search...")
        self.manual_search_toggle.setObjectName("toggleCdManualSearch")
        self.manual_search_toggle.setCheckable(True)
        self.manual_search_toggle.toggled.connect(self._toggle_manual_search)
        row.addWidget(self.manual_search_toggle, 1, 2)
        layout.addLayout(row)
        self.manual_search = ManualMetadataSearchWidget(
            media,
            mode="cd",
            on_apply=self.apply_manual_metadata,
            default_query_fn=self._default_manual_query,
            toc_fn=lambda: self.toc,
            embed_art_fn=lambda: self.embed_art.isChecked() if self.embed_art is not None else True,
            context_token_fn=lambda: (
                (str(self.toc.get("device") or ""), disc_signature(self.toc))
                if isinstance(self.toc, dict) and self.toc.get("tracks")
                else None
            ),
            prefix="cd",
        )
        self.manual_search.setVisible(False)
        layout.addWidget(self.manual_search)
        self.read_mode.currentIndexChanged.connect(self._update_format_ui)
        self.output_format.currentIndexChanged.connect(self._update_format_ui)
        self.profile.currentIndexChanged.connect(self._update_format_ui)
        if hasattr(encoder_backend, "currentIndexChanged"):
            encoder_backend.currentIndexChanged.connect(self._update_format_ui)
        self._update_format_ui()
        meta_bar = QHBoxLayout()
        self.artist_entry = QLineEdit()
        self.artist_entry.setObjectName("cdArtistEdit")
        self.artist_entry.setPlaceholderText("Artist (editable)")
        self.album_entry = QLineEdit()
        self.album_entry.setObjectName("cdAlbumEdit")
        self.album_entry.setPlaceholderText("Album (editable)")
        self.year_entry = QLineEdit()
        self.year_entry.setObjectName("cdYearEdit")
        self.year_entry.setPlaceholderText("Year")
        self.year_entry.setMaximumWidth(96)
        meta_bar.addWidget(QLabel("Artist"))
        meta_bar.addWidget(self.artist_entry, 2)
        meta_bar.addWidget(QLabel("Album"))
        meta_bar.addWidget(self.album_entry, 2)
        meta_bar.addWidget(QLabel("Year"))
        meta_bar.addWidget(self.year_entry)
        layout.addLayout(meta_bar)
        self.disc_metadata = QLabel("No online disc metadata loaded.")
        self.disc_metadata.setTextFormat(Qt.TextFormat.PlainText)
        self.disc_metadata.setWordWrap(True)
        layout.addWidget(self.disc_metadata)
        self.table = QTableWidget(0, 4)
        self.table.setHorizontalHeaderLabels(("Rip", "Track", "Duration", "Track title"))
        self.table.horizontalHeader().setStretchLastSection(True)
        self.table.setEditTriggers(
            QTableWidget.EditTrigger.DoubleClicked
            | QTableWidget.EditTrigger.EditKeyPressed
            | QTableWidget.EditTrigger.SelectedClicked
        )
        layout.addWidget(self.table)
        self.artist_entry.textChanged.connect(self._on_manual_field_changed)
        self.album_entry.textChanged.connect(self._on_manual_field_changed)
        self.year_entry.textChanged.connect(self._on_manual_field_changed)
        self.table.itemChanged.connect(self._on_table_item_changed)
        self.cancel_button = QPushButton("Cancel operation")
        self.cancel_button.setObjectName("cancelDiscOperation")
        self.cancel_button.setEnabled(False)
        self.cancel_button.clicked.connect(media.cancel_jobs)
        layout.addWidget(self.cancel_button)
        media.changed.connect(self.update_buttons)
        self.drives.currentIndexChanged.connect(self.drive_changed)
        self.monitor_timer = QTimer(self)
        self.monitor_timer.setInterval(5000)
        self.monitor_timer.timeout.connect(self.poll_disc)
        self.monitor_timer.start()
        if auto_detect is not None:
            auto_detect.toggled.connect(self.auto_detection_changed)
        if auto_metadata is not None:
            auto_metadata.toggled.connect(self.auto_metadata_changed)

    def _notify_disc_state_changed(self):
        if callable(self.on_disc_state_changed):
            self.on_disc_state_changed()

    def _auto_load_enabled(self) -> bool:
        return bool(self.auto_detect is not None and self.auto_detect.isChecked())

    def _auto_metadata_enabled(self) -> bool:
        if self.auto_metadata is not None:
            return bool(self.auto_metadata.isChecked())
        return True

    def _make_editable_title_item(self, text: str = "") -> QTableWidgetItem:
        item = QTableWidgetItem(str(text or ""))
        item.setFlags(Qt.ItemFlag.ItemIsEnabled | Qt.ItemFlag.ItemIsSelectable | Qt.ItemFlag.ItemIsEditable)
        return item

    def _make_readonly_item(self, text: str) -> QTableWidgetItem:
        item = QTableWidgetItem(str(text or ""))
        item.setFlags(Qt.ItemFlag.ItemIsEnabled | Qt.ItemFlag.ItemIsSelectable)
        return item

    def _on_manual_field_changed(self, _text: str):
        if self._updating_metadata_ui or self.toc is None:
            return
        self._apply_inline_manual_edits()

    def _on_table_item_changed(self, item: QTableWidgetItem):
        if self._updating_metadata_ui or self.toc is None or item is None or item.column() != 3:
            return
        self._apply_inline_manual_edits()

    def _apply_inline_manual_edits(self):
        if self.toc is None:
            return
        self._metadata_generation += 1
        self._metadata_source = "manual"
        self.detected_signature = disc_signature(self.toc)
        artist = self.artist_entry.text().strip()
        album = self.album_entry.text().strip()
        year = self.year_entry.text().strip()
        prior_source = (
            str(self.disc_meta_result.get("source") or "").strip()
            if isinstance(self.disc_meta_result, dict)
            else ""
        )
        tracks_meta = []
        any_title = False
        for row, track in enumerate(self.toc["tracks"]):
            cell = self.table.item(row, 3)
            title_val = cell.text().strip() if cell is not None else ""
            if title_val:
                any_title = True
            tracks_meta.append({"track": int(track["track"]), "title": title_val})
        if any((artist, album, year, any_title, self.disc_artwork)):
            self.disc_meta_result = {
                "artist": artist,
                "album": album,
                "year": year,
                "source": prior_source or "Manual edit",
                "tracks": tracks_meta,
                "art_bytes": self.disc_artwork,
                "manual_override": True,
            }
            fields = [v for v in (artist, album, year) if v]
            self.disc_metadata.setText(" - ".join(fields) or "Manual track metadata edited")
        else:
            self.disc_meta_result = {
                "artist": "",
                "album": "",
                "year": "",
                "source": "Manual edit",
                "tracks": tracks_meta,
                "art_bytes": b"",
                "manual_override": True,
            }
            self.disc_metadata.setText("Manual metadata cleared.")
        self._sync_queue_for_current_disc(only_if_present=True)
        self._notify_disc_state_changed()

    def _sync_queue_for_current_disc(self, *, only_if_present: bool = False):
        if self.toc is None or self.sync_cd_queue is None:
            return
        self.sync_cd_queue(
            self.toc,
            self.toc["tracks"],
            metadata=self.disc_meta_result,
            artwork=self.disc_artwork,
            only_if_present=only_if_present,
        )

    def _toggle_manual_search(self, checked: bool):
        self.manual_search.setVisible(checked)
        if checked:
            self.manual_search.seed_default_query_if_empty()

    def _default_manual_query(self) -> str:
        parts = [self.artist_entry.text().strip(), self.album_entry.text().strip()]
        joined = " ".join(p for p in parts if p).strip()
        if joined:
            return joined
        if isinstance(self.disc_meta_result, dict):
            fallback = [
                str(self.disc_meta_result.get("artist") or "").strip(),
                str(self.disc_meta_result.get("album") or "").strip(),
            ]
            return " ".join(p for p in fallback if p).strip()
        return ""

    def apply_manual_metadata(self, candidate: dict, artwork: bytes):
        if self.toc is None:
            self.media.job_failed("Scan an audio CD before applying manual disc metadata.")
            return
        self._metadata_generation += 1
        self._metadata_source = "manual"
        self.detected_signature = disc_signature(self.toc)
        artist = str(candidate.get("artist") or "").strip()
        album = str(candidate.get("album") or "").strip()
        year = str(candidate.get("year") or "").strip()
        source = str(candidate.get("source") or "Manual search").strip()
        cand_tracks = candidate.get("tracks") or []
        matching_tracks = (
            list(cand_tracks)
            if isinstance(cand_tracks, list) and len(cand_tracks) == len(self.toc["tracks"])
            else []
        )
        applied = {
            "artist": artist,
            "album": album,
            "year": year,
            "source": source,
            "tracks": matching_tracks,
            "art_bytes": artwork or b"",
            "manual_override": True,
        }
        self.disc_meta_result = applied
        self.disc_artwork = artwork or b""
        fields = [value for value in (artist, album, year) if value]
        self.disc_metadata.setText(" - ".join(fields) or "Manual metadata applied")
        self._updating_metadata_ui = True
        try:
            self.artist_entry.setText(artist)
            self.album_entry.setText(album)
            self.year_entry.setText(year)
            for row in range(self.table.rowCount()):
                title_text = ""
                if row < len(matching_tracks) and isinstance(matching_tracks[row], dict):
                    title_text = str(matching_tracks[row].get("title") or "")
                self.table.setItem(row, 3, self._make_editable_title_item(title_text))
        finally:
            self._updating_metadata_ui = False
        self._sync_queue_for_current_disc(only_if_present=True)
        self._notify_disc_state_changed()
        track_note = (
            f"with {len(matching_tracks)} track titles"
            if matching_tracks
            else "(album-level metadata/artwork; previous track titles cleared)"
        )
        self.media.status.emit(f"Applied manual disc metadata from {source} {track_note}.")

    def selected_read_mode(self) -> str:
        return normalize_cd_read_mode(self.read_mode.currentData())

    def selected_output_format(self) -> str:
        return normalize_cd_rip_format(self.output_format.currentData())

    def selected_encoder_backend(self) -> str:
        if self.encoder_backend is not None:
            if hasattr(self.encoder_backend, "currentData"):
                return normalize_encoder_backend(self.encoder_backend.currentData())
            if callable(self.encoder_backend):
                return normalize_encoder_backend(self.encoder_backend())
            return normalize_encoder_backend(self.encoder_backend)
        if self._settings is not None:
            saved = self._settings.value("conversion/encoder_backend", DEFAULT_ENCODER_BACKEND, type=str)
            try:
                return normalize_encoder_backend(saved)
            except ValueError:
                return DEFAULT_ENCODER_BACKEND
        return DEFAULT_ENCODER_BACKEND

    def _profile_should_be_enabled(self, *, busy: bool) -> bool:
        if busy or self.selected_output_format() != CD_RIP_FORMAT_7ZLAF:
            return False
        try:
            backend = self.selected_encoder_backend()
        except ValueError:
            return False
        return _backend_supports_profile_selection(backend)

    def _update_format_ui(self, *_args):
        is_7zlaf = self.selected_output_format() == CD_RIP_FORMAT_7ZLAF
        is_fast_read = self.selected_read_mode() == CD_READ_MODE_FAST
        busy = "Task" in self.media.jobs or "DiscMonitor" in self.media.jobs
        profile_enabled = self._profile_should_be_enabled(busy=busy)
        self.profile.setEnabled(profile_enabled)
        self.profile_label.setEnabled(profile_enabled)
        if is_7zlaf and not profile_enabled and not busy:
            self.profile.setToolTip("Compression profile selection applies only to Standard v5 (multi-core).")
        else:
            self.profile.setToolTip("")
        self.output_label.setText("Save .7ZLAF tracks to" if is_7zlaf else "Save WAV tracks to")
        if self.rip_button is not None:
            self.rip_button.setText("Rip selected tracks to .7ZLAF" if is_7zlaf else "Rip selected tracks to WAV")
        read_clause = (
            " Read mode: Fast / Burst performs a single pass with no redundant sector re-reads (CD read is not verified unless CTDB matches); short or failed reads still abort without concealment."
            if is_fast_read
            else ""
        )
        if is_7zlaf:
            try:
                backend = self.selected_encoder_backend()
                backend_label = get_encoder_backend_spec(backend).short_label
            except (KeyError, ValueError):
                backend = DEFAULT_ENCODER_BACKEND
                backend_label = DEFAULT_ENCODER_BACKEND
            eff_profile = _resolve_effective_encoder_profile(backend, self.profile.currentText())
            self.format_notice.setText(
                f"Output: verified lossless .7ZLAF v5 ({eff_profile} profile, {backend_label} backend from Settings > Conversion). "
                "Exact PCM SHA-256, resolved track metadata, and optional artwork are verified against the staged WAV before publishing; existing files are never overwritten."
                + read_clause
            )
        else:
            self.format_notice.setText(
                "Output: uncompressed 16-bit/44.1 kHz WAV with resolved ID3v2 track metadata and optional artwork. Existing files are never overwritten."
                + read_clause
            )

    def update_buttons(self):
        busy = "Task" in self.media.jobs or "DiscMonitor" in self.media.jobs
        for button in self.buttons:
            button.setEnabled(not busy)
        self.drives.setEnabled(not busy)
        self.read_mode.setEnabled(not busy)
        self.output_format.setEnabled(not busy)
        self.read_offset_spin.setEnabled(not busy)
        profile_enabled = self._profile_should_be_enabled(busy=busy)
        self.profile.setEnabled(profile_enabled)
        self.profile_label.setEnabled(profile_enabled)
        self.artist_entry.setEnabled(not busy)
        self.album_entry.setEnabled(not busy)
        self.year_entry.setEnabled(not busy)
        self.cancel_button.setEnabled(busy or "ManualArtPreview" in self.media.jobs)
        self.manual_search.update_buttons()
        self._notify_disc_state_changed()

    def _is_drive_busy_for_playback(self, device: str) -> bool:
        if not device:
            return False
        if self.drive_busy is not None and self.drive_busy(device):
            return True
        return optical_drive_owner(device) == "direct CD playback"

    def select_drive(self, device: str):
        target = str(device or "").strip()
        if not target or self.drives.currentText() == target:
            return
        idx = self.drives.findText(target)
        if idx >= 0:
            self.drives.setCurrentIndex(idx)

    def drive_changed(self):
        self.detected_signature = None
        self.monitor_error = ""
        self.clear_disc()

    def auto_detection_changed(self, enabled):
        if enabled:
            if self.toc is not None:
                self._sync_queue_for_current_disc(only_if_present=False)
            else:
                self.detected_signature = None
                self.poll_disc()

    def auto_metadata_changed(self, enabled):
        if not enabled:
            if "AutoCdLookup" in self.media.jobs:
                self.media.jobs["AutoCdLookup"].cancel()
            return
        if self.toc is not None and self.disc_meta_result is None and self._metadata_source != "manual":
            self._start_auto_lookup_for_toc(self.toc, self._metadata_generation)

    def poll_disc(self):
        if self.media.closing or self.media.jobs:
            return
        device, previous = self.drives.currentText(), self.detected_signature
        expected_epoch = self._disc_epoch
        want_online_meta = self._auto_metadata_enabled()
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
                if not want_online_meta:
                    return "new_offline", toc, None, ""
                progress(f"New audio CD detected in {device}; looking up metadata online.")
                lookup_error = ""
                try:
                    metadata = classic_core().fetch_cd_metadata_and_art_full(toc["tracks"], toc["leadout_lba"])
                except (OSError, RuntimeError, ValueError) as exc:
                    metadata = None
                    lookup_error = f"Online CD metadata lookup failed: {exc}"
                cancel.check()
                if disc_presence(device) != "ready" or disc_signature(classic_core().read_cd_toc(device)) != signature:
                    return "changed", None, None, ""
                if not isinstance(metadata, dict) and not lookup_error:
                    lookup_error = "No CD metadata was returned by the online providers."
                return "new", toc, metadata, lookup_error
            except (OSError, RuntimeError, ValueError) as error:
                return "error", None, None, str(error)
        def completed(result):
            state, toc, metadata, error = result
            if state == "busy" or self._disc_epoch != expected_epoch or self.drives.currentText() != device:
                return
            if state == "drives":
                if toc:
                    self.drives.addItems(toc)
                    self._notify_disc_state_changed()
                    self.media.status.emit(f"Found {len(toc)} optical drives; monitoring {toc[0]}.")
                    if not self.media.closing:
                        QTimer.singleShot(0, self.poll_disc)
                return
            if state == "error":
                if error != self.monitor_error:
                    self.monitor_error = error
                    self.media.status.emit(f"Automatic CD detection failed: {error}")
                return
            self.monitor_error = ""
            if state == "empty":
                if self.detected_signature is not None or self.toc is not None:
                    self.detected_signature = None
                    self.clear_disc(device=device)
                    self.media.status.emit("Audio CD removed.")
            elif state in ("new", "new_offline"):
                sig = disc_signature(toc)
                self.detected_signature = sig
                if self.toc is not None and disc_signature(self.toc) == sig and self._metadata_source == "manual":
                    if self._auto_load_enabled():
                        self._sync_queue_for_current_disc(only_if_present=False)
                    return
                self.disc_loaded(toc, auto_queue=self._auto_load_enabled())
                if state == "new" and self._auto_metadata_enabled():
                    if error:
                        self.media.job_failed(error)
                    else:
                        self.display_metadata(toc, metadata, source_kind="auto")
        self.media.run_job("DiscMonitor", operation, completed)

    def _cancel_disc_lookup_jobs(self):
        for job_name in ("AutoCdLookup", "DiscMonitor", "ManualMetadataSearch", "ManualArtPreview"):
            worker = self.media.jobs.get(job_name)
            if worker is not None:
                worker.cancel()

    def clear_disc(self, device: str | None = None):
        target_device = device or (
            str(self.toc["device"]) if isinstance(self.toc, dict) and self.toc.get("device") else ""
        )
        self._disc_epoch += 1
        self._metadata_generation += 1
        self._metadata_source = "none"
        self.toc = None
        self.disc_artwork = b""
        self.disc_meta_result = None
        self._updating_metadata_ui = True
        try:
            self.artist_entry.clear()
            self.album_entry.clear()
            self.year_entry.clear()
            self.table.setRowCount(0)
        finally:
            self._updating_metadata_ui = False
        self.disc_metadata.setText("No online disc metadata loaded.")
        self.manual_search.clear_results("No disc loaded; scan an audio CD before searching.")
        if target_device and self.remove_cd_queue is not None:
            self.remove_cd_queue(target_device)
        self._notify_disc_state_changed()

    def browse_output(self):
        folder = QFileDialog.getExistingDirectory(self, "Save ripped tracks", output_folder())
        if folder:
            self.output.setText(folder)

    def refresh_drives(self):
        def completed(drives):
            self.drives.blockSignals(True)
            self.drives.clear()
            self.drives.addItems(drives)
            self.drives.blockSignals(False)
            self.detected_signature = None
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
        self._cancel_disc_lookup_jobs()
        self.clear_disc(device=device)
        expected_epoch = self._disc_epoch
        self.media.run_job(
            "Task",
            lambda cancel, progress: load_audio_disc(device, cancel, progress),
            lambda toc: self._on_scan_completed(toc, expected_epoch=expected_epoch, expected_device=device),
        )

    def _on_scan_completed(self, toc, *, expected_epoch: int | None = None, expected_device: str | None = None):
        if expected_epoch is not None and self._disc_epoch != expected_epoch:
            return
        if expected_device is not None and self.drives.currentText() != expected_device:
            return
        self.detected_signature = disc_signature(toc)
        self.disc_loaded(toc, auto_queue=self._auto_load_enabled())
        if self._auto_metadata_enabled():
            self._start_auto_lookup_for_toc(toc, self._metadata_generation)

    def load_or_play_from_player(self, *, play_immediately: bool = False):
        device = self.drives.currentText()
        if not device:
            self.media.job_failed("Refresh and select an optical drive first.")
            return
        cached = self.toc if self.toc is not None and normalize_optical_device(self.toc.get("device")) == normalize_optical_device(device) else None
        if cached is not None and (play_immediately or self._is_drive_busy_for_playback(device)):
            if play_immediately:
                if self.play_cd_tracks is None:
                    self.media.job_failed("Direct CD playback is not connected in this view.")
                    return
                self.play_cd_tracks(cached, cached["tracks"], metadata=self.disc_meta_result, artwork=self.disc_artwork)
            else:
                self._sync_queue_for_current_disc(only_if_present=False)
                self.media.status.emit(f"Loaded {len(cached['tracks'])} CD tracks from {device} into player queue.")
            self._notify_disc_state_changed()
            return
        if not play_immediately and self._is_drive_busy_for_playback(device):
            self.media.job_failed(f"Direct CD playback is already active on {device}.")
            return
        if play_immediately and self._is_drive_busy_for_playback(device) and self.release_drive is not None:
            self.release_drive(device)
        self._cancel_disc_lookup_jobs()
        self._disc_epoch += 1
        expected_epoch = self._disc_epoch

        def completed(toc):
            if self._disc_epoch != expected_epoch or self.drives.currentText() != device:
                return
            self.detected_signature = disc_signature(toc)
            if cached is not None and self.toc is cached and disc_signature(cached) == self.detected_signature:
                self._sync_queue_for_current_disc(only_if_present=False)
                self.media.status.emit(f"Loaded {len(cached['tracks'])} CD tracks from {device} into player queue.")
                self._notify_disc_state_changed()
                return
            self.clear_disc(device=device)
            self.disc_loaded(toc, auto_queue=not play_immediately)
            if play_immediately and self.play_cd_tracks is not None:
                self.play_cd_tracks(toc, toc["tracks"], metadata=self.disc_meta_result, artwork=self.disc_artwork)
            if self._auto_metadata_enabled():
                self._start_auto_lookup_for_toc(toc, self._metadata_generation)

        self.media.run_job("Task", lambda cancel, progress: load_audio_disc(device, cancel, progress), completed)

    def _start_auto_lookup_for_toc(self, toc, expected_generation: int):
        expected_sig = disc_signature(toc)
        expected_epoch = self._disc_epoch
        device = toc["device"]
        if "AutoCdLookup" in self.media.jobs or self.media.closing:
            return

        def operation(cancel, progress):
            cancel.check()
            if not self._is_drive_busy_for_playback(device):
                if disc_presence(device) != "ready" or disc_signature(classic_core().read_cd_toc(device)) != expected_sig:
                    return "changed", None, ""
            progress("Looking up disc metadata and cover art online...")
            try:
                result = classic_core().fetch_cd_metadata_and_art_full(toc["tracks"], toc["leadout_lba"])
            except (OSError, RuntimeError, ValueError) as exc:
                return "failed", None, f"Online CD metadata lookup failed: {exc}"
            cancel.check()
            if not self._is_drive_busy_for_playback(device):
                if disc_presence(device) != "ready" or disc_signature(classic_core().read_cd_toc(device)) != expected_sig:
                    return "changed", None, ""
            if not isinstance(result, dict):
                return "failed", None, "No CD metadata was returned by the online providers."
            return "ok", result, ""

        def completed(outcome):
            status, result, err_msg = outcome
            if self._disc_epoch != expected_epoch:
                return
            if not self._auto_metadata_enabled():
                self.media.status.emit("Automatic online CD metadata lookup was disabled; ignored in-flight result.")
                return
            if self.toc is None or disc_signature(self.toc) != expected_sig:
                return
            if self._metadata_source == "manual" or self._metadata_generation != expected_generation:
                self.media.status.emit("Kept manually selected CD metadata; ignored late automatic lookup result.")
                return
            if status == "changed":
                return
            if status == "failed":
                self.media.job_failed(err_msg)
                return
            self.display_metadata(self.toc, result, source_kind="auto")

        self.media.run_job("AutoCdLookup", operation, completed)

    def disc_loaded(self, toc, *, auto_queue: bool = False):
        self._metadata_generation += 1
        self._metadata_source = "none"
        self.toc = toc
        self.disc_artwork = b""
        self.disc_meta_result = None
        self.manual_search.clear_results("New disc scanned; run Search online to choose a release.")
        self._updating_metadata_ui = True
        try:
            self.artist_entry.clear()
            self.album_entry.clear()
            self.year_entry.clear()
            self.table.setRowCount(len(toc["tracks"]))
            for row, track in enumerate(toc["tracks"]):
                check = QTableWidgetItem()
                check.setFlags(Qt.ItemFlag.ItemIsEnabled | Qt.ItemFlag.ItemIsUserCheckable)
                check.setCheckState(Qt.CheckState.Checked)
                self.table.setItem(row, 0, check)
                self.table.setItem(row, 1, self._make_readonly_item(str(track["track"])))
                seconds = int(track["duration"])
                self.table.setItem(row, 2, self._make_readonly_item(f"{seconds // 60}:{seconds % 60:02d}"))
                self.table.setItem(row, 3, self._make_editable_title_item(""))
        finally:
            self._updating_metadata_ui = False
        self.disc_metadata.setText("No online disc metadata loaded.")
        if auto_queue:
            self._sync_queue_for_current_disc()
        self._notify_disc_state_changed()
        self.media.status.emit(f"Scanned {len(toc['tracks'])} audio tracks.")

    def lookup_metadata(self):
        if self.toc is None:
            self.media.job_failed("Scan an audio CD before looking up its metadata.")
            return
        toc = self.toc
        expected_epoch = self._disc_epoch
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
        def completed(result):
            if self._disc_epoch != expected_epoch or self.toc is not toc:
                return
            self.display_metadata(toc, result, source_kind="lookup")
        self.media.run_job("Task", operation, completed)

    def display_metadata(self, toc, result, *, source_kind: str = "lookup"):
        if self.toc is not toc:
            self.media.job_failed("The disc changed during lookup; metadata was not applied.")
            return
        if source_kind == "auto" and self._metadata_source == "manual":
            return
        artwork = result.get("art_bytes") or b""
        if not isinstance(artwork, bytes):
            self.media.job_failed("The online provider returned invalid artwork data.")
            return
        self.disc_artwork = b""
        self.disc_meta_result = None
        artist = str(result.get("artist") or "").strip()
        album = str(result.get("album") or "").strip()
        year = str(result.get("year") or "").strip()
        fields = [artist, album, year]
        source = str(result.get("source") or "online provider")
        self.disc_metadata.setText(" - ".join(value for value in fields if value) or "No album information returned")
        titles = result.get("tracks") or []
        self._updating_metadata_ui = True
        try:
            self.artist_entry.clear()
            self.album_entry.clear()
            self.year_entry.clear()
            for row in range(self.table.rowCount()):
                self.table.setItem(row, 3, self._make_editable_title_item(""))
        finally:
            self._updating_metadata_ui = False
        if len(titles) != len(toc["tracks"]):
            self._sync_queue_for_current_disc(only_if_present=True)
            self._notify_disc_state_changed()
            self.media.status.emit(f"Metadata from {source}: track count differs; titles and artwork were not applied.")
            return
        self.disc_artwork = artwork
        self.disc_meta_result = result
        self._metadata_source = source_kind
        self._updating_metadata_ui = True
        try:
            self.artist_entry.setText(artist)
            self.album_entry.setText(album)
            self.year_entry.setText(year)
            for row, item in enumerate(titles):
                title = str(item.get("title") or "") if isinstance(item, dict) else ""
                self.table.setItem(row, 3, self._make_editable_title_item(title))
        finally:
            self._updating_metadata_ui = False
        self._sync_queue_for_current_disc(only_if_present=not (source_kind == "auto" and self._auto_load_enabled()))
        self._notify_disc_state_changed()
        if self.selected_output_format() == CD_RIP_FORMAT_7ZLAF:
            self.media.status.emit(
                f"Metadata loaded from {source}. Track tags and available artwork will be embedded in ripped .7ZLAF files."
            )
        else:
            self.media.status.emit(
                f"Metadata loaded from {source}. Track tags, filenames, and available artwork will be embedded in ripped WAV files."
            )

    def _selected_tracks(self):
        if self.toc is None:
            return []
        return [
            track for row, track in enumerate(self.toc["tracks"])
            if self.table.item(row, 0) is not None and self.table.item(row, 0).checkState() == Qt.CheckState.Checked
        ]

    def eject(self):
        device = self.drives.currentText()
        if not device:
            self.media.job_failed("Select an optical drive first.")
            return
        prev_toc = (
            self.toc
            if isinstance(self.toc, dict)
            and normalize_optical_device(self.toc.get("device")) == normalize_optical_device(device)
            else None
        )
        self._cancel_disc_lookup_jobs()
        if self._is_drive_busy_for_playback(device) and self.release_drive is not None:
            self.release_drive(device)
        self.detected_signature = None
        self.clear_disc(device=device)

        def operation(cancel, progress):
            try:
                return ("ok", eject_disc(device))
            except Exception as exc:
                return ("err", str(exc) or type(exc).__name__)

        def completed(outcome):
            kind, detail = outcome
            if kind == "err":
                if self.toc is None and prev_toc is not None:
                    self.disc_loaded(prev_toc, auto_queue=False)
                self.media.job_failed(detail)
                return
            self.detected_signature = None
            self.clear_disc(device=device)
            self.media.status.emit(f"Ejected {device}: {detail}")

        self.media.run_job("Task", operation, completed)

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
        read_mode = self.selected_read_mode()
        output_format = self.selected_output_format()
        is_7zlaf = output_format == CD_RIP_FORMAT_7ZLAF
        encoder_backend = self.selected_encoder_backend()
        profile = _resolve_effective_encoder_profile(encoder_backend, self.profile.currentText())
        metadata = self.disc_meta_result
        format_label = ".7ZLAF" if is_7zlaf else "WAV"
        self._update_format_ui()
        def operation(cancel, progress):
            if embed_art and not artwork:
                progress(f"No CD artwork is available; ripping {format_label} tracks without artwork.")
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
                output_format=output_format,
                profile=profile,
                encoder_backend=encoder_backend,
                metadata=metadata,
                read_mode=read_mode,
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
                paths = [
                    Path(output).absolute()
                    / cd_rip_output_filename(
                        int(track["track"]),
                        output_format,
                        title=_cd_track_tags(toc, track, tracks, metadata).get("title"),
                    )
                    for track in tracks
                ]
                self.add_to_queue(paths)
            if ejected:
                self.detected_signature = None
                self.clear_disc(device=toc["device"])
            self.media.status.emit(summary)
            if error:
                self.media.job_failed(f"Rip completed, but automatic ejection failed: {error}")
        self.media.run_job("Task", operation, completed)
