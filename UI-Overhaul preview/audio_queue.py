"""In-memory audio queue for the experimental Qt interface."""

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


def _identity(path):
    return os.path.normcase(os.path.realpath(path))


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
