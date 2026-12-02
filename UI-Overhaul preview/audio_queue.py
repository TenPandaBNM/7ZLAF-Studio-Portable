"""In-memory audio queue for the experimental Qt interface."""

from dataclasses import dataclass
import os
import re
from pathlib import Path


# These extensions match the classic player's AUDIO_EXTS.
AUDIO_EXTENSIONS = (
    ".7zlaf", ".wav", ".flac", ".mp3", ".m4a", ".aac", ".ogg",
    ".opus", ".aiff", ".aif", ".wv", ".ape", ".wma", ".caf",
)


def _natural_key(name):
    return [(1, int(part)) if part.isdigit() else (0, part.casefold())
            for part in re.split(r"(\d+)", name)]


@dataclass(frozen=True)
class CDTrackItem:
    """Queue entry representing a live Red Book audio CD track without pre-ripping."""

    device: str
    track_number: int
    start_lba: int
    sectors: int
    duration: float
    leadout_lba: int
    disc_signature: tuple
    title: str = ""
    artist: str = ""
    album: str = ""
    year: str = ""
    art_bytes: bytes = b""

    @property
    def is_cd_track(self) -> bool:
        return True

    @property
    def identity(self) -> tuple:
        sig_tracks = (
            self.disc_signature[1:]
            if isinstance(self.disc_signature, tuple) and len(self.disc_signature) >= 2
            else self.disc_signature
        )
        return ("cd", AudioQueue._norm_cd_device(self.device), sig_tracks, int(self.track_number))

    @property
    def stem(self) -> str:
        return self.title or f"CD Track {self.track_number:02d}"

    @property
    def name(self) -> str:
        label = self.title or f"Track {self.track_number:02d}"
        return f"CD {self.track_number:02d}: {label} ({self.device})"

    @property
    def suffix(self) -> str:
        return ".cdda"

    def __fspath__(self) -> str:
        return f"Track {self.track_number:02d}.cdda"

    def __str__(self) -> str:
        return f"cd://{self.device}/track-{self.track_number:02d}"


def _identity(item):
    if getattr(item, "is_cd_track", False):
        sig_tracks = (
            item.disc_signature[1:]
            if isinstance(item.disc_signature, tuple) and len(item.disc_signature) >= 2
            else item.disc_signature
        )
        return ("cd", AudioQueue._norm_cd_device(item.device), sig_tracks, int(item.track_number))
    return os.path.normcase(os.path.realpath(item))


class AudioQueue:
    def __init__(self):
        self._paths = []
        self._identities = set()

    @property
    def paths(self):
        return tuple(self._paths)

    def add_files(self, paths):
        candidates = [Path(path).absolute() for path in paths]
        for path in candidates:
            if not path.is_file():
                raise FileNotFoundError(f"Audio file not found: {path}")
            if path.suffix.lower() not in AUDIO_EXTENSIONS:
                raise ValueError(f"Unsupported audio file: {path}")
        added = 0
        for path in candidates:
            identity = _identity(path)
            if identity not in self._identities:
                self._paths.append(path)
                self._identities.add(identity)
                added += 1
        return added

    @staticmethod
    def _norm_cd_device(device) -> str:
        text = str(device or "").strip()
        stripped = text.rstrip("\\/")
        if len(stripped) == 2 and stripped[0].isalpha() and stripped[1] == ":":
            return f"{stripped[0].upper()}:"
        return text.upper() if os.name == "nt" else text

    def _build_cd_items(self, toc, tracks, metadata=None, artwork=b""):
        audio_tracks = [t for t in (tracks or []) if t.get("is_audio", True) and not t.get("is_data", False)]
        if not audio_tracks:
            return []
        device = str(toc["device"])
        leadout_lba = int(toc["leadout_lba"])
        sig = (
            device,
            leadout_lba,
            tuple((int(t["track"]), int(t["start_lba"]), int(t["sectors"])) for t in toc["tracks"]),
        )
        meta = metadata if isinstance(metadata, dict) else {}
        artist = str(meta.get("artist") or "")
        album = str(meta.get("album") or "")
        year = str(meta.get("year") or "")
        meta_tracks = meta.get("tracks") if isinstance(meta.get("tracks"), list) else []
        title_by_num = {}
        if len(meta_tracks) == len(toc["tracks"]):
            for disc_track, meta_item in zip(toc["tracks"], meta_tracks):
                if isinstance(meta_item, dict) and meta_item.get("title"):
                    title_by_num[int(disc_track["track"])] = str(meta_item["title"])
        art_data = bytes(artwork) if isinstance(artwork, (bytes, bytearray)) else b""
        created = []
        for track in audio_tracks:
            num = int(track["track"])
            sectors = int(track["sectors"])
            if sectors <= 0:
                raise ValueError(f"CD track {num} has no audio sectors.")
            item = CDTrackItem(
                device=device,
                track_number=num,
                start_lba=int(track["start_lba"]),
                sectors=sectors,
                duration=float(track.get("duration") or (sectors / 75.0)),
                leadout_lba=leadout_lba,
                disc_signature=sig,
                title=title_by_num.get(num) or str(track.get("title") or f"Track {num:02d}"),
                artist=artist,
                album=album,
                year=year,
                art_bytes=art_data,
            )
            created.append(item)
        return created

    def add_cd_tracks(self, toc, tracks, metadata=None, artwork=b""):
        created = self._build_cd_items(toc, tracks, metadata=metadata, artwork=artwork)
        if not created:
            raise ValueError("Select at least one CD audio track.")
        has_meta_update = bool(metadata) or bool(artwork)
        index_by_identity = {_identity(existing): idx for idx, existing in enumerate(self._paths)}
        added = 0
        resolved = []
        for item in created:
            identity = _identity(item)
            if identity not in self._identities:
                self._paths.append(item)
                self._identities.add(identity)
                index_by_identity[identity] = len(self._paths) - 1
                added += 1
                resolved.append(item)
            elif has_meta_update and identity in index_by_identity:
                idx = index_by_identity[identity]
                self._paths[idx] = item
                resolved.append(item)
            else:
                idx = index_by_identity.get(identity)
                resolved.append(self._paths[idx] if idx is not None else item)
        return added, resolved

    def sync_cd_disc_tracks(self, toc, tracks=None, metadata=None, artwork=b""):
        """Insert or update CDTrackItems for toc['device'] in-place while preserving all user file queue items."""
        device = str(toc["device"])
        norm_dev = self._norm_cd_device(device)
        source_tracks = toc.get("tracks", []) if tracks is None else tracks
        created = self._build_cd_items(toc, source_tracks, metadata=metadata, artwork=artwork)
        if not created:
            self.remove_cd_tracks(device)
            return 0, []

        prior_identities = {
            _identity(existing)
            for existing in self._paths
            if getattr(existing, "is_cd_track", False) and self._norm_cd_device(existing.device) == norm_dev
        }
        first_dev_idx = next(
            (
                idx
                for idx, existing in enumerate(self._paths)
                if getattr(existing, "is_cd_track", False) and self._norm_cd_device(existing.device) == norm_dev
            ),
            None,
        )
        without_dev = [
            existing
            for existing in self._paths
            if not (getattr(existing, "is_cd_track", False) and self._norm_cd_device(existing.device) == norm_dev)
        ]
        if first_dev_idx is None:
            new_paths = without_dev + created
        else:
            insert_at = sum(
                1
                for existing in self._paths[:first_dev_idx]
                if not (getattr(existing, "is_cd_track", False) and self._norm_cd_device(existing.device) == norm_dev)
            )
            new_paths = without_dev[:insert_at] + created + without_dev[insert_at:]

        self._paths = new_paths
        self._identities = {_identity(entry) for entry in self._paths}
        added = sum(1 for item in created if _identity(item) not in prior_identities)
        return added, created

    def update_matching_cd_tracks(self, toc, metadata=None, artwork=b""):
        """Update already-queued CDTrackItems matching toc's exact disc signature in-place without adding tracks."""
        created = self._build_cd_items(toc, toc.get("tracks", []), metadata=metadata, artwork=artwork)
        if not created:
            return []
        by_identity = {_identity(item): item for item in created}
        updated = []
        for idx, existing in enumerate(self._paths):
            if not getattr(existing, "is_cd_track", False):
                continue
            replacement = by_identity.get(_identity(existing))
            if replacement is not None:
                self._paths[idx] = replacement
                updated.append(replacement)
        if updated:
            self._identities = {_identity(entry) for entry in self._paths}
        return updated

    def has_cd_tracks(self, device=None) -> bool:
        norm = self._norm_cd_device(device) if device else None
        for item in self._paths:
            if getattr(item, "is_cd_track", False):
                if norm is None or self._norm_cd_device(item.device) == norm:
                    return True
        return False

    def remove_cd_tracks(self, device=None) -> int:
        norm = self._norm_cd_device(device) if device else None
        kept = []
        removed = 0
        for item in self._paths:
            if getattr(item, "is_cd_track", False) and (norm is None or self._norm_cd_device(item.device) == norm):
                removed += 1
            else:
                kept.append(item)
        if removed:
            self._paths = kept
            self._identities = {_identity(item) for item in self._paths}
        return removed

    def add_folder(self, folder):
        path = Path(folder)
        if not path.is_dir():
            raise NotADirectoryError(f"Audio folder not found: {path}")
        files = sorted((entry for entry in path.iterdir()
                        if entry.is_file() and entry.suffix.lower() in AUDIO_EXTENSIONS),
                       key=lambda entry: _natural_key(entry.name))
        return self.add_files(files)

    def remove(self, indices):
        indices = set(indices)
        if any(index < 0 or index >= len(self._paths) for index in indices):
            raise IndexError("Queue index out of range")
        self._paths = [path for index, path in enumerate(self._paths) if index not in indices]
        self._identities = {_identity(path) for path in self._paths}

    def clear(self):
        self._paths.clear()
        self._identities.clear()
