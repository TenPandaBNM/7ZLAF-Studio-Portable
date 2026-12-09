"""Standalone .7ZLAF playback tester with Desktop report export."""

import argparse
import ctypes
from datetime import datetime
import multiprocessing
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import time
import traceback
import wave

import playback_hardware
import playback_real_files as harness
import playback_system


TITLE = "7ZLAF Playback Test"
VERSION = "0.0.6.0beta4"


def desktop_directory():
    if sys.platform == "win32":
        buf = ctypes.create_unicode_buffer(32768)
        shell = ctypes.WinDLL("shell32", use_last_error=True)
        get_folder = shell.SHGetFolderPathW
        get_folder.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_uint, ctypes.c_wchar_p]
        get_folder.restype = ctypes.c_long
        result = get_folder(None, 0x10, None, 0, buf)
        if result != 0 or not buf.value:
            raise OSError(f"Windows could not resolve the Desktop folder (HRESULT {result:#x})")
        desktop = Path(buf.value)
    elif sys.platform.startswith("linux"):
        try:
            result = subprocess.run(["xdg-user-dir", "DESKTOP"], capture_output=True, text=True, check=True)
        except (OSError, subprocess.SubprocessError) as exc:
            raise OSError(f"Could not resolve the Desktop using xdg-user-dir: {exc}") from exc
        if not result.stdout.strip():
            raise OSError("xdg-user-dir did not return a Desktop directory")
        desktop = Path(result.stdout.strip())
        if desktop == Path.home():
            raise OSError("The XDG Desktop folder is disabled; configure XDG_DESKTOP_DIR first")
    else:
        raise OSError(f"Unsupported operating system: {sys.platform}")
    if not desktop.is_absolute() or not desktop.is_dir():
        raise OSError(f"Desktop folder does not exist: {desktop}")
    return desktop


def collect_files(path):
    if path.is_file() and path.suffix.lower() == ".7zlaf":
        return [path]
    if path.is_dir():
        files = sorted(item for item in path.iterdir() if item.is_file() and item.suffix.lower() == ".7zlaf")
        if files:
            return files
    raise ValueError(f"No .7ZLAF files found: {path}")


def write_report(desktop, lines):
    stamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    path = desktop / f"7ZLAF-playback-test-{stamp}.txt"
    with path.open("x", encoding="utf-8", newline="\n") as output:
        output.write("\n".join(lines) + "\n")
    return path


def benchmark_encoder(player, path, directory=None):
    meta, pcm = player.decode_any_audio(str(path))
    channels, width, rate, frames = (int(meta[key]) for key in ("channels", "sample_width", "sample_rate", "num_frames"))
    excerpt_frames = min(frames, rate * 30)
    if channels <= 0 or width not in (1, 2, 3, 4) or rate <= 0 or excerpt_frames <= 0:
        raise ValueError("Invalid source audio parameters for encoder benchmark")
    frame_size = channels * width
    if len(pcm) != frames * frame_size:
        raise ValueError("Source PCM length does not match its metadata")
    silence = bytes([128 if width == 1 else 0])
    def excerpt_at(start):
        return pcm[start * frame_size:(start + excerpt_frames) * frame_size]
    start_frame = (frames - excerpt_frames) // 2
    excerpt = excerpt_at(start_frame)
    if excerpt.count(silence) == len(excerpt):
        for start_frame in range(0, frames - excerpt_frames + 1, excerpt_frames):
            excerpt = excerpt_at(start_frame)
            if excerpt.count(silence) != len(excerpt):
                break
        else:
            start_frame = frames - excerpt_frames
            excerpt = excerpt_at(start_frame)
            if excerpt.count(silence) == len(excerpt):
                return None
    profile = next((name for name in player.PROFILES if name.startswith("Fast v5")), None)
    if profile is None:
        raise RuntimeError("Fast v5 encoder profile is unavailable")
    with tempfile.TemporaryDirectory(prefix="7zlaf-benchmark-", dir=directory or Path.cwd()) as temporary:
        wav_path = Path(temporary) / "input.wav"
        output_path = Path(temporary) / "output.7zlaf"
        with wave.open(str(wav_path), "wb") as wav:
            wav.setnchannels(channels)
            wav.setsampwidth(width)
            wav.setframerate(rate)
            wav.writeframes(excerpt)
        start = time.perf_counter()
        result = player.encode_audio_to_7zlaf_v5(str(wav_path), str(output_path), profile)
        elapsed = time.perf_counter() - start
        _, decoded = player.decode_7zlaf(str(output_path))
        if not result.get("lossless_ok") or decoded != excerpt:
            raise ValueError("Encoder round-trip did not reproduce the source PCM")
        size = output_path.stat().st_size
    return profile, excerpt_frames, len(excerpt), size, elapsed, rate, start_frame


def run_test(path, rip_log, desktop, emit=lambda line: None, encoder=False, hardware=False, device_index=None):
    lines = []

    def record(line):
        lines.append(line)
        emit(line)

    record(f"{TITLE} {VERSION}")
    record(f"Started: {datetime.now().astimezone().isoformat(timespec='seconds')}")
    record(f"Input: {path}")
    record(f"Rip log: {rip_log if rip_log else 'not supplied (CRC32 is informational only)'}")
    record(f"Hardware playback: {'enabled (audible)' if hardware else 'disabled; simulated renderer only'}")
    record(f"Encoder benchmark: {'enabled' if encoder else 'disabled'}")
    record("WARNING: system information in this report may include identifying details; review before sharing.")
    failures = 0
    try:
        files = collect_files(path)
        crcs = harness.read_rip_crcs(rip_log) if rip_log else None
        source = "windows" if sys.platform == "win32" else "linux"
        record(f"Player source: {source}")
        player = harness.load_player(source)
        for detail in playback_system.system_details(player):
            record(detail)
        for detail in playback_system.hwinfo_details():
            record(detail)
        for item in files:
            try:
                meta, crc, elapsed = harness.test_file(player, item, crcs)
                verification = "matches rip log" if crcs is not None else "unverified"
                record(f"PASS {item.name}: v{meta['version']}, {meta['num_frames']} frames, "
                       f"PCM CRC32={crc} ({verification}), {elapsed:.1f}s")
            except Exception as exc:
                failures += 1
                record(f"FAIL {item.name}: {type(exc).__name__}: {exc}")
        record(f"Playback results: {len(files) - failures}/{len(files)} passed")
        if hardware:
            try:
                failures += playback_hardware.run_hardware_test(player, files[0], device_index, record)
            except Exception as exc:
                failures += 1
                record(f"HARDWARE SETUP FAILED: {type(exc).__name__}: {exc}")
        if encoder:
            record(f"Benchmarking encoder using up to 30 seconds from {files[0].name} (middle preferred)")
            try:
                result = benchmark_encoder(player, files[0], desktop)
                if result is None:
                    record("ENCODER WARNING: skipped benchmark because the source is silent")
                else:
                    profile, frames, pcm_size, size, seconds, rate, start = result
                    duration = frames / rate
                    speed = duration / seconds if seconds > 0 else float("inf")
                    record(f"ENCODER PASS: profile={profile}; start={start / rate:.3f}s; duration={duration:.3f}s; "
                           f"frames={frames}; PCM={pcm_size} bytes; encoded={size} bytes; "
                           f"elapsed={seconds:.3f}s (includes built-in verification); speed={speed:.2f}x; round-trip=exact")
            except Exception as exc:
                failures += 1
                record(f"ENCODER FAIL: {type(exc).__name__}: {exc}")
    except Exception as exc:
        failures += 1
        record(f"SETUP FAILED: {type(exc).__name__}: {exc}")
    record(f"Finished: {datetime.now().astimezone().isoformat(timespec='seconds')}")
    report = write_report(desktop, lines)
    emit(f"Report saved: {report}")
    return failures, report


def run_gui(desktop_error=None, desktop=None):
    # Import Qt only for interactive use; headless operation needs no display.
    if sys.platform.startswith("linux"):
        if not os.environ.get("WAYLAND_DISPLAY"):
            print("A native Wayland session (WAYLAND_DISPLAY) is required for the GUI.", file=sys.stderr)
            return 2
        os.environ["QT_QPA_PLATFORM"] = "wayland"
    try:
        from PySide6 import QtCore, QtWidgets
    except ImportError as exc:
        print(f"PySide6 is required for the GUI: {exc}", file=sys.stderr)
        return 2
    app = QtWidgets.QApplication.instance() or QtWidgets.QApplication([sys.argv[0]])
    if sys.platform.startswith("linux") and not app.platformName().startswith("wayland"):
        print("Native Wayland is required; Qt selected " + app.platformName(), file=sys.stderr)
        return 2
    if desktop_error:
        QtWidgets.QMessageBox.critical(None, TITLE, f"Cannot find the Desktop folder:\n{desktop_error}")
        return 2

    class Window(QtWidgets.QWidget):
        def __init__(self):
            super().__init__()
            self.events = queue.Queue()
            self.running = False
            self.setWindowTitle(TITLE)
            self.resize(820, 680)
            panel = QtWidgets.QVBoxLayout(self)
            panel.addWidget(QtWidgets.QLabel(f"Reports will be saved to: {desktop}"))
            panel.addWidget(QtWidgets.QLabel(".7ZLAF file or folder:"))
            row = QtWidgets.QHBoxLayout()
            self.input_path = QtWidgets.QLineEdit()
            row.addWidget(self.input_path)
            for label, callback in (("File...", self.choose_file), ("Folder...", self.choose_folder)):
                button = QtWidgets.QPushButton(label)
                button.clicked.connect(callback)
                row.addWidget(button)
            panel.addLayout(row)
            panel.addWidget(QtWidgets.QLabel("Optional rip log (for PCM CRC32 comparison):"))
            row = QtWidgets.QHBoxLayout()
            self.rip_log = QtWidgets.QLineEdit()
            row.addWidget(self.rip_log)
            button = QtWidgets.QPushButton("Browse...")
            button.clicked.connect(self.choose_log)
            row.addWidget(button)
            panel.addLayout(row)
            self.encoder = QtWidgets.QCheckBox("Also benchmark encoder (up to 30 seconds)")
            self.hardware = QtWidgets.QCheckBox("Play audio through hardware in shared and exclusive modes (audible)")
            panel.addWidget(self.encoder)
            panel.addWidget(self.hardware)
            row = QtWidgets.QHBoxLayout()
            self.device = QtWidgets.QComboBox()
            self.device.addItem("System default", None)
            row.addWidget(self.device)
            button = QtWidgets.QPushButton("Refresh output devices")
            button.clicked.connect(self.refresh_devices)
            row.addWidget(button)
            panel.addLayout(row)
            panel.addWidget(QtWidgets.QLabel("Reports contain system identifiers; review them before sharing."))
            self.start_button = QtWidgets.QPushButton("Run tests")
            self.start_button.clicked.connect(self.start)
            panel.addWidget(self.start_button)
            self.output = QtWidgets.QPlainTextEdit()
            self.output.setReadOnly(True)
            panel.addWidget(self.output)
            self.timer = QtCore.QTimer(self)
            self.timer.timeout.connect(self.poll)
            self.timer.start(100)

        def choose_file(self):
            path, _ = QtWidgets.QFileDialog.getOpenFileName(self, TITLE, "", "7ZLAF audio (*.7ZLAF *.7zlaf);;All files (*)")
            if path: self.input_path.setText(path)

        def choose_folder(self):
            path = QtWidgets.QFileDialog.getExistingDirectory(self, TITLE)
            if path: self.input_path.setText(path)

        def choose_log(self):
            path, _ = QtWidgets.QFileDialog.getOpenFileName(self, TITLE, "", "Text files (*.txt);;All files (*)")
            if path: self.rip_log.setText(path)

        def refresh_devices(self):
            try:
                player = harness.load_player("windows" if sys.platform == "win32" else "linux")
                devices = playback_hardware.list_devices(player)
                self.device.clear()
                self.device.addItem("System default", None)
                for item in devices:
                    if item.get("index") is not None:
                        self.device.addItem(f"{item['index']}: {item['label']}", item['index'])
            except Exception as exc:
                QtWidgets.QMessageBox.critical(self, TITLE, f"Could not enumerate audio devices: {exc}")

        def start(self):
            text = self.input_path.text().strip()
            if not text:
                QtWidgets.QMessageBox.critical(self, TITLE, "Select a .7ZLAF file or folder.")
                return
            if self.hardware.isChecked() and QtWidgets.QMessageBox.question(self, TITLE, "This plays audio in shared and exclusive modes. Exclusive playback bypasses software volume. Lower your device volume first. Continue?") != QtWidgets.QMessageBox.StandardButton.Yes:
                return
            self.running = True
            self.start_button.setEnabled(False)
            path = Path(text)
            log = Path(self.rip_log.text().strip()) if self.rip_log.text().strip() else None
            encoder, hardware, device = self.encoder.isChecked(), self.hardware.isChecked(), self.device.currentData()
            def worker():
                try:
                    result = run_test(path, log, desktop, lambda line: self.events.put(("line", line)), encoder, hardware, device)
                    self.events.put(("done", result))
                except Exception:
                    self.events.put(("error", traceback.format_exc()))
            threading.Thread(target=worker, daemon=False).start()

        def poll(self):
            try:
                while True:
                    kind, value = self.events.get_nowait()
                    if kind == "line":
                        self.output.appendPlainText(value)
                    else:
                        self.running = False
                        self.start_button.setEnabled(True)
                        if kind == "error":
                            self.output.appendPlainText(value)
                            QtWidgets.QMessageBox.critical(self, TITLE, "Could not save the Desktop report. See the window for details.")
                        else:
                            failures, report = value
                            message = f"Report saved to:\n{report}"
                            if failures: QtWidgets.QMessageBox.warning(self, TITLE, "The test reported failures.\n\n" + message)
                            else: QtWidgets.QMessageBox.information(self, TITLE, message)
            except queue.Empty:
                pass

        def closeEvent(self, event):
            if self.running:
                QtWidgets.QMessageBox.warning(self, TITLE, "Wait for the test and report to finish before closing.")
                event.ignore()
            else:
                event.accept()

    window = Window()
    window.show()
    return app.exec()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--headless", type=Path, help="Test a file or folder without opening the window")
    parser.add_argument("--rip-log", type=Path, help="Optional rip log for headless mode")
    parser.add_argument("--log-dir", type=Path, help="Override Desktop report location for headless automation")
    parser.add_argument("--benchmark-encoder", action="store_true", help="Benchmark the encoder in headless mode")
    parser.add_argument("--hardware", action="store_true", help="Play audible audio in shared and exclusive modes")
    parser.add_argument("--device", type=int, help="PortAudio output-device index (default: system default)")
    args = parser.parse_args(argv)
    if (args.rip_log or args.log_dir or args.benchmark_encoder or args.hardware or args.device is not None) and not args.headless:
        parser.error("test options require --headless")
    if args.device is not None and not args.hardware:
        parser.error("--device requires --hardware")
    try:
        desktop = args.log_dir if args.log_dir else desktop_directory()
        if not desktop.is_dir():
            raise OSError(f"Report directory does not exist: {desktop}")
    except OSError as exc:
        if args.headless:
            print(f"Desktop detection failed: {exc}", file=sys.stderr)
        else:
            return run_gui(desktop_error=str(exc))
        return 2
    if args.headless:
        try:
            failures, _ = run_test(args.headless, args.rip_log, desktop, lambda line: print(line, flush=True),
                                   args.benchmark_encoder, args.hardware, args.device)
            return 1 if failures else 0
        except OSError as exc:
            print(f"Could not save report: {exc}", file=sys.stderr)
            return 2
    return run_gui(desktop=desktop)


if __name__ == "__main__":
    multiprocessing.freeze_support()
    sys.exit(main())
