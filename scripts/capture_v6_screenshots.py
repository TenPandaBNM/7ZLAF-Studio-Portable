#!/usr/bin/env python3
"""Parallel V6 screenshot capture and validation harness for 7ZLAF Studio (Slint).

Captures all 42 required V6 screenshots concurrently from build-slint/7ZLAF-Studio.exe
into docs/screenshots/slint-v6/, validates pixel dimensions, RGB variance, and
dark/light luminance polarity (skipping strict mean-luma checks on modal/settings
overlays, cover-filled mini players, and fullscreen album shots), converts BMP
snapshots to lossless PNG, and builds five labeled contact sheets.

SettingsStore uses flat slash-delimited keys at the JSON root (verified against
apps/studio/slint/zlaf_slint_bridge.cpp and apps/studio/logic/studio_settings.cpp):
  - "setup/initial_setup_completed": true
  - "appearance/theme": "dark" | "light" | "extra-dark" | "extra-light"
  - "appearance/ui_scale_percent": 100 | 125 | 150 | 175 | 200
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
from typing import Iterable, Sequence

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_EXE = REPO_ROOT / "build-slint" / "7ZLAF-Studio.exe"
DEFAULT_OUT_DIR = REPO_ROOT / "docs" / "screenshots" / "slint-v6"
DEFAULT_WORKERS = 4
DEFAULT_TIMEOUT_SEC = 90.0

SHEET_1_THEMES = "00-sheet-1-main-themes-responsive.png"
SHEET_2_TINTS = "00-sheet-2-tints-states-menus.png"
SHEET_3_PAGES = "00-sheet-3-workspace-pages.png"
SHEET_4_SETTINGS = "00-sheet-4-settings-all-9-tabs.png"
SHEET_5_DIALOGS = "00-sheet-5-dialogs-mini-fullscreen.png"

ALL_CONTACT_SHEETS: tuple[str, ...] = (
    SHEET_1_THEMES,
    SHEET_2_TINTS,
    SHEET_3_PAGES,
    SHEET_4_SETTINGS,
    SHEET_5_DIALOGS,
)

KEY_SHOT_INDICES = frozenset({
    1, 2, 3, 4, 5, 8, 9, 10,
    11, 12, 13, 14, 15, 16, 17,
    18, 19, 20, 21, 22, 23,
    24, 32,
    33, 34, 35, 36, 37, 38, 39, 40, 41, 42,
})


@dataclass(frozen=True)
class ShotSpec:
    index: int
    filename: str
    theme: str
    width: int
    height: int
    scale: int
    library_mode: str
    page: str
    luma_check: str = "theme"

    @property
    def size_str(self) -> str:
        return f"{self.width}x{self.height}"

    @property
    def expects_dark(self) -> bool:
        return self.theme in ("dark", "extra-dark")

    @property
    def expected_polarity_label(self) -> str:
        if self.luma_check != "theme":
            return "any (overlay/cover)"
        return "dark (luma < 128)" if self.expects_dark else "light (luma > 128)"

    def settings_payload(self) -> dict[str, object]:
        return {
            "setup/initial_setup_completed": True,
            "appearance/theme": self.theme,
            "appearance/ui_scale_percent": self.scale,
        }


SHOT_SPECS: tuple[ShotSpec, ...] = (
    # Sheet 1 (01-10): Main themes, responsive 860x620, and 200% scale
    ShotSpec(1, "01-v6-dark-teal-1440x900.png", "dark", 1440, 900, 100, "sunset", "v6-library"),
    ShotSpec(2, "02-v6-light-current-1440x900.png", "light", 1440, 900, 100, "sunset", "v6-library"),
    ShotSpec(3, "03-v6-extra-dark-navy-1440x900.png", "extra-dark", 1440, 900, 100, "sunset", "v6-library"),
    ShotSpec(4, "04-v6-extra-light-pale-1440x900.png", "extra-light", 1440, 900, 100, "sunset", "v6-library"),
    ShotSpec(5, "05-v6-dark-860x620.png", "dark", 860, 620, 100, "sunset", "v6-library"),
    ShotSpec(6, "06-v6-light-860x620.png", "light", 860, 620, 100, "sunset", "v6-library"),
    ShotSpec(7, "07-v6-extra-dark-860x620.png", "extra-dark", 860, 620, 100, "sunset", "v6-library"),
    ShotSpec(8, "08-v6-extra-light-860x620.png", "extra-light", 860, 620, 100, "sunset", "v6-library"),
    ShotSpec(9, "09-v6-dark-200pct-1720x1240.png", "dark", 1720, 1240, 200, "sunset", "v6-library"),
    ShotSpec(10, "10-v6-extra-light-200pct-1720x1240.png", "extra-light", 1720, 1240, 200, "sunset", "v6-library"),
    # Sheet 2 (11-17): Art tints, edge states, Organise menu, and Album mode library
    ShotSpec(11, "11-v6-art-tint-teal-1440x900.png", "extra-dark", 1440, 900, 100, "teal", "v6-library"),
    ShotSpec(12, "12-v6-art-tint-magenta-1440x900.png", "dark", 1440, 900, 100, "magenta", "v6-library"),
    ShotSpec(13, "13-v6-art-tint-green-1440x900.png", "light", 1440, 900, 100, "green", "v6-library"),
    ShotSpec(14, "14-v6-small-library-2albums-1200x800.png", "dark", 1200, 800, 100, "small-2", "v6-library"),
    ShotSpec(15, "15-v6-no-artwork-fallback-1200x800.png", "dark", 1200, 800, 100, "no-artwork", "v6-library"),
    ShotSpec(16, "16-v6-organise-menu-open-1440x900.png", "dark", 1440, 900, 100, "sunset", "v6-organise-menu"),
    ShotSpec(17, "17-v6-album-mode-library-1440x900.png", "dark", 1440, 900, 100, "album-mode", "v6-album-mode"),
    # Sheet 3 (18-23): All workspace pages + Manual online search
    ShotSpec(18, "18-v6-page-queue-extradark-1440x900.png", "extra-dark", 1440, 900, 100, "album-mode", "v6-page-queue"),
    ShotSpec(19, "19-v6-page-cd-ripper-dark-1440x900.png", "dark", 1440, 900, 100, "sunset", "v6-page-cd-ripper"),
    ShotSpec(20, "20-v6-page-single-track-light-1440x900.png", "light", 1440, 900, 100, "sunset", "v6-page-single"),
    ShotSpec(21, "21-v6-page-batch-extralight-1440x900.png", "extra-light", 1440, 900, 100, "sunset", "v6-page-batch"),
    ShotSpec(22, "22-v6-page-metadata-dark-1440x900.png", "dark", 1440, 900, 100, "sunset", "v6-page-metadata"),
    ShotSpec(23, "23-v6-manual-online-search-light-1440x900.png", "light", 1440, 900, 100, "sunset", "v6-manual-search", luma_check="any"),
    # Sheet 4 (24-32): All 9 Settings tabs (1200x800, luma_check="any")
    ShotSpec(24, "24-v6-settings-01-appearance-extradark-1200x800.png", "extra-dark", 1200, 800, 100, "sunset", "v6-settings-appearance", luma_check="any"),
    ShotSpec(25, "25-v6-settings-02-playback-dark-1200x800.png", "dark", 1200, 800, 100, "sunset", "v6-settings-playback", luma_check="any"),
    ShotSpec(26, "26-v6-settings-03-cd-ripper-light-1200x800.png", "light", 1200, 800, 100, "sunset", "v6-settings-cd-ripper", luma_check="any"),
    ShotSpec(27, "27-v6-settings-04-conversion-extralight-1200x800.png", "extra-light", 1200, 800, 100, "sunset", "v6-settings-conversion", luma_check="any"),
    ShotSpec(28, "28-v6-settings-05-batch-dark-1200x800.png", "dark", 1200, 800, 100, "sunset", "v6-settings-batch", luma_check="any"),
    ShotSpec(29, "29-v6-settings-06-metadata-light-1200x800.png", "light", 1200, 800, 100, "sunset", "v6-settings-metadata", luma_check="any"),
    ShotSpec(30, "30-v6-settings-07-diagnostics-extradark-1200x800.png", "extra-dark", 1200, 800, 100, "sunset", "v6-settings-diagnostics", luma_check="any"),
    ShotSpec(31, "31-v6-settings-08-system-info-light-1200x800.png", "light", 1200, 800, 100, "sunset", "v6-settings-system-info", luma_check="any"),
    ShotSpec(32, "32-v6-settings-09-developer-dark-1200x800.png", "dark", 1200, 800, 100, "sunset", "v6-settings-developer", luma_check="any"),
    # Sheet 5 (33-42): Dialogs, Mini player, and Fullscreen (luma_check="any")
    ShotSpec(33, "33-v6-dialog-album-pack-dark-1440x900.png", "dark", 1440, 900, 100, "sunset", "v6-dialog-album-pack", luma_check="any"),
    ShotSpec(34, "34-v6-dialog-album-unpack-light-1440x900.png", "light", 1440, 900, 100, "sunset", "v6-dialog-album-unpack", luma_check="any"),
    ShotSpec(35, "35-v6-dialog-album-metadata-dark-1440x900.png", "dark", 1440, 900, 100, "album-mode", "v6-album-meta", luma_check="any"),
    ShotSpec(36, "36-v6-dialog-about-extradark-1200x800.png", "extra-dark", 1200, 800, 100, "sunset", "v6-dialog-about", luma_check="any"),
    ShotSpec(37, "37-v6-dialog-whats-new-light-1200x800.png", "light", 1200, 800, 100, "sunset", "v6-dialog-changelog", luma_check="any"),
    ShotSpec(38, "38-v6-dialog-licences-dark-1200x800.png", "dark", 1200, 800, 100, "sunset", "v6-dialog-licenses", luma_check="any"),
    ShotSpec(39, "39-v6-dialog-welcome-extralight-1200x800.png", "extra-light", 1200, 800, 100, "sunset", "v6-dialog-welcome", luma_check="any"),
    ShotSpec(40, "40-v6-mini-player-dark-320x320.png", "dark", 320, 320, 100, "sunset", "v6-mini", luma_check="any"),
    ShotSpec(41, "41-v6-mini-player-light-320x320.png", "light", 320, 320, 100, "teal", "v6-mini", luma_check="any"),
    ShotSpec(42, "42-v6-fullscreen-album-mode-1440x900.png", "extra-dark", 1440, 900, 100, "album-mode", "v6-fullscreen-album", luma_check="any"),
)


@dataclass
class ShotResult:
    spec: ShotSpec
    ok: bool
    elapsed_sec: float
    out_path: Path
    actual_size: tuple[int, int] | None = None
    size_exact: bool = False
    mean_luma: float | None = None
    rgb_stddev: tuple[float, float, float] | None = None
    warnings: list[str] | None = None
    error: str | None = None


def _import_pillow():
    from PIL import Image, ImageDraw, ImageFont, ImageStat

    return Image, ImageDraw, ImageFont, ImageStat


def _find_font_path() -> Path | None:
    candidates = [
        Path(r"C:\Windows\Fonts\segoeui.ttf"),
        Path(r"C:\Windows\Fonts\arial.ttf"),
        Path(r"C:\Windows\Fonts\consola.ttf"),
        Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"),
    ]
    for path in candidates:
        if path.is_file():
            return path
    return None


def _load_font(size: int):
    _, _, ImageFont, _ = _import_pillow()
    font_path = _find_font_path()
    if font_path is not None:
        try:
            return ImageFont.truetype(str(font_path), size=size)
        except OSError:
            pass
    return ImageFont.load_default()


def filter_specs(specs: Sequence[ShotSpec], only_filters: Sequence[str] | None) -> list[ShotSpec]:
    if not only_filters:
        return list(specs)
    needles = [f.strip().lower() for f in only_filters if f.strip()]
    if not needles:
        return list(specs)
    return [s for s in specs if any(n in s.filename.lower() for n in needles)]


def capture_one(
    spec: ShotSpec,
    exe_path: Path,
    out_dir: Path,
    timeout_sec: float,
) -> ShotResult:
    Image, _, _, ImageStat = _import_pillow()
    t0 = time.monotonic()
    out_path = out_dir / spec.filename
    warnings: list[str] = []

    with tempfile.TemporaryDirectory(prefix=f"zlaf_v6_{spec.index:02d}_") as tmp_dir_str:
        tmp_dir = Path(tmp_dir_str)
        settings_path = tmp_dir / "settings.json"
        bmp_path = tmp_dir / "capture.bmp"
        settings_path.write_text(
            json.dumps(spec.settings_payload(), indent=2) + "\n",
            encoding="utf-8",
        )

        env = os.environ.copy()
        env["TEMP"] = str(tmp_dir)
        env["TMP"] = str(tmp_dir)
        env["ZLAF_SCREENSHOT_SETTINGS"] = str(settings_path)
        env["ZLAF_SCREENSHOT_PAGE"] = spec.page
        env["ZLAF_SCREENSHOT_THEME"] = spec.theme
        env["ZLAF_SCREENSHOT_SCALE"] = str(spec.scale)
        env["ZLAF_SCREENSHOT_LIBRARY_MODE"] = spec.library_mode
        env["ZLAF_SCREENSHOT_SIZE"] = spec.size_str
        env["ZLAF_SCREENSHOT_OUT"] = str(bmp_path)

        try:
            proc = subprocess.run(
                [str(exe_path)],
                cwd=str(REPO_ROOT),
                env=env,
                capture_output=True,
                text=True,
                timeout=timeout_sec,
            )
        except subprocess.TimeoutExpired:
            return ShotResult(
                spec=spec,
                ok=False,
                elapsed_sec=time.monotonic() - t0,
                out_path=out_path,
                error=f"Timed out after {timeout_sec:.0f}s",
            )
        except OSError as exc:
            return ShotResult(
                spec=spec,
                ok=False,
                elapsed_sec=time.monotonic() - t0,
                out_path=out_path,
                error=f"Failed to launch executable: {exc}",
            )

        if proc.returncode != 0:
            stderr_tail = (proc.stderr or "").strip()[-400:]
            stdout_tail = (proc.stdout or "").strip()[-200:]
            detail = stderr_tail or stdout_tail or "no output"
            return ShotResult(
                spec=spec,
                ok=False,
                elapsed_sec=time.monotonic() - t0,
                out_path=out_path,
                error=f"Process exited with code {proc.returncode}: {detail}",
            )

        if not bmp_path.is_file():
            return ShotResult(
                spec=spec,
                ok=False,
                elapsed_sec=time.monotonic() - t0,
                out_path=out_path,
                error="Missing output BMP snapshot",
            )

        bmp_size = bmp_path.stat().st_size
        if bmp_size == 0:
            return ShotResult(
                spec=spec,
                ok=False,
                elapsed_sec=time.monotonic() - t0,
                out_path=out_path,
                error="Output BMP snapshot is empty (0 bytes)",
            )

        try:
            with Image.open(bmp_path) as img:
                rgb = img.convert("RGB")
                rgb.load()
        except Exception as exc:  # noqa: BLE001
            return ShotResult(
                spec=spec,
                ok=False,
                elapsed_sec=time.monotonic() - t0,
                out_path=out_path,
                error=f"Failed to decode BMP snapshot: {exc}",
            )

        actual_w, actual_h = rgb.size
        size_exact = (actual_w == spec.width and actual_h == spec.height)
        if not size_exact:
            warnings.append(
                f"Dimension mismatch: expected {spec.width}x{spec.height}, "
                f"got {actual_w}x{actual_h} (possible DPI scaling)"
            )

        rgb_stat = ImageStat.Stat(rgb)
        stddev = (
            float(rgb_stat.stddev[0]),
            float(rgb_stat.stddev[1]),
            float(rgb_stat.stddev[2]),
        )
        max_stddev = max(stddev)

        luma_stat = ImageStat.Stat(rgb.convert("L"))
        mean_luma = float(luma_stat.mean[0])

        errors: list[str] = []
        if max_stddev < 2.0:
            errors.append(
                f"Blank/flat image detected (RGB stddev={stddev[0]:.2f}, {stddev[1]:.2f}, {stddev[2]:.2f})"
            )

        if spec.luma_check == "theme":
            if spec.expects_dark and mean_luma >= 128.0:
                errors.append(
                    f"Expected dark luminance (< 128.0) for theme={spec.theme}, got mean luma={mean_luma:.2f}"
                )
            elif not spec.expects_dark and mean_luma <= 128.0:
                errors.append(
                    f"Expected light luminance (> 128.0) for theme={spec.theme}, got mean luma={mean_luma:.2f}"
                )

        out_dir.mkdir(parents=True, exist_ok=True)
        tmp_png = out_dir / f".{spec.filename}.tmp"
        rgb.save(tmp_png, format="PNG", compress_level=6, optimize=False)
        tmp_png.replace(out_path)

        return ShotResult(
            spec=spec,
            ok=len(errors) == 0,
            elapsed_sec=time.monotonic() - t0,
            out_path=out_path,
            actual_size=(actual_w, actual_h),
            size_exact=size_exact,
            mean_luma=mean_luma,
            rgb_stddev=stddev,
            warnings=warnings or None,
            error="; ".join(errors) if errors else None,
        )


def _measure_png_summary(png_path: Path) -> str:
    Image, _, _, ImageStat = _import_pillow()
    try:
        with Image.open(png_path) as img:
            rgb = img.convert("RGB")
            w, h = rgb.size
            mean_luma = float(ImageStat.Stat(rgb.convert("L")).mean[0])
            return f"{w}x{h} | luma {mean_luma:.1f}"
    except OSError:
        return "unreadable"


def build_contact_sheet(
    title: str,
    specs: Sequence[ShotSpec],
    out_dir: Path,
    sheet_filename: str,
    results_by_index: dict[int, ShotResult],
    cols: int = 2,
    thumb_w: int = 680,
    thumb_h: int = 440,
) -> Path:
    Image, ImageDraw, _, _ = _import_pillow()

    pad = 24
    gap = 18
    header_h = 56
    label_h = 48
    cell_w = thumb_w + 16
    cell_h = thumb_h + label_h + 12
    rows = (len(specs) + cols - 1) // cols

    sheet_w = pad * 2 + cols * cell_w + (cols - 1) * gap
    sheet_h = pad * 2 + header_h + rows * cell_h + (rows - 1) * gap

    canvas = Image.new("RGB", (sheet_w, sheet_h), (16, 21, 29))
    draw = ImageDraw.Draw(canvas)
    title_font = _load_font(22)
    label_font = _load_font(14)
    meta_font = _load_font(12)

    draw.text((pad, pad), title, fill=(236, 244, 252), font=title_font)
    draw.line(
        [(pad, pad + 38), (sheet_w - pad, pad + 38)],
        fill=(52, 74, 98),
        width=2,
    )

    for idx, spec in enumerate(specs):
        col = idx % cols
        row = idx // cols
        x0 = pad + col * (cell_w + gap)
        y0 = pad + header_h + row * (cell_h + gap)
        x1 = x0 + cell_w
        y1 = y0 + cell_h

        result = results_by_index.get(spec.index)
        border_col = (60, 88, 118)
        if result is not None and not result.ok:
            border_col = (210, 72, 72)
        elif result is not None and result.warnings:
            border_col = (224, 174, 72)

        draw.rounded_rectangle(
            [(x0, y0), (x1, y1)],
            radius=8,
            fill=(24, 32, 44),
            outline=border_col,
            width=2,
        )

        img_path = out_dir / spec.filename
        img_box_x = x0 + 8
        img_box_y = y0 + 8
        draw.rectangle(
            [(img_box_x, img_box_y), (img_box_x + thumb_w, img_box_y + thumb_h)],
            fill=(10, 14, 20),
        )

        if img_path.is_file():
            with Image.open(img_path) as img:
                rgb = img.convert("RGB")
                rgb.thumbnail((thumb_w, thumb_h), Image.Resampling.LANCZOS)
                paste_x = img_box_x + (thumb_w - rgb.width) // 2
                paste_y = img_box_y + (thumb_h - rgb.height) // 2
                canvas.paste(rgb, (paste_x, paste_y))
            stats_text = (
                f"{result.actual_size[0]}x{result.actual_size[1]} | luma {result.mean_luma:.1f}"
                if result is not None and result.actual_size and result.mean_luma is not None
                else _measure_png_summary(img_path)
            )
            status_tag = "FAIL" if (result is not None and not result.ok) else "OK"
            status_color = (255, 116, 116) if status_tag == "FAIL" else (126, 214, 152)
        else:
            draw.text(
                (img_box_x + thumb_w // 2 - 42, img_box_y + thumb_h // 2 - 8),
                "MISSING PNG",
                fill=(190, 90, 90),
                font=label_font,
            )
            stats_text = "not captured"
            status_tag = "MISSING"
            status_color = (220, 120, 120)

        label_y = img_box_y + thumb_h + 6
        draw.text((x0 + 10, label_y), spec.filename, fill=(232, 240, 248), font=label_font)
        draw.text(
            (x1 - 74, label_y),
            status_tag,
            fill=status_color,
            font=label_font,
        )
        meta_line = (
            f"theme={spec.theme}  req={spec.size_str}  scale={spec.scale}%  "
            f"lib={spec.library_mode}  page={spec.page}  |  {stats_text}"
        )
        draw.text((x0 + 10, label_y + 20), meta_line, fill=(162, 184, 208), font=meta_font)

    out_dir.mkdir(parents=True, exist_ok=True)
    sheet_path = out_dir / sheet_filename
    tmp_sheet = out_dir / f".{sheet_filename}.tmp"
    canvas.save(tmp_sheet, format="PNG", compress_level=6, optimize=False)
    tmp_sheet.replace(sheet_path)
    return sheet_path


def copy_to_brain_dir(brain_dir: Path, out_dir: Path, specs: Iterable[ShotSpec]) -> list[Path]:
    brain_dir.mkdir(parents=True, exist_ok=True)
    copied: list[Path] = []
    targets = list(ALL_CONTACT_SHEETS)
    for spec in specs:
        if spec.index in KEY_SHOT_INDICES:
            targets.append(spec.filename)
    for name in targets:
        src = out_dir / name
        if src.is_file():
            dst = brain_dir / name
            shutil.copy2(src, dst)
            copied.append(dst)
    return copied


def run_dry_run(args: argparse.Namespace, selected: Sequence[ShotSpec]) -> int:
    print("=== V6 Screenshot Harness — Dry Run ===")
    print(f"Python:      {sys.executable} ({sys.version.split()[0]})")
    try:
        Image, _, _, _ = _import_pillow()
        import PIL

        print(f"Pillow:      OK ({PIL.__version__})")
        _ = Image
    except Exception as exc:  # noqa: BLE001
        print(f"Pillow:      MISSING ({exc})")
        return 1

    font_path = _find_font_path()
    print(f"Label font:  {font_path if font_path else 'Pillow default bitmap font'}")
    print(f"Executable:  {args.exe} ({'EXISTS' if args.exe.is_file() else 'NOT BUILT YET'})")
    print(f"Output dir:  {args.out_dir}")
    print(f"Workers:     {args.workers}")
    print(f"Timeout:     {args.timeout:.0f}s")
    if args.copy_brain_dir is not None:
        print(f"Brain copy:  {args.copy_brain_dir}")
    print(f"Selected:    {len(selected)} / {len(SHOT_SPECS)} shots")
    print()
    print("SettingsStore JSON sample (shot #1, exact flat keys from zlaf_slint_bridge.cpp):")
    print(json.dumps(SHOT_SPECS[0].settings_payload(), indent=2))
    print()
    print(f"{'#':>2}  {'Filename':<54} {'Theme':<12} {'Size':<10} {'Scale':>5}  {'Library':<11} {'Page':<26} Polarity")
    print("-" * 148)
    for spec in selected:
        print(
            f"{spec.index:2d}  {spec.filename:<54} {spec.theme:<12} {spec.size_str:<10} "
            f"{spec.scale:4d}%  {spec.library_mode:<11} {spec.page:<26} {spec.expected_polarity_label}"
        )
    print()
    print("Contact sheets:")
    print(f"  - {args.out_dir / SHEET_1_THEMES} (shots 01..10)")
    print(f"  - {args.out_dir / SHEET_2_TINTS} (shots 11..17)")
    print(f"  - {args.out_dir / SHEET_3_PAGES} (shots 18..23)")
    print(f"  - {args.out_dir / SHEET_4_SETTINGS} (shots 24..32)")
    print(f"  - {args.out_dir / SHEET_5_DIALOGS} (shots 33..42)")
    return 0


def run_capture(args: argparse.Namespace, selected: Sequence[ShotSpec]) -> int:
    try:
        _import_pillow()
    except Exception as exc:  # noqa: BLE001
        print(f"ERROR: Pillow is required for capture conversion/validation: {exc}", file=sys.stderr)
        return 1

    if not args.exe.is_file():
        print(f"ERROR: Executable not found: {args.exe}", file=sys.stderr)
        return 1

    if not selected:
        print("ERROR: No screenshots matched --only filter.", file=sys.stderr)
        return 1

    args.out_dir.mkdir(parents=True, exist_ok=True)
    workers = max(1, min(args.workers, len(selected)))
    print(
        f"Capturing {len(selected)} V6 screenshot(s) using {workers} worker(s) "
        f"from {args.exe} -> {args.out_dir}"
    )

    t_start = time.monotonic()
    results_by_index: dict[int, ShotResult] = {}
    with ThreadPoolExecutor(max_workers=workers) as pool:
        future_map = {
            pool.submit(capture_one, spec, args.exe, args.out_dir, args.timeout): spec
            for spec in selected
        }
        for fut in as_completed(future_map):
            res = fut.result()
            results_by_index[res.spec.index] = res
            dims = f"{res.actual_size[0]}x{res.actual_size[1]}" if res.actual_size else "n/a"
            luma = f"{res.mean_luma:.1f}" if res.mean_luma is not None else "n/a"
            std = (
                f"({res.rgb_stddev[0]:.1f},{res.rgb_stddev[1]:.1f},{res.rgb_stddev[2]:.1f})"
                if res.rgb_stddev is not None
                else "n/a"
            )
            tag = "OK" if res.ok else "FAIL"
            print(
                f"  [{tag:4s}] {res.spec.index:02d} {res.spec.filename} "
                f"({res.elapsed_sec:.2f}s) dims={dims} luma={luma} std={std}"
            )
            if res.warnings:
                for w in res.warnings:
                    print(f"         WARN: {w}")
            if res.error:
                print(f"         ERR:  {res.error}")

    total_sec = time.monotonic() - t_start
    passed = sum(1 for r in results_by_index.values() if r.ok)
    failed = len(results_by_index) - passed
    print(f"\nCapture finished in {total_sec:.2f}s: {passed} passed, {failed} failed.")

    if not args.skip_contact_sheets:
        sheets = [
            build_contact_sheet(
                "7ZLAF Studio V6 — Themes, Responsive & 200% Scale (01–10)",
                SHOT_SPECS[0:10],
                args.out_dir,
                SHEET_1_THEMES,
                results_by_index,
                cols=2,
            ),
            build_contact_sheet(
                "7ZLAF Studio V6 — Art Tints, States, Organise & Album Mode (11–17)",
                SHOT_SPECS[10:17],
                args.out_dir,
                SHEET_2_TINTS,
                results_by_index,
                cols=2,
            ),
            build_contact_sheet(
                "7ZLAF Studio V6 — Workspace Pages & Manual Online Search (18–23)",
                SHOT_SPECS[17:23],
                args.out_dir,
                SHEET_3_PAGES,
                results_by_index,
                cols=2,
            ),
            build_contact_sheet(
                "7ZLAF Studio V6 — Settings All 9 Tabs (24–32)",
                SHOT_SPECS[23:32],
                args.out_dir,
                SHEET_4_SETTINGS,
                results_by_index,
                cols=3,
                thumb_w=560,
                thumb_h=374,
            ),
            build_contact_sheet(
                "7ZLAF Studio V6 — Dialogs, Mini Player & Fullscreen (33–42)",
                SHOT_SPECS[32:42],
                args.out_dir,
                SHEET_5_DIALOGS,
                results_by_index,
                cols=2,
            ),
        ]
        for idx, sheet_path in enumerate(sheets, start=1):
            print(f"Contact sheet {idx}: {sheet_path}")

    if args.copy_brain_dir is not None:
        copied = copy_to_brain_dir(args.copy_brain_dir, args.out_dir, SHOT_SPECS)
        print(f"Copied {len(copied)} file(s) to brain dir: {args.copy_brain_dir}")
        for p in copied:
            print(f"  - {p}")

    return 0 if failed == 0 else 1


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Parallel V6 Slint screenshot capture, validation, and contact-sheet generator.",
    )
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument(
        "--dry-run",
        action="store_true",
        help="Print the 42 specs and check Python/Pillow/paths without launching the executable.",
    )
    mode.add_argument(
        "--capture",
        action="store_true",
        help="Run parallel screenshot capture, validation, PNG conversion, and contact sheets.",
    )
    parser.add_argument(
        "--exe",
        type=Path,
        default=DEFAULT_EXE,
        help=f"Path to 7ZLAF-Studio.exe (default: {DEFAULT_EXE}).",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=DEFAULT_OUT_DIR,
        help=f"Output directory for PNGs and contact sheets (default: {DEFAULT_OUT_DIR}).",
    )
    parser.add_argument(
        "--workers",
        type=int,
        default=DEFAULT_WORKERS,
        help=f"Max parallel capture subprocesses (default: {DEFAULT_WORKERS}).",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_TIMEOUT_SEC,
        help=f"Per-screenshot subprocess timeout in seconds (default: {DEFAULT_TIMEOUT_SEC:.0f}).",
    )
    parser.add_argument(
        "--only",
        action="append",
        default=None,
        metavar="SUBSTR",
        help="Capture only screenshots whose filename contains SUBSTR (case-insensitive; repeatable).",
    )
    parser.add_argument(
        "--skip-contact-sheets",
        action="store_true",
        help="Skip regenerating the five labeled contact sheets.",
    )
    parser.add_argument(
        "--copy-brain-dir",
        type=Path,
        default=None,
        metavar="PATH",
        help="Copy contact sheets and key PNG shots into PATH after capture.",
    )
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    args = parse_args(argv)
    selected = filter_specs(SHOT_SPECS, args.only)
    if args.dry_run:
        return run_dry_run(args, selected)
    return run_capture(args, selected)


if __name__ == "__main__":
    raise SystemExit(main())
