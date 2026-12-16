#!/usr/bin/env python3
"""Generate a zero-dependency C++23 embedded assets header for 7ZLAF Studio (U++ frontend)."""

from __future__ import annotations

import io
import pathlib
import sys


ASSETS = [
    ("kAssetDefaultAlbumArtPng", "assets/default-album-art.png", 512),
    ("kAssetStudioIconPng", "assets/7zlaf-studio-icon-512.png", 256),
    ("kAssetFullChangelogHtml", "assets/full-changelog.html", 0),
    ("kLicenseMit", "LICENSE", 0),
    ("kLicenseNotice", "NOTICE", 0),
    ("kLicenseUltimatePp", "third_party/licenses/UltimatePP-BSD-2-Clause.txt", 0),
    ("kLicenseLiblzma0Bsd", "third_party/licenses/liblzma-COPYING.0BSD.txt", 0),
    ("kLicenseHwinfoMit", "third_party/licenses/lfreist-hwinfo-MIT.txt", 0),
    ("kLicensePciIdsBsd3", "third_party/hwinfo/PCI-IDS-LICENSE.txt", 0),
    ("kLicenseSvgRepoOrchidMit", "third_party/licenses/SVGRepo-Orchid-MIT.txt", 0),
    ("kSvgMusicPlayer", "assets/icons/svgrepo/music_player.svg", 0),
    ("kSvgPlayQueue", "assets/icons/svgrepo/play_queue.svg", 0),
    ("kSvgCdRipper", "assets/icons/svgrepo/cd_ripper.svg", 0),
    ("kSvgSingleTrack", "assets/icons/svgrepo/single_track.svg", 0),
    ("kSvgBatchConverter", "assets/icons/svgrepo/batch_converter.svg", 0),
    ("kSvgMetadata", "assets/icons/svgrepo/metadata.svg", 0),
    ("kSvgSettings", "assets/icons/svgrepo/settings.svg", 0),
    ("kSvgEqualizer", "assets/icons/svgrepo/equalizer.svg", 0),
    ("kSvgMiniPlayer", "assets/icons/svgrepo/mini_player.svg", 0),
    ("kSvgFullscreen", "assets/icons/svgrepo/fullscreen.svg", 0),
    ("kSvgActualSize", "assets/icons/svgrepo/actual_size.svg", 0),
    ("kSvgShuffle", "assets/icons/svgrepo/shuffle.svg", 0),
    ("kSvgPrev", "assets/icons/svgrepo/prev.svg", 0),
    ("kSvgPlay", "assets/icons/svgrepo/play.svg", 0),
    ("kSvgPause", "assets/icons/svgrepo/pause.svg", 0),
    ("kSvgStop", "assets/icons/stop_square.svg", 0),
    ("kSvgClose", "assets/icons/svgrepo/close.svg", 0),
    ("kSvgNext", "assets/icons/svgrepo/next.svg", 0),
    ("kSvgLoop", "assets/icons/svgrepo/loop.svg", 0),
    ("kSvgVolume", "assets/icons/svgrepo/volume.svg", 0),
    ("kSvgPlus", "assets/icons/svgrepo/plus.svg", 0),
    ("kSvgFolder", "assets/icons/svgrepo/folder.svg", 0),
    ("kSvgRefresh", "assets/icons/svgrepo/refresh.svg", 0),
    ("kSvgEject", "assets/icons/svgrepo/eject.svg", 0),
    ("kSvgSearch", "assets/icons/svgrepo/search.svg", 0),
    ("kSvgGlobe", "assets/icons/svgrepo/globe.svg", 0),
    ("kSvgSave", "assets/icons/svgrepo/save.svg", 0),
    ("kSvgBenchmark", "assets/icons/svgrepo/benchmark.svg", 0),
    ("kSvgTrash", "assets/icons/svgrepo/trash.svg", 0),
    ("kSvgInfo", "assets/icons/svgrepo/info.svg", 0),
]


def load_asset_bytes(src: pathlib.Path, max_png_dim: int) -> bytes:
    raw = src.read_bytes()
    if max_png_dim > 0 and src.suffix.lower() == ".png":
        try:
            from PIL import Image  # type: ignore[import-not-found]

            with Image.open(io.BytesIO(raw)) as im:
                w, h = im.size
                if max(w, h) > max_png_dim:
                    scale = max_png_dim / float(max(w, h))
                    nw = max(1, int(round(w * scale)))
                    nh = max(1, int(round(h * scale)))
                    resized = im.resize((nw, nh), Image.Resampling.LANCZOS)
                    buf = io.BytesIO()
                    resized.save(buf, format="PNG", optimize=True)
                    if buf.tell() < len(raw):
                        return buf.getvalue()
        except Exception:
            pass
    return raw


def format_byte_array(symbol: str, data: bytes) -> str:
    padded = data + b"\x00"
    lines = [f"inline constexpr unsigned char {symbol}_data[] = {{"]
    for idx in range(0, len(padded), 16):
        chunk = padded[idx : idx + 16]
        hex_bytes = ", ".join(f"0x{b:02x}" for b in chunk)
        lines.append(f"    {hex_bytes},")
    lines.append("};")
    lines.append(f"inline constexpr std::size_t {symbol}_len = {len(data)}u;")
    return "\n".join(lines)


def main() -> int:
    if len(sys.argv) != 3:
        print("Usage: embed_studio_assets.py <repo_root> <output_hpp>", file=sys.stderr)
        return 2
    repo_root = pathlib.Path(sys.argv[1]).resolve()
    out_hpp = pathlib.Path(sys.argv[2]).resolve()
    out_hpp.parent.mkdir(parents=True, exist_ok=True)

    parts = [
        "#pragma once",
        "#include <cstddef>",
        "#include <cstdint>",
        "#include <span>",
        "#include <string_view>",
        "",
        "namespace zlaf::upp::assets {",
        "",
    ]
    for sym, rel, max_dim in ASSETS:
        src = repo_root / rel
        raw = load_asset_bytes(src, max_dim)
        parts.append(f"/* Source: {rel} ({len(raw)} embedded bytes) */")
        parts.append(format_byte_array(sym, raw))
        parts.append(
            f"inline std::span<const std::uint8_t> {sym}_bytes() noexcept {{\n"
            f"    return std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>({sym}_data), {sym}_len);\n"
            f"}}"
        )
        parts.append(
            f"inline std::string_view {sym}_text() noexcept {{\n"
            f"    return std::string_view(reinterpret_cast<const char *>({sym}_data), {sym}_len);\n"
            f"}}"
        )
        parts.append(
            f"inline const char *{sym}_cstr() noexcept {{\n"
            f"    return reinterpret_cast<const char *>({sym}_data);\n"
            f"}}"
        )
        parts.append("")

    parts.append("} // namespace zlaf::upp::assets")
    content = "\n".join(parts) + "\n"
    if out_hpp.exists() and out_hpp.read_text(encoding="utf-8") == content:
        return 0
    out_hpp.write_text(content, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
