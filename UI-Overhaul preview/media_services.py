"""Qt workers around the platform-specific classic codecs and device services."""

import ctypes
import importlib
import os
import shutil
import sys
import tempfile
import threading
import wave
from pathlib import Path

# Load the preview's pinned wheel before the classic bootstrap adds its portable vendor path.
import PIL.Image
from PySide6.QtCore import QThread, Signal

from audio_queue import AUDIO_EXTENSIONS


_core = None
_core_lock = threading.Lock()


def classic_core():
    global _core
    with _core_lock:
        if _core is None:
            if getattr(sys, "frozen", False):
                _core = importlib.import_module("7zlaf_player")
            else:
                root = Path(__file__).resolve().parent.parent
                relative = Path("windows") / "src" if sys.platform == "win32" else Path("linux") / "7ZLAF_Studio_Portable"
                source = root / relative
                sys.path.insert(0, str(source))
                vendor = str(source / "vendor")
                already_present = vendor in sys.path
                try:
                    _core = importlib.import_module("7zlaf_player")
                finally:
                    if not already_present and vendor in sys.path:
                        sys.path.remove(vendor)
        return _core


class OperationCancelled(Exception):
    pass


class Cancellation:
    def __init__(self):
        self.event = threading.Event()
        self.flag = ctypes.c_int(0)

    def cancel(self):
        self.flag.value = 1
        self.event.set()

    def check(self):
        if self.event.is_set():
            raise OperationCancelled("Operation cancelled. Previously completed output files are retained.")


class MediaWorker(QThread):
    succeeded = Signal(object)
    failed = Signal(str)
    progress = Signal(str)

    def __init__(self, operation, parent=None):
        super().__init__(parent)
        self.operation = operation
        self.cancellation = Cancellation()

    def cancel(self):
        self.cancellation.cancel()

    def run(self):
        try:
            self.cancellation.check()
            result = self.operation(self.cancellation, self.progress.emit)
            self.cancellation.check()
        except Exception as error:
            # This is the worker boundary: errors must reach the GUI, not kill a thread silently.
            self.failed.emit(str(error) or type(error).__name__)
        else:
            self.succeeded.emit(result)


def decode_track(path, cancellation, progress):
    core = classic_core()
    cancellation.check()
    core._DECODE_TLS.cancel_flag = cancellation.flag
    try:
        progress(f"Decoding {Path(path).name}...")
        if sys.platform.startswith("linux") and Path(path).suffix.lower() == ".7zlaf" and core._FAST_LIB is None:
            with open(path, "rb") as source:
                is_v5 = source.read(len(core.MAGIC_V5)) == core.MAGIC_V5
            if is_v5:
                raise RuntimeError("The native .7ZLAF v5 decoder is missing or could not load. Rebuild/install the Linux package with libs/_7zlaf_fast.so; refusing the extremely slow fallback.")
        meta, pcm = core.decode_any_audio(str(path))
    finally:
        core._DECODE_TLS.cancel_flag = None
    cancellation.check()
    frame_size = int(meta["channels"]) * int(meta["sample_width"])
    if int(meta["sample_rate"]) <= 0 or frame_size <= 0 or not pcm or len(pcm) % frame_size:
        raise ValueError("Decoder returned invalid or empty PCM audio.")
    return meta, pcm


def _publish(source, destination):
    with open(destination, "xb") as output:
        try:
            with open(source, "rb") as verified:
                shutil.copyfileobj(verified, output)
            output.flush()
        except OSError:
            output.close()
            Path(destination).unlink()
            raise


def convert_track(source, destination, profile, cancellation, progress, tags=None):
    core = classic_core()
    if profile not in core.PROFILES:
        matches = [name for name in core.PROFILES if name.startswith(profile + " v5 ")]
        if len(matches) != 1:
            raise ValueError(f"Unknown compression profile: {profile}")
        profile = matches[0]
    source, destination = Path(source).resolve(), Path(destination).absolute()
    if source == destination.resolve():
        raise ValueError("The output must not replace the source audio file.")
    if destination.exists():
        raise FileExistsError(f"Output already exists: {destination}")
    if destination.suffix.lower() != ".7zlaf":
        raise ValueError("The output file must have a .7ZLAF extension.")
    cancellation.check()
    core._DECODE_TLS.cancel_flag = cancellation.flag
    try:
        metadata, artwork, _ = core.extract_any_metadata_and_art(str(source))
        metadata.update({key: value for key, value in (tags or {}).items() if value.strip()})
        destination.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=".7zlaf-", dir=destination.parent) as stage:
            output = Path(stage) / "encoded.7zlaf"

            def report(message):
                cancellation.check()
                progress(str(message))

            result = core.encode_audio_to_7zlaf_v5(str(source), str(output), profile,
                                                 tags=metadata, art_bytes=artwork, progress_cb=report)
            cancellation.check()
            if not result.get("lossless_ok"):
                raise RuntimeError("Lossless verification failed; output was not published.")
            _publish(output, destination)
        return str(destination)
    finally:
        core._DECODE_TLS.cancel_flag = None


def convert_folder(source, destination, profile, recursive, cancellation, progress):
    source, destination = Path(source).resolve(), Path(destination).resolve()
    if not source.is_dir():
        raise NotADirectoryError(f"Source folder not found: {source}")
    if destination == source or source in destination.parents:
        raise ValueError("Choose an output folder outside the source folder.")
    entries = source.rglob("*") if recursive else source.iterdir()
    files = sorted(path for path in entries if path.is_file() and not path.is_symlink()
                   and path.suffix.lower() in AUDIO_EXTENSIONS and path.suffix.lower() != ".7zlaf")
    if not files:
        raise ValueError("No convertible audio files found.")
    outputs = [destination / path.relative_to(source).with_suffix(".7ZLAF") for path in files]
    identities = [os.path.normcase(str(path)) for path in outputs]
    if len(set(identities)) != len(identities):
        raise ValueError("Source filenames would produce duplicate output names. Rename them before converting.")
    completed, skipped = [], 0
    for index, (path, output) in enumerate(zip(files, outputs), 1):
        cancellation.check()
        if output.exists():
            skipped += 1
            progress(f"Skipping existing output: {output}")
            continue
        progress(f"File {index}/{len(files)}: {path.name}")
        completed.append(convert_track(path, output, profile, cancellation, progress))
    return f"Converted {len(completed)} files; skipped {skipped} existing outputs."


def rip_tracks(toc, tracks, destination, cancellation, progress):
    core = classic_core()
    destination = Path(destination).absolute()
    destination.mkdir(parents=True, exist_ok=True)
    completed = []
    for track in tracks:
        cancellation.check()
        number = int(track["track"])
        output = destination / f"Track {number:02d}.wav"
        if output.exists():
            raise FileExistsError(f"Output already exists: {output}. Completed tracks are retained.")
        with tempfile.TemporaryDirectory(prefix=".7zlaf-rip-", dir=destination) as stage:
            temporary = Path(stage) / "track.wav"
            stats = core.rip_cd_track_to_wav(toc["device"], track, str(temporary), "Auto", "Secure",
                                            cancellation.event, leadout_lba=toc["leadout_lba"],
                                            progress_cb=lambda *messages: progress(" ".join(map(str, messages))))
            cancellation.check()
            with wave.open(str(temporary), "rb") as audio:
                if audio.getnframes() != int(track["sectors"]) * 588:
                    raise RuntimeError(f"Track {number}: incomplete CD audio; output was not published.")
            if stats.get("concealed_sectors", 0) or stats.get("c2_unresolved", 0) or stats.get("bad_lbas"):
                raise RuntimeError(f"Track {number}: unresolved read errors; output was not published.")
            _publish(temporary, output)
        completed.append(str(output))
        progress(f"Saved {output}; CRC32 {stats.get('crc32', 'not supplied')}")
    return f"Ripped {len(completed)} tracks to WAV. CTDB verification and automatic ejection are not enabled."
