"""Experimental Qt preview with in-progress application service migration."""

from collections import deque
from datetime import datetime
import multiprocessing
import os
import sys
from pathlib import Path

if __name__ == "__main__":
    multiprocessing.freeze_support()

from PySide6.QtCore import QCoreApplication, QEvent, Qt, QRectF, QSettings, QSignalBlocker, QSize, QSysInfo, QTimer, qVersion
from PySide6.QtGui import QColor, QGuiApplication, QIcon, QImage, QKeySequence, QLinearGradient, QPainter, QPainterPath, QPen, QPixmap, QRadialGradient, QShortcut
from PySide6.QtWidgets import (
    QApplication, QBoxLayout, QButtonGroup, QCheckBox, QComboBox, QDialog, QDialogButtonBox, QFileDialog, QFrame, QGraphicsBlurEffect,
    QGraphicsOpacityEffect, QGraphicsScene, QGridLayout, QHBoxLayout, QLabel, QLayout, QLineEdit, QListWidget, QMainWindow, QMessageBox, QProgressBar, QPushButton, QScrollArea, QSlider, QStackedWidget,
    QSizePolicy, QTableWidget, QTableWidgetItem, QTextBrowser, QToolButton, QVBoxLayout, QWidget,
)

from audio_devices import AudioDeviceMonitor
from audio_queue import AUDIO_EXTENSIONS, AudioQueue
from audio_spectrum import spectrum_levels
from encoder_benchmark_ui import EncoderBenchmarkPanel
import low_end_encoder as _low_end_encoder
from low_end_encoder import (
    DEFAULT_ENCODER_BACKEND,
    ENCODER_BACKEND_SPECS,
    ENCODER_BACKENDS_BY_ID,
    get_encoder_backend_spec,
    normalize_encoder_backend,
)
from media_controller import MediaController
from media_pages import ConversionPage, DiscPage, LinuxPlaybackSettings, MetadataPage, music_folder
from media_services import output_device_key
from system_info import SystemInfoWorker


PREVIEW_VERSION = "0.0.6.0beta 7"
PREVIEW_CHANGES = (
    "Beta 7: exact Linux ALSA negotiation, V6 encoder provenance, and optical drive tray loading and readiness checks.\n"
    "Beta 6: synchronized version/layouts, shared CD metadata and player controls, V6 encoder modes, local scored benchmark and confirmed audio hot-plug selection.\n"
    "Beta 5: parallel encoding, direct .7ZLAF CD ripping, selectable read modes and manual online metadata/artwork selection.\n"
    "Beta 4: same-endpoint Windows shared playback with WASAPI conversion; no silent output-device fallback.\n"
    "Strict exclusive output checks and honest shared output status on Windows and Linux.\n"
    "CPU/RAM-bounded parallel low-end .7ZLAF v5 encoding is the new-settings default; single-worker and classic modes remain selectable.\n"
    "Kernel ALSA discovery includes wired/USB outputs hidden from PortAudio while desktop audio owns them.\n"
    "CD WAV/.7ZLAF output, Secure/Fast read modes, separate automatic CD queue/online metadata settings, and no automatic playback.\n"
    "Manual online metadata and artwork search, preview and explicit result selection on CD, single-track and batch pages.\n"
    "Native-Wayland Qt playback harness, representative encoder benchmarks and actionable hardware-helper diagnostics.\n"
    "Experimental Qt interface with player, queue, CD ripper and conversion previews.\n"
    "Mini player and full-screen example views.\n"
    "Aero-inspired artwork, light shafts, blur and adjustable transparency.\n"
    "Wayland alpha support, with version and display backend visible in Settings.\n"
    "Window edges now follow the selected opacity without a transparent gap.\n"
    "Native Wayland review packages and a Linux AppImage.\n"
    "Windows installer folder and output-folder choices.\n"
    "Full master change log available offline on Windows and Linux.\n"
    "Categorized legacy placeholder toggles and reset all preview settings.\n"
    "Startup and on-demand system/GPU inventory with bundled MIT-licensed lfreist/hwinfo and native OS fallbacks.\n"
    "Responsive page scrolling and settings categories in wrapping tab rows.\n"
    "Shared window appearance and artwork glass background in full-screen preview.\n"
    "Beta 2: shared playback, seek, volume, live artwork/metadata and spectrum.\n"
    "Single/batch v5 conversion with lossless verification and cancellable background jobs.\n"
    "Initial optical-drive scan, eject and secure selected-track WAV ripping. Advanced legacy options remain placeholders.\n"
    "Media hotfix 1: native Linux decoder/PulseAudio repair, explicit direct-ALSA mode and native gamescope launch checks.\n"
    "Sample-rate-aware 30 Hz spectrum with per-channel analysis; portrait 1:2 artwork mini player on both systems.\n"
    "Windows system media keys, metadata/artwork/timeline and taskbar thumbnail transport controls.\n"
    "Beta 3: baseline Windows native v5 decoder, WASAPI exclusive output and background startup hardware inventory.\n"
    "Beta 3 completion: whole-disc CTDB v3 verify/RS repair, Windows SPTD & Linux SG_IO C2 pointers, non-concealing direct CD playback, shared MusicBrainz rate limiting, loop/shuffle/clear-queue controls, and live Appearance/Metadata/Diagnostics migration."
)

LEGACY_TOGGLES = (
    ("Appearance", "aero_theme_var", "Windows 7 theme (Win7)", True),
    ("Appearance", "aero_art_bg_var", "Artwork background (Art BG)", True),
    ("Appearance", "aero_fx_var", "Aero FX", True),
    ("Playback", "exclusive_var", "Exclusive output (bit-perfect)", False),
    ("Playback", "autoload_sibling_folder_var", "Folder queue", True),
    ("Playback", "eq_on_var", "10-band equalizer", True),
    ("Playback", "cd_auto_load_var", "Auto-load inserted CD", True),
    ("Playback", "cd_bitperfect_var", "Bit-perfect CD playback", True),
    ("CD ripper", "cd_use_c2_var", "C2 pointers", False),
    ("CD ripper", "cd_ctdb_var", "CTDB verify and RS repair", False),
    ("CD ripper", "cd_embed_art_var", "Embed album art in ripped tracks", True),
    ("CD ripper", "cd_savelog_var", "Save rip_log.txt", True),
    ("CD ripper", "cd_eject_done_var", "Eject done", False),
    ("CD ripper", "cd_autoload_var", "Load ripped tracks in player", True),
    ("Conversion", "embed_art_var", "Embed album art in .7ZLAF v5 (single track)", True),
    ("Batch converter", "batch_embed_art_var", "Embed album art", True),
    ("Batch converter", "batch_online_missing_var", "Auto-lookup missing tags/art", False),
    ("Batch converter", "batch_autoload_var", "Load converted tracks in player", True),
    ("Batch converter", "batch_override_tags_var", "Force-override artist/album/year tags", False),
    ("Metadata", "apply_tags_var", "Apply metadata tags", True),
    ("Metadata", "apply_art_var", "Apply album art", True),
    ("Diagnostics", "terminal_player_all", "Player terminal: all tabs", False),
    ("Diagnostics", "terminal_cd_all", "CD ripper terminal: all tabs", False),
    ("Diagnostics", "terminal_batch_all", "Batch terminal: all tabs", False),
    ("Diagnostics", "terminal_encoder_all", "Encoder terminal: all tabs", False),
    ("Diagnostics", "terminal_changelog_all", "Change-log terminal: all tabs", True),
)

ABOUT_AI_DISCLOSURE = (
    "7ZLAF Studio was developed with assistance from AI development and research tools "
    "(including code review, debugging, documentation, testing ideas, and UI concepts); "
    "final design, implementation, review, testing, and release decisions remained under human control.\n"
    "Confirmed from project records: GitHub Copilot (including Copilot Coding Agent, Copilot Code Review, "
    "and Copilot Autofix), Cursor Agent, and Gemini 4 Carbon.\n"
    "Manually declared: Gemini 4 Hydrogen, Gemini 4 Neon, Gemini 4 Carbon (also confirmed in project records), and GrokBot.\n"
    "Usage may have varied over the project lifetime, and model availability, names, and versions may change. "
    "AI assistance does not imply ownership, endorsement, sponsorship, certification, partnership, or affiliation with any AI provider."
)

CHANGELOG_LINK_HTML = '<a href="changelog" style="color: {color}; text-decoration: underline;">View full change log</a>'

STYLE = """
QMainWindow, QWidget { color: #1d3445; font-family: 'Segoe UI'; font-size: 13px; }
QMainWindow, QWidget#previewContent { background: #8eb6ce; }
QDialog#appearanceDialog, QWidget#settingsContent, QScrollArea#settingsScroll { background: #f3faff; }
QDialog#aboutDialog, QScrollArea#aboutScroll, QLabel#aboutChanges { background: #f3faff; }
QDialog#changelogDialog, QDialog#miniPlayer, QDialog#fullScreenPlayer, QMessageBox, QTextBrowser#fullChangelog, QTextBrowser#systemInfoReport { background: #f3faff; }
QToolTip { color: #1d3445; background: #f3faff; border: 1px solid #729db4; padding: 5px; }
QCheckBox { spacing: 6px; }
QCheckBox:focus { color: #0067a3; }
QCheckBox:disabled { color: #657b87; }
QLabel#fullChangelogLink { color: #0067a3; }
QTabWidget::pane { border: 1px solid #91b4c7; background: #f3faff; }
QTabBar::tab { color: #1d3445; background: #dceefa; padding: 7px 10px; border: 1px solid #91b4c7; }
QTabBar::tab:selected { background: #f3faff; border-bottom-color: #f3faff; }
QTabBar::tab:focus { border-color: #287ba6; }
QToolButton#settingsTab { color: #1d3445; background: #dceefa; padding: 7px 10px; border: 1px solid #91b4c7; border-radius: 0; }
QToolButton#settingsTab:checked { background: #f3faff; border-bottom-color: #f3faff; }
QToolButton#settingsTab:focus { border: 1px solid #287ba6; }
QComboBox { color: #1d3445; background: #ffffff; border: 1px solid #8dabbc; border-radius: 2px; padding: 4px 6px; }
QComboBox:hover, QComboBox:focus { border: 1px solid #3c96c4; background: #f4fcff; }
QComboBox QAbstractItemView { color: #1d3445; background: #ffffff; selection-background-color: #b2ddf1; selection-color: #173f58; }
QFrame#header { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f7fdff, stop:0.46 #d0e9f5, stop:0.49 #b9dbe9, stop:0.5 #a3cbe0, stop:1 #d6ecf6); border: 1px solid #729db4; border-top: 1px solid #f7fdff; }
QFrame#transport { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #eefaff, stop:0.45 #c6e4f3, stop:0.49 #add3e6, stop:0.5 #8fbcd5, stop:1 #cfe7f3); border: 1px solid #749eb4; border-top: 1px solid #ffffff; }
QLabel#brand { font-size: 18px; font-weight: bold; color: #173c55; }
QLabel#notice { color: #31566a; }
QWidget#sidebar { background: qlineargradient(x1:0,y1:0,x2:1,y2:0, stop:0 #e7f2f8, stop:1 #d4e8f3); border-right: 1px solid #9bbdce; }
QListWidget { background: transparent; border: 0; outline: 0; padding: 5px; }
QListWidget::item { min-height: 32px; padding-left: 10px; border: 1px solid transparent; border-radius: 3px; }
QListWidget::item:hover { background: #d9eef9; border: 1px solid #add0e2; }
QListWidget::item:selected { color: #173f58; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #eefaff, stop:0.48 #ccebf9, stop:0.5 #b2ddf1, stop:1 #d6effa); border: 1px solid #91bbd0; }
QLabel#previewNote { background: #e5f2f9; border-left: 3px solid #3286b3; padding: 10px; color: #304f61; }
QStackedWidget { background: #dceefa; }
QFrame#panel { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #f5fbfe, stop:0.5 #edf7fc, stop:1 #f7fcff); border: 1px solid #aecbdd; border-top: 1px solid #ffffff; border-radius: 3px; }
QFrame#stage { background: qradialgradient(cx:0.6,cy:0.5,radius:0.8, stop:0 #08768d, stop:0.6 #073753, stop:1 #050c16); border: 1px solid #477995; }
QFrame#stage QLabel { color: #f4fbff; }
QLabel#title { font-size: 21px; font-weight: 600; color: #193d56; }
QLabel#subtitle { color: #50697a; }
QPushButton { min-height: 23px; padding: 3px 12px; border: 1px solid #8296a3; border-radius: 3px; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #f4f6f7, stop:0.5 #e3e9ed, stop:1 #f1f5f7); }
QPushButton:hover, QPushButton:focus { border: 1px solid #3d9bce; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f6fdff, stop:0.48 #dbf4ff, stop:0.5 #b4e3f8, stop:1 #dcf4ff); }
QPushButton:pressed { border: 1px solid #287ba6; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #b5dceb, stop:0.48 #8fc9e3, stop:0.5 #67b4d7, stop:1 #b9e8f7); }
QPushButton:disabled { color: #657b87; border: 1px solid #bccbd3; background: #e8eef1; }
QPushButton#mediaControl { min-height: 34px; padding: 0; border: 1px solid #709fb9; border-radius: 18px; color: #245c7a; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f5fcff, stop:0.48 #cceaf7, stop:0.5 #9bcbe2, stop:1 #d9eff9); }
QPushButton#mediaControl:disabled { color: #698899; border-color: #a4bfcd; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #edf7fb, stop:0.48 #d1e6ef, stop:0.5 #bfd8e3, stop:1 #dcecf2); }
QPushButton#play { min-height: 40px; padding: 0; border: 2px solid #d5f1ff; border-radius: 22px; background: qradialgradient(cx:0.5,cy:0.15,radius:0.9, stop:0 #ddf8ff, stop:0.35 #61bce9, stop:0.55 #0763ae, stop:1 #32b9ea); color: white; font-size: 19px; }
QPushButton#play:disabled { color: #daeaf2; border-color: #c1d9e5; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #b8dce9, stop:0.48 #8ebed3, stop:0.5 #6b9eb6, stop:1 #9ac6d8); }
QLineEdit { padding: 5px; background: #ffffff; border: 1px solid #8da7b7; border-top: 1px solid #708c9d; border-radius: 1px; }
QLineEdit:focus { border: 1px solid #3896c4; }
QTableWidget { background: #ffffff; alternate-background-color: #f2f8fb; border: 1px solid #a4bdcc; gridline-color: #d9e7ee; selection-background-color: #c4e6f6; selection-color: #193d56; }
QHeaderView::section { padding: 6px; color: #35566a; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #f3f8fb, stop:0.5 #e4eff5, stop:1 #d5e7f0); border: 1px solid #b7cfdd; }
QFrame#toolbar { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #f4fbff, stop:0.48 #e1f1f9, stop:0.5 #d2e8f4, stop:1 #e3f2f9); border-left: 1px solid #91b4c7; border-right: 1px solid #91b4c7; border-bottom: 1px solid #a7c7d7; }
QToolButton { color: #1d425a; padding: 5px 10px; border: 1px solid transparent; border-radius: 3px; }
QToolButton:hover, QToolButton:focus { border: 1px solid #81b6d2; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #e4f6fd, stop:0.5 #c4e8f8, stop:1 #e5f7fd); }
QToolButton:checked, QToolButton:pressed { border: 1px solid #6aa9cb; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #d1eefb, stop:0.5 #a5dbf1, stop:1 #e0f6fd); }
QToolButton#appearanceSettings { border: 1px solid #9ab8c8; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #e9f5fb, stop:0.5 #cee5f0, stop:1 #e8f4fa); }
QToolButton#appearanceSettings:hover, QToolButton#appearanceSettings:focus { border: 1px solid #609fc2; background: #d1eefb; }
QMenu { color: #1d3445; background: #f3faff; border: 1px solid #87aabd; padding: 3px; }
QMenu::item { padding: 5px 24px; }
QMenu::item:selected { color: #173f58; background: #c4e6f6; border: 1px solid #91bbd0; }
QLabel#sectionTitle { font-weight: bold; color: #193e55; }
QLabel#terminal { color: #edf8ff; background: #08121b; padding: 10px; font-family: Consolas; }
QProgressBar { background: #c5dbe6; border: 1px solid #88aaba; border-radius: 2px; }
QProgressBar::chunk { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #a9e3f7, stop:0.48 #66c1e7, stop:0.5 #3598cb, stop:1 #76c8e9); border-radius: 1px; }
QSlider::groove:horizontal { height: 5px; background: #d4e4eb; border: 1px solid #94b3c2; border-radius: 3px; }
QSlider::sub-page:horizontal { background: #8bc7e4; border: 1px solid #77a9c0; border-radius: 3px; }
QSlider::handle:horizontal { width: 12px; margin: -5px 0; border: 1px solid #7794a3; border-radius: 3px; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #ffffff, stop:0.48 #eaf5fa, stop:0.5 #cde5ef, stop:1 #eef9fd); }
QSlider::handle:horizontal:hover, QSlider::handle:horizontal:focus { border: 1px solid #3c9cc9; background: #d0effc; }
QSlider::handle:horizontal:disabled { background: #d2e1e8; border-color: #b2c7d1; }
QScrollArea { border: 0; background: #edf6fb; }
"""

DARK_STYLE = """
QMainWindow, QWidget { color: #e4f0f7; }
QMainWindow, QWidget#previewContent { background: #243f51; }
QDialog#appearanceDialog, QWidget#settingsContent, QScrollArea#settingsScroll { background: #1d303e; }
QDialog#aboutDialog, QScrollArea#aboutScroll, QLabel#aboutChanges { background: #1d303e; }
QDialog#changelogDialog, QDialog#miniPlayer, QDialog#fullScreenPlayer, QMessageBox, QTextBrowser#fullChangelog, QTextBrowser#systemInfoReport { background: #1d303e; }
QToolTip { color: #e4f0f7; background: #263d4c; border: 1px solid #91c8e1; }
QCheckBox:focus { color: #8ed7ff; }
QCheckBox:disabled { color: #b6c8d1; }
QMenu { color: #e4f0f7; background: #263d4c; border: 1px solid #668da3; }
QMenu::item:selected { color: #ffffff; background: #356a86; border: 1px solid #83b4cb; }
QLabel#fullChangelogLink { color: #8ed7ff; }
QTabWidget::pane { border-color: #668da3; background: #1d303e; }
QTabBar::tab { color: #e4f0f7; background: #263d4c; border-color: #668da3; }
QTabBar::tab:selected { background: #1d303e; border-bottom-color: #1d303e; }
QTabBar::tab:focus { border-color: #91c8e1; }
QToolButton#settingsTab { color: #e4f0f7; background: #263d4c; border-color: #668da3; }
QToolButton#settingsTab:checked { background: #1d303e; border-bottom-color: #1d303e; }
QToolButton#settingsTab:focus { border-color: #91c8e1; }
QComboBox { color: #e4f0f7; background: #263d4c; border: 1px solid #668da3; }
QComboBox:hover, QComboBox:focus { color: #f4fbff; background: #304c5d; border: 1px solid #91c8e1; }
QComboBox QAbstractItemView { color: #e4f0f7; background: #263d4c; selection-background-color: #356a86; selection-color: white; }
QFrame#header, QFrame#transport { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #41677d, stop:0.48 #2c536b, stop:0.5 #1e4057, stop:1 #294a5e); border: 1px solid #61899e; }
QLabel#brand, QLabel#title, QLabel#sectionTitle { color: #e4f4ff; }
QLabel#notice, QLabel#subtitle { color: #c3d9e7; }
QWidget#sidebar { background: #223b4b; border-right: 1px solid #55788c; }
QListWidget { background: transparent; }
QListWidget::item:hover { background: #385e73; border: 1px solid #7297aa; }
QListWidget::item:selected { color: #ffffff; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #55839b, stop:0.5 #356b88, stop:1 #345e76); border: 1px solid #83b4cb; }
QLabel#previewNote { background: #2b4657; color: #d7e8f3; border-left: 3px solid #76b8df; }
QStackedWidget { background: #203847; }
QFrame#panel { background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #385364, stop:0.5 #2b4555, stop:1 #253d4d); border: 1px solid #668b9e; border-radius: 3px; }
QPushButton { color: #edf7fc; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #58788a, stop:0.48 #426477, stop:0.5 #304e60, stop:1 #38596b); border: 1px solid #7898a8; }
QPushButton:hover, QPushButton:focus { color: white; border: 1px solid #9edcf7; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #6793a9, stop:0.48 #4b819c, stop:0.5 #316983, stop:1 #4d849c); }
QPushButton:pressed { color: white; border: 1px solid #a6d9ed; background: #285d78; }
QPushButton:disabled { color: #b6c8d1; background: #304958; border: 1px solid #597586; }
QPushButton#mediaControl:disabled { color: #a8c1cd; border-color: #668899; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #55788a, stop:0.48 #3b5f72, stop:0.5 #304e60, stop:1 #426476); }
QPushButton#play { color: white; }
QPushButton#play:disabled { color: #c0d7e2; border-color: #7da2b5; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #6b94a7, stop:0.48 #50798e, stop:0.5 #395f74, stop:1 #5c8497); }
QLineEdit { color: #e6f4fb; background: #1e3442; border: 1px solid #638397; }
QLineEdit:focus { border: 1px solid #91c8e1; }
QTableWidget { color: #e7f2f8; background: #233947; alternate-background-color: #2d4858; gridline-color: #4a6879; border: 1px solid #638397; selection-background-color: #386e8c; selection-color: #ffffff; }
QHeaderView::section { color: #e2eff6; background: #355366; border: 1px solid #638397; }
QFrame#toolbar { background: #2b4a5d; border: 1px solid #60879b; }
QToolButton { color: #e4f0f7; }
QToolButton:hover, QToolButton:focus { color: white; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #608ba0, stop:0.48 #486f83, stop:0.5 #315a71, stop:1 #456f85); border: 1px solid #86b4ca; }
QToolButton:checked, QToolButton:pressed { color: white; background: qlineargradient(x1:0,y1:0,x2:0,y2:1, stop:0 #6a9bb2, stop:0.48 #4b819b, stop:0.5 #306985, stop:1 #5289a0); border: 1px solid #9ac7db; }
QToolButton#appearanceSettings { color: #eff8fc; background: #365c72; border: 1px solid #80a9bc; }
QToolButton#appearanceSettings:hover, QToolButton#appearanceSettings:focus { background: #477a95; }
QScrollArea { background: #203847; }
"""

FLAT_LIGHT_STYLE = """
QFrame#header, QFrame#transport, QFrame#toolbar { background: #dceefa; border: 1px solid #91b4c7; }
QFrame#panel { background: #f7fcff; border: 1px solid #aecbdd; border-radius: 2px; }
QPushButton { background: #eef6fa; border: 1px solid #8ca4b3; border-radius: 2px; }
QPushButton:hover, QPushButton:focus { background: #d9effa; border: 1px solid #3d9bce; }
"""

FLAT_DARK_STYLE = """
QFrame#header, QFrame#transport, QFrame#toolbar { background: #233c4c; border: 1px solid #61899e; }
QFrame#panel { background: #263f4f; border: 1px solid #668b9e; border-radius: 2px; }
QPushButton { background: #335264; border: 1px solid #7898a8; border-radius: 2px; }
QPushButton:hover, QPushButton:focus { background: #3f6a82; border: 1px solid #9edcf7; }
"""


def windows_backdrop_supported():
    return sys.platform == "win32" and QApplication.platformName().lower() == "windows" and sys.getwindowsversion().build >= 22621


def apply_native_window_style(widget, dark, mica=None):
    if sys.platform != "win32" or QApplication.platformName().lower() != "windows":
        return None
    import ctypes
    from ctypes import wintypes

    try:
        dwm = ctypes.WinDLL("dwmapi")
        setter = dwm.DwmSetWindowAttribute
        setter.argtypes = [wintypes.HWND, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
        setter.restype = ctypes.c_long
        hwnd = wintypes.HWND(int(widget.winId()))
        value = ctypes.c_int(int(dark))
        result = setter(hwnd, 20, ctypes.byref(value), ctypes.sizeof(value))
        if result < 0:
            return f"Windows title-bar theme failed (0x{result & 0xffffffff:08X})."
        if mica is not None:
            value = ctypes.c_int(2 if mica else 1)
            result = setter(hwnd, 38, ctypes.byref(value), ctypes.sizeof(value))
            if result < 0:
                return f"Windows Mica request failed (0x{result & 0xffffffff:08X})."
    except OSError as exc:
        return f"Windows appearance API unavailable: {exc}"
    return None


def panel():
    frame = QFrame()
    frame.setObjectName("panel")
    layout = QVBoxLayout(frame)
    layout.setContentsMargins(16, 16, 16, 16)
    layout.setSpacing(10)
    return frame, layout


def heading(text, subtitle):
    box = QWidget()
    layout = QVBoxLayout(box)
    layout.setContentsMargins(0, 0, 0, 0)
    title = QLabel(text)
    title.setObjectName("title")
    note = QLabel(subtitle)
    note.setObjectName("subtitle")
    note.setWordWrap(True)
    layout.addWidget(title)
    layout.addWidget(note)
    return box


def inactive_button(text):
    button = QPushButton(text)
    button.setEnabled(False)
    button.setToolTip("Not connected in the Qt prototype")
    return button


def fields(layout, labels):
    for label, value in labels:
        layout.addWidget(QLabel(label))
        entry = QLineEdit()
        entry.setPlaceholderText(value)
        entry.setReadOnly(True)
        layout.addWidget(entry)


def actions(layout, names):
    row = QHBoxLayout()
    for name in names:
        row.addWidget(inactive_button(name))
    row.addStretch()
    layout.addLayout(row)


def table(headers, rows):
    widget = QTableWidget(len(rows), len(headers))
    widget.setHorizontalHeaderLabels(headers)
    widget.setAlternatingRowColors(True)
    widget.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
    widget.verticalHeader().setVisible(False)
    widget.horizontalHeader().setStretchLastSection(True)
    for row_index, row in enumerate(rows):
        for column, value in enumerate(row):
            widget.setItem(row_index, column, QTableWidgetItem(value))
    return widget


class GlassBackground(QWidget):
    """Paint a consistent glass-inspired backdrop without requiring compositor blur."""

    def __init__(self):
        super().__init__()
        self.setObjectName("glassBackground")
        self.shaft_strength = 0
        self.blur_radius = 0
        self.edge_strength = 0
        self.dark = False
        self.artwork_enabled = True
        self.artwork = QPixmap()
        self._background_key = None
        self._background = QImage()

    def set_artwork_enabled(self, enabled):
        flag = bool(enabled)
        if self.artwork_enabled != flag:
            self.artwork_enabled = flag
            self.update()

    def set_artwork(self, artwork):
        if self.artwork.cacheKey() != artwork.cacheKey():
            self.artwork = QPixmap(artwork)
            self.update()

    def set_dark(self, dark):
        if self.dark != dark:
            self.dark = dark
            self.update()

    def set_shaft_strength(self, strength):
        if self.shaft_strength != strength:
            self.shaft_strength = strength
            self.update()

    def set_glass_effects(self, blur_radius, edge_strength):
        if (self.blur_radius, self.edge_strength) != (blur_radius, edge_strength):
            self.blur_radius, self.edge_strength = blur_radius, edge_strength
            self.update()

    def paintEvent(self, event):
        width, height = self.width(), self.height()
        ratio = self.devicePixelRatioF()
        key = (width, height, ratio, self.dark, self.blur_radius, self.artwork.cacheKey() if self.artwork_enabled else 0)
        if key != self._background_key:
            self._background = self.render_background(width, height, ratio)
            self._background_key = key
        painter = QPainter(self)
        painter.drawImage(QRectF(0, 0, width, height), self._background)
        if self.shaft_strength:
            self.paint_light_shafts(painter, width, height)
        if self.edge_strength:
            self.paint_glass_edges(painter, width, height)

    def render_background(self, width, height, ratio):
        image = QImage(max(1, round(width * ratio)), max(1, round(height * ratio)), QImage.Format.Format_ARGB32_Premultiplied)
        image.setDevicePixelRatio(ratio)
        image.fill(Qt.GlobalColor.transparent)
        painter = QPainter(image)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        base = QLinearGradient(0, 0, width, height)
        base.setColorAt(0, QColor("#2b495a" if self.dark else "#f5fbff"))
        base.setColorAt(0.45, QColor("#1b3546" if self.dark else "#d1eaf7"))
        base.setColorAt(1, QColor("#294555" if self.dark else "#e8f5fc"))
        painter.fillRect(QRectF(0, 0, width, height), base)
        if self.artwork_enabled and not self.artwork.isNull() and width > 0 and height > 0:
            art_width, art_height = self.artwork.width(), self.artwork.height()
            scale = max(width / art_width, height / art_height)
            crop_width, crop_height = width / scale, height / scale
            source = QRectF((art_width - crop_width) / 2, (art_height - crop_height) / 2, crop_width, crop_height)
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
            painter.drawPixmap(QRectF(0, 0, width, height), self.artwork, source)
            painter.fillRect(QRectF(0, 0, width, height), QColor(24, 47, 61, 190) if self.dark else QColor(216, 238, 249, 195))

        glow = QRadialGradient(width * 0.62, height * 0.23, max(width, height) * 0.7)
        glow.setColorAt(0, QColor(255, 255, 255, 25 if self.dark else 185))
        glow.setColorAt(1, QColor(255, 255, 255, 0))
        painter.fillRect(QRectF(0, 0, width, height), glow)

        ribbon = QPainterPath()
        ribbon.moveTo(-width * 0.1, height * 0.66)
        ribbon.cubicTo(width * 0.23, height * 0.34, width * 0.52, height * 0.78, width * 1.1, height * 0.36)
        ribbon.lineTo(width * 1.1, height * 0.58)
        ribbon.cubicTo(width * 0.55, height * 0.91, width * 0.22, height * 0.49, -width * 0.1, height * 0.83)
        ribbon.closeSubpath()
        shine = QLinearGradient(0, height * 0.35, 0, height * 0.9)
        shine.setColorAt(0, QColor(255, 255, 255, 22 if self.dark else 105))
        shine.setColorAt(0.5, QColor(119, 191, 224, 25 if self.dark else 52))
        shine.setColorAt(1, QColor(255, 255, 255, 12 if self.dark else 55))
        painter.fillPath(ribbon, shine)
        painter.end()
        if not self.blur_radius:
            return image

        scene = QGraphicsScene()
        scene.setSceneRect(0, 0, width, height)
        item = scene.addPixmap(QPixmap.fromImage(image))
        effect = QGraphicsBlurEffect()
        effect.setBlurRadius(self.blur_radius)
        item.setGraphicsEffect(effect)
        blurred = QImage(image.size(), QImage.Format.Format_ARGB32_Premultiplied)
        blurred.setDevicePixelRatio(ratio)
        blurred.fill(QColor("#203847" if self.dark else "#e8f5fc"))
        output = QPainter(blurred)
        scene.render(output, QRectF(0, 0, width, height), QRectF(0, 0, width, height))
        output.end()
        return blurred

    def paint_light_shafts(self, painter, width, height):
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        for start, end in ((0.15, 0.39), (0.36, 0.68), (0.68, 0.94)):
            shaft = QPainterPath()
            shaft.moveTo(width * start, 0)
            shaft.lineTo(width * (start + 0.065), 0)
            shaft.lineTo(width * end, height)
            shaft.lineTo(width * (end - 0.12), height)
            shaft.closeSubpath()
            light = QLinearGradient(0, 0, width * 0.5, height)
            light.setColorAt(0, QColor(255, 255, 255, round(self.shaft_strength * 0.7)))
            light.setColorAt(1, QColor(255, 255, 255, 0))
            painter.fillPath(shaft, light)

    def paint_glass_edges(self, painter, width, height):
        edge = min(12.0, width / 4, height / 4)
        if edge <= 0:
            return
        strength = self.edge_strength / 100.0
        painter.setOpacity(strength * 0.6)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        ratio = self._background.devicePixelRatio()
        painter.drawImage(QRectF(0, 0, edge, height), self._background,
                          QRectF(edge * ratio, 0, edge * 2 * ratio, height * ratio))
        painter.drawImage(QRectF(width - edge, 0, edge, height), self._background,
                          QRectF((width - edge * 3) * ratio, 0, edge * 2 * ratio, height * ratio))
        painter.setOpacity(1.0)
        rim = QLinearGradient(0, 0, edge, 0)
        rim.setColorAt(0, QColor(225, 248, 255, round(150 * strength)))
        rim.setColorAt(0.35, QColor(113, 190, 225, round(85 * strength)))
        rim.setColorAt(1, QColor(255, 255, 255, 0))
        painter.fillRect(QRectF(0, 0, edge, height), rim)
        rim = QLinearGradient(width, 0, width - edge, 0)
        rim.setColorAt(0, QColor(190, 232, 255, round(110 * strength)))
        rim.setColorAt(1, QColor(255, 255, 255, 0))
        painter.fillRect(QRectF(width - edge, 0, edge, height), rim)
        rim = QLinearGradient(0, 0, 0, edge)
        rim.setColorAt(0, QColor(255, 255, 255, round(135 * strength)))
        rim.setColorAt(1, QColor(255, 255, 255, 0))
        painter.fillRect(QRectF(0, 0, width, edge), rim)


class HeaderLogo(QWidget):
    def __init__(self, icon):
        super().__init__()
        if icon.isNull():
            raise ValueError("Preview header icon could not be loaded")
        self.icon = icon
        self.setObjectName("headerLogo")
        self.setFixedSize(32, 32)
        self.setAccessibleName("7ZLAF Studio logo")

    def paintEvent(self, event):
        painter = QPainter(self)
        self.icon.paint(painter, self.rect())


class AlbumArt(QWidget):
    def __init__(self, size=144):
        super().__init__()
        self.setObjectName("albumArt")
        self.setFixedSize(size, size)
        self.setAccessibleName("Default 7ZLAF logo album artwork")
        path = Path(__file__).resolve().parent / "default-album-art.png"
        self.artwork = QPixmap(str(path))
        if self.artwork.isNull():
            raise RuntimeError(f"Default album artwork could not be loaded: {path}")

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        bounds = QRectF(2, 2, self.width() - 4, self.height() - 4)
        clip = QPainterPath()
        clip.addRoundedRect(bounds, 3, 3)
        painter.setClipPath(clip)
        painter.drawPixmap(bounds, self.artwork, QRectF(self.artwork.rect()))
        painter.setClipping(False)
        painter.setPen(QPen(QColor("#526b85"), 1))
        painter.drawRoundedRect(bounds, 3, 3)


class MiniAlbumArt(AlbumArt):
    def __init__(self):
        super().__init__(296)
        self.setMinimumSize(1, 1)

    def sizeHint(self):
        return self.maximumSize()


class SpectrumPreview(QWidget):
    def __init__(self):
        super().__init__()
        self.setObjectName("spectrumPreview")
        self.setMinimumSize(240, 126)
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self.setAccessibleName("Audio spectrum visualizer")
        self.heights = [0] * 15

    def sizeHint(self):
        return QSize(640, 126)

    def minimumSizeHint(self):
        return QSize(240, 126)

    @staticmethod
    def levels(samples, sample_rate=44100):
        return spectrum_levels(samples, sample_rate)

    def set_levels(self, levels):
        if self.heights != levels:
            self.heights = levels
            self.update()

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.fillRect(self.rect(), QColor("#07121e"))
        heights = self.heights
        padding, gap = 12, 4
        width = max(1.0, (self.width() - 2 * padding - gap * (len(heights) - 1)) / len(heights))
        usable = max(1, self.height() - 2 * padding)
        for index, height in enumerate(heights):
            x = padding + index * (width + gap)
            bar_height = int(usable * height / 100)
            for y in range(self.height() - padding - 3, self.height() - padding - bar_height, -4):
                painter.fillRect(QRectF(x, y, width, 3), QColor("#91bde0"))


class WrappingSettingsTabs(QWidget):
    """A settings page stack with categories wrapped into visible tab rows."""

    def __init__(self, parent=None):
        super().__init__(parent)
        self.buttons = []
        self.group = QButtonGroup(self)
        self.group.setExclusive(True)
        self.group.idClicked.connect(self.setCurrentIndex)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)
        self.tab_strip = QWidget(self)
        self.tab_strip.setObjectName("settingsTabStrip")
        self.tab_grid = QGridLayout(self.tab_strip)
        self.tab_grid.setContentsMargins(0, 0, 0, 0)
        self.tab_grid.setSpacing(0)
        self.tab_grid.setSizeConstraint(QLayout.SizeConstraint.SetNoConstraint)
        layout.addWidget(self.tab_strip)
        self.stack = QStackedWidget(self)
        self.stack.setObjectName("settingsPageStack")
        layout.addWidget(self.stack, 1)
        self.columns = 0
        for key, step in (("Ctrl+Tab", 1), ("Ctrl+Shift+Tab", -1)):
            shortcut = QShortcut(QKeySequence(key), self)
            shortcut.setContext(Qt.ShortcutContext.WidgetWithChildrenShortcut)
            shortcut.activated.connect(lambda direction=step: self.setCurrentIndex((self.currentIndex() + direction) % self.count()))

    def addTab(self, widget, title):
        index = self.stack.addWidget(widget)
        button = QToolButton(self.tab_strip)
        button.setObjectName("settingsTab")
        button.setText(title)
        button.setAccessibleName(title)
        button.setCheckable(True)
        button.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        button.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        self.group.addButton(button, index)
        self.buttons.append(button)
        self.columns = 0
        self.reflow_tabs()
        if index == 0:
            self.setCurrentIndex(0)
        return index

    def reflow_tabs(self):
        if not self.buttons:
            return
        widths = [button.sizeHint().width() for button in self.buttons]
        columns = 1
        for candidate in range(min(4, len(widths)), 0, -1):
            required = sum(max(widths[column::candidate]) for column in range(candidate))
            if required <= self.width():
                columns = candidate
                break
        row_height = max(button.sizeHint().height() for button in self.buttons)
        self.tab_strip.setFixedHeight(((len(self.buttons) + columns - 1) // columns) * row_height)
        if columns == self.columns:
            return
        self.columns = columns
        for index, button in enumerate(self.buttons):
            self.tab_grid.addWidget(button, index // columns, index % columns)
        for column in range(4):
            self.tab_grid.setColumnStretch(column, 1 if column < columns else 0)
        self.tab_grid.invalidate()
        self.tab_strip.updateGeometry()

    def resizeEvent(self, event):
        super().resizeEvent(event)
        self.reflow_tabs()

    def changeEvent(self, event):
        super().changeEvent(event)
        self.columns = 0
        self.reflow_tabs()

    def count(self):
        return self.stack.count()

    def widget(self, index):
        return self.stack.widget(index)

    def tabText(self, index):
        return self.buttons[index].text()

    def currentIndex(self):
        return self.stack.currentIndex()

    def setCurrentIndex(self, index):
        if 0 <= index < self.count():
            self.stack.setCurrentIndex(index)
            self.buttons[index].setChecked(True)


class AppearanceDialog(QDialog):
    def __init__(self, owner, parent, flags=Qt.WindowType.Widget):
        super().__init__(parent, flags)
        self.owner = owner
        owner.register_appearance_dialog(self)

    def showEvent(self, event):
        super().showEvent(event)
        self.owner.apply_dialog_appearance(self)

    def paintEvent(self, event):
        super().paintEvent(event)
        if self.owner.wayland_opacity:
            painter = QPainter(self)
            painter.fillRect(self.rect(), QColor("#1d303e" if self.owner.is_dark_theme() else "#f3faff"))


class PortraitMiniPlayer(AppearanceDialog):
    def __init__(self, owner):
        super().__init__(owner, owner, Qt.WindowType.Window)
        self.setMinimumSize(240, 480)
        self.resizing = False
        self.resize(320, 640)

    def resizeEvent(self, event):
        super().resizeEvent(event)
        if self.resizing:
            return
        self.resizing = True
        try:
            size, previous = event.size(), event.oldSize()
            width = size.width()
            if previous.isValid() and abs(size.height() - previous.height()) > 2 * abs(width - previous.width()):
                width = round(size.height() / 2)
            screen_width = min(self.screen().availableGeometry().width(), self.screen().availableGeometry().height() // 2)
            width = max(self.minimumWidth(), min(width, screen_width))
            if self.width() != width or self.height() != width * 2:
                self.resize(width, width * 2)
            art = self.findChild(AlbumArt)
            if art is not None:
                art.setMaximumSize(width - 24, width - 24)
        finally:
            self.resizing = False


class AppearanceMessageBox(QMessageBox):
    def __init__(self, owner, parent):
        super().__init__(parent)
        self.owner = owner
        owner.register_appearance_dialog(self)

    def showEvent(self, event):
        super().showEvent(event)
        self.owner.apply_dialog_appearance(self)

    def paintEvent(self, event):
        super().paintEvent(event)
        if self.owner.wayland_opacity:
            painter = QPainter(self)
            painter.fillRect(self.rect(), QColor("#1d303e" if self.owner.is_dark_theme() else "#f3faff"))


class PreviewWindow(QMainWindow):
    def __init__(self, settings=None):
        super().__init__()
        self.settings = settings if settings is not None else QSettings("7ZLAF Studio", "Qt Preview")
        self.system_info_worker = None
        self.linux_output = None
        self.audio_device_monitor = None
        self._close_after_audio_monitor = False
        self._audio_monitor_close_wait_ms = 250
        self.appearance_dialogs = []
        self.audio_queue = AudioQueue()
        self.media = MediaController(self.audio_queue, self)
        self.windows_media = None
        self.transports = []
        self.track_metadata = {}
        self.displayed_path = None
        self.diagnostic_entries = deque(maxlen=250)
        self.wayland_opacity = QApplication.platformName().lower().startswith("wayland")
        self.opacity_supported = self.wayland_opacity or QApplication.platformName().lower() in ("windows", "xcb", "cocoa")
        self.mica_supported = windows_backdrop_supported()
        self.setObjectName("previewWindow")
        if self.wayland_opacity:
            self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setWindowTitle("7ZLAF Studio - Experimental Qt Preview")
        self.resize(1200, 800)
        if getattr(sys, "frozen", False):
            icon = Path(__file__).resolve().parent / "7zlaf-studio.ico"
        else:
            icon = Path(__file__).resolve().parent.parent / "dependencies" / "assets" / "7zlaf-studio.ico"
        if not icon.is_file():
            raise FileNotFoundError(f"Preview icon not found: {icon}")
        window_icon = QIcon(str(icon))
        self.setWindowIcon(window_icon)

        root = QWidget()
        root.setObjectName("previewContent")
        self.window_scroll = QScrollArea()
        self.window_scroll.setObjectName("windowScroll")
        self.window_scroll.setWidgetResizable(True)
        self.window_scroll.setWidget(root)
        self.setCentralWidget(self.window_scroll)
        self.content_opacity = None
        if self.wayland_opacity:
            self.content_opacity = QGraphicsOpacityEffect(self.window_scroll)
            self.content_opacity.setOpacity(1.0)
            self.window_scroll.setGraphicsEffect(self.content_opacity)
        outer = QVBoxLayout(root)
        outer.setContentsMargins(4, 4, 4, 4)
        outer.setSpacing(0)
        header = QFrame()
        header.setObjectName("header")
        header_row = QHBoxLayout(header)
        header_row.addWidget(HeaderLogo(window_icon))
        brand = QLabel("7ZLAF Studio")
        brand.setObjectName("brand")
        header_row.addWidget(brand)
        header_row.addStretch()
        notice = QLabel(f"{PREVIEW_VERSION} PREVIEW - Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF ripping")
        notice.setObjectName("notice")
        notice.setWordWrap(True)
        header_row.addWidget(notice, 1)
        header_row.addWidget(self.create_settings_button())
        outer.addWidget(header)

        toolbar = QFrame()
        toolbar.setObjectName("toolbar")
        toolbar_row = QHBoxLayout(toolbar)
        toolbar_row.setContentsMargins(6, 2, 6, 2)
        self.tab_buttons = []
        for index, title in enumerate(("Player", "Queue", "CD ripper", "Single track", "Batch converter", "Metadata")):
            tab = QToolButton()
            tab.setText(title)
            tab.setCheckable(True)
            tab.clicked.connect(lambda checked=False, i=index: self.navigation.setCurrentRow(i))
            toolbar_row.addWidget(tab)
            self.tab_buttons.append(tab)
        toolbar_row.addStretch()
        toolbar_row.addWidget(self.mode_button("Mini player", "openMiniPlayer", self.open_mini_player))
        toolbar_row.addWidget(self.mode_button("Full screen", "openFullScreen", self.open_full_screen))
        toolbar_scroll = QScrollArea()
        toolbar_scroll.setObjectName("toolbarScroll")
        toolbar_scroll.setWidgetResizable(True)
        toolbar_scroll.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        toolbar_scroll.setFixedHeight(toolbar.sizeHint().height() + toolbar_scroll.horizontalScrollBar().sizeHint().height())
        toolbar_scroll.setWidget(toolbar)
        outer.addWidget(toolbar_scroll)

        content = QHBoxLayout()
        content.setSpacing(0)
        self.navigation = QListWidget()
        self.navigation.setObjectName("navigation")
        self.navigation.setFixedWidth(190)
        self.pages = QStackedWidget()
        self.pages.setObjectName("pages")
        for title, factory in (
            ("♫  Music player", self.player_page),
            ("≡  Play queue", self.queue_page),
            ("◎  CD ripper", self.cd_page),
            ("♪  Single track", self.single_page),
            ("⊞  Batch converter", self.batch_page),
            ("✎  Metadata", self.metadata_page),
        ):
            self.navigation.addItem(title)
            page = factory()
            if not isinstance(page, QScrollArea):
                scroll = QScrollArea()
                scroll.setObjectName("pageScroll")
                scroll.setWidgetResizable(True)
                scroll.setWidget(page)
                page = scroll
            self.pages.addWidget(page)
        self.navigation.currentRowChanged.connect(self.select_page)
        self.navigation.setCurrentRow(0)
        self.update_queue_view()
        sidebar = QWidget()
        sidebar.setObjectName("sidebar")
        sidebar.setFixedWidth(190)
        sidebar_layout = QVBoxLayout(sidebar)
        sidebar_layout.setContentsMargins(0, 0, 0, 0)
        sidebar_layout.setSpacing(0)
        sidebar_layout.addWidget(self.navigation)
        note = QLabel("Development preview\nPlayback, direct CD, CTDB verify/repair, conversion, metadata copy and diagnostics are connected.")
        note.setObjectName("previewNote")
        note.setWordWrap(True)
        sidebar_layout.addWidget(note)
        sidebar_layout.addStretch()
        content.addWidget(sidebar)
        content.addWidget(self.pages, 1)
        outer.addLayout(content, 1)
        self.shared_diagnostics_bar = QLabel()
        self.shared_diagnostics_bar.setObjectName("terminal")
        self.shared_diagnostics_bar.setWordWrap(True)
        self.shared_diagnostics_bar.setVisible(False)
        outer.addWidget(self.shared_diagnostics_bar)
        outer.addWidget(self.transport())
        self.mini_player = self.create_mini_player()
        self.full_screen_player = self.create_full_screen_player()
        self.update_player_layout()
        self.apply_glass_settings()
        self.update_theme()
        QApplication.styleHints().colorSchemeChanged.connect(self.update_theme)
        self.media.changed.connect(self.refresh_playback)
        self.media.loaded.connect(self.display_track)
        self.media.status.connect(self.report_media_status)
        self.media.error.connect(self.report_media_error)
        self.media.spectrum.connect(self.update_spectrum)
        self.media.output_changed.connect(self.output_status.setText)
        self.queue_list.itemDoubleClicked.connect(lambda item: self.media.play_index(self.queue_list.row(item)))
        self.queue_table.cellDoubleClicked.connect(lambda row, column: self.media.play_index(row))
        self._last_selected_queue_row = -1
        self._previewed_cd_art_sig = None
        self.queue_list.currentRowChanged.connect(self._on_queue_list_row_changed)
        self.queue_table.itemSelectionChanged.connect(self._on_queue_table_selection_changed)
        for label in self.findChildren(QLabel):
            if label.objectName() in ("currentTrack", "currentArtist", "terminal"):
                label.setTextFormat(Qt.TextFormat.PlainText)
                label.setWordWrap(not label.property("singleLine"))
        self.audio_format.setTextFormat(Qt.TextFormat.PlainText)
        self.refresh_playback()
        if self.linux_output is not None:
            self.audio_device_monitor = AudioDeviceMonitor(self)
            self.audio_device_monitor.inventory_changed.connect(self._on_audio_inventory_changed)
            self.audio_device_monitor.device_added.connect(self._on_audio_device_added)
            self.audio_device_monitor.failed.connect(self.report_media_status)
            self.audio_device_monitor.stopped.connect(self._on_audio_monitor_stopped)
            self.audio_device_monitor.start()

    def _on_audio_inventory_changed(self, devices):
        if self.linux_output is None or self.media.closing:
            return
        self.linux_output.set_device_inventory(devices)

    def _on_audio_device_added(self, device):
        if self.linux_output is None or self.media.closing or self._close_after_audio_monitor:
            return
        key = output_device_key(device)
        if not key:
            return
        label = str(device.get("label") or device.get("name") or key).strip()
        exclusive_active = self.linux_output.exclusive.isChecked()
        supports_exclusive = bool(device.get(self.linux_output.device_flag))
        backend = self.linux_output.backend
        if exclusive_active and supports_exclusive:
            mode_hint = f"bit-perfect {backend} exclusive output"
        elif exclusive_active:
            mode_hint = f"currently in {backend} exclusive mode"
        else:
            mode_hint = "shared output"
        answer = self.show_message(
            self,
            QMessageBox.Icon.Question,
            "New audio output detected",
            f"New audio output detected:\n{label}\n\nSwitch playback output to this device ({mode_hint})?",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
            QMessageBox.StandardButton.No,
        )
        if answer != QMessageBox.StandardButton.Yes:
            return
        if self.linux_output.exclusive.isChecked() and not bool(device.get(self.linux_output.device_flag)):
            msg = (
                f"'{label}' does not support bit-perfect {backend} exclusive mode. "
                "Kept current audio output and exclusive mode unchanged; disable Exclusive mode in Settings > Playback first to use shared output."
            )
            self.report_media_status(msg)
            self.show_message(
                self,
                QMessageBox.Icon.Warning,
                "Incompatible exclusive output",
                msg,
                QMessageBox.StandardButton.Ok,
                QMessageBox.StandardButton.Ok,
            )
            return
        index = self.linux_output.devices.findData(key)
        if index < 0:
            self.report_media_status(f"Audio output '{label}' disconnected before it could be selected.")
            return
        if self.linux_output.devices.currentIndex() == index:
            self.linux_output.apply()
        else:
            self.linux_output.devices.setCurrentIndex(index)
        self.report_media_status(f"Switched audio output to {label}.")

    def _dispose_audio_monitor(self):
        monitor = self.audio_device_monitor
        if monitor is None:
            return
        self.audio_device_monitor = None
        monitor.deleteLater()
        QCoreApplication.sendPostedEvents(monitor, QEvent.Type.DeferredDelete)

    def _on_audio_monitor_stopped(self):
        retry_close = self._close_after_audio_monitor
        self._close_after_audio_monitor = False
        self._dispose_audio_monitor()
        if retry_close:
            self.close()

    def _infer_diagnostic_category(self, message):
        lower = message.lower()
        row = self.navigation.currentRow() if hasattr(self, "navigation") else 0
        if row == 2 or any(tok in lower for tok in ("optical", "cd ", "audio cd", "ctdb", "ejected", "ripp")):
            return "cd"
        if row == 4 or "batch" in lower:
            return "batch"
        if row in (3, 5) or any(tok in lower for tok in ("converted", "metadata", ".7zlaf")):
            return "encoder"
        return "player"

    def append_diagnostic(self, category, message):
        stamp = datetime.now().strftime("%H:%M:%S")
        self.diagnostic_entries.append((stamp, category, str(message)))
        self.refresh_diagnostics_views()

    def clear_diagnostics_log(self):
        self.diagnostic_entries.clear()
        self.refresh_diagnostics_views()

    def refresh_diagnostics_views(self):
        if not hasattr(self, "placeholder_toggles"):
            return
        cat_labels = {"player": "Player", "cd": "CD", "batch": "Batch", "encoder": "Encoder", "changelog": "Changelog"}
        if hasattr(self, "diagnostics_terminal"):
            lines = [f"[{stamp}] [{cat_labels.get(cat, cat)}] {msg}" for stamp, cat, msg in self.diagnostic_entries]
            self.diagnostics_terminal.setPlainText("\n".join(lines) if lines else "No diagnostic events recorded yet.")
        if hasattr(self, "shared_diagnostics_bar"):
            pinned = [
                f"[{stamp}] [{cat_labels.get(cat, cat)}] {msg}"
                for stamp, cat, msg in reversed(self.diagnostic_entries)
                if f"terminal_{cat}_all" in self.placeholder_toggles and self.placeholder_toggles[f"terminal_{cat}_all"].isChecked()
            ]
            if pinned:
                self.shared_diagnostics_bar.setText(pinned[0])
                self.shared_diagnostics_bar.setVisible(True)
            else:
                self.shared_diagnostics_bar.clear()
                self.shared_diagnostics_bar.setVisible(False)

    def report_media_status(self, message):
        self.activity.setText(message)
        self.statusBar().showMessage(message)
        self.append_diagnostic(self._infer_diagnostic_category(message), message)

    def report_media_error(self, message):
        self.report_media_status(message)
        self.show_message(self, QMessageBox.Icon.Warning, "Media operation failed", message,
                          QMessageBox.StandardButton.Ok, QMessageBox.StandardButton.Ok)

    def _apply_artwork_bytes(self, data: bytes, *, warn_invalid: bool = False):
        artwork = QPixmap()
        decoded_custom = bool(data) and artwork.loadFromData(data)
        if data and not decoded_custom and warn_invalid:
            self.report_media_status("Album artwork could not be decoded; using the default artwork.")
        if artwork.isNull():
            artwork = QPixmap(str(Path(__file__).with_name("default-album-art.png")))
        for art in self.findChildren(AlbumArt):
            art.artwork = artwork
            art.setAccessibleName("Album artwork" if decoded_custom else "Default 7ZLAF logo album artwork")
            art.update()
        for background in (self.pages.widget(0).widget(), self.full_screen_player.findChild(GlassBackground, "fullScreenBackground")):
            background.set_artwork(artwork)

    def _on_queue_list_row_changed(self, row: int):
        if row >= 0:
            self._last_selected_queue_row = row
            if self.media.path is None:
                self.refresh_playback()

    def _on_queue_table_selection_changed(self):
        selected = self.queue_table.selectionModel().selectedRows() if self.queue_table.selectionModel() else []
        if selected:
            self._last_selected_queue_row = selected[0].row()
            if self.media.path is None:
                self.refresh_playback()

    def _queued_cd_preview_item(self):
        paths = self.audio_queue.paths
        row = getattr(self, "_last_selected_queue_row", -1)
        if 0 <= row < len(paths):
            candidate = paths[row]
            return candidate if getattr(candidate, "is_cd_track", False) else None
        for item in paths:
            if getattr(item, "is_cd_track", False):
                return item
        return None

    def _on_transport_play(self):
        if (
            self.media.path is None
            and not self.media.shuffle
            and 0 <= getattr(self, "_last_selected_queue_row", -1) < len(self.audio_queue.paths)
        ):
            self.media.play_index(self._last_selected_queue_row)
            return
        self.media.toggle_play()

    def display_track(self, path, meta):
        self.displayed_path = path
        if path is not None:
            self.track_metadata[path] = meta
            self._previewed_cd_art_sig = None
        self._apply_artwork_bytes(meta.get("art_bytes", b""), warn_invalid=True)
        self.update_queue_view()
        self.refresh_playback()

    def refresh_playback(self):
        meta, path, engine = self.media.meta, self.media.path, self.media.engine
        if path is None and self.displayed_path is not None:
            self.display_track(None, {})
            return
        preview_cd = self._queued_cd_preview_item() if path is None else None
        preview_art_sig = (
            (preview_cd.identity, len(preview_cd.art_bytes), hash(preview_cd.art_bytes))
            if preview_cd is not None
            else None
        )
        if path is None and preview_art_sig != getattr(self, "_previewed_cd_art_sig", None):
            self._previewed_cd_art_sig = preview_art_sig
            self._apply_artwork_bytes(preview_cd.art_bytes if preview_cd is not None else b"")
        tags = meta.get("tags", {})
        if path is not None:
            title = tags.get("title") or path.stem
            artist = " - ".join(str(tags.get(key, "")) for key in ("artist", "album") if tags.get(key))
            format_text = f"{meta.get('mode_label', '')} - {meta.get('sample_rate', 0)} Hz"
            duration = float(meta.get("duration", 0))
        elif preview_cd is not None:
            title = preview_cd.title or preview_cd.name
            artist = " - ".join(str(v) for v in (preview_cd.artist, preview_cd.album, preview_cd.year) if v)
            format_text = "Audio CD queued (stopped) - click Play to start"
            duration = float(preview_cd.duration)
        else:
            title = "No track loaded"
            artist = ""
            format_text = "Select a queued track to play"
            duration = 0.0
        for label in self.findChildren(QLabel, "currentTrack"):
            label.setText(str(title))
            label.setToolTip(str(title))
        for label in self.findChildren(QLabel, "currentArtist"):
            label.setText(artist)
            label.setToolTip(artist)
        self.audio_format.setText(format_text)
        position = engine.get_time() if engine is not None and path else 0
        playing = False
        if engine is not None:
            with engine.lock:
                playing = engine.playing
        busy = "Decode" in self.media.jobs or self.media.closing
        for controls in self.transports:
            controls["play"].setEnabled(bool(self.audio_queue.paths) and not busy)
            controls["play"].setText("Ⅱ" if playing else "▶")
            controls["play"].setAccessibleName("Pause" if playing else "Play")
            for key in ("previous", "next"):
                controls[key].setEnabled(bool(self.audio_queue.paths) and not busy)
            controls["stop"].setEnabled(path is not None or busy)
            slider = controls["progress"]
            slider.setEnabled(path is not None and not busy)
            if not slider.isSliderDown():
                with QSignalBlocker(slider):
                    slider.setRange(0, max(1, int(duration * 1000)))
                    slider.setValue(int(position * 1000))
            controls["time"].setText(f"{int(position) // 60}:{int(position) % 60:02d} / {int(duration) // 60}:{int(duration) % 60:02d}")
            if "shuffle" in controls:
                shuf_btn = controls["shuffle"]
                with QSignalBlocker(shuf_btn):
                    shuf_btn.setChecked(self.media.shuffle)
                shuf_state = "On" if self.media.shuffle else "Off"
                shuf_btn.setText("\u21c4" if controls.get("compact") else f"Shuffle: {shuf_state}")
                shuf_btn.setAccessibleName(f"Shuffle: {shuf_state}")
                shuf_btn.setToolTip(f"Shuffle play order ({shuf_state})")
            if "loop" in controls:
                loop_btn = controls["loop"]
                mode = self.media.loop_mode
                with QSignalBlocker(loop_btn):
                    loop_btn.setChecked(mode != "off")
                compact_map = {"off": "\u21bb Off", "all": "\u21bb All", "one": "\u21bb 1"}
                full_map = {"off": "Loop: Off", "all": "Loop: All", "one": "Loop: One"}
                loop_btn.setText(compact_map[mode] if controls.get("compact") else full_map[mode])
                loop_btn.setAccessibleName(full_map[mode])
                loop_btn.setToolTip(f"{full_map[mode]} (click to cycle Off / All / One)")
            if "volume" in controls:
                with QSignalBlocker(controls["volume"]):
                    controls["volume"].setValue(round(self.media.volume * 100))
                cd_bypass = bool(getattr(path, "is_cd_track", False) and self.media.cd_dsp_bypass)
                bypassed = self.media.exclusive or cd_bypass
                controls["volume"].setEnabled(not bypassed)
                controls["volume"].setToolTip(
                    "Bypassed for bit-perfect output"
                    if self.media.exclusive
                    else ("Bypassed for direct CD DSP-bypass mode" if cd_bypass else "Software volume")
                )
        if hasattr(self, "clear_player_queue_button"):
            self.clear_player_queue_button.setEnabled(bool(self.audio_queue.paths))

    def apply_equalizer(self):
        if not hasattr(self, "eq_sliders") or len(self.eq_sliders) != 10:
            return
        enabled = self.placeholder_toggles["eq_on_var"].isChecked()
        gains = [slider.value() for slider in self.eq_sliders]
        self.settings.setValue("audio/eq_enabled", enabled)
        for index, gain in enumerate(gains):
            self.settings.setValue(f"audio/eq_band_{index}", gain)
        self.sync_settings()
        self.media.set_equalizer(enabled, gains)

    def update_spectrum(self, samples, sample_rate=44100):
        visualizers = [widget for widget in self.findChildren(SpectrumPreview) if widget.isVisible()]
        if visualizers:
            levels = SpectrumPreview.levels(samples, sample_rate)
            for visualizer in visualizers:
                visualizer.set_levels(levels)

    def mode_button(self, text, name, callback):
        button = QToolButton()
        button.setObjectName(name)
        button.setText(text)
        button.setAccessibleName(text)
        button.clicked.connect(callback)
        return button

    def register_appearance_dialog(self, dialog):
        dialog.opacity_effect = None
        if self.wayland_opacity:
            dialog.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
            dialog.setAttribute(Qt.WidgetAttribute.WA_StyledBackground)
            dialog.opacity_effect = QGraphicsOpacityEffect(dialog)
            dialog.setGraphicsEffect(dialog.opacity_effect)
        self.appearance_dialogs.append(dialog)
        dialog.destroyed.connect(lambda: self.appearance_dialogs.remove(dialog))
        if hasattr(self, "glass_checkbox"):
            self.apply_dialog_appearance(dialog)

    def create_appearance_dialog(self, parent, flags=Qt.WindowType.Widget):
        return AppearanceDialog(self, parent, flags)

    def show_message(self, parent, icon, title, text, buttons, default):
        dialog = AppearanceMessageBox(self, parent)
        dialog.setIcon(icon)
        dialog.setWindowTitle(title)
        dialog.setTextFormat(Qt.TextFormat.PlainText)
        dialog.setText(text)
        dialog.setStandardButtons(buttons)
        dialog.setDefaultButton(default)
        result = dialog.exec()
        dialog.deleteLater()
        return result

    def apply_dialog_appearance(self, dialog):
        enabled = self.opacity_supported and self.glass_checkbox.isChecked()
        opacity = self.opacity_slider.value() / 100 if enabled else 1.0
        if dialog.opacity_effect is not None:
            dialog.opacity_effect.setOpacity(opacity)
            dialog.opacity_effect.setEnabled(enabled and opacity < 1.0)
        elif self.opacity_supported:
            dialog.setWindowOpacity(opacity)
        if dialog.isVisible():
            mica = self.mica_checkbox.isChecked() if self.mica_supported else None
            error = apply_native_window_style(dialog, self.is_dark_theme(), mica)
            if error:
                self.mica_status.setText(error)

    def create_mini_player(self):
        dialog = PortraitMiniPlayer(self)
        dialog.setObjectName("miniPlayer")
        dialog.setWindowTitle("7ZLAF Studio - Mini player")
        layout = QVBoxLayout(dialog)
        layout.setContentsMargins(12, 12, 12, 12)
        layout.setSpacing(8)
        layout.addWidget(MiniAlbumArt(), 0, Qt.AlignmentFlag.AlignHCenter)
        for name in ("currentTrack", "currentArtist"):
            label = QLabel("No track loaded" if name == "currentTrack" else "")
            label.setObjectName(name)
            label.setWordWrap(True)
            label.setAlignment(Qt.AlignmentFlag.AlignCenter)
            label.setMaximumHeight(44)
            layout.addWidget(label)
        layout.addStretch()
        layout.addWidget(self.transport(compact=True))
        footer = QHBoxLayout()
        footer.addWidget(self.mode_button("Full screen", "miniFullScreen", self.open_full_screen))
        footer.addStretch()
        footer.addWidget(self.mode_button("Close", "closeMiniPlayer", dialog.close))
        layout.addLayout(footer)
        return dialog

    def create_full_screen_player(self):
        dialog = self.create_appearance_dialog(self, Qt.WindowType.Window | Qt.WindowType.FramelessWindowHint)
        dialog.setObjectName("fullScreenPlayer")
        dialog.setWindowTitle("7ZLAF Studio - Full-screen playback preview")
        layout = QVBoxLayout(dialog)
        layout.setContentsMargins(16, 16, 16, 16)
        header = QHBoxLayout()
        title = QLabel("Now playing")
        title.setObjectName("title")
        header.addWidget(title)
        header.addStretch()
        header.addWidget(self.mode_button("Mini player", "fullScreenMiniPlayer", self.open_mini_player))
        header.addWidget(self.mode_button("Exit full screen", "exitFullScreen", dialog.close))
        layout.addLayout(header)
        stage = GlassBackground()
        stage.setObjectName("fullScreenBackground")
        stage_layout = QVBoxLayout(stage)
        stage_layout.setContentsMargins(20, 20, 20, 20)
        stage_layout.addStretch()
        art = AlbumArt(264)
        stage.set_artwork(art.artwork)
        stage_layout.addWidget(art, 0, Qt.AlignmentFlag.AlignHCenter)
        track = QLabel("No track loaded")
        track.setObjectName("currentTrack")
        track.setAlignment(Qt.AlignmentFlag.AlignCenter)
        track.setStyleSheet("font-size: 24px; font-weight: 600;")
        track.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        stage_layout.addWidget(track)
        artist = QLabel()
        artist.setObjectName("currentArtist")
        artist.setAlignment(Qt.AlignmentFlag.AlignCenter)
        stage_layout.addWidget(artist)
        visualizer = SpectrumPreview()
        visualizer.setMaximumSize(640, 126)
        vis_row = QHBoxLayout()
        vis_row.setContentsMargins(0, 0, 0, 0)
        vis_row.addStretch(1)
        vis_row.addWidget(visualizer, 4)
        vis_row.addStretch(1)
        stage_layout.addLayout(vis_row)
        notice = QLabel("Shared playback and artwork with the main player")
        notice.setAlignment(Qt.AlignmentFlag.AlignCenter)
        notice.setWordWrap(True)
        stage_layout.addWidget(notice)
        stage_layout.addStretch()
        scroll = QScrollArea()
        scroll.setObjectName("fullScreenStageScroll")
        scroll.setWidgetResizable(True)
        scroll.setWidget(stage)
        layout.addWidget(scroll, 1)
        layout.addWidget(self.transport())
        return dialog

    def open_mini_player(self):
        self.full_screen_player.close()
        self.mini_player.showNormal()
        self.mini_player.raise_()
        self.mini_player.activateWindow()

    def open_full_screen(self):
        self.mini_player.close()
        self.full_screen_player.setScreen(self.screen())
        self.full_screen_player.showFullScreen()
        self.full_screen_player.raise_()
        self.full_screen_player.activateWindow()

    def create_settings_button(self):
        button = QToolButton(self)
        button.setObjectName("appearanceSettings")
        button.setText("Settings")
        button.setToolTip("Application, audio output, CD ripper, appearance and diagnostics settings")
        self.settings_dialog = self.create_appearance_dialog(self)
        self.settings_dialog.setObjectName("appearanceDialog")
        self.settings_dialog.setWindowTitle("7ZLAF Studio - Settings")
        self.settings_dialog.setMinimumWidth(420)
        self.settings_dialog.resize(680, 660)
        dialog_layout = QVBoxLayout(self.settings_dialog)
        self.runtime_info = QLabel(
            f"{PREVIEW_VERSION}\nQt {qVersion()} | {QSysInfo.prettyProductName()}\n"
            f"Display backend: {QApplication.platformName()}", self.settings_dialog
        )
        self.runtime_info.setObjectName("runtimeInfo")
        self.runtime_info.setWordWrap(True)
        self.runtime_info.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        dialog_layout.addWidget(self.runtime_info)
        notice = QLabel("Settings persist locally across sessions. Bit-perfect hardware output requires exclusive WASAPI or direct ALSA hw access; direct CD DSP bypass alone still routes through the OS mixer when shared output is selected.")
        notice.setObjectName("placeholderNotice")
        notice.setWordWrap(True)
        dialog_layout.addWidget(notice)
        self.settings_tabs = WrappingSettingsTabs(self.settings_dialog)
        self.settings_tabs.setObjectName("settingsTabs")
        self.settings_tabs.setAccessibleName("Settings categories")
        dialog_layout.addWidget(self.settings_tabs, 1)
        layout = self.create_settings_tab("Appearance")
        layout.addWidget(QLabel("Color theme", self.settings_dialog))
        self.theme_combo = QComboBox(self.settings_dialog)
        self.theme_combo.setObjectName("colorTheme")
        self.theme_combo.setAccessibleName("Color theme")
        for label, value in (("Use system setting", "system"), ("Light", "light"), ("Dark", "dark")):
            self.theme_combo.addItem(label, value)
        theme = self.settings.value("appearance/theme", "system", type=str)
        index = self.theme_combo.findData(theme)
        self.theme_combo.setCurrentIndex(index if index >= 0 else 0)
        layout.addWidget(self.theme_combo)
        self.mica_checkbox = QCheckBox("Windows Mica window frame", self.settings_dialog)
        self.mica_checkbox.setObjectName("micaEnabled")
        self.mica_checkbox.setChecked(self.settings.value("appearance/mica", True, type=bool))
        self.mica_checkbox.setEnabled(self.mica_supported)
        layout.addWidget(self.mica_checkbox)
        self.mica_status = QLabel(self.settings_dialog)
        self.mica_status.setWordWrap(True)
        layout.addWidget(self.mica_status)
        self.glass_checkbox = QCheckBox("Transparent window (Aero alpha)", self.settings_dialog)
        self.glass_checkbox.setObjectName("glassEnabled")
        self.glass_checkbox.setChecked(self.settings.value("glass/enabled", False, type=bool))
        self.glass_checkbox.setEnabled(self.opacity_supported)
        layout.addWidget(self.glass_checkbox)
        self.opacity_label = QLabel(self.settings_dialog)
        layout.addWidget(self.opacity_label)
        self.opacity_slider = QSlider(Qt.Orientation.Horizontal, self.settings_dialog)
        self.opacity_slider.setObjectName("glassOpacity")
        self.opacity_slider.setAccessibleName("Window opacity")
        self.opacity_slider.setRange(60, 100)
        self.opacity_slider.setValue(self.settings.value("glass/opacity", 94, type=int))
        layout.addWidget(self.opacity_slider)
        self.glass_status = QLabel(self.settings_dialog)
        self.glass_status.setWordWrap(True)
        layout.addWidget(self.glass_status)
        self.shaft_checkbox = QCheckBox("Windows 7-inspired light shafts", self.settings_dialog)
        self.shaft_checkbox.setObjectName("lightShaftsEnabled")
        self.shaft_checkbox.setChecked(self.settings.value("glass/shafts", True, type=bool))
        layout.addWidget(self.shaft_checkbox)
        self.shaft_label = QLabel(self.settings_dialog)
        layout.addWidget(self.shaft_label)
        self.shaft_slider = QSlider(Qt.Orientation.Horizontal, self.settings_dialog)
        self.shaft_slider.setObjectName("lightShaftStrength")
        self.shaft_slider.setAccessibleName("Light shaft intensity")
        self.shaft_slider.setRange(0, 100)
        self.shaft_slider.setValue(self.settings.value("glass/shaft_strength", 55, type=int))
        layout.addWidget(self.shaft_slider)
        self.blur_label = QLabel(self.settings_dialog)
        layout.addWidget(self.blur_label)
        self.blur_slider = QSlider(Qt.Orientation.Horizontal, self.settings_dialog)
        self.blur_slider.setObjectName("glassBlur")
        self.blur_slider.setAccessibleName("Simulated glass blur radius")
        self.blur_slider.setRange(0, 30)
        self.blur_slider.setValue(self.settings.value("glass/blur", 8, type=int))
        layout.addWidget(self.blur_slider)
        self.edge_label = QLabel(self.settings_dialog)
        layout.addWidget(self.edge_label)
        self.edge_slider = QSlider(Qt.Orientation.Horizontal, self.settings_dialog)
        self.edge_slider.setObjectName("glassEdges")
        self.edge_slider.setAccessibleName("Simulated glass edge refraction")
        self.edge_slider.setRange(0, 100)
        self.edge_slider.setValue(self.settings.value("glass/edges", 60, type=int))
        layout.addWidget(self.edge_slider)
        explanation = QLabel("Blur, edge refraction and light shafts affect the simulated page background, not the desktop or controls.", self.settings_dialog)
        explanation.setWordWrap(True)
        layout.addWidget(explanation)
        category_layouts = {"Appearance": layout}
        self.placeholder_toggles = {}
        backend = "WASAPI exclusive" if sys.platform == "win32" else "direct ALSA hardware"
        custom_labels = {
            "exclusive_var": f"Bit-perfect output ({backend})",
            "cd_eject_done_var": "Auto-eject after successful rip",
            "cd_auto_load_var": "Automatically load inserted CDs into player queue (never auto-play)",
            "cd_bitperfect_var": "Direct CD DSP bypass (bypass volume & EQ)",
            "cd_use_c2_var": "C2 error pointers (Windows SPTD / Linux SG_IO)",
            "cd_ctdb_var": "CTDB whole-disc verify and Reed-Solomon repair (online)",
        }
        custom_tooltips = {
            "aero_theme_var": "Use glossy Windows 7 Aero gradients on bars and panels; uncheck for flat modern chrome.",
            "aero_art_bg_var": "Composite blurred album artwork into page and full-screen glass backgrounds.",
            "aero_fx_var": "Enable simulated glass blur, edge refraction and light shafts on page backgrounds.",
            "exclusive_var": f"Requires a selected {backend} device; bypasses volume and EQ. No shared fallback.",
            "autoload_sibling_folder_var": "When opening a single audio file into an empty queue or via CLI, also queue sibling audio files from its folder.",
            "eq_on_var": "10-band software equalizer (bypassed during exclusive bit-perfect or direct CD DSP-bypass playback).",
            "cd_auto_load_var": "Automatically load inserted audio CDs into the player queue in stopped state (never auto-plays). Turning this off leaves CD ripper disc detection and online metadata lookup active.",
            "cd_bitperfect_var": "Bypass software volume and EQ for direct CD playback. Hardware bit-perfect output also requires exclusive WASAPI or direct ALSA.",
            "cd_use_c2_var": "Probe optical drive C2 error pointers via Windows SCSI pass-through or Linux SG_IO; fail rather than silently downgrading if unsupported.",
            "cd_ctdb_var": "Stage all disc audio tracks, query CUETools DB (db.cuetools.net) over HTTPS to verify CRCs, and attempt GF(2^16) RS repair before publishing WAV or .7ZLAF tracks. Certificate failures stop verification.",
            "cd_embed_art_var": "Embed available artwork in ripped WAV or .7ZLAF tracks without changing audio.",
            "cd_savelog_var": "Save a new log after all selected tracks succeed; existing logs are never overwritten.",
            "cd_eject_done_var": "Eject only after all tracks and the requested log are saved.",
            "cd_autoload_var": "Add newly completed tracks to the player queue without starting playback.",
            "embed_art_var": "Copy available artwork into converted files.",
            "batch_embed_art_var": "Copy available artwork into converted files.",
            "batch_online_missing_var": "Send track title and artist to iTunes to fill missing tags or artwork; requires a unique exact match.",
            "batch_autoload_var": "Add newly completed tracks to the player queue without starting playback.",
            "batch_override_tags_var": "Apply nonempty artist, album and year fields from the batch page.",
            "apply_tags_var": "Apply metadata tag edits when saving a verified v5 copy.",
            "apply_art_var": "Apply album art changes when saving a verified v5 copy.",
            "terminal_player_all": "Pin live Player status and error events to the cross-tab diagnostics bar.",
            "terminal_cd_all": "Pin live CD ripper and direct CD events to the cross-tab diagnostics bar.",
            "terminal_batch_all": "Pin live Batch converter events to the cross-tab diagnostics bar.",
            "terminal_encoder_all": "Pin live Single-track encoder and Metadata events to the cross-tab diagnostics bar.",
            "terminal_changelog_all": "Pin Change-log viewer events to the cross-tab diagnostics bar.",
        }
        self.cd_playback_settings_section = QFrame()
        self.cd_playback_settings_section.setObjectName("cdPlaybackSettingsSection")
        cd_playback_sec_layout = QVBoxLayout(self.cd_playback_settings_section)
        cd_playback_sec_layout.setContentsMargins(0, 8, 0, 0)
        cd_playback_sec_layout.setSpacing(6)
        cd_playback_heading = QLabel("CD playback")
        cd_playback_heading.setObjectName("sectionTitle")
        cd_playback_sec_layout.addWidget(cd_playback_heading)
        for category, key, label, default in LEGACY_TOGGLES:
            if category not in category_layouts:
                category_layouts[category] = self.create_settings_tab(category)
            live_output = (sys.platform.startswith("linux") or sys.platform == "win32") and key == "exclusive_var"
            live_eq = key == "eq_on_var"
            live_c2 = key == "cd_use_c2_var" and (sys.platform.startswith("linux") or sys.platform == "win32")
            toggle = QCheckBox(custom_labels.get(key, label))
            toggle.setObjectName(key)
            toggle.setToolTip(custom_tooltips.get(key, label))
            setting_key = "audio/exclusive" if live_output else "audio/eq_enabled" if live_eq else "cd/use_c2" if live_c2 else f"placeholders/{key}"
            saved_default = self.settings.value(f"placeholders/{key}", default, type=bool) if live_eq else default
            toggle.setChecked(self.settings.value(setting_key, saved_default, type=bool))
            if live_c2:
                toggle.toggled.connect(self.save_cd_c2_setting)
            elif not live_output and not live_eq:
                toggle.toggled.connect(self.save_placeholder_settings)
            if key in ("aero_theme_var", "aero_art_bg_var", "aero_fx_var"):
                toggle.toggled.connect(self.save_glass_settings)
            elif key == "cd_bitperfect_var":
                toggle.toggled.connect(lambda checked: self.media.set_cd_playback_options(dsp_bypass=checked))
            elif key.startswith("terminal_"):
                toggle.toggled.connect(self.refresh_diagnostics_views)
            if key in ("cd_auto_load_var", "cd_bitperfect_var"):
                cd_playback_sec_layout.addWidget(toggle)
            else:
                category_layouts[category].addWidget(toggle)
            self.placeholder_toggles[key] = toggle
        self.cd_auto_metadata_checkbox = QCheckBox("Automatically look up CD metadata and cover art online")
        self.cd_auto_metadata_checkbox.setObjectName("cdAutoMetadata")
        self.cd_auto_metadata_checkbox.setToolTip(
            "When an audio CD is scanned or auto-detected, send only the disc table of contents (never audio) "
            "to online providers to populate track titles, artist, album, year, and cover art for player and ripper."
        )
        self.cd_auto_metadata_checkbox.setChecked(
            self.settings.value("cd/auto_online_metadata", True, type=bool)
        )
        self.cd_playback_auto_metadata_checkbox = QCheckBox("Automatically look up CD metadata and cover art online")
        self.cd_playback_auto_metadata_checkbox.setObjectName("cdPlaybackAutoMetadata")
        self.cd_playback_auto_metadata_checkbox.setToolTip(self.cd_auto_metadata_checkbox.toolTip())
        self.cd_playback_auto_metadata_checkbox.setChecked(self.cd_auto_metadata_checkbox.isChecked())
        self.cd_auto_metadata_checkbox.toggled.connect(self._on_ripper_auto_metadata_toggled)
        self.cd_playback_auto_metadata_checkbox.toggled.connect(self._on_playback_auto_metadata_toggled)
        cd_playback_sec_layout.addWidget(self.cd_playback_auto_metadata_checkbox)
        self.cd_playback_c2_checkbox = QCheckBox("C2 error pointers for direct CD playback (Windows SPTD / Linux SG_IO)")
        self.cd_playback_c2_checkbox.setObjectName("cdPlaybackUseC2")
        self.cd_playback_c2_checkbox.setToolTip(custom_tooltips["cd_use_c2_var"])
        self.cd_playback_c2_checkbox.setChecked(self.placeholder_toggles["cd_use_c2_var"].isChecked())
        self.cd_playback_c2_checkbox.toggled.connect(self._on_playback_c2_toggled)
        cd_playback_sec_layout.addWidget(self.cd_playback_c2_checkbox)
        cd_layout = category_layouts["CD ripper"]
        cd_layout.insertWidget(0, self.cd_auto_metadata_checkbox)
        self.media.set_cd_playback_options(
            use_c2=self.placeholder_toggles["cd_use_c2_var"].isChecked(),
            dsp_bypass=self.placeholder_toggles["cd_bitperfect_var"].isChecked(),
        )
        if sys.platform.startswith("linux") or sys.platform == "win32":
            self.linux_output = LinuxPlaybackSettings(self.media, self.settings, self.placeholder_toggles["exclusive_var"])
            category_layouts["Playback"].addWidget(self.linux_output)
            self.placeholder_toggles["exclusive_var"].toggled.connect(self.sync_settings)
        category_layouts["Playback"].addWidget(self.cd_playback_settings_section)
        self.placeholder_toggles["eq_on_var"].toggled.connect(self.apply_equalizer)
        conv_layout = category_layouts["Conversion"]
        enc_label = QLabel("Encoder backend (single-track, batch conversion and .7ZLAF CD ripping):")
        enc_label.setObjectName("encoderBackendLabel")
        enc_label.setWordWrap(True)
        conv_layout.addWidget(enc_label)
        self.encoder_backend_combo = QComboBox()
        self.encoder_backend_combo.setObjectName("encoderBackend")
        self.encoder_backend_combo.setAccessibleName("Encoder backend")
        for spec in ENCODER_BACKEND_SPECS:
            self.encoder_backend_combo.addItem(spec.label, spec.id)
        raw_saved_backend = self.settings.value("conversion/encoder_backend", None, type=str)
        saved_backend = str(raw_saved_backend or DEFAULT_ENCODER_BACKEND).strip()
        resolve_saved_fn = getattr(_low_end_encoder, "resolve_saved_encoder_backend", None)
        if callable(resolve_saved_fn):
            initial_backend, invalid_saved_backend, resolved_warning = resolve_saved_fn(
                raw_saved_backend if raw_saved_backend is not None else DEFAULT_ENCODER_BACKEND
            )
        else:
            invalid_saved_backend = saved_backend not in ENCODER_BACKENDS_BY_ID
            initial_backend = DEFAULT_ENCODER_BACKEND if invalid_saved_backend else saved_backend
            resolved_warning = (
                f"Unrecognized saved encoder backend '{saved_backend}' was ignored; using {get_encoder_backend_spec(DEFAULT_ENCODER_BACKEND).label}."
                if invalid_saved_backend
                else ""
            )
        self.encoder_backend_combo.setCurrentIndex(max(0, self.encoder_backend_combo.findData(initial_backend)))
        conv_layout.addWidget(self.encoder_backend_combo)
        self.encoder_backend_note = QLabel()
        self.encoder_backend_note.setObjectName("encoderBackendNote")
        self.encoder_backend_note.setWordWrap(True)
        conv_layout.addWidget(self.encoder_backend_note)
        self.update_encoder_backend_note()
        self.encoder_backend_combo.currentIndexChanged.connect(self.save_encoder_backend_setting)
        self.encoder_benchmark = EncoderBenchmarkPanel(
            self.media, self.encoder_backend_combo.currentData,
            lambda: self.single_conversion.profile.currentText(),
            lambda: getattr(self, "_hwinfo_report", None),
        )
        conv_layout.addWidget(self.encoder_benchmark)
        diag_layout = category_layouts["Diagnostics"]
        diag_note = QLabel("Live session diagnostics log. Enable any category above to pin its latest event across all tabs.")
        diag_note.setWordWrap(True)
        diag_layout.addWidget(diag_note)
        clear_diag = QPushButton("Clear diagnostics log")
        clear_diag.setObjectName("clearDiagnosticsLog")
        clear_diag.clicked.connect(self.clear_diagnostics_log)
        diag_layout.addWidget(clear_diag)
        self.diagnostics_terminal = QTextBrowser()
        self.diagnostics_terminal.setObjectName("diagnosticsTerminal")
        self.diagnostics_terminal.setAccessibleName("Diagnostics event log")
        self.diagnostics_terminal.setMinimumHeight(140)
        diag_layout.addWidget(self.diagnostics_terminal, 1)
        self.refresh_diagnostics_views()
        for cat_name, category_layout in category_layouts.items():
            if cat_name != "Diagnostics":
                category_layout.addStretch()
        self.create_system_info_tab()
        self.settings_status = QLabel(self.settings_dialog)
        self.settings_status.setObjectName("settingsStatus")
        self.settings_status.setWordWrap(True)
        self._startup_settings_warning = resolved_warning if invalid_saved_backend else ""
        if self._startup_settings_warning:
            self.settings_status.setText(self._startup_settings_warning)
        dialog_layout.addWidget(self.settings_status)
        footer = QHBoxLayout()
        about = QPushButton("About 7ZLAF Studio", self.settings_dialog)
        about.setObjectName("openAbout")
        about.clicked.connect(self.open_about)
        footer.addWidget(about)
        reset = QPushButton("Reset all settings...", self.settings_dialog)
        reset.setObjectName("resetAllSettings")
        reset.clicked.connect(self.reset_all_settings)
        footer.addWidget(reset)
        close = QDialogButtonBox(QDialogButtonBox.StandardButton.Close, parent=self.settings_dialog)
        close.rejected.connect(self.settings_dialog.close)
        footer.addWidget(close)
        dialog_layout.addLayout(footer)
        button.clicked.connect(self.open_settings)
        self.theme_combo.currentIndexChanged.connect(self.save_glass_settings)
        self.mica_checkbox.toggled.connect(self.save_glass_settings)
        self.glass_checkbox.toggled.connect(self.save_glass_settings)
        self.opacity_slider.valueChanged.connect(self.save_glass_settings)
        self.shaft_checkbox.toggled.connect(self.save_glass_settings)
        self.shaft_slider.valueChanged.connect(self.save_glass_settings)
        self.blur_slider.valueChanged.connect(self.save_glass_settings)
        self.edge_slider.valueChanged.connect(self.save_glass_settings)
        return button

    def create_settings_tab(self, title):
        scroll = QScrollArea(self.settings_tabs)
        scroll.setObjectName("settingsScroll")
        scroll.setWidgetResizable(True)
        content = QWidget()
        content.setObjectName("settingsContent")
        layout = QVBoxLayout(content)
        layout.setContentsMargins(12, 12, 12, 12)
        layout.setSpacing(10)
        scroll.setWidget(content)
        self.settings_tabs.addTab(scroll, title)
        return layout

    def create_system_info_tab(self):
        layout = self.create_settings_tab("System info")
        note = QLabel("Detect system and GPU hardware locally using the bundled MIT-licensed lfreist/hwinfo library on Windows and Linux. No separate HWiNFO application, Pro licence, downloads or elevation required. Native OS diagnostics remain available if the helper fails or device access is restricted.")
        note.setWordWrap(True)
        layout.addWidget(note)
        renderer = QLabel("Rendering diagnostics: Qt Widgets / QPainter simulated glass. A detected GPU is hardware inventory, not proof the preview uses that GPU or has hardware-accelerated playback.")
        renderer.setWordWrap(True)
        layout.addWidget(renderer)
        row = QHBoxLayout()
        self.system_info_refresh = QPushButton("Detect / refresh system info")
        self.system_info_refresh.setObjectName("detectSystemInfo")
        self.system_info_refresh.clicked.connect(self.refresh_system_info)
        row.addWidget(self.system_info_refresh)
        self.system_info_copy = QPushButton("Copy report")
        self.system_info_copy.setObjectName("copySystemInfo")
        self.system_info_copy.setEnabled(False)
        self.system_info_copy.clicked.connect(lambda: QApplication.clipboard().setText(self.system_info_report.toPlainText()))
        row.addWidget(self.system_info_copy)
        layout.addLayout(row)
        self.system_info_status = QLabel("Not queried. Select Detect to run a local hardware inventory.")
        self.system_info_status.setWordWrap(True)
        layout.addWidget(self.system_info_status)
        self.system_info_report = QTextBrowser()
        self.system_info_report.setObjectName("systemInfoReport")
        self.system_info_report.setAccessibleName("System and GPU detection report")
        self.system_info_report.setOpenExternalLinks(False)
        self.system_info_report.setOpenLinks(False)
        self.system_info_report.setMinimumHeight(180)
        self.system_info_report.setPlainText(self.runtime_info.text())
        layout.addWidget(self.system_info_report, 1)

    def refresh_system_info(self):
        if not getattr(self, "_startup_cd_polled", False):
            self._startup_cd_polled = True
            if hasattr(self, "disc_page") and self.disc_page.monitor_timer.isActive():
                self.disc_page.poll_disc()
        if self.system_info_worker is not None:
            return
        self.system_info_refresh.setEnabled(False)
        self.system_info_copy.setEnabled(False)
        self.system_info_status.setText("Detecting hardware in the background...")
        worker = SystemInfoWorker(self)
        self.system_info_worker = worker
        worker.report_ready.connect(self.show_system_info)
        worker.finished.connect(self.finish_system_info)
        worker.start()

    def show_system_info(self, report):
        self._hwinfo_report = report
        _low_end_encoder.set_cached_hwinfo_report(report)
        self.system_info_report.setPlainText(f"{self.runtime_info.text()}\n\n{report}")
        self.system_info_copy.setEnabled(True)
        self.system_info_status.setText("Detection finished. Source and any provider failures are listed in the report.")
        self.update_encoder_backend_note()

    def finish_system_info(self):
        worker = self.system_info_worker
        if worker.report is None:
            self.system_info_status.setText("Hardware detection ended without a report. See console diagnostics for errors.")
        self.system_info_refresh.setEnabled(True)
        self.system_info_worker = None
        worker.deleteLater()

    def update_encoder_backend_note(self):
        backend = self.encoder_backend_combo.currentData()
        spec = get_encoder_backend_spec(backend)
        self.encoder_backend_combo.setToolTip(spec.description)
        budget_note = _low_end_encoder.encoder_backend_notice_text(
            backend, hwinfo_report=getattr(self, "_hwinfo_report", None),
        )
        self.encoder_backend_note.setText(f"{spec.description}\n\n{budget_note}")

    def save_encoder_backend_setting(self):
        self._startup_settings_warning = ""
        backend = normalize_encoder_backend(self.encoder_backend_combo.currentData())
        self.settings.setValue("conversion/encoder_backend", backend)
        self.update_encoder_backend_note()
        if hasattr(self, "single_conversion"):
            self.single_conversion.refresh_encoder_notice()
        if hasattr(self, "batch_conversion"):
            self.batch_conversion.refresh_encoder_notice()
        if hasattr(self, "disc_page"):
            self.disc_page._update_format_ui()
        self.sync_settings()

    def _on_playback_c2_toggled(self, checked: bool):
        with QSignalBlocker(self.placeholder_toggles["cd_use_c2_var"]):
            self.placeholder_toggles["cd_use_c2_var"].setChecked(checked)
        self.save_cd_c2_setting()

    def save_cd_c2_setting(self):
        checked = self.placeholder_toggles["cd_use_c2_var"].isChecked()
        if hasattr(self, "cd_playback_c2_checkbox"):
            with QSignalBlocker(self.cd_playback_c2_checkbox):
                self.cd_playback_c2_checkbox.setChecked(checked)
        self.settings.setValue("cd/use_c2", checked)
        self.media.set_cd_playback_options(use_c2=checked)
        self.sync_settings()

    def save_placeholder_settings(self):
        for key, toggle in self.placeholder_toggles.items():
            if key == "eq_on_var" or ((sys.platform.startswith("linux") or sys.platform == "win32") and key in ("cd_use_c2_var", "exclusive_var")):
                continue
            self.settings.setValue(f"placeholders/{key}", toggle.isChecked())
        self.sync_settings()

    def sync_settings(self):
        self.settings.sync()
        if self.settings.status() != QSettings.Status.NoError:
            self.settings_status.setText("Settings could not be saved. Check your settings storage permissions.")
        elif getattr(self, "_startup_settings_warning", ""):
            self.settings_status.setText(self._startup_settings_warning)
        else:
            self.settings_status.clear()

    def _on_ripper_auto_metadata_toggled(self, checked: bool):
        if hasattr(self, "cd_playback_auto_metadata_checkbox"):
            with QSignalBlocker(self.cd_playback_auto_metadata_checkbox):
                self.cd_playback_auto_metadata_checkbox.setChecked(checked)
        self.save_cd_auto_metadata_setting()

    def _on_playback_auto_metadata_toggled(self, checked: bool):
        self.cd_auto_metadata_checkbox.setChecked(checked)

    def save_cd_auto_metadata_setting(self):
        checked = self.cd_auto_metadata_checkbox.isChecked()
        if hasattr(self, "cd_playback_auto_metadata_checkbox"):
            with QSignalBlocker(self.cd_playback_auto_metadata_checkbox):
                self.cd_playback_auto_metadata_checkbox.setChecked(checked)
        self.settings.setValue("cd/auto_online_metadata", checked)
        self.sync_settings()

    def reset_all_settings(self):
        result = self.show_message(
            self.settings_dialog, QMessageBox.Icon.Question, "Reset all preview settings?",
            "Restore all appearance and placeholder settings to their defaults?\n"
            "This only affects the Qt preview. Classic player settings, installer folders and media files are not changed.",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
            QMessageBox.StandardButton.No,
        )
        if result != QMessageBox.StandardButton.Yes:
            return
        controls = [self.theme_combo, self.mica_checkbox, self.glass_checkbox, self.opacity_slider,
                    self.shaft_checkbox, self.shaft_slider, self.blur_slider, self.edge_slider,
                    self.encoder_backend_combo, self.cd_auto_metadata_checkbox,
                    self.cd_playback_auto_metadata_checkbox, self.cd_playback_c2_checkbox,
                    *self.placeholder_toggles.values()]
        blockers = [QSignalBlocker(control) for control in controls]
        self.theme_combo.setCurrentIndex(self.theme_combo.findData("system"))
        self.mica_checkbox.setChecked(True)
        self.glass_checkbox.setChecked(False)
        self.opacity_slider.setValue(94)
        self.shaft_checkbox.setChecked(True)
        self.shaft_slider.setValue(55)
        self.blur_slider.setValue(8)
        self.edge_slider.setValue(60)
        self.encoder_backend_combo.setCurrentIndex(self.encoder_backend_combo.findData(DEFAULT_ENCODER_BACKEND))
        self.cd_auto_metadata_checkbox.setChecked(True)
        self.cd_playback_auto_metadata_checkbox.setChecked(True)
        for category, key, label, default in LEGACY_TOGGLES:
            self.placeholder_toggles[key].setChecked(default)
        self.cd_playback_c2_checkbox.setChecked(self.placeholder_toggles["cd_use_c2_var"].isChecked())
        del blockers
        if sys.platform.startswith("linux") or sys.platform == "win32":
            self.linux_output.reset()
        for slider in self.eq_sliders:
            slider.setValue(0)
        self.apply_equalizer()
        if sys.platform.startswith("linux") or sys.platform == "win32":
            self.save_cd_c2_setting()
        self.media.set_cd_playback_options(dsp_bypass=self.placeholder_toggles["cd_bitperfect_var"].isChecked())
        self.refresh_diagnostics_views()
        self.save_encoder_backend_setting()
        self.save_cd_auto_metadata_setting()
        self.save_glass_settings()
        self.save_placeholder_settings()

    def open_settings(self):
        self.settings_dialog.show()
        self.settings_dialog.raise_()
        self.settings_dialog.activateWindow()

    def open_about(self):
        dialog = self.create_appearance_dialog(self.settings_dialog)
        dialog.setObjectName("aboutDialog")
        dialog.setWindowTitle("About 7ZLAF Studio")
        dialog.resize(560, 560)
        layout = QVBoxLayout(dialog)
        heading = QHBoxLayout()
        logo = QLabel(dialog)
        logo.setPixmap(self.windowIcon().pixmap(64, 64))
        heading.addWidget(logo)
        details = QLabel(f"7ZLAF Studio\nExperimental Qt preview\nVersion: {PREVIEW_VERSION}", dialog)
        details.setObjectName("aboutVersion")
        details.setWordWrap(True)
        heading.addWidget(details, 1)
        layout.addLayout(heading)
        notice = QLabel(f"{PREVIEW_VERSION}: responsive player and full-screen controls, parallel encoding, direct .7ZLAF CD ripping and configurable CD loading without autoplay.", dialog)
        notice.setObjectName("aboutNotice")
        notice.setWordWrap(True)
        layout.addWidget(notice)
        runtime = QLabel(self.runtime_info.text(), dialog)
        runtime.setObjectName("aboutRuntime")
        runtime.setWordWrap(True)
        runtime.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        layout.addWidget(runtime)
        title = QLabel("Changes in this UI review", dialog)
        title.setObjectName("sectionTitle")
        layout.addWidget(title)
        changes = QLabel(PREVIEW_CHANGES, dialog)
        changes.setObjectName("aboutChanges")
        changes.setWordWrap(True)
        scroll = QScrollArea(dialog)
        scroll.setObjectName("aboutScroll")
        scroll.setMinimumHeight(110)
        scroll.setWidgetResizable(True)
        scroll.setWidget(changes)
        layout.addWidget(scroll, 1)
        ai_title = QLabel("AI Disclosure", dialog)
        ai_title.setObjectName("sectionTitle")
        layout.addWidget(ai_title)
        ai_disclosure = QLabel(ABOUT_AI_DISCLOSURE, dialog)
        ai_disclosure.setObjectName("aboutAiDisclosure")
        ai_disclosure.setWordWrap(True)
        ai_disclosure.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        layout.addWidget(ai_disclosure)
        link = QLabel(CHANGELOG_LINK_HTML.format(color="#8ed7ff" if self.is_dark_theme() else "#0067a3"), dialog)
        link.setObjectName("fullChangelogLink")
        link.setTextInteractionFlags(Qt.TextInteractionFlag.LinksAccessibleByMouse | Qt.TextInteractionFlag.LinksAccessibleByKeyboard)
        link.setOpenExternalLinks(False)
        link.linkActivated.connect(lambda: self.open_changelog(dialog))
        layout.addWidget(link)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok, parent=dialog)
        buttons.accepted.connect(dialog.accept)
        layout.addWidget(buttons)
        dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        dialog.show()

    def open_changelog(self, parent):
        try:
            page = Path(__file__).with_name("full-changelog.html").read_text(encoding="utf-8")
        except (OSError, UnicodeError) as error:
            self.show_message(parent, QMessageBox.Icon.Warning, "Change log unavailable",
                              f"The bundled change log could not be opened.\n{error}",
                              QMessageBox.StandardButton.Ok, QMessageBox.StandardButton.Ok)
            return
        dialog = self.create_appearance_dialog(parent)
        dialog.setObjectName("changelogDialog")
        dialog.setWindowTitle("7ZLAF Studio - Full change log")
        dialog.resize(780, 600)
        layout = QVBoxLayout(dialog)
        browser = QTextBrowser(dialog)
        browser.setObjectName("fullChangelog")
        browser.setAccessibleName("Full preview and master release history")
        browser.setOpenExternalLinks(False)
        browser.setOpenLinks(False)
        browser.setHtml(page)
        layout.addWidget(browser)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Close, parent=dialog)
        buttons.rejected.connect(dialog.close)
        layout.addWidget(buttons)
        dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        dialog.show()
        if dialog.objectName() == "changelogDialog":
            self.append_diagnostic("changelog", "Opened bundled offline full change log.")

    def is_dark_theme(self):
        preference = self.theme_combo.currentData()
        if preference == "system":
            return QApplication.styleHints().colorScheme() == Qt.ColorScheme.Dark
        return preference == "dark"

    def update_theme(self, *args):
        dark = self.is_dark_theme()
        aero_win7 = self.placeholder_toggles["aero_theme_var"].isChecked() if hasattr(self, "placeholder_toggles") and "aero_theme_var" in self.placeholder_toggles else True
        style = STYLE + (DARK_STYLE if dark else "")
        if not aero_win7:
            style += FLAT_DARK_STYLE if dark else FLAT_LIGHT_STYLE
        if self.wayland_opacity:
            style += "\nQMainWindow#previewWindow { background: transparent; }"
        self.setStyleSheet(style)
        for link in self.findChildren(QLabel, "fullChangelogLink"):
            link.setText(CHANGELOG_LINK_HTML.format(color="#8ed7ff" if dark else "#0067a3"))
        for background in self.findChildren(GlassBackground):
            background.set_dark(dark)
        self.apply_native_appearance()
        for dialog in self.appearance_dialogs:
            self.apply_dialog_appearance(dialog)

    def apply_native_appearance(self):
        if not self.mica_supported:
            self.mica_status.setText("Mica requires Windows 11 build 22621 or later with the Windows Qt platform.")
            return
        if self.mica_checkbox.isChecked():
            self.mica_status.setText("Mica is requested for the window frame. Page backgrounds remain simulated; Windows may use a solid fallback.")
        else:
            self.mica_status.setText("Mica is off. Page backgrounds use simulated glass.")
        if self.isVisible():
            error = apply_native_window_style(self, self.is_dark_theme(), self.mica_checkbox.isChecked())
            if error:
                self.mica_status.setText(error)

    def showEvent(self, event):
        super().showEvent(event)
        self.apply_native_appearance()
        if self.windows_media is None and sys.platform == "win32" and QGuiApplication.platformName() == "windows":
            from windows_media_integration import WindowsMediaIntegration
            self.windows_media = WindowsMediaIntegration(self, self.media)

    def closeEvent(self, event):
        monitor = self.audio_device_monitor
        if monitor is not None:
            if not monitor.stop():
                pending = monitor._worker
                wait_ms = max(0, int(getattr(self, "_audio_monitor_close_wait_ms", 250)))
                if pending is not None and wait_ms > 0 and pending.wait(wait_ms):
                    QCoreApplication.processEvents()
                if self.audio_device_monitor is not None and self.audio_device_monitor._worker is not None:
                    self._close_after_audio_monitor = True
                    self.report_media_status("Audio-device scan is stopping. Closing when the scan finishes.")
                    event.ignore()
                    return
            self._dispose_audio_monitor()
        if not self.media.shutdown():
            self.report_media_status("Stopping media workers. Please close again when the operation has finished.")
            event.ignore()
            return
        worker = self.system_info_worker
        if worker is not None and worker.isRunning():
            worker.requestInterruption()
            if not worker.wait(2000):
                self.system_info_status.setText("Hardware detection is stopping. Please close the window again shortly.")
                event.ignore()
                return
        if self.windows_media is not None:
            self.windows_media.close()
        self.mini_player.close()
        self.full_screen_player.close()
        super().closeEvent(event)

    def apply_glass_settings(self):
        enabled = self.opacity_supported and self.glass_checkbox.isChecked()
        opacity = self.opacity_slider.value()
        self.opacity_slider.setEnabled(enabled)
        self.opacity_label.setText(f"Window opacity: {opacity}%")
        if self.wayland_opacity:
            self.content_opacity.setOpacity(opacity / 100 if enabled else 1.0)
            self.content_opacity.setEnabled(enabled and opacity < 100)
            self.glass_status.setText("Wayland transparency affects the app content and controls, not compositor-drawn window decorations. Desktop blur is not provided.")
        elif self.opacity_supported:
            self.setWindowOpacity(opacity / 100 if enabled else 1.0)
            self.glass_status.setText("Applies to the entire window, including controls; may interfere with Mica. Desktop blur is not provided.")
        else:
            self.glass_status.setText(
                f"Window transparency is unavailable on Qt backend '{QApplication.platformName()}'; "
                "the opaque glass style remains active. Include the version and display backend above when reporting this issue."
            )
        for dialog in self.appearance_dialogs:
            self.apply_dialog_appearance(dialog)
        toggles = getattr(self, "placeholder_toggles", {})
        fx_enabled = toggles["aero_fx_var"].isChecked() if "aero_fx_var" in toggles else True
        art_bg_enabled = toggles["aero_art_bg_var"].isChecked() if "aero_art_bg_var" in toggles else True
        strength = self.shaft_slider.value()
        self.shaft_checkbox.setEnabled(fx_enabled)
        self.shaft_slider.setEnabled(fx_enabled and self.shaft_checkbox.isChecked())
        self.blur_slider.setEnabled(fx_enabled)
        self.edge_slider.setEnabled(fx_enabled)
        self.shaft_label.setText(f"Light shaft intensity: {strength}%")
        self.blur_label.setText(f"Simulated background blur: {self.blur_slider.value()} px")
        self.edge_label.setText(f"Simulated edge refraction: {self.edge_slider.value()}%")
        for background in self.findChildren(GlassBackground):
            background.set_artwork_enabled(art_bg_enabled)
            background.set_shaft_strength(strength if (fx_enabled and self.shaft_checkbox.isChecked()) else 0)
            background.set_glass_effects(
                self.blur_slider.value() if fx_enabled else 0,
                self.edge_slider.value() if fx_enabled else 0,
            )

    def save_glass_settings(self):
        self.settings.setValue("glass/enabled", self.glass_checkbox.isChecked())
        self.settings.setValue("glass/opacity", self.opacity_slider.value())
        self.settings.setValue("glass/shafts", self.shaft_checkbox.isChecked())
        self.settings.setValue("glass/shaft_strength", self.shaft_slider.value())
        self.settings.setValue("glass/blur", self.blur_slider.value())
        self.settings.setValue("glass/edges", self.edge_slider.value())
        self.settings.setValue("appearance/theme", self.theme_combo.currentData())
        self.settings.setValue("appearance/mica", self.mica_checkbox.isChecked())
        self.sync_settings()
        self.apply_glass_settings()
        self.update_theme()

    def select_page(self, index):
        if index < 0:
            return
        self.pages.setCurrentIndex(index)
        for tab_index, button in enumerate(self.tab_buttons):
            button.setChecked(tab_index == index)

    def resizeEvent(self, event):
        super().resizeEvent(event)
        if hasattr(self, "player_columns"):
            self.update_player_layout()

    def update_player_layout(self):
        if self.width() < 1120:
            self.player_columns.setDirection(QBoxLayout.Direction.TopToBottom)
            self.player_main.setMaximumWidth(16777215)
            self.player_inspector.setMaximumWidth(16777215)
        else:
            self.player_columns.setDirection(QBoxLayout.Direction.LeftToRight)
            self.player_inspector.setMaximumWidth(300)

    def page(self, title, subtitle):
        widget = GlassBackground()
        layout = QVBoxLayout(widget)
        layout.setContentsMargins(20, 20, 20, 20)
        layout.setSpacing(14)
        layout.addWidget(heading(title, subtitle))
        return widget, layout

    def player_page(self):
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setObjectName("playerScroll")
        content = GlassBackground()
        self.player_columns = QBoxLayout(QBoxLayout.Direction.LeftToRight, content)
        self.player_columns.setContentsMargins(16, 16, 16, 16)
        self.player_columns.setSpacing(14)
        self.player_main = QWidget()
        main_layout = QVBoxLayout(self.player_main)
        main_layout.setContentsMargins(0, 0, 0, 0)
        main_layout.setSpacing(14)
        main_layout.addWidget(heading("Music player", "A place for your music collection"))

        stage = QFrame()
        stage.setObjectName("stage")
        stage.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Maximum)
        stage_layout = QHBoxLayout(stage)
        stage_layout.setContentsMargins(16, 16, 16, 16)
        album_art = AlbumArt()
        content.set_artwork(album_art.artwork)
        stage_layout.addWidget(album_art, 0, Qt.AlignmentFlag.AlignTop)
        details = QVBoxLayout()
        title = QLabel("No track loaded")
        title.setObjectName("currentTrack")
        details.addWidget(title)
        artist = QLabel()
        artist.setObjectName("currentArtist")
        details.addWidget(artist)
        self.audio_format = QLabel("Select a queued track to play")
        self.audio_format.setWordWrap(True)
        details.addWidget(self.audio_format)
        audio_actions = QHBoxLayout()
        for text, name, callback in (("Add audio files", "addAudioFiles", self.add_audio_files),
                                     ("Add folder", "addAudioFolder", self.add_audio_folder)):
            button = QPushButton(text)
            button.setObjectName(name)
            button.clicked.connect(callback)
            audio_actions.addWidget(button)
        artwork_button = QPushButton("Artwork & tags")
        artwork_button.setObjectName("openArtworkTags")
        artwork_button.setToolTip("Open the Metadata editor for the current or selected .7ZLAF v5 file")
        artwork_button.clicked.connect(self.open_artwork_and_tags)
        audio_actions.addWidget(artwork_button)
        audio_actions.addStretch()
        details.addLayout(audio_actions)
        details.addStretch()
        stage_layout.addLayout(details, 1)
        main_layout.addWidget(stage)

        cd_panel, cd_panel_layout = panel()
        cd_panel.setObjectName("playerCdPanel")
        self.player_cd_panel = cd_panel
        cd_panel_header = QHBoxLayout()
        cd_panel_title = QLabel("CD playback")
        cd_panel_title.setObjectName("sectionTitle")
        cd_panel_header.addWidget(cd_panel_title)
        cd_panel_header.addStretch()
        cd_settings_hint = QLabel("Settings > Playback > CD playback")
        cd_panel_header.addWidget(cd_settings_hint)
        cd_panel_layout.addLayout(cd_panel_header)
        cd_body = QHBoxLayout()
        self.player_cd_art = QLabel()
        self.player_cd_art.setObjectName("playerCdArt")
        self.player_cd_art.setFixedSize(56, 56)
        self.player_cd_art.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.player_cd_art.setAccessibleName("Default CD artwork")
        cd_body.addWidget(self.player_cd_art, 0, Qt.AlignmentFlag.AlignTop)
        cd_info_col = QVBoxLayout()
        self.player_cd_status = QLabel("No audio CD loaded.")
        self.player_cd_status.setObjectName("playerCdStatus")
        self.player_cd_status.setTextFormat(Qt.TextFormat.PlainText)
        self.player_cd_status.setWordWrap(True)
        cd_info_col.addWidget(self.player_cd_status)
        cd_controls = QHBoxLayout()
        self.player_cd_drives = QComboBox()
        self.player_cd_drives.setObjectName("playerCdDrive")
        self.player_cd_drives.setAccessibleName("CD playback optical drive")
        self.player_cd_drives.currentIndexChanged.connect(self.on_player_cd_drive_changed)
        cd_controls.addWidget(self.player_cd_drives, 1)
        self.player_cd_buttons = []
        for text, name, callback in (
            ("Refresh drives", "refreshPlayerCdDrives", self.refresh_player_cd_drives),
            ("Load CD", "loadCdToQueue", self.load_cd_from_player),
            ("Play CD", "playCdNow", self.play_cd_now),
            ("Eject", "ejectPlayerCd", self.eject_player_cd),
        ):
            btn = QPushButton(text)
            btn.setObjectName(name)
            btn.clicked.connect(callback)
            cd_controls.addWidget(btn)
            self.player_cd_buttons.append(btn)
        cd_info_col.addLayout(cd_controls)
        cd_body.addLayout(cd_info_col, 1)
        cd_panel_layout.addLayout(cd_body)
        main_layout.addWidget(cd_panel)

        box, box_layout = panel()
        label = QLabel("Visualizer")
        label.setObjectName("sectionTitle")
        box_layout.addWidget(label)
        box_layout.addWidget(SpectrumPreview())
        main_layout.addWidget(box)
        main_layout.addStretch()

        self.player_inspector = QWidget()
        self.player_inspector.setObjectName("playerInspector")
        inspector = QVBoxLayout(self.player_inspector)
        inspector.setContentsMargins(0, 0, 0, 0)
        inspector.setSpacing(14)
        queue, queue_layout = panel()
        queue_title = QLabel("Now playing")
        queue_title.setObjectName("sectionTitle")
        queue_layout.addWidget(queue_title)
        now_playing = QLabel("No track loaded")
        now_playing.setObjectName("currentTrack")
        now_playing.setWordWrap(True)
        queue_layout.addWidget(now_playing)
        queue_label = QLabel("Play queue")
        queue_label.setObjectName("sectionTitle")
        queue_layout.addWidget(queue_label)
        self.queue_list = QListWidget()
        self.queue_list.setObjectName("playerQueue")
        queue_layout.addWidget(self.queue_list)
        queue_footer = QHBoxLayout()
        self.queue_count = QLabel()
        queue_footer.addWidget(self.queue_count)
        queue_footer.addStretch()
        self.clear_player_queue_button = QPushButton("Clear queue")
        self.clear_player_queue_button.setObjectName("clearPlayerQueue")
        self.clear_player_queue_button.setToolTip("Remove all tracks from the play queue")
        self.clear_player_queue_button.clicked.connect(self.clear_queue)
        self.clear_player_queue_button.setEnabled(False)
        queue_footer.addWidget(self.clear_player_queue_button)
        queue_layout.addLayout(queue_footer)
        inspector.addWidget(queue)
        output, output_layout = panel()
        output_title = QLabel("Output")
        output_title.setObjectName("sectionTitle")
        output_layout.addWidget(output_title)
        self.output_status = QLabel(self.media.last_output_status)
        self.output_status.setObjectName("audioOutputStatus")
        self.output_status.setTextFormat(Qt.TextFormat.PlainText)
        self.output_status.setWordWrap(True)
        output_layout.addWidget(self.output_status)
        output_layout.addWidget(QLabel("Output selection: Settings > Playback" if sys.platform.startswith("linux") or sys.platform == "win32" else "Shared system output"))
        inspector.addWidget(output)
        equalizer, equalizer_layout = panel()
        equalizer_title = QLabel("Equalizer")
        equalizer_title.setObjectName("sectionTitle")
        equalizer_layout.addWidget(equalizer_title)
        equalizer_notice = QLabel("Shared output only; bypassed in bit-perfect and direct CD DSP-bypass modes.")
        equalizer_notice.setWordWrap(True)
        equalizer_layout.addWidget(equalizer_notice)
        bands = QHBoxLayout()
        self.eq_sliders = []
        for index, frequency in enumerate((31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000)):
            column = QVBoxLayout()
            slider = QSlider(Qt.Orientation.Vertical)
            slider.setRange(-12, 12)
            slider.setValue(self.settings.value(f"audio/eq_band_{index}", 0, type=int))
            slider.setAccessibleName(f"Equalizer {frequency} Hz gain in dB")
            slider.setToolTip(f"{frequency} Hz")
            slider.valueChanged.connect(self.apply_equalizer)
            column.addWidget(slider, alignment=Qt.AlignmentFlag.AlignHCenter)
            column.addWidget(QLabel(f"{frequency // 1000}k" if frequency >= 1000 else str(frequency)))
            bands.addLayout(column)
            self.eq_sliders.append(slider)
        equalizer_layout.addLayout(bands)
        self.apply_equalizer()
        inspector.addWidget(equalizer)
        activity, activity_layout = panel()
        activity_title = QLabel("Activity")
        activity_title.setObjectName("sectionTitle")
        activity_layout.addWidget(activity_title)
        self.activity = QLabel("Ready. Add audio files, then double-click a queued track to play.")
        self.activity.setObjectName("terminal")
        self.activity.setWordWrap(True)
        activity_layout.addWidget(self.activity)
        inspector.addWidget(activity)
        inspector.addStretch()
        self.player_columns.addWidget(self.player_main, 1)
        self.player_columns.addWidget(self.player_inspector)
        scroll.setWidget(content)
        return scroll

    def queue_page(self):
        widget, layout = self.page("Play queue", "Double-click a track to play")
        box, box_layout = panel()
        self.queue_table = table(("#", "File", "Artist", "Length"), ())
        self.queue_table.setObjectName("queueTable")
        self.queue_table.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
        box_layout.addWidget(self.queue_table)
        row = QHBoxLayout()
        for text, name, callback in (("Remove", "removeQueueTracks", self.remove_queue_tracks),
                                     ("Clear queue", "clearQueue", self.clear_queue)):
            button = QPushButton(text)
            button.setObjectName(name)
            button.clicked.connect(callback)
            row.addWidget(button)
        row.addStretch()
        box_layout.addLayout(row)
        layout.addWidget(box, 1)
        return widget

    def update_queue_view(self):
        paths = self.audio_queue.paths
        prev_selected = getattr(self, "_last_selected_queue_row", -1)
        with QSignalBlocker(self.queue_list):
            self.queue_list.clear()
            self.queue_table.setRowCount(len(paths))
            for row, path in enumerate(paths):
                is_cd = bool(getattr(path, "is_cd_track", False))
                init_artist = path.artist if is_cd else ""
                init_len = f"{int(path.duration) // 60}:{int(path.duration) % 60:02d}" if is_cd else ""
                self.queue_list.addItem(path.name)
                self.queue_list.item(row).setToolTip(str(path))
                for column, value in enumerate((str(row + 1), path.name, init_artist, init_len)):
                    item = QTableWidgetItem(value)
                    item.setToolTip(str(path))
                    self.queue_table.setItem(row, column, item)
            if 0 <= prev_selected < len(paths):
                self._last_selected_queue_row = prev_selected
                self.queue_list.setCurrentRow(prev_selected)
            else:
                self._last_selected_queue_row = -1
        self.queue_count.setText(f"{len(paths)} queued tracks")
        if hasattr(self, "clear_player_queue_button"):
            self.clear_player_queue_button.setEnabled(bool(paths))
        self.media.queue_changed()
        for row, path in enumerate(paths):
            meta = self.track_metadata.get(path, {})
            tags = meta.get("tags", {})
            if tags.get("title"):
                self.queue_table.item(row, 1).setText(str(tags["title"]))
            if tags.get("artist"):
                self.queue_table.item(row, 2).setText(str(tags["artist"]))
            if "duration" in meta:
                seconds = int(meta["duration"])
                self.queue_table.item(row, 3).setText(f"{seconds // 60}:{seconds % 60:02d}")
        if self.transports:
            self.refresh_playback()

    def open_paths(self, raw_paths, *, autoplay=False):
        candidates = [Path(p).absolute() for p in raw_paths if p]
        if not candidates:
            return
        expand_siblings = (
            len(candidates) == 1
            and candidates[0].is_file()
            and not self.audio_queue.paths
            and self.placeholder_toggles["autoload_sibling_folder_var"].isChecked()
        )
        def op():
            if expand_siblings:
                self.audio_queue.add_files(candidates)
                self.audio_queue.add_folder(candidates[0].parent)
            else:
                for cand in candidates:
                    if cand.is_dir():
                        self.audio_queue.add_folder(cand)
                    else:
                        self.audio_queue.add_files([cand])
        before = len(self.audio_queue.paths)
        self.add_to_queue(op)
        if autoplay and len(self.audio_queue.paths) > before:
            target = candidates[0]
            idx = self.audio_queue.paths.index(target) if target in self.audio_queue.paths else 0
            self.media.play_index(idx)

    def add_audio_files(self):
        patterns = " ".join(f"*{extension}" for extension in AUDIO_EXTENSIONS)
        paths, _ = QFileDialog.getOpenFileNames(self, "Add audio files", music_folder(), f"Audio files ({patterns});;All files (*)")
        if paths:
            self.open_paths(paths, autoplay=False)

    def open_artwork_and_tags(self):
        candidate = self.media.path
        if candidate is None and self.queue_list.currentRow() >= 0:
            row = self.queue_list.currentRow()
            if row < len(self.audio_queue.paths):
                candidate = self.audio_queue.paths[row]
        self.navigation.setCurrentRow(5)
        if candidate is not None and not getattr(candidate, "is_cd_track", False) and str(candidate).lower().endswith(".7zlaf"):
            self.metadata_editor.load_source(str(candidate))
        else:
            self.report_media_status("Metadata editor opened. Select a .7ZLAF v5 file to inspect or save a verified copy.")

    def on_player_cd_drive_changed(self, _index: int = -1):
        if not hasattr(self, "disc_page"):
            return
        device = self.player_cd_drives.currentText()
        if device and self.disc_page.drives.currentText() != device:
            self.disc_page.select_drive(device)

    def refresh_player_cd_drives(self):
        if hasattr(self, "disc_page"):
            self.disc_page.refresh_drives()

    def load_cd_from_player(self):
        if hasattr(self, "disc_page"):
            self.disc_page.load_or_play_from_player(play_immediately=False)

    def play_cd_now(self):
        if hasattr(self, "disc_page"):
            self.disc_page.load_or_play_from_player(play_immediately=True)

    def eject_player_cd(self):
        if hasattr(self, "disc_page"):
            self.disc_page.eject()

    def refresh_player_cd_panel(self):
        if not hasattr(self, "player_cd_status") or not hasattr(self, "disc_page"):
            return
        disc = self.disc_page
        busy = "Task" in self.media.jobs or "DiscMonitor" in self.media.jobs
        drives = [disc.drives.itemText(i) for i in range(disc.drives.count())]
        current_drive = disc.drives.currentText()
        with QSignalBlocker(self.player_cd_drives):
            existing = [self.player_cd_drives.itemText(i) for i in range(self.player_cd_drives.count())]
            if existing != drives:
                self.player_cd_drives.clear()
                if drives:
                    self.player_cd_drives.addItems(drives)
            if current_drive:
                idx = self.player_cd_drives.findText(current_drive)
                if idx >= 0:
                    self.player_cd_drives.setCurrentIndex(idx)
        self.player_cd_drives.setEnabled((not busy) and bool(drives))
        for btn in self.player_cd_buttons:
            if btn.objectName() == "refreshPlayerCdDrives":
                btn.setEnabled(not busy)
            elif btn.objectName() == "ejectPlayerCd":
                btn.setEnabled((not busy) and bool(current_drive))
            else:
                btn.setEnabled((not busy) and bool(current_drive))
        artwork = disc.disc_artwork
        if artwork != getattr(self, "_player_cd_artwork", None):
            self._player_cd_artwork = artwork
            pix = QPixmap()
            has_custom_art = bool(artwork) and pix.loadFromData(artwork)
            if not has_custom_art:
                pix = QPixmap(str(Path(__file__).with_name("default-album-art.png")))
            if not pix.isNull():
                self.player_cd_art.setPixmap(
                    pix.scaled(56, 56, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation)
                )
            self.player_cd_art.setAccessibleName("CD album artwork" if has_custom_art else "Default CD artwork")
        if disc.toc is not None and disc.toc.get("tracks"):
            count = len(disc.toc["tracks"])
            meta = disc.disc_meta_result if isinstance(disc.disc_meta_result, dict) else {}
            parts = [str(meta.get(k) or "").strip() for k in ("artist", "album", "year")]
            meta_summary = " - ".join(p for p in parts if p)
            drive_label = str(disc.toc.get("device") or current_drive or "Optical drive")
            if meta_summary:
                self.player_cd_status.setText(f"{drive_label}: {meta_summary} ({count} audio tracks)")
            else:
                self.player_cd_status.setText(f"{drive_label}: Audio CD ready ({count} audio tracks)")
        elif current_drive:
            self.player_cd_status.setText(f"{current_drive}: No audio CD loaded.")
        else:
            self.player_cd_status.setText("No optical drive selected. Click Refresh drives to scan.")

    def play_cd_tracks_from_disc(self, toc, tracks, metadata=None, artwork=b""):
        created_holder = []
        def op():
            if self.audio_queue.has_cd_tracks(toc["device"]):
                _, created = self.audio_queue.sync_cd_disc_tracks(toc, tracks, metadata=metadata, artwork=artwork)
            else:
                _, created = self.audio_queue.add_cd_tracks(toc, tracks, metadata=metadata, artwork=artwork)
            created_holder.extend(created)
        self.add_to_queue(op)
        if created_holder:
            first_item = created_holder[0]
            if first_item in self.audio_queue.paths:
                self.navigation.setCurrentRow(0)
                self.media.play_index(self.audio_queue.paths.index(first_item))

    def sync_cd_disc_queue(self, toc, tracks, metadata=None, artwork=b"", *, only_if_present=False):
        if only_if_present:
            if not self.audio_queue.has_cd_tracks(toc["device"]):
                return
            items = self.audio_queue.update_matching_cd_tracks(toc, metadata=metadata, artwork=artwork)
            if not items:
                return
        else:
            _added, items = self.audio_queue.sync_cd_disc_tracks(toc, tracks, metadata=metadata, artwork=artwork)
        if self.media.path is not None and getattr(self.media.path, "is_cd_track", False):
            by_id = {it.identity: it for it in items}
            updated_playing = by_id.get(self.media.path.identity)
            if updated_playing is not None:
                self.media.path = updated_playing
                self.media.meta["tags"] = {
                    "title": updated_playing.title,
                    "artist": updated_playing.artist,
                    "album": updated_playing.album,
                    "year": updated_playing.year,
                }
                self.media.meta["art_bytes"] = updated_playing.art_bytes
                self.display_track(updated_playing, dict(self.media.meta))
                return
        self._previewed_cd_art_sig = object()
        self.update_queue_view()

    def remove_cd_disc_queue(self, device):
        if not device:
            return
        was_playing_cd = self.media.uses_cd_device(device)
        if was_playing_cd:
            self.media.release_cd_device(device)
        removed = self.audio_queue.remove_cd_tracks(device)
        if was_playing_cd or removed:
            self._previewed_cd_art_sig = object()
            self.update_queue_view()
            self.refresh_playback()

    def release_cd_drive_for_disc_op(self, device):
        self.remove_cd_disc_queue(device)

    def add_audio_folder(self):
        folder = QFileDialog.getExistingDirectory(self, "Add audio folder", music_folder())
        if folder:
            self.add_to_queue(lambda: self.audio_queue.add_folder(folder))

    def add_to_queue(self, operation):
        try:
            operation()
        except (OSError, ValueError) as error:
            self.show_message(self, QMessageBox.Icon.Warning, "Unable to add audio", str(error),
                              QMessageBox.StandardButton.Ok, QMessageBox.StandardButton.Ok)
            return
        self.update_queue_view()

    def remove_queue_tracks(self):
        rows = [index.row() for index in self.queue_table.selectionModel().selectedRows()]
        self.audio_queue.remove(rows)
        self.update_queue_view()

    def clear_queue(self):
        self.audio_queue.clear()
        self.update_queue_view()

    def service_page(self, content):
        background = GlassBackground()
        layout = QVBoxLayout(background)
        layout.setContentsMargins(16, 16, 16, 16)
        layout.addWidget(content)
        return background

    def cd_page(self):
        self.disc_page = DiscPage(
            self.media,
            save_log=self.placeholder_toggles["cd_savelog_var"],
            autoload=self.placeholder_toggles["cd_autoload_var"],
            add_to_queue=lambda paths: self.add_to_queue(lambda: self.audio_queue.add_files(paths)),
            c2=self.placeholder_toggles["cd_use_c2_var"] if (sys.platform.startswith("linux") or sys.platform == "win32") else None,
            auto_eject=self.placeholder_toggles["cd_eject_done_var"],
            auto_detect=self.placeholder_toggles["cd_auto_load_var"],
            auto_metadata=self.cd_auto_metadata_checkbox,
            embed_art=self.placeholder_toggles["cd_embed_art_var"],
            ctdb=self.placeholder_toggles["cd_ctdb_var"],
            play_cd_tracks=self.play_cd_tracks_from_disc,
            sync_cd_queue=self.sync_cd_disc_queue,
            remove_cd_queue=self.remove_cd_disc_queue,
            drive_busy=self.media.uses_cd_device,
            release_drive=self.release_cd_drive_for_disc_op,
            settings=self.settings,
            encoder_backend=self.encoder_backend_combo,
            on_disc_state_changed=self.refresh_player_cd_panel,
        )
        self.refresh_player_cd_panel()
        return self.service_page(self.disc_page)

    def single_page(self):
        self.single_conversion = ConversionPage(
            self.media,
            embed_art=self.placeholder_toggles["embed_art_var"],
            encoder_backend=self.encoder_backend_combo,
        )
        return self.service_page(self.single_conversion)

    def batch_page(self):
        self.batch_conversion = ConversionPage(self.media, batch=True, embed_art=self.placeholder_toggles["batch_embed_art_var"],
                                               override_tags=self.placeholder_toggles["batch_override_tags_var"],
                                               autoload=self.placeholder_toggles["batch_autoload_var"],
                                               add_to_queue=lambda paths: self.add_to_queue(lambda: self.audio_queue.add_files(paths)),
                                               online_missing=self.placeholder_toggles["batch_online_missing_var"],
                                               encoder_backend=self.encoder_backend_combo)
        return self.service_page(self.batch_conversion)

    def metadata_page(self):
        self.metadata_editor = MetadataPage(self.media, self.placeholder_toggles["apply_tags_var"], self.placeholder_toggles["apply_art_var"])
        return self.service_page(self.metadata_editor)

    def transport(self, compact=False):
        frame = QFrame()
        frame.setObjectName("transport")
        frame.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
        layout = QVBoxLayout(frame)
        if not compact:
            layout.setSizeConstraint(QLayout.SizeConstraint.SetMinimumSize)
        layout.setContentsMargins(8, 3, 8, 3)
        progress = QSlider(Qt.Orientation.Horizontal)
        progress.setRange(0, 1)
        progress.setAccessibleName("Playback position")
        progress.valueChanged.connect(self.media.seek)
        layout.addWidget(progress)
        metadata_row = QHBoxLayout()
        if not compact:
            track_label = QLabel("No track loaded")
            track_label.setObjectName("currentTrack")
            track_label.setProperty("singleLine", True)
            track_label.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Fixed)
            metadata_row.addWidget(track_label, 1)
            layout.addLayout(metadata_row)
        row = QHBoxLayout()
        layout.addLayout(row)
        row.addStretch()
        shuffle_btn = QToolButton()
        shuffle_btn.setObjectName("shuffleMode")
        shuffle_btn.setCheckable(True)
        shuffle_btn.setText("\u21c4" if compact else "Shuffle: Off")
        shuffle_btn.setAccessibleName("Shuffle: Off")
        shuffle_btn.clicked.connect(self.media.toggle_shuffle)
        loop_btn = QToolButton()
        loop_btn.setObjectName("loopMode")
        loop_btn.setCheckable(True)
        loop_btn.setText("\u21bb Off" if compact else "Loop: Off")
        loop_btn.setAccessibleName("Loop: Off")
        loop_btn.clicked.connect(self.media.cycle_loop_mode)
        time_label = QLabel("0:00 / 0:00")
        if compact:
            time_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
            time_label.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
            shuffle_btn.setFixedWidth(40)
            loop_btn.setFixedWidth(56)
            compact_meta = QHBoxLayout()
            compact_meta.setContentsMargins(0, 0, 0, 0)
            compact_meta.setSpacing(0)
            compact_meta.addWidget(shuffle_btn)
            compact_meta.addWidget(time_label, 1)
            compact_meta.addWidget(loop_btn)
            layout.insertLayout(1, compact_meta)
        else:
            metadata_row.addWidget(time_label)
            row.addWidget(shuffle_btn)
        controls = {"progress": progress, "time": time_label, "shuffle": shuffle_btn, "loop": loop_btn, "compact": compact}
        specs = (
            ("\u25c0\u25c0", "previous", "Previous track", lambda: self.media.skip(-1)),
            ("\u25b6", "play", "Play", self._on_transport_play),
            ("\u25a0", "stop", "Stop", self.media.stop),
            ("\u25b6\u25b6", "next", "Next track", lambda: self.media.skip(1)),
        )
        for text, key, label, callback in specs:
            button = QPushButton(text)
            button.setObjectName("play" if key == "play" else "mediaControl")
            button.setFixedSize(44 if key == "play" else 36, 44 if key == "play" else 36)
            button.setAccessibleName(label)
            button.clicked.connect(callback)
            row.addWidget(button)
            controls[key] = button
        if not compact:
            row.addWidget(loop_btn)
        row.addStretch()
        if not compact:
            row.addWidget(QLabel("Volume"))
            volume = QSlider(Qt.Orientation.Horizontal)
            volume.setRange(0, 100)
            volume.setValue(70)
            volume.valueChanged.connect(self.media.set_volume)
            volume.setFixedWidth(100)
            row.addWidget(volume)
            controls["volume"] = volume
        self.transports.append(controls)
        return frame

def main():
    args = sys.argv
    if sys.platform.startswith("linux"):
        from linux_runtime import prepare_wayland, report_startup_error
        try:
            desktop_id = prepare_wayland()
        except RuntimeError as error:
            report_startup_error(error)
            return 2
        args = sys.argv[:1]
    app = QApplication(args)
    if sys.platform.startswith("linux"):
        app.setDesktopFileName(desktop_id)
    cli_paths = [arg for arg in sys.argv[1:] if not arg.startswith("-") and Path(arg).exists()]
    window = PreviewWindow()
    window.show()
    if cli_paths:
        QTimer.singleShot(0, lambda: window.open_paths(cli_paths, autoplay=True))
    QTimer.singleShot(0, window.refresh_system_info)
    return app.exec()


if __name__ == "__main__":
    multiprocessing.freeze_support()
    sys.exit(main())
