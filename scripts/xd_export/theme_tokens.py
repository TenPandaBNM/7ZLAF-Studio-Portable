"""7ZLAF Studio design tokens and reusable vector UI builders for Adobe XD export.

Color tokens and geometry faithfully mirror:
- apps/studio/slint/theme.slint (rc1 Dark & Light palettes)
- apps/studio/slint/studio_shell.slint (188px SidebarNav, 46px header, transport dock)
- apps/studio/slint/album_scrubber.slint (Track | Album scrubber + hover bubble)
- apps/studio/slint/visualizer.slint (15-band spectrum + stereo RMS visualizer)
- apps/studio/slint/transport_chrome.slint (TransportOrb chrome & shell gloss)
- apps/studio/slint/touch_controls.slint (DragSlider, QueueTrackRow)
- apps/studio/slint/album_dialogs.slint (EncodePipelineStepper)
"""

from __future__ import annotations

from typing import Any

from .icons import make_icon
from .scene import (
    ACEHERCULES_LOGO_PATH,
    APP_LOGO_PATH,
    Artboard,
    Blur,
    CharacterStyle,
    Circle,
    ColorSwatch,
    ComponentDef,
    ComponentStateDef,
    DEMO_COVER_ART_PATH,
    DropShadow,
    GradientAsset,
    GradientStop,
    Group,
    ImageRect,
    Line,
    LinearGradient,
    Path,
    RadialGradient,
    Rect,
    TENPANDABNM_LOGO_PATH,
    Text,
)

# ---------------------------------------------------------------------------
# Color Palettes (exact values from apps/studio/slint/theme.slint)
# ---------------------------------------------------------------------------

DARK_THEME: dict[str, str] = {
    "name": "Dark",
    "window_bg": "#243f51",
    "content_bg": "#203847",
    "sidebar_bg": "#223b4b",
    "panel_bg": "#263f4f",
    "panel_border": "#668b9e",
    "header_bg": "#2c536b",
    "toolbar_bg": "#2b4a5d",
    "toolbar_border": "#60879b",
    "dialog_bg": "#1d303e",
    "notice_bg": "#2b4657",
    "notice_border": "#76b8df",
    "text_primary": "#e4f0f7",
    "text_muted": "#c3d9e7",
    "text_title": "#e4f4ff",
    "accent": "#8ed7ff",
    "link": "#8ed7ff",
    "nav_selected": "#356b88",
    "nav_selected_border": "#83b4cb",
    "nav_hover": "#385e73",
    # Buttons
    "button_face": "#426477",
    "button_face_hover": "#4b819c",
    "button_face_pressed": "#285d78",
    "button_face_disabled": "#304958",
    "button_border": "#7898a8",
    "button_border_focus": "#9edcf7",
    "button_fg": "#edf7fc",
    "button_fg_hover": "#ffffff",
    "button_fg_pressed": "#ffffff",
    "button_fg_disabled": "#b6c8d1",
    "accent_button_face": "#0763ae",
    "accent_button_face_hover": "#0a74c8",
    "accent_button_face_pressed": "#05518c",
    "accent_button_fg": "#f5fcff",
    # Gloss stops
    "gloss_0": "#315369",
    "gloss_49": "#264357",
    "gloss_50": "#1b3344",
    "gloss_100": "#172c3b",
    "gloss_hover_0": "#3c6784",
    "gloss_hover_49": "#31556c",
    "gloss_hover_50": "#23465a",
    "gloss_hover_100": "#1e3c4e",
    "gloss_pressed_0": "#1b3344",
    "gloss_pressed_49": "#172c3b",
    "gloss_pressed_50": "#264357",
    "gloss_pressed_100": "#315369",
    "gloss_active_0": "#3d6e8c",
    "gloss_active_49": "#315a74",
    "gloss_active_50": "#244a60",
    "gloss_active_100": "#1c3e52",
    # Lists / tables
    "list_bg": "#233947",
    "list_alt_bg": "#2d4858",
    "list_border": "#638397",
    "list_selected": "#386e8c",
    "list_selected_fg": "#ffffff",
    "list_hover": "#385e73",
    "table_bg": "#12202b",
    "table_header_bg": "#233e50",
    # Scrollbars
    "scrollbar_track": "#1a2e3c",
    "scrollbar_thumb": "#55788c",
    "scrollbar_thumb_hover": "#6a94aa",
    # Inputs
    "input_bg": "#0f1c26",
    "input_fg": "#e6f4fb",
    "input_border": "#3c5c72",
    "input_placeholder": "#8aa3b3",
    "focus_ring": "#91c8e1",
    # Borders & accents
    "steel_border": "#3c5c72",
    "refraction_border": "#527c96",
    "glass_highlight": "#9fdcff",
    "eq_amber": "#d9a760",
    # Visualizer
    "visualizer_bg": "#071019",
    "spectrum_bg": "#071019",
    "spectrum_border": "#2d526b",
    "spectrum_bar_top": "#91bde0",
    "spectrum_bar_bottom": "#4c88b8",
    "rms_l": "#6ec8a0",
    "rms_r": "#6ea0c8",
    "meter_groove": "#122433",
    # Transport
    "transport_thumb": "#f8fcff",
    "transport_groove": "#142633",
    "transport_fill": "#0e78c8",
    "transport_ink": "#1a3346",
    # Status badges
    "error_bg": "#3d1c1c",
    "error_border": "#c94a4a",
    "error_fg": "#ff9e9e",
    "warn_bg": "#3d2318",
    "warn_border": "#d98750",
    "warn_fg": "#ffba8a",
    "ok_bg": "#1a392e",
    "ok_border": "#4fa882",
    "ok_fg": "#9de3c3",
    "overlay_scrim": "#000000",
    "is_dark": "true",
}

LIGHT_THEME: dict[str, str] = {
    "name": "Light",
    "window_bg": "#8eb6ce",
    "content_bg": "#dceefa",
    "sidebar_bg": "#d4e8f3",
    "panel_bg": "#f7fcff",
    "panel_border": "#aecbdd",
    "header_bg": "#b9dbe9",
    "toolbar_bg": "#dceefa",
    "toolbar_border": "#91b4c7",
    "dialog_bg": "#f3faff",
    "notice_bg": "#e8f4fb",
    "notice_border": "#3d9bce",
    "text_primary": "#1d3445",
    "text_muted": "#50697a",
    "text_title": "#193d56",
    "accent": "#0067a3",
    "link": "#0067a3",
    "nav_selected": "#b2ddf1",
    "nav_selected_border": "#91bbd0",
    "nav_hover": "#d9eef9",
    # Buttons
    "button_face": "#e4f0f7",
    "button_face_hover": "#d4e6f2",
    "button_face_pressed": "#b9d4e6",
    "button_face_disabled": "#e8eef1",
    "button_border": "#8296a3",
    "button_border_focus": "#3d9bce",
    "button_fg": "#1a3448",
    "button_fg_hover": "#0f2838",
    "button_fg_pressed": "#0a1f2c",
    "button_fg_disabled": "#657b87",
    "accent_button_face": "#0763ae",
    "accent_button_face_hover": "#0a74c8",
    "accent_button_face_pressed": "#05518c",
    "accent_button_fg": "#f5fcff",
    # Gloss stops
    "gloss_0": "#f8fcff",
    "gloss_49": "#e7f1f8",
    "gloss_50": "#d5e4ee",
    "gloss_100": "#c9dbe8",
    "gloss_hover_0": "#ffffff",
    "gloss_hover_49": "#eef6fb",
    "gloss_hover_50": "#dceaf3",
    "gloss_hover_100": "#d0e2ee",
    "gloss_pressed_0": "#c9dbe8",
    "gloss_pressed_49": "#d5e4ee",
    "gloss_pressed_50": "#e7f1f8",
    "gloss_pressed_100": "#f8fcff",
    "gloss_active_0": "#d7eef9",
    "gloss_active_49": "#c5e2f2",
    "gloss_active_50": "#b7d7ea",
    "gloss_active_100": "#a9cce2",
    # Lists / tables
    "list_bg": "#ffffff",
    "list_alt_bg": "#f2f8fb",
    "list_border": "#a4bdcc",
    "list_selected": "#c4e6f6",
    "list_selected_fg": "#193d56",
    "list_hover": "#d9eef9",
    "table_bg": "#ffffff",
    "table_header_bg": "#d4e6f0",
    # Scrollbars
    "scrollbar_track": "#edf6fb",
    "scrollbar_thumb": "#91b4c7",
    "scrollbar_thumb_hover": "#729db4",
    # Inputs
    "input_bg": "#ffffff",
    "input_fg": "#1d3445",
    "input_border": "#8da7b7",
    "input_placeholder": "#657b87",
    "focus_ring": "#3896c4",
    # Borders & accents
    "steel_border": "#8da7b7",
    "refraction_border": "#6a90a8",
    "glass_highlight": "#ffffff",
    "eq_amber": "#b8741a",
    # Visualizer
    "visualizer_bg": "#071019",
    "spectrum_bg": "#071019",
    "spectrum_border": "#2d526b",
    "spectrum_bar_top": "#91bde0",
    "spectrum_bar_bottom": "#4c88b8",
    "rms_l": "#6ec8a0",
    "rms_r": "#6ea0c8",
    "meter_groove": "#122433",
    # Transport
    "transport_thumb": "#ffffff",
    "transport_groove": "#c5d8e6",
    "transport_fill": "#0c74c2",
    "transport_ink": "#1a3448",
    # Status badges
    "error_bg": "#fce8e8",
    "error_border": "#c94a4a",
    "error_fg": "#9e2424",
    "warn_bg": "#fff0e6",
    "warn_border": "#d98750",
    "warn_fg": "#9c3b00",
    "ok_bg": "#e4f5ed",
    "ok_border": "#3c8f6b",
    "ok_fg": "#1d5d41",
    "overlay_scrim": "#000000",
    "is_dark": "false",
}


def _is_dark(theme: dict[str, str]) -> bool:
    return theme.get("is_dark", "true") == "true"


def build_color_swatches() -> list[ColorSwatch]:
    """Return the document-level Adobe XD color swatch library."""
    return [
        # Dark theme surfaces
        ColorSwatch("Dark — Window BG", "#243f51"),
        ColorSwatch("Dark — Content BG", "#203847"),
        ColorSwatch("Dark — Sidebar BG", "#223b4b"),
        ColorSwatch("Dark — Header BG", "#2c536b"),
        ColorSwatch("Dark — Toolbar BG", "#2b4a5d"),
        ColorSwatch("Dark — Panel BG", "#263f4f"),
        ColorSwatch("Dark — Panel Border", "#668b9e"),
        ColorSwatch("Dark — Dialog BG", "#1d303e"),
        ColorSwatch("Dark — Table BG", "#12202b"),
        ColorSwatch("Dark — Table Header BG", "#233e50"),
        ColorSwatch("Dark — Input BG", "#0f1c26"),
        ColorSwatch("Dark — Visualizer Well", "#071019"),
        # Dark theme text & accents
        ColorSwatch("Dark — Text Title", "#e4f4ff"),
        ColorSwatch("Dark — Text Primary", "#e4f0f7"),
        ColorSwatch("Dark — Text Muted", "#c3d9e7"),
        ColorSwatch("Dark — Accent Cyan", "#8ed7ff"),
        ColorSwatch("Dark — Accent Button", "#0763ae"),
        ColorSwatch("Dark — Accent Button Hover", "#0a74c8"),
        ColorSwatch("Dark — EQ Amber", "#d9a760"),
        ColorSwatch("Dark — Nav Selected", "#356b88"),
        ColorSwatch("Dark — Steel Border", "#3c5c72"),
        ColorSwatch("Dark — Refraction Border", "#527c96"),
        ColorSwatch("Dark — Glass Highlight", "#9fdcff"),
        ColorSwatch("Dark — Button Face", "#426477"),
        ColorSwatch("Literal — RMS Left Mint", "#6ec8a0"),
        ColorSwatch("Literal — RMS Right Ice", "#6ea0c8"),
        # Light theme counterparts
        ColorSwatch("Light — Window BG", "#8eb6ce"),
        ColorSwatch("Light — Content BG", "#dceefa"),
        ColorSwatch("Light — Dialog BG", "#f3faff"),
        ColorSwatch("Light — Sidebar BG", "#d4e8f3"),
        ColorSwatch("Light — Header BG", "#b9dbe9"),
        ColorSwatch("Light — Panel BG", "#f7fcff"),
        ColorSwatch("Light — Panel Border", "#aecbdd"),
        ColorSwatch("Light — Text Title", "#193d56"),
        ColorSwatch("Light — Text Primary", "#1d3445"),
        ColorSwatch("Light — Text Muted", "#50697a"),
        ColorSwatch("Light — Accent Blue", "#0067a3"),
        ColorSwatch("Light — Accent Button", "#0763ae"),
        ColorSwatch("Light — EQ Amber", "#b8741a"),
        ColorSwatch("Light — Nav Selected", "#b2ddf1"),
        # Literal semantic colors (not named Theme globals in theme.slint)
        ColorSwatch("Literal — Warning Amber (#d98750)", "#d98750"),
        ColorSwatch("Literal — Error Red (#c94a4a)", "#c94a4a"),
    ]


# ---------------------------------------------------------------------------
# Gradient & shadow helpers
# ---------------------------------------------------------------------------

def button_gloss_gradient(theme: dict[str, str], state: str = "normal") -> LinearGradient:
    """Split-horizon Aero glass button gradient matching theme.slint."""
    if state == "hover":
        stops = (
            GradientStop(0.0, theme["gloss_hover_0"]),
            GradientStop(0.49, theme["gloss_hover_49"]),
            GradientStop(0.50, theme["gloss_hover_50"]),
            GradientStop(1.0, theme["gloss_hover_100"]),
        )
    elif state == "pressed":
        stops = (
            GradientStop(0.0, theme["gloss_pressed_0"]),
            GradientStop(0.49, theme["gloss_pressed_49"]),
            GradientStop(0.50, theme["gloss_pressed_50"]),
            GradientStop(1.0, theme["gloss_pressed_100"]),
        )
    elif state == "active":
        stops = (
            GradientStop(0.0, theme["gloss_active_0"]),
            GradientStop(0.49, theme["gloss_active_49"]),
            GradientStop(0.50, theme["gloss_active_50"]),
            GradientStop(1.0, theme["gloss_active_100"]),
        )
    else:
        stops = (
            GradientStop(0.0, theme["gloss_0"]),
            GradientStop(0.49, theme["gloss_49"]),
            GradientStop(0.50, theme["gloss_50"]),
            GradientStop(1.0, theme["gloss_100"]),
        )
    return LinearGradient(180.0, list(stops))


def play_orb_gradient(state: str = "normal") -> RadialGradient:
    """WMPL radial play-orb gradient matching theme.slint."""
    if state == "hover":
        return RadialGradient(
            [
                GradientStop(0.0, "#ffffff"),
                GradientStop(0.20, "#8ed0f8"),
                GradientStop(0.48, "#2494e2"),
                GradientStop(0.80, "#0c62a8"),
                GradientStop(1.0, "#084274"),
            ]
        )
    if state == "pressed":
        return RadialGradient(
            [
                GradientStop(0.0, "#b7daf4"),
                GradientStop(0.40, "#0e6aaf"),
                GradientStop(1.0, "#06365f"),
            ]
        )
    return RadialGradient(
        [
            GradientStop(0.0, "#f5fcff"),
            GradientStop(0.18, "#6ec0f2"),
            GradientStop(0.46, "#1a86d4"),
            GradientStop(0.78, "#0a5696"),
            GradientStop(1.0, "#063868"),
        ]
    )


def orb_gloss_primary(theme: dict[str, str]) -> RadialGradient:
    if _is_dark(theme):
        return RadialGradient(
            [
                GradientStop(0.0, "#b7e6ff"),
                GradientStop(0.46, "#1a7ec4"),
                GradientStop(1.0, "#043e6e"),
            ]
        )
    return RadialGradient(
        [
            GradientStop(0.0, "#d7f1ff"),
            GradientStop(0.48, "#1a7ec4"),
            GradientStop(1.0, "#05518c"),
        ]
    )


def orb_gloss_secondary(theme: dict[str, str]) -> RadialGradient:
    if _is_dark(theme):
        return RadialGradient(
            [
                GradientStop(0.0, "#9ec0d2"),
                GradientStop(0.48, "#3a6278"),
                GradientStop(1.0, "#172c3b"),
            ]
        )
    return RadialGradient(
        [
            GradientStop(0.0, "#ffffff"),
            GradientStop(0.55, "#d5e6f2"),
            GradientStop(1.0, "#b7d0e2"),
        ]
    )


def chrome_rim_gradient() -> LinearGradient:
    return LinearGradient(
        180.0,
        [
            GradientStop(0.0, "#ffffff"),
            GradientStop(0.20, "#e6eef4"),
            GradientStop(0.46, "#b7c6d2"),
            GradientStop(0.52, "#7d93a3"),
            GradientStop(0.80, "#d7e2eb"),
            GradientStop(1.0, "#f7fbfe"),
        ],
    )


def chrome_face_gradient(on_dark: bool = False) -> RadialGradient:
    if on_dark:
        return RadialGradient(
            [
                GradientStop(0.0, "#708090"),
                GradientStop(0.50, "#2a3642"),
                GradientStop(1.0, "#10161c"),
            ]
        )
    return RadialGradient(
        [
            GradientStop(0.0, "#ffffff"),
            GradientStop(0.42, "#e6f0f6"),
            GradientStop(1.0, "#c3d3e0"),
        ]
    )


def aero_shaft_gradient(theme: dict[str, str]) -> LinearGradient:
    hi = "#d7ecff" if _is_dark(theme) else "#ffffff"
    a1 = 0.22 if _is_dark(theme) else 0.36
    a2 = 0.16 if _is_dark(theme) else 0.28
    return LinearGradient(
        118.0,
        [
            GradientStop(0.0, hi, 0.0),
            GradientStop(0.08, hi, 0.0),
            GradientStop(0.16, hi, a1),
            GradientStop(0.26, hi, 0.0),
            GradientStop(0.42, hi, 0.0),
            GradientStop(0.52, "#f7fbff", a2),
            GradientStop(0.64, hi, 0.0),
            GradientStop(0.76, hi, 0.0),
            GradientStop(0.86, hi, a1 * 0.72),
            GradientStop(0.96, hi, 0.0),
        ],
    )


def soft_shadow(alpha: float = 0.30, blur: float = 10.0, dy: float = 3.0) -> DropShadow:
    return DropShadow(dx=0.0, dy=dy, blur=blur, hex_color="#000000", alpha=alpha)


# ---------------------------------------------------------------------------
# Reusable UI Component Builders
# ---------------------------------------------------------------------------

def make_panel_card(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    theme: dict[str, str],
    title: str = "",
    radius: float = 4.0,
    border_color: str | None = None,
    fill_color: str | None = None,
    fill_alpha: float = 1.0,
    blur: Blur | None = None,
    shadow: DropShadow | None = None,
) -> Group:
    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            width,
            height,
            fill=fill_color or theme["panel_bg"],
            fill_alpha=fill_alpha,
            stroke=border_color or theme["panel_border"],
            stroke_width=1.0,
            radius=radius,
            blur=blur,
            shadow=shadow,
        ),
        # Subtle top glass edge highlight
        Line(
            f"{name} Highlight",
            radius + 1,
            1.0,
            width - radius - 1,
            1.0,
            stroke=theme["glass_highlight"],
            stroke_width=0.75,
            opacity=0.28 if _is_dark(theme) else 0.75,
        ),
    ]
    if title:
        children.append(
            Text(
                f"{name} Title",
                12,
                10,
                title,
                font_size=13.0,
                color=theme["text_primary"],
                font_weight="SemiBold",
                width=width - 24,
            )
        )
    return Group(name, x, y, children)


def make_rect_button(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    label: str,
    theme: dict[str, str],
    icon_name: str | None = None,
    state: str = "normal",
    accent: bool = False,
    show_label: bool = True,
    link_to: str | None = None,
    font_size: float = 12.0,
    force_accent_blue: bool = False,
) -> Group:
    """Build a RectButton matching studio_shell.slint split-horizon Aero gloss."""
    is_accent_blue = force_accent_blue and (accent or state == "accent")
    is_disabled = state == "disabled"
    opacity = 0.72 if is_disabled else 1.0

    if is_disabled:
        bg: Any = theme["button_face_disabled"]
        border = theme["steel_border"]
        ink = theme["button_fg_disabled"]
    elif is_accent_blue:
        if state == "hover":
            bg = theme["accent_button_face_hover"]
        elif state == "pressed":
            bg = theme["accent_button_face_pressed"]
        else:
            bg = theme["accent_button_face"]
        border = theme["button_border_focus"] if state in ("hover", "pressed") else theme["accent"]
        ink = theme["accent_button_fg"]
    else:
        gloss_state = "normal" if state == "accent" else state
        bg = button_gloss_gradient(theme, gloss_state)
        if state == "hover":
            border = theme["button_border_focus"]
            ink = theme["button_fg_hover"]
        elif state == "pressed":
            border = theme["focus_ring"]
            ink = theme["button_fg_pressed"]
        else:
            border = theme["refraction_border"]
            ink = theme["button_fg"]

    children: list[Any] = [
        Rect(
            f"{name} Face",
            0,
            0,
            width,
            height,
            fill=bg,
            stroke=border,
            stroke_width=1.0,
            radius=4.0,
        ),
        Line(
            f"{name} Gloss Edge",
            4,
            1.0,
            width - 4,
            1.0,
            stroke="#ffffff",
            stroke_width=0.75,
            opacity=0.22 if _is_dark(theme) else 0.75,
        ),
    ]

    icon_size = 14.0
    if icon_name and show_label:
        # Center icon + text block roughly
        est_text_w = min(width - icon_size - 28.0, len(label) * font_size * 0.54)
        total_w = icon_size + 6.0 + est_text_w
        ix = max(8.0, (width - total_w) / 2.0)
        iy = (height - icon_size) / 2.0
        children.append(make_icon(icon_name, ix, iy, size=icon_size, color=ink))
        children.append(
            Text(
                f"{name} Label",
                ix + icon_size + 6.0,
                (height - font_size) / 2.0 + 0.2,
                label,
                font_size=font_size,
                color=ink,
                font_weight="SemiBold" if is_accent_blue else "Regular",
                align="left",
                width=max(20.0, width - (ix + icon_size + 12.0)),
            )
        )
    elif icon_name and not show_label:
        children.append(
            make_icon(
                icon_name,
                (width - icon_size) / 2.0,
                (height - icon_size) / 2.0,
                size=icon_size,
                color=ink,
            )
        )
    else:
        children.append(
            Text(
                f"{name} Label",
                6.0,
                (height - font_size) / 2.0 + 0.2,
                label,
                font_size=font_size,
                color=ink,
                font_weight="SemiBold" if is_accent_blue else "Regular",
                align="center",
                width=max(20.0, width - 12.0),
            )
        )

    return Group(name, x, y, children, opacity=opacity, link_to=link_to)


def make_checkbox(
    name: str,
    x: float,
    y: float,
    label: str,
    theme: dict[str, str],
    checked: bool = False,
    subtitle: str | None = None,
    info_icon: bool = False,
    enabled: bool = True,
    width: float | None = None,
    font_size: float = 12.0,
) -> Group:
    """Build a ControlledCheckBox matching actual Slint rendered warm-cream/tan box."""
    box = 16.0
    children: list[Any] = [
        Rect(
            f"{name} Box",
            0,
            1.5,
            box,
            box,
            fill="#e2cfa8" if checked else theme["input_bg"],
            stroke="#668b9e" if checked else theme["steel_border"],
            stroke_width=1.0,
            radius=4.0,
        ),
    ]
    if checked:
        children.append(
            Path(
                f"{name} Tick",
                2.5,
                4.0,
                "M 1 5 L 4.5 8.5 L 10 1.5",
                width=11.0,
                height=11.0,
                viewbox_w=12.0,
                viewbox_h=12.0,
                stroke="#1b2832",
                stroke_width=2.0,
            )
        )

    label_w = (width - box - 8.0) if width else max(120.0, len(label) * font_size * 0.56 + 12.0)
    children.append(
        Text(
            f"{name} Label",
            box + 8.0,
            1.0,
            label,
            font_size=font_size,
            color=theme["text_primary"] if enabled else theme["text_muted"],
            width=label_w,
        )
    )
    if info_icon:
        ix = box + 8.0 + min(label_w, len(label) * font_size * 0.54 + 6.0)
        children.append(make_icon("info", ix, 2.0, size=14.0, color=theme["text_muted"]))
    if subtitle:
        children.append(
            Text(
                f"{name} Subtitle",
                box + 8.0,
                18.0,
                subtitle,
                font_size=10.5,
                color=theme["text_muted"],
                width=label_w,
            )
        )
    return Group(name, x, y, children, opacity=1.0 if enabled else 0.55)


def make_info_tooltip(
    name: str,
    x: float,
    y: float,
    width: float,
    title: str,
    body: str,
    theme: dict[str, str],
    height: float = 64.0,
    pinned: bool = False,
    blur: Blur | None = None,
) -> Group:
    """Floating SettingInfoIcon tooltip card (opaque — Slint has no backdrop blur)."""
    dark = _is_dark(theme)
    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            width,
            height,
            fill=theme["dialog_bg"],
            fill_alpha=1.0,
            stroke=theme["accent"],
            stroke_width=1.2 if pinned else 1.0,
            radius=4.0,
            shadow=soft_shadow(0.40 if dark else 0.22, 12.0, 4.0),
            blur=blur,
        ),
        Line(
            f"{name} Highlight",
            6,
            1.0,
            width - 6,
            1.0,
            stroke=theme["glass_highlight"],
            stroke_width=0.75,
            opacity=0.35 if dark else 0.85,
        ),
        make_icon("info", 10, 10, size=14.0, color=theme["accent"]),
        Text(
            f"{name} Title",
            30,
            9,
            title,
            font_size=11.5,
            color=theme["text_title"],
            font_weight="SemiBold",
            width=width - (86 if pinned else 40),
        ),
        Text(
            f"{name} Body",
            10,
            28,
            body,
            font_size=10.5,
            color=theme["text_muted"],
            width=width - 20,
            line_height=14.0,
        ),
    ]
    if pinned:
        children.append(
            make_badge(
                f"{name} Pin Badge",
                width - 54,
                7,
                44,
                16,
                "PINNED",
                theme["accent_button_face"],
                theme["accent"],
                theme["accent_button_fg"],
                font_size=8.0,
                bold=True,
                radius=4.0,
            )
        )
    return Group(name, x, y, children)


def make_input_box(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float = 28.0,
    text: str = "",
    placeholder: bool = False,
    theme: dict[str, str] | None = None,
    font_size: float = 12.0,
    monospace: bool = False,
    dropdown: bool = False,
    enabled: bool = True,
    link_to: str | None = None,
) -> Group:
    """Build a recessed LineEdit / ComboBox input matching theme.slint."""
    t = theme or DARK_THEME
    fg = t["input_placeholder"] if placeholder else t["input_fg"]
    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            width,
            height,
            fill=t["input_bg"],
            stroke=t["input_border"],
            stroke_width=1.0,
            radius=4.0,
        ),
        Text(
            f"{name} Text",
            9.0,
            (height - font_size) / 2.0 - 1.0,
            text,
            font_size=font_size,
            color=fg,
            font_family="Consolas" if monospace else "Segoe UI",
            width=max(20.0, width - (32.0 if dropdown else 18.0)),
        ),
    ]
    if dropdown:
        cx = width - 16.0
        cy = height / 2.0
        children.append(
            Path(
                f"{name} Chevron",
                cx - 4.0,
                cy - 2.5,
                "M 0 0 L 4 4 L 8 0",
                width=8.0,
                height=5.0,
                viewbox_w=8.0,
                viewbox_h=5.0,
                stroke=t["text_muted"],
                stroke_width=1.5,
            )
        )
    return Group(name, x, y, children, opacity=1.0 if enabled else 0.55, link_to=link_to)


def make_open_dropdown_menu(
    name: str,
    x: float,
    y: float,
    width: float,
    items: list[str],
    selected_index: int = 0,
    dark: bool = True,
    theme: dict[str, str] | None = None,
    height: float = 28.0,
    row_height: float = 26.0,
    font_size: float = 11.5,
    link_to: str | None = None,
    item_links: list[str | None] | None = None,
) -> Group:
    """Open ComboBox trigger (chevron-up) + floating frosted popup list."""
    t = theme if theme is not None else (DARK_THEME if dark else LIGHT_THEME)
    is_dark = _is_dark(t)
    safe_idx = max(0, min(len(items) - 1, selected_index)) if items else 0
    selected_label = items[safe_idx] if items else "—"

    children: list[Any] = [
        # Open trigger with focus ring + chevron-up
        Rect(
            f"{name} Trigger BG",
            0,
            0,
            width,
            height,
            fill=t["input_bg"],
            stroke=t["accent"],
            stroke_width=1.4,
            radius=4.0,
        ),
        Text(
            f"{name} Trigger Text",
            9.0,
            (height - font_size) / 2.0 - 1.0,
            selected_label,
            font_size=font_size,
            color=t["input_fg"],
            font_weight="SemiBold",
            width=max(20.0, width - 32.0),
        ),
        Path(
            f"{name} Chevron Up",
            width - 20.0,
            height / 2.0 - 2.5,
            "M 0 4 L 4 0 L 8 4",
            width=8.0,
            height=5.0,
            viewbox_w=8.0,
            viewbox_h=5.0,
            stroke=t["accent"],
            stroke_width=1.6,
        ),
    ]

    # Floating frosted popup menu list
    pad_y = 4.0
    popup_y = height + 4.0
    popup_h = max(row_height, len(items) * row_height + pad_y * 2.0)
    children.append(
        Rect(
            f"{name} Popup BG",
            0,
            popup_y,
            width,
            popup_h,
            fill=t["dialog_bg"],
            fill_alpha=1.0,
            stroke=t["refraction_border"],
            stroke_width=1.1,
            radius=4.0,
            shadow=soft_shadow(0.46 if is_dark else 0.24, 16.0, 6.0),
            blur=None,
        )
    )
    children.append(
        Line(
            f"{name} Popup Gloss",
            6.0,
            popup_y + 1.0,
            width - 6.0,
            popup_y + 1.0,
            stroke=t["glass_highlight"],
            stroke_width=0.75,
            opacity=0.38 if is_dark else 0.85,
        )
    )

    for idx, label in enumerate(items):
        ry = popup_y + pad_y + idx * row_height
        is_sel = idx == safe_idx
        row_link = item_links[idx] if (item_links is not None and idx < len(item_links)) else None
        row_children: list[Any] = []
        if is_sel:
            row_children.append(
                Rect(
                    f"{name} Row {idx} Sel",
                    4.0,
                    ry + 1.0,
                    width - 8.0,
                    row_height - 2.0,
                    fill=t["list_selected"],
                    stroke=t["accent"],
                    stroke_width=0.8,
                    radius=3.0,
                )
            )
            row_children.append(
                Path(
                    f"{name} Row {idx} Check",
                    width - 21.0,
                    ry + (row_height - 10.0) / 2.0,
                    "M 1 5.5 L 4 8.5 L 9.5 1.5",
                    width=10.5,
                    height=10.5,
                    viewbox_w=11.0,
                    viewbox_h=11.0,
                    stroke=t["accent"],
                    stroke_width=1.8,
                )
            )
        elif row_link:
            # Subtle hit target rect so XD makes the entire row clickable
            row_children.append(
                Rect(
                    f"{name} Row {idx} Hit",
                    4.0,
                    ry + 1.0,
                    width - 8.0,
                    row_height - 2.0,
                    fill=t["dialog_bg"],
                    fill_alpha=0.01,
                    radius=3.0,
                )
            )
        row_children.append(
            Text(
                f"{name} Row {idx} Label",
                11.0,
                ry + (row_height - font_size) / 2.0 - 1.0,
                label,
                font_size=font_size,
                color=t["list_selected_fg"] if is_sel else t["text_primary"],
                font_weight="SemiBold" if is_sel else "Regular",
                width=max(20.0, width - (36.0 if is_sel else 20.0)),
            )
        )
        if row_link:
            children.append(Group(f"{name} Row {idx}", 0, 0, row_children, link_to=row_link))
        else:
            children.extend(row_children)
        if idx < len(items) - 1 and not is_sel and idx + 1 != safe_idx:
            children.append(
                Line(
                    f"{name} Row {idx} Sep",
                    10.0,
                    ry + row_height,
                    width - 10.0,
                    ry + row_height,
                    stroke=t["steel_border"],
                    stroke_width=0.5,
                    opacity=0.25,
                )
            )

    return Group(name, x, y, children, link_to=link_to)


def make_slider(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    value_norm: float,
    theme: dict[str, str],
    vertical: bool = False,
    fill_color: str | None = None,
    thumb_size: float = 13.0,
    groove_thickness: float = 5.0,
    enabled: bool = True,
) -> Group:
    """Build a DragSlider (horizontal or vertical EQ band)."""
    ratio = max(0.0, min(1.0, value_norm))
    fc = fill_color or theme["accent"]
    pad = 7.0
    children: list[Any] = []
    if vertical:
        track_h = max(4.0, height - 2.0 * pad)
        gx = (width - groove_thickness) / 2.0
        fill_h = track_h * ratio
        ty = pad + track_h * (1.0 - ratio)
        children.extend(
            [
                Rect(
                    f"{name} Groove",
                    gx,
                    pad,
                    groove_thickness,
                    track_h,
                    fill=theme["input_bg"],
                    stroke=theme["steel_border"],
                    stroke_width=1.0,
                    radius=groove_thickness / 2.0,
                ),
                Rect(
                    f"{name} Fill",
                    gx,
                    ty,
                    groove_thickness,
                    max(2.0, fill_h),
                    fill=fc if enabled else theme["steel_border"],
                    radius=groove_thickness / 2.0,
                ),
                Circle(
                    f"{name} Thumb",
                    width / 2.0,
                    ty,
                    thumb_size / 2.0,
                    fill=theme["button_face"] if enabled else theme["steel_border"],
                    stroke=fc if enabled else theme["steel_border"],
                    stroke_width=1.4,
                ),
            ]
        )
    else:
        track_w = max(4.0, width - 2.0 * pad)
        gy = (height - groove_thickness) / 2.0
        tx = pad + track_w * ratio
        children.extend(
            [
                Rect(
                    f"{name} Groove",
                    pad,
                    gy,
                    track_w,
                    groove_thickness,
                    fill=theme["input_bg"],
                    stroke=theme["steel_border"],
                    stroke_width=1.0,
                    radius=groove_thickness / 2.0,
                ),
                Rect(
                    f"{name} Fill",
                    pad,
                    gy,
                    max(2.0, track_w * ratio),
                    groove_thickness,
                    fill=fc if enabled else theme["steel_border"],
                    radius=groove_thickness / 2.0,
                ),
                Circle(
                    f"{name} Thumb",
                    tx,
                    height / 2.0,
                    thumb_size / 2.0,
                    fill=theme["transport_thumb"] if enabled else theme["steel_border"],
                    stroke=fc if enabled else theme["steel_border"],
                    stroke_width=1.4,
                ),
            ]
        )
    return Group(name, x, y, children, opacity=1.0 if enabled else 0.55)


def make_transport_orb(
    name: str,
    cx: float,
    cy: float,
    side: float,
    icon_name: str,
    theme: dict[str, str],
    accent: bool = False,
    engaged: bool = False,
    shell: bool = True,
    on_dark: bool = False,
    square: bool = False,
    badge: str = "",
    link_to: str | None = None,
) -> Group:
    """Build a TransportOrb matching transport_chrome.slint."""
    r = side / 2.0
    lit = accent or engaged
    glyph_ink = (
        (theme["accent_button_fg"] if accent else theme["button_fg"])
        if shell
        else ("#f4fbff" if (lit or on_dark) else theme["transport_ink"])
    )
    children: list[Any] = []
    if shell:
        face = orb_gloss_primary(theme) if lit else orb_gloss_secondary(theme)
        if square:
            children.append(
                Rect(
                    f"{name} Face",
                    0,
                    0,
                    side,
                    side,
                    fill=face,
                    stroke=theme["accent"] if lit else theme["refraction_border"],
                    stroke_width=1.2,
                    radius=5.0,
                    shadow=soft_shadow(0.28, 6.0, 2.0),
                )
            )
        else:
            children.append(
                Circle(
                    f"{name} Face",
                    r,
                    r,
                    r,
                    fill=face,
                    stroke=theme["accent"] if lit else theme["refraction_border"],
                    stroke_width=1.2,
                    shadow=soft_shadow(0.32, 8.0, 2.0),
                )
            )
    else:
        rim = 3.0 if accent else 2.0
        inner_r = r - rim
        face = play_orb_gradient() if lit else chrome_face_gradient(on_dark)
        children.append(
            Circle(
                f"{name} Rim",
                r,
                r,
                r,
                fill=chrome_rim_gradient(),
                stroke="#ffffff" if not on_dark else "#8ea8bc",
                stroke_width=0.9,
                shadow=soft_shadow(0.30, 8.0, 2.0),
            )
        )
        children.append(Circle(f"{name} Face", r, r, inner_r, fill=face))
        # Specular dome highlight
        children.append(
            Rect(
                f"{name} Specular",
                r - inner_r * 0.65,
                rim + inner_r * 0.10,
                inner_r * 1.30,
                inner_r * 0.56,
                fill="#ffffff",
                fill_alpha=0.38 if lit else 0.52,
                radius=inner_r * 0.28,
            )
        )

    icon_sz = side * (0.36 if accent else 0.42)
    optical_x = 1.5 if icon_name == "play" else 0.0
    children.append(
        make_icon(
            icon_name,
            (side - icon_sz) / 2.0 + optical_x,
            (side - icon_sz) / 2.0,
            size=icon_sz,
            color=glyph_ink,
        )
    )
    if badge:
        children.append(
            Text(
                f"{name} Badge",
                side * 0.58,
                side * 0.52,
                badge,
                font_size=max(8.0, side * 0.28),
                color=glyph_ink,
                font_weight="Bold",
            )
        )
    return Group(name, cx - r, cy - r, children, link_to=link_to)


def make_badge(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    text: str,
    fill: str,
    border: str,
    fg: str,
    font_size: float = 10.5,
    bold: bool = True,
    radius: float = 3.0,
) -> Group:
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
                height,
                fill=fill,
                stroke=border,
                stroke_width=1.0,
                radius=radius,
            ),
            Text(
                f"{name} Text",
                4.0,
                (height - font_size) / 2.0 - 1.0,
                text,
                font_size=font_size,
                color=fg,
                font_weight="Bold" if bold else "SemiBold",
                align="center",
                width=max(10.0, width - 8.0),
            ),
        ],
    )


def make_progress_bar(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    progress_norm: float,
    theme: dict[str, str],
    fill_color: str | None = None,
) -> Group:
    ratio = max(0.0, min(1.0, progress_norm))
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Track",
                0,
                0,
                width,
                height,
                fill=theme["list_bg"],
                stroke=theme["list_border"],
                stroke_width=1.0,
                radius=height / 2.0,
            ),
            Rect(
                f"{name} Fill",
                0,
                0,
                max(height, width * ratio),
                height,
                fill=fill_color or theme["accent"],
                radius=height / 2.0,
            ),
        ],
    )


def make_pipeline_stepper(
    name: str,
    x: float,
    y: float,
    width: float,
    stages: list[tuple[str, int]],
    theme: dict[str, str],
    height: float = 24.0,
) -> Group:
    """6-stage EncodePipelineStepper matching album_dialogs.slint.

    state: 0 = pending, 1 = active, 2 = done, 3 = error
    """
    gap = 5.0
    n = max(1, len(stages))
    pill_w = (width - gap * (n - 1)) / n
    children: list[Any] = []
    for idx, (label, state) in enumerate(stages):
        px = idx * (pill_w + gap)
        if state == 1:
            bg, border, fg, prefix, bold = (
                theme["accent_button_face"],
                theme["accent"],
                theme["accent_button_fg"],
                "● ",
                True,
            )
        elif state == 2:
            bg, border, fg, prefix, bold = (
                theme["notice_bg"],
                theme["notice_border"],
                theme["accent"],
                "✓ ",
                True,
            )
        elif state == 3:
            bg, border, fg, prefix, bold = (
                theme["error_bg"],
                theme["error_border"],
                theme["error_fg"],
                "✕ ",
                True,
            )
        else:
            bg, border, fg, prefix, bold = (
                theme["list_bg"],
                theme["steel_border"],
                theme["text_muted"],
                "",
                False,
            )
        children.append(
            make_badge(
                f"{name} Pill {idx + 1}",
                px,
                0,
                pill_w,
                height,
                f"{prefix}{label}",
                bg,
                border,
                fg,
                font_size=10.5,
                bold=bold,
                radius=4.0,
            )
        )
    return Group(name, x, y, children)


DEFAULT_ALBUM_MARKERS: list[tuple[int, str, float, float, str]] = [
    (1, "Overture in Glass", 0.00, 0.09, "00:00"),
    (2, "Cold Harbor Rain", 0.09, 0.21, "04:18"),
    (3, "Echoes of Glass", 0.21, 0.34, "09:56"),
    (4, "Northlight Drift", 0.34, 0.48, "15:34"),
    (5, "Copper Wire", 0.48, 0.60, "21:48"),
    (6, "Quiet Frequency", 0.60, 0.72, "27:05"),
    (7, "Icebreaker Suite", 0.72, 0.86, "32:22"),
    (8, "Closing Signal", 0.86, 1.00, "38:51"),
]


def make_album_scrubber(
    name: str,
    x: float,
    y: float,
    width: float,
    theme: dict[str, str],
    value_norm: float = 0.27,
    is_album_container: bool = True,
    album_mode: bool = True,
    active_track: int = 3,
    total_tracks: int = 8,
    active_summary: str = "Whole-album gapless timeline (click marker to jump)",
    markers: list[tuple[int, str, float, float, str]] | None = None,
    show_hover_bubble: bool = False,
    hover_index: int = 3,
) -> Group:
    """Build Track | Album AlbumTrackScrubber matching album_scrubber.slint."""
    children: list[Any] = []
    rail_y = 0.0
    m_list = markers if markers is not None else DEFAULT_ALBUM_MARKERS

    if is_album_container:
        # Track | Album segmented pill
        seg_w = 114.0
        children.append(
            Rect(
                f"{name} Mode Well",
                0,
                0,
                seg_w,
                22.0,
                fill=theme["input_bg"],
                stroke=theme["refraction_border"],
                stroke_width=1.0,
                radius=4.0,
            )
        )
        track_active = not album_mode
        children.append(
            make_badge(
                f"{name} Track Mode",
                2.0,
                2.0,
                53.0,
                18.0,
                "Track",
                theme["accent_button_face"] if track_active else theme["input_bg"],
                theme["accent_button_face"] if track_active else theme["input_bg"],
                theme["accent_button_fg"] if track_active else theme["button_fg"],
                font_size=10.5,
                bold=track_active,
            )
        )
        children.append(
            make_badge(
                f"{name} Album Mode",
                57.0,
                2.0,
                55.0,
                18.0,
                "Album",
                theme["accent_button_face"] if album_mode else theme["input_bg"],
                theme["accent_button_face"] if album_mode else theme["input_bg"],
                theme["accent_button_fg"] if album_mode else theme["button_fg"],
                font_size=10.5,
                bold=album_mode,
            )
        )
        # Track N / M badge
        children.append(
            make_badge(
                f"{name} Track Badge",
                seg_w + 8.0,
                1.0,
                84.0,
                20.0,
                f"Track {active_track} / {total_tracks}",
                theme["panel_bg"],
                theme["panel_border"],
                theme["accent"],
                font_size=10.5,
                bold=True,
            )
        )
        children.append(
            Text(
                f"{name} Summary",
                seg_w + 102.0,
                4.0,
                active_summary,
                font_size=11.0,
                color=theme["text_muted"],
                width=max(80.0, width - (seg_w + 108.0)),
            )
        )
        rail_y = 26.0

    # Rail groove
    pad = 8.0
    groove_h = 5.0
    rail_h = 22.0
    track_w = max(20.0, width - 2.0 * pad)
    gy = rail_y + (rail_h - groove_h) / 2.0
    ratio = max(0.0, min(1.0, value_norm))

    children.append(
        Rect(
            f"{name} Groove",
            pad,
            gy,
            track_w,
            groove_h,
            fill=theme["input_bg"],
            stroke=theme["panel_border"],
            stroke_width=1.0,
            radius=groove_h / 2.0,
        )
    )

    # Active track highlight span in album mode
    if is_album_container and album_mode:
        for num, _title, s_norm, e_norm, _ts in m_list:
            if num == active_track:
                ax = pad + track_w * s_norm
                aw = max(4.0, track_w * (e_norm - s_norm))
                children.append(
                    Rect(
                        f"{name} Active Span",
                        ax,
                        gy,
                        aw,
                        groove_h,
                        fill=theme["accent"],
                        fill_alpha=0.28,
                        radius=groove_h / 2.0,
                    )
                )

    # Progress fill
    children.append(
        Rect(
            f"{name} Fill",
            pad,
            gy,
            max(3.0, track_w * ratio),
            groove_h,
            fill=theme["accent"],
            radius=groove_h / 2.0,
        )
    )

    # Chapter boundary ticks
    if is_album_container and album_mode:
        for i, (num, title, s_norm, _e_norm, ts) in enumerate(m_list):
            is_act = num == active_track
            is_hov = show_hover_bubble and i == hover_index
            tw = 3.0 if (is_act or is_hov) else 2.0
            th = 16.0 if is_act else (14.0 if is_hov else 11.0)
            tx = pad + track_w * s_norm - tw / 2.0
            ty = rail_y + (rail_h - th) / 2.0
            tcolor = theme["eq_amber"] if is_act else (theme["accent"] if is_hov else theme["text_primary"])
            children.append(
                Rect(
                    f"{name} Tick {num}",
                    tx,
                    ty,
                    tw,
                    th,
                    fill=tcolor,
                    opacity=0.95 if (is_act or is_hov) else 0.78,
                    radius=1.5,
                )
            )
            if is_hov:
                label = f"{num}. {title} ({ts})"
                bw = min(width - 16.0, max(130.0, len(label) * 6.5 + 18.0))
                bx = max(4.0, min(width - bw - 4.0, pad + track_w * s_norm - bw / 2.0))
                by = rail_y - 24.0
                children.append(
                    Rect(
                        f"{name} Hover Bubble",
                        bx,
                        by,
                        bw,
                        21.0,
                        fill=theme["dialog_bg"],
                        stroke=theme["accent"],
                        stroke_width=1.0,
                        radius=4.0,
                        shadow=soft_shadow(0.32, 6.0, 2.0),
                    )
                )
                children.append(
                    Text(
                        f"{name} Hover Label",
                        bx + 8.0,
                        by + 4.0,
                        label,
                        font_size=10.5,
                        color=theme["text_title"],
                        font_weight="SemiBold",
                        width=bw - 16.0,
                    )
                )

    # Playhead thumb
    thumb_x = pad + track_w * ratio
    children.append(
        Circle(
            f"{name} Thumb",
            thumb_x,
            rail_y + rail_h / 2.0,
            6.5,
            fill=theme["transport_thumb"],
            stroke=theme["accent"],
            stroke_width=1.5,
            shadow=soft_shadow(0.25, 4.0, 1.0),
        )
    )
    return Group(name, x, y, children)


DEFAULT_SPECTRUM_BANDS = [42, 68, 86, 94, 78, 64, 72, 58, 49, 63, 52, 38, 29, 22, 16]


def make_spectrum_visualizer(
    name: str,
    x: float,
    y: float,
    width: float,
    height: float,
    theme: dict[str, str],
    bands: list[int] | None = None,
    rms_l: float = 0.72,
    rms_r: float = 0.66,
    audible_label: str = "Audible: 02:14.382 / 05:38.120  ·  60 FPS FFT  ·  WASAPI Shared 48 kHz",
    show_audible: bool = True,
) -> Group:
    """15-band SpectrumVisualiser + stereo RMS bars matching visualizer.slint."""
    vals = bands if bands is not None else DEFAULT_SPECTRUM_BANDS
    pad = 10.0
    header_h = 18.0 if show_audible else 0.0
    meter_h = 9.0
    meter_gap = 8.0
    bars_y = pad + header_h + 4.0
    bars_h = max(24.0, height - bars_y - pad - meter_h - 8.0)

    children: list[Any] = [
        Rect(
            f"{name} Well",
            0,
            0,
            width,
            height,
            fill=theme["visualizer_bg"],
            stroke=theme["spectrum_border"],
            stroke_width=1.0,
            radius=4.0,
        ),
    ]
    if show_audible:
        children.append(
            Text(
                f"{name} Audible",
                pad,
                pad - 1.0,
                audible_label,
                font_size=10.5,
                color="#b7d2e4",
                font_family="Consolas",
                width=width - 2.0 * pad,
            )
        )
    # Subtle horizontal gridlines inside well
    for frac in (0.25, 0.50, 0.75):
        gy = bars_y + bars_h * frac
        children.append(
            Line(
                f"{name} Grid {int(frac * 100)}",
                pad,
                gy,
                width - pad,
                gy,
                stroke="#1d364a",
                stroke_width=0.75,
                opacity=0.65,
            )
        )

    n = len(vals)
    bar_gap = 4.0
    inner_w = width - 2.0 * pad
    bar_w = max(4.0, (inner_w - bar_gap * (n - 1)) / n)
    bar_grad = LinearGradient(
        180.0,
        [
            GradientStop(0.0, theme["spectrum_bar_top"]),
            GradientStop(1.0, theme["spectrum_bar_bottom"]),
        ],
    )
    for i, lv in enumerate(vals):
        frac = max(0.04, min(1.0, lv / 100.0))
        bh = bars_h * frac
        bx = pad + i * (bar_w + bar_gap)
        by = bars_y + bars_h - bh
        children.append(
            Rect(
                f"{name} Bar {i + 1}",
                bx,
                by,
                bar_w,
                bh,
                fill=bar_grad,
                radius=1.5,
            )
        )
        # Peak cap tick
        children.append(
            Rect(
                f"{name} Peak {i + 1}",
                bx,
                max(bars_y, by - 4.0),
                bar_w,
                2.0,
                fill=theme["accent"] if _is_dark(theme) else "#b7e4ff",
                opacity=0.85,
            )
        )

    # Stereo RMS L/R meters
    my = height - pad - meter_h
    half_w = (inner_w - meter_gap) / 2.0
    children.extend(
        [
            Rect(f"{name} RMS L Groove", pad, my, half_w, meter_h, fill=theme["meter_groove"], radius=2.0),
            Rect(
                f"{name} RMS L Fill",
                pad,
                my,
                max(4.0, half_w * max(0.0, min(1.0, rms_l))),
                meter_h,
                fill=theme["rms_l"],
                radius=2.0,
            ),
            Rect(
                f"{name} RMS R Groove",
                pad + half_w + meter_gap,
                my,
                half_w,
                meter_h,
                fill=theme["meter_groove"],
                radius=2.0,
            ),
            Rect(
                f"{name} RMS R Fill",
                pad + half_w + meter_gap,
                my,
                max(4.0, half_w * max(0.0, min(1.0, rms_r))),
                meter_h,
                fill=theme["rms_r"],
                radius=2.0,
            ),
        ]
    )
    return Group(name, x, y, children)


def make_queue_track_row(
    name: str,
    x: float,
    y: float,
    width: float,
    index_label: str,
    badge_text: str,
    file_name: str,
    artist: str,
    length: str,
    theme: dict[str, str],
    codec: str = "",
    is_album_track: bool = False,
    connect_prev: bool = False,
    connect_next: bool = False,
    playing: bool = False,
    selected: bool = False,
    unresolved: bool = False,
    unresolved_badge: str = "",
    show_relink: bool = False,
    row_height: float = 36.0,
    alt_bg: bool = False,
) -> Group:
    """QueueGridRow with drag grip, gapless vertical connector & Single/Album badge."""
    if selected:
        bg = theme["list_selected"]
    elif playing:
        bg = theme["nav_hover"]
    else:
        bg = theme["list_alt_bg"] if alt_bg else theme["table_bg"]

    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            width,
            row_height,
            fill=bg,
            fill_alpha=0.68 if (playing and not selected) else 1.0,
            stroke=theme["nav_selected_border"] if selected else None,
            stroke_width=1.0 if selected else 0.0,
        ),
        Line(
            f"{name} Divider",
            0,
            row_height,
            width,
            row_height,
            stroke=theme["steel_border"],
            stroke_width=0.5,
            opacity=0.45,
        ),
    ]

    # Drag handle (3 horizontal lines)
    for dy in (-4.0, 0.0, 4.0):
        children.append(
            Line(
                f"{name} Grip",
                10,
                row_height / 2.0 + dy,
                20,
                row_height / 2.0 + dy,
                stroke=theme["text_muted"],
                stroke_width=1.4,
                opacity=0.65,
            )
        )

    # Gapless album connector line
    conn_x = 34.0
    if connect_prev:
        children.append(Line(f"{name} Conn Prev", conn_x, 0, conn_x, row_height / 2.0, stroke=theme["accent"], stroke_width=2.5))
    if connect_next:
        children.append(Line(f"{name} Conn Next", conn_x, row_height / 2.0, conn_x, row_height, stroke=theme["accent"], stroke_width=2.5))
    if connect_prev or connect_next:
        children.append(
            Circle(
                f"{name} Conn Node",
                conn_x,
                row_height / 2.0,
                3.8,
                fill=theme["eq_amber"] if playing else theme["accent"],
                stroke=theme["table_bg"],
                stroke_width=1.0,
            )
        )

    dim_opacity = 0.58 if unresolved else 1.0
    idx_txt = f"▶ {index_label}" if playing else index_label
    children.append(
        Text(
            f"{name} Idx",
            48,
            (row_height - 12.0) / 2.0 - 1.0,
            idx_txt,
            font_size=12.0,
            color=theme["eq_amber"] if playing else (theme["text_muted"] if unresolved else theme["text_primary"]),
            font_weight="Bold" if playing else "Regular",
            width=40,
            opacity=dim_opacity,
        )
    )

    # Single vs Album #NN badge
    b_fill = (
        theme["button_face_disabled"]
        if unresolved
        else (theme["accent_button_face"] if is_album_track else theme["panel_bg"])
    )
    b_border = (
        theme["steel_border"]
        if unresolved
        else (theme["accent"] if is_album_track else theme["steel_border"])
    )
    b_fg = (
        theme["button_fg_disabled"]
        if unresolved
        else (theme["accent_button_fg"] if is_album_track else theme["text_muted"])
    )
    children.append(
        make_badge(
            f"{name} Source Badge",
            94,
            (row_height - 20.0) / 2.0,
            84,
            20,
            badge_text,
            b_fill,
            b_border,
            b_fg,
            font_size=10.5,
            bold=is_album_track,
        )
    )

    # Track / File (studio_shell.slint QueueGridRow has NO Codec column)
    track_col_w = max(180.0, width - 468.0)
    children.append(
        Text(
            f"{name} Title",
            190,
            (row_height - 12.0) / 2.0 - 1.0,
            file_name,
            font_size=12.0,
            color=theme["text_muted"] if unresolved else (theme["accent"] if playing else theme["text_primary"]),
            font_weight="SemiBold" if playing else "Regular",
            width=track_col_w,
            opacity=dim_opacity,
        )
    )

    if unresolved and unresolved_badge:
        bx = 190 + track_col_w - 156
        children.append(
            make_badge(
                f"{name} Missing Badge",
                bx,
                (row_height - 20.0) / 2.0,
                80,
                20,
                unresolved_badge,
                theme["warn_bg"],
                theme["warn_border"],
                theme["warn_fg"],
                font_size=10.0,
            )
        )
        if show_relink:
            children.append(
                make_rect_button(
                    f"{name} Relink",
                    bx + 86,
                    (row_height - 22.0) / 2.0,
                    64,
                    22,
                    "Relink...",
                    theme,
                    font_size=10.5,
                )
            )

    # Artist
    artist_x = width - 260.0
    children.append(
        Text(
            f"{name} Artist",
            artist_x,
            (row_height - 12.0) / 2.0 - 1.0,
            artist,
            font_size=12.0,
            color=theme["text_muted"],
            width=174.0,
            opacity=dim_opacity,
        )
    )
    # Length
    children.append(
        Text(
            f"{name} Length",
            width - 74.0,
            (row_height - 12.0) / 2.0 - 1.0,
            length,
            font_size=12.0,
            color=theme["text_primary"] if not unresolved else theme["text_muted"],
            align="right",
            width=60.0,
            opacity=dim_opacity,
        )
    )
    return Group(name, x, y, children)


def make_cover_art_card(
    name: str,
    x: float,
    y: float,
    side: float,
    theme: dict[str, str],
    title: str = "NORTHERN",
    subtitle: str = "HORIZON",
    accent_a: str = "#8ed7ff",
    accent_b: str = "#0763ae",
) -> Group:
    """Crisp vector album cover illustration (aurora / glass disc motif)."""
    cx = side / 2.0
    cy = side / 2.0
    return Group(
        name,
        x,
        y,
        [
            Rect(
                f"{name} Frame",
                0,
                0,
                side,
                side,
                fill=LinearGradient(
                    135.0,
                    [
                        GradientStop(0.0, "#0b2234"),
                        GradientStop(0.55, accent_b),
                        GradientStop(1.0, "#102d42"),
                    ],
                ),
                stroke=theme["panel_border"],
                stroke_width=1.0,
                radius=5.0,
                shadow=soft_shadow(0.32, 8.0, 2.0),
            ),
            Circle(
                f"{name} Halo",
                cx,
                cy * 0.86,
                side * 0.34,
                fill=RadialGradient(
                    [
                        GradientStop(0.0, accent_a, 0.72),
                        GradientStop(0.6, accent_b, 0.25),
                        GradientStop(1.0, "#071019", 0.0),
                    ]
                ),
            ),
            Circle(
                f"{name} Disc",
                cx,
                cy * 0.86,
                side * 0.26,
                fill=None,
                stroke=accent_a,
                stroke_width=1.5,
                opacity=0.80,
            ),
            Circle(
                f"{name} Inner Ring",
                cx,
                cy * 0.86,
                side * 0.14,
                fill=None,
                stroke="#f5fcff",
                stroke_width=0.9,
                opacity=0.55,
            ),
            Path(
                f"{name} Horizon Wave",
                0,
                side * 0.56,
                "M 0 28 C 30 8, 56 44, 88 22 C 110 8, 130 24, 150 14 L 150 64 L 0 64 Z",
                width=side,
                height=side * 0.44,
                viewbox_w=150.0,
                viewbox_h=64.0,
                fill="#071522",
                opacity=0.55,
            ),
            Text(
                f"{name} Title",
                8,
                side - 30,
                title,
                font_size=max(9.0, side * 0.095),
                color="#e4f4ff",
                font_weight="Bold",
                align="center",
                width=side - 16,
            ),
            Text(
                f"{name} Sub",
                8,
                side - 16,
                subtitle,
                font_size=max(7.5, side * 0.072),
                color=accent_a,
                font_weight="SemiBold",
                align="center",
                width=side - 16,
            ),
        ],
    )


def make_transport_dock(
    name: str,
    x: float,
    y: float,
    width: float,
    theme: dict[str, str],
    height: float = 118.0,
    is_album_container: bool = True,
    album_mode: bool = True,
    active_track: int = 3,
    total_tracks: int = 8,
    playing: bool = True,
    shuffle_on: bool = False,
    loop_label: str = "Loop: Off",
    track_status: str = "03. Echoes of Glass — Northern Horizon  ·  7ZLAF v7 Album Container",
    time_label: str = "02:14 / 05:38",
    volume_norm: float = 0.78,
    value_norm: float = 0.27,
    show_hover_bubble: bool = False,
    hover_index: int = 3,
    frosted: bool = False,
    blur_amount: float = 0.0,
) -> Group:
    """Main-window bottom transport dock matching studio_shell.slint (solid — zero backdrop blur)."""
    bg = LinearGradient(
        180.0,
        [
            GradientStop(0.0, theme["toolbar_bg"], 0.90 if frosted else 1.0),
            GradientStop(1.0, theme["sidebar_bg"], 0.92 if frosted else 1.0),
        ],
    )
    dock_blur = (
        Blur(amount=blur_amount, brightness=-4.0 if _is_dark(theme) else 6.0, fill_opacity=0.78, background=True)
        if (frosted and blur_amount > 0.0)
        else None
    )
    children: list[Any] = [
        Rect(
            f"{name} BG",
            0,
            0,
            width,
            height,
            fill=bg,
            fill_alpha=0.90 if frosted else 1.0,
            stroke=theme["panel_border"],
            stroke_width=1.0,
            blur=dock_blur,
        ),
        Line(
            f"{name} Top Sheen",
            0,
            1.0,
            width,
            1.0,
            stroke="#ffffff",
            stroke_width=1.0,
            opacity=0.18 if _is_dark(theme) else 0.70,
        ),
        make_album_scrubber(
            f"{name} Scrubber",
            14,
            7,
            width - 28,
            theme,
            value_norm=value_norm,
            is_album_container=is_album_container,
            album_mode=album_mode,
            active_track=active_track,
            total_tracks=total_tracks,
            show_hover_bubble=show_hover_bubble,
            hover_index=hover_index,
        ),
        Text(
            f"{name} Track Status",
            14,
            56,
            track_status,
            font_size=12.0,
            color=theme["text_primary"],
            font_weight="SemiBold",
            width=width - 140,
        ),
        Text(
            f"{name} Time Label",
            width - 122,
            56,
            time_label,
            font_size=12.0,
            color=theme["text_primary"],
            font_family="Consolas",
            align="right",
            width=108,
        ),
    ]

    # Centered transport cluster
    cy = height - 26.0
    mid = width / 2.0
    children.extend(
        [
            make_rect_button(
                f"{name} Shuffle",
                mid - 208,
                cy - 14,
                92,
                28,
                "Shuffle: On" if shuffle_on else "Shuffle: Off",
                theme,
                accent=shuffle_on,
                font_size=11.0,
            ),
            make_transport_orb(f"{name} Prev", mid - 86, cy, 30, "prev", theme, shell=True),
            make_transport_orb(
                f"{name} PlayPause",
                mid - 38,
                cy,
                42,
                "pause" if playing else "play",
                theme,
                accent=True,
                shell=True,
            ),
            make_transport_orb(f"{name} Stop", mid + 10, cy, 28, "stop", theme, shell=True, square=True),
            make_transport_orb(f"{name} Next", mid + 54, cy, 30, "next", theme, shell=True),
            make_rect_button(
                f"{name} Loop",
                mid + 86,
                cy - 14,
                84,
                28,
                loop_label,
                theme,
                accent=loop_label != "Loop: Off",
                font_size=11.0,
            ),
            # Right-aligned volume
            make_icon("volume", width - 192, cy - 8, size=16.0, color=theme["text_muted"]),
            Text(f"{name} Vol Label", width - 170, cy - 6, "Volume", font_size=11.0, color=theme["text_muted"], width=44),
            make_slider(
                f"{name} Volume",
                width - 124,
                cy - 10,
                110,
                20,
                volume_norm,
                theme,
                fill_color=theme["eq_amber"],
                thumb_size=12.0,
                groove_thickness=4.5,
            ),
        ]
    )
    return Group(name, x, y, children)


# ---------------------------------------------------------------------------
# Full Desktop Shell Builder (188px SidebarNav + Header + Tabs + Dock)
# ---------------------------------------------------------------------------

SIDEBAR_NAV_ITEMS: list[tuple[str, str, str, str]] = [
    ("player", "Music player", "music_player", "01-music-player-dark"),
    ("queue", "Play queue", "play_queue", "03-play-queue"),
    ("cd_ripper", "CD ripper", "cd_ripper", "04-cd-ripper"),
    ("single", "Single track", "single_track", "05-single-track"),
    ("batch", "Batch converter", "batch_converter", "06-batch-converter"),
    ("metadata", "Metadata", "metadata", "07-metadata-editor"),
]

TOP_TABS: list[tuple[str, str, str]] = [
    ("player", "Player", "01-music-player-dark"),
    ("queue", "Queue", "03-play-queue"),
    ("cd_ripper", "CD ripper", "04-cd-ripper"),
    ("single", "Single track", "05-single-track"),
    ("batch", "Batch converter", "06-batch-converter"),
    ("metadata", "Metadata", "07-metadata-editor"),
]


def make_desktop_shell(
    slug: str,
    name: str,
    active_page: str,
    theme: dict[str, str],
    width: float = 1200.0,
    height: float = 800.0,
    category: str = "02 - Desktop Pages",
    version_label: str = "0.0.6.2-b5",
    footer_status: str = "Windows taskbar thumbnail media controls connected.",
    transport_kwargs: dict[str, Any] | None = None,
    show_watermark: bool = False,
    backdrop_blur: float | None = 8.0,
    backdrop_opacity: float | None = None,
    show_art_backdrop: bool = True,
) -> tuple[Artboard, tuple[float, float, float, float]]:
    """Build the 1200x800 (min 860x620) StudioShell chrome matching studio_shell.slint."""
    dark = _is_dark(theme)
    header_h = 46.0
    toolbar_h = 44.0
    sidebar_w = 188.0
    footer_h = 22.0
    dock_h = 118.0
    body_y = header_h + toolbar_h
    dock_y = height - footer_h - dock_h
    body_h = dock_y - body_y
    content_w = max(120.0, width - sidebar_w)

    art_opacity = backdrop_opacity if backdrop_opacity is not None else (0.42 if dark else 0.24)
    art_blur = Blur(amount=backdrop_blur, background=False) if (backdrop_blur is not None and backdrop_blur > 0.0) else None

    children: list[Any] = [
        # Solid window base — never washed by artwork behind header/sidebar/dock
        Rect("Window Base BG", 0, 0, width, height, fill=theme["window_bg"]),
    ]

    if show_art_backdrop:
        # Confine artwork wash strictly to the inner workspace rect (sidebar_w, body_y, content_w, body_h)
        children.append(
            ImageRect(
                "Artwork Backdrop",
                sidebar_w,
                body_y,
                content_w,
                body_h,
                image_path=DEMO_COVER_ART_PATH,
                scale_behavior="cover",
                opacity=art_opacity,
                blur=art_blur,
            )
        )
        children.append(
            Rect(
                "Aero Tint Overlay",
                sidebar_w,
                body_y,
                content_w,
                body_h,
                fill=LinearGradient(
                    180.0,
                    [
                        GradientStop(0.0, theme["content_bg"], 0.38 if dark else 0.55),
                        GradientStop(1.0, theme["window_bg"], 0.50 if dark else 0.68),
                    ],
                ),
            )
        )
    else:
        children.append(
            Rect(
                "Workspace Solid BG",
                sidebar_w,
                body_y,
                content_w,
                body_h,
                fill=theme["content_bg"],
            )
        )

    # Diagonal Aero refraction light shafts confined to inner workspace
    children.append(
        Rect(
            "Aero Backdrop",
            sidebar_w,
            body_y,
            content_w,
            body_h,
            fill=aero_shaft_gradient(theme),
            opacity=0.80,
        )
    )

    if show_watermark:
        wm_side = float(round(min(content_w, body_h) * 0.42))
        wm_cx = sidebar_w + content_w / 2.0
        wm_cy = body_y + body_h / 2.0
        children.append(
            ImageRect(
                "Aero Watermark Logo",
                wm_cx - wm_side / 2.0,
                wm_cy - wm_side / 2.0 - 20.0,
                wm_side,
                wm_side,
                image_path=APP_LOGO_PATH,
                scale_behavior="contain",
                opacity=0.08 if dark else 0.14,
            )
        )

    # Top Header Bar (46px, alignment: start — Settings sits IMMEDIATELY after tagline)
    subtitle_w = min(344.0, max(120.0, width - 348.0))
    settings_x = 222.0 + subtitle_w + 10.0
    header_children: list[Any] = [
        Rect(
            "Header BG",
            0,
            0,
            width,
            header_h,
            fill=theme["header_bg"],
            fill_alpha=1.0,
            stroke=theme["toolbar_border"],
            stroke_width=1.0,
            blur=None,
        ),
        ImageRect(
            "Header App Logo",
            12.0,
            13.0,
            20.0,
            20.0,
            image_path=APP_LOGO_PATH,
            scale_behavior="contain",
            link_to="21a-about-dialog",
        ),
        Text("App Title", 40.0, 15.0, "7ZLAF Studio", font_size=16.0, color=theme["text_title"], font_weight="Bold", width=110),
        Text("App Version", 152.0, 17.2, version_label, font_size=12.0, color=theme["text_muted"], width=68),
        Text(
            "Header Subtitle",
            222.0,
            17.8,
            "Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF ripping",
            font_size=11.0,
            color=theme["text_muted"],
            width=subtitle_w,
        ),
        make_rect_button(
            "Header Settings Btn",
            settings_x,
            8.0,
            102.0,
            30.0,
            "Settings",
            theme,
            icon_name="settings",
            link_to="08-settings-appearance",
        ),
    ]
    children.append(Group("Header Bar", 0, 0, header_children))

    # Top Toolbar / Tab Strip (44px, alignment: start — Mini & Full sit IMMEDIATELY after Metadata)
    tb_children: list[Any] = [
        Rect(
            "Toolbar BG",
            0,
            0,
            width,
            toolbar_h,
            fill=theme["toolbar_bg"],
            fill_alpha=1.0,
            stroke=theme["toolbar_border"],
            stroke_width=1.0,
            blur=None,
        ),
    ]
    tx = 8.0
    for key, label, target in TOP_TABS:
        selected = key == active_page
        tw = max(68.0, len(label) * 7.2 + 22.0)
        tb_children.append(
            Group(
                f"TopTab {label}",
                tx,
                8.0,
                [
                    Rect(
                        f"TopTab {label} BG",
                        0,
                        0,
                        tw,
                        28.0,
                        fill=button_gloss_gradient(theme, "active") if selected else None,
                        stroke=theme["refraction_border"] if selected else None,
                        stroke_width=1.0 if selected else 0.0,
                        radius=4.0,
                    ),
                    Text(
                        f"TopTab {label} Label",
                        4,
                        7.8,
                        label,
                        font_size=12.0,
                        color=theme["text_primary"] if selected else theme["text_muted"],
                        font_weight="Bold" if selected else "Regular",
                        align="center",
                        width=tw - 8.0,
                    ),
                ],
                link_to=None if selected else target,
            )
        )
        tx += tw + 6.0

    tb_children.append(
        make_rect_button(
            "Toolbar Mini Player",
            tx + 4.0,
            7.0,
            108.0,
            30.0,
            "Mini player",
            theme,
            icon_name="mini_player",
            link_to="16a-mini-player-active",
        )
    )
    tb_children.append(
        make_rect_button(
            "Toolbar Full Screen",
            tx + 120.0,
            7.0,
            108.0,
            30.0,
            "Full screen",
            theme,
            icon_name="fullscreen",
            link_to="17-fullscreen-player",
        )
    )
    children.append(Group("Toolbar Tab Strip", 0, header_h, tb_children))

    # Left SidebarNav (188px, solid — zero backdrop blur)
    sb_children: list[Any] = [
        Rect(
            "Sidebar BG",
            0,
            0,
            sidebar_w,
            body_h,
            fill=theme["sidebar_bg"],
            fill_alpha=1.0,
            stroke=theme["toolbar_border"],
            stroke_width=1.0,
            blur=None,
        ),
    ]
    sy = 10.0
    for key, label, icon_name, target in SIDEBAR_NAV_ITEMS:
        sel = key == active_page
        sb_children.append(
            Group(
                f"SidebarNav {label}",
                8,
                sy,
                [
                    Rect(
                        f"Nav {label} BG",
                        0,
                        0,
                        sidebar_w - 16,
                        34,
                        fill=theme["nav_selected"] if sel else None,
                        stroke=theme["nav_selected_border"] if sel else None,
                        stroke_width=1.0 if sel else 0.0,
                        radius=4.0,
                    ),
                    make_icon(icon_name, 10, 9, size=16.0, color=theme["text_primary"]),
                    Text(
                        f"Nav {label} Label",
                        34,
                        9.8,
                        label,
                        font_size=13.0,
                        color=theme["text_primary"],
                        font_weight="SemiBold" if sel else "Regular",
                        width=sidebar_w - 56,
                    ),
                ],
                link_to=None if sel else target,
            )
        )
        sy += 38.0

    # Sidebar notice card pinned near bottom (matches studio_shell.slint:2218-2240)
    note_h = 104.0
    note_y = body_h - note_h - 10.0
    sb_children.append(
        Group(
            "Sidebar Note Card",
            8,
            note_y,
            [
                Rect(
                    "Sidebar Note BG",
                    0,
                    0,
                    sidebar_w - 16,
                    note_h,
                    fill=theme["notice_bg"],
                    stroke=theme["notice_border"],
                    stroke_width=1.0,
                    radius=4.0,
                ),
                Text(
                    "Sidebar Note Text",
                    10,
                    12,
                    "Native C11/C++23 build\nPlayback, direct CD,\nCTDB verify/repair,\nconversion, metadata copy\nand diagnostics connected.",
                    font_size=10.0,
                    color=theme["text_muted"],
                    width=sidebar_w - 36,
                    line_height=15.0,
                ),
            ],
        )
    )
    children.append(Group("Sidebar Navigation", 0, body_y, sb_children))

    # Bottom transport dock
    t_kwargs = dict(transport_kwargs or {})
    children.append(make_transport_dock("Transport Dock", 0, dock_y, width, theme, height=dock_h, **t_kwargs))

    # Footer status strip (22px)
    children.append(
        Group(
            "Footer Status Bar",
            0,
            height - footer_h,
            [
                Rect("Footer BG", 0, 0, width, footer_h, fill=theme["notice_bg"], stroke=theme["panel_border"], stroke_width=1.0),
                Text("Footer Status", 12, 4, footer_status, font_size=10.5, color=theme["text_muted"], width=width - 24),
            ],
        )
    )

    artboard = Artboard(
        slug=slug,
        name=name,
        width=width,
        height=height,
        fill=theme["content_bg"],
        children=children,
        category=category,
    )
    return artboard, (sidebar_w, body_y, width - sidebar_w, body_h)


# ---------------------------------------------------------------------------
# Desktop UI Kit Document Asset Builders (Character Styles, Gradients, Symbols)
# ---------------------------------------------------------------------------

def build_desktop_character_styles() -> list[CharacterStyle]:
    """Return 14 named Slint desktop character styles (platform default sans + Consolas)."""
    return [
        CharacterStyle("Slint Default (Win Segoe UI) — Page Heading 18pt Bold", "Segoe UI", "Bold", 18.0, DARK_THEME["text_primary"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Dialog Title 16pt Bold", "Segoe UI", "Bold", 16.0, DARK_THEME["text_title"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Header Bar 16pt Bold", "Segoe UI", "Bold", 16.0, DARK_THEME["text_title"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Section Heading 14pt Semibold", "Segoe UI", "SemiBold", 14.0, DARK_THEME["text_primary"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Card Title 13pt Semibold", "Segoe UI", "SemiBold", 13.0, DARK_THEME["text_primary"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Body Primary 12pt Regular", "Segoe UI", "Regular", 12.0, DARK_THEME["text_primary"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Control Label 12pt Regular", "Segoe UI", "Regular", 12.0, DARK_THEME["text_primary"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Muted Caption 11pt Regular", "Segoe UI", "Regular", 11.0, DARK_THEME["text_muted"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Badge 10.5pt Bold", "Segoe UI", "Bold", 10.5, DARK_THEME["accent_button_fg"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Accent Link 12pt Semibold", "Segoe UI", "SemiBold", 12.0, DARK_THEME["link"], underline=True),
        CharacterStyle("Slint Monospace (Consolas) — Telemetry 11pt Regular", "Consolas", "Regular", 11.0, DARK_THEME["input_fg"]),
        CharacterStyle("Slint Monospace (Consolas) — Timecode 12pt Bold", "Consolas", "Bold", 12.0, DARK_THEME["eq_amber"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Light Page Heading 18pt Bold", "Segoe UI", "Bold", 18.0, LIGHT_THEME["text_primary"]),
        CharacterStyle("Slint Default (Win Segoe UI) — Light Body Primary 12pt Regular", "Segoe UI", "Regular", 12.0, LIGHT_THEME["text_primary"]),
    ]


def build_desktop_gradients() -> list[GradientAsset]:
    """Return 6 named Aero · WMPL · Chrome gradients for Document Assets."""
    return [
        GradientAsset("Aero — Split-Horizon Button Gloss", button_gloss_gradient(DARK_THEME, "normal")),
        GradientAsset("Aero — Split-Horizon Hover Gloss", button_gloss_gradient(DARK_THEME, "hover")),
        GradientAsset("Aero — Active Tab Gloss", button_gloss_gradient(DARK_THEME, "active")),
        GradientAsset("WMPL — Play Orb Radial", play_orb_gradient("normal")),
        GradientAsset("Chrome — Metallic Orb Rim", chrome_rim_gradient()),
        GradientAsset("Aero — Diagonal Refraction Shafts", aero_shaft_gradient(DARK_THEME)),
    ]


def _make_infobar_banner(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    title: str,
    body: str,
    bg: str,
    border: str,
    fg: str,
    icon_name: str = "info",
) -> Group:
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} BG", 0, 0, w, h, fill=bg, stroke=border, stroke_width=1.0, radius=4.0),
            Rect(f"{name} Accent", 0, 0, 4.0, h, fill=border, radius=2.0),
            make_icon(icon_name, 14, (h - 14.0) / 2.0, size=14.0, color=fg),
            Text(f"{name} Title", 36, (h - 11.5) / 2.0, title, font_size=11.5, color=fg, font_weight="Bold", width=116),
            Text(f"{name} Body", 156, (h - 11.0) / 2.0, body, font_size=11.0, color=DARK_THEME["text_primary"], width=max(40.0, w - 172)),
        ],
    )


def build_desktop_ui_kit_components() -> list[ComponentDef]:
    """Return 20 reusable Adobe XD Master Components / Symbols matching real Slint app."""
    t = DARK_THEME

    # 10-band mini EQ bars inside component symbol ("Equalizer" + "Flat" only — no RBJ/Preset)
    eq_children: list[Any] = [
        Rect("EQ Sym BG", 0, 0, 380, 168, fill=t["panel_bg"], stroke=t["panel_border"], stroke_width=1.0, radius=4.0),
        make_icon("equalizer", 12, 10, size=14.0, color=t["eq_amber"]),
        Text("EQ Sym Title", 32, 10, "Equalizer", font_size=12.0, color=t["text_primary"], font_weight="SemiBold", width=220),
        make_rect_button("EQ Sym Flat", 316, 7, 52, 24, "Flat", t, font_size=10.5),
    ]
    for i, (cap, val) in enumerate([("31", 0.58), ("62", 0.66), ("125", 0.54), ("250", 0.46), ("500", 0.50), ("1k", 0.52), ("2k", 0.62), ("4k", 0.68), ("8k", 0.60), ("16k", 0.55)]):
        bx = 14.0 + i * 35.2
        eq_children.append(make_slider(f"EQ Sym S{i}", bx + 6, 38, 22, 102, val, t, vertical=True, fill_color=t["eq_amber"], thumb_size=10.0, groove_thickness=3.5))
        eq_children.append(Text(f"EQ Sym L{i}", bx, 146, cap, font_size=8.5, color=t["text_muted"], align="center", width=34))

    return [
        ComponentDef(
            slug="sym-win11-window-header",
            name="Win11 — Window Header Bar",
            width=1200.0,
            height=46.0,
            category="Shell & Chrome",
            children=[
                Rect("Hdr Sym BG", 0, 0, 1200, 46, fill=t["header_bg"], fill_alpha=1.0, stroke=t["toolbar_border"], stroke_width=1.0, blur=None),
                ImageRect("Hdr Sym Logo", 12, 13, 20, 20, image_path=APP_LOGO_PATH, scale_behavior="contain"),
                Text("Hdr Sym Title", 40, 15.0, "7ZLAF Studio", font_size=16.0, color=t["text_title"], font_weight="Bold", width=110),
                Text("Hdr Sym Ver", 152, 17.2, "0.0.6.2-b5", font_size=12.0, color=t["text_muted"], width=68),
                Text("Hdr Sym Sub", 222, 17.8, "Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF ripping", font_size=11.0, color=t["text_muted"], width=344),
                make_rect_button("Hdr Sym Settings", 576, 8, 102, 30, "Settings", t, icon_name="settings"),
            ],
        ),
        ComponentDef(
            slug="sym-win11-command-tab-bar",
            name="Win11 — Command & Tab Bar",
            width=1200.0,
            height=44.0,
            category="Shell & Chrome",
            children=[
                Rect("Cmd Sym BG", 0, 0, 1200, 44, fill=t["toolbar_bg"], fill_alpha=1.0, stroke=t["toolbar_border"], stroke_width=1.0, blur=None),
                Rect("Cmd Sym Active", 8, 8, 68, 28, fill=button_gloss_gradient(t, "active"), stroke=t["refraction_border"], stroke_width=1.0, radius=4.0),
                Text("Cmd Sym T1", 12, 15.8, "Player", font_size=12.0, color=t["text_primary"], font_weight="Bold", align="center", width=60),
                Text("Cmd Sym T2", 82, 15.8, "Queue", font_size=12.0, color=t["text_muted"], align="center", width=60),
                Text("Cmd Sym T3", 150, 15.8, "CD ripper", font_size=12.0, color=t["text_muted"], align="center", width=76),
                Text("Cmd Sym T4", 232, 15.8, "Single track", font_size=12.0, color=t["text_muted"], align="center", width=88),
                Text("Cmd Sym T5", 326, 15.8, "Batch converter", font_size=12.0, color=t["text_muted"], align="center", width=110),
                Text("Cmd Sym T6", 442, 15.8, "Metadata", font_size=12.0, color=t["text_muted"], align="center", width=76),
                make_rect_button("Cmd Sym Mini", 528, 7, 108, 30, "Mini player", t, icon_name="mini_player"),
                make_rect_button("Cmd Sym Full", 644, 7, 108, 30, "Full screen", t, icon_name="fullscreen"),
            ],
        ),
        ComponentDef(
            slug="sym-win11-nav-active",
            name="Win11 — NavigationView Item (Active)",
            width=176.0,
            height=36.0,
            category="Navigation",
            children=[
                Rect("NavA Sym BG", 0, 0, 176, 36, fill=t["nav_selected"], stroke=t["nav_selected_border"], stroke_width=1.0, radius=4.0),
                Rect("NavA Sym Pill", 2, 9, 3, 18, fill=t["accent"], radius=1.5),
                make_icon("music_player", 12, 10, size=16.0, color=t["text_primary"]),
                Text("NavA Sym Label", 36, 10.8, "Music player", font_size=12.0, color=t["text_primary"], font_weight="SemiBold", width=130),
            ],
            states=[
                ComponentStateDef(
                    slug="hover",
                    name="Hover State",
                    trigger="hover",
                    transition="auto-animate",
                    duration=0.16,
                    easing="ease-out",
                    children=[
                        Rect("NavA Sym BG", 0, 0, 176, 36, fill=t["button_face_hover"], stroke=t["accent"], stroke_width=1.2, radius=4.0),
                        Rect("NavA Sym Pill", 2, 7, 3, 22, fill=t["text_title"], radius=1.5),
                        make_icon("music_player", 12, 10, size=16.0, color=t["text_title"]),
                        Text("NavA Sym Label", 36, 10.8, "Music player", font_size=12.0, color=t["text_title"], font_weight="SemiBold", width=130),
                    ],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-nav-rest",
            name="Win11 — NavigationView Item (Rest)",
            width=176.0,
            height=36.0,
            category="Navigation",
            children=[
                Rect("NavR Sym BG", 0, 0, 176, 36, fill=t["sidebar_bg"], stroke=None, stroke_width=0.0, radius=4.0),
                make_icon("play_queue", 12, 10, size=16.0, color=t["text_muted"]),
                Text("NavR Sym Label", 36, 10.8, "Play queue", font_size=12.0, color=t["text_muted"], width=130),
            ],
            states=[
                ComponentStateDef(
                    slug="hover",
                    name="Hover State",
                    trigger="hover",
                    transition="auto-animate",
                    duration=0.16,
                    easing="ease-out",
                    children=[
                        Rect("NavR Sym BG", 0, 0, 176, 36, fill=t["nav_hover"], stroke=t["refraction_border"], stroke_width=0.9, radius=4.0),
                        make_icon("play_queue", 12, 10, size=16.0, color=t["text_primary"]),
                        Text("NavR Sym Label", 36, 10.8, "Play queue", font_size=12.0, color=t["text_primary"], width=130),
                    ],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-btn-accent",
            name="Win11 — Primary Aero Button",
            width=140.0,
            height=30.0,
            category="Controls",
            children=[make_rect_button("BtnA Sym", 0, 0, 140, 30, "Primary", t, icon_name="play", accent=True, state="normal")],
            states=[
                ComponentStateDef(
                    slug="hover",
                    name="Hover State",
                    trigger="hover",
                    transition="auto-animate",
                    duration=0.16,
                    easing="ease-out",
                    children=[make_rect_button("BtnA Sym", 0, 0, 140, 30, "Primary", t, icon_name="play", accent=True, state="hover")],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-btn-standard",
            name="Win11 — Standard Aero Button",
            width=140.0,
            height=30.0,
            category="Controls",
            children=[make_rect_button("BtnS Sym", 0, 0, 140, 30, "Action", t, icon_name="plus", state="normal")],
            states=[
                ComponentStateDef(
                    slug="hover",
                    name="Hover State",
                    trigger="hover",
                    transition="auto-animate",
                    duration=0.16,
                    easing="ease-out",
                    children=[make_rect_button("BtnS Sym", 0, 0, 140, 30, "Action", t, icon_name="plus", state="hover")],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-btn-disabled",
            name="Win11 — Disabled Button",
            width=140.0,
            height=30.0,
            category="Controls",
            children=[make_rect_button("BtnD Sym", 0, 0, 140, 30, "Disabled", t, icon_name="plus", state="disabled")],
        ),
        ComponentDef(
            slug="sym-win11-cb-checked",
            name="Win11 — CheckBox (Checked)",
            width=220.0,
            height=24.0,
            category="Controls",
            children=[make_checkbox("CBC Sym", 0, 2, "Verify SHA-256 round-trip", t, checked=True, width=220)],
            states=[
                ComponentStateDef(
                    slug="unchecked",
                    name="Unchecked State",
                    trigger="tap",
                    return_trigger="tap",
                    transition="auto-animate",
                    duration=0.18,
                    easing="ease-out",
                    children=[make_checkbox("CBC Sym", 0, 2, "Verify SHA-256 round-trip", t, checked=False, width=220)],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-cb-unchecked",
            name="Win11 — CheckBox (Unchecked)",
            width=220.0,
            height=24.0,
            category="Controls",
            children=[make_checkbox("CBU Sym", 0, 2, "Export sidecar cover.jpg", t, checked=False, width=220)],
            states=[
                ComponentStateDef(
                    slug="checked",
                    name="Checked State",
                    trigger="tap",
                    return_trigger="tap",
                    transition="auto-animate",
                    duration=0.18,
                    easing="ease-out",
                    children=[make_checkbox("CBU Sym", 0, 2, "Export sidecar cover.jpg", t, checked=True, width=220)],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-combobox-closed",
            name="Win11 — ComboBox (Closed)",
            width=220.0,
            height=28.0,
            category="Inputs",
            children=[make_input_box("CBX Sym", 0, 0, 220, 28, "MusicBrainz + CAA", theme=t, dropdown=True)],
            states=[
                ComponentStateDef(
                    slug="hover-focus",
                    name="Hover Focus State",
                    trigger="hover",
                    transition="auto-animate",
                    duration=0.16,
                    easing="ease-out",
                    children=[
                        Group(
                            "CBX Sym",
                            0,
                            0,
                            [
                                Rect("CBX Sym BG", 0, 0, 220, 28, fill=t["input_bg"], stroke=t["accent"], stroke_width=1.4, radius=4.0),
                                Text("CBX Sym Text", 9.0, 7.0, "MusicBrainz + CAA", font_size=12.0, color=t["text_title"], width=188.0),
                                Path("CBX Sym Chevron", 200.0, 11.5, "M 0 0 L 4 4 L 8 0", width=8.0, height=5.0, viewbox_w=8.0, viewbox_h=5.0, stroke=t["accent"], stroke_width=1.6),
                            ],
                        )
                    ],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-menuflyout-open",
            name="Win11 — MenuFlyout (Open)",
            width=240.0,
            height=140.0,
            category="Inputs",
            children=[
                make_open_dropdown_menu(
                    "Flyout Sym",
                    0,
                    0,
                    240,
                    ["Open Audio File...", "Open Folder...", "Rip Optical CD...", "Settings..."],
                    selected_index=0,
                    dark=True,
                    row_height=25.0,
                    font_size=11.0,
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-frosted-panelcard",
            name="Win11 — PanelCard",
            width=320.0,
            height=120.0,
            category="Containers",
            children=[
                make_panel_card(
                    "Card Sym",
                    0,
                    0,
                    320,
                    120,
                    t,
                    title="PanelCard",
                    radius=4.0,
                    fill_alpha=1.0,
                    blur=None,
                ),
                Text("Card Sym Body", 12, 42, "Solid Theme.panel-bg · 4 px radius · refraction rim", font_size=11.0, color=t["text_muted"], width=296),
            ],
            states=[
                ComponentStateDef(
                    slug="hover-elevation",
                    name="Hover Elevation State",
                    trigger="hover",
                    transition="auto-animate",
                    duration=0.20,
                    easing="ease-out",
                    children=[
                        make_panel_card(
                            "Card Sym",
                            0,
                            0,
                            320,
                            120,
                            t,
                            title="PanelCard",
                            radius=4.0,
                            border_color=t["accent"],
                            fill_alpha=1.0,
                            blur=None,
                            shadow=soft_shadow(0.38, 14.0, 5.0),
                        ),
                        Text("Card Sym Body", 12, 42, "Highlighted border · Elevated hover rim", font_size=11.0, color=t["text_primary"], width=296),
                    ],
                )
            ],
        ),
        ComponentDef(
            slug="sym-win11-infobar-set",
            name="Win11 — InfoBar (Notice·Warn·Error)",
            width=460.0,
            height=132.0,
            category="Feedback",
            children=[
                _make_infobar_banner("IB OK Sym", 0, 0, 460, 38, "Notice", "SHA-256 verified · 0 C2 errors.", t["notice_bg"], t["notice_border"], t["accent"]),
                _make_infobar_banner("IB Warn Sym", 0, 47, 460, 38, "Warning", "1 queued track missing on disk.", t["warn_bg"], t["warn_border"], t["warn_fg"]),
                _make_infobar_banner("IB Err Sym", 0, 94, 460, 38, "Error", "Optical drive disconnected mid-rip.", t["error_bg"], t["error_border"], t["error_fg"]),
            ],
        ),
        ComponentDef(
            slug="sym-win11-settinginfo-tooltip",
            name="Win11 — SettingInfo Flyout Tooltip",
            width=300.0,
            height=68.0,
            category="Feedback",
            children=[
                make_info_tooltip(
                    "Tip Sym",
                    0,
                    0,
                    300,
                    "SettingInfoIcon (#69 Option B)",
                    "Hover previews; click·Enter·Space pins open.",
                    t,
                    height=68.0,
                    pinned=True,
                )
            ],
        ),
        ComponentDef(
            slug="sym-studio-transport-cluster",
            name="Studio — Transport Play Orb Cluster",
            width=220.0,
            height=52.0,
            category="Studio",
            children=[
                make_transport_orb("Orb Sym Prev", 30, 26, 32, "prev", t, shell=True),
                make_transport_orb("Orb Sym Play", 82, 26, 46, "pause", t, accent=True, shell=True),
                make_transport_orb("Orb Sym Stop", 132, 26, 30, "stop", t, shell=True, square=True),
                make_transport_orb("Orb Sym Next", 178, 26, 32, "next", t, shell=True),
            ],
            states=[
                ComponentStateDef(
                    slug="paused",
                    name="Paused State",
                    trigger="tap",
                    return_trigger="tap",
                    transition="auto-animate",
                    duration=0.18,
                    easing="ease-out",
                    children=[
                        make_transport_orb("Orb Sym Prev", 30, 26, 32, "prev", t, shell=True),
                        make_transport_orb("Orb Sym Play", 82, 26, 46, "play", t, accent=True, shell=True),
                        make_transport_orb("Orb Sym Stop", 132, 26, 30, "stop", t, shell=True, square=True),
                        make_transport_orb("Orb Sym Next", 178, 26, 32, "next", t, shell=True),
                    ],
                )
            ],
        ),
        ComponentDef(
            slug="sym-studio-album-scrubber",
            name="Studio — Album Scrubber",
            width=600.0,
            height=62.0,
            category="Studio",
            children=[make_album_scrubber("Scrub Sym", 0, 6, 600, t, value_norm=0.28, is_album_container=True, album_mode=True)],
        ),
        ComponentDef(
            slug="sym-studio-visualizer",
            name="Studio — 15-Band Visualizer",
            width=420.0,
            height=160.0,
            category="Studio",
            children=[make_spectrum_visualizer("Viz Sym", 0, 0, 420, 160, t)],
        ),
        ComponentDef(
            slug="sym-studio-equalizer",
            name="Studio — Equalizer",
            width=380.0,
            height=168.0,
            category="Studio",
            children=eq_children,
        ),
        ComponentDef(
            slug="sym-studio-queue-row",
            name="Studio — Queue Track Row",
            width=680.0,
            height=34.0,
            category="Studio",
            children=[
                make_queue_track_row(
                    "QRow Sym",
                    0,
                    0,
                    680,
                    "03",
                    "Album #03",
                    "Echoes of Glass",
                    "Northern Horizon",
                    "05:38",
                    t,
                    is_album_track=True,
                    connect_prev=True,
                    connect_next=True,
                    playing=True,
                    selected=True,
                    row_height=34.0,
                )
            ],
            states=[
                ComponentStateDef(
                    slug="hover-highlight",
                    name="Hover Highlight State",
                    trigger="hover",
                    transition="auto-animate",
                    duration=0.16,
                    easing="ease-out",
                    children=[
                        make_queue_track_row(
                            "QRow Sym",
                            0,
                            0,
                            680,
                            "03",
                            "Album #03",
                            "Echoes of Glass",
                            "Northern Horizon",
                            "05:38",
                            t,
                            is_album_track=True,
                            connect_prev=True,
                            connect_next=True,
                            playing=True,
                            selected=False,
                            row_height=34.0,
                        )
                    ],
                )
            ],
        ),
        ComponentDef(
            slug="sym-studio-credits-row",
            name="Studio — Credits Row",
            width=400.0,
            height=52.0,
            category="Studio",
            children=[
                Rect("Cred Sym BG", 0, 0, 400, 52, fill=t["panel_bg"], stroke=t["panel_border"], stroke_width=1.0, radius=4.0),
                Text("Cred Sym Label", 14, 19.5, "Credits", font_size=12.0, color=t["text_muted"], font_weight="SemiBold", width=56),
                ImageRect("Cred Sym TP", 78, 8, 36, 36, image_path=TENPANDABNM_LOGO_PATH, scale_behavior="contain"),
                Text("Cred Sym TP N", 122, 19.5, "TenPandaBNM", font_size=12.0, color=t["text_primary"], font_weight="SemiBold", width=102),
                ImageRect("Cred Sym AH", 232, 8, 36, 36, image_path=ACEHERCULES_LOGO_PATH, scale_behavior="contain"),
                Text("Cred Sym AH N", 276, 19.5, "AceHercules1196", font_size=12.0, color=t["text_primary"], font_weight="SemiBold", width=116),
            ],
        ),
    ]
