"""Concept O-R Aero UI layout artboards for the 7ZLAF Studio Adobe XD export.

Exported by `build_desktop_aero_concept_artboards()` (4 artboards, 1600x900,
category "06 - UI Layout Concepts", escape_to "01-music-player-dark"):
  - 31o-concept-o-aero-library             ("Concept O - Aero library")
  - 31p-concept-p-aero-two-pane            ("Concept P - Aero two-pane")
  - 31q-concept-q-aero-current-plus-library ("Concept Q - Aero current + library")
  - 31r-concept-r-aero-library-strip       ("Concept R - Aero library strip")

Matches the exact existing b5 UI Aero glass level:
  - Solid slate chrome (`DARK_THEME["header_bg"]`, `DARK_THEME["sidebar_bg"]`,
    and standard `toolbar_bg -> sidebar_bg` bottom transport dock gradient).
  - Simulated artwork blur strictly confined to the inner workspace rect:
    `Blur(amount=18.0, background=False)` at `opacity=0.20` +
    `aero_shaft_gradient(DARK_THEME)` at `opacity=0.55`.
  - Zero `background=True` blurs; zero embedded `.webp` screenshots.
  - Native XD primitives using `APP_LOGO_PATH`, `DEMO_COVER_ART_PATH`, and
    reusable builders from `theme_tokens.py` / `desktop_pages.py`.
"""

from __future__ import annotations

from typing import Any

from .desktop_pages import (
    DEMO_ACTIVE_TRACK,
    DEMO_ALBUM_TITLE,
    DEMO_ARTIST,
    DEMO_PROGRESS_NORM,
    DEMO_TIME_LABEL,
    DEMO_TOTAL_TRACKS,
    DEMO_TRACK_TITLE,
    EQ_BAND_CAPTIONS,
    EQ_BAND_DEMO_NORMS,
    LOSSLESS_HORIZONS_MARKERS,
)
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
    make_rect_button,
    make_slider,
    make_spectrum_visualizer,
    make_transport_orb,
    soft_shadow,
)

# ---------------------------------------------------------------------------
# Shared constants & concept registry (b5 | A..R)
# ---------------------------------------------------------------------------

T = DARK_THEME
CATEGORY_CONCEPTS = "06 - UI Layout Concepts"
ESCAPE_TARGET = "01-music-player-dark"
APP_VERSION = "0.0.6.2-b5"
TAGLINE = "Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF"
DEMO_DEVICE = "Headphones (Realtek USB Audio)"
DEMO_CODEC = "7ZLAF v6"
DEMO_FORMAT = "16-bit / 44.1 kHz · Stereo"
DEMO_TOTAL_SIZE = "23.1 MB"

W = 1600.0
H = 900.0
HEADER_H = 48.0
SIDEBAR_W = 200.0
DOCK_H = 120.0
FOOTER_H = 24.0
WORK_X = SIDEBAR_W
WORK_Y = HEADER_H
WORK_W = W - SIDEBAR_W          # 1400.0
DOCK_Y = H - FOOTER_H - DOCK_H  # 756.0
WORK_H = DOCK_Y - WORK_Y        # 708.0

CONCEPT_SLUGS_AR: dict[str, str] = {
    "b5": "01-music-player-dark",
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

LINK_LIGHT_THEME = "02-music-player-light"
LINK_QUEUE = "03-play-queue"
LINK_CD_RIPPER = "04-cd-ripper"
LINK_SINGLE_TRACK = "05-single-track"
LINK_BATCH_CONVERTER = "06-batch-converter"
LINK_METADATA = "07-metadata-editor"
LINK_SETTINGS = "08-settings-appearance"
LINK_PLAYBACK_CD = "09-settings-playback"
LINK_MINI_PLAYER = "16a-mini-player-active"
LINK_FULLSCREEN = "17-fullscreen-player"
LINK_MIN_WINDOW = "01c-music-player-min-860x620"
LINK_BLUR_MATRIX = "01b-blur-comparison-matrix"
LINK_COMBO_OPTICAL = "07c-desktop-dropdown-menus-1"
LINK_ABOUT = "21a-about-dialog"

# Single navigation system (left sidebar ONLY — zero top tab strip)
SIDEBAR_ITEMS: list[tuple[str, str, str | None]] = [
    ("Library", "music_player", None),
    ("Queue", "play_queue", LINK_QUEUE),
    ("CD ripper", "cd_ripper", LINK_CD_RIPPER),
    ("Single track", "single_track", LINK_SINGLE_TRACK),
    ("Batch converter", "batch_converter", LINK_BATCH_CONVERTER),
    ("Metadata", "metadata", LINK_METADATA),
]

# Unified 6-track "Lossless Horizons" data (sum = 0:27, 23.1 MB)
# (num, title, duration, fmt, bits, rate, source, size)
TRACK_ROWS: list[tuple[str, str, str, str, str, str, str, str]] = [
    ("01", "Overture in Cobalt Glass", "0:04", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "3.4 MB"),
    ("02", "Signal Over the Horizon", "0:05", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "4.2 MB"),
    ("03", "Prism Contiguity", "0:05", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "4.3 MB"),
    ("04", "Nocturne for Gapless Streams", "0:04", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "3.5 MB"),
    ("05", "True-Peak Horizon (-0.3 dBFS)", "0:05", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "4.1 MB"),
    ("06", "Lead-Out Verification", "0:04", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "3.6 MB"),
]

# 14-bar visualizer contour for Concept Q
_Q_SPECTRUM_BANDS = [42, 62, 82, 92, 74, 58, 66, 52, 60, 48, 38, 28, 20, 14]


# ---------------------------------------------------------------------------
# 2-Row 190x24 Concept Switcher (b5 | A..R, 0 self-links)
# ---------------------------------------------------------------------------

def _make_switcher_ar(name: str, x: float, y: float, active_key: str) -> Group:
    """Compact 2-row 190x24 Aero switcher linking b5 + all 20 other concepts (A..R, U, V, Btn)."""
    w, h = 190.0, 24.0
    children: list[Any] = [
        Rect(
            f"{name} Shell",
            0,
            0,
            w,
            h,
            fill=T["table_bg"],
            stroke=T["panel_border"],
            stroke_width=0.85,
            radius=6.0,
        ),
        Line(
            f"{name} Top Sheen",
            4.0,
            0.9,
            w - 4.0,
            0.9,
            stroke=T["glass_highlight"],
            stroke_width=0.6,
            opacity=0.28,
        ),
    ]

    def _add_chip(key: str, cx: float, cy: float, seg_w: float, ch: float) -> None:
        is_act = key == active_key
        tgt = None if is_act else CONCEPT_SLUGS_AR[key]
        chip_children: list[Any] = [
            Rect(
                f"{name} {key} BG",
                0,
                0,
                seg_w,
                ch,
                fill=T["accent_button_face"] if is_act else T["panel_bg"],
                stroke=T["accent"] if is_act else T["steel_border"],
                stroke_width=0.75 if is_act else 0.5,
                radius=3.5,
            ),
            Text(
                f"{name} {key} Text",
                0,
                0.9,
                key,
                font_size=7.1,
                color=T["accent_button_fg"] if is_act else T["text_muted"],
                font_weight="Bold" if is_act else "SemiBold",
                align="center",
                width=seg_w,
            ),
        ]
        children.append(Group(f"{name} Chip {key}", cx, cy, chip_children, link_to=tgt))

    # Row 1 (y=1.5, h=9.8, cx=2.8): "b5" (w=18.4, gap=1.0) + "A".."J" (w=15.6, gap=0.8) -> max x = 185.4
    cx = 2.8
    _add_chip("b5", cx, 1.5, 18.4, 9.8)
    cx += 18.4 + 1.0
    for key in ("A", "B", "C", "D", "E", "F", "G", "H", "I", "J"):
        _add_chip(key, cx, 1.5, 15.6, 9.8)
        cx += 15.6 + 0.8

    # Row 2 (y=12.6, h=9.8, cx=2.8): "K".."R","U","V" (w=15.6, gap=0.8) + "Btn" (w=20.6) -> max x = 187.4
    cx = 2.8
    for key in ("K", "L", "M", "N", "O", "P", "Q", "R", "U", "V"):
        _add_chip(key, cx, 12.6, 15.6, 9.8)
        cx += 15.6 + 0.8
    _add_chip("Btn", cx, 12.6, 20.6, 9.8)

    return Group(name, x, y, children)


# ---------------------------------------------------------------------------
# Shared b5 Aero helpers (chrome, text links, icons, procedural covers)
# ---------------------------------------------------------------------------

def _text_link(
    name: str,
    x: float,
    y: float,
    w: float,
    label: str,
    link_to: str,
    font_size: float = 10.5,
    align: str = "left",
) -> Group:
    return Group(
        name,
        x,
        y,
        [
            Text(
                f"{name} Text",
                0,
                0,
                label,
                font_size=font_size,
                color=T["link"],
                font_weight="SemiBold",
                align=align,
                width=w,
            )
        ],
        link_to=link_to,
    )


def _make_caption_buttons(name: str, x: float, y: float) -> Group:
    """Minimal flat Windows 11-style window caption glyphs matching b5 preview."""
    return Group(
        name,
        x,
        y,
        [
            Line(f"{name} Min", 10, 14, 21, 14, stroke=T["text_muted"], stroke_width=1.2),
            Rect(f"{name} Max", 44, 8, 11, 11, fill=None, stroke=T["text_muted"], stroke_width=1.1, radius=1.0),
            Path(
                f"{name} Close",
                78,
                8,
                "M 0 0 L 10 10 M 10 0 L 0 10",
                width=10.0,
                height=10.0,
                viewbox_w=10.0,
                viewbox_h=10.0,
                stroke=T["text_muted"],
                stroke_width=1.25,
            ),
        ],
    )


def _make_view_toggle(name: str, x: float, y: float, grid_active: bool = True) -> Group:
    """Compact 68x30 [grid | list] segmented toggle matching mockups O & R."""
    children: list[Any] = [
        Rect(
            f"{name} Well",
            0,
            0,
            68,
            30,
            fill=T["input_bg"],
            stroke=T["steel_border"],
            stroke_width=1.0,
            radius=4.0,
        ),
        Rect(
            f"{name} Active",
            2 if grid_active else 34,
            2,
            32,
            26,
            fill=T["accent_button_face"],
            stroke=T["accent"],
            stroke_width=0.9,
            radius=3.0,
        ),
    ]
    # 2x2 grid icon
    g_col = T["accent_button_fg"] if grid_active else T["text_muted"]
    for dx in (0.0, 7.0):
        for dy in (0.0, 7.0):
            children.append(
                Rect(f"{name} G {int(dx)}{int(dy)}", 12 + dx, 9 + dy, 5.0, 5.0, fill=g_col, radius=0.8)
            )
    # 3-line list icon
    l_col = T["accent_button_fg"] if not grid_active else T["text_muted"]
    for dy in (0.0, 5.0, 10.0):
        children.append(
            Line(f"{name} L {int(dy)}", 43, 10 + dy, 58, 10 + dy, stroke=l_col, stroke_width=1.7)
        )
    return Group(name, x, y, children)


def _make_search_box(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float = 30.0,
    placeholder: str = "Search library... (Concept-only)",
    show_clear: bool = False,
) -> Group:
    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            w,
            h,
            fill=T["input_bg"],
            stroke=T["input_border"],
            stroke_width=1.0,
            radius=4.0,
        ),
        make_icon("search", 9, (h - 14.0) / 2.0, size=14.0, color=T["text_muted"]),
        Text(
            f"{name} Text",
            29,
            (h - 11.5) / 2.0 - 0.8,
            placeholder,
            font_size=11.0,
            color=T["input_placeholder"],
            width=w - (52.0 if show_clear else 36.0),
        ),
    ]
    if show_clear:
        children.append(make_icon("close", w - 21.0, (h - 11.0) / 2.0, size=11.0, color=T["text_muted"], opacity=0.75))
    return Group(name, x, y, children)


def _make_heart_icon(name: str, x: float, y: float, size: float = 16.0, color: str = "#8ed7ff") -> Group:
    return Group(
        name,
        x,
        y,
        [
            Path(
                f"{name} Path",
                0,
                0,
                "M 12 21 C 12 21 3 14.6 3 8.5 C 3 5.4 5.4 3 8.2 3 C 9.9 3 11.4 3.9 12 5.2 "
                "C 12.6 3.9 14.1 3 15.8 3 C 18.6 3 21 5.4 21 8.5 C 21 14.6 12 21 12 21 Z",
                width=size,
                height=size,
                viewbox_w=24.0,
                viewbox_h=24.0,
                fill=None,
                stroke=color,
                stroke_width=1.8,
            )
        ],
    )


def _make_active_eq_glyph(name: str, x: float, y: float, color: str = "#8ed7ff") -> Group:
    """Tiny 3-bar playback indicator for active table rows."""
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} B1", 0, 5, 2.5, 7, fill=color, radius=1.0),
            Rect(f"{name} B2", 4, 1, 2.5, 11, fill=color, radius=1.0),
            Rect(f"{name} B3", 8, 4, 2.5, 8, fill=color, radius=1.0),
        ],
    )


def _make_procedural_cover(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    style: str,
    radius: float = 4.0,
    tag_concept: bool = True,
) -> Group:
    """Crisp native vector procedural cover art for concept-only shelf items."""
    kids: list[Any] = []
    if style == "night_drive":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#10183a"), GradientStop(0.55, "#421f64"), GradientStop(1.0, "#151126")]), radius=radius),
            Circle(f"{name} Glow", w * 0.5, h * 0.52, w * 0.34, fill=RadialGradient([GradientStop(0.0, "#ff5ca8", 0.55), GradientStop(1.0, "#1a1338", 0.0)])),
            Rect(f"{name} T1", w * 0.06, h * 0.28, w * 0.14, h * 0.36, fill="#122147"),
            Rect(f"{name} T2", w * 0.22, h * 0.18, w * 0.12, h * 0.46, fill="#182b59"),
            Rect(f"{name} T3", w * 0.66, h * 0.22, w * 0.14, h * 0.42, fill="#172752"),
            Rect(f"{name} T4", w * 0.82, h * 0.30, w * 0.13, h * 0.34, fill="#111d3d"),
            Line(f"{name} RoadL", w * 0.12, h, w * 0.46, h * 0.60, stroke="#45d8ff", stroke_width=1.4),
            Line(f"{name} RoadR", w * 0.88, h, w * 0.54, h * 0.60, stroke="#ff5aa8", stroke_width=1.4),
            Line(f"{name} Mid", w * 0.50, h, w * 0.50, h * 0.62, stroke="#e8f7ff", stroke_width=1.0, dash=[4, 4]),
        ])
    elif style == "northern_light":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(165.0, [GradientStop(0.0, "#081d2c"), GradientStop(0.55, "#0d4a52"), GradientStop(1.0, "#092130")]), radius=radius),
            Circle(f"{name} Aur1", w * 0.62, h * 0.28, w * 0.46, fill=RadialGradient([GradientStop(0.0, "#4cf2b4", 0.55), GradientStop(0.55, "#19a89d", 0.18), GradientStop(1.0, "#081d2c", 0.0)])),
            Path(f"{name} Ribbon", 0, h * 0.08, "M 0 42 C 26 8, 56 46, 86 14 C 110 0, 128 24, 150 6 L 150 38 C 122 50, 96 26, 70 48 C 40 62, 18 46, 0 56 Z", width=w, height=h * 0.55, viewbox_w=150, viewbox_h=64, fill="#5effc4", opacity=0.38),
            Path(f"{name} Ridge", 0, h * 0.56, "M 0 38 L 32 14 L 58 28 L 92 8 L 122 24 L 150 12 L 150 60 L 0 60 Z", width=w, height=h * 0.44, viewbox_w=150, viewbox_h=60, fill="#0b1f2e"),
        ])
    elif style == "glass_tides":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(135.0, [GradientStop(0.0, "#102738"), GradientStop(0.55, "#1b4a64"), GradientStop(1.0, "#0a1c28")]), radius=radius),
            Path(f"{name} W1", 0, h * 0.24, "M 0 32 C 36 4, 72 60, 112 22 C 132 6, 144 20, 150 16 L 150 84 L 0 84 Z", width=w, height=h * 0.76, viewbox_w=150, viewbox_h=84, fill="#2e7ca0", opacity=0.45),
            Path(f"{name} W2", 0, h * 0.36, "M 0 28 C 40 54, 74 4, 116 32 C 134 42, 144 28, 150 26 L 150 72 L 0 72 Z", width=w, height=h * 0.64, viewbox_w=150, viewbox_h=72, fill="#63b8de", opacity=0.36),
            Path(f"{name} Crest", 0, h * 0.38, "M 0 26 C 40 52, 74 2, 116 30 C 134 40, 144 26, 150 24", width=w, height=h * 0.56, viewbox_w=150, viewbox_h=72, fill=None, stroke="#b4e8ff", stroke_width=1.2, opacity=0.75),
        ])
    elif style == "analog_skies":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#3b5670"), GradientStop(0.45, "#a37b66"), GradientStop(1.0, "#e6a46c")]), radius=radius),
            Circle(f"{name} Sun", w * 0.50, h * 0.48, w * 0.24, fill=LinearGradient(180.0, [GradientStop(0.0, "#ffe8b2"), GradientStop(1.0, "#f08f4e")])),
            Path(f"{name} C1", 0, h * 0.54, "M 0 34 C 34 10, 62 36, 98 18 C 122 8, 138 22, 150 18 L 150 64 L 0 64 Z", width=w, height=h * 0.46, viewbox_w=150, viewbox_h=64, fill="#c47e5c", opacity=0.78),
            Path(f"{name} C2", 0, h * 0.68, "M 0 24 C 38 4, 72 34, 110 14 C 128 8, 142 18, 150 16 L 150 48 L 0 48 Z", width=w, height=h * 0.32, viewbox_w=150, viewbox_h=48, fill="#6e4b45", opacity=0.88),
        ])
    elif style == "silent_atlas":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(150.0, [GradientStop(0.0, "#193040"), GradientStop(1.0, "#0d1b26")]), radius=radius),
            Path(f"{name} T1", 0, h * 0.14, "M 0 18 C 38 6, 84 44, 150 20", width=w, height=h * 0.42, viewbox_w=150, viewbox_h=60, fill=None, stroke="#46728c", stroke_width=1.0, opacity=0.60),
            Path(f"{name} T2", 0, h * 0.28, "M 0 22 C 42 8, 86 48, 150 22", width=w, height=h * 0.42, viewbox_w=150, viewbox_h=60, fill=None, stroke="#5385a3", stroke_width=1.0, opacity=0.58),
            Path(f"{name} T3", 0, h * 0.42, "M 0 24 C 44 10, 88 50, 150 24", width=w, height=h * 0.42, viewbox_w=150, viewbox_h=60, fill=None, stroke="#67a2c4", stroke_width=1.0, opacity=0.55),
            Path(f"{name} T4", 0, h * 0.56, "M 0 26 C 46 12, 92 48, 150 28", width=w, height=h * 0.40, viewbox_w=150, viewbox_h=60, fill=None, stroke="#85c4e6", stroke_width=1.0, opacity=0.52),
            Path(f"{name} T5", 0, h * 0.70, "M 0 22 C 48 10, 96 42, 150 24", width=w, height=h * 0.28, viewbox_w=150, viewbox_h=48, fill=None, stroke="#9fd8f5", stroke_width=0.9, opacity=0.42),
            Circle(f"{name} Dot", w * 0.64, h * 0.36, 3.0, fill="#8ed7ff"),
        ])
    elif style == "midnight_circuit":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#0a1630"), GradientStop(0.6, "#143060"), GradientStop(1.0, "#0b1a36")]), radius=radius),
            Rect(f"{name} B1", w * 0.08, h * 0.34, w * 0.16, h * 0.32, fill="#1a4780"),
            Rect(f"{name} B2", w * 0.28, h * 0.18, w * 0.18, h * 0.48, fill="#1d5b9e"),
            Rect(f"{name} B3", w * 0.52, h * 0.26, w * 0.16, h * 0.40, fill="#244080"),
            Rect(f"{name} B4", w * 0.72, h * 0.38, w * 0.18, h * 0.28, fill="#183d73"),
            Line(f"{name} H1", 0, h * 0.72, w, h * 0.72, stroke="#47c4ff", stroke_width=1.0, opacity=0.7),
            Line(f"{name} H2", 0, h * 0.84, w, h * 0.84, stroke="#ff5aa8", stroke_width=0.9, opacity=0.6),
            Line(f"{name} V1", w * 0.20, h, w * 0.44, h * 0.66, stroke="#47c4ff", stroke_width=0.8, opacity=0.55),
            Line(f"{name} V2", w * 0.80, h, w * 0.56, h * 0.66, stroke="#ff5aa8", stroke_width=0.8, opacity=0.55),
        ])
    elif style == "solar_drift":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#1d3145"), GradientStop(0.55, "#82644f"), GradientStop(1.0, "#3b281c")]), radius=radius),
            Circle(f"{name} Sun", w * 0.50, h * 0.40, w * 0.20, fill=RadialGradient([GradientStop(0.0, "#fff2c2"), GradientStop(0.65, "#f0a04a"), GradientStop(1.0, "#d46a2c", 0.0)])),
            Path(f"{name} D1", 0, h * 0.56, "M 0 36 C 36 10, 74 44, 150 18 L 150 64 L 0 64 Z", width=w, height=h * 0.44, viewbox_w=150, viewbox_h=64, fill="#7d4a2c"),
            Path(f"{name} D2", 0, h * 0.70, "M 0 24 C 46 6, 86 38, 150 12 L 150 48 L 0 48 Z", width=w, height=h * 0.30, viewbox_w=150, viewbox_h=48, fill="#3f2416"),
        ])
    elif style == "neon_coastline":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#21164a"), GradientStop(0.52, "#7d286f"), GradientStop(1.0, "#f07268")]), radius=radius),
            Circle(f"{name} Sun", w * 0.50, h * 0.56, w * 0.24, fill=LinearGradient(180.0, [GradientStop(0.0, "#ffe49e"), GradientStop(1.0, "#ff5ca8")])),
            Rect(f"{name} Sea", 0, h * 0.64, w, h * 0.36, fill="#1b1238", opacity=0.88),
            Line(f"{name} Ref", w * 0.28, h * 0.74, w * 0.72, h * 0.74, stroke="#ff7ec3", stroke_width=1.4, opacity=0.7),
            Line(f"{name} Ref2", w * 0.34, h * 0.84, w * 0.66, h * 0.84, stroke="#75dcff", stroke_width=1.2, opacity=0.6),
            Path(f"{name} PalmL", w * 0.04, h * 0.14, "M 18 70 Q 12 36 22 14 M 22 14 L 4 8 M 22 14 L 38 6 M 22 14 L 40 24", width=w * 0.36, height=h * 0.62, viewbox_w=46, viewbox_h=72, fill=None, stroke="#100821", stroke_width=2.6),
            Path(f"{name} PalmR", w * 0.64, h * 0.18, "M 28 70 Q 32 36 22 14 M 22 14 L 6 10 M 22 14 L 40 8 M 22 14 L 4 26", width=w * 0.32, height=h * 0.56, viewbox_w=46, viewbox_h=72, fill=None, stroke="#100821", stroke_width=2.5),
        ])
    elif style == "analog_horizons":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#1c2447"), GradientStop(0.50, "#9c3e5e"), GradientStop(1.0, "#e67c52")]), radius=radius),
            Circle(f"{name} Sun", w * 0.50, h * 0.52, w * 0.28, fill=LinearGradient(180.0, [GradientStop(0.0, "#ffd875"), GradientStop(1.0, "#f05c4e")])),
            Path(f"{name} M1", 0, h * 0.54, "M 0 38 L 36 16 L 62 32 L 96 10 L 128 28 L 150 18 L 150 64 L 0 64 Z", width=w, height=h * 0.46, viewbox_w=150, viewbox_h=64, fill="#261738"),
            Path(f"{name} Water", 0, h * 0.78, "M 0 8 L 150 8 L 150 40 L 0 40 Z", width=w, height=h * 0.22, viewbox_w=150, viewbox_h=40, fill="#160f26", opacity=0.72),
        ])
    elif style == "deep_signal":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#081629"), GradientStop(1.0, "#0c2b4a")]), radius=radius),
            Circle(f"{name} Glow", w * 0.5, h * 0.5, w * 0.42, fill=RadialGradient([GradientStop(0.0, "#2da8ff", 0.42), GradientStop(1.0, "#081629", 0.0)])),
        ])
        for i in range(13):
            bx = w * (0.08 + i * 0.07)
            bh = h * (0.14 + 0.52 * (1.0 - abs(i - 6) / 6.5))
            kids.append(Rect(f"{name} Bar {i}", bx, (h - bh) / 2.0, max(1.6, w * 0.025), bh, fill="#5ecbff", opacity=0.78, radius=1.0))
    elif style == "glass_meridian":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(145.0, [GradientStop(0.0, "#122436"), GradientStop(0.55, "#42334a"), GradientStop(1.0, "#182838")]), radius=radius),
            Path(f"{name} M1", 0, h * 0.16, "M 0 58 C 36 10, 74 72, 118 22 C 132 8, 144 18, 150 14", width=w, height=h * 0.72, viewbox_w=150, viewbox_h=80, fill=None, stroke="#ff9b6b", stroke_width=2.0, opacity=0.75),
            Path(f"{name} M2", 0, h * 0.28, "M 0 52 C 42 4, 78 66, 120 18 C 136 8, 144 26, 150 22", width=w, height=h * 0.64, viewbox_w=150, viewbox_h=80, fill=None, stroke="#f05a8e", stroke_width=1.8, opacity=0.65),
            Path(f"{name} M3", 0, h * 0.40, "M 0 46 C 38 14, 76 58, 122 18 C 136 12, 144 28, 150 28", width=w, height=h * 0.56, viewbox_w=150, viewbox_h=80, fill=None, stroke="#75cfff", stroke_width=1.6, opacity=0.62),
        ])
    elif style == "northern_static":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(160.0, [GradientStop(0.0, "#83b8ba"), GradientStop(0.48, "#2e7a82"), GradientStop(1.0, "#103240")]), radius=radius),
            Path(f"{name} P1", 0, h * 0.14, "M 0 38 L 78 14 L 150 48 L 150 80 L 0 80 Z", width=w, height=h * 0.86, viewbox_w=150, viewbox_h=80, fill="#19525e", opacity=0.78),
            Path(f"{name} P2", 0, h * 0.42, "M 0 44 L 64 12 L 150 40 L 150 68 L 0 68 Z", width=w, height=h * 0.58, viewbox_w=150, viewbox_h=68, fill="#0d2f3b", opacity=0.88),
            Line(f"{name} Cut", 0, h * 0.42, w, h * 0.42, stroke="#bfeef0", stroke_width=0.9, opacity=0.55),
        ])
    elif style == "evening_cargo":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(135.0, [GradientStop(0.0, "#0b1428"), GradientStop(0.50, "#382252"), GradientStop(1.0, "#11284a")]), radius=radius),
            Circle(f"{name} Neb", w * 0.52, h * 0.48, w * 0.44, fill=RadialGradient([GradientStop(0.0, "#d468b8", 0.58), GradientStop(0.48, "#4c72d4", 0.25), GradientStop(1.0, "#0b1428", 0.0)])),
            Circle(f"{name} S1", w * 0.22, h * 0.22, 1.3, fill="#f4faff"),
            Circle(f"{name} S2", w * 0.78, h * 0.28, 1.1, fill="#9ee4ff"),
            Circle(f"{name} S3", w * 0.34, h * 0.76, 1.2, fill="#ffd7f0"),
            Circle(f"{name} S4", w * 0.72, h * 0.74, 1.0, fill="#ffffff"),
        ])
    elif style == "slow_orbit":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#b8c8d4"), GradientStop(0.55, "#7c94a6"), GradientStop(1.0, "#344a5c")]), radius=radius),
            Path(f"{name} H1", 0, h * 0.36, "M 0 38 L 40 16 L 78 32 L 116 12 L 150 28 L 150 74 L 0 74 Z", width=w, height=h * 0.64, viewbox_w=150, viewbox_h=74, fill="#4c6478", opacity=0.80),
            Path(f"{name} H2", 0, h * 0.58, "M 0 26 L 48 6 L 96 28 L 150 10 L 150 52 L 0 52 Z", width=w, height=h * 0.42, viewbox_w=150, viewbox_h=52, fill="#243544", opacity=0.92),
        ])
    elif style == "prism_drift":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#0b2e3d"), GradientStop(0.52, "#195e75"), GradientStop(1.0, "#0a2133")]), radius=radius),
            Circle(f"{name} Halo", w * 0.5, h * 0.48, w * 0.32, fill=RadialGradient([GradientStop(0.0, "#8ff2f8", 0.30), GradientStop(1.0, "#0a2133", 0.0)])),
            Circle(f"{name} Ring", w * 0.5, h * 0.48, w * 0.19, fill=None, stroke="#b4f7ff", stroke_width=1.6),
            Line(f"{name} G1", 0, h * 0.72, w, h * 0.72, stroke="#48c4f0", stroke_width=0.9, opacity=0.65),
            Line(f"{name} G2", 0, h * 0.85, w, h * 0.85, stroke="#48c4f0", stroke_width=0.8, opacity=0.50),
            Line(f"{name} GV1", w * 0.24, h, w * 0.46, h * 0.66, stroke="#48c4f0", stroke_width=0.75, opacity=0.50),
            Line(f"{name} GV2", w * 0.76, h, w * 0.54, h * 0.66, stroke="#48c4f0", stroke_width=0.75, opacity=0.50),
        ])
    elif style == "northern_signal":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#241642"), GradientStop(0.52, "#6a2564"), GradientStop(1.0, "#1c1330")]), radius=radius),
            Circle(f"{name} Sun", w * 0.5, h * 0.42, w * 0.18, fill=LinearGradient(180.0, [GradientStop(0.0, "#ff5fa8"), GradientStop(1.0, "#a82472")])),
            Path(f"{name} M", 0, h * 0.46, "M 0 42 L 34 18 L 62 34 L 92 14 L 122 30 L 150 20 L 150 68 L 0 68 Z", width=w, height=h * 0.54, viewbox_w=150, viewbox_h=68, fill="#1a1230"),
        ])
    elif style == "neon_shoreline":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#1d1440"), GradientStop(0.50, "#6d2678"), GradientStop(1.0, "#e86aa0")]), radius=radius),
            Circle(f"{name} Sun", w * 0.50, h * 0.52, w * 0.23, fill=LinearGradient(180.0, [GradientStop(0.0, "#fff0a8"), GradientStop(1.0, "#ff5ca8")])),
            Rect(f"{name} Horizon", 0, h * 0.63, w, h * 0.37, fill="#161030", opacity=0.92),
            Line(f"{name} W1", w * 0.22, h * 0.72, w * 0.78, h * 0.72, stroke="#ff7ec3", stroke_width=1.4, opacity=0.72),
            Line(f"{name} W2", w * 0.30, h * 0.82, w * 0.70, h * 0.82, stroke="#74d8ff", stroke_width=1.2, opacity=0.65),
            Path(f"{name} PalmL", w * 0.04, h * 0.16, "M 18 70 Q 12 36 22 14 M 22 14 L 4 8 M 22 14 L 38 6 M 22 14 L 40 24", width=w * 0.36, height=h * 0.58, viewbox_w=46, viewbox_h=72, fill=None, stroke="#0d071c", stroke_width=2.6),
            Path(f"{name} PalmR", w * 0.64, h * 0.20, "M 28 70 Q 32 36 22 14 M 22 14 L 6 10 M 22 14 L 40 8 M 22 14 L 4 26", width=w * 0.32, height=h * 0.52, viewbox_w=46, viewbox_h=72, fill=None, stroke="#0d071c", stroke_width=2.5),
        ])
    elif style == "amber_coastline":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#2e2438"), GradientStop(0.50, "#9e5038"), GradientStop(1.0, "#291c24")]), radius=radius),
            Circle(f"{name} Sun", w * 0.5, h * 0.44, w * 0.24, fill=LinearGradient(180.0, [GradientStop(0.0, "#ffd470"), GradientStop(1.0, "#eb6538")])),
            Path(f"{name} Ground", 0, h * 0.60, "M 0 0 L 150 0 L 150 60 L 0 60 Z", width=w, height=h * 0.40, viewbox_w=150, viewbox_h=60, fill="#241c2e"),
            Path(f"{name} RoadEdge", w * 0.24, h * 0.60, "M 40 0 C 20 14, 52 28, 12 52", width=w * 0.52, height=h * 0.40, viewbox_w=68, viewbox_h=52, fill=None, stroke="#f0a862", stroke_width=1.8),
        ])
    elif style == "midnight_vector":
        kids.extend([
            Rect(f"{name} Sky", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#0b1830"), GradientStop(0.65, "#153054"), GradientStop(1.0, "#091324")]), radius=radius),
            Circle(f"{name} Moon", w * 0.26, h * 0.26, w * 0.10, fill="#e6f0ff"),
            Circle(f"{name} Cut", w * 0.30, h * 0.24, w * 0.09, fill="#0e203d"),
            Line(f"{name} G1", 0, h * 0.72, w, h * 0.72, stroke="#4086b8", stroke_width=0.9, opacity=0.65),
            Line(f"{name} G2", 0, h * 0.85, w, h * 0.85, stroke="#4086b8", stroke_width=0.8, opacity=0.50),
            Circle(f"{name} S1", w * 0.68, h * 0.24, 1.3, fill="#d4ecff"),
            Circle(f"{name} S2", w * 0.80, h * 0.40, 1.1, fill="#9bd2ff"),
        ])
    elif style == "verdant_grid":
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(180.0, [GradientStop(0.0, "#193638"), GradientStop(0.55, "#42706b"), GradientStop(1.0, "#122624")]), radius=radius),
            Circle(f"{name} Sun", w * 0.56, h * 0.44, w * 0.15, fill="#f5e6c4", opacity=0.88),
            Path(f"{name} Hill", 0, h * 0.38, "M 0 38 C 30 6, 62 46, 98 24 C 122 10, 140 28, 150 26 L 150 74 L 0 74 Z", width=w, height=h * 0.62, viewbox_w=150, viewbox_h=74, fill="#1a403a", opacity=0.85),
            Path(f"{name} Wire", 0, h * 0.44, "M 0 32 C 30 4, 62 42, 98 20 C 122 8, 140 24, 150 22", width=w, height=h * 0.52, viewbox_w=150, viewbox_h=74, fill=None, stroke="#88f0b8", stroke_width=1.2, opacity=0.72),
        ])
    else:  # glass_peaks
        kids.extend([
            Rect(f"{name} BG", 0, 0, w, h, fill=LinearGradient(170.0, [GradientStop(0.0, "#161d40"), GradientStop(0.45, "#2b5280"), GradientStop(1.0, "#16264a")]), radius=radius),
            Path(f"{name} Aur", 0, h * 0.08, "M 0 28 C 40 2, 82 40, 150 10 L 150 38 C 102 52, 54 22, 0 46 Z", width=w, height=h * 0.48, viewbox_w=150, viewbox_h=56, fill="#6ee8e0", opacity=0.35),
            Path(f"{name} Pk", 0, h * 0.48, "M 0 48 L 36 16 L 68 34 L 106 8 L 136 28 L 150 22 L 150 68 L 0 68 Z", width=w, height=h * 0.52, viewbox_w=150, viewbox_h=68, fill="#111a36"),
            Path(f"{name} Ridge", 0, h * 0.48, "M 0 48 L 36 16 L 68 34 L 106 8 L 136 28 L 150 22", width=w, height=h * 0.52, viewbox_w=150, viewbox_h=68, fill=None, stroke="#9ed8ff", stroke_width=0.9, opacity=0.6),
        ])

    kids.append(
        Rect(f"{name} Rim", 0, 0, w, h, fill=None, stroke=T["panel_border"], stroke_width=0.8, radius=radius, opacity=0.65)
    )
    if tag_concept and w >= 88.0:
        kids.append(
            Rect(f"{name} Tag BG", w - 58.0, 5.0, 53.0, 15.0, fill="#0c1d2b", fill_alpha=0.82, stroke=T["steel_border"], stroke_width=0.7, radius=3.0)
        )
        kids.append(
            Text(f"{name} Tag Txt", w - 58.0, 7.2, "Concept", font_size=7.8, color=T["text_muted"], font_weight="SemiBold", align="center", width=53.0)
        )
    return Group(name, x, y, kids)


# ---------------------------------------------------------------------------
# Shared b5 Aero right-rail cards (used by Concept O & Concept Q)
# ---------------------------------------------------------------------------

def _make_output_card(name: str, x: float, y: float, w: float, h: float) -> Group:
    card = make_panel_card(name, x, y, w, h, T, title="Output")
    wrapped_note = (
        "Shared: Headphones (Realtek USB Audio)\n"
        "(Windows WASAPI) [bit-perfect]\n"
        "(OS mixer active; not bit-perfect)"
    )
    card.children.extend([
        _text_link(f"{name} Theme Link", w - 110.0, 11.0, 98.0, "Light theme", LINK_LIGHT_THEME, font_size=10.0, align="right"),
        Text(f"{name} Device", 12, 32, wrapped_note, font_size=10.4, color=T["text_muted"], width=w - 24.0, line_height=14.5),
    ])
    return card


def _make_eq_card(name: str, x: float, y: float, w: float, h: float, slider_h: float = 136.0) -> Group:
    card = make_panel_card(name, x, y, w, h, T)
    card.children.extend([
        make_icon("equalizer", 12, 11, size=15.0, color=T["text_primary"]),
        Text(f"{name} Title", 33, 10.5, "Equalizer", font_size=13.0, color=T["text_primary"], font_weight="SemiBold", width=w - 110.0),
        make_rect_button(f"{name} Flat", w - 64.0, 7.0, 52.0, 24.0, "Flat", T, font_size=11.0),
        Text(f"{name} Note", 12, 36, "Shared output only; bypassed in bit-perfect and CD bypass modes.", font_size=10.3, color=T["text_muted"], width=w - 24.0, line_height=13.5),
    ])
    band_top = 69.0
    band_w = (w - 20.0) / 10.0
    for i, (cap, norm) in enumerate(zip(EQ_BAND_CAPTIONS, EQ_BAND_DEMO_NORMS)):
        bx = 10.0 + i * band_w
        card.children.append(
            make_slider(
                f"{name} Band {cap}",
                bx + (band_w - 20.0) / 2.0,
                band_top,
                20.0,
                slider_h,
                norm,
                T,
                vertical=True,
                fill_color=T["eq_amber"],
                thumb_size=10.0,
                groove_thickness=3.5,
            )
        )
        card.children.append(
            Text(f"{name} Cap {cap}", bx, band_top + slider_h + 4.0, cap, font_size=9.2, color=T["text_muted"], align="center", width=band_w)
        )
    return card


def _make_activity_card(name: str, x: float, y: float, w: float, h: float) -> Group:
    card = make_panel_card(name, x, y, w, h, T, title="Activity")
    card.children.extend([
        _text_link(f"{name} Min Link", w - 102.0, 11.0, 90.0, "Min 860×620", LINK_MIN_WINDOW, font_size=10.0, align="right"),
        Text(f"{name} Body", 12, 34, f"Playing {DEMO_TRACK_TITLE} (Track 3 / 6).", font_size=11.0, color=T["text_muted"], width=w - 24.0, line_height=14.5),
    ])
    return card


# ---------------------------------------------------------------------------
# Shared b5 Aero Shell (1600x900, solid chrome + workspace-only art blur)
# ---------------------------------------------------------------------------

def _make_aero_shell(
    slug: str,
    name: str,
    active_key: str,
    header_search_placeholder: str | None = None,
    footer_extra: str = "",
) -> Artboard:
    children: list[Any] = [
        # Solid window base
        Rect("Window Base BG", 0, 0, W, H, fill=T["window_bg"]),
        # Inner workspace base + simulated cover blur (ONLY inside workspace rect!)
        Rect("Workspace Content BG", WORK_X, WORK_Y, WORK_W, WORK_H, fill=T["content_bg"]),
        ImageRect(
            "Workspace Artwork Backdrop",
            WORK_X,
            WORK_Y,
            WORK_W,
            WORK_H,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            opacity=0.20,
            blur=Blur(amount=18.0, background=False),
        ),
        Rect(
            "Workspace Aero Shafts",
            WORK_X,
            WORK_Y,
            WORK_W,
            WORK_H,
            fill=aero_shaft_gradient(T),
            opacity=0.55,
        ),
    ]

    # --- Solid Header Bar (48px, ZERO top tab strip) ---
    hdr_kids: list[Any] = [
        Rect("Header BG", 0, 0, W, HEADER_H, fill=T["header_bg"], stroke=T["toolbar_border"], stroke_width=1.0),
        Line("Header Top Sheen", 0, 1.0, W, 1.0, stroke=T["glass_highlight"], stroke_width=0.75, opacity=0.22),
        ImageRect("Header Logo", 14, 12, 24, 24, image_path=APP_LOGO_PATH, scale_behavior="contain", link_to=LINK_ABOUT),
        Text("Header Title", 45, 14.5, "7ZLAF Studio", font_size=16.0, color=T["text_title"], font_weight="Bold", width=114),
        Text("Header Version", 162, 17.5, APP_VERSION, font_size=11.5, color=T["text_muted"], width=70),
        Text("Header Tagline", 238, 18.0, TAGLINE, font_size=11.0, color=T["text_muted"], width=410),
    ]
    if header_search_placeholder:
        hdr_kids.append(_make_search_box("Header Search", 904, 10, 356, 28, header_search_placeholder, show_clear=(active_key == "R")))
    hdr_kids.append(_make_switcher_ar("Concept Switcher", 1278, 12, active_key))
    hdr_kids.append(_make_caption_buttons("Caption Controls", 1492, 10))
    children.append(Group("Header Bar", 0, 0, hdr_kids))

    # --- Solid Left Sidebar (200px, single nav system + single Settings) ---
    sb_kids: list[Any] = [
        Rect("Sidebar BG", 0, 0, SIDEBAR_W, WORK_H, fill=T["sidebar_bg"], stroke=T["toolbar_border"], stroke_width=1.0),
    ]
    sy = 12.0
    for label, ico, tgt in SIDEBAR_ITEMS:
        sel = tgt is None
        sb_kids.append(
            Group(
                f"SidebarNav {label}",
                10,
                sy,
                [
                    Rect(
                        f"Nav {label} BG",
                        0,
                        0,
                        SIDEBAR_W - 20,
                        34,
                        fill=T["nav_selected"] if sel else None,
                        stroke=T["nav_selected_border"] if sel else None,
                        stroke_width=1.0 if sel else 0.0,
                        radius=4.0,
                    ),
                    Rect(
                        f"Nav {label} Pill",
                        2,
                        8,
                        3,
                        18,
                        fill=T["accent"],
                        radius=1.5,
                    ) if sel else Rect(f"Nav {label} Pad", 0, 0, 0.1, 0.1, fill=None),
                    make_icon(ico, 11, 9, size=16.0, color=T["text_primary"] if sel else T["text_muted"]),
                    Text(
                        f"Nav {label} Label",
                        36,
                        9.8,
                        label,
                        font_size=13.0,
                        color=T["text_primary"] if sel else T["text_muted"],
                        font_weight="SemiBold" if sel else "Regular",
                        width=SIDEBAR_W - 62,
                    ),
                ],
                link_to=tgt,
            )
        )
        sy += 38.0

    # Bottom notice card + single Settings entry directly above it
    note_h = 104.0
    note_y = WORK_H - note_h - 12.0  # local 592 -> abs 640..744
    settings_local_y = note_y - 44.0  # local 548 -> abs 596..630 (y > 480!)
    sb_kids.append(
        Group(
            "Sidebar Settings Link",
            10,
            settings_local_y,
            [
                Rect("Sidebar Settings BG", 0, 0, SIDEBAR_W - 20, 34, fill=None, radius=4.0),
                make_icon("settings", 11, 9, size=16.0, color=T["text_muted"]),
                Text("Sidebar Settings Label", 36, 9.8, "Settings", font_size=13.0, color=T["text_primary"], width=SIDEBAR_W - 62),
            ],
            link_to=LINK_SETTINGS,
        )
    )
    sb_kids.append(
        Group(
            "Sidebar Note Card",
            10,
            note_y,
            [
                Rect("Sidebar Note BG", 0, 0, SIDEBAR_W - 20, note_h, fill=T["notice_bg"], stroke=T["notice_border"], stroke_width=1.0, radius=4.0),
                Text(
                    "Sidebar Note Text",
                    10,
                    13,
                    "Native C11/C++23 build\nPlayback, direct CD, CTDB\nverify/repair, conversion,\nmetadata copy & diagnostics.",
                    font_size=10.2,
                    color=T["text_muted"],
                    width=SIDEBAR_W - 40,
                    line_height=16.0,
                ),
            ],
        )
    )
    children.append(Group("Sidebar Navigation", 0, WORK_Y, sb_kids))

    # --- Solid Bottom Transport Dock (120px, single Mini player & Full screen) ---
    dock_bg = LinearGradient(
        180.0,
        [
            GradientStop(0.0, T["toolbar_bg"], 1.0),
            GradientStop(1.0, T["sidebar_bg"], 1.0),
        ],
    )
    pad = 16.0
    rail_w = W - pad * 2.0
    groove_y = 43.0
    groove_h = 5.0
    mid = W / 2.0
    ctrl_cy = 94.0

    dock_kids: list[Any] = [
        Rect("Dock BG", 0, 0, W, DOCK_H, fill=dock_bg, stroke=T["panel_border"], stroke_width=1.0),
        Line("Dock Top Sheen", 0, 1.0, W, 1.0, stroke="#ffffff", stroke_width=1.0, opacity=0.18),
        # Segmented Track | Album pill + Track 3 / 6 badge + Summary
        Rect("Dock Mode Well", pad, 8, 114, 22, fill=T["input_bg"], stroke=T["refraction_border"], stroke_width=1.0, radius=4.0),
        make_badge("Dock Mode Track", pad + 2, 10, 53, 18, "Track", T["input_bg"], T["input_bg"], T["button_fg"], font_size=10.5, bold=False),
        make_badge("Dock Mode Album", pad + 57, 10, 55, 18, "Album", T["accent_button_face"], T["accent_button_face"], T["accent_button_fg"], font_size=10.5, bold=True),
        make_badge("Dock Track Badge", pad + 122, 9, 86, 20, "Track 3 / 6", T["panel_bg"], T["panel_border"], T["accent"], font_size=10.5, bold=True),
        Text(
            "Dock Album Summary",
            pad + 218,
            12.0,
            f"Prism Contiguity · {DEMO_ALBUM_TITLE} (v6 Gapless Edition)",
            font_size=11.0,
            color=T["text_muted"],
            width=640.0,
        ),
        # Single Mini player & Full screen buttons (abs y = 763 > 730)
        make_rect_button("Dock Mini Player", W - 246.0, 6.0, 110.0, 28.0, "Mini player", T, icon_name="mini_player", link_to=LINK_MINI_PLAYER, font_size=11.0),
        make_rect_button("Dock Full Screen", W - 126.0, 6.0, 110.0, 28.0, "Full screen", T, icon_name="fullscreen", link_to=LINK_FULLSCREEN, font_size=11.0),
        # Scrubber groove + active span + fill + markers + thumb
        Rect("Dock Groove", pad, groove_y, rail_w, groove_h, fill=T["input_bg"], stroke=T["panel_border"], stroke_width=1.0, radius=2.5),
    ]
    for num, _title, s_norm, e_norm, _ts in LOSSLESS_HORIZONS_MARKERS:
        if num == DEMO_ACTIVE_TRACK:
            dock_kids.append(
                Rect("Dock Active Span", pad + rail_w * s_norm, groove_y, max(4.0, rail_w * (e_norm - s_norm)), groove_h, fill=T["accent"], fill_alpha=0.28, radius=2.5)
            )
    dock_kids.append(
        Rect("Dock Fill", pad, groove_y, max(4.0, rail_w * DEMO_PROGRESS_NORM), groove_h, fill=T["accent"], radius=2.5)
    )
    for num, _title, s_norm, _e_norm, _ts in LOSSLESS_HORIZONS_MARKERS:
        is_act = num == DEMO_ACTIVE_TRACK
        tw = 3.0 if is_act else 2.0
        th = 15.0 if is_act else 10.0
        dock_kids.append(
            Rect(
                f"Dock Tick {num}",
                pad + rail_w * s_norm - tw / 2.0,
                groove_y + groove_h / 2.0 - th / 2.0,
                tw,
                th,
                fill=T["eq_amber"] if is_act else T["text_primary"],
                opacity=0.95 if is_act else 0.72,
                radius=1.0,
            )
        )
    dock_kids.extend([
        Circle("Dock Thumb", pad + rail_w * DEMO_PROGRESS_NORM, groove_y + groove_h / 2.0, 6.5, fill=T["transport_thumb"], stroke=T["accent"], stroke_width=1.5, shadow=soft_shadow(0.26, 4.0, 1.0)),
        # Track status + time
        Text("Dock Track Status", pad, 56.0, f"{DEMO_TRACK_TITLE} — {DEMO_ARTIST} · {DEMO_ALBUM_TITLE}", font_size=12.0, color=T["text_primary"], font_weight="SemiBold", width=1100.0),
        Text("Dock Time Label", W - 126.0, 56.0, DEMO_TIME_LABEL, font_size=12.0, color=T["text_primary"], font_family="Consolas", align="right", width=110.0),
        # Standard transport controls (44px circular blue Pause orb)
        make_rect_button("Dock Shuffle", mid - 216.0, ctrl_cy - 14.0, 96.0, 28.0, "Shuffle: Off", T, font_size=11.0),
        make_transport_orb("Dock Prev", mid - 88.0, ctrl_cy, 30.0, "prev", T, shell=True),
        make_transport_orb("Dock Pause", mid - 38.0, ctrl_cy, 44.0, "pause", T, accent=True, shell=True),
        make_transport_orb("Dock Stop", mid + 12.0, ctrl_cy, 28.0, "stop", T, shell=True, square=True),
        make_transport_orb("Dock Next", mid + 56.0, ctrl_cy, 30.0, "next", T, shell=True),
        make_rect_button("Dock Loop", mid + 90.0, ctrl_cy - 14.0, 88.0, 28.0, "Loop: Off", T, font_size=11.0),
        # Volume control
        make_icon("volume", W - 214.0, ctrl_cy - 8.0, size=16.0, color=T["text_muted"]),
        Text("Dock Vol Label", W - 192.0, ctrl_cy - 6.0, "Volume", font_size=11.0, color=T["text_muted"], width=48.0),
        make_slider("Dock Volume", W - 140.0, ctrl_cy - 10.0, 124.0, 20.0, 0.78, T, fill_color=T["eq_amber"], thumb_size=12.0, groove_thickness=4.5),
    ])
    children.append(Group("Transport Dock", 0, DOCK_Y, dock_kids))

    # --- Footer Status Bar (24px) ---
    footer_msg = "Windows taskbar thumbnail media controls connected."
    if footer_extra:
        footer_msg = f"{footer_msg}  ·  {footer_extra}"
    children.append(
        Group(
            "Footer Status Bar",
            0,
            H - FOOTER_H,
            [
                Rect("Footer BG", 0, 0, W, FOOTER_H, fill=T["notice_bg"], stroke=T["panel_border"], stroke_width=1.0),
                Text("Footer Status", 14, 5.0, footer_msg, font_size=10.5, color=T["text_muted"], width=W - 28.0),
            ],
        )
    )

    return Artboard(
        slug=slug,
        name=name,
        width=W,
        height=H,
        fill=T["content_bg"],
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept O — Aero library (31o-concept-o-aero-library)
# ---------------------------------------------------------------------------

def _build_concept_o() -> Artboard:
    ab = _make_aero_shell("31o-concept-o-aero-library", "Concept O - Aero library", "O")
    pad = 14.0
    gap = 14.0
    rw = 320.0
    cw = WORK_W - pad * 2.0 - gap - rw  # 1038.0
    lx = WORK_X + pad                   # 214.0
    rx = lx + cw + gap                  # 1266.0
    top_y = WORK_Y + pad                # 62.0

    # --- Center workspace (1038 x 680) ---
    center: list[Any] = [
        Text("O Title", 0, 0, "Library", font_size=20.0, color=T["text_primary"], font_weight="SemiBold", width=260),
        Text("O Sub", 0, 26, "Your music collection — lossless, gapless and always local · Concept-only", font_size=11.0, color=T["text_muted"], width=480),
        _make_search_box("O Search", cw - 486.0, 8.0, 270.0, 30.0, "Search library... (Concept-only)"),
        make_input_box("O Sort", cw - 206.0, 8.0, 128.0, 30.0, "Sort: Album", theme=T, dropdown=True, font_size=11.0),
        _make_view_toggle("O View Toggle", cw - 68.0, 8.0, grid_active=True),
    ]

    # 6-card horizontal album row (make_panel_card)
    shelf = make_panel_card("O Album Shelf", 0, 54, cw, 232, T)
    o_albums = [
        ("Lossless Horizons", DEMO_ARTIST, "2026 · 6 tracks · 0:27", None, True),
        ("Night Drive", "Midnight Static", "2023 · 8 tracks", "night_drive", False),
        ("Northern Light", "Eira Solen", "2024 · 7 tracks", "northern_light", False),
        ("Glass Tides", "Aural Coast", "2022 · 9 tracks", "glass_tides", False),
        ("Analog Skies", "Vector Fields", "2023 · 5 tracks", "analog_skies", False),
        ("Silent Atlas", "Low Orbit", "2024 · 10 tracks", "silent_atlas", False),
    ]
    c_gap = 10.0
    card_w = (cw - 24.0 - c_gap * 5.0) / 6.0  # 160.67
    for i, (title, artist, meta, style, is_sel) in enumerate(o_albums):
        cx = 12.0 + i * (card_w + c_gap)
        c_kids: list[Any] = [
            Rect(
                f"O Card {i} BG",
                0,
                0,
                card_w,
                208,
                fill=T["nav_selected"] if is_sel else T["list_bg"],
                fill_alpha=0.58 if is_sel else 0.72,
                stroke=T["accent"] if is_sel else T["steel_border"],
                stroke_width=1.4 if is_sel else 0.85,
                radius=5.0,
            ),
        ]
        if style is None:
            c_kids.append(ImageRect(f"O Card {i} Art", 8, 8, card_w - 16, 134, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0, stroke=T["panel_border"], stroke_width=0.8))
            c_kids.append(
                Group(
                    f"O Card {i} Check",
                    card_w - 28,
                    182,
                    [
                        Rect("O Chk BG", 0, 0, 18, 18, fill=T["accent_button_face"], stroke=T["accent"], stroke_width=1.0, radius=3.0),
                        Path("O Chk Tick", 4, 4, "M 0 5 L 3.5 8.5 L 9.5 1.5", width=10, height=10, viewbox_w=10, viewbox_h=10, stroke=T["accent_button_fg"], stroke_width=1.8),
                    ],
                )
            )
        else:
            c_kids.append(_make_procedural_cover(f"O Card {i} Art", 8, 8, card_w - 16, 134, style, radius=4.0, tag_concept=True))
        c_kids.extend([
            Text(f"O Card {i} Title", 8, 149, title, font_size=12.0, color=T["text_title"] if is_sel else T["text_primary"], font_weight="SemiBold", width=card_w - 16),
            Text(f"O Card {i} Artist", 8, 167, artist, font_size=10.5, color=T["text_muted"], width=card_w - 16),
            Text(f"O Card {i} Meta", 8, 184, meta, font_size=9.5, color=T["text_muted"], width=card_w - (36 if is_sel else 16)),
        ])
        shelf.children.append(Group(f"O Album {i}", cx, 12, c_kids))
    center.append(shelf)

    # 7-column track table (make_panel_card)
    tbl_h = 382.0
    tbl = make_panel_card("O Track Table", 0, 298, cw, tbl_h, T)
    cols = [
        ("#", 48.0, 56.0, "left"),
        ("Title", 104.0, 310.0, "left"),
        ("Duration", 418.0, 96.0, "left"),
        ("Format", 518.0, 120.0, "left"),
        ("Bit depth", 642.0, 108.0, "left"),
        ("Sample rate", 754.0, 132.0, "left"),
        ("Source", 890.0, 120.0, "left"),
    ]
    tbl.children.append(Rect("O Tbl Hdr BG", 1, 1, cw - 2, 34, fill=T["table_header_bg"], radius=(4.0, 4.0, 0.0, 0.0)))
    for lbl, col_x, col_w, align in cols:
        tbl.children.append(Text(f"O Col {lbl}", col_x, 11, lbl, font_size=11.0, color=T["text_muted"], font_weight="SemiBold", align=align, width=col_w))

    row_h = 46.0
    for i, (num, title, dur, fmt, bits, rate, src, _sz) in enumerate(TRACK_ROWS):
        ry = 36.0 + i * row_h
        is_act = num == "03"
        row_fill = T["list_selected"] if is_act else (T["list_bg"] if i % 2 == 1 else T["panel_bg"])
        tbl.children.append(
            Rect(
                f"O Row {num} BG",
                6 if is_act else 1,
                ry + (2 if is_act else 0),
                cw - (12 if is_act else 2),
                row_h - (4 if is_act else 0),
                fill=row_fill,
                stroke=T["accent"] if is_act else None,
                stroke_width=1.0 if is_act else 0.0,
                radius=4.0 if is_act else 0.0,
            )
        )
        if not is_act:
            tbl.children.append(Line(f"O Row {num} Sep", 12, ry + row_h, cw - 12, ry + row_h, stroke=T["steel_border"], stroke_width=0.5, opacity=0.45))
        if is_act:
            tbl.children.append(_make_active_eq_glyph("O Row Act Glyph", 22, ry + 17, T["accent"]))
        fg = T["list_selected_fg"] if is_act else T["text_primary"]
        wt = "SemiBold" if is_act else "Regular"
        vals = (num, title, dur, fmt, bits, rate, src)
        for val, (lbl, col_x, col_w, align) in zip(vals, cols):
            tbl.children.append(
                Text(f"O R{num} {lbl}", col_x, ry + 16.5, val, font_size=11.5, color=fg, font_weight=wt, align=align, width=col_w)
            )

    # Table footer
    fy = tbl_h - 52.0
    tbl.children.extend([
        Line("O Tbl Footer Line", 1, fy, cw - 1, fy, stroke=T["panel_border"], stroke_width=0.8),
        Text("O Tbl Footer Meta", 18, fy + 18.0, "6 tracks · 0:27 total · 7ZLAF v6 · Gapless Album Container", font_size=11.0, color=T["text_muted"], width=520),
        make_rect_button("O Add Queue", cw - 274.0, fy + 10.0, 126.0, 30.0, "Add to queue", T, icon_name="plus", font_size=11.0),
        make_rect_button("O Show Folder", cw - 138.0, fy + 10.0, 126.0, 30.0, "Show in folder", T, icon_name="folder", font_size=11.0),
    ])
    center.append(tbl)

    # --- Right rail (320 x 680) ---
    np = make_panel_card("O Now Playing", 0, 0, rw, 222, T, title="Now playing")
    np.children.extend([
        Text("O NP Track", 12, 32, DEMO_TRACK_TITLE, font_size=13.5, color=T["text_title"], font_weight="SemiBold", width=rw - 24),
        ImageRect("O NP Cover", 12, 58, 104, 104, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0, stroke=T["panel_border"], stroke_width=0.9),
        Text("O NP Artist", 126, 62, DEMO_ARTIST, font_size=11.5, color=T["text_primary"], font_weight="SemiBold", width=rw - 138),
        Text("O NP Album", 126, 80, DEMO_ALBUM_TITLE, font_size=11.0, color=T["text_muted"], width=rw - 138),
        Text("O NP Codec", 126, 104, f"{DEMO_CODEC} · 16-bit / 44.1 kHz\nStereo · Gapless Album\nContainer", font_size=10.5, color=T["text_muted"], width=rw - 138, line_height=15.0),
        make_rect_button("O NP Add Queue", 12, 178, (rw - 32) / 2.0, 30, "Add to queue", T, icon_name="plus", font_size=11.0),
        make_rect_button("O NP Artwork", 12 + (rw - 32) / 2.0 + 8.0, 178, (rw - 32) / 2.0, 30, "Artwork & tags", T, icon_name="metadata", link_to=LINK_METADATA, font_size=11.0),
    ])

    right: list[Any] = [
        np,
        _make_output_card("O Output", 0, 234, rw, 86),
        _make_eq_card("O EQ", 0, 332, rw, 242, slider_h=136.0),
        _make_activity_card("O Activity", 0, 586, rw, 94),
    ]

    ab.children.append(Group("O Center Column", lx, top_y, center))
    ab.children.append(Group("O Right Rail", rx, top_y, right))
    return ab


# ---------------------------------------------------------------------------
# Concept P — Aero two-pane (31p-concept-p-aero-two-pane)
# ---------------------------------------------------------------------------

def _build_concept_p() -> Artboard:
    ab = _make_aero_shell(
        "31p-concept-p-aero-two-pane",
        "Concept P - Aero two-pane",
        "P",
        header_search_placeholder="Search library... (Concept-only)",
        footer_extra=f"Output: {DEMO_DEVICE} (WASAPI Shared)",
    )
    pad = 14.0
    gap = 16.0
    lx = WORK_X + pad        # 214.0
    top_y = WORK_Y + pad     # 62.0
    total_w = WORK_W - pad * 2.0  # 1372.0
    left_w = 376.0
    right_w = total_w - left_w - gap  # 980.0

    # --- Left pane: Albums list (7 cards + 5px scrollbar) ---
    left_kids: list[Any] = [
        Text("P Heading", 0, 0, "Library", font_size=19.0, color=T["text_primary"], font_weight="SemiBold", width=120),
        Text("P Albums Sub", 0, 26, "Albums · 7 items · Concept-only", font_size=10.5, color=T["text_muted"], width=230),
        make_input_box("P Sort", left_w - 118.0, 6.0, 118.0, 28.0, "Sort: Recent", theme=T, dropdown=True, font_size=10.5),
    ]
    p_albums = [
        ("Lossless Horizons", DEMO_ARTIST, "2026 · 7ZLAF v6", "6 tracks · 0:27", None, True),
        ("Midnight Circuit", DEMO_ARTIST, "2023 · FLAC · Concept-only", "10 tracks", "midnight_circuit", False),
        ("Solar Drift", DEMO_ARTIST, "2022 · FLAC · Concept-only", "8 tracks", "solar_drift", False),
        ("Northern Echoes", "Various Artists", "2023 · ALAC · Concept-only", "9 tracks", "northern_light", False),
        ("Neon Coastline", "Various Artists", "2021 · FLAC · Concept-only", "7 tracks", "neon_coastline", False),
        ("Analog Horizons", "Various Artists", "2024 · FLAC · Concept-only", "11 tracks", "analog_horizons", False),
        ("Deep Signal", "Various Artists", "2022 · FLAC · Concept-only", "6 tracks", "deep_signal", False),
    ]
    list_card = make_panel_card("P Albums Card", 0, 50, left_w, 630, T)
    row_h = 80.0
    for i, (title, artist, sub, count_lbl, style, is_sel) in enumerate(p_albums):
        ry = 10.0 + i * (row_h + 6.0)
        rk: list[Any] = [
            Rect(
                f"P Album {i} BG",
                0,
                0,
                left_w - 28.0,
                row_h,
                fill=T["nav_selected"] if is_sel else T["list_bg"],
                fill_alpha=0.72 if is_sel else 0.78,
                stroke=T["accent"] if is_sel else T["steel_border"],
                stroke_width=1.4 if is_sel else 0.8,
                radius=4.0,
            ),
        ]
        if style is None:
            rk.append(ImageRect(f"P Album {i} Art", 8, 8, 64, 64, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=3.5))
        else:
            rk.append(_make_procedural_cover(f"P Album {i} Art", 8, 8, 64, 64, style, radius=3.5, tag_concept=False))
        rk.extend([
            Text(f"P Album {i} Title", 82, 13, title, font_size=12.5, color=T["text_title"] if is_sel else T["text_primary"], font_weight="SemiBold", width=185),
            Text(f"P Album {i} Artist", 82, 33, artist, font_size=10.5, color=T["text_muted"], width=180),
            Text(f"P Album {i} Sub", 82, 51, sub, font_size=9.5, color=T["text_muted"], width=190),
            Text(f"P Album {i} Cnt", left_w - 118.0, 32, count_lbl, font_size=9.8, color=T["accent"] if is_sel else T["text_muted"], font_weight="SemiBold" if is_sel else "Regular", align="right", width=78),
        ])
        list_card.children.append(Group(f"P Album {i}", 10, ry, rk))

    # 5px scrollbar
    sb_x = left_w - 11.0
    list_card.children.extend([
        Rect("P Scroll Track", sb_x, 10, 5, 610, fill=T["scrollbar_track"], radius=2.5),
        Rect("P Scroll Thumb", sb_x, 10, 5, 380, fill=T["scrollbar_thumb"], radius=2.5),
    ])
    left_kids.append(list_card)

    # --- Right pane: Detail hero + clean 6-column table (# 01..06, NO doubled index!) ---
    right_kids: list[Any] = [
        ImageRect(
            "P Hero Cover",
            0,
            4,
            144,
            144,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            radius=5.0,
            stroke=T["panel_border"],
            stroke_width=1.0,
            shadow=soft_shadow(0.32, 10.0, 3.0),
        ),
        Text("P Hero Title", 166, 12, DEMO_ALBUM_TITLE, font_size=26.0, color=T["text_title"], font_weight="Bold", width=500),
        Text("P Hero Artist", 166, 48, DEMO_ARTIST, font_size=14.5, color=T["accent"], font_weight="SemiBold", width=440),
        Text("P Hero Meta", 166, 74, f"2026 · Lossless · 6 tracks · 0:27 · {DEMO_CODEC}", font_size=12.0, color=T["text_primary"], width=500),
        Text("P Hero Codec", 166, 97, f"{DEMO_CODEC} · {DEMO_FORMAT} · Gapless Album Container", font_size=11.0, color=T["text_muted"], width=520),
        make_rect_button("P Add Files", right_w - 282.0, 94.0, 142.0, 30.0, "Add audio files", T, icon_name="plus", font_size=11.0),
        make_rect_button("P Add Folder", right_w - 130.0, 94.0, 130.0, 30.0, "Add folder", T, icon_name="folder", font_size=11.0),
        Text("P Verified", right_w - 292.0, 133.0, "Album artwork: embedded · Metadata: verified", font_size=10.5, color=T["accent"], align="right", width=292.0),
    ]

    # Clean 6-column track table
    tbl_h = 514.0
    tbl = make_panel_card("P Track Table", 0, 166, right_w, tbl_h, T)
    cols = [
        ("#", 48.0, 62.0, "left"),
        ("Title", 118.0, 390.0, "left"),
        ("Duration", 518.0, 110.0, "left"),
        ("Format", 636.0, 118.0, "left"),
        ("Bit depth", 760.0, 100.0, "left"),
        ("Sample rate", 864.0, 100.0, "left"),
    ]
    tbl.children.append(Rect("P Tbl Hdr BG", 1, 1, right_w - 2, 36, fill=T["table_header_bg"], radius=(4.0, 4.0, 0.0, 0.0)))
    for lbl, col_x, col_w, align in cols:
        tbl.children.append(Text(f"P Col {lbl}", col_x, 12, lbl, font_size=11.0, color=T["text_muted"], font_weight="SemiBold", align=align, width=col_w))

    tr_h = 56.0
    for i, (num, title, dur, fmt, bits, rate, _src, _sz) in enumerate(TRACK_ROWS):
        ry = 38.0 + i * tr_h
        is_act = num == "03"
        row_fill = T["list_selected"] if is_act else (T["list_bg"] if i % 2 == 1 else T["panel_bg"])
        tbl.children.append(
            Rect(
                f"P Row {num} BG",
                6 if is_act else 1,
                ry + (3 if is_act else 0),
                right_w - (12 if is_act else 2),
                tr_h - (6 if is_act else 0),
                fill=row_fill,
                stroke=T["accent"] if is_act else None,
                stroke_width=1.0 if is_act else 0.0,
                radius=4.0 if is_act else 0.0,
            )
        )
        if not is_act:
            tbl.children.append(Line(f"P Row {num} Sep", 14, ry + tr_h, right_w - 14, ry + tr_h, stroke=T["steel_border"], stroke_width=0.5, opacity=0.45))
        if is_act:
            tbl.children.append(_make_active_eq_glyph("P Row Act Glyph", 20, ry + 22, T["accent"]))
            tbl.children.append(make_icon("volume", right_w - 38.0, ry + 20.0, size=15.0, color=T["accent"]))
        fg = T["list_selected_fg"] if is_act else T["text_primary"]
        wt = "SemiBold" if is_act else "Regular"
        for val, (lbl, col_x, col_w, align) in zip((num, title, dur, fmt, bits, rate), cols):
            c_fg = T["accent"] if (is_act and lbl == "Duration") else fg
            tbl.children.append(Text(f"P R{num} {lbl}", col_x, ry + 21.5, val, font_size=12.0, color=c_fg, font_weight=wt, align=align, width=col_w))

    fy = tbl_h - 46.0
    tbl.children.extend([
        Line("P Footer Sep", 1, fy, right_w - 1, fy, stroke=T["panel_border"], stroke_width=0.8),
        Text("P Footer Left", 18, fy + 16, f"6 tracks · 0:27 · {DEMO_TOTAL_SIZE} · Gapless Album Container", font_size=11.0, color=T["text_muted"], width=480),
        Text("P Footer Right", right_w - 360.0, fy + 16, "Track 3 / 6 selected · Concept-only library view", font_size=11.0, color=T["text_muted"], align="right", width=342),
    ])
    right_kids.append(tbl)

    ab.children.append(Group("P Left Pane", lx, top_y, left_kids))
    ab.children.append(Group("P Right Pane", lx + left_w + gap, top_y, right_kids))
    return ab


# ---------------------------------------------------------------------------
# Concept Q — Aero current + library (31q-concept-q-aero-current-plus-library)
# ---------------------------------------------------------------------------

def _build_concept_q() -> Artboard:
    ab = _make_aero_shell("31q-concept-q-aero-current-plus-library", "Concept Q - Aero current + library", "Q")
    pad = 14.0
    gap = 14.0
    rw = 320.0
    cw = WORK_W - pad * 2.0 - gap - rw  # 1038.0
    lx = WORK_X + pad                   # 214.0
    rx = lx + cw + gap                  # 1266.0
    top_y = WORK_Y + pad                # 62.0

    # --- Center column (1038 x 680) ---
    center: list[Any] = [
        Text("Q Title", 0, 0, "Library", font_size=19.0, color=T["text_primary"], font_weight="SemiBold", width=260),
        Text("Q Sub", 0, 24, "A place for your music collection · Concept-only cover strip", font_size=11.0, color=T["text_muted"], width=480),
    ]

    # Compact 6-album horizontal cover strip (h=142px with right chevron)
    strip = make_panel_card("Q Library Strip", 0, 48, cw, 142, T)
    q_albums = [
        ("Lossless Horizons", DEMO_ARTIST, None, True),
        ("Midnight Relay", "Northline", "midnight_vector", False),
        ("Glass Meridian", "Aria Vale", "glass_meridian", False),
        ("Northern Static", "Kestrel", "northern_static", False),
        ("Evening Cargo", "Lumen Field", "evening_cargo", False),
        ("Slow Orbit", "Iver & June", "slow_orbit", False),
    ]
    s_gap = 10.0
    chev_reserve = 28.0
    card_w = (cw - 24.0 - chev_reserve - s_gap * 5.0) / 6.0  # 156.0
    for i, (title, artist, style, is_sel) in enumerate(q_albums):
        cx = 12.0 + i * (card_w + s_gap)
        ck: list[Any] = [
            Rect(
                f"Q Strip {i} BG",
                0,
                0,
                card_w,
                122,
                fill=T["nav_selected"] if is_sel else T["list_bg"],
                fill_alpha=0.58 if is_sel else 0.72,
                stroke=T["accent"] if is_sel else T["steel_border"],
                stroke_width=1.4 if is_sel else 0.8,
                radius=4.5,
            ),
        ]
        if style is None:
            ck.append(ImageRect(f"Q Strip {i} Art", 6, 6, card_w - 12, 78, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=3.5))
        else:
            ck.append(_make_procedural_cover(f"Q Strip {i} Art", 6, 6, card_w - 12, 78, style, radius=3.5, tag_concept=True))
        ck.extend([
            Text(f"Q Strip {i} Title", 6, 89, title, font_size=10.8, color=T["text_title"] if is_sel else T["text_primary"], font_weight="SemiBold", align="center", width=card_w - 12),
            Text(f"Q Strip {i} Artist", 6, 104, artist, font_size=9.2, color=T["text_muted"], align="center", width=card_w - 12),
        ])
        strip.children.append(Group(f"Q Strip Card {i}", cx, 10, ck))
    # Right › chevron
    strip.children.append(
        Path(
            "Q Strip Chevron",
            cw - 24.0,
            61.0,
            "M 2 1 L 10 9 L 2 17",
            width=12.0,
            height=18.0,
            viewbox_w=12.0,
            viewbox_h=18.0,
            fill=None,
            stroke=T["text_muted"],
            stroke_width=2.0,
        )
    )
    center.append(strip)

    # Current center Track card (03 - Prism Contiguity, 1-over-2 buttons)
    np_card = make_panel_card("Q Track Card", 0, 200, cw, 152, T)
    btn_area_w = cw - 160.0
    half_bw = (btn_area_w - 8.0) / 2.0
    np_card.children.extend([
        ImageRect("Q Cover Well", 12, 12, 128, 128, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0, stroke=T["panel_border"], stroke_width=1.0),
        Text("Q Track Title", 152, 14, DEMO_TRACK_TITLE, font_size=15.0, color=T["accent"], font_weight="SemiBold", width=btn_area_w),
        Text("Q Track Detail", 152, 36, f"{DEMO_ARTIST} · {DEMO_ALBUM_TITLE} (Track 3 / 6)", font_size=12.0, color=T["text_muted"], width=btn_area_w),
        Text("Q Track Codec", 152, 55, f"{DEMO_CODEC} · {DEMO_FORMAT} · Gapless Album Container", font_size=11.0, color=T["text_primary"], width=btn_area_w),
        make_rect_button("Q Add Files", 152, 78, btn_area_w, 29, "Add audio files", T, icon_name="plus", font_size=11.5),
        make_rect_button("Q Add Folder", 152, 113, half_bw, 29, "Add folder", T, icon_name="folder", font_size=11.5),
        make_rect_button("Q Artwork Tags", 152 + half_bw + 8.0, 113, half_bw, 29, "Artwork & tags", T, icon_name="metadata", link_to=LINK_METADATA, font_size=11.5),
    ])
    center.append(np_card)

    # CD playback card (NO "Settings" word -> "Playback > CD playback options")
    cd_card = make_panel_card("Q CD Card", 0, 362, cw, 134, T, title="CD playback")
    cd_bw = (cw - 24.0 - 24.0) / 4.0
    cd_card.children.extend([
        ImageRect("Q CD Icon", 12, 38, 30, 30, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0, stroke=T["steel_border"], stroke_width=0.8),
        Text("Q CD Status", 52, 36, "Found 1 optical drive; monitoring H:.", font_size=12.0, color=T["text_primary"], width=520),
        _text_link("Q CD Playback Link", 52, 54, 280, "Playback > CD playback options", LINK_PLAYBACK_CD, font_size=11.0),
        make_input_box("Q CD Drive Combo", cw - 172.0, 42.0, 160.0, 28.0, "H:", theme=T, dropdown=True, link_to=LINK_COMBO_OPTICAL),
        make_rect_button("Q CD Refresh", 12, 92, cd_bw, 30, "Refresh", T, font_size=11.5),
        make_rect_button("Q CD Load", 12 + (cd_bw + 8), 92, cd_bw, 30, "Load CD", T, font_size=11.5),
        make_rect_button("Q CD Play", 12 + (cd_bw + 8) * 2, 92, cd_bw, 30, "Play CD", T, font_size=11.5),
        make_rect_button("Q CD Eject", 12 + (cd_bw + 8) * 3, 92, cd_bw, 30, "Eject", T, font_size=11.5),
    ])
    center.append(cd_card)

    # Visualizer card (14 cyan bars + dual green/blue RMS + "Simulated blur: 8 px")
    viz_card = make_panel_card("Q Visualizer Card", 0, 506, cw, 174, T, title="Visualizer")
    viz_card.children.extend([
        _text_link("Q Sim Blur Link", cw - 144.0, 11.0, 132.0, "Simulated blur: 8 px", LINK_BLUR_MATRIX, font_size=10.0, align="right"),
        make_spectrum_visualizer(
            "Q Spectrum",
            12,
            34,
            cw - 24.0,
            128.0,
            T,
            bands=_Q_SPECTRUM_BANDS,
            rms_l=0.68,
            rms_r=0.62,
            audible_label=f"Audible: {DEMO_TIME_LABEL}  ·  16-bit / 44.1 kHz  ·  WASAPI Shared",
        ),
    ])
    center.append(viz_card)

    # --- Right rail (320 x 680, unified "6 queued tracks") ---
    npq = make_panel_card("Q Now Playing Queue", 0, 0, rw, 222, T, title="Now playing")
    npq.children.extend([
        Text("Q NPQ Title", 12, 32, DEMO_TRACK_TITLE, font_size=12.8, color=T["text_title"], font_weight="SemiBold", width=rw - 24),
        Text("Q NPQ Detail", 12, 50, f"{DEMO_ARTIST} · {DEMO_ALBUM_TITLE}", font_size=11.2, color=T["text_muted"], width=rw - 24),
        Text("Q NPQ Sub", 12, 74, "Play queue", font_size=12.0, color=T["text_primary"], font_weight="SemiBold", width=rw - 24),
        Rect("Q NPQ Row1 BG", 8, 96, rw - 16, 22, fill=T["list_selected"], stroke=T["accent"], stroke_width=0.75, radius=3.0),
        Text("Q NPQ Row1", 14, 100, "▶ 03  [Album #03]  03 - Prism Contiguity", font_size=10.8, color=T["list_selected_fg"], font_weight="SemiBold", width=rw - 28),
        Text("Q NPQ Row2", 14, 124, "04  [Album #04]  04 - Nocturne for Gapless Streams", font_size=10.6, color=T["text_muted"], width=rw - 28),
        Text("Q NPQ Count", 12, 150, "6 queued tracks", font_size=11.2, color=T["text_muted"], width=rw - 24),
        make_rect_button("Q Clear Queue", 12, 178, (rw - 32) / 2.0, 30, "Clear queue", T, font_size=11.0),
        make_rect_button("Q Open Queue", 12 + (rw - 32) / 2.0 + 8.0, 178, (rw - 32) / 2.0, 30, "Open queue", T, link_to=LINK_QUEUE, font_size=11.0),
    ])

    right: list[Any] = [
        npq,
        _make_output_card("Q Output", 0, 234, rw, 86),
        _make_eq_card("Q EQ", 0, 332, rw, 242, slider_h=136.0),
        _make_activity_card("Q Activity", 0, 586, rw, 94),
    ]

    ab.children.append(Group("Q Center Column", lx, top_y, center))
    ab.children.append(Group("Q Right Rail", rx, top_y, right))
    return ab


# ---------------------------------------------------------------------------
# Concept R — Aero library strip (31r-concept-r-aero-library-strip)
# ---------------------------------------------------------------------------

def _build_concept_r() -> Artboard:
    ab = _make_aero_shell(
        "31r-concept-r-aero-library-strip",
        "Concept R - Aero library strip",
        "R",
        header_search_placeholder="Search title, artist or album... (Concept-only)",
        footer_extra=f"Output: {DEMO_DEVICE} (WASAPI Shared)",
    )
    pad = 14.0
    lx = WORK_X + pad               # 214.0
    top_y = WORK_Y + pad            # 62.0
    fw = WORK_W - pad * 2.0         # 1372.0 (full-span, NO right rail!)

    body: list[Any] = [
        Text("R Title", 0, 0, "Library", font_size=20.0, color=T["text_primary"], font_weight="SemiBold", width=200),
        Text("R Sub", 0, 26, "A place for your music collection · Concept-only strip & filter bar", font_size=11.0, color=T["text_muted"], width=480),
    ]

    # Filter pills row (Concept-only)
    pills = [("All", 64.0, True), ("Albums", 76.0, False), ("Artists", 72.0, False), ("Playlists", 78.0, False), ("Recently added", 118.0, False)]
    px = 0.0
    for lbl, pw, is_sel in pills:
        body.append(
            Group(
                f"R Pill {lbl}",
                px,
                48,
                [
                    Rect(
                        f"R Pill {lbl} BG",
                        0,
                        0,
                        pw,
                        28,
                        fill=T["accent_button_face"] if is_sel else T["button_face"],
                        stroke=T["accent"] if is_sel else T["refraction_border"],
                        stroke_width=1.0,
                        radius=4.0,
                    ),
                    Text(f"R Pill {lbl} Txt", 0, 7.5, lbl, font_size=11.2, color=T["accent_button_fg"] if is_sel else T["button_fg"], font_weight="SemiBold" if is_sel else "Regular", align="center", width=pw),
                ],
            )
        )
        px += pw + 8.0
    body.extend([
        Text("R Pill Tag", px + 4.0, 56.0, "Concept-only filters", font_size=10.0, color=T["text_muted"], width=140),
        make_input_box("R Sort", fw - 208.0, 47.0, 130.0, 30.0, "Sort: Album", theme=T, dropdown=True, font_size=11.0),
        _make_view_toggle("R View Toggle", fw - 68.0, 47.0, grid_active=True),
    ])

    # 8-album horizontal cover strip across full width
    strip = make_panel_card("R Album Strip", 0, 86, fw, 222, T)
    r_albums = [
        ("Lossless Horizons", DEMO_ARTIST, "6 tracks · 7ZLAF v6", None, True),
        ("Prism Drift", DEMO_ARTIST, "8 tracks · FLAC", "prism_drift", False),
        ("Northern Signal", DEMO_ARTIST, "5 tracks · 7ZLAF v6", "northern_signal", False),
        ("Amber Coastline", DEMO_ARTIST, "9 tracks · FLAC", "amber_coastline", False),
        ("Midnight Vector", DEMO_ARTIST, "6 tracks · 7ZLAF v6", "midnight_vector", False),
        ("Verdant Grid", DEMO_ARTIST, "7 tracks · FLAC", "verdant_grid", False),
        ("Neon Shoreline", DEMO_ARTIST, "6 tracks · 7ZLAF v6", "neon_shoreline", False),
        ("Glass Peaks", DEMO_ARTIST, "4 tracks · FLAC", "glass_peaks", False),
    ]
    a_gap = 10.0
    card_w = (fw - 24.0 - a_gap * 7.0) / 8.0  # 159.75
    for i, (title, artist, meta, style, is_sel) in enumerate(r_albums):
        cx = 12.0 + i * (card_w + a_gap)
        ck: list[Any] = [
            Rect(
                f"R Card {i} BG",
                0,
                0,
                card_w,
                198,
                fill=T["nav_selected"] if is_sel else T["list_bg"],
                fill_alpha=0.62 if is_sel else 0.72,
                stroke=T["accent"] if is_sel else T["steel_border"],
                stroke_width=1.5 if is_sel else 0.8,
                radius=5.0,
            ),
        ]
        if style is None:
            ck.append(ImageRect(f"R Card {i} Art", 7, 7, card_w - 14, 126, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0))
        else:
            ck.append(_make_procedural_cover(f"R Card {i} Art", 7, 7, card_w - 14, 126, style, radius=4.0, tag_concept=True))
        ck.extend([
            Text(f"R Card {i} Title", 8, 139, title, font_size=11.5, color=T["text_title"] if is_sel else T["text_primary"], font_weight="SemiBold", width=card_w - 16),
            Text(f"R Card {i} Artist", 8, 156, artist, font_size=9.8, color=T["text_muted"], width=card_w - 16),
            Text(f"R Card {i} Meta", 8, 171, meta, font_size=9.3, color=T["text_muted"], width=card_w - 16),
        ])
        if is_sel:
            ck.append(Text("R Card 0 Selected", 8, 184, "Selected", font_size=9.2, color=T["accent"], font_weight="Bold", width=card_w - 16))
        strip.children.append(Group(f"R Album {i}", cx, 12, ck))
    body.append(strip)

    # Full-width 7-column track table
    tbl = make_panel_card("R Track Table", 0, 318, fw, 298, T)
    tbl.children.extend([
        Rect("R Tbl Top BG", 1, 1, fw - 2, 48, fill=T["table_header_bg"], fill_alpha=0.55, radius=(4.0, 4.0, 0.0, 0.0)),
        ImageRect("R Tbl Thumb", 12, 9, 32, 32, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=3.0),
        Text("R Tbl Album", 54, 10, DEMO_ALBUM_TITLE, font_size=13.0, color=T["text_title"], font_weight="SemiBold", width=260),
        Text("R Tbl Detail", 54, 28, f"{DEMO_ARTIST} · {DEMO_ALBUM_TITLE} (Track 3 / 6)", font_size=10.5, color=T["text_muted"], width=420),
        Text("R Tbl Codec", fw - 410.0, 20, f"{DEMO_CODEC} · {DEMO_FORMAT} · Gapless Album Container", font_size=10.8, color=T["text_muted"], align="right", width=392.0),
    ])
    cols = [
        ("#", 48.0, 56.0, "left"),
        ("Title", 112.0, 540.0, "left"),
        ("Duration", 666.0, 120.0, "left"),
        ("Format", 796.0, 140.0, "left"),
        ("Sample rate", 946.0, 148.0, "left"),
        ("Bits", 1104.0, 118.0, "left"),
        ("Size", 1232.0, 116.0, "left"),
    ]
    tbl.children.append(Rect("R Tbl Hdr BG", 1, 49, fw - 2, 28, fill=T["table_header_bg"]))
    for lbl, col_x, col_w, align in cols:
        tbl.children.append(Text(f"R Col {lbl}", col_x, 56, lbl, font_size=10.8, color=T["text_muted"], font_weight="SemiBold", align=align, width=col_w))

    tr_h = 36.0
    for i, (num, title, dur, fmt, bits, rate, _src, sz) in enumerate(TRACK_ROWS):
        ry = 78.0 + i * tr_h
        is_act = num == "03"
        row_fill = T["list_selected"] if is_act else (T["list_bg"] if i % 2 == 1 else T["panel_bg"])
        tbl.children.append(
            Rect(
                f"R Row {num} BG",
                6 if is_act else 1,
                ry + (2 if is_act else 0),
                fw - (12 if is_act else 2),
                tr_h - (4 if is_act else 0),
                fill=row_fill,
                stroke=T["accent"] if is_act else None,
                stroke_width=1.0 if is_act else 0.0,
                radius=4.0 if is_act else 0.0,
            )
        )
        if not is_act:
            tbl.children.append(Line(f"R Row {num} Sep", 14, ry + tr_h, fw - 14, ry + tr_h, stroke=T["steel_border"], stroke_width=0.5, opacity=0.45))
        fg = T["list_selected_fg"] if is_act else T["text_primary"]
        wt = "SemiBold" if is_act else "Regular"
        num_txt = f"▶ {num}" if is_act else num
        title_txt = f"{num} - {title}"
        for val, (lbl, col_x, col_w, align) in zip((num_txt, title_txt, dur, fmt, rate, bits, sz), cols):
            tbl.children.append(Text(f"R R{num} {lbl}", col_x, ry + 11.5, val, font_size=11.5, color=fg, font_weight=wt, align=align, width=col_w))
    body.append(tbl)

    # Slim inline "Now playing" bar beneath table
    np_bar = make_panel_card("R Inline Now Playing", 0, 626, fw, 54, T)
    np_bar.children.extend([
        ImageRect("R NP Thumb", 12, 9, 36, 36, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=3.5),
        Text("R NP Heading", 58, 8, "Now playing", font_size=9.5, color=T["accent"], font_weight="SemiBold", width=160),
        Text("R NP Title", 58, 21, DEMO_TRACK_TITLE, font_size=12.5, color=T["text_title"], font_weight="SemiBold", width=260),
        Text("R NP Artist", 58, 37, f"{DEMO_ARTIST} · {DEMO_ALBUM_TITLE}", font_size=10.0, color=T["text_muted"], width=300),
        Text("R NP Codec", 388, 22, f"{DEMO_CODEC} · {DEMO_FORMAT}", font_size=10.8, color=T["text_muted"], width=280),
        _make_heart_icon("R Heart Icon", fw - 442.0, 19.0, size=16.0, color=T["accent"]),
        make_badge("R Heart Tag", fw - 420.0, 19.0, 62.0, 16.0, "Concept", T["notice_bg"], T["steel_border"], T["text_muted"], font_size=8.5, bold=False),
        make_icon("play_queue", fw - 348.0, 19.0, size=16.0, color=T["text_muted"]),
        Circle("R Audible Dot", fw - 318.0, 27.0, 3.0, fill=T["accent"]),
        Text("R Audible Status", fw - 308.0, 20.5, f"Audible: {DEMO_TIME_LABEL} · WASAPI Shared", font_size=10.8, color=T["text_primary"], font_family="Consolas", width=294.0),
    ])
    body.append(np_bar)

    ab.children.append(Group("R Full Workspace", lx, top_y, body))
    return ab


# ---------------------------------------------------------------------------
# Public export entry point
# ---------------------------------------------------------------------------

def build_desktop_aero_concept_artboards() -> list[Artboard]:
    """Build and return the 4 Aero concept artboards (31o..31r)."""
    return [
        _build_concept_o(),
        _build_concept_p(),
        _build_concept_q(),
        _build_concept_r(),
    ]
