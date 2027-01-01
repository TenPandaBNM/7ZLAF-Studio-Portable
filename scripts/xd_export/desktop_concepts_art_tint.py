"""Concept U, Concept V, and WMP Art-Tint Button Style Sheet artboards.

Exported by `build_desktop_art_tint_artboards()` (3 native XD artboards,
category "06 - UI Layout Concepts", escape_to "01-music-player-dark"):
  - 31u-concept-u-dark-art-tint          ("Concept U - Dark art tint", 1600x900)
  - 31v-concept-v-light-art-tint         ("Concept V - Light art tint", 1600x900)
  - 31w-button-style-sheet-wmp-art-tint  ("Button style sheet - WMP art tint", 1600x1000)

Benjamin's Button Colour Rule:
  - Buttons stay DARK in the dark theme (#0b1b33 / #15283a dark glass faces)
    and LIGHT in the light theme (#edf5fc / #f2f6fb light silver-white faces).
  - Only the glass tint / rim / active glow / selected fill is recolourable by
    the album art colour functions ("tint follows current artwork; shape and
    contrast unchanged").

All artwork and chrome are built from native Adobe XD scenegraph primitives
using `APP_LOGO_PATH` and `DEMO_COVER_ART_PATH`. Zero embedded `.webp`
screenshots; zero `background=True` blurs (uses simulated workspace artwork
blur `Blur(amount=18.0, background=False)` matching b5 Aero parity).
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
from .theme_tokens import DARK_THEME, LIGHT_THEME, aero_shaft_gradient, soft_shadow

# ---------------------------------------------------------------------------
# Constants, slugs & links (22 items: b5 | A..R | U | V | Btn — NO S or T!)
# ---------------------------------------------------------------------------

CATEGORY_CONCEPTS = "06 - UI Layout Concepts"
ESCAPE_TARGET = "01-music-player-dark"
APP_VERSION = "0.0.6.2-b5"
TAGLINE = "Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF"
DEMO_ALBUM = "Lossless Horizons"
DEMO_ARTIST = "7ZLAF Studio Ensemble"
DEMO_TRACK = "03 - Prism Contiguity"
DEMO_TRACK_SHORT = "Prism Contiguity"
DEMO_DEVICE = "Headphones (Realtek USB Audio)"
DEMO_CODEC = "7ZLAF v6"
DEMO_FORMAT = "16-bit / 44.1 kHz"
DEMO_TIME = "0:10 / 0:27"
DEMO_PROGRESS = 10.0 / 27.0

W = 1600.0
H_CONCEPT = 900.0
H_SHEET = 1000.0
HEADER_H = 48.0
SIDEBAR_W = 200.0
DOCK_H = 120.0
FOOTER_H = 26.0
DOCK_Y = H_CONCEPT - FOOTER_H - DOCK_H  # 754.0
WORK_X = SIDEBAR_W
WORK_Y = HEADER_H
WORK_W = W - SIDEBAR_W                  # 1400.0
WORK_H = DOCK_Y - WORK_Y                # 706.0

CONCEPT_SLUGS_UV: dict[str, str] = {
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

SLUG_U = CONCEPT_SLUGS_UV["U"]
SLUG_V = CONCEPT_SLUGS_UV["V"]
SLUG_BTN = CONCEPT_SLUGS_UV["Btn"]

LINK_QUEUE = "03-play-queue"
LINK_CD_RIPPER = "04-cd-ripper"
LINK_SINGLE_TRACK = "05-single-track"
LINK_BATCH_CONVERTER = "06-batch-converter"
LINK_METADATA = "07-metadata-editor"
LINK_SETTINGS = "08-settings-appearance"
LINK_MINI_PLAYER = "16a-mini-player-active"
LINK_FULLSCREEN = "17-fullscreen-player"
LINK_MIN_WINDOW = "01c-music-player-min-860x620"

# Sampled warm Lossless Horizons artwork palette
ART_ORANGE = "#ff8a3d"
ART_ORANGE_HI = "#ffb074"
ART_ORANGE_DEEP = "#b84f1b"
ART_MAGENTA = "#e94d9e"
ART_MAGENTA_DEEP = "#9b2a6c"
ART_CYAN = "#2ec4b6"
ART_GREEN = "#4cc96f"
ART_BLUE = "#2e9bff"

# Single left-sidebar nav items (each appears exactly once at x < 240)
SIDEBAR_ITEMS: list[tuple[str, str, str | None]] = [
    ("Library", "music_player", None),
    ("Queue", "play_queue", LINK_QUEUE),
    ("CD ripper", "cd_ripper", LINK_CD_RIPPER),
    ("Single track", "single_track", LINK_SINGLE_TRACK),
    ("Batch converter", "batch_converter", LINK_BATCH_CONVERTER),
    ("Metadata", "metadata", LINK_METADATA),
]

# Concept-only 6-track Lossless Horizons table (durations sum to exactly 0:27)
TRACK_ROWS: list[tuple[str, str, str, str, str, str, str, str]] = [
    ("01", "First Light", "0:04", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "Lossless Horizons"),
    ("02", "Horizon Drift", "0:05", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "Lossless Horizons"),
    ("03", "Prism Contiguity", "0:05", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "Lossless Horizons"),
    ("04", "Nocturne for Gapless Streams", "0:04", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "Lossless Horizons"),
    ("05", "Where Light Pools", "0:05", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "Lossless Horizons"),
    ("06", "Lossless Horizons", "0:04", "7ZLAF v6", "16-bit", "44.1 kHz", "Library", "Lossless Horizons"),
]

# Concept-only 6-album shelf
ALBUM_SHELF: list[tuple[str, str, str, str]] = [
    ("Lossless Horizons", "7ZLAF Studio Ensemble", "2024 · 6 tracks", "demo"),
    ("Night Drive", "Midnight Static", "2023 · 8 tracks", "night_drive"),
    ("Northern Light", "Eira Solen", "2024 · 7 tracks", "northern"),
    ("Glass Tides", "Aural Coast", "2022 · 9 tracks", "glass_tides"),
    ("Analog Skies", "Vector Fields", "2023 · 5 tracks", "analog_skies"),
    ("Silent Atlas", "Low Orbit", "2024 · 10 tracks", "silent_atlas"),
]

# 10-band EQ captions + demo knob positions (0.0 bottom .. 1.0 top)
EQ_BANDS: list[tuple[str, float]] = [
    ("31", 0.48),
    ("62", 0.58),
    ("125", 0.44),
    ("250", 0.52),
    ("500", 0.60),
    ("1k", 0.54),
    ("2k", 0.46),
    ("4k", 0.62),
    ("8k", 0.52),
    ("16k", 0.48),
]


# ---------------------------------------------------------------------------
# Color & theme palette helpers
# ---------------------------------------------------------------------------

def _mix_hex(hex_a: str, hex_b: str, t: float) -> str:
    t = max(0.0, min(1.0, t))
    a = hex_a.lstrip("#")
    b = hex_b.lstrip("#")
    r = int(round(int(a[0:2], 16) * (1.0 - t) + int(b[0:2], 16) * t))
    g = int(round(int(a[2:4], 16) * (1.0 - t) + int(b[2:4], 16) * t))
    bl = int(round(int(a[4:6], 16) * (1.0 - t) + int(b[4:6], 16) * t))
    return f"#{r:02x}{g:02x}{bl:02x}"


def _palette(dark: bool) -> dict[str, str]:
    if dark:
        return {
            "base_bg": "#0b192b",
            "header_bg": "#0f2238",
            "header_bg_2": "#132942",
            "sidebar_bg_top": "#0b1b30",
            "sidebar_bg_bot": "#091524",
            "panel_bg": "#0e2036",
            "panel_bg_deep": "#0b1829",
            "panel_border": "#4a7396",
            "panel_highlight": "#b5dcff",
            "divider": "#2d4c68",
            "text_primary": "#edf5fc",
            "text_title": "#f5faff",
            "text_muted": "#a8c4da",
            "text_dim": "#7d9fb8",
            "link": "#ffb074",
            "link_alt": "#8ed7ff",
            # Buttons stay DARK in dark theme
            "btn_top": "#1f3752",
            "btn_mid": "#15283a",
            "btn_bot": "#0b1b33",
            "btn_hover_top": "#2d4d6e",
            "btn_hover_bot": "#142a44",
            "btn_border": "#587fa1",
            "btn_inner_rim": "#ffffff",
            "btn_fg": "#eef6fc",
            "pill_bg_top": "#1d334c",
            "pill_bg_bot": "#0b1b33",
            "pill_border": "#587fa1",
            "input_bg": "#0b1829",
            "input_border": "#4a7191",
            "row_alt": "#12263f",
            "dock_top": "#142942",
            "dock_bot": "#0a1728",
            "footer_bg": "#08121f",
            "eq_track": "#1a334d",
            "card_bg": "#11243b",
            "card_border": "#3b6080",
            "chrome_hi": "#d7e6f2",
            "chrome_mid": "#7f99b0",
            "chrome_dark": "#233648",
            "badge_bg": "#162d45",
            "badge_border": "#567d9e",
        }
    return {
        "base_bg": LIGHT_THEME["content_bg"],
        "header_bg": "#cbe2f2",
        "header_bg_2": "#dcecf8",
        "sidebar_bg_top": "#e5f0f9",
        "sidebar_bg_bot": "#d2e5f3",
        "panel_bg": "#f2f7fc",
        "panel_bg_deep": "#e7f1fa",
        "panel_border": "#92b7d1",
        "panel_highlight": "#ffffff",
        "divider": "#b0cde0",
        "text_primary": "#162e42",
        "text_title": "#0f283d",
        "text_muted": "#45637a",
        "text_dim": "#5f7d94",
        "link": "#b84e18",
        "link_alt": "#0b5f9e",
        # Buttons stay LIGHT in light theme
        "btn_top": "#f8fbff",
        "btn_mid": "#edf5fc",
        "btn_bot": "#dce8f4",
        "btn_hover_top": "#ffffff",
        "btn_hover_bot": "#e3eef8",
        "btn_border": "#88adc9",
        "btn_inner_rim": "#ffffff",
        "btn_fg": "#163047",
        "pill_bg_top": "#f4f9fe",
        "pill_bg_bot": "#dbe8f4",
        "pill_border": "#8db0cb",
        "input_bg": "#ffffff",
        "input_border": "#8cb0ca",
        "row_alt": "#e6f0f8",
        "dock_top": "#d8e9f6",
        "dock_bot": "#c4daec",
        "footer_bg": "#c9deee",
        "eq_track": "#aec9de",
        "card_bg": "#edf5fc",
        "card_border": "#a4c2d8",
        "chrome_hi": "#ffffff",
        "chrome_mid": "#b4c8d9",
        "chrome_dark": "#6d889e",
        "badge_bg": "#e4eff8",
        "badge_border": "#8fb2cc",
    }


def _dark_button_grad(tint: str | None = None, hover: bool = False) -> LinearGradient:
    """WMP10 dark-navy glossy button gradient (buttons stay dark)."""
    if tint:
        top = _mix_hex("#223a54" if not hover else "#2f4d6d", tint, 0.24 if not hover else 0.34)
        mid = _mix_hex("#15283a", tint, 0.16 if not hover else 0.24)
        bot = _mix_hex("#0b1b33", tint, 0.14 if not hover else 0.20)
    elif hover:
        top, mid, bot = "#2d4c6b", "#1c344d", "#10243d"
    else:
        top, mid, bot = "#213a54", "#15283a", "#0b1b33"
    return LinearGradient(
        180.0,
        [
            GradientStop(0.0, top),
            GradientStop(0.46, mid),
            GradientStop(0.50, _mix_hex(mid, bot, 0.55)),
            GradientStop(1.0, bot),
        ],
    )


def _light_button_grad(tint: str | None = None, hover: bool = False) -> LinearGradient:
    """WMP10 light silver-white glossy button gradient (buttons stay light)."""
    if tint:
        top = _mix_hex("#ffffff" if hover else "#f5f9fe", tint, 0.16 if not hover else 0.24)
        mid = _mix_hex("#e8f1fa", tint, 0.18 if not hover else 0.26)
        bot = _mix_hex("#d3e3f2", tint, 0.22 if not hover else 0.30)
    elif hover:
        top, mid, bot = "#ffffff", "#eff6fc", "#dceaf5"
    else:
        top, mid, bot = "#f7fbff", "#edf5fc", "#d9e7f3"
    return LinearGradient(
        180.0,
        [
            GradientStop(0.0, top),
            GradientStop(0.46, mid),
            GradientStop(0.50, _mix_hex(mid, bot, 0.45)),
            GradientStop(1.0, bot),
        ],
    )


def _art_pill_grad(dark: bool, tint_a: str = ART_ORANGE, tint_b: str = ART_MAGENTA) -> LinearGradient:
    """Selected glossy pill/row fill tinted by album art."""
    if dark:
        return LinearGradient(
            90.0,
            [
                GradientStop(0.0, _mix_hex("#2c1d18", tint_a, 0.72)),
                GradientStop(0.56, _mix_hex("#291a26", tint_a, 0.42)),
                GradientStop(1.0, _mix_hex("#1e162e", tint_b, 0.56)),
            ],
        )
    return LinearGradient(
        90.0,
        [
            GradientStop(0.0, _mix_hex("#ffffff", tint_a, 0.42)),
            GradientStop(0.58, _mix_hex("#fff5ee", tint_a, 0.24)),
            GradientStop(1.0, _mix_hex("#f7eef6", tint_b, 0.28)),
        ],
    )


def _chrome_ring_grad(dark: bool = True) -> LinearGradient:
    if dark:
        return LinearGradient(
            180.0,
            [
                GradientStop(0.0, "#ffffff"),
                GradientStop(0.22, "#c8d7e4"),
                GradientStop(0.48, "#6f89a0"),
                GradientStop(0.55, "#283a4c"),
                GradientStop(0.84, "#9cb3c7"),
                GradientStop(1.0, "#eaf3fb"),
            ],
        )
    return LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#ffffff"),
            GradientStop(0.28, "#e6f0f8"),
            GradientStop(0.52, "#9bb5ca"),
            GradientStop(0.78, "#dce8f3"),
            GradientStop(1.0, "#ffffff"),
        ],
    )


# ---------------------------------------------------------------------------
# 22-Item 190x24 Concept Switcher (b5 | A..R | U | V | Btn — NO S or T!)
# ---------------------------------------------------------------------------

def _make_switcher_uv(name: str, x: float, y: float, active_key: str, dark: bool = True) -> Group:
    """Compact 190x24 two-row glossy switcher linking b5 + all 20 other concept/sheet slugs."""
    w, h = 190.0, 24.0
    p = _palette(dark)
    children: list[Any] = [
        Rect(
            f"{name} Shell",
            0,
            0,
            w,
            h,
            fill="#091524" if dark else "#dceaf5",
            stroke=p["panel_border"],
            stroke_width=0.85,
            radius=6.0,
        ),
        Line(
            f"{name} Top Sheen",
            4.5,
            0.9,
            w - 4.5,
            0.9,
            stroke="#ffffff",
            stroke_width=0.6,
            opacity=0.25 if dark else 0.72,
        ),
    ]

    def _add_pill(key: str, px: float, py: float, pw: float, ph: float) -> None:
        is_act = key == active_key
        target = None if is_act else CONCEPT_SLUGS_UV[key]
        if is_act:
            bg: Any = LinearGradient(
                90.0,
                [
                    GradientStop(0.0, ART_ORANGE if dark else _mix_hex(ART_ORANGE, "#ffffff", 0.30)),
                    GradientStop(1.0, ART_MAGENTA if dark else _mix_hex(ART_MAGENTA, "#ffffff", 0.30)),
                ],
            )
            stroke = "#ffd1a8" if dark else _mix_hex(ART_ORANGE, "#2a1810", 0.35)
            fg = "#ffffff" if dark else "#1b1c20"
        else:
            bg = "#13263d" if dark else "#f2f7fc"
            stroke = "#3d6282" if dark else "#9ab9d1"
            fg = "#b8d2e6" if dark else "#244259"

        children.append(
            Group(
                f"{name} Pill {key}",
                px,
                py,
                [
                    Rect(
                        f"{name} {key} BG",
                        0,
                        0,
                        pw,
                        ph,
                        fill=bg,
                        stroke=stroke,
                        stroke_width=0.75 if is_act else 0.45,
                        radius=3.5,
                    ),
                    Text(
                        f"{name} {key} Label",
                        0,
                        0.75,
                        key,
                        font_size=7.1,
                        color=fg,
                        font_weight="Bold" if is_act else "SemiBold",
                        align="center",
                        width=pw,
                    ),
                ],
                link_to=target,
            )
        )

    # Row 1 (y=1.5, h=9.8): "b5" (w=18.4, gap=1.0) + "A".."J" (10 pills, w=15.6, gap=0.8) -> max x=185.4
    cx = 2.8
    _add_pill("b5", cx, 1.5, 18.4, 9.8)
    cx += 18.4 + 1.0
    for key in ("A", "B", "C", "D", "E", "F", "G", "H", "I", "J"):
        _add_pill(key, cx, 1.5, 15.6, 9.8)
        cx += 15.6 + 0.8

    # Row 2 (y=12.6, h=9.8): "K".."R","U","V" (10 pills, w=15.6, gap=0.8) + "Btn" (w=20.6) -> max x=187.4
    cx = 2.8
    for key in ("K", "L", "M", "N", "O", "P", "Q", "R", "U", "V"):
        _add_pill(key, cx, 12.6, 15.6, 9.8)
        cx += 15.6 + 0.8
    _add_pill("Btn", cx, 12.6, 20.6, 9.8)

    return Group(name, x, y, children)


# ---------------------------------------------------------------------------
# Reusable WMP10-11 glossy primitives (Benjamin's Button Colour Rule)
# ---------------------------------------------------------------------------

def _make_gloss_card(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    dark: bool,
    radius: float = 10.0,
    border: str | None = None,
    fill: Any | None = None,
    fill_alpha: float = 0.82,
    shadow_alpha: float = 0.28,
) -> Group:
    p = _palette(dark)
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Body",
                0,
                0,
                w,
                h,
                fill=fill if fill is not None else p["panel_bg"],
                fill_alpha=fill_alpha,
                stroke=border or p["panel_border"],
                stroke_width=1.0,
                radius=radius,
                shadow=soft_shadow(shadow_alpha if dark else shadow_alpha * 0.48, 14.0, 4.0),
            ),
            Line(
                f"{name} Specular Top",
                radius + 2.0,
                1.0,
                w - radius - 2.0,
                1.0,
                stroke=p["panel_highlight"],
                stroke_width=0.9,
                opacity=0.28 if dark else 0.85,
            ),
        ],
    )


def _make_wmp10_button(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    label: str,
    dark: bool,
    icon_name: str | None = None,
    tint: str | None = None,
    hover: bool = False,
    radius: float = 7.0,
    font_size: float = 12.0,
    link_to: str | None = None,
    icon_color: str | None = None,
    text_color: str | None = None,
    bold: bool = False,
) -> Group:
    """WMP10 glossy toolbar/action button (32-36px tall, top white gloss + 1px rim)."""
    p = _palette(dark)
    face_fill = _dark_button_grad(tint, hover=hover) if dark else _light_button_grad(tint, hover=hover)
    if tint:
        border = _mix_hex(tint, "#ffffff", 0.32 if dark else 0.10) if hover else tint
        if not dark and not hover:
            border = _mix_hex(tint, "#6d8ba3", 0.32)
    elif hover:
        border = "#8dc5ee" if dark else "#4f8ec4"
    else:
        border = p["btn_border"]
    fg = text_color or p["btn_fg"]
    ic = icon_color or (tint if (tint and dark and hover) else fg)

    children: list[Any] = [
        Rect(
            f"{name} Face",
            0,
            0,
            w,
            h,
            fill=face_fill,
            stroke=border,
            stroke_width=1.15 if (tint or hover) else 0.9,
            radius=radius,
            shadow=DropShadow(
                dx=0.0,
                dy=1.0,
                blur=10.0 if (tint and hover) else 5.0,
                hex_color=tint if tint else "#000000",
                alpha=0.38 if (tint and dark) else (0.24 if tint else 0.16),
            ),
        ),
        # 12% top white glass highlight
        Rect(
            f"{name} Top Gloss",
            1.5,
            1.2,
            w - 3.0,
            max(4.0, h * 0.42),
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#ffffff", 0.14 if dark else 0.65),
                    GradientStop(1.0, "#ffffff", 0.02 if dark else 0.08),
                ],
            ),
            radius=max(2.0, radius - 1.5),
        ),
        # 1px inner specular rim
        Line(
            f"{name} Specular Rim",
            radius,
            1.0,
            w - radius,
            1.0,
            stroke="#ffffff",
            stroke_width=0.75,
            opacity=0.22 if dark else 0.92,
        ),
    ]

    if icon_name and label:
        ic_size = min(14.5, h * 0.46)
        est_text_w = min(w - ic_size - 22.0, len(label) * font_size * 0.56)
        total = ic_size + 7.0 + est_text_w
        ix = max(8.0, (w - total) / 2.0)
        iy = (h - ic_size) / 2.0
        children.append(make_icon(icon_name, ix, iy, size=ic_size, color=ic))
        children.append(
            Text(
                f"{name} Text",
                ix + ic_size + 7.0,
                (h - font_size) / 2.0 - 0.5,
                label,
                font_size=font_size,
                color=fg,
                font_weight="SemiBold" if bold else "Regular",
                align="left",
                width=max(20.0, w - (ix + ic_size + 11.0)),
            )
        )
    elif icon_name:
        ic_size = min(16.0, h * 0.50)
        children.append(
            make_icon(icon_name, (w - ic_size) / 2.0, (h - ic_size) / 2.0, size=ic_size, color=ic)
        )
    else:
        children.append(
            Text(
                f"{name} Text",
                6.0,
                (h - font_size) / 2.0 - 0.5,
                label,
                font_size=font_size,
                color=fg,
                font_weight="SemiBold" if bold else "Regular",
                align="center",
                width=max(12.0, w - 12.0),
            )
        )

    return Group(name, x, y, children, link_to=link_to)


def _make_jewel_orb(
    name: str,
    cx: float,
    cy: float,
    r: float,
    icon_name: str,
    dark: bool,
    tint_a: str = ART_ORANGE,
    tint_b: str = ART_MAGENTA,
    is_tinted_face: bool = True,
    hover: bool = False,
) -> Group:
    """Oversized glossy WMP11 circular action orb with chrome ring & art tint."""
    halo_r = r + 7.0
    rim_r = r + 2.5
    face_r = r - 1.5
    if is_tinted_face:
        if dark:
            face_fill: Any = RadialGradient(
                [
                    GradientStop(0.0, _mix_hex(tint_a, "#ffffff", 0.36 if hover else 0.20)),
                    GradientStop(0.45, _mix_hex(tint_a, tint_b, 0.45)),
                    GradientStop(0.84, _mix_hex(tint_b, "#0b1b33", 0.46)),
                    GradientStop(1.0, "#0b1b33"),
                ],
                cx=0.42,
                cy=0.35,
                r=0.75,
            )
        else:
            face_fill = RadialGradient(
                [
                    GradientStop(0.0, _mix_hex(tint_a, "#ffffff", 0.65 if hover else 0.50)),
                    GradientStop(0.50, _mix_hex(tint_a, tint_b, 0.38)),
                    GradientStop(0.90, _mix_hex(tint_b, "#ffffff", 0.28)),
                    GradientStop(1.0, _mix_hex(tint_b, "#dce8f4", 0.35)),
                ],
                cx=0.42,
                cy=0.34,
                r=0.74,
            )
        icon_col = "#ffffff" if dark else "#1b2838"
    else:
        if dark:
            face_fill = RadialGradient(
                [
                    GradientStop(0.0, "#2f4e6d" if hover else "#233c55"),
                    GradientStop(0.58, "#15283a"),
                    GradientStop(1.0, "#091628"),
                ],
                cx=0.42,
                cy=0.34,
                r=0.72,
            )
            icon_col = "#f5faff"
        else:
            face_fill = RadialGradient(
                [
                    GradientStop(0.0, "#ffffff"),
                    GradientStop(0.62, "#e8f2fa"),
                    GradientStop(1.0, "#c5daec"),
                ],
                cx=0.42,
                cy=0.34,
                r=0.72,
            )
            icon_col = "#1d3d5a"

    icon_sz = r * 0.78
    return Group(
        name,
        cx - halo_r,
        cy - halo_r,
        [
            # Soft ambient glow halo
            Circle(
                f"{name} Halo",
                halo_r,
                halo_r,
                halo_r,
                fill=RadialGradient(
                    [
                        GradientStop(0.55, tint_a, 0.48 if (hover or is_tinted_face) else 0.26),
                        GradientStop(0.82, tint_b, 0.22 if hover else 0.10),
                        GradientStop(1.0, tint_b, 0.0),
                    ]
                ),
            ),
            # Metallic outer chrome bezel
            Circle(
                f"{name} Chrome Rim",
                halo_r,
                halo_r,
                rim_r,
                fill=_chrome_ring_grad(dark),
                stroke=tint_a if (hover or is_tinted_face) else ("#6c8fa8" if dark else "#8fb0ca"),
                stroke_width=1.2,
                shadow=soft_shadow(0.45 if dark else 0.22, 12.0, 3.0),
            ),
            # Inner glass core
            Circle(
                f"{name} Face",
                halo_r,
                halo_r,
                face_r,
                fill=face_fill,
                stroke="#ffffff",
                stroke_width=0.9,
            ),
            # Top curved glass specular dome
            Rect(
                f"{name} Dome Gloss",
                halo_r - face_r * 0.62,
                halo_r - face_r * 0.86,
                face_r * 1.24,
                face_r * 0.72,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#ffffff", 0.46 if dark else 0.78),
                        GradientStop(1.0, "#ffffff", 0.02),
                    ],
                ),
                radius=face_r * 0.36,
            ),
            # Glyph
            make_icon(
                icon_name,
                halo_r - icon_sz / 2.0,
                halo_r - icon_sz / 2.0,
                size=icon_sz,
                color=icon_col,
            ),
        ],
    )


def _make_caption_buttons(name: str, x: float, y: float, dark: bool) -> Group:
    col = "#cde0ef" if dark else "#223f56"
    return Group(
        name,
        x,
        y,
        [
            Group(
                f"{name} Minimize",
                0,
                0,
                [
                    Rect(f"{name} Min Hit", 0, 0, 28, 22, fill="#000000", fill_alpha=0.01),
                    Line(f"{name} Min Glyph", 9, 13, 19, 13, stroke=col, stroke_width=1.15),
                ],
                link_to=LINK_MIN_WINDOW,
            ),
            Group(
                f"{name} Maximize",
                32,
                0,
                [
                    Rect(f"{name} Max Box", 9, 6, 10, 10, fill=None, stroke=col, stroke_width=1.1, radius=1.0),
                ],
            ),
            Group(
                f"{name} Close",
                64,
                0,
                [
                    Line(f"{name} X1", 9, 6, 19, 16, stroke=col, stroke_width=1.15),
                    Line(f"{name} X2", 19, 6, 9, 16, stroke=col, stroke_width=1.15),
                ],
            ),
        ],
    )


# ---------------------------------------------------------------------------
# Procedural native vector album covers (Concept-only shelf art)
# ---------------------------------------------------------------------------

def _cover_night_drive(name: str, w: float, h: float) -> Group:
    return Group(
        name,
        0,
        0,
        [
            Rect(
                f"{name} Sky",
                0,
                0,
                w,
                h,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#0b1236"),
                        GradientStop(0.45, "#242264"),
                        GradientStop(0.70, "#0f427a"),
                        GradientStop(1.0, "#090f28"),
                    ],
                ),
                radius=7.0,
            ),
            # City skyline blocks
            Rect(f"{name} B1", w * 0.04, h * 0.24, w * 0.16, h * 0.42, fill="#0c1538"),
            Rect(f"{name} B2", w * 0.18, h * 0.16, w * 0.14, h * 0.50, fill="#111d4a"),
            Rect(f"{name} B3", w * 0.68, h * 0.19, w * 0.15, h * 0.47, fill="#131e4d"),
            Rect(f"{name} B4", w * 0.81, h * 0.28, w * 0.16, h * 0.38, fill="#0c1434"),
            # Neon light streaks
            Line(f"{name} S1", w * 0.44, h * 0.62, w * 0.06, h * 0.98, stroke="#ff4f9e", stroke_width=2.6, opacity=0.92),
            Line(f"{name} S2", w * 0.48, h * 0.62, w * 0.28, h * 0.98, stroke="#ff914d", stroke_width=2.0, opacity=0.88),
            Line(f"{name} S3", w * 0.54, h * 0.62, w * 0.72, h * 0.98, stroke="#3de8ff", stroke_width=2.2, opacity=0.90),
            Line(f"{name} S4", w * 0.58, h * 0.62, w * 0.95, h * 0.98, stroke="#459bff", stroke_width=2.8, opacity=0.92),
            Circle(f"{name} Glow", w * 0.50, h * 0.58, w * 0.16, fill=RadialGradient([GradientStop(0.0, "#ff7cc8", 0.72), GradientStop(1.0, "#2b2a72", 0.0)])),
            Rect(f"{name} BWin1", w * 0.21, h * 0.22, w * 0.08, 2.0, fill="#4ce2ff", opacity=0.85),
            Rect(f"{name} BWin2", w * 0.71, h * 0.27, w * 0.08, 2.0, fill="#ff66b2", opacity=0.85),
            Rect(f"{name} BWin3", w * 0.07, h * 0.33, w * 0.09, 2.0, fill="#5ce8ff", opacity=0.72),
            Rect(f"{name} BWin4", w * 0.84, h * 0.38, w * 0.08, 2.0, fill="#ffb06b", opacity=0.76),
        ],
    )


def _cover_northern_light(name: str, w: float, h: float) -> Group:
    return Group(
        name,
        0,
        0,
        [
            Rect(
                f"{name} Sky",
                0,
                0,
                w,
                h,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#051926"),
                        GradientStop(0.42, "#0c3c4c"),
                        GradientStop(0.75, "#113d52"),
                        GradientStop(1.0, "#071d2c"),
                    ],
                ),
                radius=7.0,
            ),
            Path(
                f"{name} Aurora1",
                0,
                0,
                f"M 0 {h*0.46:.1f} Q {w*0.28:.1f} {h*0.04:.1f} {w*0.58:.1f} {h*0.36:.1f} T {w:.1f} {h*0.14:.1f} L {w:.1f} {h*0.54:.1f} Q {w*0.62:.1f} {h*0.72:.1f} {w*0.30:.1f} {h*0.48:.1f} T 0 {h*0.68:.1f} Z",
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                fill="#29e3a8",
                opacity=0.45,
            ),
            Path(
                f"{name} Aurora2",
                0,
                0,
                f"M 0 {h*0.32:.1f} Q {w*0.34:.1f} {h*0.62:.1f} {w*0.66:.1f} {h*0.18:.1f} T {w:.1f} {h*0.28:.1f} L {w:.1f} {h*0.48:.1f} Q {w*0.55:.1f} {h*0.42:.1f} 0 {h*0.58:.1f} Z",
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                fill="#52f0ff",
                opacity=0.42,
            ),
            Path(
                f"{name} Ridge",
                0,
                0,
                f"M 0 {h*0.78:.1f} L {w*0.28:.1f} {h*0.58:.1f} L {w*0.52:.1f} {h*0.74:.1f} L {w*0.78:.1f} {h*0.56:.1f} L {w:.1f} {h*0.72:.1f} L {w:.1f} {h:.1f} L 0 {h:.1f} Z",
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                fill="#0b2434",
            ),
            Circle(f"{name} Star1", w * 0.22, h * 0.16, 1.4, fill="#e4fff8"),
            Circle(f"{name} Star2", w * 0.74, h * 0.14, 1.2, fill="#d8fffb"),
        ],
    )


def _cover_glass_tides(name: str, w: float, h: float) -> Group:
    children: list[Any] = [
        Rect(
            f"{name} Base",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                140.0,
                [
                    GradientStop(0.0, "#0b2a47"),
                    GradientStop(0.50, "#124c78"),
                    GradientStop(1.0, "#071d33"),
                ],
            ),
            radius=7.0,
        ),
    ]
    for i in range(6):
        y0 = h * (0.24 + i * 0.115)
        col = _mix_hex("#69c8ff", "#0e436b", i / 5.5)
        children.append(
            Path(
                f"{name} Wave{i}",
                0,
                0,
                f"M 0 {y0:.1f} C {w*0.30:.1f} {y0 - 22:.1f}, {w*0.64:.1f} {y0 + 26:.1f}, {w:.1f} {y0 - 6:.1f}",
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                fill=None,
                stroke=col,
                stroke_width=2.0,
                opacity=0.82 - i * 0.08,
            )
        )
    return Group(name, 0, 0, children)


def _cover_analog_skies(name: str, w: float, h: float) -> Group:
    return Group(
        name,
        0,
        0,
        [
            Rect(
                f"{name} Sky",
                0,
                0,
                w,
                h,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#648fa8"),
                        GradientStop(0.45, "#d4986a"),
                        GradientStop(1.0, "#f2b880"),
                    ],
                ),
                radius=7.0,
            ),
            Circle(
                f"{name} Sun",
                w * 0.50,
                h * 0.44,
                w * 0.25,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#ff9947"),
                        GradientStop(1.0, "#f55d3e"),
                    ],
                ),
            ),
            Path(
                f"{name} Cloud1",
                0,
                0,
                f"M 0 {h*0.72:.1f} Q {w*0.26:.1f} {h*0.50:.1f} {w*0.52:.1f} {h*0.66:.1f} T {w:.1f} {h*0.56:.1f} L {w:.1f} {h:.1f} L 0 {h:.1f} Z",
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                fill="#ffe0c2",
                opacity=0.78,
            ),
            Path(
                f"{name} Cloud2",
                0,
                0,
                f"M 0 {h*0.84:.1f} Q {w*0.36:.1f} {h*0.64:.1f} {w*0.70:.1f} {h*0.78:.1f} T {w:.1f} {h*0.72:.1f} L {w:.1f} {h:.1f} L 0 {h:.1f} Z",
                width=w,
                height=h,
                viewbox_w=w,
                viewbox_h=h,
                fill="#c27a52",
                opacity=0.58,
            ),
        ],
    )


def _cover_silent_atlas(name: str, w: float, h: float) -> Group:
    children: list[Any] = [
        Rect(
            f"{name} Base",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                135.0,
                [
                    GradientStop(0.0, "#0b1a2d"),
                    GradientStop(1.0, "#102840"),
                ],
            ),
            radius=7.0,
        ),
    ]
    for i in range(5):
        rad = w * (0.10 + i * 0.085)
        children.append(
            Circle(
                f"{name} Topo{i}",
                w * 0.52,
                h * 0.48,
                rad,
                fill=None,
                stroke="#4b7b9e",
                stroke_width=1.0,
                opacity=0.60 - i * 0.09,
            )
        )
    return Group(name, 0, 0, children)


def _make_cover(kind: str, name: str, w: float, h: float) -> Group:
    if kind == "demo":
        return Group(
            name,
            0,
            0,
            [
                ImageRect(f"{name} Image", 0, 0, w, h, DEMO_COVER_ART_PATH, scale_behavior="cover", radius=7.0),
            ],
        )
    if kind == "night_drive":
        return _cover_night_drive(name, w, h)
    if kind == "northern":
        return _cover_northern_light(name, w, h)
    if kind == "glass_tides":
        return _cover_glass_tides(name, w, h)
    if kind == "analog_skies":
        return _cover_analog_skies(name, w, h)
    return _cover_silent_atlas(name, w, h)


# ---------------------------------------------------------------------------
# Shared Concept U (Dark) & Concept V (Light) builder
# ---------------------------------------------------------------------------

def _build_concept_uv(dark: bool) -> Artboard:
    p = _palette(dark)
    active_key = "U" if dark else "V"
    slug = SLUG_U if dark else SLUG_V
    name = "Concept U - Dark art tint" if dark else "Concept V - Light art tint"
    theme_link_label = "Light theme" if dark else "Dark theme"
    theme_link_target = SLUG_V if dark else SLUG_U
    t_dict = DARK_THEME if dark else LIGHT_THEME

    children: list[Any] = [
        # Base window background
        Rect(
            "Window Base",
            0,
            0,
            W,
            H_CONCEPT,
            fill=LinearGradient(
                135.0,
                [
                    GradientStop(0.0, "#0a192b" if dark else "#d8eaf7"),
                    GradientStop(0.50, "#0d2138" if dark else "#dceefa"),
                    GradientStop(1.0, "#091525" if dark else "#c9dfef"),
                ],
            ),
        ),
        # Simulated workspace artwork blur (matching b5 Aero parity: background=False ONLY!)
        ImageRect(
            "Workspace Art Blur",
            WORK_X,
            WORK_Y,
            WORK_W,
            WORK_H,
            DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            opacity=0.22 if dark else 0.14,
            blur=Blur(amount=18.0, background=False),
        ),
        # Subtle warm album-art ambient wash across workspace
        Rect(
            "Workspace Art Wash",
            WORK_X,
            WORK_Y,
            WORK_W,
            WORK_H,
            fill=RadialGradient(
                [
                    GradientStop(0.0, ART_ORANGE, 0.22 if dark else 0.16),
                    GradientStop(0.45, ART_MAGENTA, 0.10 if dark else 0.08),
                    GradientStop(1.0, "#0b1a2f" if dark else "#dceefa", 0.0),
                ],
                cx=0.24,
                cy=0.22,
                r=0.68,
            ),
        ),
        # Aero diagonal light shaft
        Rect(
            "Workspace Aero Shaft",
            WORK_X,
            WORK_Y,
            WORK_W,
            WORK_H,
            fill=aero_shaft_gradient(t_dict),
            opacity=0.42 if dark else 0.50,
        ),
    ]

    # ── Top title bar (y=0..48) ──────────────────────────────────────────────
    children.append(
        Group(
            "Header Bar",
            0,
            0,
            [
                Rect(
                    "Header BG",
                    0,
                    0,
                    W,
                    HEADER_H,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, p["header_bg_2"]),
                            GradientStop(1.0, p["header_bg"]),
                        ],
                    ),
                ),
                Line("Header Bottom Border", 0, HEADER_H - 0.5, W, HEADER_H - 0.5, stroke=p["divider"], stroke_width=1.0),
                ImageRect("Header Logo", 18, 11, 26, 26, APP_LOGO_PATH, scale_behavior="contain", radius=6.0),
                Text("Header App Name", 52, 11, "7ZLAF Studio", font_size=18.0, color=p["text_title"], font_weight="Bold", width=136),
                Text("Header Version", 184, 17, APP_VERSION, font_size=11.5, color=p["text_muted"], width=78),
                Line("Header Divider", 268, 13, 268, 35, stroke=p["divider"], stroke_width=1.0),
                Text("Header Tagline", 282, 17, TAGLINE, font_size=11.5, color=p["text_muted"], width=560),
                _make_switcher_uv("Concept Switcher", 1292, 12, active_key, dark=dark),
                _make_caption_buttons("Caption Buttons", 1498, 13, dark=dark),
            ],
        )
    )

    # ── Left Sidebar (x=0..200, y=48..754) — SINGLE nav system ──────────────
    sb_children: list[Any] = [
        Rect(
            "Sidebar BG",
            0,
            0,
            SIDEBAR_W,
            WORK_H,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, p["sidebar_bg_top"]),
                    GradientStop(1.0, p["sidebar_bg_bot"]),
                ],
            ),
            fill_alpha=0.94 if dark else 0.88,
        ),
        Line("Sidebar Right Border", SIDEBAR_W - 0.5, 0, SIDEBAR_W - 0.5, WORK_H, stroke=p["divider"], stroke_width=1.0),
    ]

    nav_y = 20.0
    for idx, (label, icon_name, link_to) in enumerate(SIDEBAR_ITEMS):
        is_active = idx == 0
        ny = nav_y + idx * 45.0
        if is_active:
            sb_children.append(
                Group(
                    f"Nav {label}",
                    10,
                    ny,
                    [
                        Rect(
                            f"Nav {label} Pill",
                            0,
                            0,
                            SIDEBAR_W - 20.0,
                            38.0,
                            fill=_art_pill_grad(dark),
                            stroke=ART_ORANGE_HI if dark else _mix_hex(ART_ORANGE, "#8f4e2b", 0.35),
                            stroke_width=1.15,
                            radius=8.0,
                            shadow=DropShadow(0.0, 2.0, 12.0, ART_ORANGE, 0.36 if dark else 0.22),
                        ),
                        Rect(
                            f"Nav {label} Gloss",
                            2.0,
                            1.5,
                            SIDEBAR_W - 24.0,
                            16.0,
                            fill=LinearGradient(
                                180.0,
                                [
                                    GradientStop(0.0, "#ffffff", 0.24 if dark else 0.65),
                                    GradientStop(1.0, "#ffffff", 0.02),
                                ],
                            ),
                            radius=6.0,
                        ),
                        make_icon(icon_name, 12, 10, size=17.0, color="#ffffff" if dark else "#1b2838"),
                        Text(
                            f"Nav {label} Label",
                            38,
                            10,
                            label,
                            font_size=13.0,
                            color="#ffffff" if dark else "#142636",
                            font_weight="SemiBold",
                            width=128,
                        ),
                    ],
                )
            )
        else:
            sb_children.append(
                Group(
                    f"Nav {label}",
                    10,
                    ny,
                    [
                        make_icon(icon_name, 12, 10, size=16.5, color=p["text_muted"]),
                        Text(
                            f"Nav {label} Label",
                            38,
                            10.5,
                            label,
                            font_size=12.5,
                            color=p["text_primary"],
                            width=128,
                        ),
                    ],
                    link_to=link_to,
                )
            )

    # Single Settings entry at x < 240, y > 480 (linked to 08-settings-appearance)
    sb_children.append(Line("Sidebar Footer Rule", 16, 480, SIDEBAR_W - 16, 480, stroke=p["divider"], stroke_width=0.9))
    sb_children.append(
        Group(
            "Nav Settings",
            10,
            496,  # global y = 48 + 496 = 544 (> 480!)
            [
                make_icon("settings", 12, 10, size=16.5, color=p["text_muted"]),
                Text("Nav Settings Label", 38, 10.5, "Settings", font_size=12.5, color=p["text_primary"], width=128),
            ],
            link_to=LINK_SETTINGS,
        )
    )

    # Sidebar build card (4 short lines <= 156px wide, NO "settings" substring!)
    sb_children.append(
        Group(
            "Sidebar Build Card",
            14,
            568,
            [
                Rect(
                    "Build Card BG",
                    0,
                    0,
                    172,
                    118,
                    fill=p["panel_bg_deep"],
                    fill_alpha=0.82 if dark else 0.72,
                    stroke=p["panel_border"],
                    stroke_width=0.9,
                    radius=8.0,
                ),
                Text(
                    "Build Card L1",
                    11,
                    14,
                    "Native C11/C++23 build",
                    font_size=10.5,
                    color=p["text_title"],
                    font_weight="SemiBold",
                    width=150,
                ),
                Text(
                    "Build Card L2",
                    11,
                    36,
                    "Playback, direct CD, CTDB",
                    font_size=10.2,
                    color=p["text_muted"],
                    width=150,
                ),
                Text(
                    "Build Card L3",
                    11,
                    56,
                    "verify/repair, conversion,",
                    font_size=10.2,
                    color=p["text_muted"],
                    width=150,
                ),
                Text(
                    "Build Card L4",
                    11,
                    76,
                    "tags & diagnostics ready.",
                    font_size=10.2,
                    color=p["text_muted"],
                    width=150,
                ),
                Text(
                    "Build Card Note",
                    11,
                    96,
                    "Concept-only preview",
                    font_size=9.5,
                    color=p["link"],
                    font_weight="SemiBold",
                    width=150,
                ),
            ],
        )
    )
    children.append(Group("Sidebar", 0, WORK_Y, sb_children))

    # ── Main Library Column (x=218..1178, w=960) ─────────────────────────────
    lib_x = 218.0
    lib_w = 960.0

    # Library Heading + Search / Sort / View toggle
    lib_header: list[Any] = [
        Text("Library Heading", 0, 0, "Library", font_size=24.0, color=p["text_title"], font_weight="Bold", width=180),
        Text(
            "Library Subtitle",
            0,
            31,
            "Your music collection — lossless, gapless and always local",
            font_size=12.0,
            color=p["text_muted"],
            width=400,
        ),
        # Concept-only label badge
        Rect(
            "Concept Only Badge BG",
            106,
            6,
            88,
            20,
            fill=p["badge_bg"],
            stroke=p["badge_border"],
            stroke_width=0.85,
            radius=10.0,
        ),
        Text(
            "Concept Only Badge Text",
            106,
            9.5,
            "Concept-only",
            font_size=10.0,
            color=p["link"],
            font_weight="SemiBold",
            align="center",
            width=88,
        ),
        # Search bar
        Rect(
            "Search Box BG",
            522,
            12,
            224,
            34,
            fill=p["input_bg"],
            fill_alpha=0.92,
            stroke=p["input_border"],
            stroke_width=1.0,
            radius=8.0,
        ),
        make_icon("search", 534, 21, size=15.0, color=p["text_muted"]),
        Text("Search Placeholder", 556, 20.5, "Search library...", font_size=12.0, color=p["text_dim"], width=178),
        # Sort button (dark in dark, light in light)
        _make_wmp10_button(
            "Sort Dropdown",
            758,
            12,
            120,
            34,
            "Sort: Album  ▾",
            dark=dark,
            radius=7.0,
            font_size=11.5,
        ),
        # Grid / list segmented toggle
        Rect(
            "View Toggle BG",
            888,
            12,
            72,
            34,
            fill=p["input_bg"],
            stroke=p["btn_border"],
            stroke_width=0.95,
            radius=7.0,
        ),
        Rect(
            "View Grid Active",
            890,
            14,
            34,
            30,
            fill=_dark_button_grad(ART_ORANGE, hover=True) if dark else _light_button_grad(ART_ORANGE, hover=True),
            stroke=ART_ORANGE,
            stroke_width=0.9,
            radius=5.5,
        ),
        # Grid icon (4 squares)
        Rect("Grid Sq1", 901, 23, 5, 5, fill=p["btn_fg"], radius=1.0),
        Rect("Grid Sq2", 908, 23, 5, 5, fill=p["btn_fg"], radius=1.0),
        Rect("Grid Sq3", 901, 30, 5, 5, fill=p["btn_fg"], radius=1.0),
        Rect("Grid Sq4", 908, 30, 5, 5, fill=p["btn_fg"], radius=1.0),
        # List icon (3 lines)
        Line("List L1", 936, 24, 949, 24, stroke=p["text_muted"], stroke_width=1.4),
        Line("List L2", 936, 29, 949, 29, stroke=p["text_muted"], stroke_width=1.4),
        Line("List L3", 936, 34, 949, 34, stroke=p["text_muted"], stroke_width=1.4),
    ]
    children.append(Group("Library Header", lib_x, 66, lib_header))

    # Album Shelf Card (y=124..374, h=250)
    shelf_children: list[Any] = [
        _make_gloss_card("Album Shelf Card", 0, 0, lib_w, 250, dark=dark, radius=12.0, fill_alpha=0.68 if dark else 0.72),
    ]
    card_w = 146.0
    card_gap = 10.0
    start_x = 16.0
    for idx, (title, artist, meta, kind) in enumerate(ALBUM_SHELF):
        cx = start_x + idx * (card_w + card_gap)
        is_sel = idx == 0
        cover_sz = 132.0
        card_elems: list[Any] = [
            Rect(
                f"Album {idx} Frame",
                0,
                0,
                card_w,
                220,
                fill=p["card_bg"],
                fill_alpha=0.88 if is_sel else (0.58 if dark else 0.72),
                stroke=ART_ORANGE if is_sel else p["card_border"],
                stroke_width=1.8 if is_sel else 0.85,
                radius=9.0,
                shadow=DropShadow(0.0, 2.0, 14.0, ART_ORANGE, 0.40 if dark else 0.22) if is_sel else None,
            ),
            Group(f"Album {idx} Cover", 7, 7, [_make_cover(kind, f"Cover {kind}", cover_sz, cover_sz)]),
            Text(
                f"Album {idx} Title",
                8,
                148,
                title,
                font_size=12.0,
                color=p["text_title"],
                font_weight="Bold" if is_sel else "SemiBold",
                width=card_w - 16,
            ),
            Text(
                f"Album {idx} Artist",
                8,
                168,
                artist,
                font_size=10.5,
                color=p["text_primary"] if is_sel else p["text_muted"],
                width=card_w - 16,
            ),
            Text(
                f"Album {idx} Meta",
                8,
                186,
                meta,
                font_size=10.0,
                color=p["text_dim"],
                width=card_w - 16,
            ),
        ]
        if is_sel:
            # Orange corner check badge on selected Lossless Horizons card
            card_elems.append(
                Group(
                    "Selected Album Check",
                    card_w - 25,
                    195,
                    [
                        Rect(
                            "Check Badge BG",
                            0,
                            0,
                            18,
                            18,
                            fill=ART_ORANGE,
                            stroke="#ffd7b5" if dark else "#ffffff",
                            stroke_width=1.0,
                            radius=4.5,
                        ),
                        Path(
                            "Check Glyph",
                            3.5,
                            4.0,
                            "M 1 5.5 L 4.5 9 L 10.5 2",
                            width=11,
                            height=11,
                            viewbox_w=12,
                            viewbox_h=12,
                            stroke="#ffffff",
                            stroke_width=1.9,
                        ),
                    ],
                )
            )
        shelf_children.append(Group(f"Album Card {title}", cx, 15, card_elems))
    children.append(Group("Album Shelf", lib_x, 124, shelf_children))

    # Track Table Card (y=386..738, h=352)
    table_children: list[Any] = [
        _make_gloss_card("Track Table Card", 0, 0, lib_w, 352, dark=dark, radius=12.0, fill_alpha=0.80 if dark else 0.78),
        # Table header labels
        Text("Col #", 24, 16, "#", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=36),
        Text("Col Title", 70, 16, "Title", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=260),
        Text("Col Duration", 350, 16, "Duration", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=72),
        Text("Col Format", 436, 16, "Format", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=86),
        Text("Col Bits", 536, 16, "Bit rate", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=72),
        Text("Col Rate", 622, 16, "Sample rate", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=92),
        Text("Col Source", 726, 16, "Source", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=80),
        Text("Col Album", 814, 16, "Album", font_size=11.0, color=p["text_muted"], font_weight="SemiBold", width=128),
        Line("Table Header Rule", 12, 40, lib_w - 12, 40, stroke=p["divider"], stroke_width=0.9),
    ]

    for i, (num, title, dur, fmt, bits, rate, src, alb) in enumerate(TRACK_ROWS):
        ry = 48.0 + i * 39.0
        is_active = num == "03"
        if is_active:
            table_children.append(
                Rect(
                    "Active Row Highlight",
                    8,
                    ry,
                    lib_w - 16,
                    36,
                    fill=_art_pill_grad(dark),
                    stroke=ART_ORANGE_HI if dark else _mix_hex(ART_ORANGE, "#8f4e2b", 0.35),
                    stroke_width=1.0,
                    radius=7.0,
                    shadow=DropShadow(0.0, 2.0, 12.0, ART_ORANGE, 0.32 if dark else 0.18),
                )
            )
            # Glossy top strip on active row
            table_children.append(
                Rect(
                    "Active Row Gloss",
                    10,
                    ry + 1.2,
                    lib_w - 20,
                    14,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, "#ffffff", 0.22 if dark else 0.62),
                            GradientStop(1.0, "#ffffff", 0.02),
                        ],
                    ),
                    radius=5.0,
                )
            )
            # Tiny equalizer playing indicator
            bar_col = "#ffffff" if dark else "#d95d1e"
            table_children.append(Rect("EQ Bar1", 16, ry + 15, 2.8, 10, fill=bar_col, radius=1.0))
            table_children.append(Rect("EQ Bar2", 20.5, ry + 11, 2.8, 14, fill=bar_col, radius=1.0))
            table_children.append(Rect("EQ Bar3", 25, ry + 17, 2.8, 8, fill=bar_col, radius=1.0))
        elif i % 2 == 1:
            table_children.append(
                Rect(f"Row Alt {num}", 10, ry, lib_w - 20, 36, fill=p["row_alt"], fill_alpha=0.45 if dark else 0.55, radius=4.0)
            )

        rc = ("#ffffff" if dark else "#1b2838") if is_active else p["text_primary"]
        rw = "SemiBold" if is_active else "Regular"
        table_children.extend([
            Text(f"Row {num} Num", 32 if is_active else 24, ry + 10.5, num, font_size=11.5, color=rc, font_weight=rw, width=32),
            Text(f"Row {num} Title", 70, ry + 10.5, title, font_size=12.0, color=rc, font_weight=rw, width=265),
            Text(f"Row {num} Dur", 350, ry + 10.5, dur, font_size=11.5, color=rc, font_weight=rw, width=68),
            Text(f"Row {num} Fmt", 436, ry + 10.5, fmt, font_size=11.5, color=rc, font_weight=rw, width=82),
            Text(f"Row {num} Bits", 536, ry + 10.5, bits, font_size=11.5, color=rc, font_weight=rw, width=70),
            Text(f"Row {num} Rate", 622, ry + 10.5, rate, font_size=11.5, color=rc, font_weight=rw, width=86),
            Text(f"Row {num} Src", 726, ry + 10.5, src, font_size=11.5, color=rc, font_weight=rw, width=76),
            Text(f"Row {num} Alb", 814, ry + 10.5, alb, font_size=11.5, color=rc, font_weight=rw, width=132),
        ])

    # Track table footer (NO duplicate "Add to queue" — use "+ Add audio files" & "Show in folder")
    table_children.extend([
        Line("Table Footer Rule", 12, 290, lib_w - 12, 290, stroke=p["divider"], stroke_width=0.9),
        Rect(
            "Track Summary Pill",
            16,
            304,
            364,
            30,
            fill=p["panel_bg_deep"],
            stroke=p["panel_border"],
            stroke_width=0.85,
            radius=7.0,
        ),
        Text(
            "Track Summary Text",
            28,
            311.5,
            "6 tracks · 0:27 total · 7ZLAF v6 · Gapless Album Container",
            font_size=11.2,
            color=p["text_muted"],
            width=342,
        ),
        _make_wmp10_button(
            "Add Audio Files Btn",
            638,
            302,
            156,
            34,
            "+ Add audio files",
            dark=dark,
            tint=ART_ORANGE,
            hover=False,
            radius=7.0,
            font_size=12.0,
            link_to=LINK_SINGLE_TRACK,
        ),
        _make_wmp10_button(
            "Show In Folder Btn",
            806,
            302,
            138,
            34,
            "Show in folder",
            dark=dark,
            icon_name="folder",
            radius=7.0,
            font_size=12.0,
        ),
    ])
    children.append(Group("Track Table", lib_x, 386, table_children))

    # ── Right Inspector Column (x=1194..1582, w=388) ─────────────────────────
    ins_x = 1194.0
    ins_w = 388.0

    # 1. Now playing card (y=66..322, h=256)
    np_children: list[Any] = [
        _make_gloss_card("Now Playing Card", 0, 0, ins_w, 256, dark=dark, radius=12.0, fill_alpha=0.80 if dark else 0.78),
        Text("Now Playing Eyebrow", 16, 14, "Now playing", font_size=12.0, color=p["text_muted"], width=180),
        Text("Now Playing Title", 16, 33, DEMO_TRACK, font_size=20.5, color=p["text_title"], font_weight="Bold", width=ins_w - 32),
        ImageRect(
            "Now Playing Cover",
            16,
            68,
            124,
            124,
            DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            radius=10.0,
            stroke=ART_ORANGE,
            stroke_width=1.4,
            shadow=DropShadow(0.0, 4.0, 14.0, ART_ORANGE, 0.30 if dark else 0.18),
        ),
        Text("NP Artist", 156, 76, f"{DEMO_ARTIST} -", font_size=12.0, color=p["text_primary"], font_weight="SemiBold", width=216),
        Text("NP Album", 156, 94, DEMO_ALBUM, font_size=12.0, color=p["text_primary"], font_weight="SemiBold", width=216),
        Text("NP Spec 1", 156, 120, f"{DEMO_CODEC} · {DEMO_FORMAT}", font_size=11.0, color=p["text_muted"], width=216),
        Text("NP Spec 2", 156, 138, "Stereo · Gapless Album", font_size=11.0, color=p["text_muted"], width=216),
        Text("NP Spec 3", 156, 156, "Container", font_size=11.0, color=p["text_muted"], width=216),
        # Action buttons (dark in U, light in V; single "Add to queue" + fixed "Artwork & tags")
        _make_wmp10_button(
            "Add To Queue Btn",
            16,
            208,
            172,
            34,
            "Add to queue",
            dark=dark,
            icon_name="play_queue",
            radius=7.0,
            font_size=12.0,
            link_to=LINK_QUEUE,
        ),
        _make_wmp10_button(
            "Artwork And Tags Btn",
            200,
            208,
            172,
            34,
            "Artwork & tags",
            dark=dark,
            icon_name="metadata",
            radius=7.0,
            font_size=12.0,
            link_to=LINK_METADATA,
        ),
    ]
    children.append(Group("Now Playing", ins_x, 66, np_children))

    # 2. Output card (y=334..432, h=98)
    out_children: list[Any] = [
        _make_gloss_card("Output Card", 0, 0, ins_w, 98, dark=dark, radius=12.0, fill_alpha=0.80 if dark else 0.78),
        Text("Output Heading", 16, 14, "Output", font_size=13.5, color=p["text_title"], font_weight="SemiBold", width=120),
        Group(
            "Theme Switch Link",
            286,
            14,
            [
                Text(
                    "Theme Switch Text",
                    0,
                    0,
                    theme_link_label,
                    font_size=11.5,
                    color=p["link"],
                    font_weight="SemiBold",
                    align="right",
                    width=86,
                ),
            ],
            link_to=theme_link_target,
        ),
        Rect(
            "Output Select BG",
            16,
            44,
            ins_w - 32,
            38,
            fill=_dark_button_grad() if dark else _light_button_grad(),
            stroke=p["btn_border"],
            stroke_width=0.95,
            radius=7.0,
        ),
        Text(
            "Output Select Text",
            28,
            55,
            f"Shared: {DEMO_DEVICE}",
            font_size=11.2,
            color=p["btn_fg"],
            width=ins_w - 86,
        ),
        Text("Output Chevron", ins_w - 42, 55, "▾", font_size=12.0, color=p["text_muted"], align="center", width=18),
    ]
    children.append(Group("Output Panel", ins_x, 334, out_children))

    # 3. Equalizer card (y=444..646, h=202)
    eq_children: list[Any] = [
        _make_gloss_card("Equalizer Card", 0, 0, ins_w, 202, dark=dark, radius=12.0, fill_alpha=0.80 if dark else 0.78),
        make_icon("equalizer", 16, 16, size=17.0, color=p["text_title"]),
        Text("EQ Heading", 40, 15, "Equalizer", font_size=13.5, color=p["text_title"], font_weight="SemiBold", width=140),
        _make_wmp10_button("EQ Flat Btn", 306, 12, 66, 26, "Flat", dark=dark, radius=6.0, font_size=11.5),
        Text(
            "EQ Caption",
            16,
            46,
            "Shared output only; bypassed in bit-perfect and CD bypass",
            font_size=10.5,
            color=p["text_muted"],
            width=ins_w - 32,
        ),
    ]
    eq_top = 74.0
    eq_h = 92.0
    eq_gap = 34.5
    eq_x0 = 36.0
    for i, (freq, val) in enumerate(EQ_BANDS):
        sx = eq_x0 + i * eq_gap
        ky = eq_top + eq_h * (1.0 - val)
        eq_children.extend([
            Rect(f"EQ Track {freq}", sx - 2.0, eq_top, 4.0, eq_h, fill=p["eq_track"], radius=2.0),
            Rect(f"EQ Fill {freq}", sx - 2.0, ky, 4.0, eq_top + eq_h - ky, fill=ART_ORANGE, fill_alpha=0.82, radius=2.0),
            Circle(
                f"EQ Knob {freq}",
                sx,
                ky,
                5.5,
                fill=_chrome_ring_grad(dark),
                stroke=ART_ORANGE_HI if dark else _mix_hex(ART_ORANGE, "#75421f", 0.35),
                stroke_width=1.0,
            ),
            Text(f"EQ Freq {freq}", sx - 16, eq_top + eq_h + 10, freq, font_size=9.5, color=p["text_muted"], align="center", width=32),
        ])
    children.append(Group("Equalizer Panel", ins_x, 444, eq_children))

    # 4. Activity card (y=658..738, h=80)
    act_children: list[Any] = [
        _make_gloss_card("Activity Card", 0, 0, ins_w, 80, dark=dark, radius=12.0, fill_alpha=0.80 if dark else 0.78),
        Text("Activity Heading", 16, 14, "Activity", font_size=13.5, color=p["text_title"], font_weight="SemiBold", width=160),
        Group(
            "Min Window Link",
            286,
            15,
            [
                Text(
                    "Min Window Text",
                    0,
                    0,
                    "Min 860x620",
                    font_size=11.0,
                    color=p["link"],
                    font_weight="SemiBold",
                    align="right",
                    width=86,
                ),
            ],
            link_to=LINK_MIN_WINDOW,
        ),
        Text(
            "Activity Body",
            16,
            42,
            f"Playing {DEMO_TRACK} (Track 3 / 6).",
            font_size=11.5,
            color=p["text_muted"],
            width=ins_w - 32,
        ),
    ]
    children.append(Group("Activity Panel", ins_x, 658, act_children))

    # ── Bottom Transport Dock (y=754..874, h=120) ────────────────────────────
    dock_children: list[Any] = [
        Rect(
            "Dock BG",
            0,
            0,
            W,
            DOCK_H,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, p["dock_top"]),
                    GradientStop(1.0, p["dock_bot"]),
                ],
            ),
            fill_alpha=0.95,
        ),
        Line("Dock Top Border", 0, 0.5, W, 0.5, stroke=p["panel_border"], stroke_width=1.0),
        # Track | Album segmented toggle (Album active art-tinted)
        Rect("Scope BG", 22, 10, 146, 26, fill=p["input_bg"], stroke=p["btn_border"], stroke_width=0.9, radius=6.0),
        Text("Scope Track", 22, 16, "Track", font_size=11.2, color=p["text_muted"], align="center", width=68),
        Rect(
            "Scope Album Active",
            91,
            12,
            75,
            22,
            fill=_art_pill_grad(dark),
            stroke=ART_ORANGE,
            stroke_width=0.9,
            radius=4.5,
        ),
        Text(
            "Scope Album Text",
            91,
            16,
            "Album",
            font_size=11.2,
            color="#ffffff" if dark else "#1b2838",
            font_weight="SemiBold",
            align="center",
            width=75,
        ),
        # Track 3 / 6 badge
        Rect("Track Badge BG", 180, 10, 88, 26, fill=p["panel_bg_deep"], stroke=p["panel_border"], stroke_width=0.85, radius=6.0),
        Text("Track Badge Text", 180, 16, "Track 3 / 6", font_size=11.0, color=p["text_primary"], align="center", width=88),
        # Center title line
        Text(
            "Dock Now Playing Summary",
            480,
            15,
            f"{DEMO_TRACK_SHORT} · {DEMO_ALBUM} (v6 Gapless Edition)",
            font_size=12.0,
            color=p["text_primary"],
            font_weight="SemiBold",
            align="center",
            width=640,
        ),
        # Single Mini player & Full screen controls (y > 730, circular art-tinted icon badge + pill)
        Group(
            "Mini Player Control",
            1272,
            8,
            [
                Rect(
                    "Mini Pill BG",
                    0,
                    0,
                    142,
                    30,
                    fill=_dark_button_grad() if dark else _light_button_grad(),
                    stroke=p["btn_border"],
                    stroke_width=0.9,
                    radius=15.0,
                ),
                Circle(
                    "Mini Icon Badge",
                    16,
                    15,
                    11,
                    fill=RadialGradient(
                        [
                            GradientStop(0.0, _mix_hex(ART_ORANGE, "#ffffff", 0.25)),
                            GradientStop(1.0, ART_MAGENTA),
                        ]
                    ),
                ),
                make_icon("mini_player", 10, 9, size=12.0, color="#ffffff"),
                Text("Mini Player Label", 34, 7.5, "Mini player", font_size=11.5, color=p["btn_fg"], font_weight="SemiBold", width=98),
            ],
            link_to=LINK_MINI_PLAYER,
        ),
        Group(
            "Full Screen Control",
            1428,
            8,
            [
                Rect(
                    "Full Pill BG",
                    0,
                    0,
                    146,
                    30,
                    fill=_dark_button_grad() if dark else _light_button_grad(),
                    stroke=p["btn_border"],
                    stroke_width=0.9,
                    radius=15.0,
                ),
                Circle(
                    "Full Icon Badge",
                    16,
                    15,
                    11,
                    fill=RadialGradient(
                        [
                            GradientStop(0.0, _mix_hex(ART_ORANGE, "#ffffff", 0.25)),
                            GradientStop(1.0, ART_MAGENTA),
                        ]
                    ),
                ),
                make_icon("fullscreen", 10, 9, size=12.0, color="#ffffff"),
                Text("Full Screen Label", 34, 7.5, "Full screen", font_size=11.5, color=p["btn_fg"], font_weight="SemiBold", width=102),
            ],
            link_to=LINK_FULLSCREEN,
        ),
        # Seekbar (y=46 inside dock -> global y=800)
        Rect("Seek Track", 22, 46, 1554, 5.0, fill=p["eq_track"], radius=2.5),
        Rect(
            "Seek Fill",
            22,
            46,
            1554 * DEMO_PROGRESS,
            5.0,
            fill=LinearGradient(
                90.0,
                [
                    GradientStop(0.0, ART_ORANGE),
                    GradientStop(1.0, ART_MAGENTA),
                ],
            ),
            radius=2.5,
        ),
        Circle(
            "Seek Thumb",
            22 + 1554 * DEMO_PROGRESS,
            48.5,
            7.5,
            fill="#ffffff",
            stroke=ART_ORANGE,
            stroke_width=1.4,
            shadow=DropShadow(0.0, 0.0, 8.0, ART_ORANGE, 0.55),
        ),
        # Left caption & right time continuity (0:10 / 0:27)
        Text(
            "Dock Track Meta",
            22,
            58,
            f"{DEMO_TRACK} — {DEMO_ARTIST} · {DEMO_ALBUM}",
            font_size=11.5,
            color=p["text_primary"],
            font_weight="SemiBold",
            width=460,
        ),
        Text(
            "Dock Time Label",
            1476,
            58,
            DEMO_TIME,
            font_size=11.5,
            color=p["text_primary"],
            font_weight="SemiBold",
            align="right",
            width=100,
        ),
        # ── WMP11 Rounded Pill Transport Cluster (NO duplicate next icon!) ──
        # Shuffle: Off · Stop (stop_square) · Prev (prev) · Pause orb · Next (next) · Loop: Off
        Group(
            "Transport Pill Cluster",
            480,
            62,
            [
                # Left pill wing
                Rect(
                    "Transport Left Pill",
                    0,
                    9,
                    290,
                    38,
                    fill=_dark_button_grad() if dark else _light_button_grad(),
                    stroke=p["pill_border"],
                    stroke_width=1.05,
                    radius=19.0,
                    shadow=soft_shadow(0.32 if dark else 0.16, 10.0, 2.0),
                ),
                Rect(
                    "Transport Left Gloss",
                    4,
                    11,
                    282,
                    16,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, "#ffffff", 0.16 if dark else 0.72),
                            GradientStop(1.0, "#ffffff", 0.02),
                        ],
                    ),
                    radius=12.0,
                ),
                make_icon("shuffle", 22, 20, size=15.0, color=p["btn_fg"]),
                Text("Shuffle Label", 44, 20.5, "Shuffle: Off", font_size=11.5, color=p["btn_fg"], width=92),
                Line("Left Sep1", 142, 17, 142, 39, stroke=p["divider"], stroke_width=0.9),
                make_icon("stop_square", 162, 20, size=15.0, color=p["btn_fg"]),
                Line("Left Sep2", 204, 17, 204, 39, stroke=p["divider"], stroke_width=0.9),
                make_icon("prev", 228, 20, size=15.0, color=p["btn_fg"]),
                # Right pill wing
                Rect(
                    "Transport Right Pill",
                    346,
                    9,
                    256,
                    38,
                    fill=_dark_button_grad() if dark else _light_button_grad(),
                    stroke=p["pill_border"],
                    stroke_width=1.05,
                    radius=19.0,
                    shadow=soft_shadow(0.32 if dark else 0.16, 10.0, 2.0),
                ),
                Rect(
                    "Transport Right Gloss",
                    350,
                    11,
                    248,
                    16,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, "#ffffff", 0.16 if dark else 0.72),
                            GradientStop(1.0, "#ffffff", 0.02),
                        ],
                    ),
                    radius=12.0,
                ),
                make_icon("next", 390, 20, size=15.0, color=p["btn_fg"]),
                Line("Right Sep1", 436, 17, 436, 39, stroke=p["divider"], stroke_width=0.9),
                make_icon("loop", 458, 20, size=15.0, color=p["btn_fg"]),
                Text("Loop Label", 482, 20.5, "Loop: Off", font_size=11.5, color=p["btn_fg"], width=90),
                # Oversized glossy art-tinted circular Pause jewel orb
                _make_jewel_orb("Transport Pause Orb", 318, 27, 28, "pause", dark=dark, is_tinted_face=True, hover=True),
            ],
        ),
        # Right Volume slider
        Group(
            "Volume Control",
            1334,
            82,
            [
                make_icon("volume", 0, 2, size=16.0, color=p["text_primary"]),
                Text("Volume Label", 24, 3, "Volume", font_size=11.5, color=p["text_primary"], width=58),
                Rect("Vol Track", 88, 9, 152, 4.5, fill=p["eq_track"], radius=2.2),
                Rect(
                    "Vol Fill",
                    88,
                    9,
                    96,
                    4.5,
                    fill=LinearGradient(90.0, [GradientStop(0.0, ART_ORANGE), GradientStop(1.0, ART_MAGENTA)]),
                    radius=2.2,
                ),
                Circle("Vol Thumb", 184, 11.2, 6.5, fill=_chrome_ring_grad(dark), stroke=ART_ORANGE, stroke_width=1.0),
            ],
        ),
    ]
    children.append(Group("Transport Dock", 0, DOCK_Y, dock_children))

    # ── Status Footer (y=874..900) ───────────────────────────────────────────
    children.append(
        Group(
            "Footer Bar",
            0,
            H_CONCEPT - FOOTER_H,
            [
                Rect("Footer BG", 0, 0, W, FOOTER_H, fill=p["footer_bg"]),
                Line("Footer Top Line", 0, 0.5, W, 0.5, stroke=p["divider"], stroke_width=0.8),
                Text(
                    "Footer Left",
                    20,
                    6.5,
                    "Windows taskbar thumbnail media controls connected.",
                    font_size=10.5,
                    color=p["text_muted"],
                    width=560,
                ),
                Text(
                    "Footer Right",
                    1180,
                    6.5,
                    f"{'Concept U · Dark glass, art tint' if dark else 'Concept V · Light glass, art tint'} · Concept-only",
                    font_size=10.0,
                    color=p["text_dim"],
                    align="right",
                    width=400,
                ),
            ],
        )
    )

    return Artboard(
        slug=slug,
        name=name,
        width=W,
        height=H_CONCEPT,
        fill=p["base_bg"],
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


# ---------------------------------------------------------------------------
# Concept W: Button Style Sheet — WMP Art Tint (1600x1000)
# ---------------------------------------------------------------------------

def _make_mini_transport_pill(name: str, x: float, y: float, tint: str, dark: bool = True) -> Group:
    """WMP11 dark-glass pill cluster tinted by one album-art colour swatch."""
    p = _palette(dark)
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Pill",
                0,
                10,
                274,
                40,
                fill=_dark_button_grad(tint) if dark else _light_button_grad(tint),
                stroke=_mix_hex(tint, "#607d96", 0.35),
                stroke_width=1.0,
                radius=20.0,
                shadow=DropShadow(0.0, 2.0, 10.0, tint, 0.28),
            ),
            Rect(
                f"{name} Gloss",
                4,
                12,
                266,
                16,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, "#ffffff", 0.16 if dark else 0.72),
                        GradientStop(1.0, "#ffffff", 0.02),
                    ],
                ),
                radius=12.0,
            ),
            make_icon("shuffle", 16, 22, size=14.0, color=p["btn_fg"]),
            make_icon("loop", 40, 22, size=14.0, color=tint),
            make_icon("stop_square", 72, 23, size=13.0, color=p["btn_fg"]),
            _make_jewel_orb(
                f"{name} Orb",
                128,
                30,
                22,
                "pause",
                dark=dark,
                tint_a=tint,
                tint_b=_mix_hex(tint, "#0b1b33" if dark else "#ffffff", 0.28),
                is_tinted_face=True,
                hover=True,
            ),
            make_icon("volume", 174, 22, size=14.0, color=p["btn_fg"]),
            Rect(f"{name} VolTrack", 196, 28, 62, 4.0, fill=p["eq_track"], radius=2.0),
            Rect(f"{name} VolFill", 196, 28, 38, 4.0, fill=tint, radius=2.0),
            Circle(f"{name} VolThumb", 234, 30, 5.2, fill=_chrome_ring_grad(dark), stroke=tint, stroke_width=0.9),
        ],
    )


def _make_section_label(name: str, x: float, y: float, num: str, title: str, subtitle: str, dark: bool) -> Group:
    p = _palette(dark)
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Num BG",
                0,
                2,
                24,
                22,
                fill="#0b3a66" if dark else "#1b6ec2",
                stroke="#4fa3e8" if dark else "#6ab4f5",
                stroke_width=0.9,
                radius=4.0,
            ),
            Text(f"{name} Num", 0, 5, num, font_size=11.0, color="#ffffff", font_weight="Bold", align="center", width=24),
            Text(f"{name} Title", 32, 2, title, font_size=13.5, color=p["text_title"], font_weight="Bold", width=260),
            Text(f"{name} Sub", 32, 21, subtitle, font_size=10.5, color=p["text_muted"], width=280),
        ],
    )


def _make_state_pill(
    name: str,
    x: float,
    y: float,
    w: float,
    label: str,
    icon_name: str,
    dark: bool,
    active: bool = False,
    tint: str = ART_ORANGE,
) -> Group:
    p = _palette(dark)
    if active:
        fill: Any = _dark_button_grad(tint, hover=True) if dark else _light_button_grad(tint, hover=True)
        border = _mix_hex(tint, "#ffffff", 0.25 if dark else 0.05)
        ic = _mix_hex(tint, "#ffffff", 0.35) if dark else _mix_hex(tint, "#162e42", 0.35)
        fg = "#ffffff" if dark else "#142a3d"
    else:
        fill = _dark_button_grad() if dark else _light_button_grad()
        border = p["btn_border"]
        ic = p["text_muted"]
        fg = p["text_muted"]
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
                30,
                fill=fill,
                stroke=border,
                stroke_width=1.05 if active else 0.85,
                radius=7.0,
            ),
            Rect(
                f"{name} Gloss",
                2,
                1.2,
                w - 4,
                12,
                fill=LinearGradient(180.0, [GradientStop(0.0, "#ffffff", 0.14 if dark else 0.65), GradientStop(1.0, "#ffffff", 0.02)]),
                radius=5.0,
            ),
            make_icon(icon_name, 10, 8.5, size=13.0, color=ic),
            Text(f"{name} Text", 32, 7.5, label, font_size=11.0, color=fg, font_weight="SemiBold" if active else "Regular", width=w - 38),
        ],
    )


def _build_button_style_sheet() -> Artboard:
    p_d = _palette(True)
    p_l = _palette(False)
    children: list[Any] = [
        # Full sheet background
        Rect("Sheet Base", 0, 0, W, H_SHEET, fill="#081526"),
        # ── Header Band (y=0..68) ───────────────────────────────────────────
        Rect(
            "Sheet Header BG",
            0,
            0,
            W,
            68,
            fill=LinearGradient(
                100.0,
                [
                    GradientStop(0.0, "#09182c"),
                    GradientStop(0.55, "#102742"),
                    GradientStop(1.0, "#1c1f33"),
                ],
            ),
        ),
        Line("Sheet Header Rule", 0, 67.5, W, 67.5, stroke="#3e6485", stroke_width=1.0),
        ImageRect("Sheet Logo", 24, 15, 38, 38, APP_LOGO_PATH, scale_behavior="contain", radius=8.0),
        Text("Sheet Title", 74, 12, "7ZLAF Studio", font_size=22.0, color="#f5faff", font_weight="Bold", width=210),
        Text(
            "Sheet Subtitle",
            74,
            40,
            "BUTTON STYLE SHEET  ·  Dark Navy Aero Glass  ·  Light Silver Glass  ·  WMP10 / WMP11 Transport Language  ·  Album Art Tint",
            font_size=11.2,
            color="#a9c6df",
            width=820,
        ),
        # Fixed version badge: v0.0.6.2-b5 (NOT v0.6.2-b5!)
        Rect("Sheet Version BG", 1102, 20, 272, 28, fill="#0d2238", stroke="#4d7496", stroke_width=0.95, radius=7.0),
        Text(
            "Sheet Version Text",
            1102,
            26.5,
            f"v{APP_VERSION}  ·  Segoe UI  ·  100% / 150% DPI",
            font_size=11.0,
            color="#e2f0fc",
            font_weight="SemiBold",
            align="center",
            width=272,
        ),
        _make_switcher_uv("Sheet Switcher", 1388, 22, "Btn", dark=True),
    ]

    # ── Band 1: DARK THEME (y=68..412) ──────────────────────────────────────
    b1: list[Any] = [
        Rect(
            "Dark Band BG",
            0,
            0,
            W,
            344,
            fill=LinearGradient(
                135.0,
                [
                    GradientStop(0.0, "#09182b"),
                    GradientStop(0.55, "#0d223c"),
                    GradientStop(1.0, "#081424"),
                ],
            ),
        ),
        Rect(
            "Dark Band Art Glow",
            0,
            0,
            W,
            344,
            fill=RadialGradient(
                [
                    GradientStop(0.0, ART_ORANGE, 0.14),
                    GradientStop(0.60, ART_BLUE, 0.06),
                    GradientStop(1.0, "#081424", 0.0),
                ],
                cx=0.72,
                cy=0.35,
                r=0.55,
            ),
        ),
        # Left rail
        Rect("Dark Tag BG", 24, 24, 128, 26, fill="#102742", stroke="#527da3", stroke_width=0.9, radius=6.0),
        Text("Dark Tag Text", 24, 30, "DARK THEME", font_size=11.5, color="#f5faff", font_weight="Bold", align="center", width=128),
        Text("Dark Rail Body1", 24, 62, "Dark glass buttons\non dark navy", font_size=11.2, color="#dceaf6", width=152, line_height=16.0),
        Text("Dark Rail Body2", 24, 108, "• Glass tint sampled\n  from album art", font_size=10.5, color="#a7c4dc", width=156, line_height=15.0),
        Text("Dark Rail Body3", 24, 148, "• Buttons stay dark,\n  tint follows artwork", font_size=10.5, color="#ffd1a8", font_weight="SemiBold", width=156, line_height=15.0),
        Text("Dark Rail Concept", 24, 198, "Concept-only sheet", font_size=10.0, color="#7d9fb8", width=148),
        # 01 TRANSPORT CLUSTER
        _make_section_label("Dark Sec 01", 196, 22, "01", "TRANSPORT CLUSTER", "Pill cluster · WMP10 + WMP11\nlanguage · Glossy circular action", dark=True),
        Text("D State Normal", 494, 16, "NORMAL", font_size=10.0, color="#a7c4dc", font_weight="SemiBold", align="center", width=100),
        Text("D State Hover", 618, 16, "HOVER — BRIGHTEN 10%", font_size=10.0, color="#ffd1a8", font_weight="SemiBold", align="center", width=164),
        Text("D State Active", 790, 16, "PRESSED / ON — ACTIVE", font_size=10.0, color="#a7c4dc", font_weight="SemiBold", align="center", width=156),
        # Main WMP11 pill
        Rect(
            "D Main Pill",
            484,
            38,
            468,
            78,
            fill=_dark_button_grad(),
            stroke="#5982a6",
            stroke_width=1.2,
            radius=39.0,
            shadow=soft_shadow(0.45, 16.0, 4.0),
        ),
        Rect(
            "D Main Pill Gloss",
            10 + 484,
            41,
            448,
            30,
            fill=LinearGradient(180.0, [GradientStop(0.0, "#ffffff", 0.16), GradientStop(1.0, "#ffffff", 0.01)]),
            radius=15.0,
        ),
        make_icon("shuffle", 506, 68, size=18.0, color="#edf5fc"),
        make_icon("loop", 548, 68, size=18.0, color="#edf5fc"),
        Line("D Sep1", 588, 56, 588, 98, stroke="#3c6282", stroke_width=1.0),
        make_icon("stop_square", 608, 68, size=17.0, color="#edf5fc"),
        _make_jewel_orb("D Main Pause Orb", 688, 77, 30, "pause", dark=True, is_tinted_face=True, hover=True),
        make_icon("volume", 756, 68, size=18.0, color="#edf5fc"),
        Rect("D Main Vol Track", 788, 74, 134, 6.0, fill="#1a334d", radius=3.0),
        Rect("D Main Vol Fill", 788, 74, 62, 6.0, fill=LinearGradient(90.0, [GradientStop(0.0, ART_ORANGE), GradientStop(1.0, ART_MAGENTA)]), radius=3.0),
        Circle("D Main Vol Thumb", 850, 77, 8.0, fill=_chrome_ring_grad(True), stroke=ART_ORANGE, stroke_width=1.1),
        # Small icon toggles
        Text("D Small Toggles Label", 974, 24, "Small icon toggles", font_size=11.0, color="#dceaf6", font_weight="SemiBold", width=180),
        _make_wmp10_button("D Toggle Shuffle On", 974, 46, 40, 38, "", dark=True, icon_name="shuffle", tint=ART_ORANGE, hover=True, radius=7.0, icon_color="#ffffff"),
        _make_wmp10_button("D Toggle Stop", 1020, 46, 40, 38, "", dark=True, icon_name="stop_square", radius=7.0),
        Text("D Toggle Shuffle Cap", 970, 92, "Shuffle — On", font_size=10.0, color="#a7c4dc", align="center", width=94),
        # Segmented Previous | Next
        Rect("D Seg PrevNext", 1074, 46, 86, 38, fill=_dark_button_grad(), stroke="#587fa1", stroke_width=1.0, radius=7.0),
        Line("D Seg Mid", 1117, 52, 1117, 78, stroke="#3f6585", stroke_width=1.0),
        make_icon("prev", 1087, 57, size=16.0, color="#edf5fc"),
        make_icon("next", 1131, 57, size=16.0, color="#edf5fc"),
        Text("D Seg Cap", 1068, 92, "Previous | Next", font_size=10.0, color="#a7c4dc", align="center", width=98),
        # Repeat — On (uses loop icon!)
        _make_wmp10_button("D Toggle Repeat", 1174, 46, 40, 38, "", dark=True, icon_name="loop", tint=ART_BLUE, hover=True, radius=7.0, icon_color="#ffffff"),
        _make_wmp10_button("D Toggle Pause", 1220, 46, 40, 38, "", dark=True, icon_name="pause", radius=7.0),
        Text("D Repeat Cap", 1170, 92, "Repeat — On", font_size=10.0, color="#a7c4dc", align="center", width=94),
        # Oversized Pause — Normal & Play — Hover orbs
        _make_jewel_orb("D Orb Pause Normal", 1344, 68, 38, "pause", dark=True, is_tinted_face=False, hover=False),
        Text("D Orb Pause Cap", 1296, 118, "Pause\n— Normal", font_size=10.5, color="#dceaf6", align="center", width=96, line_height=14.0),
        _make_jewel_orb("D Orb Play Hover", 1482, 68, 38, "play", dark=True, is_tinted_face=True, hover=True),
        Text("D Orb Play Cap", 1434, 118, "Play\n— Hover", font_size=10.5, color="#ffd1a8", align="center", width=96, line_height=14.0),
        # Divider rule
        Line("D Sub Divider", 196, 168, 1576, 168, stroke="#294866", stroke_width=0.9),
        # 02 NAVIGATION BUTTONS
        _make_section_label("Dark Sec 02", 196, 184, "02", "NAVIGATION BUTTONS", "Sidebar / Top nav · Selected = tinted glass", dark=True),
        _make_wmp10_button("D Nav Lib", 196, 232, 168, 38, "Library", dark=True, icon_name="music_player", tint=ART_ORANGE, hover=True, bold=True),
        _make_wmp10_button("D Nav Queue", 376, 232, 168, 38, "Queue", dark=True, icon_name="play_queue"),
        _make_wmp10_button("D Nav CD", 196, 282, 168, 38, "CD ripper", dark=True, icon_name="cd_ripper"),
        _make_wmp10_button("D Nav Set", 376, 282, 168, 38, "Settings", dark=True, icon_name="settings"),
        # 03 TOOLBAR BUTTONS
        _make_section_label("Dark Sec 03", 580, 184, "03", "TOOLBAR BUTTONS", "Primary + secondary actions · 32–36 px height", dark=True),
        _make_wmp10_button("D TB Add", 580, 232, 180, 36, "+ Add audio files", dark=True, tint=ART_ORANGE),
        _make_wmp10_button("D TB Folder", 772, 232, 170, 36, "Add folder", dark=True, icon_name="folder"),
        _make_wmp10_button("D TB Art", 580, 282, 180, 36, "Artwork & tags", dark=True, icon_name="metadata"),
        _make_wmp10_button("D TB Lib", 772, 282, 170, 36, "Library", dark=True, icon_name="music_player"),
        # 04 TOGGLE PILLS
        _make_section_label("Dark Sec 04", 982, 184, "04", "TOGGLE PILLS", "Segmented control + state pills", dark=True),
        # Segmented Track selected
        Rect("D Seg1 Shell", 982, 234, 244, 34, fill="#0b1b33", stroke="#4d7394", stroke_width=1.0, radius=17.0),
        Rect("D Seg1 Act", 984, 236, 120, 30, fill=_art_pill_grad(True), stroke=ART_ORANGE, stroke_width=1.0, radius=15.0),
        Text("D Seg1 L", 984, 243.5, "Track", font_size=11.5, color="#ffffff", font_weight="SemiBold", align="center", width=120),
        Text("D Seg1 R", 1104, 243.5, "Album", font_size=11.5, color="#b8d2e6", align="center", width=120),
        Text("D Seg1 Cap", 982, 274, "Track selected", font_size=10.0, color="#a7c4dc", align="center", width=244),
        # Segmented Album selected
        Rect("D Seg2 Shell", 1254, 234, 244, 34, fill="#0b1b33", stroke="#4d7394", stroke_width=1.0, radius=17.0),
        Rect("D Seg2 Act", 1256, 236, 120, 30, fill=_dark_button_grad(ART_BLUE, hover=True), stroke=ART_BLUE, stroke_width=1.0, radius=15.0),
        Text("D Seg2 L", 1256, 243.5, "Album", font_size=11.5, color="#ffffff", font_weight="SemiBold", align="center", width=120),
        Text("D Seg2 R", 1376, 243.5, "Track", font_size=11.5, color="#b8d2e6", align="center", width=120),
        Text("D Seg2 Cap", 1254, 274, "Album selected", font_size=10.0, color="#a7c4dc", align="center", width=244),
        # State pills (Loop uses loop icon, NOT shuffle!)
        _make_state_pill("D Pill Shuf Off", 982, 296, 120, "Shuffle: Off", "shuffle", dark=True, active=False),
        _make_state_pill("D Pill Shuf On", 1110, 296, 120, "Shuffle: On", "shuffle", dark=True, active=True, tint=ART_ORANGE),
        _make_state_pill("D Pill Loop Off", 1246, 296, 120, "Loop: Off", "loop", dark=True, active=False),
        _make_state_pill("D Pill Loop On", 1374, 296, 124, "Loop: On", "loop", dark=True, active=True, tint=ART_BLUE),
    ]
    children.append(Group("Band Dark Theme", 0, 68, b1))

    # ── Band 2: ALBUM ART TINT MATRIX (y=412..560) ──────────────────────────
    b2: list[Any] = [
        Rect("Art Matrix BG", 0, 0, W, 148, fill="#071222"),
        Line("Art Matrix Top", 0, 0.5, W, 0.5, stroke="#2d5070", stroke_width=1.0),
        Line("Art Matrix Bot", 0, 147.5, W, 147.5, stroke="#2d5070", stroke_width=1.0),
        Text("Art Matrix Heading", 24, 18, "ALBUM ART TINT", font_size=13.0, color="#f5faff", font_weight="Bold", width=156),
        Text(
            "Art Matrix Copy",
            24,
            42,
            "Same dark glass buttons\n• Tint colour follows\n  current album art\n• Contrast and shape\n  unchanged",
            font_size=10.3,
            color="#a7c4dc",
            width=156,
            line_height=15.0,
        ),
        Text("Art Matrix Sample", 24, 120, "Lossless Horizons", font_size=10.0, color=ART_ORANGE_HI, font_weight="SemiBold", width=156),
    ]
    swatches = [
        ("Sunset Orange", "#FF8A3D", ART_ORANGE, ART_MAGENTA, "from artwork"),
        ("Teal", "#2EC4B6", ART_CYAN, "#1a6875", "from artwork"),
        ("Magenta", "#E94D9E", ART_MAGENTA, "#7a2360", "from artwork"),
        ("Green", "#4CC96F", ART_GREEN, "#246e40", "from artwork"),
    ]
    for i, (label, hex_txt, sw_a, sw_b, sub) in enumerate(swatches):
        sx = 196.0 + i * 314.0
        b2.append(
            Group(
                f"Tint Card {label}",
                sx,
                16,
                [
                    Rect(
                        f"TC {label} BG",
                        0,
                        0,
                        300,
                        116,
                        fill="#0c1c30",
                        stroke=_mix_hex(sw_a, "#3d6180", 0.45),
                        stroke_width=1.1,
                        radius=10.0,
                    ),
                    Rect(
                        f"TC {label} Swatch",
                        12,
                        12,
                        44,
                        36,
                        fill=LinearGradient(135.0, [GradientStop(0.0, sw_a), GradientStop(1.0, sw_b)]),
                        stroke="#ffffff",
                        stroke_width=0.6,
                        radius=6.0,
                    ),
                    Text(f"TC {label} Title", 66, 13, label, font_size=12.5, color="#f5faff", font_weight="Bold", width=210),
                    Text(f"TC {label} Sub", 66, 31, f"{hex_txt}  ·  {sub}", font_size=10.5, color="#a7c4dc", width=220),
                    _make_mini_transport_pill(f"TC {label} Pill", 13, 52, sw_a, dark=True),
                ],
            )
        )
    # Explicit rule callout on right
    b2.extend([
        Text("Rule L1", 1456, 38, "→ Buttons stay dark", font_size=10.8, color="#dceaf6", font_weight="SemiBold", width=136),
        Text("Rule L2", 1456, 62, "→ Buttons stay light", font_size=10.8, color="#dceaf6", font_weight="SemiBold", width=136),
        Text("Rule L3", 1456, 86, "→ Tint follows", font_size=10.8, color=ART_ORANGE_HI, font_weight="SemiBold", width=136),
        Text("Rule L4", 1468, 102, "album art", font_size=10.8, color=ART_ORANGE_HI, font_weight="SemiBold", width=124),
    ])
    children.append(Group("Band Art Tint Matrix", 0, 412, b2))

    # ── Band 3: LIGHT THEME (y=560..898) ────────────────────────────────────
    b3: list[Any] = [
        Rect(
            "Light Band BG",
            0,
            0,
            W,
            338,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#dcecf9"),
                    GradientStop(0.55, "#e7f2fb"),
                    GradientStop(1.0, "#d9eaf7"),
                ],
            ),
        ),
        # Left rail
        Rect("Light Tag BG", 24, 22, 128, 26, fill="#edf5fc", stroke="#8db2cf", stroke_width=0.95, radius=6.0),
        Text("Light Tag Text", 24, 28, "LIGHT THEME", font_size=11.5, color="#16324a", font_weight="Bold", align="center", width=128),
        Text("Light Rail Body1", 24, 60, "Light silver-white glass\nbuttons on light surface", font_size=11.0, color="#1e3d56", width=156, line_height=15.5),
        Text("Light Rail Body2", 24, 104, "• Soft blue art tint", font_size=10.5, color="#456680", width=156),
        Text("Light Rail Body3", 24, 128, "• Buttons stay light,\n  tint follows artwork", font_size=10.5, color="#11558f", font_weight="SemiBold", width=156, line_height=15.0),
        # 01 TRANSPORT CLUSTER
        _make_section_label("Light Sec 01", 196, 20, "01", "TRANSPORT CLUSTER", "Pill cluster · WMP10 + WMP11 language\n· Glossy circular action", dark=False),
        Text("L State Normal", 494, 16, "NORMAL", font_size=10.0, color="#456680", font_weight="SemiBold", align="center", width=100),
        Text("L State Hover", 636, 16, "HOVER", font_size=10.0, color="#1463a8", font_weight="SemiBold", align="center", width=100),
        Text("L State Active", 790, 16, "PRESSED / ON", font_size=10.0, color="#456680", font_weight="SemiBold", align="center", width=140),
        # Light silver-glass WMP11 pill
        Rect(
            "L Main Pill",
            484,
            38,
            468,
            78,
            fill=_light_button_grad(),
            stroke="#8cb2cf",
            stroke_width=1.2,
            radius=39.0,
            shadow=soft_shadow(0.16, 12.0, 3.0),
        ),
        Rect(
            "L Main Pill Gloss",
            494,
            41,
            448,
            30,
            fill=LinearGradient(180.0, [GradientStop(0.0, "#ffffff", 0.85), GradientStop(1.0, "#ffffff", 0.08)]),
            radius=15.0,
        ),
        make_icon("shuffle", 506, 68, size=18.0, color="#1f415e"),
        make_icon("loop", 548, 68, size=18.0, color="#1f415e"),
        Line("L Sep1", 588, 56, 588, 98, stroke="#a7c4dc", stroke_width=1.0),
        make_icon("stop_square", 608, 68, size=17.0, color="#1f415e"),
        _make_jewel_orb("L Main Pause Orb", 688, 77, 30, "pause", dark=False, tint_a=ART_BLUE, tint_b="#7cbef7", is_tinted_face=True, hover=False),
        make_icon("volume", 756, 68, size=18.0, color="#1f415e"),
        Rect("L Main Vol Track", 788, 74, 134, 6.0, fill="#b8d1e5", radius=3.0),
        Rect("L Main Vol Fill", 788, 74, 68, 6.0, fill=ART_BLUE, radius=3.0),
        Circle("L Main Vol Thumb", 856, 77, 8.0, fill=_chrome_ring_grad(False), stroke="#4d8bc2", stroke_width=1.1),
        # Small icon toggles
        Text("L Small Toggles Label", 974, 22, "Small icon toggles", font_size=11.0, color="#16324a", font_weight="SemiBold", width=180),
        _make_wmp10_button("L Toggle Shuffle On", 974, 44, 40, 38, "", dark=False, icon_name="shuffle", tint=ART_BLUE, hover=True, radius=7.0, icon_color="#0e4f8f"),
        _make_wmp10_button("L Toggle Stop", 1020, 44, 40, 38, "", dark=False, icon_name="stop_square", radius=7.0),
        Text("L Shuffle Cap", 970, 90, "Shuffle — On", font_size=10.0, color="#456680", align="center", width=94),
        Rect("L Seg PrevNext", 1074, 44, 86, 38, fill=_light_button_grad(), stroke="#8cb2cf", stroke_width=1.0, radius=7.0),
        Line("L Seg Mid", 1117, 50, 1117, 76, stroke="#adc7db", stroke_width=1.0),
        make_icon("prev", 1087, 55, size=16.0, color="#1f415e"),
        make_icon("next", 1131, 55, size=16.0, color="#1f415e"),
        Text("L Seg Cap", 1068, 90, "Previous | Next", font_size=10.0, color="#456680", align="center", width=98),
        _make_wmp10_button("L Toggle Repeat", 1174, 44, 40, 38, "", dark=False, icon_name="loop", tint=ART_BLUE, hover=True, radius=7.0, icon_color="#0e4f8f"),
        _make_wmp10_button("L Toggle Pause", 1220, 44, 40, 38, "", dark=False, icon_name="pause", radius=7.0),
        Text("L Repeat Cap", 1170, 90, "Repeat — On", font_size=10.0, color="#456680", align="center", width=94),
        # Oversized light Pause & Play orbs
        _make_jewel_orb("L Orb Pause Normal", 1326, 66, 34, "pause", dark=False, tint_a=ART_BLUE, tint_b="#a3cef7", is_tinted_face=False, hover=False),
        Text("L Orb Pause Cap", 1284, 110, "Pause\nNormal", font_size=10.2, color="#1e3d56", align="center", width=84, line_height=13.5),
        _make_jewel_orb("L Orb Play Hover", 1418, 66, 34, "play", dark=False, tint_a=ART_BLUE, tint_b="#70b7fa", is_tinted_face=True, hover=True),
        Text("L Orb Play Cap", 1376, 110, "Play\nHover", font_size=10.2, color="#1463a8", align="center", width=84, line_height=13.5),
        # Volume sliders — Normal & Hover
        make_icon("volume", 1474, 34, size=14.0, color="#1f415e"),
        Rect("L VolN Track", 1496, 39, 82, 4.0, fill="#b8d1e5", radius=2.0),
        Rect("L VolN Fill", 1496, 39, 44, 4.0, fill=ART_BLUE, radius=2.0),
        Circle("L VolN Thumb", 1540, 41, 5.5, fill=_chrome_ring_grad(False), stroke="#5a8fba", stroke_width=1.0),
        Text("L VolN Cap", 1474, 52, "Volume slider — Normal", font_size=9.5, color="#456680", width=114),
        make_icon("volume", 1474, 80, size=14.0, color="#1463a8"),
        Rect("L VolH Track", 1496, 85, 82, 4.0, fill="#b8d1e5", radius=2.0),
        Rect("L VolH Fill", 1496, 85, 58, 4.0, fill=ART_BLUE, radius=2.0),
        Circle("L VolH Thumb", 1554, 87, 6.2, fill=_chrome_ring_grad(False), stroke=ART_BLUE, stroke_width=1.2),
        Text("L VolH Cap", 1474, 98, "Volume slider — Hover", font_size=9.5, color="#1463a8", width=114),
        # Sub divider
        Line("L Sub Divider", 196, 162, 1576, 162, stroke="#b4cee3", stroke_width=0.9),
        # 02 NAVIGATION BUTTONS
        _make_section_label("Light Sec 02", 196, 180, "02", "NAVIGATION BUTTONS", "Sidebar / Top nav · Selected = blue tint", dark=False),
        _make_wmp10_button("L Nav Lib", 196, 228, 168, 38, "Library", dark=False, icon_name="music_player", tint=ART_BLUE, hover=True, bold=True),
        _make_wmp10_button("L Nav Queue", 376, 228, 168, 38, "Queue", dark=False, icon_name="play_queue"),
        _make_wmp10_button("L Nav CD", 196, 278, 168, 38, "CD ripper", dark=False, icon_name="cd_ripper"),
        _make_wmp10_button("L Nav Set", 376, 278, 168, 38, "Settings", dark=False, icon_name="settings"),
        # 03 TOOLBAR BUTTONS
        _make_section_label("Light Sec 03", 580, 180, "03", "TOOLBAR BUTTONS", "Primary + secondary actions · 32–36 px height", dark=False),
        _make_wmp10_button("L TB Add", 580, 228, 180, 36, "+ Add audio files", dark=False, tint=ART_BLUE, hover=True, bold=True),
        _make_wmp10_button("L TB Folder", 772, 228, 170, 36, "Add folder", dark=False, icon_name="folder"),
        _make_wmp10_button("L TB Art", 580, 278, 180, 36, "Artwork & tags", dark=False, icon_name="metadata"),
        _make_wmp10_button("L TB Lib", 772, 278, 170, 36, "Library", dark=False, icon_name="music_player"),
        # 04 TOGGLE PILLS (FIXED typo: NO "Trackfuffle"!)
        _make_section_label("Light Sec 04", 982, 180, "04", "TOGGLE PILLS", "Segmented control + state pills", dark=False),
        Rect("L Seg1 Shell", 982, 228, 244, 34, fill="#dceaf5", stroke="#8eb3cf", stroke_width=1.0, radius=17.0),
        Rect("L Seg1 Act", 984, 230, 120, 30, fill=_light_button_grad(ART_BLUE, hover=True), stroke=ART_BLUE, stroke_width=1.0, radius=15.0),
        Text("L Seg1 L", 984, 237.5, "Track", font_size=11.5, color="#0f3459", font_weight="SemiBold", align="center", width=120),
        Text("L Seg1 R", 1104, 237.5, "Album", font_size=11.5, color="#3a5d78", align="center", width=120),
        Rect("L Seg2 Shell", 1254, 228, 244, 34, fill="#dceaf5", stroke="#8eb3cf", stroke_width=1.0, radius=17.0),
        Rect("L Seg2 Act", 1376, 230, 120, 30, fill=_light_button_grad(ART_ORANGE, hover=True), stroke=ART_ORANGE, stroke_width=1.0, radius=15.0),
        Text("L Seg2 L", 1256, 237.5, "Album", font_size=11.5, color="#3a5d78", align="center", width=120),
        Text("L Seg2 R", 1376, 237.5, "Track", font_size=11.5, color="#6b3413", font_weight="SemiBold", align="center", width=120),
        # Fixed clean caption!
        Text(
            "L Toggle Caption",
            982,
            268,
            "Track / Album  ·  Shuffle: Off  ·  Loop: On",
            font_size=10.2,
            color="#3d5e78",
            align="center",
            width=516,
        ),
        _make_state_pill("L Pill Shuf Off", 982, 290, 120, "Shuffle: Off", "shuffle", dark=False, active=False),
        _make_state_pill("L Pill Shuf On", 1110, 290, 120, "Shuffle: On", "shuffle", dark=False, active=True, tint=ART_ORANGE),
        _make_state_pill("L Pill Loop Off", 1246, 290, 120, "Loop: Off", "loop", dark=False, active=False),
        _make_state_pill("L Pill Loop On", 1374, 290, 124, "Loop: On", "loop", dark=False, active=True, tint=ART_BLUE),
    ]
    children.append(Group("Band Light Theme", 0, 560, b3))

    # ── Band 4: BOTTOM SPECIFICATION STRIP (y=898..1000) ────────────────────
    b4: list[Any] = [
        Rect("Spec Strip BG", 0, 0, W, 102, fill="#edf4fb"),
        Line("Spec Strip Top", 0, 0.5, W, 0.5, stroke="#b4cde0", stroke_width=1.0),
        # COLOR RULE
        Text("Spec Color Heading", 24, 10, "COLOR RULE", font_size=10.5, color="#16324a", font_weight="Bold", width=200),
        Rect("Sw Dark", 24, 30, 34, 34, fill="#0b1b33", stroke="#4d7091", stroke_width=0.9, radius=5.0),
        Text("Sw Dark Txt", 66, 31, "#0B1B33\nDark theme\nButtons stay dark", font_size=9.4, color="#244259", width=116, line_height=11.5),
        Rect("Sw Tint", 184, 30, 34, 34, fill=LinearGradient(135.0, [GradientStop(0.0, ART_ORANGE), GradientStop(1.0, ART_MAGENTA)]), stroke="#e3925d", stroke_width=0.9, radius=5.0),
        Text("Sw Tint Txt", 226, 31, "#FF8A3D\nAlbum art tint\nGlass tint only", font_size=9.4, color="#244259", width=116, line_height=11.5),
        Rect("Sw Light", 344, 30, 34, 34, fill="#f2f6fb", stroke="#9cb9d1", stroke_width=1.0, radius=5.0),
        Text("Sw Light Txt", 386, 31, "#F2F6FB\nLight theme\nButtons stay light", font_size=9.4, color="#244259", width=120, line_height=11.5),
        # SURFACE & BORDER
        Text("Spec Surf Heading", 528, 10, "SURFACE & BORDER", font_size=10.5, color="#16324a", font_weight="Bold", width=220),
        Text(
            "Spec Surf Body",
            528,
            28,
            "Aero glass: 12% white top highlight, 1 px #3A6EA8 40%\ninner shadow, 0 1px 0 rgba(255,255,255,.12), outer glow\n0 0 12px rgba tint .25 on hover",
            font_size=9.8,
            color="#2c4b63",
            width=282,
            line_height=13.5,
        ),
        # TYPOGRAPHY
        Text("Spec Type Heading", 836, 10, "TYPOGRAPHY", font_size=10.5, color="#16324a", font_weight="Bold", width=220),
        Text("Spec Type Aa", 836, 26, "Aa", font_size=34.0, color="#16324a", font_weight="SemiBold", width=62),
        Text(
            "Spec Type Body",
            904,
            28,
            "Segoe UI  Semibold 13 px / Regular 12 px\nButton label — 13 px Semibold\nCaption — 11 px Regular #9AB0D9",
            font_size=9.8,
            color="#2c4b63",
            width=260,
            line_height=13.5,
        ),
        # INTERACTION
        Text("Spec Int Heading", 1188, 10, "INTERACTION", font_size=10.5, color="#16324a", font_weight="Bold", width=220),
        _make_wmp10_button("Spec Normal", 1188, 28, 76, 30, "Normal", dark=False, radius=5.0, font_size=10.2),
        Rect("Spec Hover BG", 1272, 28, 150, 30, fill=LinearGradient(180.0, [GradientStop(0.0, "#1d74cf"), GradientStop(1.0, "#0f59a8")]), stroke="#0c488a", stroke_width=0.9, radius=5.0),
        Text("Spec Hover Text", 1272, 35.5, "Hover — Brighten 10% + tint", font_size=9.2, color="#ffffff", font_weight="SemiBold", align="center", width=150),
        Rect("Spec Press BG", 1430, 28, 146, 30, fill="#d4e3f2", stroke="#7ea2c2", stroke_width=0.9, radius=5.0),
        Text("Spec Press Text", 1430, 35.5, "Pressed — Inset 1 px + dark", font_size=9.2, color="#16324a", font_weight="SemiBold", align="center", width=146),
        Text("Spec Focus Note", 1188, 63, "Focus ring: 2 px #2E9BFF at 60% opacity", font_size=9.5, color="#3a5d78", width=320),
        # Bottom footer line
        Line("Spec Foot Rule", 24, 80, W - 24, 80, stroke="#c8dceb", stroke_width=0.8),
        Text(
            "Spec Foot Left",
            24,
            84,
            f"Designed for 7ZLAF Studio v{APP_VERSION} · 7ZLAF · 16:10 / 4K · WMP10/11 Shape · Concept-only",
            font_size=9.5,
            color="#4a6a82",
            width=660,
        ),
        Text(
            "Spec Foot Right",
            860,
            84,
            "7ZLAF Studio — Button Style Sheet · Dark Navy Aero Glass / Light Silver Glass · WMP10/WMP11 Transport Reference",
            font_size=9.5,
            color="#4a6a82",
            align="right",
            width=716,
        ),
    ]
    children.append(Group("Band Spec Strip", 0, 898, b4))

    return Artboard(
        slug=SLUG_BTN,
        name="Button style sheet - WMP art tint",
        width=W,
        height=H_SHEET,
        fill="#081526",
        children=children,
        category=CATEGORY_CONCEPTS,
        escape_to=ESCAPE_TARGET,
    )


def build_desktop_art_tint_artboards() -> list[Artboard]:
    """Return the 3 native WMP art-tint desktop concept & style sheet artboards."""
    return [
        _build_concept_uv(dark=True),
        _build_concept_uv(dark=False),
        _build_button_style_sheet(),
    ]
