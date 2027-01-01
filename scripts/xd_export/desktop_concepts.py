"""Concept A–D UI layout exploration artboards for the 7ZLAF Studio Adobe XD export.

Exported by `build_desktop_concept_artboards()` (4 artboards, 1600x900,
category "06 - UI Layout Concepts"):
  - 31a-concept-a-library-first  ("Concept A - Library-first")
  - 31b-concept-b-artwork-hero   ("Concept B - Artwork hero")
  - 31c-concept-c-studio-console ("Concept C - Studio console")
  - 31d-concept-d-glass-cards    ("Concept D - Glass cards")

Every visual element is constructed natively from Adobe XD scenegraph primitives
(Rect, ImageRect, Circle, Line, Path, Text, Group) using the real project logo
and Lossless Horizons cover art assets. Reference mockup screenshots are never
embedded.
"""

from __future__ import annotations

import math
from typing import Any

from .icons import make_icon
from .scene import (
    APP_LOGO_PATH,
    Artboard,
    Blur,
    Circle,
    DEMO_COVER_ART_PATH,
    DropShadow,
    GradientStop,
    Group,
    ImageRect,
    Line,
    LinearGradient,
    Path,
    RadialGradient,
    Rect,
    Text,
)
from .theme_tokens import (
    DARK_THEME,
    aero_shaft_gradient,
    make_badge,
    make_input_box,
    make_panel_card,
    make_progress_bar,
    make_rect_button,
    make_slider,
    soft_shadow,
)

# ---------------------------------------------------------------------------
# Unified sample metadata ("Lossless Horizons" — matches b5 player)
# ---------------------------------------------------------------------------

CATEGORY_CONCEPTS = "06 - UI Layout Concepts"
APP_VERSION = "0.0.6.2-b5"
TAGLINE = "Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF"
DEMO_ALBUM = "Lossless Horizons"
DEMO_ARTIST = "7ZLAF Studio Ensemble"
DEMO_TRACK = "03 - Prism Contiguity"
DEMO_TRACK_SHORT = "Prism Contiguity"
DEMO_TRACK_COUNT = "Track 3 / 6"
DEMO_TIME = "0:10 / 0:27"
DEMO_PROGRESS = 10.0 / 27.0
DEMO_CODEC = "7ZLAF v6"
DEMO_FORMAT = "16-bit / 44.1 kHz · Stereo"
DEMO_DEVICE = "Headphones (Realtek USB Audio)"

EQ_BAND_CAPTIONS = ("31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k")
EQ_BAND_DEMO_NORMS = (0.58, 0.65, 0.54, 0.46, 0.50, 0.52, 0.60, 0.66, 0.58, 0.54)

# (num, title, duration, size_mb)
LOSSLESS_HORIZONS_ROWS: list[tuple[str, str, str, str]] = [
    ("01", "Overture in Cobalt Glass", "0:04", "3.4 MB"),
    ("02", "Signal Over the Horizon", "0:05", "4.2 MB"),
    ("03", "Prism Contiguity", "0:05", "4.3 MB"),
    ("04", "Nocturne for Gapless Streams", "0:04", "3.5 MB"),
    ("05", "True-Peak Horizon", "0:05", "4.1 MB"),
    ("06", "Lead-Out Verification", "0:04", "3.6 MB"),
]

# Queue order puts currently playing track 03 first.
QUEUE_ORDER_INDICES = (2, 3, 4, 5, 0, 1)

CONCEPT_SLUGS = {
    "A": "31a-concept-a-library-first",
    "B": "31b-concept-b-artwork-hero",
    "C": "31c-concept-c-studio-console",
    "D": "31d-concept-d-glass-cards",
    "E": "31e-concept-e-wmp11-gloss",
    "F": "31f-concept-f-wmp11-library",
    "G": "31g-concept-g-wmp-visualization",
    "H": "31h-concept-h-aero-glass",
    "I": "31i-concept-i-library-main-wmp11-gloss",
    "J": "31j-concept-j-library-clean",
    "K": "31k-concept-k-practical-library",
    "L": "31l-concept-l-two-pane",
    "M": "31m-concept-m-track-table",
    "N": "31n-concept-n-fluent-dark",
    "O": "31o-concept-o-aero-library",
    "P": "31p-concept-p-aero-two-pane",
    "Q": "31q-concept-q-aero-current-plus-library",
    "R": "31r-concept-r-aero-library-strip",
    "U": "31u-concept-u-dark-art-tint",
    "V": "31v-concept-v-light-art-tint",
    "Btn": "31w-button-style-sheet-wmp-art-tint",
}

NAV_ITEMS: list[tuple[str, str, str, str | None]] = [
    ("Player", "music_player", "player", None),
    ("Queue", "play_queue", "queue", "03-play-queue"),
    ("CD ripper", "cd_ripper", "cd_ripper", "04-cd-ripper"),
    ("Single track", "single_track", "single_track", "05-single-track"),
    ("Batch converter", "batch_converter", "batch_converter", "06-batch-converter"),
    ("Metadata", "metadata", "metadata", "07-metadata-editor"),
]

# Palette accents specific to the dark navy glass / cyan concepts.
_CYAN = "#8ed7ff"
_CYAN_BRIGHT = "#5ed2ff"
_CYAN_DEEP = "#0c6eb8"
_CYAN_GLOW = "#27a9eb"
_GLASS_BG = "#0f202e"
_GLASS_ALT = "#14293a"
_GLASS_BORDER = "#3d6a87"
_GLASS_BORDER_SOFT = "#2a4c63"
_TEXT_PRI = "#e8f4fc"
_TEXT_SEC = "#9ec2d8"
_TEXT_DIM = "#6d93ab"
_AMBER = "#d9a760"
_OK_GREEN = "#6ec8a0"


# ---------------------------------------------------------------------------
# Shared vector helpers
# ---------------------------------------------------------------------------

def _deep_navy_bg(name: str, w: float, h: float) -> list[Any]:
    """Deep navy atmospheric background with diagonal Aero sheen."""
    bg_grad = LinearGradient(
        135.0,
        [
            GradientStop(0.0, "#08141f"),
            GradientStop(0.45, "#0f2436"),
            GradientStop(1.0, "#091723"),
        ],
    )
    halo = RadialGradient(
        [
            GradientStop(0.0, "#1c5a82", 0.34),
            GradientStop(0.55, "#0f324d", 0.14),
            GradientStop(1.0, "#08141f", 0.0),
        ],
        cx=0.42,
        cy=0.22,
        r=0.58,
    )
    halo_r = RadialGradient(
        [
            GradientStop(0.0, "#24507a", 0.24),
            GradientStop(1.0, "#08141f", 0.0),
        ],
        cx=0.86,
        cy=0.45,
        r=0.46,
    )
    return [
        Rect(f"{name} Base BG", 0, 0, w, h, fill=bg_grad),
        Rect(f"{name} Cyan Halo", 0, 0, w, h, fill=halo),
        Rect(f"{name} Right Halo", 0, 0, w, h, fill=halo_r),
        Rect(f"{name} Aero Shaft", 0, 0, w, h, fill=aero_shaft_gradient(DARK_THEME), opacity=0.42),
    ]


def _make_glass_card(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    radius: float = 10.0,
    fill: str = _GLASS_BG,
    fill_alpha: float = 0.78,
    border: str = _GLASS_BORDER,
    border_width: float = 1.0,
    blur: Blur | None = None,
    shadow: DropShadow | None = None,
    highlight_alpha: float = 0.30,
) -> Group:
    """Translucent dark navy glass panel with top specular edge highlight."""
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Fill",
                0,
                0,
                w,
                h,
                fill=fill,
                fill_alpha=fill_alpha,
                stroke=border,
                stroke_width=border_width,
                radius=radius,
                blur=blur,
                shadow=shadow or soft_shadow(0.34, 14.0, 4.0),
            ),
            Line(
                f"{name} Top Edge",
                radius + 2.0,
                1.0,
                w - radius - 2.0,
                1.0,
                stroke=_CYAN,
                stroke_width=0.8,
                opacity=highlight_alpha,
            ),
        ],
    )


def _make_pill(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    label: str,
    *,
    fill: Any = "#142a3c",
    fill_alpha: float = 0.9,
    border: str | None = _GLASS_BORDER,
    border_width: float = 1.0,
    fg: str = _TEXT_PRI,
    font_size: float = 10.5,
    bold: bool = False,
    icon_name: str | None = None,
    radius: float | None = None,
    shadow: DropShadow | None = None,
    link_to: str | None = None,
    glow: bool = False,
) -> Group:
    r = h / 2.0 if radius is None else radius
    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            w,
            h,
            fill=fill,
            fill_alpha=fill_alpha,
            stroke=border,
            stroke_width=border_width,
            radius=r,
            shadow=(
                DropShadow(0.0, 0.0, 12.0, _CYAN_GLOW, 0.42)
                if glow
                else shadow
            ),
        )
    ]
    if icon_name:
        ix = 10.0 if len(label) > 0 else (w - 14.0) / 2.0
        children.append(make_icon(icon_name, ix, (h - 14.0) / 2.0, size=14.0, color=fg))
        if label:
            children.append(
                Text(
                    f"{name} Text",
                    ix + 20.0,
                    (h - font_size) / 2.0 - 0.8,
                    label,
                    font_size=font_size,
                    color=fg,
                    font_weight="SemiBold" if bold else "Regular",
                    width=max(12.0, w - ix - 26.0),
                )
            )
    else:
        children.append(
            Text(
                f"{name} Text",
                6.0,
                (h - font_size) / 2.0 - 0.8,
                label,
                font_size=font_size,
                color=fg,
                font_weight="SemiBold" if bold else "Regular",
                align="center",
                width=max(10.0, w - 12.0),
            )
        )
    return Group(name, x, y, children, link_to=link_to)


def _active_nav_gradient() -> LinearGradient:
    return LinearGradient(
        90.0,
        [
            GradientStop(0.0, "#1574b8"),
            GradientStop(0.55, "#195a88"),
            GradientStop(1.0, "#133a57"),
        ],
    )


def _make_concept_switcher(name: str, x: float, y: float, active_key: str) -> Group:
    """Compact 2-row micro-pill switcher linking to b5 Player and all 20 other concept/sheet boards (A–R, U, V, Btn)."""
    children: list[Any] = [
        Rect(
            f"{name} Track",
            0,
            0,
            190.0,
            24.0,
            fill="#0a1621",
            fill_alpha=0.88,
            stroke=_GLASS_BORDER_SOFT,
            stroke_width=1.0,
            radius=6.0,
        )
    ]

    def _add_row(ry: float, row_items: list[tuple[str, float, str | None]], start_x: float, first_gap: float) -> None:
        cx = start_x
        for idx, (label, seg_w, target) in enumerate(row_items):
            is_cur = label == active_key
            pill_children: list[Any] = [
                Rect(
                    f"{name} {label} BG",
                    0,
                    0,
                    seg_w,
                    9.8,
                    fill=_CYAN_DEEP if is_cur else "#122433",
                    fill_alpha=1.0 if is_cur else 0.0,
                    stroke=_CYAN if is_cur else None,
                    stroke_width=0.9 if is_cur else 0.0,
                    radius=3.5,
                ),
                Text(
                    f"{name} {label} Text",
                    0.0,
                    0.6,
                    label,
                    font_size=7.1,
                    color="#ffffff" if is_cur else _TEXT_SEC,
                    font_weight="SemiBold" if is_cur else "Regular",
                    align="center",
                    width=seg_w,
                ),
            ]
            children.append(Group(f"{name} {label}", cx, ry, pill_children, link_to=target))
            cx += seg_w + (first_gap if idx == 0 else 0.8)

    row1: list[tuple[str, float, str | None]] = [("b5", 18.4, "01-music-player-dark")]
    for key in ("A", "B", "C", "D", "E", "F", "G", "H", "I", "J"):
        row1.append((key, 15.6, None if active_key == key else CONCEPT_SLUGS[key]))
    row2: list[tuple[str, float, str | None]] = [
        (key, 15.6, None if active_key == key else CONCEPT_SLUGS[key])
        for key in ("K", "L", "M", "N", "O", "P", "Q", "R", "U", "V")
    ]
    row2.append(("Btn", 20.6, None if active_key == "Btn" else CONCEPT_SLUGS["Btn"]))
    _add_row(1.5, row1, 2.8, 1.0)
    _add_row(12.6, row2, 2.8, 0.8)
    return Group(name, x, y, children)


def _make_glowing_pause_orb(name: str, cx: float, cy: float, size: float = 52.0) -> Group:
    """Signature cyan luminous pause orb shared across all 4 concepts."""
    r = size / 2.0
    face = RadialGradient(
        [
            GradientStop(0.0, "#b8ecff"),
            GradientStop(0.32, "#3db9f5"),
            GradientStop(0.72, "#0e6eb8"),
            GradientStop(1.0, "#083e6d"),
        ],
        cx=0.5,
        cy=0.35,
        r=0.72,
    )
    return Group(
        name,
        cx - r,
        cy - r,
        [
            Circle(
                f"{name} Outer Halo",
                r,
                r,
                r + 6.0,
                fill=_CYAN_GLOW,
                fill_alpha=0.18,
                stroke=_CYAN,
                stroke_width=0.9,
                opacity=0.65,
            ),
            Circle(
                f"{name} Core",
                r,
                r,
                r,
                fill=face,
                stroke=_CYAN,
                stroke_width=1.6,
                shadow=DropShadow(0.0, 0.0, 16.0, _CYAN_GLOW, 0.55),
            ),
            Rect(
                f"{name} Gloss",
                r * 0.34,
                r * 0.16,
                r * 1.32,
                r * 0.54,
                fill="#ffffff",
                fill_alpha=0.28,
                radius=r * 0.27,
            ),
            make_icon("pause", (size - size * 0.36) / 2.0, (size - size * 0.36) / 2.0, size=size * 0.36, color="#f4fbff"),
        ],
    )


def _make_mini_eq_bars(name: str, x: float, y: float, h: float = 14.0, color: str = _CYAN_BRIGHT) -> Group:
    heights = (0.45, 0.92, 0.62, 0.80)
    children: list[Any] = []
    for i, frac in enumerate(heights):
        bh = max(3.0, h * frac)
        children.append(
            Rect(
                f"{name} B{i + 1}",
                i * 4.2,
                h - bh,
                2.8,
                bh,
                fill=color,
                radius=1.0,
            )
        )
    return Group(name, x, y, children)


def _make_waveform(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    num_bars: int = 64,
    progress: float = DEMO_PROGRESS,
    symmetric: bool = True,
    show_thumb: bool = True,
    show_line: bool = False,
    seed: int = 7,
) -> Group:
    """Native vector bar waveform scrubber."""
    children: list[Any] = []
    step = w / float(num_bars)
    bar_w = max(1.8, step * 0.56)
    mid_y = h / 2.0
    played_grad = LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#a8e6ff"),
            GradientStop(0.5, "#3eb9f5"),
            GradientStop(1.0, "#85dcff"),
        ],
    )
    for i in range(num_bars):
        t = i / max(1, num_bars - 1)
        amp = (
            0.30
            + 0.42 * abs(math.sin(t * 14.0 + seed * 0.7))
            + 0.24 * abs(math.cos(t * 31.0 - seed * 0.3))
        )
        # Gentle intro/outro taper
        env = 0.48 + 0.52 * math.sin(min(1.0, max(0.0, t)) * math.pi)
        amp = max(0.12, min(0.96, amp * (0.65 + 0.35 * env)))
        played = t <= progress
        bx = i * step + (step - bar_w) / 2.0
        if symmetric:
            bh = max(4.0, h * amp)
            by = mid_y - bh / 2.0
        else:
            bh = max(4.0, (h - 4.0) * amp)
            by = h - bh
        children.append(
            Rect(
                f"{name} Bar {i + 1}",
                bx,
                by,
                bar_w,
                bh,
                fill=played_grad if played else "#345b75",
                fill_alpha=0.96 if played else 0.58,
                radius=bar_w / 2.0,
            )
        )
    if show_line:
        ly = mid_y if symmetric else h - 1.5
        children.append(Line(f"{name} Base Line", 0, ly, w, ly, stroke="#294c64", stroke_width=1.0, opacity=0.8))
        children.append(Line(f"{name} Play Line", 0, ly, w * progress, ly, stroke=_CYAN_BRIGHT, stroke_width=2.0))
    if show_thumb:
        px = w * progress
        children.append(
            Line(
                f"{name} Playhead",
                px,
                0,
                px,
                h,
                stroke=_CYAN,
                stroke_width=1.5,
                opacity=0.85,
            )
        )
        children.append(
            Circle(
                f"{name} Thumb",
                px,
                mid_y if symmetric else h - 2.0,
                6.0,
                fill="#ffffff",
                stroke=_CYAN_BRIGHT,
                stroke_width=2.0,
                shadow=DropShadow(0.0, 0.0, 8.0, _CYAN_GLOW, 0.65),
            )
        )
    return Group(name, x, y, children)


def _make_eq_bank(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    thumb_size: float = 10.5,
    groove_w: float = 3.5,
) -> Group:
    """10-band vertical amber equalizer sliders (`31..16k`)."""
    children: list[Any] = []
    n = len(EQ_BAND_CAPTIONS)
    col_w = w / float(n)
    slider_h = max(48.0, h - 22.0)
    for idx, (cap, norm) in enumerate(zip(EQ_BAND_CAPTIONS, EQ_BAND_DEMO_NORMS)):
        sx = idx * col_w
        children.append(
            make_slider(
                f"{name} Band {cap}",
                sx + (col_w - 18.0) / 2.0,
                0.0,
                18.0,
                slider_h,
                norm,
                DARK_THEME,
                vertical=True,
                fill_color=_AMBER,
                thumb_size=thumb_size,
                groove_thickness=groove_w,
            )
        )
        children.append(
            Text(
                f"{name} Cap {cap}",
                sx,
                slider_h + 3.0,
                cap,
                font_size=10.0,
                color=_TEXT_SEC,
                align="center",
                width=col_w,
            )
        )
    return Group(name, x, y, children)


def _make_window_controls(name: str, x: float, y: float) -> Group:
    return Group(
        name,
        x,
        y,
        [
            Line(f"{name} Min", 0, 7, 10, 7, stroke=_TEXT_SEC, stroke_width=1.2),
            Rect(f"{name} Max", 26, 2, 10, 9, fill=None, stroke=_TEXT_SEC, stroke_width=1.2, radius=1.0),
            Line(f"{name} Close1", 52, 2, 61, 11, stroke=_TEXT_SEC, stroke_width=1.3),
            Line(f"{name} Close2", 61, 2, 52, 11, stroke=_TEXT_SEC, stroke_width=1.3),
        ],
    )


# ---------------------------------------------------------------------------
# Procedural Album Covers for Concept A Carousel (Cards 2–5)
# ---------------------------------------------------------------------------

def _procedural_cover_midnight_static(name: str, w: float, h: float) -> Group:
    """Indigo night sky, crescent moon, star dot matrix, wireframe grid, ridges."""
    sky = LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#0b1430"),
            GradientStop(0.55, "#1b2852"),
            GradientStop(1.0, "#0d1b38"),
        ],
    )
    children: list[Any] = [
        Rect(f"{name} Sky", 0, 0, w, h, fill=sky, radius=8.0),
        # Crescent moon
        Circle(f"{name} Moon Outer", w * 0.30, h * 0.28, w * 0.14, fill="#c9ddff", fill_alpha=0.92),
        Circle(f"{name} Moon Cut", w * 0.34, h * 0.26, w * 0.13, fill="#121e42"),
    ]
    # Star dots
    for i in range(18):
        sx = w * (0.10 + ((i * 37) % 82) / 100.0)
        sy = h * (0.08 + ((i * 23) % 46) / 100.0)
        children.append(Circle(f"{name} Star {i}", sx, sy, 1.0 if i % 3 else 1.5, fill="#a8cbff", opacity=0.72))
    # Perspective wireframe grid floor
    hy = h * 0.66
    children.append(Rect(f"{name} Floor", 0, hy, w, h - hy, fill="#091229", radius=(0.0, 0.0, 8.0, 8.0)))
    for i in range(1, 6):
        gy = hy + (h - hy) * ((i / 6.0) ** 1.35)
        children.append(Line(f"{name} HGrid {i}", 0, gy, w, gy, stroke="#3f6eb8", stroke_width=0.7, opacity=0.45))
    for i in range(-3, 4):
        bx = w * 0.5 + i * (w * 0.22)
        children.append(Line(f"{name} VGrid {i + 4}", w * 0.5 + i * 8.0, hy, bx, h, stroke="#3f6eb8", stroke_width=0.7, opacity=0.45))
    # Mountain silhouette
    children.append(
        Path(
            f"{name} Ridge",
            0,
            h * 0.42,
            f"M 0 {h * 0.24} L {w * 0.22} {h * 0.12} L {w * 0.42} {h * 0.22} L {w * 0.68} {h * 0.04} L {w} {h * 0.20} L {w} {h * 0.26} L 0 {h * 0.26} Z",
            width=w,
            height=h * 0.26,
            viewbox_w=w,
            viewbox_h=h * 0.26,
            fill="#111a3b",
            stroke="#5a82c9",
            stroke_width=0.9,
        )
    )
    return Group(name, 0, 0, children)


def _procedural_cover_velvet_circuit(name: str, w: float, h: float) -> Group:
    """Teal-to-gold horizon, glowing amber sun, layered cyan/violet contour waves."""
    sky = LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#0b2f3f"),
            GradientStop(0.45, "#194d5c"),
            GradientStop(0.75, "#4c4a6b"),
            GradientStop(1.0, "#1d223f"),
        ],
    )
    sun = RadialGradient(
        [
            GradientStop(0.0, "#ffe49e"),
            GradientStop(0.55, "#f2a44c"),
            GradientStop(1.0, "#c85b46", 0.0),
        ]
    )
    children: list[Any] = [
        Rect(f"{name} Sky", 0, 0, w, h, fill=sky, radius=8.0),
        Circle(f"{name} Sun Halo", w * 0.56, h * 0.46, w * 0.24, fill=sun),
        Circle(f"{name} Sun Core", w * 0.56, h * 0.46, w * 0.12, fill="#ffd37d"),
    ]
    colors = ("#2bb3b8", "#3fd4c9", "#5c9ce6", "#8c6cd9", "#c062a6")
    for idx, col in enumerate(colors):
        base_y = h * (0.50 + idx * 0.085)
        pts = [f"M 0 {base_y:.1f}"]
        for s in range(1, 9):
            px = w * (s / 8.0)
            py = base_y + math.sin(s * 0.95 + idx * 1.1) * 10.0 - (idx % 2) * 3.0
            pts.append(f"L {px:.1f} {py:.1f}")
        pts.append(f"L {w:.1f} {h:.1f} L 0 {h:.1f} Z")
        children.append(
            Path(
                f"{name} Wave {idx}",
                0,
                0,
                " ".join(pts),
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                fill="#102533" if idx % 2 == 0 else "#1a223d",
                stroke=col,
                stroke_width=1.2,
                opacity=0.88,
            )
        )
    return Group(name, 0, 0, children)


def _procedural_cover_analog_dreams(name: str, w: float, h: float) -> Group:
    """Warm plum-to-peach-gold gradient with glowing vertical equalizer bars."""
    bg = LinearGradient(
        135.0,
        [
            GradientStop(0.0, "#472357"),
            GradientStop(0.52, "#9e5166"),
            GradientStop(1.0, "#e5a367"),
        ],
    )
    children: list[Any] = [Rect(f"{name} BG", 0, 0, w, h, fill=bg, radius=8.0)]
    bar_specs = [
        (0.28, "#7e57c2"),
        (0.46, "#ab62a8"),
        (0.72, "#d87a80"),
        (0.54, "#ef9869"),
        (0.84, "#ffd28a"),
        (0.62, "#f0996c"),
        (0.76, "#cf6c88"),
        (0.40, "#8c57b0"),
    ]
    n = len(bar_specs)
    pad = w * 0.14
    step = (w - 2.0 * pad) / n
    bw = step * 0.62
    for i, (frac, col) in enumerate(bar_specs):
        bh = h * 0.66 * frac
        children.append(
            Rect(
                f"{name} Eq {i}",
                pad + i * step + (step - bw) / 2.0,
                (h - bh) / 2.0,
                bw,
                bh,
                fill=col,
                fill_alpha=0.90,
                radius=bw / 2.0,
            )
        )
    return Group(name, 0, 0, children)


def _procedural_cover_northern_signal(name: str, w: float, h: float) -> Group:
    """Deep magenta-indigo sky, crescent moon, faceted pyramid peak, neon grid."""
    sky = LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#10103a"),
            GradientStop(0.50, "#381c6b"),
            GradientStop(0.85, "#6b2280"),
            GradientStop(1.0, "#1a0e36"),
        ],
    )
    children: list[Any] = [
        Rect(f"{name} Sky", 0, 0, w, h, fill=sky, radius=8.0),
        Circle(f"{name} Moon", w * 0.28, h * 0.27, w * 0.13, fill="#c48aff", fill_alpha=0.80),
        Circle(f"{name} Moon Cut", w * 0.32, h * 0.25, w * 0.12, fill="#1c1448"),
        # Neon floor grid
        Rect(f"{name} Floor", 0, h * 0.72, w, h * 0.28, fill="#120926", radius=(0.0, 0.0, 8.0, 8.0)),
    ]
    for i in range(1, 5):
        gy = h * 0.72 + h * 0.28 * (i / 5.0)
        children.append(Line(f"{name} HG {i}", 0, gy, w, gy, stroke="#b44cff", stroke_width=0.7, opacity=0.55))
    # Faceted geometric peaks
    children.append(
        Path(
            f"{name} Peak Left",
            0,
            0,
            f"M {w * 0.06} {h * 0.74} L {w * 0.50} {h * 0.24} L {w * 0.52} {h * 0.74} Z",
            width=w,
            height=h,
            viewbox_w=w,
            viewbox_h=h,
            fill="#281d66",
            stroke="#73c2ff",
            stroke_width=1.0,
        )
    )
    children.append(
        Path(
            f"{name} Peak Right",
            0,
            0,
            f"M {w * 0.50} {h * 0.24} L {w * 0.94} {h * 0.74} L {w * 0.52} {h * 0.74} Z",
            width=w,
            height=h,
            viewbox_w=w,
            viewbox_h=h,
            fill="#56228a",
            stroke="#d46cff",
            stroke_width=1.0,
        )
    )
    return Group(name, 0, 0, children)


# ---------------------------------------------------------------------------
# Concept A — Library-first (1600x900)
# ---------------------------------------------------------------------------

def _build_concept_a() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = _deep_navy_bg("CA", w, h)

    # 36px window titlebar
    children.append(
        Rect(
            "CA Titlebar BG",
            0,
            0,
            w,
            36.0,
            fill="#0a1621",
            fill_alpha=0.92,
            stroke=_GLASS_BORDER_SOFT,
            stroke_width=0.8,
        )
    )
    children.append(ImageRect("CA App Logo", 12, 7, 22, 22, APP_LOGO_PATH, radius=11.0))
    children.append(Text("CA Title App", 42, 9, "7ZLAF Studio", font_size=13.0, color=_TEXT_PRI, font_weight="Bold", width=110))
    children.append(Text("CA Title Ver", 136, 11, APP_VERSION, font_size=11.0, color=_CYAN, width=76))
    children.append(Line("CA Title Sep", 216, 10, 216, 26, stroke=_GLASS_BORDER, stroke_width=1.0, opacity=0.6))
    children.append(Text("CA Title Tag", 226, 11, TAGLINE, font_size=11.0, color=_TEXT_SEC, width=410))
    children.append(
        make_badge(
            "CA Concept Badge",
            664,
            7,
            262,
            22,
            "Concept A · Library-first — Concept-only",
            "#153147",
            _CYAN,
            _CYAN,
            font_size=10.5,
            bold=True,
            radius=11.0,
        )
    )
    children.append(_make_concept_switcher("CA Switcher", 1300, 6, "A"))
    children.append(_make_window_controls("CA WinBtns", 1516, 11))

    # Left Sidebar (~208px)
    sb_w = 208.0
    children.append(
        Rect(
            "CA Sidebar BG",
            0,
            36,
            sb_w,
            h - 64,
            fill="#0a1824",
            fill_alpha=0.88,
            stroke=_GLASS_BORDER_SOFT,
            stroke_width=1.0,
        )
    )
    # Centered logo + branding
    children.append(
        Circle(
            "CA Brand Glow",
            sb_w / 2.0,
            88,
            36.0,
            fill=RadialGradient(
                [
                    GradientStop(0.0, _CYAN_GLOW, 0.34),
                    GradientStop(1.0, _CYAN_GLOW, 0.0),
                ]
            ),
        )
    )
    children.append(ImageRect("CA Brand Logo", (sb_w - 58) / 2.0, 58, 58, 58, APP_LOGO_PATH, radius=29.0))
    children.append(Text("CA Brand Title", 12, 122, "7ZLAF Studio", font_size=17.0, color=_TEXT_PRI, font_weight="Bold", align="center", width=sb_w - 24))
    children.append(Text("CA Brand Sub", 12, 144, "LOSSLESS MUSIC", font_size=9.5, color=_CYAN, align="center", width=sb_w - 24))

    # 6 glowing nav pills
    ny = 180.0
    for label, icon_name, key, link in NAV_ITEMS:
        is_active = key == "player"
        children.append(
            _make_pill(
                f"CA Nav {label}",
                14.0,
                ny,
                sb_w - 28.0,
                38.0,
                label,
                fill=_active_nav_gradient() if is_active else "#112434",
                fill_alpha=1.0 if is_active else 0.0,
                border=_CYAN if is_active else None,
                border_width=1.2 if is_active else 0.0,
                fg="#ffffff" if is_active else _TEXT_SEC,
                font_size=13.0,
                bold=is_active,
                icon_name=icon_name,
                radius=8.0,
                glow=is_active,
                link_to=link,
            )
        )
        ny += 45.0

    # Settings row + bottom build status card
    children.append(
        _make_pill(
            "CA Nav Settings",
            14.0,
            678.0,
            sb_w - 28.0,
            34.0,
            "Settings",
            fill="#112434",
            fill_alpha=0.0,
            border=None,
            fg=_TEXT_SEC,
            font_size=12.5,
            icon_name="settings",
            radius=8.0,
            link_to="08-settings-appearance",
        )
    )
    children.append(
        _make_glass_card("CA Build Card", 12, 722, sb_w - 24, 134, radius=8.0, fill="#102230", fill_alpha=0.90, border=_GLASS_BORDER_SOFT)
    )
    children.append(Text("CA Build Title", 22, 734, "Native C11/C++23 build", font_size=11.0, color=_TEXT_PRI, font_weight="SemiBold", width=sb_w - 44))
    children.append(
        Text(
            "CA Build Desc",
            22,
            754,
            "Playback, direct CD, CTDB\nverify/repair, conversion,\nmetadata copy and\ndiagnostics connected.",
            font_size=9.5,
            color=_TEXT_SEC,
            width=sb_w - 44,
            line_height=14.0,
        )
    )
    children.append(make_progress_bar("CA Build Bar", 22, 838, sb_w - 44, 4.0, 0.24, DARK_THEME, fill_color=_CYAN_BRIGHT))

    # Center Pane (~944px)
    cx = 222.0
    cw = 942.0
    children.append(Text("CA Library Heading", cx, 50, "Library", font_size=26.0, color=_TEXT_PRI, font_weight="Bold", width=220))
    children.append(
        Text(
            "CA Library Sub",
            cx,
            82,
            "Browse albums, tracks and lossless sources  [Concept-only library browser]",
            font_size=11.0,
            color=_TEXT_SEC,
            width=460,
        )
    )
    # Search input, Grid/List toggle, [+ Add]
    children.append(
        make_input_box(
            "CA Search",
            cx + 468,
            58,
            298,
            32,
            "Search albums, artists, tracks... (Concept-only)",
            placeholder=True,
            theme=DARK_THEME,
            font_size=10.5,
        )
    )
    children.append(
        Rect("CA View Toggle BG", cx + 776, 58, 72, 32, fill="#112434", stroke=_GLASS_BORDER, stroke_width=1.0, radius=6.0)
    )
    children.append(Rect("CA View Grid Active", cx + 779, 61, 32, 26, fill=_CYAN_DEEP, stroke=_CYAN, stroke_width=0.9, radius=4.0))
    children.append(make_icon("music_player", cx + 788, 67, size=14.0, color="#ffffff"))
    children.append(make_icon("play_queue", cx + 822, 67, size=14.0, color=_TEXT_SEC))
    children.append(
        make_rect_button("CA Add Btn", cx + 858, 58, 84, 32, "+ Add", DARK_THEME, font_size=11.5)
    )

    # 5-album horizontal cover carousel
    albums = [
        (DEMO_ALBUM, DEMO_ARTIST, "2026 · 6 tracks · 7ZLAF v6", True, None),
        ("Midnight Static", "Various Artists", "2023 · 12 tracks · FLAC", False, _procedural_cover_midnight_static),
        ("Velvet Circuit", "Lumen Fields", "2024 · 8 tracks · 7ZLAF v6", False, _procedural_cover_velvet_circuit),
        ("Analog Dreams", "Neon Coast", "2022 · 10 tracks · WAV", False, _procedural_cover_analog_dreams),
        ("Northern Signal", "Auralis", "2023 · 9 tracks · FLAC", False, _procedural_cover_northern_signal),
    ]
    card_w = 178.0
    card_gap = 13.0
    card_y = 114.0
    for i, (title, artist, meta, selected, proc_fn) in enumerate(albums):
        ax = cx + i * (card_w + card_gap)
        card_children: list[Any] = [
            Rect(
                f"CA Alb {i} BG",
                0,
                0,
                card_w,
                218.0,
                fill="#142b3d" if selected else "#0e1d2a",
                fill_alpha=0.90,
                stroke=_CYAN if selected else _GLASS_BORDER_SOFT,
                stroke_width=1.8 if selected else 1.0,
                radius=10.0,
                shadow=(DropShadow(0.0, 0.0, 14.0, _CYAN_GLOW, 0.38) if selected else soft_shadow(0.28, 8.0, 3.0)),
            )
        ]
        cover_sz = card_w - 16.0
        if selected:
            card_children.append(ImageRect(f"CA Alb {i} Art", 8, 8, cover_sz, cover_sz * 0.88, DEMO_COVER_ART_PATH, radius=7.0))
            card_children.append(
                make_badge(
                    f"CA Alb {i} Selected",
                    cover_sz - 58,
                    14,
                    60,
                    18,
                    "Selected",
                    "#136fb3",
                    _CYAN,
                    "#ffffff",
                    font_size=9.5,
                    bold=True,
                    radius=9.0,
                )
            )
            card_children.append(
                Circle(
                    f"CA Alb {i} Play",
                    cover_sz - 12,
                    cover_sz * 0.88 - 10,
                    14.0,
                    fill="#0d2538",
                    fill_alpha=0.88,
                    stroke=_CYAN,
                    stroke_width=1.2,
                )
            )
            card_children.append(make_icon("play", cover_sz - 17, cover_sz * 0.88 - 16, size=12.0, color="#ffffff"))
        elif proc_fn is not None:
            art_grp = proc_fn(f"CA Alb {i} Proc", cover_sz, cover_sz * 0.88)
            art_grp.x = 8.0
            art_grp.y = 8.0
            card_children.append(art_grp)
            card_children.append(
                make_badge(
                    f"CA Alb {i} ConceptTag",
                    14,
                    cover_sz * 0.88 - 14,
                    92,
                    16,
                    "Concept-only tile",
                    "#0a1824",
                    _GLASS_BORDER,
                    _TEXT_SEC,
                    font_size=8.5,
                    bold=False,
                    radius=8.0,
                )
            )

        ty = cover_sz * 0.88 + 16.0
        card_children.append(Text(f"CA Alb {i} Title", 10, ty, title, font_size=12.5, color=_TEXT_PRI, font_weight="Bold", width=card_w - 20))
        card_children.append(Text(f"CA Alb {i} Artist", 10, ty + 18, artist, font_size=10.5, color=_TEXT_SEC, width=card_w - 20))
        card_children.append(Text(f"CA Alb {i} Meta", 10, ty + 34, meta, font_size=9.5, color=_TEXT_DIM, width=card_w - 20))
        children.append(Group(f"CA Album Card {i}", ax, card_y, card_children))

    # Divider below carousel
    children.append(Line("CA Carousel Div", cx, 348, cx + cw, 348, stroke=_GLASS_BORDER_SOFT, stroke_width=1.0, opacity=0.75))

    # Selected Album Detail header
    children.append(ImageRect("CA Detail Art", cx, 362, 108, 108, DEMO_COVER_ART_PATH, radius=8.0, stroke=_CYAN, stroke_width=1.2))
    children.append(Text("CA Detail Title", cx + 124, 370, DEMO_ALBUM, font_size=24.0, color=_TEXT_PRI, font_weight="Bold", width=360))
    children.append(Text("CA Detail Artist", cx + 124, 402, DEMO_ARTIST, font_size=13.5, color=_CYAN, width=320))
    children.append(
        Text(
            "CA Detail Meta",
            cx + 124,
            424,
            f"2026 · Lossless · {DEMO_CODEC} · {DEMO_FORMAT} · Gapless Album Container",
            font_size=11.0,
            color=_TEXT_SEC,
            width=480,
        )
    )
    children.append(Text("CA Detail Verified", cx + 124, 446, "✓ Verified artwork & tags", font_size=11.0, color=_CYAN, width=220))
    # Right side controls
    children.append(Text("CA Detail Count", cx + cw - 200, 368, f"{DEMO_TRACK_COUNT} · 0:27 total", font_size=11.5, color=_TEXT_PRI, align="right", width=200))
    children.append(Text("CA Detail Sort", cx + cw - 200, 392, "Sort: Track", font_size=11.0, color=_TEXT_SEC, align="right", width=200))
    children.append(
        _make_pill(
            "CA Play Album Btn",
            cx + cw - 270,
            434,
            126,
            34,
            "Play album",
            fill=_active_nav_gradient(),
            border=_CYAN,
            fg="#ffffff",
            font_size=12.0,
            bold=True,
            icon_name="play",
            radius=6.0,
            glow=True,
        )
    )
    children.append(
        make_rect_button("CA Add Queue Btn", cx + cw - 134, 434, 134, 34, "Add to queue", DARK_THEME, icon_name="play_queue", font_size=11.5)
    )

    # 6-row Lossless Horizons tracklist
    ty_hdr = 492.0
    children.append(Rect("CA Table Header BG", cx, ty_hdr, cw, 30.0, fill="#102130", stroke=_GLASS_BORDER_SOFT, stroke_width=0.8, radius=4.0))
    cols = [("#", 14, 34), ("Title", 62, 340), ("Duration", 430, 80), ("Format", 538, 100), ("Sample rate", 664, 96), ("Size", 790, 74)]
    for cname, off_x, c_width in cols:
        children.append(Text(f"CA Col {cname}", cx + off_x, ty_hdr + 8, cname, font_size=11.0, color=_TEXT_SEC, font_weight="SemiBold", width=c_width))
    children.append(_make_mini_eq_bars("CA Col EQ", cx + cw - 34, ty_hdr + 8, h=13.0, color=_TEXT_SEC))

    row_h = 52.0
    for idx, (num, title, dur, size_str) in enumerate(LOSSLESS_HORIZONS_ROWS):
        ry = ty_hdr + 36.0 + idx * (row_h + 4.0)
        is_active = num == "03"
        row_children: list[Any] = [
            Rect(
                f"CA Row {num} BG",
                0,
                0,
                cw,
                row_h,
                fill="#18476a" if is_active else "#0e1d2b",
                fill_alpha=0.82 if is_active else (0.58 if idx % 2 else 0.40),
                stroke=_CYAN if is_active else _GLASS_BORDER_SOFT,
                stroke_width=1.4 if is_active else 0.6,
                radius=6.0,
                shadow=(DropShadow(0.0, 0.0, 12.0, _CYAN_GLOW, 0.35) if is_active else None),
            )
        ]
        if is_active:
            row_children.append(Rect(f"CA Row {num} Accent Bar", 0, 6, 4.0, row_h - 12, fill=_CYAN_BRIGHT, radius=2.0))
            row_children.append(_make_mini_eq_bars(f"CA Row {num} EQ", 12, 19, h=14.0, color=_CYAN_BRIGHT))
            row_children.append(Text(f"CA Row {num} Num", 32, 18, num, font_size=12.5, color=_CYAN, font_weight="Bold", width=26))
        else:
            row_children.append(Text(f"CA Row {num} Num", 16, 18, num, font_size=12.0, color=_TEXT_DIM, width=32))
        row_children.append(
            Text(
                f"CA Row {num} Title",
                62,
                17,
                title,
                font_size=13.5,
                color="#ffffff" if is_active else _TEXT_PRI,
                font_weight="SemiBold" if is_active else "Regular",
                width=350,
            )
        )
        if is_active:
            row_children.append(make_icon("volume", 392, 19, size=14.0, color=_CYAN))
        row_children.append(Text(f"CA Row {num} Dur", 430, 18, dur, font_size=12.0, color=_TEXT_PRI if is_active else _TEXT_SEC, width=70))
        row_children.append(
            make_badge(
                f"CA Row {num} Fmt",
                532,
                15,
                84,
                22,
                DEMO_CODEC,
                "#15364f" if is_active else "#112433",
                _CYAN if is_active else _GLASS_BORDER_SOFT,
                _CYAN if is_active else _TEXT_SEC,
                font_size=10.0,
                bold=is_active,
                radius=4.0,
            )
        )
        row_children.append(Text(f"CA Row {num} SR", 664, 18, "44.1 kHz", font_size=12.0, color=_TEXT_PRI if is_active else _TEXT_SEC, width=90))
        row_children.append(Text(f"CA Row {num} Size", 790, 18, size_str, font_size=12.0, color=_TEXT_PRI if is_active else _TEXT_SEC, width=70))
        row_children.append(
            Path(
                f"CA Row {num} Heart",
                cw - 36,
                18,
                "M 8 14 C 8 14 1.5 9.5 1.5 5.2 C 1.5 2.7 3.5 1 5.6 1 C 6.9 1 7.6 1.7 8 2.6 C 8.4 1.7 9.1 1 10.4 1 C 12.5 1 14.5 2.7 14.5 5.2 C 14.5 9.5 8 14 8 14 Z",
                width=15.0,
                height=14.0,
                viewbox_w=16.0,
                viewbox_h=15.0,
                fill=_CYAN_BRIGHT if is_active else None,
                stroke=_CYAN if is_active else _TEXT_DIM,
                stroke_width=1.2,
            )
        )
        children.append(Group(f"CA Track Row {num}", cx, ry, row_children))

    # Right column (~408px)
    rx = 1178.0
    rw = 408.0
    # Top Now Playing card
    children.append(_make_glass_card("CA Now Playing Card", rx, 48, rw, 602, radius=12.0, fill="#102130", fill_alpha=0.84))
    children.append(Text("CA NP Title", rx + 18, 62, "Now Playing", font_size=14.0, color=_TEXT_PRI, font_weight="SemiBold", width=130))
    children.append(
        make_badge("CA NP Album Pill", rx + rw - 156, 60, 114, 22, DEMO_ALBUM, "#122636", _GLASS_BORDER, _TEXT_SEC, font_size=10.0, bold=False, radius=11.0)
    )
    children.append(Text("CA NP More", rx + rw - 34, 59, "•••", font_size=13.0, color=_TEXT_SEC, width=24))
    art_sz = 308.0
    art_x = rx + (rw - art_sz) / 2.0
    children.append(ImageRect("CA NP Cover", art_x, 94, art_sz, art_sz, DEMO_COVER_ART_PATH, radius=12.0, stroke=_CYAN, stroke_width=1.4, shadow=soft_shadow(0.45, 18.0, 6.0)))
    children.append(
        make_badge(
            "CA NP Overlay Pill",
            art_x + 12,
            94 + art_sz - 34,
            122,
            22,
            f"{DEMO_CODEC} · Gapless",
            "#0b1a26",
            _CYAN,
            _TEXT_PRI,
            font_size=10.0,
            bold=True,
            radius=11.0,
        )
    )
    children.append(Text("CA NP Track", rx + 18, 418, DEMO_TRACK, font_size=19.5, color=_TEXT_PRI, font_weight="Bold", width=rw - 36))
    children.append(Text("CA NP Artist", rx + 18, 444, DEMO_ARTIST, font_size=12.5, color=_TEXT_SEC, width=rw - 36))
    children.append(Text("CA NP AlbumLine", rx + 18, 462, f"{DEMO_ALBUM} ({DEMO_TRACK_COUNT})", font_size=11.5, color=_TEXT_DIM, width=rw - 36))
    children.append(_make_waveform("CA NP Waveform", rx + 18, 486, rw - 36, 46, num_bars=58, progress=DEMO_PROGRESS, symmetric=True))
    children.append(Text("CA NP T0", rx + 18, 536, "0:10", font_size=10.5, color=_CYAN, width=50))
    children.append(Text("CA NP Trem", rx + rw / 2 - 25, 536, "-0:17", font_size=10.5, color=_TEXT_DIM, align="center", width=50))
    children.append(Text("CA NP Tend", rx + rw - 68, 536, "0:27", font_size=10.5, color=_TEXT_SEC, align="right", width=50))
    # Transport row
    children.append(_make_pill("CA NP Shuffle", rx + 18, 571, 96, 26, "Shuffle: Off", border=_GLASS_BORDER_SOFT, fg=_TEXT_SEC, font_size=9.5, icon_name="shuffle", radius=13.0))
    children.append(make_icon("prev", rx + 124, 576, size=16.0, color=_TEXT_PRI))
    children.append(_make_glowing_pause_orb("CA NP Pause Orb", rx + rw / 2.0, 584, size=48.0))
    children.append(make_icon("next", rx + rw - 140, 576, size=16.0, color=_TEXT_PRI))
    children.append(_make_pill("CA NP Loop", rx + rw - 100, 571, 82, 26, "Loop: Off", border=_GLASS_BORDER_SOFT, fg=_TEXT_SEC, font_size=9.5, icon_name="loop", radius=13.0))
    # Volume row cleanly below pause orb halo
    children.append(make_icon("volume", rx + 20, 625, size=13.0, color=_TEXT_SEC))
    children.append(Text("CA NP VolLbl", rx + 38, 625, "Volume", font_size=10.0, color=_TEXT_SEC, width=44))
    children.append(make_slider("CA NP Vol", rx + 86, 623, rw - 106, 16, 0.72, DARK_THEME, fill_color=_CYAN_BRIGHT, thumb_size=10.5, groove_thickness=3.5))

    # Bottom Output + mini Visualizer card
    children.append(_make_glass_card("CA Output Card", rx, 662, rw, 196, radius=12.0, fill="#102130", fill_alpha=0.84))
    children.append(make_icon("music_player", rx + 18, 675, size=15.0, color=_CYAN))
    children.append(Text("CA Out Title", rx + 40, 674, "Output", font_size=13.5, color=_TEXT_PRI, font_weight="SemiBold", width=120))
    children.append(Text("CA Out Shared", rx + rw - 82, 675, "Shared", font_size=11.0, color=_CYAN, align="right", width=64))
    children.append(Text("CA Out Device", rx + 18, 700, DEMO_DEVICE, font_size=12.0, color=_TEXT_PRI, width=rw - 36))
    children.append(Text("CA Out Sub", rx + 18, 717, "(Windows) · WASAPI Shared", font_size=10.5, color=_TEXT_DIM, width=rw - 36))
    children.append(make_badge("CA Out ModeBadge", rx + 18, 739, 108, 22, "WASAPI Shared", "#15364f", _CYAN, _CYAN, font_size=10.0, bold=True, radius=4.0))
    children.append(make_badge("CA Out FmtBadge", rx + 134, 739, 168, 22, DEMO_FORMAT, "#102333", _GLASS_BORDER_SOFT, _TEXT_PRI, font_size=10.0, bold=False, radius=4.0))
    children.append(Line("CA Out Div", rx + 18, 770, rx + rw - 18, 770, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8, opacity=0.75))
    children.append(Text("CA Vis Title", rx + 18, 778, "Visualizer", font_size=11.5, color=_TEXT_SEC, font_weight="SemiBold", width=120))
    children.append(Text("CA Vis Blur", rx + rw - 140, 779, "Simulated blur: 8 px", font_size=9.5, color=_TEXT_DIM, align="right", width=122))
    # Mini 24-bar FFT spectrum
    bar_n = 24
    bx0 = rx + 18
    bw_tot = rw - 36
    b_step = bw_tot / bar_n
    for i in range(bar_n):
        frac = 0.20 + 0.72 * abs(math.sin(i * 0.45 + 0.5)) * (1.0 - 0.35 * (i / bar_n))
        bh = 46.0 * frac
        children.append(
            Rect(
                f"CA MiniSpec {i}",
                bx0 + i * b_step + 1.5,
                846.0 - bh,
                b_step - 3.5,
                bh,
                fill=LinearGradient(180.0, [GradientStop(0.0, _CYAN), GradientStop(1.0, "#126099")]),
                radius=1.5,
            )
        )

    # Bottom 28px status bar
    children.append(Rect("CA Status BG", 0, h - 28, w, 28, fill="#091520", fill_alpha=0.94, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8))
    children.append(Circle("CA Status Dot", 16, h - 14, 3.8, fill=_OK_GREEN))
    children.append(Text("CA Status L", 26, h - 20, f"Ready   |   Found 1 optical drive; monitoring H:   |   CD: H: · {DEMO_CODEC} · Gapless", font_size=10.5, color=_TEXT_SEC, width=620))
    children.append(Text("CA Status C", 790, h - 20, "Windows taskbar thumbnail media controls connected.", font_size=10.5, color=_TEXT_DIM, width=360))
    children.append(Text("CA Status R", 1200, h - 20, "Native build · Diagnostics OK ✓", font_size=10.5, color=_CYAN, width=220))
    children.append(Text("CA Status Min", w - 110, h - 20, "Min 860×620", font_size=10.5, color=_TEXT_SEC, align="right", width=96, link_to="01c-music-player-min-860x620"))

    return Artboard(
        slug=CONCEPT_SLUGS["A"],
        name="Concept A - Library-first",
        width=w,
        height=h,
        fill="#08141f",
        category=CATEGORY_CONCEPTS,
        children=children,
        escape_to="01-music-player-dark",
    )


# ---------------------------------------------------------------------------
# Concept B — Artwork hero (1600x900)
# ---------------------------------------------------------------------------

def _build_concept_b() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = _deep_navy_bg("CB", w, h)

    # Single unified 52px top bar (NO left sidebar)
    children.append(
        Rect("CB Topbar BG", 0, 0, w, 52.0, fill="#0a1622", fill_alpha=0.90, stroke=_GLASS_BORDER_SOFT, stroke_width=0.9)
    )
    children.append(ImageRect("CB App Logo", 16, 11, 30, 30, APP_LOGO_PATH, radius=15.0))
    children.append(Text("CB Brand", 54, 15, "7ZLAF Studio", font_size=17.0, color=_TEXT_PRI, font_weight="Bold", width=130))
    children.append(Text("CB Version", 174, 19, APP_VERSION, font_size=11.0, color=_TEXT_SEC, width=76))

    # Inline nav pills
    nx = 278.0
    nav_widths = (78, 72, 92, 102, 128, 86)
    for (label, _icon, key, link), nw in zip(NAV_ITEMS, nav_widths):
        is_act = key == "player"
        children.append(
            _make_pill(
                f"CB Nav {label}",
                nx,
                11,
                nw,
                30,
                label,
                fill=_active_nav_gradient() if is_act else "#112434",
                fill_alpha=1.0 if is_act else 0.0,
                border=_CYAN if is_act else None,
                fg="#ffffff" if is_act else _TEXT_SEC,
                font_size=12.0,
                bold=is_act,
                radius=6.0,
                glow=is_act,
                link_to=link,
            )
        )
        nx += nw + 8.0

    # Concept switcher + right Settings / Mini player
    children.append(_make_concept_switcher("CB Switcher", 1146, 14, "B"))
    children.append(
        make_rect_button("CB Settings Btn", 1352, 11, 106, 30, "Settings", DARK_THEME, icon_name="settings", font_size=11.5, link_to="08-settings-appearance")
    )
    children.append(
        make_rect_button("CB Mini Btn", 1468, 11, 112, 30, "Mini player", DARK_THEME, icon_name="mini_player", font_size=11.5, link_to="16a-mini-player-active")
    )

    # Left Hero Stage Card (~1060px)
    hx, hy, hw, hh = 20.0, 64.0, 1060.0, 742.0
    children.append(_make_glass_card("CB Hero Card", hx, hy, hw, hh, radius=12.0, fill="#0e202f", fill_alpha=0.88))
    hero_art_h = 446.0
    children.append(
        ImageRect("CB Hero Art", hx + 2, hy + 2, hw - 4, hero_art_h, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=(11.0, 11.0, 0.0, 0.0))
    )
    # Atmospheric top & bottom vignette overlays
    children.append(
        Rect(
            "CB Hero Vignette Top",
            hx + 2,
            hy + 2,
            hw - 4,
            110,
            fill=LinearGradient(180.0, [GradientStop(0.0, "#07131e", 0.65), GradientStop(1.0, "#07131e", 0.0)]),
            radius=(11.0, 11.0, 0.0, 0.0),
        )
    )
    children.append(
        Rect(
            "CB Hero Vignette Bot",
            hx + 2,
            hy + hero_art_h - 140,
            hw - 4,
            142,
            fill=LinearGradient(180.0, [GradientStop(0.0, "#0e202f", 0.0), GradientStop(1.0, "#0e202f", 0.98)]),
        )
    )
    children.append(
        make_badge(
            "CB Concept Pill",
            hx + 18,
            hy + 16,
            290,
            24,
            "Concept B · Artwork hero — Concept-only layout",
            "#0b1c2a",
            _CYAN,
            _CYAN,
            font_size=10.5,
            bold=True,
            radius=12.0,
        )
    )

    # Lower 40% metadata & tall 72-bar waveform stage
    my = hy + hero_art_h + 12.0
    children.append(Text("CB Eyebrow", hx + 24, my, f"NOW PLAYING  ·  {DEMO_TRACK_COUNT.upper()}", font_size=11.0, color=_CYAN, font_weight="SemiBold", width=360))
    children.append(make_badge("CB Tag Lossless", hx + hw - 208, my - 4, 88, 22, "Lossless", "#15364f", _CYAN, _TEXT_PRI, font_size=10.5, bold=True, radius=11.0))
    children.append(make_badge("CB Tag Gapless", hx + hw - 110, my - 4, 88, 22, "v6 Gapless", "#132c40", _GLASS_BORDER, _CYAN, font_size=10.5, bold=True, radius=11.0))
    children.append(Text("CB Track Title", hx + 24, my + 24, DEMO_TRACK, font_size=28.0, color=_TEXT_PRI, font_weight="Bold", width=700))
    children.append(Text("CB Artist Album", hx + 24, my + 60, f"{DEMO_ARTIST}  ·  {DEMO_ALBUM}", font_size=15.0, color=_CYAN, width=600))
    children.append(Text("CB Specs", hx + 24, my + 86, f"●  {DEMO_CODEC}  ·  {DEMO_FORMAT}  ·  Gapless Album Container", font_size=11.5, color=_TEXT_SEC, width=640))
    children.append(Text("CB Status Left", hx + 24, my + 126, f"{DEMO_CODEC}  {DEMO_TIME}  ·  16-bit / 44.1 kHz  ·  WASAPI Shared", font_size=10.5, color=_TEXT_DIM, width=420))
    children.append(Text("CB Status Right", hx + hw - 430, my + 126, f"Audible: {DEMO_TIME}  ·  16-bit / 44.1 kHz  ·  WASAPI Shared", font_size=10.5, color=_TEXT_SEC, align="right", width=406))

    # Tall 72-bar vertical-stripe waveform stage + slim seekbar
    children.append(_make_waveform("CB Hero Waveform", hx + 24, my + 150, hw - 48, 86, num_bars=72, progress=DEMO_PROGRESS, symmetric=True, show_thumb=False, seed=11))
    children.append(make_slider("CB Hero Seekbar", hx + 17, my + 244, hw - 34, 18, DEMO_PROGRESS, DARK_THEME, fill_color=_CYAN_BRIGHT, thumb_size=12.0, groove_thickness=4.0))

    # Right stacked rail (~484px)
    rx, rw = 1096.0, 484.0
    # Top Play queue card
    children.append(_make_glass_card("CB Queue Card", rx, 64, rw, 460, radius=12.0, fill="#0f2130", fill_alpha=0.86))
    children.append(Text("CB Q Title", rx + 18, 78, "Play queue", font_size=15.0, color=_TEXT_PRI, font_weight="SemiBold", width=160))
    children.append(make_badge("CB Q Count", rx + rw - 134, 76, 116, 22, "6 queued tracks", "#142c40", _GLASS_BORDER, _TEXT_SEC, font_size=10.5, bold=False, radius=11.0))

    qy = 112.0
    for pos, idx in enumerate(QUEUE_ORDER_INDICES):
        num, title, dur, _sz = LOSSLESS_HORIZONS_ROWS[idx]
        is_act = num == "03"
        row_c: list[Any] = [
            Rect(
                f"CB QRow {num} BG",
                0,
                0,
                rw - 32,
                50,
                fill="#1b4d70" if is_act else "#122434",
                fill_alpha=0.86 if is_act else (0.42 if pos % 2 else 0.22),
                stroke=_CYAN if is_act else None,
                stroke_width=1.2 if is_act else 0.0,
                radius=6.0,
            ),
            Text(f"CB QRow {num} Num", 12, 17, num, font_size=12.0, color=_CYAN if is_act else _TEXT_DIM, font_weight="Bold" if is_act else "Regular", width=28),
            Text(f"CB QRow {num} Title", 44, 9, f"{num} - {title}", font_size=12.5, color="#ffffff" if is_act else _TEXT_PRI, font_weight="SemiBold" if is_act else "Regular", width=330),
            Text(f"CB QRow {num} Sub", 44, 28, f"[Album #{num}]  ·  {DEMO_ALBUM}", font_size=10.0, color=_CYAN if is_act else _TEXT_DIM, width=320),
        ]
        if is_act:
            row_c.append(_make_mini_eq_bars(f"CB QRow {num} EQ", rw - 64, 18, h=14.0, color=_CYAN_BRIGHT))
        else:
            row_c.append(Text(f"CB QRow {num} Dur", rw - 78, 17, dur, font_size=11.0, color=_TEXT_SEC, align="right", width=36))
        children.append(Group(f"CB QRow {num}", rx + 16, qy, row_c))
        qy += 56.0

    children.append(make_rect_button("CB Clear Queue", rx + 16, 472, 218, 34, "Clear queue", DARK_THEME, font_size=12.0))
    children.append(make_rect_button("CB Open Queue", rx + 250, 472, 218, 34, "Open queue", DARK_THEME, font_size=12.0, link_to="03-play-queue"))

    # Bottom Output + Equalizer card
    children.append(_make_glass_card("CB OutEq Card", rx, 536, rw, 270, radius=12.0, fill="#0f2130", fill_alpha=0.86))
    children.append(Text("CB Out Title", rx + 18, 550, "Output", font_size=14.0, color=_TEXT_PRI, font_weight="SemiBold", width=120))
    children.append(Text("CB Light Link", rx + rw - 106, 552, "Light theme", font_size=11.0, color=_CYAN, align="right", width=88, link_to="02-music-player-light"))
    children.append(make_icon("music_player", rx + 18, 578, size=14.0, color=_TEXT_SEC))
    children.append(Text("CB Out Dev", rx + 40, 577, f"Shared: {DEMO_DEVICE} (Windows)", font_size=11.5, color=_TEXT_SEC, width=rw - 58))
    children.append(Line("CB Out Div", rx + 18, 606, rx + rw - 18, 606, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8, opacity=0.75))
    children.append(make_icon("equalizer", rx + 18, 619, size=15.0, color=_CYAN))
    children.append(Text("CB Eq Title", rx + 40, 618, "Equalizer", font_size=14.0, color=_TEXT_PRI, font_weight="SemiBold", width=140))
    # [Flat] button with NO dropdown chevron
    children.append(make_rect_button("CB Eq Flat", rx + rw - 86, 614, 68, 26, "Flat", DARK_THEME, font_size=11.0))
    children.append(_make_eq_bank("CB Eq Bank", rx + 16, 654, rw - 32, 138))

    # Full-width floating bottom transport dock (y=818..886)
    children.append(_make_glass_card("CB Dock", 20, 818, 1560, 68, radius=12.0, fill="#0e202f", fill_alpha=0.92))
    children.append(ImageRect("CB Dock Art", 32, 829, 46, 46, DEMO_COVER_ART_PATH, radius=7.0, stroke=_CYAN, stroke_width=1.0))
    children.append(Text("CB Dock Title", 90, 835, f"{DEMO_TRACK}  —  {DEMO_ARTIST}", font_size=13.0, color=_TEXT_PRI, font_weight="SemiBold", width=390))
    children.append(Text("CB Dock Sub", 90, 855, f"{DEMO_ALBUM}  ·  {DEMO_CODEC} Gapless Edition", font_size=11.0, color=_CYAN, width=360))
    children.append(_make_pill("CB Dock Shuffle", 602, 836, 108, 32, "Shuffle: Off", border=_GLASS_BORDER, fg=_TEXT_SEC, font_size=11.0, icon_name="shuffle", radius=6.0))
    children.append(make_icon("prev", 730, 843, size=18.0, color=_TEXT_PRI))
    children.append(_make_glowing_pause_orb("CB Dock Pause Orb", 800, 852, size=50.0))
    children.append(make_icon("next", 852, 843, size=18.0, color=_TEXT_PRI))
    children.append(_make_pill("CB Dock Loop", 890, 836, 98, 32, "Loop: Off", border=_GLASS_BORDER, fg=_TEXT_SEC, font_size=11.0, icon_name="loop", radius=6.0))
    children.append(Text("CB Dock Time", 1252, 844, DEMO_TIME, font_size=11.5, color=_TEXT_SEC, align="right", width=80))
    children.append(make_icon("volume", 1344, 844, size=15.0, color=_TEXT_SEC))
    children.append(Text("CB Dock VolLbl", 1364, 844, "Volume", font_size=11.0, color=_TEXT_SEC, width=48))
    children.append(make_slider("CB Dock Vol", 1418, 842, 146, 20, 0.78, DARK_THEME, fill_color=_AMBER, thumb_size=12.0, groove_thickness=4.0))

    return Artboard(
        slug=CONCEPT_SLUGS["B"],
        name="Concept B - Artwork hero",
        width=w,
        height=h,
        fill="#08141f",
        category=CATEGORY_CONCEPTS,
        children=children,
        escape_to="01-music-player-dark",
    )


# ---------------------------------------------------------------------------
# Concept C — Studio console (1600x900)
# ---------------------------------------------------------------------------

def _build_concept_c() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = _deep_navy_bg("CC", w, h)

    # 2-row top console header (82px, NO left sidebar)
    children.append(Rect("CC Header BG", 0, 0, w, 82.0, fill="#091520", fill_alpha=0.94, stroke=_GLASS_BORDER_SOFT, stroke_width=0.9))
    children.append(Line("CC Header Split", 0, 42, w, 42, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8, opacity=0.85))
    # Row 1
    children.append(ImageRect("CC App Logo", 14, 9, 24, 24, APP_LOGO_PATH, radius=12.0))
    children.append(Text("CC Brand", 46, 11, "7ZLAF Studio", font_size=14.5, color=_TEXT_PRI, font_weight="Bold", width=116))
    children.append(Text("CC Version", 150, 14, APP_VERSION, font_size=10.5, color=_CYAN, width=74))
    children.append(Text("CC Tagline", 232, 14, TAGLINE, font_size=11.0, color=_TEXT_SEC, width=410))
    children.append(
        make_badge(
            "CC Concept Badge",
            868,
            10,
            262,
            22,
            "Concept C · Studio console — Concept-only",
            "#153147",
            _CYAN,
            _CYAN,
            font_size=10.0,
            bold=True,
            radius=11.0,
        )
    )
    children.append(_make_concept_switcher("CC Switcher", 1144, 9, "C"))
    children.append(make_rect_button("CC Settings Btn", 1350, 7, 108, 28, "Settings", DARK_THEME, icon_name="settings", font_size=11.0, link_to="08-settings-appearance"))
    children.append(make_badge("CC Mode Tag", 1470, 8, 116, 26, "Concept C", "#12344d", _CYAN, _CYAN, font_size=11.0, bold=True, radius=6.0))

    # Row 2
    nx = 14.0
    nav_widths = (88, 76, 98, 106, 132, 92)
    for (label, icon_name, key, link), nw in zip(NAV_ITEMS, nav_widths):
        is_act = key == "player"
        children.append(
            _make_pill(
                f"CC Nav {label}",
                nx,
                48,
                nw,
                28,
                label,
                fill=_active_nav_gradient() if is_act else "#112434",
                fill_alpha=1.0 if is_act else 0.0,
                border=_CYAN if is_act else None,
                fg="#ffffff" if is_act else _TEXT_SEC,
                font_size=11.5,
                bold=is_act,
                icon_name=icon_name if is_act else None,
                radius=6.0,
                glow=is_act,
                link_to=link,
            )
        )
        nx += nw + 8.0
    children.append(make_rect_button("CC Mini Btn", 1356, 48, 112, 28, "Mini player", DARK_THEME, icon_name="mini_player", font_size=11.0, link_to="16a-mini-player-active"))
    children.append(make_rect_button("CC Full Btn", 1476, 48, 110, 28, "Full screen", DARK_THEME, icon_name="fullscreen", font_size=11.0, link_to="17-fullscreen-player"))

    # Dense 3-column console grid (y=92..852, h=760)
    # LEFT COLUMN (x=14, w=404)
    lx, lw = 14.0, 404.0
    children.append(_make_glass_card("CC Left Console", lx, 92, lw, 760, radius=8.0, fill="#0e1e2b", fill_alpha=0.90))
    children.append(Text("CC NP Eyebrow", lx + 16, 108, "•  NOW PLAYING", font_size=11.0, color=_CYAN, font_weight="SemiBold", width=200))
    children.append(ImageRect("CC NP Art", lx + 16, 134, 146, 146, DEMO_COVER_ART_PATH, radius=8.0, stroke=_CYAN, stroke_width=1.0))
    children.append(Text("CC NP Title", lx + 178, 148, DEMO_TRACK, font_size=17.5, color=_CYAN, font_weight="Bold", width=212))
    children.append(Text("CC NP Artist", lx + 178, 178, DEMO_ARTIST, font_size=12.5, color=_TEXT_PRI, width=212))
    children.append(Text("CC NP Album", lx + 178, 198, DEMO_ALBUM, font_size=11.5, color=_TEXT_SEC, width=212))
    children.append(Text("CC NP Specs", lx + 178, 224, f"{DEMO_TRACK_COUNT} · {DEMO_CODEC}", font_size=10.5, color=_TEXT_DIM, width=212))
    children.append(Text("CC NP Fmt", lx + 178, 240, DEMO_FORMAT, font_size=10.5, color=_TEXT_DIM, width=212))
    children.append(Text("CC NP Gapless", lx + 178, 256, "Gapless Album Container", font_size=10.5, color=_TEXT_DIM, width=212))

    # Seekbar + transport
    children.append(make_slider("CC Seekbar", lx + 12, 304, lw - 24, 18, DEMO_PROGRESS, DARK_THEME, fill_color=_CYAN_BRIGHT, thumb_size=11.0, groove_thickness=4.0))
    children.append(Text("CC Seek T0", lx + 16, 326, "0:10", font_size=10.5, color=_TEXT_SEC, width=48))
    children.append(Text("CC Seek T1", lx + lw - 64, 326, "0:27", font_size=10.5, color=_TEXT_SEC, align="right", width=48))
    children.append(_make_pill("CC Shuffle", lx + 16, 366, 104, 30, "Shuffle: Off", border=_GLASS_BORDER, fg=_TEXT_SEC, font_size=10.5, icon_name="shuffle", radius=5.0))
    children.append(make_icon("prev", lx + 130, 373, size=16.0, color=_TEXT_PRI))
    children.append(_make_glowing_pause_orb("CC Pause Orb", lx + lw / 2.0, 381, size=50.0))
    children.append(make_icon("next", lx + lw - 146, 373, size=16.0, color=_TEXT_PRI))
    children.append(_make_pill("CC Loop", lx + lw - 108, 366, 92, 30, "Loop: Off", border=_GLASS_BORDER, fg=_TEXT_SEC, font_size=10.5, icon_name="loop", radius=5.0))

    # Output device selector
    children.append(Line("CC Left Div", lx + 16, 434, lx + lw - 16, 434, stroke=_GLASS_BORDER_SOFT, stroke_width=0.9))
    children.append(Text("CC Out Lbl", lx + 16, 450, "OUTPUT DEVICE", font_size=11.0, color=_TEXT_SEC, font_weight="SemiBold", width=160))
    children.append(make_badge("CC Sel Concept", lx + lw - 156, 447, 140, 20, "Concept-only selector", "#13293a", _GLASS_BORDER_SOFT, _CYAN, font_size=9.5, bold=False, radius=10.0))
    children.append(
        make_input_box("CC Out Combo", lx + 16, 478, lw - 32, 42, "Shared: Headphones / Realtek USB Audio (Windows)", theme=DARK_THEME, font_size=11.0, dropdown=True)
    )
    # 3 mode pills: WASAPI / Bit-perfect / Shared
    modes = [("WASAPI", False), ("Bit-perfect", False), ("Shared", True)]
    mw = (lw - 48) / 3.0
    for i, (mlbl, active) in enumerate(modes):
        mx = lx + 16 + i * (mw + 8.0)
        children.append(
            _make_pill(
                f"CC Mode {mlbl}",
                mx,
                536,
                mw,
                32,
                mlbl,
                fill="#123a57" if active else "#0c1b27",
                border=_CYAN if active else _GLASS_BORDER_SOFT,
                fg="#ffffff" if active else _TEXT_SEC,
                font_size=11.0,
                bold=active,
                radius=6.0,
            )
        )
        children.append(Circle(f"CC Mode Dot {i}", mx + 14, 552, 4.0, fill=_CYAN_BRIGHT if active else "#2a4e66"))

    # 3 metric boxes
    metrics = [("44.1 kHz", "SAMPLE RATE"), ("16-bit", "BIT DEPTH"), ("Stereo", "CHANNELS")]
    for i, (val, cap) in enumerate(metrics):
        bx = lx + 16 + i * (mw + 8.0)
        children.append(Rect(f"CC Metric {i} BG", bx, 586, mw, 58, fill="#0b1824", stroke=_GLASS_BORDER_SOFT, stroke_width=0.9, radius=6.0))
        children.append(Text(f"CC Metric {i} Val", bx + 6, 597, val, font_size=14.0, color=_TEXT_PRI, font_weight="SemiBold", align="center", width=mw - 12))
        children.append(Text(f"CC Metric {i} Cap", bx + 6, 620, cap, font_size=9.5, color=_TEXT_DIM, align="center", width=mw - 12))

    # Console master gain & album metadata readout
    children.append(Line("CC Left MidDiv", lx + 16, 668, lx + lw - 16, 668, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8))
    children.append(make_icon("volume", lx + 18, 690, size=15.0, color=_CYAN))
    children.append(Text("CC Vol Lbl", lx + 40, 690, "MASTER VOLUME", font_size=10.5, color=_TEXT_SEC, font_weight="SemiBold", width=120))
    children.append(Text("CC Vol Pct", lx + lw - 68, 690, "74%", font_size=10.5, color=_CYAN, align="right", width=50))
    children.append(make_slider("CC Vol Slider", lx + 12, 712, lw - 24, 18, 0.74, DARK_THEME, fill_color=_AMBER, thumb_size=11.0, groove_thickness=4.0))
    children.append(
        make_badge("CC RG Badge", lx + 16, 746, 178, 24, "ReplayGain 2.0: -6.31 dB", "#0b1824", _GLASS_BORDER_SOFT, _TEXT_SEC, font_size=10.0, bold=False, radius=5.0)
    )
    children.append(
        make_badge("CC CTDB Badge", lx + 206, 746, 182, 24, "CTDB check passed · OK", "#0e2b24", "#3d8f70", _OK_GREEN, font_size=10.0, bold=False, radius=5.0)
    )

    # Mini console footer strip inside left module
    children.append(Line("CC Left BotDiv", lx + 16, 796, lx + lw - 16, 796, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8))
    children.append(Circle("CC Left Dot", lx + 24, 824, 3.5, fill=_OK_GREEN))
    children.append(Text("CC Left Stat", lx + 34, 817, "Gapless   |   WASAPI Shared   |   0 dB", font_size=10.0, color=_TEXT_SEC, width=220))
    children.append(Text("CC Left TB", lx + 258, 812, "Windows taskbar\nmedia controls connected.", font_size=9.0, color=_TEXT_DIM, width=136))

    # CENTER COLUMN (x=430, w=684)
    cx, cw = 430.0, 684.0
    # Upper SPECTRUM / VISUALIZER card
    children.append(_make_glass_card("CC Spec Card", cx, 92, cw, 438, radius=8.0, fill="#0c1a26", fill_alpha=0.92))
    children.append(Text("CC Spec Title", cx + 16, 106, "SPECTRUM / VISUALIZER", font_size=12.0, color=_CYAN, font_weight="SemiBold", width=210))
    children.append(Text("CC Spec Sub", cx + 190, 107, f"Audible: {DEMO_TIME} · 16-bit / 44.1 kHz · WASAPI Shared", font_size=10.5, color=_TEXT_SEC, width=360))
    children.append(Text("CC Spec Blur", cx + cw - 134, 107, "Simulated blur: 8 px", font_size=10.0, color=_TEXT_DIM, align="right", width=118))

    # Gridded FFT scope well
    sx, sy, sw, sh = cx + 16, 134, cw - 32, 344
    children.append(Rect("CC Scope Well", sx, sy, sw, sh, fill="#040c14", stroke=_GLASS_BORDER, stroke_width=1.0, radius=4.0))
    for i in range(1, 6):
        gy = sy + sh * (i / 6.0)
        children.append(Line(f"CC Scope HG {i}", sx + 6, gy, sx + sw - 6, gy, stroke="#163247", stroke_width=0.7, opacity=0.7))
    for i in range(1, 10):
        gx = sx + sw * (i / 10.0)
        children.append(Line(f"CC Scope VG {i}", gx, sy + 6, gx, sy + sh - 6, stroke="#163247", stroke_width=0.6, opacity=0.5))

    # 32 glowing cyan vertical FFT bars with peak caps
    n_bars = 32
    bar_area_h = sh - 44.0
    b_step = (sw - 24.0) / n_bars
    fft_grad = LinearGradient(180.0, [GradientStop(0.0, "#b8efff"), GradientStop(0.45, "#42b8f5"), GradientStop(1.0, "#0b5086")])
    for i in range(n_bars):
        t = i / float(n_bars - 1)
        amp = 0.25 + 0.56 * math.exp(-((t - 0.24) ** 2) / 0.08) + 0.22 * abs(math.sin(i * 0.85))
        amp = max(0.14, min(0.95, amp * (1.0 - 0.30 * t)))
        bh = bar_area_h * amp
        bx = sx + 12 + i * b_step + 1.5
        by = sy + 12 + bar_area_h - bh
        children.append(Rect(f"CC FFT {i}", bx, by, max(4.0, b_step - 4.0), bh, fill=fft_grad, radius=1.5))
        children.append(Rect(f"CC Peak {i}", bx, max(sy + 8, by - 4.0), max(4.0, b_step - 4.0), 2.0, fill=_CYAN, opacity=0.9))

    # Dual L/R RMS bars
    rms_y = sy + sh - 18.0
    half_sw = (sw - 34.0) / 2.0
    children.append(Rect("CC RMS L Track", sx + 12, rms_y, half_sw, 8.0, fill="#102536", radius=3.0))
    children.append(Rect("CC RMS L Fill", sx + 12, rms_y, half_sw * 0.72, 8.0, fill=_OK_GREEN, radius=3.0))
    children.append(Rect("CC RMS R Track", sx + 22 + half_sw, rms_y, half_sw, 8.0, fill="#102536", radius=3.0))
    children.append(Rect("CC RMS R Fill", sx + 22 + half_sw, rms_y, half_sw * 0.66, 8.0, fill="#58b0e8", radius=3.0))

    # Frequency axis labels
    freqs = ("20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k Hz")
    for i, fl in enumerate(freqs):
        fx = sx + (sw - 40) * (i / (len(freqs) - 1))
        children.append(Text(f"CC Freq {fl}", fx, sy + sh + 8, fl, font_size=10.0, color=_TEXT_DIM, width=42))

    # Lower split row: Equalizer (368px) + Playback Telemetry (304px)
    children.append(_make_glass_card("CC Eq Card", cx, 542, 368, 310, radius=8.0, fill="#0e1e2b", fill_alpha=0.90))
    children.append(Text("CC Eq Title", cx + 16, 558, "Equalizer", font_size=13.0, color=_CYAN, font_weight="SemiBold", width=160))
    # [Flat] button — NO dropdown chevron
    children.append(make_rect_button("CC Eq Flat", cx + 286, 554, 66, 26, "Flat", DARK_THEME, font_size=11.0))
    children.append(_make_eq_bank("CC Eq Bank", cx + 14, 598, 340, 232, thumb_size=11.0, groove_w=3.5))

    tx, tw = cx + 380, 304.0
    children.append(_make_glass_card("CC Tel Card", tx, 542, tw, 310, radius=8.0, fill="#0e1e2b", fill_alpha=0.90))
    children.append(Text("CC Tel Title", tx + 14, 558, "PLAYBACK TELEMETRY", font_size=11.5, color=_CYAN, font_weight="SemiBold", width=172))
    children.append(make_badge("CC Tel Concept", tx + tw - 92, 555, 80, 19, "Concept-only", "#13293a", _GLASS_BORDER_SOFT, _CYAN, font_size=8.5, bold=False, radius=9.0))

    readouts = [
        ("16-bit / 44.1", "FORMAT"),
        ("-0.8 dB", "PEAK"),
        ("-14.2 LUFS", "CONCEPT"),
        ("00:10.000", "ELAPSED"),
        ("00:17.000", "REMAINING"),
        ("Lossless V6", "CODEC"),
        ("2 ch", "STEREO"),
        ("44.1 kHz", "OUTPUT"),
        ("Gapless: On", "PLAYBACK"),
    ]
    cell_w = (tw - 40.0) / 3.0
    cell_h = 56.0
    for idx, (rval, rcap) in enumerate(readouts):
        col = idx % 3
        row = idx // 3
        bx = tx + 12 + col * (cell_w + 8.0)
        by = 590 + row * (cell_h + 8.0)
        children.append(Rect(f"CC Tel {idx} BG", bx, by, cell_w, cell_h, fill="#0b1824", stroke=_GLASS_BORDER_SOFT, stroke_width=0.8, radius=5.0))
        children.append(Text(f"CC Tel {idx} Val", bx + 4, by + 11, rval, font_size=11.5, color=_OK_GREEN if idx == 8 else _TEXT_PRI, font_weight="SemiBold", align="center", width=cell_w - 8))
        children.append(Text(f"CC Tel {idx} Cap", bx + 4, by + 33, rcap, font_size=9.0, color=_TEXT_DIM, align="center", width=cell_w - 8))

    # Segmented -60..0 dB LED meter
    m_x, m_y, m_w = tx + 14, 796.0, tw - 28.0
    segs = 30
    seg_step = m_w / segs
    for i in range(segs):
        frac = i / float(segs - 1)
        scol = _OK_GREEN if frac < 0.62 else (_AMBER if frac < 0.85 else "#e05a5a")
        lit = frac <= 0.78
        children.append(Rect(f"CC Meter {i}", m_x + i * seg_step + 1.0, m_y, seg_step - 2.5, 11.0, fill=scol if lit else "#142636", radius=1.0))
    for lbl, lx_off in (("-60", 0), ("-40", 60), ("-20", 124), ("-10", 188), ("0 dB", 242)):
        children.append(Text(f"CC MLbl {lbl}", m_x + lx_off, m_y + 16, lbl, font_size=9.0, color=_TEXT_DIM, width=38))

    # RIGHT COLUMN (x=1126, w=460)
    rx, rw = 1126.0, 460.0
    children.append(_make_glass_card("CC Queue Card", rx, 92, rw, 438, radius=8.0, fill="#0e1e2b", fill_alpha=0.90))
    children.append(Text("CC Q Title", rx + 16, 106, "QUEUE", font_size=12.5, color=_CYAN, font_weight="SemiBold", width=100))
    children.append(Text("CC Q Meta", rx + rw - 210, 107, f"6 tracks · {DEMO_ALBUM}", font_size=11.0, color=_TEXT_SEC, align="right", width=194))

    qy = 138.0
    for pos, idx in enumerate(QUEUE_ORDER_INDICES):
        num, title, dur, _sz = LOSSLESS_HORIZONS_ROWS[idx]
        is_act = num == "03"
        row_c = [
            Rect(
                f"CC QRow {num} BG",
                0,
                0,
                rw - 24,
                46,
                fill="#184a6e" if is_act else "#112230",
                fill_alpha=0.88 if is_act else (0.45 if pos % 2 else 0.25),
                stroke=_CYAN if is_act else None,
                stroke_width=1.0 if is_act else 0.0,
                radius=5.0,
            ),
            Text(f"CC QRow {num} Num", 10, 15, f"▶ {num}" if is_act else num, font_size=11.5, color=_CYAN if is_act else _TEXT_DIM, font_weight="Bold" if is_act else "Regular", width=36),
            Text(f"CC QRow {num} Title", 48, 8 if is_act else 15, title, font_size=12.0, color="#ffffff" if is_act else _TEXT_PRI, font_weight="SemiBold" if is_act else "Regular", width=265),
            Text(f"CC QRow {num} Dur", rw - 118, 15, dur, font_size=11.0, color=_TEXT_SEC, align="right", width=38),
        ]
        if is_act:
            row_c.append(Text(f"CC QRow {num} Sub", 48, 25, f"{DEMO_ARTIST} — {DEMO_ALBUM}", font_size=9.5, color=_CYAN, width=260))
            row_c.append(_make_mini_eq_bars(f"CC QRow {num} EQ", rw - 60, 16, h=14.0, color=_CYAN_BRIGHT))
        else:
            row_c.append(Text(f"CC QRow {num} Tag", rw - 72, 16, "7ZLAF", font_size=10.0, color=_TEXT_DIM, align="right", width=40))
        children.append(Group(f"CC QRow {num}", rx + 12, qy, row_c))
        qy += 52.0

    children.append(make_rect_button("CC Clear Queue", rx + 12, 480, 210, 34, "Clear queue", DARK_THEME, font_size=11.5))
    children.append(make_rect_button("CC Open Queue", rx + 236, 480, 212, 34, "Open queue", DARK_THEME, font_size=11.5, link_to="03-play-queue"))

    # Lower ENCODER / ACTIVITY LOG terminal card
    children.append(_make_glass_card("CC Log Card", rx, 542, rw, 310, radius=8.0, fill="#0c1a26", fill_alpha=0.92))
    children.append(Text("CC Log Title", rx + 16, 558, "ENCODER / ACTIVITY LOG", font_size=11.5, color=_CYAN, font_weight="SemiBold", width=240))
    children.append(Text("CC Log MinLink", rx + rw - 106, 558, "Min 860×620", font_size=10.5, color=_TEXT_SEC, align="right", width=90, link_to="01c-music-player-min-860x620"))
    children.append(Rect("CC Log Well", rx + 12, 584, rw - 24, 198, fill="#060f17", stroke=_GLASS_BORDER_SOFT, stroke_width=0.9, radius=5.0))
    log_lines = [
        ("10:24:07 [Encoder] 7ZLAF v6 parallel encode started", _TEXT_SEC),
        ("10:24:07 [OK] Track 03 - Prism Contiguity · 16-bit/44.1 kHz", _OK_GREEN),
        ("10:24:08 [OK] Metadata & artwork embedded · Lossless", _OK_GREEN),
        ("10:24:08 [Verify] CTDB check passed · IEEE CRC-32: OK", _CYAN),
        ("10:24:09 [Write] Lossless Horizons [03].7zlaf · 4.3 MB", _TEXT_PRI),
        ("10:24:09 [OK] Gapless container finalized · 0.00 ms drift", _OK_GREEN),
        ("10:24:10 [Info] Playback active · Track 3 / 6", _TEXT_SEC),
    ]
    for i, (line, col) in enumerate(log_lines):
        children.append(Text(f"CC Log {i}", rx + 20, 594 + i * 26, line, font_size=10.0, color=col, font_family="Consolas", width=rw - 40))

    children.append(Text("CC Enc Label", rx + 14, 792, "Encoding: 04 - Nocturne for Gapless Streams", font_size=10.5, color=_TEXT_PRI, width=320))
    children.append(Text("CC Enc Pct", rx + rw - 60, 792, "68%", font_size=10.5, color=_CYAN, align="right", width=46))
    children.append(make_progress_bar("CC Enc Bar", rx + 14, 812, rw - 28, 7.0, 0.68, DARK_THEME, fill_color=_CYAN_BRIGHT))
    children.append(Text("CC Enc Meta", rx + 14, 826, "7ZLAF v6  ·  44.1 kHz  ·  16-bit  ·  Ready", font_size=9.5, color=_TEXT_DIM, width=360))

    # Bottom segmented console status ledger (y=860..890)
    children.append(Rect("CC Ledger BG", 14, 860, w - 28, 30, fill="#091520", fill_alpha=0.95, stroke=_GLASS_BORDER_SOFT, stroke_width=0.9, radius=5.0))
    ledger_items = [
        ("● Gapless", _OK_GREEN, 108),
        ("WASAPI Shared", _CYAN, 136),
        ("Taskbar media controls", _TEXT_SEC, 186),
        ("✓ CTDB: Verified", _OK_GREEN, 150),
        ("ReplayGain 2.0: -6.31 dB", _TEXT_PRI, 200),
        ("7ZLAF v6 · Concept C (Concept-only layout)", _CYAN, 310),
    ]
    lx_cur = 24.0
    for idx, (txt, col, iw) in enumerate(ledger_items):
        children.append(Text(f"CC Led {idx}", lx_cur, 868, txt, font_size=10.5, color=col, width=iw))
        lx_cur += iw
        if idx < len(ledger_items) - 1:
            children.append(Line(f"CC LedSep {idx}", lx_cur - 8, 867, lx_cur - 8, 883, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8))

    return Artboard(
        slug=CONCEPT_SLUGS["C"],
        name="Concept C - Studio console",
        width=w,
        height=h,
        fill="#08141f",
        category=CATEGORY_CONCEPTS,
        children=children,
        escape_to="01-music-player-dark",
    )


# ---------------------------------------------------------------------------
# Concept D — Glass cards (1600x900)
# ---------------------------------------------------------------------------

def _build_concept_d() -> Artboard:
    w, h = 1600.0, 900.0
    # Soft-blurred Lossless Horizons full-window atmospheric backdrop
    children: list[Any] = [
        ImageRect(
            "CD Blurred Backdrop",
            0,
            0,
            w,
            h,
            DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            blur=Blur(amount=22.0, background=False),
        ),
        Rect("CD Dark Glass Scrim", 0, 0, w, h, fill="#091522", fill_alpha=0.62),
        Rect("CD Aero Sheen", 0, 0, w, h, fill=aero_shaft_gradient(DARK_THEME), opacity=0.32),
    ]

    glass_blur = Blur(amount=16.0, brightness=4.0, fill_opacity=0.82, background=True)

    # Floating minimal top bar (y=12..60)
    children.append(ImageRect("CD App Logo", 24, 21, 30, 30, APP_LOGO_PATH, radius=15.0))
    children.append(Text("CD Brand", 62, 22, "7ZLAF Studio", font_size=17.0, color=_TEXT_PRI, font_weight="Bold", width=130))
    children.append(make_badge("CD Ver Pill", 180, 26, 72, 20, APP_VERSION, "#102333", _GLASS_BORDER, _CYAN, font_size=9.5, bold=True, radius=10.0))
    children.append(_make_concept_switcher("CD Switcher", 262, 24, "D"))

    # Center floating capsule nav bar
    cap_x, cap_w = 476.0, 684.0
    children.append(
        Rect(
            "CD Nav Capsule",
            cap_x,
            15,
            cap_w,
            42,
            fill="#102232",
            fill_alpha=0.72,
            stroke=_GLASS_BORDER,
            stroke_width=1.0,
            radius=21.0,
            blur=glass_blur,
            shadow=soft_shadow(0.32, 12.0, 3.0),
        )
    )
    nx = cap_x + 8.0
    nav_widths = (94, 80, 102, 108, 134, 96)
    for (label, icon_name, key, link), nw in zip(NAV_ITEMS, nav_widths):
        is_act = key == "player"
        children.append(
            _make_pill(
                f"CD Nav {label}",
                nx,
                21,
                nw,
                30,
                label,
                fill=_active_nav_gradient() if is_act else "#112434",
                fill_alpha=1.0 if is_act else 0.0,
                border=_CYAN if is_act else None,
                fg="#ffffff" if is_act else _TEXT_PRI,
                font_size=12.0,
                bold=is_act,
                icon_name=icon_name if is_act else None,
                radius=15.0,
                glow=is_act,
                link_to=link,
            )
        )
        nx += nw + 7.0

    # Right buttons: Settings, Mini player, Full screen
    children.append(make_rect_button("CD Settings Btn", 1368, 20, 108, 32, "Settings", DARK_THEME, icon_name="settings", font_size=11.5, link_to="08-settings-appearance"))
    children.append(make_rect_button("CD Mini Btn", 1486, 20, 40, 32, "", DARK_THEME, icon_name="mini_player", show_label=False, link_to="16a-mini-player-active"))
    children.append(make_rect_button("CD Full Btn", 1534, 20, 42, 32, "", DARK_THEME, icon_name="fullscreen", show_label=False, link_to="17-fullscreen-player"))

    # Bento Grid Card 1: Top-Left NOW PLAYING hero card (x=24, y=72, w=916, h=486)
    c1x, c1y, c1w, c1h = 24.0, 72.0, 916.0, 486.0
    children.append(_make_glass_card("CD Hero Glass", c1x, c1y, c1w, c1h, radius=14.0, fill="#112435", fill_alpha=0.68, border="#5a8cad", blur=glass_blur))
    children.append(Text("CD NP Eyebrow", c1x + 24, c1y + 18, "NOW PLAYING", font_size=11.0, color=_CYAN, font_weight="SemiBold", width=160))
    children.append(make_badge("CD Concept Tag", c1x + c1w - 398, c1y + 14, 186, 22, "Concept-only glass backdrop", "#0d1f2f", _GLASS_BORDER, _CYAN, font_size=9.5, bold=False, radius=11.0))
    children.append(make_badge("CD Album Tag", c1x + c1w - 202, c1y + 14, 178, 22, f"●  {DEMO_ALBUM} · v6 Gapless", "#132c40", _GLASS_BORDER, _TEXT_PRI, font_size=9.5, bold=False, radius=11.0))

    children.append(ImageRect("CD NP Art", c1x + 24, c1y + 52, 188, 188, DEMO_COVER_ART_PATH, radius=10.0, stroke=_CYAN, stroke_width=1.2, shadow=soft_shadow(0.40, 14.0, 4.0)))
    mx = c1x + 234.0
    children.append(Text("CD NP Title", mx, c1y + 58, DEMO_TRACK, font_size=28.0, color=_TEXT_PRI, font_weight="Bold", width=620))
    children.append(Text("CD NP Artist", mx, c1y + 94, f"{DEMO_ARTIST}  ·  {DEMO_ALBUM} ({DEMO_TRACK_COUNT})", font_size=14.0, color=_TEXT_SEC, width=620))
    # Metadata pills row 1
    px = mx
    for txt, pw in ((DEMO_CODEC, 78), ("16-bit / 44.1 kHz", 122), ("Stereo", 62), ("Gapless Album Container", 168)):
        children.append(make_badge(f"CD Meta1 {txt}", px, c1y + 124, pw, 22, txt, "#152d40", _GLASS_BORDER, _TEXT_PRI, font_size=10.0, bold=False, radius=11.0))
        px += pw + 8.0
    # Metadata pills row 2
    children.append(make_badge("CD Meta2 Aud", mx, c1y + 154, 142, 22, f"✓ Audible: {DEMO_TIME}", "#143850", _CYAN, _CYAN, font_size=10.0, bold=True, radius=11.0))
    children.append(make_badge("CD Meta2 SR", mx + 150, c1y + 154, 122, 22, "16-bit / 44.1 kHz", "#13293a", _GLASS_BORDER_SOFT, _TEXT_SEC, font_size=10.0, bold=False, radius=11.0))
    children.append(make_badge("CD Meta2 Out", mx + 280, c1y + 154, 118, 22, "WASAPI Shared", "#13293a", _GLASS_BORDER_SOFT, _TEXT_SEC, font_size=10.0, bold=False, radius=11.0))

    # Action buttons row
    children.append(_make_pill("CD Add Files", mx, c1y + 194, 206, 36, "Add audio files", fill="#142b3e", border=_GLASS_BORDER, fg=_TEXT_PRI, font_size=11.5, icon_name="plus", radius=8.0))
    children.append(_make_pill("CD Add Folder", mx + 216, c1y + 194, 206, 36, "Add folder", fill="#142b3e", border=_GLASS_BORDER, fg=_TEXT_PRI, font_size=11.5, icon_name="folder", radius=8.0))
    children.append(_make_pill("CD Artwork Tags", mx + 432, c1y + 194, 226, 36, "Artwork & tags", fill="#142b3e", border=_GLASS_BORDER, fg=_TEXT_PRI, font_size=11.5, icon_name="metadata", radius=8.0, link_to="07-metadata-editor"))

    # Segmented [Track | Album (Concept)] toggle + wide symmetric cyan waveform scrubber
    children.append(Rect("CD Mode Toggle BG", c1x + 24, c1y + 266, 178, 28, fill="#0c1d2b", stroke=_GLASS_BORDER_SOFT, stroke_width=1.0, radius=7.0))
    children.append(Text("CD Mode Track", c1x + 30, c1y + 273, "Track", font_size=10.5, color=_TEXT_SEC, align="center", width=54))
    children.append(Rect("CD Mode Album Sel", c1x + 86, c1y + 269, 112, 22, fill=_CYAN_DEEP, stroke=_CYAN, stroke_width=0.9, radius=5.0))
    children.append(Text("CD Mode Album", c1x + 90, c1y + 273, "Album (Concept)", font_size=10.0, color="#ffffff", font_weight="SemiBold", align="center", width=104))

    children.append(Rect("CD Wave Well", c1x + 24, c1y + 302, c1w - 48, 92, fill="#0a1926", fill_alpha=0.58, stroke=_GLASS_BORDER_SOFT, stroke_width=0.8, radius=10.0))
    children.append(_make_waveform("CD Hero Waveform", c1x + 36, c1y + 312, c1w - 72, 72, num_bars=78, progress=DEMO_PROGRESS, symmetric=True, show_line=True, seed=19))
    children.append(Text("CD Time Start", c1x + 26, c1y + 402, "0:10", font_size=11.5, color=_TEXT_PRI, width=60))
    children.append(Text("CD Time Mid", c1x + 260, c1y + 402, "—  Prism Contiguity · v6 Gapless Edition  —", font_size=11.0, color=_TEXT_SEC, align="center", width=396))
    children.append(Text("CD Time End", c1x + c1w - 86, c1y + 402, "0:27", font_size=11.5, color=_CYAN, align="right", width=60))

    # Bottom transport row
    children.append(make_badge("CD Track Pill", c1x + 24, c1y + 434, 86, 26, DEMO_TRACK_COUNT, "#102232", _GLASS_BORDER_SOFT, _TEXT_PRI, font_size=10.5, bold=False, radius=13.0))
    children.append(_make_pill("CD Shuffle", c1x + 236, c1y + 431, 108, 32, "Shuffle: Off", border=_GLASS_BORDER, fg=_TEXT_SEC, font_size=11.0, icon_name="shuffle", radius=6.0))
    children.append(make_icon("prev", c1x + 366, c1y + 439, size=17.0, color=_TEXT_PRI))
    children.append(_make_glowing_pause_orb("CD Pause Orb", c1x + 426, c1y + 447, size=48.0))
    children.append(make_icon("stop_square", c1x + 472, c1y + 439, size=16.0, color=_TEXT_SEC))
    children.append(make_icon("next", c1x + 510, c1y + 439, size=17.0, color=_TEXT_PRI))
    children.append(_make_pill("CD Loop", c1x + 548, c1y + 431, 98, 32, "Loop: Off", border=_GLASS_BORDER, fg=_TEXT_SEC, font_size=11.0, icon_name="loop", radius=6.0))
    children.append(make_icon("volume", c1x + 694, c1y + 440, size=15.0, color=_TEXT_SEC))
    children.append(Text("CD VolLbl", c1x + 714, c1y + 440, "Volume", font_size=11.0, color=_TEXT_SEC, width=48))
    children.append(make_slider("CD Vol", c1x + 766, c1y + 438, 126, 20, 0.74, DARK_THEME, fill_color=_AMBER, thumb_size=12.0, groove_thickness=4.0))

    # Bento Grid Card 2: Top-Right Play queue card (x=956, y=72, w=620, h=486)
    c2x, c2y, c2w, c2h = 956.0, 72.0, 620.0, 486.0
    children.append(_make_glass_card("CD Queue Glass", c2x, c2y, c2w, c2h, radius=14.0, fill="#112435", fill_alpha=0.68, border="#5a8cad", blur=glass_blur))
    children.append(make_icon("play_queue", c2x + 22, c2y + 20, size=18.0, color=_CYAN))
    children.append(Text("CD Q Title", c2x + 48, c2y + 18, "Play queue", font_size=17.0, color=_TEXT_PRI, font_weight="SemiBold", width=220))
    children.append(Text("CD Q Count", c2x + c2w - 150, c2y + 21, "6 queued tracks", font_size=11.5, color=_TEXT_SEC, align="right", width=128))

    qy = c2y + 58.0
    for pos, idx in enumerate(QUEUE_ORDER_INDICES):
        num, title, dur, _sz = LOSSLESS_HORIZONS_ROWS[idx]
        is_act = num == "03"
        row_c: list[Any] = [
            Rect(
                f"CD QRow {num} BG",
                0,
                0,
                c2w - 40,
                52,
                fill="#1d567d" if is_act else "#122739",
                fill_alpha=0.76 if is_act else (0.38 if pos % 2 else 0.24),
                stroke=_CYAN if is_act else _GLASS_BORDER_SOFT,
                stroke_width=1.2 if is_act else 0.6,
                radius=8.0,
            ),
            Text(f"CD QRow {num} Num", 14, 18, f"▶ {num}" if is_act else num, font_size=12.0, color=_CYAN if is_act else _TEXT_DIM, font_weight="Bold" if is_act else "Regular", width=36),
            Text(f"CD QRow {num} Title", 54, 10, f"[Album #{num}]   {num} - {title}", font_size=13.0, color="#ffffff" if is_act else _TEXT_PRI, font_weight="SemiBold" if is_act else "Regular", width=440),
            Text(f"CD QRow {num} Sub", 54, 29, f"{DEMO_ARTIST}  ·  {dur}", font_size=10.5, color=_CYAN if is_act else _TEXT_SEC, width=380),
        ]
        if is_act:
            row_c.append(_make_mini_eq_bars(f"CD QRow {num} EQ", c2w - 72, 19, h=14.0, color=_CYAN_BRIGHT))
        children.append(Group(f"CD QRow {num}", c2x + 20, qy, row_c))
        qy += 58.0

    children.append(make_rect_button("CD Clear Queue", c2x + 20, c2y + c2h - 56, 282, 38, "Clear queue", DARK_THEME, font_size=12.5))
    children.append(make_rect_button("CD Open Queue", c2x + 318, c2y + c2h - 56, 282, 38, "Open queue", DARK_THEME, font_size=12.5, link_to="03-play-queue"))

    # Bento Grid Card 3: Bottom-Left CD playback (x=24, y=574, w=496, h=278)
    c3x, c3y, c3w, c3h = 24.0, 574.0, 496.0, 278.0
    children.append(_make_glass_card("CD Disc Glass", c3x, c3y, c3w, c3h, radius=14.0, fill="#112435", fill_alpha=0.70, border="#5a8cad", blur=glass_blur))
    children.append(make_icon("cd_ripper", c3x + 20, c3y + 20, size=20.0, color=_CYAN))
    children.append(Text("CD Disc Title", c3x + 48, c3y + 19, "CD playback", font_size=16.5, color=_TEXT_PRI, font_weight="SemiBold", width=180))
    children.append(Text("CD Disc Status", c3x + 200, c3y + 23, "Found 1 optical drive; monitoring H:", font_size=10.5, color=_TEXT_SEC, align="right", width=276))
    children.append(ImageRect("CD Disc Thumb", c3x + 22, c3y + 68, 46, 46, DEMO_COVER_ART_PATH, radius=6.0, stroke=_GLASS_BORDER, stroke_width=0.9))
    children.append(Text("CD Disc Link", c3x + 80, c3y + 82, "Settings > Playback > CD playback", font_size=13.0, color=_CYAN, width=380, link_to="09-settings-playback"))
    children.append(make_input_box("CD Drive Combo", c3x + 22, c3y + 138, c3w - 44, 42, "H:", theme=DARK_THEME, font_size=13.0, dropdown=True))
    bw4 = (c3w - 68) / 4.0
    children.append(make_rect_button("CD Refresh", c3x + 22, c3y + 204, bw4, 42, "Refresh", DARK_THEME, font_size=12.5))
    children.append(make_rect_button("CD Load", c3x + 22 + (bw4 + 8), c3y + 204, bw4, 42, "Load CD", DARK_THEME, font_size=12.5))
    children.append(_make_pill("CD Play", c3x + 22 + 2 * (bw4 + 8), c3y + 204, bw4, 42, "Play CD", fill=_active_nav_gradient(), border=_CYAN, fg="#ffffff", font_size=12.5, bold=True, radius=6.0, glow=True))
    children.append(make_rect_button("CD Eject", c3x + 22 + 3 * (bw4 + 8), c3y + 204, bw4, 42, "Eject", DARK_THEME, font_size=12.5))

    # Bento Grid Card 4: Bottom-Center Output & Equalizer (x=536, y=574, w=532, h=278)
    c4x, c4y, c4w, c4h = 536.0, 574.0, 532.0, 278.0
    children.append(_make_glass_card("CD OutEq Glass", c4x, c4y, c4w, c4h, radius=14.0, fill="#112435", fill_alpha=0.70, border="#5a8cad", blur=glass_blur))
    children.append(make_icon("music_player", c4x + 20, c4y + 20, size=18.0, color=_CYAN))
    children.append(Text("CD Out Title", c4x + 46, c4y + 18, "Output", font_size=16.0, color=_TEXT_PRI, font_weight="SemiBold", width=160))
    children.append(Text("CD Light Link", c4x + c4w - 110, c4y + 21, "Light theme", font_size=11.0, color=_CYAN, align="right", width=90, link_to="02-music-player-light"))
    children.append(Text("CD Out Dev", c4x + 46, c4y + 44, f"Shared: {DEMO_DEVICE} (Windows)", font_size=12.0, color=_TEXT_SEC, width=c4w - 66))
    children.append(Line("CD OutEq Div", c4x + 20, c4y + 78, c4x + c4w - 20, c4y + 78, stroke=_GLASS_BORDER_SOFT, stroke_width=0.9))
    children.append(make_icon("equalizer", c4x + 20, c4y + 92, size=18.0, color=_CYAN))
    children.append(Text("CD Eq Title", c4x + 46, c4y + 90, "Equalizer", font_size=15.5, color=_TEXT_PRI, font_weight="SemiBold", width=160))
    children.append(Text("CD Eq Note", c4x + 46, c4y + 114, "Shared output only; bypassed in bit-perfect and CD bypass", font_size=10.5, color=_TEXT_DIM, width=370))
    # [Flat] button — NO dropdown chevron
    children.append(make_rect_button("CD Eq Flat", c4x + c4w - 94, c4y + 90, 74, 28, "Flat", DARK_THEME, font_size=11.5))
    children.append(_make_eq_bank("CD Eq Bank", c4x + 20, c4y + 142, c4w - 40, 122, thumb_size=10.0, groove_w=3.2))

    # Bento Grid Card 5: Bottom-Right Activity card (x=1084, y=574, w=492, h=278)
    c5x, c5y, c5w, c5h = 1084.0, 574.0, 492.0, 278.0
    children.append(_make_glass_card("CD Act Glass", c5x, c5y, c5w, c5h, radius=14.0, fill="#112435", fill_alpha=0.70, border="#5a8cad", blur=glass_blur))
    children.append(make_icon("benchmark", c5x + 20, c5y + 20, size=18.0, color=_CYAN))
    children.append(Text("CD Act Title", c5x + 46, c5y + 18, "Activity", font_size=16.5, color=_TEXT_PRI, font_weight="SemiBold", width=160))
    children.append(Text("CD Act MinLink", c5x + c5w - 110, c5y + 21, "Min 860×620", font_size=11.0, color=_TEXT_SEC, align="right", width=90, link_to="01c-music-player-min-860x620"))

    # Cyan live oscilloscope waveform box
    ox, oy, ow, oh = c5x + 20, c5y + 62, c5w - 40, 122.0
    children.append(Rect("CD Osc Well", ox, oy, ow, oh, fill="#081522", fill_alpha=0.75, stroke=_GLASS_BORDER, stroke_width=1.0, radius=8.0))
    children.append(Line("CD Osc Axis", ox + 8, oy + oh / 2.0, ox + ow - 8, oy + oh / 2.0, stroke=_CYAN, stroke_width=0.8, opacity=0.40))
    # Damped live waveform polyline path
    pts = []
    steps = 90
    for i in range(steps + 1):
        t = i / float(steps)
        px = 6.0 + (ow - 12.0) * t
        env = math.exp(-t * 3.1) * 0.90 + 0.08 * (1.0 - t)
        py = oh / 2.0 + math.sin(t * 78.0) * (oh * 0.42) * env
        pts.append(f"{'M' if i == 0 else 'L'} {px:.1f} {py:.1f}")
    children.append(
        Path(
            "CD Osc Wave",
            ox,
            oy,
            " ".join(pts),
            width=ow,
            height=oh,
            viewbox_w=ow,
            viewbox_h=oh,
            fill=None,
            stroke=_CYAN_BRIGHT,
            stroke_width=1.8,
        )
    )
    children.append(Text("CD Act Playing", c5x + 22, c5y + 200, f"Playing {DEMO_TRACK} ({DEMO_TRACK_COUNT}).", font_size=13.0, color=_TEXT_PRI, width=c5w - 44))
    children.append(Text("CD Act Taskbar", c5x + 22, c5y + 230, "✓  Windows taskbar thumbnail media controls connected.", font_size=11.5, color=_TEXT_SEC, width=c5w - 44))

    # Bottom slim footer strip (y=862..892)
    children.append(Circle("CD Foot Dot", 30, 878, 3.8, fill=_OK_GREEN))
    children.append(
        Text(
            "CD Foot Left",
            42,
            871,
            "Native C11/C++23 build · Playback, direct CD, CTDB verify/repair, conversion, metadata copy and diagnostics connected.",
            font_size=10.5,
            color=_TEXT_SEC,
            width=820,
        )
    )
    children.append(
        Text(
            "CD Foot Right",
            w - 544,
            871,
            f"Simulated blur: 8 px  ·  Concept D (Concept-only glass)  ·  {DEMO_FORMAT}",
            font_size=10.5,
            color=_TEXT_SEC,
            align="right",
            width=520,
        )
    )

    return Artboard(
        slug=CONCEPT_SLUGS["D"],
        name="Concept D - Glass cards",
        width=w,
        height=h,
        fill="#091522",
        category=CATEGORY_CONCEPTS,
        children=children,
        escape_to="01-music-player-dark",
    )


# ---------------------------------------------------------------------------
# Public Entry Point
# ---------------------------------------------------------------------------

def build_desktop_concept_artboards() -> list[Artboard]:
    """Return the 4 Concept A–D desktop layout exploration artboards (1600x900)."""
    return [
        _build_concept_a(),
        _build_concept_b(),
        _build_concept_c(),
        _build_concept_d(),
    ]
