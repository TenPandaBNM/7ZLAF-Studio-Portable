"""Concepts K..N flat/down-to-earth UI layout artboards for 7ZLAF Studio XD export.

Exported by `build_desktop_flat_concept_artboards()` (4 artboards, 1600x900,
category "06 - UI Layout Concepts"):
  - 31k-concept-k-practical-library ("Concept K - Practical library")
  - 31l-concept-l-two-pane          ("Concept L - Two-pane")
  - 31m-concept-m-track-table       ("Concept M - Track table")
  - 31n-concept-n-fluent-dark       ("Concept N - Fluent dark")

Strict flat matte design discipline:
  - Zero Blur nodes anywhere (neither background=True nor background=False).
  - Zero radial glow halos (no RadialGradient), zero glossy split-sheen gradients,
    and zero aero_shaft_gradient overlays.
  - Native vector primitives only (no embedded mockup screenshots).
"""

from __future__ import annotations

from typing import Any

from .icons import make_icon
from .scene import (
    APP_LOGO_PATH,
    Artboard,
    Circle,
    DEMO_COVER_ART_PATH,
    GradientStop,
    Group,
    ImageRect,
    Line,
    LinearGradient,
    Path,
    Rect,
    Text,
)

# ---------------------------------------------------------------------------
# Constants, slugs, and canonical Lossless Horizons dataset
# ---------------------------------------------------------------------------

CATEGORY_CONCEPTS = "06 - UI Layout Concepts"
ESCAPE_TARGET = "01-music-player-dark"
APP_VERSION = "0.0.6.2-b5"
TAGLINE = "Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF"

DEMO_ALBUM = "Lossless Horizons"
DEMO_ARTIST = "7ZLAF Studio Ensemble"
DEMO_TRACK = "03 - Prism Contiguity"
DEMO_CODEC = "7ZLAF v6"
DEMO_SAMPLE_RATE = "44.1 kHz / 16-bit"
DEMO_DEVICE = "Headphones (Realtek USB Audio)"
DEMO_PROGRESS = 10.0 / 27.0
DEMO_TIME_CUR = "0:10"
DEMO_TIME_TOTAL = "0:27"
DEMO_TIME_PAIR = "0:10 / 0:27"
DEMO_TRACK_POS = "Track 3 / 6"

LINK_QUEUE = "03-play-queue"
LINK_CD_RIPPER = "04-cd-ripper"
LINK_SINGLE_TRACK = "05-single-track"
LINK_BATCH_CONVERTER = "06-batch-converter"
LINK_METADATA = "07-metadata-editor"
LINK_SETTINGS = "08-settings-appearance"
LINK_MINI_PLAYER = "16a-mini-player-active"
LINK_FULLSCREEN = "17-fullscreen-player"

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

SIDEBAR_ITEMS: list[tuple[str, str, str | None]] = [
    ("Library", "music_player", None),
    ("Queue", "play_queue", LINK_QUEUE),
    ("CD ripper", "cd_ripper", LINK_CD_RIPPER),
    ("Single track", "single_track", LINK_SINGLE_TRACK),
    ("Batch converter", "batch_converter", LINK_BATCH_CONVERTER),
    ("Metadata", "metadata", LINK_METADATA),
]

# Unified 6-track dataset summing to 0:27 (27s) and 23.1 MB
TRACK_ROWS: list[tuple[str, str, str, str, str, str]] = [
    ("01", "Overture in Cobalt Glass", "0:04", "7ZLAF v6", "44.1 kHz / 16-bit", "3.4 MB"),
    ("02", "Signal Over the Horizon", "0:05", "7ZLAF v6", "44.1 kHz / 16-bit", "4.2 MB"),
    ("03", "Prism Contiguity", "0:05", "7ZLAF v6", "44.1 kHz / 16-bit", "4.3 MB"),
    ("04", "Nocturne for Gapless Streams", "0:04", "7ZLAF v6", "44.1 kHz / 16-bit", "3.5 MB"),
    ("05", "True-Peak Horizon", "0:05", "7ZLAF v6", "44.1 kHz / 16-bit", "4.1 MB"),
    ("06", "Lead-Out Verification", "0:04", "7ZLAF v6", "44.1 kHz / 16-bit", "3.6 MB"),
]

# Flat matte slate palette tokens
_WIN_BG = "#101922"
_BASE_BG = "#141f2b"
_SIDEBAR_BG = "#121c27"
_HEADER_BG = "#16222f"
_CARD_BG = "#192634"
_CARD_ALT = "#1e2d3b"
_INPUT_BG = "#101821"
_BORDER = "#2b3d4f"
_BORDER_STRONG = "#3d556b"
_TEXT = "#e6eef5"
_TEXT_DIM = "#9fb3c4"
_TEXT_MUTED = "#7e95a8"
_ACCENT = "#2b6085"
_ACCENT_BLUE = "#1f6a99"
_CYAN = "#52b8e8"
_AMBER = "#d8ad66"
_GREEN = "#4cc986"


# ---------------------------------------------------------------------------
# Shared flat UI primitives (zero Blur, zero RadialGradient, zero sheen)
# ---------------------------------------------------------------------------

def _make_caption_buttons(name: str, x: float, y: float, height: float = 36.0) -> Group:
    bw = 46.0
    ic = "#b7c9d8"
    return Group(
        name,
        x,
        y,
        [
            Line(f"{name} Min", 18.0, height / 2.0 + 0.5, 28.0, height / 2.0 + 0.5, stroke=ic, stroke_width=1.0),
            Rect(f"{name} Max", bw + 18.0, height / 2.0 - 5.0, 10.0, 10.0, fill=None, stroke=ic, stroke_width=1.0),
            Line(f"{name} Close A", bw * 2 + 18.0, height / 2.0 - 5.0, bw * 2 + 28.0, height / 2.0 + 5.0, stroke=ic, stroke_width=1.1),
            Line(f"{name} Close B", bw * 2 + 28.0, height / 2.0 - 5.0, bw * 2 + 18.0, height / 2.0 + 5.0, stroke=ic, stroke_width=1.1),
        ],
    )


def _make_switcher_ar(name: str, x: float, y: float, active_key: str) -> Group:
    """Flat 190x24 two-row switcher (22 items): row 1 = b5 + A..J, row 2 = K..R, U, V, Btn."""
    w, h = 190.0, 24.0
    children: list[Any] = [
        Rect(
            f"{name} Shell",
            0,
            0,
            w,
            h,
            fill="#101922",
            stroke="#32475a",
            stroke_width=0.9,
            radius=6.0,
        ),
    ]

    def _add_row(row_keys: tuple[str, ...], start_x: float, row_y: float, seg_h: float) -> None:
        cur_x = start_x
        for idx, key in enumerate(row_keys):
            if key == "b5":
                seg_w = 18.4
                step_gap = 1.0
            elif key == "Btn":
                seg_w = 20.6
                step_gap = 0.8
            else:
                seg_w = 15.6
                step_gap = 0.8
            is_active = key == active_key
            target = None if is_active else CONCEPT_SLUGS_AR[key]
            seg_children: list[Any] = [
                Rect(
                    f"{name} {key} BG",
                    0,
                    0,
                    seg_w,
                    seg_h,
                    fill=_ACCENT_BLUE if is_active else "#1a2836",
                    stroke="#6bbbe6" if is_active else None,
                    stroke_width=0.6 if is_active else 0.0,
                    radius=3.5,
                ),
                Text(
                    f"{name} {key} Label",
                    0.0,
                    0.6,
                    key,
                    font_size=7.1,
                    color="#ffffff" if is_active else "#a7bdce",
                    font_weight="Bold" if is_active else ("SemiBold" if key in ("b5", "Btn") else "Regular"),
                    align="center",
                    width=seg_w,
                ),
            ]
            children.append(Group(f"{name} Seg {key}", cur_x, row_y, seg_children, link_to=target))
            cur_x += seg_w
            if idx < len(row_keys) - 1:
                cur_x += step_gap

    _add_row(("b5", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J"), 2.8, 1.5, 9.8)
    _add_row(("K", "L", "M", "N", "O", "P", "Q", "R", "U", "V", "Btn"), 2.8, 12.6, 9.8)
    return Group(name, x, y, children)


def _make_flat_button(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    label: str,
    icon_name: str | None = None,
    fill: str = "#1e2d3b",
    border: str = "#364b5f",
    text_color: str = _TEXT,
    radius: float = 5.0,
    font_size: float = 12.0,
    font_weight: str = "Regular",
    link_to: str | None = None,
    align: str = "center",
    icon_size: float = 13.5,
) -> Group:
    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            width,
            height,
            fill=fill,
            stroke=border,
            stroke_width=1.0,
            radius=radius,
        )
    ]
    if icon_name and label:
        est_w = min(width - icon_size - 22.0, len(label) * font_size * 0.54)
        total = icon_size + 6.0 + est_w
        ix = max(9.0, (width - total) / 2.0) if align == "center" else 11.0
        iy = (height - icon_size) / 2.0
        children.append(make_icon(icon_name, ix, iy, size=icon_size, color=text_color))
        children.append(
            Text(
                f"{name} Text",
                ix + icon_size + 6.0,
                (height - font_size) / 2.0 - 0.5,
                label,
                font_size=font_size,
                color=text_color,
                font_weight=font_weight,
                width=max(20.0, width - (ix + icon_size + 12.0)),
            )
        )
    elif icon_name:
        children.append(
            make_icon(icon_name, (width - icon_size) / 2.0, (height - icon_size) / 2.0, size=icon_size, color=text_color)
        )
    else:
        children.append(
            Text(
                f"{name} Text",
                8.0,
                (height - font_size) / 2.0 - 0.5,
                label,
                font_size=font_size,
                color=text_color,
                font_weight=font_weight,
                align=align,
                width=max(16.0, width - 16.0),
            )
        )
    return Group(name, x, y, children, link_to=link_to)


def _make_search_box(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    placeholder: str,
    fill: str = _INPUT_BG,
    border: str = _BORDER,
    radius: float = 5.0,
    trailing_icon: bool = False,
) -> Group:
    children: list[Any] = [
        Rect(f"{name} BG", 0, 0, width, height, fill=fill, stroke=border, stroke_width=1.0, radius=radius),
        make_icon("search", 10.0, (height - 13.0) / 2.0, size=13.0, color=_TEXT_MUTED),
        Text(
            f"{name} Placeholder",
            30.0,
            (height - 12.0) / 2.0 - 0.5,
            placeholder,
            font_size=11.5,
            color=_TEXT_MUTED,
            width=width - (58.0 if trailing_icon else 38.0),
        ),
    ]
    if trailing_icon:
        kx = width - 24.0
        ky = (height - 10.0) / 2.0
        children.append(Rect(f"{name} Keyframe", kx, ky, 15.0, 10.0, fill=None, stroke=_TEXT_MUTED, stroke_width=1.0, radius=1.5))
        for col in range(4):
            children.append(Line(f"{name} Key {col}", kx + 3.0 + col * 3.0, ky + 3.0, kx + 4.4 + col * 3.0, ky + 3.0, stroke=_TEXT_MUTED, stroke_width=1.1))
        children.append(Line(f"{name} Space", kx + 4.0, ky + 7.0, kx + 11.0, ky + 7.0, stroke=_TEXT_MUTED, stroke_width=1.1))
    return Group(name, x, y, children)


def _make_grid_list_toggle(name: str, x: float, y: float, active: str = "grid", radius: float = 5.0) -> Group:
    children: list[Any] = [
        Rect(f"{name} Frame", 0, 0, 56, 32, fill="#16222f", stroke=_BORDER, stroke_width=1.0, radius=radius),
        Rect(
            f"{name} Grid BG",
            2,
            2,
            26,
            28,
            fill=_ACCENT if active == "grid" else None,
            radius=max(2.0, radius - 1.5),
        ),
        Rect(
            f"{name} List BG",
            28,
            2,
            26,
            28,
            fill=_ACCENT if active == "list" else None,
            radius=max(2.0, radius - 1.5),
        ),
    ]
    gc = _TEXT if active == "grid" else _TEXT_MUTED
    for r in range(2):
        for c in range(2):
            children.append(Rect(f"{name} G{r}{c}", 9 + c * 7, 10 + r * 7, 5, 5, fill=None, stroke=gc, stroke_width=1.1, radius=0.8))
    lc = _TEXT if active == "list" else _TEXT_MUTED
    for r in range(3):
        children.append(Line(f"{name} L{r}", 35, 11 + r * 5, 47, 11 + r * 5, stroke=lc, stroke_width=1.2))
    return Group(name, x, y, children)


def _make_flat_seekbar(
    name: str,
    x: float,
    y: float,
    width: float,
    progress: float = DEMO_PROGRESS,
    track_h: float = 4.0,
    fill_color: str = _CYAN,
    groove_color: str = "#263747",
    thumb_color: str = "#f2f7fb",
    thumb_r: float = 5.5,
) -> Group:
    p = max(0.0, min(1.0, progress))
    fill_w = max(track_h, width * p)
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} Groove", 0, -track_h / 2.0, width, track_h, fill=groove_color, radius=track_h / 2.0),
            Rect(f"{name} Fill", 0, -track_h / 2.0, fill_w, track_h, fill=fill_color, radius=track_h / 2.0),
            Circle(f"{name} Thumb", fill_w, 0, thumb_r, fill=thumb_color, stroke="#3d556b", stroke_width=0.9),
        ],
    )


def _make_flat_pause_button(name: str, cx: float, cy: float, r: float = 21.0, fill: str = _ACCENT_BLUE, border: str = "#5aa4cf") -> Group:
    """Flat circular Pause button — zero neon rings, zero radial glow."""
    return Group(
        name,
        cx - r,
        cy - r,
        [
            Circle(f"{name} Disc", r, r, r, fill=fill, stroke=border, stroke_width=1.2),
            Rect(f"{name} Bar L", r - 5.5, r - 7.5, 4.0, 15.0, fill="#ffffff", radius=1.0),
            Rect(f"{name} Bar R", r + 1.5, r - 7.5, 4.0, 15.0, fill="#ffffff", radius=1.0),
        ],
    )


def _make_icon_tile_button(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    icon_name: str,
    label: str,
    link_to: str,
    fill: str = "#1a2836",
    border: str = "#32475a",
    radius: float = 5.0,
) -> Group:
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} BG", 0, 0, width, height, fill=fill, stroke=border, stroke_width=1.0, radius=radius),
            make_icon(icon_name, (width - 15.0) / 2.0, 9.0, size=15.0, color=_TEXT),
            Text(
                f"{name} Label",
                2.0,
                height - 19.0,
                label,
                font_size=10.5,
                color=_TEXT_DIM,
                align="center",
                width=width - 4.0,
            ),
        ],
        link_to=link_to,
    )


def _make_waveform_bars(name: str, x: float, y: float, color: str = _CYAN, heights: tuple[float, ...] = (6, 12, 8, 14, 7)) -> Group:
    children: list[Any] = []
    for i, h in enumerate(heights):
        children.append(Rect(f"{name} B{i}", i * 3.5, (14.0 - h) / 2.0, 2.0, h, fill=color, radius=1.0))
    return Group(name, x, y, children)


def _make_play_triangle(name: str, x: float, y: float, size: float = 8.0, color: str = _CYAN) -> Path:
    return Path(
        name,
        x,
        y,
        f"M 0 0 L {size:.1f} {size / 2.0:.1f} L 0 {size:.1f} Z",
        width=size,
        height=size,
        viewbox_w=size,
        viewbox_h=size,
        fill=color,
    )


def _make_chevron_down(name: str, x: float, y: float, color: str = _TEXT_DIM) -> Path:
    return Path(
        name,
        x,
        y,
        "M 0 0 L 4.5 4.5 L 9 0",
        width=9.0,
        height=5.0,
        viewbox_w=9.0,
        viewbox_h=5.0,
        fill=None,
        stroke=color,
        stroke_width=1.4,
    )


def _make_sidebar(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    bg: str,
    border_right: str,
    nav_start_y: float,
    active_bg: str,
    active_border: str | None = None,
    active_bar_color: str | None = None,
    nav_radius: float = 4.0,
    nav_h: float = 34.0,
    nav_gap: float = 6.0,
    settings_y: float = 592.0,
    info_y: float = 640.0,
    info_radius: float = 5.0,
    brand_block: bool = False,
) -> Group:
    """Single left-sidebar navigation + bottom Settings + 4-line native build card."""
    children: list[Any] = [
        Rect(f"{name} BG", 0, 0, width, height, fill=bg),
        Line(f"{name} Divider", width, 0, width, height, stroke=border_right, stroke_width=1.0),
    ]
    if brand_block:
        children.extend([
            ImageRect(f"{name} Logo", 16.0, 16.0, 32.0, 32.0, APP_LOGO_PATH, scale_behavior="contain", radius=6.0),
            Text(f"{name} Brand", 56.0, 17.0, "7ZLAF Studio", font_size=14.0, color=_TEXT, font_weight="SemiBold", width=width - 66.0),
            Text(f"{name} Ver", 56.0, 34.0, APP_VERSION, font_size=10.5, color=_TEXT_MUTED, width=width - 66.0),
        ])

    for i, (label, icon_name, link) in enumerate(SIDEBAR_ITEMS):
        iy = nav_start_y + i * (nav_h + nav_gap)
        is_active = i == 0
        row_children: list[Any] = []
        if is_active:
            row_children.append(
                Rect(
                    f"{name} Active BG",
                    8.0,
                    0.0,
                    width - 16.0,
                    nav_h,
                    fill=active_bg,
                    stroke=active_border,
                    stroke_width=1.0 if active_border else 0.0,
                    radius=nav_radius,
                )
            )
            if active_bar_color:
                row_children.append(
                    Rect(f"{name} Active Bar", 11.0, 7.0, 3.0, nav_h - 14.0, fill=active_bar_color, radius=1.5)
                )
        row_children.append(
            make_icon(icon_name, 22.0, (nav_h - 15.0) / 2.0, size=15.0, color=_TEXT if is_active else _TEXT_DIM)
        )
        row_children.append(
            Text(
                f"{name} Item {label}",
                46.0,
                (nav_h - 13.0) / 2.0 - 0.5,
                label,
                font_size=13.0,
                color=_TEXT if is_active else _TEXT_DIM,
                font_weight="SemiBold" if is_active else "Regular",
                width=width - 58.0,
            )
        )
        children.append(Group(f"{name} Row {label}", 0.0, iy, row_children, link_to=link))

    # Single Settings entry strictly at x < 240, y > 480 (artboard coordinates)
    children.append(
        Group(
            f"{name} Row Settings",
            0.0,
            settings_y,
            [
                make_icon("settings", 22.0, (nav_h - 15.0) / 2.0, size=15.0, color=_TEXT_DIM),
                Text(
                    f"{name} Item Settings",
                    46.0,
                    (nav_h - 13.0) / 2.0 - 0.5,
                    "Settings",
                    font_size=13.0,
                    color=_TEXT_DIM,
                    width=width - 58.0,
                ),
            ],
            link_to=LINK_SETTINGS,
        )
    )

    # 4-line wrapped native build card
    card_h = 84.0
    children.extend([
        Rect(f"{name} Info BG", 12.0, info_y, width - 24.0, card_h, fill="#16222e", stroke=_BORDER, stroke_width=1.0, radius=info_radius),
        Text(
            f"{name} Info Text",
            22.0,
            info_y + 11.0,
            "Native C11/C++23 build\nPlayback, direct CD, CTDB\nverify/repair, conversion,\nmetadata & diagnostics.",
            font_size=10.5,
            color=_TEXT_DIM,
            width=width - 44.0,
            line_height=15.5,
        ),
    ])
    return Group(name, x, y, children)


# ---------------------------------------------------------------------------
# Flat matte procedural vector album covers (zero Blur, zero RadialGradient)
# ---------------------------------------------------------------------------

def _concept_pill(name: str, w: float, h: float) -> Group:
    pw = min(56.0, max(42.0, w * 0.34))
    ph = 14.0
    return Group(
        name,
        w - pw - 5.0,
        5.0,
        [
            Rect(f"{name} BG", 0, 0, pw, ph, fill="#0c151e", fill_alpha=0.82, stroke="#3a5268", stroke_width=0.7, radius=3.0),
            Text(f"{name} Txt", 0, 1.8, "Concept", font_size=8.0, color="#c8dae8", align="center", width=pw),
        ],
    )


def _cover_art(kind: str, name: str, x: float, y: float, size: float, radius: float = 5.0) -> Group:
    """Return square flat matte procedural cover art (or real demo cover)."""
    if kind == "demo":
        return Group(
            name,
            x,
            y,
            [
                ImageRect(f"{name} Img", 0, 0, size, size, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=radius),
            ],
        )

    s = size
    shapes: list[Any] = []

    if kind == "midnight_moon":
        shapes = [
            Rect(f"{name} Sky", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#1c283d"), GradientStop(0.62, "#2f3d52"), GradientStop(0.82, "#c68b45"), GradientStop(1.0, "#24242b")]), radius=radius),
            Circle(f"{name} Moon", s * 0.50, s * 0.35, s * 0.14, fill="#dfd8c8"),
            Path(f"{name} Ridge A", 0, 0, f"M 0 {s * 0.78:.1f} L {s * 0.24:.1f} {s * 0.62:.1f} L {s * 0.45:.1f} {s * 0.76:.1f} L {s * 0.72:.1f} {s * 0.58:.1f} L {s:.1f} {s * 0.74:.1f} L {s:.1f} {s:.1f} L 0 {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#19212c"),
            Path(f"{name} Ridge B", 0, 0, f"M 0 {s * 0.88:.1f} L {s * 0.36:.1f} {s * 0.74:.1f} L {s * 0.68:.1f} {s * 0.85:.1f} L {s:.1f} {s * 0.78:.1f} L {s:.1f} {s:.1f} L 0 {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#0e141c"),
        ]
    elif kind == "quiet_currents":
        shapes = [
            Rect(f"{name} BG", 0, 0, s, s, fill=LinearGradient(145.0, [GradientStop(0.0, "#2c998f"), GradientStop(0.55, "#235f8a"), GradientStop(1.0, "#233688")]), radius=radius),
            Path(f"{name} Wave", 0, 0, f"M 0 {s * 0.42:.1f} Q {s * 0.28:.1f} {s * 0.20:.1f} {s * 0.55:.1f} {s * 0.54:.1f} T {s:.1f} {s * 0.64:.1f} L {s:.1f} {s:.1f} L 0 {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#1d4476", opacity=0.45),
            Circle(f"{name} Ring", s * 0.50, s * 0.52, s * 0.34, fill=None, stroke="#e4f2f7", stroke_width=1.1, opacity=0.68),
            Path(f"{name} Stroke", 0, 0, f"M 0 {s * 0.42:.1f} Q {s * 0.28:.1f} {s * 0.20:.1f} {s * 0.55:.1f} {s * 0.54:.1f} T {s:.1f} {s * 0.64:.1f}", width=s, height=s, viewbox_w=s, viewbox_h=s, fill=None, stroke="#c7edf2", stroke_width=1.0, opacity=0.75),
        ]
    elif kind == "desert_signal":
        shapes = [
            Rect(f"{name} Sky", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#8f9288"), GradientStop(0.52, "#c6ad91"), GradientStop(1.0, "#8b664b")]), radius=radius),
            Circle(f"{name} Sun", s * 0.62, s * 0.34, s * 0.13, fill="#ebe0cb"),
            Path(f"{name} Dune A", 0, 0, f"M 0 {s * 0.52:.1f} Q {s * 0.35:.1f} {s * 0.40:.1f} {s:.1f} {s * 0.66:.1f} L {s:.1f} {s:.1f} L 0 {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#aa8769"),
            Path(f"{name} Dune B", 0, 0, f"M 0 {s * 0.84:.1f} Q {s * 0.48:.1f} {s * 0.60:.1f} {s:.1f} {s * 0.48:.1f} L {s:.1f} {s:.1f} L 0 {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#8b6246"),
            Path(f"{name} Crest", 0, 0, f"M 0 {s * 0.84:.1f} Q {s * 0.48:.1f} {s * 0.60:.1f} {s:.1f} {s * 0.48:.1f} L {s:.1f} {s * 0.54:.1f} Q {s * 0.52:.1f} {s * 0.69:.1f} 0 {s * 0.90:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#d9c1a1"),
        ]
    elif kind == "northern_static":
        shapes = [
            Rect(f"{name} Sky", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#7a959f"), GradientStop(0.45, "#2f5768"), GradientStop(1.0, "#102833")]), radius=radius),
            Path(f"{name} Trees L", 0, 0, f"M 0 {s * 0.25:.1f} L {s * 0.08:.1f} {s * 0.42:.1f} L {s * 0.16:.1f} {s * 0.30:.1f} L {s * 0.25:.1f} {s * 0.48:.1f} L {s * 0.36:.1f} {s * 0.38:.1f} L {s * 0.48:.1f} {s * 0.56:.1f} L {s * 0.64:.1f} {s * 0.46:.1f} L {s * 0.78:.1f} {s * 0.36:.1f} L {s * 0.90:.1f} {s * 0.24:.1f} L {s:.1f} {s * 0.36:.1f} L {s:.1f} {s * 0.72:.1f} L 0 {s * 0.72:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#193b49"),
            Rect(f"{name} Mist", 0, s * 0.60, s, s * 0.12, fill="#557f8c", opacity=0.45),
            Rect(f"{name} Lake", 0, s * 0.72, s, s * 0.28, fill="#14323f"),
            Line(f"{name} Reflect", s * 0.12, s * 0.80, s * 0.88, s * 0.80, stroke="#4c7a89", stroke_width=1.0),
        ]
    elif kind == "cobalt_glass":
        shapes = [
            Rect(f"{name} Sky", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#193a54"), GradientStop(0.55, "#4a6c7b"), GradientStop(0.75, "#c27d4a"), GradientStop(1.0, "#173245")]), radius=radius),
        ]
        for bx, bw, bh in ((0.08, 0.12, 0.38), (0.22, 0.09, 0.52), (0.34, 0.14, 0.42), (0.52, 0.11, 0.62), (0.67, 0.13, 0.48), (0.82, 0.10, 0.34)):
            shapes.append(Rect(f"{name} B{int(bx*100)}", s * bx, s * (0.72 - bh * 0.62), s * bw, s * bh * 0.62, fill="#101d29"))
        shapes.append(Rect(f"{name} Water", 0, s * 0.72, s, s * 0.28, fill="#142d3e"))
    elif kind == "signal_drift":
        shapes = [
            Rect(f"{name} Sky", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#7f829a"), GradientStop(0.58, "#b79fa9"), GradientStop(1.0, "#2f2c3f")]), radius=radius),
            Path(f"{name} M1", 0, 0, f"M 0 {s * 0.70:.1f} L {s * 0.30:.1f} {s * 0.44:.1f} L {s * 0.58:.1f} {s * 0.68:.1f} L {s * 0.85:.1f} {s * 0.48:.1f} L {s:.1f} {s * 0.62:.1f} L {s:.1f} {s:.1f} L 0 {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#584d62"),
            Path(f"{name} M2", 0, 0, f"M 0 {s * 0.82:.1f} L {s * 0.42:.1f} {s * 0.64:.1f} L {s:.1f} {s * 0.78:.1f} L {s:.1f} {s:.1f} L 0 {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#352e42"),
        ]
    elif kind == "nocturne_sessions":
        shapes = [
            Rect(f"{name} BG", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#31495b"), GradientStop(0.50, "#4c6c82"), GradientStop(1.0, "#23394a")]), radius=radius),
            Path(f"{name} W1", 0, 0, f"M 0 {s * 0.52:.1f} Q {s * 0.25:.1f} {s * 0.36:.1f} {s * 0.52:.1f} {s * 0.54:.1f} T {s:.1f} {s * 0.48:.1f}", width=s, height=s, viewbox_w=s, viewbox_h=s, fill=None, stroke="#88adc2", stroke_width=1.4),
            Path(f"{name} W2", 0, 0, f"M 0 {s * 0.68:.1f} Q {s * 0.32:.1f} {s * 0.54:.1f} {s * 0.64:.1f} {s * 0.70:.1f} T {s:.1f} {s * 0.62:.1f}", width=s, height=s, viewbox_w=s, viewbox_h=s, fill=None, stroke="#c5dae6", stroke_width=1.1, opacity=0.72),
        ]
    elif kind == "midnight_container":
        shapes = [
            Rect(f"{name} Sky", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#15192a"), GradientStop(0.60, "#2b2f45"), GradientStop(0.74, "#cf8f4a"), GradientStop(1.0, "#131722")]), radius=radius),
            Rect(f"{name} Floor", 0, s * 0.70, s, s * 0.30, fill="#111622"),
        ]
        for i in range(5):
            yy = s * (0.74 + i * 0.06)
            shapes.append(Line(f"{name} H{i}", 0, yy, s, yy, stroke="#476682", stroke_width=0.7, opacity=0.65))
        for i in range(6):
            shapes.append(Line(f"{name} V{i}", s * 0.5, s * 0.70, s * (i / 5.0), s, stroke="#476682", stroke_width=0.7, opacity=0.55))
    elif kind == "gapless_streams":
        shapes = [
            Rect(f"{name} BG", 0, 0, s, s, fill=LinearGradient(150.0, [GradientStop(0.0, "#2f5370"), GradientStop(1.0, "#4a7c9c")]), radius=radius),
            Path(f"{name} P1", 0, 0, f"M {s*0.18:.1f} {s*0.24:.1f} L {s*0.62:.1f} {s*0.14:.1f} L {s*0.62:.1f} {s*0.72:.1f} L {s*0.18:.1f} {s*0.84:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#7eb4d1", opacity=0.62),
            Path(f"{name} P2", 0, 0, f"M {s*0.36:.1f} {s*0.30:.1f} L {s*0.82:.1f} {s*0.22:.1f} L {s*0.82:.1f} {s*0.78:.1f} L {s*0.36:.1f} {s*0.88:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#b4d9ec", opacity=0.60),
        ]
    elif kind == "topo_static":
        shapes = [
            Rect(f"{name} BG", 0, 0, s, s, fill="#111e28", radius=radius),
        ]
        for i in range(8):
            yb = s * (0.28 + i * 0.08)
            p1 = yb - s * (0.12 if i % 2 == 0 else 0.07)
            p2 = yb - s * (0.04 if i % 2 == 0 else 0.14)
            shapes.append(
                Path(
                    f"{name} T{i}",
                    0,
                    0,
                    f"M 0 {yb:.1f} Q {s*0.25:.1f} {p1:.1f} {s*0.50:.1f} {yb - 2:.1f} T {s:.1f} {p2:.1f}",
                    width=s,
                    height=s,
                    viewbox_w=s,
                    viewbox_h=s,
                    fill=None,
                    stroke="#4ea4b5" if i % 2 == 0 else "#2f6b7d",
                    stroke_width=1.0,
                    opacity=0.85,
                )
            )
    elif kind == "amber_circuit":
        shapes = [
            Rect(f"{name} BG", 0, 0, s, s, fill=LinearGradient(135.0, [GradientStop(0.0, "#7f5b3a"), GradientStop(0.48, "#b07d4f"), GradientStop(1.0, "#465564")]), radius=radius),
            Path(f"{name} F1", 0, 0, f"M {s*0.54:.1f} {s*0.50:.1f} L {s:.1f} {s*0.28:.1f} L {s:.1f} {s:.1f} L {s*0.42:.1f} {s:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#556576", opacity=0.65),
            Line(f"{name} Ray1", s * 0.54, s * 0.50, s, s * 0.28, stroke="#e8d0ad", stroke_width=0.9),
            Line(f"{name} Ray2", s * 0.54, s * 0.50, 0, s * 0.72, stroke="#e8d0ad", stroke_width=0.9),
            Line(f"{name} Ray3", s * 0.54, s * 0.50, s * 0.42, s, stroke="#e8d0ad", stroke_width=0.9),
        ]
    elif kind == "wireframe_carto":
        shapes = [
            Rect(f"{name} BG", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#101b29"), GradientStop(1.0, "#1d374e")]), radius=radius),
        ]
        for i in range(9):
            yy = s * (0.24 + i * 0.08)
            dip = s * (0.10 if i < 4 else 0.06)
            shapes.append(
                Path(
                    f"{name} G{i}",
                    0,
                    0,
                    f"M 0 {yy:.1f} L {s*0.22:.1f} {yy-dip:.1f} L {s*0.50:.1f} {yy+dip*0.4:.1f} L {s*0.78:.1f} {yy-dip*0.8:.1f} L {s:.1f} {yy:.1f}",
                    width=s,
                    height=s,
                    viewbox_w=s,
                    viewbox_h=s,
                    fill=None,
                    stroke="#5eb3d6",
                    stroke_width=0.9,
                    opacity=0.80,
                )
            )
    elif kind == "silent_fjord":
        shapes = [
            Rect(f"{name} Sky", 0, 0, s, s, fill=LinearGradient(180.0, [GradientStop(0.0, "#3b4c63"), GradientStop(0.55, "#677c94"), GradientStop(1.0, "#233245")]), radius=radius),
            Circle(f"{name} Moon", s * 0.50, s * 0.28, s * 0.075, fill="#dfe6ee"),
            Path(f"{name} Cliff L", 0, 0, f"M 0 {s*0.22:.1f} L {s*0.36:.1f} {s*0.70:.1f} L 0 {s*0.70:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#223042"),
            Path(f"{name} Cliff R", 0, 0, f"M {s:.1f} {s*0.18:.1f} L {s*0.64:.1f} {s*0.70:.1f} L {s:.1f} {s*0.70:.1f} Z", width=s, height=s, viewbox_w=s, viewbox_h=s, fill="#223042"),
            Rect(f"{name} Fjord", 0, s * 0.70, s, s * 0.30, fill="#192535"),
        ]
    elif kind == "glass_aurora":
        shapes = [
            Rect(f"{name} BG", 0, 0, s, s, fill="#151b2b", radius=radius),
            Circle(f"{name} A1", s * 0.50, s * 0.50, s * 0.36, fill=None, stroke="#7c5ca8", stroke_width=2.2, opacity=0.72),
            Circle(f"{name} A2", s * 0.50, s * 0.50, s * 0.26, fill=None, stroke="#4ea0c8", stroke_width=2.0, opacity=0.80),
            Circle(f"{name} A3", s * 0.50, s * 0.50, s * 0.16, fill=None, stroke="#d17da3", stroke_width=2.0, opacity=0.85),
            Circle(f"{name} Core", s * 0.50, s * 0.50, s * 0.06, fill="#25344b", stroke="#9ad7f0", stroke_width=1.1),
        ]

    shapes.append(Rect(f"{name} Rim", 0, 0, s, s, fill=None, stroke="#2f4458", stroke_width=0.9, radius=radius))
    if size >= 110.0:
        shapes.append(_concept_pill(f"{name} Tag", s, s))
    return Group(name, x, y, shapes)


# ---------------------------------------------------------------------------
# Concept K - Practical library (31k)
# ---------------------------------------------------------------------------

def _build_concept_k() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = [
        Rect("K Window BG", 0, 0, w, h, fill=_BASE_BG),
        # Unified flat header bar
        Rect("K Header BG", 0, 0, w, 46, fill=_HEADER_BG),
        Line("K Header Divider", 0, 46, w, 46, stroke=_BORDER, stroke_width=1.0),
        ImageRect("K Logo", 16, 10, 26, 26, APP_LOGO_PATH, scale_behavior="contain", radius=5.0),
        Text("K Brand", 50, 12, "7ZLAF Studio", font_size=15.0, color=_TEXT, font_weight="SemiBold", width=116),
        Text("K Version", 160, 15, APP_VERSION, font_size=11.5, color=_TEXT_DIM, width=82),
        Text("K Tagline", 248, 15, TAGLINE, font_size=11.5, color=_TEXT_MUTED, width=520),
        _make_switcher_ar("K Switcher", 1262, 11, "K"),
        _make_caption_buttons("K Caption", 1462, 0, 46.0),
        # Single left sidebar
        _make_sidebar(
            "K Sidebar",
            0,
            46,
            216,
            750,
            bg=_SIDEBAR_BG,
            border_right=_BORDER,
            nav_start_y=20,
            active_bg=_ACCENT,
            active_border="#4f89ad",
            nav_radius=4.0,
            nav_h=34.0,
            nav_gap=6.0,
            settings_y=590,
            info_y=642,
            info_radius=5.0,
        ),
        # Center Library header
        Text("K Title", 236, 60, "Library", font_size=26.0, color=_TEXT, font_weight="SemiBold", width=260),
        Text("K Subtitle", 236, 94, "Your music collection — lossless audio, organized by album. (Concept-only)", font_size=12.0, color=_TEXT_DIM, width=520),
        _make_search_box("K Search", 772, 68, 224, 34, "Search library... (Concept-only)"),
        _make_flat_button("K Add Files", 1006, 68, 130, 34, "Add audio files", icon_name="plus", radius=5.0, font_size=11.5),
        _make_flat_button("K Add Folder", 1144, 68, 100, 34, "Add folder", icon_name="folder", radius=5.0, font_size=11.5),
        # Albums row header
        Text("K Albums Heading", 236, 128, "Albums", font_size=13.5, color=_TEXT, font_weight="SemiBold", width=160),
        Text("K Albums Count", 974, 130, "5 shown · Concept-only sample shelf", font_size=11.0, color=_TEXT_MUTED, align="right", width=270),
    ]

    # 5-card flat Albums row
    k_albums = [
        ("Lossless Horizons", DEMO_ARTIST, "2024 • 6 tracks • 7ZLAF v6", "demo", True),
        ("Midnight Cartography", DEMO_ARTIST, "2023 • 8 tracks • FLAC", "midnight_moon", False),
        ("Quiet Currents", DEMO_ARTIST, "2023 • 7 tracks • FLAC", "quiet_currents", False),
        ("Desert Signal", DEMO_ARTIST, "2022 • 9 tracks • FLAC", "desert_signal", False),
        ("Northern Static", DEMO_ARTIST, "2022 • 6 tracks • FLAC", "northern_static", False),
    ]
    for i, (title, artist, meta, art_kind, selected) in enumerate(k_albums):
        cx = 236 + i * 204
        cy = 154
        cw, ch = 192, 248
        children.append(
            Group(
                f"K Album Card {i}",
                cx,
                cy,
                [
                    Rect(
                        f"K AC BG {i}",
                        0,
                        0,
                        cw,
                        ch,
                        fill="#203244" if selected else _CARD_BG,
                        stroke="#55a8d6" if selected else _BORDER,
                        stroke_width=1.4 if selected else 1.0,
                        radius=7.0,
                    ),
                    _cover_art(art_kind, f"K AC Art {i}", 12, 12, 168, radius=5.0),
                    Text(f"K AC Title {i}", 12, 188, title, font_size=13.0, color=_TEXT, font_weight="SemiBold", width=168),
                    Text(f"K AC Artist {i}", 12, 207, artist, font_size=11.0, color=_TEXT_DIM, width=168),
                    Text(f"K AC Meta {i}", 12, 224, meta, font_size=10.5, color=_TEXT_MUTED, width=168),
                ],
            )
        )

    # Selected Album + 6-row table card
    tx, ty, tw, th = 236.0, 418.0, 1008.0, 356.0
    table_children: list[Any] = [
        Rect("K Table BG", 0, 0, tw, th, fill=_CARD_BG, stroke=_BORDER, stroke_width=1.0, radius=7.0),
        Rect("K Table Header Band", 1, 1, tw - 2, 46, fill="#1e2d3b", radius=(6.0, 6.0, 0.0, 0.0)),
        Line("K Table Header Div", 0, 47, tw, 47, stroke=_BORDER, stroke_width=1.0),
        Text("K Sel Title", 16, 14, DEMO_ALBUM, font_size=14.0, color=_TEXT, font_weight="SemiBold", width=140),
        Text("K Sel Meta", 148, 16, f"{DEMO_ARTIST} • 6 tracks • {DEMO_SAMPLE_RATE} • {DEMO_TIME_TOTAL}", font_size=11.5, color=_TEXT_DIM, width=480),
        _make_flat_button("K Artwork Tags", tw - 238, 9, 122, 29, "Artwork & tags", icon_name="metadata", fill="#182532", border=_BORDER_STRONG, link_to=LINK_METADATA, font_size=11.0),
        _make_flat_button("K Play Album", tw - 108, 9, 96, 29, "Play album", icon_name="play", fill=_ACCENT, border="#4f89ad", font_size=11.0),
        # Column headers
        Text("K Col #", 18, 56, "#", font_size=11.0, color=_TEXT_MUTED, width=28),
        Text("K Col Title", 58, 56, "Title", font_size=11.0, color=_TEXT_MUTED, width=360),
        Text("K Col Dur", 498, 56, "Duration", font_size=11.0, color=_TEXT_MUTED, width=82),
        Text("K Col Fmt", 614, 56, "Format", font_size=11.0, color=_TEXT_MUTED, width=96),
        Text("K Col SR", 748, 56, "Sample rate", font_size=11.0, color=_TEXT_MUTED, width=140),
        Text("K Col Audio", 936, 56, "Audio", font_size=11.0, color=_TEXT_MUTED, width=56, align="center"),
        Line("K Col Line", 0, 78, tw, 78, stroke=_BORDER, stroke_width=1.0),
    ]
    for idx, (num, title, dur, fmt, sr, size_txt) in enumerate(TRACK_ROWS):
        ry = 78 + idx * 40
        active = num == "03"
        row_items: list[Any] = []
        if active:
            row_items.append(Rect(f"K Row BG {idx}", 1, 0, tw - 2, 40, fill=_ACCENT))
            row_items.append(_make_play_triangle(f"K Row Play {idx}", 8, 16, size=8.0, color="#8ed7ff"))
        row_items.extend([
            Text(f"K Row Num {idx}", 20, 12, num, font_size=12.0, color="#ffffff" if active else _TEXT_MUTED, width=26),
            Text(f"K Row Title {idx}", 58, 12, f"{num} - {title}", font_size=12.5, color="#ffffff" if active else _TEXT, font_weight="SemiBold" if active else "Regular", width=410),
            Text(f"K Row Dur {idx}", 498, 12, dur, font_size=12.0, color="#ffffff" if active else _TEXT_DIM, width=82),
            Text(f"K Row Fmt {idx}", 614, 12, fmt, font_size=12.0, color="#d8eefc" if active else _TEXT_DIM, width=110),
            Text(f"K Row SR {idx}", 748, 12, sr, font_size=12.0, color="#d8eefc" if active else _TEXT_DIM, width=145),
        ])
        if active:
            row_items.append(_make_waveform_bars(f"K Row Wave {idx}", 954, 13, color="#8ed7ff"))
        else:
            row_items.append(make_icon("volume", 956, 13, size=14.0, color="#5698c4"))
        if idx < 5:
            row_items.append(Line(f"K Row Div {idx}", 0, 40, tw, 40, stroke="#243544", stroke_width=0.8))
        table_children.append(Group(f"K Row {num}", 0, ry, row_items))

    table_children.extend([
        Line("K Table Footer Div", 0, 318, tw, 318, stroke=_BORDER, stroke_width=1.0),
        Text("K Table Footer", 16, 329, "6 tracks • 23.1 MB • 0:27 total • Gapless album container (7ZLAF v6)", font_size=11.0, color=_TEXT_MUTED, width=620),
        Text("K Table Tag", tw - 216, 329, "Concept-only track table", font_size=11.0, color=_TEXT_MUTED, align="right", width=200),
    ])
    children.append(Group("K Selected Album Panel", tx, ty, table_children))

    # Right Now Playing panel
    nx, ny, nw, nh = 1264.0, 62.0, 316.0, 712.0
    children.append(
        Group(
            "K Now Playing Panel",
            nx,
            ny,
            [
                Rect("K NP BG", 0, 0, nw, nh, fill=_CARD_BG, stroke=_BORDER, stroke_width=1.0, radius=7.0),
                Text("K NP Label", 18, 16, "Now Playing", font_size=14.0, color=_TEXT, font_weight="SemiBold", width=130),
                Text("K NP Codec", 150, 18, "7ZLAF v6 • Gapless", font_size=11.0, color=_TEXT_MUTED, align="right", width=148),
                ImageRect("K NP Cover", 20, 48, 276, 276, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=7.0),
                Text("K NP Track", 20, 344, DEMO_TRACK, font_size=18.5, color=_TEXT, font_weight="SemiBold", width=276),
                Text("K NP Artist", 20, 372, DEMO_ARTIST, font_size=12.5, color=_TEXT_DIM, width=276),
                Text("K NP Album", 20, 392, f"{DEMO_ALBUM} • {DEMO_TRACK_POS}", font_size=11.5, color=_TEXT_MUTED, width=276),
                _make_flat_seekbar("K NP Seek", 20, 424, 276),
                Text("K NP Cur", 20, 434, DEMO_TIME_CUR, font_size=11.0, color=_TEXT_DIM, width=48),
                Text("K NP Total", 248, 434, DEMO_TIME_TOTAL, font_size=11.0, color=_TEXT_DIM, align="right", width=48),
                Text("K NP Spec 1", 20, 464, f"{DEMO_TIME_PAIR} • 16-bit / 44.1 kHz • Stereo", font_size=11.5, color=_TEXT_DIM, align="center", width=276),
                Text("K NP Spec 2", 20, 483, "WASAPI Shared • Gapless Album Container", font_size=11.0, color=_TEXT_MUTED, align="center", width=276),
                Line("K NP Div", 20, 520, nw - 20, 520, stroke=_BORDER, stroke_width=1.0),
                Text("K Out Label", 20, 540, "Output device", font_size=11.5, color=_TEXT_MUTED, width=180),
                Rect("K Out Box", 20, 564, 276, 36, fill=_INPUT_BG, stroke=_BORDER_STRONG, stroke_width=1.0, radius=5.0),
                Text("K Out Value", 32, 574, DEMO_DEVICE, font_size=12.0, color=_TEXT, width=230),
                _make_chevron_down("K Out Chev", 274, 579),
                _make_flat_button("K Open Queue", 20, 636, 132, 36, "Open queue", icon_name="play_queue", fill=_CARD_ALT, border=_BORDER_STRONG, link_to=LINK_QUEUE, font_size=11.5),
                _make_flat_button("K Details", 164, 636, 132, 36, "Details", icon_name="metadata", fill=_CARD_ALT, border=_BORDER_STRONG, link_to=LINK_METADATA, font_size=11.5),
            ],
        )
    )

    # Bottom flat transport bar (NO duplicate Mini player tooltip!)
    children.extend([
        Rect("K Transport BG", 0, 796, w, 78, fill="#131e2a"),
        Line("K Transport Top", 0, 796, w, 796, stroke=_BORDER, stroke_width=1.0),
        ImageRect("K TB Cover", 16, 809, 52, 52, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=5.0),
        Text("K TB Track", 80, 816, DEMO_TRACK, font_size=13.5, color=_TEXT, font_weight="SemiBold", width=320),
        Text("K TB Meta", 80, 836, f"{DEMO_ARTIST} — {DEMO_ALBUM}", font_size=11.5, color=_TEXT_DIM, width=340),
        # Center transport cluster
        _make_flat_button("K Shuffle", 576, 818, 114, 34, "Shuffle: Off", icon_name="shuffle", fill="#192634", border=_BORDER, font_size=11.5),
        _make_flat_button("K Prev", 706, 818, 34, 34, "", icon_name="prev", fill="#192634", border=_BORDER),
        _make_flat_pause_button("K Pause", 772, 835, r=23.0),
        _make_flat_button("K Next", 808, 818, 34, 34, "", icon_name="next", fill="#192634", border=_BORDER),
        _make_flat_button("K Loop", 858, 818, 108, 34, "Loop: Off", icon_name="loop", fill="#192634", border=_BORDER, font_size=11.5),
        # Volume slider
        make_icon("volume", 1076, 827, size=16.0, color=_TEXT_DIM),
        Text("K Vol Label", 1098, 828, "Volume", font_size=11.5, color=_TEXT_DIM, width=52),
        _make_flat_seekbar("K Vol Slider", 1158, 835, 198, progress=0.72, fill_color=_AMBER, thumb_r=5.5),
        # Single Mini player & Full screen tiles (y > 730)
        _make_icon_tile_button("K Mini Player", 1424, 809, 76, 52, "mini_player", "Mini player", LINK_MINI_PLAYER),
        _make_icon_tile_button("K Full Screen", 1508, 809, 76, 52, "fullscreen", "Full screen", LINK_FULLSCREEN),
        # Bottom status bar
        Rect("K Status BG", 0, 874, w, 26, fill="#0e161f"),
        Line("K Status Top", 0, 874, w, 874, stroke="#213140", stroke_width=1.0),
        Text("K Status Txt", 16, 880, "Windows taskbar thumbnail media controls connected.", font_size=10.5, color=_TEXT_MUTED, width=520),
        Text("K Status Right", 1160, 880, "Concept-only layout mockup", font_size=10.5, color=_TEXT_MUTED, align="right", width=424),
    ])

    return Artboard(
        slug=CONCEPT_SLUGS_AR["K"],
        name="Concept K - Practical library",
        width=w,
        height=h,
        fill=_BASE_BG,
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept L - Two-pane (31l)
# ---------------------------------------------------------------------------

def _build_concept_l() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = [
        Rect("L Window BG", 0, 0, w, h, fill=_BASE_BG),
        # Slim title bar
        Rect("L Title Bar", 0, 0, w, 36, fill=_WIN_BG),
        Line("L Title Div", 0, 36, w, 36, stroke=_BORDER, stroke_width=1.0),
        ImageRect("L Top Logo", 12, 8, 20, 20, APP_LOGO_PATH, scale_behavior="contain", radius=4.0),
        Text("L Top Title", 38, 10, f"7ZLAF Studio  {APP_VERSION}", font_size=11.5, color=_TEXT_DIM, width=220),
        _make_switcher_ar("L Switcher", 1262, 6, "L"),
        _make_caption_buttons("L Caption", 1462, 0, 36.0),
        # Single left sidebar with brand block
        _make_sidebar(
            "L Sidebar",
            0,
            36,
            216,
            752,
            bg=_SIDEBAR_BG,
            border_right=_BORDER,
            nav_start_y=72,
            active_bg=_ACCENT,
            active_border="#4f89ad",
            nav_radius=4.0,
            nav_h=34.0,
            nav_gap=6.0,
            settings_y=598,
            info_y=648,
            info_radius=5.0,
            brand_block=True,
        ),
        # Main header row
        Text("L Heading", 238, 52, "Library", font_size=26.0, color=_TEXT, font_weight="SemiBold", width=260),
        Text("L Subheading", 238, 86, "A place for your music collection — two-pane view (Concept-only)", font_size=12.0, color=_TEXT_DIM, width=480),
        _make_search_box("L Search", 1244, 62, 332, 34, "Search albums, artists or tracks (Concept-only)"),
        # Left Albums pane
        Text("L Albums Label", 238, 120, "Albums", font_size=13.0, color=_TEXT, font_weight="SemiBold", width=120),
        Text("L Albums Count", 522, 122, "6 albums · Concept-only", font_size=11.0, color=_TEXT_MUTED, align="right", width=168),
    ]

    l_albums = [
        ("Lossless Horizons", DEMO_ARTIST, "2024 • 6 tracks • 7ZLAF v6", "7ZLAF", "demo", True),
        ("Cobalt Glass", "Night Transit", "2021 • 8 tracks • FLAC", "FLAC", "cobalt_glass", False),
        ("Signal Drift", "Field Recordings", "2020 • 5 tracks • FLAC", "FLAC", "signal_drift", False),
        ("Nocturne Sessions", DEMO_ARTIST, "2018 • 4 tracks • WAV", "WAV", "nocturne_sessions", False),
        ("Midnight Container", "Various Artists", "2022 • 10 tracks • 7ZLAF v6", "7ZLAF", "midnight_container", False),
        ("Gapless Streams", "Prism Quartet", "2023 • 7 tracks • FLAC", "FLAC", "gapless_streams", False),
    ]
    for i, (title, artist, meta, pill, art_kind, selected) in enumerate(l_albums):
        ay = 148 + i * 99
        children.append(
            Group(
                f"L Album Item {i}",
                238,
                ay,
                [
                    Rect(
                        f"L AI BG {i}",
                        0,
                        0,
                        452,
                        89,
                        fill="#223647" if selected else _CARD_BG,
                        stroke="#559ec9" if selected else _BORDER,
                        stroke_width=1.3 if selected else 1.0,
                        radius=6.0,
                    ),
                    _cover_art(art_kind, f"L AI Art {i}", 16, 17, 54, radius=4.0),
                    Text(f"L AI Title {i}", 84, 17, title, font_size=14.0, color=_TEXT, font_weight="SemiBold", width=260),
                    Text(f"L AI Artist {i}", 84, 38, artist, font_size=11.5, color=_TEXT_DIM, width=260),
                    Text(f"L AI Meta {i}", 84, 56, meta, font_size=10.5, color=_TEXT_MUTED, width=260),
                    Rect(f"L AI Pill BG {i}", 378, 33, 56, 22, fill="#15212d", stroke=_BORDER_STRONG, stroke_width=0.9, radius=4.0),
                    Text(f"L AI Pill Txt {i}", 378, 38, pill, font_size=10.0, color=_TEXT_DIM, align="center", width=56),
                ],
            )
        )

    # Subtle flat vertical separator between panes
    children.append(Line("L Pane Div", 704, 120, 704, 756, stroke=_BORDER, stroke_width=1.0))

    # Right detail pane (no right inspector column!)
    rx = 724.0
    rw = 852.0
    detail_children: list[Any] = [
        ImageRect("L Det Cover", 0, 0, 124, 124, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=6.0),
        Text("L Det Title", 146, 6, DEMO_ALBUM, font_size=26.0, color=_TEXT, font_weight="SemiBold", width=480),
        Text("L Det Artist", 146, 42, DEMO_ARTIST, font_size=15.0, color=_TEXT_DIM, width=420),
        Text("L Det Meta", 146, 66, f"2024 • 7ZLAF v6 • {DEMO_SAMPLE_RATE} • Stereo • Gapless Album Container", font_size=11.5, color=_TEXT_MUTED, width=640),
        Text("L Det Status", 146, 92, f"Now playing: {DEMO_TRACK} • {DEMO_TRACK_POS} • {DEMO_TIME_PAIR}", font_size=11.5, color=_CYAN, width=460),
        _make_flat_button("L Add Files", rw - 232, 92, 112, 32, "Add files", icon_name="plus", fill="#1a2836", border=_BORDER_STRONG, font_size=11.5),
        _make_flat_button("L Add Folder", rw - 110, 92, 110, 32, "Add folder", icon_name="folder", fill="#1a2836", border=_BORDER_STRONG, font_size=11.5),
        # Spacious 4-column table
        Line("L TH Top", 0, 150, rw, 150, stroke=_BORDER, stroke_width=1.0),
        Text("L TH Num", 24, 160, "#", font_size=11.0, color=_TEXT_MUTED, width=32),
        Text("L TH Title", 68, 160, "TITLE", font_size=11.0, color=_TEXT_MUTED, width=420),
        Text("L TH Dur", 580, 160, "DURATION", font_size=11.0, color=_TEXT_MUTED, width=96, align="right"),
        Text("L TH Fmt", 726, 160, "FORMAT", font_size=11.0, color=_TEXT_MUTED, width=108),
        Line("L TH Bot", 0, 184, rw, 184, stroke=_BORDER, stroke_width=1.0),
    ]
    for idx, (num, title, dur, fmt, _sr, _sz) in enumerate(TRACK_ROWS):
        ry = 186 + idx * 48
        active = num == "03"
        row_items: list[Any] = []
        if active:
            row_items.append(Rect(f"L Row BG {idx}", 0, 2, rw, 44, fill=_ACCENT, stroke="#4d8eb5", stroke_width=1.0, radius=4.0))
            row_items.append(_make_play_triangle(f"L Row Play {idx}", 10, 20, size=8.0, color="#8ed7ff"))
        row_items.extend([
            Text(f"L Row Num {idx}", 24, 16, num, font_size=12.5, color="#ffffff" if active else _TEXT_MUTED, width=32),
            Text(f"L Row Title {idx}", 68, 16, title, font_size=13.0, color="#ffffff" if active else _TEXT, font_weight="SemiBold" if active else "Regular", width=440),
            Text(f"L Row Dur {idx}", 580, 16, dur, font_size=12.5, color="#ffffff" if active else _TEXT_DIM, width=96, align="right"),
            Text(f"L Row Fmt {idx}", 726, 16, fmt, font_size=12.0, color="#dceffa" if active else _TEXT_DIM, width=108),
        ])
        if active:
            row_items.append(_make_waveform_bars(f"L Row Wave {idx}", 228, 17, color="#8ed7ff"))
        if not active and idx < 5:
            row_items.append(Line(f"L Row Sep {idx}", 0, 48, rw, 48, stroke="#243544", stroke_width=0.8))
        detail_children.append(Group(f"L Row {num}", 0, ry, row_items))

    # Calm summary strip at bottom of right pane
    detail_children.extend([
        Line("L Det Footer Line", 0, 504, rw, 504, stroke=_BORDER, stroke_width=1.0),
        Text("L Det Footer L", 0, 518, f"6 tracks • 23.1 MB • {DEMO_TIME_TOTAL} total • Shared output: {DEMO_DEVICE}", font_size=11.5, color=_TEXT_MUTED, width=620),
        Text("L Det Footer R", rw - 210, 518, "Concept-only two-pane view", font_size=11.0, color=_TEXT_MUTED, align="right", width=210),
    ])
    children.append(Group("L Detail Pane", rx, 136, detail_children))

    # Two-tier flat bottom transport bar
    children.extend([
        Rect("L TB BG", 0, 788, w, 112, fill="#131e2a"),
        Line("L TB Top", 0, 788, w, 788, stroke=_BORDER, stroke_width=1.0),
        ImageRect("L TB Cover", 16, 810, 64, 64, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=5.0),
        Text("L TB Track", 96, 822, DEMO_TRACK, font_size=14.0, color=_TEXT, font_weight="SemiBold", width=290),
        Text("L TB Artist", 96, 844, f"{DEMO_ARTIST} - {DEMO_ALBUM}", font_size=11.5, color=_TEXT_DIM, width=300),
        # Upper tier: wide seekbar + Volume slider
        Text("L TB Cur", 416, 807, DEMO_TIME_CUR, font_size=11.0, color=_TEXT_DIM, width=38),
        _make_flat_seekbar("L TB Seek", 458, 814, 784),
        Text("L TB Total", 1250, 807, DEMO_TIME_TOTAL, font_size=11.0, color=_TEXT_DIM, width=38),
        make_icon("volume", 1326, 806, size=15.0, color=_TEXT_DIM),
        Text("L Vol Label", 1348, 807, "Volume", font_size=11.5, color=_TEXT_DIM, width=52),
        _make_flat_seekbar("L Vol Slider", 1404, 814, 172, progress=0.72, fill_color=_AMBER),
        # Lower tier: centered transport controls + single Mini player & Full screen
        _make_flat_button("L Shuffle", 604, 846, 108, 34, "Shuffle: Off", icon_name="shuffle", fill="#192634", border=_BORDER, font_size=11.5),
        _make_flat_button("L Prev", 728, 846, 34, 34, "", icon_name="prev", fill="#192634", border=_BORDER),
        _make_flat_pause_button("L Pause", 796, 863, r=21.0),
        _make_flat_button("L Next", 830, 846, 34, 34, "", icon_name="next", fill="#192634", border=_BORDER),
        _make_flat_button("L Loop", 880, 846, 104, 34, "Loop: Off", icon_name="loop", fill="#192634", border=_BORDER, font_size=11.5),
        _make_flat_button("L Mini Player", 1364, 846, 104, 34, "Mini player", icon_name="mini_player", fill="#192634", border=_BORDER_STRONG, link_to=LINK_MINI_PLAYER, font_size=11.5),
        _make_flat_button("L Full Screen", 1476, 846, 102, 34, "Full screen", icon_name="fullscreen", fill="#192634", border=_BORDER_STRONG, link_to=LINK_FULLSCREEN, font_size=11.5),
    ])

    return Artboard(
        slug=CONCEPT_SLUGS_AR["L"],
        name="Concept L - Two-pane",
        width=w,
        height=h,
        fill=_BASE_BG,
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept M - Track table (31m)
# ---------------------------------------------------------------------------

def _build_concept_m() -> Artboard:
    w, h = 1600.0, 900.0
    children: list[Any] = [
        Rect("M Window BG", 0, 0, w, h, fill=_BASE_BG),
        # Slim title bar
        Rect("M Title Bar", 0, 0, w, 36, fill=_WIN_BG),
        Line("M Title Div", 0, 36, w, 36, stroke=_BORDER, stroke_width=1.0),
        ImageRect("M Top Logo", 12, 8, 20, 20, APP_LOGO_PATH, scale_behavior="contain", radius=4.0),
        Text("M Top Title", 38, 10, f"7ZLAF Studio  {APP_VERSION}", font_size=11.5, color=_TEXT_DIM, width=220),
        _make_switcher_ar("M Switcher", 1262, 6, "M"),
        _make_caption_buttons("M Caption", 1462, 0, 36.0),
        # Clean sub-header bar (NO top-right Settings button!)
        Rect("M Sub Header", 0, 36, w, 46, fill=_HEADER_BG),
        Line("M Sub Header Div", 0, 82, w, 82, stroke=_BORDER, stroke_width=1.0),
        ImageRect("M Brand Logo", 16, 46, 26, 26, APP_LOGO_PATH, scale_behavior="contain", radius=5.0),
        Text("M Brand", 50, 48, "7ZLAF Studio", font_size=15.0, color=_TEXT, font_weight="SemiBold", width=116),
        Text("M Ver", 160, 51, APP_VERSION, font_size=11.5, color=_TEXT_DIM, width=82),
        Text("M Tagline", 248, 51, TAGLINE, font_size=11.5, color=_TEXT_MUTED, width=520),
        Rect("M Concept Badge", 1436, 48, 144, 22, fill="#121c27", stroke=_BORDER_STRONG, stroke_width=0.8, radius=4.0),
        Text("M Concept Badge Txt", 1436, 53, "Concept-only table view", font_size=10.5, color=_TEXT_DIM, align="center", width=144),
        # Single left sidebar (Settings strictly near bottom, y > 480)
        _make_sidebar(
            "M Sidebar",
            0,
            82,
            216,
            694,
            bg=_SIDEBAR_BG,
            border_right=_BORDER,
            nav_start_y=18,
            active_bg=_ACCENT,
            active_border="#4f89ad",
            nav_radius=4.0,
            nav_h=34.0,
            nav_gap=6.0,
            settings_y=536,
            info_y=588,
            info_radius=5.0,
        ),
        # Main header
        Text("M Heading", 236, 98, "Library", font_size=24.0, color=_TEXT, font_weight="SemiBold", width=220),
        Text("M Subheading", 236, 128, "All tracks in your music collection (Concept-only track table)", font_size=12.0, color=_TEXT_DIM, width=480),
        Text("M Top Stats", 1296, 122, f"6 tracks • 1 album • {DEMO_ALBUM}", font_size=12.0, color=_TEXT_DIM, align="right", width=284),
        # Toolbar
        _make_flat_button("M Add Files", 236, 162, 108, 34, "Add files", icon_name="plus", fill="#1a2836", border=_BORDER_STRONG, font_size=11.5),
        _make_flat_button("M Add Folder", 354, 162, 114, 34, "Add folder", icon_name="folder", fill="#1a2836", border=_BORDER_STRONG, font_size=11.5),
        _make_flat_button("M Artwork Tags", 478, 162, 144, 34, "Artwork and tags", icon_name="metadata", fill="#1a2836", border=_BORDER_STRONG, link_to=LINK_METADATA, font_size=11.5),
        _make_search_box("M Search", 1216, 162, 364, 34, "Search title, artist or album... (Concept-only)"),
    ]

    # Full-width 7-column bordered table with subtle vertical dividers
    tx, ty, tw, th = 236.0, 210.0, 1344.0, 494.0
    col_widths = [376.0, 248.0, 218.0, 104.0, 130.0, 138.0, 130.0]
    col_names = ["Title ↓", "Artist", "Album", "Duration", "Format", "Sample rate", "Size"]
    col_aligns = ["left", "left", "left", "right", "left", "right", "right"]
    col_xs: list[float] = []
    acc = 0.0
    for cw in col_widths:
        col_xs.append(acc)
        acc += cw

    table_items: list[Any] = [
        Rect("M Table BG", 0, 0, tw, th, fill="#121b25", stroke=_BORDER_STRONG, stroke_width=1.0, radius=4.0),
        Rect("M TH BG", 1, 1, tw - 2, 38, fill="#1b2936", radius=(3.0, 3.0, 0.0, 0.0)),
        Line("M TH Bot", 0, 39, tw, 39, stroke=_BORDER_STRONG, stroke_width=1.0),
    ]
    for ci, (cx, cw, cname, calign) in enumerate(zip(col_xs, col_widths, col_names, col_aligns)):
        table_items.append(
            Text(f"M TH {ci}", cx + 16, 12, cname, font_size=11.5, color=_TEXT, font_weight="SemiBold", align=calign, width=cw - 32)
        )
        if ci > 0:
            table_items.append(Line(f"M Col Div {ci}", cx, 1, cx, th - 1, stroke="#213140", stroke_width=0.9))

    for idx, (num, title, dur, fmt, _sr, size_txt) in enumerate(TRACK_ROWS):
        ry = 39 + idx * 44
        active = num == "03"
        row_items: list[Any] = []
        if active:
            row_items.append(Rect(f"M Row BG {idx}", 1, 0, tw - 2, 44, fill=_ACCENT))
            row_items.append(_make_play_triangle(f"M Row Play {idx}", 10, 18, size=8.0, color="#9ee0ff"))
        vals = [f"{num} - {title}", DEMO_ARTIST, DEMO_ALBUM, dur, fmt, "44.1 kHz", size_txt]
        for ci, (cx, cw, val, calign) in enumerate(zip(col_xs, col_widths, vals, col_aligns)):
            pad_l = 24.0 if ci == 0 else 16.0
            row_items.append(
                Text(
                    f"M Row {idx} C{ci}",
                    cx + pad_l,
                    14,
                    val,
                    font_size=12.0,
                    color="#ffffff" if active else (_TEXT if ci == 0 else _TEXT_DIM),
                    font_weight="SemiBold" if (active and ci == 0) else "Regular",
                    align=calign,
                    width=cw - pad_l - 16.0,
                )
            )
        row_items.append(Line(f"M Row Bot {idx}", 0, 44, tw, 44, stroke="#223242", stroke_width=0.9))
        table_items.append(Group(f"M Row {num}", 0, ry, row_items))

    children.append(Group("M Track Table", tx, ty, table_items))

    # Footer ledger + green-dot Playing indicator
    children.extend([
        Text("M Ledger L", 238, 718, f"6 tracks • 1 album • {DEMO_TIME_TOTAL} total • 23.1 MB", font_size=11.5, color=_TEXT_MUTED, width=420),
        Text("M Ledger R", 1080, 718, "7ZLAF v6 • 16-bit • 44.1 kHz • Stereo • Gapless Album Container", font_size=11.5, color=_TEXT_MUTED, align="right", width=500),
        Circle("M Play Dot", 244, 747, 4.0, fill=_GREEN),
        Text("M Play Status", 256, 740, f"Playing {DEMO_TRACK} ({DEMO_TRACK_POS})  •  {DEMO_TIME_PAIR}", font_size=12.0, color=_TEXT_DIM, width=540),
        Text("M Library Edition", 1180, 740, f"Library: {DEMO_ALBUM} (Concept-only)", font_size=11.5, color=_TEXT_MUTED, align="right", width=400),
    ])

    # Flat bottom transport bar with clean Prev | Pause | Stop | Next (NO duplicate Next!)
    children.extend([
        Rect("M TB BG", 0, 774, w, 100, fill="#131e2a"),
        Line("M TB Top", 0, 774, w, 774, stroke=_BORDER, stroke_width=1.0),
        Text("M TB Cur", 20, 782, DEMO_TIME_CUR, font_size=11.0, color=_TEXT_DIM, width=40),
        Text("M TB Total", 1540, 782, DEMO_TIME_TOTAL, font_size=11.0, color=_TEXT_DIM, align="right", width=40),
        _make_flat_seekbar("M TB Seek", 20, 801, 1560),
        Text("M TB Track", 20, 813, f"{DEMO_TRACK} — {DEMO_ARTIST} • {DEMO_ALBUM}", font_size=12.0, color=_TEXT, font_weight="SemiBold", width=520),
        make_icon("volume", 1218, 812, size=14.0, color=_TEXT_DIM),
        Text("M TB Device", 1238, 813, f"Shared: {DEMO_DEVICE} (Windows)", font_size=11.5, color=_TEXT_DIM, width=342),
        # Clean cluster: Shuffle: Off | Prev | Pause | Stop | Next | Loop: Off
        _make_flat_button("M Shuffle", 502, 835, 108, 32, "Shuffle: Off", icon_name="shuffle", fill="#192634", border=_BORDER, font_size=11.5),
        _make_flat_button("M Prev", 624, 835, 34, 32, "", icon_name="prev", fill="#192634", border=_BORDER),
        _make_flat_pause_button("M Pause", 692, 851, r=19.5),
        _make_flat_button("M Stop", 726, 835, 34, 32, "", icon_name="stop_square", fill="#192634", border=_BORDER),
        _make_flat_button("M Next", 768, 835, 34, 32, "", icon_name="next", fill="#192634", border=_BORDER),
        _make_flat_button("M Loop", 816, 835, 104, 32, "Loop: Off", icon_name="loop", fill="#192634", border=_BORDER, font_size=11.5),
        # Volume slider
        make_icon("volume", 1044, 844, size=15.0, color=_TEXT_DIM),
        Text("M Vol Label", 1066, 845, "Volume", font_size=11.5, color=_TEXT_DIM, width=52),
        _make_flat_seekbar("M Vol Slider", 1122, 851, 178, progress=0.72, fill_color=_AMBER),
        # Single Mini player & Full screen (y > 730)
        _make_flat_button("M Mini Player", 1364, 836, 104, 30, "Mini player", icon_name="mini_player", fill="#192634", border=_BORDER_STRONG, link_to=LINK_MINI_PLAYER, font_size=11.5),
        _make_flat_button("M Full Screen", 1476, 836, 104, 30, "Full screen", icon_name="fullscreen", fill="#192634", border=_BORDER_STRONG, link_to=LINK_FULLSCREEN, font_size=11.5),
        # Bottom status strip
        Rect("M Status BG", 0, 874, w, 26, fill="#0e161f"),
        Line("M Status Top", 0, 874, w, 874, stroke="#213140", stroke_width=1.0),
        Text("M Status Txt", 20, 880, "Windows taskbar thumbnail media controls connected.", font_size=10.5, color=_TEXT_MUTED, width=520),
    ])

    return Artboard(
        slug=CONCEPT_SLUGS_AR["M"],
        name="Concept M - Track table",
        width=w,
        height=h,
        fill=_BASE_BG,
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept N - Fluent dark (31n) — exact uppercase "7ZLAF" everywhere!
# ---------------------------------------------------------------------------

def _build_concept_n() -> Artboard:
    w, h = 1600.0, 900.0
    n_base = "#111922"
    n_card = "#18232f"
    n_border = "#28394a"
    n_cyan = "#4cc2ff"

    children: list[Any] = [
        Rect("N Window BG", 0, 0, w, h, fill=n_base),
        # Minimal Win11 Fluent dark title bar
        Rect("N Title Bar", 0, 0, w, 38, fill=n_base),
        ImageRect("N Logo", 16, 8, 22, 22, APP_LOGO_PATH, scale_behavior="contain", radius=5.0),
        Text("N Brand", 46, 10, "7ZLAF Studio", font_size=13.5, color=_TEXT, font_weight="SemiBold", width=112),
        Text("N Version", 150, 12, APP_VERSION, font_size=11.0, color=_TEXT_MUTED, width=82),
        _make_switcher_ar("N Switcher", 1262, 7, "N"),
        _make_caption_buttons("N Caption", 1462, 0, 38.0),
        # Single left sidebar with 3px cyan left indicator bar on active Library item
        _make_sidebar(
            "N Sidebar",
            0,
            38,
            216,
            780,
            bg=n_base,
            border_right="#1f2d3c",
            nav_start_y=18,
            active_bg="#20303f",
            active_border=None,
            active_bar_color=n_cyan,
            nav_radius=6.0,
            nav_h=36.0,
            nav_gap=6.0,
            settings_y=616,
            info_y=666,
            info_radius=8.0,
        ),
        # Center header row
        Text("N Heading", 228, 54, "Library", font_size=26.0, color=_TEXT, font_weight="SemiBold", width=220),
        Text("N Subheading", 228, 88, "Your music collection — lossless and ready to play. (Concept-only)", font_size=12.0, color=_TEXT_DIM, width=480),
        _make_search_box("N Search", 832, 64, 352, 32, "Search title, artist or album... (Concept-only)", fill=n_card, border=n_border, radius=6.0, trailing_icon=True),
        _make_grid_list_toggle("N View Toggle", 1194, 64, active="grid", radius=6.0),
    ]

    # 6-card horizontal Fluent album row
    n_albums = [
        ("Lossless Horizons", DEMO_ARTIST, "2024 • 6 tracks • 7ZLAF v6", "demo", True),
        ("Northern Static", "A. Meridian", "2023 • 9 tracks • FLAC", "topo_static", False),
        ("Amber Circuit", "K. Lowell", "2022 • 8 tracks • FLAC", "amber_circuit", False),
        ("Midnight Cartography", "The Field Notes", "2023 • 7 tracks • FLAC", "wireframe_carto", False),
        ("Silent Fjord", "Elena Voss", "2021 • 10 tracks • FLAC", "silent_fjord", False),
        ("Glass Aurora", "Index Seven", "2024 • 5 tracks • FLAC", "glass_aurora", False),
    ]
    for i, (title, artist, meta, art_kind, selected) in enumerate(n_albums):
        ax = 228 + i * 172
        card_items: list[Any] = [
            Rect(
                f"N AC BG {i}",
                0,
                0,
                162,
                252,
                fill="#1d2d3d" if selected else n_card,
                stroke=n_cyan if selected else n_border,
                stroke_width=1.2 if selected else 1.0,
                radius=8.0,
            ),
            _cover_art(art_kind, f"N AC Art {i}", 11, 11, 140, radius=6.0),
            Text(f"N AC Title {i}", 11, 162, title, font_size=12.0, color=_TEXT, font_weight="SemiBold", width=140),
            Text(f"N AC Artist {i}", 11, 181, artist, font_size=11.0, color=_TEXT_DIM, width=140),
            Text(f"N AC Meta {i}", 11, 198, meta, font_size=9.5, color=_TEXT_MUTED, width=140),
        ]
        if selected:
            card_items.extend([
                Rect("N AC Pill BG", 11, 222, 58, 19, fill="#122130", stroke="#385b75", stroke_width=0.8, radius=4.0),
                Text("N AC Pill Txt", 11, 226, "7ZLAF v6", font_size=9.5, color=n_cyan, align="center", width=58),
            ])
        children.append(Group(f"N Album Card {i}", ax, 122, card_items))

    # Fluent track card with 3px cyan active left bar on row 03
    tx, ty, tw, th = 228.0, 392.0, 1022.0, 404.0
    t_items: list[Any] = [
        Rect("N Table BG", 0, 0, tw, th, fill=n_card, stroke=n_border, stroke_width=1.0, radius=8.0),
        Text("N Table Title", 20, 18, DEMO_ALBUM, font_size=15.0, color=_TEXT, font_weight="SemiBold", width=200),
        Text("N Table Sub", 20, 40, f"{DEMO_ARTIST} • 6 tracks • {DEMO_TIME_TOTAL} • Concept-only", font_size=11.5, color=_TEXT_MUTED, width=420),
        _make_flat_button("N Add Files", tw - 166, 20, 104, 30, "Add files", icon_name="plus", fill="#202e3d", border=n_border, radius=6.0, font_size=11.5),
        _make_flat_button("N More", tw - 54, 20, 34, 30, "···", fill="#202e3d", border=n_border, radius=6.0, font_size=13.0),
        # Columns
        Text("N TH Num", 26, 76, "#", font_size=11.0, color=_TEXT_MUTED, width=28),
        Text("N TH Title", 70, 76, "Title", font_size=11.0, color=_TEXT_MUTED, width=420),
        Text("N TH Format", 580, 76, "Format", font_size=11.0, color=_TEXT_MUTED, width=240),
        Text("N TH Length", 914, 76, "Length", font_size=11.0, color=_TEXT_MUTED, width=82, align="right"),
        Line("N TH Div", 16, 100, tw - 16, 100, stroke=n_border, stroke_width=1.0),
    ]
    for idx, (num, title, dur, fmt, _sr, _sz) in enumerate(TRACK_ROWS):
        ry = 104 + idx * 48
        active = num == "03"
        row_items: list[Any] = []
        if active:
            row_items.append(Rect(f"N Row BG {idx}", 10, 2, tw - 20, 44, fill="#203647", radius=6.0))
            row_items.append(Rect(f"N Row Bar {idx}", 12, 10, 3.0, 28, fill=n_cyan, radius=1.5))
            row_items.append(_make_waveform_bars(f"N Row Wave {idx}", 28, 17, color=n_cyan, heights=(7, 13, 9, 12)))
        else:
            row_items.append(Text(f"N Row Num {idx}", 26, 16, str(idx + 1), font_size=12.0, color=_TEXT_MUTED, width=24))
        fmt_label = f"{fmt} • 44.1 kHz • Gapless" if active else f"{fmt} • 44.1 kHz"
        row_items.extend([
            Text(f"N Row Title {idx}", 70, 16, f"{num} - {title}", font_size=12.5, color=n_cyan if active else _TEXT, font_weight="SemiBold" if active else "Regular", width=460),
            Text(f"N Row Fmt {idx}", 580, 16, fmt_label, font_size=12.0, color=_TEXT_DIM, width=280),
            Text(f"N Row Len {idx}", 914, 16, dur, font_size=12.0, color=_TEXT if active else _TEXT_DIM, width=82, align="right"),
        ])
        if idx < 5 and not active:
            row_items.append(Line(f"N Row Sep {idx}", 20, 48, tw - 20, 48, stroke="#213140", stroke_width=0.8))
        t_items.append(Group(f"N Row {num}", 0, ry, row_items))

    children.append(Group("N Track Card", tx, ty, t_items))

    # Right Fluent inspector card
    children.append(
        Group(
            "N Inspector",
            1268,
            54,
            [
                Rect("N Ins BG", 0, 0, 310, 742, fill=n_card, stroke=n_border, stroke_width=1.0, radius=8.0),
                Text("N Ins NP", 20, 20, "NOW PLAYING", font_size=10.5, color=_TEXT_MUTED, font_weight="SemiBold", width=220),
                ImageRect("N Ins Cover", 20, 44, 270, 270, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=8.0),
                Text("N Ins Track", 20, 332, DEMO_TRACK, font_size=18.5, color=_TEXT, font_weight="SemiBold", width=270),
                Text("N Ins Artist", 20, 360, DEMO_ARTIST, font_size=12.5, color=_TEXT_DIM, width=270),
                Text("N Ins Album", 20, 380, f"{DEMO_ALBUM} • {DEMO_TRACK_POS}", font_size=11.5, color=_TEXT_MUTED, width=270),
                _make_flat_seekbar("N Ins Seek", 20, 412, 270, fill_color=n_cyan, thumb_color="#ffffff"),
                Text("N Ins Cur", 20, 422, DEMO_TIME_CUR, font_size=11.0, color=_TEXT_DIM, width=48),
                Text("N Ins Total", 242, 422, DEMO_TIME_TOTAL, font_size=11.0, color=_TEXT_DIM, align="right", width=48),
                Text("N Ins Spec 1", 20, 452, f"{DEMO_TIME_PAIR} • 7ZLAF v6 • 16-bit / 44.1 kHz", font_size=11.0, color=_TEXT_DIM, align="center", width=270),
                Text("N Ins Spec 2", 20, 470, "Stereo • Gapless Album Container", font_size=11.0, color=_TEXT_MUTED, align="center", width=270),
                Line("N Ins Div 1", 20, 508, 290, 508, stroke=n_border, stroke_width=1.0),
                Text("N Out Hdr", 20, 526, "OUTPUT", font_size=10.5, color=_TEXT_MUTED, font_weight="SemiBold", width=180),
                make_icon("volume", 20, 560, size=16.0, color=_TEXT_DIM),
                Text("N Out Device", 46, 554, DEMO_DEVICE, font_size=12.0, color=_TEXT, width=220),
                Text("N Out Mode", 46, 576, "Shared (Windows)", font_size=11.0, color=_TEXT_MUTED, width=200),
                _make_chevron_down("N Out Chev", 276, 564),
                Line("N Ins Div 2", 20, 616, 290, 616, stroke=n_border, stroke_width=1.0),
                Text("N Fmt Hdr", 20, 634, "FORMAT", font_size=10.5, color=_TEXT_MUTED, font_weight="SemiBold", width=180),
                Text("N Fmt Line 1", 20, 662, "7ZLAF v6 • WASAPI Shared", font_size=12.5, color=_TEXT, width=270),
                Text("N Fmt Line 2", 20, 684, "Bit-perfect where available", font_size=11.0, color=_TEXT_MUTED, width=270),
            ],
        )
    )

    # Minimal Win11 Fluent bottom transport bar
    children.extend([
        Rect("N TB BG", 0, 818, w, 82, fill=n_base),
        Line("N TB Top", 0, 818, w, 818, stroke=n_border, stroke_width=1.0),
        ImageRect("N TB Cover", 18, 835, 48, 48, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=6.0),
        Text("N TB Track", 78, 840, f"{DEMO_TRACK} — {DEMO_ARTIST}", font_size=13.0, color=_TEXT, font_weight="SemiBold", width=440),
        Text("N TB Album", 78, 860, DEMO_ALBUM, font_size=11.5, color=_TEXT_DIM, width=300),
        # Center minimal controls
        make_icon("shuffle", 682, 844, size=16.0, color=_TEXT_DIM),
        Text("N Shuffle Off", 670, 865, "Off", font_size=10.0, color=_TEXT_MUTED, align="center", width=40),
        make_icon("prev", 734, 849, size=16.0, color=_TEXT),
        _make_flat_pause_button("N Pause", 800, 858, r=22.0, fill=_ACCENT_BLUE, border=n_cyan),
        make_icon("next", 850, 849, size=16.0, color=_TEXT),
        make_icon("loop", 902, 844, size=16.0, color=_TEXT_DIM),
        Text("N Loop Off", 890, 865, "Off", font_size=10.0, color=_TEXT_MUTED, align="center", width=40),
        # Volume slider
        make_icon("volume", 1184, 851, size=15.0, color=_TEXT_DIM),
        Text("N Vol Label", 1206, 852, "Volume", font_size=11.5, color=_TEXT_DIM, width=52),
        _make_flat_seekbar("N Vol Slider", 1264, 859, 134, progress=0.72, fill_color="#d8e3ec", thumb_color="#ffffff"),
        # Single compact Mini player & Full screen tiles (y > 730)
        _make_icon_tile_button("N Mini Player", 1424, 833, 74, 52, "mini_player", "Mini player", LINK_MINI_PLAYER, fill=n_card, border=n_border, radius=6.0),
        _make_icon_tile_button("N Full Screen", 1506, 833, 74, 52, "fullscreen", "Full screen", LINK_FULLSCREEN, fill=n_card, border=n_border, radius=6.0),
    ])

    return Artboard(
        slug=CONCEPT_SLUGS_AR["N"],
        name="Concept N - Fluent dark",
        width=w,
        height=h,
        fill=n_base,
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Public export
# ---------------------------------------------------------------------------

def build_desktop_flat_concept_artboards() -> list[Artboard]:
    """Return the 4 flat matte desktop layout concept artboards (31k..31n)."""
    return [
        _build_concept_k(),
        _build_concept_l(),
        _build_concept_m(),
        _build_concept_n(),
    ]
