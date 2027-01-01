"""Desktop Settings (8 standard tabs + 11b Developer), Mini Player (3), Full Screen Player,
Album Wizards (3), and About / Changelog / Licences / Welcome modal artboards for the
7ZLAF Studio v0.0.6.2-b5 Adobe XD export.

All window-modal artboards use the real Slint 1200x800 default window geometry with
left-aligned Row 1/Row 2 chrome, inner-workspace-only artwork wash, heavy #000000cc
overlay scrim, 100% opaque #1d303e dialog cards, and ZERO native Background Blurs
(Slint has no backdrop blur). All dialog chrome helpers are self-contained inside this
module; it imports only `scripts.xd_export.scene` and `scripts.xd_export.icons`.
"""

from __future__ import annotations

from scripts.xd_export.icons import make_icon
from scripts.xd_export.scene import (
    ACEHERCULES_LOGO_PATH,
    APP_LOGO_PATH,
    DEMO_COVER_ART_PATH,
    PREVIOUS_ARTBOARD,
    SLINT_BADGE_PATH,
    TENPANDABNM_LOGO_PATH,
    Artboard,
    Blur,
    Circle,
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
# Theme tokens (rc1 Dark palette from apps/studio/slint/theme.slint)
# ---------------------------------------------------------------------------

WINDOW_BG = "#243f51"
CONTENT_BG = "#203847"
SIDEBAR_BG = "#223b4b"
DIALOG_BG = "#1d303e"
PANEL_BG = "#263f4f"
PANEL_BORDER = "#668b9e"
HEADER_BG = "#2c536b"
TOOLBAR_BG = "#2b4a5d"
TOOLBAR_BORDER = "#60879b"
STEEL_BORDER = "#3c5c72"
REFRACTION_BORDER = "#527c96"
TEXT_PRIMARY = "#e4f0f7"
TEXT_TITLE = "#e4f4ff"
TEXT_MUTED = "#c3d9e7"
ACCENT = "#8ed7ff"
ACCENT_BRIGHT = "#3cb0f0"
ACCENT_BTN = "#0763ae"
ACCENT_BTN_FG = "#f5fcff"
BTN_FG = "#edf7fc"
BTN_DISABLED = "#304958"
BTN_DISABLED_FG = "#9cb0bd"
NAV_SELECTED = "#356b88"
NAV_SELECTED_BORDER = "#83b4cb"
INPUT_BG = "#0f1c26"
INPUT_FG = "#e6f4fb"
INPUT_PLACEHOLDER = "#8aa3b3"
TABLE_BG = "#12202b"
TABLE_HEADER_BG = "#233e50"
LIST_BG = "#233947"
LIST_ALT_BG = "#2d4858"
LIST_BORDER = "#638397"
NOTICE_BG = "#2b4657"
NOTICE_BORDER = "#76b8df"
VIZ_BG = "#071019"
VIZ_BORDER = "#2d526b"
VIZ_METER_GROOVE = "#122433"
VIZ_BAR_TOP = "#91bde0"
VIZ_BAR_BOTTOM = "#6ea0c8"
VIZ_RMS_L = "#6ec8a0"
VIZ_RMS_R = "#6ea0c8"
EQ_AMBER = "#d9a760"
SCROLL_TRACK = "#1a2e3c"
SCROLL_THUMB = "#55788c"

# Real Slint CheckBox colors (warm cream/tan checked well with dark checkmark)
CB_CHECKED_BG = "#e2cfa8"
CB_CHECKED_BORDER = "#9e8e6e"
CB_CHECKED_INK = "#1b2832"

APP_VERSION = "0.0.6.2-b5"
RUNTIME_STATUS_LINE = "0.0.6.2-b5 | Slint RF Desktop | Windows 11 (Build 26300) | Display backend: windows"

# Unified demo track metadata across Mini Player & Full Screen
DEMO_TITLE = "03 - Prism Contiguity"
DEMO_ARTIST = "7ZLAF Studio Ensemble"
DEMO_ALBUM = "Lossless Horizons"
DEMO_TIME = "0:10 / 0:27"

CAT_SETTINGS = "03 - Desktop Settings"
CAT_MODALS = "04 - Desktop Views & Modals"

PLAYER_HOME_SLUG = "01-music-player-dark"
PLAYER_LIGHT_SLUG = "02-music-player-light"
BLUR_MATRIX_SLUG = "01b-blur-comparison-matrix"
MENUS_1_SLUG = "07c-desktop-dropdown-menus-1"
MENUS_2_SLUG = "07d-desktop-dropdown-menus-2"
ABOUT_SLUG = "21a-about-dialog"
CHANGELOG_SLUG = "21b-changelog-dialog"
LICENSES_SLUG = "21c-licenses-dialog"
FIRST_RUN_SLUG = "21d-welcome-first-run-dialog"
ALBUM_PACK_SLUG = "18-album-tools-pack"
ALBUM_UNPACK_SLUG = "19-album-tools-unpack"
SETTINGS_DEV_SLUG = "11b-settings-developer"
INSTALLER_SLUG = "29a-windows-msi-wizard-menus"

SETTINGS_NAV_STANDARD: list[tuple[str, str]] = [
    ("Appearance", "08-settings-appearance"),
    ("Playback", "09-settings-playback"),
    ("CD ripper", "10-settings-cd-ripper"),
    ("Conversion", "11-settings-conversion"),
    ("Batch", "12-settings-batch"),
    ("Metadata", "13-settings-metadata"),
    ("Diagnostics", "14-settings-diagnostics"),
    ("System info", "15-settings-system-info"),
]

SETTINGS_NAV_DEVELOPER: list[tuple[str, str]] = [
    *SETTINGS_NAV_STANDARD,
    ("Developer", SETTINGS_DEV_SLUG),
]

# Slint Aero gloss button gradients (used throughout dialogs)
BTN_GLOSS = LinearGradient(
    180,
    [
        GradientStop(0.0, "#4f7286"),
        GradientStop(0.49, "#3d5e72"),
        GradientStop(0.50, "#314e60"),
        GradientStop(1.0, "#294354"),
    ],
)
PLAY_ORB_GRAD = RadialGradient(
    [
        GradientStop(0.0, "#f5fcff"),
        GradientStop(0.18, "#6ec0f2"),
        GradientStop(0.46, "#1a86d4"),
        GradientStop(0.78, "#0a5696"),
        GradientStop(1.0, "#063868"),
    ]
)
CHROME_ORB_DARK = RadialGradient(
    [
        GradientStop(0.0, "#708090"),
        GradientStop(0.50, "#2a3642"),
        GradientStop(1.0, "#10161c"),
    ]
)
DIALOG_SHADOW = DropShadow(dx=0.0, dy=16.0, blur=36.0, hex_color="#000000", alpha=0.60)

# Only Object Blur (background=False) is ever used for simulated artwork soft-focus.
BLUR_SHELL_ART = Blur(amount=8.0, background=False)
BLUR_FS_ART = Blur(amount=18.0, background=False)

DEFAULT_SPECTRUM = [38, 62, 78, 86, 72, 64, 80, 68, 54, 48, 60, 44, 34, 24, 16]


# ---------------------------------------------------------------------------
# Generic layout & text helpers
# ---------------------------------------------------------------------------

def _wrap_lines(text: str, max_chars: int) -> list[str]:
    """Word-wrap text explicitly so SVG/XD renderers never clip single lines."""
    out: list[str] = []
    for para in text.split("\n"):
        para = para.strip()
        if not para:
            out.append("")
            continue
        words = para.split(" ")
        cur = words[0]
        for w in words[1:]:
            if len(cur) + 1 + len(w) <= max_chars:
                cur = f"{cur} {w}"
            else:
                out.append(cur)
                cur = w
        out.append(cur)
    return out


def _wrapped_text(
    name: str,
    x: float,
    y: float,
    text: str,
    width: float,
    font_size: float = 12.0,
    color: str = TEXT_PRIMARY,
    font_weight: str = "Regular",
    font_family: str = "Segoe UI",
    line_height: float | None = None,
    char_factor: float = 0.53,
    opacity: float = 1.0,
) -> tuple[list[Text], float]:
    lh = line_height if line_height is not None else round(font_size * 1.38, 1)
    max_chars = max(14, int(width / (font_size * char_factor)))
    lines = _wrap_lines(text, max_chars)
    nodes: list[Text] = []
    for i, line in enumerate(lines):
        if line == "":
            continue
        nodes.append(
            Text(
                name=f"{name}_l{i}",
                x=x,
                y=y + i * lh,
                text=line,
                font_size=font_size,
                color=color,
                font_family=font_family,
                font_weight=font_weight,
                width=width,
                line_height=lh,
                opacity=opacity,
            )
        )
    return nodes, len(lines) * lh


def _app_logo_mark(name: str, x: float, y: float, size: float = 24.0) -> ImageRect:
    """Real BrandAssets.app-logo raster asset (assets/7zlaf-studio-icon-512.png)."""
    return ImageRect(
        name=name,
        x=x,
        y=y,
        width=size,
        height=size,
        image_path=APP_LOGO_PATH,
        scale_behavior="contain",
    )


def _credit_mark(name: str, x: float, y: float, size: float, label: str, image_path: str) -> Group:
    """Real contributor logo asset matching studio_shell.slint CreditMark."""
    children: list = [
        ImageRect(
            name=f"{name}_logo",
            x=0,
            y=0,
            width=size,
            height=size,
            image_path=image_path,
            scale_behavior="contain",
        ),
    ]
    if label:
        children.append(
            Text(
                name=f"{name}_label",
                x=size + 6.0,
                y=(size - 14.4) / 2.0,
                text=label,
                font_size=12.0,
                color=TEXT_PRIMARY,
                font_weight="Semibold",
                width=126.0,
            )
        )
    return Group(name=name, x=x, y=y, children=children)


def _button(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    label: str,
    disabled: bool = False,
    font_size: float = 11.5,
    link_to: str | None = None,
    icon_name: str | None = None,
) -> Group:
    """Slint grey/slate Aero gloss button (radius=4.0, height default 30px)."""
    fill = BTN_DISABLED if disabled else BTN_GLOSS
    stroke = STEEL_BORDER if disabled else "#7898a8"
    fg = BTN_DISABLED_FG if disabled else BTN_FG
    children: list = [
        Rect(
            name=f"{name}_bg",
            x=0,
            y=0,
            width=w,
            height=h,
            radius=4.0,
            fill=fill,
            stroke=stroke,
            stroke_width=1.0,
            opacity=0.72 if disabled else 1.0,
        ),
    ]
    if icon_name:
        children.append(make_icon(icon_name, 9.0, (h - 14.0) / 2.0, size=14.0, color=fg))
        children.append(
            Text(
                name=f"{name}_lbl",
                x=27.0,
                y=(h - font_size * 1.25) / 2.0 + 0.6,
                text=label,
                font_size=font_size,
                color=fg,
                font_weight="Regular",
                align="left",
                width=max(20.0, w - 33.0),
            )
        )
    else:
        children.append(
            Text(
                name=f"{name}_lbl",
                x=6.0,
                y=(h - font_size * 1.25) / 2.0 + 0.6,
                text=label,
                font_size=font_size,
                color=fg,
                font_weight="Regular",
                align="center",
                width=max(20.0, w - 12.0),
            )
        )
    return Group(name=name, x=x, y=y, children=children, link_to=link_to)


def _combo_box(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    value: str,
    disabled: bool = False,
    link_to: str | None = None,
) -> Group:
    return Group(
        name=name,
        x=x,
        y=y,
        opacity=0.55 if disabled else 1.0,
        link_to=link_to,
        children=[
            Rect(
                name=f"{name}_bg",
                x=0,
                y=0,
                width=w,
                height=h,
                radius=4.0,
                fill=INPUT_BG,
                stroke=STEEL_BORDER,
                stroke_width=1.0,
            ),
            Text(
                name=f"{name}_val",
                x=10.0,
                y=(h - 14.5) / 2.0 + 0.5,
                text=value,
                font_size=11.5,
                color=INPUT_FG,
                width=w - 34.0,
            ),
            Path(
                name=f"{name}_chev",
                x=w - 22.0,
                y=(h - 12.0) / 2.0,
                d="M6 9l6 6 6-6",
                width=12.0,
                height=12.0,
                viewbox_w=24,
                viewbox_h=24,
                stroke=TEXT_MUTED,
                stroke_width=2.0,
            ),
        ],
    )


def _line_edit(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    value: str,
    placeholder: str = "",
    mono: bool = False,
    disabled: bool = False,
) -> Group:
    display = value if value else placeholder
    color = INPUT_FG if value else INPUT_PLACEHOLDER
    return Group(
        name=name,
        x=x,
        y=y,
        opacity=0.55 if disabled else 1.0,
        children=[
            Rect(
                name=f"{name}_bg",
                x=0,
                y=0,
                width=w,
                height=h,
                radius=4.0,
                fill=INPUT_BG,
                stroke=STEEL_BORDER,
                stroke_width=1.0,
            ),
            Text(
                name=f"{name}_txt",
                x=9.0,
                y=(h - 14.0) / 2.0 + 0.5,
                text=display,
                font_size=11.0 if mono else 11.5,
                color=color,
                font_family="Consolas" if mono else "Segoe UI",
                width=w - 18.0,
            ),
        ],
    )


def _info_badge(name: str, x: float, y: float, size: float = 15.0) -> Group:
    """Compact SettingInfoIcon (`ⓘ`) trigger; helper text lives behind this icon."""
    return Group(
        name=name,
        x=x,
        y=y,
        children=[make_icon("info", 0.5, 0.5, size=size - 1.0, color=TEXT_MUTED)],
    )


def _checkbox_row(
    name: str,
    x: float,
    y: float,
    w: float,
    label: str,
    checked: bool = False,
    has_info: bool = True,
    disabled: bool = False,
    link_to: str | None = None,
) -> tuple[Group, float]:
    """Slint checkbox (16x16 warm cream/tan checked well, dark ink checkmark, no helper subtitle)."""
    box_y = 2.0
    children: list = [
        Rect(
            name=f"{name}_box",
            x=0,
            y=box_y,
            width=16.0,
            height=16.0,
            radius=3.0,
            fill=CB_CHECKED_BG if checked else INPUT_BG,
            stroke=CB_CHECKED_BORDER if checked else PANEL_BORDER,
            stroke_width=1.0,
        ),
    ]
    if checked:
        children.append(
            Path(
                name=f"{name}_check",
                x=2.0,
                y=box_y + 2.0,
                d="M4 12.5 L9.5 18 L20 6",
                width=12.0,
                height=12.0,
                viewbox_w=24,
                viewbox_h=24,
                stroke=CB_CHECKED_INK,
                stroke_width=2.8,
            )
        )
    label_w = w - 24.0 - (22.0 if has_info else 0.0)
    txt_nodes, txt_h = _wrapped_text(
        f"{name}_lbl",
        x=24.0,
        y=2.0,
        text=label,
        width=label_w,
        font_size=11.5,
        color=TEXT_PRIMARY,
        line_height=15.0,
        char_factor=0.52,
    )
    children.extend(txt_nodes)
    cur_h = max(20.0, txt_h + 2.0)
    if has_info:
        est_w = min(label_w, len(label) * 6.0 + 6.0)
        info_x = 24.0 + est_w if len(txt_nodes) == 1 else w - 16.0
        children.append(_info_badge(f"{name}_info", x=min(w - 16.0, info_x), y=2.5))
    return (
        Group(name=name, x=x, y=y, children=children, opacity=0.55 if disabled else 1.0, link_to=link_to),
        cur_h + 4.0,
    )


def _slider_row(
    name: str,
    x: float,
    y: float,
    w: float,
    label: str,
    ratio: float,
    disabled: bool = False,
    fill_color: str = ACCENT_BRIGHT,
    link_to: str | None = None,
) -> tuple[Group, float]:
    clamped = max(0.0, min(1.0, ratio))
    track_y = 18.0
    track_h = 4.0
    fill_w = max(4.0, w * clamped)
    thumb_cx = max(6.0, min(w - 6.0, w * clamped))
    grp = Group(
        name=name,
        x=x,
        y=y,
        opacity=0.52 if disabled else 1.0,
        link_to=link_to,
        children=[
            Text(name=f"{name}_lbl", x=0, y=0, text=label, font_size=11.0, color=TEXT_MUTED, width=w),
            Rect(name=f"{name}_track", x=0, y=track_y, width=w, height=track_h, radius=2.0, fill=INPUT_BG, stroke=STEEL_BORDER, stroke_width=0.8),
            Rect(name=f"{name}_fill", x=0, y=track_y, width=fill_w, height=track_h, radius=2.0, fill=fill_color),
            Circle(name=f"{name}_thumb", cx=thumb_cx, cy=track_y + track_h / 2.0, r=6.0, fill="#f5fcff", stroke=PANEL_BORDER, stroke_width=1.0),
        ],
    )
    return grp, 30.0


def _transport_orb(
    name: str,
    cx: float,
    cy: float,
    r: float,
    icon_name: str | None = None,
    accent: bool = False,
    engaged: bool = False,
    square: bool = False,
    badge: str | None = None,
    slashed: bool = False,
    link_to: str | None = None,
) -> Group:
    fill = PLAY_ORB_GRAD if accent else CHROME_ORB_DARK
    stroke = "#b7e6ff" if accent else (ACCENT if engaged else "#8eacbf")
    ink = "#f7fbff" if (accent or engaged) else "#e4f0f7"
    children: list = [
        Circle(
            name=f"{name}_orb",
            cx=r,
            cy=r,
            r=r,
            fill=fill,
            stroke=stroke,
            stroke_width=1.3 if (accent or engaged) else 1.0,
            shadow=DropShadow(0.0, 2.0, 6.0, "#000000", 0.45),
        ),
    ]
    if square:
        sq = r * 0.68
        children.append(Rect(name=f"{name}_sq", x=r - sq / 2.0, y=r - sq / 2.0, width=sq, height=sq, radius=2.0, fill=ink))
    elif icon_name:
        isize = r * 0.96
        ox = 1.2 if icon_name == "play" else 0.0
        children.append(make_icon(icon_name, r - isize / 2.0 + ox, r - isize / 2.0, size=isize, color=ink))
    if slashed:
        children.append(Line(name=f"{name}_slash", x1=r * 0.45, y1=r * 1.55, x2=r * 1.55, y2=r * 0.45, stroke="#ff9e9e", stroke_width=2.0))
    if badge:
        children.append(Circle(name=f"{name}_badge_bg", cx=r * 1.62, cy=r * 0.42, r=6.5, fill=ACCENT_BTN, stroke=ACCENT, stroke_width=0.9))
        children.append(Text(name=f"{name}_badge_txt", x=r * 1.62 - 6.5, y=r * 0.42 - 5.5, text=badge, font_size=8.5, color=ACCENT_BTN_FG, font_weight="Bold", align="center", width=13.0))
    return Group(name=name, x=cx - r, y=cy - r, children=children, link_to=link_to)


def _spectrum_visualizer(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    compact: bool = False,
    stage: bool = False,
    bands: list[int] | None = None,
    rms_l: float = 0.72,
    rms_r: float = 0.64,
    audible_label: str | None = None,
    dual_hue: bool = False,
) -> Group:
    """Opaque/translucent dark spectrum visualizer well (no native backdrop blur)."""
    levels = bands if bands is not None else DEFAULT_SPECTRUM
    pad = 4.0 if compact else (6.0 if stage else 8.0)
    gap = 2.0 if compact else 4.0
    bg_alpha = 0.68 if compact else (0.72 if stage else 1.0)
    radius = 6.0 if (compact or stage) else 4.0
    children: list = [
        Rect(
            name=f"{name}_well",
            x=0,
            y=0,
            width=w,
            height=h,
            radius=radius,
            fill=VIZ_BG,
            fill_alpha=bg_alpha,
            stroke=VIZ_BORDER,
            stroke_width=1.0,
        ),
    ]
    top_y = pad
    if audible_label and not compact:
        children.append(
            Text(
                name=f"{name}_audible",
                x=pad + 2.0,
                y=top_y,
                text=audible_label,
                font_size=10.0 if stage else 11.0,
                color="#d5e4ee",
                font_family="Consolas",
                width=w - 2 * pad - 4.0,
            )
        )
        top_y += 14.0
    meter_h = 4.0 if compact else 6.0
    bars_area_h = max(12.0, h - top_y - pad - meter_h - (4.0 if compact else 6.0))
    n = len(levels)
    bar_gap = 2.0 if compact else 3.0
    bar_w = max(2.0, (w - 2 * pad - (n - 1) * bar_gap) / n)
    bar_grad = LinearGradient(180, [GradientStop(0.0, VIZ_BAR_TOP), GradientStop(1.0, VIZ_BAR_BOTTOM)])
    dual_cool = LinearGradient(180, [GradientStop(0.0, "#8ed7ff"), GradientStop(0.55, "#3cb0f0"), GradientStop(1.0, "#1463a8")])
    dual_mid = LinearGradient(180, [GradientStop(0.0, "#b8a9ff"), GradientStop(0.55, "#7866e0"), GradientStop(1.0, "#2d5ca8")])
    dual_warm = LinearGradient(180, [GradientStop(0.0, "#f5d79b"), GradientStop(0.55, "#e087c8"), GradientStop(1.0, "#5e50b8")])
    for i, lvl in enumerate(levels):
        frac = max(0.06, min(1.0, lvl / 100.0))
        bh = bars_area_h * frac
        bx = pad + i * (bar_w + bar_gap)
        by = top_y + (bars_area_h - bh)
        if dual_hue:
            pos = i / max(1, n - 1)
            fill_use = dual_cool if pos < 0.42 else (dual_mid if pos < 0.72 else dual_warm)
        else:
            fill_use = bar_grad
        children.append(Rect(name=f"{name}_b{i}", x=bx, y=by, width=bar_w, height=bh, radius=1.0, fill=fill_use))
    my = h - pad - meter_h
    half_w = (w - 2 * pad - gap) / 2.0
    children.extend(
        [
            Rect(name=f"{name}_ml_bg", x=pad, y=my, width=half_w, height=meter_h, radius=2.0, fill=VIZ_METER_GROOVE),
            Rect(name=f"{name}_ml_fg", x=pad, y=my, width=half_w * max(0.0, min(1.0, rms_l)), height=meter_h, radius=2.0, fill=VIZ_RMS_L),
            Rect(name=f"{name}_mr_bg", x=pad + half_w + gap, y=my, width=half_w, height=meter_h, radius=2.0, fill=VIZ_METER_GROOVE),
            Rect(name=f"{name}_mr_fg", x=pad + half_w + gap, y=my, width=half_w * max(0.0, min(1.0, rms_r)), height=meter_h, radius=2.0, fill=VIZ_RMS_R),
        ]
    )
    return Group(name=name, x=x, y=y, children=children)


def _outside_scrim_hit_ring(
    prefix: str,
    aw: float,
    ah: float,
    dx: float,
    dy: float,
    dw: float,
    dh: float,
    link_to: str,
) -> list[Rect]:
    """Four non-overlapping transparent hit rects framing a centered modal card.

    Clicks strictly inside (dx, dy, dw, dh) hit the dialog; clicks anywhere in the
    dimmed scrim outside dismiss the modal cleanly via `link_to`.
    """
    return [
        Rect(name=f"{prefix}_top", x=0.0, y=0.0, width=aw, height=dy, fill="#000000", fill_alpha=0.0, link_to=link_to),
        Rect(name=f"{prefix}_bottom", x=0.0, y=dy + dh, width=aw, height=ah - (dy + dh), fill="#000000", fill_alpha=0.0, link_to=link_to),
        Rect(name=f"{prefix}_left", x=0.0, y=dy, width=dx, height=dh, fill="#000000", fill_alpha=0.0, link_to=link_to),
        Rect(name=f"{prefix}_right", x=dx + dw, y=dy, width=aw - (dx + dw), height=dh, fill="#000000", fill_alpha=0.0, link_to=link_to),
    ]


def _dimmed_shell_backdrop(w: float = 1200.0, h: float = 800.0, active_tab_idx: int = 0) -> Group:
    """Real Slint 1200x800 shell behind modal dialogs with heavy #000000cc scrim."""
    sidebar_w = 188.0
    row1_h = 46.0
    row2_h = 44.0
    body_y = row1_h + row2_h  # 90.0
    status_h = 22.0
    dock_h = 118.0
    body_h = h - body_y - dock_h - status_h  # 570.0
    subtitle_w = min(344.0, w - 348.0)

    tabs = ["Player", "Queue", "CD ripper", "Single track", "Batch converter", "Metadata"]
    tab_nodes: list = []
    tx = 8.0
    for i, t in enumerate(tabs):
        tw = 104.0 if len(t) > 10 else (84.0 if len(t) > 7 else 66.0)
        if i == active_tab_idx:
            tab_nodes.append(Rect(name=f"bg_tab_{i}", x=tx, y=row1_h + 7.0, width=tw, height=30.0, radius=4.0, fill=NAV_SELECTED, stroke=REFRACTION_BORDER, stroke_width=1.0))
        tab_nodes.append(Text(name=f"bg_tab_lbl_{i}", x=tx, y=row1_h + 15.0, text=t, font_size=11.5, color=TEXT_PRIMARY if i == active_tab_idx else TEXT_MUTED, align="center", width=tw))
        tx += tw + 8.0
    # Mini player & Full screen immediately after Metadata (left-aligned!)
    tab_nodes.append(_button("bg_tb_mini", tx + 4.0, row1_h + 7.0, 108.0, 30.0, "Mini player", icon_name="mini_player"))
    tab_nodes.append(_button("bg_tb_full", tx + 120.0, row1_h + 7.0, 108.0, 30.0, "Full screen", icon_name="fullscreen"))

    side_items = ["Music player", "Play queue", "CD ripper", "Single track", "Batch converter", "Metadata"]
    side_nodes: list = []
    sy = body_y + 10.0
    for i, s in enumerate(side_items):
        if i == active_tab_idx:
            side_nodes.append(Rect(name=f"bg_side_{i}", x=8, y=sy, width=sidebar_w - 16, height=34, radius=4, fill=NAV_SELECTED, stroke=NAV_SELECTED_BORDER, stroke_width=1))
        side_nodes.append(Text(name=f"bg_side_lbl_{i}", x=36, y=sy + 9.5, text=s, font_size=12.0, color=TEXT_PRIMARY if i == active_tab_idx else TEXT_MUTED, width=132))
        sy += 38.0

    note_h = 84.0
    note_y = body_y + body_h - note_h - 10.0
    dock_y = h - dock_h - status_h

    return Group(
        name="dimmed_studio_shell",
        children=[
            Rect(name="shell_bg", x=0, y=0, width=w, height=h, fill=WINDOW_BG),
            # Confined artwork wash strictly inside inner workspace (never washing chrome!)
            ImageRect(
                name="shell_ambient_art",
                x=sidebar_w,
                y=body_y,
                width=w - sidebar_w,
                height=body_h,
                image_path=DEMO_COVER_ART_PATH,
                scale_behavior="cover",
                opacity=0.38,
                blur=BLUR_SHELL_ART,
            ),
            Rect(name="shell_ambient_tint", x=sidebar_w, y=body_y, width=w - sidebar_w, height=body_h, fill=CONTENT_BG, fill_alpha=0.58),
            # Row 1 Header Bar (46px, left-aligned Settings immediately after tagline)
            Rect(name="shell_header", x=0, y=0, width=w, height=row1_h, fill=HEADER_BG, stroke=TOOLBAR_BORDER, stroke_width=1),
            ImageRect(name="bg_hdr_logo", x=12, y=13, width=20, height=20, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text(name="shell_brand", x=40, y=15.0, text="7ZLAF Studio", font_size=16.0, color=TEXT_TITLE, font_weight="Bold", width=108),
            Text(name="shell_version", x=152, y=17.2, text=APP_VERSION, font_size=12.0, color=TEXT_MUTED, width=68),
            Text(name="shell_hdr_sub", x=222, y=17.8, text="Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF ripping", font_size=11.0, color=TEXT_MUTED, width=subtitle_w),
            _button("bg_hdr_settings", 222.0 + subtitle_w + 10.0, 8.0, 102.0, 30.0, "Settings", icon_name="settings"),
            # Row 2 Toolbar Tab Strip (44px)
            Rect(name="shell_toolbar", x=0, y=row1_h, width=w, height=row2_h, fill=TOOLBAR_BG, stroke=TOOLBAR_BORDER, stroke_width=1),
            *tab_nodes,
            # Left sidebar (6 real SidebarNav items + bottom note card only)
            Rect(name="shell_sidebar", x=0, y=body_y, width=sidebar_w, height=body_h, fill=SIDEBAR_BG, stroke=PANEL_BORDER, stroke_width=1),
            *side_nodes,
            Rect(name="shell_side_note", x=10, y=note_y, width=sidebar_w - 20, height=note_h, radius=4, fill=PANEL_BG, stroke=STEEL_BORDER, stroke_width=0.9),
            Text(name="shell_side_note_t1", x=18, y=note_y + 10, text="Native C11/C++23 build", font_size=10.0, color=TEXT_MUTED, width=152),
            Text(name="shell_side_note_t2", x=18, y=note_y + 25, text="Playback, direct CD, CTDB", font_size=10.0, color=TEXT_MUTED, width=152),
            Text(name="shell_side_note_t3", x=18, y=note_y + 40, text="verify/repair, conversion,", font_size=10.0, color=TEXT_MUTED, width=152),
            Text(name="shell_side_note_t4", x=18, y=note_y + 55, text="metadata & diagnostics.", font_size=10.0, color=TEXT_MUTED, width=152),
            # Dimmed inner workspace cards
            Rect(name="shell_card_top", x=sidebar_w + 16, y=body_y + 16, width=w - sidebar_w - 32, height=168, radius=4, fill=PANEL_BG, stroke=PANEL_BORDER, stroke_width=1),
            ImageRect(name="shell_cover", x=sidebar_w + 30, y=body_y + 30, width=140, height=140, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0, stroke="#9fdcff", stroke_width=1.0),
            Text(name="shell_track", x=sidebar_w + 188, y=body_y + 42, text=DEMO_TITLE, font_size=18, color=TEXT_TITLE, font_weight="Semibold", width=520),
            Text(name="shell_artist", x=sidebar_w + 188, y=body_y + 72, text=f"{DEMO_ARTIST} · {DEMO_ALBUM}", font_size=12, color=TEXT_MUTED, width=520),
            Rect(name="shell_card_viz", x=sidebar_w + 16, y=body_y + 200, width=w - sidebar_w - 32, height=130, radius=4, fill=PANEL_BG, stroke=PANEL_BORDER, stroke_width=1),
            _spectrum_visualizer("shell_viz", sidebar_w + 28, body_y + 214, w - sidebar_w - 56, 102, audible_label="Audible: 0:10 / 0:27"),
            # Bottom transport dock (118px) + status bar (22px)
            Rect(name="shell_dock", x=0, y=dock_y, width=w, height=dock_h, fill=TOOLBAR_BG, stroke=PANEL_BORDER, stroke_width=1),
            Rect(name="shell_seek_bg", x=16, y=dock_y + 18, width=w - 32, height=5, radius=2.5, fill=INPUT_BG),
            Rect(name="shell_seek_fg", x=16, y=dock_y + 18, width=(w - 32) * 0.37, height=5, radius=2.5, fill=ACCENT_BRIGHT),
            _transport_orb("shell_play_orb", w / 2.0, dock_y + 76, 21, "pause", accent=True),
            Rect(name="shell_status_bar", x=0, y=h - status_h, width=w, height=status_h, fill=NOTICE_BG, stroke=PANEL_BORDER, stroke_width=1),
            # Heavy #000000cc Theme.overlay-scrim (prevents underlying UI bleed-through)
            Rect(name="overlay_scrim", x=0, y=0, width=w, height=h, fill="#000000", fill_alpha=0.82),
        ],
    )


# ---------------------------------------------------------------------------
# Settings dialog frame (shared by 8 standard tabs + 11b Developer)
# ---------------------------------------------------------------------------

def _build_settings_artboard(
    slug: str,
    name: str,
    active_index: int,
    body_children: list,
    developer_unlocked: bool = False,
) -> Artboard:
    aw, ah = 1200.0, 800.0
    dw, dh = 720.0, 620.0
    dx = (aw - dw) / 2.0  # 240.0
    dy = (ah - dh) / 2.0  # 90.0

    nav_items = SETTINGS_NAV_DEVELOPER if developer_unlocked else SETTINGS_NAV_STANDARD
    nav_x, nav_y, nav_w, nav_h = 12.0, 60.0, 168.0, 470.0
    body_x, body_y, body_w, body_h = nav_x + nav_w + 10.0, 60.0, dw - (nav_x + nav_w + 10.0) - 12.0, 470.0

    nav_nodes: list = [
        Rect(
            name="settings_nav_bg",
            x=nav_x,
            y=nav_y,
            width=nav_w,
            height=nav_h,
            radius=4.0,
            fill=SIDEBAR_BG,
            stroke=PANEL_BORDER,
            stroke_width=1.0,
        )
    ]
    for i, (label, target_slug) in enumerate(nav_items):
        selected = i == active_index
        iy = nav_y + 8.0 + i * 32.0
        item_children: list = []
        if selected:
            item_children.append(
                Rect(
                    name=f"nav_sel_{i}",
                    x=0,
                    y=0,
                    width=nav_w - 12.0,
                    height=28.0,
                    radius=4.0,
                    fill=NAV_SELECTED,
                    stroke=NAV_SELECTED_BORDER,
                    stroke_width=1.0,
                )
            )
        else:
            item_children.append(
                Rect(
                    name=f"nav_hit_{i}",
                    x=0,
                    y=0,
                    width=nav_w - 12.0,
                    height=28.0,
                    radius=4.0,
                    fill="#ffffff",
                    fill_alpha=0.0,
                )
            )
        item_children.append(
            Text(
                name=f"nav_lbl_{i}",
                x=10.0,
                y=6.5,
                text=label,
                font_size=12.0,
                color=TEXT_TITLE if selected else TEXT_PRIMARY,
                font_weight="Semibold" if selected else "Regular",
                width=nav_w - 30.0,
            )
        )
        nav_nodes.append(
            Group(
                name=f"settings_nav_{target_slug}",
                x=nav_x + 6.0,
                y=iy,
                children=item_children,
                link_to=None if selected else target_slug,
            )
        )

    ver_link = None if developer_unlocked else SETTINGS_DEV_SLUG
    card_children: list = [
        # 100% opaque #1d303e dialog card (no native blur, zero bleed-through)
        Rect(
            name="settings_card",
            x=0,
            y=0,
            width=dw,
            height=dh,
            radius=6.0,
            fill=DIALOG_BG,
            fill_alpha=1.0,
            stroke=PANEL_BORDER,
            stroke_width=1.0,
            shadow=DIALOG_SHADOW,
        ),
        Text(
            name="settings_title",
            x=14.0,
            y=12.0,
            text="7ZLAF Studio — Settings",
            font_size=16.0,
            color=TEXT_TITLE,
            font_weight="Bold",
            width=dw - 28.0,
        ),
        Text(
            name="settings_path",
            x=14.0,
            y=35.0,
            text="Settings path: config/settings.json",
            font_size=11.0,
            color=TEXT_MUTED,
            width=dw - 28.0,
        ),
        *nav_nodes,
        Rect(
            name="settings_body_well",
            x=body_x,
            y=body_y,
            width=body_w,
            height=body_h,
            radius=4.0,
            fill=DIALOG_BG,
            stroke=STEEL_BORDER,
            stroke_width=1.0,
        ),
        Rect(name="settings_scroll_track", x=body_x + body_w - 9.0, y=body_y + 4.0, width=5.0, height=body_h - 8.0, radius=2.5, fill=SCROLL_TRACK),
        Rect(name="settings_scroll_thumb", x=body_x + body_w - 9.0, y=body_y + 8.0, width=5.0, height=130.0, radius=2.5, fill=SCROLL_THUMB),
        Group(name="settings_tab_body", x=body_x + 12.0, y=body_y + 10.0, children=body_children),
        # Footer runtime status line + quad-tap Version trigger (studio_shell.slint:4505)
        Line(name="settings_footer_sep", x1=12.0, y1=540.0, x2=dw - 12.0, y2=540.0, stroke=STEEL_BORDER, stroke_width=1.0),
        Text(
            name="settings_status_line",
            x=12.0,
            y=549.0,
            text=RUNTIME_STATUS_LINE,
            font_size=11.0,
            color=ACCENT,
            width=dw - 156.0,
        ),
        Group(
            name="settings_version_tap",
            x=dw - 140.0,
            y=546.0,
            link_to=ver_link,
            children=[
                Rect(name="settings_ver_hit", x=0, y=0, width=128.0, height=20.0, radius=3.0, fill="#ffffff", fill_alpha=0.0),
                Text(name="settings_ver_lbl", x=0, y=3.0, text=f"Version: {APP_VERSION}", font_size=11.0, color=TEXT_MUTED, align="right", width=124.0),
            ],
        ),
        # Exact 4 Slint footer buttons (30px grey Aero)
        _button("btn_settings_about", 12.0, 576.0, 152.0, 30.0, "About 7ZLAF Studio", link_to=ABOUT_SLUG),
        _button("btn_settings_changelog", 172.0, 576.0, 134.0, 30.0, "Full change log", link_to=CHANGELOG_SLUG),
        _button("btn_settings_reset", 314.0, 576.0, 152.0, 30.0, "Reset all settings...", link_to=FIRST_RUN_SLUG),
        _button("btn_settings_close", dw - 102.0, 576.0, 90.0, 30.0, "Close", link_to=PLAYER_HOME_SLUG),
    ]

    return Artboard(
        slug=slug,
        name=name,
        width=aw,
        height=ah,
        fill=WINDOW_BG,
        category=CAT_SETTINGS,
        escape_to=PLAYER_HOME_SLUG,
        children=[
            _dimmed_shell_backdrop(aw, ah),
            *_outside_scrim_hit_ring(f"{slug}_scrim", aw, ah, dx, dy, dw, dh, PLAYER_HOME_SLUG),
            Group(name="settings_dialog_card", x=dx, y=dy, children=card_children),
        ],
    )


# ---------------------------------------------------------------------------
# Category 03 — 8 Standard Desktop Settings tabs + 11b Developer
# ---------------------------------------------------------------------------

def _settings_appearance() -> Artboard:
    cw = 480.0
    body: list = []
    y = 0.0

    body.append(Text(name="app_theme_hdr", x=0, y=y, text="Colour theme", font_size=12.0, color=TEXT_PRIMARY, font_weight="Semibold", width=cw))
    y += 17.0
    body.append(_combo_box("app_theme_cb", 0, y, cw, 26.0, "Dark", link_to=PLAYER_LIGHT_SLUG))
    y += 32.0

    body.append(Text(name="app_scale_lbl", x=0, y=y, text="UI scale", font_size=12.0, color=TEXT_PRIMARY, width=60.0))
    body.append(_info_badge("app_scale_info", x=54.0, y=y + 1.0))
    y += 17.0
    body.append(_combo_box("app_scale_cb", 0, y, cw, 26.0, "Auto", link_to=MENUS_2_SLUG))
    y += 32.0

    r_aero, h = _checkbox_row("app_aero", 0, y, cw, "Aero glass frame and chrome (Vista/7 DWM blur-behind)", checked=True, has_info=False)
    body.append(r_aero); y += h - 1.5
    s_gint, h = _slider_row("app_glass_int", 0, y, cw, "Glass colour intensity: 62%", 0.56)
    body.append(s_gint); y += h - 2.0

    r_mica, h = _checkbox_row("app_mica", 0, y, cw, "Windows Mica window frame", checked=False, has_info=False)
    body.append(r_mica); y += h - 1.5
    r_alpha, h = _checkbox_row("app_alpha", 0, y, cw, "Transparent window (Aero alpha)", checked=False, has_info=True)
    body.append(r_alpha); y += h - 1.5
    s_op, h = _slider_row("app_win_op", 0, y, cw, "Window opacity: 94%", 0.90)
    body.append(s_op); y += h - 2.0

    r_sh, h = _checkbox_row("app_shafts", 0, y, cw, "Windows 7-inspired light shafts", checked=True, has_info=False)
    body.append(r_sh); y += h - 1.5
    s_sh, h = _slider_row("app_shaft_str", 0, y, cw, "Light shaft intensity: 55%", 0.55)
    body.append(s_sh); y += h - 2.0

    r_blur, h = _checkbox_row("app_blur_art", 0, y, cw, "Blurred album art background", checked=True, has_info=True, link_to=BLUR_MATRIX_SLUG)
    body.append(r_blur); y += h - 1.5
    s_blur, h = _slider_row("app_blur_px", 0, y, cw, "Simulated background blur: 8 px", 8.0 / 24.0, link_to=BLUR_MATRIX_SLUG)
    body.append(s_blur); y += h - 2.0
    s_edge, h = _slider_row("app_edge_ref", 0, y, cw, "Simulated edge refraction: 60%", 0.60)
    body.append(s_edge); y += h - 2.0

    for key, label, checked in [
        ("app_viz_art", "Use album art colours for visualiser", True),
        ("app_viz_overlay", "Show visualiser in full-screen and mini player", True),
        ("app_mini_hide", "Auto-hide play controls on mini player", False),
        ("app_xdg_linux", "Install user desktop launcher and MIME associations [Linux XDG]", False),
    ]:
        row, h = _checkbox_row(key, 0, y, cw, label, checked=checked, has_info=False)
        body.append(row); y += h - 1.5

    return _build_settings_artboard(
        "08-settings-appearance",
        "Settings — Appearance",
        active_index=0,
        body_children=body,
    )


def _settings_playback() -> Artboard:
    cw = 480.0
    body: list = []
    y = 0.0

    body.append(Text(name="pb_dev_lbl", x=0, y=y, text="Audio output device", font_size=12.0, color=TEXT_PRIMARY, font_weight="Semibold", width=150))
    body.append(_info_badge("pb_dev_info", x=122, y=y + 1))
    y += 19.0
    body.append(_combo_box("pb_dev_cb", 0, y, cw, 28.0, "Shared — System Default", link_to=MENUS_2_SLUG))
    y += 36.0
    body.append(_button("pb_btn_refresh", 0, y, 166.0, 28.0, "Refresh audio devices", icon_name="refresh"))
    body.append(_button("pb_btn_verify", 174.0, y, 190.0, 28.0, "Verify bit-perfect capability"))
    y += 36.0
    body.append(Text(name="pb_status", x=0, y=y, text="Output: Shared — System Default (OS mixer active; not bit-perfect)", font_size=11.0, color=ACCENT, width=cw))
    y += 22.0
    body.append(Line(name="pb_sep1", x1=0, y1=y, x2=cw, y2=y, stroke=STEEL_BORDER, stroke_width=1.0))
    y += 10.0

    body.append(Text(name="pb_rg_hdr", x=0, y=y, text="ReplayGain 2.0 loudness normalization (ITU-R BS.1770-4 / -18 LUFS)", font_size=11.5, color=TEXT_PRIMARY, font_weight="Semibold", width=cw))
    y += 20.0
    body.append(_combo_box("pb_rg_cb", 0, y, cw, 28.0, "Off", link_to=MENUS_2_SLUG))
    y += 34.0
    tp_row, h = _checkbox_row("pb_tp_lim", 0, y, cw, "4x True-Peak Limiter (-0.3 dBFS)", checked=True, has_info=False)
    body.append(tp_row); y += h + 6.0
    body.append(Line(name="pb_sep2", x1=0, y1=y, x2=cw, y2=y, stroke=STEEL_BORDER, stroke_width=1.0))
    y += 10.0

    toggles = [
        ("pb_excl", "Bit-perfect output (WASAPI exclusive)", False),
        ("pb_folder", "Folder queue", True),
        ("pb_eq", "10-band equalizer", True),
        ("pb_cd_auto", "Automatically load inserted CDs into player queue (never auto-play)", True),
        ("pb_cd_dsp", "Direct CD DSP bypass (bypass volume & EQ)", True),
    ]
    for key, label, checked in toggles:
        row, h = _checkbox_row(key, 0, y, cw, label, checked=checked, has_info=True)
        body.append(row); y += h + 4.0

    return _build_settings_artboard(
        "09-settings-playback",
        "Settings — Playback",
        active_index=1,
        body_children=body,
    )


def _settings_cd_ripper() -> Artboard:
    cw = 480.0
    body: list = []
    y = 0.0

    toggles = [
        ("cd_c2", "C2 error pointers (Windows SPTD / Linux SG_IO)", False),
        ("cd_ctdb", "CTDB whole-disc verify and Reed-Solomon repair (online)", False),
        ("cd_art", "Embed album art in ripped tracks", True),
        ("cd_sidecar", "Save external .7ZART cover art file next to ripped tracks", False),
        ("cd_log", "Save rip_log.txt", True),
        ("cd_eject", "Auto-eject after successful rip", False),
        ("cd_autoload", "Load ripped tracks in player", True),
    ]
    for key, label, checked in toggles:
        row, h = _checkbox_row(key, 0, y, cw, label, checked=checked, has_info=True)
        body.append(row); y += h + 8.0

    return _build_settings_artboard(
        "10-settings-cd-ripper",
        "Settings — CD ripper",
        active_index=2,
        body_children=body,
    )


def _settings_conversion() -> Artboard:
    """Standard 8-tab Settings > Conversion pane ONLY (no Developer panel merged)."""
    cw = 480.0
    body: list = []
    y = 0.0

    r1, h = _checkbox_row("conv_embed", 0, y, cw, "Embed album art in .7ZLAF container (single track)", checked=True, has_info=True)
    body.append(r1); y += h + 4.0
    r2, h = _checkbox_row("conv_sidecar", 0, y, cw, "Save external .7ZART cover art file next to encoded tracks", checked=False, has_info=True)
    body.append(r2); y += h + 10.0

    lbl_nodes, lh = _wrapped_text(
        "conv_enc_lbl",
        x=0,
        y=y,
        text="Encoder backend (single-track, batch conversion and .7ZLAF CD ripping):",
        width=cw - 24,
        font_size=12.0,
        color=TEXT_PRIMARY,
        font_weight="Semibold",
        line_height=16.0,
    )
    body.extend(lbl_nodes)
    body.append(_info_badge("conv_enc_info", x=cw - 16, y=y + 2))
    y += lh + 8.0
    body.append(_combo_box("conv_enc_cb", 0, y, cw, 28.0, "V6 - Standard (8 Threads mode)", link_to=MENUS_1_SLUG))

    return _build_settings_artboard(
        "11-settings-conversion",
        "Settings — Conversion",
        active_index=3,
        body_children=body,
    )


def _settings_developer() -> Artboard:
    """Unlocked 9-tab Settings > Developer pane (studio_shell.slint:4405-4490)."""
    cw = 480.0
    body: list = []
    y = 0.0

    body.append(Text(name="dev_title", x=0, y=y, text="Developer options", font_size=14.0, color=TEXT_TITLE, font_weight="Bold", width=cw))
    y += 22.0
    sub_nodes, sh = _wrapped_text(
        "dev_sub",
        x=0,
        y=y,
        text="Experimental container and decoder controls. V7 decoding is always active even when V7 encoders are disabled.",
        width=cw,
        font_size=11.0,
        color=TEXT_MUTED,
        line_height=15.0,
    )
    body.extend(sub_nodes)
    y += sh + 12.0

    r_v7, h = _checkbox_row("dev_v7_cb", 0, y, cw, "Enable V7 chunked encoders (experimental)", checked=False, has_info=True)
    body.append(r_v7); y += h + 12.0

    body.append(Text(name="dev_chunk_lbl", x=0, y=y, text="V7 chunk duration", font_size=12.0, color=TEXT_PRIMARY, font_weight="Semibold", width=cw))
    y += 20.0
    body.append(_combo_box("dev_chunk_cb", 0, y, cw, 28.0, "Auto (4 s)", disabled=True, link_to=MENUS_1_SLUG))
    y += 40.0

    body.append(Text(name="dev_workers_lbl", x=0, y=y, text="V7 decode workers", font_size=12.0, color=TEXT_PRIMARY, font_weight="Semibold", width=cw))
    y += 20.0
    body.append(_combo_box("dev_workers_cb", 0, y, cw, 28.0, "Auto (physical cores)", link_to=MENUS_1_SLUG))
    y += 44.0

    body.append(Line(name="dev_sep", x1=0, y1=y, x2=cw, y2=y, stroke=STEEL_BORDER, stroke_width=1.0))
    y += 14.0
    body.append(_button("dev_disable_btn", 0, y, 198.0, 30.0, "Disable Developer options", link_to="11-settings-conversion"))

    return _build_settings_artboard(
        SETTINGS_DEV_SLUG,
        "Settings — Developer (9-Tab Unlocked)",
        active_index=8,
        body_children=body,
        developer_unlocked=True,
    )


def _settings_batch() -> Artboard:
    cw = 480.0
    body: list = []
    y = 0.0

    toggles = [
        ("bat_embed", "Embed album art", True),
        ("bat_sidecar", "Save external .7ZART cover art file next to encoded tracks", False),
        ("bat_online", "Auto-lookup missing tags/art", False),
        ("bat_autoload", "Load converted tracks in player", True),
        ("bat_override", "Force-override artist/album/year tags", False),
    ]
    for key, label, checked in toggles:
        row, h = _checkbox_row(key, 0, y, cw, label, checked=checked, has_info=True)
        body.append(row); y += h + 8.0

    return _build_settings_artboard(
        "12-settings-batch",
        "Settings — Batch",
        active_index=4,
        body_children=body,
    )


def _settings_metadata() -> Artboard:
    cw = 480.0
    body: list = []
    y = 0.0

    r1, h = _checkbox_row("meta_tags", 0, y, cw, "Apply metadata tags", checked=True, has_info=True)
    body.append(r1); y += h + 6.0
    r2, h = _checkbox_row("meta_art", 0, y, cw, "Apply album art", checked=True, has_info=True)
    body.append(r2); y += h + 16.0

    body.append(Text(name="meta_discogs_lbl", x=0, y=y, text="Discogs token", font_size=12.0, color=TEXT_PRIMARY, font_weight="Semibold", width=100))
    body.append(_info_badge("meta_discogs_info", x=90, y=y + 1))
    y += 22.0
    body.append(_line_edit("meta_discogs_edit", 0, y, cw, 30.0, "", placeholder="Personal access token from discogs.com/settings/developers"))
    y += 38.0
    disc_nodes, _ = _wrapped_text(
        "meta_disc_txt",
        x=0,
        y=y,
        text=(
            "This application uses Discogs' API but is not affiliated with, sponsored or endorsed by "
            "Discogs. 'Discogs' is a trademark of Zink Media, LLC."
        ),
        width=cw,
        font_size=11.0,
        color=TEXT_MUTED,
        line_height=15.0,
    )
    body.extend(disc_nodes)

    return _build_settings_artboard(
        "13-settings-metadata",
        "Settings — Metadata",
        active_index=5,
        body_children=body,
    )


def _settings_diagnostics() -> Artboard:
    cw = 480.0
    body: list = []
    y = 0.0

    toggles = [
        ("diag_pl", "Player terminal: all tabs", False),
        ("diag_cd", "CD ripper terminal: all tabs", False),
        ("diag_bat", "Batch terminal: all tabs", False),
        ("diag_enc", "Encoder terminal: all tabs", False),
        ("diag_chg", "Change-log terminal: all tabs", True),
        ("diag_verb", "Verbose logging", False),
        ("diag_exp", "Auto-export logs", False),
    ]
    for key, label, checked in toggles:
        row, h = _checkbox_row(key, 0, y, cw, label, checked=checked, has_info=True)
        body.append(row); y += h + 2.0

    y += 6.0
    body.append(_button("diag_clear_btn", 0, y, 152.0, 28.0, "Clear diagnostics log"))
    body.append(_button("diag_export_btn", 160.0, y, 108.0, 28.0, "Export now"))
    y += 38.0

    body.append(Rect(name="diag_log_well", x=0, y=y, width=cw, height=214.0, radius=4.0, fill=INPUT_BG, stroke=STEEL_BORDER, stroke_width=1.0))
    body.append(Text(name="diag_empty", x=10, y=y + 10, text="No diagnostics recorded yet.", font_size=11.0, color=INPUT_FG, font_family="Consolas", width=cw - 20))

    return _build_settings_artboard(
        "14-settings-diagnostics",
        "Settings — Diagnostics",
        active_index=6,
        body_children=body,
    )


def _settings_system_info() -> Artboard:
    """Exact studio_shell.slint:4380-4404 System info tab."""
    cw = 480.0
    body: list = []
    y = 0.0

    body.append(Text(name="sys_hdr", x=0, y=y, text="Local hardware & audio inventory", font_size=12.0, color=TEXT_PRIMARY, font_weight="Semibold", width=cw - 24))
    body.append(_info_badge("sys_hwinfo_badge", x=cw - 16, y=y + 1))
    y += 26.0

    half = (cw - 8.0) / 2.0
    body.append(_button("sys_btn_refresh", 0, y, half, 30.0, "Detect / refresh system info"))
    body.append(_button("sys_btn_copy", half + 8.0, y, half, 30.0, "Copy report"))
    y += 40.0

    body.append(Text(name="sys_status", x=0, y=y, text="Not queried.", font_size=11.5, color=TEXT_MUTED, width=cw))
    y += 22.0

    body.append(Rect(name="sys_report_well", x=0, y=y, width=cw, height=280.0, radius=4.0, fill=LIST_BG, stroke=LIST_BORDER, stroke_width=1.0))
    body.append(
        Text(
            name="sys_empty",
            x=10,
            y=y + 10,
            text="Not queried. Select Detect to run a local hardware inventory.",
            font_size=11.5,
            color=TEXT_PRIMARY,
            width=cw - 20,
        )
    )

    return _build_settings_artboard(
        "15-settings-system-info",
        "Settings — System info",
        active_index=7,
        body_children=body,
    )


# ---------------------------------------------------------------------------
# Category 04 — Mini Player (3), Full Screen Player, Album Wizards, About/Changelog/Licences/Welcome
# ---------------------------------------------------------------------------

def _switch_back_button(name: str, x: float, y: float, link_to: str) -> Group:
    return Group(
        name=name,
        x=x,
        y=y,
        link_to=link_to,
        children=[
            Rect(name=f"{name}_bg", x=0, y=0, width=28, height=28, radius=4, fill="#000000", fill_alpha=0.42, stroke="#ffffff", stroke_width=1.0, stroke_alpha=0.45),
            Rect(name=f"{name}_r1", x=10, y=6, width=11, height=8, stroke="#ffffff", stroke_width=1.4),
            Rect(name=f"{name}_r2", x=6, y=11, width=11, height=8, fill="#000000", fill_alpha=0.55, stroke="#ffffff", stroke_width=1.4),
        ],
    )


def _mini_player_transport(slug: str, s: float, playing: bool, seek_ratio: float, vol_ratio: float) -> list:
    """WMPL-style bottom gradient transport overlay (mini_player.slint:274-381, zero blur)."""
    seek_w = s - 20.0
    vol_w = 88.0
    return [
        Rect(
            name=f"{slug}_bot_vig",
            x=0,
            y=s - 108.0,
            width=s,
            height=108.0,
            fill=LinearGradient(
                180,
                [
                    GradientStop(0.0, "#000000", 0.0),
                    GradientStop(0.36, "#000000", 0.67),
                    GradientStop(1.0, "#000000", 0.88),
                ],
            ),
        ),
        Rect(name=f"{slug}_seek_bg", x=10, y=s - 76, width=seek_w, height=3.5, radius=2, fill="#ffffff", fill_alpha=0.22),
        Rect(name=f"{slug}_seek_fg", x=10, y=s - 76, width=max(2.0, seek_w * seek_ratio), height=3.5, radius=2, fill=ACCENT_BRIGHT),
        Circle(name=f"{slug}_seek_th", cx=10 + seek_w * seek_ratio, cy=s - 74.2, r=4.5, fill="#f7fbff"),
        _transport_orb(f"{slug}_stop", 38, s - 34, 12, accent=True, square=True),
        _transport_orb(f"{slug}_prev", 72, s - 34, 14, "prev"),
        _transport_orb(f"{slug}_play", 118, s - 34, 22, "pause" if playing else "play", accent=True),
        _transport_orb(f"{slug}_next", 164, s - 34, 14, "next"),
        _transport_orb(f"{slug}_mute", 196, s - 34, 12, "volume"),
        Rect(name=f"{slug}_vol_bg", x=216, y=s - 36, width=vol_w, height=3.5, radius=2, fill="#ffffff", fill_alpha=0.22),
        Rect(name=f"{slug}_vol_fg", x=216, y=s - 36, width=vol_w * vol_ratio, height=3.5, radius=2, fill=ACCENT_BRIGHT),
        Circle(name=f"{slug}_vol_th", cx=216 + vol_w * vol_ratio, cy=s - 34.2, r=4.5, fill="#f7fbff"),
    ]


def _mini_player(slug: str, name: str, controls_visible: bool) -> Artboard:
    s = 320.0
    next_slug = "16b-mini-player-autohide" if controls_visible else "16c-mini-player-wrapped-menu"
    children: list = [
        ImageRect(
            name=f"{slug}_art",
            x=0,
            y=0,
            width=s,
            height=s,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            link_to=next_slug,
        ),
        Rect(
            name=f"{slug}_top_vig",
            x=0,
            y=0,
            width=s,
            height=104.0,
            fill=LinearGradient(
                180,
                [
                    GradientStop(0.0, "#000000", 0.90),
                    GradientStop(0.32, "#000000", 0.72),
                    GradientStop(0.68, "#000000", 0.34),
                    GradientStop(1.0, "#000000", 0.0),
                ],
            ),
        ),
        Text(name=f"{slug}_title", x=12, y=10, text=DEMO_TITLE, font_size=15.0, color="#ffffff", font_weight="Semibold", width=s - 56),
        Text(name=f"{slug}_artist", x=12, y=31, text=f"{DEMO_ARTIST} · {DEMO_ALBUM}", font_size=12.0, color="#f2f7fb", width=s - 56),
        _switch_back_button(f"{slug}_back_btn", s - 38.0, 8.0, PLAYER_HOME_SLUG),
    ]

    if controls_visible:
        viz_y = s - 108.0 - 44.0 - 4.0
        children.append(
            _spectrum_visualizer(f"{slug}_viz", 8.0, viz_y, s - 16.0, 44.0, compact=True, rms_l=0.74, rms_r=0.68, dual_hue=True)
        )
        children.extend(_mini_player_transport(slug, s, playing=True, seek_ratio=0.37, vol_ratio=0.70))
    else:
        viz_y = s - 44.0 - 8.0
        children.append(
            _spectrum_visualizer(
                f"{slug}_viz",
                8.0,
                viz_y,
                s - 16.0,
                44.0,
                compact=True,
                bands=[28, 46, 70, 92, 84, 62, 74, 88, 60, 42, 56, 38, 30, 22, 14],
                rms_l=0.66,
                rms_r=0.71,
                dual_hue=True,
            )
        )

    return Artboard(slug=slug, name=name, width=s, height=s, fill="#0b1014", category=CAT_MODALS, children=children)


def _mini_player_idle() -> Artboard:
    """1:1 match to docs/screenshots/slint-win11-mini-player.png ('No track loaded')."""
    slug = "16c-mini-player-wrapped-menu"
    s = 320.0
    logo_side = s * 0.42  # 134.4px per mini_player.slint:189
    children: list = [
        Rect(name=f"{slug}_bg", x=0, y=0, width=s, height=s, fill="#0b1014"),
        ImageRect(
            name=f"{slug}_art",
            x=(s - logo_side) / 2.0,
            y=(s - logo_side) / 2.0 - 24.0,
            width=logo_side,
            height=logo_side,
            image_path=APP_LOGO_PATH,
            scale_behavior="contain",
            opacity=0.45,
            link_to="16a-mini-player-active",
        ),
        Rect(
            name=f"{slug}_top_vig",
            x=0,
            y=0,
            width=s,
            height=90.0,
            fill=LinearGradient(
                180,
                [
                    GradientStop(0.0, "#000000", 0.90),
                    GradientStop(0.58, "#000000", 0.40),
                    GradientStop(1.0, "#000000", 0.0),
                ],
            ),
        ),
        Text(name=f"{slug}_title", x=12, y=10, text="No track loaded", font_size=15.0, color="#ffffff", font_weight="Semibold", width=s - 56),
        _switch_back_button(f"{slug}_back_btn", s - 38.0, 8.0, PLAYER_HOME_SLUG),
        *_mini_player_transport(slug, s, playing=False, seek_ratio=0.0, vol_ratio=0.70),
    ]
    return Artboard(
        slug=slug,
        name="Desktop — Mini Player (Idle 'No track loaded' Logo State)",
        width=s,
        height=s,
        fill="#0b1014",
        category=CAT_MODALS,
        children=children,
    )


def _fullscreen_player() -> Artboard:
    """Exact studio_shell.slint:3418-3890 Full Screen Player (1920x1080, zero backdrop blur)."""
    w, h = 1920.0, 1080.0
    stage_art = min(w, h) * 0.36  # 388.8 px
    art_x = (w - stage_art) / 2.0
    art_y = (h - stage_art) / 2.0 - 52.0
    viz_w = 760.0
    viz_h = 84.0
    viz_x = (w - viz_w) / 2.0
    viz_y = h - 96.0 - viz_h - 12.0
    dock_w = 540.0
    dock_h = 56.0
    dock_x = (w - dock_w) / 2.0
    dock_y = h - 68.0

    children: list = [
        # Soft-focus full-bleed ambient artwork backdrop (Object Blur 18px)
        ImageRect(
            name="fs_ambient_bg",
            x=-w * 0.07,
            y=-h * 0.07,
            width=w * 1.14,
            height=h * 1.14,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            blur=BLUR_FS_ART,
        ),
        Rect(name="fs_ambient_scrim", x=0, y=0, width=w, height=h, fill="#061018", fill_alpha=0.40),
        Rect(
            name="fs_radial_vig",
            x=0,
            y=0,
            width=w,
            height=h,
            fill=RadialGradient(
                [
                    GradientStop(0.0, "#000000", 0.0),
                    GradientStop(0.38, "#000000", 0.0),
                    GradientStop(1.0, "#000000", 0.67),
                ]
            ),
        ),
        # Center backing plate + crisp album cover
        Rect(
            name="fs_art_shadow",
            x=art_x - 10.0,
            y=art_y + 12.0,
            width=stage_art + 20.0,
            height=stage_art + 22.0,
            radius=3.0,
            fill="#000000",
            fill_alpha=0.33,
        ),
        ImageRect(
            name="fs_center_art",
            x=art_x,
            y=art_y,
            width=stage_art,
            height=stage_art,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            radius=2.0,
            stroke="#ffffff",
            stroke_width=1.0,
        ),
        # Top-left now-playing thumbnail + title/detail
        ImageRect(
            name="fs_mini_thumb",
            x=28,
            y=28,
            width=64,
            height=64,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            radius=2.0,
            stroke="#ffffff",
            stroke_width=0.8,
        ),
        Text(name="fs_title", x=104, y=38, text=DEMO_TITLE, font_size=18.0, color="#f7fbff", font_weight="Semibold", width=520),
        Text(name="fs_detail", x=104, y=64, text=f"{DEMO_ARTIST} · {DEMO_ALBUM}", font_size=13.0, color="#d5e4ee", width=520),
        # Top-right exit full-screen button
        Group(
            name="fs_exit_btn",
            x=w - 48.0,
            y=16.0,
            link_to=PREVIOUS_ARTBOARD,
            children=[
                Circle(name="fs_exit_bg", cx=16, cy=16, r=16, fill="#000000", fill_alpha=0.42, stroke="#ffffff", stroke_width=1.0),
                make_icon("fullscreen", 8, 8, size=16, color="#f4fbff"),
            ],
        ),
        # Stage visualizer (760px, dual-hue bars, zero blur)
        _spectrum_visualizer(
            "fs_stage_viz",
            viz_x,
            viz_y,
            viz_w,
            viz_h,
            stage=True,
            bands=[42, 64, 82, 94, 78, 70, 86, 74, 58, 52, 68, 54, 40, 28, 18],
            rms_l=0.78,
            rms_r=0.72,
            audible_label=f"Audible: {DEMO_TIME}",
            dual_hue=True,
        ),
        # Bottom scrim & edge-to-edge seek slider
        Rect(
            name="fs_bot_scrim",
            x=0,
            y=h - 96.0,
            width=w,
            height=96.0,
            fill=LinearGradient(180, [GradientStop(0.0, "#000000", 0.0), GradientStop(0.42, "#000000", 0.69), GradientStop(1.0, "#000000", 0.87)]),
        ),
        Rect(name="fs_seek_bg", x=0, y=h - 86.0, width=w, height=3.0, fill="#ffffff", fill_alpha=0.16),
        Rect(name="fs_seek_fg", x=0, y=h - 86.0, width=w * 0.37, height=3.0, fill=ACCENT_BRIGHT),
        Circle(name="fs_seek_thumb", cx=w * 0.37, cy=h - 84.5, r=5.0, fill="#f7fbff"),
        # Floating pill transport dock (#101820cc, zero native blur)
        Rect(
            name="fs_dock_pill",
            x=dock_x,
            y=dock_y,
            width=dock_w,
            height=dock_h,
            radius=24.0,
            fill="#101820",
            fill_alpha=0.80,
            stroke="#ffffff",
            stroke_width=1.0,
            stroke_alpha=0.18,
        ),
        Text(name="fs_dock_time", x=dock_x + 18, y=dock_y + 20, text=DEMO_TIME, font_size=12.0, color="#e8f4fb", width=84),
        _transport_orb("fs_shuffle", dock_x + 122, dock_y + 28, 13, "shuffle", engaged=False),
        _transport_orb("fs_loop", dock_x + 156, dock_y + 28, 13, "loop", engaged=False),
        _transport_orb("fs_stop", dock_x + 190, dock_y + 28, 13, square=True),
        _transport_orb("fs_prev", dock_x + 226, dock_y + 28, 14, "prev"),
        _transport_orb("fs_play", dock_x + 270, dock_y + 28, 22, "pause", accent=True),
        _transport_orb("fs_next", dock_x + 314, dock_y + 28, 14, "next"),
        _transport_orb("fs_vol_orb", dock_x + 350, dock_y + 28, 13, "volume"),
        Rect(name="fs_vol_bg", x=dock_x + 374, y=dock_y + 26.5, width=108, height=3.0, radius=1.5, fill="#ffffff", fill_alpha=0.20),
        Rect(name="fs_vol_fg", x=dock_x + 374, y=dock_y + 26.5, width=108 * 0.70, height=3.0, radius=1.5, fill=ACCENT_BRIGHT),
        Circle(name="fs_vol_th", cx=dock_x + 374 + 108 * 0.70, cy=dock_y + 28, r=5.0, fill="#f7fbff"),
    ]
    return Artboard(
        slug="17-fullscreen-player",
        name="Desktop — Full Screen Player",
        width=w,
        height=h,
        fill="#071019",
        category=CAT_MODALS,
        escape_to=PREVIOUS_ARTBOARD,
        children=children,
    )


def _album_tools_wizard(
    slug: str,
    name: str,
    is_unpack: bool,
    pair_pack_slug: str,
    pair_unpack_slug: str,
    opener_slug: str,
    active_tab_idx: int,
) -> Artboard:
    """Exact album_dialogs.slint:193-645 Pack / Unpack Wizard (1200x800, 780x640 opaque card)."""
    aw, ah = 1200.0, 800.0
    dw, dh = 780.0, 640.0
    dx, dy = (aw - dw) / 2.0, (ah - dh) / 2.0
    cw = dw - 28.0
    tab_w = (cw - 8.0) / 2.0
    pack_sel = not is_unpack
    unpack_sel = is_unpack

    children: list = [
        Rect(name=f"{slug}_card", x=0, y=0, width=dw, height=dh, radius=6.0, fill=DIALOG_BG, fill_alpha=1.0, stroke=PANEL_BORDER, stroke_width=1.0, shadow=DIALOG_SHADOW),
        _app_logo_mark(f"{slug}_logo", 14.0, 16.0, 24.0),
        Text(name=f"{slug}_title", x=48.0, y=11.0, text="7ZLAF v6 Album Pack / Unpack Wizard", font_size=16.0, color=TEXT_TITLE, font_weight="Bold", width=cw - 240 if not is_unpack else cw - 40),
        Text(name=f"{slug}_sub", x=48.0, y=33.0, text="Zero-reencode chunk merging/splitting, SHA-256 deduplicated artwork & ReplayGain 2.0.", font_size=11.0, color=TEXT_MUTED, width=cw - 40),
    ]

    # Conditional top-right V7 checkbox (studio_shell.slint:5056, Pack mode only)
    if not is_unpack:
        children.append(Rect(name=f"{slug}_v7_box", x=dw - 266.0, y=10.0, width=252.0, height=24.0, radius=4.0, fill=DIALOG_BG, stroke=ACCENT, stroke_width=1.0))
        v7_cb, _ = _checkbox_row(f"{slug}_v7_cb", dw - 258.0, 12.0, 240.0, "Use V7 chunked container (.7ZLAF v7)", checked=False, has_info=False)
        children.append(v7_cb)

    # Segmented Pack / Unpack bar (stays inside the opener's own pair!)
    children.extend(
        [
            Rect(name=f"{slug}_seg_bg", x=14.0, y=56.0, width=cw, height=34.0, radius=4.0, fill=SIDEBAR_BG, stroke=STEEL_BORDER, stroke_width=1.0),
            Group(
                name=f"{slug}_tab_pack",
                x=16.0,
                y=58.0,
                link_to=pair_pack_slug if is_unpack else None,
                children=[
                    Rect(name=f"{slug}_tp_bg", x=0, y=0, width=tab_w, height=30.0, radius=4.0, fill=ACCENT_BTN if pack_sel else SIDEBAR_BG, stroke=ACCENT if pack_sel else STEEL_BORDER, stroke_width=1.0 if pack_sel else 0.0),
                    Text(name=f"{slug}_tp_lbl", x=6, y=7.5, text="Pack Folder / CUE → Album .7ZLAF", font_size=12.0, color=ACCENT_BTN_FG if pack_sel else TEXT_PRIMARY, font_weight="Bold" if pack_sel else "Regular", align="center", width=tab_w - 12),
                ],
            ),
            Group(
                name=f"{slug}_tab_unpack",
                x=16.0 + tab_w + 4.0,
                y=58.0,
                link_to=pair_unpack_slug if not is_unpack else None,
                children=[
                    Rect(name=f"{slug}_tu_bg", x=0, y=0, width=tab_w, height=30.0, radius=4.0, fill=ACCENT_BTN if unpack_sel else SIDEBAR_BG, stroke=ACCENT if unpack_sel else STEEL_BORDER, stroke_width=1.0 if unpack_sel else 0.0),
                    Text(name=f"{slug}_tu_lbl", x=6, y=7.5, text="Unpack Album .7ZLAF → Tracks", font_size=12.0, color=ACCENT_BTN_FG if unpack_sel else TEXT_PRIMARY, font_weight="Bold" if unpack_sel else "Regular", align="center", width=tab_w - 12),
                ],
            ),
        ]
    )

    fy = 104.0
    if not is_unpack:
        children.extend(
            [
                Text(name=f"{slug}_l1", x=14, y=fy + 7, text="Input folder / CUE", font_size=12, color=TEXT_PRIMARY, width=130),
                _line_edit(f"{slug}_in", 150, fy, cw - 302, 28, "", placeholder="Folder of .7ZLAF / FLAC / WAV tracks or .cue sheet"),
                _button(f"{slug}_b_dir", 150 + cw - 296, fy, 80, 28, "Folder..."),
                _button(f"{slug}_b_cue", 150 + cw - 210, fy, 74, 28, ".CUE..."),
                Text(name=f"{slug}_l2", x=14, y=fy + 43, text="Output Album .7ZLAF", font_size=12, color=TEXT_PRIMARY, width=130),
                _line_edit(f"{slug}_out", 150, fy + 36, cw - 302, 28, "", placeholder="Destination single-file Album .7ZLAF"),
                _button(f"{slug}_b_out", 150 + cw - 296, fy + 36, 80, 28, "Browse..."),
                _button(f"{slug}_b_insp", 150 + cw - 210, fy + 36, 74, 28, "Inspect"),
                Text(name=f"{slug}_l3", x=14, y=fy + 79, text="Album / Artist", font_size=12, color=TEXT_PRIMARY, width=130),
                _line_edit(f"{slug}_alb", 150, fy + 72, 304, 28, "", placeholder="Album title"),
                _line_edit(f"{slug}_art", 460, fy + 72, 306, 28, "", placeholder="Album artist"),
                Text(name=f"{slug}_l4", x=14, y=fy + 115, text="Date / Genre", font_size=12, color=TEXT_PRIMARY, width=130),
                _line_edit(f"{slug}_yr", 150, fy + 108, 86, 28, "", placeholder="YYYY"),
                _line_edit(f"{slug}_gn", 242, fy + 108, 252, 28, "", placeholder="Genre"),
            ]
        )
        rg_cb, _ = _checkbox_row(f"{slug}_rg_cb", 506, fy + 111, 258, "Tag ReplayGain 2.0 (-18 LUFS)", checked=True, has_info=False)
        children.append(rg_cb)
        card_y = fy + 150.0
        run_label = "Run Pack Album"
    else:
        children.extend(
            [
                Text(name=f"{slug}_l1", x=14, y=fy + 7, text="Album .7ZLAF file", font_size=12, color=TEXT_PRIMARY, width=130),
                _line_edit(f"{slug}_in", 150, fy, cw - 302, 28, "", placeholder="Path to 7ZLAF v6 Album container"),
                _button(f"{slug}_b_in", 150 + cw - 296, fy, 80, 28, "Browse..."),
                _button(f"{slug}_b_insp", 150 + cw - 210, fy, 74, 28, "Inspect"),
                Text(name=f"{slug}_l2", x=14, y=fy + 43, text="Output directory", font_size=12, color=TEXT_PRIMARY, width=130),
                _line_edit(f"{slug}_out", 150, fy + 36, cw - 222, 28, "", placeholder="Destination folder for standalone .7ZLAF tracks"),
                _button(f"{slug}_b_out", 150 + cw - 216, fy + 36, 80, 28, "Browse..."),
            ]
        )
        crc_cb, _ = _checkbox_row(
            f"{slug}_crc_cb",
            14,
            fy + 76,
            cw,
            "Verify IEEE CRC-32 on every audio chunk during zero-reencode unpack",
            checked=True,
            has_info=False,
        )
        children.append(crc_cb)
        card_y = fy + 112.0
        run_label = "Run Unpack Album"

    # Honest Pre-flight inspection card ("Ready." — no false flawless success banner)
    pref_h = 228.0
    children.extend(
        [
            Rect(name=f"{slug}_pref_card", x=14, y=card_y, width=cw, height=pref_h, radius=4.0, fill=PANEL_BG, stroke=PANEL_BORDER, stroke_width=1.0),
            Text(name=f"{slug}_pref_hdr", x=24, y=card_y + 10, text="Pre-flight inspection", font_size=13.0, color=TEXT_TITLE, font_weight="Bold", width=220),
            Text(
                name=f"{slug}_pref_hl",
                x=24,
                y=card_y + 34,
                text="Select a folder, CUE sheet, or Album .7ZLAF container to inspect.",
                font_size=12.0,
                color=TEXT_PRIMARY,
                width=cw - 20,
            ),
            Rect(name=f"{slug}_trk_well", x=24, y=card_y + 62, width=cw - 20, height=152, radius=4, fill=TABLE_BG, stroke=STEEL_BORDER, stroke_width=1.0),
            Text(
                name=f"{slug}_empty_msg",
                x=44,
                y=card_y + 124,
                text="Click Inspect (or choose a folder / Album .7ZLAF) to preview tracks and artwork deduplication savings.",
                font_size=11.5,
                color=TEXT_MUTED,
                align="center",
                width=cw - 60,
            ),
        ]
    )

    py = card_y + pref_h + 14.0
    children.extend(
        [
            Text(name=f"{slug}_status", x=14, y=py, text="Ready.", font_size=12.0, color=TEXT_PRIMARY, width=cw),
            Rect(name=f"{slug}_prog_bg", x=14, y=py + 22, width=cw, height=9, radius=4, fill=LIST_BG, stroke=LIST_BORDER, stroke_width=0.8),
        ]
    )

    # Pinned footer with live Cancel, Load in Queue, and Close (album_dialogs.slint:615-642)
    children.extend(
        [
            Line(name=f"{slug}_ftr_sep", x1=14, y1=dh - 50, x2=dw - 14, y2=dh - 50, stroke=STEEL_BORDER, stroke_width=1.0),
            _button(f"{slug}_run_btn", 14, dh - 40, 160, 30, run_label),
            _button(f"{slug}_cancel_btn", 182, dh - 40, 88, 30, "Cancel", disabled=False, link_to=opener_slug),
            _button(f"{slug}_queue_btn", 278, dh - 40, 136, 30, "Load in Queue", disabled=False, link_to="03-play-queue"),
            _button(f"{slug}_close_btn", dw - 104, dh - 40, 90, 30, "Close", link_to=opener_slug),
        ]
    )

    return Artboard(
        slug=slug,
        name=name,
        width=aw,
        height=ah,
        fill=WINDOW_BG,
        category=CAT_MODALS,
        escape_to=opener_slug,
        children=[
            _dimmed_shell_backdrop(aw, ah, active_tab_idx=active_tab_idx),
            *_outside_scrim_hit_ring(f"{slug}_scrim", aw, ah, dx, dy, dw, dh, opener_slug),
            Group(name=f"{slug}_dialog", x=dx, y=dy, children=children),
        ],
    )


def _album_metadata_dialog() -> Artboard:
    """Exact album_dialogs.slint AlbumMetadataDialog (1200x800, 912x660 opaque card)."""
    aw, ah = 1200.0, 800.0
    dw, dh = 912.0, 660.0
    dx, dy = (aw - dw) / 2.0, (ah - dh) / 2.0
    cw = dw - 28.0

    children: list = [
        Rect(name="am_card", x=0, y=0, width=dw, height=dh, radius=6.0, fill=DIALOG_BG, fill_alpha=1.0, stroke=PANEL_BORDER, stroke_width=1.0, shadow=DIALOG_SHADOW),
        _app_logo_mark("am_logo", 14.0, 16.0, 24.0),
        Text(name="am_title", x=46, y=11, text="Multi-Track Album Metadata, Artwork & ReplayGain 2.0 Editor", font_size=15.5, color=TEXT_TITLE, font_weight="Bold", width=590),
        Text(name="am_sub", x=46, y=33, text="Lossless Horizons.7zlaf", font_size=11.0, color=TEXT_MUTED, width=590),
        Rect(name="am_rg_pill", x=dw - 234, y=16, width=220, height=24, radius=4, fill=NOTICE_BG, stroke=NOTICE_BORDER, stroke_width=1.0),
        Text(name="am_rg_txt", x=dw - 234, y=21, text="ReplayGain 2.0: Not scanned", font_size=11.0, color=ACCENT, font_weight="Semibold", align="center", width=220),
        # Album cover + metadata top card
        Rect(name="am_top_card", x=14, y=58, width=cw, height=184, radius=4.0, fill=PANEL_BG, stroke=PANEL_BORDER, stroke_width=1.0),
        ImageRect(name="am_cover", x=24, y=68, width=108, height=108, image_path=DEMO_COVER_ART_PATH, scale_behavior="contain", radius=4.0, stroke=PANEL_BORDER, stroke_width=1.0),
        _button("am_cov_rep", 24, 182, 108, 26, "Replace Cover...", font_size=10.5),
        _button("am_cov_rem", 24, 212, 108, 26, "Remove Cover", font_size=10.5),
        Text(name="am_l_alb", x=146, y=78, text="Album title", font_size=12, color=TEXT_PRIMARY, width=86),
        _line_edit("am_e_alb", 236, 72, cw - 234, 28, DEMO_ALBUM),
        Text(name="am_l_art", x=146, y=114, text="Album artist", font_size=12, color=TEXT_PRIMARY, width=86),
        _line_edit("am_e_art", 236, 108, cw - 234, 28, DEMO_ARTIST),
        Text(name="am_l_dg", x=146, y=150, text="Date / Genre", font_size=12, color=TEXT_PRIMARY, width=86),
        _line_edit("am_e_date", 236, 144, 112, 28, "", placeholder="YYYY-MM-DD"),
        _line_edit("am_e_genre", 354, 144, 342, 28, "", placeholder="Genre"),
        Text(name="am_l_disc", x=708, y=150, text="Disc", font_size=12, color=TEXT_MUTED, width=28),
        _line_edit("am_e_dnum", 740, 144, 46, 28, "1"),
        Text(name="am_l_sl", x=792, y=150, text="/", font_size=12, color=TEXT_MUTED, width=10),
        _line_edit("am_e_dtot", 806, 144, 46, 28, "1"),
        Text(name="am_cov_sum", x=146, y=188, text="No album cover embedded", font_size=11.0, color=TEXT_MUTED, width=cw - 150),
        # Per-track editable table
        Rect(name="am_tbl", x=14, y=252, width=cw, height=318, radius=4.0, fill=TABLE_BG, stroke=STEEL_BORDER, stroke_width=1.0),
        Rect(name="am_tbl_hdr", x=14, y=252, width=cw, height=30, radius=4.0, fill=TABLE_HEADER_BG),
        Text(name="am_th_num", x=22, y=260, text="#", font_size=11, color=TEXT_MUTED, font_weight="Semibold", width=28),
        Text(name="am_th_title", x=56, y=260, text="Track title", font_size=11, color=TEXT_MUTED, font_weight="Semibold", width=250),
        Text(name="am_th_artist", x=316, y=260, text="Track artist", font_size=11, color=TEXT_MUTED, font_weight="Semibold", width=164),
        Text(name="am_th_isrc", x=488, y=260, text="ISRC", font_size=11, color=TEXT_MUTED, font_weight="Semibold", width=132),
        Text(name="am_th_rg", x=628, y=260, text="Len / RG", font_size=11, color=TEXT_MUTED, font_weight="Semibold", width=102),
        Text(name="am_th_art", x=738, y=260, text="Cover art", font_size=11, color=TEXT_MUTED, font_weight="Semibold", width=144),
    ]

    rows = [
        ("01", "Signal at Dusk", DEMO_ARTIST, "", "0:32 · —"),
        ("02", "Refraction Study", DEMO_ARTIST, "", "0:29 · —"),
        ("03", DEMO_TITLE, DEMO_ARTIST, "", "0:27 · —"),
        ("04", "North Sea Fog", DEMO_ARTIST, "", "0:41 · —"),
    ]
    for i, (num, title, artist, isrc, rg) in enumerate(rows):
        ry = 290.0 + i * 36.0
        children.extend(
            [
                Text(name=f"am_r_num_{i}", x=22, y=ry + 6, text=num, font_size=12, color=ACCENT, font_weight="Semibold", width=28),
                _line_edit(f"am_r_t_{i}", 56, ry, 252, 26, title, placeholder="Title"),
                _line_edit(f"am_r_a_{i}", 316, ry, 164, 26, artist, placeholder="Album artist"),
                _line_edit(f"am_r_i_{i}", 488, ry, 132, 26, isrc, placeholder="ISRC"),
                Text(name=f"am_r_rg_{i}", x=628, y=ry + 6, text=rg, font_size=11.0, color=TEXT_MUTED, width=102),
                _button(f"am_r_art_{i}", 738, ry, 144, 26, "Art...", font_size=10.5),
            ]
        )

    children.extend(
        [
            Text(name="am_status", x=14, y=584, text="Edits rewrite the tail manifest in-place and hot-swap live playback with zero interruption.", font_size=11.0, color=ACCENT, width=cw),
            Line(name="am_sep", x1=14, y1=608, x2=dw - 14, y2=608, stroke=STEEL_BORDER, stroke_width=1.0),
            _button("am_btn_rg", 14, 619, 224, 30, "Scan ReplayGain 2.0 in-place"),
            _button("am_btn_save", 246, 619, 204, 30, "Save In-Place (Hot-Swap)"),
            _button("am_btn_close", dw - 104, 619, 90, 30, "Close", link_to=PREVIOUS_ARTBOARD),
        ]
    )

    return Artboard(
        slug="20-album-metadata-dialog",
        name="Modal — Album Metadata Editor",
        width=aw,
        height=ah,
        fill=WINDOW_BG,
        category=CAT_MODALS,
        escape_to=PREVIOUS_ARTBOARD,
        children=[
            _dimmed_shell_backdrop(aw, ah, active_tab_idx=5),
            *_outside_scrim_hit_ring("am_scrim", aw, ah, dx, dy, dw, dh, PREVIOUS_ARTBOARD),
            Group(name="album_metadata_dialog", x=dx, y=dy, children=children),
        ],
    )


def _about_dialog() -> Artboard:
    """1:1 match to docs/screenshots/slint-win11-about.png & studio_shell.slint:4665-4840."""
    aw, ah = 1200.0, 800.0
    dw, dh = 720.0, 640.0
    dx, dy = (aw - dw) / 2.0, (ah - dh) / 2.0
    cw = dw - 28.0

    children: list = [
        Rect(name="ab_card", x=0, y=0, width=dw, height=dh, radius=6.0, fill=DIALOG_BG, fill_alpha=1.0, stroke=PANEL_BORDER, stroke_width=1.0, shadow=DIALOG_SHADOW),
        _app_logo_mark("ab_logo", 14, 14, 64),
        Text(name="ab_title", x=90, y=16, text="About 7ZLAF Studio", font_size=17.0, color=TEXT_TITLE, font_weight="Bold", width=cw - 88),
        Text(name="ab_sub", x=90, y=39, text="Native C11/C++23 build (Slint interface)", font_size=12.0, color=TEXT_PRIMARY, width=cw - 88),
        Text(name="ab_ver", x=90, y=58, text=f"Version: {APP_VERSION}", font_size=12.0, color=ACCENT, font_weight="Semibold", width=cw - 88),
    ]
    intro_nodes, ih = _wrapped_text(
        "ab_intro",
        x=14,
        y=88,
        text=(
            f"{APP_VERSION}: native C11/C++23 Slint build over in-process lib7zlaf with responsive player "
            "and full-screen controls, parallel V6 encoding, direct .7ZLAF CD ripping and configurable "
            "CD loading without autoplay."
        ),
        width=cw,
        font_size=11.5,
        color=TEXT_MUTED,
        line_height=15.5,
    )
    children.extend(intro_nodes)
    status_y = 88.0 + ih + 4.0
    children.append(Text(name="ab_status_line", x=14, y=status_y, text=RUNTIME_STATUS_LINE, font_size=10.5, color=TEXT_MUTED, width=cw))

    well_y = status_y + 22.0
    well_h = 338.0
    children.append(Rect(name="ab_well", x=14, y=well_y, width=cw, height=well_h, radius=4.0, fill=INPUT_BG, stroke=STEEL_BORDER, stroke_width=1.0))

    wy = well_y + 10.0
    children.append(Text(name="ab_hist_hdr", x=24, y=wy, text="C++23 beta, release candidate and preview history", font_size=13.5, color=TEXT_TITLE, font_weight="Bold", width=cw - 24))
    wy += 22.0
    hist = [
        ("0.0.6.2-b5", "Settings info popup fixes (#72/#73/#74), bit-perfect exit device handback, quad-tap Developer options & V7 chunked-encoder UI gate."),
        ("0.0.6.2-b4", "Release tag-push rebuild protection, Android 0.0.0.7-a+ & carried-forward #69/#70/#71 fixes."),
        ("0.0.6.2-b3", "Settings info icons (#69), About '&' fix ('Windows SPTD & Linux SG_IO', #70), drag-driven album scrubber track bubble (#71)."),
        ("0.0.6.2-b2", "Now Playing provenance & compression metrics, live 6-stage encoding stepper, 49-toggle remediation & Android 0.0.0.6-a+."),
        ("0.0.6.2-b1", "Single-File Album .7ZLAF v6 containers, Track | Album gapless scrubber, ReplayGain 2.0 & playlist relinking."),
    ]
    for i, (ver, note) in enumerate(hist):
        children.append(Text(name=f"ab_h_v_{i}", x=24, y=wy, text=ver, font_size=11.0, color=ACCENT, font_weight="Bold", width=78))
        nn, nh = _wrapped_text(f"ab_h_n_{i}", x=106, y=wy, text=note, width=cw - 114, font_size=10.5, color=TEXT_PRIMARY, line_height=13.8)
        children.extend(nn)
        wy += max(16.0, nh) + 4.0

    wy += 4.0
    children.append(Line(name="ab_div1", x1=24, y1=wy, x2=dw - 24, y2=wy, stroke=STEEL_BORDER, stroke_width=1.0))
    wy += 8.0
    children.append(Text(name="ab_ai_hdr", x=24, y=wy, text="AI Disclosure", font_size=12.5, color=TEXT_TITLE, font_weight="Bold", width=cw - 24))
    wy += 17.0
    ai_nodes, aih = _wrapped_text(
        "ab_ai_txt",
        x=24,
        y=wy,
        text=(
            "7ZLAF Studio was developed with assistance from AI development and research tools "
            "(GitHub Copilot, Cursor Agent, Gemini 4 Carbon / Hydrogen / Neon, and GrokBot); "
            "final design, implementation, review, testing, and release decisions remained under human control."
        ),
        width=cw - 24,
        font_size=10.5,
        color=TEXT_PRIMARY,
        line_height=13.8,
    )
    children.extend(ai_nodes)
    wy += aih + 6.0
    children.append(Line(name="ab_div2", x1=24, y1=wy, x2=dw - 24, y2=wy, stroke=STEEL_BORDER, stroke_width=1.0))
    wy += 7.0
    children.append(Text(name="ab_lic_hdr", x=24, y=wy, text="Licences", font_size=12.5, color=TEXT_TITLE, font_weight="Bold", width=cw - 24))
    wy += 16.0
    lic_nodes, _ = _wrapped_text(
        "ab_lic_txt",
        x=24,
        y=wy,
        text=(
            "7ZLAF Studio is MIT licensed. Orchid Line Interface Icons (MIT). "
            "This application uses Discogs' API but is not affiliated with, sponsored or endorsed by Discogs."
        ),
        width=cw - 24,
        font_size=10.2,
        color=TEXT_MUTED,
        line_height=13.4,
    )
    children.extend(lic_nodes)

    # AboutSlint badge (displays real Version 1.19.1 over embedded asset!) + CreditsRow
    brand_y = well_y + well_h + 10.0
    children.extend(
        [
            ImageRect(
                name="ab_slint_badge",
                x=14,
                y=brand_y,
                width=188,
                height=88,
                image_path=SLINT_BADGE_PATH,
                scale_behavior="contain",
            ),
            # Patch stale version line inside raster asset to exact real Slint Version 1.19.1
            Rect(name="ab_slint_ver_mask", x=56, y=brand_y + 62, width=106, height=13, fill=DIALOG_BG),
            Text(name="ab_slint_ver_txt", x=14, y=brand_y + 61.5, text="Version 1.19.1", font_size=10.5, color="#b8c9d6", align="center", width=188),
            Text(name="ab_built_txt", x=216, y=brand_y + 10, text="Built with Slint Royalty-Free Desktop 2.0 — 7ZLAF Studio is MIT licensed.", font_size=12.0, color=TEXT_MUTED, width=cw - 204),
            Text(name="ab_credits_lbl", x=216, y=brand_y + 46.8, text="Credits", font_size=12.0, color=ACCENT, font_weight="Semibold", width=52),
            _credit_mark("ab_cr_panda", 274, brand_y + 36, 36, "TenPandaBNM", TENPANDABNM_LOGO_PATH),
            _credit_mark("ab_cr_ace", 436, brand_y + 36, 36, "AceHercules1196", ACEHERCULES_LOGO_PATH),
        ]
    )

    # Footer matching studio_shell.slint:4830-4838
    children.extend(
        [
            Line(name="ab_ftr_sep", x1=14, y1=dh - 50, x2=dw - 14, y2=dh - 50, stroke=STEEL_BORDER, stroke_width=1.0),
            _button("ab_btn_changelog", 14, dh - 40, 146, 30, "Full change log", link_to=CHANGELOG_SLUG),
            _button("ab_btn_licenses", 168, dh - 40, 168, 30, "View full licence texts", link_to=LICENSES_SLUG),
            _button("ab_btn_back", dw - 104, dh - 40, 90, 30, "Back", link_to=PREVIOUS_ARTBOARD),
        ]
    )

    return Artboard(
        slug=ABOUT_SLUG,
        name=f"Modal — About 7ZLAF Studio (v{APP_VERSION})",
        width=aw,
        height=ah,
        fill=WINDOW_BG,
        category=CAT_MODALS,
        escape_to=PREVIOUS_ARTBOARD,
        children=[
            _dimmed_shell_backdrop(aw, ah),
            *_outside_scrim_hit_ring("ab_scrim", aw, ah, dx, dy, dw, dh, PREVIOUS_ARTBOARD),
            Group(name="about_dialog", x=dx, y=dy, children=children),
        ],
    )


def _changelog_dialog() -> Artboard:
    """Exact studio_shell.slint:4845-4960 Full change log (verbatim studio_types.hpp, zero occluding popup)."""
    aw, ah = 1200.0, 800.0
    dw, dh = 720.0, 640.0
    dx, dy = (aw - dw) / 2.0, (ah - dh) / 2.0
    cw = dw - 28.0

    children: list = [
        Rect(name="cl_card", x=0, y=0, width=dw, height=dh, radius=6.0, fill=DIALOG_BG, fill_alpha=1.0, stroke=PANEL_BORDER, stroke_width=1.0, shadow=DIALOG_SHADOW),
        _app_logo_mark("cl_logo", 14, 14, 48),
        Text(name="cl_title", x=74, y=16, text="7ZLAF Studio — Full change log", font_size=17.0, color=TEXT_TITLE, font_weight="Bold", width=480),
        Text(name="cl_sub", x=74, y=40, text="Offline release history · Studio C++23 & classic player milestones", font_size=11.0, color=TEXT_MUTED, width=480),
        _credit_mark("cl_cr_1", dw - 102, 18, 40, "", TENPANDABNM_LOGO_PATH),
        _credit_mark("cl_cr_2", dw - 54, 18, 40, "", ACEHERCULES_LOGO_PATH),
        # Filter bar (closed ComboBox; NO occluding open dropdown!)
        Text(name="cl_show_lbl", x=14, y=77, text="Show", font_size=12.0, color=TEXT_MUTED, width=40),
        _combo_box("cl_filter_cb", 56, 70, 204, 28, "All releases", link_to=MENUS_1_SLUG),
        Text(name="cl_src", x=272, y=77, text="Offline page: share/zlaf-studio/changelog.html", font_size=11.0, color=TEXT_MUTED, width=cw - 258),
        # Release notes ScrollView well (includes verbatim b5, b4, b3, b2, b1)
        Rect(name="cl_well", x=14, y=108, width=cw, height=472, radius=4.0, fill=INPUT_BG, stroke=STEEL_BORDER, stroke_width=1.0),
        Rect(name="cl_sc_track", x=dw - 23, y=112, width=5, height=464, radius=2.5, fill=SCROLL_TRACK),
        Rect(name="cl_sc_thumb", x=dw - 23, y=116, width=5, height=118, radius=2.5, fill=SCROLL_THUMB),
    ]

    entries = [
        ("0.0.6.2-b5",
         "Settings info popup fixes (#72/#73/#74), bit-perfect exit device handback, quad-tap Developer options & V7 chunked-encoder UI gate — restores Blurred album art background helper wording (#72), reflows System info controls (#73), enables single-press switching between pinned info popups (#74), and adds Settings > Developer with persisted developer/enabled and V7 options."),
        ("0.0.6.2-b4",
         "Release tag-push rebuild protection, Android 0.0.0.7-a+ & carried-forward #69/#70/#71 fixes — removes on.push.tags ['v*'] from release-packages.yml and updates companion Android Player to 0.0.0.7-a+ (versionCode 9)."),
        ("0.0.6.2-b3",
         "Settings info icons (#69), About '&' fix ('Windows SPTD & Linux SG_IO', #70), drag-driven album scrubber track bubble (#71), edge-to-edge backdrop, mixed-format 7ZLAF v6 & Android 0.0.0.7-a."),
        ("0.0.6.2-b2",
         "Now Playing provenance & compression metrics, live 6-stage encoding stepper, 49-toggle remediation & Android 0.0.0.6-a+ — restores codec provenance from zlaf_album_get_chunks_file() and wires all 16 previously unwired Settings toggles."),
        ("0.0.6.2-b1",
         "Single-File Album .7ZLAF v6 containers, Track | Album gapless scrubber, ReplayGain 2.0 & playlist relinking — introduces multi-track Album .7ZLAF (7ZLAF\\x06) containers, ring-buffered gapless playback, EBU R128 ReplayGain 2.0, and .zlafpl/.m3u8 relinking."),
    ]
    ey = 120.0
    children.append(Text(name="cl_sec_hdr", x=26, y=ey, text="C++23 beta, release candidate and preview history", font_size=13.5, color=TEXT_TITLE, font_weight="Bold", width=cw - 44))
    ey += 20.0
    children.append(Line(name="cl_sec_line", x1=26, y1=ey, x2=dw - 32, y2=ey, stroke=STEEL_BORDER, stroke_width=1.0))
    ey += 10.0

    for idx, (ver, body_txt) in enumerate(entries):
        children.append(Text(name=f"cl_ver_{idx}", x=26, y=ey, text=ver, font_size=12.0, color=ACCENT, font_weight="Bold", width=160))
        ey += 17.0
        bn, bh = _wrapped_text(
            f"cl_body_{idx}",
            x=26,
            y=ey,
            text=body_txt,
            width=cw - 48,
            font_size=11.0,
            color=TEXT_PRIMARY,
            line_height=14.8,
        )
        children.extend(bn)
        ey += bh + 10.0

    children.extend(
        [
            Line(name="cl_ftr_sep", x1=14, y1=dh - 50, x2=dw - 14, y2=dh - 50, stroke=STEEL_BORDER, stroke_width=1.0),
            _button("cl_btn_html", 14, dh - 40, 174, 30, "Open HTML change log"),
            _button("cl_btn_back", dw - 104, dh - 40, 90, 30, "Back", link_to=PREVIOUS_ARTBOARD),
        ]
    )

    return Artboard(
        slug=CHANGELOG_SLUG,
        name="Modal — Full change log",
        width=aw,
        height=ah,
        fill=WINDOW_BG,
        category=CAT_MODALS,
        escape_to=PREVIOUS_ARTBOARD,
        children=[
            _dimmed_shell_backdrop(aw, ah),
            *_outside_scrim_hit_ring("cl_scrim", aw, ah, dx, dy, dw, dh, PREVIOUS_ARTBOARD),
            Group(name="changelog_dialog", x=dx, y=dy, children=children),
        ],
    )


def _licenses_dialog() -> Artboard:
    """Exact studio_shell.slint:4961-4996 Full licence texts (closed ComboBox, zero occlusion)."""
    aw, ah = 1200.0, 800.0
    dw, dh = 720.0, 640.0
    dx, dy = (aw - dw) / 2.0, (ah - dh) / 2.0
    cw = dw - 28.0

    children: list = [
        Rect(name="lc_card", x=0, y=0, width=dw, height=dh, radius=6.0, fill=DIALOG_BG, fill_alpha=1.0, stroke=PANEL_BORDER, stroke_width=1.0, shadow=DIALOG_SHADOW),
        Text(name="lc_title", x=14, y=14, text="7ZLAF Studio — Full licence texts", font_size=16.5, color=TEXT_TITLE, font_weight="Bold", width=cw),
        _combo_box("lc_doc_cb", 14, 44, cw, 28, "7ZLAF Studio — MIT License (LICENSE)", link_to=MENUS_2_SLUG),
        Rect(name="lc_pills_bar", x=14, y=80, width=cw, height=26, radius=4.0, fill=PANEL_BG, stroke=STEEL_BORDER, stroke_width=0.9),
        Text(
            name="lc_pills_txt",
            x=22,
            y=87,
            text="MIT · NOTICE · Slint RF 2.0 · liblzma (0BSD) · hwinfo (MIT) · PCI IDs (BSD-3) · Orchid (MIT) · Qt 6 · LGPL-3.0 · GPL-3.0",
            font_size=10.0,
            color=TEXT_MUTED,
            width=cw - 16,
        ),
        Rect(name="lc_well", x=14, y=114, width=cw, height=466, radius=4.0, fill=INPUT_BG, stroke=STEEL_BORDER, stroke_width=1.0),
        Rect(name="lc_sc_track", x=dw - 23, y=118, width=5, height=458, radius=2.5, fill=SCROLL_TRACK),
        Rect(name="lc_sc_thumb", x=dw - 23, y=122, width=5, height=170, radius=2.5, fill=SCROLL_THUMB),
    ]

    mit_lines = [
        "MIT License",
        "",
        "Copyright (c) 2025-2026 TenPandaBNM & 7ZLAF Studio Contributors",
        "",
        "Permission is hereby granted, free of charge, to any person obtaining a copy",
        "of this software and associated documentation files (the \"Software\"), to deal",
        "in the Software without restriction, including without limitation the rights",
        "to use, copy, modify, merge, publish, distribute, sublicense, and/or sell",
        "copies of the Software, and to permit persons to whom the Software is",
        "furnished to do so, subject to the following conditions:",
        "",
        "The above copyright notice and this permission notice shall be included in all",
        "copies or substantial portions of the Software.",
        "",
        "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR",
        "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,",
        "FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE",
        "AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER",
        "LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,",
        "OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE",
        "SOFTWARE.",
    ]
    for i, ln in enumerate(mit_lines):
        if not ln:
            continue
        children.append(
            Text(
                name=f"lc_ln_{i}",
                x=26,
                y=128 + i * 20.0,
                text=ln,
                font_size=11.0,
                color=TEXT_TITLE if i == 0 else TEXT_PRIMARY,
                font_family="Consolas",
                font_weight="Bold" if i == 0 else "Regular",
                width=cw - 44,
            )
        )

    children.extend(
        [
            Line(name="lc_ftr_sep", x1=14, y1=dh - 50, x2=dw - 14, y2=dh - 50, stroke=STEEL_BORDER, stroke_width=1.0),
            Text(name="lc_hint", x=14, y=dh - 31, text="10 bundled texts · share/licenses/7zlaf-studio/", font_size=11.0, color=TEXT_MUTED, width=480),
            _button("lc_btn_back", dw - 104, dh - 40, 90, 30, "Back", link_to=PREVIOUS_ARTBOARD),
        ]
    )

    return Artboard(
        slug=LICENSES_SLUG,
        name="Modal — Full licence texts",
        width=aw,
        height=ah,
        fill=WINDOW_BG,
        category=CAT_MODALS,
        escape_to=PREVIOUS_ARTBOARD,
        children=[
            _dimmed_shell_backdrop(aw, ah),
            *_outside_scrim_hit_ring("lc_scrim", aw, ah, dx, dy, dw, dh, PREVIOUS_ARTBOARD),
            Group(name="licenses_dialog", x=dx, y=dy, children=children),
        ],
    )


def _welcome_first_run_dialog() -> Artboard:
    """Exact 1:1 studio_shell.slint:4628-4660 Welcome ModalCard (no invented controls)."""
    aw, ah = 1200.0, 800.0
    dw, dh = 540.0, 198.0
    dx, dy = (aw - dw) / 2.0, (ah - dh) / 2.0
    cw = dw - 36.0

    children: list = [
        Rect(
            name="fr_card",
            x=0,
            y=0,
            width=dw,
            height=dh,
            radius=6.0,
            fill=DIALOG_BG,
            fill_alpha=1.0,
            stroke=PANEL_BORDER,
            stroke_width=1.0,
            shadow=DIALOG_SHADOW,
        ),
        Text(name="fr_title", x=18, y=18, text="Welcome to 7ZLAF Studio", font_size=17.0, color=TEXT_TITLE, font_weight="Bold", width=cw),
    ]
    sub_nodes, sub_h = _wrapped_text(
        "fr_subtitle",
        x=18,
        y=48,
        text="Choose defaults, then optionally install a user desktop launcher. The full change log is available below.",
        width=cw,
        font_size=13.0,
        color=TEXT_MUTED,
        line_height=18.0,
    )
    children.extend(sub_nodes)

    xdg_y = 48.0 + sub_h + 12.0
    xdg_cb, _ = _checkbox_row(
        "fr_xdg_cb",
        18,
        xdg_y,
        cw,
        "Install user desktop launcher and MIME associations",
        checked=False,
        has_info=False,
    )
    children.append(xdg_cb)

    btn_y = dh - 48.0
    children.extend(
        [
            _button("fr_btn_changelog", dw - 364, btn_y, 132, 30, "Full change log", link_to=CHANGELOG_SLUG),
            _button("fr_btn_skip", dw - 224, btn_y, 76, 30, "Skip", link_to=PREVIOUS_ARTBOARD),
            _button("fr_btn_launch", dw - 140, btn_y, 122, 30, "Save & Launch", link_to=PLAYER_HOME_SLUG),
        ]
    )

    return Artboard(
        slug=FIRST_RUN_SLUG,
        name="Modal — Welcome to 7ZLAF Studio",
        width=aw,
        height=ah,
        fill=WINDOW_BG,
        category=CAT_MODALS,
        escape_to=PREVIOUS_ARTBOARD,
        children=[
            _dimmed_shell_backdrop(aw, ah),
            *_outside_scrim_hit_ring("fr_scrim", aw, ah, dx, dy, dw, dh, PREVIOUS_ARTBOARD),
            Group(name="welcome_first_run_dialog", x=dx, y=dy, children=children),
        ],
    )


# ---------------------------------------------------------------------------
# Public entrypoint
# ---------------------------------------------------------------------------

def build_desktop_modal_artboards() -> list[Artboard]:
    """Return all 24 Desktop Settings (9 incl. Developer), Mini/Full Screen, Album (3 pairs) & Modal artboards."""
    return [
        # Category 03 — Desktop Settings (9)
        _settings_appearance(),
        _settings_playback(),
        _settings_cd_ripper(),
        _settings_conversion(),
        _settings_developer(),
        _settings_batch(),
        _settings_metadata(),
        _settings_diagnostics(),
        _settings_system_info(),
        # Category 04 — Desktop Views & Modals (15)
        _mini_player("16a-mini-player-active", "Desktop — Mini Player (Controls Revealed)", controls_visible=True),
        _mini_player("16b-mini-player-autohide", "Desktop — Mini Player (Auto-Hide Artwork & Visualizer)", controls_visible=False),
        _mini_player_idle(),
        _fullscreen_player(),
        # Queue opener pair (03-play-queue)
        _album_tools_wizard(
            ALBUM_PACK_SLUG,
            "Modal — Album Pack Wizard (from Queue)",
            is_unpack=False,
            pair_pack_slug=ALBUM_PACK_SLUG,
            pair_unpack_slug=ALBUM_UNPACK_SLUG,
            opener_slug="03-play-queue",
            active_tab_idx=1,
        ),
        _album_tools_wizard(
            ALBUM_UNPACK_SLUG,
            "Modal — Album Unpack Wizard (from Queue)",
            is_unpack=True,
            pair_pack_slug=ALBUM_PACK_SLUG,
            pair_unpack_slug=ALBUM_UNPACK_SLUG,
            opener_slug="03-play-queue",
            active_tab_idx=1,
        ),
        # Batch opener pair (06-batch-converter)
        _album_tools_wizard(
            "18b-album-tools-pack-batch",
            "Modal — Album Pack Wizard (from Batch)",
            is_unpack=False,
            pair_pack_slug="18b-album-tools-pack-batch",
            pair_unpack_slug="19b-album-tools-unpack-batch",
            opener_slug="06-batch-converter",
            active_tab_idx=4,
        ),
        _album_tools_wizard(
            "19b-album-tools-unpack-batch",
            "Modal — Album Unpack Wizard (from Batch)",
            is_unpack=True,
            pair_pack_slug="18b-album-tools-pack-batch",
            pair_unpack_slug="19b-album-tools-unpack-batch",
            opener_slug="06-batch-converter",
            active_tab_idx=4,
        ),
        # Metadata opener pair (07-metadata-editor)
        _album_tools_wizard(
            "18c-album-tools-pack-metadata",
            "Modal — Album Pack Wizard (from Metadata)",
            is_unpack=False,
            pair_pack_slug="18c-album-tools-pack-metadata",
            pair_unpack_slug="19c-album-tools-unpack-metadata",
            opener_slug="07-metadata-editor",
            active_tab_idx=5,
        ),
        _album_tools_wizard(
            "19c-album-tools-unpack-metadata",
            "Modal — Album Unpack Wizard (from Metadata)",
            is_unpack=True,
            pair_pack_slug="18c-album-tools-pack-metadata",
            pair_unpack_slug="19c-album-tools-unpack-metadata",
            opener_slug="07-metadata-editor",
            active_tab_idx=5,
        ),
        _album_metadata_dialog(),
        _about_dialog(),
        _changelog_dialog(),
        _licenses_dialog(),
        _welcome_first_run_dialog(),
    ]
