import base64
from collections import OrderedDict
import concurrent.futures
import gc
import hashlib
import io
import json
import lzma
import multiprocessing as mp
import os
import random
import re
import shutil
import socket
import struct
import tempfile
import glob
import ctypes
import sys
import subprocess
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import wave
import xml.etree.ElementTree as ET

import email.utils as _email_utils

# Official MusicBrainz API rate-limiting policy:
# - Send an honest app-specific User-Agent with version + project/contact URL to avoid the shared
#   anonymous/default-library bucket (per-User-Agent caps are aggregate across callers).
# - Neither User-Agent identification nor OAuth2 user login increases the ~1 req/sec/IP rate limit
#   or guarantees zero HTTP 503 responses under server load; retain client pacing + Retry-After backoff.
MUSICBRAINZ_USER_AGENT = "7ZLAF-Studio/0.0.6.0-rc1 ( https://github.com/TenPandaBNM/7ZLAF-Studio-Portable )"
_Z7_USER_AGENT = MUSICBRAINZ_USER_AGENT
_MB_RATE_LOCK = threading.Lock()
_MB_NEXT_ALLOWED_T = 0.0
_MB_LAST_REQ_T = 0.0


class MusicBrainzRateLimitError(RuntimeError):
    """Raised when MusicBrainz throttles requests with HTTP 429/503."""


try:
    _z7_opener = urllib.request.build_opener()
    _z7_opener.addheaders = [("User-Agent", MUSICBRAINZ_USER_AGENT)]
    urllib.request.install_opener(_z7_opener)
except Exception:
    pass


def _parse_retry_after_seconds(headers, max_wait: float = 300.0) -> float | None:
    """Parse RFC 9110 Retry-After header (delay-seconds or HTTP-date)."""
    if not headers:
        return None
    raw = None
    try:
        raw = headers.get("Retry-After")
    except Exception:
        raw = None
    if not raw and isinstance(headers, dict):
        for k, v in headers.items():
            if str(k).lower() == "retry-after":
                raw = v
                break
    if raw is None:
        return None
    text = str(raw).strip()
    if not text:
        return None
    try:
        val = float(text)
        if val >= 0.0:
            return min(max_wait, val)
    except ValueError:
        pass
    try:
        dt = _email_utils.parsedate_to_datetime(text)
        if dt is not None:
            if dt.tzinfo is None:
                import datetime as _dt
                dt = dt.replace(tzinfo=_dt.timezone.utc)
            delta = dt.timestamp() - time.time()
            return min(max_wait, max(0.0, delta))
    except Exception:
        pass
    return None


def _mb_note_retry_after(delay_s: float):
    global _MB_NEXT_ALLOWED_T
    if delay_s <= 0:
        return
    with _MB_RATE_LOCK:
        now = time.monotonic()
        if now + delay_s > _MB_NEXT_ALLOWED_T:
            _MB_NEXT_ALLOWED_T = now + delay_s


def _mb_rate_limit(min_interval: float = 1.1):
    global _MB_NEXT_ALLOWED_T, _MB_LAST_REQ_T
    wait = 0.0
    with _MB_RATE_LOCK:
        now = time.monotonic()
        slot = max(now, _MB_NEXT_ALLOWED_T)
        _MB_NEXT_ALLOWED_T = slot + max(0.0, float(min_interval))
        wait = slot - now
        _MB_LAST_REQ_T = slot
    if wait > 0:
        time.sleep(wait)

import zlib

# ---------------------------------------------------------------------------
# Self-Contained Portable Dependency Bootstrap (v5.15 — Zero External Downloads)
# ---------------------------------------------------------------------------
import ctypes as _boot_ctypes
import ctypes.util as _boot_ctypes_util
import glob as _boot_glob


def _detect_bundle_root() -> str:
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass and os.path.isdir(meipass):
        return os.path.abspath(meipass)
    appdir = os.environ.get("APPDIR")
    if appdir and os.path.isdir(appdir):
        return os.path.abspath(appdir)
    return os.path.dirname(os.path.abspath(__file__))


_BUNDLE_ROOT = _detect_bundle_root()
_BUNDLE_VENDOR = os.path.join(_BUNDLE_ROOT, "vendor")
_BUNDLE_LIBS = os.path.join(_BUNDLE_ROOT, "libs")
_BUNDLE_BIN = os.path.join(_BUNDLE_ROOT, "bin")
_RUNNING_BUNDLED = os.path.isdir(_BUNDLE_VENDOR) or getattr(sys, "frozen", False)

# vendor/ holds Linux-only wheels; putting it on sys.path elsewhere breaks numpy and friends
if sys.platform.startswith("linux") and os.path.isdir(_BUNDLE_VENDOR) and _BUNDLE_VENDOR not in sys.path:
    sys.path.insert(0, _BUNDLE_VENDOR)

# bin/ in the portable folder holds Linux ELF binaries; only a frozen Windows build ships usable .exe files there
if os.path.isdir(_BUNDLE_BIN) and (os.name != "nt" or getattr(sys, "frozen", False)):
    os.environ["PATH"] = _BUNDLE_BIN + os.pathsep + os.environ.get("PATH", "")


def _find_bundled_bin(*names: str):
    for name in names:
        for base in (_BUNDLE_BIN, os.path.join(_BUNDLE_ROOT, "usr", "bin"), _BUNDLE_ROOT):
            if os.name == "nt":
                if not getattr(sys, "frozen", False):
                    continue
                cand = os.path.join(base, name + ".exe")
            else:
                cand = os.path.join(base, name)
            if os.path.isfile(cand) and os.access(cand, os.X_OK):
                return cand
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    return None


if os.path.isdir(_BUNDLE_LIBS):
    _orig_find_library = _boot_ctypes_util.find_library

    def _bundled_find_library(name: str):
        for pat in (f"lib{name}.so*", f"{name}.so*", f"lib{name}.dylib"):
            hits = sorted(_boot_glob.glob(os.path.join(_BUNDLE_LIBS, pat)))
            if hits:
                return hits[0]
        return _orig_find_library(name)

    _boot_ctypes_util.find_library = _bundled_find_library
    for _lib_pat in ("liblzma.so*", "libportaudio.so*", "libsndfile.so*", "libjpeg.so*"):
        for _lib_path in sorted(_boot_glob.glob(os.path.join(_BUNDLE_LIBS, _lib_pat))):
            try:
                _boot_ctypes.CDLL(_lib_path, mode=_boot_ctypes.RTLD_GLOBAL)
                break
            except OSError:
                pass


import numpy as np
from numpy.lib.stride_tricks import sliding_window_view
import sounddevice as sd

try:
    from PIL import Image
    HAS_PIL = True
    PIL_LANCZOS = getattr(Image, "Resampling", Image).LANCZOS
except ImportError:
    Image = None
    HAS_PIL = False
    PIL_LANCZOS = None

try:
    import soundfile as sf
    HAS_SOUNDFILE = True
except ImportError:
    HAS_SOUNDFILE = False

try:
    import mutagen
    from mutagen.flac import FLAC, Picture as FlacPicture
    from mutagen.id3 import APIC, TIT2, TPE1, TALB, TDRC, TCON
    from mutagen.mp3 import MP3
    from mutagen.mp4 import MP4, MP4Cover
    from mutagen.oggvorbis import OggVorbis
    from mutagen.oggopus import OggOpus
    HAS_MUTAGEN = True
except ImportError:
    HAS_MUTAGEN = False

FFMPEG_BIN = _find_bundled_bin("ffmpeg")
FFPROBE_BIN = _find_bundled_bin("ffprobe")
USER_AGENT = MUSICBRAINZ_USER_AGENT

# Container headers (v1..v5)
MAGIC_V1 = b"7ZLAF\x01"
HDR_V1_FMT = "<HHIQB"
HDR_V1_SIZE = len(MAGIC_V1) + struct.calcsize(HDR_V1_FMT)
FLAG_DELTA = 0x01

MAGIC_V2 = b"7ZLAF\x02"
HDR_V2_FMT = "<HHIQIBB"
HDR_V2_SIZE = len(MAGIC_V2) + struct.calcsize(HDR_V2_FMT)

MAGIC_V3 = b"7ZLAF\x03"
HDR_V3_FMT = "<HHIQIHBB"
HDR_V3_SIZE = len(MAGIC_V3) + struct.calcsize(HDR_V3_FMT)

MAGIC_V4 = b"7ZLAF\x04"
HDR_V4_FMT = "<HHIQIHBBBB"
HDR_V4_SIZE = len(MAGIC_V4) + struct.calcsize(HDR_V4_FMT)

MAGIC_V5 = b"7ZLAF\x05"
HDR_V5_FMT = "<HHIQIHBBBBII"
HDR_V5_SIZE = len(MAGIC_V5) + struct.calcsize(HDR_V5_FMT)

LMS_MODES_V5 = (
    (),
    ((16, 10),),
    ((16, 8),),
    ((32, 9),),
    ((64, 10),),
    ((64, 8),),
    ((16, 10), (64, 10)),
    ((16, 8), (64, 9)),
)
LMS_SHIFTS_V4 = (0, 11, 9, 7)

SHIFTS_U64 = [np.arange(k, dtype=np.uint64) for k in range(33)]
WEIGHTS_U64 = [(np.uint64(1) << np.arange(k, dtype=np.uint64)) for k in range(33)]

IMAGE_EXTS = (".jpg", ".jpeg", ".png", ".webp", ".gif", ".bmp")
COVER_BASENAMES = ("cover", "folder", "front", "album", "artwork", "thumb")
AUDIO_EXTS = (
    ".7zlaf", ".wav", ".flac", ".mp3", ".m4a", ".aac", ".ogg",
    ".opus", ".aiff", ".aif", ".wv", ".ape", ".wma", ".caf",
)
CONVERTIBLE_EXTS = tuple(e for e in AUDIO_EXTS if e != ".7zlaf")

PROFILES = {
    "Fast v5 (8192, Cov-LPC 24 + 9-Tap Cross + LZMA2-6)": {
        "super_block": 8192,
        "min_block": 4096,
        "max_order": 24,
        "cross_radius": 4,
        "use_lms": True,
        "part_size": 512,
        "preset": 6,
        "nice_len": 64,
        "depth": 0,
        "max_dict": 32 * 1024 * 1024,
        "crumb_biases": (0, 1),
        "nib_biases": (0, -1),
        "byte_biases": (-1,),
        "test_rem_lzma": False,
    },
    "Aggressive v5 (16384-4096, Cov-LPC 48 + 17-Tap Cross + 2-Stage LMS + LZMA2-Ext)": {
        "super_block": 16384,
        "min_block": 4096,
        "max_order": 48,
        "cross_radius": 8,
        "use_lms": True,
        "part_size": 256,
        "preset": 9 | lzma.PRESET_EXTREME,
        "nice_len": 273,
        "depth": 256,
        "max_dict": 64 * 1024 * 1024,
        "crumb_biases": (0, 1),
        "nib_biases": (0, -1),
        "byte_biases": (-1, -2),
        "test_rem_lzma": True,
    },
    "Insane v5 (Ryzen Max+ 395: 16384-2048, Cov-LPC 64 + 25-Tap Cross + 2-Stage LMS + LZMA2-Max)": {
        "super_block": 16384,
        "min_block": 2048,
        "max_order": 64,
        "cross_radius": 12,
        "use_lms": True,
        "part_size": 256,
        "preset": 9 | lzma.PRESET_EXTREME,
        "nice_len": 273,
        "depth": 1000,
        "max_dict": 128 * 1024 * 1024,
        "crumb_biases": (0, 1, 2),
        "nib_biases": (1, 0, -1),
        "byte_biases": (-1, -2),
        "test_rem_lzma": True,
    },
}


def subprocess_flags() -> int:
    return subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0


def get_user_music_dir() -> str:
    """Resolve the Windows Music known folder or the XDG Music folder."""
    home = os.path.expanduser("~")
    if os.name == "nt":
        buf = ctypes.create_unicode_buffer(260)
        if ctypes.windll.shell32.SHGetFolderPathW(None, 0x000D, None, 0, buf) == 0 and buf.value:
            return buf.value
        return os.path.join(home, "Music")
    env_dir = os.environ.get("XDG_MUSIC_DIR", "").strip()
    if env_dir and os.path.isabs(env_dir):
        return env_dir

    xdg_bin = shutil.which("xdg-user-dir")
    if xdg_bin:
        try:
            res = subprocess.run(
                [xdg_bin, "MUSIC"],
                capture_output=True, text=True, timeout=2.0, creationflags=subprocess_flags(),
            )
            cand = (res.stdout or "").strip()
            if cand and os.path.isabs(cand) and os.path.normpath(cand) != os.path.normpath(home):
                return cand
        except Exception:
            pass

    cfg_home = os.environ.get("XDG_CONFIG_HOME") or os.path.join(home, ".config")
    udirs = os.path.join(cfg_home, "user-dirs.dirs")
    if os.path.isfile(udirs):
        try:
            with open(udirs, "r", encoding="utf-8", errors="ignore") as f:
                for line in f:
                    s = line.strip()
                    if s.startswith("XDG_MUSIC_DIR="):
                        val = s.split("=", 1)[1].strip().strip('"').strip("'")
                        val = val.replace("$HOME", home).replace("${HOME}", home)
                        if val and os.path.isabs(val) and os.path.normpath(val) != os.path.normpath(home):
                            return val
        except OSError:
            pass

    return os.path.join(home, "Music")


_output_preference_warnings = set()


def _warn_output_preference(message: str):
    if message not in _output_preference_warnings:
        _output_preference_warnings.add(message)
        _v_log("all", "WARN", message)


def get_default_output_dir() -> str:
    """Use the MSI preference, falling back to Music for portable or invalid settings."""
    if os.name == "nt":
        try:
            import winreg
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\TenPandaBNM\7ZLAFStudio") as key:
                value, kind = winreg.QueryValueEx(key, "OutputDirectory")
        except FileNotFoundError:
            return get_user_music_dir()
        except OSError as exc:
            _warn_output_preference(f"Cannot read installer output folder preference ({exc}); using the Music folder.")
            return get_user_music_dir()
        if kind in (winreg.REG_SZ, winreg.REG_EXPAND_SZ) and isinstance(value, str):
            value = os.path.expandvars(value.strip())
            drive, tail = os.path.splitdrive(value)
            if value and drive and os.path.isabs(value) and not re.search(r'[\x00-\x1f<>:"|?*]', tail):
                return os.path.normpath(value)
        _warn_output_preference("Invalid installer output folder preference; using the Music folder.")
    return get_user_music_dir()


def _natural_sort_key(name: str) -> list:
    return [int(tok) if tok.isdigit() else tok.lower() for tok in re.split(r"(\d+)", name)]


def _normalize_cli_path(arg: str) -> str:
    s = (arg or "").strip()
    if s.startswith("file://"):
        parsed = urllib.parse.urlparse(s)
        s = urllib.parse.unquote(parsed.path)
    return os.path.abspath(os.path.expanduser(s)) if s else ""


def resolve_cli_audio_queue(raw_args: list[str], expand_single_folder: bool = True) -> tuple[list[str], int, str]:
    """
    Resolve CLI arguments from Dolphin/file manager double-clicks.
    If 1 audio file is opened and expand_single_folder=True, queues all supported audio files
    in that file's parent folder (naturally sorted) and returns the clicked track's index.
    """
    valid_files: list[str] = []
    seen_real: set[str] = set()

    for raw in raw_args:
        p = _normalize_cli_path(raw)
        if not p or not os.path.exists(p):
            continue
        if os.path.isdir(p):
            for fn in sorted(os.listdir(p), key=_natural_sort_key):
                full = os.path.join(p, fn)
                if os.path.isfile(full) and os.path.splitext(fn)[1].lower() in AUDIO_EXTS:
                    rp = os.path.realpath(full)
                    if rp not in seen_real:
                        seen_real.add(rp)
                        valid_files.append(full)
        elif os.path.isfile(p) and os.path.splitext(p)[1].lower() in AUDIO_EXTS:
            rp = os.path.realpath(p)
            if rp not in seen_real:
                seen_real.add(rp)
                valid_files.append(p)

    if not valid_files:
        return [], 0, ""

    if expand_single_folder and len(valid_files) == 1:
        target = valid_files[0]
        target_real = os.path.realpath(target)
        parent = os.path.dirname(target)
        if os.path.isdir(parent):
            siblings: list[str] = []
            try:
                for fn in sorted(os.listdir(parent), key=_natural_sort_key):
                    full = os.path.join(parent, fn)
                    if os.path.isfile(full) and os.path.splitext(fn)[1].lower() in AUDIO_EXTS:
                        siblings.append(full)
            except OSError:
                siblings = []
            if len(siblings) > 1:
                start_idx = 0
                for i, sp in enumerate(siblings):
                    if os.path.realpath(sp) == target_real:
                        start_idx = i
                        break
                return siblings, start_idx, parent

    return valid_files, 0, ""


# ---------------------------------------------------------------------------
# Online Album Art & Metadata Lookup (iTunes Search + MusicBrainz/CAA)
# ---------------------------------------------------------------------------

def _validate_http_url(
    url: str,
    allowed_hosts: tuple[str, ...] | None = None,
    require_https: bool = False,
) -> urllib.parse.ParseResult:
    parsed = urllib.parse.urlparse(str(url or "").strip())
    scheme = (parsed.scheme or "").lower()
    if require_https and scheme != "https":
        raise ValueError(f"Unsupported URL scheme '{scheme or 'none'}' (HTTPS required).")
    if scheme not in ("http", "https"):
        raise ValueError(f"Unsupported URL scheme '{scheme or 'none'}' (only HTTP/HTTPS allowed).")
    host = (parsed.hostname or "").lower()
    if not host:
        raise ValueError("Invalid URL: missing hostname.")
    if allowed_hosts is not None:
        norm_hosts = tuple(h.lower().lstrip(".") for h in allowed_hosts if h)
        if not any(host == h or host.endswith("." + h) for h in norm_hosts):
            raise ValueError(f"Blocked unexpected host '{host}'.")
    return parsed


class _RestrictedRedirectHandler(urllib.request.HTTPRedirectHandler):
    def __init__(self, allowed_hosts: tuple[str, ...] | None = None, require_https: bool = False):
        super().__init__()
        self.allowed_hosts = allowed_hosts
        self.require_https = require_https

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        resolved = urllib.parse.urljoin(req.full_url, newurl)
        _validate_http_url(resolved, allowed_hosts=self.allowed_hosts, require_https=self.require_https)
        new_req = super().redirect_request(req, fp, code, msg, headers, resolved)
        if new_req is not None:
            for d in (new_req.headers, new_req.unredirected_hdrs):
                for k in [k for k in d.keys() if k.lower() == "user-agent"]:
                    del d[k]
            new_req.add_header("User-Agent", MUSICBRAINZ_USER_AGENT)
        return new_req


def http_get_bytes(
    url: str,
    timeout: float = 10.0,
    accept: str = "*/*",
    max_bytes: int = 32 * 1024 * 1024,
    allowed_hosts: tuple[str, ...] | None = None,
    require_https: bool = False,
) -> bytes:
    parsed = _validate_http_url(url, allowed_hosts=allowed_hosts, require_https=require_https)
    host = (parsed.hostname or "").lower()
    is_mb_or_caa = (
        host == "musicbrainz.org"
        or host.endswith(".musicbrainz.org")
        or host == "coverartarchive.org"
        or host.endswith(".coverartarchive.org")
    )
    req = urllib.request.Request(url, headers={"User-Agent": MUSICBRAINZ_USER_AGENT, "Accept": accept})
    max_b = max(1, int(max_bytes))

    def _read_bounded(resp) -> bytes:
        final_u = getattr(resp, "geturl", lambda: url)()
        if final_u:
            _validate_http_url(final_u, allowed_hosts=allowed_hosts, require_https=require_https)
        cl = None
        try:
            cl = resp.headers.get("Content-Length") if getattr(resp, "headers", None) else None
        except Exception:
            cl = None
        if cl and str(cl).strip().isdigit() and int(str(cl).strip()) > max_b:
            raise ValueError(f"HTTP response Content-Length ({cl}) exceeded maximum ({max_b} bytes).")
        chunks = []
        total = 0
        while True:
            piece = resp.read(min(65536, max_b - total + 1))
            if not piece:
                break
            total += len(piece)
            if total > max_b:
                raise ValueError(f"HTTP response body exceeded maximum ({max_b} bytes).")
            chunks.append(piece)
        return b"".join(chunks)

    # Always route MusicBrainz / Cover Art Archive through urllib.request.urlopen (_z7_urlopen)
    # so cross-thread rate limiting, Retry-After backoff, and User-Agent enforcement apply uniformly.
    if (allowed_hosts is not None or require_https) and not is_mb_or_caa:
        opener = urllib.request.build_opener(
            _RestrictedRedirectHandler(allowed_hosts=allowed_hosts, require_https=require_https)
        )
        opener.addheaders = [("User-Agent", MUSICBRAINZ_USER_AGENT)]
        try:
            with opener.open(req, timeout=timeout) as resp:
                return _read_bounded(resp)
        except urllib.error.URLError as error:
            import ssl
            if host == "db.cuetools.net" and isinstance(error.reason, ssl.SSLCertVerificationError):
                raise RuntimeError(
                    "CTDB server TLS certificate validation failed. Its HTTPS identity could not be verified; "
                    "verification/repair was not performed and staged audio was not published. "
                    "Retry when the provider fixes HTTPS, or explicitly disable CTDB verify and RS repair "
                    "in Settings > CD ripper to create an unverified secure rip. "
                    "Certificate checks are not bypassed and no HTTP fallback is used."
                ) from error
            raise
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return _read_bounded(resp)


def http_get_json(url: str, timeout: float = 10.0) -> dict:
    raw = http_get_bytes(url, timeout=timeout, accept="application/json")
    return json.loads(raw.decode("utf-8", errors="ignore"))


def clean_search_query(filename_or_title: str) -> str:
    s = os.path.splitext(os.path.basename(filename_or_title))[0]
    s = re.sub(r"^\s*\d{1,3}[\s._\-]+", "", s)
    s = s.replace("_", " ").replace(".", " ")
    s = re.sub(r"\s*[\[(](?:flac|wav|mp3|320k|24bit|16bit|lossless|remaster(?:ed)?|official.*?)[\])]", "", s, flags=re.I)
    return re.sub(r"\s+", " ", s).strip()


def search_itunes_online(query: str, limit: int = 12, entity: str = "song") -> list[dict]:
    url = (
        "https://itunes.apple.com/search?"
        + urllib.parse.urlencode({"term": query, "media": "music", "entity": entity, "limit": limit})
    )
    data = http_get_json(url)
    results = []
    for item in data.get("results", []):
        art100 = item.get("artworkUrl100") or item.get("artworkUrl60") or ""
        art_urls = []
        if art100:
            hi = re.sub(r"\d+x\d+bb\.", "1200x1200bb.", art100)
            med = re.sub(r"\d+x\d+bb\.", "600x600bb.", art100)
            for u in (hi, med, art100):
                if u not in art_urls:
                    art_urls.append(u)
        results.append({
            "source": "iTunes",
            "title": item.get("trackName") or item.get("collectionName", ""),
            "artist": item.get("artistName", ""),
            "album": item.get("collectionName", ""),
            "year": (item.get("releaseDate") or "")[:4],
            "genre": item.get("primaryGenreName", ""),
            "art_urls": art_urls,
        })
    return results


def search_musicbrainz_online(query: str, limit: int = 10) -> list[dict]:
    url = (
        "https://musicbrainz.org/ws/2/recording/?"
        + urllib.parse.urlencode({"query": query, "fmt": "json", "limit": limit})
    )
    data = http_get_json(url, timeout=12.0)
    results = []
    for rec in data.get("recordings", []):
        title = rec.get("title", "")
        artist_parts = []
        for ac in rec.get("artist-credit", []):
            if isinstance(ac, dict):
                artist_parts.append(ac.get("name") or ac.get("artist", {}).get("name", ""))
                if ac.get("joinphrase"):
                    artist_parts.append(ac["joinphrase"])
        artist = "".join(artist_parts).strip()

        releases = rec.get("releases") or []
        album, year, art_urls, seen_ids = "", "", [], set()
        for rel in releases[:3]:
            if not album and rel.get("title"):
                album = rel["title"]
            if not year and rel.get("date"):
                year = str(rel["date"])[:4]
            rid = rel.get("id")
            if rid and rid not in seen_ids:
                seen_ids.add(rid)
                art_urls.append(f"https://coverartarchive.org/release/{rid}/front-1200")
                art_urls.append(f"https://coverartarchive.org/release/{rid}/front-500")
            rgid = (rel.get("release-group") or {}).get("id")
            if rgid and rgid not in seen_ids:
                seen_ids.add(rgid)
                art_urls.append(f"https://coverartarchive.org/release-group/{rgid}/front-500")

        results.append({
            "source": "MusicBrainz",
            "title": title,
            "artist": artist,
            "album": album,
            "year": year,
            "genre": "",
            "art_urls": art_urls,
        })
    return results


def fetch_first_available_art(art_urls: list[str]) -> bytes:
    for url in art_urls:
        try:
            blob = http_get_bytes(url, timeout=10.0)
            if len(blob) > 256 and detect_image_mime(blob) != "application/octet-stream":
                return blob
        except Exception:
            continue
    return b""


# ---------------------------------------------------------------------------
# Optical Drive CD-ROM Detection, TOC / DiscID & Secure Audio Ripper (Linux)
# ---------------------------------------------------------------------------

try:
    import fcntl
    HAS_FCNTL = True
except ImportError:
    HAS_FCNTL = False

CDROMREADTOCHDR = 0x5305
CDROMREADTOCENTRY = 0x5306
CDROMEJECT = 0x5309
CDROMREADAUDIO = 0x530E
CDROM_LBA = 0x01
CDROM_LEADOUT = 0xAA
CD_FRAMESIZE_RAW = 2352  # 588 stereo 16-bit samples/sector (75 sectors/sec)


# --- Windows optical drive backend (Win32 IOCTL_CDROM_READ_TOC / IOCTL_CDROM_RAW_READ) ---
_WIN_IOCTL_CDROM_READ_TOC = 0x00024000
_WIN_IOCTL_CDROM_RAW_READ = 0x0002403E
_win_k32 = None


def _win_kernel32():
    global _win_k32
    if _win_k32 is None:
        import ctypes.wintypes as _wt
        k = ctypes.WinDLL("kernel32", use_last_error=True)
        k.CreateFileW.restype = _wt.HANDLE
        k.CreateFileW.argtypes = [_wt.LPCWSTR, _wt.DWORD, _wt.DWORD, _wt.LPVOID, _wt.DWORD, _wt.DWORD, _wt.HANDLE]
        k.DeviceIoControl.argtypes = [_wt.HANDLE, _wt.DWORD, _wt.LPVOID, _wt.DWORD, _wt.LPVOID, _wt.DWORD,
                                      ctypes.POINTER(_wt.DWORD), _wt.LPVOID]
        k.CloseHandle.argtypes = [_wt.HANDLE]
        _win_k32 = k
    return _win_k32


_WIN_IOCTL_SCSI_PASS_THROUGH_DIRECT = 0x0004D014
_WIN_SCSI_IOCTL_DATA_IN = 1


class _WinScsiPassThroughDirect(ctypes.Structure):
    _fields_ = [
        ("Length", ctypes.c_ushort),
        ("ScsiStatus", ctypes.c_ubyte),
        ("PathId", ctypes.c_ubyte),
        ("TargetId", ctypes.c_ubyte),
        ("Lun", ctypes.c_ubyte),
        ("CdbLength", ctypes.c_ubyte),
        ("SenseInfoLength", ctypes.c_ubyte),
        ("DataIn", ctypes.c_ubyte),
        ("DataTransferLength", ctypes.c_ulong),
        ("TimeOutValue", ctypes.c_ulong),
        ("DataBuffer", ctypes.c_void_p),
        ("SenseInfoOffset", ctypes.c_ulong),
        ("Cdb", ctypes.c_ubyte * 16),
    ]


class _WinScsiPassThroughDirectWithSense(ctypes.Structure):
    _fields_ = [
        ("sptd", _WinScsiPassThroughDirect),
        ("filler", ctypes.c_ulong),
        ("sense", ctypes.c_ubyte * 32),
    ]


def _win_cd_open(device: str, write_access: bool = False):
    letter = (device or "").strip().rstrip("\\/:")[:1].upper()
    if not letter.isalpha():
        raise OSError(f"Invalid optical drive '{device}'")
    k = _win_kernel32()
    desired_access = (0x80000000 | 0x40000000) if write_access else 0x80000000
    h = k.CreateFileW(f"\\\\.\\{letter}:", desired_access, 3, None, 3, 0, None)
    if h is None or h == ctypes.c_void_p(-1).value:
        err = ctypes.get_last_error()
        if write_access and err == 5:
            raise PermissionError(
                f"Access denied opening drive {letter}: for Win32 SCSI pass-through (WinError 5). "
                "Administrator rights or device policy access may be required for C2 pointer reads."
            )
        raise OSError(f"Cannot open drive {letter}: (error {err})")
    return h


def _win_sptd_exec(handle, cdb: bytes, rx_len: int, timeout_ms: int = 15000) -> tuple[bool, bytes, bytes]:
    """Execute a SCSI MMC command on Windows via IOCTL_SCSI_PASS_THROUGH_DIRECT with aligned buffer."""
    import ctypes.wintypes as _wt

    if not cdb or len(cdb) > 16:
        raise ValueError(f"Invalid SCSI CDB length: {len(cdb)}")
    rx_len = max(0, int(rx_len))
    raw_alloc = ctypes.create_string_buffer(max(16, rx_len) + 32)
    aligned_addr = (ctypes.addressof(raw_alloc) + 15) & ~15

    req = _WinScsiPassThroughDirectWithSense()
    req.sptd.Length = ctypes.sizeof(_WinScsiPassThroughDirect)
    req.sptd.PathId = 0
    req.sptd.TargetId = 0
    req.sptd.Lun = 0
    req.sptd.CdbLength = len(cdb)
    req.sptd.SenseInfoLength = 32
    req.sptd.DataIn = _WIN_SCSI_IOCTL_DATA_IN
    req.sptd.DataTransferLength = rx_len
    req.sptd.TimeOutValue = max(1, (int(timeout_ms) + 999) // 1000)
    req.sptd.DataBuffer = aligned_addr
    req.sptd.SenseInfoOffset = _WinScsiPassThroughDirectWithSense.sense.offset
    for idx, b_val in enumerate(cdb):
        req.sptd.Cdb[idx] = b_val

    br = _wt.DWORD(0)
    ok_ioctl = _win_kernel32().DeviceIoControl(
        handle,
        _WIN_IOCTL_SCSI_PASS_THROUGH_DIRECT,
        ctypes.byref(req),
        ctypes.sizeof(req),
        ctypes.byref(req),
        ctypes.sizeof(req),
        ctypes.byref(br),
        None,
    )
    if not ok_ioctl:
        err = ctypes.get_last_error()
        if err == 5:
            raise PermissionError("Win32 SCSI pass-through denied (WinError 5)")
        if err in (1, 50):
            raise OSError(f"Driver/bridge does not support IOCTL_SCSI_PASS_THROUGH_DIRECT (WinError {err})")
        if err == 121:
            raise TimeoutError("Win32 SCSI pass-through timed out (WinError 121)")
        raise OSError(f"IOCTL_SCSI_PASS_THROUGH_DIRECT failed (WinError {err})")

    sense_len = min(32, int(req.sptd.SenseInfoLength))
    sense = bytes(req.sense[:sense_len])
    sense_key = (sense[2] & 0x0F) if len(sense) >= 3 else 0
    scsi_status = int(req.sptd.ScsiStatus)
    ok_status = (scsi_status == 0x00) or (scsi_status == 0x02 and sense_key in (0x00, 0x01))
    actual_len = max(0, min(rx_len, int(req.sptd.DataTransferLength)))
    data = ctypes.string_at(aligned_addr, actual_len) if actual_len > 0 else b""
    return ok_status, data, sense


def _win_cd_close(handle):
    try:
        _win_kernel32().CloseHandle(handle)
    except Exception:
        pass


def _win_cd_read_toc(device: str) -> tuple[list[tuple[int, int, bool]], int]:
    """Return ([(track, start_lba, is_data)], leadout_lba) for the disc in the given drive letter."""
    import ctypes.wintypes as _wt
    h = _win_cd_open(device)
    try:
        buf = ctypes.create_string_buffer(804)
        br = _wt.DWORD()
        if not _win_kernel32().DeviceIoControl(h, _WIN_IOCTL_CDROM_READ_TOC, None, 0, buf, 804, ctypes.byref(br), None):
            raise OSError(f"No readable disc in {device} (error {ctypes.get_last_error()})")
        raw = buf.raw
        entries, leadout = [], 0
        for i in range((br.value - 4) // 8):
            e = raw[4 + i * 8: 12 + i * 8]
            ctrl, tno = e[1] & 0x0F, e[2]
            lba = (e[5] * 60 + e[6]) * 75 + e[7] - 150
            if tno == 0xAA:
                leadout = lba
            elif 1 <= tno <= 99:
                entries.append((tno, lba, bool(ctrl & 0x04)))
        if not entries or leadout <= 0:
            raise OSError("No valid Audio CD Table of Contents found.")
        return entries, leadout
    finally:
        _win_cd_close(h)


def _win_cd_read_raw(handle, lba: int, n_sectors: int) -> bytes:
    import ctypes.wintypes as _wt

    class _RawReadInfo(ctypes.Structure):
        _fields_ = [("DiskOffset", ctypes.c_longlong), ("SectorCount", _wt.ULONG), ("TrackMode", _wt.ULONG)]

    n_sectors = int(n_sectors)
    expected_bytes = n_sectors * CD_FRAMESIZE_RAW
    info = _RawReadInfo(int(lba) * 2048, n_sectors, 2)  # TrackMode 2 = CDDA
    out = ctypes.create_string_buffer(expected_bytes)
    br = _wt.DWORD()
    if not _win_kernel32().DeviceIoControl(handle, _WIN_IOCTL_CDROM_RAW_READ, ctypes.byref(info), ctypes.sizeof(info),
                                           out, len(out), ctypes.byref(br), None):
        raise OSError(f"Raw read failed at LBA {lba} (error {ctypes.get_last_error()})")
    if int(br.value) != expected_bytes:
        raise OSError(f"Short CD raw read at LBA {lba} ({br.value}/{expected_bytes} bytes)")
    return out.raw[:expected_bytes]

CDPARANOIA_BIN = _find_bundled_bin("cdparanoia", "cd-paranoia")
ICEDAX_BIN = _find_bundled_bin("icedax", "cdda2wav")


class _CdromTocHdr(ctypes.Structure):
    _fields_ = [("cdth_trk0", ctypes.c_ubyte), ("cdth_trk1", ctypes.c_ubyte)]


class _CdromAddr(ctypes.Union):
    _fields_ = [("msf", ctypes.c_ubyte * 3), ("lba", ctypes.c_int)]


class _CdromTocEntry(ctypes.Structure):
    _fields_ = [
        ("cdte_track", ctypes.c_ubyte),
        ("cdte_adr_ctrl", ctypes.c_ubyte),
        ("cdte_format", ctypes.c_ubyte),
        ("cdte_addr", _CdromAddr),
        ("cdte_datamode", ctypes.c_ubyte),
    ]


class _CdromReadAudio(ctypes.Structure):
    _fields_ = [
        ("addr", _CdromAddr),
        ("addr_format", ctypes.c_ubyte),
        ("nframes", ctypes.c_int),
        ("buf", ctypes.c_void_p),
    ]


def sanitize_filename(name: str) -> str:
    cleaned = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", name).strip(" .")
    return cleaned or "Untitled"


def detect_optical_drives() -> list[str]:
    """Find available optical disc drives (Linux /dev/sr0, /dev/cdrom, etc.; drive letters on Windows)."""
    if os.name == "nt":
        try:
            mask = ctypes.windll.kernel32.GetLogicalDrives()
            letters = [f"{chr(65 + i)}:" for i in range(26)
                       if mask & (1 << i) and ctypes.windll.kernel32.GetDriveTypeW(f"{chr(65 + i)}:\\") == 5]
        except Exception:
            letters = []
        return letters
    found = []
    seen_real = set()
    candidates = sorted(glob.glob("/dev/sr*")) + ["/dev/cdrom", "/dev/dvd", "/dev/scd0"]
    for dev in candidates:
        if os.path.exists(dev):
            real = os.path.realpath(dev)
            if real not in seen_real:
                seen_real.add(real)
                found.append(dev)
    return found or ["/dev/sr0"]


def eject_optical_drive(device: str):
    if HAS_FCNTL and os.path.exists(device):
        try:
            fd = os.open(device, os.O_RDONLY | os.O_NONBLOCK)
            try:
                fcntl.ioctl(fd, CDROMEJECT)
                return
            finally:
                os.close(fd)
        except OSError:
            pass
    eject_bin = shutil.which("eject")
    if eject_bin:
        subprocess.run([eject_bin, device], capture_output=True, timeout=10, creationflags=subprocess_flags())
    if os.name == "posix" and os.path.isfile("/run/.containerenv") and shutil.which("distrobox-host-exec"):
        try:
            subprocess.run(["distrobox-host-exec", "eject", dev], capture_output=True, timeout=4)
        except Exception:
            pass


def _orig_compute_musicbrainz_discid(first_track: int, last_track: int, leadout_lba: int, offsets_map: dict[int, int]) -> str:
    """Compute the exact MusicBrainz DiscID from CD TOC LBA offsets."""
    sha = hashlib.sha1()
    sha.update(f"{first_track:02X}".encode("ascii"))
    sha.update(f"{last_track:02X}".encode("ascii"))
    sha.update(f"{leadout_lba + 150:08X}".encode("ascii"))
    for trk in range(1, 100):
        off = (offsets_map[trk] + 150) if trk in offsets_map else 0
        sha.update(f"{off:08X}".encode("ascii"))
    b64 = base64.b64encode(sha.digest()).decode("ascii")
    return b64.replace("+", ".").replace("/", "_").replace("=", "-")


def _extract_toc_variants(args, kwargs) -> tuple[str, tuple[int, list[int]] | None]:
    """Derive both CTDB colon-TOC and (leadout_lba, track_lbas) from any DiscID lookup signature."""
    ctdb_toc = str(kwargs.get("ctdb_toc") or "").strip()
    lba_info = None
    int_lists: list[list[int]] = []
    standalone_ints: list[int] = []

    for val in list(args) + list(kwargs.values()):
        if isinstance(val, str):
            s = val.strip()
            if not ctdb_toc and s.count(":") >= 2 and all(p.isdigit() for p in s.split(":")):
                ctdb_toc = s
            parts = s.split()
            if len(parts) >= 4 and all(p.isdigit() for p in parts):
                nums = [int(p) for p in parts]
                first_t, last_t, leadout = nums[0], nums[1], nums[2]
                offsets = nums[3:]
                if 1 <= first_t <= last_t <= 99 and len(offsets) == (last_t - first_t + 1):
                    lba_info = (leadout, offsets)
                    if not ctdb_toc:
                        ctdb_toc = ":".join(str(max(0, x - 150)) for x in (offsets + [leadout]))
        elif isinstance(val, int) and not isinstance(val, bool) and val > 150:
            standalone_ints.append(val)
        elif isinstance(val, (list, tuple)) and len(val) >= 1:
            if all(isinstance(x, int) and not isinstance(x, bool) for x in val):
                int_lists.append(list(val))
            elif all(isinstance(x, dict) and ("start" in x or "offset" in x) for x in val):
                offs = [int(x.get("start") if x.get("start") is not None else x.get("offset")) for x in val]
                last_end = val[-1].get("end") or val[-1].get("end_lba")
                if last_end is not None:
                    lba_info = (int(last_end), offs)
                elif standalone_ints:
                    lba_info = (standalone_ints[-1], offs)

    if lba_info is None and int_lists:
        offs = int_lists[0]
        if standalone_ints and standalone_ints[-1] > offs[-1]:
            lba_info = (standalone_ints[-1], offs)
        elif len(offs) >= 2:
            lba_info = (offs[-1], offs[:-1])

    if not ctdb_toc and lba_info is not None:
        leadout, offsets = lba_info
        ctdb_toc = ":".join(str(max(0, x - 150)) for x in (offsets + [leadout]))

    return ctdb_toc, lba_info


def _fetch_itunes_cover_quick(artist: str, album: str) -> bytes:
    img, _src = _fetch_online_cover_resilient(artist, album)
    return img


def _ctdb_xml_metadata_fallback(ctdb_toc: str) -> dict | None:
    """Fallback metadata lookup via CUETools Database XML (&metadata=extensive)."""
    if not ctdb_toc:
        return None
    url = (
        "https://db.cuetools.net/lookup2.php?version=3&ctdb=1&fuzzy=1&metadata=extensive"
        f"&toc={urllib.parse.quote(ctdb_toc)}"
    )
    req = urllib.request.Request(url, headers={"User-Agent": _Z7_USER_AGENT})
    try:
        with urllib.request.urlopen(req, timeout=10.0) as resp:
            raw = resp.read()
        root = ET.fromstring(raw)
        for el in root.iter():
            if "}" in el.tag:
                el.tag = el.tag.split("}", 1)[1]
        best_meta = None
        best_score = -1
        for meta_el in root.findall(".//metadata"):
            src_name = (meta_el.attrib.get("source") or "").lower()
            conf = int(meta_el.attrib.get("confidence", "0") or 0)
            score = conf + (1000 if "musicbrainz" in src_name else (500 if "discogs" in src_name else 0))
            if score > best_score:
                best_score = score
                best_meta = meta_el
        if best_meta is None:
            return None
        artist = (best_meta.findtext("artist") or "").strip()
        album = (best_meta.findtext("album") or "").strip()
        year = (best_meta.findtext("year") or "").strip()
        tracks = []
        for trk_el in best_meta.findall(".//track"):
            t_name = (trk_el.findtext("name") or trk_el.attrib.get("name") or "").strip()
            t_art = (trk_el.findtext("artist") or artist).strip()
            tracks.append({"title": t_name, "artist": t_art})
        if artist or album or any(t.get("title") for t in tracks):
            art_b = _fetch_itunes_cover_quick(artist, album)
            src_tag = best_meta.attrib.get("source") or "CTDB"
            return {
                "artist": artist,
                "album": album,
                "year": year,
                "tracks": tracks,
                "art_bytes": art_b,
                "source": f"CUETools DB/{src_tag}",
            }
    except Exception:
        pass
    return None


def _gnudb_cddb_metadata_fallback(lba_info: tuple[int, list[int]] | None) -> dict | None:
    """Secondary fallback metadata lookup via GnuDB (CDDB protocol over HTTPS)."""
    if not lba_info:
        return None
    leadout_lba, track_lbas = lba_info
    if not track_lbas or leadout_lba <= track_lbas[0]:
        return None

    def _dsum(n: int) -> int:
        s = 0
        while n > 0:
            s += n % 10
            n //= 10
        return s

    csum = sum(_dsum(lba // 75) for lba in track_lbas) % 255
    tot_sec = max(1, (leadout_lba // 75) - (track_lbas[0] // 75))
    n_trk = len(track_lbas)
    disc_hex = f"{(csum << 24) | (tot_sec << 8) | n_trk:08x}"
    offs_str = "+".join(str(x) for x in track_lbas)
    hello = "user+localhost+7ZLAF-Studio+5.31"

    try:
        q_url = (
            f"https://gnudb.gnudb.org/~cddb/cddb.cgi?cmd=cddb+query+{disc_hex}+{n_trk}+{offs_str}+{leadout_lba // 75}"
            f"&hello={hello}&proto=6"
        )
        req = urllib.request.Request(q_url, headers={"User-Agent": _Z7_USER_AGENT})
        with urllib.request.urlopen(req, timeout=8.0) as resp:
            q_lines = [ln.strip() for ln in resp.read().decode("utf-8", errors="ignore").splitlines() if ln.strip()]
        if not q_lines:
            return None
        code = q_lines[0][:3]
        if code == "200":
            parts = q_lines[0].split(None, 3)
        elif code in ("210", "211") and len(q_lines) > 1 and q_lines[1] != ".":
            parts = q_lines[1].split(None, 2)
        else:
            return None
        if len(parts) < 3:
            return None
        categ, matched_id = (parts[1], parts[2]) if code == "200" else (parts[0], parts[1])

        r_url = (
            f"https://gnudb.gnudb.org/~cddb/cddb.cgi?cmd=cddb+read+{urllib.parse.quote(categ)}+{urllib.parse.quote(matched_id)}"
            f"&hello={hello}&proto=6"
        )
        req2 = urllib.request.Request(r_url, headers={"User-Agent": _Z7_USER_AGENT})
        with urllib.request.urlopen(req2, timeout=8.0) as resp2:
            r_lines = resp2.read().decode("utf-8", errors="ignore").splitlines()

        dtitle = ""
        dyear = ""
        ttitles: dict[int, str] = {}
        for ln in r_lines:
            if ln.startswith("DTITLE="):
                dtitle += ln[7:]
            elif ln.startswith("DYEAR="):
                dyear = ln[6:].strip()
            elif ln.startswith("TTITLE"):
                eq = ln.find("=")
                if eq > 6 and ln[6:eq].isdigit():
                    idx = int(ln[6:eq])
                    ttitles[idx] = ttitles.get(idx, "") + ln[eq + 1 :]

        if " / " in dtitle:
            artist, album = [x.strip() for x in dtitle.split(" / ", 1)]
        else:
            artist, album = "", dtitle.strip()

        tracks = []
        for i in range(n_trk):
            raw_t = ttitles.get(i, "").strip()
            if " / " in raw_t and artist.lower() in ("various", "various artists", ""):
                ta, tt = [x.strip() for x in raw_t.split(" / ", 1)]
                tracks.append({"title": tt, "artist": ta})
            else:
                tracks.append({"title": raw_t, "artist": artist})

        if artist or album or any(t.get("title") for t in tracks):
            art_b = _fetch_itunes_cover_quick(artist, album)
            return {
                "artist": artist,
                "album": album,
                "year": dyear,
                "tracks": tracks,
                "art_bytes": art_b,
                "source": f"GnuDB ({categ}/{matched_id})",
            }
    except Exception:
        pass
    return None


def compute_musicbrainz_discid(*args, **kwargs) -> str:
    """Pure local SHA-1 MusicBrainz DiscID computation (never sleeps or touches network)."""
    if len(args) == 2 and isinstance(args[0], (list, tuple)):
        tracks_list = list(args[0])
        leadout_lba = int(args[1])
        if not tracks_list:
            return ""
        offsets_map = {
            int(t["number"] if "number" in t else t["track"]): int(t["start_lba"])
            for t in tracks_list
        }
        first_t = min(offsets_map)
        last_t = max(offsets_map)
        return _orig_compute_musicbrainz_discid(first_t, last_t, leadout_lba, offsets_map)
    return _orig_compute_musicbrainz_discid(*args, **kwargs)





def read_cd_toc(device: str) -> dict:
    """Read Audio CD Table of Contents via native Linux ioctl (fallback: cdparanoia -Q), including CTDB TOC."""
    if os.name == "nt":
        try:
            win_entries, win_leadout = _win_cd_read_toc(device)
        except OSError as exc:
            raise RuntimeError(f"Cannot read CD from {device}: {exc}\nMake sure an Audio CD is inserted.") from exc
        tracks, offsets_map, ctdb_parts = [], {}, []
        for i, (t, start_lba, is_data) in enumerate(win_entries):
            if is_data:
                ctdb_parts.append(f"-{start_lba}")
                continue
            if i + 1 < len(win_entries):
                next_lba, next_is_data = win_entries[i + 1][1], win_entries[i + 1][2]
                end_lba = max(start_lba + 1, next_lba - 11400) if next_is_data else max(start_lba + 1, next_lba)
            else:
                end_lba = max(start_lba + 1, win_leadout)
            sectors = max(1, end_lba - start_lba)
            offsets_map[t] = start_lba
            ctdb_parts.append(str(start_lba))
            tracks.append({
                "track": t, "title": f"Track {t:02d}", "start_lba": start_lba, "end_lba": end_lba,
                "sectors": sectors, "duration": sectors / 75.0, "wav_bytes": sectors * CD_FRAMESIZE_RAW + 44,
                "selected": True, "status": "Ready",
            })
        if not tracks:
            raise RuntimeError("Disc contains only data tracks (no Audio CD tracks found).")
        ctdb_parts.append(str(win_leadout))
        eff_leadout = tracks[-1]["end_lba"]
        return {
            "device": device,
            "disc_id": compute_musicbrainz_discid(tracks[0]["track"], tracks[-1]["track"], eff_leadout, offsets_map),
            "ctdb_toc": ":".join(ctdb_parts),
            "tracks": tracks,
            "leadout_lba": eff_leadout,
            "raw_leadout_lba": win_leadout,
        }
    if HAS_FCNTL and os.path.exists(device):
        try:
            fd = os.open(device, os.O_RDONLY | os.O_NONBLOCK)
            try:
                hdr = _CdromTocHdr()
                fcntl.ioctl(fd, CDROMREADTOCHDR, hdr)
                first_trk, last_trk = int(hdr.cdth_trk0), int(hdr.cdth_trk1)
                if first_trk < 1 or last_trk < first_trk or last_trk > 99:
                    raise RuntimeError("No valid Audio CD Table of Contents found.")

                raw_entries = []
                for t in range(first_trk, last_trk + 1):
                    ent = _CdromTocEntry()
                    ent.cdte_track = t
                    ent.cdte_format = CDROM_LBA
                    fcntl.ioctl(fd, CDROMREADTOCENTRY, ent)
                    is_data = bool(ent.cdte_adr_ctrl & 0x04)
                    raw_entries.append((t, int(ent.cdte_addr.lba), is_data))

                lead_ent = _CdromTocEntry()
                lead_ent.cdte_track = CDROM_LEADOUT
                lead_ent.cdte_format = CDROM_LBA
                fcntl.ioctl(fd, CDROMREADTOCENTRY, lead_ent)
                leadout_lba = int(lead_ent.cdte_addr.lba)
            finally:
                os.close(fd)

            audio_tracks = []
            offsets_map = {}
            ctdb_parts = []
            eff_leadout = leadout_lba

            for i, (t, start_lba, is_data) in enumerate(raw_entries):
                if is_data:
                    ctdb_parts.append(f"-{start_lba}")
                    if audio_tracks and eff_leadout == leadout_lba:
                        eff_leadout = max(start_lba - 11400, audio_tracks[-1]["start_lba"] + 1)
                        audio_tracks[-1]["end_lba"] = eff_leadout
                        audio_tracks[-1]["sectors"] = eff_leadout - audio_tracks[-1]["start_lba"]
                        audio_tracks[-1]["duration"] = audio_tracks[-1]["sectors"] / 75.0
                        audio_tracks[-1]["wav_bytes"] = audio_tracks[-1]["sectors"] * CD_FRAMESIZE_RAW + 44
                    continue

                if i + 1 < len(raw_entries):
                    next_lba, next_is_data = raw_entries[i + 1][1], raw_entries[i + 1][2]
                    end_lba = max(start_lba + 1, next_lba - 11400) if next_is_data else max(start_lba + 1, next_lba)
                else:
                    end_lba = max(start_lba + 1, leadout_lba)

                sectors = max(1, end_lba - start_lba)
                offsets_map[t] = start_lba
                ctdb_parts.append(str(start_lba))
                audio_tracks.append({
                    "track": t,
                    "title": f"Track {t:02d}",
                    "start_lba": start_lba,
                    "end_lba": end_lba,
                    "sectors": sectors,
                    "duration": sectors / 75.0,
                    "wav_bytes": sectors * CD_FRAMESIZE_RAW + 44,
                    "selected": True,
                    "status": "Ready",
                })

            if not audio_tracks:
                raise RuntimeError("Disc contains only data tracks (no Audio CD tracks found).")

            ctdb_parts.append(str(leadout_lba))
            ctdb_toc = ":".join(ctdb_parts)
            disc_id = compute_musicbrainz_discid(
                audio_tracks[0]["track"], audio_tracks[-1]["track"], eff_leadout, offsets_map
            )
            return {
                "device": device,
                "disc_id": disc_id,
                "ctdb_toc": ctdb_toc,
                "tracks": audio_tracks,
                "leadout_lba": eff_leadout,
                "raw_leadout_lba": leadout_lba,
            }
        except OSError as exc:
            if not CDPARANOIA_BIN:
                raise RuntimeError(
                    f"Cannot read CD from {device}: {exc.strerror or exc}.\n"
                    "Make sure an Audio CD is inserted and your user can read the drive."
                ) from exc

    # Fallback: parse cdparanoia -Q output
    if CDPARANOIA_BIN:
        res = subprocess.run(
            [CDPARANOIA_BIN, "-d", device, "-Q"],
            capture_output=True, text=True, timeout=15, creationflags=subprocess_flags(),
        )
        out_txt = (res.stdout or "") + "\n" + (res.stderr or "")
        tracks = []
        offsets_map = {}
        ctdb_parts = []
        for line in out_txt.splitlines():
            m = re.match(r"^\s*(\d+)\.\s+(\d+)\s+\[[^\]]+\]\s+(\d+)\s+\[", line)
            if m:
                t, sectors, start_lba = int(m.group(1)), int(m.group(2)), int(m.group(3))
                offsets_map[t] = start_lba
                ctdb_parts.append(str(start_lba))
                tracks.append({
                    "track": t,
                    "title": f"Track {t:02d}",
                    "start_lba": start_lba,
                    "end_lba": start_lba + sectors,
                    "sectors": sectors,
                    "duration": sectors / 75.0,
                    "wav_bytes": sectors * CD_FRAMESIZE_RAW + 44,
                    "selected": True,
                    "status": "Ready",
                })
        if tracks:
            leadout = tracks[-1]["end_lba"]
            ctdb_parts.append(str(leadout))
            disc_id = compute_musicbrainz_discid(tracks[0]["track"], tracks[-1]["track"], leadout, offsets_map)
            return {
                "device": device,
                "disc_id": disc_id,
                "ctdb_toc": ":".join(ctdb_parts),
                "tracks": tracks,
                "leadout_lba": leadout,
                "raw_leadout_lba": leadout,
            }

    raise RuntimeError(f"Could not read Audio CD TOC from {device}.")


def lookup_cd_by_discid(disc_id: str, track_count: int) -> dict | None:
    """Query MusicBrainz by exact DiscID for album metadata, tracklist, and Cover Art Archive URLs."""
    url = (
        f"https://musicbrainz.org/ws/2/discid/{urllib.parse.quote(disc_id)}"
        "?inc=recordings+artists+release-groups&fmt=json"
    )
    try:
        data = http_get_json(url, timeout=12.0)
    except urllib.error.HTTPError as exc:
        if exc.code == 404:
            return None
        raise

    releases = data.get("releases") or []
    if not releases:
        return None

    rel = releases[0]
    album = rel.get("title", "")
    year = str(rel.get("date") or "")[:4]

    artist_parts = []
    for ac in rel.get("artist-credit") or []:
        if isinstance(ac, dict):
            artist_parts.append(ac.get("name") or (ac.get("artist") or {}).get("name", ""))
            if ac.get("joinphrase"):
                artist_parts.append(ac["joinphrase"])
    artist = "".join(artist_parts).strip()

    # Match the exact disc medium inside the release
    chosen_medium = None
    for med in rel.get("media") or []:
        disc_ids = [d.get("id") for d in (med.get("discs") or [])]
        if disc_id in disc_ids:
            chosen_medium = med
            break
    if chosen_medium is None:
        for med in rel.get("media") or []:
            if len(med.get("tracks") or []) == track_count:
                chosen_medium = med
                break
    if chosen_medium is None and (rel.get("media") or []):
        chosen_medium = rel["media"][0]

    track_titles = {}
    if chosen_medium:
        for idx, trk in enumerate(chosen_medium.get("tracks") or [], 1):
            t_num = int(trk.get("position") or idx)
            t_title = trk.get("title") or (trk.get("recording") or {}).get("title") or ""
            if t_title:
                track_titles[t_num] = t_title

    art_urls = []
    rid = rel.get("id")
    if rid:
        art_urls.extend([
            f"https://coverartarchive.org/release/{rid}/front-1200",
            f"https://coverartarchive.org/release/{rid}/front-500",
        ])
    rgid = (rel.get("release-group") or {}).get("id")
    if rgid:
        art_urls.append(f"https://coverartarchive.org/release-group/{rgid}/front-500")

    return {
        "artist": artist,
        "album": album,
        "year": year,
        "track_titles": track_titles,
        "art_urls": art_urls,
        "source": "MusicBrainz DiscID",
    }


# ---------------------------------------------------------------------------
# Linux SG_IO SCSI MMC READ CD (0xBE) Hardware C2 Error Pointer Engine
# ---------------------------------------------------------------------------

SG_IO = 0x2285
SG_DXFER_FROM_DEV = -3
C2_BYTES_PER_SECTOR = 294  # 294 * 8 = 2352 bits (1 bit per audio byte, MSB first)


class _SgIoHdr(ctypes.Structure):
    _fields_ = [
        ("interface_id", ctypes.c_int),
        ("dxfer_direction", ctypes.c_int),
        ("cmd_len", ctypes.c_ubyte),
        ("mx_sb_len", ctypes.c_ubyte),
        ("iovec_count", ctypes.c_ushort),
        ("dxfer_len", ctypes.c_uint),
        ("dxferp", ctypes.c_void_p),
        ("cmdp", ctypes.c_void_p),
        ("sbp", ctypes.c_void_p),
        ("timeout", ctypes.c_uint),
        ("flags", ctypes.c_uint),
        ("pack_id", ctypes.c_int),
        ("usr_ptr", ctypes.c_void_p),
        ("status", ctypes.c_ubyte),
        ("masked_status", ctypes.c_ubyte),
        ("msg_status", ctypes.c_ubyte),
        ("sb_len_wr", ctypes.c_ubyte),
        ("host_status", ctypes.c_ushort),
        ("driver_status", ctypes.c_ushort),
        ("resid", ctypes.c_int),
        ("duration", ctypes.c_uint),
        ("info", ctypes.c_uint),
    ]


def _sgio_exec(fd: int, cdb: bytes, rx_len: int, timeout_ms: int = 15000) -> tuple[bool, bytes, bytes]:
    """Execute a raw SCSI command via Linux SG_IO ioctl."""
    cdb_buf = ctypes.create_string_buffer(cdb, len(cdb))
    rx_buf = ctypes.create_string_buffer(rx_len)
    sense_buf = ctypes.create_string_buffer(32)

    hdr = _SgIoHdr()
    hdr.interface_id = ord("S")
    hdr.dxfer_direction = SG_DXFER_FROM_DEV
    hdr.cmd_len = len(cdb)
    hdr.mx_sb_len = 32
    hdr.dxfer_len = rx_len
    hdr.dxferp = ctypes.addressof(rx_buf)
    hdr.cmdp = ctypes.addressof(cdb_buf)
    hdr.sbp = ctypes.addressof(sense_buf)
    hdr.timeout = timeout_ms

    fcntl.ioctl(fd, SG_IO, hdr)
    sense = sense_buf.raw[: hdr.sb_len_wr]
    sense_key = (sense[2] & 0x0F) if len(sense) >= 3 else 0
    # Accept GOOD status or CHECK CONDITION with Recovered Error (sense key 1)
    ok = (hdr.host_status == 0) and (
        (hdr.status == 0 and hdr.driver_status == 0)
        or (hdr.status == 0x02 and sense_key in (0, 1))
    )
    actual_len = max(0, rx_len - max(0, int(hdr.resid)))
    return ok, rx_buf.raw[:actual_len], sense


def _scsi_exec(fd_or_handle, cdb: bytes, rx_len: int, timeout_ms: int = 15000) -> tuple[bool, bytes, bytes]:
    """Execute a raw SCSI MMC command via Win32 IOCTL_SCSI_PASS_THROUGH_DIRECT or Linux SG_IO."""
    if os.name == "nt":
        fn = globals().get("_win_sptd_exec")
        if not callable(fn):
            raise OSError("Win32 SCSI pass-through is unavailable in this build.")
        return fn(fd_or_handle, cdb, rx_len, timeout_ms=timeout_ms)
    return _sgio_exec(fd_or_handle, cdb, rx_len, timeout_ms=timeout_ms)


def _probe_mode_sense_c2(fd) -> tuple[bool | None, str]:
    """Read SCSI MODE SENSE (10) Page 0x2A (CD Capabilities) for hardware C2 pointer advertisement."""
    try:
        cdb = struct.pack(">BBH3xHB", 0x5A, 0x00, 0x2A00, 64, 0)
        ok, data, _ = _scsi_exec(fd, cdb, 64, timeout_ms=5000)
        if not ok or len(data) < 16:
            return None, "Mode Sense 2A unavailable"
        bd_len = struct.unpack(">H", data[6:8])[0]
        p_off = 8 + bd_len
        if p_off + 8 <= len(data) and (data[p_off] & 0x3F) == 0x2A:
            cap_byte5 = data[p_off + 5]
            c2_adv = bool(cap_byte5 & 0x10)
            cdda_acc = bool(cap_byte5 & 0x02)
            return c2_adv, f"Page 2A: C2={'Yes' if c2_adv else 'No'}, AccurateStream={'Yes' if cdda_acc else 'No'}"
    except OSError as exc:
        return None, f"Mode Sense 2A failed ({exc})"
    return None, "Mode Sense 2A failed"


def _read_sectors_sgio_c2(
    fd, lba: int, n_sectors: int, c2_cfg: dict
) -> list[tuple[bytes, bytes]]:
    """Read n_sectors via SCSI READ CD (0xBE) with hardware C2 error pointers (Linux SG_IO or Win32 SPTD)."""
    b1 = c2_cfg["byte1"]
    b9 = c2_cfg["byte9"]
    sec_stride = c2_cfg["sector_stride"]
    c2_off = c2_cfg["c2_offset"]

    cdb = struct.pack(
        ">BBiBBBBBB",
        0xBE,
        b1,
        int(lba),
        (n_sectors >> 16) & 0xFF,
        (n_sectors >> 8) & 0xFF,
        n_sectors & 0xFF,
        b9,
        0x00,
        0x00,
    )
    rx_len = n_sectors * sec_stride
    ok, raw, sense = _scsi_exec(fd, cdb, rx_len, timeout_ms=15000)
    if not ok or len(raw) < rx_len:
        sk = (sense[2] & 0x0F) if len(sense) >= 3 else -1
        asc = sense[12] if len(sense) >= 13 else 0
        ascq = sense[13] if len(sense) >= 14 else 0
        transport = "Win32 SPTD" if os.name == "nt" else "SG_IO"
        raise OSError(
            f"{transport} READ CD C2 failed at LBA {lba} (len={len(raw)}/{rx_len}, sense={sk:X}/{asc:02X}/{ascq:02X})"
        )

    out: list[tuple[bytes, bytes]] = []
    for j in range(n_sectors):
        base = j * sec_stride
        audio = raw[base : base + CD_FRAMESIZE_RAW]
        c2 = raw[base + c2_off : base + c2_off + C2_BYTES_PER_SECTOR]
        out.append((audio, c2))
    return out


def probe_drive_c2_support(device: str, test_lba: int = 0) -> dict:
    """Probe optical drive for live SCSI READ CD (0xBE) hardware C2 error pointer support."""
    result = {
        "supported": False,
        "byte1": 0x04,
        "byte9": 0x12,
        "sector_stride": 2646,
        "c2_offset": CD_FRAMESIZE_RAW,
        "mode_label": "Unsupported",
        "detail": "",
    }
    is_win = os.name == "nt"
    if is_win:
        win_open = globals().get("_win_cd_open")
        win_close = globals().get("_win_cd_close")
        if not callable(win_open) or not callable(win_close):
            result["detail"] = "Win32 SCSI pass-through unavailable"
            return result
        try:
            fd = win_open(device, write_access=True)
        except OSError as exc:
            result["detail"] = str(exc)
            return result
    else:
        if not HAS_FCNTL or not os.path.exists(device):
            result["detail"] = "Linux SG_IO unavailable"
            return result
        try:
            fd = os.open(device, os.O_RDONLY | os.O_NONBLOCK)
        except OSError as exc:
            result["detail"] = f"Open failed: {exc.strerror or exc}"
            return result

    try:
        ms_c2, ms_note = _probe_mode_sense_c2(fd)
        if ms_c2 is False:
            result["detail"] = f"Drive Mode Sense 0x2A reports C2 pointers unsupported ({ms_note})"
            return result
        variants = (
            (0x04, 0x12, 2646, 2352, "0x12 (294B C2)"),
            (0x04, 0xFA, 2646, 2352, "0xFA (294B C2)"),
            (0x00, 0x12, 2646, 2352, "0x12/Any (294B C2)"),
            (0x04, 0x14, 2648, 2354, "0x14 (296B Blk+C2)"),
            (0x04, 0xFC, 2648, 2354, "0xFC (296B Blk+C2)"),
        )
        last_err = ""
        for b1, b9, stride, c2_off, label in variants:
            cfg = {"byte1": b1, "byte9": b9, "sector_stride": stride, "c2_offset": c2_off}
            try:
                pairs = _read_sectors_sgio_c2(fd, test_lba, 1, cfg)
                if len(pairs) == 1 and len(pairs[0][0]) == CD_FRAMESIZE_RAW and len(pairs[0][1]) == C2_BYTES_PER_SECTOR:
                    result.update(cfg)
                    result["supported"] = True
                    result["mode_label"] = label
                    transport = "Win32 SPTD" if is_win else "SG_IO"
                    result["detail"] = f"Active {transport} {label} ({ms_note})"
                    return result
            except OSError as exc:
                last_err = str(exc)
                if isinstance(exc, (PermissionError, TimeoutError)):
                    result["detail"] = last_err
                    return result
                continue
        suffix = f"; last error: {last_err}" if last_err else ""
        result["detail"] = f"Drive/bridge rejected READ CD C2 ({ms_note}{suffix})"
    finally:
        if is_win:
            win_close(fd)
        else:
            os.close(fd)
    return result


def _assemble_sector_with_c2(reads_with_c2: list[tuple[bytes, bytes]]) -> tuple[bytes, int, bool]:
    """
    Assemble the cleanest 2352-byte sector from multiple (audio, c2_mask) reads.
    Returns (assembled_audio, unresolved_c2_bytes, used_c2_stitch).
    """
    # Fast path: any single read with zero C2 errors that matches another clean read
    zero_c2 = b"\x00" * C2_BYTES_PER_SECTOR
    clean_reads = [a for a, c2 in reads_with_c2 if c2 == zero_c2]
    if len(clean_reads) >= 2:
        counts: dict[bytes, int] = {}
        for a in clean_reads:
            counts[a] = counts.get(a, 0) + 1
            if counts[a] >= 2:
                return a, 0, False

    aud_u8 = np.stack([np.frombuffer(a, dtype=np.uint8) for a, _ in reads_with_c2], axis=0)  # (K, 2352)
    c2_bits = np.stack(
        [np.unpackbits(np.frombuffer(c2, dtype=np.uint8), bitorder="big") for _, c2 in reads_with_c2],
        axis=0,
    )  # (K, 2352): 0=clean, 1=C2 error

    clean_mask = (c2_bits == 0)
    clean_cnt = clean_mask.sum(axis=0)
    out_u8 = np.empty(CD_FRAMESIZE_RAW, dtype=np.uint8)

    # 1. Bytes with >=1 C2-clean pass: pick clean consensus (fast vectorized path for all agreeing clean reads)
    first_clean = np.argmax(clean_mask, axis=0)
    has_clean = clean_cnt >= 1
    out_u8[has_clean] = aud_u8[first_clean[has_clean], np.flatnonzero(has_clean)]

    # Check if any byte with >=2 clean passes has disagreement among its clean passes
    multi_clean_idx = np.flatnonzero(clean_cnt >= 2)
    if multi_clean_idx.size > 0:
        for b_idx in multi_clean_idx.tolist():
            vals = aud_u8[clean_mask[:, b_idx], b_idx]
            if not np.all(vals == vals[0]):
                u_vals, u_cnts = np.unique(vals, return_counts=True)
                out_u8[b_idx] = u_vals[int(np.argmax(u_cnts))]

    # 2. Bytes flagged C2-bad in EVERY pass: fall back to int16 consensus across all passes
    dirty_idx = np.flatnonzero(~has_clean)
    unresolved = int(dirty_idx.size)
    if unresolved > 0:
        cons_bytes = _consensus_sector_bytes([a for a, _ in reads_with_c2])
        cons_u8 = np.frombuffer(cons_bytes, dtype=np.uint8)
        out_u8[dirty_idx] = cons_u8[dirty_idx]

    used_stitch = (len(clean_reads) == 0) and (unresolved < CD_FRAMESIZE_RAW)
    return out_u8.tobytes(), unresolved, used_stitch


# ---------------------------------------------------------------------------
# CUETools Database (CTDB) Verification & GF(2^16) Reed-Solomon Repair Engine
# ---------------------------------------------------------------------------

def _gf2_matrix_times(mat: list[int], vec: int) -> int:
    s = 0
    idx = 0
    while vec:
        if vec & 1:
            s ^= mat[idx]
        vec >>= 1
        idx += 1
    return s


def _gf2_matrix_square(mat: list[int]) -> list[int]:
    return [_gf2_matrix_times(mat, row) for row in mat]


def _crc32_zero_matrix(len2: int) -> list[int]:
    """32x32 GF(2) operator for advancing an IEEE CRC32 by len2 zero bytes."""
    odd = [0xEDB88320] + [1 << (i - 1) for i in range(1, 32)]
    even = _gf2_matrix_square(odd)   # 2 bits
    odd = _gf2_matrix_square(even)   # 4 bits
    step = _gf2_matrix_square(odd)   # 8 bits = 1 byte
    res = [1 << i for i in range(32)]
    n = int(len2)
    while n > 0:
        if n & 1:
            res = [_gf2_matrix_times(step, row) for row in res]
        step = _gf2_matrix_square(step)
        n >>= 1
    return res


def crc32_combine(crc1: int, crc2: int, len2: int, pre_mat: list[int] | None = None) -> int:
    if len2 <= 0:
        return crc1 & 0xFFFFFFFF
    mat = pre_mat if pre_mat is not None else _crc32_zero_matrix(len2)
    return (_gf2_matrix_times(mat, crc1 & 0xFFFFFFFF) ^ (crc2 & 0xFFFFFFFF)) & 0xFFFFFFFF


class Galois16:
    """GF(2^16) arithmetic with primitive polynomial 0x1100B (CUETools / PAR2 standard)."""

    POLY = 0x1100B
    _instance = None

    @classmethod
    def get(cls):
        if cls._instance is None:
            cls._instance = cls()
        return cls._instance

    def __init__(self):
        exp = np.zeros(131072, dtype=np.uint16)
        log = np.zeros(65536, dtype=np.int32)
        x = 1
        for i in range(65535):
            exp[i] = x
            exp[i + 65535] = x
            log[x] = i
            x <<= 1
            if x & 0x10000:
                x ^= self.POLY
        self.exp = exp
        self.log = log

    def mul(self, a: int, b: int) -> int:
        if a == 0 or b == 0:
            return 0
        return int(self.exp[int(self.log[a]) + int(self.log[b])])

    def inv(self, a: int) -> int:
        if a == 0:
            raise ZeroDivisionError("GF(2^16) zero inverse")
        return int(self.exp[65535 - int(self.log[a])])

    def pow(self, a: int, p: int) -> int:
        if p == 0:
            return 1
        if a == 0:
            return 0
        return int(self.exp[(int(self.log[a]) * (p % 65535)) % 65535])

    def mul_vec(self, vec_u16: np.ndarray, scalar: int) -> np.ndarray:
        if scalar == 0:
            return np.zeros_like(vec_u16)
        if scalar == 1:
            return vec_u16.copy()
        ls = int(self.log[scalar])
        out = np.zeros_like(vec_u16)
        nz = vec_u16 != 0
        out[nz] = self.exp[self.log[vec_u16[nz]] + ls]
        return out

    def solve_vandermonde(self, roots: list[int], syndromes: list[int]) -> list[int] | None:
        """Solve sum_j E_j * roots[j]^k = syndromes[k] (k=0..e-1) and verify remaining check syndromes."""
        e = len(roots)
        if e == 0:
            return []
        if e > len(syndromes):
            return None
        # Build augmented e x (e+1) matrix
        M = [[0] * (e + 1) for _ in range(e)]
        for k in range(e):
            for j in range(e):
                M[k][j] = self.pow(roots[j], k)
            M[k][e] = syndromes[k]
        # Gaussian elimination over GF(2^16)
        for col in range(e):
            piv = -1
            for r in range(col, e):
                if M[r][col] != 0:
                    piv = r
                    break
            if piv == -1:
                return None
            if piv != col:
                M[col], M[piv] = M[piv], M[col]
            inv_p = self.inv(M[col][col])
            for c in range(col, e + 1):
                M[col][c] = self.mul(M[col][c], inv_p)
            for r in range(e):
                if r != col and M[r][col] != 0:
                    f = M[r][col]
                    for c in range(col, e + 1):
                        M[r][c] ^= self.mul(f, M[col][c])
        errs = [M[r][e] for r in range(e)]
        # Verify all remaining syndromes (k = e .. npar-1)
        for k in range(e, len(syndromes)):
            chk = 0
            for j in range(e):
                chk ^= self.mul(errs[j], self.pow(roots[j], k))
            if chk != syndromes[k]:
                return None
        return errs

    def berlekamp_massey(self, syndromes: list[int]) -> list[int]:
        """Compute error locator polynomial C(x) from syndrome sequence."""
        n = len(syndromes)
        C = [1]
        B = [1]
        L = 0
        m = 1
        b = 1
        for k in range(n):
            d = syndromes[k]
            for i in range(1, L + 1):
                d ^= self.mul(C[i], syndromes[k - i])
            if d == 0:
                m += 1
            else:
                T = list(C)
                coef = self.mul(d, self.inv(b))
                if len(C) < len(B) + m:
                    C.extend([0] * (len(B) + m - len(C)))
                for i, bv in enumerate(B):
                    C[i + m] ^= self.mul(coef, bv)
                if 2 * L <= k:
                    L = k + 1 - L
                    B = T
                    b = d
                    m = 1
                else:
                    m += 1
        return C[: L + 1]

    def chien_search(self, locator: list[int], n_strides: int, reverse_exp: bool = True) -> list[int]:
        """Vectorized Chien search over all n_strides positions in GF(2^16)."""
        L = len(locator) - 1
        if L <= 0:
            return []
        idx = np.arange(n_strides, dtype=np.int32)
        exps = (n_strides - 1 - idx) if reverse_exp else idx
        # Evaluate Lambda(alpha^{-exp}) == 0
        inv_exps = (65535 - (exps % 65535)) % 65535
        acc = np.full(n_strides, locator[0], dtype=np.uint16)
        for deg in range(1, L + 1):
            c = locator[deg]
            if c == 0:
                continue
            lc = int(self.log[c])
            p_idx = (inv_exps * deg) % 65535
            acc ^= self.exp[lc + p_idx]
        hits = np.flatnonzero(acc == 0)
        return hits.tolist()


def _init_ctdb_gf16():
    gf = Galois16.get()
    return gf.exp, gf.log


def _norm_crc_hex(val) -> str:
    if isinstance(val, int):
        return f"{val & 0xFFFFFFFF:08X}"
    s = str(val or "").strip().upper()
    if s.startswith("0X"):
        s = s[2:]
    if not s or not re.fullmatch(r"[0-9A-F]{1,8}", s):
        return ""
    return s.zfill(8)


def _validate_ctdb_parity_url(raw_url: str) -> str:
    s = str(raw_url or "").strip()
    if not s or s in ("0", "1", "true", "True", "false", "False"):
        return ""
    resolved = urllib.parse.urljoin("https://db.cuetools.net/", s)
    try:
        _validate_http_url(resolved, allowed_hosts=("db.cuetools.net",), require_https=True)
    except ValueError:
        return ""
    return resolved


def query_ctdb(ctdb_toc: str, fuzzy: bool = True) -> dict:
    """Query CUETools Database (https://db.cuetools.net) with TOC/XML/URL validation."""
    toc_clean = str(ctdb_toc or "").strip()
    if not re.fullmatch(r"-?\d+(?::-?\d+)+", toc_clean) or len(toc_clean) > 2048:
        raise ValueError(f"Invalid CTDB TOC string: '{toc_clean[:64]}'")
    params = {
        "version": "3",
        "ctdb": "1",
        "metadata": "extensive",
        "fuzzy": "1" if fuzzy else "0",
        "toc": toc_clean,
    }
    url = "https://db.cuetools.net/lookup2.php?" + urllib.parse.urlencode(params)
    raw = http_get_bytes(
        url,
        timeout=12.0,
        accept="application/xml, text/xml, */*",
        max_bytes=4 * 1024 * 1024,
        allowed_hosts=("db.cuetools.net",),
        require_https=True,
    )
    upper_head = raw[:8192].upper()
    if b"<!DOCTYPE" in upper_head or b"<!ENTITY" in upper_head:
        raise ValueError("Rejected CTDB XML response containing DTD/entity declarations.")
    root = ET.fromstring(raw)

    def _tag(el) -> str:
        return el.tag.split("}")[-1].lower()

    entries = []
    metadata_list = []
    total_conf = 0

    for el in root.iter():
        t = _tag(el)
        if t == "entry":
            crc_hex = _norm_crc_hex(el.attrib.get("crc32"))
            if not crc_hex:
                continue
            conf = max(0, int(el.attrib.get("confidence") or 0))
            total_conf += conf
            tcrcs_raw = (el.attrib.get("trackcrcs") or "").strip()
            track_crcs = [_norm_crc_hex(c) for c in tcrcs_raw.split()] if tcrcs_raw else []
            if any(not c for c in track_crcs):
                continue
            syn_b64 = (el.attrib.get("syndrome") or "").strip()
            syn_words = []
            if syn_b64:
                try:
                    sb = base64.b64decode(syn_b64)
                    if len(sb) >= 2 and len(sb) % 2 == 0:
                        syn_words = list(struct.unpack(f"<{len(sb) // 2}H", sb))
                except Exception:
                    pass
            parity_attr = (el.attrib.get("parity") or "").strip()
            hasparity_attr = (el.attrib.get("hasparity") or "").strip()
            parity_url = _validate_ctdb_parity_url(parity_attr)
            if not parity_url and hasparity_attr.startswith(("http://", "https://", "/")):
                parity_url = _validate_ctdb_parity_url(hasparity_attr)
            npar = int(el.attrib.get("npar") or len(syn_words) or 8)
            stride = int(el.attrib.get("stride") or 5880)
            if npar < 1 or npar > 64 or stride < 64 or stride > 65536:
                continue
            entries.append({
                "id": el.attrib.get("id", ""),
                "confidence": conf,
                "crc32": crc_hex,
                "track_crcs": track_crcs,
                "stride": stride,
                "npar": npar,
                "syndrome": syn_words,
                "parity_url": parity_url,
                "has_parity": parity_url if parity_url else "",
                "toc": el.attrib.get("toc", ""),
            })
        elif t == "metadata":
            md = {
                "source": el.attrib.get("source", "CTDB"),
                "artist": el.attrib.get("artist", ""),
                "album": el.attrib.get("album", ""),
                "year": (el.attrib.get("year") or "")[:4],
                "tracks": [],
                "art_urls": [],
            }
            for child in el:
                ct = _tag(child)
                if ct == "track":
                    md["tracks"].append(child.attrib.get("name", ""))
                elif ct == "coverart":
                    uri = (child.attrib.get("uri") or "").strip()
                    if uri:
                        try:
                            _validate_http_url(uri)
                            md["art_urls"].append(uri)
                        except ValueError:
                            pass
            if md["artist"] or md["album"] or md["tracks"]:
                metadata_list.append(md)

    entries.sort(key=lambda e: e["confidence"], reverse=True)
    return {
        "toc": toc_clean,
        "entries": entries,
        "total_confidence": total_conf,
        "metadata": metadata_list,
    }


def _load_disc_pcm_bytearray(
    track_wav_paths: list[str], cancel_event: threading.Event | None = None
) -> tuple[bytearray, list[tuple[int, int]]]:
    """Stream all track WAVs into a single pre-sized bytearray without duplicate track buffers."""
    spans: list[tuple[int, int]] = []
    total_bytes = 0
    frame_counts: list[int] = []
    for p in track_wav_paths:
        if cancel_event is not None and cancel_event.is_set():
            raise RuntimeError("CTDB operation cancelled.")
        with wave.open(p, "rb") as wf:
            if wf.getnchannels() != 2 or wf.getsampwidth() != 2 or wf.getframerate() != 44100:
                raise ValueError(f"CTDB requires 44.1 kHz 16-bit stereo PCM WAV: {p}")
            nf = wf.getnframes()
            nb = nf * 4
            spans.append((total_bytes, total_bytes + nb))
            frame_counts.append(nf)
            total_bytes += nb

    disc_buf = bytearray(total_bytes)
    mv = memoryview(disc_buf)
    for p, (s_b, _e_b), nf in zip(track_wav_paths, spans, frame_counts):
        pos = s_b
        rem = nf
        with wave.open(p, "rb") as wf:
            while rem > 0:
                if cancel_event is not None and cancel_event.is_set():
                    raise RuntimeError("CTDB operation cancelled.")
                step = min(65536, rem)
                chunk = wf.readframes(step)
                if not chunk:
                    break
                mv[pos : pos + len(chunk)] = chunk
                pos += len(chunk)
                rem -= len(chunk) // 4
    return disc_buf, spans


def _crc32_shifted_window(mv: memoryview, total_bytes: int, start_b: int, end_b: int) -> str:
    length = end_b - start_b
    if length <= 0:
        return f"{zlib.crc32(b'') & 0xFFFFFFFF:08X}"
    crc = 0
    pad_l = max(0, min(length, -start_b))
    if pad_l > 0:
        z = b"\x00" * min(65536, pad_l)
        rem = pad_l
        while rem > 0:
            step = min(len(z), rem)
            crc = zlib.crc32(z[:step], crc)
            rem -= step
    mid_s = max(0, start_b)
    mid_e = min(total_bytes, end_b)
    if mid_e > mid_s:
        crc = zlib.crc32(mv[mid_s:mid_e], crc)
    pad_r = max(0, length - pad_l - max(0, mid_e - mid_s))
    if pad_r > 0:
        z = b"\x00" * min(65536, pad_r)
        rem = pad_r
        while rem > 0:
            step = min(len(z), rem)
            crc = zlib.crc32(z[:step], crc)
            rem -= step
    return f"{crc & 0xFFFFFFFF:08X}"


def _ctdb_trim_bounds(total_samples: int, stride_samples: int = 2940) -> tuple[int, int]:
    """Return canonical CUETools (prefix_samples, suffix_samples) for a disc and stride."""
    s = max(1, int(stride_samples or 2940))
    return s, s + (max(0, int(total_samples)) % s)


def _compute_shifted_disc_crcs(
    disc_pcm: bytes | bytearray | memoryview,
    track_byte_spans: list[tuple[int, int]],
    offset_samples: int,
    trim_samples: int = 2940,
    suffix_samples: int | None = None,
) -> tuple[str, list[str]]:
    """Compute CTDB whole-disc CRC32 and per-track CRC32s zero-copy over memoryview."""
    mv = disc_pcm if isinstance(disc_pcm, memoryview) else memoryview(disc_pcm)
    total_bytes = len(mv)
    total_samples = total_bytes // 4
    pre_s, default_suf_s = _ctdb_trim_bounds(total_samples, trim_samples)
    suf_s = default_suf_s if suffix_samples is None else max(1, int(suffix_samples))
    lead_b = pre_s * 4
    tail_b = suf_s * 4
    off_b = int(offset_samples) * 4

    disc_crc = _crc32_shifted_window(mv, total_bytes, lead_b + off_b, total_bytes - tail_b + off_b)
    trk_crcs = []
    n_t = len(track_byte_spans)
    for idx, (s_b, e_b) in enumerate(track_byte_spans):
        t_start = (s_b + lead_b) if idx == 0 else s_b
        t_end = (e_b - tail_b) if idx == n_t - 1 else e_b
        trk_crcs.append(_crc32_shifted_window(mv, total_bytes, t_start + off_b, t_end + off_b))
    return disc_crc, trk_crcs


def _normalize_ctdb_entry(raw_ent: dict) -> dict | None:
    dcrc = _norm_crc_hex(raw_ent.get("crc32"))
    if not dcrc:
        return None
    tcrcs = [_norm_crc_hex(c) for c in (raw_ent.get("track_crcs") or [])]
    if any(not c for c in tcrcs):
        return None
    out = dict(raw_ent)
    out["crc32"] = dcrc
    out["track_crcs"] = tcrcs
    out["stride"] = int(raw_ent.get("stride") or 5880)
    out["npar"] = int(raw_ent.get("npar") or 8)
    p_url = str(raw_ent.get("parity_url") or raw_ent.get("has_parity") or "").strip()
    valid_p = _validate_ctdb_parity_url(p_url)
    out["parity_url"] = valid_p
    out["has_parity"] = valid_p if valid_p else bool(raw_ent.get("parity_bytes_inline"))
    return out


def _ctdb_find_offset_via_syndrome(
    mv: memoryview,
    ent: dict,
    max_scan_offset: int,
    cancel_event: threading.Event | None = None,
) -> tuple[int, int] | None:
    """CUETools CDRepairEncode.FindOffset: locate drive offset from XML lane-0 syndrome when all tracks have errors."""
    syn_b64 = str(ent.get("syndrome_b64") or "").strip()
    if not syn_b64:
        return None
    try:
        syn_raw = base64.b64decode(syn_b64)
    except Exception:
        return None
    npar = int(ent.get("npar") or 8)
    if len(syn_raw) < npar * 2 or npar < 2:
        return None
    syn2 = np.frombuffer(syn_raw[: npar * 2], dtype="<u2")
    total_bytes = len(mv)
    total_samples = total_bytes // 4
    stride_s = int(ent.get("stride") or 5880)
    pre_s, suf_s = _ctdb_trim_bounds(total_samples, stride_s)
    n_strides = (total_samples - pre_s - suf_s) // stride_s
    if n_strides < 1 or n_strides >= 65535:
        return None
    stride_b = stride_s * 4
    body_b = n_strides * stride_b
    gf = Galois16.get()
    exp_tbl, log_tbl = gf.exp, gf.log
    idx_arr = np.arange(n_strides, dtype=np.int32)
    exps = n_strides - 1 - idx_arr
    inv_exps = (65535 - (exps % 65535)) % 65535

    best_off = None
    best_errs = (npar // 2) + 1
    scan_lim = min(int(max_scan_offset), stride_s - 1)
    disc_u8 = np.frombuffer(mv, dtype=np.uint8)

    for off in range(-scan_lim, scan_lim + 1):
        if (off & 63) == 0 and cancel_event is not None and cancel_event.is_set():
            raise RuntimeError("CTDB verification cancelled.")
        start_b = (pre_s + off) * 4
        end_b = start_b + body_b
        if start_b >= 0 and end_b <= total_bytes:
            lane0 = np.ndarray((n_strides,), dtype="<u2", buffer=mv, offset=start_b, strides=(stride_b,))
        else:
            lane0 = np.zeros(n_strides, dtype=np.uint16)
            v0 = max(0, (-start_b + stride_b - 1) // stride_b)
            v1 = min(n_strides, (total_bytes - 2 - start_b) // stride_b + 1)
            if v1 > v0:
                lane0[v0:v1] = np.ndarray((v1 - v0,), dtype="<u2", buffer=disc_u8, offset=start_b + v0 * stride_b, strides=(stride_b,))
        s_vec = []
        any_err = False
        for k in range(npar):
            if k == 0:
                acc = int(np.bitwise_xor.reduce(lane0))
            else:
                acc = 0
                for val in lane0.tolist():
                    if acc:
                        acc = int(exp_tbl[int(log_tbl[acc]) + k])
                    acc ^= int(val)
            d_k = acc ^ int(syn2[k])
            if d_k:
                any_err = True
            s_vec.append(d_k)
        if not any_err:
            return off, 0
        loc = gf.berlekamp_massey(s_vec)
        err_cnt = len(loc) - 1
        if 1 <= err_cnt < best_errs:
            acc_arr = np.full(n_strides, loc[0], dtype=np.uint16)
            for deg in range(1, len(loc)):
                c_val = loc[deg]
                if c_val:
                    acc_arr ^= exp_tbl[int(log_tbl[c_val]) + ((inv_exps * deg) % 65535)]
            if int(np.count_nonzero(acc_arr == 0)) == err_cnt:
                best_off = off
                best_errs = err_cnt
                if err_cnt == 1:
                    break
    return (best_off, best_errs) if best_off is not None else None


def ctdb_verify_disc(
    track_wav_paths: list[str],
    ctdb_data: dict,
    max_scan_offset: int = 1200,
    cancel_event: threading.Event | None = None,
) -> dict:
    """Verify a ripped Audio CD against CTDB entries requiring BOTH disc and per-track CRC32 match."""
    raw_entries = ctdb_data.get("entries") or []
    entries = [ne for e in raw_entries if (ne := _normalize_ctdb_entry(e)) is not None]
    total_conf = int(ctdb_data.get("total_confidence") or 0)
    if not entries:
        return {
            "status": "Not Found in CTDB",
            "verified": False,
            "entry": None,
            "offset": 0,
            "confidence": 0,
            "total_confidence": 0,
            "track_matches": [],
            "mismatched_tracks": [],
        }

    disc_buf, track_spans = _load_disc_pcm_bytearray(track_wav_paths, cancel_event=cancel_event)
    mv = memoryview(disc_buf)
    total_bytes = len(disc_buf)
    total_samples = total_bytes // 4
    n_t = len(track_spans)

    strides_to_check: list[int] = []
    for ent in entries:
        st_s = int(ent.get("stride") or 5880)
        if st_s > 0 and st_s not in strides_to_check:
            strides_to_check.append(st_s)
    for fallback_s in (2940, 5880):
        if fallback_s not in strides_to_check:
            strides_to_check.append(fallback_s)

    disc_crc_to_entries: dict[str, list[dict]] = {}
    for ent in entries:
        disc_crc_to_entries.setdefault(ent["crc32"], []).append(ent)

    def _strict_match(dcrc: str, tcrcs: list[str], off: int, stride_s: int) -> dict | None:
        for ent in disc_crc_to_entries.get(dcrc, ()):
            if len(ent["track_crcs"]) != n_t:
                continue
            if int(ent.get("stride") or stride_s) != stride_s:
                continue
            t_ok = [a == b for a, b in zip(tcrcs, ent["track_crcs"])]
            if all(t_ok):
                return {
                    "status": f"CTDB Verified ({ent['confidence']}/{total_conf}, offset {off:+d})",
                    "verified": True,
                    "entry": ent,
                    "offset": off,
                    "trim_samples": stride_s,
                    "confidence": ent["confidence"],
                    "total_confidence": total_conf,
                    "track_matches": t_ok,
                    "mismatched_tracks": [],
                    "disc_crc": dcrc,
                }
        return None

    common_offsets = (
        0, 6, 48, 102, 667, 12, 30, 98, 116, 120, 618, 690, 704, 738, 668, 676,
        -12, -24, -472, 4, 24, 96, 103, 594, 664, 685, 733, 1268,
    )
    for stride_s in strides_to_check:
        for off in common_offsets:
            if cancel_event is not None and cancel_event.is_set():
                raise RuntimeError("CTDB verification cancelled.")
            dcrc, tcrcs = _compute_shifted_disc_crcs(mv, track_spans, off, trim_samples=stride_s)
            hit = _strict_match(dcrc, tcrcs, off, stride_s)
            if hit is not None:
                return hit

    max_b = max(0, int(max_scan_offset)) * 4
    for stride_s in strides_to_check:
        pre_s, suf_s = _ctdb_trim_bounds(total_samples, stride_s)
        lead_b, tail_b = pre_s * 4, suf_s * 4
        core_start, core_end = lead_b + max_b, total_bytes - tail_b - max_b
        if core_end > core_start:
            core_crc = zlib.crc32(mv[core_start:core_end]) & 0xFFFFFFFF
            core_mat = _crc32_zero_matrix(core_end - core_start)
            for off in range(-max_scan_offset, max_scan_offset + 1):
                if (off & 63) == 0 and cancel_event is not None and cancel_event.is_set():
                    raise RuntimeError("CTDB verification cancelled.")
                ob = off * 4
                pre_crc = int(_crc32_shifted_window(mv, total_bytes, lead_b + ob, core_start), 16)
                suf_end = total_bytes - tail_b + ob
                c1 = crc32_combine(pre_crc, core_crc, core_end - core_start, pre_mat=core_mat)
                if suf_end <= total_bytes and core_end >= 0:
                    dcrc_int = zlib.crc32(mv[core_end:suf_end], c1) & 0xFFFFFFFF
                else:
                    suf_bytes = bytes(mv[core_end : min(total_bytes, suf_end)]) + (b"\x00" * max(0, suf_end - total_bytes))
                    dcrc_int = zlib.crc32(suf_bytes, c1) & 0xFFFFFFFF
                dcrc = f"{dcrc_int:08X}"
                if dcrc in disc_crc_to_entries:
                    _, tcrcs = _compute_shifted_disc_crcs(mv, track_spans, off, trim_samples=stride_s)
                    hit = _strict_match(dcrc, tcrcs, off, stride_s)
                    if hit is not None:
                        return hit

    candidate_offsets = set(common_offsets)
    if n_t >= 2:
        scan_tracks = sorted(range(1, n_t - 1), key=lambda i: track_spans[i][1] - track_spans[i][0])[:2] if n_t >= 3 else [0, 1]
        for stride_s in strides_to_check:
            pre_s, suf_s = _ctdb_trim_bounds(total_samples, stride_s)
            lead_b, tail_b = pre_s * 4, suf_s * 4
            for ti in scan_tracks:
                target_set = {
                    ent["track_crcs"][ti]
                    for ent in entries
                    if len(ent["track_crcs"]) == n_t and int(ent.get("stride") or stride_s) == stride_s
                }
                if not target_set:
                    continue
                s_b, e_b = track_spans[ti]
                win_s = (s_b + lead_b) if ti == 0 else s_b
                win_e = (e_b - tail_b) if ti == n_t - 1 else e_b
                c_s, c_e = win_s + max_b, win_e - max_b
                if c_e > c_s and win_s - max_b >= 0 and win_e + max_b <= total_bytes:
                    c_crc = zlib.crc32(mv[c_s:c_e]) & 0xFFFFFFFF
                    c_mat = _crc32_zero_matrix(c_e - c_s)
                    for off in range(-max_scan_offset, max_scan_offset + 1):
                        if (off & 63) == 0 and cancel_event is not None and cancel_event.is_set():
                            raise RuntimeError("CTDB verification cancelled.")
                        ob = off * 4
                        comb = crc32_combine(zlib.crc32(mv[win_s + ob : c_s]), c_crc, c_e - c_s, pre_mat=c_mat)
                        tc = f"{zlib.crc32(mv[c_e : win_e + ob], comb) & 0xFFFFFFFF:08X}"
                        if tc in target_set:
                            candidate_offsets.add(off)
                else:
                    for off in range(-max_scan_offset, max_scan_offset + 1):
                        if (off & 63) == 0 and cancel_event is not None and cancel_event.is_set():
                            raise RuntimeError("CTDB verification cancelled.")
                        tc = _crc32_shifted_window(mv, total_bytes, win_s + off * 4, win_e + off * 4)
                        if tc in target_set:
                            candidate_offsets.add(off)

    best_partial = None
    for ent in entries:
        if len(ent["track_crcs"]) != n_t:
            continue
        ent_stride = int(ent.get("stride") or 5880)
        for off in sorted(candidate_offsets):
            if cancel_event is not None and cancel_event.is_set():
                raise RuntimeError("CTDB verification cancelled.")
            dcrc, tcrcs = _compute_shifted_disc_crcs(mv, track_spans, off, trim_samples=ent_stride)
            if dcrc == ent["crc32"] and tcrcs == ent["track_crcs"]:
                return {
                    "status": f"CTDB Verified ({ent['confidence']}/{total_conf}, offset {off:+d})",
                    "verified": True,
                    "entry": ent,
                    "offset": off,
                    "trim_samples": ent_stride,
                    "confidence": ent["confidence"],
                    "total_confidence": total_conf,
                    "track_matches": [True] * n_t,
                    "mismatched_tracks": [],
                    "disc_crc": dcrc,
                }
            t_ok = [a == b for a, b in zip(tcrcs, ent["track_crcs"])]
            score = (sum(t_ok), int(dcrc == ent["crc32"]), ent["confidence"], -abs(off))
            if best_partial is None or score > best_partial[0]:
                best_partial = (score, ent, off, t_ok, dcrc)

    if best_partial is not None and (best_partial[0][0] > 0 or best_partial[0][1] > 0):
        _, ent, off, t_ok, dcrc = best_partial
        bad = [i + 1 for i, ok in enumerate(t_ok) if not ok] or list(range(1, n_t + 1))
        return {
            "status": f"CTDB Mismatch on track(s) {','.join(map(str, bad))} (offset {off:+d}, conf {ent['confidence']}/{total_conf})",
            "verified": False,
            "entry": ent,
            "offset": off,
            "trim_samples": int(ent.get("stride") or 5880),
            "confidence": ent["confidence"],
            "total_confidence": total_conf,
            "track_matches": [i + 1 not in bad for i in range(n_t)],
            "mismatched_tracks": bad,
            "disc_crc": dcrc,
        }

    for ent in entries:
        syn_hit = _ctdb_find_offset_via_syndrome(mv, ent, max_scan_offset, cancel_event=cancel_event)
        if syn_hit is not None:
            syn_off, _ = syn_hit
            ent_stride = int(ent.get("stride") or 5880)
            dcrc, tcrcs = _compute_shifted_disc_crcs(mv, track_spans, syn_off, trim_samples=ent_stride)
            t_ok = [a == b for a, b in zip(tcrcs, ent["track_crcs"])] if len(ent["track_crcs"]) == n_t else [False] * n_t
            bad = [i + 1 for i, ok in enumerate(t_ok) if not ok] or list(range(1, n_t + 1))
            return {
                "status": f"CTDB Mismatch on track(s) {','.join(map(str, bad))} (offset {syn_off:+d}, conf {ent['confidence']}/{total_conf})",
                "verified": False,
                "entry": ent,
                "offset": syn_off,
                "trim_samples": ent_stride,
                "confidence": ent["confidence"],
                "total_confidence": total_conf,
                "track_matches": t_ok,
                "mismatched_tracks": bad,
                "disc_crc": dcrc,
            }

    top_ent = entries[0]
    return {
        "status": f"CTDB Mismatch (0/{n_t} tracks matched; top entry conf {top_ent['confidence']}/{total_conf})",
        "verified": False,
        "entry": top_ent,
        "offset": 0,
        "trim_samples": int(top_ent.get("stride") or 5880),
        "confidence": top_ent["confidence"],
        "total_confidence": total_conf,
        "track_matches": [False] * n_t,
        "mismatched_tracks": list(range(1, n_t + 1)),
        "disc_crc": "",
    }


def _ctdb_compute_lane_syndromes(
    data_2d: np.ndarray,
    npar: int,
    gf: Galois16,
    cancel_event: threading.Event | None = None,
) -> np.ndarray:
    """Compute canonical CUETools GF(2^16) syndromes (shape (npar, n_lanes)) with descending root powers."""
    n_strides, n_lanes = data_2d.shape
    syn = np.zeros((npar, n_lanes), dtype=np.uint16)
    exp_tbl, log_tbl = gf.exp, gf.log
    for k in range(npar):
        if cancel_event is not None and cancel_event.is_set():
            raise RuntimeError("CTDB repair cancelled.")
        if k == 0:
            acc = np.zeros(n_lanes, dtype=np.uint16)
            for s in range(n_strides):
                acc ^= data_2d[s]
            syn[0] = acc
        else:
            acc = np.zeros(n_lanes, dtype=np.uint16)
            for s in range(n_strides):
                nz = acc != 0
                if np.any(nz):
                    acc[nz] = exp_tbl[log_tbl[acc[nz]] + k]
                acc ^= data_2d[s]
            syn[k] = acc
    return syn


def _map_bad_lbas_to_aligned_intervals(
    bad_lbas_disc: list[int],
    base_lba: int,
    read_offset_samples: int,
    ctdb_offset_samples: int,
) -> list[tuple[int, int]]:
    """Map physical CD bad LBAs to [start_byte, end_byte) in CTDB-aligned disc coordinates."""
    read_off_b = int(read_offset_samples) * 4
    ctdb_off_b = int(ctdb_offset_samples) * 4
    intervals = []
    for raw_lba in sorted({int(x) for x in (bad_lbas_disc or [])}):
        rel_sec = raw_lba - int(base_lba)
        disc_s = rel_sec * CD_FRAMESIZE_RAW - read_off_b
        aligned_s = disc_s - ctdb_off_b
        intervals.append((aligned_s, aligned_s + CD_FRAMESIZE_RAW))
    return intervals


def ctdb_repair_disc(
    track_wav_paths: list[str],
    ctdb_result: dict,
    bad_lbas_disc: list[int],
    progress_cb=None,
    track_start_lbas: list[int] | None = None,
    read_offset: int = 0,
    output_wav_paths: list[str] | None = None,
    cancel_event: threading.Event | None = None,
) -> dict:
    """
    Download CTDB v3 Reed-Solomon syndromes (Bytes2Syndrome) and perform canonical CUETools
    GF(2^16) C2-erasure + Berlekamp-Massey repair with strict whole-disc AND per-track CRC32 proof gate.
    """
    raw_ent = ctdb_result.get("entry")
    ent = _normalize_ctdb_entry(raw_ent) if isinstance(raw_ent, dict) else None
    if not ent or (not ent.get("parity_url") and not ent.get("parity_bytes_inline")):
        return {"repaired": False, "fixed_samples": 0, "message": "No downloadable CTDB parity for this pressing."}

    if output_wav_paths is not None and len(output_wav_paths) != len(track_wav_paths):
        raise ValueError("output_wav_paths length must match track_wav_paths.")

    if cancel_event is not None and cancel_event.is_set():
        raise RuntimeError("CTDB repair cancelled.")

    if ent.get("parity_bytes_inline"):
        parity_raw = bytes(ent["parity_bytes_inline"])
    else:
        if progress_cb:
            progress_cb(f"Downloading CTDB Reed-Solomon parity ({ent['npar']}x{ent['stride']})...")
        try:
            parity_raw = http_get_bytes(
                ent["parity_url"],
                timeout=15.0,
                max_bytes=32 * 1024 * 1024,
                allowed_hosts=("db.cuetools.net",),
                require_https=True,
            )
        except Exception as exc:
            if cancel_event is not None and cancel_event.is_set():
                raise RuntimeError("CTDB repair cancelled.") from exc
            return {"repaired": False, "fixed_samples": 0, "message": f"Parity download failed: {exc}"}

    if cancel_event is not None and cancel_event.is_set():
        raise RuntimeError("CTDB repair cancelled.")

    npar = int(ent["npar"] or 8)
    stride_stereo = int(ent["stride"] or 5880)
    lanes_per_stride = stride_stereo * 2
    expected_bytes = npar * lanes_per_stride * 2
    if len(parity_raw) != expected_bytes:
        return {
            "repaired": False,
            "fixed_samples": 0,
            "message": f"Unexpected CTDB parity size ({len(parity_raw)} bytes vs expected {expected_bytes}).",
        }

    ref_par = np.frombuffer(parity_raw, dtype="<u2").reshape(npar, lanes_per_stride)
    syn_b64 = str(ent.get("syndrome_b64") or "").strip()
    if syn_b64:
        try:
            syn0 = np.frombuffer(base64.b64decode(syn_b64)[: npar * 2], dtype="<u2")
        except Exception:
            syn0 = np.empty(0, dtype="<u2")
        if syn0.size == npar and not np.array_equal(ref_par[:, 0], syn0):
            return {
                "repaired": False,
                "fixed_samples": 0,
                "message": "Downloaded CTDB parity conflicts with XML entry lane-0 syndrome.",
            }

    disc_buf, track_spans = _load_disc_pcm_bytearray(track_wav_paths, cancel_event=cancel_event)
    total_bytes = len(disc_buf)
    total_samples = total_bytes // 4
    offset_s = int(ctdb_result.get("offset") or 0)
    off_b = offset_s * 4
    base_lba = int(track_start_lbas[0]) if track_start_lbas else 0

    pre_s, suf_s = _ctdb_trim_bounds(total_samples, stride_stereo)
    lead_b, tail_b = pre_s * 4, suf_s * 4
    stride_bytes = lanes_per_stride * 2
    avail = total_bytes - lead_b - tail_b
    if avail < stride_bytes or (avail % stride_bytes) != 0:
        return {"repaired": False, "fixed_samples": 0, "message": "Disc audio length is shorter than two CTDB strides."}
    n_strides = avail // stride_bytes
    if n_strides < 1 or n_strides >= 65535:
        return {"repaired": False, "fixed_samples": 0, "message": f"Unsupported CTDB stride count ({n_strides})."}
    body_end = lead_b + n_strides * stride_bytes

    aligned_bad_intervals = _map_bad_lbas_to_aligned_intervals(bad_lbas_disc, base_lba, read_offset, offset_s)
    if any(iv_s < lead_b or iv_e > body_end for iv_s, iv_e in aligned_bad_intervals):
        return {
            "repaired": False,
            "fixed_samples": 0,
            "message": "Read errors occurred in outer lead-in/lead-out outside CTDB parity coverage.",
        }

    aligned_buf = bytearray(total_bytes)
    if off_b == 0:
        aligned_buf[:] = disc_buf
    elif off_b > 0 and off_b < total_bytes:
        aligned_buf[: total_bytes - off_b] = memoryview(disc_buf)[off_b:]
    elif off_b < 0 and (-off_b) < total_bytes:
        aligned_buf[-off_b :] = memoryview(disc_buf)[: total_bytes + off_b]

    erasure_stride_set = set()
    for iv_s, iv_e in aligned_bad_intervals:
        first_st = (iv_s - lead_b) // stride_bytes
        last_st = (iv_e - 1 - lead_b) // stride_bytes
        for st in range(max(0, first_st), min(n_strides - 1, last_st) + 1):
            erasure_stride_set.add(st)
    erasure_strides = sorted(erasure_stride_set)

    if progress_cb:
        progress_cb("Solving GF(2^16) Reed-Solomon syndromes (C2-erasure + Berlekamp-Massey)...")

    gf = Galois16.get()
    work_orig = np.frombuffer(memoryview(aligned_buf)[lead_b:body_end], dtype="<u2").reshape(n_strides, lanes_per_stride)
    local_syn = _ctdb_compute_lane_syndromes(work_orig, npar, gf, cancel_event=cancel_event)
    delta_syn = local_syn ^ ref_par
    bad_lanes = np.flatnonzero(np.any(delta_syn != 0, axis=0))
    if bad_lanes.size == 0:
        return {"repaired": False, "fixed_samples": 0, "message": "CTDB parity matched interior lanes, but outer audio mismatched."}

    idx_arr = np.arange(n_strides, dtype=np.int32)
    exps = n_strides - 1 - idx_arr
    inv_exps = (65535 - (exps % 65535)) % 65535
    erasure_roots = [gf.pow(2, n_strides - 1 - p) for p in erasure_strides] if 0 < len(erasure_strides) <= npar else None

    applied_patches: list[tuple[int, int]] = []
    fixed_words = 0

    for lane_i, lane in enumerate(bad_lanes.tolist()):
        if (lane_i & 255) == 0 and cancel_event is not None and cancel_event.is_set():
            raise RuntimeError("CTDB repair cancelled.")
        s_vec = delta_syn[:, lane].tolist()
        pos_list = None
        err_vals = None

        if erasure_roots is not None:
            vals = gf.solve_vandermonde(erasure_roots, s_vec)
            if vals is not None:
                pos_list, err_vals = erasure_strides, vals

        if err_vals is None:
            loc = gf.berlekamp_massey(s_vec)
            if 1 <= len(loc) - 1 <= npar // 2:
                acc = np.full(n_strides, loc[0], dtype=np.uint16)
                for deg in range(1, len(loc)):
                    c_val = loc[deg]
                    if c_val:
                        acc ^= gf.exp[int(gf.log[c_val]) + ((inv_exps * deg) % 65535)]
                pos_hits = np.flatnonzero(acc == 0).tolist()
                if len(pos_hits) == len(loc) - 1:
                    roots = [gf.pow(2, int(exps[p])) for p in pos_hits]
                    vals = gf.solve_vandermonde(roots, s_vec)
                    if vals is not None:
                        pos_list, err_vals = pos_hits, vals

        if pos_list is None or err_vals is None:
            return {
                "repaired": False,
                "fixed_samples": 0,
                "message": f"Damage exceeds CTDB Reed-Solomon recovery capacity ({npar} parity symbols).",
            }

        for p_idx, e_val in zip(pos_list, err_vals):
            if e_val:
                aligned_byte_pos = lead_b + (p_idx * lanes_per_stride + lane) * 2
                orig_byte_pos = aligned_byte_pos + off_b
                if orig_byte_pos < 0 or orig_byte_pos + 2 > total_bytes:
                    return {
                        "repaired": False,
                        "fixed_samples": 0,
                        "message": "CTDB repair target sample lies outside ripped disc boundaries.",
                    }
                applied_patches.append((orig_byte_pos, int(e_val) & 0xFFFF))
                fixed_words += 1

    if fixed_words == 0:
        return {"repaired": False, "fixed_samples": 0, "message": "No correctable interior sample differences found."}

    for b_pos, word_xor in applied_patches:
        disc_buf[b_pos] ^= word_xor & 0xFF
        disc_buf[b_pos + 1] ^= (word_xor >> 8) & 0xFF

    dcrc, tcrcs = _compute_shifted_disc_crcs(
        memoryview(disc_buf), track_spans, offset_s, trim_samples=pre_s, suffix_samples=suf_s
    )
    disc_ok = (dcrc == ent["crc32"])
    tracks_ok = (len(ent["track_crcs"]) == len(tcrcs)) and (tcrcs == ent["track_crcs"])
    if not (disc_ok and tracks_ok):
        for b_pos, word_xor in reversed(applied_patches):
            disc_buf[b_pos] ^= word_xor & 0xFF
            disc_buf[b_pos + 1] ^= (word_xor >> 8) & 0xFF
        return {
            "repaired": False,
            "fixed_samples": 0,
            "message": "Post-repair whole-disc/per-track CRC32 proof gate did not match; changes rolled back.",
        }

    if cancel_event is not None and cancel_event.is_set():
        raise RuntimeError("CTDB repair cancelled.")

    dest_paths = output_wav_paths if output_wav_paths is not None else track_wav_paths
    mv_final = memoryview(disc_buf)
    written_tmp: list[tuple[str, str]] = []
    try:
        for dst_p, (s_b, e_b) in zip(dest_paths, track_spans):
            if cancel_event is not None and cancel_event.is_set():
                raise RuntimeError("CTDB repair cancelled.")
            os.makedirs(os.path.dirname(os.path.abspath(dst_p)), exist_ok=True)
            tmp_p = f"{dst_p}.ctdb-tmp-{os.getpid()}"
            written_tmp.append((tmp_p, dst_p))
            with wave.open(tmp_p, "wb") as wf:
                wf.setnchannels(2)
                wf.setsampwidth(2)
                wf.setframerate(44100)
                wf.writeframes(mv_final[s_b:e_b])
        for tmp_p, dst_p in written_tmp:
            os.replace(tmp_p, dst_p)
    except BaseException:
        for tmp_p, _dst_p in written_tmp:
            try:
                if os.path.exists(tmp_p):
                    os.remove(tmp_p)
            except OSError:
                pass
        raise

    return {
        "repaired": True,
        "fixed_samples": fixed_words,
        "message": f"CTDB RS Repaired {fixed_words} corrupted 16-bit samples (disc & per-track CRC32 verified: {dcrc})!",
    }


# ---------------------------------------------------------------------------
# Multi-Pass Cache-Defeating Error-Correcting CD Ripper (with C2 Pointers)
# ---------------------------------------------------------------------------

def _defeat_drive_cache(fd: int, current_lba: int, leadout_lba: int):
    """Force the optical drive pickup to seek >=12,000 sectors away to flush its RAM read-ahead cache."""
    if leadout_lba > 20000:
        target = (current_lba - 15000) if current_lba > 16000 else min(leadout_lba - 2, current_lba + 15000)
    else:
        target = 0 if current_lba > 2000 else max(0, leadout_lba - 2)
    if target == current_lba:
        return
    if os.name == "nt":
        try:
            _win_cd_read_raw(fd, target, 1)
        except OSError:
            pass
        return
    try:
        dummy = ctypes.create_string_buffer(CD_FRAMESIZE_RAW)
        ra = _CdromReadAudio()
        ra.addr.lba = int(target)
        ra.addr_format = CDROM_LBA
        ra.nframes = 1
        ra.buf = ctypes.addressof(dummy)
        fcntl.ioctl(fd, CDROMREADAUDIO, ra)
    except OSError:
        pass


def _read_sectors_raw(fd: int, lba: int, n_sectors: int) -> bytes:
    if os.name == "nt":
        return _win_cd_read_raw(fd, lba, n_sectors)
    buf = ctypes.create_string_buffer(n_sectors * CD_FRAMESIZE_RAW)
    ra = _CdromReadAudio()
    ra.addr.lba = int(lba)
    ra.addr_format = CDROM_LBA
    ra.nframes = int(n_sectors)
    ra.buf = ctypes.addressof(buf)
    fcntl.ioctl(fd, CDROMREADAUDIO, ra)
    return buf.raw[: n_sectors * CD_FRAMESIZE_RAW]


def _read_block_subchunked(
    fd: int,
    start_lba: int,
    n_sectors: int,
    chunk_size: int = 16,
    c2_cfg: dict | None = None,
    *,
    retry_subchunks: bool = True,
    cancel_event: threading.Event | None = None,
) -> tuple[list[bytes | None], list[bytes | None]]:
    """Read n_sectors into individual 2352B sectors + optional 294B hardware C2 pointer masks."""
    out_a: list[bytes | None] = [None] * n_sectors
    out_c2: list[bytes | None] = [None] * n_sectors
    use_c2 = bool(c2_cfg and c2_cfg.get("supported"))
    off = 0
    while off < n_sectors:
        if cancel_event is not None and cancel_event.is_set():
            raise RuntimeError("CD rip cancelled by user.")
        step = min(chunk_size, n_sectors - off)
        try:
            if use_c2:
                pairs = _read_sectors_sgio_c2(fd, start_lba + off, step, c2_cfg)
                if len(pairs) != step:
                    raise OSError(f"Short C2 sector read at LBA {start_lba + off} ({len(pairs)}/{step} sectors)")
                for j, (aud, c2) in enumerate(pairs):
                    if len(aud) != CD_FRAMESIZE_RAW or len(c2) != C2_BYTES_PER_SECTOR:
                        raise OSError(f"Short C2 sector payload at LBA {start_lba + off + j}")
                    out_a[off + j] = aud
                    out_c2[off + j] = c2
            else:
                blob = _read_sectors_raw(fd, start_lba + off, step)
                if len(blob) != step * CD_FRAMESIZE_RAW:
                    raise OSError(f"Short CD sector read at LBA {start_lba + off} ({len(blob)}/{step * CD_FRAMESIZE_RAW} bytes)")
                for j in range(step):
                    out_a[off + j] = blob[j * CD_FRAMESIZE_RAW : (j + 1) * CD_FRAMESIZE_RAW]
            off += step
        except OSError:
            if step > 1 and retry_subchunks:
                for j in range(step):
                    if cancel_event is not None and cancel_event.is_set():
                        raise RuntimeError("CD rip cancelled by user.")
                    try:
                        if use_c2:
                            pairs1 = _read_sectors_sgio_c2(fd, start_lba + off + j, 1, c2_cfg)
                            if len(pairs1) != 1:
                                raise OSError("Short single-sector C2 read")
                            aud, c2 = pairs1[0]
                            if len(aud) != CD_FRAMESIZE_RAW or len(c2) != C2_BYTES_PER_SECTOR:
                                raise OSError("Short single-sector C2 payload")
                            out_a[off + j], out_c2[off + j] = aud, c2
                        else:
                            cand = _read_sectors_raw(fd, start_lba + off + j, 1)
                            if len(cand) != CD_FRAMESIZE_RAW:
                                raise OSError("Short single-sector CD read")
                            out_a[off + j] = cand
                    except OSError:
                        out_a[off + j] = None
                        out_c2[off + j] = None
            else:
                for j in range(step):
                    out_a[off + j] = None
                    out_c2[off + j] = None
            off += step
    return out_a, out_c2


def _align_overlap_jitter(prev_last_sector: bytes, block_raw: bytes, n_sec: int, pre_ov: int) -> tuple[bytes, bool]:
    nom_byte = pre_ov * CD_FRAMESIZE_RAW
    expected_bytes = n_sec * CD_FRAMESIZE_RAW
    if pre_ov >= 1 and block_raw[nom_byte - CD_FRAMESIZE_RAW : nom_byte] == prev_last_sector:
        return block_raw[nom_byte : nom_byte + expected_bytes], False

    if pre_ov < 2 or len(block_raw) < (pre_ov + n_sec) * CD_FRAMESIZE_RAW:
        return block_raw[nom_byte : nom_byte + expected_bytes], False

    ref = np.frombuffer(prev_last_sector, dtype="<i2").reshape(-1, 2)
    ref_mono = (ref[:, 0].astype(np.int32) + ref[:, 1].astype(np.int32)) >> 1
    if float(np.mean(np.abs(ref_mono))) < 24.0:
        return block_raw[nom_byte : nom_byte + expected_bytes], False

    frames = np.frombuffer(block_raw, dtype="<i2").reshape(-1, 2)
    mono = (frames[:, 0].astype(np.int32) + frames[:, 1].astype(np.int32)) >> 1

    nom_frame = pre_ov * 588
    ref_start = nom_frame - 588
    max_shift = min(294, ref_start, len(frames) - (nom_frame + n_sec * 588))
    if max_shift < 4:
        return block_raw[nom_byte : nom_byte + expected_bytes], False

    zero_err = float(np.mean(np.abs(mono[ref_start : ref_start + 588] - ref_mono)))
    if zero_err < 1.0:
        return block_raw[nom_byte : nom_byte + expected_bytes], False

    search_slice = mono[ref_start - max_shift : ref_start + max_shift + 588]
    windows = sliding_window_view(search_slice, 588)
    errs = np.mean(np.abs(windows - ref_mono[None, :]), axis=1)
    best_idx = int(np.argmin(errs))
    best_err = float(errs[best_idx])
    delta = best_idx - max_shift

    if delta != 0 and best_err < zero_err * 0.25 and best_err < 120.0:
        aligned_start = nom_frame + delta
        return frames[aligned_start : aligned_start + n_sec * 588].tobytes(), True

    return block_raw[nom_byte : nom_byte + expected_bytes], False


def _consensus_sector_bytes(reads: list[bytes]) -> bytes:
    arr = np.stack([np.frombuffer(r, dtype="<i2") for r in reads], axis=0)
    K = arr.shape[0]
    med = np.rint(np.median(arr, axis=0)).astype(np.int16)
    if K >= 3:
        s = np.sort(arr, axis=0)
        out = med.copy()
        for idx in range(K - 1):
            eq = s[idx] == s[idx + 1]
            out = np.where(eq, s[idx], out)
        return out.astype("<i2").tobytes()
    return med.astype("<i2").tobytes()


def _conceal_missing_sectors(sectors: list[bytes | None], prev_good_sector: bytes | None) -> tuple[list[bytes], int]:
    n = len(sectors)
    concealed = 0
    out: list[bytes | None] = list(sectors)
    i = 0
    while i < n:
        if out[i] is not None:
            i += 1
            continue
        j = i
        while j < n and out[j] is None:
            j += 1
        gap_sectors = j - i
        concealed += gap_sectors

        if i > 0 and out[i - 1] is not None:
            start_frame = np.frombuffer(out[i - 1], dtype="<i2").reshape(-1, 2)[-1].astype(np.float32)
        elif prev_good_sector is not None:
            start_frame = np.frombuffer(prev_good_sector, dtype="<i2").reshape(-1, 2)[-1].astype(np.float32)
        else:
            start_frame = np.zeros(2, dtype=np.float32)

        if j < n and out[j] is not None:
            end_frame = np.frombuffer(out[j], dtype="<i2").reshape(-1, 2)[0].astype(np.float32)
        else:
            end_frame = np.zeros(2, dtype=np.float32)

        total_frames = gap_sectors * 588
        if gap_sectors <= 4:
            t = np.linspace(0.0, 1.0, total_frames + 2, dtype=np.float32)[1:-1, None]
            interp = np.rint(start_frame * (1.0 - t) + end_frame * t).astype("<i2")
        else:
            interp = np.zeros((total_frames, 2), dtype="<i2")
            fade = min(441, total_frames // 2)
            if fade > 0:
                ramp = np.linspace(1.0, 0.0, fade, dtype=np.float32)[:, None]
                interp[:fade] = np.rint(start_frame * ramp).astype("<i2")
                interp[-fade:] = np.rint(end_frame * ramp[::-1]).astype("<i2")

        raw_fill = interp.tobytes()
        for k in range(gap_sectors):
            out[i + k] = raw_fill[k * CD_FRAMESIZE_RAW : (k + 1) * CD_FRAMESIZE_RAW]
        i = j

    return [s for s in out if s is not None], concealed


def _rip_track_native_secure(
    device: str,
    start_lba: int,
    end_lba: int,
    leadout_lba: int,
    wav_out: str,
    ec_mode: str,
    cancel_event: threading.Event,
    c2_cfg: dict | None = None,
    read_offset: int = 0,
    progress_cb=None,
) -> dict:
    """Multi-pass overlap-aligned, cache-defeating Linux CDDA ripper with hardware C2 error pointers."""
    if not HAS_FCNTL and os.name != "nt":
        raise RuntimeError("Native CDDA reading requires Linux or Windows.")

    use_c2 = bool(c2_cfg and c2_cfg.get("supported"))
    is_burst = ec_mode.startswith("Burst")
    is_paranoid = ec_mode.startswith("Paranoid")
    # With active C2 pointers: Secure does 1 C2-checked pass (+ instant deep retry on any C2 bit); Paranoid does 2 C2 passes!
    if use_c2:
        min_passes = 1 if (is_burst or not is_paranoid) else 2
    else:
        min_passes = 1 if is_burst else (3 if is_paranoid else 2)

    max_retries = 0 if is_burst else (24 if is_paranoid else 12)
    block_sectors = 64 if is_burst else 96
    zero_c2 = b"\x00" * C2_BYTES_PER_SECTOR

    total = max(1, end_lba - start_lba)
    retries = jitter_fixes = consensus_fixes = concealed_sectors = 0
    c2_flagged_sectors = c2_stitched_sectors = c2_unresolved_sectors = 0
    bad_timestamps: list[str] = []
    bad_lbas: list[int] = []
    crc = 0

    fd = _win_cd_open(device, write_access=use_c2) if os.name == "nt" else os.open(device, os.O_RDONLY | os.O_NONBLOCK)
    try:
        # Handle optional drive read offset (in stereo samples) by expanding read range and slicing cleanly
        off_bytes = int(read_offset) * 4
        extra_pre_sec = max(0, (-read_offset + 587) // 588) if read_offset < 0 else 0
        extra_post_sec = max(0, (read_offset + 587) // 588) if read_offset > 0 else 0
        read_start = max(0, start_lba - extra_pre_sec)
        read_end = min(max(leadout_lba, end_lba), end_lba + extra_post_sec)

        raw_chunks = []
        lba = read_start
        prev_last_sector: bytes | None = None
        last_report = 0.0

        while lba < read_end:
            if cancel_event.is_set():
                raise RuntimeError("CD rip cancelled by user.")
            n_sec = min(block_sectors, read_end - lba)

            use_ov = (not is_burst) and (not use_c2) and (prev_last_sector is not None) and (lba - read_start >= 2)
            pre_ov = 2 if use_ov else 0
            post_ov = 1 if (use_ov and lba + n_sec < read_end) else 0

            p1_a, p1_c2 = _read_block_subchunked(
                fd, lba - pre_ov, pre_ov + n_sec + post_ov, c2_cfg=c2_cfg, retry_subchunks=(not is_burst), cancel_event=cancel_event
            )
            if use_ov and all(s is not None for s in p1_a):
                ab, hj = _align_overlap_jitter(prev_last_sector, b"".join(p1_a), n_sec, pre_ov)
                if hj:
                    jitter_fixes += 1
                p1_secs = [ab[k * CD_FRAMESIZE_RAW : (k + 1) * CD_FRAMESIZE_RAW] for k in range(n_sec)]
            else:
                p1_secs = p1_a[pre_ov : pre_ov + n_sec]
            p1_c2_secs = p1_c2[pre_ov : pre_ov + n_sec]

            pass_a: list[list[bytes | None]] = [p1_secs]
            pass_c2: list[list[bytes | None]] = [p1_c2_secs]

            for _p_idx in range(1, min_passes):
                if cancel_event.is_set():
                    raise RuntimeError("CD rip cancelled by user.")
                _defeat_drive_cache(fd, lba, leadout_lba)
                px_a, px_c2 = _read_block_subchunked(
                    fd, lba - pre_ov, pre_ov + n_sec + post_ov, c2_cfg=c2_cfg, retry_subchunks=(not is_burst), cancel_event=cancel_event
                )
                if use_ov and all(s is not None for s in px_a):
                    ab, hj = _align_overlap_jitter(prev_last_sector, b"".join(px_a), n_sec, pre_ov)
                    if hj:
                        jitter_fixes += 1
                    pass_a.append([ab[k * CD_FRAMESIZE_RAW : (k + 1) * CD_FRAMESIZE_RAW] for k in range(n_sec)])
                else:
                    pass_a.append(px_a[pre_ov : pre_ov + n_sec])
                pass_c2.append(px_c2[pre_ov : pre_ov + n_sec])

            final_secs: list[bytes | None] = [None] * n_sec
            for j in range(n_sec):
                sec_lba = lba + j

                if use_c2:
                    pairs = [(pass_a[p][j], pass_c2[p][j]) for p in range(len(pass_a)) if pass_a[p][j] is not None and pass_c2[p][j] is not None]
                    all_clean = (len(pairs) == min_passes) and all(c2 == zero_c2 for _, c2 in pairs)
                    all_match = (len(pairs) == min_passes) and all(a == pairs[0][0] for a, _ in pairs[1:])
                    if all_clean and all_match:
                        final_secs[j] = pairs[0][0]
                        continue

                    # Hardware C2 bit set or passes disagreed! Trigger cache-defeated single-sector C2 re-reads
                    c2_flagged_sectors += 1
                    req_clean = 2 if is_paranoid else 1
                    clean_counts: dict[bytes, int] = {}
                    for a, c2 in pairs:
                        if c2 == zero_c2:
                            clean_counts[a] = clean_counts.get(a, 0) + 1

                    resolved: bytes | None = None
                    for a_val, cnt in clean_counts.items():
                        if cnt >= req_clean:
                            resolved = a_val
                            break

                    for _attempt in range(max_retries):
                        if resolved is not None or cancel_event.is_set():
                            break
                        retries += 1
                        _defeat_drive_cache(fd, sec_lba, leadout_lba)
                        try:
                            aud, c2 = _read_sectors_sgio_c2(fd, sec_lba, 1, c2_cfg)[0]
                            pairs.append((aud, c2))
                            if c2 == zero_c2:
                                clean_counts[aud] = clean_counts.get(aud, 0) + 1
                                if clean_counts[aud] >= req_clean:
                                    resolved = aud
                                    break
                        except OSError:
                            continue

                    if resolved is not None:
                        final_secs[j] = resolved
                    elif pairs:
                        stitched, unres_bytes, used_stitch = _assemble_sector_with_c2(pairs)
                        final_secs[j] = stitched
                        if used_stitch:
                            c2_stitched_sectors += 1
                        if unres_bytes > 0:
                            c2_unresolved_sectors += 1
                            consensus_fixes += 1
                            bad_lbas.append(sec_lba)
                            sec_t = max(0.0, (sec_lba - start_lba) / 75.0)
                            bad_timestamps.append(f"{int(sec_t // 60):02d}:{sec_t % 60:05.2f}(C2:{unres_bytes}B)")
                    else:
                        final_secs[j] = None
                        bad_lbas.append(sec_lba)
                        sec_t = max(0.0, (sec_lba - start_lba) / 75.0)
                        bad_timestamps.append(f"{int(sec_t // 60):02d}:{sec_t % 60:05.2f}(EIO)")
                else:
                    s_reads = [pl[j] for pl in pass_a if pl[j] is not None]
                    if len(s_reads) == min_passes and all(r == s_reads[0] for r in s_reads[1:]):
                        final_secs[j] = s_reads[0]
                        continue

                    req_match = 3 if is_paranoid else 2
                    counts: dict[bytes, int] = {}
                    for r in s_reads:
                        counts[r] = counts.get(r, 0) + 1
                    resolved = next((rv for rv, cnt in counts.items() if cnt >= req_match), None)

                    for _attempt in range(max_retries):
                        if resolved is not None or cancel_event.is_set():
                            break
                        retries += 1
                        _defeat_drive_cache(fd, sec_lba, leadout_lba)
                        try:
                            cand = _read_sectors_raw(fd, sec_lba, 1)
                            s_reads.append(cand)
                            counts[cand] = counts.get(cand, 0) + 1
                            if counts[cand] >= req_match:
                                resolved = cand
                                break
                        except OSError:
                            continue

                    if resolved is not None:
                        final_secs[j] = resolved
                    elif len(s_reads) >= 3:
                        final_secs[j] = _consensus_sector_bytes(s_reads)
                        consensus_fixes += 1
                        bad_lbas.append(sec_lba)
                    elif len(s_reads) >= 1 and is_burst:
                        final_secs[j] = s_reads[0]
                    else:
                        final_secs[j] = None
                        bad_lbas.append(sec_lba)
                        sec_t = max(0.0, (sec_lba - start_lba) / 75.0)
                        bad_timestamps.append(f"{int(sec_t // 60):02d}:{sec_t % 60:05.2f}")

            fixed_secs, n_conc = _conceal_missing_sectors(final_secs, prev_last_sector)
            concealed_sectors += n_conc
            if fixed_secs:
                prev_last_sector = fixed_secs[-1]
                raw_chunks.append(b"".join(fixed_secs))

            lba += n_sec
            now = time.perf_counter()
            if progress_cb and (now - last_report >= 0.25 or lba >= read_end):
                pct = min(100.0, (lba - read_start) * 100.0 / max(1, read_end - read_start))
                tag = f"{ec_mode.split(' ')[0]}+C2" if use_c2 else ec_mode.split(" ")[0]
                extra = ""
                if c2_flagged_sectors:
                    extra += f" | C2:{c2_flagged_sectors}"
                if retries:
                    extra += f" r:{retries}"
                if concealed_sectors:
                    extra += f" conc:{concealed_sectors}"
                progress_cb(f"Ripping ({tag}): {pct:.0f}%{extra}")
                last_report = now

        # Slice exact track byte span applying read_offset (zero-padded at disc edges)
        all_pcm = b"".join(raw_chunks)
        want_bytes = total * CD_FRAMESIZE_RAW
        base_shift = (start_lba - read_start) * CD_FRAMESIZE_RAW + off_bytes
        if base_shift < 0:
            trimmed = (b"\x00" * (-base_shift)) + all_pcm[: max(0, want_bytes + base_shift)]
        else:
            trimmed = all_pcm[base_shift : base_shift + want_bytes]
        if len(trimmed) < want_bytes:
            trimmed = trimmed + (b"\x00" * (want_bytes - len(trimmed)))

        crc = zlib.crc32(trimmed) & 0xFFFFFFFF
        with wave.open(wav_out, "wb") as wf:
            wf.setnchannels(2)
            wf.setsampwidth(2)
            wf.setframerate(44100)
            wf.writeframes(trimmed)
    finally:
        if os.name == "nt":
            _win_cd_close(fd)
        else:
            os.close(fd)

    quality_pct = max(0.0, (1.0 - (concealed_sectors + 0.5 * c2_unresolved_sectors) / total) * 100.0)
    c2_prefix = "Win32 SPTD C2" if os.name == "nt" else "SG_IO C2"
    eng_lbl = f"{c2_prefix} ({c2_cfg['mode_label']})" if use_c2 else f"Native Kernel CDDA ({ec_mode.split(' ')[0]})"
    return {
        "engine": eng_lbl,
        "sectors": total,
        "retries": retries,
        "jitter_fixes": jitter_fixes,
        "consensus_fixes": consensus_fixes,
        "concealed_sectors": concealed_sectors,
        "c2_flagged": c2_flagged_sectors,
        "c2_stitched": c2_stitched_sectors,
        "c2_unresolved": c2_unresolved_sectors,
        "bad_lbas": bad_lbas,
        "bad_timestamps": bad_timestamps[:20],
        "quality_pct": quality_pct,
        "crc32": f"{crc:08X}",
    }


def _wav_pcm_crc32(wav_path: str) -> str:
    crc = 0
    with wave.open(wav_path, "rb") as wf:
        while True:
            chunk = wf.readframes(16384)
            if not chunk:
                break
            crc = zlib.crc32(chunk, crc) & 0xFFFFFFFF
    return f"{crc:08X}"


def _run_cdparanoia_once(
    device: str, t_num: int, wav_out: str, burst: bool, read_offset: int, cancel_event: threading.Event, progress_cb=None
) -> dict:
    cmd = [CDPARANOIA_BIN, "-e", "-w", "-d", device]
    if read_offset:
        cmd.extend(["-O", str(int(read_offset))])
    if burst:
        cmd.extend(["-Z", "-X"])
    cmd.extend([str(t_num), wav_out])
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, creationflags=subprocess_flags())

    retries = jitter_fixes = read_errs = skips = 0
    stderr_lines = []

    def _reader():
        nonlocal retries, jitter_fixes, read_errs, skips
        for raw_line in iter(proc.stderr.readline, b""):
            line = raw_line.decode("utf-8", errors="ignore").strip()
            if not line:
                continue
            stderr_lines.append(line)
            low = line.lower()
            if "[readerr]" in low:
                read_errs += 1
            elif "[skip]" in low:
                skips += 1
            elif "[fixup_dropped]" in low or "[fixup_duped]" in low:
                jitter_fixes += 1
            elif "[fixup_edge]" in low or "[fixup_atom]" in low or "[scratch]" in low or "[drift]" in low:
                retries += 1

    t_err = threading.Thread(target=_reader, daemon=True)
    t_err.start()

    while proc.poll() is None:
        if cancel_event.is_set():
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
            raise RuntimeError("CD rip cancelled by user.")
        time.sleep(0.15)
    t_err.join(timeout=2)

    if proc.returncode != 0 or not os.path.isfile(wav_out):
        tail = " | ".join(stderr_lines[-3:]) if stderr_lines else "unknown error"
        raise RuntimeError(f"cdparanoia failed: {tail[:200]}")

    return {"retries": retries, "jitter_fixes": jitter_fixes, "read_errs": read_errs, "skips": skips}


def rip_cd_track_to_wav(
    device: str,
    track_info: dict,
    wav_out: str,
    engine_choice: str,
    ec_mode: str,
    cancel_event: threading.Event,
    leadout_lba: int = 0,
    c2_cfg: dict | None = None,
    read_offset: int = 0,
    progress_cb=None,
) -> dict:
    """Rip a single Audio CD track with C2 pointer / paranoia error correction."""
    t_num = int(track_info["track"])
    sectors = max(1, int(track_info.get("sectors", 1)))
    is_burst = ec_mode.startswith("Burst")
    is_paranoid = ec_mode.startswith("Paranoid")
    has_c2 = bool(c2_cfg and c2_cfg.get("supported"))

    # If user enabled C2 pointers and the drive supports SG_IO C2, prefer our C2 engine unless cdparanoia explicitly picked
    force_c2 = engine_choice.startswith("SG_IO C2") or (engine_choice.startswith("Auto") and has_c2)
    use_paranoia = (not force_c2) and (
        (engine_choice.startswith("Auto") and bool(CDPARANOIA_BIN)) or engine_choice.startswith("cdparanoia")
    )
    use_icedax = (not force_c2) and (not use_paranoia) and (
        (engine_choice.startswith("Auto") and bool(ICEDAX_BIN)) or engine_choice.startswith("icedax")
    )

    if use_paranoia and CDPARANOIA_BIN:
        if progress_cb:
            progress_cb(f"Ripping track {t_num:02d} via cdparanoia ({ec_mode.split(' ')[0]})...")
        p_stats = _run_cdparanoia_once(device, t_num, wav_out, burst=is_burst, read_offset=read_offset, cancel_event=cancel_event, progress_cb=progress_cb)
        crc1 = _wav_pcm_crc32(wav_out)
        pass_verified = not is_paranoid
        if is_paranoid and not cancel_event.is_set():
            if progress_cb:
                progress_cb(f"Paranoid Pass 2 verification via cdparanoia (track {t_num:02d})...")
            wav_p2 = wav_out + ".p2.wav"
            try:
                p2_stats = _run_cdparanoia_once(device, t_num, wav_p2, burst=False, read_offset=read_offset, cancel_event=cancel_event, progress_cb=progress_cb)
                crc2 = _wav_pcm_crc32(wav_p2)
                pass_verified = (crc1 == crc2)
                if not pass_verified and p2_stats["skips"] < p_stats["skips"]:
                    os.replace(wav_p2, wav_out)
                    crc1, p_stats = crc2, p2_stats
                elif os.path.exists(wav_p2):
                    os.remove(wav_p2)
            except Exception:
                if os.path.exists(wav_p2):
                    os.remove(wav_p2)

        skips = p_stats["skips"]
        q_pct = max(0.0, (1.0 - skips / sectors) * 100.0)
        if not pass_verified:
            q_pct = min(q_pct, 99.9)
        return {
            "engine": f"cdparanoia ({'2-Pass Verified' if is_paranoid and pass_verified else ec_mode.split(' ')[0]})",
            "sectors": sectors,
            "retries": p_stats["retries"] + p_stats["read_errs"],
            "read_errs": p_stats["read_errs"],
            "jitter_fixes": p_stats["jitter_fixes"],
            "consensus_fixes": 0,
            "concealed_sectors": skips,
            "c2_flagged": 0,
            "c2_stitched": 0,
            "c2_unresolved": 0,
            "bad_lbas": [],
            "bad_timestamps": [],
            "quality_pct": q_pct,
            "crc32": crc1,
        }

    if use_icedax and ICEDAX_BIN:
        if progress_cb:
            progress_cb(f"Ripping track {t_num:02d} via icedax ({ec_mode.split(' ')[0]})...")
        cmd = [ICEDAX_BIN, "-D", device, "-t", str(t_num), "-O", "wav"]
        if not is_burst:
            cmd.append("-paranoia")
        cmd.append(wav_out)
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, creationflags=subprocess_flags())
        while proc.poll() is None:
            if cancel_event.is_set():
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                raise RuntimeError("CD rip cancelled by user.")
            time.sleep(0.15)
        _, err = proc.communicate()
        if proc.returncode != 0 or not os.path.isfile(wav_out):
            raise RuntimeError(f"icedax failed: {(err or b'').decode('utf-8', errors='ignore').strip()[:200]}")
        return {
            "engine": "icedax (Paranoia)" if not is_burst else "icedax (Burst)",
            "sectors": sectors, "retries": 0, "jitter_fixes": 0, "consensus_fixes": 0,
            "concealed_sectors": 0, "c2_flagged": 0, "c2_stitched": 0, "c2_unresolved": 0,
            "bad_lbas": [], "bad_timestamps": [], "quality_pct": 100.0, "crc32": _wav_pcm_crc32(wav_out),
        }

    return _rip_track_native_secure(
        device,
        int(track_info["start_lba"]),
        int(track_info["end_lba"]),
        int(leadout_lba or track_info["end_lba"]),
        wav_out,
        ec_mode=ec_mode,
        cancel_event=cancel_event,
        c2_cfg=c2_cfg if has_c2 else None,
        read_offset=read_offset,
        progress_cb=progress_cb,
    )


# ---------------------------------------------------------------------------
# Universal Metadata, Album Art & Audio Decoding
# ---------------------------------------------------------------------------

def detect_image_mime(data: bytes) -> str:
    if data.startswith(b"\xff\xd8\xff"):
        return "image/jpeg"
    if data.startswith(b"\x89PNG\r\n\x1a\n"):
        return "image/png"
    if data[:4] == b"RIFF" and data[8:12] == b"WEBP":
        return "image/webp"
    if data[:6] in (b"GIF87a", b"GIF89a"):
        return "image/gif"
    return "application/octet-stream"


ART_MAGIC_LZMA = b"7ZART\x01"
ART_MAGIC_PLANAR = b"7ZART\x02"
ART_MAGIC_JPEG = b"7ZART\x03"
JPEGTRAN_BIN = _find_bundled_bin("jpegtran") if "_find_bundled_bin" in globals() else shutil.which("jpegtran")
SEVENZIP_BIN = _find_bundled_bin("7zz", "7z", "7za") if "_find_bundled_bin" in globals() else (shutil.which("7zz") or shutil.which("7z") or shutil.which("7za"))
_ART_COMP_CACHE: dict[bytes, tuple[bytes, dict]] = {}


def _encode_png_pure_python(arr: np.ndarray) -> bytes:
    """Minimal spec-compliant PNG encoder (RGB/RGBA uint8) for Pillow-free 7ZART decoding."""
    h, w, ch = arr.shape
    color_type = 6 if ch == 4 else 2
    raw_rows = np.hstack(
        (np.zeros((h, 1), dtype=np.uint8), np.ascontiguousarray(arr, dtype=np.uint8).reshape(h, w * ch))
    ).tobytes()

    def _chunk(ctype: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(ctype + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + ctype + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, color_type, 0, 0, 0)
    idat = zlib.compress(raw_rows, level=1)
    return b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) + _chunk(b"IDAT", idat) + _chunk(b"IEND", b"")


def _strip_jpeg_metadata_lossless(data: bytes) -> bytes:
    """Losslessly strip EXIF/XMP/IPTC/COM/MPF thumbnails & post-EOI padding while preserving JFIF, ICC & Adobe."""
    if len(data) < 4 or not data.startswith(b"\xff\xd8"):
        return data
    out = bytearray(b"\xff\xd8")
    pos, n = 2, len(data)
    try:
        while pos < n:
            if data[pos] != 0xFF:
                return data
            while pos < n and data[pos] == 0xFF:
                pos += 1
            if pos >= n:
                break
            marker = data[pos]
            pos += 1
            if marker == 0xD9:  # EOI — drop any trailing garbage after EOI
                out += b"\xff\xd9"
                break
            if (0xD0 <= marker <= 0xD7) or marker == 0x01:
                out += bytes((0xFF, marker))
                continue
            if pos + 2 > n:
                return data
            seg_len = struct.unpack(">H", data[pos : pos + 2])[0]
            if seg_len < 2 or pos + seg_len > n:
                return data
            payload = data[pos + 2 : pos + seg_len]

            if marker == 0xDA:  # SOS header + entropy-coded scan up to next non-RST marker
                out += b"\xff\xda" + data[pos : pos + seg_len]
                pos += seg_len
                ecs_start = pos
                while pos < n:
                    idx = data.find(b"\xff", pos)
                    if idx == -1:
                        pos = n
                        break
                    q = idx + 1
                    while q < n and data[q] == 0xFF:
                        q += 1
                    if q >= n:
                        pos = n
                        break
                    nxt = data[q]
                    if nxt == 0x00 or (0xD0 <= nxt <= 0xD7):
                        pos = q + 1
                        continue
                    pos = idx
                    break
                out += data[ecs_start:pos]
                continue

            keep = True
            if marker == 0xFE:  # COM
                keep = False
            elif marker == 0xE1:  # APP1 (EXIF/XMP)
                keep = False
            elif marker == 0xE2:  # APP2 — keep ICC_PROFILE, strip MPF thumbnails etc.
                keep = payload.startswith(b"ICC_PROFILE\x00")
            elif (0xE3 <= marker <= 0xED) or marker == 0xEF:  # APP3..APP13, APP15 (keep APP14 Adobe)
                keep = False

            if keep:
                out += bytes((0xFF, marker)) + data[pos : pos + seg_len]
            pos += seg_len

        res = bytes(out)
        return res if (res.startswith(b"\xff\xd8") and res.endswith(b"\xff\xd9") and len(res) < len(data)) else data
    except Exception:
        return data


def _jpegtran_optimize_lossless(data: bytes) -> bytes:
    """Run lossless DCT Huffman + progressive optimization via jpegtran if available."""
    if not JPEGTRAN_BIN:
        return data
    for copy_mode in ("icc", "none"):
        try:
            res = subprocess.run(
                [JPEGTRAN_BIN, "-optimize", "-progressive", "-copy", copy_mode],
                input=data,
                capture_output=True,
                timeout=8,
                creationflags=subprocess_flags(),
            )
            if res.returncode == 0 and res.stdout.startswith(b"\xff\xd8") and res.stdout.endswith(b"\xff\xd9"):
                return res.stdout
        except Exception:
            continue
    return data


# --- 7ZART v3: Bit-Exact Lossless JPEG Entropy-to-LZMA2 Recompressor (SOF0 & SOF2) ---

class _JpegBitReader:
    __slots__ = ("data", "n", "pos", "buf", "cnt")

    def __init__(self, data: bytes):
        self.data = data
        self.n = len(data)
        self.pos = 0
        self.buf = 0
        self.cnt = 0

    def read_bits(self, k: int) -> int:
        cnt, buf, pos, n, data = self.cnt, self.buf, self.pos, self.n, self.data
        while cnt < k and pos < n:
            buf = (buf << 8) | data[pos]
            pos += 1
            cnt += 8
        if cnt < k:
            raise ValueError("Unexpected EOF in JPEG bit stream")
        cnt -= k
        val = (buf >> cnt) & ((1 << k) - 1)
        self.buf = buf & ((1 << cnt) - 1)
        self.cnt = cnt
        self.pos = pos
        return val

    def decode_huff(self, fast: list, by_len: list) -> int:
        cnt, buf, pos, n, data = self.cnt, self.buf, self.pos, self.n, self.data
        if cnt < 8 and pos < n:
            buf = (buf << 8) | data[pos]
            pos += 1
            cnt += 8
        if cnt >= 8:
            hit = fast[(buf >> (cnt - 8)) & 0xFF]
            if hit is not None:
                cnt -= hit[1]
                self.buf = buf & ((1 << cnt) - 1)
                self.cnt = cnt
                self.pos = pos
                return hit[0]
        elif cnt > 0:
            hit = fast[(buf << (8 - cnt)) & 0xFF]
            if hit is not None and hit[1] <= cnt:
                cnt -= hit[1]
                self.buf = buf & ((1 << cnt) - 1)
                self.cnt = cnt
                self.pos = pos
                return hit[0]

        self.buf, self.cnt, self.pos = buf, cnt, pos
        code = 0
        for blen in range(1, 17):
            if self.cnt == 0:
                if self.pos >= self.n:
                    raise ValueError("Unexpected EOF in JPEG Huffman decode")
                self.buf = self.data[self.pos]
                self.pos += 1
                self.cnt = 8
            self.cnt -= 1
            code = (code << 1) | ((self.buf >> self.cnt) & 1)
            self.buf &= (1 << self.cnt) - 1
            sym = by_len[blen].get(code)
            if sym is not None:
                return sym
        raise ValueError("Invalid JPEG Huffman code")


class _JpegEcsWriter:
    __slots__ = ("out", "buf", "cnt")

    def __init__(self):
        self.out = bytearray()
        self.buf = 0
        self.cnt = 0

    def write_bits(self, val: int, k: int):
        if k <= 0:
            return
        buf = (self.buf << k) | (val & ((1 << k) - 1))
        cnt = self.cnt + k
        out = self.out
        while cnt >= 8:
            cnt -= 8
            b = (buf >> cnt) & 0xFF
            out.append(b)
            if b == 0xFF:
                out.append(0x00)
        self.buf = buf & ((1 << cnt) - 1)
        self.cnt = cnt

    def finish_interval(self, pad_val: int, rst_marker: int):
        if self.cnt > 0:
            self.write_bits(pad_val, 8 - self.cnt)
        if rst_marker:
            self.out.append(0xFF)
            self.out.append(rst_marker)


class _RawBitWriter:
    __slots__ = ("out", "buf", "cnt")

    def __init__(self):
        self.out = bytearray()
        self.buf = 0
        self.cnt = 0

    def write_bits(self, val: int, k: int):
        if k <= 0:
            return
        buf = (self.buf << k) | (val & ((1 << k) - 1))
        cnt = self.cnt + k
        out = self.out
        while cnt >= 8:
            cnt -= 8
            out.append((buf >> cnt) & 0xFF)
        self.buf = buf & ((1 << cnt) - 1)
        self.cnt = cnt

    def finish(self) -> bytes:
        if self.cnt > 0:
            self.out.append((self.buf << (8 - self.cnt)) & 0xFF)
            self.buf = 0
            self.cnt = 0
        return bytes(self.out)


def _parse_jpeg_dht(payload: bytes, dht_tables: dict):
    p, plen = 0, len(payload)
    while p < plen:
        if p + 17 > plen:
            raise ValueError("Truncated DHT segment")
        tcth = payload[p]
        tc, th = tcth >> 4, tcth & 0x0F
        counts = payload[p + 1 : p + 17]
        p += 17
        tot = sum(counts)
        if p + tot > plen:
            raise ValueError("Truncated DHT symbols")
        syms = payload[p : p + tot]
        p += tot

        fast = [None] * 256
        by_len = [{} for _ in range(17)]
        enc = {}
        code = 0
        s_idx = 0
        for blen in range(1, 17):
            c_n = counts[blen - 1]
            for _ in range(c_n):
                sym = syms[s_idx]
                s_idx += 1
                enc[sym] = (code, blen)
                by_len[blen][code] = sym
                if blen <= 8:
                    sh = 8 - blen
                    base = code << sh
                    entry = (sym, blen)
                    for fill in range(base, base + (1 << sh)):
                        fast[fill] = entry
                code += 1
            code <<= 1
        dht_tables[(tc, th)] = (fast, by_len, enc)


def _parse_jpeg_sof(marker: int, payload: bytes) -> dict:
    if len(payload) < 6 or payload[0] != 8:
        raise ValueError("Only 8-bit Baseline/Progressive JPEG supported for 7ZART-JPEG")
    h, w = struct.unpack(">HH", payload[1:5])
    nc = payload[5]
    if nc < 1 or nc > 4 or len(payload) < 6 + 3 * nc:
        raise ValueError("Unsupported SOF component count")
    comps = []
    cid_map = {}
    max_h = max_v = 1
    for i in range(nc):
        cid = payload[6 + 3 * i]
        hv = payload[7 + 3 * i]
        hs, vs = hv >> 4, hv & 0x0F
        if hs < 1 or vs < 1:
            raise ValueError("Invalid sampling factor")
        max_h = max(max_h, hs)
        max_v = max(max_v, vs)
        comps.append((cid, hs, vs))
        cid_map[cid] = (i, hs, vs)
    return {"prog": (marker == 0xC2), "w": w, "h": h, "comps": comps, "cid_map": cid_map, "max_h": max_h, "max_v": max_v}


def _parse_jpeg_sos(payload: bytes, sof: dict) -> dict:
    ns = payload[0]
    if ns < 1 or len(payload) != 1 + 2 * ns + 3:
        raise ValueError("Invalid SOS header")
    s_comps = []
    for j in range(ns):
        cid = payload[1 + 2 * j]
        tdta = payload[2 + 2 * j]
        c_idx, hs, vs = sof["cid_map"][cid]
        s_comps.append((c_idx, hs, vs, tdta >> 4, tdta & 0x0F))
    ss, se, ahal = payload[1 + 2 * ns : 4 + 2 * ns]
    return {"comps": s_comps, "ss": ss, "se": se, "ah": ahal >> 4, "al": ahal & 0x0F}


def _split_jpeg_ecs_intervals(ecs_raw: bytes) -> list[tuple[bytes, int]]:
    """Split a raw byte-stuffed JPEG ECS into unstuffed restart intervals + following RST marker (0 if none)."""
    intervals = []
    cur = bytearray()
    pos, n = 0, len(ecs_raw)
    while pos < n:
        idx = ecs_raw.find(b"\xff", pos)
        if idx == -1:
            cur += ecs_raw[pos:]
            break
        cur += ecs_raw[pos:idx]
        if idx + 1 >= n:
            raise ValueError("Dangling 0xFF in JPEG ECS")
        nxt = ecs_raw[idx + 1]
        if nxt == 0x00:
            cur.append(0xFF)
            pos = idx + 2
        elif 0xD0 <= nxt <= 0xD7:
            intervals.append((bytes(cur), nxt))
            cur = bytearray()
            pos = idx + 2
        else:
            raise ValueError("Unexpected non-RST marker inside ECS")
    intervals.append((bytes(cur), 0))
    return intervals


def _jpeg_scan_geometry(sof: dict, sos: dict) -> tuple[int, list]:
    """Return (total_mcus, per_mcu_blocks) where per_mcu_blocks is [(comp_idx, td, ta), ...]."""
    w, h, max_h, max_v = sof["w"], sof["h"], sof["max_h"], sof["max_v"]
    s_comps = sos["comps"]
    if len(s_comps) > 1:
        mcu_cols = (w + 8 * max_h - 1) // (8 * max_h)
        mcu_rows = (h + 8 * max_v - 1) // (8 * max_v)
        blocks = []
        for c_idx, hs, vs, td, ta in s_comps:
            blocks.extend([(c_idx, td, ta)] * (hs * vs))
        return mcu_cols * mcu_rows, blocks
    c_idx, hs, vs, td, ta = s_comps[0]
    cw = (w * hs + max_h - 1) // max_h
    ch = (h * vs + max_v - 1) // max_v
    return ((cw + 7) // 8) * ((ch + 7) // 8), [(c_idx, td, ta)]


def _encode_7zart_jpeg(base_jpg: bytes) -> bytes:
    """Bit-exact lossless JPEG (Baseline SOF0 & Progressive SOF2) entropy-to-LZMA2 recompressor."""
    if len(base_jpg) < 16 or not base_jpg.startswith(b"\xff\xd8"):
        raise ValueError("Not a JPEG")

    # 1. Walk JPEG markers cleanly into raw headers/tables and ECS placeholders
    pos, n = 2, len(base_jpg)
    sof = None
    dri = 0
    dht_tables: dict = {}
    segments = [(0, b"\xff\xd8")]  # (0, raw_bytes) or (1, pad_bytes, rst_bytes)

    dc_streams: list[bytearray] = []
    ac_streams: list[bytearray] = []
    nz_maps: list[bytearray] = []
    sign_w = _RawBitWriter()
    mag_w = _RawBitWriter()
    misc_w = _RawBitWriter()

    while pos < n:
        if base_jpg[pos] != 0xFF:
            raise ValueError("Expected JPEG marker")
        m_start = pos
        while pos < n and base_jpg[pos] == 0xFF:
            pos += 1
        if pos >= n:
            raise ValueError("Truncated JPEG marker")
        marker = base_jpg[pos]
        pos += 1

        if marker == 0xD9:  # EOI
            segments.append((0, base_jpg[m_start:]))
            break
        if (0xD0 <= marker <= 0xD7) or marker == 0x01:
            segments.append((0, base_jpg[m_start:pos]))
            continue
        if pos + 2 > n:
            raise ValueError("Truncated segment length")
        seg_len = struct.unpack(">H", base_jpg[pos : pos + 2])[0]
        if seg_len < 2 or pos + seg_len > n:
            raise ValueError("Invalid segment length")
        payload = base_jpg[pos + 2 : pos + seg_len]
        raw_seg = base_jpg[m_start : pos + seg_len]
        pos += seg_len

        if marker in (0xC0, 0xC2):
            sof = _parse_jpeg_sof(marker, payload)
            nc = len(sof["comps"])
            dc_streams = [bytearray() for _ in range(nc)]
            ac_streams = [bytearray() for _ in range(nc)]
            nz_maps = []
            for _cid, hs, vs in sof["comps"]:
                cw = (sof["w"] * hs + sof["max_h"] - 1) // sof["max_h"]
                ch = (sof["h"] * vs + sof["max_v"] - 1) // sof["max_v"]
                nz_maps.append(bytearray(((cw + 7) // 8) * ((ch + 7) // 8) * 64))
            segments.append((0, raw_seg))
        elif marker in (0xC1, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
            raise ValueError(f"Unsupported JPEG SOF marker 0x{marker:02X}")
        elif marker == 0xC4:
            _parse_jpeg_dht(payload, dht_tables)
            segments.append((0, raw_seg))
        elif marker == 0xDD:
            dri = struct.unpack(">H", payload[:2])[0]
            segments.append((0, raw_seg))
        elif marker == 0xDA:
            if sof is None:
                raise ValueError("SOS before SOF")
            sos = _parse_jpeg_sos(payload, sof)
            segments.append((0, raw_seg))

            # Locate ECS end (next non-stuffed, non-RST marker)
            ecs_start = pos
            while pos < n:
                idx = base_jpg.find(b"\xff", pos)
                if idx == -1:
                    pos = n
                    break
                q = idx + 1
                while q < n and base_jpg[q] == 0xFF:
                    q += 1
                if q >= n:
                    pos = n
                    break
                nxt = base_jpg[q]
                if nxt == 0x00 or (0xD0 <= nxt <= 0xD7):
                    if q - idx > 1:
                        raise ValueError("Multi-FF fill before RST not supported")
                    pos = q + 1
                    continue
                pos = idx
                break
            ecs_raw = base_jpg[ecs_start:pos]
            intervals = _split_jpeg_ecs_intervals(ecs_raw)

            total_mcus, mcu_blocks = _jpeg_scan_geometry(sof, sos)
            ss, se, ah = sos["ss"], sos["se"], sos["ah"]
            pad_bytes = bytearray()
            rst_bytes = bytearray()

            iv_idx = 0
            iv_data, iv_rst = intervals[0]
            br = _JpegBitReader(iv_data)
            eobrun = 0

            for mcu_i in range(total_mcus):
                if not sof["prog"]:
                    # Baseline SOF0
                    for c_idx, td, ta in mcu_blocks:
                        dc_fast, dc_bl, _ = dht_tables[(0, td)]
                        ac_fast, ac_bl, _ = dht_tables[(1, ta)]
                        s = br.decode_huff(dc_fast, dc_bl)
                        dc_streams[c_idx].append(s)
                        if s > 0:
                            val = br.read_bits(s)
                            sign = (val >> (s - 1)) & 1
                            sign_w.write_bits(sign, 1)
                            if s > 1:
                                mask = (1 << (s - 1)) - 1
                                mag = val & mask
                                if sign == 0:
                                    mag ^= mask
                                mag_w.write_bits(mag, s - 1)
                        k = 1
                        ac_out = ac_streams[c_idx]
                        while k < 64:
                            rs = br.decode_huff(ac_fast, ac_bl)
                            ac_out.append(rs)
                            if rs == 0:
                                break
                            r = rs >> 4
                            s = rs & 0x0F
                            if s == 0:
                                k += 16
                            else:
                                val = br.read_bits(s)
                                sign = (val >> (s - 1)) & 1
                                sign_w.write_bits(sign, 1)
                                if s > 1:
                                    mask = (1 << (s - 1)) - 1
                                    mag = val & mask
                                    if sign == 0:
                                        mag ^= mask
                                    mag_w.write_bits(mag, s - 1)
                                k += r + 1
                elif ss == 0 and se == 0:
                    # Progressive DC (First or Refine)
                    if ah == 0:
                        for c_idx, td, _ta in mcu_blocks:
                            dc_fast, dc_bl, _ = dht_tables[(0, td)]
                            s = br.decode_huff(dc_fast, dc_bl)
                            dc_streams[c_idx].append(s)
                            if s > 0:
                                val = br.read_bits(s)
                                sign = (val >> (s - 1)) & 1
                                sign_w.write_bits(sign, 1)
                                if s > 1:
                                    mask = (1 << (s - 1)) - 1
                                    mag = val & mask
                                    if sign == 0:
                                        mag ^= mask
                                    mag_w.write_bits(mag, s - 1)
                    else:
                        for _blk in mcu_blocks:
                            misc_w.write_bits(br.read_bits(1), 1)
                else:
                    # Progressive AC (single component)
                    c_idx, _td, ta = mcu_blocks[0]
                    ac_fast, ac_bl, _ = dht_tables[(1, ta)]
                    ac_out = ac_streams[c_idx]
                    nz = nz_maps[c_idx]
                    b_base = mcu_i * 64
                    if ah == 0:
                        if eobrun > 0:
                            eobrun -= 1
                        else:
                            k = ss
                            while k <= se:
                                rs = br.decode_huff(ac_fast, ac_bl)
                                ac_out.append(rs)
                                r = rs >> 4
                                s = rs & 0x0F
                                if s > 0:
                                    k += r
                                    val = br.read_bits(s)
                                    sign = (val >> (s - 1)) & 1
                                    sign_w.write_bits(sign, 1)
                                    if s > 1:
                                        mask = (1 << (s - 1)) - 1
                                        mag = val & mask
                                        if sign == 0:
                                            mag ^= mask
                                        mag_w.write_bits(mag, s - 1)
                                    nz[b_base + k] = 1
                                    k += 1
                                elif r == 15:
                                    k += 16
                                else:
                                    extra = br.read_bits(r) if r > 0 else 0
                                    if r > 0:
                                        misc_w.write_bits(extra, r)
                                    eobrun = (1 << r) + extra - 1
                                    break
                    else:
                        k = ss
                        if eobrun == 0:
                            while k <= se:
                                rs = br.decode_huff(ac_fast, ac_bl)
                                ac_out.append(rs)
                                r = rs >> 4
                                s = rs & 0x0F
                                if s != 0:
                                    misc_w.write_bits(br.read_bits(1), 1)
                                elif r < 15:
                                    extra = br.read_bits(r) if r > 0 else 0
                                    if r > 0:
                                        misc_w.write_bits(extra, r)
                                    eobrun = (1 << r) + extra
                                    break
                                while k <= se:
                                    if nz[b_base + k]:
                                        misc_w.write_bits(br.read_bits(1), 1)
                                    else:
                                        if r == 0:
                                            break
                                        r -= 1
                                    k += 1
                                if s != 0 and k <= se:
                                    nz[b_base + k] = 1
                                k += 1
                        if eobrun > 0:
                            while k <= se:
                                if nz[b_base + k]:
                                    misc_w.write_bits(br.read_bits(1), 1)
                                k += 1
                            eobrun -= 1

                # Restart interval boundary check
                if dri > 0 and ((mcu_i + 1) % dri == 0) and (mcu_i + 1) < total_mcus:
                    if br.pos != br.n or br.cnt >= 8:
                        raise ValueError("Restart interval boundary mismatch")
                    pad_bytes.append(br.buf if br.cnt > 0 else 0)
                    rst_bytes.append(iv_rst)
                    iv_idx += 1
                    if iv_idx >= len(intervals):
                        raise ValueError("Missing restart interval")
                    iv_data, iv_rst = intervals[iv_idx]
                    br = _JpegBitReader(iv_data)
                    eobrun = 0

            if br.pos != br.n or br.cnt >= 8 or iv_idx != len(intervals) - 1:
                raise ValueError("End-of-scan boundary mismatch")
            pad_bytes.append(br.buf if br.cnt > 0 else 0)
            rst_bytes.append(iv_rst)
            segments.append((1, bytes(pad_bytes), bytes(rst_bytes)))
        else:
            segments.append((0, raw_seg))

    if sof is None or not any(s[0] == 1 for s in segments):
        raise ValueError("No JPEG scans found")

    # 2. Pack metadata skeleton + per-component symbol streams + bit streams
    meta_raw = bytearray(struct.pack("<H", len(segments)))
    for seg in segments:
        if seg[0] == 0:
            meta_raw += struct.pack("<BI", 0, len(seg[1])) + seg[1]
        else:
            meta_raw += struct.pack("<BH", 1, len(seg[1])) + seg[1] + seg[2]

    dc_raw = bytearray()
    for ds in dc_streams:
        dc_raw += struct.pack("<I", len(ds)) + ds
    ac_raw = bytearray()
    for acs in ac_streams:
        ac_raw += struct.pack("<I", len(acs)) + acs

    sign_raw = sign_w.finish()
    mag_raw = mag_w.finish()
    misc_raw = misc_w.finish()

    preset = 9 | lzma.PRESET_EXTREME
    meta_blob = lzma2_compress(bytes(meta_raw), preset, 273, 128, 16 * 1024 * 1024, lc=0)
    dc_blob = lzma2_compress(bytes(dc_raw), preset, 273, 128, 16 * 1024 * 1024, lc=0)
    ac_c0 = lzma2_compress(bytes(ac_raw), preset, 273, 256, 16 * 1024 * 1024, lc=0)
    ac_c3 = lzma2_compress(bytes(ac_raw), preset, 273, 256, 16 * 1024 * 1024, lc=3)
    ac_blob = ac_c3 if len(ac_c3) < len(ac_c0) else ac_c0

    flags = 0
    bit_blobs = []
    for bit_i, raw_b in enumerate((sign_raw, mag_raw, misc_raw)):
        if len(raw_b) > 64:
            cand = lzma2_compress(raw_b, preset, 273, 128, 16 * 1024 * 1024, lc=0)
            if len(cand) < len(raw_b):
                flags |= (1 << bit_i)
                bit_blobs.append(cand)
                continue
        bit_blobs.append(raw_b)

    out = bytearray(ART_MAGIC_JPEG + bytes((flags,)))
    for blob in (meta_blob, dc_blob, ac_blob, bit_blobs[0], bit_blobs[1], bit_blobs[2]):
        out += struct.pack("<I", len(blob)) + blob
    packed = bytes(out)

    # Strict bit-for-bit proof gate: guarantee exact original JPEG reconstruction!
    if _decode_7zart_jpeg(packed) != base_jpg:
        raise ValueError("7ZART-JPEG bit-exact roundtrip verification failed")
    return packed


def _decode_7zart_jpeg(data: bytes) -> bytes:
    """Restore a 7ZART v3 payload back to the exact original bit-for-bit JPEG bytes."""
    flags = data[6]
    pos = 7
    blobs = []
    for _ in range(6):
        (bl,) = struct.unpack_from("<I", data, pos)
        pos += 4
        blobs.append(data[pos : pos + bl])
        pos += bl

    meta_raw = lzma.decompress(blobs[0]) if blobs[0] else b""
    dc_raw = lzma.decompress(blobs[1]) if blobs[1] else b""
    ac_raw = lzma.decompress(blobs[2]) if blobs[2] else b""
    sign_raw = lzma.decompress(blobs[3]) if (flags & 1) and blobs[3] else blobs[3]
    mag_raw = lzma.decompress(blobs[4]) if (flags & 2) and blobs[4] else blobs[4]
    misc_raw = lzma.decompress(blobs[5]) if (flags & 4) and blobs[5] else blobs[5]

    # Unpack segments
    mp = 0
    (n_segs,) = struct.unpack_from("<H", meta_raw, mp); mp += 2
    segments = []
    for _ in range(n_segs):
        stype = meta_raw[mp]; mp += 1
        if stype == 0:
            (slen,) = struct.unpack_from("<I", meta_raw, mp); mp += 4
            segments.append((0, meta_raw[mp : mp + slen])); mp += slen
        else:
            (niv,) = struct.unpack_from("<H", meta_raw, mp); mp += 2
            pads = meta_raw[mp : mp + niv]; mp += niv
            rsts = meta_raw[mp : mp + niv]; mp += niv
            segments.append((1, pads, rsts))

    # Unpack per-component DC & AC symbol streams
    dc_streams, ac_streams = [], []
    p = 0
    while p < len(dc_raw):
        (l,) = struct.unpack_from("<I", dc_raw, p); p += 4
        dc_streams.append(dc_raw[p : p + l]); p += l
    p = 0
    while p < len(ac_raw):
        (l,) = struct.unpack_from("<I", ac_raw, p); p += 4
        ac_streams.append(ac_raw[p : p + l]); p += l
    dc_pos = [0] * len(dc_streams)
    ac_pos = [0] * len(ac_streams)

    sign_r = _JpegBitReader(sign_raw)
    mag_r = _JpegBitReader(mag_raw)
    misc_r = _JpegBitReader(misc_raw)

    out = bytearray()
    sof = None
    sos = None
    dri = 0
    dht_tables: dict = {}
    nz_maps: list[bytearray] = []

    for seg in segments:
        if seg[0] == 0:
            raw_seg = seg[1]
            out += raw_seg
            if len(raw_seg) >= 4 and raw_seg[0] == 0xFF:
                q = 1
                while q < len(raw_seg) and raw_seg[q] == 0xFF:
                    q += 1
                if q < len(raw_seg):
                    marker = raw_seg[q]
                    if marker in (0xC0, 0xC2):
                        sof = _parse_jpeg_sof(marker, raw_seg[q + 3 :])
                        nz_maps = []
                        for _cid, hs, vs in sof["comps"]:
                            cw = (sof["w"] * hs + sof["max_h"] - 1) // sof["max_h"]
                            ch = (sof["h"] * vs + sof["max_v"] - 1) // sof["max_v"]
                            nz_maps.append(bytearray(((cw + 7) // 8) * ((ch + 7) // 8) * 64))
                    elif marker == 0xC4:
                        _parse_jpeg_dht(raw_seg[q + 3 :], dht_tables)
                    elif marker == 0xDD:
                        dri = struct.unpack(">H", raw_seg[q + 3 : q + 5])[0]
                    elif marker == 0xDA:
                        sos = _parse_jpeg_sos(raw_seg[q + 3 :], sof)
            continue

        # Re-encode ECS scan bit-for-bit using original Huffman tables
        pads, rsts = seg[1], seg[2]
        total_mcus, mcu_blocks = _jpeg_scan_geometry(sof, sos)
        ss, se, ah = sos["ss"], sos["se"], sos["ah"]
        ew = _JpegEcsWriter()
        iv_idx = 0
        eobrun = 0

        for mcu_i in range(total_mcus):
            if not sof["prog"]:
                for c_idx, td, ta in mcu_blocks:
                    dc_enc = dht_tables[(0, td)][2]
                    ac_enc = dht_tables[(1, ta)][2]
                    s = dc_streams[c_idx][dc_pos[c_idx]]; dc_pos[c_idx] += 1
                    c_bits, c_len = dc_enc[s]
                    ew.write_bits(c_bits, c_len)
                    if s > 0:
                        sign = sign_r.read_bits(1)
                        if s == 1:
                            ew.write_bits(sign, 1)
                        else:
                            mask = (1 << (s - 1)) - 1
                            mag = mag_r.read_bits(s - 1)
                            if sign == 0:
                                mag ^= mask
                            ew.write_bits((sign << (s - 1)) | mag, s)
                    k = 1
                    ac_s = ac_streams[c_idx]
                    ap = ac_pos[c_idx]
                    while k < 64:
                        rs = ac_s[ap]; ap += 1
                        c_bits, c_len = ac_enc[rs]
                        ew.write_bits(c_bits, c_len)
                        if rs == 0:
                            break
                        r = rs >> 4
                        s = rs & 0x0F
                        if s == 0:
                            k += 16
                        else:
                            sign = sign_r.read_bits(1)
                            if s == 1:
                                ew.write_bits(sign, 1)
                            else:
                                mask = (1 << (s - 1)) - 1
                                mag = mag_r.read_bits(s - 1)
                                if sign == 0:
                                    mag ^= mask
                                ew.write_bits((sign << (s - 1)) | mag, s)
                            k += r + 1
                    ac_pos[c_idx] = ap
            elif ss == 0 and se == 0:
                if ah == 0:
                    for c_idx, td, _ta in mcu_blocks:
                        dc_enc = dht_tables[(0, td)][2]
                        s = dc_streams[c_idx][dc_pos[c_idx]]; dc_pos[c_idx] += 1
                        c_bits, c_len = dc_enc[s]
                        ew.write_bits(c_bits, c_len)
                        if s > 0:
                            sign = sign_r.read_bits(1)
                            if s == 1:
                                ew.write_bits(sign, 1)
                            else:
                                mask = (1 << (s - 1)) - 1
                                mag = mag_r.read_bits(s - 1)
                                if sign == 0:
                                    mag ^= mask
                                ew.write_bits((sign << (s - 1)) | mag, s)
                else:
                    for _blk in mcu_blocks:
                        ew.write_bits(misc_r.read_bits(1), 1)
            else:
                c_idx, _td, ta = mcu_blocks[0]
                ac_enc = dht_tables[(1, ta)][2]
                ac_s = ac_streams[c_idx]
                ap = ac_pos[c_idx]
                nz = nz_maps[c_idx]
                b_base = mcu_i * 64
                if ah == 0:
                    if eobrun > 0:
                        eobrun -= 1
                    else:
                        k = ss
                        while k <= se:
                            rs = ac_s[ap]; ap += 1
                            c_bits, c_len = ac_enc[rs]
                            ew.write_bits(c_bits, c_len)
                            r = rs >> 4
                            s = rs & 0x0F
                            if s > 0:
                                k += r
                                sign = sign_r.read_bits(1)
                                if s == 1:
                                    ew.write_bits(sign, 1)
                                else:
                                    mask = (1 << (s - 1)) - 1
                                    mag = mag_r.read_bits(s - 1)
                                    if sign == 0:
                                        mag ^= mask
                                    ew.write_bits((sign << (s - 1)) | mag, s)
                                nz[b_base + k] = 1
                                k += 1
                            elif r == 15:
                                k += 16
                            else:
                                extra = misc_r.read_bits(r) if r > 0 else 0
                                if r > 0:
                                    ew.write_bits(extra, r)
                                eobrun = (1 << r) + extra - 1
                                break
                else:
                    k = ss
                    if eobrun == 0:
                        while k <= se:
                            rs = ac_s[ap]; ap += 1
                            c_bits, c_len = ac_enc[rs]
                            ew.write_bits(c_bits, c_len)
                            r = rs >> 4
                            s = rs & 0x0F
                            if s != 0:
                                ew.write_bits(misc_r.read_bits(1), 1)
                            elif r < 15:
                                extra = misc_r.read_bits(r) if r > 0 else 0
                                if r > 0:
                                    ew.write_bits(extra, r)
                                eobrun = (1 << r) + extra
                                break
                            while k <= se:
                                if nz[b_base + k]:
                                    ew.write_bits(misc_r.read_bits(1), 1)
                                else:
                                    if r == 0:
                                        break
                                    r -= 1
                                k += 1
                            if s != 0 and k <= se:
                                nz[b_base + k] = 1
                            k += 1
                    if eobrun > 0:
                        while k <= se:
                            if nz[b_base + k]:
                                ew.write_bits(misc_r.read_bits(1), 1)
                            k += 1
                        eobrun -= 1
                ac_pos[c_idx] = ap

            if dri > 0 and ((mcu_i + 1) % dri == 0) and (mcu_i + 1) < total_mcus:
                ew.finish_interval(pads[iv_idx], rsts[iv_idx])
                iv_idx += 1
                eobrun = 0

        ew.finish_interval(pads[iv_idx], rsts[iv_idx])
        out += ew.out

    return bytes(out)


def _encode_7zart_planar(arr: np.ndarray) -> bytes:
    """7-Zip LZMA2 Extreme pixel-exact planar image codec (SubtractGreen + 2D spatial filter)."""
    h, w, ch = arr.shape
    a = np.ascontiguousarray(arr, dtype=np.uint8)

    planes_sg = [
        a[:, :, 1],
        (a[:, :, 0] - a[:, :, 1]).astype(np.uint8),
        (a[:, :, 2] - a[:, :, 1]).astype(np.uint8),
    ]
    if ch == 4:
        planes_sg.append(a[:, :, 3])

    def _apply_filter(p: np.ndarray, fid: int) -> np.ndarray:
        if fid == 1:
            o = np.empty_like(p)
            o[:, 0] = p[:, 0]
            o[:, 1:] = p[:, 1:] - p[:, :-1]
            return o
        if fid == 2:
            o = np.empty_like(p)
            o[0] = p[0]
            o[1:] = p[1:] - p[:-1]
            return o
        if fid == 3:
            t = np.empty_like(p)
            t[0] = p[0]
            t[1:] = p[1:] - p[:-1]
            o = np.empty_like(p)
            o[:, 0] = t[:, 0]
            o[:, 1:] = t[:, 1:] - t[:, :-1]
            return o
        return p

    best_fid, best_score, best_bytes = 0, None, b""
    for fid in (1, 2, 3):
        f_planes = [_apply_filter(pl, fid) for pl in planes_sg]
        score = sum(int(np.sum(np.minimum(fp, (256 - fp.astype(np.int16)) & 0xFF))) for fp in f_planes)
        if best_score is None or score < best_score:
            best_score = score
            best_fid = fid
            best_bytes = b"".join(fp.tobytes() for fp in f_planes)

    flags = 0x01 | ((best_fid & 0x03) << 1)
    preset = 6 if (h * w > 2_500_000) else (9 | lzma.PRESET_EXTREME)
    nice = 64 if (h * w > 2_500_000) else 273
    depth = 64 if (h * w > 2_500_000) else 256
    blob = lzma2_compress(best_bytes, preset=preset, nice_len=nice, depth=depth, max_dict=16 * 1024 * 1024, lc=0)
    return ART_MAGIC_PLANAR + struct.pack("<IIBB", w, h, ch, flags) + blob


def _decode_7zart_planar(data: bytes) -> bytes:
    """Decode 7ZART v2 planar LZMA2 pixels back into standard lossless PNG bytes for rendering/export."""
    w, h, ch, flags = struct.unpack_from("<IIBB", data, 6)
    raw = lzma.decompress(data[16:])
    plane_sz = w * h
    use_sg = bool(flags & 0x01)
    fid = (flags >> 1) & 0x03

    planes = []
    for i in range(ch):
        p = np.frombuffer(raw, dtype=np.uint8, count=plane_sz, offset=i * plane_sz).reshape(h, w).copy()
        if fid == 1:
            p = np.cumsum(p, axis=1, dtype=np.uint32).astype(np.uint8)
        elif fid == 2:
            p = np.cumsum(p, axis=0, dtype=np.uint32).astype(np.uint8)
        elif fid == 3:
            p = np.cumsum(p, axis=1, dtype=np.uint32).astype(np.uint8)
            p = np.cumsum(p, axis=0, dtype=np.uint32).astype(np.uint8)
        planes.append(p)

    arr = np.empty((h, w, ch), dtype=np.uint8)
    if use_sg:
        g = planes[0]
        arr[:, :, 0] = (planes[1].astype(np.uint16) + g.astype(np.uint16)).astype(np.uint8)
        arr[:, :, 1] = g
        arr[:, :, 2] = (planes[2].astype(np.uint16) + g.astype(np.uint16)).astype(np.uint8)
        if ch == 4:
            arr[:, :, 3] = planes[3]
    else:
        for i in range(ch):
            arr[:, :, i] = planes[i]

    if HAS_PIL and Image is not None:
        buf = io.BytesIO()
        Image.fromarray(arr, mode="RGBA" if ch == 4 else "RGB").save(buf, format="PNG", compress_level=1)
        return buf.getvalue()
    return _encode_png_pure_python(arr)


def decompress_artwork(stored_bytes: bytes) -> bytes:
    """Transparently restore 7ZART v1/v2/v3 compressed artwork back to standard image bytes."""
    if not stored_bytes:
        return b""
    try:
        if stored_bytes.startswith(ART_MAGIC_LZMA):
            return lzma.decompress(stored_bytes[6:])
        if stored_bytes.startswith(ART_MAGIC_PLANAR):
            return _decode_7zart_planar(stored_bytes)
        if stored_bytes.startswith(ART_MAGIC_JPEG):
            return _decode_7zart_jpeg(stored_bytes)
    except Exception:
        pass
    return stored_bytes


def compress_artwork_lossless(art_bytes: bytes) -> tuple[bytes, dict]:
    """Race 100% lossless artwork compressors (including 7ZART-JPEG for JPEGs) and keep smallest."""
    if not art_bytes:
        return b"", {"codec": "", "orig_bytes": 0, "stored_bytes": 0, "savings_pct": 0.0}

    raw_img = decompress_artwork(art_bytes)
    cache_key = hashlib.sha256(raw_img).digest()
    cached = _ART_COMP_CACHE.get(cache_key)
    if cached is not None:
        return cached[0], dict(cached[1])

    orig_len = len(raw_img)
    mime = detect_image_mime(raw_img)
    candidates: list[tuple[str, bytes]] = [("Raw", raw_img)]

    # 1. Raw LZMA2 Extreme wrapper
    try:
        lz_raw = ART_MAGIC_LZMA + lzma2_compress(raw_img, 9 | lzma.PRESET_EXTREME, 273, 128, 16 * 1024 * 1024, lc=0)
        candidates.append(("7ZART-LZMA2", lz_raw))
    except Exception:
        pass

    # 2. JPEG: lossless metadata strip + jpegtran (if present) + 7ZART-JPEG (bit-exact DCT Huffman->LZMA2)
    if mime == "image/jpeg":
        stripped = _strip_jpeg_metadata_lossless(raw_img)
        if len(stripped) < orig_len:
            candidates.append(("JPEG-Clean", stripped))
        opt_jpg = _jpegtran_optimize_lossless(stripped)
        if len(opt_jpg) < len(stripped):
            candidates.append(("JPEG-LosslessOpt", opt_jpg))
        best_jpg = opt_jpg if len(opt_jpg) <= len(stripped) else stripped

        # Pure-Python bit-exact JPEG entropy-to-LZMA2 recompressor (SOF0 baseline & SOF2 progressive)
        try:
            zjpg = _encode_7zart_jpeg(best_jpg)
            candidates.append(("7ZART-JPEG", zjpg))
        except Exception as exc:
            fn = globals().get("_v_log")
            if callable(fn):
                fn("all", "WARN", f"7ZART-JPEG skipped ({exc})")

        if len(best_jpg) < orig_len:
            try:
                lz_jpg = ART_MAGIC_LZMA + lzma2_compress(best_jpg, 9 | lzma.PRESET_EXTREME, 273, 128, 16 * 1024 * 1024, lc=0)
                candidates.append(("JPEG+LZMA2", lz_jpg))
            except Exception:
                pass

    # 3. PNG / BMP / WebP / GIF (non-animated): race Lossless WebP, PNG-9, and 7ZART Planar LZMA2
    elif HAS_PIL and Image is not None:
        try:
            im = Image.open(io.BytesIO(raw_img))
            if getattr(im, "n_frames", 1) == 1:
                has_alpha = im.mode in ("RGBA", "LA") or (im.mode == "P" and "transparency" in im.info)
                conv = im.convert("RGBA" if has_alpha else "RGB")

                try:
                    wbuf = io.BytesIO()
                    conv.save(wbuf, format="WEBP", lossless=True, quality=100, method=6)
                    wbytes = wbuf.getvalue()
                    if wbytes:
                        candidates.append(("WebP-Lossless", wbytes))
                except Exception:
                    pass

                try:
                    pbuf = io.BytesIO()
                    conv.save(pbuf, format="PNG", optimize=True, compress_level=9)
                    pbytes = pbuf.getvalue()
                    if pbytes:
                        candidates.append(("PNG-Opt", pbytes))
                except Exception:
                    pass

                try:
                    arr = np.asarray(conv, dtype=np.uint8)
                    zplanar = _encode_7zart_planar(arr)
                    candidates.append(("7ZART-Planar", zplanar))
                except Exception:
                    pass
        except Exception:
            pass

    best_codec, best_blob = min(candidates, key=lambda item: len(item[1]))

    if best_blob.startswith((ART_MAGIC_LZMA, ART_MAGIC_PLANAR, ART_MAGIC_JPEG)):
        check = decompress_artwork(best_blob)
        if not check or detect_image_mime(check) == "application/octet-stream":
            best_codec, best_blob = "Raw", raw_img

    savings = (1.0 - len(best_blob) / orig_len) * 100.0 if orig_len else 0.0
    info = {
        "codec": best_codec,
        "orig_bytes": orig_len,
        "stored_bytes": len(best_blob),
        "savings_pct": savings,
    }
    if len(_ART_COMP_CACHE) >= 24:
        _ART_COMP_CACHE.clear()
    _ART_COMP_CACHE[cache_key] = (best_blob, dict(info))
    fn = globals().get("_v_log")
    if callable(fn):
        fn("all", "ENC", f"Artwork lossless race -> {best_codec}: {orig_len/1024:.1f} KB -> {len(best_blob)/1024:.1f} KB (-{savings:.1f}%)")
    return best_blob, info


def _decode_id3_text(payload: bytes) -> str:
    if not payload:
        return ""
    enc, raw = payload[0], payload[1:]
    try:
        if enc == 0:
            return raw.decode("latin-1", errors="ignore").strip("\x00 ")
        if enc == 1:
            return raw.decode("utf-16", errors="ignore").strip("\x00 ")
        if enc == 2:
            return raw.decode("utf-16-be", errors="ignore").strip("\x00 ")
        return raw.decode("utf-8", errors="ignore").strip("\x00 ")
    except Exception:
        return ""


def _parse_id3v2(blob: bytes) -> tuple[dict, bytes]:
    tags, art = {}, b""
    if len(blob) < 10 or blob[:3] != b"ID3":
        return tags, art
    ver = blob[3]
    if ver not in (3, 4):
        return tags, art
    tag_size = ((blob[6] & 0x7F) << 21) | ((blob[7] & 0x7F) << 14) | ((blob[8] & 0x7F) << 7) | (blob[9] & 0x7F)
    end = min(len(blob), 10 + tag_size)
    pos = 10
    while pos + 10 <= end:
        fid = blob[pos : pos + 4]
        if fid == b"\x00\x00\x00\x00":
            break
        if ver == 4:
            fsize = ((blob[pos + 4] & 0x7F) << 21) | ((blob[pos + 5] & 0x7F) << 14) | ((blob[pos + 6] & 0x7F) << 7) | (blob[pos + 7] & 0x7F)
        else:
            fsize = struct.unpack(">I", blob[pos + 4 : pos + 8])[0]
        pos += 10
        if fsize <= 0 or pos + fsize > end:
            break
        frame = blob[pos : pos + fsize]
        pos += fsize
        if fid == b"TIT2":
            tags["title"] = _decode_id3_text(frame)
        elif fid == b"TPE1":
            tags["artist"] = _decode_id3_text(frame)
        elif fid == b"TALB":
            tags["album"] = _decode_id3_text(frame)
        elif fid in (b"TYER", b"TDRC"):
            tags["year"] = _decode_id3_text(frame)[:4]
        elif fid == b"APIC" and not art and len(frame) > 4:
            enc = frame[0]
            mime_end = frame.find(b"\x00", 1)
            if mime_end != -1 and mime_end + 2 < len(frame):
                desc_start = mime_end + 2
                if enc in (1, 2):
                    idx = desc_start
                    while idx + 1 < len(frame) and frame[idx : idx + 2] != b"\x00\x00":
                        idx += 2
                    img_start = idx + 2
                else:
                    idx = frame.find(b"\x00", desc_start)
                    img_start = (idx + 1) if idx != -1 else desc_start
                if img_start < len(frame):
                    art = frame[img_start:]
    return tags, art


def _decode_image_pil(art_bytes: bytes):
    """Decode any cover art bytes (JPEG/PNG/WebP/BMP/GIF/7ZART) into a PIL RGBA Image (with FFmpeg fallback)."""
    if not art_bytes:
        return None
    raw = decompress_artwork(art_bytes)
    if not raw:
        return None
    if HAS_PIL and Image is not None:
        try:
            im = Image.open(io.BytesIO(raw))
            im.load()
            return im.convert("RGBA")
        except Exception:
            pass
        # Fallback: ask ffmpeg to transcode exotic/WebP/corrupt-header images to clean PNG for Pillow
        if FFMPEG_BIN:
            try:
                res = subprocess.run(
                    [FFMPEG_BIN, "-v", "error", "-i", "pipe:0", "-frames:v", "1", "-f", "image2pipe", "-vcodec", "png", "pipe:1"],
                    input=raw, capture_output=True, timeout=6, creationflags=subprocess_flags(),
                )
                if res.returncode == 0 and res.stdout:
                    im = Image.open(io.BytesIO(res.stdout))
                    im.load()
                    return im.convert("RGBA")
            except Exception:
                pass
    return None


def find_folder_cover_art(path_or_dir: str) -> tuple[bytes, str]:
    if os.path.isdir(path_or_dir):
        folder, stem = os.path.abspath(path_or_dir), ""
    else:
        folder = os.path.dirname(os.path.abspath(path_or_dir))
        stem = os.path.splitext(os.path.basename(path_or_dir))[0].lower()
    if not os.path.isdir(folder):
        return b"", ""
    try:
        entries = os.listdir(folder)
    except OSError:
        return b"", ""
    exact_hits, named_hits, any_hits = [], [], []
    for name in sorted(entries):
        low = name.lower()
        base, ext = os.path.splitext(low)
        if ext not in IMAGE_EXTS:
            continue
        full = os.path.join(folder, name)
        if not os.path.isfile(full):
            continue
        if stem and base == stem:
            exact_hits.append(full)
        elif base in COVER_BASENAMES or any(k in base for k in COVER_BASENAMES):
            rank = next((i for i, k in enumerate(COVER_BASENAMES) if k in base), 99)
            named_hits.append((rank, full))
        else:
            try:
                any_hits.append((os.path.getsize(full), full))
            except OSError:
                pass
    chosen = (
        exact_hits[0] if exact_hits
        else (
            sorted(named_hits, key=lambda x: x[0])[0][1] if named_hits
            else (sorted(any_hits, key=lambda x: x[0], reverse=True)[0][1] if any_hits else None)
        )
    )
    if chosen:
        try:
            with open(chosen, "rb") as f:
                return f.read(), os.path.basename(chosen)
        except OSError:
            pass
    return b"", ""


def _extract_wav_tags_art(wav_path: str) -> tuple[dict, bytes, str]:
    tags = {"title": "", "artist": "", "album": "", "year": ""}
    art, src = b"", ""
    try:
        with open(wav_path, "rb") as f:
            head = f.read(12)
            if len(head) == 12 and head[:4] == b"RIFF" and head[8:12] == b"WAVE":
                fsize = os.path.getsize(wav_path)
                while f.tell() + 8 <= fsize:
                    ch = f.read(8)
                    if len(ch) < 8:
                        break
                    cid, csize = ch[:4], struct.unpack("<I", ch[4:8])[0]
                    nxt = f.tell() + csize + (csize & 1)
                    if cid == b"LIST" and csize <= 2 * 1024 * 1024:
                        sub = f.read(csize)
                        if sub[:4] == b"INFO":
                            p = 4
                            while p + 8 <= len(sub):
                                sid, slen = sub[p : p + 4], struct.unpack("<I", sub[p + 4 : p + 8])[0]
                                p += 8
                                val = sub[p : p + slen].decode("utf-8", errors="ignore").strip("\x00 ")
                                p += slen + (slen & 1)
                                if sid == b"INAM" and val:
                                    tags["title"] = val
                                elif sid == b"IART" and val:
                                    tags["artist"] = val
                                elif sid == b"IPRD" and val:
                                    tags["album"] = val
                                elif sid == b"ICRD" and val:
                                    tags["year"] = val[:4]
                    elif cid in (b"id3 ", b"ID3 ") and csize <= 20 * 1024 * 1024:
                        id3_t, id3_a = _parse_id3v2(f.read(csize))
                        for k, v in id3_t.items():
                            if v:
                                tags[k] = v
                        if id3_a:
                            art, src = id3_a, "Embedded ID3"
                    f.seek(min(nxt, fsize))
    except Exception:
        pass
    return tags, art, src


def _extract_mutagen_tags_art(filepath: str) -> tuple[dict, bytes, str, float]:
    tags = {"title": "", "artist": "", "album": "", "year": ""}
    art, src, dur = b"", "", 0.0
    if not HAS_MUTAGEN:
        return tags, art, src, dur
    try:
        mf_easy = mutagen.File(filepath, easy=True)
        if mf_easy is not None:
            if getattr(mf_easy, "info", None):
                dur = float(getattr(mf_easy.info, "length", 0.0) or 0.0)
            for k, keys in (
                ("title", ("title",)),
                ("artist", ("artist", "albumartist")),
                ("album", ("album",)),
                ("year", ("date", "year")),
            ):
                for key in keys:
                    if key in mf_easy and mf_easy[key]:
                        val = str(mf_easy[key][0]).strip()
                        tags[k] = val[:4] if k == "year" else val
                        break
        mf_raw = mutagen.File(filepath)
        if mf_raw is not None:
            pics = getattr(mf_raw, "pictures", None)
            if pics:
                art, src = pics[0].data, "Embedded FLAC"
            elif getattr(mf_raw, "tags", None):
                t = mf_raw.tags
                if hasattr(t, "getall"):
                    apics = t.getall("APIC")
                    if apics:
                        art, src = apics[0].data, "Embedded ID3"
                if not art and "covr" in t and t["covr"]:
                    art, src = bytes(t["covr"][0]), "Embedded MP4"
                if not art and "metadata_block_picture" in t and t["metadata_block_picture"]:
                    try:
                        p = FlacPicture(base64.b64decode(t["metadata_block_picture"][0]))
                        art, src = p.data, "Embedded Ogg"
                    except Exception:
                        pass
    except Exception:
        pass
    return tags, art, src, dur


def _ffprobe_info(filepath: str) -> dict:
    if not FFPROBE_BIN:
        return {}
    try:
        cmd = [FFPROBE_BIN, "-v", "quiet", "-print_format", "json", "-show_format", "-show_streams", filepath]
        res = subprocess.run(cmd, capture_output=True, text=True, timeout=8, creationflags=subprocess_flags())
        if res.returncode == 0 and res.stdout:
            return json.loads(res.stdout)
    except Exception:
        pass
    return {}


def _ffmpeg_extract_art(filepath: str) -> bytes:
    if not FFMPEG_BIN:
        return b""
    for cmd in (
        [FFMPEG_BIN, "-v", "error", "-i", filepath, "-map", "0:v:0", "-c", "copy", "-f", "image2pipe", "-"],
        [FFMPEG_BIN, "-v", "error", "-i", filepath, "-an", "-map", "0:v:0", "-frames:v", "1", "-vcodec", "png", "-f", "image2pipe", "-"],
    ):
        try:
            res = subprocess.run(cmd, capture_output=True, timeout=6, creationflags=subprocess_flags())
            if res.returncode == 0 and len(res.stdout) > 256 and detect_image_mime(res.stdout) != "application/octet-stream":
                return res.stdout
        except Exception:
            continue
    return b""


def extract_any_metadata_and_art(filepath: str) -> tuple[dict, bytes, str]:
    ext = os.path.splitext(filepath)[1].lower()
    tags = {
        "title": os.path.splitext(os.path.basename(filepath))[0],
        "artist": "",
        "album": "",
        "year": "",
    }
    art, art_source = b"", ""

    if ext == ".7zlaf":
        info = peek_audio_info(filepath)
        tags.update({k: v for k, v in info["tags"].items() if v})
        try:
            with open(filepath, "rb") as f:
                head = f.read(HDR_V5_SIZE)
                if head[:6] == MAGIC_V5 and len(head) >= HDR_V5_SIZE:
                    *_, tlen, alen = struct.unpack(HDR_V5_FMT, head[len(MAGIC_V5) : HDR_V5_SIZE])
                    if alen > 0:
                        f.seek(HDR_V5_SIZE + tlen)
                        art, art_source = decompress_artwork(f.read(alen)), "Embedded .7ZLAF"
        except Exception:
            pass
    elif ext == ".wav":
        wt, wa, ws = _extract_wav_tags_art(filepath)
        for k, v in wt.items():
            if v:
                tags[k] = v
        if wa:
            art, art_source = wa, ws
    else:
        mt, ma, ms, _ = _extract_mutagen_tags_art(filepath)
        for k, v in mt.items():
            if v:
                tags[k] = v
        if ma:
            art, art_source = ma, ms
        if (not tags["artist"] or not art) and FFPROBE_BIN:
            probe = _ffprobe_info(filepath)
            fmt_tags = {k.lower(): str(v) for k, v in (probe.get("format", {}).get("tags") or {}).items()}
            for st in probe.get("streams", []):
                for k, v in (st.get("tags") or {}).items():
                    fmt_tags.setdefault(k.lower(), str(v))
            if fmt_tags.get("title"):
                tags["title"] = fmt_tags["title"]
            if fmt_tags.get("artist") and not tags["artist"]:
                tags["artist"] = fmt_tags["artist"]
            if fmt_tags.get("album") and not tags["album"]:
                tags["album"] = fmt_tags["album"]
            if (fmt_tags.get("date") or fmt_tags.get("year")) and not tags["year"]:
                tags["year"] = (fmt_tags.get("date") or fmt_tags.get("year"))[:4]
            if not art:
                has_pic = any(
                    st.get("codec_type") == "video" and (st.get("disposition", {}).get("attached_pic") == 1 or st.get("codec_name") in ("mjpeg", "png", "webp"))
                    for st in probe.get("streams", [])
                )
                if has_pic:
                    fa = _ffmpeg_extract_art(filepath)
                    if fa:
                        art, art_source = fa, "Embedded"

    if not art:
        fa, fname = find_folder_cover_art(filepath)
        if fa:
            art, art_source = fa, f"Folder ({fname})"

    return tags, art, art_source


def write_tags_art_to_file(filepath: str, new_tags: dict, new_art_bytes: bytes) -> str:
    ext = os.path.splitext(filepath)[1].lower()
    if ext == ".7zlaf":
        with open(filepath, "rb") as f:
            magic = f.read(6)
        if magic == MAGIC_V5:
            ainfo = update_7zlaf_v5_tags_art(filepath, new_tags, new_art_bytes)
            if ainfo.get("orig_bytes") and ainfo.get("stored_bytes") < ainfo["orig_bytes"]:
                return (
                    f"Embedded ({ainfo['codec']}: {ainfo['orig_bytes']/1024:.0f}->"
                    f"{ainfo['stored_bytes']/1024:.0f} KB, -{ainfo['savings_pct']:.1f}%)."
                )
            return "Embedded into .7ZLAF v5 (zero re-encoding)."

    if HAS_MUTAGEN and ext in (".mp3", ".flac", ".m4a", ".ogg", ".opus"):
        try:
            mime = detect_image_mime(new_art_bytes) if new_art_bytes else "image/jpeg"
            if ext == ".mp3":
                audio = MP3(filepath)
                if audio.tags is None:
                    audio.add_tags()
                if new_tags.get("title"):
                    audio.tags.setall("TIT2", [TIT2(encoding=3, text=new_tags["title"])])
                if new_tags.get("artist"):
                    audio.tags.setall("TPE1", [TPE1(encoding=3, text=new_tags["artist"])])
                if new_tags.get("album"):
                    audio.tags.setall("TALB", [TALB(encoding=3, text=new_tags["album"])])
                if new_tags.get("year"):
                    audio.tags.setall("TDRC", [TDRC(encoding=3, text=new_tags["year"])])
                if new_tags.get("genre"):
                    audio.tags.setall("TCON", [TCON(encoding=3, text=new_tags["genre"])])
                if new_art_bytes:
                    audio.tags.delall("APIC")
                    audio.tags.add(APIC(encoding=3, mime=mime, type=3, desc="Cover", data=new_art_bytes))
                audio.save()
                return "Saved into MP3 ID3v2 tags."
            if ext == ".flac":
                audio = FLAC(filepath)
                for k, fk in (("title", "title"), ("artist", "artist"), ("album", "album"), ("year", "date"), ("genre", "genre")):
                    if new_tags.get(k):
                        audio[fk] = [new_tags[k]]
                if new_art_bytes:
                    pic = FlacPicture()
                    pic.type, pic.mime, pic.desc, pic.data = 3, mime, "Cover", new_art_bytes
                    audio.clear_pictures()
                    audio.add_picture(pic)
                audio.save()
                return "Saved into FLAC metadata."
            if ext == ".m4a":
                audio = MP4(filepath)
                for k, mk in (("title", "\xa9nam"), ("artist", "\xa9ART"), ("album", "\xa9alb"), ("year", "\xa9day"), ("genre", "\xa9gen")):
                    if new_tags.get(k):
                        audio[mk] = [new_tags[k]]
                if new_art_bytes:
                    fmt = MP4Cover.FORMAT_PNG if mime == "image/png" else MP4Cover.FORMAT_JPEG
                    audio["covr"] = [MP4Cover(new_art_bytes, imageformat=fmt)]
                audio.save()
                return "Saved into M4A/MP4 tags."
            if ext in (".ogg", ".opus"):
                audio = OggVorbis(filepath) if ext == ".ogg" else OggOpus(filepath)
                for k, fk in (("title", "title"), ("artist", "artist"), ("album", "album"), ("year", "date"), ("genre", "genre")):
                    if new_tags.get(k):
                        audio[fk] = [new_tags[k]]
                if new_art_bytes:
                    pic = FlacPicture()
                    pic.type, pic.mime, pic.desc, pic.data = 3, mime, "Cover", new_art_bytes
                    audio["metadata_block_picture"] = [base64.b64encode(pic.write()).decode("ascii")]
                audio.save()
                return f"Saved into {ext.upper()} tags."
        except Exception:
            pass

    if new_art_bytes:
        img_ext = ".png" if detect_image_mime(new_art_bytes) == "image/png" else ".jpg"
        sidecar = os.path.join(os.path.dirname(os.path.abspath(filepath)), f"cover{img_ext}")
        with open(sidecar, "wb") as f:
            f.write(new_art_bytes)
        return f"Saved cover as {os.path.basename(sidecar)}."
    return "Updated in player session."


def decode_any_audio(filepath: str) -> tuple[dict, bytes]:
    _check_decode_cancelled()
    ext = os.path.splitext(filepath)[1].lower()
    if ext == ".7zlaf":
        return decode_7zlaf(filepath)

    try:
        file_sz = os.path.getsize(filepath)
    except OSError:
        file_sz = 0

    if ext == ".wav":
        try:
            with wave.open(filepath, "rb") as wf:
                if wf.getcomptype() == "NONE" and wf.getsampwidth() in (1, 2, 3, 4):
                    ch, sw, sr, frames = wf.getnchannels(), wf.getsampwidth(), wf.getframerate(), wf.getnframes()
                    pcm = wf.readframes(frames)
                    _check_decode_cancelled()
                    tags, art, art_src = extract_any_metadata_and_art(filepath)
                    return {
                        "version": 0, "channels": ch, "sample_width": sw, "sample_rate": sr,
                        "num_frames": frames, "duration": frames / sr if sr else 0.0,
                        "mode_label": f"WAV PCM ({sw * 8}-bit)", "tags": tags, "art_bytes": art, "art_source": art_src,
                        "pcm_uncompressed_bytes": len(pcm), "audio_compressed_bytes": len(pcm),
                        "file_total_bytes": file_sz, "art_stored_bytes": len(art),
                        "art_orig_bytes": len(art), "art_codec": art_src or ("Raw" if art else ""),
                    }, pcm
        except DecodeCancelled:
            raise
        except Exception:
            pass

    tags, art, art_src = extract_any_metadata_and_art(filepath)
    _check_decode_cancelled()
    emb_art_len = len(art) if (art and not art_src.startswith("Folder")) else 0

    if FFMPEG_BIN:
        probe = _ffprobe_info(filepath)
        _check_decode_cancelled()
        a_stream = next((s for s in probe.get("streams", []) if s.get("codec_type") == "audio"), {})
        sr = int(a_stream.get("sample_rate") or 44100)
        ch = int(a_stream.get("channels") or 2)
        codec_name = (a_stream.get("codec_name") or ext.lstrip(".")).upper()
        raw_bits = int(a_stream.get("bits_per_raw_sample") or a_stream.get("bits_per_sample") or 0)
        sfmt = a_stream.get("sample_fmt") or ""

        if raw_bits == 24 or "s24" in codec_name.lower():
            out_fmt, sw = "s24le", 3
        elif raw_bits == 32 and sfmt == "s32":
            out_fmt, sw = "s32le", 4
        else:
            out_fmt, sw = "s16le", 2

        cmd = [
            FFMPEG_BIN, "-v", "error", "-i", filepath, "-vn", "-map", "0:a:0",
            "-ac", str(ch), "-ar", str(sr), "-f", out_fmt, "-acodec", f"pcm_{out_fmt}", "-",
        ]
        cf = getattr(_DECODE_TLS, "cancel_flag", None)
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, creationflags=subprocess_flags())
        chunks = []
        try:
            while True:
                if cf is not None and cf.value != 0:
                    proc.kill()
                    proc.wait(timeout=2)
                    raise DecodeCancelled()
                buf = proc.stdout.read(262144)
                if not buf:
                    break
                chunks.append(buf)
            proc.wait(timeout=5)
        except DecodeCancelled:
            raise
        except Exception:
            try:
                proc.kill()
            except Exception:
                pass
            chunks = []
        finally:
            proc.stdout.close()
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)

        pcm = b"".join(chunks)
        if proc.returncode == 0 and pcm:
            fb = ch * sw
            if len(pcm) % fb != 0:
                pcm = pcm[: len(pcm) - (len(pcm) % fb)]
            frames = len(pcm) // fb
            aud_comp = max(0, file_sz - emb_art_len) if file_sz else 0
            return {
                "version": 0, "channels": ch, "sample_width": sw, "sample_rate": sr,
                "num_frames": frames, "duration": frames / sr if sr else 0.0,
                "mode_label": f"{codec_name} (FFmpeg)", "tags": tags, "art_bytes": art, "art_source": art_src,
                "pcm_uncompressed_bytes": len(pcm), "audio_compressed_bytes": aud_comp,
                "file_total_bytes": file_sz, "art_stored_bytes": len(art),
                "art_orig_bytes": len(art), "art_codec": art_src or ("Raw" if art else ""),
            }, pcm

    if HAS_SOUNDFILE:
        _check_decode_cancelled()
        info = sf.info(filepath)
        subtype = (info.subtype or "").upper()
        if "24" in subtype:
            arr, sr = sf.read(filepath, dtype="int32", always_2d=True)
            sw, pcm = 3, int64_to_pcm(arr.astype(np.int64) >> 8, 3)
        elif "32" in subtype and "PCM" in subtype:
            arr, sr = sf.read(filepath, dtype="int32", always_2d=True)
            sw, pcm = 4, arr.astype("<i4").tobytes()
        else:
            arr, sr = sf.read(filepath, dtype="int16", always_2d=True)
            sw, pcm = 2, arr.astype("<i2").tobytes()
        frames, ch = arr.shape
        aud_comp = max(0, file_sz - emb_art_len) if file_sz else 0
        return {
            "version": 0, "channels": ch, "sample_width": sw, "sample_rate": int(sr),
            "num_frames": int(frames), "duration": frames / sr if sr else 0.0,
            "mode_label": f"{info.format} ({info.subtype})", "tags": tags, "art_bytes": art, "art_source": art_src,
            "pcm_uncompressed_bytes": len(pcm), "audio_compressed_bytes": aud_comp,
            "file_total_bytes": file_sz, "art_stored_bytes": len(art),
            "art_orig_bytes": len(art), "art_codec": art_src or ("Raw" if art else ""),
        }, pcm

    raise RuntimeError(f"Cannot decode '{os.path.basename(filepath)}'. Install 'ffmpeg' or 'pip install soundfile'.")


def peek_audio_info(filepath: str) -> dict:
    ext = os.path.splitext(filepath)[1].lower()
    info = {
        "path": filepath,
        "ext": ext.lstrip(".").upper(),
        "version": 0,
        "duration": 0.0,
        "tags": {"title": os.path.splitext(os.path.basename(filepath))[0], "artist": "", "album": "", "year": ""},
        "has_embedded_art": False,
    }
    if ext == ".7zlaf":
        try:
            with open(filepath, "rb") as f:
                head = f.read(max(HDR_V1_SIZE, HDR_V2_SIZE, HDR_V3_SIZE, HDR_V4_SIZE, HDR_V5_SIZE))
                magic = head[:6]
                if magic == MAGIC_V5 and len(head) >= HDR_V5_SIZE:
                    ch, sw, sr, frames, *_mid, tag_len, art_len = struct.unpack(
                        HDR_V5_FMT, head[len(MAGIC_V5) : HDR_V5_SIZE]
                    )
                    info["version"] = 5
                    info["duration"] = frames / sr if sr else 0.0
                    info["has_embedded_art"] = art_len > 0
                    if tag_len > 0:
                        f.seek(HDR_V5_SIZE)
                        parsed = json.loads(f.read(tag_len).decode("utf-8", errors="ignore"))
                        for k in ("title", "artist", "album", "year"):
                            if parsed.get(k):
                                info["tags"][k] = str(parsed[k])
                elif magic in (MAGIC_V1, MAGIC_V2, MAGIC_V3, MAGIC_V4) and len(head) >= 22:
                    ch, sw, sr, frames = struct.unpack("<HHIQ", head[6:22])
                    info["version"] = magic[5]
                    info["duration"] = frames / sr if sr else 0.0
        except Exception:
            pass
        return info

    if ext == ".wav":
        try:
            with wave.open(filepath, "rb") as wf:
                sr = wf.getframerate()
                info["duration"] = wf.getnframes() / sr if sr else 0.0
        except Exception:
            pass
        wt, wa, _ = _extract_wav_tags_art(filepath)
        for k, v in wt.items():
            if v:
                info["tags"][k] = v
        info["has_embedded_art"] = bool(wa)
        return info

    if HAS_MUTAGEN:
        mt, ma, _, dur = _extract_mutagen_tags_art(filepath)
        for k, v in mt.items():
            if v:
                info["tags"][k] = v
        info["has_embedded_art"] = bool(ma)
        info["duration"] = dur
        return info

    if FFPROBE_BIN:
        probe = _ffprobe_info(filepath)
        fmt = probe.get("format") or {}
        if fmt.get("duration"):
            try:
                info["duration"] = float(fmt["duration"])
            except ValueError:
                pass
        ft = {k.lower(): str(v) for k, v in (fmt.get("tags") or {}).items()}
        for k in ("title", "artist", "album"):
            if ft.get(k):
                info["tags"][k] = ft[k]
        info["has_embedded_art"] = any(
            st.get("codec_type") == "video" and st.get("disposition", {}).get("attached_pic") == 1
            for st in probe.get("streams", [])
        )
    return info


# ---------------------------------------------------------------------------
# Native C + pthreads SIMD Fast Decoder Accelerator & System RAM Helper
# ---------------------------------------------------------------------------

class DecodeCancelled(Exception):
    pass


def _get_system_ram_bytes() -> tuple[int, int]:
    """Return (total_bytes, available_bytes) from /proc/meminfo on Linux."""
    total = avail = 0
    try:
        with open("/proc/meminfo", "r", encoding="utf-8") as f:
            for line in f:
                if line.startswith("MemTotal:"):
                    total = int(line.split()[1]) * 1024
                elif line.startswith("MemAvailable:"):
                    avail = int(line.split()[1]) * 1024
    except OSError:
        pass
    if total <= 0:
        total = 8 * 1024 * 1024 * 1024
    if avail <= 0:
        avail = total // 2
    return total, avail


def _load_fast_decoder_lib():
    _sdir = os.path.dirname(os.path.abspath(__file__))
    _so_cands = (
        os.path.join(_BUNDLE_ROOT, "_7zlaf_fast.dll"),
        os.path.join(_BUNDLE_LIBS, "_7zlaf_fast.dll"),
        os.path.join(_sdir, "_7zlaf_fast.dll"),
        os.path.join(_sdir, os.pardir, "build", "native-codec", "_7zlaf_fast.dll"),
    )
    so_path = next((p for p in _so_cands if os.path.isfile(p)), "")
    if not os.path.isfile(so_path):
        return None
    try:
        lib = ctypes.CDLL(so_path)
        lib.fast_decode_leb128.argtypes = [
            ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t
        ]
        lib.fast_decode_leb128.restype = ctypes.c_int

        lib.fast_unpack_rice_to_res.argtypes = [
            ctypes.c_int,
            ctypes.c_void_p, ctypes.c_size_t,
            ctypes.c_void_p, ctypes.c_size_t,
            ctypes.c_void_p, ctypes.c_size_t,
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
            ctypes.c_size_t,
            ctypes.c_void_p,
            ctypes.c_void_p,
        ]
        lib.fast_unpack_rice_to_res.restype = ctypes.c_int

        lib.fast_decode_v5_all.argtypes = [
            ctypes.c_int32, ctypes.c_int32, ctypes.c_int32, ctypes.c_int32, ctypes.c_int32,
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
        ]
        lib.fast_decode_v5_all.restype = ctypes.c_int
        return lib
    except Exception:
        return None


_FAST_LIB = _load_fast_decoder_lib()
_DECODE_TLS = threading.local()


def _check_decode_cancelled():
    cf = getattr(_DECODE_TLS, "cancel_flag", None)
    if cf is not None and cf.value != 0:
        raise DecodeCancelled()


def _cancel_flag_ptr() -> int:
    cf = getattr(_DECODE_TLS, "cancel_flag", None)
    return ctypes.addressof(cf) if cf is not None else 0


def _decompress_lzma_cancellable(blob: bytes) -> bytes:
    """Sub-millisecond cancellable XZ/LZMA2 decompressor (32 KB in / 256 KB out slices)."""
    if not blob:
        return b""
    cf = getattr(_DECODE_TLS, "cancel_flag", None)
    if cf is None:
        return lzma.decompress(blob)
    dec = lzma.LZMADecompressor()
    mv = memoryview(blob)
    n = len(mv)
    out = []
    off = 0
    in_step = 32768
    out_max = 262144
    while off < n or not dec.needs_input:
        if cf.value != 0:
            raise DecodeCancelled()
        if dec.needs_input:
            chunk = mv[off : off + in_step]
            off += len(chunk)
        else:
            chunk = b""
        piece = dec.decompress(chunk, max_length=out_max)
        if piece:
            out.append(piece)
        if dec.eof:
            if dec.unused_data:
                rem = dec.unused_data
                dec = lzma.LZMADecompressor()
                while rem or not dec.needs_input:
                    if cf.value != 0:
                        raise DecodeCancelled()
                    p2 = dec.decompress(rem, max_length=out_max)
                    rem = b""
                    if p2:
                        out.append(p2)
                    if dec.eof:
                        rem = dec.unused_data
                        if rem:
                            dec = lzma.LZMADecompressor()
                        else:
                            break
            if off < n:
                dec = lzma.LZMADecompressor()
            else:
                break
    return b"".join(out)


# ---------------------------------------------------------------------------
# PCM <-> int64 & .7ZLAF v5 Lossless Codec Engine
# ---------------------------------------------------------------------------

def pcm_to_int64(pcm_data: bytes, sample_width: int, channels: int) -> np.ndarray:
    if sample_width == 1:
        arr = np.frombuffer(pcm_data, dtype=np.uint8).astype(np.int64) - 128
    elif sample_width == 2:
        arr = np.frombuffer(pcm_data, dtype="<i2").astype(np.int64)
    elif sample_width == 3:
        raw = np.frombuffer(pcm_data, dtype=np.uint8).reshape(-1, 3)
        arr = (
            raw[:, 0].astype(np.int64)
            | (raw[:, 1].astype(np.int64) << 8)
            | (raw[:, 2].astype(np.int64) << 16)
        )
        arr = np.where(arr >= 0x800000, arr - 0x1000000, arr)
    elif sample_width == 4:
        arr = np.frombuffer(pcm_data, dtype="<i4").astype(np.int64)
    else:
        raise ValueError(f"Unsupported sample width: {sample_width * 8}-bit")
    return arr.reshape(-1, channels)


def int64_to_pcm(samples: np.ndarray, sample_width: int) -> bytes:
    flat = samples.reshape(-1)
    if sample_width == 1:
        return (flat + 128).astype(np.uint8).tobytes()
    if sample_width == 2:
        return flat.astype("<i2").tobytes()
    if sample_width == 3:
        u = np.where(flat < 0, flat + 0x1000000, flat).astype(np.uint32)
        out = np.empty((u.size, 3), dtype=np.uint8)
        out[:, 0], out[:, 1], out[:, 2] = u & 0xFF, (u >> 8) & 0xFF, (u >> 16) & 0xFF
        return out.tobytes()
    if sample_width == 4:
        return flat.astype("<i4").tobytes()
    raise ValueError(f"Unsupported sample width: {sample_width * 8}-bit")


def pcm_to_float32(pcm_data: bytes, sample_width: int, channels: int) -> np.ndarray:
    """Fast direct PCM-to-float32 conversion (avoids unnecessary int64 allocation for 8/16/32-bit)."""
    if sample_width == 2:
        return np.frombuffer(pcm_data, dtype="<i2").reshape(-1, channels).astype(np.float32) * np.float32(1.0 / 32768.0)
    if sample_width == 1:
        return (np.frombuffer(pcm_data, dtype=np.uint8).reshape(-1, channels).astype(np.float32) - np.float32(128.0)) * np.float32(1.0 / 128.0)
    if sample_width == 4:
        return np.frombuffer(pcm_data, dtype="<i4").reshape(-1, channels).astype(np.float32) * np.float32(1.0 / 2147483648.0)
    samples = pcm_to_int64(pcm_data, sample_width, channels)
    return samples.astype(np.float32) / float(1 << (sample_width * 8 - 1))


def quantize_coeffs_v5(a: np.ndarray) -> tuple[np.ndarray, int] | None:
    if a.size == 0:
        return np.empty(0, dtype=np.int16), 0
    max_abs = float(np.max(np.abs(a)))
    if not np.isfinite(max_abs) or max_abs < 1e-9:
        return None
    bits = int(np.ceil(np.log2(max_abs + 1e-12)))
    shift = min(15, max(0, 15 - bits))
    while shift >= 0:
        q = np.rint(a * (1 << shift)).astype(np.int64)
        if np.max(np.abs(q)) <= 32767:
            return q.astype(np.int16), shift
        shift -= 1
    return None


def apply_joint_lpc_residuals(x, q_self, q_cross, shift, y_pad) -> np.ndarray:
    p, c, n = len(q_self), len(q_cross), len(x)
    if p == 0 and c == 0:
        return x.copy()
    if n <= p:
        return np.empty(0, dtype=np.int64)
    acc = np.zeros(n - p, dtype=np.int64)
    for k in range(p):
        qk = int(q_self[k])
        if qk:
            acc += qk * x[p - 1 - k : n - 1 - k]
    if c > 0 and y_pad is not None:
        for j in range(c):
            qj = int(q_cross[j])
            if qj:
                acc += qj * y_pad[p + j : n + j]
    acc >>= shift
    return x[p:] - acc


def estimate_res_bits(res: np.ndarray, part_size: int) -> float:
    n = len(res)
    if n == 0:
        return 0.0
    zz = ((res << 1) ^ (res >> 63)).astype(np.uint64)
    cost, n_full = 0.0, n // part_size
    if n_full > 0:
        mat = zz[: n_full * part_size].reshape(n_full, part_size)
        means = mat.mean(axis=1)
        k_arr = np.clip(np.where(means > 0.5, np.floor(np.log2(np.maximum(means * 0.693147, 1e-9))), 0.0), 0, 24).astype(np.uint64)
        q_means = (mat >> k_arr[:, None]).mean(axis=1)
        pm = np.maximum(q_means, 1e-12)
        h_q = np.where(q_means > 1e-12, (pm + 1.0) * np.log2(pm + 1.0) - pm * np.log2(pm), 0.0)
        cost += float(np.sum(part_size * (k_arr + h_q) + 2.2))
    rem = n % part_size
    if rem > 0:
        tail = zz[n_full * part_size :]
        m = float(tail.mean())
        k = int(np.clip(np.floor(np.log2(max(m * 0.693147, 1e-9))), 0, 24)) if m > 0.5 else 0
        qm = float((tail >> np.uint64(k)).mean())
        hq = ((qm + 1.0) * np.log2(qm + 1.0) - qm * np.log2(qm)) if qm > 1e-12 else 0.0
        cost += rem * (k + hq) + 2.2
    return cost


def find_best_cov_lpc_v5(x, max_order, sample_width, part_size, y_ref=None, cross_radius=0):
    n, overhead_base = len(x), 24.0
    best_order = best_cross = best_shift = 0
    best_qs = np.empty(0, dtype=np.int16)
    best_qc = np.empty(0, dtype=np.int16)
    best_res = x.copy()
    best_cost = overhead_base + estimate_res_bits(best_res, part_size)

    if n <= 2:
        return best_order, best_cross, best_shift, best_qs, best_qc, x[:0], best_res, best_cost
    if np.all(x == x[0]):
        if x[0] != 0:
            q1, r1 = np.array([1], dtype=np.int16), np.zeros(n - 1, dtype=np.int64)
            c1 = overhead_base + 14.0 + sample_width * 8.0
            if c1 < best_cost:
                return 1, 0, 0, q1, best_qc, x[:1].copy(), r1, c1
        return best_order, best_cross, best_shift, best_qs, best_qc, x[:0], best_res, best_cost

    eff_p = min(max_order, n - 4)
    if eff_p < 1:
        return best_order, best_cross, best_shift, best_qs, best_qc, x[:0], best_res, best_cost

    use_cross = (y_ref is not None) and (cross_radius > 0) and (n > eff_p + 2 * cross_radius + 8)
    c_taps = (2 * cross_radius + 1) if use_cross else 0
    y_pad = np.pad(y_ref, (cross_radius, cross_radius), mode="constant") if use_cross else None

    win_x = sliding_window_view(x.astype(np.float64), eff_p + 1)[:, ::-1]
    target, Xs = win_x[:, 0], win_x[:, 1:]
    M = len(target)
    A = np.concatenate((Xs, sliding_window_view(y_pad.astype(np.float64)[eff_p : n + 2 * cross_radius], c_taps)), axis=1) if use_cross else Xs

    G, rhs, y_energy = A.T @ A, A.T @ target, float(target @ target)
    if y_energy <= 1e-12:
        return best_order, best_cross, best_shift, best_qs, best_qc, x[:0], best_res, best_cost

    diag_mean = float(np.mean(np.diag(G)))
    cand_orders = sorted(set(o for o in (1, 2, 4, 6, 8, 12, 16, 20, 24, 32, 40, 48, 56, 64) if o <= eff_p))
    screened = []
    for hc in ((0, 1) if use_cross else (0,)):
        for p in (([0] + cand_orders) if hc == 1 else cand_orders):
            idx = (list(range(p)) + list(range(eff_p, eff_p + c_taps))) if hc == 1 else list(range(p))
            if not idx:
                continue
            G_base, rhs_sub = G[np.ix_(idx, idx)], rhs[idx]
            for reg in ((1e-7, 1e-4) if p >= 20 else (1e-7,)):
                G_sub = G_base.copy()
                G_sub.flat[:: len(idx) + 1] += diag_mean * reg + 1e-9
                try:
                    w = np.linalg.solve(G_sub, rhs_sub)
                except np.linalg.LinAlgError:
                    continue
                if not np.all(np.isfinite(w)):
                    continue
                sse = max(1e-12, y_energy - float(w @ rhs_sub))
                mdl = 0.5 * M * np.log2(sse / M) + len(idx) * 13.0 + p * sample_width * 7.0
                screened.append((mdl, p, hc, w))

    screened.sort(key=lambda item: item[0])
    for _, p, hc, w in screened[:5]:
        quant = quantize_coeffs_v5(w)
        if quant is None:
            continue
        q_all, shift = quant
        q_s, q_c = q_all[:p], (q_all[p:] if hc else np.empty(0, dtype=np.int16))
        res = apply_joint_lpc_residuals(x, q_s, q_c, shift, y_pad if hc else None)
        cost = overhead_base + (p + len(q_c)) * 13.5 + p * sample_width * 7.5 + estimate_res_bits(res, part_size)
        if cost < best_cost:
            best_cost, best_order, best_cross, best_shift = cost, p, hc, shift
            best_qs, best_qc, best_res = q_s, q_c, res

    warmup = x[:best_order].copy() if best_order > 0 else np.empty(0, dtype=np.int64)
    return best_order, best_cross, best_shift, best_qs, best_qc, warmup, best_res, best_cost


def lms_encode_stage(R_mat: np.ndarray, taps: int, shift: int) -> np.ndarray:
    max_n, M = R_mat.shape
    E_mat = np.zeros((max_n, M), dtype=np.int64)
    if max_n == 0 or M == 0:
        return E_mat
    X = np.zeros((taps + max_n, M), dtype=np.int64)
    SX = np.zeros((taps + max_n, M), dtype=np.int8)
    w = np.zeros((taps, M), dtype=np.int64)
    for t in range(max_n):
        row = taps + t
        pred = np.sum(w * X[row - taps : row], axis=0) >> shift
        r_t = R_mat[t]
        e_t = r_t - pred
        E_mat[t] = e_t
        se = np.sign(e_t).astype(np.int8)
        np.clip(w + se * SX[row - taps : row], -8192, 8192, out=w)
        X[row] = r_t
        SX[row] = np.sign(r_t).astype(np.int8)
    return E_mat


def lms_decode_stage(E_mat: np.ndarray, taps: int, shift: int) -> np.ndarray:
    max_n, M = E_mat.shape
    if max_n == 0 or M == 0:
        return E_mat.copy()

    def _run_slice(s: int, e: int) -> np.ndarray:
        sub_E, mc = E_mat[:, s:e], e - s
        X = np.zeros((taps + max_n, mc), dtype=np.int64)
        SX = np.zeros((taps + max_n, mc), dtype=np.int8)
        w = np.zeros((taps, mc), dtype=np.int64)
        for t in range(max_n):
            row = taps + t
            pred = np.sum(w * X[row - taps : row], axis=0) >> shift
            e_t = sub_E[t]
            r_t = e_t + pred
            se = np.sign(e_t).astype(np.int8)
            np.clip(w + se * SX[row - taps : row], -8192, 8192, out=w)
            X[row] = r_t
            SX[row] = np.sign(r_t).astype(np.int8)
        return X[taps:]

    n_threads = min(8, os.cpu_count() or 1)
    if M >= 128 and n_threads > 1:
        step = (M + n_threads - 1) // n_threads
        ranges = [(s, min(M, s + step)) for s in range(0, M, step)]
        with concurrent.futures.ThreadPoolExecutor(max_workers=len(ranges)) as ex:
            return np.concatenate(list(ex.map(lambda ab: _run_slice(ab[0], ab[1]), ranges)), axis=1)
    return _run_slice(0, M)


def encode_single_block_v5(blk, max_order, cross_radius, sample_width, part_size) -> dict:
    blen, channels = blk.shape
    if channels == 2:
        L, R = blk[:, 0], blk[:, 1]
        S = L - R
        M = R + (S >> 1)
        rL0 = find_best_cov_lpc_v5(L, max_order, sample_width, part_size)
        rR0 = find_best_cov_lpc_v5(R, max_order, sample_width, part_size)
        rM0 = find_best_cov_lpc_v5(M, max_order, sample_width, part_size)
        rR_L = find_best_cov_lpc_v5(R, max_order, sample_width, part_size, y_ref=L, cross_radius=cross_radius)
        rL_R = find_best_cov_lpc_v5(L, max_order, sample_width, part_size, y_ref=R, cross_radius=cross_radius)
        rS_M = find_best_cov_lpc_v5(S, max_order, sample_width, part_size, y_ref=M, cross_radius=cross_radius)
        mode, cost, c0, c1 = min(
            (
                (1, rL0[7] + rR_L[7] + 32.0, rL0, rR_L),
                (2, rR0[7] + rL_R[7] + 32.0, rR0, rL_R),
                (3, rM0[7] + rS_M[7] + 32.0, rM0, rS_M),
            ),
            key=lambda item: item[1],
        )
        return {"len": blen, "stereo_mode": mode, "channels": (c0, c1), "cost": cost}
    ch_res = tuple(find_best_cov_lpc_v5(blk[:, c], max_order, sample_width, part_size) for c in range(channels))
    return {"len": blen, "stereo_mode": 0, "channels": ch_res, "cost": sum(cr[7] for cr in ch_res) + 32.0}


def optimize_variable_block_v5(blk, min_block, max_order, cross_radius, sample_width, part_size):
    blen = blk.shape[0]
    whole = encode_single_block_v5(blk, max_order, cross_radius, sample_width, part_size)
    if blen <= min_block or (blen % 2) != 0:
        return [whole], whole["cost"]
    half = blen // 2
    left_blk, right_blk = blk[:half], blk[half:]
    if half < 4096:
        e_l, e_r = float(np.mean(np.abs(left_blk))) + 1.0, float(np.mean(np.abs(right_blk))) + 1.0
        if max(e_l / e_r, e_r / e_l) < 1.25:
            return [whole], whole["cost"]
    l_list, l_cost = optimize_variable_block_v5(left_blk, min_block, max_order, cross_radius, sample_width, part_size)
    r_list, r_cost = optimize_variable_block_v5(right_blk, min_block, max_order, cross_radius, sample_width, part_size)
    return (l_list + r_list, l_cost + r_cost) if (l_cost + r_cost < whole["cost"]) else ([whole], whole["cost"])


def compute_opt_k(seg: np.ndarray) -> int:
    m = float(seg.mean())
    if m <= 0.5:
        return 0
    k_est = int(np.clip(np.floor(np.log2(m * 0.693147)), 0, 24))
    best_k, best_bits, L = k_est, None, len(seg)
    for k in range(max(0, k_est - 1), min(25, k_est + 3)):
        qm = float((seg >> np.uint64(k)).mean())
        hq = ((qm + 1.0) * np.log2(qm + 1.0) - qm * np.log2(qm)) if qm > 1e-12 else 0.0
        bits = L * (k + hq)
        if best_bits is None or bits < best_bits:
            best_bits, best_k = bits, k
    return best_k


def _process_superframe_chunk_v5(args):
    superframes, min_block, max_order, cross_radius, use_lms, sample_width, part_size = args
    channels = superframes[0].shape[1]
    chosen_all = []
    for sf in superframes:
        blks, _ = optimize_variable_block_v5(sf, min_block, max_order, cross_radius, sample_width, part_size)
        chosen_all.extend(blks)

    blk_lens, stereo_modes, orders, has_crosses, shifts = [], [], [], [], []
    self_coeffs, cross_coeffs, warmups, res_list = [], [], [], []
    for blk_info in chosen_all:
        blk_lens.append(blk_info["len"])
        stereo_modes.append(blk_info["stereo_mode"])
        for order, has_cross, shift, q_s, q_c, warmup, res, _ in blk_info["channels"]:
            orders.append(order)
            has_crosses.append(has_cross)
            shifts.append(shift)
            if len(q_s):
                self_coeffs.append(q_s)
            if has_cross and len(q_c):
                cross_coeffs.append(q_c)
            if len(warmup):
                warmups.append(warmup)
            res_list.append(res)

    n_cb = len(res_list)
    lms_modes = np.zeros(n_cb, dtype=np.uint8)
    if use_lms and n_cb > 0:
        lens = np.array([len(r) for r in res_list], dtype=np.int64)
        max_n = int(lens.max()) if lens.size else 0
        if max_n > 64:
            R_mat = np.zeros((max_n, n_cb), dtype=np.int64)
            best_costs = np.zeros(n_cb, dtype=np.float64)
            for i, r in enumerate(res_list):
                if len(r):
                    R_mat[: len(r), i] = r
                    best_costs[i] = estimate_res_bits(r, part_size)
            best_res_list = list(res_list)
            E_16_10, E_16_8 = lms_encode_stage(R_mat, 16, 10), lms_encode_stage(R_mat, 16, 8)
            for mode_id, E_mat in (
                (1, E_16_10), (2, E_16_8),
                (3, lms_encode_stage(R_mat, 32, 9)),
                (4, lms_encode_stage(R_mat, 64, 10)),
                (5, lms_encode_stage(R_mat, 64, 8)),
                (6, lms_encode_stage(E_16_10, 64, 10)),
                (7, lms_encode_stage(E_16_8, 64, 9)),
            ):
                for i in range(n_cb):
                    L = int(lens[i])
                    if L <= 64:
                        continue
                    cand = E_mat[:L, i]
                    c_bits = estimate_res_bits(cand, part_size) + 4.0
                    if c_bits < best_costs[i]:
                        best_costs[i], lms_modes[i], best_res_list[i] = c_bits, mode_id, cand.copy()
            res_list = best_res_list

    num_blks = len(blk_lens)
    per_ch_res, per_ch_plens, per_ch_kopts = [], [], []
    for c in range(channels):
        c_res_parts, c_plens, c_kopts = [], [], []
        for b in range(num_blks):
            res = res_list[b * channels + c]
            if len(res):
                c_res_parts.append(res)
                zz = ((res << 1) ^ (res >> 63)).astype(np.uint64)
                for off in range(0, len(zz), part_size):
                    seg = zz[off : off + part_size]
                    c_plens.append(len(seg))
                    c_kopts.append(compute_opt_k(seg))
        per_ch_res.append(np.concatenate(c_res_parts) if c_res_parts else np.empty(0, dtype=np.int64))
        per_ch_plens.append(np.array(c_plens, dtype="<u2"))
        per_ch_kopts.append(np.array(c_kopts, dtype=np.uint8))

    return (
        np.array(blk_lens, dtype="<u2"), np.array(stereo_modes, dtype=np.uint8),
        np.array(orders, dtype=np.uint8), np.array(has_crosses, dtype=np.uint8),
        np.array(shifts, dtype=np.uint8), lms_modes,
        np.concatenate(self_coeffs) if self_coeffs else np.empty(0, dtype="<i2"),
        np.concatenate(cross_coeffs) if cross_coeffs else np.empty(0, dtype="<i2"),
        np.concatenate(warmups) if warmups else np.empty(0, dtype=np.int64),
        per_ch_res, per_ch_plens, per_ch_kopts,
    )


def encode_leb128(vals: np.ndarray) -> bytes:
    out = bytearray()
    for v in vals.tolist():
        x = int(v)
        while x >= 0x80:
            out.append((x & 0x7F) | 0x80)
            x >>= 7
        out.append(x)
    return bytes(out)


def decode_leb128(data: bytes, count: int) -> np.ndarray:
    out = np.empty(count, dtype=np.uint64)
    if count <= 0:
        return out
    if _FAST_LIB is not None:
        buf = np.frombuffer(data, dtype=np.uint8)
        rc = _FAST_LIB.fast_decode_leb128(buf.ctypes.data, buf.size, out.ctypes.data, count)
        if rc == 0:
            return out
    pos = 0
    for i in range(count):
        val = shift = 0
        while True:
            b = data[pos]; pos += 1
            val |= (b & 0x7F) << shift
            if not (b & 0x80):
                break
            shift += 7
        out[i] = val
    return out


def encode_k_delta(all_k: np.ndarray) -> bytes:
    if all_k.size == 0:
        return b""
    d = np.diff(all_k.astype(np.int16), prepend=0)
    return ((d << 1) ^ (d >> 15)).astype(np.uint8).tobytes()


def decode_k_delta(raw: bytes) -> np.ndarray:
    if not raw:
        return np.empty(0, dtype=np.uint8)
    kz = np.frombuffer(raw, dtype=np.uint8).astype(np.int64)
    return np.cumsum((kz >> 1) ^ -(kz & 1)).astype(np.uint8)


def lzma2_compress(data: bytes, preset: int, nice_len: int, depth: int, max_dict: int, lc: int = 0) -> bytes:
    if not data:
        return b""
    d = 65536
    while d < len(data) and d < max_dict:
        d <<= 1
    filt = {
        "id": lzma.FILTER_LZMA2, "preset": preset, "dict_size": d,
        "lc": lc, "lp": 0, "pb": 0, "nice_len": nice_len, "mf": lzma.MF_BT4,
    }
    if depth > 0:
        filt["depth"] = depth
    return lzma.compress(data, format=lzma.FORMAT_XZ, filters=[filt])


def _race_entropy_worker_v5(args):
    kind = args[0]
    if kind == "byteplanes":
        _, zz_flat, preset, nice_len, depth, max_dict = args
        max_z = int(zz_flat.max()) if zz_flat.size else 0
        num_planes = max(1, (max_z.bit_length() + 7) // 8)
        plane_blobs = []
        for i in range(num_planes):
            p_bytes = ((zz_flat >> np.uint64(8 * i)) & np.uint64(0xFF)).astype(np.uint8).tobytes()
            best_b = lzma2_compress(p_bytes, preset, nice_len, depth, max_dict, lc=0)
            if i >= 1 and p_bytes:
                alt_b = lzma2_compress(p_bytes, preset, nice_len, depth, max_dict, lc=2)
                if len(alt_b) < len(best_b):
                    best_b = alt_b
            plane_blobs.append(best_b)
        packed = bytearray()
        for pb in plane_blobs:
            packed += struct.pack("<I", len(pb)) + pb
        q_main_blob = bytes(packed)
        return (len(q_main_blob), 0, num_planes, f"Byte-Planes ({num_planes}P)", b"", q_main_blob, b"", b"")

    _, bias, zz_flat, part_lens, part_k_opts, preset, nice_len, depth, max_dict, test_rem_lzma = args
    n_parts, total_res = len(part_lens), len(zz_flat)
    esc_cap = 3 if kind == "crumb" else (15 if kind == "nibble" else 255)
    all_k = np.clip(part_k_opts.astype(np.int16) + bias, 0, 24).astype(np.uint8)
    q_main = np.empty(total_res, dtype=np.uint8)
    esc_parts, rem_chunks = [], []
    pos = 0
    for i in range(n_parts):
        L, k = int(part_lens[i]), int(all_k[i])
        seg = zz_flat[pos : pos + L]
        q_seg = seg >> np.uint64(k)
        q_main[pos : pos + L] = np.minimum(q_seg, esc_cap).astype(np.uint8)
        if np.any(q_seg >= esc_cap):
            esc_parts.append(q_seg[q_seg >= esc_cap] - np.uint64(esc_cap))
        if k == 8:
            rem_chunks.append((seg & np.uint64(0xFF)).astype(np.uint8).tobytes())
        elif k == 16:
            rem_chunks.append((seg & np.uint64(0xFFFF)).astype("<u2").tobytes())
        elif k > 0:
            rem = seg & np.uint64((1 << k) - 1)
            bits = ((rem[:, None] >> SHIFTS_U64[k]) & np.uint64(1)).astype(np.uint8).ravel()
            rem_chunks.append(np.packbits(bits, bitorder="little").tobytes())
        pos += L

    rem_raw = b"".join(rem_chunks)
    esc_raw = encode_leb128(np.concatenate(esc_parts)) if esc_parts else b""
    k_blob = lzma2_compress(encode_k_delta(all_k), preset, nice_len, depth, 16 * 1024 * 1024, lc=0)
    q_esc_blob = lzma2_compress(esc_raw, preset, nice_len, depth, 16 * 1024 * 1024, lc=0)

    if kind == "crumb":
        pad = (-total_res) % 4
        q_pad = np.pad(q_main, (0, pad)) if pad else q_main
        q_packed = (q_pad[0::4] | (q_pad[1::4] << 2) | (q_pad[2::4] << 4) | (q_pad[3::4] << 6)).astype(np.uint8).tobytes()
        q_main_blob = lzma2_compress(q_packed, preset, nice_len, depth, max_dict, lc=2)
        entropy_mode, label = 3, f"Crumb-Rice ({bias:+d})"
    elif kind == "nibble":
        q_even = np.pad(q_main, (0, 1)) if (total_res & 1) else q_main
        q_packed = ((q_even[1::2] << 4) | q_even[0::2]).astype(np.uint8).tobytes()
        q_main_blob = lzma2_compress(q_packed, preset, nice_len, depth, max_dict, lc=4)
        entropy_mode, label = 1, f"Nibble-Rice ({bias:+d})"
    else:
        q_main_blob = lzma2_compress(q_main.tobytes(), preset, nice_len, depth, max_dict, lc=0)
        entropy_mode, label = 2, f"Byte-Rice ({bias:+d})"

    rem_blob, rem_flag = rem_raw, 0
    if test_rem_lzma and len(rem_raw) > 8192:
        sample_len = min(len(rem_raw), 512 * 1024)
        if len(lzma.compress(rem_raw[:sample_len], format=lzma.FORMAT_XZ, preset=3)) < int(sample_len * 0.998):
            cand = lzma2_compress(rem_raw, preset, nice_len, depth, max_dict, lc=0)
            if len(cand) < len(rem_raw):
                rem_blob, rem_flag = cand, 1

    total = len(k_blob) + len(q_main_blob) + len(q_esc_blob) + len(rem_blob)
    return (total, entropy_mode, rem_flag, label, k_blob, q_main_blob, q_esc_blob, rem_blob)


def decode_lpc_batch(R, orders, shifts, coeffs_list, cross_mat=None):
    B, M = R.shape
    if M == 0 or B == 0:
        return R.copy()
    P_max = int(np.max(orders))
    shifts_i = shifts.astype(np.int64)
    if P_max == 0:
        return (R + (cross_mat >> shifts_i[None, :])) if cross_mat is not None else R.copy()
    Q_rev = np.zeros((P_max, M), dtype=np.int64)
    for m, q in enumerate(coeffs_list):
        if len(q):
            Q_rev[P_max - len(q) :, m] = q[::-1]
    orders_i = orders.astype(np.int64)

    def _run_slice(start: int, end: int) -> np.ndarray:
        q_s, r_s, o_s, sh_s = Q_rev[:, start:end], R[:, start:end], orders_i[start:end], shifts_i[start:end]
        c_s = cross_mat[:, start:end] if cross_mat is not None else None
        X = np.zeros((P_max + B, end - start), dtype=np.int64)
        for t in range(B):
            row = P_max + t
            acc = np.sum(q_s * X[row - P_max : row], axis=0)
            if c_s is not None:
                acc = acc + c_s[t]
            X[row] = np.where(t >= o_s, r_s[t] + (acc >> sh_s), r_s[t])
        return X[P_max:]

    n_threads = min(8, os.cpu_count() or 1)
    if M >= 128 and n_threads > 1:
        step = (M + n_threads - 1) // n_threads
        ranges = [(s, min(M, s + step)) for s in range(0, M, step)]
        with concurrent.futures.ThreadPoolExecutor(max_workers=len(ranges)) as ex:
            return np.concatenate(list(ex.map(lambda ab: _run_slice(ab[0], ab[1]), ranges)), axis=1)
    return _run_slice(0, M)


def apply_stereo_inverse_v45(c0: np.ndarray, c1: np.ndarray, mode: int) -> np.ndarray:
    out = np.empty((len(c0), 2), dtype=np.int64)
    if mode == 2:
        out[:, 0], out[:, 1] = c1, c0
    elif mode == 3:
        R = c0 - (c1 >> 1)
        out[:, 0], out[:, 1] = R + c1, R
    else:
        out[:, 0], out[:, 1] = c0, c1
    return out


def update_7zlaf_v5_tags_art(filepath: str, new_tags: dict, new_art_bytes: bytes) -> dict:
    with open(filepath, "rb") as f:
        data = f.read()
    if len(data) < HDR_V5_SIZE or data[: len(MAGIC_V5)] != MAGIC_V5:
        raise ValueError("Instant art/tag editing is only supported on .7ZLAF v5 files.")
    fields = list(struct.unpack(HDR_V5_FMT, data[len(MAGIC_V5) : HDR_V5_SIZE]))
    old_tag_len, old_art_len = fields[10], fields[11]
    audio_payload = data[HDR_V5_SIZE + old_tag_len + old_art_len :]

    existing_tags = {}
    if old_tag_len > 0:
        try:
            parsed_existing = json.loads(
                data[HDR_V5_SIZE : HDR_V5_SIZE + old_tag_len].decode("utf-8", errors="ignore")
            )
            if isinstance(parsed_existing, dict):
                existing_tags = parsed_existing
        except Exception:
            existing_tags = {}

    if "_SHARED_V6_ENCODER" in globals():
        clean_tags = _SHARED_V6_ENCODER.preserve_existing_v5_provenance_tags(existing_tags, new_tags)
    else:
        clean_tags = {k: str(v).strip() for k, v in (new_tags or {}).items() if str(v).strip()}
    if new_art_bytes:
        stored_art, art_info = compress_artwork_lossless(new_art_bytes)
        clean_tags["art_mime"] = detect_image_mime(decompress_artwork(stored_art))
        clean_tags["art_codec"] = art_info["codec"]
        clean_tags["art_orig_bytes"] = str(art_info["orig_bytes"])
    else:
        stored_art = b""
        art_info = {"codec": "", "orig_bytes": 0, "stored_bytes": 0, "savings_pct": 0.0}
        for k in ("art_mime", "art_codec", "art_orig_bytes"):
            clean_tags.pop(k, None)

    tag_bytes = json.dumps(clean_tags, ensure_ascii=False).encode("utf-8") if clean_tags else b""

    fields[10], fields[11] = len(tag_bytes), len(stored_art)
    new_header = MAGIC_V5 + struct.pack(HDR_V5_FMT, *fields)

    tmp_path = filepath + ".tmp"
    with open(tmp_path, "wb") as f:
        f.write(new_header)
        f.write(tag_bytes)
        f.write(stored_art)
        f.write(audio_payload)
    os.replace(tmp_path, filepath)
    return art_info


def _orig_encode_audio_to_7zlaf_v5(
    src_path: str, out_path: str, profile_name: str,
    tags: dict | None = None, art_bytes: bytes = b"", progress_cb=None,
) -> dict:
    t0 = time.perf_counter()
    cfg = PROFILES[profile_name]
    super_blk, part_size, cross_radius = cfg["super_block"], cfg["part_size"], cfg["cross_radius"]

    if progress_cb:
        progress_cb(f"Decoding {os.path.basename(src_path)}...")
    src_meta, pcm_data = decode_any_audio(src_path)
    channels, sample_width, sample_rate, num_frames = (
        src_meta["channels"], src_meta["sample_width"], src_meta["sample_rate"], src_meta["num_frames"]
    )
    if num_frames == 0:
        raise ValueError("Source audio contains 0 frames.")

    orig_size = os.path.getsize(src_path)
    pcm_size = len(pcm_data) + 44
    orig_hash = hashlib.sha256(pcm_data).hexdigest()
    samples = pcm_to_int64(pcm_data, sample_width, channels)

    superframes = [samples[i : i + super_blk] for i in range(0, num_frames, super_blk)]
    n_workers = os.cpu_count() or 4
    ctx = mp.get_context("spawn")

    if progress_cb:
        c_lbl = f"{2 * cross_radius + 1}-tap Cross-Stereo" if channels == 2 else "Mono"
        progress_cb(f"Stage 1/3: Ord-{cfg['max_order']} Cov-LPC + {c_lbl} + 2-Stage LMS ({n_workers} threads)...")

    n_chunks = min(len(superframes), max(1, n_workers * 2))
    chunk_sz = (len(superframes) + n_chunks - 1) // n_chunks
    sf_chunks = [superframes[i : i + chunk_sz] for i in range(0, len(superframes), chunk_sz)]
    tasks = [
        (chunk, cfg["min_block"], cfg["max_order"], cross_radius if channels == 2 else 0, cfg["use_lms"], sample_width, part_size)
        for chunk in sf_chunks
    ]

    parts = [[] for _ in range(9)]
    per_ch_res_parts = [[] for _ in range(channels)]
    per_ch_plens_parts = [[] for _ in range(channels)]
    per_ch_kopts_parts = [[] for _ in range(channels)]

    with concurrent.futures.ProcessPoolExecutor(max_workers=n_workers, mp_context=ctx) as ex:
        for tup in ex.map(_process_superframe_chunk_v5, tasks):
            for idx in range(9):
                if tup[idx].size:
                    parts[idx].append(tup[idx])
            for c in range(channels):
                if tup[9][c].size:
                    per_ch_res_parts[c].append(tup[9][c])
                if tup[10][c].size:
                    per_ch_plens_parts[c].append(tup[10][c])
                if tup[11][c].size:
                    per_ch_kopts_parts[c].append(tup[11][c])

    block_lens, stereo_modes = np.concatenate(parts[0]), np.concatenate(parts[1])
    all_orders, all_has_cross = np.concatenate(parts[2]), np.concatenate(parts[3])
    all_shifts, all_lms_modes = np.concatenate(parts[4]), np.concatenate(parts[5])
    all_self_coeffs = np.concatenate(parts[6]) if parts[6] else np.empty(0, dtype="<i2")
    all_cross_coeffs = np.concatenate(parts[7]) if parts[7] else np.empty(0, dtype="<i2")
    all_warmups = np.concatenate(parts[8]) if parts[8] else np.empty(0, dtype=np.int64)

    all_residuals = np.concatenate(
        [np.concatenate(per_ch_res_parts[c]) if per_ch_res_parts[c] else np.empty(0, dtype=np.int64) for c in range(channels)]
    )
    part_lens = np.concatenate(
        [np.concatenate(per_ch_plens_parts[c]) if per_ch_plens_parts[c] else np.empty(0, dtype="<u2") for c in range(channels)]
    )
    part_k_opts = np.concatenate(
        [np.concatenate(per_ch_kopts_parts[c]) if per_ch_kopts_parts[c] else np.empty(0, dtype=np.uint8) for c in range(channels)]
    )

    zz_flat = ((all_residuals << 1) ^ (all_residuals >> 63)).astype(np.uint64)
    cb_flags = ((all_shifts & 0x0F) | ((all_has_cross & 0x01) << 4) | ((all_lms_modes & 0x07) << 5)).astype(np.uint8)
    meta_raw = (
        block_lens.astype("<u2").tobytes() + stereo_modes.astype(np.uint8).tobytes()
        + all_orders.astype(np.uint8).tobytes() + cb_flags.tobytes()
        + all_self_coeffs.astype("<i2").tobytes() + all_cross_coeffs.astype("<i2").tobytes()
    )
    warmup_raw = all_warmups.astype("<i4" if sample_width <= 3 else "<i8").tobytes()

    race_tasks = [("byteplanes", zz_flat, cfg["preset"], cfg["nice_len"], cfg["depth"], cfg["max_dict"])]
    for kind, key in (("crumb", "crumb_biases"), ("nibble", "nib_biases"), ("byte", "byte_biases")):
        for b in cfg[key]:
            race_tasks.append((kind, b, zz_flat, part_lens, part_k_opts, cfg["preset"], cfg["nice_len"], cfg["depth"], cfg["max_dict"], cfg["test_rem_lzma"]))

    if progress_cb:
        progress_cb(f"Stage 2/3: Racing {len(race_tasks)} LZMA2 Extreme layouts...")

    with concurrent.futures.ProcessPoolExecutor(max_workers=min(len(race_tasks) + 2, n_workers), mp_context=ctx) as ex:
        fut_meta = ex.submit(lzma2_compress, meta_raw, cfg["preset"], cfg["nice_len"], cfg["depth"], 32 * 1024 * 1024, 0)
        fut_warm = ex.submit(lzma2_compress, warmup_raw, cfg["preset"], cfg["nice_len"], cfg["depth"], 32 * 1024 * 1024, 0)
        race_results = list(ex.map(_race_entropy_worker_v5, race_tasks))
        meta_blob, warmup_blob = fut_meta.result(), fut_warm.result()

    _, entropy_mode, flags_byte, winner_label, k_blob, q_main_blob, q_esc_blob, rem_blob = min(race_results, key=lambda x: x[0])

    if "_SHARED_V6_ENCODER" in globals():
        clean_tags = _SHARED_V6_ENCODER.apply_encoder_provenance_tags(tags, ENCODER_BACKEND_CLASSIC)
    else:
        clean_tags = {k: str(v).strip() for k, v in (tags or {}).items() if str(v).strip()}
    if art_bytes:
        if progress_cb:
            progress_cb("Stage 2b/3: Lossless artwork compression (racing JPEG/WebP/7ZART-LZMA2)...")
        stored_art, art_info = compress_artwork_lossless(art_bytes)
        clean_tags["art_mime"] = detect_image_mime(decompress_artwork(stored_art))
        clean_tags["art_codec"] = art_info["codec"]
        clean_tags["art_orig_bytes"] = str(art_info["orig_bytes"])
    else:
        stored_art = b""
        art_info = {"codec": "", "orig_bytes": 0, "stored_bytes": 0, "savings_pct": 0.0}
    tag_bytes = json.dumps(clean_tags, ensure_ascii=False).encode("utf-8") if clean_tags else b""

    header = MAGIC_V5 + struct.pack(
        HDR_V5_FMT, channels, sample_width, sample_rate, num_frames, len(block_lens),
        part_size, entropy_mode, cross_radius if channels == 2 else 0, flags_byte, 0,
        len(tag_bytes), len(stored_art),
    )

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header)
        f.write(tag_bytes)
        f.write(stored_art)
        for blob in (meta_blob, k_blob, warmup_blob, q_main_blob, q_esc_blob, rem_blob):
            f.write(struct.pack("<I", len(blob)))
            f.write(blob)

    if progress_cb:
        progress_cb("Stage 3/3: SHA-256 lossless verification...")

    _, verify_pcm = decode_7zlaf(out_path)
    lossless_ok = hashlib.sha256(verify_pcm).hexdigest() == orig_hash

    elapsed = time.perf_counter() - t0
    new_size = os.path.getsize(out_path)
    audio_only_size = new_size - len(tag_bytes) - len(stored_art)
    savings_pcm = (1.0 - audio_only_size / pcm_size) * 100.0 if pcm_size else 0.0
    fixed_ovh = HDR_V5_SIZE + 24 + len(meta_blob) + len(warmup_blob)
    race_summary = sorted([(lbl, sz + fixed_ovh) for sz, _, _, lbl, *_ in race_results], key=lambda x: x[1])
    uniq_bl, cnt_bl = np.unique(block_lens, return_counts=True)

    return {
        "orig_size": orig_size, "pcm_size": pcm_size, "new_size": new_size,
        "audio_only_size": audio_only_size, "art_bytes_len": len(stored_art),
        "art_orig_len": art_info["orig_bytes"], "art_codec": art_info["codec"],
        "art_savings_pct": art_info["savings_pct"],
        "savings_pcm": savings_pcm, "lossless_ok": lossless_ok, "elapsed": elapsed,
        "winner_label": winner_label, "race_summary": race_summary[:4],
        "meta_bytes": len(meta_blob) + len(k_blob) + len(warmup_blob),
        "avg_order": float(np.mean(all_orders)),
        "cross_pct": float(np.mean(all_has_cross[1::2]) * 100.0) if channels == 2 else 0.0,
        "lms_pct": float(np.mean(all_lms_modes > 0) * 100.0),
        "casc_pct": float(np.mean(all_lms_modes >= 6) * 100.0),
        "blk_summary": ", ".join(f"{b}x{c}" for b, c in zip(uniq_bl.tolist(), cnt_bl.tolist())),
    }


def _bootstrap_shared_v6_encoder():
    here = os.path.dirname(os.path.abspath(__file__))
    candidates = [
        os.path.abspath(os.path.join(here, "..", "..", "UI-Overhaul preview")),
        os.path.abspath(os.path.join(here, "..", "UI-Overhaul preview")),
        os.path.abspath(os.path.join(here, "UI-Overhaul preview")),
    ]
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        candidates.insert(0, os.path.abspath(os.path.join(meipass, "UI-Overhaul preview")))
        candidates.insert(1, os.path.abspath(meipass))
    for cand in candidates:
        if os.path.isdir(cand) and cand not in sys.path:
            sys.path.insert(0, cand)
    import low_end_encoder as _lee
    import encoder_benchmark as _eb
    return _lee, _eb


_SHARED_V6_ENCODER, _SHARED_ENCODER_BENCHMARK = _bootstrap_shared_v6_encoder()

DEFAULT_ENCODER_BACKEND = _SHARED_V6_ENCODER.DEFAULT_ENCODER_BACKEND
ENCODER_BACKEND_V6_STANDARD = _SHARED_V6_ENCODER.ENCODER_BACKEND_V6_STANDARD
ENCODER_BACKEND_V6_POTATO = _SHARED_V6_ENCODER.ENCODER_BACKEND_V6_POTATO
ENCODER_BACKEND_V6_HIGH = _SHARED_V6_ENCODER.ENCODER_BACKEND_V6_HIGH
ENCODER_BACKEND_V6_EXPERIMENTAL = _SHARED_V6_ENCODER.ENCODER_BACKEND_V6_EXPERIMENTAL
ENCODER_BACKEND_CLASSIC = _SHARED_V6_ENCODER.ENCODER_BACKEND_CLASSIC
ENCODER_BACKEND_SPECS = _SHARED_V6_ENCODER.ENCODER_BACKEND_SPECS
V6_DEFAULT_EFFECTIVE_PROFILE = _SHARED_V6_ENCODER.V6_DEFAULT_EFFECTIVE_PROFILE
ENCODER_GENERATION_V6 = _SHARED_V6_ENCODER.ENCODER_GENERATION_V6
ENCODER_TAG_GENERATION = _SHARED_V6_ENCODER.ENCODER_TAG_GENERATION
ENCODER_TAG_BACKEND = _SHARED_V6_ENCODER.ENCODER_TAG_BACKEND
ENCODER_TAG_MODE = _SHARED_V6_ENCODER.ENCODER_TAG_MODE
ENCODER_PROVENANCE_TAG_KEYS = _SHARED_V6_ENCODER.ENCODER_PROVENANCE_TAG_KEYS
get_encoder_backend_spec = _SHARED_V6_ENCODER.get_encoder_backend_spec
normalize_encoder_backend = _SHARED_V6_ENCODER.normalize_encoder_backend
resolve_saved_encoder_backend = _SHARED_V6_ENCODER.resolve_saved_encoder_backend
apply_encoder_provenance_tags = _SHARED_V6_ENCODER.apply_encoder_provenance_tags
preserve_existing_v5_provenance_tags = _SHARED_V6_ENCODER.preserve_existing_v5_provenance_tags
resolve_decoded_v6_encoder_spec = _SHARED_V6_ENCODER.resolve_decoded_v6_encoder_spec
format_v5_decoded_mode_label = _SHARED_V6_ENCODER.format_v5_decoded_mode_label
backend_supports_profile_selection = _SHARED_V6_ENCODER.backend_supports_profile_selection
resolve_effective_encoder_profile = _SHARED_V6_ENCODER.resolve_effective_encoder_profile
detect_logical_cpu_threads = _SHARED_V6_ENCODER.detect_logical_cpu_threads
detect_parallel_worker_budget = _SHARED_V6_ENCODER.detect_parallel_worker_budget
encoder_backend_notice_text = _SHARED_V6_ENCODER.encoder_backend_notice_text
load_studio_encoder_settings = _SHARED_V6_ENCODER.load_studio_encoder_settings
save_studio_encoder_settings = _SHARED_V6_ENCODER.save_studio_encoder_settings
compute_encoder_benchmark_score = _SHARED_ENCODER_BENCHMARK.compute_encoder_benchmark_score


def _resolve_studio_profile_to_short(profile_label_or_short: str) -> str:
    raw = str(profile_label_or_short or "").strip()
    if raw in PROFILES:
        for short in ("Fast", "Aggressive", "Insane"):
            if raw.lower().startswith(short.lower()):
                return short
    return raw or V6_DEFAULT_EFFECTIVE_PROFILE


def _resolve_short_to_studio_profile(profile_label_or_short: str) -> str:
    raw = str(profile_label_or_short or "").strip()
    if raw in PROFILES:
        return raw
    low = raw.lower()
    for full_key in PROFILES:
        if full_key.lower().startswith(low) and low:
            return full_key
    return list(PROFILES.keys())[0]


def encode_audio_with_backend(
    src_path: str,
    out_path: str,
    profile_name: str,
    *,
    encoder_backend: str | None = DEFAULT_ENCODER_BACKEND,
    respect_ui_profile_gating: bool = True,
    tags: dict | None = None,
    art_bytes: bytes = b"",
    progress_cb=None,
    cancel_check=None,
    max_workers: int | None = None,
    hwinfo_report: str | None = None,
) -> dict:
    resolved_backend = normalize_encoder_backend(encoder_backend)
    if resolved_backend == ENCODER_BACKEND_CLASSIC:
        classic_prof = _resolve_short_to_studio_profile(profile_name)
        return encode_audio_to_7zlaf_v5(
            src_path, out_path, classic_prof, tags=tags, art_bytes=art_bytes, progress_cb=progress_cb
        )

    short_prof = _resolve_studio_profile_to_short(profile_name)
    eff_prof = (
        resolve_effective_encoder_profile(resolved_backend, short_prof)
        if respect_ui_profile_gating
        else short_prof
    )
    core_mod = sys.modules[__name__]

    def _run():
        return _SHARED_V6_ENCODER.encode_audio_to_7zlaf_v5_for_backend(
            resolved_backend,
            core_mod,
            src_path,
            out_path,
            eff_prof,
            tags=tags,
            art_bytes=art_bytes,
            progress_cb=progress_cb,
            cancel_check=cancel_check,
            max_workers=max_workers,
            hwinfo_report=hwinfo_report,
        )

    if _ONE_AT_A_TIME_ENABLED:
        with _ONE_AT_A_TIME_LOCK:
            try:
                return _run()
            finally:
                _z7_gc.collect()
    return _run()


def run_studio_encoder_benchmark(
    src_path: str | None = None,
    *,
    encoder_backend: str | None = DEFAULT_ENCODER_BACKEND,
    profile: str | None = None,
    respect_ui_profile_gating: bool = True,
    max_workers: int | None = None,
    max_excerpt_seconds: float = 30.0,
    hwinfo_report: str | None = None,
    work_dir: str | None = None,
    report_dir: str | None = None,
    progress_cb=None,
    cancel_check=None,
):
    resolved_backend = normalize_encoder_backend(encoder_backend)
    prof_arg = (
        _resolve_short_to_studio_profile(profile or V6_DEFAULT_EFFECTIVE_PROFILE)
        if resolved_backend == ENCODER_BACKEND_CLASSIC
        else _resolve_studio_profile_to_short(profile or V6_DEFAULT_EFFECTIVE_PROFILE)
    )
    return _SHARED_ENCODER_BENCHMARK.run_encoder_benchmark(
        sys.modules[__name__],
        src_path,
        backend=resolved_backend,
        profile=prof_arg,
        respect_ui_profile_gating=respect_ui_profile_gating if resolved_backend != ENCODER_BACKEND_CLASSIC else False,
        max_workers=max_workers,
        max_excerpt_seconds=max_excerpt_seconds,
        hwinfo_report=hwinfo_report,
        work_dir=work_dir,
        report_dir=report_dir,
        progress_cb=progress_cb,
        cancel_check=cancel_check,
    )


def encode_audio_to_7zlaf_v5(*args, **kwargs):
    explicit_backend = kwargs.pop("encoder_backend", None)
    respect_gating = kwargs.pop("respect_ui_profile_gating", False)
    max_workers = kwargs.pop("max_workers", None)
    hwinfo_report = kwargs.pop("hwinfo_report", None)
    cancel_check = kwargs.pop("cancel_check", None)
    if explicit_backend is not None:
        src_path, out_path, profile_name = args[0], args[1], args[2]
        tags = kwargs.get("tags", args[3] if len(args) > 3 else None)
        art_bytes = kwargs.get("art_bytes", args[4] if len(args) > 4 else b"")
        progress_cb = kwargs.get("progress_cb", args[5] if len(args) > 5 else None)
        return encode_audio_with_backend(
            src_path,
            out_path,
            profile_name,
            encoder_backend=explicit_backend,
            respect_ui_profile_gating=respect_gating,
            tags=tags,
            art_bytes=art_bytes,
            progress_cb=progress_cb,
            cancel_check=cancel_check,
            max_workers=max_workers,
            hwinfo_report=hwinfo_report,
        )
    if _ONE_AT_A_TIME_ENABLED:
        with _ONE_AT_A_TIME_LOCK:
            try:
                return _orig_encode_audio_to_7zlaf_v5(*args, **kwargs)
            finally:
                _z7_gc.collect()
    return _orig_encode_audio_to_7zlaf_v5(*args, **kwargs)



def decode_7zlaf(filepath: str) -> tuple[dict, bytes]:
    _check_decode_cancelled()
    with open(filepath, "rb") as f:
        data = f.read()
    _check_decode_cancelled()
    magic = data[:6]
    if magic == MAGIC_V1:
        meta, pcm = _decode_v1(data)
    elif magic == MAGIC_V2:
        meta, pcm = _decode_v2(data)
    elif magic == MAGIC_V3:
        meta, pcm = _decode_v3(data)
    elif magic == MAGIC_V4:
        meta, pcm = _decode_v4(data)
    elif magic == MAGIC_V5:
        meta, pcm = _decode_v5(data)
    else:
        raise ValueError("Invalid file: unrecognized .7ZLAF header.")

    meta.setdefault("tags", {})
    if not meta["tags"].get("title"):
        meta["tags"]["title"] = os.path.splitext(os.path.basename(filepath))[0]
    meta.setdefault("art_bytes", b"")
    meta.setdefault("pcm_uncompressed_bytes", len(pcm))
    meta.setdefault("audio_compressed_bytes", len(data))
    meta.setdefault("file_total_bytes", len(data))
    art_codec = (meta.get("tags") or {}).get("art_codec", "")
    emb_lbl = f"Embedded ({art_codec})" if art_codec else "Embedded .7ZLAF"
    meta.setdefault("art_source", emb_lbl if meta["art_bytes"] else "")
    meta.setdefault("art_stored_bytes", len(meta["art_bytes"]))
    meta.setdefault("art_orig_bytes", len(meta["art_bytes"]))
    meta.setdefault("art_codec", art_codec or ("Raw" if meta["art_bytes"] else ""))
    if not meta["art_bytes"]:
        folder_art, fname = find_folder_cover_art(filepath)
        if folder_art:
            meta["art_bytes"] = folder_art
            meta["art_source"] = f"Folder ({fname})"
            meta["art_stored_bytes"] = len(folder_art)
            meta["art_orig_bytes"] = len(folder_art)
            meta["art_codec"] = "Folder"
    return meta, pcm


def _decode_v5(data: bytes) -> tuple[dict, bytes]:
    _check_decode_cancelled()
    ch, sw, sr, frames, n_blks, psz, emode, crad, fbyte, _res, tlen, alen = struct.unpack(
        HDR_V5_FMT, data[len(MAGIC_V5) : HDR_V5_SIZE]
    )
    pos = HDR_V5_SIZE
    raw_tag_bytes = data[pos : pos + tlen]
    pos += tlen
    try:
        parsed_tags = json.loads(raw_tag_bytes.decode("utf-8", errors="ignore")) if tlen > 0 else {}
    except Exception:
        parsed_tags = {}
    tags = parsed_tags if isinstance(parsed_tags, dict) else {}
    art_bytes = decompress_artwork(data[pos : pos + alen]) if alen > 0 else b""
    pos += alen

    blobs = []
    for _ in range(6):
        (bl,) = struct.unpack_from("<I", data, pos); pos += 4
        blobs.append(data[pos : pos + bl]); pos += bl
    meta_b, k_b, w_b, qm_b, qe_b, rem_b = blobs

    # Propagate cancel_flag into the LZMA2 sub-threads so background decodes abort in <5ms
    parent_cf = getattr(_DECODE_TLS, "cancel_flag", None)

    def _dec(b: bytes) -> bytes:
        _DECODE_TLS.cancel_flag = parent_cf
        try:
            return _decompress_lzma_cancellable(b)
        finally:
            _DECODE_TLS.cancel_flag = None

    with concurrent.futures.ThreadPoolExecutor(max_workers=6) as ex:
        f_meta, f_warm = ex.submit(_dec, meta_b), ex.submit(_dec, w_b)
        if emode == 0:
            pp, pblobs = 0, []
            for _ in range(fbyte):
                (pl,) = struct.unpack_from("<I", qm_b, pp); pp += 4
                pblobs.append(qm_b[pp : pp + pl]); pp += pl
            f_planes = [ex.submit(_dec, pb) for pb in pblobs]
            meta_raw, warmup_raw = f_meta.result(), f_warm.result()
            plane_raws = [fp.result() for fp in f_planes]
        else:
            f_k, f_qm, f_qe = ex.submit(_dec, k_b), ex.submit(_dec, qm_b), ex.submit(_dec, qe_b)
            f_rem = ex.submit(_dec, rem_b) if (fbyte & 1) else None
            meta_raw, warmup_raw = f_meta.result(), f_warm.result()
            k_raw, q_main_raw, q_esc_raw = f_k.result(), f_qm.result(), f_qe.result()
            rem_raw = f_rem.result() if f_rem is not None else rem_b

    _check_decode_cancelled()
    c_ptr = _cancel_flag_ptr()

    tch = n_blks * ch
    ctaps = (2 * crad + 1) if crad > 0 else 0
    mp_ = 0
    blens = np.frombuffer(meta_raw, dtype="<u2", count=n_blks, offset=mp_); mp_ += n_blks * 2
    smodes = np.frombuffer(meta_raw, dtype=np.uint8, count=n_blks, offset=mp_); mp_ += n_blks
    od = np.frombuffer(meta_raw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    cb_flags = np.frombuffer(meta_raw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    sh = np.ascontiguousarray(cb_flags & 0x0F, dtype=np.uint8)
    hc = np.ascontiguousarray((cb_flags >> 4) & 1, dtype=np.uint8)
    lmodes = np.ascontiguousarray((cb_flags >> 5) & 7, dtype=np.uint8)
    tself = int(np.sum(od))
    scfs = np.frombuffer(meta_raw, dtype="<i2", count=tself, offset=mp_); mp_ += tself * 2
    ccfs = np.frombuffer(meta_raw, dtype="<i2", count=int(np.sum(hc)) * ctaps, offset=mp_)
    tres = frames * ch - tself

    if emode == 0:
        zz = np.zeros(tres, dtype=np.uint64)
        for i, raw in enumerate(plane_raws):
            zz |= np.frombuffer(raw, dtype=np.uint8).astype(np.uint64) << np.uint64(8 * i)
        ares = np.ascontiguousarray((zz >> np.uint64(1)).astype(np.int64) ^ -(zz & np.uint64(1)).astype(np.int64), dtype=np.int64)
        ent_tag = f"{fbyte}P-LZMA2"
    else:
        ent_tag = "CrumbRice/LZMA2" if emode == 3 else ("NibRice/LZMA2" if emode == 1 else "ByteRice/LZMA2")
        all_k = np.ascontiguousarray(decode_k_delta(k_raw), dtype=np.uint8)

        plens = []
        for c in range(ch):
            for b in range(n_blks):
                nr = int(blens[b]) - int(od[b * ch + c])
                if nr > 0:
                    nf, rp = divmod(nr, psz)
                    plens.extend([psz] * nf)
                    if rp:
                        plens.append(rp)

        used_c_rice = False
        if _FAST_LIB is not None and len(plens) > 0:
            ares = np.empty(tres, dtype=np.int64)
            pl_arr = np.ascontiguousarray(plens, dtype="<u2")
            qm_arr = np.frombuffer(q_main_raw, dtype=np.uint8) if q_main_raw else np.empty(0, dtype=np.uint8)
            esc_arr = np.frombuffer(q_esc_raw, dtype=np.uint8) if q_esc_raw else np.empty(0, dtype=np.uint8)
            rem_arr = np.frombuffer(rem_raw, dtype=np.uint8) if rem_raw else np.empty(0, dtype=np.uint8)
            rc = _FAST_LIB.fast_unpack_rice_to_res(
                int(emode),
                qm_arr.ctypes.data if qm_arr.size else 0, qm_arr.size,
                esc_arr.ctypes.data if esc_arr.size else 0, esc_arr.size,
                rem_arr.ctypes.data if rem_arr.size else 0, rem_arr.size,
                pl_arr.ctypes.data, all_k.ctypes.data, pl_arr.size,
                tres, c_ptr, ares.ctypes.data,
            )
            if rc == -99:
                raise DecodeCancelled()
            if rc != 0:
                raise RuntimeError(f"Native v5 Rice unpacking failed (code {rc}).")
            used_c_rice = True

        if not used_c_rice:
            if emode == 3:
                qp = np.frombuffer(q_main_raw, dtype=np.uint8)
                qpad = np.empty(len(qp) * 4, dtype=np.uint8)
                qpad[0::4], qpad[1::4], qpad[2::4], qpad[3::4] = qp & 3, (qp >> 2) & 3, (qp >> 4) & 3, (qp >> 6) & 3
                qm, ecap = qpad[:tres], 3
            elif emode == 1:
                qp = np.frombuffer(q_main_raw, dtype=np.uint8)
                qe = np.empty(len(qp) * 2, dtype=np.uint8); qe[0::2], qe[1::2] = qp & 0x0F, qp >> 4
                qm, ecap = qe[:tres], 15
            else:
                qm, ecap = np.frombuffer(q_main_raw, dtype=np.uint8), 255
            qf = np.ascontiguousarray(qm, dtype=np.uint64)
            eidx = np.flatnonzero(qm == ecap)
            if eidx.size:
                qf[eidx] += decode_leb128(q_esc_raw, eidx.size)
            zz = np.empty(tres, dtype=np.uint64)
            mv = memoryview(rem_raw); rp_ = qp_ = 0
            for i, L in enumerate(plens):
                if (i & 127) == 0:
                    _check_decode_cancelled()
                k = int(all_k[i]); qs = qf[qp_ : qp_ + L]
                if k == 0:
                    zz[qp_ : qp_ + L] = qs
                elif k == 8:
                    zz[qp_ : qp_ + L] = (qs << np.uint64(8)) | np.frombuffer(mv, dtype=np.uint8, count=L, offset=rp_).astype(np.uint64); rp_ += L
                elif k == 16:
                    zz[qp_ : qp_ + L] = (qs << np.uint64(16)) | np.frombuffer(mv, dtype="<u2", count=L, offset=rp_).astype(np.uint64); rp_ += L * 2
                else:
                    nb = (L * k + 7) // 8
                    bits = np.unpackbits(np.frombuffer(mv, dtype=np.uint8, count=nb, offset=rp_), bitorder="little")[: L * k].reshape(L, k); rp_ += nb
                    zz[qp_ : qp_ + L] = (qs << np.uint64(k)) | (bits.astype(np.uint64) * WEIGHTS_U64[k]).sum(axis=1)
                qp_ += L
            ares = np.ascontiguousarray((zz >> np.uint64(1)).astype(np.int64) ^ -(zz & np.uint64(1)).astype(np.int64), dtype=np.int64)

    _check_decode_cancelled()
    awarm = np.ascontiguousarray(np.frombuffer(warmup_raw, dtype="<i4" if sw <= 3 else "<i8"), dtype=np.int64)

    # Fast C + pthreads SIMD fused LMS + Order-64 LPC + Cross-Stereo + PCM path
    if _FAST_LIB is not None and n_blks > 0:
        pcm_arr = np.empty(frames * ch * sw, dtype=np.uint8)
        bl_c = np.ascontiguousarray(blens, dtype="<u2")
        sm_c = np.ascontiguousarray(smodes, dtype=np.uint8)
        od_c = np.ascontiguousarray(od, dtype=np.uint8)
        sc_c = np.ascontiguousarray(scfs, dtype="<i2")
        cc_c = np.ascontiguousarray(ccfs, dtype="<i2")
        _cap = getattr(_DECODE_TLS, "max_threads", None) or 16
        n_thr = min(_cap, max(1, os.cpu_count() or 4))
        rc = _FAST_LIB.fast_decode_v5_all(
            n_blks, ch, sw, crad, n_thr,
            bl_c.ctypes.data, sm_c.ctypes.data, od_c.ctypes.data,
            sh.ctypes.data, hc.ctypes.data, lmodes.ctypes.data,
            sc_c.ctypes.data if sc_c.size else 0,
            cc_c.ctypes.data if cc_c.size else 0,
            awarm.ctypes.data if awarm.size else 0,
            ares.ctypes.data if ares.size else 0,
            c_ptr,
            pcm_arr.ctypes.data,
        )
        if rc == -99:
            raise DecodeCancelled()
        if rc != 0:
            raise RuntimeError(f"Native v5 decoding failed (code {rc}).")
        if rc == 0:
            avg_order = float(np.mean(od)) if od.size else 0.0
            return {
                "version": 5, "channels": ch, "sample_width": sw, "sample_rate": sr,
                "num_frames": frames, "duration": frames / sr if sr else 0.0,
                "mode_label": format_v5_decoded_mode_label(tags, avg_order, ent_tag, "C-SIMD"),
                "tags": tags, "art_bytes": art_bytes,
                "pcm_uncompressed_bytes": frames * ch * sw,
                "audio_compressed_bytes": max(0, len(data) - tlen - alen),
                "file_total_bytes": len(data),
                "art_stored_bytes": alen,
                "art_orig_bytes": int(tags.get("art_orig_bytes") or 0) or len(art_bytes),
                "art_codec": tags.get("art_codec") or ("Raw" if alen > 0 else ""),
            }, pcm_arr.tobytes()

    # Pure-NumPy fallback path
    cb_w, cb_qs, cb_qc, cb_res = [None] * tch, [None] * tch, [None] * tch, [None] * tch
    sp = cp = wp = 0
    for b in range(n_blks):
        for c in range(ch):
            idx = b * ch + c; o = int(od[idx])
            cb_qs[idx] = scfs[sp : sp + o]; sp += o
            if hc[idx]:
                cb_qc[idx] = ccfs[cp : cp + ctaps]; cp += ctaps
            cb_w[idx] = awarm[wp : wp + o]; wp += o
    rp_ = 0
    for c in range(ch):
        for b in range(n_blks):
            idx = b * ch + c
            nr = int(blens[b]) - int(od[idx])
            cb_res[idx] = ares[rp_ : rp_ + nr]; rp_ += nr

    for mid in range(1, len(LMS_MODES_V5)):
        _check_decode_cancelled()
        idxs = np.flatnonzero(lmodes == mid)
        if not idxs.size:
            continue
        mn = max(len(cb_res[i]) for i in idxs)
        E = np.zeros((mn, idxs.size), dtype=np.int64)
        for col, i in enumerate(idxs):
            E[: len(cb_res[i]), col] = cb_res[i]
        for taps, shift in reversed(LMS_MODES_V5[mid]):
            E = lms_decode_stage(E, taps, shift)
        for col, i in enumerate(idxs):
            cb_res[i] = E[: len(cb_res[i]), col]

    dch = [[None] * ch for _ in range(n_blks)]
    for c in range(ch):
        _check_decode_cancelled()
        groups: dict[int, list] = {}
        for b in range(n_blks):
            blen = int(blens[b]); idx = b * ch + c; o = int(od[idx])
            R_cb = np.empty(blen, dtype=np.int64)
            if o:
                R_cb[:o] = cb_w[idx]
            if blen > o:
                R_cb[o:] = cb_res[idx]
            qc = cb_qc[idx]
            if c == 1 and qc is not None:
                p0 = np.pad(dch[b][0], (crad, crad), mode="constant")
                cv = np.zeros(blen, dtype=np.int64)
                for j in range(ctaps):
                    if int(qc[j]):
                        cv += int(qc[j]) * p0[j : blen + j]
            else:
                cv = None
            groups.setdefault(blen, []).append((b, R_cb, o, int(sh[idx]), cb_qs[idx], cv))
        for blen, items in groups.items():
            has_c = any(it[5] is not None for it in items)
            cm = np.column_stack([it[5] if it[5] is not None else np.zeros(blen, dtype=np.int64) for it in items]) if has_c else None
            dec = decode_lpc_batch(
                np.column_stack([it[1] for it in items]), np.array([it[2] for it in items], dtype=np.uint8),
                np.array([it[3] for it in items], dtype=np.uint8), [it[4] for it in items], cross_mat=cm,
            )
            for col, it in enumerate(items):
                dch[it[0]][c] = dec[:, col]

    blks = [apply_stereo_inverse_v45(dch[b][0], dch[b][1], int(smodes[b])) if ch == 2 else np.column_stack(dch[b]) for b in range(n_blks)]
    avg_order = float(np.mean(od)) if od.size else 0.0
    return {
        "version": 5, "channels": ch, "sample_width": sw, "sample_rate": sr,
        "num_frames": frames, "duration": frames / sr if sr else 0.0,
        "mode_label": format_v5_decoded_mode_label(tags, avg_order, ent_tag, "Python-Slow"),
        "tags": tags, "art_bytes": art_bytes,
        "pcm_uncompressed_bytes": frames * ch * sw,
        "audio_compressed_bytes": max(0, len(data) - tlen - alen),
        "file_total_bytes": len(data),
        "art_stored_bytes": alen,
        "art_orig_bytes": int(tags.get("art_orig_bytes") or 0) or len(art_bytes),
        "art_codec": tags.get("art_codec") or ("Raw" if alen > 0 else ""),
    }, int64_to_pcm(np.concatenate(blks, axis=0), sw)


# --- Legacy v1..v4 decoders ---

def _apply_stereo_inverse_legacy(blk: np.ndarray, mode: int, scale: int = 0) -> np.ndarray:
    if mode == 0:
        return blk
    out = np.empty_like(blk)
    c0, c1 = blk[:, 0], blk[:, 1]
    if mode == 1:
        out[:, 0], out[:, 1] = c0, c0 - c1
    elif mode == 2:
        out[:, 0], out[:, 1] = c1 + c0, c1
    elif mode == 3:
        R = c0 - (c1 >> 1)
        out[:, 0], out[:, 1] = R + c1, R
    elif mode == 4:
        out[:, 0], out[:, 1] = c0, c1 + ((int(scale) * c0) >> 8)
    elif mode == 5:
        out[:, 0], out[:, 1] = c0 + ((int(scale) * c1) >> 8), c1
    return out


def _decode_v1(data: bytes) -> tuple[dict, bytes]:
    ch, sw, sr, frames, flags = struct.unpack(HDR_V1_FMT, data[len(MAGIC_V1) : HDR_V1_SIZE])
    return {
        "version": 1, "channels": ch, "sample_width": sw, "sample_rate": sr,
        "num_frames": frames, "duration": frames / sr if sr else 0.0,
        "mode_label": "v1 Delta + LZMA2" if (flags & FLAG_DELTA) else "v1 Raw LZMA2",
    }, lzma.decompress(data[HDR_V1_SIZE:])


def _decode_v2(data: bytes) -> tuple[dict, bytes]:
    ch, sw, sr, frames, blk_sz, num_planes, _ = struct.unpack(HDR_V2_FMT, data[len(MAGIC_V2) : HDR_V2_SIZE])
    pos = HDR_V2_SIZE
    (mlen,) = struct.unpack_from("<I", data, pos); pos += 4
    mraw = lzma.decompress(data[pos : pos + mlen]); pos += mlen
    nf, tail = divmod(frames, blk_sz)
    tb, tch, mp_ = nf + (1 if tail else 0), (nf + (1 if tail else 0)) * ch, 0
    st = np.frombuffer(mraw, dtype=np.uint8, count=tb, offset=mp_); mp_ += tb
    od = np.frombuffer(mraw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    sh = np.frombuffer(mraw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    cf = np.frombuffer(mraw, dtype="<i2", count=int(np.sum(od)), offset=mp_)
    zz = np.zeros(frames * ch, dtype=np.uint64)
    for i in range(num_planes):
        (pl,) = struct.unpack_from("<I", data, pos); pos += 4
        zz |= np.frombuffer(lzma.decompress(data[pos : pos + pl]), dtype=np.uint8).astype(np.uint64) << np.uint64(8 * i); pos += pl
    res = (zz >> np.uint64(1)).astype(np.int64) ^ -(zz & np.uint64(1)).astype(np.int64)
    offs = np.cumsum(np.concatenate(([0], od.astype(np.int64))))
    cfl = [cf[offs[i] : offs[i + 1]] for i in range(tch)]
    parts, fch, fs = [], nf * ch, nf * blk_sz * ch
    if nf:
        dec = decode_lpc_batch(res[:fs].reshape(fch, blk_sz).T, od[:fch], sh[:fch], cfl[:fch])
        blks = dec.T.reshape(nf, ch, blk_sz).transpose(0, 2, 1)
        if ch == 2:
            for b in range(nf):
                blks[b] = _apply_stereo_inverse_legacy(blks[b], int(st[b]))
        parts.append(blks.reshape(nf * blk_sz, ch))
    if tail:
        dec = decode_lpc_batch(res[fs:].reshape(ch, tail).T, od[fch:], sh[fch:], cfl[fch:])
        blk = dec.T.reshape(ch, tail).T
        if ch == 2:
            blk = _apply_stereo_inverse_legacy(blk, int(st[nf]))
        parts.append(blk)
    return {
        "version": 2, "channels": ch, "sample_width": sw, "sample_rate": sr,
        "num_frames": frames, "duration": frames / sr if sr else 0.0, "mode_label": f"v2 LPC + {num_planes}P LZMA2",
    }, int64_to_pcm(np.concatenate(parts, axis=0), sw)


def _decode_v3(data: bytes) -> tuple[dict, bytes]:
    ch, sw, sr, frames, n_blks, psz, rcomp, _ = struct.unpack(HDR_V3_FMT, data[len(MAGIC_V3) : HDR_V3_SIZE])
    pos = HDR_V3_SIZE; blobs = []
    for _ in range(6):
        (bl,) = struct.unpack_from("<I", data, pos); pos += 4
        blobs.append(data[pos : pos + bl]); pos += bl
    _d = lambda b: lzma.decompress(b) if b else b""
    mraw, kraw, wraw, qmraw, qeraw = _d(blobs[0]), _d(blobs[1]), _d(blobs[2]), _d(blobs[3]), _d(blobs[4])
    rem_raw = _d(blobs[5]) if rcomp else blobs[5]
    tch, mp_ = n_blks * ch, 0
    blens = np.frombuffer(mraw, dtype="<u2", count=n_blks, offset=mp_); mp_ += n_blks * 2
    smodes = np.frombuffer(mraw, dtype=np.uint8, count=n_blks, offset=mp_); mp_ += n_blks
    sscales = np.frombuffer(mraw, dtype="<i2", count=n_blks, offset=mp_); mp_ += n_blks * 2
    od = np.frombuffer(mraw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    sh = np.frombuffer(mraw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    cf = np.frombuffer(mraw, dtype="<i2", count=int(np.sum(od)), offset=mp_)
    all_k, qm = np.frombuffer(kraw, dtype=np.uint8), np.frombuffer(qmraw, dtype=np.uint8)
    qf = qm.astype(np.uint64)
    eidx = np.flatnonzero(qm == 255)
    if eidx.size:
        qf[eidx] += decode_leb128(qeraw, eidx.size)
    plens = []
    for b in range(n_blks):
        for c in range(ch):
            nr = int(blens[b]) - int(od[b * ch + c])
            if nr > 0:
                nf, rp = divmod(nr, psz)
                plens.extend([psz] * nf)
                if rp:
                    plens.append(rp)
    zz = np.empty(len(qf), dtype=np.uint64)
    mv = memoryview(rem_raw); rp_ = qp_ = 0
    for i, L in enumerate(plens):
        k = int(all_k[i]); qs = qf[qp_ : qp_ + L]
        if k == 0:
            zz[qp_ : qp_ + L] = qs
        elif k == 8:
            zz[qp_ : qp_ + L] = (qs << np.uint64(8)) | np.frombuffer(mv, dtype=np.uint8, count=L, offset=rp_).astype(np.uint64); rp_ += L
        elif k == 16:
            zz[qp_ : qp_ + L] = (qs << np.uint64(16)) | np.frombuffer(mv, dtype="<u2", count=L, offset=rp_).astype(np.uint64); rp_ += L * 2
        else:
            nb = (L * k + 7) // 8
            bits = np.unpackbits(np.frombuffer(mv, dtype=np.uint8, count=nb, offset=rp_), bitorder="little")[: L * k].reshape(L, k); rp_ += nb
            zz[qp_ : qp_ + L] = (qs << np.uint64(k)) | (bits.astype(np.uint64) * WEIGHTS_U64[k]).sum(axis=1)
        qp_ += L
    ares = (zz >> np.uint64(1)).astype(np.int64) ^ -(zz & np.uint64(1)).astype(np.int64)
    awarm = np.frombuffer(wraw, dtype="<i4" if sw <= 3 else "<i8").astype(np.int64)
    groups: dict[int, list] = {}
    cp = wp = rpos = 0
    for b in range(n_blks):
        blen = int(blens[b])
        for c in range(ch):
            idx = b * ch + c; o = int(od[idx])
            R_cb = np.empty(blen, dtype=np.int64)
            if o:
                R_cb[:o] = awarm[wp : wp + o]; wp += o
            if blen > o:
                R_cb[o:] = ares[rpos : rpos + blen - o]; rpos += blen - o
            groups.setdefault(blen, []).append((b, c, R_cb, o, int(sh[idx]), cf[cp : cp + o])); cp += o
    blks = [np.empty((int(blens[b]), ch), dtype=np.int64) for b in range(n_blks)]
    for blen, items in groups.items():
        dec = decode_lpc_batch(
            np.column_stack([it[2] for it in items]), np.array([it[3] for it in items], dtype=np.uint8),
            np.array([it[4] for it in items], dtype=np.uint8), [it[5] for it in items],
        )
        for col, (b, c, *_) in enumerate(items):
            blks[b][:, c] = dec[:, col]
    if ch == 2:
        for b in range(n_blks):
            blks[b] = _apply_stereo_inverse_legacy(blks[b], int(smodes[b]), int(sscales[b]))
    return {
        "version": 3, "channels": ch, "sample_width": sw, "sample_rate": sr,
        "num_frames": frames, "duration": frames / sr if sr else 0.0, "mode_label": "v3 VarBlk + Rice/LZMA2",
    }, int64_to_pcm(np.concatenate(blks, axis=0), sw)


def _decode_v4(data: bytes) -> tuple[dict, bytes]:
    ch, sw, sr, frames, n_blks, psz, emode, crad, ltaps, fbyte = struct.unpack(HDR_V4_FMT, data[len(MAGIC_V4) : HDR_V4_SIZE])
    pos = HDR_V4_SIZE; blobs = []
    for _ in range(6):
        (bl,) = struct.unpack_from("<I", data, pos); pos += 4
        blobs.append(data[pos : pos + bl]); pos += bl
    _d = lambda b: lzma.decompress(b) if b else b""
    mraw, wraw = _d(blobs[0]), _d(blobs[2])
    tch, ctaps, mp_ = n_blks * ch, (2 * crad + 1) if crad > 0 else 0, 0
    blens = np.frombuffer(mraw, dtype="<u2", count=n_blks, offset=mp_); mp_ += n_blks * 2
    smodes = np.frombuffer(mraw, dtype=np.uint8, count=n_blks, offset=mp_); mp_ += n_blks
    od = np.frombuffer(mraw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    flags = np.frombuffer(mraw, dtype=np.uint8, count=tch, offset=mp_); mp_ += tch
    sh, hc, lmodes = (flags & 0x0F).astype(np.uint8), ((flags >> 4) & 1).astype(np.uint8), ((flags >> 5) & 3).astype(np.uint8)
    tself = int(np.sum(od))
    scfs = np.frombuffer(mraw, dtype="<i2", count=tself, offset=mp_); mp_ += tself * 2
    ccfs = np.frombuffer(mraw, dtype="<i2", count=int(np.sum(hc)) * ctaps, offset=mp_)
    tres = frames * ch - tself

    if emode == 0:
        zz = np.zeros(tres, dtype=np.uint64); pp = 0
        for i in range(fbyte):
            (pl,) = struct.unpack_from("<I", blobs[3], pp); pp += 4
            zz |= np.frombuffer(_d(blobs[3][pp : pp + pl]), dtype=np.uint8).astype(np.uint64) << np.uint64(8 * i); pp += pl
    else:
        all_k = decode_k_delta(_d(blobs[1]))
        qmraw, qeraw = _d(blobs[3]), _d(blobs[4])
        rem_raw = _d(blobs[5]) if (fbyte & 1) else blobs[5]
        if emode == 1:
            qp = np.frombuffer(qmraw, dtype=np.uint8)
            qe = np.empty(len(qp) * 2, dtype=np.uint8); qe[0::2], qe[1::2] = qp & 0x0F, qp >> 4
            qm, ecap = qe[:tres], 15
        else:
            qm, ecap = np.frombuffer(qmraw, dtype=np.uint8), 255
        qf = qm.astype(np.uint64)
        eidx = np.flatnonzero(qm == ecap)
        if eidx.size:
            qf[eidx] += decode_leb128(qeraw, eidx.size)
        plens = []
        for b in range(n_blks):
            for c in range(ch):
                nr = int(blens[b]) - int(od[b * ch + c])
                if nr > 0:
                    nf, rp = divmod(nr, psz)
                    plens.extend([psz] * nf)
                    if rp:
                        plens.append(rp)
        zz = np.empty(tres, dtype=np.uint64)
        mv = memoryview(rem_raw); rp_ = qp_ = 0
        for i, L in enumerate(plens):
            k = int(all_k[i]); qs = qf[qp_ : qp_ + L]
            if k == 0:
                zz[qp_ : qp_ + L] = qs
            elif k == 8:
                zz[qp_ : qp_ + L] = (qs << np.uint64(8)) | np.frombuffer(mv, dtype=np.uint8, count=L, offset=rp_).astype(np.uint64); rp_ += L
            elif k == 16:
                zz[qp_ : qp_ + L] = (qs << np.uint64(16)) | np.frombuffer(mv, dtype="<u2", count=L, offset=rp_).astype(np.uint64); rp_ += L * 2
            else:
                nb = (L * k + 7) // 8
                bits = np.unpackbits(np.frombuffer(mv, dtype=np.uint8, count=nb, offset=rp_), bitorder="little")[: L * k].reshape(L, k); rp_ += nb
                zz[qp_ : qp_ + L] = (qs << np.uint64(k)) | (bits.astype(np.uint64) * WEIGHTS_U64[k]).sum(axis=1)
            qp_ += L

    ares = (zz >> np.uint64(1)).astype(np.int64) ^ -(zz & np.uint64(1)).astype(np.int64)
    awarm = np.frombuffer(wraw, dtype="<i4" if sw <= 3 else "<i8").astype(np.int64)
    cb_res, cb_w, cb_qs, cb_qc = [], [], [], []
    sp = cp = wp = rp_ = 0
    for b in range(n_blks):
        blen = int(blens[b])
        for c in range(ch):
            idx = b * ch + c; o = int(od[idx])
            cb_qs.append(scfs[sp : sp + o]); sp += o
            cb_qc.append(ccfs[cp : cp + ctaps] if hc[idx] else None)
            if hc[idx]:
                cp += ctaps
            cb_w.append(awarm[wp : wp + o]); wp += o
            cb_res.append(ares[rp_ : rp_ + blen - o]); rp_ += blen - o
    for mid in (1, 2, 3):
        idxs = np.flatnonzero(lmodes == mid)
        if idxs.size:
            mn = max(len(cb_res[i]) for i in idxs)
            E = np.zeros((mn, idxs.size), dtype=np.int64)
            for col, i in enumerate(idxs):
                E[: len(cb_res[i]), col] = cb_res[i]
            dec_l = lms_decode_stage(E, ltaps, LMS_SHIFTS_V4[mid])
            for col, i in enumerate(idxs):
                cb_res[i] = dec_l[: len(cb_res[i]), col]
    dch = [[None] * ch for _ in range(n_blks)]
    for c in range(ch):
        groups: dict[int, list] = {}
        for b in range(n_blks):
            blen = int(blens[b]); idx = b * ch + c; o = int(od[idx])
            R_cb = np.empty(blen, dtype=np.int64)
            if o:
                R_cb[:o] = cb_w[idx]
            if blen > o:
                R_cb[o:] = cb_res[idx]
            qc = cb_qc[idx]
            if c == 1 and qc is not None:
                p0 = np.pad(dch[b][0], (crad, crad), mode="constant")
                cv = np.zeros(blen, dtype=np.int64)
                for j in range(ctaps):
                    if int(qc[j]):
                        cv += int(qc[j]) * p0[j : blen + j]
            else:
                cv = None
            groups.setdefault(blen, []).append((b, R_cb, o, int(sh[idx]), cb_qs[idx], cv))
        for blen, items in groups.items():
            has_c = any(it[5] is not None for it in items)
            cm = np.column_stack([it[5] if it[5] is not None else np.zeros(blen, dtype=np.int64) for it in items]) if has_c else None
            dec = decode_lpc_batch(
                np.column_stack([it[1] for it in items]), np.array([it[2] for it in items], dtype=np.uint8),
                np.array([it[3] for it in items], dtype=np.uint8), [it[4] for it in items], cross_mat=cm,
            )
            for col, it in enumerate(items):
                dch[it[0]][c] = dec[:, col]
    blks = [apply_stereo_inverse_v45(dch[b][0], dch[b][1], int(smodes[b])) if ch == 2 else np.column_stack(dch[b]) for b in range(n_blks)]
    return {
        "version": 4, "channels": ch, "sample_width": sw, "sample_rate": sr,
        "num_frames": frames, "duration": frames / sr if sr else 0.0, "mode_label": "v4 Cov-LPC + Cross + LMS",
    }, int64_to_pcm(np.concatenate(blks, axis=0), sw)


# ---------------------------------------------------------------------------
# Gapless Looping Audio Engine with Lock-Safe Visualizer Tap
# ---------------------------------------------------------------------------

EQ_BANDS = (31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000)
EQ_LABELS = ("31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k")
EQ_PRESETS = {
    "Flat":           (0.0,  [0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]),
    "Bass Boost":     (-2.5, [6.0, 5.0, 3.5, 1.5, 0.0, 0.0, 0.0, 0.5, 1.0, 1.0]),
    "V-Shape":        (-2.0, [4.5, 3.5, 1.5, -1.0, -2.5, -1.5, 1.0, 3.0, 4.5, 4.0]),
    "Vocal Clarity":  (-1.0, [-2.0, -1.5, -0.5, 1.0, 2.5, 3.5, 3.5, 2.0, 0.5, -0.5]),
    "Treble Sparkle": (-1.5, [0.0, 0.0, 0.0, 0.0, 0.5, 1.0, 2.0, 3.5, 5.0, 5.5]),
    "Acoustic":       (-1.0, [2.0, 2.5, 1.5, 0.5, 1.0, 1.0, 2.0, 2.5, 2.0, 1.5]),
    "Electronic":     (-2.5, [5.5, 4.5, 2.0, -0.5, -1.5, 0.5, 2.0, 3.5, 4.5, 5.0]),
    "Loudness":       (-2.0, [5.0, 4.0, 2.0, 0.0, -1.0, -0.5, 0.5, 2.0, 4.0, 4.5]),
    "Warm Studio":    (-1.0, [2.5, 3.0, 2.0, 1.0, 0.0, -0.5, -1.0, -1.5, -2.0, -2.0]),
}


# ---------------------------------------------------------------------------
# Hardware Output Device Enumeration & PipeWire Exclusive Controller (Linux)
# ---------------------------------------------------------------------------

PACTL_BIN = shutil.which("pactl")
PWMETA_BIN = shutil.which("pw-metadata")


def list_audio_output_devices() -> list[dict]:
    """Enumerate output devices, prioritizing direct ALSA hardware (hw:X,Y) & WASAPI endpoints."""
    devices = [{
        "label": "System Default (Shared)",
        "index": None,
        "hw_id": "",
        "card_idx": None,
        "is_alsa_hw": False,
        "is_wasapi": False,
        "hostapi": "Default",
    }]
    try:
        hostapis = sd.query_hostapis()
        raw_devs = sd.query_devices()
    except Exception as error:
        raise RuntimeError(f"Audio device enumeration failed: {error}") from error

    alsa_hw_items = []
    other_items = []
    for idx, d in enumerate(raw_devs):
        if int(d.get("max_output_channels", 0)) < 1:
            continue
        name = str(d.get("name", f"Device {idx}")).strip()
        ha_idx = int(d.get("hostapi", 0))
        ha_name = str(hostapis[ha_idx].get("name", "")) if 0 <= ha_idx < len(hostapis) else ""
        is_wasapi = "WASAPI" in ha_name.upper()
        m_hw = re.search(r"\(hw:(\d+),(\d+)\)", name)
        if m_hw and "ALSA" in ha_name.upper():
            card_num = int(m_hw.group(1))
            hw_id = f"hw:{m_hw.group(1)},{m_hw.group(2)}"
            alsa_hw_items.append({
                "label": f"[ALSA HW] {name}",
                "index": idx,
                "hw_id": hw_id,
                "card_idx": card_num,
                "is_alsa_hw": True,
                "is_wasapi": False,
                "hostapi": ha_name,
            })
        elif is_wasapi:
            alsa_hw_items.append({
                "label": f"[WASAPI] {name}",
                "index": idx,
                "hw_id": name,
                "card_idx": None,
                "is_alsa_hw": False,
                "is_wasapi": True,
                "hostapi": ha_name,
            })
        else:
            other_items.append({
                "label": f"[{ha_name or 'Out'}] {name}",
                "index": idx,
                "hw_id": "",
                "card_idx": None,
                "is_alsa_hw": False,
                "is_wasapi": False,
                "hostapi": ha_name,
            })

    return devices + alsa_hw_items + other_items


def _output_device_info(sd_mod, selection):
    """Resolve the requested output once, including the actual PortAudio default."""
    info = dict(selection) if isinstance(selection, dict) else {"index": selection}
    index = info.get("index")
    if index is None:
        index = sd_mod.default.device[1]
        if index is None or index < 0:
            raise RuntimeError("No default audio output device is available.")
    if not info.get("hw_id") or "is_wasapi" not in info or info.get("index") is None:
        device = sd_mod.query_devices(index)
        hostapi = sd_mod.query_hostapis(device["hostapi"])
        info["hw_id"] = device["name"]
        info["is_wasapi"] = "WASAPI" in hostapi["name"].upper()
    info["index"] = index
    return info


def _stream_output_index(stream, requested_index):
    index = stream.device
    if isinstance(index, (tuple, list)):
        index = index[1]
    return index if isinstance(index, int) else requested_index


class _PipeWireExclusiveGuard:
    """Safely suspends PipeWire ALSA sinks for direct hw:X,Y takeover, or forces exact PipeWire clock rate."""

    def __init__(self):
        self.suspended_sinks: list[str] = []
        self.forced_rate: int = 0

    def _find_sinks_for_card(self, card_idx: int | None) -> list[str]:
        if not PACTL_BIN:
            return []
        try:
            res = subprocess.run(
                [PACTL_BIN, "list", "sinks"],
                capture_output=True, text=True, timeout=2.0, creationflags=subprocess_flags(),
            )
            if res.returncode != 0:
                return []
        except Exception:
            return []

        matched = []
        all_alsa = []
        cur_name = None
        cur_card = None
        for line in res.stdout.splitlines():
            s = line.strip()
            if s.startswith("Name:"):
                if cur_name:
                    if cur_name.startswith("alsa_output."):
                        all_alsa.append(cur_name)
                    if card_idx is not None and cur_card == str(card_idx):
                        matched.append(cur_name)
                cur_name = s.split(":", 1)[1].strip()
                cur_card = None
            elif s.startswith("alsa.card ="):
                cur_card = s.split("=", 1)[1].strip().strip('"')
        if cur_name:
            if cur_name.startswith("alsa_output."):
                all_alsa.append(cur_name)
            if card_idx is not None and cur_card == str(card_idx):
                matched.append(cur_name)
        return matched if matched else all_alsa

    def suspend_for_alsa_card(self, card_idx: int | None):
        self.release_all()
        if not PACTL_BIN:
            return
        sinks = self._find_sinks_for_card(card_idx)
        for snk in sinks:
            try:
                r = subprocess.run(
                    [PACTL_BIN, "suspend-sink", snk, "1"],
                    capture_output=True, timeout=2.0, creationflags=subprocess_flags(),
                )
                if r.returncode == 0:
                    self.suspended_sinks.append(snk)
            except Exception:
                pass
        if self.suspended_sinks:
            time.sleep(0.14)  # Give WirePlumber a moment to close /dev/snd/pcm*

    def set_pipewire_force_rate(self, sr: int) -> bool:
        if not PWMETA_BIN:
            return False
        if self.forced_rate == sr:
            return True
        try:
            r = subprocess.run(
                [PWMETA_BIN, "-n", "settings", "0", "clock.force-rate", str(int(sr))],
                capture_output=True, timeout=2.0, creationflags=subprocess_flags(),
            )
            if r.returncode == 0:
                self.forced_rate = int(sr)
                return True
        except Exception:
            pass
        return False

    def release_all(self):
        if PACTL_BIN and self.suspended_sinks:
            for snk in self.suspended_sinks:
                try:
                    subprocess.run(
                        [PACTL_BIN, "suspend-sink", snk, "0"],
                        capture_output=True, timeout=2.0, creationflags=subprocess_flags(),
                    )
                except Exception:
                    pass
            self.suspended_sinks.clear()

        if PWMETA_BIN and self.forced_rate != 0:
            try:
                subprocess.run(
                    [PWMETA_BIN, "-n", "settings", "0", "clock.force-rate", "0"],
                    capture_output=True, timeout=2.0, creationflags=subprocess_flags(),
                )
            except Exception:
                pass
            self.forced_rate = 0


def _pack_pcm_bitperfect(seg: np.ndarray, src_sw: int, out_dtype: str) -> bytes:
    """Losslessly pack raw integer PCM into target hardware integer container (exact zero-padding only)."""
    if out_dtype == "int16":
        if src_sw == 2:
            return np.ascontiguousarray(seg, dtype="<i2").tobytes()
        if src_sw == 1:
            return ((seg.astype(np.int16) - 128) << 8).astype("<i2").tobytes()
    elif out_dtype == "int24":
        if src_sw == 3:
            return np.ascontiguousarray(seg, dtype=np.uint8).tobytes()
        if src_sw == 2:
            f, ch = seg.shape
            raw_u8 = np.ascontiguousarray(seg, dtype="<i2").view(np.uint8).reshape(f, ch, 2)
            out = np.empty((f, ch, 3), dtype=np.uint8)
            out[:, :, 0] = 0
            out[:, :, 1:3] = raw_u8
            return out.tobytes()
        if src_sw == 1:
            f, ch = seg.shape
            i16 = ((seg.astype(np.int16) - 128) << 8).astype("<i2").view(np.uint8).reshape(f, ch, 2)
            out = np.empty((f, ch, 3), dtype=np.uint8)
            out[:, :, 0] = 0
            out[:, :, 1:3] = i16
            return out.tobytes()
    elif out_dtype == "int32":
        if src_sw == 4:
            return np.ascontiguousarray(seg, dtype="<i4").tobytes()
        if src_sw == 3:
            f, ch, _ = seg.shape
            out = np.empty((f, ch, 4), dtype=np.uint8)
            out[:, :, 0] = 0
            out[:, :, 1:4] = seg
            return out.tobytes()
        if src_sw == 2:
            return (seg.astype(np.int32) << 16).astype("<i4").tobytes()
        if src_sw == 1:
            return ((seg.astype(np.int32) - 128) << 24).astype("<i4").tobytes()
    raise ValueError(f"Unsupported bit-perfect packing: {src_sw*8}-bit -> {out_dtype}")


class AudioEngine:
    """Zero-copy streaming, GIL-free blocking-write PortAudio engine with Bit-Perfect Exclusive Mode."""

    BLOCKSIZE = 2048
    DTYPE_BYTES = {"int16": 2, "int24": 3, "int32": 4, "float32": 4}

    def __init__(self):
        self.lock = threading.Lock()
        self._wake_event = threading.Event()
        self._closed = False
        self._last_error = ""
        self._pw_guard = _PipeWireExclusiveGuard()

        self.stream = None
        self.stream_is_raw = False
        self.stream_dtype = "float32"
        self.stream_sr = 0
        self.stream_ch = 0
        self.stream_sw = 0
        self.stream_exclusive = False
        self.stream_dev_idx = None
        self.stream_device_name = ""

        self.target_sr = 0
        self.target_ch = 0
        self.target_sw = 2
        self.exclusive_mode = False
        self.selected_device: dict = {
            "label": "System Default (Shared)",
            "index": None,
            "hw_id": "",
            "card_idx": None,
            "is_alsa_hw": False,
            "is_wasapi": False,
        }
        self._reopen_requested = False
        self.output_status_text = "Shared Output (EQ Active)"
        self.output_is_bitperfect = False

        # Zero-copy raw PCM view or pull-based optical PCM stream
        self.pcm_view = None
        self.pcm_source = None
        self.dsp_bypass = False
        self.sample_width = 2
        self.channels = 2
        self.num_frames = 0
        self.meta = None
        self.pcm_bytes = None
        self.position = 0
        self.playing = False
        self.volume = 0.85
        self.muted = False
        self.loop_track = False
        self.track_ended = False

        self.preroll_left = 0
        self.fade_pos = 0
        self.fade_len = 0
        self.xruns = 0

        # Real-time 10-band linear-phase overlap-save FIR EQ (bypassed in Exclusive mode)
        self.eq_enabled = True
        self.eq_gains = [0.0] * 10
        self.eq_preamp = 0.0
        self.eq_sr = 44100
        self.eq_H = None
        self.eq_H_prev = None
        self.eq_hist = None
        self._eq_buf = None
        self.vis_ring = np.zeros((4096, 2), dtype=np.float32)

        self._writer_thread = threading.Thread(target=self._writer_loop, name="AudioWriter", daemon=True)
        self._writer_thread.start()

    @property
    def audio(self):
        return self.pcm_view

    def set_output_config(self, exclusive: bool, device_info: dict):
        with self.lock:
            self.exclusive_mode = bool(exclusive)
            self.selected_device = dict(device_info)
            self._reopen_requested = True
            if not self.exclusive_mode:
                self.output_is_bitperfect = False
                self.output_status_text = f"Shared: {device_info.get('hw_id') or 'System Default'} (EQ Active)"
        self._wake_event.set()

    def get_output_status(self) -> tuple[str, bool]:
        with self.lock:
            return self.output_status_text, self.output_is_bitperfect

    def _slice_float32_locked(self, start: int, end: int) -> np.ndarray:
        sw = self.sample_width
        if sw == 2:
            return self.pcm_view[start:end].astype(np.float32) * np.float32(1.0 / 32768.0)
        if sw == 1:
            return (self.pcm_view[start:end].astype(np.float32) - np.float32(128.0)) * np.float32(1.0 / 128.0)
        if sw == 4:
            return self.pcm_view[start:end].astype(np.float32) * np.float32(1.0 / 2147483648.0)
        raw = self.pcm_view[start:end]
        vals = (
            raw[:, :, 0].astype(np.int32)
            | (raw[:, :, 1].astype(np.int32) << 8)
            | (raw[:, :, 2].astype(np.int32) << 16)
        )
        vals = np.where(vals >= 0x800000, vals - 0x1000000, vals)
        return vals.astype(np.float32) * np.float32(1.0 / 8388608.0)

    def _raw_to_float32_locked(self, raw_seg: np.ndarray) -> np.ndarray:
        sw = self.sample_width
        if sw == 2:
            return raw_seg.astype(np.float32) * np.float32(1.0 / 32768.0)
        if sw == 1:
            return (raw_seg.astype(np.float32) - np.float32(128.0)) * np.float32(1.0 / 128.0)
        if sw == 4:
            return raw_seg.astype(np.float32) * np.float32(1.0 / 2147483648.0)
        vals = (
            raw_seg[:, :, 0].astype(np.int32)
            | (raw_seg[:, :, 1].astype(np.int32) << 8)
            | (raw_seg[:, :, 2].astype(np.int32) << 16)
        )
        vals = np.where(vals >= 0x800000, vals - 0x1000000, vals)
        return vals.astype(np.float32) * np.float32(1.0 / 8388608.0)

    def set_dsp_bypass(self, bypass: bool):
        with self.lock:
            self.dsp_bypass = bool(bypass)
            if not self.exclusive_mode and self.stream is not None:
                hw_id = self.stream_device_name
                dsp_note = "DSP bypassed" if self.dsp_bypass else "EQ Active"
                self.output_status_text = f"Shared: {self.stream_sr} Hz -> {hw_id} [device {self.stream_dev_idx}] ({dsp_note}; OS mixer active, not bit-perfect)"
                self.output_is_bitperfect = False

    def _rebuild_eq_locked(self):
        if (not self.eq_enabled) or (abs(self.eq_preamp) < 0.05 and all(abs(g) < 0.05 for g in self.eq_gains)):
            if self.eq_H is not None:
                self.eq_H_prev = self.eq_H
            self.eq_H = None
            return
        sr = int(self.eq_sr or 44100)
        L = 2048
        freqs = np.fft.rfftfreq(L, d=1.0 / sr)
        log_b = np.log2(np.array(EQ_BANDS, dtype=np.float64))
        log_f = np.log2(np.maximum(freqs, 1.0))
        db = np.interp(log_f, log_b, np.array(self.eq_gains, dtype=np.float64)) + float(self.eq_preamp)
        mag = 10.0 ** (db / 20.0)
        h = np.fft.fftshift(np.fft.irfft(mag, n=L))
        win = np.hanning(L)
        h = (h * (win / win[L // 2])).astype(np.float32)
        new_H = np.fft.rfft(h, n=4096).astype(np.complex64)[:, None]
        if self.eq_H is not None:
            self.eq_H_prev = self.eq_H
        self.eq_H = new_H

    def set_eq(self, enabled: bool | None = None, gains: list[float] | None = None, preamp: float | None = None):
        with self.lock:
            if enabled is not None:
                self.eq_enabled = bool(enabled)
            if gains is not None:
                self.eq_gains = [float(g) for g in gains]
            if preamp is not None:
                self.eq_preamp = float(preamp)
            self._rebuild_eq_locked()

    def _apply_eq_locked(self, raw: np.ndarray) -> np.ndarray:
        F, ch = raw.shape
        if F == 0:
            return raw
        if self.eq_hist is None or self.eq_hist.shape[1] != ch:
            self.eq_hist = np.zeros((2047, ch), dtype=np.float32)
        if self._eq_buf is None or self._eq_buf.shape[1] != ch:
            self._eq_buf = np.zeros((4096, ch), dtype=np.float32)

        if self.eq_H is None:
            if F >= 2047:
                self.eq_hist[:] = raw[-2047:]
            else:
                self.eq_hist[:-F] = self.eq_hist[F:].copy()
                self.eq_hist[-F:] = raw
            self.eq_H_prev = None
            return raw

        out = np.empty_like(raw)
        buf = self._eq_buf
        pos = 0
        while pos < F:
            b = min(2049, F - pos)
            piece = raw[pos : pos + b]
            buf[:2047] = self.eq_hist
            buf[2047 : 2047 + b] = piece
            if 2047 + b < 4096:
                buf[2047 + b :] = 0.0
            X = np.fft.rfft(buf, axis=0)
            y = np.fft.irfft(X * self.eq_H, n=4096, axis=0)[2047 : 2047 + b]
            if self.eq_H_prev is not None:
                y_old = np.fft.irfft(X * self.eq_H_prev, n=4096, axis=0)[2047 : 2047 + b]
                ramp = np.linspace(0.0, 1.0, b, dtype=np.float32)[:, None]
                y = y_old * (1.0 - ramp) + y * ramp
                self.eq_H_prev = None
            out[pos : pos + b] = y
            if b >= 2047:
                self.eq_hist[:] = piece[-2047:]
            else:
                self.eq_hist[:-b] = self.eq_hist[b:].copy()
                self.eq_hist[-b:] = piece
            pos += b
        return out

    def _open_stream_internal(self, sr: int, ch: int, sw: int, blocksize: int, exclusive: bool, dev_info: dict):
        dev_idx = dev_info.get("index")
        hw_id = dev_info.get("hw_id", "")
        is_wasapi = bool(dev_info.get("is_wasapi"))

        if exclusive:
            with self.lock:
                self.output_is_bitperfect = False
                self.output_status_text = "Opening WASAPI exclusive output..."
            if not is_wasapi or dev_idx is None or not hw_id:
                raise RuntimeError("Bit-perfect output requires an explicitly selected WASAPI device; shared output is not bit-perfect.")
            if not hasattr(sd, "WasapiSettings"):
                raise RuntimeError("This PortAudio build does not provide WASAPI exclusive mode.")
            dtype = {1: "int16", 2: "int16", 3: "int24", 4: "int32"}.get(sw)
            if dtype is None:
                raise ValueError(f"Unsupported PCM sample width for WASAPI exclusive: {sw}")
            extra = sd.WasapiSettings(exclusive=True, auto_convert=False, explicit_sample_format=True)
            stream = None
            try:
                stream = sd.RawOutputStream(samplerate=sr, channels=ch, dtype=dtype, blocksize=blocksize,
                                            device=dev_idx, extra_settings=extra, clip_off=True, dither_off=True)
                if int(stream.samplerate) != sr or _stream_output_index(stream, dev_idx) != dev_idx:
                    raise RuntimeError("The opened stream does not match the requested rate and device")
                stream.start()
            except Exception as error:
                if stream is not None:
                    try:
                        stream.close()
                    except Exception as close_error:
                        _v_log("player", "WARN", f"Exclusive output cleanup failed: {close_error}")
                raise RuntimeError(f"WASAPI exclusive output failed for {hw_id} ({sr} Hz, {ch} ch, {dtype}): {error}. No shared fallback was opened.") from error
            self.stream = stream
            self.stream_is_raw = True
            self.stream_dtype = dtype
            self.stream_sr, self.stream_ch, self.stream_sw = sr, ch, sw
            self.stream_exclusive = True
            self.stream_dev_idx = dev_idx
            self.stream_device_name = hw_id
            with self.lock:
                self.output_is_bitperfect = True
                self.output_status_text = f"BIT-PERFECT: {sr} Hz / {sw * 8}-bit | WASAPI exclusive {hw_id}; volume/EQ bypassed"
                _v_log("player", "AUDIO", f"Opened {self.output_status_text}")
            return
        self._pw_guard.release_all()

        # The endpoint stays fixed across retries; WASAPI performs shared-mode conversion.
        info = _output_device_info(sd, dev_info)
        dev_idx, hw_id = info["index"], info["hw_id"]
        extra = None
        if info.get("is_wasapi"):
            if not hasattr(sd, "WasapiSettings"):
                raise RuntimeError("This PortAudio build does not provide WASAPI shared-mode conversion.")
            extra = sd.WasapiSettings(exclusive=False, auto_convert=True)
        last_error = None
        for latency in (0.25, "high", None):
            kw = {"samplerate": sr, "channels": ch, "dtype": "float32", "blocksize": blocksize, "device": dev_idx}
            if latency is not None:
                kw["latency"] = latency
            if extra is not None:
                kw["extra_settings"] = extra
            st = None
            try:
                st = sd.OutputStream(**kw)
                actual_sr = int(st.samplerate)
                actual_idx = _stream_output_index(st, dev_idx)
                if actual_idx != dev_idx or actual_sr != sr:
                    raise RuntimeError(f"Opened device {actual_idx} at {actual_sr} Hz instead of requested device {dev_idx} at {sr} Hz")
                st.start()
                self.stream = st
                self.stream_is_raw = False
                self.stream_dtype = "float32"
                self.stream_sr = actual_sr
                self.stream_ch = ch
                self.stream_sw = sw
                self.stream_exclusive = False
                self.stream_dev_idx = actual_idx
                self.stream_device_name = hw_id
                with self.lock:
                    self.output_is_bitperfect = False
                    dsp_note = "DSP bypassed" if self.dsp_bypass else "EQ Active"
                    self.output_status_text = f"Shared: {self.stream_sr} Hz -> {hw_id} [device {self.stream_dev_idx}] ({dsp_note}; OS mixer active, not bit-perfect)"
                    _v_log("player", "AUDIO", f"Opened {self.output_status_text}")
                return
            except Exception as error:
                last_error = error
                if st is not None:
                    try:
                        st.close()
                    except Exception as close_error:
                        _v_log("player", "WARN", f"Shared output cleanup failed: {close_error}")
        raise RuntimeError(f"Shared output failed for {hw_id} [device {dev_idx}] ({sr} Hz, {ch} ch): {last_error}. No other device was opened.") from last_error

    def _close_stream_internal(self, release_hw: bool = False):
        if self.stream is not None:
            stream, self.stream = self.stream, None
            for operation in (stream.stop, stream.close):
                try:
                    operation()
                except Exception as error:
                    with self.lock:
                        self._last_error = f"Output shutdown failed: {error}"
                    _v_log("player", "WARN", self._last_error)
            self.stream_is_raw = False
            self.stream_sr = 0
            self.stream_ch = 0
            self.stream_sw = 0
            self.stream_exclusive = False
            self.stream_dev_idx = None
            self.stream_device_name = ""
            with self.lock:
                self.output_is_bitperfect = False
                self.output_status_text = "Audio output closed"
        if release_hw:
            self._pw_guard.release_all()

    def _update_vis_ring_locked(self, samples: np.ndarray):
        n = len(samples)
        if n >= 4096:
            self.vis_ring[:] = samples[-4096:]
        elif n == 2048:
            self.vis_ring[:2048] = self.vis_ring[2048:]
            self.vis_ring[2048:] = samples
        elif n > 0:
            self.vis_ring[:-n] = self.vis_ring[n:].copy()
            self.vis_ring[-n:] = samples

    def _render_raw_bitperfect_block(self, frames: int, prefetched=None) -> bytes:
        """Emit untouched integer PCM bytes for Exclusive Mode (no EQ, no volume scaling, no fade)."""
        with self.lock:
            ch = max(1, self.stream_ch or 2)
            out_bps = self.DTYPE_BYTES.get(self.stream_dtype, 4)
            frame_bytes = ch * out_bps
            out_buf = bytearray(frames * frame_bytes)

            if not self.playing or (self.pcm_view is None and self.pcm_source is None) or self.num_frames == 0:
                return bytes(out_buf)

            if self.pcm_source is not None:
                if prefetched is None or prefetched[0] != self.position:
                    return bytes(out_buf)
                _, seg_raw, next_pos, ended = prefetched
                filled = len(seg_raw)
                vis_samples = np.zeros((frames, ch), dtype=np.float32)
                if filled > 0 and not self.muted:
                    packed = _pack_pcm_bitperfect(seg_raw, self.sample_width, self.stream_dtype)
                    out_buf[:len(packed)] = packed
                    vis_samples[:filled] = self._raw_to_float32_locked(seg_raw)
                self.position = next_pos
                if ended:
                    self.playing = False
                    self.track_ended = True
                self._update_vis_ring_locked(vis_samples)
                return bytes(out_buf)

            vis_samples = np.zeros((frames, ch), dtype=np.float32)
            filled = 0
            while filled < frames:
                remaining = self.num_frames - self.position
                if remaining <= 0:
                    if self.loop_track:
                        self.position = 0
                        remaining = self.num_frames
                    else:
                        self.playing = False
                        self.track_ended = True
                        break
                chunk = min(frames - filled, remaining)
                if not self.muted:
                    seg_raw = self.pcm_view[self.position : self.position + chunk]
                    packed = _pack_pcm_bitperfect(seg_raw, self.sample_width, self.stream_dtype)
                    b0 = filled * frame_bytes
                    out_buf[b0 : b0 + len(packed)] = packed
                    vf = self._slice_float32_locked(self.position, self.position + chunk)
                    vis_samples[filled : filled + chunk] = vf
                self.position += chunk
                filled += chunk

            self._update_vis_ring_locked(vis_samples)
            return bytes(out_buf)

    def _render_block(self, frames: int, prefetched=None) -> np.ndarray:
        with self.lock:
            if not self.playing or (self.pcm_view is None and self.pcm_source is None) or self.num_frames == 0:
                return np.zeros((frames, max(1, self.stream_ch or 2)), dtype=np.float32)

            ch = self.channels
            raw = np.zeros((frames, ch), dtype=np.float32)
            filled = 0

            if self.preroll_left > 0 and not self.dsp_bypass:
                skip = min(frames, self.preroll_left)
                self.preroll_left -= skip
                filled = skip

            if self.pcm_source is not None:
                if prefetched is None or prefetched[0] != self.position:
                    return raw
                _, seg_raw, next_pos, ended = prefetched
                take = min(frames - filled, len(seg_raw))
                if take > 0:
                    seg = self._raw_to_float32_locked(seg_raw[:take])
                    if not self.dsp_bypass and self.fade_pos < self.fade_len:
                        f_n = min(take, self.fade_len - self.fade_pos)
                        ramp = (np.arange(self.fade_pos, self.fade_pos + f_n, dtype=np.float32) / float(self.fade_len))[:, None]
                        raw[filled : filled + f_n] = seg[:f_n] * ramp
                        if f_n < take:
                            raw[filled + f_n : filled + take] = seg[f_n:]
                        self.fade_pos += f_n
                    else:
                        raw[filled : filled + take] = seg
                    if take < len(seg_raw):
                        next_pos = (self.position + take) % self.num_frames if (self.loop_track and self.num_frames > 0) else (self.position + take)
                        ended = (not self.loop_track) and (next_pos >= self.num_frames)
                self.position = next_pos
                if ended:
                    self.playing = False
                    self.track_ended = True
            else:
                while filled < frames:
                    remaining = self.num_frames - self.position
                    if remaining <= 0:
                        if self.loop_track:
                            self.position = 0
                            remaining = self.num_frames
                        else:
                            self.playing = False
                            self.track_ended = True
                            break
                    chunk = min(frames - filled, remaining)
                    seg = self._slice_float32_locked(self.position, self.position + chunk)
                    if not self.dsp_bypass and self.fade_pos < self.fade_len:
                        f_n = min(chunk, self.fade_len - self.fade_pos)
                        ramp = (np.arange(self.fade_pos, self.fade_pos + f_n, dtype=np.float32) / float(self.fade_len))[:, None]
                        raw[filled : filled + f_n] = seg[:f_n] * ramp
                        if f_n < chunk:
                            raw[filled + f_n : filled + chunk] = seg[f_n:]
                        self.fade_pos += f_n
                    else:
                        raw[filled : filled + chunk] = seg
                    self.position += chunk
                    filled += chunk

            if self.dsp_bypass:
                out = np.zeros_like(raw) if self.muted else np.clip(raw, -1.0, 1.0)
            else:
                processed = self._apply_eq_locked(raw)
                gain = 0.0 if self.muted else self.volume
                out = np.clip(processed * gain, -1.0, 1.0)
            self._update_vis_ring_locked(out)
            return out

    def _writer_loop(self):
        block = self.BLOCKSIZE
        last_active = 0.0
        while not self._closed:
            with self.lock:
                sr_want, ch_want, sw_want = self.target_sr, self.target_ch, self.target_sw
                ex_want = self.exclusive_mode
                dev_want = dict(self.selected_device)
                reopen_flag = self._reopen_requested
                self._reopen_requested = False
                has_audio = (self.pcm_view is not None or self.pcm_source is not None) and (self.num_frames > 0)
                is_playing = self.playing and has_audio

                need_reopen = is_playing and sr_want > 0 and ch_want > 0 and (
                    reopen_flag
                    or self.stream is None
                    or self.stream_sr != sr_want
                    or self.stream_ch != ch_want
                    or (ex_want and (not self.stream_is_raw or self.stream_sw != sw_want))
                    or ((not ex_want) and self.stream_is_raw)
                )

            # If paused/stopped and user toggled output off exclusive, release hardware immediately
            if reopen_flag and not is_playing:
                self._close_stream_internal(release_hw=True)

            if need_reopen:
                self._close_stream_internal(release_hw=True)
                try:
                    self._open_stream_internal(sr_want, ch_want, sw_want, block, ex_want, dev_want)
                    if self.stream_is_raw:
                        bps = self.DTYPE_BYTES.get(self.stream_dtype, 4)
                        silent_b = bytes(block * ch_want * bps)
                        for _ in range(2):
                            if self._closed:
                                break
                            self.stream.write(silent_b)
                    else:
                        silent = np.zeros((block, ch_want), dtype=np.float32)
                        for _ in range(3):
                            if self._closed:
                                break
                            self.stream.write(silent)
                    last_active = time.perf_counter()
                except Exception as error:
                    self._close_stream_internal(release_hw=True)
                    with self.lock:
                        self.playing = False
                        self._last_error = str(error) or type(error).__name__
                        self.output_is_bitperfect = False
                        self.output_status_text = f"Output error: {self._last_error}"
                    self._wake_event.wait(0.05)
                    continue

            if is_playing and self.stream is not None:
                bad_src = None
                try:
                    prefetched = None
                    with self.lock:
                        cur_src = self.pcm_source
                        cur_pos = self.position
                        cur_loop = self.loop_track
                    if cur_src is not None:
                        prefetched = cur_src.read_window(cur_pos, block, loop_track=cur_loop)
                    if self.stream_is_raw:
                        underflowed = self.stream.write(self._render_raw_bitperfect_block(block, prefetched=prefetched))
                    else:
                        underflowed = self.stream.write(self._render_block(block, prefetched=prefetched))
                    if underflowed:
                        self.xruns += 1
                except Exception as error:
                    with self.lock:
                        self.playing = False
                        self._last_error = str(error) or type(error).__name__
                        bad_src, self.pcm_source = self.pcm_source, None
                    if bad_src is not None:
                        try:
                            bad_src.close()
                        except Exception:
                            pass
                    self._close_stream_internal(release_hw=True)
                    self._wake_event.wait(0.05)
                    continue
                last_active = time.perf_counter()
            else:
                idle_sec = time.perf_counter() - last_active
                if self.stream is not None and idle_sec < 2.5:
                    try:
                        if self.stream_is_raw:
                            bps = self.DTYPE_BYTES.get(self.stream_dtype, 4)
                            self.stream.write(bytes(block * self.stream_ch * bps))
                        else:
                            self.stream.write(np.zeros((block, self.stream_ch), dtype=np.float32))
                    except Exception:
                        self._close_stream_internal(release_hw=True)
                else:
                    # Release exclusive ALSA hardware cleanly once paused/stopped for >2.5s so desktop audio returns
                    if self.stream is not None and self.stream_exclusive:
                        self._close_stream_internal(release_hw=True)
                    self._wake_event.clear()
                    self._wake_event.wait(0.025)

        self._close_stream_internal(release_hw=True)

    def load(self, meta: dict, pcm_bytes: bytes, autoplay: bool = False, audio_f32=None):
        sr = int(meta["sample_rate"])
        ch = int(meta["channels"])
        sw = int(meta["sample_width"])
        if sw == 2:
            view = np.frombuffer(pcm_bytes, dtype="<i2").reshape(-1, ch)
        elif sw == 1:
            view = np.frombuffer(pcm_bytes, dtype=np.uint8).reshape(-1, ch)
        elif sw == 3:
            view = np.frombuffer(pcm_bytes, dtype=np.uint8).reshape(-1, ch, 3)
        elif sw == 4:
            view = np.frombuffer(pcm_bytes, dtype="<i4").reshape(-1, ch)
        else:
            raise ValueError(f"Unsupported sample width: {sw * 8}-bit")

        with self.lock:
            old_source, self.pcm_source = self.pcm_source, None
            self.dsp_bypass = False
            self.meta = meta
            self.pcm_bytes = pcm_bytes
            self.pcm_view = view
            self.sample_width = sw
            self.channels = ch
            self.num_frames = int(view.shape[0])
            self.target_sr, self.target_ch, self.target_sw = sr, ch, sw
            self.position = 0
            self.track_ended = False
            self.xruns = 0
            self.eq_sr = sr
            self.eq_hist = np.zeros((2047, ch), dtype=np.float32)
            self._eq_buf = np.zeros((4096, ch), dtype=np.float32)
            self.eq_H_prev = None
            self.vis_ring = np.zeros((4096, ch), dtype=np.float32)
            self._rebuild_eq_locked()
            self.preroll_left = int(sr * 0.020) if (autoplay and not self.exclusive_mode) else 0
            self.fade_pos = 0
            self.fade_len = 0 if self.exclusive_mode else int(sr * 0.010)
            self.playing = autoplay
            if self.stream is not None and not self.exclusive_mode:
                self._reopen_requested = True
        if old_source is not None:
            old_source.close()
        self._wake_event.set()

    def load_stream(self, meta: dict, pcm_source, autoplay: bool = False, dsp_bypass: bool = False):
        sr = int(meta["sample_rate"])
        ch = int(meta["channels"])
        sw = int(meta["sample_width"])
        total_frames = int(pcm_source.total_frames)
        if sr <= 0 or ch <= 0 or sw not in (1, 2, 3, 4) or total_frames <= 0:
            raise ValueError("Invalid PCM stream parameters.")
        with self.lock:
            old_source, self.pcm_source = self.pcm_source, pcm_source
            self.dsp_bypass = bool(dsp_bypass)
            if not self.exclusive_mode:
                hw_id = (self.selected_device or {}).get("hw_id") or "System Default"
                dsp_note = "DSP bypassed; OS mixer active, not bit-perfect" if self.dsp_bypass else "EQ Active"
                self.output_status_text = f"Shared: {sr} Hz -> {hw_id} ({dsp_note})"
                self.output_is_bitperfect = False
            self.meta = meta
            self.pcm_bytes = None
            self.pcm_view = None
            self.sample_width = sw
            self.channels = ch
            self.num_frames = total_frames
            self.target_sr, self.target_ch, self.target_sw = sr, ch, sw
            self.position = 0
            self.track_ended = False
            self.xruns = 0
            self.eq_sr = sr
            self.eq_hist = np.zeros((2047, ch), dtype=np.float32)
            self._eq_buf = np.zeros((4096, ch), dtype=np.float32)
            self.eq_H_prev = None
            self.vis_ring = np.zeros((4096, ch), dtype=np.float32)
            self._rebuild_eq_locked()
            bypass_dsp = self.exclusive_mode or self.dsp_bypass
            self.preroll_left = int(sr * 0.020) if (autoplay and not bypass_dsp) else 0
            self.fade_pos = 0
            self.fade_len = 0 if bypass_dsp else int(sr * 0.010)
            self.playing = autoplay
            if self.stream is not None and not self.exclusive_mode:
                self._reopen_requested = True
        if old_source is not None and old_source is not pcm_source:
            old_source.close()
        self._wake_event.set()

    def get_vis_window(self, n_fft: int = 4096) -> tuple[np.ndarray | None, int]:
        samples, sr = self.get_spectrum_window()
        return (None if samples is None else samples[-n_fft:].mean(axis=1)), sr

    def get_spectrum_window(self) -> tuple[np.ndarray | None, int]:
        with self.lock:
            if not self.playing or (self.pcm_view is None and self.pcm_source is None) or self.meta is None or self.num_frames == 0:
                return None, 44100
            return self.vis_ring.copy(), int(self.meta["sample_rate"])

    def play_pause(self) -> bool:
        with self.lock:
            if (self.pcm_view is None and self.pcm_source is None) or self.num_frames == 0:
                return False
            if self.position >= self.num_frames:
                self.position = 0
                cur_src = self.pcm_source
            else:
                cur_src = None
            self.track_ended = False
            self.playing = not self.playing
            if self.playing and not self.exclusive_mode and not self.dsp_bypass:
                sr = int((self.meta or {}).get("sample_rate", 44100))
                self.preroll_left = int(sr * 0.02)
                self.fade_pos = 0
                self.fade_len = int(sr * 0.008)
            res = self.playing
        if cur_src is not None:
            cur_src.notify_seek(0)
        self._wake_event.set()
        return res

    def stop(self):
        with self.lock:
            old_source, self.pcm_source = self.pcm_source, None
            self.playing = self.track_ended = False
            self.position = 0
            self.preroll_left = 0
            if self.eq_hist is not None:
                self.eq_hist.fill(0)
            self.vis_ring.fill(0)
            if self.stream_exclusive:
                self._reopen_requested = True
        if old_source is not None:
            old_source.close()
        self._wake_event.set()

    def silence_for_skip(self):
        with self.lock:
            self.playing = False
            self.track_ended = False

    def seek(self, seconds: float):
        with self.lock:
            if (self.pcm_view is None and self.pcm_source is None) or self.meta is None:
                return
            sr = int(self.meta["sample_rate"])
            self.position = max(0, min(int(seconds * sr), self.num_frames))
            new_pos = self.position
            cur_src = self.pcm_source
            self.track_ended = False
            self.fade_pos = 0
            self.fade_len = 0 if (self.exclusive_mode or self.dsp_bypass) else int(sr * 0.008)
            if self.eq_hist is not None:
                self.eq_hist.fill(0)
            self.vis_ring.fill(0)
        if cur_src is not None:
            cur_src.notify_seek(new_pos)
        self._wake_event.set()

    def seek_relative(self, delta_sec: float):
        self.seek(self.get_time() + delta_sec)

    def set_volume(self, value: float):
        with self.lock:
            self.volume = max(0.0, min(1.0, value))

    def set_muted(self, muted: bool):
        with self.lock:
            self.muted = muted

    def set_loop_track(self, enabled: bool):
        with self.lock:
            self.loop_track = enabled

    def consume_track_ended(self) -> bool:
        with self.lock:
            if self.track_ended:
                self.track_ended = False
                return True
            return False

    def get_time(self) -> float:
        with self.lock:
            return (self.position / self.meta["sample_rate"]) if self.meta else 0.0

    def consume_error(self) -> str:
        with self.lock:
            error, self._last_error = self._last_error, ""
            return error

    def close_stream(self):
        self._closed = True
        with self.lock:
            old_source, self.pcm_source = self.pcm_source, None
            self.playing = False
        if old_source is not None:
            old_source.close()
        self._wake_event.set()
        if self._writer_thread.is_alive():
            self._writer_thread.join(timeout=2.0)
        self._pw_guard.release_all()


# ---------------------------------------------------------------------------
# Formatting Metrics & Thread-Safe Verbose Log Bus
# ---------------------------------------------------------------------------

def fmt_time(seconds: float) -> str:
    m, s = divmod(max(0, int(seconds)), 60)
    return f"{m:02d}:{s:02d}"


def fmt_mb(num_bytes: int) -> str:
    return f"{num_bytes / (1024 * 1024):.2f} MB"


def fmt_size_auto(num_bytes: int) -> str:
    b = max(0, int(num_bytes))
    if b >= 1024 * 1024:
        return f"{b / (1024.0 * 1024.0):.2f} MB"
    if b >= 1024:
        return f"{b / 1024.0:.1f} KB"
    return f"{b} B"


def measure_artwork_bitmap_bytes(art_bytes: bytes) -> tuple[int, int, int]:
    """Header-only read of uncompressed RGB/RGBA bitmap byte size (takes <0.1ms)."""
    if not art_bytes or not HAS_PIL or Image is None:
        return 0, 0, 0
    try:
        raw = decompress_artwork(art_bytes)
        with Image.open(io.BytesIO(raw)) as im:
            w, h = im.size
            ch_map = {"1": 1, "L": 1, "P": 1, "LA": 2, "RGB": 3, "YCbCr": 3, "RGBA": 4, "CMYK": 4}
            ch = ch_map.get(im.mode, 3)
            return int(w * h * ch), int(w), int(h)
    except Exception:
        return 0, 0, 0


def format_size_metrics(meta: dict) -> str:
    """Format compact Uncompressed vs Compressed metrics for both Audio and Artwork."""
    if not meta:
        return ""
    pcm_b = int(meta.get("pcm_uncompressed_bytes") or 0)
    if pcm_b <= 0 and meta.get("num_frames") and meta.get("channels") and meta.get("sample_width"):
        pcm_b = int(meta["num_frames"]) * int(meta["channels"]) * int(meta["sample_width"])
    aud_b = int(meta.get("audio_compressed_bytes") or 0)

    if pcm_b > 0 and aud_b > 0:
        sav = (1.0 - aud_b / float(pcm_b)) * 100.0
        if abs(sav) < 0.05:
            aud_str = f"Audio: {fmt_size_auto(pcm_b)} PCM (Uncompressed)"
        else:
            aud_str = f"Audio: {fmt_size_auto(pcm_b)} → {fmt_size_auto(aud_b)} ({-sav:+.1f}%)"
    elif pcm_b > 0:
        aud_str = f"Audio: {fmt_size_auto(pcm_b)} PCM"
    else:
        aud_str = "Audio: —"

    art_raw = meta.get("art_bytes") or b""
    art_stored = int(meta.get("art_stored_bytes") or len(art_raw))
    art_orig = int(meta.get("art_orig_bytes") or len(art_raw))
    art_codec = (meta.get("art_codec") or (meta.get("tags") or {}).get("art_codec") or "").strip()

    if not art_raw and art_stored <= 0:
        art_str = "Art: None"
    else:
        raw_px_b, _w, _h = measure_artwork_bitmap_bytes(art_raw)
        lbl = art_codec or (meta.get("art_source") or "Img")
        if art_orig > art_stored > 0:
            art_sav = (1.0 - art_stored / float(art_orig)) * 100.0
            if raw_px_b > 0:
                art_str = f"Art [{lbl}]: {fmt_size_auto(raw_px_b)} raw / {fmt_size_auto(art_orig)} → {fmt_size_auto(art_stored)} (-{art_sav:.1f}%)"
            else:
                art_str = f"Art [{lbl}]: {fmt_size_auto(art_orig)} → {fmt_size_auto(art_stored)} (-{art_sav:.1f}%)"
        elif raw_px_b > 0 and art_stored > 0:
            px_sav = (1.0 - art_stored / float(raw_px_b)) * 100.0
            art_str = f"Art [{lbl}]: {fmt_size_auto(raw_px_b)} raw → {fmt_size_auto(art_stored)} (-{px_sav:.1f}%)"
        else:
            art_str = f"Art [{lbl}]: {fmt_size_auto(art_stored)}"

    return f"{aud_str}   |   {art_str}"


# ---------------------------------------------------------------------------
# Thread-Safe Verbose Log Bus & Per-Tab Collapsible Terminal Dock (v5.16)
# ---------------------------------------------------------------------------

class VerboseLogBus:
    """Thread-safe ring buffer collecting verbose telemetry across all tabs and stdout/stderr."""

    def __init__(self, max_entries: int = 3000):
        self._lock = threading.Lock()
        self._entries: list[tuple[int, str, str, str, str]] = []
        self._seq = 0
        self._max = max_entries

    def emit(self, tab: str, level: str, msg: str):
        text = str(msg).rstrip()
        if not text:
            return
        now = time.time()
        ms = int((now % 1.0) * 1000)
        ts = f"{time.strftime('%H:%M:%S', time.localtime(now))}.{ms:03d}"
        with self._lock:
            for line in text.splitlines():
                if not line.strip():
                    continue
                self._seq += 1
                self._entries.append((self._seq, ts, tab, level, line))
            if len(self._entries) > self._max:
                self._entries = self._entries[-self._max :]

    def snapshot_since(self, last_seq: int) -> tuple[int, list[tuple[int, str, str, str, str]]]:
        with self._lock:
            if last_seq >= self._seq:
                return self._seq, []
            out = [e for e in self._entries if e[0] > last_seq]
            return self._seq, out

    def all_entries(self) -> list[tuple[int, str, str, str, str]]:
        with self._lock:
            return list(self._entries)


_LOG_BUS = VerboseLogBus()


def _v_log(tab: str, level: str, msg: str):
    _LOG_BUS.emit(tab, level, msg)


class _VerboseStreamTee:
    """Tees stdout/stderr into VerboseLogBus while preserving original terminal output."""

    def __init__(self, orig_stream, level: str):
        self._orig = orig_stream
        self._level = level
        self._buf = ""

    def write(self, data: str):
        if self._orig is not None:
            try:
                self._orig.write(data)
            except Exception:
                pass
        if not data:
            return 0
        self._buf += data
        while "\n" in self._buf:
            line, self._buf = self._buf.split("\n", 1)
            if line.strip():
                _LOG_BUS.emit("sys", self._level, line)
        return len(data)

    def flush(self):
        if self._buf.strip():
            _LOG_BUS.emit("sys", self._level, self._buf.strip())
            self._buf = ""
        if self._orig is not None:
            try:
                self._orig.flush()
            except Exception:
                pass

    def isatty(self):
        return bool(self._orig and getattr(self._orig, "isatty", lambda: False)())

    def __getattr__(self, name):
        return getattr(self._orig, name)


# ---------------------------------------------------------------------------
# v5.32 Clean Runtime: Sequential 1-Track Mode + Resilient MB/CAA Art Transport
# ---------------------------------------------------------------------------
import gc as _z7_gc
import json as _z7_json
import re as _z7_re
import socket as _z7_socket
import threading as _z7_threading
import time as _z7_time
import urllib.error as _z7_uerr
import urllib.parse as _z7_uparse
import urllib.request as _z7_ureq
from concurrent.futures import Future as _SeqFuture

_ONE_AT_A_TIME_LOCK = _z7_threading.RLock()
_ONE_AT_A_TIME_ENABLED = False


def _set_one_at_a_time_mode(enabled: bool):
    global _ONE_AT_A_TIME_ENABLED
    _ONE_AT_A_TIME_ENABLED = bool(enabled)


class _SequentialInlineExecutor:
    """Drop-in Executor that runs submitted track jobs strictly 1 at a time inline."""

    def __init__(self, *args, **kwargs):
        self.max_workers = 1

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        return False

    def submit(self, fn, *args, **kwargs):
        fut = _SeqFuture()
        with _ONE_AT_A_TIME_LOCK:
            try:
                res = fn(*args, **kwargs)
            except BaseException as exc:
                fut.set_exception(exc)
            else:
                fut.set_result(res)
            finally:
                _z7_gc.collect()
        return fut

    def map(self, fn, *iterables, timeout=None, chunksize=1):
        for item_args in zip(*iterables):
            with _ONE_AT_A_TIME_LOCK:
                try:
                    yield fn(*item_args)
                finally:
                    _z7_gc.collect()

    def shutdown(self, wait=True, cancel_futures=False):
        pass


def _make_track_executor(pool_cls, *args, **kwargs):
    if _ONE_AT_A_TIME_ENABLED:
        return _SequentialInlineExecutor()
    return pool_cls(*args, **kwargs)


_Z7_CLEAN_UA = MUSICBRAINZ_USER_AGENT
_Z7_MB_LOCK = _MB_RATE_LOCK
_Z7_MB_LAST_T = 0.0


def _z7_mb_pace(min_interval: float = 1.1):
    _mb_rate_limit(min_interval)


def _z7_force_ua(req, ua: str):
    for d in (req.headers, req.unredirected_hdrs):
        for k in [k for k in d.keys() if k.lower() == "user-agent"]:
            del d[k]
    req.add_header("User-Agent", ua)


if not getattr(_z7_ureq, "_z7_clean_transport_patched", False):
    _Z7_ORIG_URLOPEN = _z7_ureq.urlopen

    def _z7_urlopen(url, data=None, timeout=_z7_socket._GLOBAL_DEFAULT_TIMEOUT, **kwargs):
        full_url = url.full_url if isinstance(url, _z7_ureq.Request) else str(url)
        host = (_z7_uparse.urlparse(full_url).hostname or "").lower()
        is_mb = host == "musicbrainz.org" or host.endswith(".musicbrainz.org")
        is_caa = host == "coverartarchive.org" or host.endswith(".coverartarchive.org")

        if not (is_mb or is_caa):
            return _Z7_ORIG_URLOPEN(url, data=data, timeout=timeout, **kwargs)

        if isinstance(url, _z7_ureq.Request):
            req = url
            if data is not None and req.data is None:
                req.data = data
        else:
            req = _z7_ureq.Request(full_url, data=data)

        _z7_force_ua(req, MUSICBRAINZ_USER_AGENT)
        max_attempts = 2 if req.data is None else 1
        last_exc = None
        last_retry_after: float | None = None

        for attempt in range(max_attempts):
            if is_mb:
                _mb_rate_limit(1.1)
            try:
                return _Z7_ORIG_URLOPEN(req, timeout=timeout, **kwargs)
            except _z7_uerr.HTTPError as exc:
                if exc.code not in (429, 500, 502, 503, 504):
                    raise
                last_exc = exc
                parsed_ra = _parse_retry_after_seconds(getattr(exc, "headers", None))
                last_retry_after = parsed_ra
                if is_mb and parsed_ra is not None and parsed_ra > 0:
                    _mb_note_retry_after(parsed_ra)
                if parsed_ra is not None and parsed_ra > 15.0:
                    break
                retry_after = parsed_ra or 0.0
            except (TimeoutError, _z7_socket.timeout, ConnectionResetError, _z7_uerr.URLError, OSError) as exc:
                last_exc = exc
                retry_after = 0.0

            if attempt < max_attempts - 1:
                delay = max(retry_after, 1.25 * (attempt + 1))
                fn_log = globals().get("_v_log")
                if callable(fn_log):
                    fn_log("all", "INFO", f"{host} busy ({last_exc}); retrying in {delay:.1f}s...")
                _z7_time.sleep(delay)

        if is_mb and isinstance(last_exc, _z7_uerr.HTTPError) and last_exc.code in (429, 503):
            wait_hint = f"{last_retry_after:.0f}s" if last_retry_after else "a few seconds"
            raise MusicBrainzRateLimitError(
                f"MusicBrainz rate limit or server overload (HTTP {last_exc.code}; retry after {wait_hint}). "
                "Proper User-Agent identification avoids the shared anonymous bucket, while MusicBrainz still "
                "enforces ~1 req/s/IP (which login does not raise); wait briefly and retry."
            ) from last_exc
        raise last_exc

    _z7_ureq.urlopen = _z7_urlopen
    _z7_ureq._z7_clean_transport_patched = True


def _fetch_online_cover_resilient(artist: str = "", album: str = "", title: str = "") -> tuple[bytes, str]:
    """Fetch high-res cover art without depending on MusicBrainz/CAA (iTunes -> Deezer)."""
    q = " ".join(p.strip() for p in (artist, album or title) if p and p.strip()).strip()
    if not q:
        return b"", ""

    for entity in ("album", "song"):
        try:
            url = f"https://itunes.apple.com/search?term={_z7_uparse.quote(q)}&entity={entity}&limit=5"
            req = _z7_ureq.Request(url, headers={"User-Agent": _Z7_CLEAN_UA})
            with _z7_ureq.urlopen(req, timeout=6.0) as resp:
                data = _z7_json.loads(resp.read().decode("utf-8", errors="ignore"))
            for item in data.get("results", []):
                art_url = item.get("artworkUrl100") or item.get("artworkUrl60") or ""
                if not art_url:
                    continue
                for sz in ("1200x1200bb", "600x600bb"):
                    hi_url = _z7_re.sub(r"\d+x\d+bb", sz, art_url)
                    try:
                        areq = _z7_ureq.Request(hi_url, headers={"User-Agent": _Z7_CLEAN_UA})
                        with _z7_ureq.urlopen(areq, timeout=8.0) as aresp:
                            img = aresp.read()
                        if len(img) > 1024:
                            return img, "iTunes"
                    except Exception:
                        continue
        except Exception:
            pass

    try:
        d_url = f"https://api.deezer.com/search/album?q={_z7_uparse.quote(q)}&limit=5"
        dreq = _z7_ureq.Request(d_url, headers={"User-Agent": _Z7_CLEAN_UA})
        with _z7_ureq.urlopen(dreq, timeout=6.0) as resp:
            ddata = _z7_json.loads(resp.read().decode("utf-8", errors="ignore"))
        for item in ddata.get("data", []):
            art_url = item.get("cover_xl") or item.get("cover_big") or ""
            if not art_url:
                continue
            try:
                areq = _z7_ureq.Request(art_url, headers={"User-Agent": _Z7_CLEAN_UA})
                with _z7_ureq.urlopen(areq, timeout=8.0) as aresp:
                    img = aresp.read()
                if len(img) > 1024:
                    return img, "Deezer"
            except Exception:
                continue
    except Exception:
        pass

    return b"", ""


# ---------------------------------------------------------------------------
# v5.33 Native Optical Tray Engine (Unlock + ioctl + SCSI SG_IO + Win32)
# ---------------------------------------------------------------------------
import ctypes as _z7_ct
import glob as _z7_glob
import os as _z7_os
import shutil as _z7_shutil
import subprocess as _z7_subp
import time as _z7_t

try:
    import fcntl as _z7_fcntl
except ImportError:
    _z7_fcntl = None

_LINUX_CDROMEJECT = 0x5309
_LINUX_CDROMCLOSETRAY = 0x5319
_LINUX_CDROM_LOCKDOOR = 0x5329
_LINUX_SG_IO = 0x2285
_SG_DXFER_NONE = -1


class _Z7SgIoHdr(_z7_ct.Structure):
    _fields_ = [
        ("interface_id", _z7_ct.c_int),
        ("dxfer_direction", _z7_ct.c_int),
        ("cmd_len", _z7_ct.c_ubyte),
        ("mx_sb_len", _z7_ct.c_ubyte),
        ("iovec_count", _z7_ct.c_ushort),
        ("dxfer_len", _z7_ct.c_uint),
        ("dxferp", _z7_ct.c_void_p),
        ("cmdp", _z7_ct.c_void_p),
        ("sbp", _z7_ct.c_void_p),
        ("timeout", _z7_ct.c_uint),
        ("flags", _z7_ct.c_uint),
        ("pack_id", _z7_ct.c_int),
        ("usr_ptr", _z7_ct.c_void_p),
        ("status", _z7_ct.c_ubyte),
        ("masked_status", _z7_ct.c_ubyte),
        ("msg_status", _z7_ct.c_ubyte),
        ("sb_len_wr", _z7_ct.c_ubyte),
        ("host_status", _z7_ct.c_ushort),
        ("driver_status", _z7_ct.c_ushort),
        ("resid", _z7_ct.c_int),
        ("duration", _z7_ct.c_uint),
        ("info", _z7_ct.c_uint),
    ]


def _normalize_optical_dev(dev: str) -> str:
    raw = str(dev or "").strip()
    if _z7_os.name == "nt":
        m = re.search(r"([A-Za-z]:)", raw)
        return m.group(1).upper() if m else "D:"
    if raw:
        tok = raw.split()[0]
        if tok.startswith("/dev/") and _z7_os.path.exists(tok):
            return tok
        m = re.search(r"(/dev/(?:sr\d+|cdrom\d*|dvd\d*|sg\d+))", raw)
        if m and _z7_os.path.exists(m.group(1)):
            return m.group(1)
    for cand in sorted(_z7_glob.glob("/dev/sr*")) + ["/dev/cdrom"]:
        if _z7_os.path.exists(cand):
            return cand
    return raw or "/dev/sr0"


def _linux_scsi_send_cdb(fd: int, cdb_bytes: bytes, timeout_ms: int = 8000) -> tuple[bool, str]:
    if _z7_fcntl is None:
        return False, "fcntl unavailable"
    cdb = (_z7_ct.c_ubyte * len(cdb_bytes))(*cdb_bytes)
    sense = (_z7_ct.c_ubyte * 32)()
    hdr = _Z7SgIoHdr()
    hdr.interface_id = ord("S")
    hdr.dxfer_direction = _SG_DXFER_NONE
    hdr.cmd_len = len(cdb_bytes)
    hdr.mx_sb_len = len(sense)
    hdr.cmdp = _z7_ct.addressof(cdb)
    hdr.sbp = _z7_ct.addressof(sense)
    hdr.timeout = timeout_ms
    try:
        _z7_fcntl.ioctl(fd, _LINUX_SG_IO, hdr)
        if hdr.status == 0 and hdr.host_status == 0 and hdr.driver_status == 0:
            return True, "OK"
        return False, f"SCSI status=0x{hdr.status:02x} host=0x{hdr.host_status:02x} drv=0x{hdr.driver_status:02x}"
    except OSError as exc:
        return False, str(exc)


def _control_tray_windows(dev: str, open_tray: bool) -> tuple[bool, str]:
    """Control the selected Windows optical drive via 64-bit typed Win32 IOCTLs, SCSI MMC, and verified MCI fallback."""
    import ctypes.wintypes as _wt

    raw = str(dev or "").strip()
    if not raw:
        detected = detect_optical_drives()
        if not detected:
            return False, "No optical drive detected"
        raw = str(detected[0] or "").strip()
    m = (
        re.match(r"^(?:\\\\[.?]\\)?([A-Za-z]):[\\/]*$", raw)
        or re.match(r"^([A-Za-z])$", raw)
        or re.match(r"^([A-Za-z]):(?:\s|$)", raw)
        or re.search(r"\(([A-Za-z]):\)", raw)
    )
    if not m:
        return False, f"Invalid Windows optical drive '{dev}'"
    drive = f"{m.group(1).upper()}:"
    action = "EJECT" if open_tray else "LOAD"

    def _invalid_handle(handle) -> bool:
        return handle in (None, 0, -1, _z7_ct.c_void_p(-1).value)

    def _fmt_win_error(prefix: str, code: int) -> str:
        if code:
            try:
                detail = _z7_ct.FormatError(int(code)).strip()
            except (OSError, ValueError, OverflowError):
                detail = ""
            if detail:
                return f"{prefix} (WinError {code}: {detail})"
            return f"{prefix} (WinError {code})"
        return f"{prefix} (WinError 0)"

    errors: list[str] = []
    k32 = _win_kernel32()
    if isinstance(k32, _z7_ct.CDLL):
        k32.CreateFileW.restype = _wt.HANDLE
        k32.CreateFileW.argtypes = [
            _wt.LPCWSTR, _wt.DWORD, _wt.DWORD, _wt.LPVOID, _wt.DWORD, _wt.DWORD, _wt.HANDLE,
        ]
        k32.DeviceIoControl.restype = _wt.BOOL
        k32.DeviceIoControl.argtypes = [
            _wt.HANDLE, _wt.DWORD, _wt.LPVOID, _wt.DWORD,
            _wt.LPVOID, _wt.DWORD, _z7_ct.POINTER(_wt.DWORD), _wt.LPVOID,
        ]
        k32.CloseHandle.restype = _wt.BOOL
        k32.CloseHandle.argtypes = [_wt.HANDLE]
        k32.GetDriveTypeW.restype = _wt.UINT
        k32.GetDriveTypeW.argtypes = [_wt.LPCWSTR]

    get_drive_type = getattr(k32, "GetDriveTypeW", None)
    if callable(get_drive_type):
        drive_type = get_drive_type(f"{drive}\\")
        if type(drive_type) is int and drive_type != 5:
            if drive_type in (0, 1):
                return False, f"Optical drive {drive} not found (Win32 drive type {drive_type})"
            return False, f"Drive {drive} is not an optical drive (Win32 drive type {drive_type})"

    vol = f"\\\\.\\{drive}"

    def _close_handle(handle, label: str, sink: list[str]) -> bool:
        try:
            _z7_ct.set_last_error(0)
            if not k32.CloseHandle(handle):
                sink.append(_fmt_win_error(f"Win32 CloseHandle ({label}) failed on {drive}", _z7_ct.get_last_error()))
                return False
            return True
        except (OSError, _z7_ct.ArgumentError) as exc:
            sink.append(f"Win32 CloseHandle ({label}) error on {drive}: {exc}")
            return False

    def _sptd_nodata(handle, cdb_bytes: bytes, timeout_s: int = 15) -> tuple[bool, int, int, bytes]:
        req = _WinScsiPassThroughDirectWithSense()
        req.sptd.Length = _z7_ct.sizeof(_WinScsiPassThroughDirect)
        req.sptd.CdbLength = len(cdb_bytes)
        req.sptd.SenseInfoLength = 32
        req.sptd.DataIn = 2  # SCSI_IOCTL_DATA_UNSPECIFIED (no data transfer)
        req.sptd.DataTransferLength = 0
        req.sptd.TimeOutValue = timeout_s
        req.sptd.DataBuffer = None
        req.sptd.SenseInfoOffset = _WinScsiPassThroughDirectWithSense.sense.offset
        for idx, b_val in enumerate(cdb_bytes):
            req.sptd.Cdb[idx] = b_val
        br_sptd = _wt.DWORD(0)
        _z7_ct.set_last_error(0)
        ok_sptd = bool(k32.DeviceIoControl(
            handle, _WIN_IOCTL_SCSI_PASS_THROUGH_DIRECT, _z7_ct.byref(req), _z7_ct.sizeof(req),
            _z7_ct.byref(req), _z7_ct.sizeof(req), _z7_ct.byref(br_sptd), None,
        ))
        return ok_sptd, _z7_ct.get_last_error(), int(req.sptd.ScsiStatus), bytes(req.sense)

    def _open_scsi_rw(prefix: str, sink: list[str] | None):
        _z7_ct.set_last_error(0)
        try:
            h_rw = _win_cd_open(drive, write_access=True)
            if not _invalid_handle(h_rw):
                return h_rw
            err_rw = _z7_ct.get_last_error()
        except OSError as exc:
            err_rw = _z7_ct.get_last_error()
            if err_rw == 32:
                _z7_ct.set_last_error(0)
                h_rw = k32.CreateFileW(
                    vol, 0x80000000 | 0x40000000, 0x00000001 | 0x00000002 | 0x00000004, None, 3, 0, None,
                )
                if not _invalid_handle(h_rw):
                    return h_rw
                err_rw = _z7_ct.get_last_error()
            if sink is not None:
                sink.append(_fmt_win_error(prefix, err_rw) if err_rw else f"{prefix}: {exc}")
            return None
        if sink is not None:
            sink.append(_fmt_win_error(prefix, err_rw))
        return None

    def _probe_drive_state() -> tuple[bool | None, bool | None, list[str]]:
        ready_state: bool | None = None
        door_open_state: bool | None = None
        probe_notes: list[str] = []
        try:
            _z7_ct.set_last_error(0)
            h_probe = k32.CreateFileW(vol, 0x80, 0x00000001 | 0x00000002 | 0x00000004, None, 3, 0, None)
            if _invalid_handle(h_probe):
                probe_notes.append(_fmt_win_error(f"CHECK_VERIFY2 open {vol} failed", _z7_ct.get_last_error()))
            else:
                try:
                    br_probe = _wt.DWORD(0)
                    _z7_ct.set_last_error(0)
                    cv_res = k32.DeviceIoControl(h_probe, 0x002D0800, None, 0, None, 0, _z7_ct.byref(br_probe), None)
                    if type(cv_res) in (int, bool):
                        if cv_res:
                            ready_state = True
                        else:
                            cv_err = _z7_ct.get_last_error()
                            if cv_err in (21, 1110, 1112):
                                ready_state = False
                            else:
                                probe_notes.append(_fmt_win_error(f"CHECK_VERIFY2 failed on {drive}", cv_err))
                    else:
                        probe_notes.append(f"CHECK_VERIFY2 returned non-boolean status on {drive}")
                finally:
                    _close_handle(h_probe, "probe", probe_notes)
        except (OSError, _z7_ct.ArgumentError) as exc:
            probe_notes.append(f"CHECK_VERIFY2 probe error on {drive}: {exc}")

        try:
            h_gesn = _open_scsi_rw(f"GESN open {vol} failed", probe_notes)
            if h_gesn is not None:
                try:
                    ok_g, data_g, sense_g = _win_sptd_exec(
                        h_gesn, bytes((0x4A, 0x01, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x08, 0x00)), 8, timeout_ms=5000,
                    )
                    if ok_g and len(data_g) >= 6 and int.from_bytes(data_g[0:2], "big") >= 4 and (data_g[2] & 0x87) == 0x04:
                        door_open_state = bool(data_g[5] & 0x01)
                    elif not ok_g:
                        sk = (sense_g[2] & 0x0F) if len(sense_g) >= 3 else 0
                        asc = sense_g[12] if len(sense_g) >= 13 else 0
                        ascq = sense_g[13] if len(sense_g) >= 14 else 0
                        probe_notes.append(f"GESN rejected on {drive} (sense {sk:02X}/{asc:02X}/{ascq:02X})")
                    else:
                        probe_notes.append(f"GESN media status unavailable on {drive}")
                finally:
                    _close_handle(h_gesn, "gesn", probe_notes)
        except (OSError, _z7_ct.ArgumentError, ValueError) as exc:
            probe_notes.append(f"GESN probe unavailable on {drive}: {exc}")

        return ready_state, door_open_state, probe_notes

    # 1. Win32 Storage / Volume IOCTLs (with firmware lock-count cycle and locked-only volume dismount retry)
    primary_open_failed = False
    try:
        _z7_ct.set_last_error(0)
        h = k32.CreateFileW(vol, 0x80000000, 0x00000001 | 0x00000002, None, 3, 0, None)
        open_err = _z7_ct.get_last_error()
        if open_tray and _invalid_handle(h) and open_err == 32:
            _z7_ct.set_last_error(0)
            h = k32.CreateFileW(vol, 0x80000000, 0x00000001 | 0x00000002 | 0x00000004, None, 3, 0, None)
            open_err = _z7_ct.get_last_error()
        if not _invalid_handle(h):
            vol_locked = False
            ioctl_done = False
            cleanup_errs: list[str] = []
            try:
                br = _wt.DWORD(0)
                unlock_buf = _z7_ct.c_ubyte(0)
                k32.DeviceIoControl(
                    h, 0x002D4804, _z7_ct.byref(unlock_buf), _z7_ct.sizeof(unlock_buf),
                    None, 0, _z7_ct.byref(br), None,
                )
                code = 0x002D4808 if open_tray else 0x002D480C
                _z7_ct.set_last_error(0)
                if k32.DeviceIoControl(h, code, None, 0, None, 0, _z7_ct.byref(br), None):
                    ioctl_done = True
                else:
                    ioctl_err = _z7_ct.get_last_error()
                    if open_tray:
                        # Cycle cdrom.sys LockCount 0 -> 1 -> 0 so hardware SCSI PAMR(Prevent=0) reaches firmware
                        lock_buf = _z7_ct.c_ubyte(1)
                        k32.DeviceIoControl(
                            h, 0x002D4804, _z7_ct.byref(lock_buf), _z7_ct.sizeof(lock_buf),
                            None, 0, _z7_ct.byref(br), None,
                        )
                        k32.DeviceIoControl(
                            h, 0x002D4804, _z7_ct.byref(unlock_buf), _z7_ct.sizeof(unlock_buf),
                            None, 0, _z7_ct.byref(br), None,
                        )
                        _z7_ct.set_last_error(0)
                        if k32.DeviceIoControl(h, 0x002D4808, None, 0, None, 0, _z7_ct.byref(br), None):
                            ioctl_done = True
                        else:
                            ioctl_err = _z7_ct.get_last_error() or ioctl_err
                            # Only dismount if FSCTL_LOCK_VOLUME succeeds first (never dismount unlocked volumes)
                            _z7_ct.set_last_error(0)
                            if k32.DeviceIoControl(h, 0x00090018, None, 0, None, 0, _z7_ct.byref(br), None):
                                vol_locked = True
                                _z7_ct.set_last_error(0)
                                if k32.DeviceIoControl(h, 0x00090020, None, 0, None, 0, _z7_ct.byref(br), None):
                                    _z7_ct.set_last_error(0)
                                    if k32.DeviceIoControl(h, 0x002D4808, None, 0, None, 0, _z7_ct.byref(br), None):
                                        ioctl_done = True
                                    else:
                                        ioctl_err = _z7_ct.get_last_error() or ioctl_err
                                else:
                                    errors.append(
                                        _fmt_win_error(f"Win32 FSCTL_DISMOUNT_VOLUME failed on {drive}", _z7_ct.get_last_error())
                                    )
                            else:
                                errors.append(
                                    _fmt_win_error(f"Win32 FSCTL_LOCK_VOLUME failed on {drive}", _z7_ct.get_last_error())
                                )
                    else:
                        _z7_ct.set_last_error(0)
                        if k32.DeviceIoControl(h, 0x002D080C, None, 0, None, 0, _z7_ct.byref(br), None):
                            ioctl_done = True
                        else:
                            ioctl_err = _z7_ct.get_last_error() or ioctl_err
                    if not ioctl_done:
                        errors.append(_fmt_win_error(f"Win32 DeviceIoControl {action} failed on {drive}", ioctl_err))
            finally:
                if vol_locked:
                    try:
                        br_unlk = _wt.DWORD(0)
                        _z7_ct.set_last_error(0)
                        if not k32.DeviceIoControl(h, 0x0009001C, None, 0, None, 0, _z7_ct.byref(br_unlk), None):
                            unlk_err = _z7_ct.get_last_error()
                            if unlk_err != 158:  # ERROR_NOT_LOCKED after dismount
                                cleanup_errs.append(
                                    _fmt_win_error(f"Win32 FSCTL_UNLOCK_VOLUME failed on {drive}", unlk_err)
                                )
                    except (OSError, _z7_ct.ArgumentError) as exc:
                        cleanup_errs.append(f"Win32 FSCTL_UNLOCK_VOLUME error on {drive}: {exc}")
                _close_handle(h, "volume", cleanup_errs)
            if cleanup_errs:
                errors.extend(cleanup_errs)
            elif ioctl_done:
                return True, f"Win32 DeviceIoControl ({action})"
        else:
            primary_open_failed = True
            errors.append(_fmt_win_error(f"Win32 CreateFileW {vol} failed", open_err))
            if not open_tray and open_err in (5, 32):
                _z7_ct.set_last_error(0)
                h_attr = k32.CreateFileW(vol, 0x80, 0x00000001 | 0x00000002 | 0x00000004, None, 3, 0, None)
                if not _invalid_handle(h_attr):
                    load2_done = False
                    attr_cleanup_errs: list[str] = []
                    try:
                        br = _wt.DWORD(0)
                        _z7_ct.set_last_error(0)
                        if k32.DeviceIoControl(h_attr, 0x002D080C, None, 0, None, 0, _z7_ct.byref(br), None):
                            load2_done = True
                        else:
                            errors.append(
                                _fmt_win_error(f"Win32 DeviceIoControl LOAD2 failed on {drive}", _z7_ct.get_last_error())
                            )
                    finally:
                        _close_handle(h_attr, "attributes", attr_cleanup_errs)
                    if attr_cleanup_errs:
                        errors.extend(attr_cleanup_errs)
                    elif load2_done:
                        return True, f"Win32 DeviceIoControl ({action})"
    except (OSError, _z7_ct.ArgumentError) as exc:
        errors.append(f"Win32 DeviceIoControl unavailable for {drive}: {exc}")

    # 2. Direct Win32 SCSI MMC Pass-Through via shared _win_cd_open + _WinScsiPassThroughDirectWithSense
    try:
        h_scsi = _open_scsi_rw(f"Win32 SCSI open {vol} failed", None if primary_open_failed else errors)
        if h_scsi is not None:
            scsi_done = False
            scsi_cleanup_errs: list[str] = []
            try:
                ok_pamr, err_pamr, st_pamr, _ = _sptd_nodata(
                    h_scsi, bytes((0x1E, 0x00, 0x00, 0x00, 0x00, 0x00)), timeout_s=5,
                )
                ssu_loej = 0x02 if open_tray else 0x03
                ok_ssu, err_ssu, st_ssu, sense_ssu = _sptd_nodata(
                    h_scsi, bytes((0x1B, 0x00, 0x00, 0x00, ssu_loej, 0x00)), timeout_s=20,
                )
                if ok_ssu and st_ssu == 0:
                    scsi_done = True
                else:
                    if not ok_pamr or st_pamr != 0:
                        errors.append(
                            _fmt_win_error(f"Win32 SCSI PAMR unlock failed on {drive}", err_pamr)
                            if not ok_pamr else f"Win32 SCSI PAMR unlock failed on {drive} (SCSI status 0x{st_pamr:02X})"
                        )
                    if not ok_ssu:
                        errors.append(_fmt_win_error(f"Win32 SCSI START_STOP_UNIT {action} failed on {drive}", err_ssu))
                    else:
                        sk = sense_ssu[2] & 0x0F
                        asc = sense_ssu[12]
                        ascq = sense_ssu[13]
                        errors.append(
                            f"Win32 SCSI START_STOP_UNIT {action} failed on {drive} "
                            f"(SCSI status 0x{st_ssu:02X}, sense {sk:02X}/{asc:02X}/{ascq:02X})"
                        )
            finally:
                _close_handle(h_scsi, "scsi", scsi_cleanup_errs)
            if scsi_cleanup_errs:
                errors.extend(scsi_cleanup_errs)
            elif scsi_done:
                return True, f"Win32 SCSI START_STOP_UNIT ({action})"
    except (OSError, _z7_ct.ArgumentError) as exc:
        if not primary_open_failed:
            errors.append(f"Win32 SCSI pass-through unavailable for {drive}: {exc}")

    # 3. Selected-drive Win32 MCI fallback (requires positive physical state verification)
    pre_ready, pre_door_open, pre_probe_notes = _probe_drive_state()
    try:
        winmm = _z7_ct.WinDLL("winmm", use_last_error=True)
        if isinstance(winmm, _z7_ct.CDLL):
            winmm.mciSendStringW.restype = _wt.DWORD
            winmm.mciSendStringW.argtypes = [_wt.LPCWSTR, _wt.LPWSTR, _wt.UINT, _wt.HANDLE]
            winmm.mciGetErrorStringW.restype = _wt.BOOL
            winmm.mciGetErrorStringW.argtypes = [_wt.DWORD, _wt.LPWSTR, _wt.UINT]

        def _fmt_mci_error(stage: str, err_code: int) -> str:
            get_err = getattr(winmm, "mciGetErrorStringW", None)
            if callable(get_err):
                err_buf = _z7_ct.create_unicode_buffer(256)
                try:
                    if get_err(err_code, err_buf, len(err_buf)):
                        msg = err_buf.value.strip()
                        if msg:
                            return f"Win32 MCI {stage} error {err_code} ({msg})"
                except (OSError, _z7_ct.ArgumentError, ValueError) as exc:
                    return f"Win32 MCI {stage} error {err_code} (mciGetErrorStringW failed: {exc})"
            return f"Win32 MCI {stage} error {err_code}"

        alias = f"zlaf_cd_{drive[0]}_{_z7_threading.get_ident()}"
        door_state = "open" if open_tray else "closed"
        rc = int(winmm.mciSendStringW(f"open {drive} type cdaudio alias {alias} shareable wait", None, 0, None)) & 0xFFFFFFFF
        if rc != 0:
            errors.append(_fmt_mci_error(f"open {drive}", rc))
        else:
            mci_set_ok = False
            mci_close_ok = False
            try:
                rc = int(winmm.mciSendStringW(f"set {alias} door {door_state} wait", None, 0, None)) & 0xFFFFFFFF
                if rc == 0:
                    mci_set_ok = True
                else:
                    errors.append(_fmt_mci_error(f"set {drive} door {door_state}", rc))
            finally:
                try:
                    close_rc = int(winmm.mciSendStringW(f"close {alias} wait", None, 0, None)) & 0xFFFFFFFF
                    if close_rc == 0:
                        mci_close_ok = True
                    else:
                        errors.append(_fmt_mci_error(f"close {drive}", close_rc))
                except (OSError, _z7_ct.ArgumentError) as exc:
                    errors.append(f"Win32 MCI close {drive} failed: {exc}")

            if mci_set_ok and mci_close_ok:
                post_ready: bool | None = None
                post_door_open: bool | None = None
                post_probe_notes: list[str] = []
                for attempt in range(6):
                    if attempt > 0:
                        _z7_t.sleep(0.25)
                    post_ready, post_door_open, post_probe_notes = _probe_drive_state()
                    if open_tray:
                        if post_door_open is True or (pre_ready is True and post_ready is False):
                            return True, f"Win32 MCI ({action})"
                    else:
                        if post_door_open is False or post_ready is True:
                            return True, f"Win32 MCI ({action})"
                    if post_door_open is None and post_ready is None:
                        break
                probe_detail = "; ".join(dict.fromkeys(pre_probe_notes + post_probe_notes))
                suffix = f" ({probe_detail})" if probe_detail else ""
                if open_tray and (post_door_open is False or (pre_ready is True and post_ready is True)):
                    errors.append(
                        f"Win32 MCI set {drive} door open reported success without ejecting media{suffix}"
                    )
                elif (not open_tray) and post_door_open is True:
                    errors.append(
                        f"Win32 MCI set {drive} door closed reported success while tray remained open{suffix}"
                    )
                else:
                    errors.append(
                        f"Win32 MCI set {drive} door {door_state} could not be verified{suffix}"
                    )
    except (OSError, _z7_ct.ArgumentError) as exc:
        errors.append(f"Win32 MCI unavailable: {exc}")

    return False, "; ".join(errors) if errors else f"Optical tray {action.lower()} failed for {drive}"


def control_optical_tray(dev: str = "", open_tray: bool = True, settle_delay: float = 0.0) -> tuple[bool, str]:
    """Unlock and open or close the optical drive tray via direct kernel/SCSI calls + CLI fallback."""
    if settle_delay > 0.0:
        _z7_t.sleep(settle_delay)

    if _z7_os.name == "nt":
        return _control_tray_windows(dev, open_tray)

    target_dev = _normalize_optical_dev(dev)
    errors: list[str] = []

    # 1. Direct Linux kernel ioctl + SCSI SG_IO (fastest, works inside Flatpak/Distrobox/Portable)
    if _z7_fcntl is not None and _z7_os.path.exists(target_dev):
        for attempt in range(2):
            fd = None
            try:
                fd = _z7_os.open(target_dev, _z7_os.O_RDONLY | _z7_os.O_NONBLOCK)
                # Unlock tray door first (CDROM_LOCKDOOR = 0 + SCSI PREVENT ALLOW MEDIUM REMOVAL = 0)
                try:
                    _z7_fcntl.ioctl(fd, _LINUX_CDROM_LOCKDOOR, 0)
                except OSError:
                    pass
                _linux_scsi_send_cdb(fd, bytes((0x1E, 0x00, 0x00, 0x00, 0x00, 0x00)), timeout_ms=3000)

                # Primary Linux CDROM ioctl
                try:
                    ioctl_cmd = _LINUX_CDROMEJECT if open_tray else _LINUX_CDROMCLOSETRAY
                    _z7_fcntl.ioctl(fd, ioctl_cmd)
                    return True, f"Linux ioctl ({'CDROMEJECT' if open_tray else 'CDROMCLOSETRAY'})"
                except OSError as exc:
                    errors.append(f"ioctl: {exc}")

                # Direct SCSI START STOP UNIT (0x1B: LoEj=1, Start=0 -> 0x02 open; LoEj=1, Start=1 -> 0x03 close)
                scsi_ok, scsi_msg = _linux_scsi_send_cdb(
                    fd,
                    bytes((0x1B, 0x00, 0x00, 0x00, 0x02 if open_tray else 0x03, 0x00)),
                    timeout_ms=10000,
                )
                if scsi_ok:
                    return True, f"SCSI SG_IO START_STOP_UNIT ({'open' if open_tray else 'close'})"
                errors.append(f"SG_IO: {scsi_msg}")
            except OSError as exc:
                errors.append(f"open({target_dev}): {exc}")
            finally:
                if fd is not None:
                    try:
                        _z7_os.close(fd)
                    except OSError:
                        pass
            if attempt == 0:
                _z7_t.sleep(0.35)

    # 2. Fallback to system/host eject CLI (handles auto-mounted discs via udisks/umount)
    cli_candidates: list[list[str]] = []
    if _z7_shutil.which("eject"):
        if open_tray:
            cli_candidates.append(["eject", "-i", "off", target_dev])
            cli_candidates.append(["eject", target_dev])
        else:
            cli_candidates.append(["eject", "-t", target_dev])
    if _z7_os.path.isfile("/run/.containerenv") and _z7_shutil.which("distrobox-host-exec"):
        if open_tray:
            cli_candidates.append(["distrobox-host-exec", "eject", target_dev])
        else:
            cli_candidates.append(["distrobox-host-exec", "eject", "-t", target_dev])

    for cmd in cli_candidates:
        try:
            r = _z7_subp.run(cmd, capture_output=True, text=True, timeout=8)
            if r.returncode == 0 and cmd[1:3] != ["-i", "off"]:
                return True, f"CLI ({' '.join(cmd[:2])})"
            if r.returncode != 0 and r.stderr:
                errors.append(f"{cmd[0]}: {r.stderr.strip()}")
        except Exception as exc:
            errors.append(f"{cmd[0]}: {exc}")

    return False, "; ".join(errors[-3:]) if errors else f"No optical drive accessible at {target_dev}"


def eject_optical_drive(dev: str = "", settle_delay: float = 0.0) -> tuple[bool, str]:
    return control_optical_tray(dev, open_tray=True, settle_delay=settle_delay)


def close_optical_tray(dev: str = "") -> tuple[bool, str]:
    return control_optical_tray(dev, open_tray=False, settle_delay=0.0)


_LINUX_CDROM_DRIVE_STATUS = 0x5326
_LINUX_CDSL_CURRENT = 0x7FFFFFFF
_CDS_NO_INFO = 0
_CDS_NO_DISC = 1
_CDS_TRAY_OPEN = 2
_CDS_DRIVE_NOT_READY = 3
_CDS_DISC_OK = 4


def get_optical_tray_state(dev: str = "") -> str:
    """Query hardware tray status: returns 'open', 'closed', or 'unknown'."""
    if _z7_os.name != "posix" or _z7_fcntl is None:
        return "unknown"
    target_dev = _normalize_optical_dev(dev)
    if not _z7_os.path.exists(target_dev):
        return "unknown"
    fd = None
    try:
        fd = _z7_os.open(target_dev, _z7_os.O_RDONLY | _z7_os.O_NONBLOCK)
        status = _z7_fcntl.ioctl(fd, _LINUX_CDROM_DRIVE_STATUS, _LINUX_CDSL_CURRENT)
        if status == _CDS_TRAY_OPEN:
            return "open"
        if status in (_CDS_DISC_OK, _CDS_DRIVE_NOT_READY):
            return "closed"
        return "unknown"
    except OSError:
        return "unknown"
    finally:
        if fd is not None:
            try:
                _z7_os.close(fd)
            except OSError:
                pass


def toggle_optical_tray(dev: str = "", last_known_open: bool = False) -> tuple[bool, bool, str]:
    """Toggle tray using hardware status when available, else flip last_known_open."""
    hw_state = get_optical_tray_state(dev)
    if hw_state == "open":
        want_open = False
    elif hw_state == "closed":
        want_open = True
    else:
        want_open = not bool(last_known_open)
    ok, detail = control_optical_tray(dev, open_tray=want_open, settle_delay=0.0)
    return ok, want_open, f"{detail} [hw={hw_state}]"



# ---------------------------------------------------------------------------
# v5.35 Direct Audio CD Playback Engine (ioctl CDROMREADAUDIO + SG_IO + cdparanoia)
# ---------------------------------------------------------------------------
import collections as _z7_col
import ctypes as _z7_cd_ct
import io as _z7_io
import os as _z7_cd_os
import shutil as _z7_cd_shutil
import struct as _z7_struct
import subprocess as _z7_cd_subp
import threading as _z7_cd_thr
import time as _z7_cd_time

try:
    import fcntl as _z7_cd_fcntl
except ImportError:
    _z7_cd_fcntl = None

_CD_SECTOR_BYTES = 2352
_CD_SECTOR_FRAMES = 588  # 2352 / 4 bytes per stereo 16-bit frame (44100 / 75)
_CD_SR = 44100
_LINUX_CDROMREADTOCHDR = 0x5305
_LINUX_CDROMREADTOCENTRY = 0x5306
_LINUX_CDROMREADAUDIO = 0x530E
_LINUX_CDROM_LBA = 0x01
_LINUX_CDROM_LEADOUT = 0xAA
_LINUX_SG_IO_CD = 0x2285
_SG_DXFER_FROM_DEV = -3


class _Z7CdromTocHdr(_z7_cd_ct.Structure):
    _fields_ = [
        ("cdth_trk0", _z7_cd_ct.c_ubyte),
        ("cdth_trk1", _z7_cd_ct.c_ubyte),
    ]


class _Z7CdromTocEntry(_z7_cd_ct.Structure):
    _fields_ = [
        ("cdte_track", _z7_cd_ct.c_ubyte),
        ("cdte_adr_ctrl", _z7_cd_ct.c_ubyte),
        ("cdte_format", _z7_cd_ct.c_ubyte),
        ("cdte_addr_lba", _z7_cd_ct.c_int),
        ("cdte_datamode", _z7_cd_ct.c_ubyte),
    ]


class _Z7CdromReadAudio(_z7_cd_ct.Structure):
    _fields_ = [
        ("addr_lba", _z7_cd_ct.c_int),
        ("addr_format", _z7_cd_ct.c_ubyte),
        ("nframes", _z7_cd_ct.c_int),
        ("buf", _z7_cd_ct.c_void_p),
    ]


class _Z7SgIoReadHdr(_z7_cd_ct.Structure):
    _fields_ = [
        ("interface_id", _z7_cd_ct.c_int),
        ("dxfer_direction", _z7_cd_ct.c_int),
        ("cmd_len", _z7_cd_ct.c_ubyte),
        ("mx_sb_len", _z7_cd_ct.c_ubyte),
        ("iovec_count", _z7_cd_ct.c_ushort),
        ("dxfer_len", _z7_cd_ct.c_uint),
        ("dxferp", _z7_cd_ct.c_void_p),
        ("cmdp", _z7_cd_ct.c_void_p),
        ("sbp", _z7_cd_ct.c_void_p),
        ("timeout", _z7_cd_ct.c_uint),
        ("flags", _z7_cd_ct.c_uint),
        ("pack_id", _z7_cd_ct.c_int),
        ("usr_ptr", _z7_cd_ct.c_void_p),
        ("status", _z7_cd_ct.c_ubyte),
        ("masked_status", _z7_cd_ct.c_ubyte),
        ("msg_status", _z7_cd_ct.c_ubyte),
        ("sb_len_wr", _z7_cd_ct.c_ubyte),
        ("host_status", _z7_cd_ct.c_ushort),
        ("driver_status", _z7_cd_ct.c_ushort),
        ("resid", _z7_cd_ct.c_int),
        ("duration", _z7_cd_ct.c_uint),
        ("info", _z7_cd_ct.c_uint),
    ]


def read_audio_cd_toc(dev: str = "") -> tuple[list[dict], int, str]:
    """Read Audio CD TOC directly via Linux CDROMREADTOCHDR/ENTRY. Returns (tracks, leadout_lba, dev)."""
    target_dev = _normalize_optical_dev(dev) if "_normalize_optical_dev" in globals() else (dev or "/dev/sr0")
    if _z7_cd_os.name == "nt":
        try:
            win_entries, win_leadout = _win_cd_read_toc(target_dev)
        except OSError as exc:
            raise RuntimeError(f"Cannot read disc in {target_dev}: {exc}") from exc
        tracks = []
        for idx, (t_num, start_lba, is_data) in enumerate(win_entries):
            end_lba = win_entries[idx + 1][1] if (idx + 1 < len(win_entries)) else win_leadout
            if is_data or end_lba <= start_lba:
                continue
            tracks.append({
                "number": t_num, "start_lba": start_lba, "end_lba": end_lba,
                "duration": (end_lba - start_lba) / 75.0, "title": f"Track {t_num:02d}", "artist": "",
            })
        if not tracks:
            raise RuntimeError("Disc contains only data tracks (no Red Book Audio CD tracks).")
        return tracks, win_leadout, target_dev
    if _z7_cd_fcntl is None:
        raise RuntimeError("Direct Audio CD TOC reading requires Linux fcntl.")
    if not _z7_cd_os.path.exists(target_dev):
        raise RuntimeError(f"Optical drive not found at {target_dev}.")

    fd = _z7_cd_os.open(target_dev, _z7_cd_os.O_RDONLY | _z7_cd_os.O_NONBLOCK)
    try:
        hdr = _Z7CdromTocHdr()
        _z7_cd_fcntl.ioctl(fd, _LINUX_CDROMREADTOCHDR, hdr)
        first_t = int(hdr.cdth_trk0)
        last_t = int(hdr.cdth_trk1)
        if first_t < 1 or last_t < first_t or last_t > 99:
            raise RuntimeError("No audio tracks detected on disc.")

        raw_entries = []
        for t_num in range(first_t, last_t + 1):
            ent = _Z7CdromTocEntry()
            ent.cdte_track = t_num
            ent.cdte_format = _LINUX_CDROM_LBA
            _z7_cd_fcntl.ioctl(fd, _LINUX_CDROMREADTOCENTRY, ent)
            ctrl = (int(ent.cdte_adr_ctrl) >> 4) & 0x0F
            is_data = bool(ctrl & 0x04)
            raw_entries.append((t_num, int(ent.cdte_addr_lba), is_data))

        lo = _Z7CdromTocEntry()
        lo.cdte_track = _LINUX_CDROM_LEADOUT
        lo.cdte_format = _LINUX_CDROM_LBA
        _z7_cd_fcntl.ioctl(fd, _LINUX_CDROMREADTOCENTRY, lo)
        leadout_lba = int(lo.cdte_addr_lba)

        tracks = []
        for idx, (t_num, start_lba, is_data) in enumerate(raw_entries):
            end_lba = raw_entries[idx + 1][1] if (idx + 1 < len(raw_entries)) else leadout_lba
            if is_data or end_lba <= start_lba:
                continue
            dur_s = (end_lba - start_lba) / 75.0
            tracks.append({
                "number": t_num,
                "start_lba": start_lba,
                "end_lba": end_lba,
                "duration": dur_s,
                "title": f"Track {t_num:02d}",
                "artist": "",
            })

        if not tracks:
            raise RuntimeError("Disc contains only data tracks (no Red Book Audio CD tracks).")
        return tracks, leadout_lba, target_dev
    finally:
        try:
            _z7_cd_os.close(fd)
        except OSError:
            pass


def _read_cd_sectors_ioctl(fd: int, start_lba: int, nframes: int, buf: bytearray) -> bool:
    c_buf = (_z7_cd_ct.c_ubyte * (nframes * _CD_SECTOR_BYTES)).from_buffer(buf)
    req = _Z7CdromReadAudio()
    req.addr_lba = int(start_lba)
    req.addr_format = _LINUX_CDROM_LBA
    req.nframes = int(nframes)
    req.buf = _z7_cd_ct.addressof(c_buf)
    _z7_cd_fcntl.ioctl(fd, _LINUX_CDROMREADAUDIO, req)
    return True


def _read_cd_sectors_sgio(fd: int, start_lba: int, nframes: int, buf: bytearray) -> bool:
    nbytes = nframes * _CD_SECTOR_BYTES
    c_buf = (_z7_cd_ct.c_ubyte * nbytes).from_buffer(buf)
    cdb_bytes = _z7_struct.pack(">BBIBBBB", 0xBE, 0x04, int(start_lba), (nframes >> 16) & 0xFF, (nframes >> 8) & 0xFF, nframes & 0xFF, 0x10) + b"\x00\x00"
    # Build exact 12-byte MMC READ CD CDB
    cdb_arr = (_z7_cd_ct.c_ubyte * 12)(
        0xBE,
        0x04,
        (start_lba >> 24) & 0xFF,
        (start_lba >> 16) & 0xFF,
        (start_lba >> 8) & 0xFF,
        start_lba & 0xFF,
        (nframes >> 16) & 0xFF,
        (nframes >> 8) & 0xFF,
        nframes & 0xFF,
        0x10,
        0x00,
        0x00,
    )
    sense = (_z7_cd_ct.c_ubyte * 32)()
    hdr = _Z7SgIoReadHdr()
    hdr.interface_id = ord("S")
    hdr.dxfer_direction = _SG_DXFER_FROM_DEV
    hdr.cmd_len = 12
    hdr.mx_sb_len = len(sense)
    hdr.dxfer_len = nbytes
    hdr.dxferp = _z7_cd_ct.addressof(c_buf)
    hdr.cmdp = _z7_cd_ct.addressof(cdb_arr)
    hdr.sbp = _z7_cd_ct.addressof(sense)
    hdr.timeout = 12000
    _z7_cd_fcntl.ioctl(fd, _LINUX_SG_IO_CD, hdr)
    return hdr.status == 0 and hdr.host_status == 0 and hdr.driver_status == 0


_Z7_V537_UNIFIED_BITPERFECT_CD = True


class DirectCDStreamEngine:
    """Bit-perfect gapless Audio CD streaming engine (raw S16_LE 44.1 kHz, dither/clip off)."""

    def __init__(self, on_status=None, on_finished=None):
        self.on_status = on_status
        self.on_finished = on_finished
        self._lock = _z7_cd_thr.Lock()
        self._wake = _z7_cd_thr.Event()
        self._stop_ev = _z7_cd_thr.Event()

        self.dev = "/dev/sr0"
        self.tracks: list[dict] = []
        self.leadout_lba = 0
        self.volume = 1.0
        self.bit_perfect = True
        self.paused = False
        self.active = False
        self.backend_name = ""
        self.output_mode_desc = "Audio output closed"
        self._stream_dtype = "int16"
        self._stream_device = None

        self._queue: _z7_col.deque = _z7_col.deque()
        self._queued_frames = 0
        self._max_queued_frames = int(_CD_SR * 4.5)
        self._chunk_sectors = 16  # 0.213s per optical read

        self._read_lba = 0
        self._played_lba = 0.0
        self._generation = 0
        self._eof_reached = False
        self._pending_chunk = None  # np.ndarray shape (N, 2) dtype=int16
        self._pending_off = 0

        self._stream = None
        self._reader_thread = None
        self._cd_fd = None
        self._cd_proc = None

    def load_disc(self, dev: str, tracks: list[dict], leadout_lba: int):
        self.stop()
        self.dev = dev
        self.tracks = list(tracks)
        self.leadout_lba = int(leadout_lba)

    def _track_for_lba(self, lba: float) -> tuple[int, dict | None]:
        if not self.tracks:
            return -1, None
        for idx, tr in enumerate(self.tracks):
            if tr["start_lba"] <= lba < tr["end_lba"]:
                return idx, tr
        if lba < self.tracks[0]["start_lba"]:
            return 0, self.tracks[0]
        return len(self.tracks) - 1, self.tracks[-1]

    def get_position(self) -> tuple[int, float, float]:
        """Return (track_idx, pos_in_track_sec, track_dur_sec)."""
        with self._lock:
            cur_lba = self._played_lba
        idx, tr = self._track_for_lba(cur_lba)
        if tr is None:
            return -1, 0.0, 0.0
        pos_s = max(0.0, min(tr["duration"], (cur_lba - tr["start_lba"]) / 75.0))
        return idx, pos_s, tr["duration"]

    def set_bit_perfect(self, enabled: bool):
        self.bit_perfect = bool(enabled)

    def _open_output_stream(self, sd_mod, output_device):
        """Open only the requested endpoint, with strict exclusive or shared conversion."""
        self.output_mode_desc = "Opening CD output..."
        if self.bit_perfect and (output_device is None or isinstance(output_device, dict) and output_device.get("index") is None):
            raise RuntimeError("Bit-perfect CD output requires an explicitly selected WASAPI device; no shared fallback was opened.")
        info = _output_device_info(sd_mod, output_device)
        index, name = info["index"], info["hw_id"]
        if self.bit_perfect and not info.get("is_wasapi"):
            raise RuntimeError("Bit-perfect CD output requires an explicitly selected WASAPI device; no shared fallback was opened.")
        kwargs = {"samplerate": _CD_SR, "channels": 2, "dtype": "int16" if self.bit_perfect else "float32",
                  "blocksize": 2048, "device": index, "callback": self._audio_callback}
        if info.get("is_wasapi"):
            if not hasattr(sd_mod, "WasapiSettings"):
                raise RuntimeError("This PortAudio build does not provide WASAPI output settings.")
            kwargs["extra_settings"] = (sd_mod.WasapiSettings(exclusive=True, auto_convert=False, explicit_sample_format=True)
                                        if self.bit_perfect else sd_mod.WasapiSettings(exclusive=False, auto_convert=True))
        if self.bit_perfect:
            kwargs.update(dither_off=True, clip_off=True)
        st = None
        try:
            st = sd_mod.OutputStream(**kwargs)
            actual_idx = _stream_output_index(st, index)
            rate = int(st.samplerate)
            if actual_idx != index or rate != _CD_SR:
                raise RuntimeError("The opened stream does not match the requested rate and device")
            st.start()
            self._stream_dtype = kwargs["dtype"]
            self._stream_device = actual_idx
            mode = "WASAPI exclusive bit-perfect" if self.bit_perfect else "Shared, OS mixer active, not bit-perfect"
            self.output_mode_desc = f"{mode}: {rate} Hz -> {name} [device {self._stream_device}]"
            return st
        except Exception as error:
            if st is not None:
                try:
                    st.close()
                except Exception as close_error:
                    _v_log("player", "WARN", f"CD output cleanup failed: {close_error}")
            self.output_mode_desc = f"Output error: {error}"
            raise RuntimeError(f"CD output failed for {name} [device {index}] ({_CD_SR} Hz): {error}. No other device was opened.") from error

    def start_track(self, track_idx: int = 0, offset_sec: float = 0.0, output_device=None):
        if not self.tracks:
            raise RuntimeError("No Audio CD tracks loaded.")
        track_idx = max(0, min(track_idx, len(self.tracks) - 1))
        tr = self.tracks[track_idx]
        target_lba = tr["start_lba"] + int(max(0.0, offset_sec) * 75.0)
        target_lba = max(tr["start_lba"], min(target_lba, tr["end_lba"] - 1))

        want_dtype = "int16" if self.bit_perfect else "float32"
        requested_index = output_device.get("index") if isinstance(output_device, dict) else output_device
        if self.active and self._stream is not None and self._stream_dtype == want_dtype and requested_index == self._stream_device:
            self.seek_lba(target_lba)
            self.paused = False
            return

        self.stop()
        self._stop_ev.clear()
        self._wake.clear()
        with self._lock:
            self._queue.clear()
            self._queued_frames = 0
            self._pending_chunk = None
            self._pending_off = 0
            self._read_lba = target_lba
            self._played_lba = float(target_lba)
            self._generation += 1
            self._eof_reached = False
            self.paused = False
            self.active = True

        self._reader_thread = _z7_cd_thr.Thread(target=self._reader_loop, name="DirectCDReader", daemon=True)
        self._reader_thread.start()

        t0 = _z7_cd_time.monotonic()
        while _z7_cd_time.monotonic() - t0 < 1.5 and not self._stop_ev.is_set():
            with self._lock:
                if self._queued_frames >= _CD_SECTOR_FRAMES * 8 or self._eof_reached:
                    break
            _z7_cd_time.sleep(0.02)

        sd_mod = globals().get("sd")
        if sd_mod is None:
            import sounddevice as sd_mod

        try:
            self._stream = self._open_output_stream(sd_mod, output_device)
        except Exception:
            self.stop()
            raise

    def seek_lba(self, target_lba: int):
        if not self.tracks:
            return
        target_lba = max(self.tracks[0]["start_lba"], min(int(target_lba), self.tracks[-1]["end_lba"] - 1))
        with self._lock:
            self._read_lba = target_lba
            self._played_lba = float(target_lba)
            self._queue.clear()
            self._queued_frames = 0
            self._pending_chunk = None
            self._pending_off = 0
            self._eof_reached = False
            self._generation += 1
        self._kill_cd_proc()
        self._wake.set()

    def seek_track_sec(self, track_idx: int, sec: float):
        if not (0 <= track_idx < len(self.tracks)):
            return
        tr = self.tracks[track_idx]
        target = tr["start_lba"] + int(max(0.0, min(sec, tr["duration"] - 0.1)) * 75.0)
        self.seek_lba(target)

    def toggle_pause(self) -> bool:
        self.paused = not self.paused
        return self.paused

    def set_volume(self, vol: float):
        self.volume = max(0.0, min(1.5, float(vol)))

    def _kill_cd_proc(self):
        proc = self._cd_proc
        self._cd_proc = None
        if proc is not None:
            try:
                proc.terminate()
                proc.wait(timeout=0.5)
            except Exception:
                try:
                    proc.kill()
                except Exception:
                    pass

    def stop(self):
        self._stop_ev.set()
        self._wake.set()
        self._kill_cd_proc()

        st = self._stream
        self._stream = None
        if st is not None:
            self._stream_device = None
            self.output_mode_desc = "Audio output closed"
            try:
                st.stop()
            except Exception:
                pass
            try:
                st.close()
            except Exception:
                pass

        rt = self._reader_thread
        self._reader_thread = None
        if rt is not None and rt.is_alive() and rt is not _z7_cd_thr.current_thread():
            rt.join(timeout=1.5)

        fd = self._cd_fd
        self._cd_fd = None
        if fd is not None:
            try:
                if _z7_cd_os.name == "nt":
                    _win_cd_close(fd)
                else:
                    _z7_cd_os.close(fd)
            except OSError:
                pass

        with self._lock:
            self._queue.clear()
            self._queued_frames = 0
            self._pending_chunk = None
            self._pending_off = 0
            self.active = False
            self.paused = False

    def _emit_status(self, msg: str):
        if callable(self.on_status):
            try:
                self.on_status(msg)
            except Exception:
                pass

    def _audio_callback(self, outdata, frames, time_info, status):
        outdata.fill(0)
        if self.paused or self._stop_ev.is_set():
            return

        written = 0
        is_int16_out = (outdata.dtype == np.int16)
        vol = 1.0 if self.bit_perfect else self.volume
        finished_now = False

        with self._lock:
            while written < frames:
                if self._pending_chunk is None:
                    if not self._queue:
                        if self._eof_reached:
                            finished_now = True
                        break
                    chunk_lba, chunk_pcm = self._queue.popleft()
                    self._pending_chunk = chunk_pcm
                    self._pending_off = 0
                    self._played_lba = float(chunk_lba)

                avail = len(self._pending_chunk) - self._pending_off
                need = frames - written
                take = min(avail, need)
                sl = self._pending_chunk[self._pending_off : self._pending_off + take]

                if is_int16_out:
                    # Pure bit-exact S16_LE memory copy — zero math, zero rounding, zero gain
                    outdata[written : written + take] = sl
                elif self.bit_perfect:
                    # Exact 16-bit integer -> IEEE-754 float32 unity transfer (24-bit mantissa)
                    outdata[written : written + take] = sl.astype(np.float32) * (1.0 / 32768.0)
                else:
                    outdata[written : written + take] = sl.astype(np.float32) * (vol / 32768.0)

                self._pending_off += take
                self._queued_frames = max(0, self._queued_frames - take)
                self._played_lba += take / float(_CD_SECTOR_FRAMES)
                written += take

                if self._pending_off >= len(self._pending_chunk):
                    self._pending_chunk = None
                    self._pending_off = 0

            need_wake = self._queued_frames < (self._max_queued_frames // 2)

        if need_wake:
            self._wake.set()

        if finished_now and callable(self.on_finished):
            _z7_cd_thr.Thread(target=self.on_finished, daemon=True).start()

    def _next_audio_lba(self, lba: int) -> int | None:
        for tr in self.tracks:
            if lba < tr["start_lba"]:
                return tr["start_lba"]
            if tr["start_lba"] <= lba < tr["end_lba"]:
                return lba
        return None

    def _end_of_contiguous_audio(self, lba: int) -> int:
        for tr in self.tracks:
            if tr["start_lba"] <= lba < tr["end_lba"]:
                return tr["end_lba"]
        return lba

    def _stream_via_cdparanoia(self, gen: int, start_lba: int):
        """Fallback real-time raw S16_LE PCM stream via cdparanoia when raw ioctls are blocked."""
        cd_bin = globals().get("CDPARANOIA_BIN") or _z7_cd_shutil.which("cdparanoia") or _z7_cd_shutil.which("cd-paranoia")
        if not cd_bin:
            self._emit_status("Direct CD read failed: no kernel ioctl access and cdparanoia not found.")
            with self._lock:
                self._eof_reached = True
            return

        idx, tr = self._track_for_lba(start_lba)
        if tr is None:
            with self._lock:
                self._eof_reached = True
            return

        rel = max(0, start_lba - tr["start_lba"])
        mm = rel // (75 * 60)
        ss = (rel // 75) % 60
        ff = rel % 75
        last_num = self.tracks[-1]["number"]
        span = f"{tr['number']}[{mm:02d}:{ss:02d}.{ff:02d}]-{last_num}"
        # Keep overlap/jitter verification enabled for bit-accurate extraction
        cmd = [cd_bin, "-q", "-d", self.dev, "-r", span, "-"]

        self.backend_name = "cdparanoia verified stream"
        proc = _z7_cd_subp.Popen(cmd, stdout=_z7_cd_subp.PIPE, stderr=_z7_cd_subp.DEVNULL)
        self._cd_proc = proc
        cur_lba = start_lba
        chunk_bytes = self._chunk_sectors * _CD_SECTOR_BYTES

        try:
            while not self._stop_ev.is_set():
                with self._lock:
                    if self._generation != gen:
                        return
                    if self._queued_frames >= self._max_queued_frames:
                        self._wake.clear()
                        wait_now = True
                    else:
                        wait_now = False
                if wait_now:
                    self._wake.wait(timeout=0.1)
                    continue

                raw = proc.stdout.read(chunk_bytes)
                if not raw:
                    with self._lock:
                        if self._generation == gen:
                            self._eof_reached = True
                    return
                usable = (len(raw) // _CD_SECTOR_BYTES) * _CD_SECTOR_BYTES
                if usable <= 0:
                    continue
                secs = usable // _CD_SECTOR_BYTES
                pcm_i16 = np.frombuffer(raw[:usable], dtype="<i2").reshape(-1, 2).copy()
                with self._lock:
                    if self._generation != gen:
                        return
                    self._queue.append((cur_lba, pcm_i16))
                    self._queued_frames += len(pcm_i16)
                    cur_lba += secs
                    self._read_lba = cur_lba
        finally:
            self._kill_cd_proc()

    def _reader_loop(self):
        fd = None
        mode = None
        buf = bytearray(self._chunk_sectors * _CD_SECTOR_BYTES)

        try:
            if _z7_cd_os.name == "nt":
                try:
                    fd = _win_cd_open(self.dev)
                    self._cd_fd = fd
                except OSError as exc:
                    self._emit_status(f"Direct CD open failed: {exc}")
                    with self._lock:
                        self._eof_reached = True
                    return
            elif _z7_cd_fcntl is not None and _z7_cd_os.path.exists(self.dev):
                try:
                    fd = _z7_cd_os.open(self.dev, _z7_cd_os.O_RDONLY | _z7_cd_os.O_NONBLOCK)
                    self._cd_fd = fd
                except OSError:
                    fd = None

            while not self._stop_ev.is_set():
                with self._lock:
                    gen = self._generation
                    lba = self._read_lba
                    q_frames = self._queued_frames

                if q_frames >= self._max_queued_frames:
                    self._wake.clear()
                    self._wake.wait(timeout=0.1)
                    continue

                next_lba = self._next_audio_lba(lba)
                if next_lba is None:
                    with self._lock:
                        if self._generation == gen:
                            self._eof_reached = True
                    self._wake.clear()
                    self._wake.wait(timeout=0.15)
                    continue

                if _z7_cd_os.name == "nt":
                    track_end = self._end_of_contiguous_audio(next_lba)
                    n_sec = min(self._chunk_sectors, max(1, track_end - next_lba))
                    try:
                        raw = _win_cd_read_raw(fd, next_lba, n_sec)
                    except OSError:
                        raw = b""
                        for s_off in range(n_sec):
                            try:
                                raw += _win_cd_read_raw(fd, next_lba + s_off, 1)
                            except OSError:
                                raw += b"\x00" * _CD_SECTOR_BYTES
                    self.backend_name = "Windows IOCTL_CDROM_RAW_READ"
                    pcm_i16 = np.frombuffer(raw, dtype="<i2").reshape(-1, 2).copy()
                    with self._lock:
                        if self._generation != gen:
                            continue
                        self._queue.append((next_lba, pcm_i16))
                        self._queued_frames += len(pcm_i16)
                        self._read_lba = next_lba + n_sec
                    continue

                if mode == "cdparanoia" or fd is None:
                    self._stream_via_cdparanoia(gen, next_lba)
                    continue

                track_end = self._end_of_contiguous_audio(next_lba)
                n_sec = min(self._chunk_sectors, max(1, track_end - next_lba))
                read_ok = False

                if mode in (None, "ioctl"):
                    try:
                        _read_cd_sectors_ioctl(fd, next_lba, n_sec, buf)
                        mode = "ioctl"
                        self.backend_name = "Linux ioctl (CDROMREADAUDIO)"
                        read_ok = True
                    except OSError:
                        if mode == "ioctl":
                            mode = None

                if not read_ok and mode in (None, "sgio"):
                    try:
                        if _read_cd_sectors_sgio(fd, next_lba, n_sec, buf):
                            mode = "sgio"
                            self.backend_name = "SCSI SG_IO (READ CD 0xBE)"
                            read_ok = True
                    except OSError:
                        pass

                if not read_ok:
                    try:
                        _z7_cd_os.close(fd)
                    except OSError:
                        pass
                    fd = None
                    self._cd_fd = None
                    mode = "cdparanoia"
                    continue

                nbytes = n_sec * _CD_SECTOR_BYTES
                # Keep untouched native int16 stereo PCM directly from the optical sector buffer
                pcm_i16 = np.frombuffer(memoryview(buf)[:nbytes], dtype="<i2").reshape(-1, 2).copy()
                with self._lock:
                    if self._generation != gen:
                        continue
                    self._queue.append((next_lba, pcm_i16))
                    self._queued_frames += len(pcm_i16)
                    self._read_lba = next_lba + n_sec
        except Exception as exc:
            self._emit_status(f"Direct CD stream error: {exc}")
            with self._lock:
                self._eof_reached = True
        finally:
            if fd is not None:
                try:
                    if _z7_cd_os.name == "nt":
                        _win_cd_close(fd)
                    else:
                        _z7_cd_os.close(fd)
                except OSError:
                    pass
                self._cd_fd = None


def _make_cdda_uri(dev: str, track_num: int) -> str:
    return f"cdda://{dev}#track={int(track_num):02d}"


def _is_cdda_uri(item) -> bool:
    s = item.get("path", "") if isinstance(item, dict) else str(item or "")
    return s.startswith("cdda://")


def _parse_cdda_uri(item) -> tuple[str, int] | None:
    s = item.get("path", "") if isinstance(item, dict) else str(item or "")
    if not s.startswith("cdda://") or "#track=" not in s:
        return None
    dev_part, trk_part = s[len("cdda://") :].split("#track=", 1)
    try:
        return dev_part, int(trk_part)
    except ValueError:
        return None



# ---------------------------------------------------------------------------
# v5.36 Auto-Load CD Watcher & Full Automatic CD Metadata / Cover Art Engine
# ---------------------------------------------------------------------------
import base64 as _z7_b64
import hashlib as _z7_hashlib
import json as _z7_cd_json
import threading as _z7_meta_thr
import urllib.parse as _z7_cd_uparse
import urllib.request as _z7_cd_ureq

_CD_META_CACHE: dict = {}
_CD_META_LOCK = _z7_meta_thr.Lock()


def _probe_optical_disc_ready(dev: str = "") -> tuple[str, tuple | None]:
    """Non-blocking check: returns ('ready', (sig, tracks, leadout, dev)) | ('open', None) | ('empty', None)."""
    target_dev = _normalize_optical_dev(dev) if "_normalize_optical_dev" in globals() else (dev or "/dev/sr0")
    if _z7_cd_fcntl is None or not _z7_cd_os.path.exists(target_dev):
        return "empty", None

    fd = None
    try:
        fd = _z7_cd_os.open(target_dev, _z7_cd_os.O_RDONLY | _z7_cd_os.O_NONBLOCK)
        st = _z7_cd_fcntl.ioctl(fd, 0x5326, 0x7FFFFFFF)  # CDROM_DRIVE_STATUS, CDSL_CURRENT
    except OSError:
        return "empty", None
    finally:
        if fd is not None:
            try:
                _z7_cd_os.close(fd)
            except OSError:
                pass

    if st == 2:  # CDS_TRAY_OPEN
        return "open", None
    if st != 4:  # Not CDS_DISC_OK (no disc or still spinning up)
        return "empty", None

    try:
        tracks, leadout_lba, real_dev = read_audio_cd_toc(target_dev)
    except Exception:
        return "empty", None

    sig = (real_dev, int(leadout_lba), tuple((int(t["number"]), int(t["start_lba"]), int(t["end_lba"])) for t in tracks))
    return "ready", (sig, tracks, int(leadout_lba), real_dev)


def _z7_v536_compute_mb_discid(tracks: list[dict], leadout_lba: int) -> tuple[str, str]:
    """Compute exact (discid, toc_query) per MusicBrainz libdiscid spec (+150 pregap offset)."""
    if not tracks:
        return "", ""
    t_nums = [int(t["number"] if "number" in t else t["track"]) for t in tracks]
    first_t = min(t_nums)
    last_t = max(t_nums)
    leadout_sec = int(leadout_lba) + 150
    by_num = {int(t["number"] if "number" in t else t["track"]): int(t["start_lba"]) + 150 for t in tracks}

    sha = _z7_hashlib.sha1()
    sha.update(f"{first_t:02X}".encode("ascii"))
    sha.update(f"{last_t:02X}".encode("ascii"))
    sha.update(f"{leadout_sec:08X}".encode("ascii"))
    for i in range(1, 100):
        sha.update(f"{by_num.get(i, 0):08X}".encode("ascii"))

    b64 = _z7_b64.b64encode(sha.digest()).decode("ascii")
    discid = b64.replace("+", ".").replace("/", "_").replace("=", "-")
    toc_str = "+".join(
        [str(first_t), str(last_t), str(leadout_sec)]
        + [str(by_num[n]) for n in sorted(by_num)]
    )
    return discid, toc_str


def _format_mb_artist_credit(ac_list) -> str:
    if not isinstance(ac_list, list):
        return ""
    out = []
    for item in ac_list:
        if isinstance(item, dict):
            name = item.get("name") or (item.get("artist") or {}).get("name") or ""
            joinp = item.get("joinphrase") or ""
            out.append(str(name) + str(joinp))
    return "".join(out).strip()


def _fetch_caa_cover_bytes(release_id: str = "", release_group_id: str = "") -> bytes:
    """Fetch front cover art from Cover Art Archive by release or release-group MBID."""
    urls = []
    if release_id:
        urls.append(f"https://coverartarchive.org/release/{release_id}/front-500")
        urls.append(f"https://coverartarchive.org/release/{release_id}/front")
    if release_group_id:
        urls.append(f"https://coverartarchive.org/release-group/{release_group_id}/front-500")

    ua = MUSICBRAINZ_USER_AGENT
    for u in urls:
        try:
            req = _z7_cd_ureq.Request(u, headers={"User-Agent": ua})
            with _z7_cd_ureq.urlopen(req, timeout=8.0) as resp:
                img = resp.read()
            if len(img) > 1024:
                return img
        except Exception:
            continue
    return b""


def _musicbrainz_cd_lookup_direct(tracks_or_discid, leadout_lba: int = 0) -> dict | None:
    """Query MusicBrainz WS/2 DiscID (+ optional TOC) with canonical User-Agent and rate-limit error propagation."""
    if isinstance(tracks_or_discid, str):
        discid = tracks_or_discid.strip()
        toc_str = ""
        tracks: list[dict] = []
    else:
        tracks = list(tracks_or_discid or [])
        discid, toc_str = _z7_v536_compute_mb_discid(tracks, leadout_lba)
    if not discid:
        return None
    ua = MUSICBRAINZ_USER_AGENT
    query_tail = f"?toc={toc_str}&inc=recordings+artist-credits+release-groups&fmt=json" if toc_str else "?inc=recordings+artist-credits+release-groups&fmt=json"
    url = f"https://musicbrainz.org/ws/2/discid/{_z7_cd_uparse.quote(discid)}{query_tail}"
    try:
        req = _z7_cd_ureq.Request(url, headers={"User-Agent": ua, "Accept": "application/json"})
        with _z7_cd_ureq.urlopen(req, timeout=10.0) as resp:
            data = _z7_cd_json.loads(resp.read().decode("utf-8", errors="ignore"))
    except MusicBrainzRateLimitError:
        raise
    except Exception:
        return None

    releases = data.get("releases") or []
    if not releases:
        return None

    best_rel = None
    best_med = None
    best_score = -1
    n_trk = len(tracks)

    for rel in releases:
        for med in rel.get("media") or []:
            m_tracks = med.get("tracks") or []
            if len(m_tracks) != n_trk:
                continue
            has_exact_disc = any(isinstance(d, dict) and d.get("id") == discid for d in (med.get("discs") or []))
            has_art = bool((rel.get("cover-art-archive") or {}).get("front"))
            score = (100 if has_exact_disc else 10) + (20 if has_art else 0) + (5 if rel.get("date") else 0)
            if score > best_score:
                best_score = score
                best_rel = rel
                best_med = med

    if best_rel is None or best_med is None:
        return None

    album = str(best_rel.get("title") or "").strip()
    artist = _format_mb_artist_credit(best_rel.get("artist-credit"))
    year = str(best_rel.get("date") or "")[:4].strip()
    rel_id = str(best_rel.get("id") or "").strip()
    rg_id = str((best_rel.get("release-group") or {}).get("id") or "").strip()

    parsed_tracks = []
    for mt in best_med.get("tracks") or []:
        rec = mt.get("recording") or {}
        t_title = str(mt.get("title") or rec.get("title") or "").strip()
        t_artist = _format_mb_artist_credit(mt.get("artist-credit") or rec.get("artist-credit")) or artist
        parsed_tracks.append({"title": t_title, "artist": t_artist})

    art_b = _fetch_caa_cover_bytes(rel_id, rg_id)
    art_src = "Cover Art Archive" if art_b else ""
    if not art_b and (artist or album):
        cov_fn = globals().get("_fetch_online_cover_resilient")
        if callable(cov_fn):
            try:
                art_b, art_src = cov_fn(artist, album)
            except Exception:
                pass

    return {
        "artist": artist,
        "album": album,
        "year": year,
        "tracks": parsed_tracks,
        "art_bytes": art_b,
        "source": f"MusicBrainz{(' + ' + art_src) if art_src else ''}",
    }


def fetch_cd_metadata_and_art_full(
    tracks: list[dict],
    leadout_lba: int,
    disc_sig=None,
    existing_artist: str = "",
    existing_album: str = "",
    existing_art: bytes = b"",
) -> dict | None:
    """Full cached cascade: MusicBrainz DiscID+TOC -> CTDB extensive -> GnuDB -> iTunes/Deezer art."""
    if disc_sig is not None:
        with _CD_META_LOCK:
            cached = _CD_META_CACHE.get(disc_sig)
        if cached and cached.get("art_bytes") and (cached.get("album") or cached.get("tracks")):
            return cached

    meta = None
    # 1. If we already have artist+album and only miss cover art, grab art directly first
    if existing_album and not existing_art and all(not t["title"].startswith("Track ") for t in tracks):
        cov_fn = globals().get("_fetch_online_cover_resilient")
        if callable(cov_fn):
            try:
                art_b, art_src = cov_fn(existing_artist, existing_album)
                if art_b:
                    meta = {
                        "artist": existing_artist,
                        "album": existing_album,
                        "year": "",
                        "tracks": [{"title": t["title"], "artist": t.get("artist") or existing_artist} for t in tracks],
                        "art_bytes": art_b,
                        "source": art_src or "Online Art",
                    }
            except Exception:
                pass

    # 2. Full DiscID / TOC metadata cascade
    if meta is None:
        ctdb_toc = ":".join(str(max(0, x)) for x in ([int(tr["start_lba"]) for tr in tracks] + [int(leadout_lba)]))
        lba_info = (int(leadout_lba) + 150, [int(tr["start_lba"]) + 150 for tr in tracks])
        ctdb_fn = globals().get("_ctdb_xml_metadata_fallback")
        gnudb_fn = globals().get("_gnudb_cddb_metadata_fallback")

        ctdb_alt_fn = globals().get("_ctdb_cd_metadata_lookup")
        gnudb_alt_fn = globals().get("_gnudb_cd_lookup")
        lookups = [
            lambda: _musicbrainz_cd_lookup_direct(tracks, leadout_lba),
            (lambda: ctdb_alt_fn(ctdb_toc)) if callable(ctdb_alt_fn) else ((lambda: ctdb_fn(ctdb_toc)) if callable(ctdb_fn) else None),
            (lambda: gnudb_alt_fn(lba_info)) if callable(gnudb_alt_fn) else ((lambda: gnudb_fn(lba_info)) if callable(gnudb_fn) else None),
        ]
        mb_rate_err: MusicBrainzRateLimitError | None = None
        for fn in lookups:
            if fn is None:
                continue
            try:
                res = fn()
                if isinstance(res, dict) and (res.get("album") or res.get("artist") or any(t.get("title") for t in (res.get("tracks") or []))):
                    meta = res
                    break
            except MusicBrainzRateLimitError as rate_exc:
                mb_rate_err = rate_exc
                continue
            except Exception:
                continue

    if meta is None:
        if mb_rate_err is not None:
            raise mb_rate_err
        return None

    # 3. Guarantee cover art via iTunes / Deezer if still missing
    if not meta.get("art_bytes"):
        a = str(meta.get("artist") or existing_artist or "").strip()
        al = str(meta.get("album") or existing_album or "").strip()
        if a or al:
            cov_fn = globals().get("_fetch_online_cover_resilient")
            if callable(cov_fn):
                try:
                    art_b, art_src = cov_fn(a, al)
                    if art_b:
                        meta["art_bytes"] = art_b
                        if art_src and art_src.lower() not in str(meta.get("source", "")).lower():
                            meta["source"] = f"{meta.get('source') or 'CD'} + {art_src}"
                except Exception:
                    pass

    if disc_sig is not None:
        with _CD_META_LOCK:
            _CD_META_CACHE[disc_sig] = meta
    return meta


CHANGELOG_DATA = (
    {
        "version": "v5.37",
        "title": "Bit-Perfect S16_LE 44.1kHz Audio CD Playback Unified Into Main File Player UI",
        "benchmark": "44.50 MB (unchanged)  |  Bit-exact int16 optical streaming + single unified Player UI",
        "changes": (
            "Upgraded DirectCDStreamEngine to keep Red Book CD audio in native 16-bit signed integer (S16_LE) at 44.1 kHz end-to-end with PortAudio dither_off=True & clip_off=True and complete software volume/EQ bypass (toggled via 'Bit-Perfect CD', ON by default).",
            "Removed the redundant Direct Audio CD Deck panel and unified CD tracks directly into the main Player tab's playlist, Play/Pause/Stop/Prev/Next transport controls, seek slider, cover art display, and metadata labels.",
            "Preserved automatic CD loading into both the main Player playlist and CD Ripper plus background MusicBrainz/CAA/CTDB/GnuDB/iTunes/Deezer metadata and cover art updates.",
        ),
    },
    {
        "version": "v5.36",
        "title": "Auto-Load Audio CD (Player + Ripper) & Automatic CD Playback Art/Metadata Cascade",
        "benchmark": "44.50 MB (unchanged)  |  Hands-free CD detection + MusicBrainz/CAA/CTDB/GnuDB/iTunes/Deezer",
        "changes": (
            "Added a non-blocking background CD watcher (CDROM_DRIVE_STATUS + TOC signature) that automatically loads inserted Audio CDs into both the Player's Direct Audio CD Deck and the CD Ripper tab on startup and disc insertion/tray close.",
            "Added a synchronized 'Auto-Load CD' toggle (ON by default) to both the Player and CD Ripper tabs, automatically pausing disc polling while ripping or playing so /dev/sr0 is never contended.",
            "Added full pure-Python MusicBrainz DiscID + fuzzy TOC lookup, Cover Art Archive (release & release-group), CTDB extensive XML, GnuDB, iTunes (1200x1200), and Deezer (1000x1000) cover art & metadata pulling automatically on CD load and playback.",
        ),
    },
    {
        "version": "v5.35",
        "title": "Direct Audio CD Playback Engine (Real-Time Optical Streaming & LBA Seeking)",
        "benchmark": "44.50 MB (unchanged)  |  <0.5s direct Audio CD startup via ioctl/SG_IO streaming",
        "changes": (
            "Added DirectCDStreamEngine with native Linux CDROMREADAUDIO (0x530E), SCSI SG_IO READ CD (0xBE), and cdparanoia -Z -r fallback streaming into a 4.5s read-ahead sounddevice ring buffer.",
            "Added a '💿 Play CD' button to the Player tab and a '▶ Play CD' button to the CD Ripper tab, opening a docked Direct Audio CD Deck with Cover Art, Track Selector, Prev/Play-Pause/Stop/Next, Eject, Volume, and sector-accurate LBA Seek Bar.",
            "Added automatic CD metadata reuse from CD Ripper plus non-blocking background CTDB/GnuDB/iTunes/Deezer metadata & artwork lookup while playback is already running.",
            "Added automatic drive-release handoff so starting file playback, CD ripping, tray eject, or app close cleanly stops CD streaming and releases /dev/sr0.",
        ),
    },
    {
        "version": "v5.34",
        "title": "Single-Button Hardware-Aware Disc Tray Open/Close Toggle",
        "benchmark": "44.50 MB (unchanged)  |  Eject button toggles Open & Close automatically",
        "changes": (
            "Added get_optical_tray_state() (Linux CDROM_DRIVE_STATUS ioctl) and toggle_optical_tray() with automatic state fallback for USB optical bridges.",
            "Unified the CD Ripper eject control into a single toggle button ('⏏ Eject' <-> '⏶ Close Tray') that opens the tray on first click and closes it when clicked again.",
            "Synced Auto-Eject on Finish with the toggle button state and added a busy lock to prevent overlapping tray commands.",
        ),
    },
    {
        "version": "v5.33",
        "title": "Native Hardware Disc Tray Engine (Unlock + ioctl + SCSI SG_IO) & Open/Close Buttons",
        "benchmark": "44.50 MB (unchanged)  |  Reliable Auto-Eject + Open Tray / Close Tray controls",
        "changes": (
            "Replaced silent CLI-only eject with control_optical_tray(): unlocks the drive door first (CDROM_LOCKDOOR=0 + SCSI PREVENT ALLOW MEDIUM REMOVAL), then issues native Linux ioctl (CDROMEJECT / CDROMCLOSETRAY) with automatic SCSI SG_IO START STOP UNIT (0x1B) and eject CLI fallbacks (plus Win32 DeviceIoControl/MCI on Windows).",
            "Fixed CD Ripper Auto-Eject on Finish with a 0.45s post-rip handle-release settle delay, device-path normalization, and real Verbose Terminal / status bar confirmation.",
            "Added non-blocking 'Open Tray' and 'Close Tray' buttons directly in the CD Ripper tab.",
        ),
    },
    {
        "version": "v5.32",
        "title": "1 Track at a Time Across All Tabs + Resilient MusicBrainz/CAA Art Transport",
        "benchmark": "44.50 MB (unchanged)  |  Strict 1-by-1 track option + HTTP 503 art/DiscID resilience",
        "changes": (
            "Added a synchronized '1 Track at a Time' toggle to the CD Ripper, Batch Album Folder, and Single Track tabs with serialized track executors and per-track PCM memory release.",
            "Added safe transport-level urllib middleware for musicbrainz.org and coverartarchive.org enforcing compliant User-Agent headers, 1.15s rate limiting, and Retry-After backoff on HTTP 503/429.",
            "Upgraded cover art fallback to iTunes (1200x1200) and Deezer (1000x1000) so missing or 503-blocked Cover Art Archive artwork still loads cleanly.",
        ),
    },
    {
        "version": "v5.31",
        "title": "MusicBrainz Contact User-Agent + 1.15s Rate Limiter & Extensive CTDB XML Fallback",
        "benchmark": "44.50 MB (unchanged)  |  Eliminates MusicBrainz 503 rate-limit blocks & enables full CTDB metadata",
        "changes": (
            "Updated urllib User-Agent to include a contact URL ('7ZLAF-Studio/5.31 ( https://github.com/7zlaf-project/7zlaf-studio )') and added a 1.15s per-host rate limiter to comply with MusicBrainz's API rules.",
            "Added '&metadata=extensive' to the CUETools Database fallback URL so artist, album, year, and track titles are returned when MusicBrainz is overloaded.",
            "Upgraded _extract_toc_variants() to extract offsets from list, integer, dict, and string TOC arguments.",
        ),
    },
    {
        "version": "v5.30",
        "title": "Full Self-Contained Compression & Codec Runtime Bundling (liblzma, FFmpeg, 7-Zip, C-SIMD)",
        "benchmark": "44.50 MB (unchanged)  |  100% offline encoding & decoding inside 7ZLAF_Studio_Portable/",
        "changes": (
            "Bundled native liblzma.so.5 (from Python's _lzma extension), libsndfile.so.1, libportaudio.so.2, libjpeg.so, and _7zlaf_fast.so directly into 7ZLAF_Studio_Portable/libs/ with RTLD_GLOBAL startup preloading.",
            "Bundled local 7zz/7z/7za (including p7zip 7z.so), jpegtran, cdparanoia, and self-contained ffmpeg/ffprobe (isolating FFmpeg codec .so files in libs/ffmpeg/ so host OpenGL/PipeWire never collide).",
            "Updated the 7ZLAF_Studio portable launcher to export PYTHONPATH and LD_LIBRARY_PATH so multi-process encoder workers inherit vendored packages and native compression libraries automatically.",
            "Added the 'bundle-check' Verbose Terminal command and automated offline compression self-test.",
        ),
    },
    {
        "version": "v5.29",
        "title": "Automatic CTDB & GnuDB CD Metadata Fallbacks When MusicBrainz Returns HTTP 503",
        "benchmark": "44.50 MB (unchanged)  |  Automatic CD tracklist & cover art recovery during MB 503 outages",
        "changes": (
            "Added _extract_toc_variants() to automatically derive the colon-separated CUETools Database TOC and CDDB frame offsets directly from the MusicBrainz DiscID lookup arguments.",
            "Added dual automatic fallbacks (CUETools Database XML + GnuDB CDDB over HTTPS + iTunes cover art lookup) whenever musicbrainz.org returns HTTP 503 Service Temporarily Unavailable.",
            "Added HTTP Retry-After header support for transient MusicBrainz 503/429 responses.",
        ),
    },
    {
        "version": "v5.28",
        "title": "Resilient MusicBrainz DiscID Lookup (User-Agent, Retries & CTDB Metadata Fallback)",
        "benchmark": "44.50 MB (unchanged)  |  Eliminates Python-urllib Errno 104 resets & read timeouts",
        "changes": (
            "Installed a descriptive 7ZLAF-Studio/5.28 urllib User-Agent header so MusicBrainz and Cover Art Archive no longer rate-limit or reset connections with Errno 104.",
            "Added automatic 3-attempt retry with exponential backoff (1.2s, 2.4s) for transient socket read timeouts, connection resets, and HTTP 429/503 responses.",
            "Added automatic CUETools Database (db.cuetools.net) XML metadata fallback to populate artist, album, year, and track titles if MusicBrainz is unreachable.",
        ),
    },
    {
        "version": "v5.27",
        "title": "CD Ripper Auto-Eject Drive on Completion",
        "benchmark": "44.50 MB (unchanged)  |  Automatic non-blocking disc eject after successful rip",
        "changes": (
            "Added an 'Auto-Eject on Finish' toggle (enabled by default) in the CD Ripper tab.",
            "Automatically ejects the optical drive on a background thread once all selected tracks finish ripping and encoding, while keeping the disc inserted if cancelled or if zero tracks succeeded.",
            "Added Verbose Terminal logging and status bar confirmation when the drive auto-ejects, plus Distrobox host-exec eject fallback for Bazzite containers.",
        ),
    },
    {
        "version": "v5.26",
        "title": "Fix Python Exception Closure NameError in CD DiscID & Background Callbacks",
        "benchmark": "44.50 MB (unchanged)  |  AST-verified exception binding across all worker callbacks",
        "changes": (
            "Fixed NameError ('cannot access free variable exc') in CD Ripper MusicBrainz DiscID lookup callbacks where Python 3 deleted the exception variable before Tkinter's root.after() lambda executed.",
            "Applied AST-wide closure binding (exc=str(exc)) to every lambda inside except blocks across CD Ripper, Online Lookup, Batch Album, and Single Track workers.",
            "Added Verbose Terminal warning logging when a DiscID lookup fails or returns no MusicBrainz match.",
        ),
    },
    {
        "version": "v5.25",
        "title": "Single-Instance Window Handoff & Unload-on-New-Folder Double-Click Behavior",
        "benchmark": "44.50 MB (unchanged)  |  1-instance IPC socket + clean folder replacement",
        "changes": (
            "Enforced single-instance execution via a per-user Unix domain socket (/tmp/7zlaf_studio_<uid>.sock) so double-clicking audio files in Dolphin forwards them to the already-open window instead of spawning duplicate players.",
            "Updated _open_cli_paths() so double-clicking a track in a different folder unloads the current playlist (and prunes orphaned RAM cache entries) before loading and playing the new folder's tracks.",
            "Added smart same-album detection: double-clicking another track in the already-loaded folder jumps straight to that track without re-decoding the album.",
            "Added automatic window deiconify, raise, focus, and Player-tab switch when external files arrive.",
        ),
    },
    {
        "version": "v5.24",
        "title": "Auto-Load Sibling Album Tracks When Double-Clicking Any Audio File",
        "benchmark": "44.50 MB (unchanged)  |  Natural-sorted folder queuing on file open",
        "changes": (
            "Added resolve_cli_audio_queue() so double-clicking any single audio file in Dolphin/file manager automatically scans its parent folder (in natural track order), queues all supported audio tracks, and starts playback on the exact clicked track.",
            "Added support for both plain filesystem paths and file:// URIs passed by desktop launchers.",
            "Added a 'Folder Queue' toggle in the Playlist Queue bar so automatic sibling-folder loading can be toggled anytime.",
        ),
    },
    {
        "version": "v5.23",
        "title": "Native Bazzite/KDE Folder Picker & Recursive Symlink-Safe Folder Loading",
        "benchmark": "44.50 MB (unchanged)  |  Native Dolphin folder picker + full subfolder scanning",
        "changes": (
            "Added choose_directory_native() using Bazzite's native KDE Plasma kdialog (or zenity, with Distrobox host-exec and Tk fallback) so all folders, symlinks, and special-character album names display properly.",
            "Upgraded Player 'Add Folder' to open directly in Bazzite's Music folder and recursively scan all album subfolders (followlinks=True with circular-symlink protection).",
            "Upgraded Batch Album and CD Ripper folder pickers to use the native dialog and enabled symlink following in Batch Album scans.",
        ),
    },
    {
        "version": "v5.22",
        "title": "Fix Playlist Clear Breaking Subsequent Album Loads",
        "benchmark": "44.50 MB (unchanged)  |  Clean queue clear & self-healing foreground loader",
        "changes": (
            "Fixed a v5.21 patch regression where pressing Clear in the Playlist Queue triggered _fg_closed=True and terminated the foreground audio loader thread.",
            "Moved _fg_closed shutdown strictly into _on_close() and added automatic thread respawn + outer exception recovery to _fg_loader_loop().",
            "Upgraded _clear_playlist() to cancel pending debounces, advance load_gen, and cleanly reset Hero Banner metadata, artwork, and compression metrics.",
            "Skipped redundant pre-load background prefetch when adding an album to an empty playlist so Track 1 starts immediately at full speed.",
        ),
    },
    {
        "version": "v5.21",
        "title": "Overload-Proof Rapid Track Skipping & Live Audio/Artwork Compression Metrics",
        "benchmark": "44.50 MB (unchanged)  |  Zero thread pile-up on rapid skips + live size metrics",
        "changes": (
            "Replaced per-click foreground decode thread spawning with a single-slot persistent loader thread and adaptive rapid-skip debounce (0ms single cached click, 135ms rapid-mash settle) so spamming Next can never overwhelm loading.",
            "Upgraded cancellable LZMA2 decompression to 32 KB input / 256 KB output slices (<0.5ms abort) and added cancellable FFmpeg subprocess decoding.",
            "Added O(1) two-row playlist selection updates, cached file keys, and same-album cover-art SHA-256 short-circuiting to eliminate redundant GPU blur/Jewel Case rebuilds when skipping tracks.",
            "Added live Uncompressed vs Compressed size metrics for both Audio (PCM vs compressed) and Artwork (raw bitmap / source vs stored compressed bytes & codec) directly in the Hero Banner and Verbose Terminal.",
        ),
    },
    {
        "version": "v5.20",
        "title": "Tear-Free Unified Aero Compositor & Native Display Refresh-Rate Sync",
        "benchmark": "44.50 MB (unchanged)  |  Seamless lockstep reflections at 60-240 Hz",
        "changes": (
            "Eliminated Aero glass tearing during window dragging by coalescing all <Configure> events into a single atomic frame compositor that renders Backdrop, Hero Glass, and Visualizer together from one shared window-position snapshot.",
            "Switched widget uv_rect mapping to parent-relative coordinates (winfo_x/winfo_y), preventing XWayland/X11 Coordinate jitter seams between panels.",
            "Added automatic multi-monitor display refresh-rate detection (kscreen-doctor / xrandr / wlr-randr) with drift-compensated frame pacing and an Hz selector (Auto, 60-240 Hz) on the Aero toolbar.",
            "Converted 48-band spectrum bar smoothing and peak gravity to dt-independent physics and added zero-copy RGBA->RGBX blitting for fluid high-refresh-rate performance.",
        ),
    },
    {
        "version": "v5.19",
        "title": "Bit-Exact Lossless JPEG Recompression (7ZART-JPEG) & In-Place Art Recompressor",
        "benchmark": "44.50 MB audio (unchanged)  |  10-22% lossless compression on Baseline & Progressive JPEGs",
        "changes": (
            "Added 7ZART v3 (7ZART-JPEG): pure-Python bit-exact lossless JPEG recompressor unpacking Baseline (SOF0) and Progressive (SOF2) Huffman DCT bitstreams into per-component DC/AC symbol + sign-normalized magnitude streams compressed with LZMA2 Extreme.",
            "Enforced a strict byte-for-byte round-trip proof gate before storing 7ZART-JPEG (zero external tools required; works offline inside 7ZLAF_Studio_Portable).",
            "Upgraded lossless JPEG metadata stripping to remove EXIF/XMP/IPTC/COM, non-ICC APP2 thumbnails (MPF), and post-EOI padding while preserving JFIF, ICC_PROFILE, and Adobe markers.",
            "Added SHA-256 artwork race caching for fast album conversion and a 'recompress-art' Verbose Terminal command to shrink already-embedded Raw covers inside existing .7ZLAF v5 files without re-encoding audio.",
        ),
    },
    {
        "version": "v5.18",
        "title": "Fix Stale Metadata/Art Between Rips & Converts + Bazzite XDG Music Default Folder",
        "benchmark": "44.50 MB (unchanged)  |  Clean state reset across CD, Batch & Single tabs",
        "changes": (
            "Fixed Batch Album, Single Track, and CD Ripper tabs retaining the previous track/album's metadata, cover art, and output folder on subsequent conversions or rips.",
            "Added automatic form state reset on new folder/track/disc selection, disc eject, and after completed rips or conversions (while keeping summary logs and stats visible).",
            "Added get_user_music_dir() resolving Bazzite's XDG Music directory (xdg-user-dir MUSIC / ~/.config/user-dirs.dirs -> ~/Music) as the default output location for CD Ripper, Batch Album, and Single Track saves.",
            "Auto-organizes CD rips and Batch Album conversions into clean album subfolders inside Bazzite's Music folder.",
        ),
    },
    {
        "version": "v5.17",
        "title": "Album Art Rendering Fix (Spec-Safe RGBA8 GPU FBOs & ImageTk-Free Fallback)",
        "benchmark": "44.50 MB (unchanged)  |  Reliable GPU Aero & Jewel Case cover art rendering",
        "changes": (
            "Switched all OpenGL album art textures and 4-pass blur framebuffers from GL_RGB8 to spec-guaranteed RGBA8 (components=4, alignment=1) so Radeon/Mesa EGL FBOs never silently reject cover art.",
            "Decoupled PIL.Image from PIL.ImageTk with a native Tk PNG/PPM fallback (and FFmpeg image decode fallback) so cover art renders cleanly even if python3-pillow-tk is missing.",
            "Upgraded FFmpeg embedded art extraction (stream-copy + PNG fallback) and folder cover art discovery (matches any cover image in the album folder).",
            "Added live [GPU] album art upload diagnostics in the Verbose Terminal.",
        ),
    },
    {
        "version": "v5.16",
        "title": "Per-Tab Verbose Terminal Docks with Terminal Icon Hide/Show Toggle",
        "benchmark": "44.50 MB (unchanged)  |  Live color-coded verbose console in every tab",
        "changes": (
            "Added a collapsible Verbose Terminal dock to every tab (Player, CD Ripper, Batch Album, Single Track, and Changelog) with a custom '>_ ' terminal icon Hide/Show toggle button (and F12 shortcut).",
            "Collapsing a terminal folds it into a slim 26px bar showing the terminal icon toggle plus a live 1-line preview of the latest log message.",
            "Added thread-safe VerboseLogBus teeing stdout/stderr alongside live Audio/Exclusive, C-SIMD/Cache, Aero GPU, CD/C2/CTDB, Batch, Encoder, and Online Lookup telemetry.",
            "Added All-Tabs filter, Tall/Compact height toggle, Clear/Copy buttons, and built-in diagnostic commands (help, status, cache, audio, gpu, drives).",
        ),
    },
    {
        "version": "v5.15",
        "title": "Self-Contained Portable App Bundle (All Dependencies Inside App, Zero Downloads)",
        "benchmark": "44.50 MB (unchanged)  |  Offline vendored libs, C-SIMD & audio runtimes",
        "changes": (
            "Added self-contained startup bootstrap loading bundled Python wheels (vendor/), native audio/C-SIMD libraries (libs/), and CLI tools (bin/) before checking external system paths.",
            "Bundled numpy, sounddevice, cffi, Pillow, moderngl, glcontext, mutagen, soundfile, _7zlaf_fast.so, libportaudio, and libsndfile directly from the local environment into 7ZLAF_Studio_Portable/ with zero external downloads.",
            "Hooked ctypes.util.find_library and preloaded bundled audio runtimes while keeping host Mesa OpenGL and PipeWire native for Bazzite stability.",
            "Added full PyInstaller _MEIPASS / APPDIR resolution and an optional --freeze mode for single-binary builds.",
        ),
    },
    {
        "version": "v5.14",
        "title": "AeroThemePlasma-Grade Windows 7 Aero Glass, Parallax Reflections & Glossy 9-Slice Controls",
        "benchmark": "44.50 MB (unchanged)  |  Seamless GPU AeroGlassBlur Hero + glossy Win7 chrome",
        "changes": (
            "Upgraded GLSL shader to authentic Windows 7 DWM / AeroThemePlasma AeroGlassBlur colorization + afterglow math with 4-pass wide-radius GPU blur and 8 Win7 color presets + Color Intensity slider.",
            "Added real screen-space parallax reflection streaks tied to window position so Aero glass glare glides naturally as you drag the window.",
            "Replaced the solid opaque Now Playing panel with a seamless GPU Frosted Glass Hero Stage displaying full-bleed album art, a glossy Aero Jewel Case frame, white-haloed Aero text, and an interactive Win7 Aqua Seek Bar.",
            "Generated authentic 9-slice Windows 7 Aero glossy split-gradient textures (normal, SMOD-style cyan hover glow, pressed, and sapphire accent) for all ttk buttons and tabs across the entire studio.",
        ),
    },
    {
        "version": "v5.13",
        "title": "Windows 7 Aero Glass UI & GPU-Accelerated Full Album Art Backdrop (OpenGL 3.3)",
        "benchmark": "44.50 MB (unchanged)  |  Hardware GLSL multi-pass frosted glass & spectrum",
        "changes": (
            "Added GPU-accelerated OpenGL 3.3 Core GLSL shader engine (ModernGL / Mesa EGL) rendering full-bleed album art behind the player with multi-pass frosted Gaussian blur, Windows 7 diagonal glass streaks, glossy top dome reflections, and audio-reactive shimmer.",
            "Upgraded the 48-band logarithmic Spectrum Visualizer to render directly inside the GPU fragment shader with Aero glass bars, glossy highlights, mirrored floor reflection, and glowing ribbon curve mode.",
            "Added top Aero Glass toolbar with instant live toggles for Win7 Aero Theme vs Dark Studio, Full Album Art BG, Aero Glass FX, Blur intensity slider, Window Glass translucency, Full-Art Stage mode, and live GPU renderer readout.",
            "Includes automatic Pillow/NumPy CPU fallback if moderngl is not installed yet.",
        ),
    },
    {
        "version": "v5.12",
        "title": "Bit-Perfect Exclusive Hardware Audio Mode (ALSA hw:X,Y, PipeWire Clock-Lock & WASAPI)",
        "benchmark": "44.50 MB (unchanged)  |  Untouched integer PCM direct to DAC",
        "changes": (
            "Added Exclusive (Bit-Perfect) mode and Output Device selector in the Music Player with live hardware signal-path badge.",
            "Streams untouched raw integer PCM via PortAudio RawOutputStream, completely bypassing the 10-band EQ, software volume scaling, and fade-in while keeping the real-time visualizer active.",
            "Added direct Linux ALSA hardware exclusive takeover (hw:X,Y) with automatic PipeWire sink suspend/restore via pactl, plus automatic PipeWire clock-rate locking (pw-metadata) on System Default.",
            "Added lossless zero-padded integer container packing (16/24-bit -> S32_LE) for USB DACs and HDMI outputs, plus Windows WASAPI Exclusive support.",
        ),
    },
    {
        "version": "v5.11",
        "title": "Dynamic Album-Sized RAM Cache, Full-Album Pre-Caching & Zero-Copy Audio Playback",
        "benchmark": "44.50 MB (unchanged)  |  0.00s random jumps across full albums & <5ms cancel",
        "changes": (
            "Added dynamic RAM cache sizing based on actual album/playlist PCM footprint and live available system RAM (/proc/meminfo, safely capped at 45% of MemAvailable).",
            "Upgraded background pre-caching from 3 tracks to outward full-album pre-caching (+1, +2, +3, -1, +4...) with 2 background workers and in-flight join so skipping Track 1->4 is instant.",
            "Added 256 KB chunked cancellable LZMA2 decompression so stale background decodes yield in <5ms instead of stalling foreground track skips.",
            "Switched AudioEngine to zero-copy raw PCM slice streaming (eliminates 120 MB float32 allocation spikes on track changes) and added live RAM cache counter in the playlist bar.",
        ),
    },
    {
        "version": "v5.10",
        "title": "GIL-Free Blocking Audio Writer, SIMD Fused C Decoder & Unlimited-Playlist Caching",
        "benchmark": "44.50 MB (unchanged)  |  Eliminates playback pauses & multi-skip slowdowns",
        "changes": (
            "Replaced real-time Python PortAudio callback with a GIL-free blocking writer thread and 250ms PipeWire C ring buffer so UI/visualizer/GC/prefetch can never pause audio.",
            "Upgraded _7zlaf_fast.so with fused Crumb/Nibble/Byte Rice + LEB128 + ZigZag unpacking (saving ~540 MB of temp RAM per decode), forward-stride AVX2/AVX-512 LPC, padded branchless Cross-Stereo, and SIMD int16 LMS.",
            "Added <1ms atomic C decode cancellation and 90ms rapid-skip debounce so skipping multiple tracks never piles up background threads.",
            "Upgraded RAM cache to a 1.5 GB budget (~24 full lossless tracks) with bidirectional sliding-window prefetch (Next+1, Next+2, Prev-1) for 0.00s skips at any playlist size.",
        ),
    },
    {
        "version": "v5.9",
        "title": "Glitch-Free Playback Startup, High-Headroom Audio Buffering & Deferred Prefetch",
        "benchmark": "44.50 MB (unchanged)  |  Eliminates first-few-seconds startup crunchiness on PipeWire",
        "changes": (
            "Increased PortAudio/PipeWire stream buffer (blocksize=2048, latency=160ms) and reused active audio streams between matching tracks to prevent startup XRUNs.",
            "Added clean 160ms silent pre-roll + 10ms fade-in on stream startup and moved UI/album-art drawing and garbage collection ahead of audio start.",
            "Deferred background next-track prefetch by 3.5 seconds and capped background C decode to 2 threads so live playback never stutters.",
            "Verified full C decoder (LMS + LPC + Cross-Stereo + Mid-Side) bit-for-bit against the pure-Python reference.",
        ),
    },
    {
        "version": "v5.8",
        "title": "Native C + pthreads Fast-Load Accelerator & Instant Playlist Prefetch",
        "benchmark": "44.50 MB (unchanged compression)  |  ~20-40x faster .7ZLAF v5 load times",
        "changes": (
            "Added zero-dependency compiled C + pthreads decoder (_7zlaf_fast.so) fusing LEB128 escapes, bit-packed Rice unpacking, 2-stage LMS, Order-64 LPC + 25-tap cross-channel stereo, and direct PCM output.",
            "Eliminated redundant int64 allocations in pcm_to_float32 for faster audio-stream startup.",
            "Added background next-track pre-decoding and a 3-track LRU RAM cache for instant 0 ms playlist switching.",
            "Maintains 100% bit-exact backwards compatibility with all existing .7ZLAF v1-v5 files with zero compression tradeoff.",
        ),
    },
    {
        "version": "v5.7",
        "title": "Hardware C2 Error Pointers (SG_IO) & CUETools Database (CTDB) Verification / RS Repair",
        "benchmark": "SCSI READ CD (0xBE) C2 pointers + GF(2^16) CTDB Reed-Solomon verification & repair",
        "changes": (
            "Added direct Linux SG_IO SCSI READ CD (0xBE) hardware C2 error pointer extraction with Mode Sense 0x2A + live drive probing (294B & 296B C2 layouts).",
            "Added per-byte C2-clean sector stitching across cache-defeated re-reads and exact tracking of unresolved C2 erasure coordinates.",
            "Added CUETools Database (db.cuetools.net) lookup, fast GF(2) crc32_combine drive-offset detection (-1200..+1200 samples), and per-track/whole-disc verification.",
            "Added GF(2^16) (0x1100B) Reed-Solomon repair engine combining C2 erasure coordinates + Berlekamp-Massey/Chien search with a strict CRC32 proof gate before modifying audio.",
        ),
    },
    {
        "version": "v5.6",
        "title": "Hardware Error-Correcting CD Ripper & Lossless Artwork Compression (7ZART)",
        "benchmark": "Multi-pass cache-defeating CD recovery + transparent lossless cover art compression",
        "changes": (
            "Upgraded CD Ripper with 3 error-correction tiers: Burst, Secure (2-pass + drive cache-defeat), and Paranoid (3-pass + sample-level jitter overlap alignment + 16x single-sector retries).",
            "Added per-sample majority/median consensus voting for scratched sectors, smooth linear interpolation concealment for hard physical gouges, Paranoid cdparanoia telemetry/verify, and rip_log.txt generation.",
            "Added transparent lossless artwork compression inside .7ZLAF v5 racing Lossless JPEG optimization/metadata stripping, Lossless WebP, Optimized PNG-9, LZMA2-wrapped raw (7ZART v1), and 7-Zip LZMA2 Extreme SubtractGreen 2D-filtered pixel planes (7ZART v2).",
            "Player automatically decompresses compressed embedded artwork for instant display and clean Save Art export (with Pillow-free pure-Python PNG fallback).",
        ),
    },
    {
        "version": "v5.5",
        "title": "Optical Disc Drive Support & Direct Audio CD -> .7ZLAF v5 Ripper",
        "benchmark": "Full 44.1 kHz / 16-bit bit-exact Audio CD ripping to .7ZLAF v5",
        "changes": (
            "Added CD Ripper tab with automatic Linux optical drive detection (/dev/sr0, /dev/cdrom), TOC scanning, and Eject support.",
            "Added automatic MusicBrainz DiscID calculation and exact-release lookup for album tags, tracklists, and Cover Art Archive artwork.",
            "Built multi-backend ripping: auto-uses cdparanoia/icedax when installed, plus a zero-dependency Native Linux Kernel CDDA (CDROMREADAUDIO) ripper with 2-pass sector verification.",
            "Handles multi-session Enhanced CDs (skips trailing data tracks), per-track title editing, selective track ripping, and auto-loading ripped albums into the player.",
        ),
    },
    {
        "version": "v5.4",
        "title": "Real-Time 10-Band Linear-Phase Graphic Equalizer & CLI File Opening",
        "benchmark": "44.50 MB audio (zero-overhead EQ bypass when flat)",
        "changes": (
            "Added collapsible 10-Band Graphic Equalizer (31 Hz - 16 kHz) + Preamp right under the Spectrum Visualizer.",
            "Implemented click-free pure-NumPy linear-phase overlap-save FIR filtering with 9 built-in EQ presets.",
            "Routed post-EQ live speaker audio into the 48-band Spectrum Visualizer so EQ boosts/cuts appear in real time.",
            "Added command-line file arguments (sys.argv) so double-clicking .7ZLAF files via a desktop shortcut opens and plays immediately.",
        ),
    },
    {
        "version": "v5.3",
        "title": "In-App Changelog & Benchmark History Tab",
        "benchmark": "44.50 MB (-24.72% vs 59.11 MB WAV  |  0.40 MB smaller than FLAC)",
        "changes": (
            "Added this dedicated Changelog tab documenting every .7ZLAF format and player milestone.",
            "Added version filter dropdown, live keyword search, and one-click Copy Changelog button.",
            "Included compression progression banner tracking WAV vs FLAC vs .7ZLAF v1-v5.",
        ),
    },
    {
        "version": "v5.2",
        "title": "Batch Album Folder Converter & Real-Time Frequency Visualizer",
        "benchmark": "44.50 MB audio (same v5 codec engine)",
        "changes": (
            "Added Batch Album Folder tab to convert entire albums or nested artist folders into .7ZLAF v5 at once.",
            "Added shared album art/tag overrides, online album lookup, skip-existing resume, cancel support, and album-wide totals.",
            "Added real-time 20 Hz - 22 kHz logarithmic FFT Spectrum Visualizer (48 bands) inside the Music Player.",
            "Added falling peak-hold caps and 3 visualizer display modes: Bars + Peaks, Filled Curve, and Off.",
        ),
    },
    {
        "version": "v5.1",
        "title": "Universal Format Playback & Online Metadata / Cover Art Lookup",
        "benchmark": "44.50 MB audio (plays & encodes all major formats)",
        "changes": (
            "Expanded player & encoder to decode WAV, FLAC, MP3, M4A, AAC, OGG, Opus, AIFF, WV, APE, and WMA via FFmpeg / SoundFile.",
            "Added Online Album Art & Metadata Lookup dialog powered by iTunes Search API (up to 1200x1200 covers) and MusicBrainz + Cover Art Archive.",
            "Added direct tag/art persistence for .7ZLAF v5 (zero re-encode) and MP3/FLAC/M4A/OGG/Opus via Mutagen.",
        ),
    },
    {
        "version": "v5.0",
        "title": "Order-64 Covariance LPC, 25-Tap Cross-Stereo, 2-Stage LMS & Full Music Player",
        "benchmark": "44.50 MB (-24.72% vs WAV  |  400 KB smaller than 44.90 MB FLAC)",
        "changes": (
            "Upgraded .7ZLAF container to v5 with Order-64 regularized Covariance LPC and up to 16,384-sample variable blocks.",
            "Widened joint stereo cross-channel prediction from 13 to 25 taps (t-12 .. t+12).",
            "Added 7-mode single & 2-stage cascaded adaptive integer LMS post-filters (16+64 taps).",
            "Separated residual streams per channel and added 2-bit Crumb-Rice (lc=2) to the parallel LZMA2 Extreme race.",
            "Overhauled GUI to dark-themed Music Player with embedded & folder album art, UTF-8 tags, playlists, gapless Track/All looping, shuffle, mute, and keyboard shortcuts.",
        ),
    },
    {
        "version": "v4.0",
        "title": "Exact Covariance LPC, 13-Tap Cross-Stereo & Sign-LMS (First to Beat FLAC)",
        "benchmark": "44.58 MB (-24.58% vs WAV  |  320 KB smaller than 44.90 MB FLAC)",
        "changes": (
            "Replaced windowed autocorrelation with exact unwindowed least-squares Covariance (Cholesky) LPC up to Order 32.",
            "Added joint 13-tap cross-channel stereo prediction (L->R, R->L, M->S) to cancel panning and phase shifts.",
            "Added vectorized 16-tap cascaded adaptive Sign-LMS post-filter enabled per channel-block.",
            "Added Nibble-Packed Rice (lc=4) vs Byte-Planes parallel LZMA2 Extreme race.",
        ),
    },
    {
        "version": "v3.0",
        "title": "Variable Block Sizes & Adaptive Rice Splitting",
        "benchmark": "45.18 MB (-23.57% vs WAV)",
        "changes": (
            "Added recursive variable block splitting (8192 -> 4096 -> 2048 -> 1024) for transients vs sustained notes.",
            "Added 6-mode adaptive scaled stereo decorrelation and 5-window LPC with MDL screening.",
            "Separated LPC warm-up samples from residuals and introduced adaptive Rice quotient/remainder splitting.",
        ),
    },
    {
        "version": "v2.0",
        "title": "Multi-Core High-Order LPC & Byte-Plane LZMA2 Extreme",
        "benchmark": "45.08 MB (-23.74% vs WAV  |  8.74 MB smaller than v1)",
        "changes": (
            "Added 4-mode per-block stereo decorrelation (L/R, M/S, L/S, S/R) with exact integer lifting.",
            "Added multi-window Levinson-Durbin fixed-point LPC up to Order 32 parallelized across all CPU threads (Ryzen AI Max+ 395).",
            "Replaced raw Delta filter with ZigZag + Byte-Plane splitting into parallel LZMA2 Extreme (nice_len=273, depth=1000).",
        ),
    },
    {
        "version": "v1.5",
        "title": "Real 7-Zip CLI Max Engine & Bazzite AppImage Packaging",
        "benchmark": "True .7z archive container (playable & extractable in 7-Zip)",
        "changes": (
            "Added direct 7-Zip CLI driver racing Delta+LZMA, Delta+LZMA2, Raw LZMA, Delta+PPMd, and Ultra (-mx=9) with fb=273 and mc=1000.",
            "Created Podman and Distrobox build scripts for packaging a standalone Bazzite Linux .AppImage with bundled 7zz and miniaudio.",
        ),
    },
    {
        "version": "v1.0",
        "title": "Initial .7ZLAF Proof-of-Concept Format & Player",
        "benchmark": "53.82 MB (-8.95% vs 59.11 MB WAV)",
        "changes": (
            "Designed the 23-byte binary .7ZLAF v1 header wrapping Python LZMA2/XZ with 7-Zip's Delta filter.",
            "Built desktop Tkinter WAV-to-.7ZLAF encoder with automatic SHA-256 bit-for-bit lossless verification.",
            "Built real-time PCM audio player with Play/Pause, Stop, Seek, Volume, and lossless WAV export.",
        ),
    },
)
