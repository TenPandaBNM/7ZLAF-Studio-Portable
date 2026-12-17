"""One-shot generator for the frozen legacy_v0 golden corpus (<150 KB).

Run from a tree that still has a built ``7zlaf_core`` shared library::

    python tests/parity/fixtures/legacy_v0/generate_corpus.py

The committed ``*.7zlaf`` + ``manifest.json`` are the source of truth for
``tests.parity.test_native_c_major``; re-run only when intentionally refreshing
the corpus.
"""

from __future__ import annotations

import hashlib
import json
import math
import os
from pathlib import Path
import struct
import sys
import tempfile
import wave


FIXTURE_DIR = Path(__file__).resolve().parent
REPO_ROOT = FIXTURE_DIR.parents[3]
PARITY_DIR = REPO_ROOT / "tests" / "parity"
if str(PARITY_DIR) not in sys.path:
    sys.path.insert(0, str(PARITY_DIR))

from native_core import native_decode_7zlaf, native_encode_wav_to_7zlaf  # noqa: E402


def _make_wav(path: Path, *, frames: int, channels: int, sampwidth: int, rate: int) -> bytes:
    buf = bytearray()
    for t in range(frames):
        sec = t / rate
        amp = 0.30 if t < frames // 2 else 0.80
        sig_l = amp * (
            0.65 * math.sin(2.0 * math.pi * 440.0 * sec)
            + 0.20 * math.sin(2.0 * math.pi * 1108.73 * sec)
        )
        sig_r = amp * (
            0.60 * math.sin(2.0 * math.pi * 440.0 * sec)
            + 0.15 * math.cos(2.0 * math.pi * 659.25 * sec)
        )
        for c in range(channels):
            s = sig_l if (c == 0 or channels == 1) else sig_r
            if sampwidth == 2:
                v = max(-32768, min(32767, int(round(s * 28000.0))))
                buf.extend(struct.pack("<h", v))
            else:
                v = max(-8388608, min(8388607, int(round(s * 7000000.0))))
                if v < 0:
                    v += 1 << 24
                buf.extend((v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF))
    pcm = bytes(buf)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(sampwidth)
        wf.setframerate(rate)
        wf.writeframes(pcm)
    return pcm


def main() -> int:
    art_path = FIXTURE_DIR / "_cover.png"
    art = art_path.read_bytes() if art_path.is_file() else b""
    cases = [
        (
            "c_major_16_44100_stereo_potato",
            8000,
            2,
            2,
            44100,
            "v6_potato",
            {
                "title": "C Major Chord",
                "artist": "7ZLAF Legacy Corpus",
                "album": "legacy_v0",
                "year": "2026",
                "genre": "Test",
            },
            True,
        ),
        (
            "c_major_16_48000_mono_standard",
            6000,
            1,
            2,
            48000,
            "v6_standard",
            {
                "title": "Mono C Major",
                "artist": "7ZLAF Legacy Corpus",
                "album": "legacy_v0",
                "year": "2026",
            },
            False,
        ),
        (
            "impulse_24_96000_stereo_high",
            4096,
            2,
            3,
            96000,
            "v6_high",
            {
                "title": "24-bit Impulse",
                "artist": "7ZLAF Legacy Corpus",
                "album": "legacy_v0",
                "year": "2026",
            },
            True,
        ),
    ]
    manifest = {
        "schema_version": 1,
        "description": (
            "Frozen golden corpus for native decode parity (Phase 5.2). "
            "Deterministic C-major / impulse PCM vectors encoded via native lib7zlaf "
            "before legacy/ removal."
        ),
        "encoder": "native_lib7zlaf",
        "files": [],
    }
    total = 0
    with tempfile.TemporaryDirectory() as tmp:
        tdir = Path(tmp)
        for name, frames, ch, sw, rate, backend, tags, with_art in cases:
            wav = tdir / f"{name}.wav"
            pcm = _make_wav(wav, frames=frames, channels=ch, sampwidth=sw, rate=rate)
            sha = hashlib.sha256(pcm).hexdigest()
            out_z = FIXTURE_DIR / f"{name}.7zlaf"
            use_art = art if with_art else b""
            native_encode_wav_to_7zlaf(
                wav,
                out_z,
                backend=backend,
                tags=tags,
                artwork_bytes=use_art,
                overwrite=True,
            )
            meta, pcm2 = native_decode_7zlaf(out_z)
            if pcm2 != pcm or hashlib.sha256(pcm2).hexdigest() != sha:
                raise SystemExit(f"round-trip mismatch for {name}")
            raw = out_z.read_bytes()
            art_bytes = meta.get("art_bytes") or b""
            entry = {
                "file": out_z.name,
                "backend": backend,
                "channels": ch,
                "sample_width": sw,
                "sample_rate": rate,
                "num_frames": frames,
                "pcm_sha256": sha,
                "pcm_bytes": len(pcm),
                "tags": tags,
                "artwork_present": bool(use_art),
                "artwork_sha256": hashlib.sha256(use_art).hexdigest() if use_art else None,
                "decoded_artwork_bytes": len(art_bytes),
                "contains_7zart_magic": b"7ZART" in raw,
                "encoder_generation": meta.get("encoder_generation"),
                "encoder_backend": meta.get("encoder_backend"),
                "container_bytes": out_z.stat().st_size,
            }
            manifest["files"].append(entry)
            total += out_z.stat().st_size
            print(f"{name}: {out_z.stat().st_size} B 7zart={entry['contains_7zart_magic']}")

    man_path = FIXTURE_DIR / "manifest.json"
    man_path.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    total += man_path.stat().st_size
    if art_path.is_file():
        total += art_path.stat().st_size
    if total >= 150_000:
        raise SystemExit(f"corpus too large: {total} bytes (limit 150000)")
    print(f"TOTAL {total} bytes (<150000)")
    return 0


if __name__ == "__main__":
    if not os.environ.get("Z7_NATIVE_CORE_LIB"):
        cand = REPO_ROOT / "build" / ("7zlaf_core.dll" if sys.platform == "win32" else "lib7zlaf_core.so")
        if cand.is_file():
            os.environ["Z7_NATIVE_CORE_LIB"] = str(cand)
    raise SystemExit(main())
