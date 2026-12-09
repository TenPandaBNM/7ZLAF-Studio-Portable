"""Windows desktop SMTC and actual ITaskbarList3 thumbnail transport buttons.

Construct WindowsMediaIntegration(window, media) immediately after window.show(),
then close() after media.shutdown() succeeds, before destroying the HWND. Only
instantiate on Qt's real ``windows`` platform. No audio backend is created here.
An optional controller playback_state string ("playing", "paused", "stopped")
distinguishes an explicit stop from pausing at position zero exactly. Without
it, a non-playing engine at either timeline endpoint is reported as stopped.
"""

import ctypes
from ctypes import wintypes
from datetime import timedelta
from pathlib import Path
import sys
import uuid
import weakref

from PySide6.QtCore import QAbstractNativeEventFilter, QEvent, QObject, QTimer, Qt, Signal, Slot
from PySide6.QtGui import QImage, QPainter, QColor, QPolygon
from PySide6.QtCore import QPoint
from PySide6.QtWidgets import QApplication


WM_COMMAND = 0x0111
WM_APPCOMMAND = 0x0319
THBN_CLICKED = 0x1800
BUTTON_IDS = (0x7A10, 0x7A11, 0x7A12)
TRANSPORT_APPCOMMANDS = {11, 12, 13, 14, 46, 47}


class _GUID(ctypes.Structure):
    _fields_ = [("data", ctypes.c_ubyte * 16)]

    @classmethod
    def parse(cls, value):
        return cls((ctypes.c_ubyte * 16).from_buffer_copy(uuid.UUID(value).bytes_le))


class _ThumbButton(ctypes.Structure):
    _fields_ = [("dwMask", wintypes.DWORD), ("iId", wintypes.UINT),
                ("iBitmap", wintypes.UINT), ("hIcon", wintypes.HICON),
                ("szTip", wintypes.WCHAR * 260), ("dwFlags", wintypes.DWORD)]


def _check(hr, operation):
    if hr < 0:
        raise OSError(f"{operation} failed (HRESULT 0x{hr & 0xFFFFFFFF:08X})")


class _Taskbar:
    """Minimal COM wrapper; created, used and released on the Qt GUI thread."""

    def __init__(self, hwnd):
        self.hwnd = hwnd
        self.pointer = ctypes.c_void_p()
        self.icons = []
        self.added = False
        self.last_state = None
        self.ole = ctypes.WinDLL("ole32")
        self.user = ctypes.WinDLL("user32", use_last_error=True)
        self.ole.CoInitializeEx.argtypes = [ctypes.c_void_p, wintypes.DWORD]
        self.ole.CoInitializeEx.restype = ctypes.c_long
        hr = self.ole.CoInitializeEx(None, 2)
        self.uninitialize = hr in (0, 1)
        if hr != -2147417850:  # Qt may already have initialized a different apartment.
            _check(hr, "CoInitializeEx")
        try:
            self.ole.CoCreateInstance.argtypes = [ctypes.POINTER(_GUID), ctypes.c_void_p,
                                                 wintypes.DWORD, ctypes.POINTER(_GUID),
                                                 ctypes.POINTER(ctypes.c_void_p)]
            self.ole.CoCreateInstance.restype = ctypes.c_long
            _check(self.ole.CoCreateInstance(
                ctypes.byref(_GUID.parse("56FDF344-FD6D-11d0-958A-006097C9A090")), None, 1,
                ctypes.byref(_GUID.parse("EA1AFB91-9E28-4B86-90E9-9E9F8A5EEFAF")),
                ctypes.byref(self.pointer)), "CoCreateInstance(ITaskbarList3)")
            self._call(3)
            self.user.CreateIcon.argtypes = [wintypes.HINSTANCE, ctypes.c_int, ctypes.c_int,
                                             wintypes.BYTE, wintypes.BYTE, ctypes.c_void_p,
                                             ctypes.c_void_p]
            self.user.CreateIcon.restype = wintypes.HICON
            self.user.DestroyIcon.argtypes = [wintypes.HICON]
            self.user.DestroyIcon.restype = wintypes.BOOL
            for shape in ("previous", "play", "pause", "next"):
                self.icons.append(self._icon(shape))
        except Exception:
            self.close()
            raise

    def _call(self, index, *args, types=()):
        table = ctypes.cast(self.pointer, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        method = ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, *types)(table[index])
        result = method(self.pointer, *args)
        _check(result, f"ITaskbarList3 method {index}")
        return result

    def _icon(self, shape):
        image = QImage(20, 20, QImage.Format.Format_ARGB32)
        image.fill(Qt.GlobalColor.transparent)
        painter = QPainter(image)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor("#404040"))
        if shape == "pause":
            painter.drawRect(5, 4, 4, 12)
            painter.drawRect(12, 4, 4, 12)
        elif shape == "previous":
            painter.drawRect(3, 4, 3, 12)
            painter.drawPolygon(QPolygon([QPoint(16, 4), QPoint(6, 10), QPoint(16, 16)]))
        else:
            painter.drawPolygon(QPolygon([QPoint(4, 4), QPoint(14, 10), QPoint(4, 16)]))
            if shape == "next":
                painter.drawRect(14, 4, 3, 12)
        painter.end()
        mask = (ctypes.c_ubyte * 80)()  # 20 rows of word-aligned, 1-bit AND mask.
        pixels = (ctypes.c_ubyte * image.sizeInBytes()).from_buffer_copy(bytes(image.bits()))
        icon = self.user.CreateIcon(None, 20, 20, 1, 32, mask, pixels)
        if not icon:
            raise ctypes.WinError(ctypes.get_last_error())
        return icon

    def update(self, playing, enabled, *, hidden=False):
        state = (playing, enabled, hidden)
        if self.added and self.last_state == state:
            return
        buttons = (_ThumbButton * 3)()
        for item, identifier, icon, tip in zip(
                buttons, BUTTON_IDS,
                (self.icons[0], self.icons[2 if playing else 1], self.icons[3]),
                ("Previous", "Pause" if playing else "Play", "Next")):
            item.dwMask, item.iId, item.hIcon, item.szTip = 0xE, identifier, icon, tip
            item.dwFlags = (8 if hidden else 0) | (0 if enabled else 1)
        self._call(16 if self.added else 15, self.hwnd, 3, buttons,
                   types=(wintypes.HWND, wintypes.UINT, ctypes.POINTER(_ThumbButton)))
        self.added = True
        self.last_state = state

    def close(self):
        if self.pointer:
            try:
                if self.added:
                    self.update(False, False, hidden=True)
            finally:
                table = ctypes.cast(self.pointer, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
                ctypes.WINFUNCTYPE(wintypes.ULONG, ctypes.c_void_p)(table[2])(self.pointer)
                self.pointer = ctypes.c_void_p()
                for icon in self.icons:
                    self.user.DestroyIcon(icon)
                self.icons.clear()
                if self.uninitialize:
                    self.ole.CoUninitialize()
                    self.uninitialize = False
        elif self.uninitialize:
            self.ole.CoUninitialize()
            self.uninitialize = False


class _NativeFilter(QAbstractNativeEventFilter):
    def __init__(self, owner):
        super().__init__()
        self.owner = owner

    def nativeEventFilter(self, event_type, message):
        if self.owner.closed:
            return False, 0
        msg = wintypes.MSG.from_address(int(message))
        if int(msg.hWnd or 0) != self.owner.hwnd:
            return False, 0
        return self.owner.handle_native_message(msg.message, int(msg.wParam), int(msg.lParam))


class WindowsMediaIntegration(QObject):
    """Routes OS callbacks exclusively through a queued Qt GUI-thread signal.

    Availability/failures are reported once per distinct condition via media.status,
    never through modal errors. Thumbnail registration waits for the shell's real
    TaskbarButtonCreated message, including after an Explorer restart.
    """

    command = Signal(str, object)

    def __init__(self, window, media):
        super().__init__(window)
        self.media = media
        self.window = window
        self.closed = False
        self.smtc = None
        self.taskbar = None
        self._tokens = []
        self._reported = set()
        self._metadata_key = None
        self._art_stream = None
        self._art_jobs = {}
        self._art_serial = 0
        self._taskbar_ready = False
        self.hwnd = int(window.winId())
        self.command.connect(self._dispatch, Qt.ConnectionType.QueuedConnection)
        self.timer = QTimer(self)
        self.timer.setInterval(500)
        self.timer.timeout.connect(self.refresh)
        self.filter = None
        self.taskbar_message = 0
        if sys.platform != "win32" or QApplication.platformName() != "windows":
            self._report("Windows media controls unavailable: a real Windows Qt window is required.")
            return
        user = ctypes.WinDLL("user32", use_last_error=True)
        user.RegisterWindowMessageW.argtypes = [wintypes.LPCWSTR]
        user.RegisterWindowMessageW.restype = wintypes.UINT
        self.taskbar_message = user.RegisterWindowMessageW("TaskbarButtonCreated")
        if not self.taskbar_message:
            self._report(f"Windows thumbnail controls unavailable: {ctypes.WinError(ctypes.get_last_error())}")
        self.filter = _NativeFilter(self)
        QApplication.instance().installNativeEventFilter(self.filter)
        QApplication.instance().installEventFilter(self)
        try:
            from winrt.windows.media.interop import get_for_window
            self.smtc = get_for_window(self.hwnd)
            self._tokens.append(("button_pressed", self.smtc.add_button_pressed(self._button_pressed)))
            self._tokens.append(("playback_position_change_requested",
                                 self.smtc.add_playback_position_change_requested(self._seek_requested)))
            self.smtc.is_stop_enabled = True
            self.smtc.is_play_enabled = True
            self.smtc.is_pause_enabled = True
            self._report("Windows system media controls connected; awaiting taskbar thumbnail registration.")
        except Exception as error:
            self._report(f"Windows system media controls unavailable: {error}")
            self._close_smtc()
        media.changed.connect(self.refresh)
        media.loaded.connect(self._loaded)
        self.timer.start()
        self.refresh()

    def _report(self, message):
        if message not in self._reported:
            self._reported.add(message)
            self.media.status.emit(message)

    def eventFilter(self, watched, event):
        # SMTC is the single transport owner. Do not also execute Qt shortcuts.
        if self.smtc is not None and event.type() in (QEvent.Type.KeyPress, QEvent.Type.KeyRelease,
                                                     QEvent.Type.ShortcutOverride):
            if event.key() in (Qt.Key.Key_MediaPlay, Qt.Key.Key_MediaPause, Qt.Key.Key_MediaTogglePlayPause,
                               Qt.Key.Key_MediaStop, Qt.Key.Key_MediaNext, Qt.Key.Key_MediaPrevious):
                event.accept()
                return True
        return super().eventFilter(watched, event)

    def handle_native_message(self, message, wparam=0, lparam=0):
        if self.closed:
            return False, 0
        if self.taskbar_message and message == self.taskbar_message:
            self.command.emit("taskbar-ready", None)
        elif message == WM_COMMAND and (wparam >> 16) & 0xFFFF == THBN_CLICKED:
            identifier = wparam & 0xFFFF
            if identifier in BUTTON_IDS:
                self.command.emit(("previous", "toggle", "next")[BUTTON_IDS.index(identifier)], None)
                return True, 0
        elif self.smtc is not None and message == WM_APPCOMMAND:
            if ((lparam >> 16) & 0xFFF) in TRANSPORT_APPCOMMANDS:
                # Bypass Qt's media-key translation; only the shell/SMTC executes
                # transport commands. DefWindowProc forwards them to the shell.
                self.command.emit("appcommand", (wparam, lparam))
                return True, 1
        return False, 0

    def _button_pressed(self, sender, args):
        if self.closed:
            return
        from winrt.windows.media import SystemMediaTransportControlsButton as Button
        command = {Button.PLAY: "play", Button.PAUSE: "pause", Button.STOP: "stop",
                   Button.NEXT: "next", Button.PREVIOUS: "previous"}.get(args.button)
        if command:
            self.command.emit(command, None)

    def _seek_requested(self, sender, args):
        if self.closed:
            return
        self.command.emit("seek", round(args.requested_playback_position.total_seconds() * 1000))

    def _playing(self):
        if self.media.engine is None or self.media.path is None:
            return False
        with self.media.engine.lock:
            return bool(self.media.engine.playing)

    @Slot(str, object)
    def _dispatch(self, command, value):
        if self.closed:
            return
        try:
            if command == "taskbar-ready":
                self._taskbar_ready = True
                if self.taskbar is not None:
                    old, self.taskbar = self.taskbar, None
                    try:
                        old.close()
                    except Exception as error:
                        self._report(f"Windows old thumbnail cleanup failed: {error}")
                self.taskbar = _Taskbar(self.hwnd)
                self.refresh()
                if self.taskbar is not None and self.taskbar.added:
                    self._report("Windows taskbar thumbnail media controls connected.")
            elif command == "artwork-ready":
                self._finish_artwork(value)
            elif command == "appcommand":
                user = ctypes.WinDLL("user32")
                user.DefWindowProcW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
                user.DefWindowProcW.restype = ctypes.c_ssize_t
                user.DefWindowProcW(self.hwnd, WM_APPCOMMAND, value[0], value[1])
            elif command in ("play", "pause"):
                if self._playing() != (command == "play"):
                    self.media.toggle_play()
            elif command == "toggle":
                self.media.toggle_play()
            elif command == "stop":
                self.media.stop()
            elif command in ("next", "previous"):
                self.media.skip(1 if command == "next" else -1)
            elif command == "seek" and self.media.path is not None:
                duration = max(0, round(float(self.media.meta.get("duration", 0)) * 1000))
                self.media.seek(max(0, min(duration, int(value))))
        except Exception as error:
            self._report(f"Windows media control {command} failed: {error}")

    def _loaded(self, path, meta):
        self._metadata_key = None
        self.refresh()

    def refresh(self):
        if self.closed:
            return
        queued = bool(self.media.queue.paths)
        playing = queued and self._playing()
        if self.taskbar is not None:
            try:
                self.taskbar.update(playing, queued)
            except Exception as error:
                self._report(f"Windows taskbar thumbnail controls failed: {error}")
                taskbar, self.taskbar = self.taskbar, None
                try:
                    taskbar.close()
                except Exception as close_error:
                    self._report(f"Windows thumbnail cleanup failed: {close_error}")
        if self.smtc is None:
            return
        try:
            from winrt.windows.media import MediaPlaybackStatus, SystemMediaTransportControlsTimelineProperties
            present = queued and self.media.path is not None
            self.smtc.is_enabled = queued
            self.smtc.is_next_enabled = queued
            self.smtc.is_previous_enabled = queued
            duration = max(0, float(self.media.meta.get("duration", 0))) if present else 0
            position = self.media.engine.get_time() if present and self.media.engine is not None else 0
            state = getattr(self.media, "playback_state", None)
            stopped = state == "stopped" or (state is None and (position <= 0 or position >= duration))
            self.smtc.playback_status = (MediaPlaybackStatus.PLAYING if playing else
                                         MediaPlaybackStatus.PAUSED if present and not stopped else
                                         MediaPlaybackStatus.STOPPED)
            metadata_key = (self.media.path, id(self.media.meta)) if present else None
            if metadata_key != self._metadata_key or (not present and self._art_stream is not None):
                self._update_metadata(present)
                self._metadata_key = metadata_key
            timeline = SystemMediaTransportControlsTimelineProperties()
            timeline.start_time = timeline.min_seek_time = timedelta(0)
            timeline.end_time = timeline.max_seek_time = timedelta(seconds=duration)
            timeline.position = timedelta(seconds=max(0, min(duration, position)))
            self.smtc.update_timeline_properties(timeline)
        except Exception as error:
            self._report(f"Windows system media controls failed: {error}")
            self._close_smtc()

    def _update_metadata(self, present):
        from winrt.windows.media import MediaPlaybackType
        from winrt.windows.storage.streams import DataWriter, InMemoryRandomAccessStream
        updater = self.smtc.display_updater
        updater.clear_all()
        if self._art_stream is not None:
            self._art_stream.close()
            self._art_stream = None
        if present:
            meta = self.media.meta
            tags = meta.get("tags", {})
            updater.type = MediaPlaybackType.MUSIC
            updater.music_properties.title = str(tags.get("title") or Path(self.media.path).stem)
            updater.music_properties.artist = str(tags.get("artist") or "")
            updater.music_properties.album_title = str(tags.get("album") or "")
            artwork = meta.get("art_bytes")
            if not artwork:
                default = Path(__file__).with_name("default-album-art.png")
                if default.is_file():
                    artwork = default.read_bytes()
            if artwork:
                stream = InMemoryRandomAccessStream()
                writer = DataWriter(stream)
                writer.write_bytes(artwork)
                operation = writer.store_async()
                self._art_serial += 1
                serial = self._art_serial
                self._art_jobs[serial] = (operation, stream, writer, (self.media.path, id(meta)))
                owner = weakref.ref(self)

                def completed(sender, status):
                    target = owner()
                    if target is not None and not target.closed:
                        target.command.emit("artwork-ready", serial)

                operation.completed = completed
        updater.update()

    def _finish_artwork(self, serial):
        from winrt.windows.storage.streams import RandomAccessStreamReference
        job = self._art_jobs.pop(serial, None)
        if job is None:
            return
        operation, stream, writer, key = job
        try:
            operation.get_results()  # Completed already; never block Qt's STA.
            if self.smtc is not None and key == self._metadata_key and self.media.queue.paths:
                stream.seek(0)
                updater = self.smtc.display_updater
                updater.thumbnail = RandomAccessStreamReference.create_from_stream(stream)
                updater.update()
                if self._art_stream is not None:
                    self._art_stream.close()
                self._art_stream = stream
        finally:
            writer.detach_stream()
            writer.close()
            if stream is not self._art_stream:
                stream.close()
            operation.close()

    def _close_smtc(self):
        smtc, self.smtc = self.smtc, None
        if smtc is not None:
            for name, token in self._tokens:
                try:
                    getattr(smtc, "remove_" + name)(token)
                except Exception as error:
                    self._report(f"Windows media callback cleanup failed: {error}")
            self._tokens.clear()
            try:
                smtc.is_enabled = False
                smtc.display_updater.clear_all()
                smtc.display_updater.update()
            except Exception as error:
                self._report(f"Windows media session cleanup failed: {error}")
        if self._art_stream is not None:
            self._art_stream.close()
            self._art_stream = None
        for operation, stream, writer, key in self._art_jobs.values():
            try:
                operation.cancel()
                writer.detach_stream()
                writer.close()
                stream.close()
            except Exception as error:
                self._report(f"Windows artwork cleanup failed: {error}")
        self._art_jobs.clear()

    def close(self):
        if self.closed:
            return
        self.closed = True
        self.timer.stop()
        if self.filter is not None:
            QApplication.instance().removeNativeEventFilter(self.filter)
            QApplication.instance().removeEventFilter(self)
            self.filter = None
        for signal, slot in ((self.media.changed, self.refresh), (self.media.loaded, self._loaded)):
            try:
                signal.disconnect(slot)
            except (RuntimeError, TypeError):
                pass
        self._close_smtc()
        if self.taskbar is not None:
            taskbar, self.taskbar = self.taskbar, None
            try:
                taskbar.close()
            except Exception as error:
                self._report(f"Windows thumbnail cleanup failed: {error}")
