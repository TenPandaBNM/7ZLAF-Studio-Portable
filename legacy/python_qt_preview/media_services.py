"""Qt workers around the platform-specific classic codecs and device services."""

import ctypes
import hashlib
import importlib
import io
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import threading
import time
import wave
from pathlib import Path

# Load the preview's pinned wheel before the classic bootstrap adds its portable vendor path.
import PIL.Image
from PySide6.QtCore import QThread, Signal

from audio_queue import AUDIO_EXTENSIONS
from low_end_encoder import (
    DEFAULT_ENCODER_BACKEND,
    ENCODER_BACKEND_CLASSIC,
    ENCODER_BACKEND_LOW_END,
    ENCODER_BACKEND_SPECS,
    ENCODER_BACKENDS_BY_ID,
    encode_audio_to_7zlaf_v5_low_end,
    get_encoder_backend_spec,
    normalize_encoder_backend,
)


_core = None
_core_lock = threading.Lock()


def output_device_key(device):
    if device.get("index") is None and not device.get("direct_alsa"):
        return ""
    label = device.get("label") or device.get("name") or ""
    return device.get("hw_id") or "shared:" + json.dumps([device.get("hostapi", ""), label], ensure_ascii=True)


def classic_core():
    global _core
    with _core_lock:
        if _core is None:
            if getattr(sys, "frozen", False):
                _core = importlib.import_module("7zlaf_player")
            else:
                repo_root = Path(__file__).resolve().parent.parent.parent
                parity_dir = repo_root / "tests" / "parity"
                if str(parity_dir) not in sys.path:
                    sys.path.insert(0, str(parity_dir))
                relative = (
                    Path("legacy") / "python_classic" / "windows" / "src"
                    if sys.platform == "win32"
                    else Path("legacy") / "python_classic" / "linux"
                )
                source = repo_root / relative
                sys.path.insert(0, str(source))
                vendors = (
                    str(source / "vendor"),
                    str(repo_root / "legacy" / "linux_portable" / "vendor"),
                )
                already_present = {v for v in vendors if v in sys.path}
                try:
                    _core = importlib.import_module("7zlaf_player")
                finally:
                    for v in vendors:
                        if v not in already_present and v in sys.path:
                            sys.path.remove(v)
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


def _lookup_missing_metadata(core, source, metadata, artwork, embed_art, cancellation, progress):
    missing = [key for key in ("artist", "album", "year") if not str(metadata.get(key) or "").strip()]
    need_art = embed_art and not artwork
    if not missing and not need_art:
        return metadata, artwork
    title = str(metadata.get("title") or "").strip()
    artist = str(metadata.get("artist") or "").strip()
    if not title or not artist:
        raise ValueError(f"Online lookup for {source.name} requires both an existing title and artist; add tags or disable automatic lookup.")
    cancellation.check()
    progress(f"Searching iTunes for {artist} - {title}...")
    hits = core.search_itunes_online(f"{artist} {title}", limit=12)
    cancellation.check()
    def normalized(value):
        return " ".join(str(value or "").casefold().split())
    album = normalized(metadata.get("album"))
    matches = [hit for hit in hits if normalized(hit.get("title")) == normalized(title)
               and normalized(hit.get("artist")) == normalized(artist)
               and (not album or normalized(hit.get("album")) == album)]
    if not matches:
        raise RuntimeError(f"No exact online match for {source.name}; no output was published for this track.")
    candidates = {(normalized(hit.get("album")), str(hit.get("year") or "")) for hit in matches}
    if len(candidates) != 1:
        raise RuntimeError(f"Online matches for {source.name} have ambiguous albums or years; no output was published for this track.")
    match = matches[0]
    for key in missing:
        value = str(match.get(key) or "").strip()
        if value:
            metadata[key] = value
    if need_art and match.get("art_urls"):
        progress(f"Downloading artwork for {source.name}...")
        artwork = core.fetch_first_available_art(match["art_urls"])
        cancellation.check()
        if not artwork:
            raise RuntimeError(f"Artwork download failed for {source.name}; no output was published for this track.")
        try:
            with PIL.Image.open(io.BytesIO(artwork)) as image:
                image.verify()
        except (OSError, ValueError) as error:
            raise RuntimeError(f"Downloaded artwork for {source.name} is invalid; no output was published for this track.") from error
    unresolved = [key for key in ("artist", "album", "year") if not str(metadata.get(key) or "").strip()]
    if unresolved or (need_art and not artwork):
        raise RuntimeError(f"Online match for {source.name} did not provide all requested missing tags or artwork; no output was published for this track.")
    return metadata, artwork


import inspect

CD_RIP_FORMAT_WAV = "wav"
CD_RIP_FORMAT_7ZLAF = "7zlaf"
DEFAULT_CD_RIP_FORMAT = CD_RIP_FORMAT_WAV
CD_RIP_FORMATS = (CD_RIP_FORMAT_WAV, CD_RIP_FORMAT_7ZLAF)

CD_READ_MODE_SECURE = "secure"
CD_READ_MODE_FAST = "fast"
DEFAULT_CD_READ_MODE = CD_READ_MODE_SECURE
CD_READ_MODES = (CD_READ_MODE_SECURE, CD_READ_MODE_FAST)


def normalize_cd_rip_format(output_format: str | None) -> str:
    """Validate a CD rip output format identifier ('wav' or '7zlaf') without silent fallback."""
    if output_format is None:
        return DEFAULT_CD_RIP_FORMAT
    key = str(output_format).strip().lstrip(".").lower()
    if key not in CD_RIP_FORMATS:
        raise ValueError(f"Unknown CD rip output format: {output_format!r} (expected 'wav' or '7zlaf')")
    return key


def normalize_cd_read_mode(read_mode: str | None) -> str:
    """Validate a CD read mode identifier ('secure' or 'fast') without silent fallback."""
    if read_mode is None:
        return DEFAULT_CD_READ_MODE
    key = str(read_mode).strip().lower()
    if not key or key == CD_READ_MODE_SECURE or key.startswith("secure"):
        return CD_READ_MODE_SECURE
    if key in (CD_READ_MODE_FAST, "burst") or key.startswith(("fast", "burst")):
        return CD_READ_MODE_FAST
    raise ValueError(f"Unknown CD read mode: {read_mode!r} (expected 'secure' or 'fast')")


_GENERIC_CD_TRACK_TITLE_RE = re.compile(r"^(?:audio\s+)?track\s*0*\d+$", re.IGNORECASE)
_WINDOWS_RESERVED_FILENAMES = frozenset(
    {"CON", "PRN", "AUX", "NUL", *(f"COM{i}" for i in range(1, 10)), *(f"LPT{i}" for i in range(1, 10))}
)


def sanitize_cd_filename_part(value: str) -> str:
    cleaned = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", str(value or ""))
    cleaned = re.sub(r"\s+", " ", cleaned).strip(" .")
    if len(cleaned) > 120:
        cleaned = cleaned[:120].strip(" .")
    if cleaned.upper() in _WINDOWS_RESERVED_FILENAMES:
        cleaned = f"_{cleaned}"
    return cleaned


def cd_rip_output_filename(
    track_number: int,
    output_format: str | None = DEFAULT_CD_RIP_FORMAT,
    title: str | None = None,
) -> str:
    fmt = normalize_cd_rip_format(output_format)
    ext = ".7ZLAF" if fmt == CD_RIP_FORMAT_7ZLAF else ".wav"
    raw_title = str(title or "").strip()
    if raw_title and not _GENERIC_CD_TRACK_TITLE_RE.fullmatch(raw_title):
        safe_title = sanitize_cd_filename_part(raw_title)
        if any(ch.isalnum() for ch in safe_title):
            return f"{int(track_number):02d} - {safe_title}{ext}"
    return f"Track {int(track_number):02d}{ext}"


def _validate_cd_artwork_bytes(artwork: bytes) -> str:
    with PIL.Image.open(io.BytesIO(artwork)) as image:
        mime = PIL.Image.MIME.get(image.format)
        image.verify()
    if not mime:
        raise ValueError("The CD artwork image format is not supported.")
    return mime


def _resolve_v5_profile(core, profile: str) -> tuple[str, str]:
    text = str(profile or "").strip()
    if text in core.PROFILES:
        short = text.split(" v5 ", 1)[0] if " v5 " in text else text
        return text, short
    matches = [name for name in core.PROFILES if name.startswith(text + " v5 ")]
    if len(matches) != 1:
        raise ValueError(f"Unknown compression profile: {profile}")
    return matches[0], text


def convert_track(
    source,
    destination,
    profile,
    cancellation,
    progress,
    tags=None,
    embed_art=True,
    online_missing=False,
    encoder_backend=DEFAULT_ENCODER_BACKEND,
    artwork_bytes=None,
):
    backend = normalize_encoder_backend(encoder_backend)
    core = classic_core()
    profile, _profile_short = _resolve_v5_profile(core, profile)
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
        metadata.update({key: value for key, value in (tags or {}).items() if str(value).strip()})
        if artwork_bytes is not None:
            if artwork_bytes:
                _validate_cd_artwork_bytes(artwork_bytes)
                artwork = bytes(artwork_bytes)
            else:
                artwork = b""
        if not embed_art:
            artwork = b""
        if online_missing:
            metadata, artwork = _lookup_missing_metadata(core, source, metadata, artwork, embed_art, cancellation, progress)
        destination.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=".7zlaf-", dir=destination.parent) as stage:
            output = Path(stage) / "encoded.7zlaf"

            def report(message):
                cancellation.check()
                progress(str(message))

            if backend != ENCODER_BACKEND_CLASSIC:
                low_end_kwargs = {
                    "tags": metadata,
                    "art_bytes": artwork,
                    "progress_cb": report,
                    "cancel_check": cancellation.check,
                }
                if "backend" in inspect.signature(encode_audio_to_7zlaf_v5_low_end).parameters:
                    low_end_kwargs["backend"] = backend
                result = encode_audio_to_7zlaf_v5_low_end(
                    core,
                    str(source),
                    str(output),
                    profile,
                    **low_end_kwargs,
                )
            else:
                result = core.encode_audio_to_7zlaf_v5(str(source), str(output), profile,
                                                     tags=metadata, art_bytes=artwork, progress_cb=report)
            cancellation.check()
            if not result.get("lossless_ok"):
                raise RuntimeError("Lossless verification failed; output was not published.")
            _publish(output, destination)
        return str(destination)
    finally:
        core._DECODE_TLS.cancel_flag = None


def lookup_conversion_metadata(source, batch, tags, embed_art, cancellation, progress):
    core = classic_core()
    source = Path(source).resolve()
    if batch:
        if not source.is_dir():
            raise NotADirectoryError(f"Source folder not found: {source}")
        files = sorted(path for path in source.iterdir() if path.is_file() and not path.is_symlink()
                       and path.suffix.lower() in AUDIO_EXTENSIONS)
        if not files:
            raise ValueError("Select an album folder containing tagged audio files for lookup.")
        source = files[0]
    elif not source.is_file():
        raise FileNotFoundError(f"Source audio file not found: {source}")
    cancellation.check()
    metadata, artwork, _ = core.extract_any_metadata_and_art(str(source))
    metadata.update({key: value for key, value in tags.items() if str(value).strip()})
    metadata, artwork = _lookup_missing_metadata(core, source, metadata, artwork if embed_art else b"",
                                                 embed_art, cancellation, progress)
    cancellation.check()
    return metadata, artwork if embed_art else b""


def convert_folder(source, destination, profile, recursive, cancellation, progress, embed_art=True, tags=None, return_outputs=False, online_missing=False, encoder_backend=DEFAULT_ENCODER_BACKEND, artwork_bytes=None):
    backend = normalize_encoder_backend(encoder_backend)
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
        options = {"artwork_bytes": artwork_bytes} if artwork_bytes is not None else {}
        completed.append(convert_track(path, output, profile, cancellation, progress, tags=tags, embed_art=embed_art, online_missing=online_missing, encoder_backend=backend, **options))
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


_OPTICAL_LOCK = threading.Lock()
_OPTICAL_CLAIMS = {}


def normalize_optical_device(device: str) -> str:
    text = str(device or "").strip()
    if not text:
        return ""
    stripped = text.rstrip("\\/")
    if len(stripped) == 2 and stripped[0].isalpha() and stripped[1] == ":":
        return f"{stripped[0].upper()}:"
    if sys.platform == "win32":
        return text.upper()
    return os.path.realpath(text) if text.startswith("/") and os.path.exists(text) else text


def optical_drive_owner(device: str) -> str:
    key = normalize_optical_device(device)
    with _OPTICAL_LOCK:
        entry = _OPTICAL_CLAIMS.get(key)
        return entry[1] if entry is not None else ""


def claim_optical_drive(device: str, owner: str):
    key = normalize_optical_device(device)
    if not key:
        raise ValueError("No optical drive specified.")
    token = object()
    with _OPTICAL_LOCK:
        existing = _OPTICAL_CLAIMS.get(key)
        if existing is not None:
            raise RuntimeError(f"Optical drive {device} is busy ({existing[1]}). Stop or finish that operation first.")
        _OPTICAL_CLAIMS[key] = (token, str(owner))
    return key, token


def release_optical_drive(claim) -> None:
    if not claim:
        return
    key, token = claim
    with _OPTICAL_LOCK:
        existing = _OPTICAL_CLAIMS.get(key)
        if existing is not None and existing[0] is token:
            _OPTICAL_CLAIMS.pop(key, None)


def eject_disc(device):
    claim = claim_optical_drive(device, "eject")
    try:
        success, detail = classic_core().eject_optical_drive(device)
        if not success:
            raise RuntimeError(f"Could not eject optical drive {device}: {detail}")
        return detail
    finally:
        release_optical_drive(claim)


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


def load_audio_disc(device, cancellation, progress, *, timeout=30.0, poll_interval=0.5):
    claim = claim_optical_drive(device, "load audio CD")
    try:
        cancellation.check()
        core = classic_core()
        if disc_presence(device) != "ready":
            progress(f"Closing optical drive {device}...")
            success, detail = core.close_optical_tray(device)
            if not success:
                raise RuntimeError(f"Could not close optical drive {device}: {detail}. Close the tray manually if the drive does not support motorized loading.")
        progress(f"Waiting for an audio CD in {device}...")
        deadline = time.monotonic() + timeout
        last_error = None
        while True:
            cancellation.check()
            if disc_presence(device) == "ready":
                try:
                    toc = core.read_cd_toc(device)
                except (OSError, RuntimeError, ValueError) as error:
                    last_error = error
                else:
                    cancellation.check()
                    return toc
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                detail = f" Last TOC error: {last_error}" if last_error else " No disc became ready."
                raise RuntimeError(f"Timed out waiting for an audio CD in {device}.{detail}")
            cancellation.event.wait(min(poll_interval, remaining))
    finally:
        release_optical_drive(claim)


def disc_signature(toc):
    return (toc["device"], toc["leadout_lba"], tuple((track["track"], track["start_lba"], track["sectors"]) for track in toc["tracks"]))


def _wav_audio_identity(path, cancellation):
    digest = hashlib.sha256()
    with wave.open(str(path), "rb") as audio:
        params = audio.getparams()
        while True:
            cancellation.check()
            chunk = audio.readframes(65536)
            if not chunk:
                break
            digest.update(chunk)
    return params, digest.digest()


def _has_nondefault_wav_tags(track_number: int, tags: dict[str, str] | None) -> bool:
    if not isinstance(tags, dict) or not tags:
        return False
    for key in ("artist", "album", "year"):
        if str(tags.get(key) or "").strip():
            return True
    title = str(tags.get("title") or "").strip()
    if title and title != f"Track {int(track_number):02d}" and not _GENERIC_CD_TRACK_TITLE_RE.fullmatch(title):
        return True
    return False


def _embed_wav_metadata(path, cancellation, *, tags: dict[str, str] | None = None, artwork: bytes | None = None):
    from mutagen.id3 import APIC, TALB, TDRC, TIT2, TPE1, TRCK
    from mutagen.wave import WAVE

    mime = ""
    if artwork:
        with PIL.Image.open(io.BytesIO(artwork)) as image:
            mime = PIL.Image.MIME.get(image.format) or ""
            image.verify()
        if not mime:
            raise ValueError("The CD artwork image format is not supported.")
    if not artwork and not tags:
        return
    before = _wav_audio_identity(path, cancellation)
    audio = WAVE(str(path))
    if audio.tags is None:
        audio.add_tags()
    if tags:
        title = str(tags.get("title") or "").strip()
        artist = str(tags.get("artist") or "").strip()
        album = str(tags.get("album") or "").strip()
        year = str(tags.get("year") or "").strip()
        tracknumber = str(tags.get("tracknumber") or "").strip()
        for frame_id in ("TIT2", "TPE1", "TALB", "TDRC", "TYER", "TRCK"):
            audio.tags.delall(frame_id)
        if title:
            audio.tags.add(TIT2(encoding=3, text=[title]))
        if artist:
            audio.tags.add(TPE1(encoding=3, text=[artist]))
        if album:
            audio.tags.add(TALB(encoding=3, text=[album]))
        if year:
            audio.tags.add(TDRC(encoding=3, text=[year]))
        if tracknumber:
            audio.tags.add(TRCK(encoding=3, text=[tracknumber]))
    if artwork:
        audio.tags.delall("APIC")
        audio.tags.add(APIC(encoding=3, mime=mime, type=3, desc="Cover", data=artwork))
    audio.save()
    cancellation.check()
    if _wav_audio_identity(path, cancellation) != before:
        raise RuntimeError("WAV audio changed while embedding metadata/artwork; output was not published.")
    extracted_tags, extracted_art, _source = classic_core()._extract_wav_tags_art(str(path))
    if artwork:
        covers = WAVE(str(path)).tags.getall("APIC")
        if len(covers) != 1 or covers[0].data != artwork or covers[0].mime != mime:
            raise RuntimeError("WAV artwork verification failed; output was not published.")
        if extracted_art != artwork:
            raise RuntimeError("WAV artwork cannot be read by the player; output was not published.")
    if tags:
        for key in ("title", "artist", "album"):
            expected_val = str(tags.get(key) or "").strip()
            if expected_val and str(extracted_tags.get(key) or "") != expected_val:
                raise RuntimeError(f"WAV metadata verification failed for {key!r}; output was not published.")
        expected_year = str(tags.get("year") or "").strip()[:4]
        if expected_year and str(extracted_tags.get("year") or "") != expected_year:
            raise RuntimeError("WAV metadata verification failed for 'year'; output was not published.")


def _embed_wav_artwork(path, artwork, cancellation):
    _embed_wav_metadata(path, cancellation, artwork=artwork)


def _c2_action_hint(detail: str) -> str:
    low = str(detail or "").lower()
    if "sense=3/11" in low or "sense 3/11" in low or "uncorrectable" in low:
        return (
            "Drive reported an uncorrectable sector read error (SCSI sense 3/11) or an incompatible raw C2 READ CD "
            "transfer; no silent fallback or error concealment was used. Clean/inspect the disc, or disable "
            "'C2 pointers' in Settings > Playback > CD playback or Settings > CD ripper if this drive or USB bridge rejects C2 reads."
        )
    if "winerror 5" in low or "access is denied" in low or "permission" in low:
        return (
            "Raw SCSI pass-through requires device access permission; no silent fallback was used. "
            "Check optical drive permissions or disable 'C2 pointers' in Settings > Playback > CD playback or Settings > CD ripper."
        )
    if any(
        token in low
        for token in (
            "sense=5/",
            "sense 5/",
            "illegal",
            "invalid",
            "rejected",
            "not advertised",
            "returned short",
            "not supported",
            "unsupported",
            "ioctl",
            "sptd",
        )
    ):
        return (
            "This optical drive or USB-SATA/USB-ATAPI bridge is incompatible with raw READ CD C2 error-pointer "
            "transfers; no silent fallback was used. Disable 'C2 pointers' in Settings > CD ripper to rip with "
            "standard secure verification."
        )
    return (
        "No silent fallback or error concealment was used; disable 'C2 pointers' in Settings > CD ripper if your "
        "drive or USB bridge does not support C2 error pointers."
    )


def _format_c2_unavailable_error(prefix: str, detail: str | None) -> str:
    raw = str(detail or "drive rejected the probe").strip().rstrip(".") or "drive rejected the probe"
    return f"{prefix}: {raw}. {_c2_action_hint(raw)}"


def search_online_metadata(
    query: str,
    *,
    mode: str = "single",
    provider: str = "itunes",
    toc: dict | None = None,
    cancellation: Cancellation | None = None,
    progress=None,
) -> list[dict]:
    """Search online metadata providers without uploading audio or silently applying a match."""
    cancel = cancellation if cancellation is not None else Cancellation()
    cancel.check()
    core = classic_core()
    mode_key = str(mode or "single").strip().lower()
    if mode_key not in ("single", "track", "batch", "album", "cd"):
        raise ValueError(f"Unsupported manual search mode: {mode!r}")
    provider_key = str(provider or ("cd_all" if mode_key == "cd" else "itunes")).strip().lower()
    provider_key = {"all": "cd_all", "cd_sources": "cd_toc"}.get(provider_key, provider_key)
    if provider_key not in ("itunes", "musicbrainz", "cd_toc", "cd_all"):
        raise ValueError(f"Unsupported metadata search provider: {provider!r}")
    text_query = str(query or "").strip()
    if provider_key != "cd_toc" and not text_query:
        raise ValueError("Enter an artist, title, or album search query first.")
    if provider_key == "cd_toc" and (not isinstance(toc, dict) or not toc.get("tracks")):
        raise ValueError("Scan an audio CD before searching CD TOC providers.")

    raw_items: list[dict] = []
    entity = "album" if mode_key in ("batch", "album", "cd") else "song"
    import http.client
    import xml.etree.ElementTree as ET

    expected_provider_errors = (
        OSError,
        RuntimeError,
        ValueError,
        KeyError,
        ET.ParseError,
        http.client.HTTPException,
    )
    provider_failures: list[tuple[str, Exception]] = []

    def _record_provider_failure(label: str, exc: Exception) -> None:
        if isinstance(exc, OperationCancelled):
            raise exc
        cancel.check()
        provider_failures.append((label, exc))
        if progress is not None:
            progress(f"Warning: {label} lookup failed: {exc}")

    if provider_key in ("cd_toc", "cd_all") and isinstance(toc, dict) and toc.get("tracks"):
        tracks = list(toc.get("tracks") or [])
        leadout_lba = int(toc.get("leadout_lba") or 0)
        ctdb_toc = str(toc.get("ctdb_toc") or "").strip() or ":".join(
            str(max(0, x)) for x in ([int(tr.get("start_lba", 0)) for tr in tracks] + [leadout_lba])
        )
        lba_info = (leadout_lba + 150, [int(tr.get("start_lba", 0)) + 150 for tr in tracks])
        cd_calls = []
        mb_fn = getattr(core, "_musicbrainz_cd_lookup_direct", None)
        if callable(mb_fn):
            cd_calls.append(("MusicBrainz DiscID", lambda: mb_fn(tracks, leadout_lba)))
        ctdb_fn = getattr(core, "_ctdb_cd_metadata_lookup", None) or getattr(core, "_ctdb_xml_metadata_fallback", None)
        if callable(ctdb_fn) and ctdb_toc:
            cd_calls.append(("CUETools DB", lambda: ctdb_fn(ctdb_toc)))
        gnudb_fn = getattr(core, "_gnudb_cd_lookup", None) or getattr(core, "_gnudb_cddb_metadata_fallback", None)
        if callable(gnudb_fn):
            cd_calls.append(("GnuDB", lambda: gnudb_fn(lba_info)))
        found_cd = False
        for label, fn in cd_calls:
            cancel.check()
            if progress is not None:
                progress(f"Searching {label} for CD TOC...")
            try:
                res = fn()
                if isinstance(res, dict) and (
                    res.get("album") or res.get("artist") or any(isinstance(t, dict) and t.get("title") for t in (res.get("tracks") or []))
                ):
                    item = dict(res)
                    item.setdefault("source", label)
                    raw_items.append(item)
                    found_cd = True
            except OperationCancelled:
                raise
            except expected_provider_errors as exc:
                _record_provider_failure(label, exc)
        if not found_cd and not provider_failures:
            full_fn = getattr(core, "fetch_cd_metadata_and_art_full", None)
            if callable(full_fn):
                cancel.check()
                try:
                    res = full_fn(tracks, leadout_lba)
                    if isinstance(res, dict):
                        raw_items.append(dict(res))
                except OperationCancelled:
                    raise
                except expected_provider_errors as exc:
                    _record_provider_failure("CD metadata fallback", exc)

    if provider_key in ("itunes", "cd_all") and text_query:
        cancel.check()
        if progress is not None:
            progress(f"Searching iTunes ({entity}) for '{text_query}'...")
        if provider_key == "cd_all":
            try:
                hits = core.search_itunes_online(text_query, limit=12, entity=entity)
                cancel.check()
                for hit in hits or []:
                    if isinstance(hit, dict):
                        raw_items.append(dict(hit))
            except OperationCancelled:
                raise
            except expected_provider_errors as exc:
                _record_provider_failure("iTunes", exc)
        else:
            hits = core.search_itunes_online(text_query, limit=12, entity=entity)
            cancel.check()
            for hit in hits or []:
                if isinstance(hit, dict):
                    raw_items.append(dict(hit))

    if provider_key == "musicbrainz" and text_query:
        cancel.check()
        if progress is not None:
            progress(f"Searching MusicBrainz for '{text_query}'...")
        hits = core.search_musicbrainz_online(text_query, limit=10)
        cancel.check()
        for hit in hits or []:
            if isinstance(hit, dict):
                raw_items.append(dict(hit))

    if provider_key in ("cd_toc", "cd_all") and not raw_items and provider_failures:
        details = "; ".join(f"{lbl}: {err}" for lbl, err in provider_failures)
        raise RuntimeError(f"CD metadata search failed ({details})") from provider_failures[0][1]
    if raw_items and provider_failures and progress is not None:
        details = "; ".join(f"{lbl}: {err}" for lbl, err in provider_failures)
        progress(f"Warning: partial online metadata provider failure ({details})")

    normalized_results: list[dict] = []
    seen = set()
    for item in raw_items:
        source_name = str(item.get("source") or "Online").strip()
        artist = str(item.get("artist") or "").strip()
        album = str(item.get("album") or "").strip()
        title = str(item.get("title") or "").strip()
        if mode_key in ("batch", "album", "cd") and not album and title:
            album = title
        year = str(item.get("year") or "").strip()
        art_urls = [str(u).strip() for u in (item.get("art_urls") or []) if str(u).strip()]
        art_bytes = item.get("art_bytes") or b""
        if not isinstance(art_bytes, (bytes, bytearray)):
            art_bytes = b""
        tracks_out = []
        for tr in (item.get("tracks") or []):
            if isinstance(tr, dict):
                tracks_out.append({"title": str(tr.get("title") or "").strip(), "artist": str(tr.get("artist") or artist).strip()})
        if not any((artist, album, title, tracks_out)):
            continue
        dedup_key = (
            source_name.casefold(),
            artist.casefold(),
            title.casefold() if mode_key in ("single", "track") else "",
            album.casefold(),
            year,
            tuple(t["title"].casefold() for t in tracks_out),
        )
        if dedup_key in seen:
            continue
        seen.add(dedup_key)
        normalized_results.append({
            "source": source_name,
            "title": title,
            "artist": artist,
            "album": album,
            "year": year,
            "art_urls": art_urls,
            "art_bytes": bytes(art_bytes),
            "tracks": tracks_out,
        })
    cancel.check()
    return normalized_results


def fetch_manual_result_artwork(
    candidate: dict,
    cancellation: Cancellation | None = None,
    progress=None,
) -> bytes:
    """Download (or validate preloaded) cover artwork for an explicitly selected search result."""
    cancel = cancellation if cancellation is not None else Cancellation()
    cancel.check()
    if not isinstance(candidate, dict):
        raise ValueError("Select a search result first.")
    preloaded = candidate.get("art_bytes") or b""
    if preloaded:
        if not isinstance(preloaded, (bytes, bytearray)):
            raise RuntimeError("Downloaded cover artwork is invalid or unsupported.")
        try:
            _validate_cd_artwork_bytes(bytes(preloaded))
        except (OSError, ValueError) as exc:
            raise RuntimeError("Downloaded cover artwork is invalid or unsupported.") from exc
        return bytes(preloaded)
    art_urls = [str(u).strip() for u in (candidate.get("art_urls") or []) if str(u).strip()]
    if not art_urls:
        return b""
    if progress is not None:
        progress("Downloading and verifying selected cover artwork...")
    blob = classic_core().fetch_first_available_art(art_urls)
    cancel.check()
    if not blob:
        return b""
    try:
        _validate_cd_artwork_bytes(bytes(blob))
    except (OSError, ValueError) as exc:
        raise RuntimeError("Downloaded cover artwork is invalid or unsupported.") from exc
    return bytes(blob)


def _cd_track_tags(toc, track, selected_tracks, metadata) -> dict[str, str]:
    number = int(track["track"])
    disc_tracks = toc.get("tracks") or []
    total_tracks = len(disc_tracks)
    fallback_title = str(track.get("title") or "").strip() or f"Track {number:02d}"
    tags = {
        "title": fallback_title,
        "tracknumber": f"{number:02d}/{total_tracks:02d}" if total_tracks > 0 else f"{number:02d}",
    }
    if not isinstance(metadata, dict) or not metadata:
        return tags
    meta_tracks = metadata.get("tracks") if isinstance(metadata.get("tracks"), list) else []
    title_by_num = {}
    if meta_tracks:
        ref_tracks = disc_tracks if total_tracks > 0 else list(selected_tracks or [])
        if len(meta_tracks) == len(ref_tracks):
            for ref_track, meta_item in zip(ref_tracks, meta_tracks):
                if isinstance(meta_item, dict):
                    cand = str(meta_item.get("title") or "").strip()
                    if cand:
                        title_by_num[int(ref_track["track"])] = cand
        elif metadata.get("manual_override"):
            for idx, meta_item in enumerate(meta_tracks):
                if not isinstance(meta_item, dict):
                    continue
                cand = str(meta_item.get("title") or "").strip()
                if not cand:
                    continue
                explicit_num = meta_item.get("track")
                if explicit_num is not None:
                    title_by_num[int(explicit_num)] = cand
                elif idx < len(ref_tracks):
                    title_by_num[int(ref_tracks[idx]["track"])] = cand
        else:
            return tags
    if number in title_by_num:
        tags["title"] = title_by_num[number]
    for key in ("artist", "album", "year"):
        val = str(metadata.get(key) or "").strip()
        if val:
            tags[key] = val
    return tags


def _verify_staged_7zlaf_matches_wav(
    core,
    wav_path: Path,
    z7_path: Path,
    expected_sectors: int,
    expected_tags: dict[str, str],
    expected_artwork: bytes,
    cancellation: Cancellation,
) -> None:
    cancellation.check()
    wav_params, wav_sha256 = _wav_audio_identity(wav_path, cancellation)
    if wav_params.nframes != int(expected_sectors) * 588:
        raise RuntimeError(f"{z7_path.name}: staged WAV frame count changed before verification; output was not published.")
    _fields, header_tags, header_art, _payload = _v5_parts(z7_path.read_bytes())
    cancellation.check()
    core._DECODE_TLS.cancel_flag = cancellation.flag
    try:
        dec_meta, dec_pcm = core.decode_7zlaf(str(z7_path))
    finally:
        core._DECODE_TLS.cancel_flag = None
    cancellation.check()
    expected_pcm_bytes = wav_params.nframes * wav_params.nchannels * wav_params.sampwidth
    if (
        int(dec_meta.get("channels") or 0) != wav_params.nchannels
        or int(dec_meta.get("sample_width") or 0) != wav_params.sampwidth
        or int(dec_meta.get("sample_rate") or 0) != wav_params.framerate
        or len(dec_pcm) != expected_pcm_bytes
    ):
        raise RuntimeError(f"{z7_path.name}: decoded .7ZLAF PCM format/length mismatch; output was not published.")
    if hashlib.sha256(dec_pcm).digest() != wav_sha256:
        raise RuntimeError(f"{z7_path.name}: decoded .7ZLAF PCM SHA-256 mismatch against staged WAV; output was not published.")
    decoded_tags = dec_meta.get("tags") or {}
    for key, val in (expected_tags or {}).items():
        if str(header_tags.get(key) or "") != str(val) or str(decoded_tags.get(key) or "") != str(val):
            raise RuntimeError(f"{z7_path.name}: .7ZLAF metadata verification failed for {key!r}; output was not published.")
    decoded_art = dec_meta.get("art_bytes") or b""
    if expected_artwork:
        if not header_art or not decoded_art:
            raise RuntimeError(f"{z7_path.name}: .7ZLAF artwork missing after encode; output was not published.")
        with PIL.Image.open(io.BytesIO(expected_artwork)) as src_img, PIL.Image.open(io.BytesIO(decoded_art)) as dec_img:
            before_rgba = src_img.convert("RGBA")
            after_rgba = dec_img.convert("RGBA")
            if before_rgba.size != after_rgba.size or before_rgba.tobytes() != after_rgba.tobytes():
                raise RuntimeError(f"{z7_path.name}: .7ZLAF artwork pixels changed during encode; output was not published.")
    elif header_art or decoded_art:
        raise RuntimeError(f"{z7_path.name}: unexpected artwork present in .7ZLAF output; output was not published.")


def rip_tracks(
    toc,
    tracks,
    destination,
    cancellation,
    progress,
    save_log=False,
    use_c2=False,
    artwork=None,
    use_ctdb=False,
    read_offset=0,
    output_format=DEFAULT_CD_RIP_FORMAT,
    profile="Fast",
    encoder_backend=DEFAULT_ENCODER_BACKEND,
    metadata=None,
    read_mode=DEFAULT_CD_READ_MODE,
):
    claim = claim_optical_drive(toc["device"], "CD rip")
    try:
        return _rip_tracks_claimed(
            toc, tracks, destination, cancellation, progress,
            save_log=save_log, use_c2=use_c2, artwork=artwork,
            use_ctdb=use_ctdb, read_offset=read_offset,
            output_format=output_format, profile=profile,
            encoder_backend=encoder_backend, metadata=metadata,
            read_mode=read_mode,
        )
    finally:
        release_optical_drive(claim)


def _rip_tracks_claimed(
    toc,
    tracks,
    destination,
    cancellation,
    progress,
    save_log=False,
    use_c2=False,
    artwork=None,
    use_ctdb=False,
    read_offset=0,
    output_format=DEFAULT_CD_RIP_FORMAT,
    profile="Fast",
    encoder_backend=DEFAULT_ENCODER_BACKEND,
    metadata=None,
    read_mode=DEFAULT_CD_READ_MODE,
):
    core = classic_core()
    if not tracks:
        raise ValueError("Select at least one audio track.")
    fmt = normalize_cd_rip_format(output_format)
    norm_read_mode = normalize_cd_read_mode(read_mode)
    is_fast_read = norm_read_mode == CD_READ_MODE_FAST
    ec_mode = "Burst" if is_fast_read else "Secure"
    is_7zlaf = fmt == CD_RIP_FORMAT_7ZLAF
    if is_7zlaf:
        backend = normalize_encoder_backend(encoder_backend)
        resolved_profile, profile_short = _resolve_v5_profile(core, profile)
        try:
            backend_label = get_encoder_backend_spec(backend).short_label
        except (KeyError, ValueError):
            backend_label = backend
    else:
        backend = DEFAULT_ENCODER_BACKEND
        resolved_profile, profile_short = "", ""
        backend_label = ""
    read_offset = int(read_offset)
    if read_offset < -4096 or read_offset > 4096:
        raise ValueError("Drive read offset must be between -4096 and +4096 samples.")
    cancellation.check()
    if is_fast_read:
        progress("Fast/burst 1-pass CD read mode active: CD read is not verified by multi-pass re-reading.")
    if use_ctdb:
        all_disc_tracks = toc.get("tracks") or []
        selected_numbers = [int(t["track"]) for t in tracks]
        disc_numbers = [int(t["track"]) for t in all_disc_tracks]
        if not disc_numbers or selected_numbers != disc_numbers:
            raise ValueError(
                "CTDB verification and repair require all audio tracks on the disc to be selected "
                "(or disable CTDB verify and RS repair in Settings > CD ripper for partial rips)."
            )
        ctdb_toc = str(toc.get("ctdb_toc") or "").strip()
        if not ctdb_toc:
            raise ValueError(
                "Disc TOC is missing CTDB layout offsets; rescan the audio CD or disable CTDB verification."
            )
    else:
        ctdb_toc = ""
    c2_cfg = None
    if use_c2:
        if not (sys.platform.startswith("linux") or sys.platform == "win32"):
            raise RuntimeError("C2 pointer reads are only supported on Windows (SCSI pass-through) and Linux (SG_IO).")
        c2_cfg = core.probe_drive_c2_support(toc["device"], test_lba=int(tracks[0]["start_lba"]))
        cancellation.check()
        if not c2_cfg.get("supported"):
            raise RuntimeError(
                _format_c2_unavailable_error("C2 pointer reads unavailable", c2_cfg.get("detail", "drive rejected the probe"))
            )
        progress(f"C2 pointer reads enabled: {c2_cfg['detail']}")
    destination = Path(destination).absolute()
    destination.mkdir(parents=True, exist_ok=True)
    log_path = destination / "rip_log.txt"
    if save_log and log_path.exists():
        raise FileExistsError(f"Rip log already exists: {log_path}. Choose another output folder.")
    completed = []
    has_live_metadata = bool(isinstance(metadata, dict) and metadata and toc.get("tracks"))

    def check_artwork_disc():
        if (artwork or has_live_metadata) and (
            disc_presence(toc["device"]) != "ready"
            or disc_signature(core.read_cd_toc(toc["device"])) != disc_signature(toc)
        ):
            raise RuntimeError(
                "The disc changed since artwork lookup; the current track was not published. Scan and look it up again."
            )

    def rip_single_track_wav(track_info, wav_dest: Path):
        try:
            return core.rip_cd_track_to_wav(
                toc["device"],
                track_info,
                str(wav_dest),
                "Auto",
                ec_mode,
                cancellation.event,
                leadout_lba=toc["leadout_lba"],
                c2_cfg=c2_cfg,
                read_offset=read_offset,
                progress_cb=lambda *messages: progress(" ".join(map(str, messages))),
            )
        except (OSError, RuntimeError) as exc:
            cancellation.check()
            if c2_cfg and "Settings > CD ripper" not in str(exc):
                raise type(exc)(f"{exc}. {_c2_action_hint(str(exc))}") from exc
            raise

    def stats_have_read_errors(stats: dict) -> bool:
        return bool(
            stats.get("concealed_sectors", 0)
            or stats.get("c2_unresolved", 0)
            or stats.get("bad_lbas")
            or (is_fast_read and (stats.get("read_errs", 0) or stats.get("c2_flagged", 0)))
        )

    if not use_ctdb:
        if is_fast_read:
            mode_desc = (
                f"Fast/burst 1-pass .7ZLAF v5 rip ({profile_short}, {backend_label}); "
                "CD read not verified (.7ZLAF PCM verified against staged rip); CTDB verification not performed."
                if is_7zlaf
                else "Fast/burst 1-pass WAV rip; CD read not verified; CTDB verification not performed."
            )
        else:
            mode_desc = (
                f"Secure .7ZLAF v5 rip ({profile_short}, {backend_label}); CTDB verification not performed."
                if is_7zlaf
                else "Secure WAV rip; CTDB verification not performed."
            )
        log_lines = [
            "7ZLAF Studio CD rip log",
            f"Device: {toc['device']}",
            f"Mode: {mode_desc}",
            f"Read offset: {read_offset:+d} samples",
            f"C2: {c2_cfg['detail'] if c2_cfg else 'disabled'}",
        ]
        for track in tracks:
            cancellation.check()
            check_artwork_disc()
            number = int(track["track"])
            track_tags = _cd_track_tags(toc, track, tracks, metadata)
            output = destination / cd_rip_output_filename(number, fmt, title=track_tags.get("title"))
            if output.exists():
                raise FileExistsError(f"Output already exists: {output}. Completed tracks are retained.")
            with tempfile.TemporaryDirectory(prefix=".7zlaf-rip-", dir=destination) as stage:
                temporary = Path(stage) / "track.wav"
                stats = rip_single_track_wav(track, temporary)
                cancellation.check()
                with wave.open(str(temporary), "rb") as audio:
                    if audio.getnframes() != int(track["sectors"]) * 588:
                        raise RuntimeError(f"Track {number}: incomplete CD audio; output was not published.")
                if stats_have_read_errors(stats):
                    c2_note = (
                        f" {_c2_action_hint('c2_unresolved')}"
                        if c2_cfg and (stats.get("c2_unresolved", 0) or stats.get("c2_flagged", 0))
                        else ""
                    )
                    raise RuntimeError(f"Track {number}: unresolved read errors; output was not published.{c2_note}")
                check_artwork_disc()
                if is_7zlaf:
                    art_bytes = bytes(artwork) if artwork else b""
                    if art_bytes:
                        _validate_cd_artwork_bytes(art_bytes)
                    staged_7zlaf = Path(stage) / output.name
                    progress(f"Encoding track {number:02d} to .7ZLAF ({profile_short}, {backend_label})...")
                    convert_track(
                        temporary,
                        staged_7zlaf,
                        resolved_profile,
                        cancellation,
                        progress,
                        tags=track_tags,
                        embed_art=bool(art_bytes),
                        online_missing=False,
                        encoder_backend=backend,
                        artwork_bytes=art_bytes,
                    )
                    progress(f"Verifying exact PCM and metadata for {output.name}...")
                    _verify_staged_7zlaf_matches_wav(
                        core,
                        temporary,
                        staged_7zlaf,
                        int(track["sectors"]),
                        track_tags,
                        art_bytes,
                        cancellation,
                    )
                    check_artwork_disc()
                    cancellation.check()
                    _publish(staged_7zlaf, output)
                else:
                    wav_tags = track_tags if _has_nondefault_wav_tags(number, track_tags) else None
                    if artwork or wav_tags:
                        progress(f"Embedding and verifying metadata/artwork for track {number}...")
                        _embed_wav_metadata(temporary, cancellation, tags=wav_tags, artwork=artwork)
                    cancellation.check()
                    _publish(temporary, output)
            completed.append(str(output))
            crc = stats.get("crc32", "not supplied")
            log_lines.append(
                f"Track {number:02d}: {output.name}; sectors {track['sectors']}; CRC32 {crc}; "
                f"engine {stats.get('engine', 'not supplied')}; retries {stats.get('retries', 'not supplied')}"
            )
            progress(f"Saved {output}; CRC32 {crc}")
        if save_log:
            cancellation.check()
            with tempfile.TemporaryDirectory(prefix=".7zlaf-rip-log-", dir=destination) as stage:
                temporary = Path(stage) / "rip_log.txt"
                temporary.write_text("\n".join(log_lines) + "\n", encoding="utf-8")
                _publish(temporary, log_path)
            progress(f"Saved rip log: {log_path}")
        if is_fast_read:
            if is_7zlaf:
                return (
                    f"Ripped {len(completed)} tracks to .7ZLAF ({profile_short}, {backend_label}; "
                    "Fast/burst 1-pass — CD read not verified). CTDB verification was not performed."
                )
            return f"Ripped {len(completed)} tracks to WAV (Fast/burst 1-pass — CD read not verified). CTDB verification was not performed."
        if is_7zlaf:
            return f"Ripped {len(completed)} tracks to .7ZLAF ({profile_short}, {backend_label}). CTDB verification was not performed."
        return f"Ripped {len(completed)} tracks to WAV. CTDB verification was not performed."

    # Whole-disc CTDB staging, verification, and optional GF(2^16) RS repair
    planned_outputs = []
    for track in tracks:
        number = int(track["track"])
        track_tags = _cd_track_tags(toc, track, tracks, metadata)
        output = destination / cd_rip_output_filename(number, fmt, title=track_tags.get("title"))
        if output.exists():
            raise FileExistsError(f"Output already exists: {output}. Choose another output folder.")
        planned_outputs.append((track, number, output))

    with tempfile.TemporaryDirectory(prefix=".7zlaf-ctdb-stage-", dir=destination) as stage_root:
        raw_dir = Path(stage_root) / "raw"
        repaired_dir = Path(stage_root) / "repaired"
        raw_dir.mkdir(parents=True, exist_ok=True)
        repaired_dir.mkdir(parents=True, exist_ok=True)

        staged_wavs = []
        repaired_wavs = []
        track_stats = []
        all_bad_lbas = []
        has_read_errors = False

        for track, number, _output in planned_outputs:
            cancellation.check()
            check_artwork_disc()
            raw_wav = raw_dir / f"Track {number:02d}.wav"
            rep_wav = repaired_dir / f"Track {number:02d}.wav"
            stats = rip_single_track_wav(track, raw_wav)
            cancellation.check()
            with wave.open(str(raw_wav), "rb") as audio:
                if audio.getnframes() != int(track["sectors"]) * 588:
                    raise RuntimeError(f"Track {number}: incomplete CD audio; staged disc was not published.")
            bad_lbas = [int(x) for x in (stats.get("bad_lbas") or [])]
            all_bad_lbas.extend(bad_lbas)
            if stats_have_read_errors(stats):
                has_read_errors = True
            staged_wavs.append(raw_wav)
            repaired_wavs.append(rep_wav)
            track_stats.append(stats)

        cancellation.check()
        progress("Querying CUETools Database (db.cuetools.net) for whole-disc verification...")
        try:
            ctdb_data = core.query_ctdb(ctdb_toc, fuzzy=True)
            cancellation.check()
            ver = core.ctdb_verify_disc(
                [str(p) for p in staged_wavs],
                ctdb_data,
                cancel_event=cancellation.event,
            )
        except RuntimeError:
            cancellation.check()
            raise
        cancellation.check()
        detected_offset = int(ver.get("offset") or 0)
        ctdb_summary = str(ver.get("status") or "CTDB unverified")
        publish_sources = None
        repair_detail = ""

        if ver.get("verified"):
            if has_read_errors:
                raise RuntimeError(
                    "Track read errors occurred in the outer lead-in/lead-out trim outside CTDB CRC coverage; "
                    "staged disc was not published."
                )
            publish_sources = staged_wavs
        elif ver.get("entry") and ver["entry"].get("has_parity"):
            progress(f"{ctdb_summary} ? Attempting CTDB GF(2^16) Reed-Solomon repair...")
            try:
                rep = core.ctdb_repair_disc(
                    [str(p) for p in staged_wavs],
                    ver,
                    all_bad_lbas,
                    progress_cb=progress,
                    track_start_lbas=[int(t["start_lba"]) for t, _, _ in planned_outputs],
                    read_offset=read_offset,
                    output_wav_paths=[str(p) for p in repaired_wavs],
                    cancel_event=cancellation.event,
                )
            except RuntimeError:
                cancellation.check()
                raise
            cancellation.check()
            repair_detail = str(rep.get("message") or "")
            if not rep.get("repaired"):
                raise RuntimeError(
                    f"CTDB repair could not independently verify exact recovery ({repair_detail or ctdb_summary}); "
                    "staged disc was not published."
                )
            try:
                post_ver = core.ctdb_verify_disc(
                    [str(p) for p in repaired_wavs],
                    {"entries": [ver["entry"]], "total_confidence": ctdb_data.get("total_confidence", 0)},
                    max_scan_offset=max(1200, abs(detected_offset) + 16),
                    cancel_event=cancellation.event,
                )
            except RuntimeError:
                cancellation.check()
                raise
            cancellation.check()
            if not post_ver.get("verified") or post_ver.get("mismatched_tracks"):
                raise RuntimeError(
                    "Post-repair independent CTDB verification failed; staged disc was not published."
                )
            for (track, number, _output), rep_wav in zip(planned_outputs, repaired_wavs):
                with wave.open(str(rep_wav), "rb") as audio:
                    if audio.getnframes() != int(track["sectors"]) * 588:
                        raise RuntimeError(f"Track {number}: repaired WAV frame count mismatch; disc was not published.")
            detected_offset = int(post_ver.get("offset") or detected_offset)
            ctdb_summary = f"CTDB Repaired & Verified ({rep.get('fixed_samples', 0)} samples recovered; {post_ver['status']})"
            publish_sources = repaired_wavs
        else:
            reason = "unresolved CD read errors and no usable CTDB parity" if has_read_errors else ctdb_summary
            raise RuntimeError(
                f"CTDB verification did not pass ({reason}); staged disc was not published. "
                "Disable 'CTDB verify and RS repair' in Settings > CD ripper to save unverified rips."
            )

        check_artwork_disc()
        if is_7zlaf:
            art_bytes = bytes(artwork) if artwork else b""
            if art_bytes:
                _validate_cd_artwork_bytes(art_bytes)
            encoded_dir = Path(stage_root) / "encoded"
            encoded_dir.mkdir(parents=True, exist_ok=True)
            final_sources = []
            for (track, number, output), wav_src in zip(planned_outputs, publish_sources):
                cancellation.check()
                track_tags = _cd_track_tags(toc, track, tracks, metadata)
                staged_7zlaf = encoded_dir / output.name
                progress(f"Encoding verified track {number:02d} to .7ZLAF ({profile_short}, {backend_label})...")
                convert_track(
                    wav_src,
                    staged_7zlaf,
                    resolved_profile,
                    cancellation,
                    progress,
                    tags=track_tags,
                    embed_art=bool(art_bytes),
                    online_missing=False,
                    encoder_backend=backend,
                    artwork_bytes=art_bytes,
                )
                progress(f"Verifying exact PCM and metadata for {output.name}...")
                _verify_staged_7zlaf_matches_wav(
                    core,
                    wav_src,
                    staged_7zlaf,
                    int(track["sectors"]),
                    track_tags,
                    art_bytes,
                    cancellation,
                )
                final_sources.append(staged_7zlaf)
            check_artwork_disc()
            publish_files = final_sources
            read_prefix = "Fast/burst 1-pass" if is_fast_read else "Secure"
            mode_line = f"Mode: {read_prefix} whole-disc .7ZLAF v5 rip ({profile_short}, {backend_label}); {ctdb_summary}"
        else:
            embedded_any = False
            for (track, number, _output), wav_src in zip(planned_outputs, publish_sources):
                cancellation.check()
                track_tags = _cd_track_tags(toc, track, tracks, metadata)
                wav_tags = track_tags if _has_nondefault_wav_tags(number, track_tags) else None
                if artwork or wav_tags:
                    progress(f"Embedding and verifying metadata/artwork for track {number}...")
                    _embed_wav_metadata(wav_src, cancellation, tags=wav_tags, artwork=artwork)
                    embedded_any = True
            if embedded_any:
                check_artwork_disc()
            publish_files = publish_sources
            read_prefix = "Fast/burst 1-pass" if is_fast_read else "Secure"
            mode_line = f"Mode: {read_prefix} whole-disc WAV rip; {ctdb_summary}"

        log_lines = [
            "7ZLAF Studio CD rip log",
            f"Device: {toc['device']}",
            mode_line,
            f"Configured read offset: {read_offset:+d} samples",
            f"Detected CTDB offset relative to rip: {detected_offset:+d} samples",
            f"C2: {c2_cfg['detail'] if c2_cfg else 'disabled'}",
        ]
        if repair_detail:
            log_lines.append(f"CTDB repair detail: {repair_detail}")

        published_paths = []
        try:
            for (track, number, output), stage_src, stats in zip(planned_outputs, publish_files, track_stats):
                cancellation.check()
                _publish(stage_src, output)
                published_paths.append(output)
                completed.append(str(output))
                crc = stats.get("crc32", "not supplied")
                log_lines.append(
                    f"Track {number:02d}: {output.name}; sectors {track['sectors']}; raw CRC32 {crc}; "
                    f"engine {stats.get('engine', 'not supplied')}; retries {stats.get('retries', 'not supplied')}; "
                    f"bad_lbas {len(stats.get('bad_lbas') or [])}"
                )
            if save_log:
                log_stage = Path(stage_root) / "rip_log.txt"
                log_stage.write_text("\n".join(log_lines) + "\n", encoding="utf-8")
                _publish(log_stage, log_path)
                published_paths.append(log_path)
        except BaseException:
            for created in published_paths:
                created.unlink(missing_ok=True)
            raise

    offset_note = f" (detected drive offset {detected_offset:+d} samples)" if detected_offset != 0 and read_offset == 0 else ""
    if is_fast_read:
        if is_7zlaf:
            return f"Ripped {len(completed)} tracks to .7ZLAF ({profile_short}, {backend_label}; Fast/burst 1-pass) — {ctdb_summary}{offset_note}."
        return f"Ripped {len(completed)} tracks to WAV (Fast/burst 1-pass) — {ctdb_summary}{offset_note}."
    if is_7zlaf:
        return f"Ripped {len(completed)} tracks to .7ZLAF ({profile_short}, {backend_label}) — {ctdb_summary}{offset_note}."
    return f"Ripped {len(completed)} tracks to WAV — {ctdb_summary}{offset_note}."



class DirectCdPcmSource:
    """Non-concealing, bounded-memory Red Book CD sector reader for AudioEngine."""

    FRAMES_PER_SECTOR = 588
    BYTES_PER_SECTOR = 2352
    CHUNK_SECTORS = 16
    MAX_AHEAD_SECTORS = 300
    KEEP_BEHIND_SECTORS = 16

    def __init__(self, device: str, start_lba: int, sectors: int, *, use_c2: bool = False, c2_cfg=None, claim=None, reader=None):
        import numpy as np

        self._np = np
        self.device = str(device)
        self.start_lba = int(start_lba)
        self.total_sectors = int(sectors)
        self.total_frames = self.total_sectors * self.FRAMES_PER_SECTOR
        self.use_c2 = bool(use_c2)
        self._c2_cfg = c2_cfg
        self._claim = claim
        self._custom_reader = reader
        self._cond = threading.Condition()
        self._closed = False
        self._fatal_error = ""
        self._target_sector = 0
        self._next_fetch_sector = 0
        self._sector_pcm = {}
        self._handle = None
        self._thread = None

    def start(self):
        core = classic_core()
        if self._custom_reader is None:
            if sys.platform == "win32":
                self._handle = core._win_cd_open(self.device, write_access=self.use_c2)
            elif sys.platform.startswith("linux"):
                self._handle = os.open(self.device, os.O_RDONLY | os.O_NONBLOCK)
            else:
                raise RuntimeError("Direct CD playback is supported on Windows and Linux only.")
        self._thread = threading.Thread(target=self._prefetch_loop, name="DirectCDPrefetch", daemon=True)
        self._thread.start()
        # Prime the initial sectors synchronously so initial errors surface immediately before playback starts
        self.read_window(0, 2048, loop_track=False)

    def _close_handle(self):
        handle, self._handle = self._handle, None
        if handle is not None:
            try:
                if sys.platform == "win32":
                    classic_core()._win_cd_close(handle)
                else:
                    os.close(handle)
            except OSError:
                pass

    def close(self):
        with self._cond:
            if self._closed:
                return
            self._closed = True
            self._sector_pcm.clear()
            self._cond.notify_all()
        thread = self._thread
        if thread is not None and thread.is_alive() and thread is not threading.current_thread():
            thread.join(timeout=1.5)
        self._close_handle()
        claim, self._claim = self._claim, None
        release_optical_drive(claim)

    def notify_seek(self, frame_pos: int):
        rel_sector = max(0, min(self.total_sectors - 1, int(frame_pos) // self.FRAMES_PER_SECTOR)) if self.total_sectors > 0 else 0
        with self._cond:
            self._target_sector = rel_sector
            if rel_sector not in self._sector_pcm:
                self._next_fetch_sector = rel_sector
            self._evict_locked()
            self._cond.notify_all()

    def _evict_locked(self):
        low = max(0, self._target_sector - self.KEEP_BEHIND_SECTORS)
        high = min(self.total_sectors, self._target_sector + self.MAX_AHEAD_SECTORS + self.CHUNK_SECTORS)
        stale = [sec for sec in self._sector_pcm if sec < low or sec >= high]
        for sec in stale:
            self._sector_pcm.pop(sec, None)

    @staticmethod
    def _parse_c2_read_result(result, count: int) -> tuple[bool, bytes, list[int]]:
        if (
            isinstance(result, tuple)
            and len(result) == 3
            and isinstance(result[0], bool)
        ):
            return bool(result[0]), bytes(result[1] or b""), list(result[2] or ())
        if isinstance(result, list) and len(result) == count:
            chunks = []
            bad_offsets = []
            for idx, pair in enumerate(result):
                if not isinstance(pair, tuple) or len(pair) != 2:
                    return False, b"", [idx]
                audio_sec, c2_sec = pair
                if len(audio_sec) != 2352:
                    return False, b"", [idx]
                if len(c2_sec) != 294 or any(c2_sec):
                    bad_offsets.append(idx)
                chunks.append(bytes(audio_sec))
            raw = b"".join(chunks)
            return len(raw) == count * 2352, raw, bad_offsets
        return False, b"", list(range(count))

    def _read_raw_sectors_strict(self, abs_lba: int, count: int) -> bytes:
        if self._custom_reader is not None:
            raw = self._custom_reader(abs_lba, count)
            if not isinstance(raw, (bytes, bytearray)) or len(raw) != count * self.BYTES_PER_SECTOR:
                raise RuntimeError(f"Short or invalid CD sector transfer at LBA {abs_lba}; playback stopped without concealment.")
            return bytes(raw)

        core = classic_core()
        expected_bytes = count * self.BYTES_PER_SECTOR
        if self.use_c2:
            try:
                res = core._read_sectors_sgio_c2(self._handle, abs_lba, count, self._c2_cfg)
                ok, raw, bad_offsets = self._parse_c2_read_result(res, count)
                if ok and len(raw) == expected_bytes and not bad_offsets:
                    return bytes(raw)
            except OSError:
                pass
            out = bytearray()
            for off in range(count):
                sec_lba = abs_lba + off
                sec_ok = False
                last_err = ""
                for _attempt in range(2):
                    if self._closed:
                        return b""
                    try:
                        res1 = core._read_sectors_sgio_c2(self._handle, sec_lba, 1, self._c2_cfg)
                        ok1, raw1, bad1 = self._parse_c2_read_result(res1, 1)
                        if ok1 and len(raw1) == self.BYTES_PER_SECTOR and not bad1:
                            out.extend(raw1)
                            sec_ok = True
                            break
                        last_err = "C2 error pointer flagged" if bad1 else f"short transfer ({len(raw1)} bytes)"
                    except OSError as exc:
                        last_err = str(exc)
                if not sec_ok:
                    detail = f" ({last_err})" if last_err else ""
                    raise RuntimeError(
                        f"Unrecoverable CD C2/read error at LBA {sec_lba}{detail}; direct CD playback stopped without error concealment. "
                        f"{_c2_action_hint(last_err)}"
                    )
            return bytes(out)

        if sys.platform == "win32":
            try:
                raw = core._win_cd_read_raw(self._handle, abs_lba, count)
                if len(raw) == expected_bytes:
                    return bytes(raw)
            except OSError:
                pass
            out = bytearray()
            for off in range(count):
                sec_lba = abs_lba + off
                sec_raw = None
                last_err = None
                for _attempt in range(2):
                    if self._closed:
                        return b""
                    try:
                        cand = core._win_cd_read_raw(self._handle, sec_lba, 1)
                        if len(cand) == self.BYTES_PER_SECTOR:
                            sec_raw = cand
                            break
                        last_err = f"short transfer ({len(cand)} bytes)"
                    except OSError as exc:
                        last_err = str(exc)
                if sec_raw is None:
                    raise RuntimeError(
                        f"Unrecoverable CD read error at LBA {sec_lba} ({last_err}); direct CD playback stopped without zero-fill concealment."
                    )
                out.extend(sec_raw)
            return bytes(out)

        buf = bytearray(expected_bytes)
        try:
            if core._read_cd_sectors_sgio(self._handle, abs_lba, count, buf):
                return bytes(buf)
        except OSError:
            pass
        try:
            if core._read_cd_sectors_ioctl(self._handle, abs_lba, count, buf):
                return bytes(buf)
        except OSError:
            pass
        out = bytearray()
        for off in range(count):
            sec_lba = abs_lba + off
            one_buf = bytearray(self.BYTES_PER_SECTOR)
            sec_ok = False
            last_err = "SCSI/ioctl read rejected"
            for _attempt in range(2):
                if self._closed:
                    return b""
                try:
                    if core._read_cd_sectors_sgio(self._handle, sec_lba, 1, one_buf):
                        sec_ok = True
                        break
                except OSError as exc:
                    last_err = str(exc)
                try:
                    if core._read_cd_sectors_ioctl(self._handle, sec_lba, 1, one_buf):
                        sec_ok = True
                        break
                except OSError as exc:
                    last_err = str(exc)
            if not sec_ok:
                raise RuntimeError(
                    f"Unrecoverable CD read error at LBA {sec_lba} ({last_err}); direct CD playback stopped without error concealment."
                )
            out.extend(one_buf)
        return bytes(out)

    def _prefetch_loop(self):
        np = self._np
        try:
            while True:
                with self._cond:
                    if self._closed or self._fatal_error:
                        return
                    target = self._target_sector
                    limit = min(self.total_sectors, target + self.MAX_AHEAD_SECTORS)
                    fetch_sec = None
                    if self._next_fetch_sector < target or self._next_fetch_sector >= limit:
                        self._next_fetch_sector = target
                    scan = self._next_fetch_sector
                    while scan < limit:
                        if scan not in self._sector_pcm:
                            fetch_sec = scan
                            break
                        scan += 1
                    if fetch_sec is None:
                        scan2 = target
                        while scan2 < self._next_fetch_sector and scan2 < limit:
                            if scan2 not in self._sector_pcm:
                                fetch_sec = scan2
                                break
                            scan2 += 1
                    if fetch_sec is None:
                        self._cond.wait(timeout=0.05)
                        continue
                    count = 1
                    while count < self.CHUNK_SECTORS and (fetch_sec + count) < limit and (fetch_sec + count) not in self._sector_pcm:
                        count += 1

                raw = self._read_raw_sectors_strict(self.start_lba + fetch_sec, count)
                if not raw:
                    with self._cond:
                        if self._closed:
                            return
                        raise RuntimeError("Optical drive returned empty audio data.")
                pcm = np.frombuffer(raw, dtype="<i2").reshape(count, self.FRAMES_PER_SECTOR, 2).copy()
                with self._cond:
                    if self._closed:
                        return
                    for off in range(count):
                        self._sector_pcm[fetch_sec + off] = pcm[off]
                    self._next_fetch_sector = fetch_sec + count
                    self._evict_locked()
                    self._cond.notify_all()
        except Exception as exc:
            with self._cond:
                if not self._closed and not self._fatal_error:
                    self._fatal_error = str(exc) or type(exc).__name__
                self._cond.notify_all()

    def read_window(self, frame_pos: int, frame_count: int, loop_track: bool = False):
        np = self._np
        pos = int(frame_pos)
        want = max(1, int(frame_count))
        if pos >= self.total_frames:
            if loop_track and self.total_frames > 0:
                pos = 0
            else:
                return (pos, np.zeros((0, 2), dtype="<i2"), self.total_frames, True)

        chunks = []
        cur = pos
        remaining_want = want
        ended = False

        while remaining_want > 0:
            if cur >= self.total_frames:
                if loop_track and self.total_frames > 0:
                    cur = 0
                else:
                    ended = True
                    break
            rel_sec = cur // self.FRAMES_PER_SECTOR
            sec_off = cur % self.FRAMES_PER_SECTOR
            with self._cond:
                self._target_sector = rel_sec
                if rel_sec not in self._sector_pcm:
                    self._next_fetch_sector = rel_sec
                    self._cond.notify_all()
                import time as _time
                end_t = _time.monotonic() + 8.0
                while not self._closed and not self._fatal_error and rel_sec not in self._sector_pcm:
                    wait_s = end_t - _time.monotonic()
                    if wait_s <= 0:
                        raise RuntimeError(
                            f"Optical drive timed out reading LBA {self.start_lba + rel_sec}; direct CD playback stopped."
                        )
                    self._cond.wait(timeout=min(0.1, wait_s))
                if self._fatal_error:
                    raise RuntimeError(self._fatal_error)
                if self._closed:
                    return (pos, np.zeros((0, 2), dtype="<i2"), cur, False)
                sec_arr = self._sector_pcm[rel_sec]

            take = min(remaining_want, self.FRAMES_PER_SECTOR - sec_off, self.total_frames - cur)
            chunks.append(sec_arr[sec_off : sec_off + take])
            cur += take
            remaining_want -= take
            if cur >= self.total_frames:
                if loop_track and self.total_frames > 0:
                    cur = 0
                else:
                    ended = True
                    break

        out = np.concatenate(chunks, axis=0) if len(chunks) > 1 else (chunks[0].copy() if chunks else np.zeros((0, 2), dtype="<i2"))
        return (int(frame_pos), out, cur, ended)


def open_direct_cd_track(item, cancellation, progress, use_c2: bool = False, reader=None):
    """Validate disc identity, optional C2 support, and open a non-concealing DirectCdPcmSource."""
    core = classic_core()
    cancellation.check()
    claim = claim_optical_drive(item.device, "direct CD playback")
    source = None
    try:
        progress(f"Verifying audio CD in {item.device}...")
        if disc_presence(item.device) != "ready":
            raise RuntimeError(f"No ready audio CD in {item.device}.")
        live_toc = core.read_cd_toc(item.device)
        live_sig = disc_signature(live_toc)
        item_sig = item.disc_signature
        if (
            live_sig != item_sig
            and (normalize_optical_device(live_sig[0]), *live_sig[1:])
            != (normalize_optical_device(item_sig[0]), *item_sig[1:])
        ):
            raise RuntimeError("The audio CD changed since scanning; rescan the disc before playing.")
        cancellation.check()
        c2_cfg = None
        if use_c2:
            if not (sys.platform.startswith("linux") or sys.platform == "win32"):
                raise RuntimeError("C2 pointer reads are only supported on Windows (SCSI pass-through) and Linux (SG_IO).")
            c2_cfg = core.probe_drive_c2_support(item.device, test_lba=int(item.start_lba))
            cancellation.check()
            if not c2_cfg.get("supported"):
                raise RuntimeError(
                    _format_c2_unavailable_error("Direct CD C2 reads unavailable", c2_cfg.get("detail", "drive rejected the probe"))
                )
        progress(f"Buffering CD track {item.track_number:02d} from {item.device}...")
        source = DirectCdPcmSource(
            item.device,
            item.start_lba,
            item.sectors,
            use_c2=use_c2,
            c2_cfg=c2_cfg,
            claim=claim,
            reader=reader,
        )
        claim = None  # ownership transferred to DirectCdPcmSource
        source.start()
        cancellation.check()
        meta = {
            "sample_rate": 44100,
            "channels": 2,
            "sample_width": 2,
            "duration": float(item.sectors) / 75.0,
            "mode_label": "Audio CD (16-bit C2)" if use_c2 else "Audio CD (16-bit)",
            "tags": {
                "title": item.title or f"Track {item.track_number:02d}",
                "artist": item.artist,
                "album": item.album,
                "year": item.year,
            },
            "art_bytes": item.art_bytes,
        }
        return meta, source
    except BaseException:
        if source is not None:
            source.close()
        release_optical_drive(claim)
        raise
