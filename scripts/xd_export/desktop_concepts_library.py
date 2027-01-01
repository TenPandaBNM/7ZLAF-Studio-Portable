"""Concept I & J Library-main UI layout artboards for the 7ZLAF Studio XD export.

Exported by `build_desktop_library_concept_artboards()` (2 artboards, 1600x900,
category "06 - UI Layout Concepts"):
  - 31i-concept-i-library-main-wmp11-gloss ("Concept I - Library main (WMP11 gloss)")
  - 31j-concept-j-library-clean            ("Concept J - Library clean")

Every visual element is constructed natively from Adobe XD scenegraph primitives
(Rect, ImageRect, Circle, Line, Path, Text, Group) using the real project logo
and Lossless Horizons cover art assets. Reference mockup screenshots are never
embedded.
"""

from __future__ import annotations

import math
from typing import Any

from .desktop_concepts import (
    APP_VERSION,
    CATEGORY_CONCEPTS,
    DEMO_ALBUM,
    DEMO_ARTIST,
    DEMO_CODEC,
    DEMO_DEVICE,
    DEMO_FORMAT,
    DEMO_PROGRESS,
    DEMO_TIME,
    DEMO_TRACK,
    DEMO_TRACK_COUNT,
    DEMO_TRACK_SHORT,
    LOSSLESS_HORIZONS_ROWS,
    TAGLINE,
    _procedural_cover_analog_dreams,
    _procedural_cover_midnight_static,
    _procedural_cover_northern_signal,
    _procedural_cover_velvet_circuit,
)
from .desktop_concepts_wmp import (
    LINK_BATCH_CONVERTER,
    LINK_CD_RIPPER,
    LINK_FULLSCREEN,
    LINK_LIGHT_THEME,
    LINK_METADATA,
    LINK_MINI_PLAYER,
    LINK_MIN_WINDOW,
    LINK_QUEUE,
    LINK_SETTINGS,
    LINK_SETTINGS_CD,
    LINK_SINGLE_TRACK,
    _make_concept_badge,
    _make_gloss_button,
    _make_gloss_panel,
    _make_light_flare,
    _make_mode_pills,
    _make_vista_caption_buttons,
    _make_volume_slider,
    _make_wmp_orb,
    _make_wmp_seekbar,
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

# ---------------------------------------------------------------------------
# Concept slugs (A..J) and shared constants
# ---------------------------------------------------------------------------

ESCAPE_TARGET = "01-music-player-dark"

CONCEPT_SLUGS_AJ: dict[str, str] = {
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

LIBRARY_SIDEBAR_ITEMS: list[tuple[str, str, str | None]] = [
    ("Library", "music_player", None),
    ("Queue", "play_queue", LINK_QUEUE),
    ("CD ripper", "cd_ripper", LINK_CD_RIPPER),
    ("Single track", "single_track", LINK_SINGLE_TRACK),
    ("Batch converter", "batch_converter", LINK_BATCH_CONVERTER),
    ("Metadata", "metadata", LINK_METADATA),
]

# Concept-only 5-album sample shelf
_ALBUM_CARDS: list[tuple[str, str, str, str]] = [
    ("Lossless Horizons", "7ZLAF Studio Ensemble", "2024 · 6 tracks · 7ZLAF v6", "demo"),
    ("Midnight Static", "Various Artists", "2023 · 12 tracks · FLAC", "midnight"),
    ("Velvet Circuit", "Lumen Fields", "2024 · 8 tracks · 7ZLAF v6", "velvet"),
    ("Analog Dreams", "Neon Coast", "2022 · 10 tracks · WAV", "analog"),
    ("Northern Signal", "Auralis", "2023 · 9 tracks · FLAC", "northern"),
]

# WMP11 dark-sapphire palette
_WHITE = "#f4faff"
_TEXT = "#dff0fc"
_MUTED = "#9dc2de"
_DIM = "#759cb8"
_CYAN = "#74d2ff"
_CYAN_BRIGHT = "#5ed2ff"
_GREEN_OK = "#5ce09e"


# ---------------------------------------------------------------------------
# Local 190x24 switcher covering b5 | A..J (zero race with sibling modules)
# ---------------------------------------------------------------------------

def _make_switcher_aj(name: str, x: float, y: float, active_key: str) -> Group:
    """Compact 190x24 two-row glossy switcher: row1 b5 + A..J, row2 K..R, U, V, Btn."""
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
            stroke_width=0.7,
            opacity=0.45,
        ),
    ]

    def _add_row(row_keys: tuple[str, ...], start_x: float, row_y: float, seg_h: float, is_row1: bool) -> None:
        cur_x = start_x
        for idx, key in enumerate(row_keys):
            if is_row1 and key == "b5":
                seg_w = 18.4
                step_gap = 1.0
            elif not is_row1 and key == "Btn":
                seg_w = 20.6
                step_gap = 0.0
            else:
                seg_w = 15.6
                step_gap = 0.8
            is_active = key == active_key
            seg_target = None if is_active else CONCEPT_SLUGS_AJ[key]
            seg_children: list[Any] = []
            if is_active:
                seg_children.append(
                    Rect(
                        f"{name} {key} Active BG",
                        0,
                        0,
                        seg_w,
                        seg_h,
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
                        shadow=DropShadow(0.0, 0.0, 4.0, "#3db8ff", 0.50),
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
                        seg_h,
                        fill="#ffffff",
                        fill_alpha=0.05,
                        radius=3.5,
                    )
                )
                fg = "#b6d8f0"
                wt = "SemiBold" if key == "b5" else "Regular"
            seg_children.append(
                Text(
                    f"{name} {key} Label",
                    0.0,
                    0.5,
                    key,
                    font_size=7.1,
                    color=fg,
                    font_weight=wt,
                    align="center",
                    width=seg_w,
                )
            )
            children.append(Group(f"{name} Seg {key}", cur_x, row_y, seg_children, link_to=seg_target))
            cur_x += seg_w
            if idx < len(row_keys) - 1:
                cur_x += step_gap

    _add_row(("b5", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J"), 2.8, 1.5, 9.8, True)
    _add_row(("K", "L", "M", "N", "O", "P", "Q", "R", "U", "V", "Btn"), 2.8, 12.6, 9.8, False)
    return Group(name, x, y, children)


# ---------------------------------------------------------------------------
# Shared WMP11 glossy vector primitives for Concepts I & J
# ---------------------------------------------------------------------------

def _wmp11_backdrop(name: str, w: float, h: float) -> list[Any]:
    return [
        Rect(
            f"{name} Base BG",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                145.0,
                [
                    GradientStop(0.0, "#04101f"),
                    GradientStop(0.32, "#0c3357"),
                    GradientStop(0.68, "#071f38"),
                    GradientStop(1.0, "#030c17"),
                ],
            ),
        ),
        Rect(
            f"{name} Top Aurora",
            0,
            0,
            w,
            h,
            fill=RadialGradient(
                [
                    GradientStop(0.0, "#2aa8f2", 0.36),
                    GradientStop(0.50, "#0d4a7a", 0.14),
                    GradientStop(1.0, "#04101f", 0.0),
                ],
                cx=0.46,
                cy=0.10,
                r=0.58,
            ),
        ),
        Rect(
            f"{name} Bottom Pool",
            0,
            0,
            w,
            h,
            fill=RadialGradient(
                [
                    GradientStop(0.0, "#26b6ff", 0.26),
                    GradientStop(1.0, "#030c17", 0.0),
                ],
                cx=0.50,
                cy=0.92,
                r=0.38,
            ),
        ),
        Path(
            f"{name} Ray Left",
            0,
            0,
            "M 0 0 L 420 0 L 110 900 L 0 900 Z",
            width=420,
            height=900,
            viewbox_w=420,
            viewbox_h=900,
            fill="#8ed7ff",
            opacity=0.04,
        ),
        Path(
            f"{name} Ray Right",
            700,
            0,
            "M 180 0 L 440 0 L 140 900 L 0 900 Z",
            width=440,
            height=900,
            viewbox_w=440,
            viewbox_h=900,
            fill="#c4efff",
            opacity=0.035,
        ),
    ]


def _make_heart(name: str, x: float, y: float, size: float = 14.0, *, filled: bool = False) -> Group:
    """Native vector heart glyph for the Concept-only favourites column."""
    d = "M 12 21.35 L 10.55 20.03 C 5.4 15.36 2 12.28 2 8.5 C 2 5.42 4.42 3 7.5 3 C 9.24 3 10.91 3.81 12 5.09 C 13.09 3.81 14.76 3 16.5 3 C 19.58 3 22 5.42 22 8.5 C 22 12.28 18.6 15.36 13.45 20.04 L 12 21.35 Z"
    return Group(
        name,
        x,
        y,
        [
            Path(
                f"{name} Shape",
                0,
                0,
                d,
                width=size,
                height=size,
                viewbox_w=24.0,
                viewbox_h=24.0,
                fill="#3ec8ff" if filled else None,
                stroke="#9be8ff" if filled else "#7da6c4",
                stroke_width=1.4 if filled else 1.5,
            )
        ],
        shadow=DropShadow(0.0, 0.0, 8.0, "#2cc0ff", 0.55) if filled else None,
    )


def _make_mini_eq(name: str, x: float, y: float, h: float = 14.0, color: str = "#7be0ff") -> Group:
    bars = (0.45, 0.94, 0.60, 0.82)
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} B{i}", i * 3.8, h - h * f, 2.5, h * f, fill=color, radius=1.0)
            for i, f in enumerate(bars)
        ],
    )


def _make_grid_list_toggle(name: str, x: float, y: float, w: float = 78.0, h: float = 32.0) -> Group:
    """Glossy Grid | List view toggle (active Grid highlighted in WMP11 blue)."""
    half = (w - 6.0) / 2.0
    children: list[Any] = [
        Rect(
            f"{name} Shell",
            0,
            0,
            w,
            h,
            fill=LinearGradient(180.0, [GradientStop(0.0, "#1d3d59"), GradientStop(1.0, "#0b1f33")]),
            stroke="#5a9bc4",
            stroke_width=0.9,
            radius=6.0,
        ),
        Rect(
            f"{name} Grid Active",
            2.5,
            2.5,
            half,
            h - 5.0,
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
            stroke_width=0.7,
            radius=4.5,
            shadow=DropShadow(0.0, 0.0, 8.0, "#38b6ff", 0.45),
        ),
    ]
    # 2x2 grid squares
    gx = 2.5 + (half - 12.0) / 2.0
    gy = (h - 12.0) / 2.0
    for r in range(2):
        for c in range(2):
            children.append(Rect(f"{name} G{r}{c}", gx + c * 7.0, gy + r * 7.0, 5.0, 5.0, fill="#ffffff", radius=1.0))
    # 3 list lines
    lx = 3.5 + half + (half - 14.0) / 2.0
    ly = (h - 11.0) / 2.0
    for i in range(3):
        children.append(Rect(f"{name} L{i}", lx, ly + i * 4.5, 14.0, 2.0, fill="#b9dbf2", radius=1.0))
    return Group(name, x, y, children)


def _make_search_box(name: str, x: float, y: float, w: float, h: float = 32.0) -> Group:
    """Sunken dark-glass Library search input explicitly marked Concept-only."""
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Well",
                0,
                0,
                w,
                h,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#081726", 0.94),
                        GradientStop(1.0, "#10283f", 0.92),
                    ],
                ),
                stroke="#4d86ad",
                stroke_width=0.95,
                radius=6.0,
            ),
            Line(f"{name} Inner Top", 8.0, 1.0, w - 8.0, 1.0, stroke="#030a12", stroke_width=0.9, opacity=0.8),
            make_icon("search", 10.0, (h - 14.0) / 2.0, size=14.0, color="#9bc8e6"),
            Text(
                f"{name} Placeholder",
                30.0,
                (h - 11.0) / 2.0 - 0.8,
                "Search library (Concept-only)",
                font_size=10.8,
                color="#8fb6d1",
                width=w - 40.0,
            ),
        ],
    )


def _make_sym_waveform(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    num_bars: int = 72,
    progress: float = DEMO_PROGRESS,
    seed: int = 11,
) -> Group:
    """Symmetric luminous cyan vector waveform scrubber."""
    children: list[Any] = []
    step = w / float(num_bars)
    bar_w = max(1.6, step * 0.56)
    mid_y = h / 2.0
    played_grad = LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#b8eeff"),
            GradientStop(0.5, "#3cb8f5"),
            GradientStop(1.0, "#9be8ff"),
        ],
    )
    for i in range(num_bars):
        t = i / max(1, num_bars - 1)
        amp = (
            0.28
            + 0.44 * abs(math.sin(t * 15.0 + seed * 0.6))
            + 0.25 * abs(math.cos(t * 33.0 - seed * 0.4))
        )
        env = 0.45 + 0.55 * math.sin(min(1.0, max(0.0, t)) * math.pi)
        amp = max(0.12, min(0.95, amp * (0.62 + 0.38 * env)))
        played = t <= progress
        bh = max(4.0, h * amp)
        children.append(
            Rect(
                f"{name} B{i}",
                i * step + (step - bar_w) / 2.0,
                mid_y - bh / 2.0,
                bar_w,
                bh,
                fill=played_grad if played else "#345b75",
                fill_alpha=0.96 if played else 0.56,
                radius=bar_w / 2.0,
            )
        )
    px = w * progress
    children.extend(
        [
            Line(f"{name} Head", px, 0.0, px, h, stroke="#b8f0ff", stroke_width=1.4, opacity=0.9),
            Circle(
                f"{name} Glow",
                px,
                mid_y,
                11.0,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, "#c8f6ff", 0.72),
                        GradientStop(0.45, "#38beff", 0.32),
                        GradientStop(1.0, "#1078c8", 0.0),
                    ]
                ),
                blur=Blur(amount=4.0, background=False),
            ),
            Circle(
                f"{name} Thumb",
                px,
                mid_y,
                5.4,
                fill="#ffffff",
                stroke="#4cc4ff",
                stroke_width=1.8,
            ),
        ]
    )
    return Group(name, x, y, children)


def _make_library_sidebar(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    *,
    settings_rel_y: float,
) -> Group:
    """Single canonical left sidebar: brand lockup, 6 nav items, Settings, 4-line build card."""
    children: list[Any] = [
        _make_gloss_panel(
            f"{name} Panel",
            0,
            0,
            w,
            h,
            radius=9.0,
            fill_top="#16354f",
            fill_bot="#081624",
            fill_alpha=0.84,
            border="#508eb8",
            sheen_mode="horizontal",
            sheen_alpha=0.20,
        ),
        # Brand lockup matching mockups: glowing logo emblem + stacked wordmark + caption
        Circle(
            f"{name} Logo Glow",
            48.0,
            46.0,
            30.0,
            fill=RadialGradient(
                [
                    GradientStop(0.0, "#4ecbff", 0.44),
                    GradientStop(0.65, "#1992e6", 0.16),
                    GradientStop(1.0, "#081624", 0.0),
                ]
            ),
            blur=Blur(amount=7.0, background=False),
        ),
        ImageRect(f"{name} Logo", 22.0, 20.0, 52.0, 52.0, APP_LOGO_PATH, radius=26.0, stroke="#7fd8ff", stroke_width=1.2),
        Text(f"{name} Brand Top", 82.0, 23.0, "7ZLAF", font_size=18.0, color=_WHITE, font_weight="Bold", width=w - 92.0),
        Text(f"{name} Brand Sub", 82.0, 44.0, "Studio", font_size=15.5, color="#b8dcf2", font_weight="SemiBold", width=w - 92.0),
        Text(
            f"{name} Brand Tag",
            12.0,
            80.0,
            "LOSSLESS MUSIC",
            font_size=8.6,
            color="#8bb8d6",
            font_weight="SemiBold",
            align="center",
            width=w - 24.0,
        ),
    ]

    nav_y = 108.0
    nav_h = 36.0
    nav_gap = 7.0
    for idx, (label, icon_name, link) in enumerate(LIBRARY_SIDEBAR_ITEMS):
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
                                GradientStop(0.0, "#78d5ff"),
                                GradientStop(0.47, "#2794e2"),
                                GradientStop(0.50, "#0b65b5"),
                                GradientStop(1.0, "#1c8ae0"),
                            ],
                        ),
                        stroke="#c4ecff",
                        stroke_width=1.0,
                        radius=7.0,
                        shadow=DropShadow(0.0, 0.0, 14.0, "#38b8ff", 0.56),
                    ),
                    Line(
                        f"{name} Nav Active Rim",
                        8.0,
                        1.2,
                        w - 28.0,
                        1.2,
                        stroke="#ebfbff",
                        stroke_width=0.9,
                        opacity=0.78,
                    ),
                ]
            )
            fg = "#ffffff"
            wt = "SemiBold"
        else:
            fg = "#c9e2f5"
            wt = "Regular"

        row_children.append(make_icon(icon_name, 12.0, (nav_h - 16.0) / 2.0, size=16.0, color=fg))
        row_children.append(
            Text(
                f"{name} Nav Text {idx}",
                36.0,
                10.2,
                label,
                font_size=11.8,
                color=fg,
                font_weight=wt,
                width=w - 64.0,
            )
        )
        children.append(Group(f"{name} Item {label}", 10.0, ny, row_children, link_to=link))

    # Single canonical Settings link (lower sidebar, y > 500, x < 240)
    children.append(
        Group(
            f"{name} Settings Row",
            10.0,
            settings_rel_y,
            [
                Rect(
                    f"{name} Settings Hit",
                    0,
                    0,
                    w - 20.0,
                    34.0,
                    fill="#ffffff",
                    fill_alpha=0.03,
                    radius=6.0,
                ),
                make_icon("settings", 12.0, 9.0, size=16.0, color="#c8e3f6"),
                Text(
                    f"{name} Settings Label",
                    36.0,
                    9.2,
                    "Settings",
                    font_size=11.8,
                    color="#d8ecf9",
                    width=w - 64.0,
                ),
            ],
            link_to=LINK_SETTINGS,
        )
    )

    # Bottom 4-line wrapped build status card (every line <= 156px)
    card_h = 92.0
    card_w = w - 20.0
    card_y = h - card_h - 12.0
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
                            GradientStop(0.0, "#122b42", 0.78),
                            GradientStop(1.0, "#081624", 0.88),
                        ],
                    ),
                    stroke="#487ea3",
                    stroke_width=0.9,
                    radius=8.0,
                ),
                Text(
                    f"{name} Build L1",
                    10.0,
                    10.0,
                    "Native C11/C++23 build",
                    font_size=9.5,
                    color="#d8ecf9",
                    font_weight="SemiBold",
                    width=min(156.0, card_w - 20.0),
                ),
                Text(f"{name} Build L2", 10.0, 27.0, "Playback & direct CD", font_size=9.2, color=_MUTED, width=min(156.0, card_w - 20.0)),
                Text(f"{name} Build L3", 10.0, 43.0, "CTDB verify & repair", font_size=9.2, color=_MUTED, width=min(156.0, card_w - 20.0)),
                Text(f"{name} Build L4", 10.0, 59.0, "Tags & diagnostics ready", font_size=9.2, color=_MUTED, width=min(156.0, card_w - 20.0)),
                Circle(f"{name} Build Dot Halo", 14.0, 81.0, 5.0, fill="#3ec8ff", fill_alpha=0.28),
                Circle(f"{name} Build Dot", 14.0, 81.0, 2.6, fill="#7fe2ff"),
            ],
        )
    )
    return Group(name, x, y, children)


def _make_album_cover(name: str, key: str, w: float, h: float) -> Group:
    if key == "demo":
        return Group(
            name,
            0,
            0,
            [
                ImageRect(f"{name} Demo Art", 0, 0, w, h, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=8.0),
            ],
        )
    if key == "midnight":
        return _procedural_cover_midnight_static(name, w, h)
    if key == "velvet":
        return _procedural_cover_velvet_circuit(name, w, h)
    if key == "analog":
        return _procedural_cover_analog_dreams(name, w, h)
    return _procedural_cover_northern_signal(name, w, h)


def _make_album_carousel(
    name: str,
    x: float,
    y: float,
    total_w: float,
    card_h: float,
    art_h: float,
    gap: float,
) -> Group:
    """5-album cover shelf with selected glow frame and Concept-only tags."""
    card_w = (total_w - 4.0 * gap) / 5.0
    children: list[Any] = []
    for idx, (title, artist, meta, art_key) in enumerate(_ALBUM_CARDS):
        cx = idx * (card_w + gap)
        selected = idx == 0
        c_children: list[Any] = []
        if selected:
            c_children.extend(
                [
                    Rect(
                        f"{name} Sel Outer",
                        -4.0,
                        -4.0,
                        card_w + 8.0,
                        card_h + 8.0,
                        fill="#1d7ac2",
                        fill_alpha=0.14,
                        stroke="#7be0ff",
                        stroke_width=1.4,
                        radius=12.0,
                        shadow=DropShadow(0.0, 0.0, 16.0, "#38b8ff", 0.45),
                    ),
                    Rect(
                        f"{name} Sel Inner",
                        0.0,
                        0.0,
                        card_w,
                        card_h,
                        fill=LinearGradient(180.0, [GradientStop(0.0, "#1c4a70", 0.72), GradientStop(1.0, "#0b2238", 0.86)]),
                        stroke="#a8e8ff",
                        stroke_width=1.1,
                        radius=10.0,
                    ),
                ]
            )
            pad = 6.0
        else:
            pad = 0.0
        aw = card_w - 2.0 * pad
        ah = art_h - pad
        c_children.append(Group(f"{name} Art {idx}", pad, pad, [_make_album_cover(f"{name} Cov {idx}", art_key, aw, ah)]))
        c_children.append(
            Rect(
                f"{name} Art Border {idx}",
                pad,
                pad,
                aw,
                ah,
                fill=None,
                stroke="#9be4ff" if selected else "#4b7da1",
                stroke_width=1.0 if selected else 0.8,
                radius=8.0,
            )
        )
        if selected:
            # "Selected" pill top-right + circular play badge bottom-right
            c_children.append(
                Rect(
                    f"{name} Sel Pill",
                    pad + aw - 62.0,
                    pad + 6.0,
                    56.0,
                    18.0,
                    fill=LinearGradient(180.0, [GradientStop(0.0, "#3aa8eb"), GradientStop(1.0, "#0f5ea6")]),
                    stroke="#c2efff",
                    stroke_width=0.7,
                    radius=9.0,
                )
            )
            c_children.append(
                Text(
                    f"{name} Sel Text",
                    pad + aw - 62.0,
                    pad + 8.6,
                    "Selected",
                    font_size=8.6,
                    color="#ffffff",
                    font_weight="SemiBold",
                    align="center",
                    width=56.0,
                )
            )
            px = pad + aw - 22.0
            py = pad + ah - 22.0
            c_children.append(
                Circle(
                    f"{name} Play Badge BG",
                    px,
                    py,
                    14.0,
                    fill="#081a2d",
                    fill_alpha=0.80,
                    stroke="#9be8ff",
                    stroke_width=1.0,
                )
            )
            c_children.append(make_icon("play", px - 5.5, py - 6.0, size=12.0, color="#ffffff"))
        else:
            # Explicit Concept-only corner tag on procedural placeholder albums
            c_children.append(
                Rect(
                    f"{name} CO Pill {idx}",
                    pad + aw - 72.0,
                    pad + 6.0,
                    66.0,
                    16.0,
                    fill="#081a2b",
                    fill_alpha=0.78,
                    stroke="#6bb4de",
                    stroke_width=0.6,
                    radius=8.0,
                )
            )
            c_children.append(
                Text(
                    f"{name} CO Text {idx}",
                    pad + aw - 72.0,
                    pad + 8.2,
                    "Concept-only",
                    font_size=7.6,
                    color="#bde6ff",
                    align="center",
                    width=66.0,
                )
            )

        ty = art_h + (8.0 if selected else 10.0)
        c_children.append(
            Text(
                f"{name} Title {idx}",
                pad + 2.0,
                ty,
                title,
                font_size=12.0,
                color=_WHITE,
                font_weight="SemiBold",
                width=aw - 4.0,
            )
        )
        c_children.append(
            Text(
                f"{name} Artist {idx}",
                pad + 2.0,
                ty + 17.0,
                artist,
                font_size=10.2,
                color="#c0dcf0",
                width=aw - 4.0,
            )
        )
        c_children.append(
            Text(
                f"{name} Meta {idx}",
                pad + 2.0,
                ty + 33.0,
                meta,
                font_size=9.2,
                color=_MUTED,
                width=aw - 4.0,
            )
        )
        children.append(Group(f"{name} Card {idx}", cx, 0.0, c_children))
    return Group(name, x, y, children)


def _make_transport_mode_btn(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    label: str,
    icon_name: str,
    link_to: str,
) -> Group:
    """Tall glossy square dock button for the single Mini player / Full screen pair."""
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
                h,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#386b94", 0.85),
                        GradientStop(0.47, "#1a4266", 0.90),
                        GradientStop(0.50, "#0b243d", 0.94),
                        GradientStop(1.0, "#153d60", 0.92),
                    ],
                ),
                stroke="#6cb0db",
                stroke_width=0.95,
                radius=8.0,
                shadow=DropShadow(0.0, 2.0, 6.0, "#000000", 0.35),
            ),
            Rect(
                f"{name} Gloss",
                1.2,
                1.0,
                w - 2.4,
                h * 0.42,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#ffffff", 0.28),
                        GradientStop(1.0, "#d8f2ff", 0.04),
                    ],
                ),
                radius=(7.0, 7.0, 0.0, 0.0),
            ),
            make_icon(icon_name, (w - 18.0) / 2.0, 9.0, size=18.0, color="#eaf6ff"),
            Text(
                f"{name} Label",
                4.0,
                h - 19.0,
                label,
                font_size=10.2,
                color=_TEXT,
                font_weight="Regular",
                align="center",
                width=w - 8.0,
            ),
        ],
        link_to=link_to,
    )


def _make_status_bar(name: str, y: float, w: float) -> Group:
    """Shared 30px bottom status bar grounded to real b5 optical drive state."""
    return Group(
        name,
        0.0,
        y,
        [
            Rect(
                f"{name} BG",
                0,
                0,
                w,
                30.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#0d1f30", 0.95),
                        GradientStop(1.0, "#06101a", 0.98),
                    ],
                ),
            ),
            Line(f"{name} Top Rule", 0, 0.5, w, 0.5, stroke="#467da3", stroke_width=0.7, opacity=0.65),
            Circle(f"{name} Ready Dot", 16.0, 15.0, 4.0, fill=_GREEN_OK),
            Text(f"{name} Ready", 26.0, 8.2, "Ready", font_size=10.0, color=_TEXT, font_weight="SemiBold", width=48.0),
            Line(f"{name} Sep1", 78.0, 8.0, 78.0, 22.0, stroke="#3e6480", stroke_width=0.8),
            Text(f"{name} Drive", 90.0, 8.2, "Found 1 optical drive; monitoring H:", font_size=10.0, color="#c2dcf0", width=230.0),
            Line(f"{name} Sep2", 324.0, 8.0, 324.0, 22.0, stroke="#3e6480", stroke_width=0.8),
            Text(f"{name} CD", 336.0, 8.2, "CD: H: · 7ZLAF v6 · Gapless", font_size=10.0, color="#c2dcf0", width=190.0),
            Line(f"{name} Sep3", 530.0, 8.0, 530.0, 22.0, stroke="#3e6480", stroke_width=0.8),
            Text(
                f"{name} Taskbar",
                542.0,
                8.2,
                "Windows taskbar thumbnail media controls connected.",
                font_size=10.0,
                color="#b6d6ec",
                width=420.0,
            ),
            Text(
                f"{name} Native",
                w - 304.0,
                8.2,
                "✓ Native build · Diagnostics OK",
                font_size=10.0,
                color=_TEXT,
                align="right",
                width=190.0,
            ),
            Line(f"{name} Sep4", w - 102.0, 8.0, w - 102.0, 22.0, stroke="#3e6480", stroke_width=0.8),
            Text(
                f"{name} MinWin",
                w - 92.0,
                8.2,
                "Min 860×620",
                font_size=10.0,
                color=_CYAN,
                align="right",
                width=78.0,
                link_to=LINK_MIN_WINDOW,
            ),
        ],
    )


def _make_tracklist_table(
    name: str,
    x: float,
    y: float,
    w: float,
    row_h: float,
    num_rows: int,
) -> Group:
    """Lossless Horizons tracklist with WMP11 glowing active row 03 & Concept-only hearts."""
    # Proportional column layout inside w
    c_num = 16.0
    c_title = 74.0
    c_dur = w * 0.45
    c_fmt = w * 0.56
    c_rate = w * 0.71
    c_size = w * 0.83
    c_fav = w - 42.0

    children: list[Any] = [
        Rect(f"{name} Header BG", 0, 0, w, 26.0, fill="#0b1f33", fill_alpha=0.58, radius=5.0),
        Text(f"{name} H Num", c_num + 16.0, 6.5, "#", font_size=9.8, color=_MUTED, font_weight="SemiBold", width=36.0),
        Text(f"{name} H Title", c_title, 6.5, "Title", font_size=9.8, color=_MUTED, font_weight="SemiBold", width=160.0),
        Text(f"{name} H Dur", c_dur, 6.5, "Duration", font_size=9.8, color=_MUTED, font_weight="SemiBold", width=72.0),
        Text(f"{name} H Fmt", c_fmt, 6.5, "Format", font_size=9.8, color=_MUTED, font_weight="SemiBold", width=96.0),
        Text(f"{name} H Rate", c_rate, 6.5, "Sample rate", font_size=9.8, color=_MUTED, font_weight="SemiBold", width=96.0),
        Text(f"{name} H Size", c_size, 6.5, "Size", font_size=9.8, color=_MUTED, font_weight="SemiBold", width=72.0),
        _make_heart(f"{name} H Heart", c_fav + 8.0, 6.5, size=13.0, filled=False),
        Line(f"{name} H Rule", 0, 26.5, w, 26.5, stroke="#3f6e8f", stroke_width=0.8, opacity=0.7),
    ]

    for idx in range(min(num_rows, len(LOSSLESS_HORIZONS_ROWS))):
        num_str, title, dur, size_mb = LOSSLESS_HORIZONS_ROWS[idx]
        ry = 28.0 + idx * row_h
        is_active = idx == 2  # Track 03 - Prism Contiguity
        if is_active:
            children.extend(
                [
                    Rect(
                        f"{name} Row Active BG",
                        2.0,
                        ry + 1.0,
                        w - 4.0,
                        row_h - 2.0,
                        fill=LinearGradient(
                            180.0,
                            [
                                GradientStop(0.0, "#46a7eb", 0.90),
                                GradientStop(0.47, "#1a7bc7", 0.92),
                                GradientStop(0.50, "#0d5799", 0.95),
                                GradientStop(1.0, "#1c72ba", 0.92),
                            ],
                        ),
                        stroke="#a8e8ff",
                        stroke_width=1.0,
                        radius=6.0,
                        shadow=DropShadow(0.0, 0.0, 14.0, "#38b8ff", 0.50),
                    ),
                    _make_mini_eq(f"{name} Active EQ", c_num - 4.0, ry + (row_h - 14.0) / 2.0, h=14.0, color="#c8f6ff"),
                    make_icon("volume", c_dur - 30.0, ry + (row_h - 14.0) / 2.0, size=14.0, color="#c8f4ff"),
                ]
            )
            fg = "#ffffff"
            fg_sub = "#e2f5ff"
            wt = "SemiBold"
        else:
            if idx % 2 == 1:
                children.append(Rect(f"{name} Row Alt {idx}", 2.0, ry, w - 4.0, row_h, fill="#122b42", fill_alpha=0.22, radius=3.0))
            children.append(Line(f"{name} Row Rule {idx}", 8.0, ry + row_h, w - 8.0, ry + row_h, stroke="#294c66", stroke_width=0.6, opacity=0.55))
            fg = _TEXT
            fg_sub = "#b9d8ed"
            wt = "Regular"

        ty = ry + (row_h - 11.5) / 2.0 - 0.5
        children.extend(
            [
                Text(f"{name} R{idx} Num", c_num + 16.0, ty, num_str, font_size=10.5, color=fg_sub, font_weight=wt, width=32.0),
                Text(f"{name} R{idx} Title", c_title, ty, title, font_size=11.0, color=fg, font_weight=wt, width=c_dur - c_title - 36.0),
                Text(f"{name} R{idx} Dur", c_dur, ty, dur, font_size=10.5, color=fg_sub, width=64.0),
                # Format pill
                Rect(
                    f"{name} R{idx} Pill BG",
                    c_fmt - 6.0,
                    ry + (row_h - 20.0) / 2.0,
                    78.0,
                    20.0,
                    fill=(
                        LinearGradient(180.0, [GradientStop(0.0, "#4ec4ff"), GradientStop(1.0, "#126eb8")])
                        if is_active
                        else "#0d263b"
                    ),
                    stroke="#c2f0ff" if is_active else "#4c7fa3",
                    stroke_width=0.85,
                    radius=10.0,
                ),
                Text(
                    f"{name} R{idx} Pill Text",
                    c_fmt - 6.0,
                    ry + (row_h - 10.0) / 2.0 - 0.8,
                    DEMO_CODEC,
                    font_size=9.2,
                    color="#ffffff" if is_active else "#c4e2f6",
                    font_weight="SemiBold" if is_active else "Regular",
                    align="center",
                    width=78.0,
                ),
                Text(f"{name} R{idx} Rate", c_rate, ty, "44.1 kHz", font_size=10.5, color=fg_sub, width=82.0),
                Text(f"{name} R{idx} Size", c_size, ty, size_mb, font_size=10.5, color=fg_sub, width=72.0),
                _make_heart(f"{name} R{idx} Heart", c_fav + 8.0, ry + (row_h - 13.0) / 2.0, size=13.0, filled=is_active),
            ]
        )
    return Group(name, x, y, children)


def _make_album_detail_band(name: str, x: float, y: float, w: float, *, wide: bool = False) -> Group:
    """Selected Lossless Horizons detail header with Play album & Add to queue."""
    thumb_sz = 84.0 if wide else 88.0
    btn_w = 144.0 if wide else 132.0
    btn_gap = 10.0
    right_x = w - (btn_w * 2.0 + btn_gap)
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Thumb Frame",
                0.0,
                4.0,
                thumb_sz + 4.0,
                thumb_sz + 4.0,
                fill="#07131f",
                stroke="#7fd8ff",
                stroke_width=1.2,
                radius=8.0,
                shadow=DropShadow(0.0, 2.0, 10.0, "#000000", 0.45),
            ),
            ImageRect(f"{name} Thumb", 2.0, 6.0, thumb_sz, thumb_sz, DEMO_COVER_ART_PATH, radius=6.0),
            Text(f"{name} Title", thumb_sz + 18.0, 6.0, DEMO_ALBUM, font_size=20.0, color=_WHITE, font_weight="SemiBold", width=360.0),
            Text(f"{name} Artist", thumb_sz + 18.0, 32.0, DEMO_ARTIST, font_size=12.4, color="#cfe5f5", width=360.0),
            Text(
                f"{name} Specs",
                thumb_sz + 18.0,
                52.0,
                f"2024 · Lossless · {DEMO_CODEC} · {DEMO_FORMAT} · Gapless Album Container",
                font_size=10.0,
                color=_MUTED,
                width=max(260.0, right_x - thumb_sz - 30.0),
            ),
            Text(
                f"{name} Verified",
                thumb_sz + 18.0,
                71.0,
                "✓ Verified artwork & tags",
                font_size=10.2,
                color=_CYAN,
                font_weight="SemiBold",
                width=220.0,
                link_to=LINK_METADATA,
            ),
            # Right stats + buttons
            Text(
                f"{name} Track Count",
                right_x - 20.0,
                6.0,
                f"{DEMO_TRACK_COUNT} · 0:27 total ▾",
                font_size=10.6,
                color=_TEXT,
                align="right",
                width=btn_w * 2.0 + btn_gap + 20.0,
            ),
            Text(
                f"{name} Sort",
                right_x - 20.0,
                25.0,
                "Sort: Track [Concept]",
                font_size=10.0,
                color=_MUTED,
                align="right",
                width=btn_w * 2.0 + btn_gap + 20.0,
            ),
            _make_gloss_button(
                f"{name} Play Album",
                right_x,
                54.0,
                btn_w,
                32.0,
                "Play album",
                icon_name="play",
                variant="active_tab",
                radius=6.0,
                font_size=11.0,
                glow=True,
            ),
            _make_gloss_button(
                f"{name} Add Queue",
                right_x + btn_w + btn_gap,
                54.0,
                btn_w,
                32.0,
                "Add to queue",
                icon_name="play_queue",
                variant="sapphire",
                radius=6.0,
                font_size=11.0,
                link_to=LINK_QUEUE,
            ),
        ],
    )


# ---------------------------------------------------------------------------
# Concept I — Library main (WMP11 gloss) (31i-concept-i-library-main-wmp11-gloss)
# ---------------------------------------------------------------------------

def _build_concept_i() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = _wmp11_backdrop("I", w, h)

    # Row 1: 34px glossy Vista/WMP11 titlebar (NO Settings button)
    children.extend(
        [
            Rect(
                "I Titlebar BG",
                0,
                0,
                w,
                34.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#417ba6", 0.86),
                        GradientStop(0.49, "#1c4a6e", 0.90),
                        GradientStop(0.50, "#0b243d", 0.94),
                        GradientStop(1.0, "#143c5e", 0.94),
                    ],
                ),
            ),
            ImageRect("I App Logo", 12.0, 6.0, 22.0, 22.0, APP_LOGO_PATH, radius=5.0),
            Text("I Brand", 42.0, 7.0, "7ZLAF Studio", font_size=15.0, color="#ffffff", font_weight="Bold", width=108.0),
            Text("I Version", 152.0, 10.0, APP_VERSION, font_size=10.2, color="#b6dbf2", width=72.0),
            Text("I Tagline", 228.0, 10.0, TAGLINE, font_size=10.4, color="#d0e8f8", width=440.0),
            _make_concept_badge("I Badge", 928.0, 7.0, "Concept I · Library main (WMP11 gloss) — Concept-only", width=352.0),
            _make_switcher_aj("I Switcher", 1292.0, 5.0, "I"),
            _make_vista_caption_buttons("I Caption", w - 106.0, 0.0),
            _make_light_flare("I R1 Flare", 0.0, 33.0, w, height=2.0),
        ]
    )

    # Row 2: 52px glossy Library command bar (NO top nav tabs)
    children.extend(
        [
            Rect(
                "I CmdBar BG",
                0,
                34.0,
                w,
                52.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#194366", 0.80),
                        GradientStop(1.0, "#0b2238", 0.88),
                    ],
                ),
            ),
            Text("I Heading", 20.0, 39.0, "Library", font_size=21.0, color=_WHITE, font_weight="SemiBold", width=84.0),
            Path(
                "I Heading Chev",
                98.0,
                47.0,
                "M 0 0 L 6 6 L 0 12",
                width=6.0,
                height=12.0,
                viewbox_w=6.0,
                viewbox_h=12.0,
                stroke="#8ec6e8",
                stroke_width=1.6,
            ),
            Text(
                "I Subtitle",
                20.0,
                65.0,
                "Your music collection — Browse albums, tracks and lossless sources  ·  Concept-only library, search & favourites",
                font_size=10.6,
                color="#b8dcf2",
                width=740.0,
            ),
            _make_search_box("I Search", 1116.0, 44.0, 272.0, 32.0),
            _make_grid_list_toggle("I View Toggle", 1398.0, 44.0, 78.0, 32.0),
            _make_gloss_button("I Add Btn", 1486.0, 44.0, 98.0, 32.0, "Add", icon_name="plus", variant="active_tab", radius=16.0, font_size=11.2, glow=True),
            Line("I R2 Rule", 0, 86.0, w, 86.0, stroke="#549ac7", stroke_width=0.9, opacity=0.72),
        ]
    )

    # Column 1: Left Sidebar (x=12, y=90, w=204, h=650)
    children.append(_make_library_sidebar("I Sidebar", 12.0, 90.0, 204.0, 650.0, settings_rel_y=502.0))

    # Column 2: Center Library Pane (x=226, y=90, w=952, h=650)
    cx, cy, cw, ch = 226.0, 90.0, 952.0, 650.0
    center_children: list[Any] = [
        _make_gloss_panel(
            "I Center Panel",
            0,
            0,
            cw,
            ch,
            radius=9.0,
            fill_top="#16354f",
            fill_bot="#081624",
            fill_alpha=0.84,
            border="#5291bc",
            sheen_mode="horizontal",
            sheen_alpha=0.18,
        ),
        _make_album_carousel("I Carousel", 14.0, 14.0, cw - 28.0, card_h=222.0, art_h=158.0, gap=16.0),
        _make_light_flare("I Mid Flare", 16.0, 246.0, cw - 32.0, height=1.6),
        _make_album_detail_band("I Detail", 16.0, 256.0, cw - 32.0, wide=False),
        _make_tracklist_table("I Tracks", 14.0, 368.0, cw - 28.0, row_h=41.0, num_rows=5),
        # Grounded footer note referencing Track 6 + Concept-only favourites column
        Text(
            "I Track Note",
            22.0,
            614.0,
            "Showing tracks 1–5 of 6  ·  Next: 06 Lead-Out Verification (0:04 · 3.6 MB)  ·  Favourites column: Concept-only",
            font_size=9.5,
            color=_MUTED,
            width=cw - 44.0,
        ),
        # Subtle right vertical scrollbar cue
        Rect("I Scroll Track", cw - 10.0, 398.0, 4.0, 200.0, fill="#081829", radius=2.0),
        Rect("I Scroll Thumb", cw - 10.0, 404.0, 4.0, 132.0, fill="#4e8ab3", radius=2.0),
    ]
    children.append(Group("I Center", cx, cy, center_children))

    # Column 3: Right Inspector Column (x=1188, y=90, w=400, h=650)
    rx, ry, rw = 1188.0, 90.0, 400.0
    np_h = 446.0
    out_y = np_h + 10.0
    out_h = 102.0
    viz_y = out_y + out_h + 10.0
    viz_h = 650.0 - viz_y
    art_sz = 264.0
    art_x = (rw - art_sz) / 2.0

    # Mini visualizer bars (24 glossy cyan bars)
    viz_bars: list[Any] = []
    vb_pattern = (
        0.38, 0.54, 0.72, 0.84, 0.66, 0.48, 0.58, 0.78,
        0.92, 0.74, 0.56, 0.64, 0.82, 0.70, 0.50, 0.42,
        0.60, 0.76, 0.52, 0.36, 0.44, 0.30, 0.22, 0.16,
    )
    well_w = rw - 28.0
    well_h = viz_h - 36.0
    step = (well_w - 16.0) / len(vb_pattern)
    bw = max(5.0, step * 0.62)
    bar_grad = LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#a8f0ff"),
            GradientStop(0.35, "#36b6f5"),
            GradientStop(1.0, "#0d5da6"),
        ],
    )
    for i, frac in enumerate(vb_pattern):
        bh = max(4.0, (well_h - 10.0) * frac)
        viz_bars.append(
            Rect(
                f"I Viz Bar {i}",
                8.0 + i * step,
                well_h - bh - 4.0,
                bw,
                bh,
                fill=bar_grad,
                radius=2.0,
            )
        )

    right_children: list[Any] = [
        # 1. Now Playing Card
        _make_gloss_panel("I NP Card", 0, 0, rw, np_h, radius=9.0, border="#589ac4", sheen_mode="horizontal", sheen_alpha=0.20),
        Text("I NP Heading", 16.0, 12.0, "Now Playing", font_size=13.5, color=_WHITE, font_weight="SemiBold", width=160.0),
        Text("I NP Album Pill", rw - 170.0, 14.0, f"{DEMO_ALBUM}  ···", font_size=10.5, color=_CYAN, align="right", width=152.0),
        Rect(
            "I NP Art Frame",
            art_x - 3.0,
            39.0,
            art_sz + 6.0,
            art_sz + 6.0,
            fill="#07131f",
            stroke="#7fd8ff",
            stroke_width=1.3,
            radius=10.0,
            shadow=DropShadow(0.0, 4.0, 16.0, "#000000", 0.55),
        ),
        ImageRect("I NP Cover", art_x, 42.0, art_sz, art_sz, DEMO_COVER_ART_PATH, radius=8.0),
        Rect(
            "I NP Overlay Pill",
            art_x + 10.0,
            42.0 + art_sz - 30.0,
            116.0,
            20.0,
            fill="#081a2b",
            fill_alpha=0.82,
            stroke="#7cc8f0",
            stroke_width=0.7,
            radius=10.0,
        ),
        Text("I NP Overlay Text", art_x + 10.0, 42.0 + art_sz - 26.8, f"{DEMO_CODEC} · Gapless", font_size=9.2, color="#e8f6ff", font_weight="SemiBold", align="center", width=116.0),
        Text("I NP Track", 16.0, 318.0, DEMO_TRACK, font_size=17.5, color=_WHITE, font_weight="SemiBold", width=rw - 32.0),
        Text("I NP Artist", 16.0, 343.0, DEMO_ARTIST, font_size=11.6, color="#cce4f5", width=rw - 32.0),
        Text("I NP Album", 16.0, 360.0, f"{DEMO_ALBUM} ({DEMO_TRACK_COUNT})", font_size=10.6, color=_MUTED, width=rw - 32.0),
        _make_sym_waveform("I NP Wave", 16.0, 382.0, rw - 32.0, 40.0, num_bars=58, progress=DEMO_PROGRESS),
        Text("I NP T0", 16.0, 425.0, "0:10", font_size=9.6, color=_TEXT, width=60.0),
        Text("I NP Trem", (rw - 60.0) / 2.0, 425.0, "-0:17", font_size=9.6, color=_MUTED, align="center", width=60.0),
        Text("I NP Tend", rw - 76.0, 425.0, "0:27", font_size=9.6, color=_TEXT, align="right", width=60.0),
        # 2. Output Card
        _make_gloss_panel("I Out Card", 0, out_y, rw, out_h, radius=9.0, border="#508eb8", sheen_mode="horizontal", sheen_alpha=0.18),
        make_icon("volume", 16.0, out_y + 11.0, size=14.0, color="#b8e4ff"),
        Text("I Out Heading", 36.0, out_y + 10.0, "Output", font_size=12.5, color=_WHITE, font_weight="SemiBold", width=120.0),
        Text("I Out Light", rw - 118.0, out_y + 11.0, "Light theme", font_size=10.2, color=_CYAN, align="right", width=102.0, link_to=LINK_LIGHT_THEME),
        _make_gloss_button(
            "I Out Device",
            14.0,
            out_y + 34.0,
            rw - 28.0,
            28.0,
            f"{DEMO_DEVICE} (Windows) · WASAPI Shared",
            variant="dark_combo",
            radius=5.0,
            font_size=9.8,
        ),
        _make_gloss_button(
            "I BitPerfect",
            14.0,
            out_y + 68.0,
            138.0,
            24.0,
            "Bit-perfect mode",
            variant="sapphire",
            radius=12.0,
            font_size=9.6,
            link_to=LINK_SETTINGS_CD,
        ),
        _make_gloss_button(
            "I Format Pill",
            160.0,
            out_y + 68.0,
            174.0,
            24.0,
            DEMO_FORMAT,
            variant="satin",
            radius=12.0,
            font_size=9.6,
        ),
        # 3. Mini Visualizer Card
        _make_gloss_panel("I Viz Card", 0, viz_y, rw, viz_h, radius=9.0, border="#508eb8", sheen_mode="horizontal", sheen_alpha=0.18),
        Text("I Viz Heading", 16.0, viz_y + 8.0, "Visualizer", font_size=12.0, color=_WHITE, font_weight="SemiBold", width=140.0),
        Text("I Viz Blur", rw - 166.0, viz_y + 9.0, "Simulated blur: 8 px", font_size=9.6, color=_CYAN, align="right", width=150.0),
        Group(
            "I Viz Well",
            14.0,
            viz_y + 29.0,
            [
                Rect("I Viz Well BG", 0, 0, well_w, well_h, fill="#05101d", stroke="#386485", stroke_width=0.8, radius=6.0),
                *viz_bars,
            ],
        ),
    ]
    children.append(Group("I Right", rx, ry, right_children))

    # Bottom WMP11 Curved Glossy Transport Dock (y=746..868)
    children.extend(
        [
            Rect(
                "I Dock BG",
                0,
                746.0,
                w,
                124.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#23547c", 0.92),
                        GradientStop(0.32, "#0d2a45", 0.96),
                        GradientStop(1.0, "#05121f", 0.98),
                    ],
                ),
            ),
            _make_light_flare("I Dock Top Flare", 0.0, 745.0, w, height=2.4),
            _make_mode_pills("I Mode Pills", 20.0, 753.0),
            Text(
                "I Dock Caption",
                276.0,
                757.0,
                f"{DEMO_TRACK_SHORT} · {DEMO_ALBUM} (v6 Gapless Edition)",
                font_size=10.4,
                color="#a8d4f0",
                width=420.0,
            ),
            _make_wmp_seekbar("I Seekbar", 20.0, 777.0, w - 40.0, glowing_thumb=True),
            # Curved sweeping center dome (fill-only + glowing open top arc, no vertical stroke lines)
            Path(
                "I Center Arch Fill",
                w / 2.0 - 210.0,
                730.0,
                "M 0 60 C 90 50 118 0 210 0 C 302 0 330 50 420 60 L 420 140 L 0 140 Z",
                width=420.0,
                height=140.0,
                viewbox_w=420.0,
                viewbox_h=140.0,
                fill="#10395e",
                stroke=None,
                opacity=0.92,
            ),
            Path(
                "I Center Arch Rim",
                w / 2.0 - 210.0,
                730.0,
                "M 0 60 C 90 50 118 0 210 0 C 302 0 330 50 420 60",
                width=420.0,
                height=140.0,
                viewbox_w=420.0,
                viewbox_h=140.0,
                fill=None,
                stroke="#8be0ff",
                stroke_width=1.8,
                opacity=0.88,
            ),
            Text(
                "I Dock Track",
                20.0,
                812.0,
                f"{DEMO_TRACK} — {DEMO_ARTIST} · {DEMO_ALBUM}",
                font_size=11.4,
                color="#e8f5ff",
                font_weight="SemiBold",
                width=490.0,
            ),
            _make_gloss_button("I Shuffle", 542.0, 814.0, 126.0, 30.0, "Shuffle: Off", icon_name="shuffle", variant="sapphire", radius=15.0, font_size=10.8),
            _make_wmp_orb("I Prev Orb", 704.0, 824.0, 20.0, "prev", primary=False, glow=False),
            _make_wmp_orb("I Pause Orb", w / 2.0, 798.0, 41.0, "pause", primary=True, glow=True, icon_size=24.0),
            _make_wmp_orb("I Next Orb", 896.0, 824.0, 20.0, "next", primary=False, glow=False),
            _make_gloss_button("I Loop", 932.0, 814.0, 126.0, 30.0, "Loop: Off", icon_name="loop", variant="sapphire", radius=15.0, font_size=10.8),
            Text("I Dock Time", w - 134.0, 792.0, DEMO_TIME, font_size=11.0, color="#dceffa", align="right", width=110.0),
            _make_volume_slider("I Volume", 1138.0, 820.0, 214.0, level=0.78),
            # Single Mini player & Full screen pair at far bottom-right (y > 740)
            _make_transport_mode_btn("I Mini Player", 1378.0, 808.0, 96.0, 52.0, "Mini player", "mini_player", LINK_MINI_PLAYER),
            _make_transport_mode_btn("I Full Screen", 1484.0, 808.0, 96.0, 52.0, "Full screen", "fullscreen", LINK_FULLSCREEN),
            _make_status_bar("I Status", 870.0, w),
        ]
    )

    return Artboard(
        slug=CONCEPT_SLUGS_AJ["I"],
        name="Concept I - Library main (WMP11 gloss)",
        width=w,
        height=h,
        fill="#04101f",
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept J — Library clean (31j-concept-j-library-clean)
# ---------------------------------------------------------------------------

def _build_concept_j() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = _wmp11_backdrop("J", w, h)

    # Single compact 36px top titlebar (NO Row-2 bar, NO +Add, NO Settings, NO top tabs)
    children.extend(
        [
            Rect(
                "J Titlebar BG",
                0,
                0,
                w,
                36.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#417ba6", 0.86),
                        GradientStop(0.49, "#1c4a6e", 0.90),
                        GradientStop(0.50, "#0b243d", 0.94),
                        GradientStop(1.0, "#143c5e", 0.94),
                    ],
                ),
            ),
            ImageRect("J App Logo", 12.0, 7.0, 22.0, 22.0, APP_LOGO_PATH, radius=5.0),
            Text("J Brand", 42.0, 8.0, "7ZLAF Studio", font_size=15.0, color="#ffffff", font_weight="Bold", width=108.0),
            Text("J Version", 152.0, 11.0, APP_VERSION, font_size=10.2, color="#b6dbf2", width=72.0),
            Text("J Tagline", 228.0, 11.0, TAGLINE, font_size=10.4, color="#d0e8f8", width=440.0),
            _make_concept_badge("J Badge", 982.0, 8.0, "Concept J · Library clean — Concept-only", width=298.0),
            _make_switcher_aj("J Switcher", 1292.0, 6.0, "J"),
            _make_vista_caption_buttons("J Caption", w - 106.0, 0.0),
            _make_light_flare("J Top Flare", 0.0, 35.0, w, height=2.0),
        ]
    )

    # Column 1: Left Sidebar (x=12, y=44, w=216, h=722)
    children.append(_make_library_sidebar("J Sidebar", 12.0, 44.0, 216.0, 722.0, settings_rel_y=568.0))

    # Column 2: Wide Full-Span Library Workspace (x=238, y=44, w=1350, h=722)
    wx, wy, ww, wh = 238.0, 44.0, 1350.0, 722.0
    ws_children: list[Any] = [
        _make_gloss_panel(
            "J Workspace Panel",
            0,
            0,
            ww,
            wh,
            radius=9.0,
            fill_top="#16354f",
            fill_bot="#081624",
            fill_alpha=0.82,
            border="#5291bc",
            sheen_mode="horizontal",
            sheen_alpha=0.18,
        ),
        # Inline header row (NO +Add button)
        Text("J Heading", 18.0, 10.0, "Library", font_size=24.0, color=_WHITE, font_weight="SemiBold", width=160.0),
        Text(
            "J Subtitle",
            18.0,
            39.0,
            "Your music collection — Browse albums, tracks and lossless sources  ·  Concept-only library, search & favourites",
            font_size=10.6,
            color="#b8dcf2",
            width=760.0,
        ),
        _make_search_box("J Search", ww - 390.0, 18.0, 286.0, 34.0),
        _make_grid_list_toggle("J View Toggle", ww - 94.0, 18.0, 78.0, 34.0),
        # Wide 5-album cover grid
        _make_album_carousel("J Carousel", 16.0, 68.0, ww - 32.0, card_h=242.0, art_h=178.0, gap=20.0),
        _make_light_flare("J Mid Flare", 16.0, 320.0, ww - 32.0, height=1.6),
        # Wide Selected Album Detail row
        _make_album_detail_band("J Detail", 18.0, 328.0, ww - 36.0, wide=True),
        # Full 6-row wide tracklist table
        _make_tracklist_table("J Tracks", 16.0, 426.0, ww - 32.0, row_h=32.0, num_rows=6),
        Text(
            "J Fav Note",
            ww - 196.0,
            432.5,
            "♥ Concept-only",
            font_size=8.6,
            color="#9bc4e0",
            align="right",
            width=126.0,
        ),
        # Compact Inline "NOW PLAYING" Bar (h=58px, directly beneath row 06 inside workspace)
        Group(
            "J Inline Now Playing",
            16.0,
            652.0,
            [
                Rect(
                    "J NP Bar BG",
                    0,
                    0,
                    ww - 32.0,
                    58.0,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, "#153654", 0.90),
                            GradientStop(1.0, "#091b2e", 0.94),
                        ],
                    ),
                    stroke="#589ac4",
                    stroke_width=0.95,
                    radius=8.0,
                ),
                ImageRect("J NP Thumb", 8.0, 6.0, 46.0, 46.0, DEMO_COVER_ART_PATH, radius=5.0, stroke="#7fd8ff", stroke_width=0.9),
                Text("J NP Micro", 64.0, 6.0, "NOW PLAYING", font_size=8.4, color=_CYAN, font_weight="SemiBold", width=160.0),
                Text("J NP Track", 64.0, 19.0, DEMO_TRACK, font_size=13.5, color=_WHITE, font_weight="SemiBold", width=260.0),
                Text("J NP Artist", 64.0, 38.0, f"{DEMO_ARTIST} · {DEMO_ALBUM}", font_size=10.0, color=_MUTED, width=280.0),
                _make_sym_waveform("J NP Wave", 360.0, 9.0, 560.0, 28.0, num_bars=84, progress=DEMO_PROGRESS, seed=19),
                Text("J NP T0", 360.0, 40.0, "0:10", font_size=9.2, color=_TEXT, width=48.0),
                Text("J NP Trem", 616.0, 40.0, "-0:17", font_size=9.2, color=_MUTED, align="center", width=48.0),
                Text("J NP Tend", 872.0, 40.0, "0:27", font_size=9.2, color=_TEXT, align="right", width=48.0),
                # Right output specs + secondary links (NO word "Settings")
                make_icon("volume", ww - 270.0, 12.5, size=14.0, color="#b8e4ff"),
                Text(
                    "J NP Output",
                    ww - 252.0,
                    12.0,
                    f"{DEMO_FORMAT} · WASAPI Shared",
                    font_size=10.2,
                    color=_TEXT,
                    align="right",
                    width=204.0,
                ),
                Text(
                    "J NP Light",
                    ww - 252.0,
                    33.0,
                    "Light theme",
                    font_size=9.8,
                    color=_CYAN,
                    align="right",
                    width=84.0,
                    link_to=LINK_LIGHT_THEME,
                ),
                Text(
                    "J NP Dot",
                    ww - 166.0,
                    33.0,
                    "·",
                    font_size=9.8,
                    color=_DIM,
                    align="center",
                    width=10.0,
                ),
                Text(
                    "J NP Playback Opts",
                    ww - 154.0,
                    33.0,
                    "Playback options",
                    font_size=9.8,
                    color=_CYAN,
                    align="right",
                    width=106.0,
                    link_to=LINK_SETTINGS_CD,
                ),
            ],
        ),
    ]
    children.append(Group("J Workspace", wx, wy, ws_children))

    # Clean Minimal WMP11 Curved Bottom Transport Bar (y=772..868 — NO seekbar or track title!)
    children.extend(
        [
            Rect(
                "J Dock BG",
                0,
                772.0,
                w,
                98.0,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#1d4b73", 0.90),
                        GradientStop(0.42, "#0c253d", 0.96),
                        GradientStop(1.0, "#05121f", 0.98),
                    ],
                ),
            ),
            _make_light_flare("J Dock Flare", 0.0, 771.0, w, height=2.2),
            # Curved sweeping center dome (fill-only + glowing open top arc, no vertical stroke lines)
            Path(
                "J Center Arch Fill",
                w / 2.0 - 220.0,
                754.0,
                "M 0 44 C 95 36 125 0 220 0 C 315 0 345 36 440 44 L 440 116 L 0 116 Z",
                width=440.0,
                height=116.0,
                viewbox_w=440.0,
                viewbox_h=116.0,
                fill="#10385c",
                stroke=None,
                opacity=0.92,
            ),
            Path(
                "J Center Arch Rim",
                w / 2.0 - 220.0,
                754.0,
                "M 0 44 C 95 36 125 0 220 0 C 315 0 345 36 440 44",
                width=440.0,
                height=116.0,
                viewbox_w=440.0,
                viewbox_h=116.0,
                fill=None,
                stroke="#8be0ff",
                stroke_width=1.8,
                opacity=0.88,
            ),
            _make_gloss_button("J Shuffle", 534.0, 810.0, 128.0, 30.0, "Shuffle: Off", icon_name="shuffle", variant="sapphire", radius=15.0, font_size=10.8),
            _make_wmp_orb("J Prev Orb", 704.0, 822.0, 20.0, "prev", primary=False, glow=False),
            _make_wmp_orb("J Pause Orb", w / 2.0, 816.0, 40.0, "pause", primary=True, glow=True, icon_size=24.0),
            _make_wmp_orb("J Next Orb", 896.0, 822.0, 20.0, "next", primary=False, glow=False),
            _make_gloss_button("J Loop", 938.0, 810.0, 128.0, 30.0, "Loop: Off", icon_name="loop", variant="sapphire", radius=15.0, font_size=10.8),
            _make_volume_slider("J Volume", 1138.0, 816.0, 214.0, level=0.80),
            # Single Mini player & Full screen pair at far bottom-right (y > 740)
            _make_transport_mode_btn("J Mini Player", 1378.0, 796.0, 96.0, 56.0, "Mini player", "mini_player", LINK_MINI_PLAYER),
            _make_transport_mode_btn("J Full Screen", 1484.0, 796.0, 96.0, 56.0, "Full screen", "fullscreen", LINK_FULLSCREEN),
            _make_status_bar("J Status", 870.0, w),
        ]
    )

    return Artboard(
        slug=CONCEPT_SLUGS_AJ["J"],
        name="Concept J - Library clean",
        width=w,
        height=h,
        fill="#04101f",
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


def build_desktop_library_concept_artboards() -> list[Artboard]:
    """Return the two Concept I & J Library-main 1600x900 native XD artboards."""
    return [_build_concept_i(), _build_concept_j()]
