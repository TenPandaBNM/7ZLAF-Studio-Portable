"""Qt workers around the platform-specific classic codecs and device services."""

import ctypes
import importlib
import io
import json
import os
import shutil
import struct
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
        if (sys.platform == "win32" or sys.platform.startswith("linux")) and Path(path).suffix.lower() == ".7zlaf" and core._FAST_LIB is None:
            with open(path, "rb") as source:
                is_v5 = source.read(len(core.MAGIC_V5)) == core.MAGIC_V5
            if is_v5:
                library = "libs/_7zlaf_fast.so" if sys.platform.startswith("linux") else "libs/_7zlaf_fast.dll"
                raise RuntimeError(f"The native .7ZLAF v5 decoder is missing or could not load. Rebuild/install the package with {library}; refusing the extremely slow fallback.")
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


def convert_track(source, destination, profile, cancellation, progress, tags=None, embed_art=True):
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
        if not embed_art:
            artwork = b""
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


def convert_folder(source, destination, profile, recursive, cancellation, progress, embed_art=True, tags=None, return_outputs=False):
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
        completed.append(convert_track(path, output, profile, cancellation, progress, tags=tags, embed_art=embed_art))
    summary = f"Converted {len(completed)} files; skipped {skipped} existing outputs."
    return (summary, completed) if return_outputs else summary


def _v5_parts(data):
    core = classic_core()
    if len(data) < core.HDR_V5_SIZE or data[:len(core.MAGIC_V5)] != core.MAGIC_V5:
        raise ValueError("Metadata editing supports .7ZLAF v5 files only.")
    fields = struct.unpack(core.HDR_V5_FMT, data[len(core.MAGIC_V5):core.HDR_V5_SIZE])
    tags_end = core.HDR_V5_SIZE + fields[10]
    audio_start = tags_end + fields[11]
    if audio_start > len(data):
        raise ValueError("The .7ZLAF metadata header is incomplete.")
    tags = json.loads(data[core.HDR_V5_SIZE:tags_end].decode("utf-8")) if fields[10] else {}
    if not isinstance(tags, dict):
        raise ValueError("The .7ZLAF tags are not an object.")
    art = core.decompress_artwork(data[tags_end:audio_start]) if fields[11] else b""
    return fields, tags, art, data[audio_start:]


def read_v5_metadata(path, cancellation, progress):
    cancellation.check()
    progress(f"Reading metadata from {Path(path).name}...")
    fields, tags, art, payload = _v5_parts(Path(path).read_bytes())
    cancellation.check()
    return tags, art


def save_v5_metadata_copy(source, destination, tags, apply_tags, art_path, remove_art, apply_art, cancellation, progress):
    source, destination = Path(source).resolve(), Path(destination).absolute()
    if source == destination.resolve():
        raise ValueError("Choose a new output file; the source cannot be overwritten.")
    if destination.exists():
        raise FileExistsError(f"Output already exists: {destination}")
    if destination.suffix.lower() != ".7zlaf":
        raise ValueError("The output file must have a .7ZLAF extension.")
    if not apply_tags and not apply_art:
        raise ValueError("Enable Apply metadata tags or Apply album art in Settings.")
    cancellation.check()
    original = source.read_bytes()
    fields, old_tags, old_art, payload = _v5_parts(original)
    updated = dict(old_tags)
    if apply_tags:
        for key in ("title", "artist", "album", "year"):
            value = tags.get(key, "").strip()
            if value:
                updated[key] = value
            else:
                updated.pop(key, None)
    artwork = old_art
    if apply_art and remove_art:
        artwork = b""
    elif apply_art and art_path:
        artwork = Path(art_path).read_bytes()
        with PIL.Image.open(io.BytesIO(artwork)) as image:
            image.verify()
    cancellation.check()
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".7zlaf-metadata-", dir=destination.parent) as stage:
        staged = Path(stage) / "edited.7ZLAF"
        staged.write_bytes(original)
        progress("Updating metadata and verifying encoded audio is unchanged...")
        classic_core().update_7zlaf_v5_tags_art(str(staged), updated, artwork)
        new_fields, new_tags, new_art, new_payload = _v5_parts(staged.read_bytes())
        if new_fields[:10] != fields[:10] or new_payload != payload:
            raise RuntimeError("Encoded audio changed during metadata editing; output was not published.")
        for key in ("title", "artist", "album", "year"):
            if new_tags.get(key, "") != updated.get(key, ""):
                raise RuntimeError(f"Metadata verification failed for {key}; output was not published.")
        if bool(new_art) != bool(artwork):
            raise RuntimeError("Artwork verification failed; output was not published.")
        if artwork:
            with PIL.Image.open(io.BytesIO(artwork)) as original_image, PIL.Image.open(io.BytesIO(new_art)) as result_image:
                before = original_image.convert("RGBA")
                after = result_image.convert("RGBA")
                if before.size != after.size or before.tobytes() != after.tobytes():
                    raise RuntimeError("Artwork pixels changed during metadata editing; output was not published.")
        cancellation.check()
        _publish(staged, destination)
    return str(destination)


def eject_disc(device):
    success, detail = classic_core().eject_optical_drive(device)
    if not success:
        raise RuntimeError(f"Could not eject optical drive {device}: {detail}")
    return detail


def disc_presence(device):
    core = classic_core()
    if sys.platform == "win32":
        import ctypes.wintypes
        letter = device.strip().rstrip("\\/:")[:1].upper()
        if not letter.isalpha():
            raise ValueError(f"Invalid optical drive: {device}")
        kernel = core._win_kernel32()
        handle = kernel.CreateFileW(f"\\\\.\\{letter}:", 0x80, 3, None, 3, 0, None)
        if handle is None or handle == ctypes.c_void_p(-1).value:
            raise OSError(f"Cannot open optical drive {device} (Windows error {ctypes.get_last_error()})")
        try:
            returned = ctypes.wintypes.DWORD()
            if kernel.DeviceIoControl(handle, 0x002D0800, None, 0, None, 0, ctypes.byref(returned), None):
                return "ready"
            code = ctypes.get_last_error()
            if code in (21, 1112):
                return "empty"
            if code == 1110:
                return "pending"
            raise OSError(f"Optical drive status failed for {device} (Windows error {code})")
        finally:
            core._win_cd_close(handle)
    if sys.platform.startswith("linux"):
        import fcntl
        fd = os.open(device, os.O_RDONLY | os.O_NONBLOCK)
        try:
            state = fcntl.ioctl(fd, 0x5326, 0x7FFFFFFF)
        finally:
            os.close(fd)
        if state in (1, 2):
            return "empty"
        if state == 4:
            return "ready"
        if state == 3:
            return "pending"
        raise OSError(f"Optical drive {device} returned unknown media status {state}.")
    raise RuntimeError("Automatic disc detection is supported on Windows and Linux only.")


def disc_signature(toc):
    return (toc["device"], toc["leadout_lba"], tuple((track["track"], track["start_lba"], track["sectors"]) for track in toc["tracks"]))


def rip_tracks(toc, tracks, destination, cancellation, progress, save_log=False, use_c2=False):
    core = classic_core()
    if not tracks:
        raise ValueError("Select at least one audio track.")
    cancellation.check()
    c2_cfg = None
    if use_c2:
        if not sys.platform.startswith("linux"):
            raise RuntimeError("C2 pointer reads are only supported on Linux with SG_IO.")
        c2_cfg = core.probe_drive_c2_support(toc["device"], test_lba=int(tracks[0]["start_lba"]))
        cancellation.check()
        if not c2_cfg.get("supported"):
            raise RuntimeError(f"C2 pointer reads unavailable: {c2_cfg.get('detail', 'drive rejected the probe')}")
        progress(f"C2 pointer reads enabled: {c2_cfg['detail']}")
    destination = Path(destination).absolute()
    destination.mkdir(parents=True, exist_ok=True)
    log_path = destination / "rip_log.txt"
    if save_log and log_path.exists():
        raise FileExistsError(f"Rip log already exists: {log_path}. Choose another output folder.")
    completed = []
    log_lines = ["7ZLAF Studio CD rip log", f"Device: {toc['device']}", "Mode: Secure WAV rip; CTDB verification not performed.",
                 f"C2: {c2_cfg['detail'] if c2_cfg else 'disabled'}"]
    for track in tracks:
        cancellation.check()
        number = int(track["track"])
        output = destination / f"Track {number:02d}.wav"
        if output.exists():
            raise FileExistsError(f"Output already exists: {output}. Completed tracks are retained.")
        with tempfile.TemporaryDirectory(prefix=".7zlaf-rip-", dir=destination) as stage:
            temporary = Path(stage) / "track.wav"
            stats = core.rip_cd_track_to_wav(toc["device"], track, str(temporary), "Auto", "Secure",
                                            cancellation.event, leadout_lba=toc["leadout_lba"], c2_cfg=c2_cfg,
                                            progress_cb=lambda *messages: progress(" ".join(map(str, messages))))
            cancellation.check()
            with wave.open(str(temporary), "rb") as audio:
                if audio.getnframes() != int(track["sectors"]) * 588:
                    raise RuntimeError(f"Track {number}: incomplete CD audio; output was not published.")
            if stats.get("concealed_sectors", 0) or stats.get("c2_unresolved", 0) or stats.get("bad_lbas"):
                raise RuntimeError(f"Track {number}: unresolved read errors; output was not published.")
            _publish(temporary, output)
        completed.append(str(output))
        crc = stats.get("crc32", "not supplied")
        log_lines.append(f"Track {number:02d}: {output.name}; sectors {track['sectors']}; CRC32 {crc}; engine {stats.get('engine', 'not supplied')}; retries {stats.get('retries', 'not supplied')}")
        progress(f"Saved {output}; CRC32 {crc}")
    if save_log:
        cancellation.check()
        with tempfile.TemporaryDirectory(prefix=".7zlaf-rip-log-", dir=destination) as stage:
            temporary = Path(stage) / "rip_log.txt"
            temporary.write_text("\n".join(log_lines) + "\n", encoding="utf-8")
            _publish(temporary, log_path)
        progress(f"Saved rip log: {log_path}")
    return f"Ripped {len(completed)} tracks to WAV. CTDB verification was not performed."
