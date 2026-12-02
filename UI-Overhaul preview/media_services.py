"""Qt workers around the platform-specific classic codecs and device services."""

import ctypes
import hashlib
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
    if device.get("index") is None:
        return ""
    return device.get("hw_id") or "shared:" + json.dumps([device.get("hostapi", ""), device["label"]], ensure_ascii=True)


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


def convert_track(source, destination, profile, cancellation, progress, tags=None, embed_art=True, online_missing=False, encoder_backend=DEFAULT_ENCODER_BACKEND):
    backend = normalize_encoder_backend(encoder_backend)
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
        if online_missing:
            metadata, artwork = _lookup_missing_metadata(core, source, metadata, artwork, embed_art, cancellation, progress)
        destination.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix=".7zlaf-", dir=destination.parent) as stage:
            output = Path(stage) / "encoded.7zlaf"

            def report(message):
                cancellation.check()
                progress(str(message))

            if backend == ENCODER_BACKEND_LOW_END:
                result = encode_audio_to_7zlaf_v5_low_end(
                    core,
                    str(source),
                    str(output),
                    profile,
                    tags=metadata,
                    art_bytes=artwork,
                    progress_cb=report,
                    cancel_check=cancellation.check,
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


def convert_folder(source, destination, profile, recursive, cancellation, progress, embed_art=True, tags=None, return_outputs=False, online_missing=False, encoder_backend=DEFAULT_ENCODER_BACKEND):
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
        completed.append(convert_track(path, output, profile, cancellation, progress, tags=tags, embed_art=embed_art, online_missing=online_missing, encoder_backend=backend))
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


def _embed_wav_artwork(path, artwork, cancellation):
    from mutagen.id3 import APIC
    from mutagen.wave import WAVE

    with PIL.Image.open(io.BytesIO(artwork)) as image:
        mime = PIL.Image.MIME.get(image.format)
        image.verify()
    if not mime:
        raise ValueError("The CD artwork image format is not supported.")
    before = _wav_audio_identity(path, cancellation)
    audio = WAVE(str(path))
    if audio.tags is None:
        audio.add_tags()
    audio.tags.delall("APIC")
    audio.tags.add(APIC(encoding=3, mime=mime, type=3, desc="Cover", data=artwork))
    audio.save()
    cancellation.check()
    if _wav_audio_identity(path, cancellation) != before:
        raise RuntimeError("WAV audio changed while embedding artwork; output was not published.")
    covers = WAVE(str(path)).tags.getall("APIC")
    if len(covers) != 1 or covers[0].data != artwork or covers[0].mime != mime:
        raise RuntimeError("WAV artwork verification failed; output was not published.")
    if classic_core()._extract_wav_tags_art(str(path))[1] != artwork:
        raise RuntimeError("WAV artwork cannot be read by the player; output was not published.")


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
):
    claim = claim_optical_drive(toc["device"], "CD rip")
    try:
        return _rip_tracks_claimed(
            toc, tracks, destination, cancellation, progress,
            save_log=save_log, use_c2=use_c2, artwork=artwork,
            use_ctdb=use_ctdb, read_offset=read_offset,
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
):
    core = classic_core()
    if not tracks:
        raise ValueError("Select at least one audio track.")
    read_offset = int(read_offset)
    if read_offset < -4096 or read_offset > 4096:
        raise ValueError("Drive read offset must be between -4096 and +4096 samples.")
    cancellation.check()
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
            raise RuntimeError(f"C2 pointer reads unavailable: {c2_cfg.get('detail', 'drive rejected the probe')}")
        progress(f"C2 pointer reads enabled: {c2_cfg['detail']}")
    destination = Path(destination).absolute()
    destination.mkdir(parents=True, exist_ok=True)
    log_path = destination / "rip_log.txt"
    if save_log and log_path.exists():
        raise FileExistsError(f"Rip log already exists: {log_path}. Choose another output folder.")
    completed = []

    def check_artwork_disc():
        if artwork and (
            disc_presence(toc["device"]) != "ready"
            or disc_signature(core.read_cd_toc(toc["device"])) != disc_signature(toc)
        ):
            raise RuntimeError(
                "The disc changed since artwork lookup; the current track was not published. Scan and look it up again."
            )

    if not use_ctdb:
        log_lines = [
            "7ZLAF Studio CD rip log",
            f"Device: {toc['device']}",
            "Mode: Secure WAV rip; CTDB verification not performed.",
            f"Read offset: {read_offset:+d} samples",
            f"C2: {c2_cfg['detail'] if c2_cfg else 'disabled'}",
        ]
        for track in tracks:
            cancellation.check()
            check_artwork_disc()
            number = int(track["track"])
            output = destination / f"Track {number:02d}.wav"
            if output.exists():
                raise FileExistsError(f"Output already exists: {output}. Completed tracks are retained.")
            with tempfile.TemporaryDirectory(prefix=".7zlaf-rip-", dir=destination) as stage:
                temporary = Path(stage) / "track.wav"
                stats = core.rip_cd_track_to_wav(
                    toc["device"],
                    track,
                    str(temporary),
                    "Auto",
                    "Secure",
                    cancellation.event,
                    leadout_lba=toc["leadout_lba"],
                    c2_cfg=c2_cfg,
                    read_offset=read_offset,
                    progress_cb=lambda *messages: progress(" ".join(map(str, messages))),
                )
                cancellation.check()
                with wave.open(str(temporary), "rb") as audio:
                    if audio.getnframes() != int(track["sectors"]) * 588:
                        raise RuntimeError(f"Track {number}: incomplete CD audio; output was not published.")
                if stats.get("concealed_sectors", 0) or stats.get("c2_unresolved", 0) or stats.get("bad_lbas"):
                    raise RuntimeError(f"Track {number}: unresolved read errors; output was not published.")
                check_artwork_disc()
                if artwork:
                    progress(f"Embedding and verifying artwork for track {number}...")
                    _embed_wav_artwork(temporary, artwork, cancellation)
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
        return f"Ripped {len(completed)} tracks to WAV. CTDB verification was not performed."

    # Whole-disc CTDB staging, verification, and optional GF(2^16) RS repair
    planned_outputs = []
    for track in tracks:
        number = int(track["track"])
        output = destination / f"Track {number:02d}.wav"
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
            stats = core.rip_cd_track_to_wav(
                toc["device"],
                track,
                str(raw_wav),
                "Auto",
                "Secure",
                cancellation.event,
                leadout_lba=toc["leadout_lba"],
                c2_cfg=c2_cfg,
                read_offset=read_offset,
                progress_cb=lambda *messages: progress(" ".join(map(str, messages))),
            )
            cancellation.check()
            with wave.open(str(raw_wav), "rb") as audio:
                if audio.getnframes() != int(track["sectors"]) * 588:
                    raise RuntimeError(f"Track {number}: incomplete CD audio; staged disc was not published.")
            bad_lbas = [int(x) for x in (stats.get("bad_lbas") or [])]
            all_bad_lbas.extend(bad_lbas)
            if stats.get("concealed_sectors", 0) or stats.get("c2_unresolved", 0) or bad_lbas:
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
        if artwork:
            for (_track, number, _output), wav_src in zip(planned_outputs, publish_sources):
                cancellation.check()
                progress(f"Embedding and verifying artwork for track {number}...")
                _embed_wav_artwork(wav_src, artwork, cancellation)
            check_artwork_disc()

        log_lines = [
            "7ZLAF Studio CD rip log",
            f"Device: {toc['device']}",
            f"Mode: Secure whole-disc WAV rip; {ctdb_summary}",
            f"Configured read offset: {read_offset:+d} samples",
            f"Detected CTDB offset relative to rip: {detected_offset:+d} samples",
            f"C2: {c2_cfg['detail'] if c2_cfg else 'disabled'}",
        ]
        if repair_detail:
            log_lines.append(f"CTDB repair detail: {repair_detail}")

        published_paths = []
        try:
            for (track, number, output), wav_src, stats in zip(planned_outputs, publish_sources, track_stats):
                cancellation.check()
                _publish(wav_src, output)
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
    return f"Ripped {len(completed)} tracks to WAV ? {ctdb_summary}{offset_note}."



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

    def _read_raw_sectors_strict(self, abs_lba: int, count: int) -> bytes:
        if self._custom_reader is not None:
            raw = self._custom_reader(abs_lba, count)
            if not isinstance(raw, (bytes, bytearray)) or len(raw) != count * self.BYTES_PER_SECTOR:
                raise RuntimeError(f"Short or invalid CD sector transfer at LBA {abs_lba}; playback stopped without concealment.")
            return bytes(raw)

        core = classic_core()
        expected_bytes = count * self.BYTES_PER_SECTOR
        if self.use_c2:
            ok, raw, bad_offsets = core._read_sectors_sgio_c2(self._handle, abs_lba, count, self._c2_cfg)
            if ok and len(raw) == expected_bytes and not bad_offsets:
                return bytes(raw)
            out = bytearray()
            for off in range(count):
                sec_lba = abs_lba + off
                sec_ok = False
                for _attempt in range(2):
                    if self._closed:
                        return b""
                    ok1, raw1, bad1 = core._read_sectors_sgio_c2(self._handle, sec_lba, 1, self._c2_cfg)
                    if ok1 and len(raw1) == self.BYTES_PER_SECTOR and not bad1:
                        out.extend(raw1)
                        sec_ok = True
                        break
                if not sec_ok:
                    raise RuntimeError(
                        f"Unrecoverable CD C2/read error at LBA {sec_lba}; direct CD playback stopped without error concealment."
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
        if disc_signature(live_toc) != item.disc_signature:
            raise RuntimeError("The audio CD changed since scanning; rescan the disc before playing.")
        cancellation.check()
        c2_cfg = None
        if use_c2:
            if not (sys.platform.startswith("linux") or sys.platform == "win32"):
                raise RuntimeError("C2 pointer reads are only supported on Windows (SCSI pass-through) and Linux (SG_IO).")
            c2_cfg = core.probe_drive_c2_support(item.device, test_lba=int(item.start_lba))
            cancellation.check()
            if not c2_cfg.get("supported"):
                raise RuntimeError(f"Direct CD C2 reads unavailable: {c2_cfg.get('detail', 'drive rejected the probe')}")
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
