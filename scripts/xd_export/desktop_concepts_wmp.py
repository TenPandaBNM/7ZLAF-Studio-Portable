"""Concept E-H WMP11 & Aero Glass UI layout artboards for 7ZLAF Studio XD export.

Exported by `build_desktop_wmp_concept_artboards()` (4 artboards, 1600x900,
category "06 - UI Layout Concepts"):
  - 31e-concept-e-wmp11-gloss       ("Concept E - WMP11 gloss")
  - 31f-concept-f-wmp11-library     ("Concept F - WMP11 library")
  - 31g-concept-g-wmp-visualization ("Concept G - WMP visualization")
  - 31h-concept-h-aero-glass        ("Concept H - Aero glass")

Every visual element is constructed natively from Adobe XD scenegraph primitives
(Rect, ImageRect, Circle, Line, Path, Text, Group) using the real project logo
and Lossless Horizons cover art assets. Reference mockup screenshots are never
embedded.
"""

from __future__ import annotations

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
from .theme_tokens import chrome_rim_gradient, soft_shadow

# ---------------------------------------------------------------------------
# Unified sample metadata ("Lossless Horizons" — matches b5 player)
# ---------------------------------------------------------------------------

CATEGORY_CONCEPTS = "06 - UI Layout Concepts"
ESCAPE_TARGET = "01-music-player-dark"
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

# Real prototype link targets (shared across Concepts A-H)
SLUGS: dict[str, str] = {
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
LINK_SETTINGS_CD = "09-settings-playback"
LINK_MINI_PLAYER = "16a-mini-player-active"
LINK_FULLSCREEN = "17-fullscreen-player"
LINK_MIN_WINDOW = "01c-music-player-min-860x620"

TOP_TABS: list[tuple[str, str | None]] = [
    ("Player", None),
    ("Queue", LINK_QUEUE),
    ("CD ripper", LINK_CD_RIPPER),
    ("Single track", LINK_SINGLE_TRACK),
    ("Batch converter", LINK_BATCH_CONVERTER),
    ("Metadata", LINK_METADATA),
]

SIDEBAR_ITEMS: list[tuple[str, str, str | None]] = [
    ("Music player", "music_player", None),
    ("Play queue", "play_queue", LINK_QUEUE),
    ("CD ripper", "cd_ripper", LINK_CD_RIPPER),
    ("Single track", "single_track", LINK_SINGLE_TRACK),
    ("Batch converter", "batch_converter", LINK_BATCH_CONVERTER),
    ("Metadata", "metadata", LINK_METADATA),
]

# 14 glossy WMP spectrum bars (matches the reference contour)
SPECTRUM_HEIGHTS = (
    0.42, 0.56, 0.72, 0.78, 0.62, 0.44, 0.54,
    0.66, 0.52, 0.60, 0.46, 0.34, 0.25, 0.18,
)

# WMP11 / Aero Glass palette tokens
_WMP_WHITE = "#f2f9ff"
_WMP_TEXT = "#dff0fc"
_WMP_MUTED = "#9dc2de"
_WMP_DIM = "#759cb8"
_WMP_CYAN = "#74d2ff"
_WMP_AQUA = "#40c4ff"
_WMP_BLUE = "#1d86d8"
_WMP_DEEP = "#071829"
_WMP_AMBER = "#f0b44e"
_WMP_AMBER_HI = "#ffd788"
_WMP_GREEN = "#4ad98b"
_WMP_GREEN_HI = "#8ff2bc"
_WMP_BORDER = "#5a99c4"
_WMP_STEEL = "#4b718c"


# ---------------------------------------------------------------------------
# Concept switcher (190x24 capsule housing b5 | A..H, zero self-links)
# ---------------------------------------------------------------------------

def _make_switcher_ah(name: str, x: float, y: float, active_key: str) -> Group:
    """Compact 190x24 two-row glossy switcher: b5 A..J / K..R,U,V,Btn."""
    w, h = 190.0, 24.0
    children: list[Any] = [
        Rect(
            f"{name} Shell",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#1c3c57", 0.92),
                    GradientStop(0.5, "#0d2236", 0.94),
                    GradientStop(1.0, "#102d45", 0.94),
                ],
            ),
            stroke="#5a9bc4",
            stroke_width=0.9,
            radius=6.0,
            shadow=DropShadow(0.0, 1.0, 4.0, "#000000", 0.40),
        ),
        Line(
            f"{name} Top Sheen",
            6.0,
            1.0,
            w - 6.0,
            1.0,
            stroke="#bfe8ff",
            stroke_width=0.6,
            opacity=0.45,
        ),
    ]

    def _add_row(row_keys: tuple[str, ...], ry: float, start_x: float) -> None:
        cur_x = start_x
        rh = 9.8
        for idx, key in enumerate(row_keys):
            is_b5 = key == "b5"
            is_btn = key == "Btn"
            if is_b5:
                seg_w, gap = 18.4, 1.0
            elif is_btn:
                seg_w, gap = 20.6, 0.0
            else:
                seg_w, gap = 15.6, 0.8
            is_active = key == active_key
            seg_target = None if is_active else SLUGS[key]
            seg_children: list[Any] = []
            if is_active:
                seg_children.append(
                    Rect(
                        f"{name} {key} Active BG",
                        0,
                        0,
                        seg_w,
                        rh,
                        fill=LinearGradient(
                            180.0,
                            [
                                GradientStop(0.0, "#75d4ff"),
                                GradientStop(0.49, "#2695e0"),
                                GradientStop(0.50, "#0c6ab8"),
                                GradientStop(1.0, "#1c89d9"),
                            ],
                        ),
                        stroke="#b5e7ff",
                        stroke_width=0.6,
                        radius=3.5,
                        shadow=DropShadow(0.0, 0.0, 4.0, "#3db8ff", 0.55),
                    )
                )
                fg = "#ffffff"
                wt = "Bold"
            else:
                seg_children.append(
                    Rect(
                        f"{name} {key} Hit",
                        0,
                        0,
                        seg_w,
                        rh,
                        fill="#ffffff",
                        fill_alpha=0.05,
                        radius=3.5,
                    )
                )
                fg = "#b6d8f0"
                wt = "SemiBold" if (is_b5 or is_btn) else "Regular"
            seg_children.append(
                Text(
                    f"{name} {key} Label",
                    0.0,
                    0.6,
                    key,
                    font_size=7.1,
                    color=fg,
                    font_weight=wt,
                    align="center",
                    width=seg_w,
                )
            )
            children.append(Group(f"{name} Seg {key}", cur_x, ry, seg_children, link_to=seg_target))
            cur_x += seg_w + (gap if idx < len(row_keys) - 1 else 0.0)

    _add_row(("b5", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J"), 1.5, 2.8)
    _add_row(("K", "L", "M", "N", "O", "P", "Q", "R", "U", "V", "Btn"), 12.6, 2.8)
    return Group(name, x, y, children)


# ---------------------------------------------------------------------------
# Authentic Windows Vista / Win7 caption buttons (Minimize / Maximize / Close)
# ---------------------------------------------------------------------------

def _make_vista_caption_buttons(name: str, x: float, y: float, *, glass: bool = False) -> Group:
    """Joined top-right Windows Vista/7 caption button cluster."""
    w_min, w_max, w_cls, h = 28.0, 28.0, 44.0, 20.0
    total_w = w_min + w_max + w_cls
    bg_alpha = 0.42 if glass else 0.72
    children: list[Any] = [
        Rect(
            f"{name} Frame",
            0,
            0,
            total_w,
            h,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#7ea0b8", bg_alpha),
                    GradientStop(0.49, "#486a85", bg_alpha),
                    GradientStop(0.50, "#1c364c", bg_alpha),
                    GradientStop(1.0, "#2f5370", bg_alpha),
                ],
            ),
            stroke="#c4e4f7",
            stroke_width=0.8,
            radius=(0.0, 0.0, 5.0, 5.0),
            shadow=DropShadow(0.0, 1.0, 4.0, "#000000", 0.35),
        ),
        # Glossy red Close button
        Rect(
            f"{name} Close Face",
            w_min + w_max,
            0.5,
            w_cls - 0.5,
            h - 1.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#f27d72"),
                    GradientStop(0.46, "#d44539"),
                    GradientStop(0.50, "#9d1c12"),
                    GradientStop(1.0, "#d13f33"),
                ],
            ),
            stroke="#ffb8b0",
            stroke_width=0.6,
            radius=(0.0, 0.0, 5.0, 0.0),
            shadow=DropShadow(0.0, 0.0, 8.0, "#e84a3c", 0.45),
        ),
        # White specular band across upper half of cluster
        Rect(
            f"{name} Gloss",
            1.0,
            1.0,
            total_w - 2.0,
            h * 0.45,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#ffffff", 0.42),
                    GradientStop(1.0, "#ffffff", 0.08),
                ],
            ),
            radius=(0.0, 0.0, 0.0, 0.0),
        ),
        # Inner steel dividers
        Line(f"{name} Div 1", w_min, 1.0, w_min, h - 1.0, stroke="#9ec2da", stroke_width=0.7, opacity=0.7),
        Line(f"{name} Div 2", w_min + w_max, 1.0, w_min + w_max, h - 1.0, stroke="#c89ea0", stroke_width=0.7, opacity=0.8),
        # Minimize glyph
        Rect(f"{name} Min Glyph", 9.0, 12.5, 10.0, 2.2, fill="#f2f9ff", stroke="#122738", stroke_width=0.4, radius=0.5),
        # Maximize glyph
        Rect(f"{name} Max Glyph", w_min + 8.5, 5.5, 10.5, 8.5, fill=None, stroke="#f2f9ff", stroke_width=1.5, radius=0.8),
        Line(f"{name} Max Top", w_min + 8.5, 6.2, w_min + 19.0, 6.2, stroke="#f2f9ff", stroke_width=2.0),
        # Close X glyph
        Line(f"{name} X1", w_min + w_max + 17.5, 6.0, w_min + w_max + 26.5, 14.0, stroke="#ffffff", stroke_width=1.8),
        Line(f"{name} X2", w_min + w_max + 26.5, 6.0, w_min + w_max + 17.5, 14.0, stroke="#ffffff", stroke_width=1.8),
    ]
    return Group(name, x, y, children)


# ---------------------------------------------------------------------------
# Glossy WMP11 chrome helpers (panels, buttons, orbs, flares)
# ---------------------------------------------------------------------------

def _make_concept_badge(name: str, x: float, y: float, text: str, *, width: float = 248.0) -> Group:
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} BG",
                0,
                0,
                width,
                20.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#1c4a6e", 0.72),
                        GradientStop(1.0, "#0b2438", 0.78),
                    ],
                ),
                stroke="#64b8ec",
                stroke_width=0.8,
                radius=10.0,
            ),
            Text(
                f"{name} Text",
                8.0,
                3.6,
                text,
                font_size=8.6,
                color="#b8e4ff",
                font_weight="SemiBold",
                align="center",
                width=width - 16.0,
            ),
        ],
    )


def _make_light_flare(name: str, x: float, y: float, w: float, *, color: str = "#7be0ff", height: float = 2.0) -> Group:
    """Horizontal cyan specular light flare streak for WMP11 split chrome."""
    return Group(
        name,
        x,
        y,
        [
            Line(
                f"{name} Base",
                0,
                height / 2.0,
                w,
                height / 2.0,
                stroke=color,
                stroke_width=height * 2.4,
                opacity=0.22,
            ),
            Rect(
                f"{name} Beam",
                0,
                0,
                w,
                height,
                fill=LinearGradient(
                    90.0,
                    [
                        GradientStop(0.0, color, 0.0),
                        GradientStop(0.22, color, 0.55),
                        GradientStop(0.50, "#e6faff", 0.95),
                        GradientStop(0.78, color, 0.55),
                        GradientStop(1.0, color, 0.0),
                    ],
                ),
                radius=height / 2.0,
            ),
        ],
    )


def _make_gloss_panel(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    radius: float = 8.0,
    fill_top: str = "#1a3c58",
    fill_bot: str = "#0b1c2e",
    fill_alpha: float = 0.86,
    border: str = "#4f8db8",
    sheen_mode: str = "horizontal",   # "horizontal" | "diagonal" | "subtle"
    sheen_alpha: float = 0.22,
    blur: Blur | None = None,
    glow: bool = False,
) -> Group:
    children: list[Any] = [
        Rect(
            f"{name} Body",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, fill_top, fill_alpha),
                    GradientStop(0.52, "#112840", fill_alpha),
                    GradientStop(1.0, fill_bot, fill_alpha),
                ],
            ),
            stroke=border,
            stroke_width=1.0,
            radius=radius,
            blur=blur,
            shadow=(
                DropShadow(0.0, 0.0, 14.0, "#2da9eb", 0.30)
                if glow
                else soft_shadow(0.42, 12.0, 3.0)
            ),
        )
    ]
    if sheen_mode == "horizontal":
        children.append(
            Rect(
                f"{name} Top Sheen",
                1.0,
                1.0,
                w - 2.0,
                min(h * 0.44, 72.0),
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#d8f2ff", sheen_alpha),
                        GradientStop(0.70, "#8ed7ff", sheen_alpha * 0.30),
                        GradientStop(1.0, "#8ed7ff", 0.0),
                    ],
                ),
                radius=(max(0.0, radius - 1.0), max(0.0, radius - 1.0), 0.0, 0.0),
            )
        )
    elif sheen_mode == "diagonal":
        children.append(
            Rect(
                f"{name} Diag Sheen",
                1.0,
                1.0,
                w - 2.0,
                min(h * 0.62, 110.0),
                fill=LinearGradient(
                    138.0,
                    [
                        GradientStop(0.0, "#e6f6ff", sheen_alpha),
                        GradientStop(0.42, "#a8dcf8", sheen_alpha * 0.36),
                        GradientStop(0.48, "#a8dcf8", 0.0),
                        GradientStop(1.0, "#a8dcf8", 0.0),
                    ],
                ),
                radius=(max(0.0, radius - 1.0), max(0.0, radius - 1.0), 0.0, 0.0),
            )
        )
    else:
        children.append(
            Rect(
                f"{name} Subtle Sheen",
                1.0,
                1.0,
                w - 2.0,
                min(h * 0.28, 42.0),
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#c8e9ff", sheen_alpha * 0.6),
                        GradientStop(1.0, "#c8e9ff", 0.0),
                    ],
                ),
                radius=(max(0.0, radius - 1.0), max(0.0, radius - 1.0), 0.0, 0.0),
            )
        )
    # Crisp inner top glass highlight edge
    children.append(
        Line(
            f"{name} Rim Hi",
            radius + 1.0,
            1.2,
            w - radius - 1.0,
            1.2,
            stroke="#c8ecff",
            stroke_width=0.9,
            opacity=0.52 if sheen_mode != "subtle" else 0.34,
        )
    )
    return Group(name, x, y, children)


def _make_gloss_button(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    label: str,
    *,
    icon_name: str | None = None,
    variant: str = "sapphire",   # "sapphire" | "active_tab" | "satin" | "glass_pill" | "silver_combo" | "dark_combo"
    radius: float = 6.0,
    font_size: float = 11.2,
    bold: bool = False,
    link_to: str | None = None,
    glow: bool = False,
) -> Group:
    if variant == "active_tab":
        bg: Any = LinearGradient(
            180.0,
            [
                GradientStop(0.0, "#8ad8ff"),
                GradientStop(0.47, "#2f9ae4"),
                GradientStop(0.50, "#0b68b8"),
                GradientStop(1.0, "#1c8ae0"),
            ],
        )
        border = "#b7e8ff"
        fg = "#ffffff"
        sheen = 0.42
    elif variant == "silver_combo":
        bg = LinearGradient(
            180.0,
            [
                GradientStop(0.0, "#f2f8fc"),
                GradientStop(0.46, "#d4e5f2"),
                GradientStop(0.50, "#a8c4d9"),
                GradientStop(1.0, "#c8dceb"),
            ],
        )
        border = "#8eb0c9"
        fg = "#0f2436"
        sheen = 0.55
    elif variant == "dark_combo":
        bg = LinearGradient(
            180.0,
            [
                GradientStop(0.0, "#1e4566"),
                GradientStop(0.46, "#0d2a42"),
                GradientStop(0.50, "#06192a"),
                GradientStop(1.0, "#10324f"),
            ],
        )
        border = "#5998c2"
        fg = "#e8f5ff"
        sheen = 0.25
    elif variant == "satin":
        bg = LinearGradient(
            180.0,
            [
                GradientStop(0.0, "#355875"),
                GradientStop(0.48, "#223f57"),
                GradientStop(0.50, "#152b3f"),
                GradientStop(1.0, "#1d3850"),
            ],
        )
        border = "#5c84a2"
        fg = "#eaf4fc"
        sheen = 0.20
    elif variant == "glass_pill":
        bg = LinearGradient(
            180.0,
            [
                GradientStop(0.0, "#3f7ca8", 0.62),
                GradientStop(0.48, "#1c4b70", 0.58),
                GradientStop(0.50, "#0d2b45", 0.68),
                GradientStop(1.0, "#1c547d", 0.66),
            ],
        )
        border = "#9edaff"
        fg = "#f0f9ff"
        sheen = 0.34
    else:  # sapphire WMP11 capsule
        bg = LinearGradient(
            180.0,
            [
                GradientStop(0.0, "#417ba8"),
                GradientStop(0.47, "#204e75"),
                GradientStop(0.50, "#0c2b47"),
                GradientStop(1.0, "#18466b"),
            ],
        )
        border = "#70b4e0"
        fg = "#f0f9ff"
        sheen = 0.30

    children: list[Any] = [
        Rect(
            f"{name} Face",
            0,
            0,
            w,
            h,
            fill=bg,
            stroke=border,
            stroke_width=1.0,
            radius=radius,
            shadow=(
                DropShadow(0.0, 0.0, 12.0, "#38b6ff", 0.55)
                if (glow or variant == "active_tab")
                else DropShadow(0.0, 2.0, 5.0, "#000000", 0.30)
            ),
        ),
        Rect(
            f"{name} Gloss",
            1.2,
            1.0,
            w - 2.4,
            max(4.0, h * 0.44),
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#ffffff", sheen),
                    GradientStop(1.0, "#d8f2ff", sheen * 0.14),
                ],
            ),
            radius=(max(0.0, radius - 1.0), max(0.0, radius - 1.0), 0.0, 0.0),
        ),
        Line(
            f"{name} Rim",
            radius + 1.0,
            1.2,
            w - radius - 1.0,
            1.2,
            stroke="#e8f8ff",
            stroke_width=0.75,
            opacity=0.58 if variant != "satin" else 0.38,
        ),
    ]

    if variant in ("dark_combo", "silver_combo"):
        # Left text + right dropdown chevron compartment
        children.append(
            Text(
                f"{name} Text",
                11.0,
                (h - font_size) / 2.0 - 0.5,
                label,
                font_size=font_size,
                color=fg,
                font_weight="SemiBold" if variant == "silver_combo" else "Regular",
                width=w - 38.0,
            )
        )
        btn_x = w - 26.0
        children.append(
            Line(
                f"{name} Arrow Div",
                btn_x,
                3.0,
                btn_x,
                h - 3.0,
                stroke="#6b8ea8" if variant == "silver_combo" else "#4e8cb5",
                stroke_width=0.8,
            )
        )
        chev_col = "#17344a" if variant == "silver_combo" else "#c8ebff"
        cx = btn_x + 13.0
        cy = h / 2.0
        if variant == "silver_combo":
            # Solid downward triangle like Vista/WMP11 combobox
            children.append(
                Path(
                    f"{name} Tri",
                    cx - 4.0,
                    cy - 2.0,
                    "M 0 0 L 8 0 L 4 5 Z",
                    width=8.0,
                    height=5.0,
                    viewbox_w=8.0,
                    viewbox_h=5.0,
                    fill=chev_col,
                )
            )
        else:
            children.append(
                Path(
                    f"{name} Chev",
                    cx - 4.5,
                    cy - 2.2,
                    "M 0 0 L 4.5 4.5 L 9 0",
                    width=9.0,
                    height=4.5,
                    viewbox_w=9.0,
                    viewbox_h=4.5,
                    stroke=chev_col,
                    stroke_width=1.6,
                )
            )
        return Group(name, x, y, children, link_to=link_to)

    if icon_name:
        isz = 13.5
        est_w = min(w - isz - 22.0, len(label) * font_size * 0.52)
        total_w = isz + 6.0 + est_w
        ix = max(8.0, (w - total_w) / 2.0)
        iy = (h - isz) / 2.0
        children.append(make_icon(icon_name, ix, iy, size=isz, color=fg))
        children.append(
            Text(
                f"{name} Label",
                ix + isz + 6.0,
                (h - font_size) / 2.0 - 0.6,
                label,
                font_size=font_size,
                color=fg,
                font_weight="SemiBold" if (bold or variant == "active_tab") else "Regular",
                align="left",
                width=max(20.0, w - (ix + isz + 10.0)),
            )
        )
    else:
        children.append(
            Text(
                f"{name} Label",
                4.0,
                (h - font_size) / 2.0 - 0.6,
                label,
                font_size=font_size,
                color=fg,
                font_weight="SemiBold" if (bold or variant == "active_tab") else "Regular",
                align="center",
                width=max(20.0, w - 8.0),
            )
        )
    return Group(name, x, y, children, link_to=link_to)


def _make_wmp_orb(
    name: str,
    cx: float,
    cy: float,
    r: float,
    icon_name: str,
    *,
    primary: bool = True,
    glow: bool = True,
    icon_size: float | None = None,
) -> Group:
    """Multi-ring glowing cobalt/cyan WMP11 jewel transport orb."""
    children: list[Any] = []
    if glow and primary:
        children.extend(
            [
                Circle(
                    f"{name} Outer Glow",
                    0,
                    0,
                    r + 12.0,
                    fill=RadialGradient(
                        [
                            GradientStop(0.0, "#4ecbff", 0.52),
                            GradientStop(0.62, "#1992e6", 0.24),
                            GradientStop(1.0, "#0b52a0", 0.0),
                        ]
                    ),
                    blur=Blur(amount=10.0, background=False),
                ),
                Circle(
                    f"{name} Halo Ring",
                    0,
                    0,
                    r + 3.5,
                    fill=None,
                    stroke="#8be2ff",
                    stroke_width=1.4,
                    opacity=0.65,
                ),
            ]
        )
    # Metallic chrome outer bezel
    children.append(
        Circle(
            f"{name} Chrome Bezel",
            0,
            0,
            r,
            fill=chrome_rim_gradient(),
            stroke="#0e2a45",
            stroke_width=1.0,
            shadow=DropShadow(0.0, 3.0, 10.0, "#000000", 0.55),
        )
    )
    # Dark inner ring groove
    children.append(Circle(f"{name} Groove", 0, 0, r - 2.6, fill="#081e36"))
    # Jewel radial face
    if primary:
        face_fill = RadialGradient(
            [
                GradientStop(0.0, "#70d8ff"),
                GradientStop(0.32, "#2296e8"),
                GradientStop(0.72, "#0c5ba8"),
                GradientStop(1.0, "#063263"),
            ],
            cx=0.5,
            cy=0.68,
            r=0.72,
        )
    else:
        face_fill = RadialGradient(
            [
                GradientStop(0.0, "#4f84ad"),
                GradientStop(0.45, "#1e4466"),
                GradientStop(1.0, "#0a1e33"),
            ],
            cx=0.5,
            cy=0.65,
            r=0.70,
        )
    children.append(
        Circle(
            f"{name} Jewel Face",
            0,
            0,
            r - 4.0,
            fill=face_fill,
            stroke="#8edaff" if primary else "#6ca2c7",
            stroke_width=1.0,
        )
    )
    # Luminous bottom caustic arc (signature WMP11 glow)
    if primary:
        children.append(
            Circle(
                f"{name} Caustic",
                0,
                r * 0.24,
                r * 0.56,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#a8eeff", 0.55),
                        GradientStop(1.0, "#1d8ee6", 0.0),
                    ]
                ),
            )
        )
    # Top crescent specular glass reflection
    spec_w = (r - 6.0) * 1.38
    spec_h = (r - 6.0) * 0.72
    children.append(
        Rect(
            f"{name} Specular",
            -spec_w / 2.0,
            -(r - 5.2),
            spec_w,
            spec_h,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#ffffff", 0.62 if primary else 0.44),
                    GradientStop(1.0, "#c8eeff", 0.05),
                ],
            ),
            radius=spec_h / 2.0,
        )
    )
    isz = icon_size if icon_size is not None else max(12.0, r * 0.78)
    children.append(make_icon(icon_name, -isz / 2.0, -isz / 2.0, size=isz, color="#f7fcff"))
    return Group(name, cx, cy, children)


def _make_wmp_seekbar(
    name: str,
    x: float,
    y: float,
    w: float,
    *,
    progress: float = DEMO_PROGRESS,
    amber_to_cyan: bool = False,
    glowing_thumb: bool = True,
) -> Group:
    track_h = 6.0
    fill_w = max(14.0, w * progress)
    if amber_to_cyan:
        fill_grad = LinearGradient(
            90.0,
            [
                GradientStop(0.0, "#e8983c"),
                GradientStop(0.42, "#e8d66e"),
                GradientStop(1.0, "#3ec8f2"),
            ],
        )
    else:
        fill_grad = LinearGradient(
            90.0,
            [
                GradientStop(0.0, "#0c62a8"),
                GradientStop(0.60, "#2aa8ed"),
                GradientStop(1.0, "#9be8ff"),
            ],
        )
    children: list[Any] = [
        Rect(
            f"{name} Groove",
            0,
            6.0,
            w,
            track_h,
            fill="#07131f",
            stroke="#3d6a87",
            stroke_width=0.9,
            radius=track_h / 2.0,
        ),
        Rect(
            f"{name} Fill",
            1.0,
            6.8,
            fill_w,
            track_h - 1.6,
            fill=fill_grad,
            radius=(track_h - 1.6) / 2.0,
        ),
    ]
    if glowing_thumb:
        children.append(
            Circle(
                f"{name} Thumb Halo",
                fill_w,
                9.0,
                16.0,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#c8f6ff", 0.72),
                        GradientStop(0.45, "#42c0ff", 0.36),
                        GradientStop(1.0, "#1078c8", 0.0),
                    ]
                ),
                blur=Blur(amount=5.0, background=False),
            )
        )
    children.extend(
        [
            Circle(
                f"{name} Thumb Outer",
                fill_w,
                9.0,
                7.2,
                fill=chrome_rim_gradient(),
                stroke="#0f3c63",
                stroke_width=0.8,
                shadow=DropShadow(0.0, 1.0, 4.0, "#000000", 0.45),
            ),
            Circle(
                f"{name} Thumb Core",
                fill_w,
                9.0,
                4.2,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#ffffff"),
                        GradientStop(0.65, "#d8f4ff"),
                        GradientStop(1.0, "#6cc4f2"),
                    ]
                ),
            ),
        ]
    )
    return Group(name, x, y, children)


def _make_volume_slider(name: str, x: float, y: float, w: float, level: float = 0.76) -> Group:
    """Volume speaker glyph + label + gold-amber WMP11 volume slider."""
    track_x = 84.0
    track_w = max(60.0, w - track_x)
    fill_w = track_w * level
    return Group(
        name,
        x,
        y,
        [
            make_icon("volume", 0, 2.0, size=14.0, color="#c8e6fb"),
            Text(
                f"{name} Label",
                20.0,
                1.5,
                "Volume",
                font_size=11.0,
                color=_WMP_TEXT,
                width=58.0,
            ),
            Rect(
                f"{name} Groove",
                track_x,
                6.5,
                track_w,
                5.0,
                fill="#07131f",
                stroke="#3d6a87",
                stroke_width=0.8,
                radius=2.5,
            ),
            Rect(
                f"{name} Fill",
                track_x + 0.8,
                7.2,
                fill_w,
                3.6,
                fill=LinearGradient(
                    90.0,
                    [
                        GradientStop(0.0, "#b87420"),
                        GradientStop(0.65, _WMP_AMBER),
                        GradientStop(1.0, _WMP_AMBER_HI),
                    ],
                ),
                radius=1.8,
            ),
            Circle(
                f"{name} Thumb",
                track_x + fill_w,
                9.0,
                6.2,
                fill=chrome_rim_gradient(),
                stroke="#6b4b18",
                stroke_width=0.7,
                shadow=DropShadow(0.0, 1.0, 3.0, "#000000", 0.45),
            ),
            Circle(
                f"{name} Thumb Hi",
                track_x + fill_w,
                9.0,
                3.0,
                fill="#fff6df",
            ),
        ],
    )


def _make_scope_ribbons(name: str, w: float, h: float) -> Group:
    """Layered luminous cyan/aqua/teal sine-wave Alchemy ribbons."""
    curves = [
        (f"M -8 {h*0.72:.1f} C {w*0.22:.1f} {h*0.18:.1f}, {w*0.48:.1f} {h*0.92:.1f}, {w*0.72:.1f} {h*0.32:.1f} S {w*0.95:.1f} {h*0.10:.1f}, {w+10:.1f} {h*0.42:.1f}", "#27e6ff", 2.0),
        (f"M -8 {h*0.52:.1f} C {w*0.18:.1f} {h*0.86:.1f}, {w*0.42:.1f} {h*0.14:.1f}, {w*0.66:.1f} {h*0.66:.1f} S {w*0.90:.1f} {h*0.88:.1f}, {w+10:.1f} {h*0.28:.1f}", "#1ca8e8", 1.8),
        (f"M -8 {h*0.64:.1f} C {w*0.26:.1f} {h*0.42:.1f}, {w*0.52:.1f} {h*0.78:.1f}, {w*0.78:.1f} {h*0.44:.1f} S {w*0.96:.1f} {h*0.62:.1f}, {w+10:.1f} {h*0.56:.1f}", "#4ef7d4", 1.4),
        (f"M -8 {h*0.40:.1f} C {w*0.20:.1f} {h*0.64:.1f}, {w*0.50:.1f} {h*0.26:.1f}, {w*0.76:.1f} {h*0.58:.1f} S {w*0.96:.1f} {h*0.34:.1f}, {w+10:.1f} {h*0.46:.1f}", "#c8faff", 1.0),
    ]
    children: list[Any] = []
    for idx, (d, color, core_w) in enumerate(curves):
        # Soft blurred halo stroke
        children.append(
            Path(
                f"{name} Glow {idx}",
                0,
                0,
                d,
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                stroke=color,
                stroke_width=core_w * 5.2,
                opacity=0.22,
                blur=Blur(amount=10.0, background=False),
            )
        )
        # Mid saturated ribbon
        children.append(
            Path(
                f"{name} Mid {idx}",
                0,
                0,
                d,
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                stroke=color,
                stroke_width=core_w * 2.0,
                opacity=0.55,
            )
        )
        # Crisp bright filament
        children.append(
            Path(
                f"{name} Core {idx}",
                0,
                0,
                d,
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                stroke="#e8fcff",
                stroke_width=core_w * 0.72,
                opacity=0.80,
            )
        )
    return Group(name, 0, 0, children)


def _make_background_waves(name: str, w: float, h: float) -> Group:
    """Full-canvas diagonal luminous sine-wave ribbons for Concept G."""
    ribbons = [
        (f"M -40 {h*0.32:.1f} C {w*0.18:.1f} {h*0.72:.1f}, {w*0.36:.1f} {h*0.08:.1f}, {w*0.64:.1f} {h*0.36:.1f} S {w*0.92:.1f} {h*0.12:.1f}, {w+40:.1f} {h*0.26:.1f}", "#1ac8ff", 0.24, 22.0),
        (f"M -40 {h*0.58:.1f} C {w*0.14:.1f} {h*0.16:.1f}, {w*0.42:.1f} {h*0.84:.1f}, {w*0.68:.1f} {h*0.50:.1f} S {w*0.92:.1f} {h*0.66:.1f}, {w+40:.1f} {h*0.34:.1f}", "#34f0d8", 0.18, 16.0),
        (f"M -40 {h*0.88:.1f} C {w*0.22:.1f} {h*0.76:.1f}, {w*0.44:.1f} {h*0.95:.1f}, {w*0.66:.1f} {h*0.82:.1f} S {w*0.90:.1f} {h*0.88:.1f}, {w+40:.1f} {h*0.78:.1f}", "#27b6ff", 0.28, 14.0),
    ]
    children: list[Any] = []
    for idx, (d, col, op, sw) in enumerate(ribbons):
        children.append(
            Path(
                f"{name} Aura {idx}",
                0,
                0,
                d,
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                stroke=col,
                stroke_width=sw,
                opacity=op,
                blur=Blur(amount=14.0, background=False),
            )
        )
        children.append(
            Path(
                f"{name} Ribbon {idx}",
                0,
                0,
                d,
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                stroke="#90eeff",
                stroke_width=2.0,
                opacity=op * 2.1,
            )
        )
    return Group(name, 0, 0, children)


# ---------------------------------------------------------------------------
# Shared structural cards (Sidebar, Hero, CD, Visualizer, Right Rail)
# ---------------------------------------------------------------------------

def _make_sidebar(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    pill_nav: bool = False,
    satin: bool = False,
    glass: bool = False,
) -> Group:
    children: list[Any] = [
        _make_gloss_panel(
            f"{name} Panel",
            0,
            0,
            w,
            h,
            radius=10.0 if pill_nav else (0.0 if satin else 8.0),
            fill_top="#16354d" if not satin else "#162d42",
            fill_bot="#091826" if not satin else "#0e1f30",
            fill_alpha=0.58 if glass else (0.94 if satin else 0.82),
            border="#6aaad4" if glass else ("#466a85" if satin else "#4d8eb8"),
            sheen_mode="diagonal" if glass else ("subtle" if satin else "horizontal"),
            sheen_alpha=0.20 if not satin else 0.10,
            blur=Blur(amount=10.0, brightness=2.0, fill_opacity=0.60, background=True) if glass else None,
        )
    ]
    nav_r = 14.0 if pill_nav else 5.0
    nav_y = 14.0
    nav_h = 34.0
    nav_gap = 8.0 if pill_nav else 6.0
    for idx, (label, icon_name, link) in enumerate(SIDEBAR_ITEMS):
        ny = nav_y + idx * (nav_h + nav_gap)
        active = idx == 0
        row_children: list[Any] = []
        if active:
            row_children.extend(
                [
                    Rect(
                        f"{name} Nav Active BG",
                        0,
                        0,
                        w - 20.0,
                        nav_h,
                        fill=LinearGradient(
                            180.0,
                            [
                                GradientStop(0.0, "#76d2ff"),
                                GradientStop(0.47, "#2794e2"),
                                GradientStop(0.50, "#0b65b5"),
                                GradientStop(1.0, "#1c8ae0"),
                            ],
                        ),
                        stroke="#b5e7ff",
                        stroke_width=1.0,
                        radius=nav_r,
                        shadow=DropShadow(0.0, 0.0, 12.0, "#32b4ff", 0.50),
                    ),
                    Line(
                        f"{name} Nav Active Rim",
                        nav_r,
                        1.2,
                        w - 20.0 - nav_r,
                        1.2,
                        stroke="#e8f9ff",
                        stroke_width=0.9,
                        opacity=0.72,
                    ),
                ]
            )
            fg = "#ffffff"
            wt = "SemiBold"
        elif pill_nav:
            row_children.append(
                Rect(
                    f"{name} Nav Pill {idx}",
                    0,
                    0,
                    w - 20.0,
                    nav_h,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, "#3c6c94", 0.34),
                            GradientStop(1.0, "#112a40", 0.44),
                        ],
                    ),
                    stroke="#6eaad1",
                    stroke_width=0.7,
                    radius=nav_r,
                )
            )
            fg = "#d8ecf9"
            wt = "Regular"
        else:
            fg = "#c9e2f5"
            wt = "Regular"

        row_children.append(make_icon(icon_name, 12.0, (nav_h - 16.0) / 2.0, size=16.0, color=fg))
        row_children.append(
            Text(
                f"{name} Nav Text {idx}",
                36.0,
                9.2,
                label,
                font_size=11.6,
                color=fg,
                font_weight=wt,
                width=w - 64.0,
            )
        )
        children.append(Group(f"{name} Item {label}", 10.0, ny, row_children, link_to=link))

    # Bottom 4-line build card (each line short <= 152px — zero overflow!)
    card_h = 84.0
    card_y = h - card_h - 12.0
    card_w = w - 20.0
    children.append(
        Group(
            f"{name} Build Card",
            10.0,
            card_y,
            [
                Rect(
                    f"{name} Build BG",
                    0,
                    0,
                    card_w,
                    card_h,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, "#122b42", 0.72),
                            GradientStop(1.0, "#091827", 0.84),
                        ],
                    ),
                    stroke="#487ea3",
                    stroke_width=0.9,
                    radius=8.0,
                ),
                Text(f"{name} Build L1", 10.0, 10.0, "Native C11/C++23 build", font_size=9.5, color="#d2e8f8", font_weight="SemiBold", width=card_w - 20.0),
                Text(f"{name} Build L2", 10.0, 27.0, "Playback & direct CD", font_size=9.3, color=_WMP_MUTED, width=card_w - 20.0),
                Text(f"{name} Build L3", 10.0, 43.0, "CTDB verify & repair", font_size=9.3, color=_WMP_MUTED, width=card_w - 20.0),
                Text(f"{name} Build L4", 10.0, 59.0, "Tags & diagnostics ready", font_size=9.3, color=_WMP_MUTED, width=card_w - 20.0),
            ],
        )
    )
    return Group(name, x, y, children)


def _make_hero_card(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    three_across: bool = False,
    sheen_mode: str = "horizontal",
    btn_variant: str = "sapphire",
    glass: bool = False,
) -> Group:
    art_sz = 116.0 if not three_across else 112.0
    children: list[Any] = [
        _make_gloss_panel(
            f"{name} Panel",
            0,
            0,
            w,
            h,
            radius=9.0 if glass else 8.0,
            fill_top="#1a3d5a" if not glass else "#1e4b6d",
            fill_bot="#0a1c2e" if not glass else "#0d263d",
            fill_alpha=0.68 if glass else 0.88,
            border="#7ec2ec" if glass else "#5496c2",
            sheen_mode=sheen_mode,
            sheen_alpha=0.22 if sheen_mode == "diagonal" else 0.24,
            blur=Blur(amount=10.0, brightness=2.0, fill_opacity=0.64, background=True) if glass else None,
        ),
        # Cover art with glowing glass border
        Rect(
            f"{name} Art Frame",
            14.0,
            14.0,
            art_sz + 4.0,
            art_sz + 4.0,
            fill="#07131f",
            stroke="#74c8f5",
            stroke_width=1.2,
            radius=8.0,
            shadow=DropShadow(0.0, 3.0, 12.0, "#000000", 0.50),
        ),
        ImageRect(
            f"{name} Cover Art",
            16.0,
            16.0,
            art_sz,
            art_sz,
            DEMO_COVER_ART_PATH,
            radius=6.0,
        ),
    ]
    tx = 16.0 + art_sz + 18.0
    tw = w - tx - 16.0
    children.extend(
        [
            Text(f"{name} Track Title", tx, 16.0, DEMO_TRACK, font_size=15.5, color=_WMP_WHITE, font_weight="SemiBold", width=tw),
            Text(f"{name} Artist", tx, 39.0, f"{DEMO_ARTIST}  ·  {DEMO_ALBUM} ({DEMO_TRACK_COUNT})", font_size=11.0, color="#c8e3f6", width=tw),
            Text(f"{name} Format", tx, 57.0, f"{DEMO_CODEC}  ·  {DEMO_FORMAT}  ·  Gapless Album Container", font_size=10.5, color=_WMP_MUTED, width=tw),
        ]
    )

    if three_across:
        # Concept F: 3 equal-width glossy buttons on a single row
        gap = 10.0
        bw = (tw - 2.0 * gap) / 3.0
        by = 92.0
        children.append(_make_gloss_button(f"{name} Add Audio", tx, by, bw, 32.0, "Add audio files", icon_name="plus", variant="active_tab", radius=5.0, font_size=11.0))
        children.append(_make_gloss_button(f"{name} Add Folder", tx + bw + gap, by, bw, 32.0, "Add folder", icon_name="folder", variant=btn_variant, radius=5.0, font_size=11.0))
        children.append(_make_gloss_button(f"{name} Artwork Tags", tx + 2.0 * (bw + gap), by, bw, 32.0, "Artwork & tags", icon_name="metadata", variant=btn_variant, radius=5.0, font_size=11.0, link_to=LINK_METADATA))
    else:
        # Concepts E, G, H: 1-over-2 glossy button layout
        children.append(_make_gloss_button(f"{name} Add Audio", tx, 80.0, tw, 28.0, "Add audio files", icon_name="plus", variant=btn_variant, radius=6.0, font_size=11.2, bold=True))
        gap = 10.0
        bw = (tw - gap) / 2.0
        children.append(_make_gloss_button(f"{name} Add Folder", tx, 114.0, bw, 28.0, "Add folder", icon_name="folder", variant=btn_variant, radius=6.0, font_size=11.0))
        children.append(_make_gloss_button(f"{name} Artwork Tags", tx + bw + gap, 114.0, bw, 28.0, "Artwork & tags", icon_name="metadata", variant=btn_variant, radius=6.0, font_size=11.0, link_to=LINK_METADATA))

    return Group(name, x, y, children)


def _make_cd_card(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    library_layout: bool = False,
    sheen_mode: str = "horizontal",
    btn_variant: str = "sapphire",
    glass: bool = False,
) -> Group:
    children: list[Any] = [
        _make_gloss_panel(
            f"{name} Panel",
            0,
            0,
            w,
            h,
            radius=9.0 if glass else 8.0,
            fill_top="#183a55" if not glass else "#1d4666",
            fill_bot="#0a1c2e" if not glass else "#0d253b",
            fill_alpha=0.68 if glass else 0.88,
            border="#7ec2ec" if glass else "#508eb8",
            sheen_mode=sheen_mode,
            sheen_alpha=0.22 if sheen_mode == "diagonal" else 0.20,
            blur=Blur(amount=10.0, brightness=2.0, fill_opacity=0.64, background=True) if glass else None,
        ),
    ]
    if library_layout:
        # Concept F: disc icon + title top-left; status + Settings link top-right; mini cover + compact 190px silver combo
        children.extend(
            [
                make_icon("cd_ripper", 14.0, 12.0, size=18.0, color="#c8ebff"),
                Text(f"{name} Title", 38.0, 12.0, "CD playback", font_size=13.5, color=_WMP_WHITE, font_weight="SemiBold", width=220.0),
                Text(f"{name} Status", w - 340.0, 12.0, "Found 1 optical drive; monitoring H:.", font_size=10.5, color=_WMP_TEXT, align="right", width=324.0),
                Text(f"{name} Link", w - 340.0, 29.0, "Settings > Playback > CD playback", font_size=10.5, color=_WMP_CYAN, align="right", width=324.0, link_to=LINK_SETTINGS_CD),
                ImageRect(f"{name} Mini Art", 14.0, 36.0, 30.0, 30.0, DEMO_COVER_ART_PATH, radius=4.0, stroke="#69a5cc", stroke_width=0.8),
                _make_gloss_button(f"{name} Drive Combo", 14.0, 74.0, 190.0, 28.0, "H:", variant="silver_combo", radius=4.0, font_size=11.0),
            ]
        )
        by = 114.0
    else:
        children.extend(
            [
                Text(f"{name} Title", 14.0, 11.0, "CD playback", font_size=13.0, color=_WMP_WHITE, font_weight="SemiBold", width=200.0),
                ImageRect(f"{name} Mini Art", 14.0, 36.0, 32.0, 32.0, DEMO_COVER_ART_PATH, radius=4.0, stroke="#69a5cc", stroke_width=0.8),
                Text(f"{name} Status", 56.0, 35.0, "Found 1 optical drive; monitoring H:.", font_size=10.8, color=_WMP_TEXT, width=w - 80.0),
                Text(f"{name} Link", 56.0, 52.0, "Settings > Playback > CD playback", font_size=10.5, color=_WMP_CYAN, width=260.0, link_to=LINK_SETTINGS_CD),
                _make_gloss_button(f"{name} Drive Combo", 14.0, 80.0, w - 28.0, 28.0, "H:", variant="dark_combo", radius=5.0, font_size=11.0),
            ]
        )
        by = 118.0

    gap = 10.0
    bw = (w - 28.0 - 3.0 * gap) / 4.0
    for idx, label in enumerate(("Refresh", "Load CD", "Play CD", "Eject")):
        children.append(
            _make_gloss_button(
                f"{name} Btn {label}",
                14.0 + idx * (bw + gap),
                by,
                bw,
                28.0,
                label,
                variant=btn_variant,
                radius=5.0 if library_layout else 6.0,
                font_size=11.0,
            )
        )
    return Group(name, x, y, children)


def _make_visualizer_card(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    wave_ribbons: bool = False,
    continuous_rms: bool = False,
    sheen_mode: str = "horizontal",
    glass: bool = False,
) -> Group:
    children: list[Any] = [
        _make_gloss_panel(
            f"{name} Panel",
            0,
            0,
            w,
            h,
            radius=9.0 if glass else 8.0,
            fill_top="#16354f" if not glass else "#1b4464",
            fill_bot="#081624" if not glass else "#0b2236",
            fill_alpha=0.70 if glass else 0.90,
            border="#7ec2ec" if glass else "#508eb8",
            sheen_mode=sheen_mode,
            sheen_alpha=0.22 if sheen_mode == "diagonal" else 0.18,
            blur=Blur(amount=10.0, brightness=2.0, fill_opacity=0.64, background=True) if glass else None,
        ),
        Text(f"{name} Title", 14.0, 11.0, "Visualizer", font_size=13.0, color=_WMP_WHITE, font_weight="SemiBold", width=200.0),
        Text(f"{name} Blur Note", w - 180.0, 12.0, "Simulated blur: 8 px", font_size=10.2, color=_WMP_CYAN, align="right", width=164.0),
    ]
    well_x, well_y, well_w, well_h = 14.0, 36.0, w - 28.0, h - 48.0
    well_children: list[Any] = [
        Rect(
            f"{name} Well BG",
            0,
            0,
            well_w,
            well_h,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#050f1b"),
                    GradientStop(0.55, "#071a2d"),
                    GradientStop(1.0, "#040c16"),
                ],
            ),
            stroke="#3a6b8f",
            stroke_width=1.0,
            radius=6.0,
        ),
        Text(
            f"{name} Audible",
            14.0,
            10.0,
            f"Audible: {DEMO_TIME}   ·   16-bit / 44.1 kHz   ·   WASAPI Shared",
            font_size=10.5,
            color="#c2dcf0",
            width=well_w - 28.0,
        ),
    ]
    if wave_ribbons:
        well_children.append(_make_scope_ribbons(f"{name} Alchemy", well_w, well_h))

    # 14 wide glossy cyan-blue vertical spectrum bars with bright white-cyan top specular caps
    pad_x = 14.0
    gap = 6.0
    bar_w = (well_w - 2.0 * pad_x - 13.0 * gap) / 14.0
    base_y = well_h - 32.0
    max_bh = well_h - 74.0
    bar_alpha = 0.78 if wave_ribbons else 0.96
    for i, frac in enumerate(SPECTRUM_HEIGHTS):
        bh = max(14.0, max_bh * frac)
        bx = pad_x + i * (bar_w + gap)
        by = base_y - bh
        well_children.extend(
            [
                Rect(
                    f"{name} Bar {i}",
                    bx,
                    by,
                    bar_w,
                    bh,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, "#6fd6ff", bar_alpha),
                            GradientStop(0.28, "#2995e3", bar_alpha),
                            GradientStop(0.68, "#104c87", bar_alpha),
                            GradientStop(1.0, "#0a2a4d", bar_alpha),
                        ],
                    ),
                    stroke="#75d4ff",
                    stroke_width=0.6,
                    radius=(2.0, 2.0, 0.0, 0.0),
                ),
                Rect(
                    f"{name} Cap {i}",
                    bx + 0.6,
                    by,
                    bar_w - 1.2,
                    3.0,
                    fill="#eefcff",
                    radius=1.0,
                ),
                # Subtle horizontal specular sheen inside upper bar
                Line(
                    f"{name} Mid Hi {i}",
                    bx + 1.5,
                    by + bh * 0.36,
                    bx + bar_w - 1.5,
                    by + bh * 0.36,
                    stroke="#8be4ff",
                    stroke_width=0.7,
                    opacity=0.35,
                ),
            ]
        )

    # Bottom RMS bar(s)
    rms_y = well_h - 20.0
    rms_w = well_w - 28.0
    if continuous_rms:
        well_children.extend(
            [
                Rect(f"{name} RMS Track", 14.0, rms_y, rms_w, 8.0, fill="#0b1f33", stroke="#2b5575", stroke_width=0.7, radius=4.0),
                Rect(
                    f"{name} RMS Continuous",
                    15.0,
                    rms_y + 0.8,
                    rms_w * 0.62,
                    6.4,
                    fill=LinearGradient(
                        90.0,
                        [
                            GradientStop(0.0, _WMP_GREEN),
                            GradientStop(0.45, "#5ce3be"),
                            GradientStop(1.0, "#46b8f5"),
                        ],
                    ),
                    radius=3.2,
                ),
            ]
        )
    else:
        half_w = (rms_w - 10.0) / 2.0
        well_children.extend(
            [
                # Left green RMS bar
                Rect(f"{name} RMS L Track", 14.0, rms_y, half_w, 8.0, fill="#0b1f33", stroke="#2b5575", stroke_width=0.7, radius=4.0),
                Rect(
                    f"{name} RMS L Fill",
                    15.0,
                    rms_y + 0.8,
                    half_w * 0.68,
                    6.4,
                    fill=LinearGradient(90.0, [GradientStop(0.0, _WMP_GREEN), GradientStop(1.0, _WMP_GREEN_HI)]),
                    radius=3.2,
                ),
                # Right cyan-blue RMS bar
                Rect(f"{name} RMS R Track", 14.0 + half_w + 10.0, rms_y, half_w, 8.0, fill="#0b1f33", stroke="#2b5575", stroke_width=0.7, radius=4.0),
                Rect(
                    f"{name} RMS R Fill",
                    15.0 + half_w + 10.0,
                    rms_y + 0.8,
                    half_w * 0.62,
                    6.4,
                    fill=LinearGradient(90.0, [GradientStop(0.0, "#2c9ce8"), GradientStop(1.0, "#86e0ff")]),
                    radius=3.2,
                ),
            ]
        )

    children.append(Group(f"{name} Well", well_x, well_y, well_children))
    return Group(name, x, y, children)


def _make_right_rail(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    satin: bool = False,
    glass: bool = False,
    btn_variant: str = "sapphire",
) -> Group:
    """Right rail: Now playing/Play queue, Output, Equalizer (Flat w/ no chevron), Activity."""
    gap = 12.0
    h_queue = 200.0
    h_output = 74.0
    h_eq = 194.0
    h_act = h - h_queue - h_output - h_eq - 3.0 * gap
    sheen = "diagonal" if glass else ("subtle" if satin else "horizontal")
    blur = Blur(amount=10.0, brightness=2.0, fill_opacity=0.64, background=True) if glass else None
    border = "#7ec2ec" if glass else ("#4a708c" if satin else "#4f8db8")
    f_alpha = 0.66 if glass else (0.94 if satin else 0.86)

    # 1. Now playing / Play queue
    q_panel = _make_gloss_panel(f"{name} Queue Card", 0, 0, w, h_queue, radius=8.0, border=border, sheen_mode=sheen, fill_alpha=f_alpha, blur=blur)
    bw = (w - 28.0 - 10.0) / 2.0
    q_children: list[Any] = [
        q_panel,
        Text(f"{name} NP Heading", 14.0, 10.0, "Now playing", font_size=12.5, color=_WMP_WHITE if not satin else _WMP_CYAN, font_weight="SemiBold", width=w - 28.0),
        Text(f"{name} NP Track", 14.0, 31.0, DEMO_TRACK, font_size=12.5, color=_WMP_CYAN if not satin else _WMP_WHITE, font_weight="Bold", width=w - 28.0),
        Text(f"{name} NP Sub", 14.0, 49.0, f"{DEMO_ARTIST} - {DEMO_ALBUM}", font_size=10.5, color=_WMP_MUTED, width=w - 28.0),
        Text(f"{name} PQ Heading", 14.0, 72.0, "Play queue", font_size=11.5, color=_WMP_WHITE, font_weight="SemiBold", width=w - 28.0),
        # Highlighted active queue row
        Rect(
            f"{name} Q Row 0 BG",
            10.0,
            92.0,
            w - 20.0,
            24.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#3b88bf", 0.72),
                    GradientStop(1.0, "#174b78", 0.76),
                ],
            ),
            stroke="#73c2f0",
            stroke_width=0.7,
            radius=4.0,
        ),
        make_icon("play", 16.0, 99.0, size=10.0, color="#c8efff"),
        Text(f"{name} Q Row 0", 30.0, 97.0, "03  [Album #03]  03 - Prism Contiguity", font_size=10.5, color="#ffffff", font_weight="SemiBold", width=w - 44.0),
        Text(f"{name} Q Row 1", 30.0, 121.0, "04  [Album #04]  04 - Nocturne for Gapless Streams", font_size=10.5, color=_WMP_TEXT, width=w - 44.0),
        Text(f"{name} Q Count", 14.0, 141.0, "6 queued tracks", font_size=10.2, color=_WMP_MUTED, width=w - 28.0),
        _make_gloss_button(f"{name} Clear Q", 14.0, h_queue - 38.0, bw, 27.0, "Clear queue", variant=btn_variant, radius=5.0, font_size=10.8),
        _make_gloss_button(f"{name} Open Q", 14.0 + bw + 10.0, h_queue - 38.0, bw, 27.0, "Open queue", variant=btn_variant, radius=5.0, font_size=10.8, link_to=LINK_QUEUE),
    ]

    # 2. Output
    oy = h_queue + gap
    o_children: list[Any] = [
        _make_gloss_panel(f"{name} Output Card", 0, oy, w, h_output, radius=8.0, border=border, sheen_mode=sheen, fill_alpha=f_alpha, blur=blur),
        Text(f"{name} Output Title", 14.0, oy + 12.0, "Output", font_size=12.5, color=_WMP_WHITE, font_weight="SemiBold", width=160.0),
        Text(f"{name} Light Theme", w - 120.0, oy + 13.0, "Light theme", font_size=10.5, color=_WMP_CYAN, align="right", width=106.0, link_to=LINK_LIGHT_THEME),
        Text(f"{name} Device", 14.0, oy + 38.0, f"Shared: {DEMO_DEVICE}", font_size=10.8, color=_WMP_TEXT, width=w - 28.0),
    ]

    # 3. Equalizer ([Flat] pill with NO dropdown chevron + 10 vertical amber sliders 31..16k)
    ey = oy + h_output + gap
    eq_children: list[Any] = [
        _make_gloss_panel(f"{name} EQ Card", 0, ey, w, h_eq, radius=8.0, border=border, sheen_mode=sheen, fill_alpha=f_alpha, blur=blur),
        make_icon("equalizer", 14.0, ey + 11.0, size=15.0, color="#c8ebff"),
        Text(f"{name} EQ Title", 34.0, ey + 10.0, "Equalizer", font_size=12.5, color=_WMP_WHITE, font_weight="SemiBold", width=160.0),
        _make_gloss_button(f"{name} Flat Pill", w - 68.0, ey + 9.0, 54.0, 22.0, "Flat", variant=btn_variant, radius=4.0, font_size=10.2),
        Text(f"{name} EQ Note", 14.0, ey + 34.0, "Shared output only; bypassed in bit-perfect and CD bypass", font_size=9.8, color=_WMP_MUTED, width=w - 28.0),
    ]
    pad_eq = 20.0
    slot_w = (w - 2.0 * pad_eq) / 10.0
    track_top = ey + 64.0
    track_h = 84.0
    for i, cap in enumerate(EQ_BAND_CAPTIONS):
        cx = pad_eq + slot_w * i + slot_w / 2.0
        norm = EQ_BAND_DEMO_NORMS[i]
        knob_y = track_top + (1.0 - norm) * track_h
        eq_children.extend(
            [
                Rect(f"{name} EQ Groove {i}", cx - 2.0, track_top, 4.0, track_h, fill="#091826", stroke="#385c75", stroke_width=0.6, radius=2.0),
                Rect(
                    f"{name} EQ Fill {i}",
                    cx - 1.5,
                    knob_y,
                    3.0,
                    track_top + track_h - knob_y,
                    fill=LinearGradient(180.0, [GradientStop(0.0, _WMP_AMBER_HI), GradientStop(1.0, "#b87420")]),
                    radius=1.5,
                ),
                Circle(
                    f"{name} EQ Knob {i}",
                    cx,
                    knob_y,
                    5.8,
                    fill=RadialGradient(
                        [
                            GradientStop(0.0, "#fff2cf"),
                            GradientStop(0.45, _WMP_AMBER),
                            GradientStop(1.0, "#7a4a12"),
                        ]
                    ),
                    stroke="#ffe5ad",
                    stroke_width=0.6,
                    shadow=DropShadow(0.0, 1.0, 3.0, "#000000", 0.45),
                ),
                Text(f"{name} EQ Cap {i}", cx - 16.0, track_top + track_h + 12.0, cap, font_size=9.2, color=_WMP_TEXT, align="center", width=32.0),
            ]
        )

    # 4. Activity
    ay = ey + h_eq + gap
    a_children: list[Any] = [
        _make_gloss_panel(f"{name} Act Card", 0, ay, w, max(66.0, h_act), radius=8.0, border=border, sheen_mode=sheen, fill_alpha=f_alpha, blur=blur),
        Text(f"{name} Act Title", 14.0, ay + 12.0, "Activity", font_size=12.5, color=_WMP_WHITE, font_weight="SemiBold", width=160.0),
        Text(f"{name} Min Win", w - 120.0, ay + 13.0, "Min 860×620", font_size=10.2, color=_WMP_CYAN, align="right", width=106.0, link_to=LINK_MIN_WINDOW),
        Text(f"{name} Act Msg", 14.0, ay + 36.0, f"Playing {DEMO_TRACK} ({DEMO_TRACK_COUNT}).", font_size=10.6, color=_WMP_TEXT, width=w - 28.0),
    ]

    return Group(name, x, y, q_children + o_children + eq_children + a_children)


def _make_mode_pills(name: str, x: float, y: float) -> Group:
    """[Track | Album (Concept)] + [Track 3 / 6] pills above the seekbar."""
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} Group BG", 0, 0, 162.0, 22.0, fill="#0b2236", stroke="#4d8eb8", stroke_width=0.9, radius=11.0),
            Text(f"{name} Track", 8.0, 4.0, "Track", font_size=10.0, color=_WMP_MUTED, align="center", width=44.0),
            Rect(
                f"{name} Album Pill",
                54.0,
                2.0,
                105.0,
                18.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#68ccff"),
                        GradientStop(0.5, "#1980d4"),
                        GradientStop(1.0, "#0b5ca6"),
                    ],
                ),
                stroke="#a8e4ff",
                stroke_width=0.6,
                radius=9.0,
            ),
            Text(f"{name} Album", 54.0, 4.0, "Album (Concept)", font_size=9.4, color="#ffffff", font_weight="SemiBold", align="center", width=105.0),
            Rect(f"{name} Count BG", 170.0, 0, 76.0, 22.0, fill="#0f2c45", stroke="#4d8eb8", stroke_width=0.8, radius=11.0),
            Text(f"{name} Count", 170.0, 4.0, DEMO_TRACK_COUNT, font_size=10.0, color=_WMP_TEXT, font_weight="SemiBold", align="center", width=76.0),
        ],
    )


def _make_header_row2_tabs(name: str, x: float, y: float, w: float, *, pill: bool = False) -> Group:
    """Single clean Row 2 tab bar + single Mini player & Full screen pair on right."""
    children: list[Any] = []
    tab_x = 0.0
    tab_h = 28.0
    r = 14.0 if pill else 6.0
    for idx, (label, link) in enumerate(TOP_TABS):
        tw = max(72.0, len(label) * 7.8 + 26.0)
        variant = "active_tab" if idx == 0 else ("glass_pill" if pill else "sapphire")
        children.append(
            _make_gloss_button(
                f"{name} Tab {label}",
                tab_x,
                0.0,
                tw,
                tab_h,
                label,
                variant=variant,
                radius=r,
                font_size=11.2,
                link_to=link,
                glow=(idx == 0),
            )
        )
        tab_x += tw + 8.0
    # Single clean Mini player + Full screen pair on right
    btn_v = "glass_pill" if pill else "sapphire"
    children.append(_make_gloss_button(f"{name} Mini Player", w - 224.0, 0.0, 108.0, tab_h, "Mini player", icon_name="mini_player", variant=btn_v, radius=r, font_size=10.8, link_to=LINK_MINI_PLAYER))
    children.append(_make_gloss_button(f"{name} Full Screen", w - 108.0, 0.0, 108.0, tab_h, "Full screen", icon_name="fullscreen", variant=btn_v, radius=r, font_size=10.8, link_to=LINK_FULLSCREEN))
    return Group(name, x, y, children)


def _make_taskbar_strip(name: str, x: float, y: float, w: float, *, radius: float = 0.0) -> Group:
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} BG",
                0,
                0,
                w,
                26.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#0b1a29", 0.90),
                        GradientStop(1.0, "#06101a", 0.96),
                    ],
                ),
                radius=(0.0, 0.0, radius, radius),
            ),
            Line(f"{name} Top Rule", 0, 0.5, w, 0.5, stroke="#467da3", stroke_width=0.7, opacity=0.55),
            Text(f"{name} Text", 16.0, 6.5, "Windows taskbar thumbnail media controls connected.", font_size=10.2, color="#b6d6ec", width=460.0),
        ],
    )


# ---------------------------------------------------------------------------
# Concept E — WMP11 gloss (31e-concept-e-wmp11-gloss)
# ---------------------------------------------------------------------------

def _build_concept_e() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = [
        # Deep luminous dark-sapphire atmospheric backdrop
        Rect(
            "E Base BG",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                145.0,
                [
                    GradientStop(0.0, "#04101f"),
                    GradientStop(0.35, "#0d3559"),
                    GradientStop(0.68, "#071f38"),
                    GradientStop(1.0, "#030c17"),
                ],
            ),
        ),
        Rect(
            "E Cyan Aurora",
            0,
            0,
            w,
            h,
            fill=RadialGradient(
                [
                    GradientStop(0.0, "#2aa8f2", 0.40),
                    GradientStop(0.55, "#0c4c80", 0.16),
                    GradientStop(1.0, "#04101f", 0.0),
                ],
                cx=0.45,
                cy=0.14,
                r=0.56,
            ),
        ),
        Rect(
            "E Bottom Pool",
            0,
            0,
            w,
            h,
            fill=RadialGradient(
                [
                    GradientStop(0.0, "#28b8ff", 0.28),
                    GradientStop(1.0, "#030c17", 0.0),
                ],
                cx=0.50,
                cy=0.92,
                r=0.38,
            ),
        ),
        # Diagonal glass reflection rays
        Path("E Ray 1", 0, 0, "M 0 0 L 420 0 L 90 900 L 0 900 Z", width=420, height=900, viewbox_w=420, viewbox_h=900, fill="#8ed7ff", opacity=0.045),
        Path("E Ray 2", 620, 0, "M 180 0 L 420 0 L 140 900 L 0 900 Z", width=420, height=900, viewbox_w=420, viewbox_h=900, fill="#c4efff", opacity=0.04),
        # Header Row 1 glossy sapphire band
        Rect(
            "E Header R1",
            0,
            0,
            w,
            46.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#417ba6", 0.85),
                    GradientStop(0.49, "#1c4a6e", 0.88),
                    GradientStop(0.50, "#0b243d", 0.92),
                    GradientStop(1.0, "#143c5e", 0.92),
                ],
            ),
        ),
        ImageRect("E App Logo", 14.0, 9.0, 28.0, 28.0, APP_LOGO_PATH, radius=6.0),
        Text("E Brand", 49.0, 10.0, "7ZLAF Studio", font_size=18.0, color="#ffffff", font_weight="Bold", width=132.0),
        Text("E Version", 182.0, 16.0, APP_VERSION, font_size=10.5, color="#b6dbf2", width=96.0),
        Text("E Tagline", 282.0, 16.0, TAGLINE, font_size=10.8, color="#d0e8f8", width=400.0),
        _make_gloss_button("E Settings", 710.0, 9.0, 104.0, 28.0, "Settings", icon_name="settings", variant="sapphire", radius=14.0, font_size=11.0, link_to=LINK_SETTINGS, glow=True),
        _make_concept_badge("E Concept Badge", 1018.0, 13.0, "Concept E · WMP11 gloss — Concept-only skin", width=264.0),
        _make_switcher_ah("E Switcher", 1292.0, 11.0, "E"),
        _make_vista_caption_buttons("E Caption", w - 106.0, 0.0),
        # Intense horizontal cyan flare along Row 1 / Row 2 divider
        _make_light_flare("E Header Flare", 0.0, 45.0, w, height=2.2),
        # Row 2 tab band (single clean pair of Mini player & Full screen)
        Rect(
            "E Header R2",
            0,
            47.0,
            w,
            39.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#1c4a70", 0.80),
                    GradientStop(1.0, "#0b2238", 0.88),
                ],
            ),
        ),
        _make_header_row2_tabs("E Tabs", 16.0, 52.0, w - 32.0),
        Line("E R2 Rule", 0, 86.0, w, 86.0, stroke="#549ac7", stroke_width=0.9, opacity=0.75),
        # Main workspace
        _make_sidebar("E Sidebar", 12.0, 96.0, 186.0, 646.0),
        Text("E Page Title", 214.0, 96.0, "Music player", font_size=21.0, color="#ffffff", font_weight="SemiBold", width=280.0),
        Text("E Page Sub", 214.0, 122.0, "A place for your music collection", font_size=11.2, color="#b8dcf2", width=360.0),
        _make_hero_card("E Hero", 212.0, 148.0, 956.0, 158.0, sheen_mode="horizontal"),
        _make_cd_card("E CD", 212.0, 318.0, 956.0, 166.0, sheen_mode="horizontal"),
        _make_visualizer_card("E Viz", 212.0, 496.0, 956.0, 246.0, sheen_mode="horizontal"),
        _make_right_rail("E Right", 1182.0, 96.0, 406.0, 646.0),
        # Bottom WMP11 transport dock with sculpted curved center arch
        Rect(
            "E Dock BG",
            0,
            752.0,
            w,
            122.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#23547c", 0.92),
                    GradientStop(0.32, "#0d2a45", 0.95),
                    GradientStop(1.0, "#05121f", 0.98),
                ],
            ),
        ),
        _make_light_flare("E Dock Rim Flare", 0.0, 751.0, w, height=2.4),
        # Curved sculpted arch cradling the oversized 84px Pause orb
        Path(
            "E Center Arch Glow",
            w / 2.0 - 150.0,
            732.0,
            "M 0 38 Q 150 -14 300 38 L 300 130 L 0 130 Z",
            width=300.0,
            height=130.0,
            viewbox_w=300.0,
            viewbox_h=130.0,
            fill="#174c78",
            stroke="#82d8ff",
            stroke_width=1.6,
            opacity=0.88,
        ),
        _make_mode_pills("E Mode Pills", 22.0, 759.0),
        Text("E Scrubber Caption", 282.0, 763.0, f"{DEMO_TRACK_SHORT} · {DEMO_ALBUM} (v6 Gapless Edition)", font_size=10.6, color="#a8d4f0", width=360.0),
        _make_wmp_seekbar("E Seekbar", 22.0, 785.0, w - 44.0, glowing_thumb=True),
        Text("E Footer Track", 22.0, 812.0, f"{DEMO_TRACK} — {DEMO_ARTIST} · {DEMO_ALBUM}", font_size=11.5, color="#e8f5ff", font_weight="SemiBold", width=460.0),
        _make_gloss_button("E Shuffle", 538.0, 814.0, 122.0, 30.0, "Shuffle: Off", variant="sapphire", radius=15.0, font_size=11.0),
        _make_wmp_orb("E Prev Orb", 706.0, 822.0, 20.0, "prev", primary=False, glow=False),
        _make_wmp_orb("E Pause Orb", w / 2.0, 790.0, 42.0, "pause", primary=True, glow=True, icon_size=26.0),
        _make_wmp_orb("E Next Orb", 894.0, 822.0, 20.0, "next", primary=False, glow=False),
        _make_gloss_button("E Loop", 940.0, 814.0, 122.0, 30.0, "Loop: Off", variant="sapphire", radius=15.0, font_size=11.0),
        Text("E Time", w - 130.0, 812.0, DEMO_TIME, font_size=11.2, color="#dceffa", align="right", width=108.0),
        _make_volume_slider("E Volume", w - 252.0, 838.0, 230.0, level=0.80),
        _make_taskbar_strip("E Taskbar", 0.0, 874.0, w),
    ]
    return Artboard(
        slug=SLUGS["E"],
        name="Concept E - WMP11 gloss",
        width=w,
        height=h,
        fill="#04101f",
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept F — WMP11 library (31f-concept-f-wmp11-library)
# ---------------------------------------------------------------------------

def _build_concept_f() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = [
        # Calmer satin/matte slate-blue WMP11 Library backdrop
        Rect(
            "F Base BG",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#102336"),
                    GradientStop(0.55, "#152b40"),
                    GradientStop(1.0, "#0b1926"),
                ],
            ),
        ),
        # Header Row 1 (taller to fit glossy Settings above the white search box)
        Rect(
            "F Header R1",
            0,
            0,
            w,
            62.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#4c6e88"),
                    GradientStop(0.49, "#2d4c66"),
                    GradientStop(0.50, "#152b40"),
                    GradientStop(1.0, "#1f3c54"),
                ],
            ),
        ),
        ImageRect("F App Logo", 14.0, 16.0, 28.0, 28.0, APP_LOGO_PATH, radius=6.0),
        Text("F Brand", 50.0, 17.0, "7ZLAF Studio", font_size=18.5, color="#f2f9ff", font_weight="Bold", width=136.0),
        Text("F Version", 188.0, 23.0, APP_VERSION, font_size=10.5, color="#b6d2e6", width=96.0),
        Text("F Tagline", 290.0, 23.0, TAGLINE, font_size=10.6, color="#c8dfee", width=390.0),
        _make_concept_badge("F Concept Badge", 808.0, 20.0, "Concept F · WMP11 library — Concept-only", width=250.0),
        _make_switcher_ah("F Switcher", 1072.0, 18.0, "F"),
        # Iconic Settings pill above sunken white WMP11 search input box
        _make_gloss_button("F Settings", 1316.0, 4.0, 118.0, 24.0, "Settings", icon_name="settings", variant="satin", radius=12.0, font_size=10.6, link_to=LINK_SETTINGS),
        Group(
            "F Library Search",
            1288.0,
            32.0,
            [
                Rect("F Search BG", 0, 0, 296.0, 24.0, fill="#eef4f9", stroke="#6f90a8", stroke_width=1.0, radius=3.0),
                make_icon("search", 7.0, 5.0, size=14.0, color="#2f7ab8"),
                Text("F Search Text", 26.0, 5.0, "Search library (Concept-only)", font_size=10.5, color="#4e6b82", width=240.0),
                Line("F Search Div", 272.0, 2.0, 272.0, 22.0, stroke="#b4c8d8", stroke_width=0.8),
                Path("F Search Arrow", 280.0, 10.0, "M 0 0 L 8 0 L 4 5 Z", width=8.0, height=5.0, viewbox_w=8.0, viewbox_h=5.0, fill="#2e4d66"),
            ],
        ),
        _make_vista_caption_buttons("F Caption", w - 106.0, 0.0),
        # Row 2 blue-steel tab strip
        Rect(
            "F Header R2",
            0,
            62.0,
            w,
            34.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#245780"),
                    GradientStop(1.0, "#102d47"),
                ],
            ),
        ),
        Line("F R2 Top", 0, 62.5, w, 62.5, stroke="#75b2dc", stroke_width=0.8, opacity=0.7),
        _make_header_row2_tabs("F Tabs", 16.0, 65.0, w - 32.0),
        Line("F R2 Bot", 0, 96.0, w, 96.0, stroke="#4b7391", stroke_width=1.0),
        # Crisp 1px steel workspace splitters: sidebar | center | right list pane
        _make_sidebar("F Sidebar", 0.0, 96.0, 200.0, 662.0, satin=True),
        Line("F Split Left", 200.5, 96.0, 200.5, 758.0, stroke="#537d9c", stroke_width=1.0),
        Line("F Split Right", 1168.5, 96.0, 1168.5, 758.0, stroke="#537d9c", stroke_width=1.0),
        # WMP11 Library Breadcrumb heading
        Text("F Breadcrumb Music", 220.0, 108.0, "Music", font_size=19.5, color="#7dc2f0", font_weight="SemiBold", width=62.0),
        Text("F Breadcrumb Sep", 282.0, 108.0, "›", font_size=19.5, color="#b8d4e8", width=18.0),
        Text("F Breadcrumb Player", 300.0, 108.0, "Music player", font_size=19.5, color="#f2f9ff", font_weight="SemiBold", width=140.0),
        _make_concept_badge("F Breadcrumb Badge", 448.0, 111.0, "Concept-only breadcrumb", width=164.0),
        Text("F Page Sub", 220.0, 134.0, "A place for your music collection", font_size=11.0, color="#a8c6dc", width=360.0),
        # Center 3 cards with diagonal split-gloss sheen
        _make_hero_card("F Hero", 218.0, 158.0, 932.0, 146.0, three_across=True, sheen_mode="diagonal", btn_variant="satin"),
        _make_cd_card("F CD", 218.0, 316.0, 932.0, 160.0, library_layout=True, sheen_mode="diagonal", btn_variant="satin"),
        _make_visualizer_card("F Viz", 218.0, 488.0, 932.0, 256.0, continuous_rms=True, sheen_mode="diagonal"),
        # Right List Pane
        _make_right_rail("F Right", 1184.0, 108.0, 400.0, 636.0, satin=True, btn_variant="satin"),
        # Sleek flat-edge bottom WMP11 transport bar
        Rect(
            "F Dock BG",
            0,
            758.0,
            w,
            116.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#1d3850"),
                    GradientStop(0.42, "#102336"),
                    GradientStop(1.0, "#081421"),
                ],
            ),
        ),
        Line("F Dock Flat Edge", 0, 758.5, w, 758.5, stroke="#6793b5", stroke_width=1.0),
        _make_mode_pills("F Mode Pills", 22.0, 766.0),
        Text("F Scrubber Caption", 282.0, 770.0, f"{DEMO_TRACK_SHORT} · {DEMO_ALBUM} (v6 Gapless Edition)", font_size=10.6, color="#a4c6df", width=360.0),
        _make_wmp_seekbar("F Seekbar", 22.0, 792.0, w - 44.0, amber_to_cyan=True, glowing_thumb=False),
        Text("F Footer Track", 22.0, 818.0, f"{DEMO_TRACK} — {DEMO_ARTIST} · {DEMO_ALBUM}", font_size=11.4, color="#e8f3fc", font_weight="SemiBold", width=460.0),
        _make_gloss_button("F Shuffle", 574.0, 822.0, 122.0, 28.0, "Shuffle: Off", variant="satin", radius=5.0, font_size=10.8),
        _make_wmp_orb("F Prev Orb", 730.0, 836.0, 17.0, "prev", primary=False, glow=False),
        _make_wmp_orb("F Pause Orb", w / 2.0, 834.0, 25.0, "pause", primary=True, glow=False, icon_size=16.0),
        _make_wmp_orb("F Next Orb", 870.0, 836.0, 17.0, "next", primary=False, glow=False),
        _make_gloss_button("F Loop", 904.0, 822.0, 122.0, 28.0, "Loop: Off", variant="satin", radius=5.0, font_size=10.8),
        Text("F Time", w - 130.0, 816.0, DEMO_TIME, font_size=11.0, color="#d4e8f8", align="right", width=108.0),
        _make_volume_slider("F Volume", w - 252.0, 842.0, 230.0, level=0.78),
        _make_taskbar_strip("F Taskbar", 0.0, 874.0, w),
    ]
    return Artboard(
        slug=SLUGS["F"],
        name="Concept F - WMP11 library",
        width=w,
        height=h,
        fill="#102336",
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept G — WMP visualization (31g-concept-g-wmp-visualization)
# ---------------------------------------------------------------------------

def _build_concept_g() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = [
        # Deep dark navy background with sweeping luminous cyan wave ribbons
        Rect(
            "G Base BG",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                145.0,
                [
                    GradientStop(0.0, "#040f1c"),
                    GradientStop(0.42, "#0b2e4d"),
                    GradientStop(1.0, "#030a14"),
                ],
            ),
        ),
        _make_background_waves("G Bg Waves", w, h),
        # Slim top window preview title strip
        Rect("G Preview Strip", 0, 0, w, 24.0, fill="#1a344c", fill_alpha=0.92),
        ImageRect("G Strip Icon", 10.0, 5.0, 14.0, 14.0, APP_LOGO_PATH, radius=3.0),
        Text(
            "G Strip Title",
            30.0,
            5.0,
            "Preview : 7ZLAF-Studio-UI — Concept G · WMP visualization [Concept-only]",
            font_size=10.2,
            color="#cde6f7",
            width=640.0,
        ),
        _make_vista_caption_buttons("G Caption", w - 106.0, 0.0),
        # Header Row 1
        Rect(
            "G Header R1",
            0,
            24.0,
            w,
            46.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#316891", 0.80),
                    GradientStop(0.49, "#153d5c", 0.84),
                    GradientStop(0.50, "#092036", 0.90),
                    GradientStop(1.0, "#10324f", 0.90),
                ],
            ),
        ),
        ImageRect("G App Logo", 14.0, 33.0, 28.0, 28.0, APP_LOGO_PATH, radius=6.0),
        Text("G Brand", 49.0, 34.0, "7ZLAF Studio", font_size=18.0, color="#ffffff", font_weight="Bold", width=132.0),
        Text("G Version", 182.0, 40.0, APP_VERSION, font_size=10.5, color="#b6dbf2", width=96.0),
        Text("G Tagline", 282.0, 40.0, TAGLINE, font_size=10.8, color="#d0e8f8", width=400.0),
        _make_gloss_button("G Settings", 726.0, 33.0, 108.0, 28.0, "Settings", icon_name="settings", variant="sapphire", radius=14.0, font_size=11.0, link_to=LINK_SETTINGS, glow=True),
        _make_switcher_ah("G Switcher", w - 208.0, 35.0, "G"),
        _make_light_flare("G Header Flare", 0.0, 69.0, w, height=1.8),
        # Header Row 2
        Rect(
            "G Header R2",
            0,
            70.0,
            w,
            38.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#18466b", 0.80),
                    GradientStop(1.0, "#081f33", 0.88),
                ],
            ),
        ),
        _make_header_row2_tabs("G Tabs", 16.0, 75.0, w - 32.0),
        Line("G R2 Rule", 0, 108.0, w, 108.0, stroke="#50a0d2", stroke_width=0.9, opacity=0.72),
        # Workspace
        _make_sidebar("G Sidebar", 12.0, 118.0, 186.0, 624.0),
        Text("G Page Title", 214.0, 116.0, "Music player", font_size=21.0, color="#ffffff", font_weight="SemiBold", width=280.0),
        Text("G Page Sub", 214.0, 141.0, "A place for your music collection", font_size=11.0, color="#b8dcf2", width=360.0),
        _make_hero_card("G Hero", 212.0, 166.0, 956.0, 156.0, sheen_mode="horizontal"),
        _make_cd_card("G CD", 212.0, 334.0, 956.0, 162.0, sheen_mode="horizontal"),
        _make_visualizer_card("G Viz", 212.0, 508.0, 956.0, 234.0, wave_ribbons=True, sheen_mode="horizontal"),
        _make_right_rail("G Right", 1182.0, 118.0, 406.0, 624.0),
        # Bottom WMP visualization transport dock with 4-orb cluster (Prev | Pause | Stop | Next)
        Rect(
            "G Dock BG",
            0,
            752.0,
            w,
            122.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#153d5e", 0.86),
                    GradientStop(0.45, "#0a2138", 0.92),
                    GradientStop(1.0, "#04101c", 0.96),
                ],
            ),
        ),
        _make_scope_ribbons("G Dock Wave", w, 122.0),
        _make_light_flare("G Dock Flare", 0.0, 751.0, w, color="#4be2ff", height=2.0),
        _make_mode_pills("G Mode Pills", 22.0, 760.0),
        Text("G Scrubber Caption", 282.0, 764.0, f"{DEMO_TRACK_SHORT} · {DEMO_ALBUM} (v6 Gapless Edition)", font_size=10.6, color="#a8d8f5", width=360.0),
        _make_wmp_seekbar("G Seekbar", 22.0, 786.0, w - 44.0, glowing_thumb=True),
        Text("G Footer Track", 22.0, 814.0, f"{DEMO_TRACK} — {DEMO_ARTIST} · {DEMO_ALBUM}", font_size=11.5, color="#e8f5ff", font_weight="SemiBold", width=460.0),
        # 4-orb WMP circular jewel cluster: Shuffle | Prev | Pause (66px) | Stop | Next | Loop
        _make_gloss_button("G Shuffle", 536.0, 814.0, 118.0, 28.0, "Shuffle: Off", variant="sapphire", radius=14.0, font_size=10.8),
        _make_wmp_orb("G Prev Orb", 700.0, 828.0, 18.0, "prev", primary=False, glow=False),
        _make_wmp_orb("G Pause Orb", 768.0, 824.0, 33.0, "pause", primary=True, glow=True, icon_size=21.0),
        _make_wmp_orb("G Stop Orb", 836.0, 828.0, 18.0, "stop_square", primary=False, glow=False, icon_size=12.0),
        _make_wmp_orb("G Next Orb", 888.0, 828.0, 18.0, "next", primary=False, glow=False),
        _make_gloss_button("G Loop", 922.0, 814.0, 118.0, 28.0, "Loop: Off", variant="sapphire", radius=14.0, font_size=10.8),
        Text("G Time", w - 130.0, 814.0, DEMO_TIME, font_size=11.2, color="#dceffa", align="right", width=108.0),
        _make_volume_slider("G Volume", w - 252.0, 840.0, 230.0, level=0.80),
        _make_taskbar_strip("G Taskbar", 0.0, 874.0, w),
    ]
    return Artboard(
        slug=SLUGS["G"],
        name="Concept G - WMP visualization",
        width=w,
        height=h,
        fill="#040f1c",
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept H — Aero glass (31h-concept-h-aero-glass)
# ---------------------------------------------------------------------------

def _build_concept_h() -> Artboard:
    w, h = 1600.0, 900.0
    fw, fh = 1504.0, 876.0
    fx, fy = 48.0, 12.0

    # Procedural blurred aurora-teal + warm golden-amber sunset desktop wallpaper
    wallpaper = Group(
        "H Desktop Wallpaper",
        0,
        0,
        [
            Rect(
                "H Sky",
                0,
                0,
                w,
                h,
                fill=LinearGradient(
                    135.0,
                    [
                        GradientStop(0.0, "#1d5d7a"),
                        GradientStop(0.45, "#0d354f"),
                        GradientStop(1.0, "#12293d"),
                    ],
                ),
            ),
            # Aurora teal glow curtains
            Rect(
                "H Aurora Left",
                0,
                0,
                w,
                h,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#50f2d2", 0.58),
                        GradientStop(0.45, "#1ea6a6", 0.28),
                        GradientStop(1.0, "#0d354f", 0.0),
                    ],
                    cx=0.14,
                    cy=0.22,
                    r=0.45,
                ),
            ),
            Rect(
                "H Aurora Top",
                0,
                0,
                w,
                h,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#6ee8ff", 0.50),
                        GradientStop(1.0, "#0d354f", 0.0),
                    ],
                    cx=0.58,
                    cy=0.04,
                    r=0.38,
                ),
            ),
            # Warm golden-amber sunset horizon glow at bottom edges
            Rect(
                "H Sunset Left",
                0,
                0,
                w,
                h,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#ffb452", 0.65),
                        GradientStop(0.45, "#e0723a", 0.30),
                        GradientStop(1.0, "#12293d", 0.0),
                    ],
                    cx=0.02,
                    cy=0.72,
                    r=0.26,
                ),
            ),
            Rect(
                "H Sunset Right",
                0,
                0,
                w,
                h,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#ffc25a", 0.68),
                        GradientStop(0.46, "#de6e38", 0.32),
                        GradientStop(1.0, "#12293d", 0.0),
                    ],
                    cx=0.98,
                    cy=0.72,
                    r=0.28,
                ),
            ),
        ],
        blur=Blur(amount=24.0, background=False),
    )

    # Inner floating Windows 7 / Vista DWM Aero Glass window (1504x876 @ x=48, y=12)
    iw = fw - 28.0
    win_children: list[Any] = [
        # Frosted DWM glass frame body with backdrop blur
        Rect(
            "H Frame Body",
            0,
            0,
            fw,
            fh,
            fill=LinearGradient(
                160.0,
                [
                    GradientStop(0.0, "#5ba2cc", 0.44),
                    GradientStop(0.42, "#1c4a6b", 0.56),
                    GradientStop(1.0, "#0b2236", 0.68),
                ],
            ),
            stroke="#c8ebff",
            stroke_width=1.4,
            radius=9.0,
            blur=Blur(amount=14.0, brightness=3.0, fill_opacity=0.68, background=True),
            shadow=DropShadow(0.0, 12.0, 32.0, "#000000", 0.62),
        ),
        # Double outer dark hairline rim
        Rect("H Outer Rim", -1.0, -1.0, fw + 2.0, fh + 2.0, fill=None, stroke="#0a1f30", stroke_width=1.0, radius=10.0),
        # Diagonal glass reflection streaks across DWM frame
        Path("H Streak 1", 80, 0, f"M 0 0 L 220 0 L 60 {fh} L 0 {fh} Z", width=220, height=fh, viewbox_w=220, viewbox_h=fh, fill="#ffffff", opacity=0.05),
        Path("H Streak 2", 820, 0, f"M 110 0 L 300 0 L 120 {fh} L 0 {fh} Z", width=300, height=fh, viewbox_w=300, viewbox_h=fh, fill="#d4f2ff", opacity=0.045),
        # Title bar caption
        ImageRect("H Caption Icon", 14.0, 7.0, 16.0, 16.0, APP_LOGO_PATH, radius=3.0),
        Text(
            "H Caption Text",
            36.0,
            6.5,
            "Aero glass — 7ZLAF Studio (Concept-only DWM frame)",
            font_size=11.0,
            color="#f0f9ff",
            font_weight="SemiBold",
            width=520.0,
        ),
        _make_switcher_ah("H Switcher", fw - 314.0, 4.0, "H"),
        _make_vista_caption_buttons("H Caption Btns", fw - 106.0, 0.0, glass=True),
        # Row 1 Header inside Aero Glass frame
        ImageRect("H App Logo", 16.0, 37.0, 28.0, 28.0, APP_LOGO_PATH, radius=6.0),
        Text("H Brand", 52.0, 38.0, "7ZLAF Studio", font_size=18.0, color="#ffffff", font_weight="Bold", width=132.0),
        Text("H Version", 186.0, 44.0, APP_VERSION, font_size=10.5, color="#cce7f8", width=96.0),
        Text("H Tagline", 286.0, 44.0, TAGLINE, font_size=10.6, color="#d8eefc", width=390.0),
        _make_gloss_button("H Settings", 704.0, 37.0, 108.0, 28.0, "Settings", icon_name="settings", variant="glass_pill", radius=14.0, font_size=11.0, link_to=LINK_SETTINGS),
        # Row 2 Aero pill tabs
        _make_header_row2_tabs("H Tabs", 16.0, 78.0, iw, pill=True),
        # Rounded pill-shaped Aero glass sidebar
        _make_sidebar("H Sidebar", 14.0, 118.0, 180.0, 614.0, pill_nav=True, glass=True),
        Text("H Page Title", 210.0, 118.0, "Music player", font_size=21.0, color="#ffffff", font_weight="SemiBold", width=280.0),
        Text("H Page Sub", 210.0, 144.0, "A place for your music collection", font_size=11.0, color="#c8e4f7", width=360.0),
        # Glass center cards
        _make_hero_card("H Hero", 208.0, 168.0, 886.0, 154.0, sheen_mode="diagonal", btn_variant="glass_pill", glass=True),
        _make_cd_card("H CD", 208.0, 334.0, 886.0, 162.0, sheen_mode="diagonal", btn_variant="glass_pill", glass=True),
        _make_visualizer_card("H Viz", 208.0, 508.0, 886.0, 224.0, sheen_mode="diagonal", glass=True),
        # Right rail inside Aero Glass window
        _make_right_rail("H Right", 1106.0, 118.0, 384.0, 614.0, glass=True, btn_variant="glass_pill"),
        # Bottom Aero Glass transport dock with sculpted Sonic-ring elliptical cradle
        Rect(
            "H Dock BG",
            10.0,
            736.0,
            fw - 20.0,
            114.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#24587e", 0.56),
                    GradientStop(0.45, "#0d2942", 0.68),
                    GradientStop(1.0, "#051422", 0.78),
                ],
            ),
            stroke="#8cccf2",
            stroke_width=1.0,
            radius=10.0,
        ),
        _make_mode_pills("H Mode Pills", 22.0, 742.0),
        Text("H Scrubber Caption", 282.0, 746.0, f"{DEMO_TRACK_SHORT} · {DEMO_ALBUM} (v6 Gapless Edition)", font_size=10.6, color="#b8dcf5", width=360.0),
        _make_wmp_seekbar("H Seekbar", 22.0, 762.0, fw - 44.0, glowing_thumb=True),
        Text("H Footer Track", 22.0, 804.0, f"{DEMO_TRACK} — {DEMO_ARTIST} · {DEMO_ALBUM}", font_size=11.0, color="#ebf6ff", font_weight="SemiBold", width=380.0),
        # Sculpted recessed elliptical glass Sonic-ring cradle around Pause/Prev/Next
        Rect(
            "H Sonic Cradle Outer",
            fw / 2.0 - 134.0,
            778.0,
            268.0,
            66.0,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#75c6f2", 0.24),
                    GradientStop(0.5, "#0b243b", 0.58),
                    GradientStop(1.0, "#2ca8ea", 0.34),
                ],
            ),
            stroke="#9be2ff",
            stroke_width=1.1,
            radius=33.0,
        ),
        Rect(
            "H Sonic Cradle Inner",
            fw / 2.0 - 114.0,
            783.0,
            228.0,
            56.0,
            fill="#071e33",
            fill_alpha=0.58,
            stroke="#6cc6f5",
            stroke_width=0.9,
            radius=28.0,
        ),
        # 0:10 / 0:27 positioned JUST LEFT of Shuffle: Off per spec
        Text("H Time", 412.0, 804.0, DEMO_TIME, font_size=10.8, color="#e6f5ff", align="right", width=76.0),
        _make_gloss_button("H Shuffle", 498.0, 797.0, 106.0, 28.0, "Shuffle: Off", variant="glass_pill", radius=14.0, font_size=10.6),
        _make_wmp_orb("H Prev Orb", fw / 2.0 - 66.0, 811.0, 18.0, "prev", primary=False, glow=False),
        _make_wmp_orb("H Pause Orb", fw / 2.0, 811.0, 32.0, "pause", primary=True, glow=True, icon_size=20.0),
        _make_wmp_orb("H Next Orb", fw / 2.0 + 66.0, 811.0, 18.0, "next", primary=False, glow=False),
        _make_gloss_button("H Loop", 900.0, 797.0, 106.0, 28.0, "Loop: Off", variant="glass_pill", radius=14.0, font_size=10.6),
        _make_volume_slider("H Volume", fw - 246.0, 802.0, 222.0, level=0.80),
        _make_taskbar_strip("H Taskbar", 0.0, fh - 26.0, fw, radius=9.0),
    ]

    return Artboard(
        slug=SLUGS["H"],
        name="Concept H - Aero glass",
        width=w,
        height=h,
        fill="#0d354f",
        children=[wallpaper, Group("H Aero Glass Window", fx, fy, win_children)],
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Public entrypoint
# ---------------------------------------------------------------------------

def build_desktop_wmp_concept_artboards() -> list[Artboard]:
    """Build and return the 4 WMP11 & Aero Glass concept artboards (E-H)."""
    return [
        _build_concept_e(),
        _build_concept_f(),
        _build_concept_g(),
        _build_concept_h(),
    ]
