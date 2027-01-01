"""End-to-end parity tests for `.7ZLAF` single-file Album CLI workflows.

Phase 2 (BZMR/libbamboozmr cutover): every freshly-written encode now emits the
`.7ZLAF v8` container (`7ZLAF\\x08`, native BZMR streams); legacy v5/v6/v7
containers stay readable. Magic assertions below cover freshly-written encodes.

Covers:
- `encode --single-file` (audio folder & `.cue` sheet + `--keep-htoa`) and `convert --single-file`
- classic single-track encode without `--single-file` (v8 since Phase 2)
- `info` on `.7ZLAF v8` Album containers (Album header, encoder, deduplicated artwork, ReplayGain, track table)
- `verify` and `verify --quick` (including backward-compatible `--json` and exit `3` on a single flipped bit in an audio chunk)
- `pack` -> `unpack` zero-reencode round-trip & artwork deduplication byte savings
- `rg-tag` (`--dry-run`, in-place v6 album tagging, `--force`, folder mode)
- `edit` (in-place Tier-1 metadata/track title & Tier-2 cover replacement, per-track art, removal/GC)
- `decode --cue` (+ cover art & `--no-art`) and `decode --split`
"""

from __future__ import annotations

import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import wave
import zlib

REPO_ROOT = Path(__file__).resolve().parent.parent.parent
_DEFAULT_CLI = REPO_ROOT / "build" / ("7zlaf-cli.exe" if os.name == "nt" else "7zlaf-cli")
CLI = Path(os.environ.get("ZLAF_CLI_BIN", str(_DEFAULT_CLI)))


def run_cli(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(CLI), *args], capture_output=True, text=True, encoding="utf-8", errors="replace")


def _make_png(width: int, height: int, rgb: tuple[int, int, int]) -> bytes:
    """Build a valid minimal RGB PNG with exact IEEE CRC-32 chunks."""
    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    row = b"\x00" + bytes(rgb) * width
    raw = row * height
    idat = zlib.compress(raw, level=6)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def _write_wav(path: Path, *, frames: int, freq_l: float, freq_r: float, amp: int = 14000, rate: int = 44100) -> bytes:
    pcm = bytearray()
    seed = int(freq_l * 13 + frames) & 0x7FFFFFFF
    for n in range(frames):
        seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF
        dither = ((seed >> 16) & 0x0F) - 8
        l_val = max(-32768, min(32767, int(amp * math.sin(2.0 * math.pi * freq_l * n / rate)) + dither))
        r_val = max(-32768, min(32767, int(amp * math.sin(2.0 * math.pi * freq_r * n / rate)) - dither))
        pcm += struct.pack("<hh", l_val, r_val)
    raw_bytes = bytes(pcm)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        wf.writeframes(raw_bytes)
    return raw_bytes


def _read_wav_pcm(path: Path) -> bytes:
    with wave.open(str(path), "rb") as wf:
        return wf.readframes(wf.getnframes())


@unittest.skipUnless(CLI.is_file(), f"build 7zlaf-cli first (expected at {CLI})")
class AlbumCliTests(unittest.TestCase):
    def test_encode_single_file_folder_info_and_verify_bitflip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src_dir = root / "album_src"
            src_dir.mkdir()
            pcm1 = _write_wav(src_dir / "01 - Dawn.wav", frames=22050, freq_l=220.0, freq_r=330.0)
            pcm2 = _write_wav(src_dir / "02 - Noon.wav", frames=18000, freq_l=440.0, freq_r=554.37)
            pcm3 = _write_wav(src_dir / "03 - Dusk.wav", frames=16000, freq_l=329.63, freq_r=493.88)
            cover_png = _make_png(8, 8, (220, 40, 60))
            cover_path = root / "cover_red.png"
            cover_path.write_bytes(cover_png)

            # Classic single-track encode WITHOUT --single-file: v8 since Phase 2
            # (v5 was the pre-BZMR wire format; v5/v6 are no longer written).
            v5_out = root / "classic_v5.7zlaf"
            proc_v5 = run_cli("encode", str(src_dir / "01 - Dawn.wav"), str(v5_out))
            self.assertEqual(proc_v5.returncode, 0, proc_v5.stderr)
            self.assertEqual(v5_out.read_bytes()[:6], b"7ZLAF\x08")

            # Single-file .7ZLAF v8 Album encode from folder.
            album_path = root / "suite.7zlaf"
            proc_enc = run_cli(
                "encode",
                str(src_dir),
                str(album_path),
                "--single-file",
                "--album",
                "Solar Trilogy",
                "--artist",
                "Studio Quartet",
                "--year",
                "2026",
                "--artwork",
                str(cover_path),
            )
            self.assertEqual(proc_enc.returncode, 0, proc_enc.stderr)
            raw_album = album_path.read_bytes()
            self.assertEqual(raw_album[:6], b"7ZLAF\x08")

            # Overwrite protection exits 2 without -f.
            proc_exists = run_cli("encode", str(src_dir), str(album_path), "--single-file")
            self.assertEqual(proc_exists.returncode, 2)
            self.assertIn("already exists", proc_exists.stderr)

            # Inspect v8 Album via `info`.
            proc_info = run_cli("info", str(album_path))
            self.assertEqual(proc_info.returncode, 0, proc_info.stderr)
            self.assertIn("Container: .7ZLAF v8 (Album, 3 tracks,", proc_info.stdout)
            self.assertIn("Encoder:", proc_info.stdout)
            self.assertIn("Solar Trilogy", proc_info.stdout)
            self.assertIn("Studio Quartet", proc_info.stdout)
            self.assertIn("1 deduplicated blob(s)", proc_info.stdout)
            self.assertIn("image/png", proc_info.stdout)
            self.assertIn("LUFS", proc_info.stdout)
            self.assertIn("peak", proc_info.stdout)
            self.assertIn("0..22050", proc_info.stdout)
            self.assertIn("22050..40050", proc_info.stdout)
            self.assertIn("40050..56050", proc_info.stdout)

            # Verify --quick and full verify (plain + backward-compatible --json).
            proc_vq = run_cli("verify", str(album_path), "--quick")
            self.assertEqual(proc_vq.returncode, 0, proc_vq.stderr)

            proc_vf = run_cli("verify", str(album_path), "--json")
            self.assertEqual(proc_vf.returncode, 0, proc_vf.stderr)
            vj = json.loads(proc_vf.stdout.strip())
            self.assertTrue(vj["bit_exact"])
            self.assertTrue(vj["ok"])
            self.assertEqual(vj["container_version"], 8)
            self.assertEqual(vj["tracks_checked"], 3)
            self.assertEqual(vj["pcm_bytes"], len(pcm1) + len(pcm2) + len(pcm3))

            # Flip a single bit inside audio chunk 0 and confirm `verify` pins track/chunk and exits 3.
            audio_off = struct.unpack_from("<Q", raw_album, 8)[0]
            chunk_tbl_off = struct.unpack_from("<Q", raw_album, 16)[0]
            self.assertEqual(audio_off, 64)
            self.assertGreater(chunk_tbl_off, audio_off + 24)
            corrupt_bytes = bytearray(raw_album)
            corrupt_bytes[audio_off + 20] ^= 0x04
            corrupt_path = root / "corrupt_chunk.7zlaf"
            corrupt_path.write_bytes(bytes(corrupt_bytes))

            proc_bad = run_cli("verify", str(corrupt_path))
            self.assertEqual(proc_bad.returncode, 3, (proc_bad.stdout, proc_bad.stderr))
            combined_bad = (proc_bad.stdout + "\n" + proc_bad.stderr).lower()
            self.assertIn("track 1", combined_bad)
            self.assertIn("chunk 0", combined_bad)

            proc_bad_json = run_cli("verify", str(corrupt_path), "--json")
            self.assertEqual(proc_bad_json.returncode, 3)
            bad_j = json.loads(proc_bad_json.stdout.strip())
            self.assertFalse(bad_j["bit_exact"])
            self.assertFalse(bad_j["ok"])
            self.assertEqual(bad_j["failed_track_index"], 1)
            self.assertEqual(bad_j["failed_chunk_index"], 0)

    def test_encode_and_convert_cue_sheet_with_keep_htoa(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # 150 CD frames = 2.00 s (150 * 588 = 88200 stereo samples at 44.1 kHz)
            disc_wav = root / "disc_image.wav"
            _write_wav(disc_wav, frames=150 * 588, freq_l=261.63, freq_r=392.0)
            cue_text = (
                'REM GENRE "Classical"\n'
                "REM DATE 2025\n"
                'PERFORMER "Chamber Winds"\n'
                'TITLE "Red Book Concert"\n'
                'FILE "disc_image.wav" WAVE\n'
                "  TRACK 01 AUDIO\n"
                '    TITLE "Prelude"\n'
                "    ISRC USAAA2500001\n"
                "    INDEX 00 00:00:00\n"
                "    INDEX 01 00:00:25\n"
                "  TRACK 02 AUDIO\n"
                '    TITLE "Fugue"\n'
                "    ISRC USAAA2500002\n"
                "    INDEX 00 00:01:00\n"
                "    INDEX 01 00:01:10\n"
            )
            cue_path = root / "disc_image.cue"
            cue_path.write_text(cue_text, encoding="utf-8")

            out_no_htoa = root / "cue_standard.7zlaf"
            p1 = run_cli("encode", str(cue_path), str(out_no_htoa), "--single-file")
            self.assertEqual(p1.returncode, 0, p1.stderr)
            info1 = run_cli("info", str(out_no_htoa))
            self.assertEqual(info1.returncode, 0, info1.stderr)
            self.assertIn("Container: .7ZLAF v8 (Album, 2 tracks,", info1.stdout)
            self.assertIn("Prelude", info1.stdout)
            self.assertIn("Fugue", info1.stdout)

            out_htoa = root / "cue_htoa.7zlaf"
            p2 = run_cli("convert", str(cue_path), str(out_htoa), "--single-file", "--keep-htoa")
            self.assertEqual(p2.returncode, 0, p2.stderr)
            info2 = run_cli("info", str(out_htoa))
            self.assertEqual(info2.returncode, 0, info2.stderr)
            self.assertIn("Container: .7ZLAF v8 (Album, 3 tracks,", info2.stdout)
            self.assertIn("HTOA", info2.stdout)

    def test_pack_unpack_rg_tag_edit_and_decode_cue_split(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            wav_dir = root / "wavs"
            tracks_dir = root / "single_7zlaf"
            wav_dir.mkdir()
            tracks_dir.mkdir()

            cover_a = _make_png(12, 12, (30, 140, 220))
            cover_b = _make_png(10, 10, (40, 200, 90))
            cover_a_path = root / "cover_a.png"
            cover_b_path = root / "cover_b.png"
            cover_a_path.write_bytes(cover_a)
            cover_b_path.write_bytes(cover_b)

            orig_pcms: list[bytes] = []
            titles = ["First Horizon", "Second Horizon", "Third Horizon"]
            for idx, title in enumerate(titles, start=1):
                wpath = wav_dir / f"{idx:02d}.wav"
                pcm = _write_wav(
                    wpath,
                    frames=20000 + idx * 2000,
                    freq_l=200.0 + idx * 75.0,
                    freq_r=310.0 + idx * 60.0,
                    amp=10000 + idx * 2500,
                )
                orig_pcms.append(pcm)
                zpath = tracks_dir / f"{idx:02d} - {title}.7zlaf"
                pe = run_cli(
                    "encode",
                    str(wpath),
                    str(zpath),
                    "--title",
                    title,
                    "--artist",
                    "Horizon Trio",
                    "--album",
                    "Three Horizons",
                    "--artwork",
                    str(cover_a_path),
                )
                self.assertEqual(pe.returncode, 0, pe.stderr)

            # 1. `pack` zero-reencode merge with artwork deduplication (3 identical covers -> 1 blob).
            packed_album = root / "packed.7zlaf"
            proc_pack = run_cli(
                "pack",
                str(tracks_dir),
                str(packed_album),
                "--album",
                "Packed Horizons",
                "--artist",
                "Horizon Trio",
                "--renumber",
            )
            self.assertEqual(proc_pack.returncode, 0, proc_pack.stderr)
            self.assertIn("3 merged", proc_pack.stdout)
            self.assertIn("1 unique blob(s)", proc_pack.stdout)
            expected_saved = len(cover_a) * 2
            self.assertIn(f"{expected_saved} deduplicated bytes saved", proc_pack.stdout)

            # 2. `rg-tag`: packed album starts with ReplayGain: none; --dry-run must not mutate file.
            info_pre_rg = run_cli("info", str(packed_album))
            self.assertIn("ReplayGain: none", info_pre_rg.stdout)

            proc_rg_dry = run_cli("rg-tag", str(packed_album), "--dry-run")
            self.assertEqual(proc_rg_dry.returncode, 0, proc_rg_dry.stderr)
            self.assertIn("LUFS", proc_rg_dry.stdout)
            info_after_dry = run_cli("info", str(packed_album))
            self.assertIn("ReplayGain: none", info_after_dry.stdout)

            proc_rg = run_cli("rg-tag", str(packed_album))
            self.assertEqual(proc_rg.returncode, 0, proc_rg.stderr)
            info_post_rg = run_cli("info", str(packed_album))
            self.assertNotIn("ReplayGain: none", info_post_rg.stdout)
            self.assertIn("LUFS", info_post_rg.stdout)

            proc_rg_force = run_cli("rg-tag", str(packed_album), "--force")
            self.assertEqual(proc_rg_force.returncode, 0, proc_rg_force.stderr)

            # 3. `edit`: in-place metadata + cover replacement + per-track art + removal GC.
            before_edit = packed_album.read_bytes()
            tbl_off_before = struct.unpack_from("<Q", before_edit, 16)[0]
            audio_section_before = before_edit[64:tbl_off_before]

            proc_edit_meta = run_cli(
                "edit",
                str(packed_album),
                "--album",
                "Edited Horizons",
                "--album-artist",
                "Horizon Ensemble",
                "--date",
                "2026-12",
                "--genre",
                "Ambient",
                "--disc",
                "1/2",
                "--track-title",
                "2=Middle Horizon (Director's Cut)",
                "--track-isrc",
                "2=USZZZ2600002",
            )
            self.assertEqual(proc_edit_meta.returncode, 0, proc_edit_meta.stderr)
            self.assertIn("Tier 1", proc_edit_meta.stdout)

            after_meta = packed_album.read_bytes()
            tbl_off_after = struct.unpack_from("<Q", after_meta, 16)[0]
            self.assertEqual(audio_section_before, after_meta[64:tbl_off_after])

            info_edited = run_cli("info", str(packed_album))
            self.assertIn("Edited Horizons", info_edited.stdout)
            self.assertIn("Horizon Ensemble", info_edited.stdout)
            self.assertIn("1/2", info_edited.stdout)
            self.assertIn("Middle Horizon (Director's Cut)", info_edited.stdout)
            self.assertIn("USZZZ2600002", info_edited.stdout)

            # Replace album cover with cover_b (Tier-2 GC compacts old cover_a).
            proc_edit_cover = run_cli("edit", str(packed_album), "--cover", str(cover_b_path))
            self.assertEqual(proc_edit_cover.returncode, 0, proc_edit_cover.stderr)
            info_cov_b = run_cli("info", str(packed_album))
            self.assertIn(f"1 deduplicated blob(s), {len(cover_b)} bytes total", info_cov_b.stdout)

            # Add distinct per-track art on track 3 -> 2 blobs; remove track 3 art -> GC back to 1 blob.
            proc_track_art = run_cli("edit", str(packed_album), "--track-art", f"3={cover_a_path}")
            self.assertEqual(proc_track_art.returncode, 0, proc_track_art.stderr)
            self.assertIn("2 deduplicated blob(s)", run_cli("info", str(packed_album)).stdout)

            proc_rm_t3 = run_cli("edit", str(packed_album), "--remove-track-art", "3")
            self.assertEqual(proc_rm_t3.returncode, 0, proc_rm_t3.stderr)
            self.assertIn("1 deduplicated blob(s)", run_cli("info", str(packed_album)).stdout)

            # Remove all art -> 0 blobs, then restore cover_b for decode export checks.
            proc_rm_all = run_cli("edit", str(packed_album), "--remove-all-art")
            self.assertEqual(proc_rm_all.returncode, 0, proc_rm_all.stderr)
            self.assertIn("Artwork:    none", run_cli("info", str(packed_album)).stdout)

            proc_restore_cov = run_cli("edit", str(packed_album), "--cover", str(cover_b_path))
            self.assertEqual(proc_restore_cov.returncode, 0, proc_restore_cov.stderr)

            # 4. `unpack`: zero-reencode split back to standalone per-track .7ZLAF files.
            unpacked_dir = root / "unpacked"
            proc_unpack = run_cli("unpack", str(packed_album), str(unpacked_dir))
            self.assertEqual(proc_unpack.returncode, 0, proc_unpack.stderr)
            unpacked_files = sorted(unpacked_dir.glob("*.7zlaf"))
            self.assertEqual(len(unpacked_files), 3)
            for idx, uf in enumerate(unpacked_files):
                out_w = root / f"unpacked_{idx}.wav"
                pd = run_cli("decode", str(uf), str(out_w))
                self.assertEqual(pd.returncode, 0, pd.stderr)
                self.assertEqual(_read_wav_pcm(out_w), orig_pcms[idx])

            # `rg-tag` on a folder of single-track .7ZLAF files.
            proc_rg_dir = run_cli("rg-tag", str(unpacked_dir))
            self.assertEqual(proc_rg_dir.returncode, 0, proc_rg_dir.stderr)

            # 5. `decode --cue` (with cover art & with --no-art) and `decode --split`.
            cue_export_dir = root / "export_cue"
            cue_export_dir.mkdir()
            cue_wav = cue_export_dir / "full_album.wav"
            proc_dec_cue = run_cli("decode", str(packed_album), str(cue_wav), "--cue")
            self.assertEqual(proc_dec_cue.returncode, 0, proc_dec_cue.stderr)
            self.assertTrue(cue_wav.is_file())
            self.assertEqual(_read_wav_pcm(cue_wav), b"".join(orig_pcms))
            exported_cue = cue_export_dir / "full_album.cue"
            self.assertTrue(exported_cue.is_file())
            cue_body = exported_cue.read_text(encoding="utf-8")
            self.assertIn("Edited Horizons", cue_body)
            self.assertIn("Middle Horizon (Director's Cut)", cue_body)
            self.assertIn("TRACK 03 AUDIO", cue_body)
            exported_cover = cue_export_dir / "cover.png"
            self.assertTrue(exported_cover.is_file())
            self.assertEqual(exported_cover.read_bytes(), cover_b)

            noart_dir = root / "export_noart"
            noart_dir.mkdir()
            proc_noart = run_cli("decode", str(packed_album), str(noart_dir / "album.wav"), "--cue", "--no-art")
            self.assertEqual(proc_noart.returncode, 0, proc_noart.stderr)
            self.assertTrue((noart_dir / "album.wav").is_file())
            self.assertTrue((noart_dir / "album.cue").is_file())
            self.assertFalse((noart_dir / "cover.png").exists())

            split_dir = root / "export_split"
            proc_split = run_cli("decode", str(packed_album), str(split_dir), "--split")
            self.assertEqual(proc_split.returncode, 0, proc_split.stderr)
            split_wavs = sorted(split_dir.glob("*.wav"))
            self.assertEqual(len(split_wavs), 3)
            for idx, sw in enumerate(split_wavs):
                self.assertEqual(_read_wav_pcm(sw), orig_pcms[idx])
            self.assertEqual((split_dir / "cover.png").read_bytes(), cover_b)

    def test_v6_chunk_unpack_and_repack_zero_reencode_round_trip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src_dir = root / "src_wavs"
            src_dir.mkdir()
            pcms = [
                _write_wav(src_dir / "01_alpha.wav", frames=24000, freq_l=240.0, freq_r=360.0),
                _write_wav(src_dir / "02_beta.wav", frames=19000, freq_l=480.0, freq_r=600.0),
            ]
            cover = _make_png(6, 6, (200, 180, 30))
            cover_path = root / "gold.png"
            cover_path.write_bytes(cover)

            v6_album = root / "native_v6.7zlaf"
            p_enc = run_cli("encode", str(src_dir), str(v6_album), "--single-file", "--artwork", str(cover_path))
            self.assertEqual(p_enc.returncode, 0, p_enc.stderr)

            split_v6_dir = root / "split_v6_tracks"
            p_unp = run_cli("unpack", str(v6_album), str(split_v6_dir))
            self.assertEqual(p_unp.returncode, 0, p_unp.stderr)
            split_tracks = sorted(split_v6_dir.glob("*.7zlaf"))
            self.assertEqual(len(split_tracks), 2)
            for st in split_tracks:
                self.assertEqual(st.read_bytes()[:6], b"7ZLAF\x08")

            # Overwrite protection on unpack without -f/--force exits 2, succeeds with --force.
            p_unp_exists = run_cli("unpack", str(v6_album), str(split_v6_dir))
            self.assertEqual(p_unp_exists.returncode, 2)
            p_unp_force = run_cli("unpack", str(v6_album), str(split_v6_dir), "--force")
            self.assertEqual(p_unp_force.returncode, 0, p_unp_force.stderr)

            repacked = root / "repacked_v6.7zlaf"
            p_repack = run_cli("pack", str(split_v6_dir), str(repacked), "--album", "Repacked V6")
            self.assertEqual(p_repack.returncode, 0, p_repack.stderr)
            self.assertIn("1 unique blob(s)", p_repack.stdout)
            self.assertIn(f"{len(cover)} deduplicated bytes saved", p_repack.stdout)

            p_ver = run_cli("verify", str(repacked))
            self.assertEqual(p_ver.returncode, 0, p_ver.stderr)

            resplit_dir = root / "resplit_wav"
            p_dec = run_cli("decode", str(repacked), str(resplit_dir), "--split", "--no-art")
            self.assertEqual(p_dec.returncode, 0, p_dec.stderr)
            self.assertFalse((resplit_dir / "cover.png").exists())
            out_wavs = sorted(resplit_dir.glob("*.wav"))
            self.assertEqual(len(out_wavs), 2)
            for idx, ow in enumerate(out_wavs):
                self.assertEqual(_read_wav_pcm(ow), pcms[idx])


if __name__ == "__main__":
    unittest.main()
