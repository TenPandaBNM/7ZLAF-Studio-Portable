"""Standalone Android/Android Auto UI (15 artboards) and Desktop Platform/CLI Menus (4 artboards).

Exports:
- `build_android_swatches() -> list[ColorSwatch]`
- `build_platform_artboards() -> list[Artboard]` (4 artboards for `7ZLAF-Studio-UI.xd`)
- `build_android_artboards() -> list[Artboard]` (15 self-contained artboards for `7ZLAF-Player-Android-UI.xd`)
- `build_mobile_and_platform_artboards() -> list[Artboard]` (convenience union: platform + android)
"""

from __future__ import annotations

from scripts.xd_export.icons import make_icon
from scripts.xd_export.scene import (
    ANDROID_LOGO_PATH,
    ANDROID_M3_LOGO_PATH,
    APP_LOGO_PATH,
    DEMO_COVER_ART_PATH,
    Artboard,
    Blur,
    CharacterStyle,
    Circle,
    ColorSwatch,
    ComponentDef,
    ComponentStateDef,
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
    Text,
)

CAT_PLATFORM = "05 - Platform Installers & CLI TUI"

CAT_ANDROID_DS = "01 - Android Design System & Blurs"
CAT_ANDROID_PLAYER = "02 - Android Player, Queue & Sheets"
CAT_ANDROID_SETTINGS = "03 - Android Hierarchical Settings & Developer Menus"
CAT_ANDROID_AUTO = "04 - Android Auto Automotive UI"

# Expressive Material 3 Dark palette (from AndroidDesignThemes.kt)
M3_BG = "#121318"
M3_SURFACE = "#1a1c24"
M3_SURFACE_HIGH = "#232630"
M3_SURFACE_VAR = "#2a2b33"
M3_PRIMARY = "#bac3ff"
M3_ON_PRIMARY = "#1b2668"
M3_PRIMARY_CONT = "#333f80"
M3_ON_PRIMARY_CONT = "#dee1ff"
M3_SECONDARY = "#c3c5dd"
M3_SECONDARY_CONT = "#434659"
M3_TERTIARY = "#e6bad7"
M3_TEXT = "#e3e1e9"
M3_TEXT_DIM = "#c6c5d0"
M3_OUTLINE = "#90909a"
M3_OUTLINE_VAR = "#45464f"

# Material You (Monet fallback)
MY_PRIMARY = "#a8c7fa"
MY_CONTAINER = "#0842a0"
MY_BG = "#131316"

# Material 3 Classic (7ZLAF Cyan-Indigo)
M3C_PRIMARY = "#7ad0f0"
M3C_CONTAINER = "#004d64"

# Holo Classic (Heritage)
HOLO_BLUE = "#33b5e5"
HOLO_DARK = "#0099cc"
HOLO_BG = "#0d0d0d"

# OLED Pure Black Developer Mode palette
OLED_BG = "#000000"
OLED_SURFACE = "#0a0a0e"
OLED_SURFACE_HIGH = "#131318"
OLED_BORDER = "#2a2e3d"
OLED_COBALT = "#5c9eff"
OLED_CYAN = "#45e0ff"
OLED_ON_ACCENT = "#001429"
OLED_TEXT = "#f5f7ff"
OLED_TEXT_DIM = "#a9b4cb"

_SPECTRUM_24 = [
    0.42, 0.68, 0.88, 0.96, 0.82, 0.66, 0.78, 0.92,
    0.74, 0.58, 0.69, 0.84, 0.72, 0.56, 0.63, 0.49,
    0.41, 0.53, 0.37, 0.31, 0.24, 0.29, 0.19, 0.14,
]

_EQ_BANDS = [
    ("31", 4.5),
    ("62", 3.5),
    ("125", 2.0),
    ("250", 0.5),
    ("500", -0.5),
    ("1k", 1.5),
    ("2k", 2.5),
    ("4k", 3.0),
    ("8k", 1.5),
    ("16k", 2.5),
]


# ---------------------------------------------------------------------------
# Public Swatches
# ---------------------------------------------------------------------------

def build_android_swatches() -> list[ColorSwatch]:
    """Return authentic Android era-theme, OLED Black, and 7ZLAF accent swatches."""
    return [
        # Material 3 Expressive (Android 16+)
        ColorSwatch("M3 Expressive Background", M3_BG),
        ColorSwatch("M3 Expressive Surface", M3_SURFACE),
        ColorSwatch("M3 Expressive Surface High", M3_SURFACE_HIGH),
        ColorSwatch("M3 Expressive Primary", M3_PRIMARY),
        ColorSwatch("M3 Expressive Primary Container", M3_PRIMARY_CONT),
        ColorSwatch("M3 Expressive On Primary", M3_ON_PRIMARY),
        ColorSwatch("M3 Expressive Tertiary", M3_TERTIARY),
        ColorSwatch("M3 Expressive On Surface", M3_TEXT),
        ColorSwatch("M3 Expressive Outline Variant", M3_OUTLINE_VAR),
        # Material You (Android 12-15 Monet Fallback)
        ColorSwatch("Material You Primary", MY_PRIMARY),
        ColorSwatch("Material You Container", MY_CONTAINER),
        ColorSwatch("Material You Background", MY_BG),
        # 7ZLAF Material 3 Classic & Accents
        ColorSwatch("7ZLAF Cyan Accent", M3C_PRIMARY),
        ColorSwatch("7ZLAF Cyan Container", M3C_CONTAINER),
        ColorSwatch("7ZLAF Cobalt Accent", OLED_COBALT),
        # Holo Classic (Android 4.x Heritage)
        ColorSwatch("Holo Blue Bright", HOLO_BLUE),
        ColorSwatch("Holo Blue Dark", HOLO_DARK),
        ColorSwatch("Holo Dark Background", HOLO_BG),
        # Material 2 / Pie / Oreo accents
        ColorSwatch("Material 2 Blue", "#8ab4f8"),
        ColorSwatch("Android 9 Pie Mint", "#5bb974"),
        ColorSwatch("Oreo Quantum Teal", "#80cbc4"),
        ColorSwatch("Oreo Pink Accent", "#ff80ab"),
        # OLED Pure Black Developer Mode
        ColorSwatch("OLED Pure Black", OLED_BG),
        ColorSwatch("OLED Surface Container", OLED_SURFACE),
        ColorSwatch("OLED Cyan Highlight", OLED_CYAN),
    ]


# ---------------------------------------------------------------------------
# Shared UI Primitives
# ---------------------------------------------------------------------------

def _status_bar(w: float, time_str: str = "9:41", fg: str = M3_TEXT) -> Group:
    return Group(
        name="AndroidStatusBar",
        x=0,
        y=0,
        children=[
            Text("StatusTime", 22, 12, time_str, font_size=12.5, color=fg, font_weight="Semibold"),
            Rect("Sig1", w - 78, 20, 3, 5, fill=fg, radius=1),
            Rect("Sig2", w - 73, 17, 3, 8, fill=fg, radius=1),
            Rect("Sig3", w - 68, 14, 3, 11, fill=fg, radius=1),
            Rect("Sig4", w - 63, 12, 3, 13, fill=fg, radius=1, opacity=0.4),
            Path(
                "WifiIcon",
                w - 54,
                12,
                "M2 9 C6 5 12 5 16 9 M4.5 11.5 C7 9 11 9 13.5 11.5 M9 15 L9 15.2",
                width=14,
                height=13,
                viewbox_w=18,
                viewbox_h=18,
                stroke=fg,
                stroke_width=1.7,
            ),
            Rect("BatBody", w - 34, 14, 18, 10, fill=None, stroke=fg, stroke_width=1.3, radius=2.5),
            Rect("BatFill", w - 32, 16, 12, 6, fill=fg, radius=1.2),
            Rect("BatCap", w - 15, 16.5, 2, 5, fill=fg, radius=0.8),
        ],
    )


def _nav_bar_pill(w: float, h: float, color: str = M3_TEXT) -> Rect:
    return Rect(
        "GestureNavPill",
        (w - 116) / 2,
        h - 14,
        116,
        4,
        fill=color,
        radius=2,
        opacity=0.65,
    )


def _toggle_switch(
    name: str,
    x: float,
    y: float,
    checked: bool,
    on_track: str = M3_PRIMARY,
    on_knob: str = M3_ON_PRIMARY,
    off_track: str = M3_SURFACE_VAR,
    off_knob: str = M3_OUTLINE,
) -> Group:
    track_fill = on_track if checked else off_track
    track_stroke = None if checked else M3_OUTLINE
    knob_x = x + 28 if checked else x + 12
    knob_r = 9.0 if checked else 6.5
    knob_fill = on_knob if checked else off_knob
    return Group(
        name=name,
        x=0,
        y=0,
        children=[
            Rect(
                f"{name}_Track",
                x,
                y,
                42,
                24,
                fill=track_fill,
                stroke=track_stroke,
                stroke_width=1.3,
                radius=12,
            ),
            Circle(f"{name}_Knob", knob_x, y + 12, knob_r, fill=knob_fill),
        ],
    )


def _pill_chip(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    label: str,
    fill: str,
    fg: str,
    stroke: str | None = None,
    stroke_alpha: float = 1.0,
    font_size: float = 11.0,
    font_weight: str = "Semibold",
    radius: float | None = None,
    icon_name: str | None = None,
    icon_size: float = 14.0,
    fill_alpha: float = 1.0,
    blur: Blur | None = None,
    link_to: str | None = None,
) -> Group:
    r = h / 2 if radius is None else radius
    children: list = [
        Rect(
            f"{name}_Bg",
            0,
            0,
            w,
            h,
            fill=fill,
            fill_alpha=fill_alpha,
            stroke=stroke,
            stroke_width=1.0,
            stroke_alpha=stroke_alpha,
            radius=r,
            blur=blur,
        )
    ]
    if icon_name:
        children.append(make_icon(icon_name, 10, (h - icon_size) / 2, size=icon_size, color=fg))
        if label:
            children.append(
                Text(
                    f"{name}_Lbl",
                    10 + icon_size + 5,
                    (h - font_size) / 2 - 1,
                    label,
                    font_size=font_size,
                    color=fg,
                    font_weight=font_weight,
                    align="left",
                    width=max(8.0, w - (16 + icon_size)),
                )
            )
    else:
        children.append(
            Text(
                f"{name}_Lbl",
                0,
                (h - font_size) / 2 - 1,
                label,
                font_size=font_size,
                color=fg,
                font_weight=font_weight,
                align="center",
                width=w,
            )
        )
    return Group(name=name, x=x, y=y, children=children, link_to=link_to)


def _checkbox(
    name: str,
    x: float,
    y: float,
    label: str,
    checked: bool,
    fg: str,
    accent: str,
    border: str,
    font_size: float = 10.6,
    width: float = 520.0,
    disabled: bool = False,
) -> Group:
    op = 0.55 if disabled else 1.0
    children: list = [
        Rect(
            f"{name}_Box",
            0,
            1,
            14,
            14,
            fill=accent if checked else "#ffffff",
            stroke=accent if checked else border,
            stroke_width=1.2,
            radius=3,
        ),
        Text(f"{name}_Lbl", 22, 0, label, font_size=font_size, color=fg, width=width),
    ]
    if checked:
        children.append(
            Path(
                f"{name}_Chk",
                2.0,
                2.5,
                "M1 5 L4.2 8.2 L9.5 1.8",
                width=10,
                height=10,
                viewbox_w=11,
                viewbox_h=10,
                stroke="#ffffff",
                stroke_width=2.0,
            )
        )
    return Group(name=name, x=x, y=y, children=children, opacity=op)


def _album_art_card(
    name: str,
    x: float,
    y: float,
    size: float,
    radius: float = 24.0,
    palette: str = "nebula",
    shadow: DropShadow | None = None,
    use_demo_image: bool = True,
) -> Group:
    if use_demo_image and palette == "nebula":
        children: list = [
            ImageRect(
                f"{name}_Img",
                0,
                0,
                size,
                size,
                image_path=DEMO_COVER_ART_PATH,
                scale_behavior="cover",
                radius=radius,
                shadow=shadow,
                stroke="#ffffff",
                stroke_width=0.9,
            ),
        ]
        if size >= 110:
            children.extend(
                [
                    Rect(
                        f"{name}_Scrim",
                        0,
                        size * 0.62,
                        size,
                        size * 0.38,
                        fill=LinearGradient(
                            180,
                            [
                                GradientStop(0.0, "#000000", 0.0),
                                GradientStop(1.0, "#090c16", 0.72),
                            ],
                        ),
                        radius=(0, 0, radius, radius),
                    ),
                    Text(
                        f"{name}_Tag",
                        14,
                        size - 40,
                        "MASTER EDITION",
                        font_size=max(7.5, size * 0.036),
                        color="#c4d9ff",
                        font_weight="Semibold",
                        opacity=0.92,
                    ),
                    Text(
                        f"{name}_Title",
                        14,
                        size - 25,
                        "NEBULA SESSIONS",
                        font_size=max(9.5, size * 0.052),
                        color="#ffffff",
                        font_weight="Bold",
                    ),
                ]
            )
        return Group(name=name, x=x, y=y, children=children)

    if palette == "oled":
        bg = LinearGradient(
            135,
            [
                GradientStop(0.0, "#09214a"),
                GradientStop(0.48, "#0d3e7a"),
                GradientStop(1.0, "#061529"),
            ],
        )
        glow_a = RadialGradient([GradientStop(0.0, "#45e0ff", 0.55), GradientStop(1.0, "#000000", 0.0)])
        glow_b = RadialGradient([GradientStop(0.0, "#5c9eff", 0.45), GradientStop(1.0, "#000000", 0.0)])
        ring_color = "#7bdfff"
        accent = "#5c9eff"
    elif palette == "amber":
        bg = LinearGradient(
            145,
            [
                GradientStop(0.0, "#3b1d4a"),
                GradientStop(0.55, "#7d3e62"),
                GradientStop(1.0, "#242c5c"),
            ],
        )
        glow_a = RadialGradient([GradientStop(0.0, "#ffb86c", 0.55), GradientStop(1.0, "#3b1d4a", 0.0)])
        glow_b = RadialGradient([GradientStop(0.0, "#7ad0f0", 0.35), GradientStop(1.0, "#242c5c", 0.0)])
        ring_color = "#ffd6a5"
        accent = "#ff9eb5"
    else:
        bg = LinearGradient(
            135,
            [
                GradientStop(0.0, "#1f2a5c"),
                GradientStop(0.5, "#3d3378"),
                GradientStop(1.0, "#163b52"),
            ],
        )
        glow_a = RadialGradient([GradientStop(0.0, "#bac3ff", 0.58), GradientStop(1.0, "#1f2a5c", 0.0)])
        glow_b = RadialGradient([GradientStop(0.0, "#e6bad7", 0.42), GradientStop(1.0, "#3d3378", 0.0)])
        ring_color = "#dee1ff"
        accent = "#7ad0f0"

    cx = size * 0.5
    cy = size * 0.46
    r_outer = size * 0.31
    children = [
        Rect(f"{name}_Base", 0, 0, size, size, fill=bg, radius=radius, shadow=shadow),
        Circle(f"{name}_GlowA", size * 0.32, size * 0.28, size * 0.34, fill=glow_a),
        Circle(f"{name}_GlowB", size * 0.72, size * 0.70, size * 0.32, fill=glow_b),
        Circle(
            f"{name}_Ring1",
            cx,
            cy,
            r_outer,
            fill=None,
            stroke=ring_color,
            stroke_width=max(1.0, size * 0.012),
            opacity=0.42,
        ),
        Circle(
            f"{name}_Ring2",
            cx,
            cy,
            r_outer * 0.72,
            fill=None,
            stroke=accent,
            stroke_width=max(1.0, size * 0.008),
            opacity=0.55,
        ),
        Circle(
            f"{name}_Ring3",
            cx,
            cy,
            r_outer * 0.42,
            fill="#ffffff",
            fill_alpha=0.14,
            stroke=ring_color,
            stroke_width=1.0,
            opacity=0.75,
        ),
        Rect(
            f"{name}_Border",
            0,
            0,
            size,
            size,
            fill=None,
            stroke="#ffffff",
            stroke_width=1.0,
            stroke_alpha=0.22,
            radius=radius,
        ),
    ]
    if size >= 110:
        children.extend(
            [
                Text(
                    f"{name}_Tag",
                    14,
                    size - 40,
                    "MASTER EDITION",
                    font_size=max(7.5, size * 0.036),
                    color=ring_color,
                    font_weight="Semibold",
                    opacity=0.86,
                ),
                Text(
                    f"{name}_Title",
                    14,
                    size - 25,
                    "NEBULA SESSIONS",
                    font_size=max(9.5, size * 0.052),
                    color="#ffffff",
                    font_weight="Bold",
                ),
            ]
        )
    return Group(name=name, x=x, y=y, children=children)


def _blurred_art_backdrop(w: float, h: float, blur_px: float = 16.0, scrim_alpha: float = 0.56) -> list:
    """Root raster album-art backdrop with native XD Object Blur + linear-light readability scrim."""
    return [
        ImageRect(
            "BlurredArtBackdrop",
            -24,
            -24,
            w + 48,
            h + 48,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            blur=Blur(amount=blur_px, brightness=-6.0, fill_opacity=1.0, background=False),
        ),
        Rect(
            "LinearScrim",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                180,
                [
                    GradientStop(0.0, "#10121a", scrim_alpha * 0.78),
                    GradientStop(0.5, "#10121a", scrim_alpha),
                    GradientStop(1.0, "#0d0f16", min(0.92, scrim_alpha + 0.28)),
                ],
            ),
        ),
    ]


def _frosted_rect(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    tint: str = "#1a1c26",
    fill_opacity: float = 0.76,
    blur_amount: float = 18.0,
    stroke: str = "#ffffff",
    stroke_alpha: float = 0.16,
    stroke_width: float = 1.0,
    radius: float | tuple[float, float, float, float] = 20.0,
    shadow: DropShadow | None = None,
) -> Rect:
    """Native Adobe XD Background Blur frosted-glass surface (always non-None fill)."""
    return Rect(
        name,
        x,
        y,
        w,
        h,
        fill=tint,
        fill_alpha=fill_opacity,
        stroke=stroke,
        stroke_width=stroke_width,
        stroke_alpha=stroke_alpha,
        radius=radius,
        shadow=shadow,
        blur=Blur(amount=blur_amount, brightness=2.0, fill_opacity=fill_opacity, background=True),
    )


def _spectrum_bars(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    low_hex: str,
    high_hex: str,
    tick_hex: str,
    bars: list[float] | None = None,
) -> Group:
    vals = bars if bars is not None else _SPECTRUM_24
    n = len(vals)
    gap = 3.0
    bw = (w - gap * (n - 1)) / n
    children: list = []
    for i, amp in enumerate(vals):
        bx = i * (bw + gap)
        children.append(
            Rect(
                f"{name}_Tick_{i:02d}",
                bx,
                h - 2.5,
                bw,
                2.5,
                fill=tick_hex,
                fill_alpha=0.35,
                radius=1.2,
            )
        )
        bh = max(4.0, (h - 6.0) * amp)
        col = LinearGradient(180, [GradientStop(0.0, high_hex), GradientStop(1.0, low_hex)])
        children.append(
            Rect(
                f"{name}_Bar_{i:02d}",
                bx,
                h - 4.0 - bh,
                bw,
                bh,
                fill=col,
                radius=min(2.5, bw / 2),
            )
        )
    return Group(name=name, x=x, y=y, children=children)


def _settings_top_bar(
    title: str,
    back_link: str,
    w: float = 390.0,
    subtitle: str | None = None,
) -> Group:
    children: list = [
        Group(
            name="SettingsBackBtn",
            x=0,
            y=0,
            link_to=back_link,
            children=[
                Rect("SB_Bg", 0, 0, 38, 38, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.7, stroke_alpha=0.5, radius=19),
                Path(
                    "SB_Arrow",
                    10,
                    10,
                    "M12 4 L6 9 L12 14",
                    width=18,
                    height=18,
                    viewbox_w=18,
                    viewbox_h=18,
                    stroke=M3_TEXT,
                    stroke_width=1.8,
                ),
            ],
        ),
        Text(
            "SettingsBarTitle",
            50,
            2 if subtitle else 8,
            title,
            font_size=17.5,
            color=M3_TEXT,
            font_weight="Bold",
            width=w - 86,
        ),
    ]
    if subtitle:
        children.append(
            Text("SettingsBarSub", 50, 23, subtitle, font_size=10.0, color=M3_TEXT_DIM, width=w - 86)
        )
    return Group(name="SettingsTopBar", x=16, y=44, children=children)


def _logo_thumb(
    name: str,
    x: float,
    y: float,
    size: float,
    use_m3: bool = True,
    bg: str = "#171b28",
    radius: float = 9.0,
    pad: float = 4.0,
) -> Group:
    """Rounded thumbnail box with centered aspect-preserving Android Player logo (fallback art)."""
    img_size = max(8.0, size - pad * 2.0)
    return Group(
        name=name,
        x=x,
        y=y,
        children=[
            Rect(
                f"{name}_Bg",
                0,
                0,
                size,
                size,
                fill=bg,
                stroke=M3_OUTLINE_VAR,
                stroke_width=0.7,
                stroke_alpha=0.5,
                radius=radius,
            ),
            ImageRect(
                f"{name}_Img",
                pad,
                pad,
                img_size,
                img_size,
                image_path=ANDROID_M3_LOGO_PATH if use_m3 else ANDROID_LOGO_PATH,
                scale_behavior="contain",
            ),
        ],
    )


def _android_auto_rail(h: float = 600.0) -> Group:
    return Group(
        name="AutoSystemRail",
        x=0,
        y=0,
        children=[
            Rect("RailBg", 0, 0, 76, h, fill="#06080c"),
            Line("RailDivider", 76, 0, 76, h, stroke="#252c3b", stroke_width=1.0),
            Text("AutoClock", 0, 22, "9:41", font_size=16.0, color="#ffffff", font_weight="Bold", align="center", width=76),
            Rect("AutoSig1", 22, 48, 4, 8, fill="#d4deef", radius=1),
            Rect("AutoSig2", 28, 45, 4, 11, fill="#d4deef", radius=1),
            Rect("AutoSig3", 34, 42, 4, 14, fill="#d4deef", radius=1),
            Text("AutoG", 43, 42, "5G", font_size=9.5, color="#d4deef", font_weight="Bold"),
            Circle("RailApp1", 38, 130, 24, fill="#1a3454", stroke="#7ad0f0", stroke_width=1.5),
            ImageRect("RailAppLogo", 24, 116, 28, 28, image_path=ANDROID_LOGO_PATH, scale_behavior="contain"),
            Circle("RailApp2", 38, 210, 22, fill="#181c26"),
            make_icon("globe", 26, 198, size=24, color="#9da9bf"),
            Circle("RailApp3", 38, 286, 22, fill="#181c26"),
            make_icon("settings", 26, 274, size=24, color="#9da9bf"),
            Circle("RailMic", 38, 488, 22, fill="#242c3d"),
            Path(
                "MicIcon",
                29,
                479,
                "M9 2 A3 3 0 0 1 12 5 L12 10 A3 3 0 0 1 6 10 L6 5 A3 3 0 0 1 9 2 Z M4 9 A5 5 0 0 0 14 9 M9 14 L9 17",
                width=18,
                height=18,
                viewbox_w=18,
                viewbox_h=18,
                stroke="#ffffff",
                stroke_width=1.7,
            ),
            Rect("RailHome", 26, 536, 24, 24, fill=None, stroke="#d4deef", stroke_width=1.8, radius=6),
            Circle("RailHomeDot", 38, 548, 3.5, fill="#d4deef"),
        ],
    )


def _dos_window_frame(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    win_title: str,
    menu_bar_left: str,
    menu_bar_right: str,
    footer_text: str,
    body_children: list,
) -> Group:
    children: list = [
        Rect(
            f"{name}_Frame",
            0,
            0,
            w,
            h,
            fill="#000080",
            stroke="#5588bb",
            stroke_width=1.4,
            radius=8,
            shadow=DropShadow(0, 10, 26, "#000000", 0.5),
        ),
        Rect(f"{name}_Bar", 0, 0, w, 28, fill="#1c222b", radius=(8, 8, 0, 0)),
        Circle(f"{name}_R", 14, 14, 4.5, fill="#ff5f56"),
        Circle(f"{name}_Y", 28, 14, 4.5, fill="#ffbd2e"),
        Circle(f"{name}_G", 42, 14, 4.5, fill="#27c93f"),
        Text(
            f"{name}_WinTitle",
            0,
            7,
            win_title,
            font_size=10.2,
            color="#c8d2e0",
            font_family="Consolas",
            align="center",
            width=w,
        ),
        Rect(f"{name}_Menu", 0, 28, w, 22, fill="#0000aa"),
        Text(
            f"{name}_MenuL",
            10,
            32,
            menu_bar_left,
            font_size=10.2,
            color="#ffffff",
            font_family="Consolas",
            font_weight="Bold",
        ),
        Text(
            f"{name}_MenuR",
            w - 118,
            32,
            menu_bar_right,
            font_size=10.2,
            color="#ffff55",
            font_family="Consolas",
            font_weight="Bold",
            align="right",
            width=108,
        ),
        Rect(f"{name}_BoxOut", 12, 58, w - 24, h - 94, fill="#000080", stroke="#ffffff", stroke_width=2.0),
        Rect(f"{name}_BoxIn", 16, 62, w - 32, h - 102, fill=None, stroke="#ffffff", stroke_width=0.9),
        *body_children,
        Rect(f"{name}_Foot", 0, h - 26, w, 26, fill="#c0c0c0", radius=(0, 0, 8, 8)),
        Text(
            f"{name}_FootTxt",
            12,
            h - 19,
            footer_text,
            font_size=9.8,
            color="#000000",
            font_family="Consolas",
            font_weight="Bold",
        ),
    ]
    return Group(name=name, x=x, y=y, children=children)


def _mini_wix_card(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    step_label: str,
    dlg_id: str,
    title: str,
    body_children: list,
    active_border: str = "#8aa0b8",
    footer_buttons: list[str] | None = None,
) -> Group:
    btns = footer_buttons if footer_buttons is not None else ["< Back", "Next >", "Cancel"]
    children: list = [
        Rect(
            f"{name}_Bg",
            0,
            0,
            w,
            h,
            fill="#f4f6f9",
            stroke=active_border,
            stroke_width=1.2,
            radius=6,
            shadow=DropShadow(0, 6, 16, "#000000", 0.32),
        ),
        Rect(f"{name}_Bar", 0, 0, w, 26, fill="#dce6f2", stroke="#b5c6d9", stroke_width=0.7, radius=(6, 6, 0, 0)),
        ImageRect(f"{name}_AppLogo", 7, 5, 16, 16, image_path=APP_LOGO_PATH, scale_behavior="contain"),
        Text(f"{name}_BarT", 27, 6, f"7ZLAF Studio Setup — {dlg_id}", font_size=9.5, color="#16293d", font_weight="Semibold"),
        _pill_chip(f"{name}_Step", w - 82, 4, 74, 18, step_label, fill="#1a4e82", fg="#ffffff", font_size=8.3, radius=9),
        Rect(f"{name}_Banner", 0, 26, w, 38, fill=LinearGradient(90, [GradientStop(0.0, "#1c4a75"), GradientStop(1.0, "#2f74a8")])),
        Text(f"{name}_Title", 12, 36, title, font_size=11.8, color="#ffffff", font_weight="Bold", width=w - 24),
        *body_children,
        Line(f"{name}_FootLine", 0, h - 34, w, h - 34, stroke="#c5d0de", stroke_width=0.8),
    ]
    bx = w - 10
    for idx, b_lbl in enumerate(reversed(btns)):
        bw = 62.0
        bx -= bw
        is_primary = b_lbl in ("Next >", "Install", "Finish")
        children.append(
            _pill_chip(
                f"{name}_Btn_{idx}",
                bx,
                h - 27,
                bw,
                20,
                b_lbl,
                fill="#1a4e82" if is_primary else "#e8eef5",
                fg="#ffffff" if is_primary else "#16293d",
                stroke=None if is_primary else "#9cb0c7",
                font_size=8.8,
                radius=3,
            )
        )
        bx -= 6.0
    return Group(name=name, x=x, y=y, children=children)


# ---------------------------------------------------------------------------
# Desktop Platform Installers & CLI TUI Artboards (4 artboards, NO Android links)
# ---------------------------------------------------------------------------

def _build_29a_windows_msi_wizard_menus() -> Artboard:
    w, h = 1600.0, 980.0

    # Row 1: 1. WelcomeDlg, 2. InstallDirDlg, 3. OutputDirDlg
    c_w, c_h = 376.0, 256.0
    welcome_card = _mini_wix_card(
        "WelcomeDlgCard",
        30,
        82,
        c_w,
        c_h,
        "Page 1 / 6",
        "WelcomeDlg",
        "Welcome to the 7ZLAF Studio Setup Wizard",
        [
            Rect("WelSide", 0, 64, 108, c_h - 98, fill=LinearGradient(180, [GradientStop(0.0, "#102840"), GradientStop(1.0, "#1f5a8a")])),
            ImageRect("WelAppLogo", 26, 98, 56, 56, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text("WelSideVer", 8, 162, "0.0.6.2-b5\nx64.msi\nPer-User", font_size=9.2, color="#d6eafc", align="center", width=92, line_height=13),
            Text("WelH", 122, 78, "Install 7ZLAF Studio", font_size=12.0, color="#16293d", font_weight="Bold"),
            Text("WelB", 122, 100, "Per-user Windows Installer package\n(*-x64.msi only — no elevation).\n\nIncludes Desktop Studio, native\nV6/V7 lossless engine, optional\n7zlaf-cli.exe, and Explorer menu.", font_size=9.2, color="#3b5066", line_height=13, width=240),
            _pill_chip("WelMsiBadge", 122, 192, 174, 20, "MSI-only · Zero admin UAC", fill="#e3edf7", fg="#1a4e82", stroke="#8aa8c7", font_size=8.6, radius=10),
        ],
        footer_buttons=["Next >", "Cancel"],
    )

    install_dir_card = _mini_wix_card(
        "InstallDirDlgCard",
        422,
        82,
        c_w,
        c_h,
        "Page 2 / 6",
        "InstallDirDlg",
        "Destination Folder (INSTALLFOLDER)",
        [
            Text("IDDesc", 14, 78, "7ZLAF Studio installs per-user into your LocalAppData\nprofile folder without modifying System32 or HKLM.", font_size=9.2, color="#3b5066", line_height=13),
            Text("IDLbl", 14, 118, "Install 7ZLAF Studio to:", font_size=9.5, color="#16293d", font_weight="Semibold"),
            Rect("IDBox", 14, 136, 280, 24, fill="#ffffff", stroke="#8aa0b8", stroke_width=1.0, radius=3),
            Text("IDPath", 20, 142, r"%LOCALAPPDATA%\Programs\7ZLAF Studio", font_size=8.8, color="#16293d", font_family="Consolas"),
            _pill_chip("IDBrowse", 300, 136, 62, 24, "Browse...", fill="#e8eef5", fg="#16293d", stroke="#9cb0c7", font_size=8.8, radius=3),
            Rect("IDInfo", 14, 172, 348, 38, fill="#eaf2fa", stroke="#b5cee6", stroke_width=0.8, radius=4),
            Text("IDInfoT", 22, 179, "Per-user native Slint desktop binary (MSVC 14.44+ CRT).\nUpgrades cleanly across versions via UpgradeCode.", font_size=8.6, color="#244666", line_height=12),
        ],
    )

    output_dir_card = _mini_wix_card(
        "OutputDirDlgCard",
        814,
        82,
        c_w,
        c_h,
        "Page 3 / 6",
        "OutputDirDlg",
        "Default rip and conversion folder",
        [
            Text("ODDesc", 14, 78, "Choose where 7ZLAF Studio saves CD rips and lossless\n.7ZLAF conversions by default.", font_size=9.2, color="#3b5066", line_height=13),
            Text("ODLbl", 14, 118, "Default output folder (OUTPUTFOLDER):", font_size=9.5, color="#16293d", font_weight="Semibold"),
            Rect("ODBox", 14, 136, 280, 24, fill="#ffffff", stroke="#8aa0b8", stroke_width=1.0, radius=3),
            Text("ODPath", 20, 142, r"%USERPROFILE%\Music", font_size=8.8, color="#16293d", font_family="Consolas"),
            _pill_chip("ODBrowse", 300, 136, 62, 24, "Browse...", fill="#e8eef5", fg="#16293d", stroke="#9cb0c7", font_size=8.8, radius=3),
            Rect("ODSafe", 14, 172, 348, 38, fill="#e8f5ee", stroke="#9fd1b3", stroke_width=0.8, radius=4),
            Text("ODSafeT", 22, 179, "No existing folders or media files are modified or\ndeleted during install, upgrade, or uninstall.", font_size=8.6, color="#1c5434", line_height=12),
        ],
    )

    # Row 2: 4. InstallOptionsDlg, 5. StudioDefaultsDlg, 6. VerifyReadyDlg
    install_opts_card = _mini_wix_card(
        "InstallOptionsDlgCard",
        30,
        358,
        c_w,
        294,
        "Page 4 / 6",
        "InstallOptionsDlg",
        "Shortcuts and Windows integration",
        [
            _checkbox("IO_Start", 14, 76, "Create a Start Menu shortcut", True, "#16293d", "#1a4e82", "#889cb3", font_size=9.3, width=330),
            _checkbox("IO_Desk", 14, 100, "Create a Desktop shortcut", True, "#16293d", "#1a4e82", "#889cb3", font_size=9.3, width=330),
            _checkbox("IO_Assoc", 14, 124, "Associate .7ZLAF lossless audio files", True, "#16293d", "#1a4e82", "#889cb3", font_size=9.3, width=330),
            _checkbox("IO_Menu", 14, 148, 'Add "Open folder in 7ZLAF Studio" menu', True, "#16293d", "#1a4e82", "#889cb3", font_size=9.3, width=330),
            _checkbox("IO_Cli", 14, 172, "Install 7zlaf-cli.exe native CLI tool", True, "#16293d", "#1a4e82", "#889cb3", font_size=9.3, width=330),
            _checkbox("IO_Path", 30, 196, "Add install folder to user PATH (opt-in)", False, "#16293d", "#1a4e82", "#889cb3", font_size=9.0, width=310),
            Text("IO_Note", 30, 222, "HKCU-only integration; removed cleanly by MSI\nuninstall or 7ZLAF-Studio-Uninstall.ps1.", font_size=8.4, color="#526a82", line_height=12),
        ],
    )

    studio_defaults_card = _mini_wix_card(
        "StudioDefaultsDlgCard",
        422,
        358,
        c_w,
        294,
        "Page 5 / 6",
        "StudioDefaultsDlg",
        "Initial 7ZLAF Studio preferences",
        [
            Text("SD_ThmLbl", 14, 72, "Initial color theme (DEFAULTCOLORTHEME):", font_size=8.8, color="#33475c", font_weight="Semibold"),
            Rect("SD_ThmBox", 14, 87, 176, 22, fill="#ffffff", stroke="#1a4e82", stroke_width=1.2, radius=3),
            Text("SD_ThmVal", 20, 92, "Dark Aero Glass  ▾", font_size=8.8, color="#16293d"),
            Rect("SD_ThmDrop", 14, 110, 176, 62, fill="#ffffff", stroke="#6f89a3", stroke_width=1.0, radius=3, shadow=DropShadow(0, 4, 10, "#000000", 0.22)),
            Text("SD_ThmO1", 20, 116, "Use Windows system setting", font_size=8.4, color="#33475c"),
            Rect("SD_ThmSel", 15, 132, 174, 19, fill="#dbeaff"),
            Text("SD_ThmO2", 20, 135, "Dark Aero Glass", font_size=8.4, color="#0d355e", font_weight="Bold"),
            Text("SD_ThmO3", 20, 153, "Light Aero Glass", font_size=8.4, color="#33475c"),

            Text("SD_EncLbl", 202, 72, "Encoder (DEFAULTENCODERMODE):", font_size=8.8, color="#33475c", font_weight="Semibold"),
            Rect("SD_EncBox", 202, 87, 160, 22, fill="#ffffff", stroke="#1a4e82", stroke_width=1.2, radius=3),
            Text("SD_EncVal", 208, 92, "V6 - Standard  ▾", font_size=8.6, color="#16293d"),
            Rect("SD_EncDrop", 202, 110, 160, 98, fill="#ffffff", stroke="#6f89a3", stroke_width=1.0, radius=3, shadow=DropShadow(0, 4, 10, "#000000", 0.22)),
            Rect("SD_EncSel", 203, 112, 158, 18, fill="#dbeaff"),
            Text("SD_EncO1", 206, 115, "V6 - Standard (8 Threads mode)", font_size=7.0, color="#0d355e", font_weight="Bold"),
            Text("SD_EncO2", 206, 133, "V6 - Potato (1 Thread Mode)", font_size=7.0, color="#33475c"),
            Text("SD_EncO3", 206, 151, "V6 - High (1/2 CPU Mode)", font_size=7.0, color="#33475c"),
            Text("SD_EncO4", 206, 169, "V6 - Experimental (ALL THE THREADS)", font_size=6.4, color="#33475c"),
            Text("SD_EncO5", 206, 187, "Classic sequential v5 encoder", font_size=7.0, color="#33475c"),

            _checkbox("SD_Cd", 14, 214, "Auto-load inserted audio CDs (no auto-play)", True, "#16293d", "#1a4e82", "#889cb3", font_size=8.6, width=330),
            _checkbox("SD_Art", 14, 234, "HTTPS MusicBrainz & Cover Art lookup", True, "#16293d", "#1a4e82", "#889cb3", font_size=8.6, width=330),
        ],
    )

    verify_ready_card = _mini_wix_card(
        "VerifyReadyDlgCard",
        814,
        358,
        c_w,
        294,
        "Page 6 / 6",
        "VerifyReadyDlg",
        "Ready to install 7ZLAF Studio",
        [
            Text("VR_Desc", 14, 76, "Click Install to begin the per-user installation.\nClick Back to review or change any settings.", font_size=9.2, color="#3b5066", line_height=13),
            Rect("VR_Box", 14, 114, 348, 86, fill="#ffffff", stroke="#8aa8c7", stroke_width=1.0, radius=5),
            Text("VR_H", 24, 124, "SELECTED INSTALL SUMMARY", font_size=8.8, color="#1a4e82", font_weight="Bold"),
            Text("VR_L1", 24, 142, "• Scope: Per-user (%LOCALAPPDATA%\\Programs\\7ZLAF Studio)", font_size=8.3, color="#243a50", font_family="Consolas"),
            Text("VR_L2", 24, 159, "• Package: 7ZLAF-Studio-0.0.6.2-b5-x64.msi (0.6.23)", font_size=8.3, color="#243a50", font_family="Consolas"),
            Text("VR_L3", 24, 176, "• CLI Tool: 7zlaf-cli.exe (user PATH opt-in = OFF)", font_size=8.3, color="#243a50", font_family="Consolas"),
            Rect("VR_Maint", 14, 210, 348, 42, fill="#f9ecec", stroke="#cf9393", stroke_width=0.9, radius=4),
            Text("VR_MT", 24, 217, "Already installed? MaintenanceWelcomeDlg →", font_size=8.3, color="#7d2222", font_weight="Bold"),
            Text("VR_MS", 24, 232, "MaintenanceTypeDlg offers Repair or Remove (ARPNOMODIFY=1).", font_size=8.0, color="#6b3c3c"),
        ],
        footer_buttons=["< Back", "Install", "Cancel"],
    )

    # Right column: ONLY the 2 real Windows Explorer context menu verbs from build_msi.wxs:181-189
    win11_menu = Group(
        name="Windows11ExplorerContextMenu",
        x=1214,
        y=82,
        children=[
            Rect(
                "ExpOuterBg",
                0,
                0,
                356,
                570,
                fill="#1d222b",
                stroke="#435266",
                stroke_width=1.2,
                radius=10,
                shadow=DropShadow(0, 10, 26, "#000000", 0.45),
            ),
            Text("ExpTitle", 16, 14, "Windows 11 File Explorer Verbs", font_size=13.5, color="#e8f3fb", font_weight="Bold"),
            Text("ExpSub", 16, 34, "Exact 2 verbs in packaging/windows/build_msi.wxs", font_size=9.5, color="#8ea4be"),

            # Menu A: Folder right-click Context Menu
            Text("ExpFoldLbl", 16, 62, "A. FOLDER MENU (Directory\\shell\\7ZLAFStudio)", font_size=8.6, color="#7ad0f0", font_weight="Bold"),
            Rect("ExpFoldIcon", 16, 82, 324, 34, fill="#262e3a", stroke="#3d4b5e", stroke_width=0.9, radius=6),
            make_icon("folder", 26, 90, size=18, color="#ffd166"),
            Text("ExpFoldName", 52, 92, "Nebula Sessions (FLAC & WAV)", font_size=10.5, color="#f0f6fc", font_weight="Semibold"),
            Rect("ExpCtx1", 28, 122, 304, 152, fill="#2a303c", stroke="#52627a", stroke_width=1.0, radius=8, shadow=DropShadow(0, 8, 22, "#000000", 0.5)),
            Text("ExpCtx1A", 42, 134, "Open in Windows Terminal", font_size=9.8, color="#dce6f2"),
            Rect("ExpCtx1Sel", 34, 158, 292, 30, fill="#1e4b75", stroke="#7ad0f0", stroke_width=0.9, radius=5),
            ImageRect("ExpCtx1AppLogo", 42, 164, 18, 18, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text("ExpCtx1Hit", 66, 166, "Open folder in 7ZLAF Studio", font_size=10.2, color="#ffffff", font_weight="Bold"),
            Line("ExpCtx1L2", 36, 198, 324, 198, stroke="#435061", stroke_width=0.8),
            Text("ExpCtx1B", 42, 208, "Pin to Quick access", font_size=9.6, color="#dce6f2"),
            Text("ExpCtx1C", 42, 232, "Command: 7ZLAF-Studio.exe \"%V\"", font_size=8.6, color="#9ab0c7", font_family="Consolas"),

            # Menu B: .7zlaf file right-click Context Menu
            Text("ExpFileLbl", 16, 302, "B. .7ZLAF FILE DEFAULT OPEN VERB", font_size=8.6, color="#7ad0f0", font_weight="Bold"),
            Rect("ExpFileRow", 16, 322, 324, 34, fill="#262e3a", stroke="#3d4b5e", stroke_width=0.9, radius=6),
            ImageRect("ExpFileAppLogo", 26, 330, 18, 18, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text("ExpFileName", 52, 332, "04_solar_drift_master.7zlaf", font_size=10.2, color="#f0f6fc", font_family="Consolas"),
            Rect("ExpCtx2", 28, 362, 304, 164, fill="#2a303c", stroke="#52627a", stroke_width=1.0, radius=8, shadow=DropShadow(0, 8, 22, "#000000", 0.5)),
            Rect("ExpCtx2Sel", 34, 372, 292, 30, fill="#1e4b75", stroke="#7ad0f0", stroke_width=0.9, radius=5),
            make_icon("play", 42, 379, size=16, color="#7ad0f0"),
            Text("ExpCtx2Hit", 66, 380, "Play in 7ZLAF Studio", font_size=10.2, color="#ffffff", font_weight="Bold"),
            Line("ExpCtx2L", 36, 414, 324, 414, stroke="#435061", stroke_width=0.8),
            Text("ExpCtx2B", 42, 426, "OpenWithProgids: .7zlaf, .flac, .wav", font_size=9.2, color="#dce6f2"),
            Text("ExpCtx2C", 42, 448, "Content Type: audio/x-7zlaf", font_size=9.0, color="#9ab0c7", font_family="Consolas"),
            Text("ExpCtx2D", 42, 470, "Command: 7ZLAF-Studio.exe \"%1\"", font_size=8.6, color="#9ab0c7", font_family="Consolas"),
            Text("ExpCtx2E", 38, 496, "ProgID: TenPandaBNM.7ZLAFStudio.AudioFile", font_size=8.0, color="#7ad0f0", font_family="Consolas"),
        ],
    )

    # Bottom Summary Strip: Exact fresh-install flow + installed-product maintenance flow
    flow_strip = Group(
        name="MsiFlowAndPolicyStrip",
        x=30,
        y=678,
        children=[
            Rect("FlowBg", 0, 0, 1540, 270, fill="#182230", stroke="#3d5670", stroke_width=1.1, radius=10),
            Text("FlowHdr", 22, 16, "WIX v5 MSI WIZARD TRANSITION FLOW (packaging/windows/installer_ui.wxs:97-118)", font_size=11.0, color="#7ad0f0", font_weight="Bold"),
            _pill_chip("Step1", 22, 44, 152, 34, "1. WelcomeDlg", fill="#203b57", fg="#e8f3fb", stroke="#69a2cc", font_size=10.2),
            Text("Arr1", 180, 52, "→", font_size=14, color="#7ad0f0", font_weight="Bold"),
            _pill_chip("Step2", 198, 44, 156, 34, "2. InstallDirDlg", fill="#203b57", fg="#e8f3fb", stroke="#69a2cc", font_size=10.2),
            Text("Arr2", 360, 52, "→", font_size=14, color="#7ad0f0", font_weight="Bold"),
            _pill_chip("Step3", 378, 44, 156, 34, "3. OutputDirDlg", fill="#203b57", fg="#e8f3fb", stroke="#69a2cc", font_size=10.2),
            Text("Arr3", 540, 52, "→", font_size=14, color="#7ad0f0", font_weight="Bold"),
            _pill_chip("Step4", 558, 44, 174, 34, "4. InstallOptionsDlg", fill="#203b57", fg="#e8f3fb", stroke="#69a2cc", font_size=10.2),
            Text("Arr4", 738, 52, "→", font_size=14, color="#7ad0f0", font_weight="Bold"),
            _pill_chip("Step5", 756, 44, 174, 34, "5. StudioDefaultsDlg", fill="#1d4d7a", fg="#ffffff", stroke="#7ad0f0", font_size=10.2),
            Text("Arr5", 936, 52, "→", font_size=14, color="#7ad0f0", font_weight="Bold"),
            _pill_chip("Step6", 954, 44, 148, 34, "6. VerifyReadyDlg", fill="#203b57", fg="#e8f3fb", stroke="#69a2cc", font_size=10.2),
            Text("Arr6", 1108, 52, "→", font_size=14, color="#7ad0f0", font_weight="Bold"),
            _pill_chip("Step7", 1126, 44, 128, 34, "ExitDialog ✓", fill="#1f4d3a", fg="#b8f5d4", stroke="#5ec48e", font_size=10.2),
            _pill_chip("StepMaint", 1272, 44, 246, 34, "Repair/Remove: MaintenanceTypeDlg", fill="#3d2828", fg="#f5c6c6", stroke="#c47272", font_size=9.1),

            Line("FlowSep", 22, 98, 1518, 98, stroke="#2e445c", stroke_width=0.9),
            Text("PolTitle", 22, 114, "WINDOWS RELEASE PACKAGING POLICY — MSI ONLY", font_size=11.0, color="#ffd166", font_weight="Bold"),
            Text("PolL1", 22, 138, "• Release assets: 7ZLAF-Studio-<ver>-x64.msi  +  7ZLAF-Studio-Uninstall.ps1 only (zero Burn bootstrapper).", font_size=10.4, color="#e0ebf5"),
            Text("PolL2", 22, 160, "• Per-user install scope (%LOCALAPPDATA%\\Programs\\7ZLAF Studio) — zero Administrator elevation required.", font_size=10.4, color="#e0ebf5"),
            Text("PolL3", 22, 182, "• Installed-product flow: MaintenanceWelcomeDlg → MaintenanceTypeDlg (Repair / Remove) → VerifyReadyDlg.", font_size=10.4, color="#e0ebf5"),
            Text("PolL4", 22, 204, "• UpgradeCode: {6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}  ·  ProgID: TenPandaBNM.7ZLAFStudio.AudioFile", font_size=10.0, color="#8ec6e8", font_family="Consolas"),
            _pill_chip("BtnBackStudio29a", 794, 226, 232, 28, "← Back to Studio (01)", fill="#1e4b75", fg="#ffffff", stroke="#7ad0f0", font_size=9.8, link_to="01-music-player-dark"),
            _pill_chip("BtnSeeLinux", 1040, 226, 232, 28, "Linux Qt6 Setup (29b) →", fill="#21405e", fg="#d8ecfc", stroke="#7ad0f0", font_size=9.8, link_to="29b-linux-setup-and-desktop-menu"),
            _pill_chip("BtnSeeUninst", 1286, 226, 232, 28, "DOS Uninstaller Menus (30b) →", fill="#21405e", fg="#d8ecfc", stroke="#7ad0f0", font_size=9.8, link_to="30b-uninstaller-dos-menus"),
        ],
    )

    children: list = [
        Rect("Bg29a", 0, 0, w, h, fill=LinearGradient(135, [GradientStop(0.0, "#12202d"), GradientStop(1.0, "#0c151f")])),
        Text("Title29a", 30, 20, "Platform Menus — All 6 WiX v5 MSI Setup Wizard Pages & Explorer Verbs", font_size=22.0, color="#e8f3fb", font_weight="Bold"),
        Text("Sub29a", 30, 50, "Fresh install: WelcomeDlg → InstallDirDlg → OutputDirDlg → InstallOptionsDlg → StudioDefaultsDlg → VerifyReadyDlg (+ MaintenanceTypeDlg note & 2 Explorer verbs)", font_size=11.1, color="#8eb4cf"),
        welcome_card,
        install_dir_card,
        output_dir_card,
        install_opts_card,
        studio_defaults_card,
        verify_ready_card,
        win11_menu,
        flow_strip,
    ]
    return Artboard(
        slug="29a-windows-msi-wizard-menus",
        name="Platform Menus — All 6 WiX v5 MSI Setup Wizard Pages & Explorer Context Menu",
        width=w,
        height=h,
        fill="#12202d",
        children=children,
        category=CAT_PLATFORM,
    )


def _build_29b_linux_setup_and_desktop_menu() -> Artboard:
    w, h = 1360.0, 840.0

    # All 5 real numbered sections from apps/studio/zlaf_qt_setup.cpp (--first-run-setup)
    lnx_dialog = Group(
        name="LinuxFirstRunSetupWizard",
        x=32,
        y=84,
        children=[
            Rect("LnxBg", 0, 0, 790, 722, fill="#192430", stroke="#4d708c", stroke_width=1.4, radius=10, shadow=DropShadow(0, 10, 28, "#000000", 0.45)),
            Rect("LnxHdr", 0, 0, 790, 66, fill=LinearGradient(135, [GradientStop(0.0, "#1d3d57"), GradientStop(1.0, "#122638")]), stroke="#3e627e", stroke_width=0.9, radius=(10, 10, 0, 0)),
            ImageRect("LnxHdrLogo", 18, 17, 32, 32, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text("LnxBrand", 60, 12, "7ZLAF Studio 0.0.6.2-b5 — Initial Linux Setup (Qt6)", font_size=16.2, color="#e8f3fb", font_weight="Bold"),
            Text("LnxSub", 60, 36, "apps/studio/zlaf_qt_setup.cpp (--first-run-setup) · Slint build uses minimal Welcome modal (21d)", font_size=9.6, color="#9bc0d9"),
            _pill_chip("LnxPkg", 648, 21, 124, 24, "Qt6 Linux Only", fill="#14324a", fg="#7ad0f0", stroke="#5ea8d4", font_size=9.0, radius=12),

            # Card 1: Output folder
            Rect("LnxC1", 20, 78, 750, 72, fill="#202f3e", stroke="#3d5970", stroke_width=1.0, radius=7),
            Text("LnxC1H", 32, 86, "1. Default Rip & Conversion Output Folder", font_size=9.8, color="#7ad0f0", font_weight="Bold"),
            Rect("LnxOutBox", 32, 106, 630, 26, fill="#131c26", stroke="#4d708c", stroke_width=1.0, radius=4),
            Text("LnxOutTxt", 42, 113, "~/Music/7ZLAF Output", font_size=10.2, color="#e4f0f7", font_family="Consolas"),
            _pill_chip("LnxBrowse", 670, 106, 86, 26, "Browse...", fill="#2b4257", fg="#e4f0f7", stroke="#5a80a0", radius=4, font_size=9.6),

            # Card 2: Appearance & Wayland Compositor Style (zero blur=True!)
            Rect("LnxC2", 20, 160, 750, 112, fill="#202f3e", stroke="#3d5970", stroke_width=1.0, radius=7),
            Text("LnxC2H", 32, 168, "2. Appearance & Wayland Compositor Style", font_size=9.8, color="#7ad0f0", font_weight="Bold"),
            Text("LnxThmL", 32, 192, "Color theme:", font_size=9.8, color="#d3e6f5"),
            Rect("LnxThmBox", 116, 187, 214, 24, fill="#131c26", stroke="#4d708c", stroke_width=1.0, radius=4),
            Text("LnxThmV", 126, 193, "Dark Aero Glass  ▾", font_size=9.6, color="#e4f0f7"),
            Text("LnxOpL", 360, 192, "Window opacity: 94%", font_size=9.5, color="#9bc0d9"),
            Rect("LnxOpTrk", 494, 197, 250, 5, fill="#131c26", radius=2.5),
            Rect("LnxOpFil", 494, 197, 212, 5, fill="#7ad0f0", radius=2.5),
            Circle("LnxOpKnb", 706, 199.5, 6.0, fill="#e4f0f7"),
            _checkbox("LnxAero", 32, 220, "Windows 7 Aero Glass chrome (uncheck for flat modern chrome)", True, "#e4f0f7", "#3d8ec9", "#6a8ba6", font_size=9.6, width=620),
            _checkbox("LnxTrans", 32, 244, "Enable client-rendered Wayland window translucency (Aero alpha)", False, "#e4f0f7", "#3d8ec9", "#6a8ba6", font_size=9.6, width=620),

            # Card 3: Audio Output & Bit-Perfect Hardware Policy
            Rect("LnxC3", 20, 282, 750, 152, fill="#202f3e", stroke="#3d5970", stroke_width=1.0, radius=7),
            Text("LnxC3H", 32, 290, "3. Audio Output & Bit-Perfect Hardware Policy", font_size=9.8, color="#7ad0f0", font_weight="Bold"),
            Rect("LnxDevBox", 32, 312, 558, 25, fill="#131c26", stroke="#7ad0f0", stroke_width=1.2, radius=4),
            Text("LnxDevV", 42, 318, "Direct ALSA hw:CARD=DAC,DEV=0  (bit-perfect integer PCM)  ▴", font_size=9.6, color="#ffffff"),
            _pill_chip("LnxRefBtn", 598, 312, 158, 25, "Refresh audio devices", fill="#2b4257", fg="#e4f0f7", stroke="#5a80a0", radius=4, font_size=9.2),
            Rect("LnxDropMenu", 32, 339, 558, 60, fill="#121b24", stroke="#7ad0f0", stroke_width=0.9, radius=5, shadow=DropShadow(0, 6, 16, "#000000", 0.45)),
            Text("LnxDO1", 44, 346, "System Default (Shared) — PipeWire / PulseAudio mixer", font_size=9.2, color="#c8daeb"),
            Rect("LnxDSel", 36, 366, 550, 24, fill="#1d496e", stroke="#7ad0f0", stroke_width=0.7, radius=4),
            Text("LnxDO2", 44, 372, "✓  Direct ALSA hw:CARD=DAC,DEV=0 (exclusive integer PCM)", font_size=9.2, color="#ffffff", font_weight="Bold"),
            _checkbox("LnxAlsa", 32, 408, "Bit-perfect output (direct ALSA hardware — bypasses software volume & EQ)", True, "#e4f0f7", "#3d8ec9", "#6a8ba6", font_size=9.4, width=700),

            # Card 4: V6 Lossless Encoder & Optical CD Defaults (restored!)
            Rect("LnxC4", 20, 444, 750, 122, fill="#202f3e", stroke="#3d5970", stroke_width=1.0, radius=7),
            Text("LnxC4H", 32, 452, "4. V6 Lossless Encoder & Optical CD Defaults", font_size=9.8, color="#7ad0f0", font_weight="Bold"),
            Text("LnxEncLbl", 32, 478, "Default .7ZLAF encoder:", font_size=9.6, color="#d3e6f5"),
            Rect("LnxEncBox", 174, 472, 286, 25, fill="#131c26", stroke="#4d708c", stroke_width=1.0, radius=4),
            Text("LnxEncVal", 184, 479, "V6 - Standard (8 Threads mode)  ▾", font_size=9.4, color="#e4f0f7"),
            _checkbox("LnxCd1", 32, 506, "Automatically load inserted audio CDs into Media Player queue (never auto-plays)", True, "#e4f0f7", "#3d8ec9", "#6a8ba6", font_size=9.2, width=700),
            _checkbox("LnxCd2", 32, 532, "Automatically look up CD TOC metadata and cover art online over HTTPS", True, "#e4f0f7", "#3d8ec9", "#6a8ba6", font_size=9.2, width=700),

            # Card 5: Desktop Launcher & .7ZLAF File Association (restored!)
            Rect("LnxC5", 20, 576, 750, 82, fill="#202f3e", stroke="#3d5970", stroke_width=1.0, radius=7),
            Text("LnxC5H", 32, 584, "5. Desktop Launcher & .7ZLAF File Association", font_size=9.8, color="#7ad0f0", font_weight="Bold"),
            _checkbox("LnxXdg1", 32, 608, "Install user application menu shortcut (.desktop) and .7ZLAF MIME association in ~/.local/share", True, "#e4f0f7", "#3d8ec9", "#6a8ba6", font_size=9.2, width=710),
            Text("LnxXdgN", 54, 632, "Recommended for AppImage and standalone native builds (disabled automatically inside Flatpak).", font_size=8.6, color="#9bb8cc"),

            # Footer
            Line("LnxFootL", 0, 668, 790, 668, stroke="#385269", stroke_width=1.0),
            _pill_chip("LnxSkip", 20, 680, 158, 30, "Skip (Use defaults)", fill="#223242", fg="#c6d9e8", stroke="#4c6b85", radius=5, font_size=10.2, link_to="01-music-player-dark"),
            _pill_chip("LnxSave", 554, 680, 216, 30, "Save & Start 7ZLAF Studio", fill="#3484c4", fg="#ffffff", radius=5, font_size=10.5, link_to="01-music-player-dark"),
        ],
    )

    # Right column: XDG Application Menu launcher preview + verbatim .desktop file from zlaf_qt_setup.cpp:455-475
    xdg_preview = Group(
        name="XdgApplicationMenuPreview",
        x=844,
        y=84,
        children=[
            Rect("XdgOuter", 0, 0, 484, 722, fill="#141d28", stroke="#3e5970", stroke_width=1.2, radius=10, shadow=DropShadow(0, 10, 26, "#000000", 0.45)),
            Text("XdgTitle", 20, 16, "Linux XDG Application Menu Preview", font_size=15.0, color="#e8f3fb", font_weight="Bold"),
            Text("XdgSub", 20, 38, "Generated by install_user_xdg_integration()", font_size=10.0, color="#8eb4cf"),

            Rect("AppMenuBg", 20, 68, 444, 290, fill="#1b2633", stroke="#4b6984", stroke_width=1.1, radius=12, shadow=DropShadow(0, 12, 26, "#000000", 0.45)),
            Rect("AppMenuSearch", 34, 82, 416, 30, fill="#101720", stroke="#3c546a", stroke_width=0.9, radius=15),
            make_icon("search", 46, 90, size=14, color="#8ab0cc"),
            Text("AppMenuSearchT", 68, 90, "7zlaf", font_size=10.5, color="#e4f0f7"),

            Rect("CatRail", 34, 124, 124, 218, fill="#151f2b", radius=8),
            Text("Cat1", 44, 136, "All Applications", font_size=9.5, color="#9ab3c9"),
            Rect("CatSel", 38, 158, 116, 26, fill="#244a6b", radius=5),
            Text("Cat2", 44, 164, "Multimedia", font_size=9.5, color="#ffffff", font_weight="Bold"),
            Text("Cat3", 44, 192, "Development", font_size=9.5, color="#9ab3c9"),
            Text("Cat4", 44, 218, "Utilities", font_size=9.5, color="#9ab3c9"),

            Rect("AppHit", 170, 124, 280, 72, fill="#204666", stroke="#7ad0f0", stroke_width=1.1, radius=8),
            ImageRect("XdgAppLogo", 184, 143, 34, 34, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text("AppHitT", 228, 134, "7ZLAF Studio", font_size=12.5, color="#ffffff", font_weight="Bold"),
            Text("AppHitS", 228, 153, "Lossless Audio Player & CD Ripper", font_size=9.0, color="#d0e8f7"),
            Text("AppHitM", 228, 171, "AudioVideo;Audio;Player;Recorder;", font_size=8.2, color="#7ad0f0", font_family="Consolas"),

            Rect("AppNote", 170, 210, 280, 132, fill="#151f2b", stroke="#354b61", stroke_width=0.9, radius=8),
            Text("AppNoteH", 184, 224, "CLI LAUNCH FLAGS & INTEGRATION", font_size=8.6, color="#7ad0f0", font_weight="Bold"),
            Text("AppNote1", 184, 246, "• Double-click .7zlaf → Exec=\"...\" %F", font_size=9.0, color="#d8e6f2", font_family="Consolas"),
            Text("AppNote2", 184, 268, "• Re-open Qt6 setup: --first-run-setup", font_size=9.0, color="#d8e6f2", font_family="Consolas"),
            Text("AppNote3", 184, 290, "• Single desktop entry (no extra actions)", font_size=8.8, color="#9bb8cc"),
            Text("AppNote4", 184, 312, "• MIME XML: com.github.TenPandaBNM.ZLAFStudio", font_size=7.9, color="#8aa2b8", font_family="Consolas"),

            Text("DeskHdr", 20, 376, "~/.local/share/applications/com.github.TenPandaBNM.ZLAFStudio.desktop", font_size=7.8, color="#7ad0f0", font_weight="Bold"),
            Rect("DeskCodeBg", 20, 396, 444, 262, fill="#0d131a", stroke="#354b61", stroke_width=0.9, radius=8),
            Text(
                "DeskCode",
                30,
                408,
                "[Desktop Entry]\n"
                "Type=Application\n"
                "Version=1.0\n"
                "Name=7ZLAF Studio\n"
                "GenericName=Lossless Audio Player & CD Ripper\n"
                "Comment=Play, rip and encode lossless .7ZLAF audio on native Wayland\n"
                "Exec=\"/path/to/7ZLAF-Studio\" %F\n"
                "Icon=com.github.TenPandaBNM.ZLAFStudio\n"
                "Terminal=false\n"
                "Categories=AudioVideo;Audio;Player;Recorder;\n"
                "MimeType=application/x-7zlaf;audio/x-7zlaf;audio/flac;audio/wav;audio/mpeg;audio/ogg;\n"
                "StartupWMClass=com.github.TenPandaBNM.ZLAFStudio",
                font_size=7.6,
                color="#b8e1f5",
                font_family="Consolas",
                line_height=19,
            ),
            _pill_chip("LinkBack29a", 20, 672, 214, 30, "← Windows MSI Menus (29a)", fill="#21405e", fg="#d8ecfc", stroke="#7ad0f0", font_size=9.5, link_to="29a-windows-msi-wizard-menus"),
            _pill_chip("LinkNext30a", 250, 672, 214, 30, "7zlaf-cli DOS Menus (30a) →", fill="#21405e", fg="#d8ecfc", stroke="#7ad0f0", font_size=9.5, link_to="30a-cli-dos-shell-menus"),
        ],
    )

    children: list = [
        Rect("Bg29b", 0, 0, w, h, fill=LinearGradient(135, [GradientStop(0.0, "#12202d"), GradientStop(1.0, "#0b141d")])),
        Text("Title29b", 32, 22, "Platform Menus — Linux Qt6 First-Run Setup Wizard & XDG Desktop Entry", font_size=22.0, color="#e8f3fb", font_weight="Bold"),
        Text("Sub29b", 32, 52, "Qt6 Linux build (zlaf_qt_setup.cpp, --first-run-setup) · All 5 sections verbatim · Slint build uses minimal Welcome modal (21d)", font_size=11.3, color="#8eb4cf"),
        lnx_dialog,
        xdg_preview,
    ]
    return Artboard(
        slug="29b-linux-setup-and-desktop-menu",
        name="Platform Menus — Linux First-Run Setup Wizard & XDG Application Menu",
        width=w,
        height=h,
        fill="#12202d",
        children=children,
        category=CAT_PLATFORM,
    )


def _cli_tui_panel(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    menu_bar_left: str,
    menu_bar_right: str,
    footer_text: str,
    body_children: list,
) -> Group:
    """Authentic MS-DOS blue double-border terminal screen (no fake GUI traffic-light dots!)."""
    return Group(
        name=name,
        x=x,
        y=y,
        children=[
            Rect(f"{name}_Frame", 0, 0, w, h, fill="#000080", stroke="#5588bb", stroke_width=1.4, radius=4, shadow=DropShadow(0, 10, 26, "#000000", 0.5)),
            # Real ShellUi::menu_bar() top row
            Rect(f"{name}_Menu", 0, 0, w, 24, fill="#0000aa"),
            Text(f"{name}_MenuL", 10, 5, menu_bar_left, font_size=9.8, color="#ffffff", font_family="Consolas", font_weight="Bold"),
            Text(f"{name}_MenuR", w - 118, 5, menu_bar_right, font_size=9.8, color="#ffff55", font_family="Consolas", font_weight="Bold", align="right", width=108),
            # Double-line DOS box border
            Rect(f"{name}_BoxOut", 12, 34, w - 24, h - 70, fill="#000080", stroke="#ffffff", stroke_width=2.0),
            Rect(f"{name}_BoxIn", 16, 38, w - 32, h - 78, fill=None, stroke="#ffffff", stroke_width=0.9),
            *body_children,
            # Real ShellUi::status_bar(kShellStatus) footer
            Rect(f"{name}_Foot", 0, h - 26, w, 26, fill="#c0c0c0", radius=(0, 0, 4, 4)),
            Text(f"{name}_FootTxt", 12, h - 19, footer_text, font_size=9.6, color="#000000", font_family="Consolas", font_weight="Bold"),
        ],
    )


def _build_30a_cli_dos_shell_menus() -> Artboard:
    w, h = 1480.0, 880.0

    # All 14 exact MenuItem items[] verbatim from apps/cli/zlaf_cli.cpp:5526-5555
    cli_items = [
        ("[E]", "Encode WAV -> .7ZLAF", False),
        ("[A]", "Encode single-file Album (.7ZLAF v6)", False),
        ("[D]", "Decode .7ZLAF -> WAV / CUE / Split", False),
        ("[P]", "Pack .7ZLAF folder -> Album", False),
        ("[U]", "Unpack Album -> .7ZLAF folder", False),
        ("[M]", "Edit .7ZLAF v6 Album metadata / cover", False),
        ("[R]", "ReplayGain 2.0 tagger", True),
        ("[V]", "Verify a file", False),
        ("[I]", "File info / tags", False),
        ("[T]", "Write tags", False),
        ("[C]", "CD drives / table of contents", False),
        ("[H]", "Devices / hardware report", False),
        ("[?]", "Help", False),
        ("[Q]", "Quit to DOS", False),
    ]

    main_body: list = [
        Text("CliBoxHdr", 28, 52, "MAIN MENU", font_size=12.0, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Line("CliHdrRule", 24, 74, 668, 74, stroke="#55ffff", stroke_width=0.9),
    ]

    cy = 96.0
    for i, (hk, label, sel) in enumerate(cli_items):
        if sel:
            main_body.append(Rect(f"CliSel_{i}", 24, cy - 3, 644, 24, fill="#00aaaa"))
            main_body.append(
                Text(
                    f"CliRow_{i}",
                    34,
                    cy,
                    f"► {hk}  {label}",
                    font_size=11.4,
                    color="#000000",
                    font_family="Consolas",
                    font_weight="Bold",
                )
            )
        else:
            main_body.append(Text(f"CliHk_{i}", 46, cy, hk, font_size=11.4, color="#ffff55", font_family="Consolas", font_weight="Bold"))
            main_body.append(Text(f"CliLbl_{i}", 84, cy, label, font_size=11.4, color="#ffffff", font_family="Consolas"))
        cy += 32.0

    main_body.extend(
        [
            Line("CliDescRule", 24, 560, 668, 560, stroke="#55ffff", stroke_width=0.9),
            Text("CliDesc1", 28, 580, "► In-place EBU R128 loudness & 4x true-peak tagger.", font_size=10.6, color="#55ffff", font_family="Consolas"),
            Text("CliDesc2", 28, 608, "Select with ↑/↓ and Enter, or press the highlighted letter.", font_size=10.2, color="#d0d0d0", font_family="Consolas"),
        ]
    )

    main_win = _cli_tui_panel(
        "CliMainMenuWin",
        30,
        88,
        692,
        742,
        " 7ZLAF STUDIO PORTABLE   Encode  Album  Decode  Tags  CD  Play  Help",
        "v0.0.6.2-b5 ",
        "F1 Help   F10 Quit   Up/Dn Select   Enter Run   Q Quit",
        main_body,
    )

    # Top-right sub-menu: real flow_encode prompts (zlaf_cli.cpp:5156-5195)
    encode_body: list = [
        Text("EncHdr", 28, 52, "ENCODE WAV -> .7ZLAF", font_size=11.4, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Line("EncRule", 24, 72, 686, 72, stroke="#55ffff", stroke_width=0.8),
        Text("EncL1", 28, 90, "Encode a WAV file to .7ZLAF (lossless, verified).", font_size=10.0, color="#d8e6f5", font_family="Consolas"),
        Text("EncL2", 28, 120, "Input WAV file:", font_size=10.0, color="#55ffff", font_family="Consolas"),
        Rect("EncIn1", 28, 140, 650, 22, fill="#000000", stroke="#aaaaaa", stroke_width=0.8),
        Text("EncV1", 34, 144, "D:\\Masters\\04_solar_drift_96k24b.wav", font_size=10.0, color="#ffffff", font_family="Consolas"),
        Text("EncL3", 28, 174, "Output .7ZLAF file:", font_size=10.0, color="#55ffff", font_family="Consolas"),
        Rect("EncIn2", 28, 194, 650, 22, fill="#000000", stroke="#55ffff", stroke_width=1.0),
        Text("EncV2", 34, 198, "D:\\Masters\\04_solar_drift_96k24b.7zlaf_", font_size=10.0, color="#ffff55", font_family="Consolas"),
        Text("EncL4", 28, 232, "Title tag (optional):  Solar Drift (Live Master)", font_size=9.8, color="#e0e0e0", font_family="Consolas"),
        Text("EncL5", 28, 256, "Artist tag (optional): TenPanda Ensemble", font_size=9.8, color="#e0e0e0", font_family="Consolas"),
        Text("EncL6", 28, 286, "WORKING...  Encoding D:\\Masters\\04_solar_drift_96k24b.wav ...", font_size=9.6, color="#ffff55", font_family="Consolas"),
    ]
    encode_win = _cli_tui_panel(
        "CliEncodeSubMenu",
        742,
        88,
        710,
        360,
        " 7ZLAF STUDIO PORTABLE   Encode  Album  Decode  Tags  CD  Play  Help",
        "v0.0.6.2-b5 ",
        "F1 Help   F10 Quit   Up/Dn Select   Enter Run   Q Quit",
        encode_body,
    )

    # Bottom-right sub-menu: real flow_cd / flow_help screens (zlaf_cli.cpp:5436-5496)
    cd_help_body: list = [
        Text("CdHdr", 28, 52, "CD DRIVES  /  HELP", font_size=11.0, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Line("CdRule", 24, 72, 686, 72, stroke="#55ffff", stroke_width=0.8),
        Text("CdSec1", 28, 90, "Read a disc's track list and identifiers.", font_size=9.8, color="#d8e6f5", font_family="Consolas"),
        Rect("CdSel", 28, 114, 650, 22, fill="#00aaaa"),
        Text("CdD1", 34, 117, "► [E:\\]  ASUS BW-16D1HT  (Audio CD: 10 tracks, 44:12)", font_size=9.8, color="#000000", font_family="Consolas", font_weight="Bold"),
        Text("CdD2", 34, 141, "  Drive (blank = back to menu):", font_size=9.6, color="#c8c8c8", font_family="Consolas"),
        Line("CdSep", 24, 172, 686, 172, stroke="#55ffff", stroke_width=0.7),
        Text("HlpSec", 28, 186, "KEYS (flow_help):", font_size=9.8, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("Hlp1", 32, 206, "Up/Down or j/k          Move the selection", font_size=9.4, color="#ffffff", font_family="Consolas"),
        Text("Hlp2", 32, 224, "E A D P U M R V I T C H Jump to a menu item by hotkey", font_size=9.4, color="#ffffff", font_family="Consolas"),
        Text("Hlp3", 32, 242, "Enter                   Run the selected item", font_size=9.4, color="#ffffff", font_family="Consolas"),
        Text("Hlp4", 32, 260, "Esc, Q or F10           Quit the shell", font_size=9.4, color="#ffffff", font_family="Consolas"),
        _pill_chip("BackStudio30a", 218, 294, 226, 24, "← Back to Studio (01)", fill="#0000aa", fg="#55ffff", stroke="#55ffff", font_size=9.2, radius=4, link_to="01-music-player-dark"),
        _pill_chip("Link30b", 460, 294, 218, 24, "Uninstaller DOS Menus →", fill="#00aaaa", fg="#000000", font_size=9.2, radius=4, link_to="30b-uninstaller-dos-menus"),
    ]
    cd_help_win = _cli_tui_panel(
        "CliCdHelpSubMenu",
        742,
        468,
        710,
        362,
        " 7ZLAF STUDIO PORTABLE   Encode  Album  Decode  Tags  CD  Play  Help",
        "v0.0.6.2-b5 ",
        "F1 Help   F10 Quit   Up/Dn Select   Enter Run   Q Quit",
        cd_help_body,
    )

    children: list = [
        Rect("Bg30a", 0, 0, w, h, fill=LinearGradient(135, [GradientStop(0.0, "#101621"), GradientStop(1.0, "#0a0e16")])),
        Text("Title30a", 30, 22, "Terminal Menus — 7zlaf-cli Interactive DOS Main Menu (All 14 Items) & Sub-Menus", font_size=21.5, color="#e8f3fb", font_weight="Bold"),
        Text("Sub30a", 30, 52, "Verbatim from apps/cli/zlaf_cli.cpp MenuItem items[], ShellUi::menu_bar(), and kShellStatus", font_size=11.3, color="#8ea4be"),
        main_win,
        encode_win,
        cd_help_win,
    ]
    return Artboard(
        slug="30a-cli-dos-shell-menus",
        name="Terminal Menus — 7zlaf-cli Interactive DOS Main Menu (All 13 Items) & Sub-Menus",
        width=w,
        height=h,
        fill="#101621",
        children=children,
        category=CAT_PLATFORM,
    )


def _build_30b_uninstaller_dos_menus() -> Artboard:
    w, h = 1400.0, 840.0

    # Left: Main [1-3] toggle/action menu (7ZLAF-Studio-Uninstall.ps1:1380-1425)
    main_body: list = [
        Text("UM_Hdr", 26, 52, "7ZLAF Studio Uninstaller (Windows)", font_size=11.0, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("UM_Acct", 26, 74, "Account: TenPanda   |   Your music files are NEVER deleted.", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Line("UM_Rule", 22, 96, 470, 96, stroke="#55ffff", stroke_width=0.8),
        Text("UM_DH", 26, 114, "WHAT WAS FOUND ON THIS COMPUTER:", font_size=10.0, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("UM_D1", 30, 138, "• Installer registrations : 1", font_size=9.8, color="#ffffff", font_family="Consolas"),
        Text("UM_D2", 30, 160, "• Leftover folders        : 1", font_size=9.8, color="#ffffff", font_family="Consolas"),
        Text("UM_D3", 30, 182, "• Shortcuts               : 2", font_size=9.8, color="#ffffff", font_family="Consolas"),
        Text("UM_OH", 26, 218, "OPTIONS (press 1-3 or Space to toggle):", font_size=10.0, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("UM_O1", 30, 244, "[1] [ ] Purge leftover files & saved settings too", font_size=9.5, color="#ffffff", font_family="Consolas"),
        Text("UM_O2", 30, 268, "[2] [ ] Clean registrations of all users too", font_size=9.5, color="#ffffff", font_family="Consolas"),
        Text("UM_O3", 30, 292, "[3] [√] Test mode (dry run, change nothing)", font_size=9.5, color="#55ff55", font_family="Consolas", font_weight="Bold"),
        Text("UM_AH", 26, 330, "ACTIONS:", font_size=10.0, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("UM_A1", 30, 356, "[L] View exact list of items to remove", font_size=9.6, color="#ffffff", font_family="Consolas"),
        Rect("UM_Sel", 22, 380, 448, 26, fill="#00aaaa"),
        Text("UM_A2", 28, 385, "► [U] RUN TEST (PREVIEW ONLY, CHANGE NOTHING) ->", font_size=9.4, color="#000000", font_family="Consolas", font_weight="Bold"),
        Text("UM_A3", 30, 414, "[Q] Cancel and exit (change nothing)", font_size=9.6, color="#ffffff", font_family="Consolas"),
        Rect("UM_Box", 24, 462, 444, 72, fill="#000060", stroke="#ffff55", stroke_width=0.9),
        Text("UM_B1", 34, 474, "TEST MODE: Will preview only - nothing will be deleted.", font_size=8.9, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("UM_B2", 34, 496, "Log file: %TEMP%\\7zlaf-uninstall.log", font_size=9.0, color="#d0d8e8", font_family="Consolas"),
        Text("UM_B3", 34, 514, "Settings in HKCU kept unless Purge is ticked.", font_size=8.8, color="#55ffff", font_family="Consolas"),
    ]
    main_un = _cli_tui_panel(
        "UninstMainWin",
        28,
        88,
        492,
        702,
        " 7ZLAF STUDIO UNINSTALLER   Options   List   Help",
        "v0.0.6.2-b5 ",
        "F1 Help   F10 Quit   Up/Dn Move   Enter Select   1-3 Toggle   Q Quit",
        main_body,
    )

    # Center: Discovery Preview (Show-DosPreview verbatim)
    prev_body: list = [
        Text("PV_Hdr", 24, 52, "Exact Items Selected for Removal", font_size=10.6, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("PV_Sub", 24, 72, "Showing 1-8 of 8 line(s)  (Show-DosPreview)", font_size=9.1, color="#aaaaaa", font_family="Consolas"),
        Line("PV_Rule", 22, 92, 412, 92, stroke="#55ffff", stroke_width=0.8),
        Text("PV_1", 26, 110, "• MSI {6C9F0F19-76AF-...}", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("PV_2", 36, 130, "7ZLAF Studio 0.0.6.2-b5 (0.6.23)", font_size=8.8, color="#55ffff", font_family="Consolas"),
        Text("PV_3", 26, 158, "• Folder:", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("PV_4", 36, 178, "%LOCALAPPDATA%\\Programs\\7ZLAF Studio", font_size=8.5, color="#d0d8e8", font_family="Consolas"),
        Text("PV_5", 26, 206, "• Shortcut (Start Menu):", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("PV_6", 36, 226, "7ZLAF Studio.lnk", font_size=8.8, color="#d0d8e8", font_family="Consolas"),
        Text("PV_7", 26, 254, "• HKCU Explorer Menu & ProgID:", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("PV_8", 32, 274, "TenPandaBNM.7ZLAFStudio.AudioFile", font_size=8.3, color="#d0d8e8", font_family="Consolas"),
        Text("PV_9", 26, 302, "• User PATH entry:", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("PV_10", 36, 322, "Removed when CLI was installed", font_size=8.8, color="#55ff55", font_family="Consolas"),
        Rect("PV_Keep", 24, 378, 386, 66, fill="#003020", stroke="#55ff55", stroke_width=0.9),
        Text("PV_K1", 34, 392, "PRESERVED (NOT IN LIST):", font_size=9.2, color="#55ff55", font_family="Consolas", font_weight="Bold"),
        Text("PV_K2", 34, 412, "• Your music files are NEVER deleted.", font_size=8.8, color="#d8ffe6", font_family="Consolas"),
        Text("PV_K3", 34, 428, "• Saved settings kept unless Purge ticked.", font_size=8.6, color="#d8ffe6", font_family="Consolas"),
    ]
    prev_un = _cli_tui_panel(
        "UninstPreviewWin",
        536,
        88,
        434,
        702,
        " 7ZLAF STUDIO UNINSTALLER   Options   List   Help",
        "8 line(s) ",
        "Up/Dn Scroll   PgUp/PgDn Page   F1 Help   Q/Esc/Enter Back",
        prev_body,
    )

    # Right: Confirmation Prompt (Show-DosConfirm verbatim)
    conf_body: list = [
        Text("CF_Hdr", 24, 52, "Confirm Uninstall", font_size=11.0, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("CF_Sub", 24, 72, "User: TenPanda  (Show-DosConfirm)", font_size=9.1, color="#aaaaaa", font_family="Consolas"),
        Line("CF_Rule", 22, 92, 364, 92, stroke="#55ffff", stroke_width=0.8),
        Text("CF_L0", 24, 112, "Ready to uninstall 7ZLAF Studio:", font_size=9.5, color="#ffffff", font_family="Consolas"),
        Text("CF_L1", 24, 142, "• Installer registrations : 1", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("CF_L2", 24, 164, "• Leftover folders        : 1", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("CF_L3", 24, 186, "• Shortcuts               : 2", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("CF_L4", 24, 212, "• Saved settings          : KEPT SAFE", font_size=9.2, color="#55ff55", font_family="Consolas", font_weight="Bold"),
        Text("CF_L5", 24, 234, "• Other users             : left alone", font_size=9.2, color="#ffffff", font_family="Consolas"),
        Text("CF_L6", 24, 256, "• Your music files        : SAFE", font_size=9.2, color="#55ff55", font_family="Consolas", font_weight="Bold"),
        Rect("CF_Warn", 24, 304, 338, 92, fill="#550000", stroke="#ff5555", stroke_width=1.2),
        Text("CF_W1", 34, 318, "Press Y to confirm and uninstall now.", font_size=9.4, color="#ffff55", font_family="Consolas", font_weight="Bold"),
        Text("CF_W2", 34, 342, "Press N or Esc to go back to the menu.", font_size=9.1, color="#ffffff", font_family="Consolas"),
        Text("CF_W3", 34, 366, "UAC runs ONLY after you confirm.", font_size=8.9, color="#ffb8b8", font_family="Consolas"),
        _pill_chip("CF_Yes", 28, 424, 158, 28, "[Y] Uninstall Now", fill="#aa2222", fg="#ffffff", font_size=9.4, radius=4),
        _pill_chip("CF_No", 200, 424, 158, 28, "[N] Go Back", fill="#00aaaa", fg="#000000", font_size=9.4, radius=4),
        _pill_chip("LinkBack29a", 28, 520, 330, 26, "← Windows MSI Wizard Menus (29a)", fill="#0000aa", fg="#55ffff", stroke="#55ffff", font_size=9.2, radius=4, link_to="29a-windows-msi-wizard-menus"),
        _pill_chip("BackStudio30b", 28, 556, 330, 26, "[Q] Quit & Back to Studio (01)", fill="#00aaaa", fg="#000000", font_size=9.2, radius=4, link_to="01-music-player-dark"),
    ]
    conf_un = _cli_tui_panel(
        "UninstConfirmWin",
        986,
        88,
        386,
        702,
        " 7ZLAF STUDIO UNINSTALLER   Options   List   Help",
        "v0.0.6.2-b5 ",
        "Y Yes, Uninstall Now   N/Esc Go Back   F1 Help",
        conf_body,
    )

    children: list = [
        Rect("Bg30b", 0, 0, w, h, fill=LinearGradient(135, [GradientStop(0.0, "#101621"), GradientStop(1.0, "#0a0e16")])),
        Text("Title30b", 28, 22, "Terminal Menus — Interactive DOS Uninstaller Main Menu, Discovery & Confirmation", font_size=21.5, color="#e8f3fb", font_weight="Bold"),
        Text("Sub30b", 28, 52, "Verbatim from packaging/windows/uninstall/7ZLAF-Studio-Uninstall.ps1 (no zlaf_uninstall.cpp in repo) — ProgID TenPandaBNM.7ZLAFStudio.AudioFile", font_size=10.8, color="#8ea4be"),
        main_un,
        prev_un,
        conf_un,
    ]
    return Artboard(
        slug="30b-uninstaller-dos-menus",
        name="Terminal Menus — Interactive DOS Uninstaller Main Menu, Discovery & Confirmation",
        width=w,
        height=h,
        fill="#101621",
        children=children,
        category=CAT_PLATFORM,
    )


def build_platform_artboards() -> list[Artboard]:
    """Return all 4 Desktop Platform Installer / Explorer Context / CLI DOS / Uninstaller TUI artboards."""
    return [
        _build_29a_windows_msi_wizard_menus(),
        _build_29b_linux_setup_and_desktop_menu(),
        _build_30a_cli_dos_shell_menus(),
        _build_30b_uninstaller_dos_menus(),
    ]


# ---------------------------------------------------------------------------
# Standalone Android & Android Auto Artboards (15 artboards, internal a00..a14 links ONLY)
# ---------------------------------------------------------------------------

def _build_a00_android_design_system() -> Artboard:
    w, h = 1440.0, 1020.0

    # Section 1: Era Swatches
    era_swatches = [
        ("Material 3\nExpressive", "API 36+", M3_PRIMARY, M3_PRIMARY_CONT, M3_BG),
        ("Material You\n(Monet)", "API 31–35", MY_PRIMARY, MY_CONTAINER, MY_BG),
        ("M3 Classic\n(7ZLAF)", "API 31–35", M3C_PRIMARY, M3C_CONTAINER, "#0f1417"),
        ("Google\nMaterial 2", "API 29–30", "#8ab4f8", "#174ea6", "#121212"),
        ("Android 9\nPie", "API 28", "#669df6", "#1957b8", "#202124"),
        ("Material 1\n(Oreo)", "API 26–27", "#80cbc4", "#00695c", "#212121"),
        ("Holo Classic\nHeritage", "Android 4.x", HOLO_BLUE, "#006b8f", HOLO_BG),
        ("OLED Black\n#000000", "Dev Mode", OLED_CYAN, "#09214a", OLED_BG),
    ]
    swatch_nodes: list = []
    for i, (label, badge, acc, cont, bg_hex) in enumerate(era_swatches):
        sx = 36.0 + i * 172.0
        swatch_nodes.append(
            Group(
                name=f"EraSwatch_{i}",
                x=sx,
                y=116,
                children=[
                    Rect(f"ES_Card_{i}", 0, 0, 160, 140, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=16),
                    Rect(f"ES_Prev_{i}", 10, 10, 140, 56, fill=bg_hex, stroke=acc, stroke_width=1.0, radius=10),
                    Rect(f"ES_Pill_{i}", 20, 22, 66, 16, fill=cont, radius=8),
                    Circle(f"ES_Dot_{i}", 120, 38, 12, fill=acc),
                    Text(f"ES_Name_{i}", 12, 76, label, font_size=11.0, color=M3_TEXT, font_weight="Bold", line_height=14),
                    Text(f"ES_Badge_{i}", 12, 114, f"{badge} · {acc.upper()}", font_size=8.6, color=acc, font_family="Consolas"),
                ],
            )
        )

    # Section 2: 384x384 Float B-Spline + AGSL Dithered Blur Matrix (Off, 8px, 16px, 24px)
    blur_steps = [
        ("Off (0 px)", "Sharp artwork · OLED default", None),
        ("8 px Float Blur", "Subtle backdrop wash", Blur(amount=8.0, brightness=-2.0, fill_opacity=1.0, background=False)),
        ("16 px Float Blur", "Default M3 Player backdrop", Blur(amount=16.0, brightness=-4.0, fill_opacity=1.0, background=False)),
        ("24 px Float Blur", "AGSL TPDF-dithered max", Blur(amount=24.0, brightness=-6.0, fill_opacity=1.0, background=False)),
    ]
    blur_nodes: list = []
    for i, (b_lbl, b_sub, b_obj) in enumerate(blur_steps):
        bx = 36.0 + i * 344.0
        blur_nodes.append(
            Group(
                name=f"BlurMatrix_{i}",
                x=bx,
                y=316,
                children=[
                    ImageRect(
                        f"BM_Img_{i}",
                        0,
                        0,
                        328,
                        220,
                        image_path=DEMO_COVER_ART_PATH,
                        scale_behavior="cover",
                        radius=20,
                        blur=b_obj,
                        stroke=M3_OUTLINE_VAR,
                        stroke_width=1.0,
                    ),
                    # Frosted glass card floating over blurred artwork (Background Blur!)
                    _frosted_rect(
                        f"BM_Glass_{i}",
                        16,
                        148,
                        296,
                        56,
                        tint="#141724",
                        fill_opacity=0.68,
                        blur_amount=16.0 if i > 0 else 10.0,
                        stroke="#ffffff",
                        stroke_alpha=0.22,
                        radius=14,
                    ),
                    Text(f"BM_T_{i}", 28, 158, b_lbl, font_size=12.5, color="#ffffff", font_weight="Bold"),
                    Text(f"BM_S_{i}", 28, 178, b_sub, font_size=9.8, color="#d0daf0"),
                ],
            )
        )

    # Section 3: Core Android Components Showcase
    comp_cards = Group(
        name="AndroidComponentsRow",
        x=36,
        y=594,
        children=[
            # 1. Frosted M3 Glass Card + QueueTogglePill + Track|Album Scrubber
            Rect("Comp1Bg", 0, 0, 444, 340, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=22),
            ImageRect("Comp1Art", 16, 16, 412, 130, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=16, blur=Blur(amount=14.0, background=False)),
            _frosted_rect("Comp1Glass", 30, 32, 384, 98, tint="#1a1d2b", fill_opacity=0.72, blur_amount=18.0, stroke="#ffffff", stroke_alpha=0.2, radius=16),
            Text("Comp1GH", 46, 44, "Frosted M3 Glass Card (Background Blur)", font_size=12.5, color="#ffffff", font_weight="Bold"),
            Text("Comp1GS", 46, 66, "Blur(18.0, fill_opacity=0.76, background=True)\nRendered over linear-light RGBA_F16 artwork", font_size=9.8, color="#d5dcf0", line_height=14),
            Text("Comp1PillsLbl", 20, 166, "QueueTogglePill & Chapter Scrubber Segmented Toggle", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
            _pill_chip("DemoQueuePill", 20, 192, 136, 36, "Queue · 12", fill=M3_SURFACE_HIGH, fg=M3_PRIMARY, stroke=M3_PRIMARY, font_size=11.0, icon_name="play_queue", icon_size=15, link_to="a04-android-queue-and-add-menu"),
            _pill_chip("DemoExpandPill", 168, 192, 128, 36, "Split View", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, font_size=11.0, link_to="a01-android-now-playing-m3"),
            # Track | Album segmented scrubber
            Rect("DemoSegBg", 20, 248, 148, 28, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=14),
            Rect("DemoSegOn", 22, 250, 72, 24, fill=M3_PRIMARY_CONT, radius=12),
            Text("DemoSegT", 22, 256, "Track", font_size=10.2, color=M3_ON_PRIMARY_CONT, font_weight="Bold", align="center", width=72),
            Text("DemoSegA", 94, 256, "Album", font_size=10.2, color=M3_TEXT_DIM, align="center", width=72),
            Rect("DemoSeekTrk", 20, 294, 404, 6, fill=M3_SURFACE_HIGH, radius=3),
            Rect("DemoSeekFil", 20, 294, 214, 6, fill=M3_PRIMARY, radius=3),
            Circle("DemoSeekThm", 234, 297, 8, fill=M3_PRIMARY, stroke=M3_BG, stroke_width=2.0),

            # 2. DropdownMenu & AlertDialog specimens
            Rect("Comp2Bg", 464, 0, 444, 340, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=22),
            Text("Comp2Hdr", 484, 18, "DropdownMenu & AlertDialog Specimens", font_size=12.5, color=M3_TEXT, font_weight="Bold"),
            Text("Comp2Sub1", 484, 42, "ADD TO QUEUE DROPDOWNMENU", font_size=9.2, color=M3_PRIMARY, font_weight="Bold"),
            Rect("Comp2Drop", 484, 62, 200, 92, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=1.0, radius=12, shadow=DropShadow(0, 6, 16, "#000000", 0.4)),
            make_icon("single_track", 500, 78, size=18, color=M3_TEXT),
            Text("Comp2DO1", 528, 79, "Add files", font_size=11.5, color=M3_TEXT, font_weight="Semibold"),
            Line("Comp2DL", 494, 108, 674, 108, stroke=M3_OUTLINE_VAR, stroke_width=0.7),
            make_icon("folder", 500, 120, size=18, color=M3_TEXT),
            Text("Comp2DO2", 528, 121, "Add folder", font_size=11.5, color=M3_TEXT, font_weight="Semibold"),

            Text("Comp2Sub2", 484, 174, "ALERTDIALOG (TAG LOOKUP / CONFIRM)", font_size=9.2, color=M3_PRIMARY, font_weight="Bold"),
            Rect("Comp2Dlg", 484, 194, 404, 126, fill="#222531", stroke=M3_OUTLINE_VAR, stroke_width=1.0, radius=22, shadow=DropShadow(0, 8, 22, "#000000", 0.45)),
            Text("Comp2DlgT", 504, 212, "Lookup results", font_size=14.5, color=M3_TEXT, font_weight="Bold"),
            Text("Comp2DlgB", 504, 236, "Solar Drift (Live Master) — TenPanda Ensemble (MusicBrainz)\nNebula Sessions (Deluxe) — TenPanda Ensemble (iTunes)", font_size=9.8, color=M3_TEXT_DIM, line_height=16),
            _pill_chip("Comp2DlgBtn", 796, 280, 74, 28, "Close", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, font_size=10.5, link_to="a05-android-tag-editor-and-dialogs"),

            # 3. ModalBottomSheet & Quick Artboard Jump Map
            Rect("Comp3Bg", 928, 0, 440, 340, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=22),
            Text("Comp3Hdr", 948, 18, "ModalBottomSheet & Flow Index (a01–a14)", font_size=12.5, color=M3_TEXT, font_weight="Bold"),
            Rect("Comp3Sheet", 948, 48, 400, 120, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=(24, 24, 10, 10)),
            Rect("Comp3Handle", 1128, 58, 40, 4, fill=M3_OUTLINE, radius=2),
            Text("Comp3ST", 968, 76, "Open-Source Licences ModalBottomSheet", font_size=11.5, color=M3_TEXT, font_weight="Bold"),
            Text("Comp3SS", 968, 96, "Searchable offline assets/OPEN_SOURCE_LICENSES.txt\n56 audited Cargo crates · Zero GPL/LGPL/AGPL", font_size=9.4, color=M3_TEXT_DIM, line_height=14),
            _pill_chip("Comp3Open", 968, 132, 132, 26, "Open Sheet (a06)", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, font_size=9.8, link_to="a06-android-changelog-and-licenses-sheet"),

            Text("Comp3NavLbl", 948, 184, "INTERACTIVE PROTOTYPE JUMP LINKS", font_size=9.2, color=M3_PRIMARY, font_weight="Bold"),
            _pill_chip("J_a01", 948, 206, 126, 28, "a01 Split View", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, font_size=9.4, link_to="a01-android-now-playing-m3"),
            _pill_chip("J_a02", 1084, 206, 126, 28, "a02 Collapsed", fill=M3_SURFACE_HIGH, fg=M3_TEXT, font_size=9.4, link_to="a02-android-now-playing-collapsed"),
            _pill_chip("J_a03", 1220, 206, 126, 28, "a03 OLED Black", fill=OLED_BG, fg=OLED_CYAN, stroke=OLED_COBALT, font_size=9.4, link_to="a03-android-now-playing-oled"),
            _pill_chip("J_a07", 948, 244, 126, 28, "a07 Settings Root", fill=M3_SURFACE_HIGH, fg=M3_TEXT, font_size=9.4, link_to="a07-android-settings-root-menu"),
            _pill_chip("J_a10", 1084, 244, 126, 28, "a10 Audio & EQ", fill=M3_SURFACE_HIGH, fg=M3_TEXT, font_size=9.4, link_to="a10-android-settings-audio-dsp"),
            _pill_chip("J_a12", 1220, 244, 126, 28, "a12 Developer", fill=M3_SURFACE_HIGH, fg=M3_TEXT, font_size=9.4, link_to="a12-android-developer-menu"),
            _pill_chip("J_a13", 948, 282, 194, 28, "a13 Android Auto Browse", fill="#19334d", fg="#7ad0f0", stroke="#7ad0f0", font_size=9.4, link_to="a13-android-auto-browse-menus"),
            _pill_chip("J_a14", 1152, 282, 194, 28, "a14 Android Auto Player", fill="#19334d", fg="#7ad0f0", stroke="#7ad0f0", font_size=9.4, link_to="a14-android-auto-now-playing"),
        ],
    )

    children: list = [
        Rect("A00Bg", 0, 0, w, h, fill=LinearGradient(165, [GradientStop(0.0, "#121318"), GradientStop(1.0, "#0b0d13")])),
        ImageRect("A00HdrLogo", 36, 26, 48, 48, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"),
        Text("A00Title", 96, 24, "Android Design System — Era Themes, Float Blur (4–24px) & Components", font_size=23.0, color=M3_TEXT, font_weight="Bold", width=920),
        Text("A00Sub", 96, 56, "7ZLAF Player for Android (v0.0.0.8-a · API 26–36+) · M3 Expressive, Material You, Holo, OLED #000000 & AGSL float blurs", font_size=11.5, color=M3_TEXT_DIM, width=920),
        # Brand Badge Specimen (both official Android Player logo variants)
        Group(
            name="A00BrandSpecimen",
            x=1044,
            y=18,
            children=[
                Rect("BS_Bg", 0, 0, 360, 62, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=16),
                Rect("BS_M3Box", 10, 9, 44, 44, fill="#1f2338", stroke=M3_PRIMARY, stroke_width=0.8, radius=11),
                ImageRect("BS_M3Logo", 16, 15, 32, 32, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"),
                Text("BS_M3T", 62, 16, "M3 Vector", font_size=10.2, color=M3_TEXT, font_weight="Bold"),
                Text("BS_M3S", 62, 32, "player_logo_vector.xml", font_size=8.0, color=M3_PRIMARY, font_family="Consolas"),
                Line("BS_Sep", 184, 12, 184, 50, stroke=M3_OUTLINE_VAR, stroke_width=0.8),
                Rect("BS_PngBox", 196, 9, 44, 44, fill="#0f1722", stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=11),
                ImageRect("BS_PngLogo", 202, 15, 32, 32, image_path=ANDROID_LOGO_PATH, scale_behavior="contain"),
                Text("BS_PngT", 248, 16, "Full Colour", font_size=10.2, color=M3_TEXT, font_weight="Bold"),
                Text("BS_PngS", 248, 32, "drawable/player_logo", font_size=8.0, color=M3_TEXT_DIM, font_family="Consolas"),
            ],
        ),
        Text("A00Sec1", 36, 94, "1. ERA DESIGN SCHEMES & COLOR SWATCHES (AndroidDesignThemes.kt)", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
        *swatch_nodes,
        Text("A00Sec2", 36, 288, "2. 384×384 FLOAT B-SPLINE + AGSL DITHERED BLUR MATRIX  (ImageRect + Native XD Object & Background Blur)", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
        *blur_nodes,
        Text("A00Sec3", 36, 566, "3. FROSTED GLASS, DROPDOWNMENU, MODALBOTTOMSHEET, ALERTDIALOG, QUEUETOGGLEPILL & SCRUBBER", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
        comp_cards,
        Text("A00Foot", 36, 964, "Note: All internal links stay inside 7ZLAF-Player-Android-UI.xd (a00–a14, a00b). OLED Pure Black disables blur entirely.", font_size=10.0, color=M3_TEXT_DIM),
        _pill_chip("A00_ToUiKit", 1188, 956, 216, 30, "Material 3 UI Kit (a00b) →", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=10.0, link_to="a00b-google-material-ui-kit-sheet"),
    ]

    return Artboard(
        slug="a00-android-design-system",
        name="Android Design System — Era Themes, Float Blur (4–24px) & Components",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_DS,
    )


_SPECTRUM_15 = [
    0.34, 0.56, 0.80, 0.96, 0.88, 0.72, 0.84, 0.68,
    0.58, 0.64, 0.46, 0.39, 0.28, 0.32, 0.21,
]


def _queue_section_divider(name: str, x: float, y: float, w: float, label: str, count: int, oled: bool = False) -> Group:
    accent = OLED_CYAN if oled else M3_PRIMARY
    line_col = OLED_BORDER if oled else M3_OUTLINE_VAR
    pill_bg = OLED_SURFACE_HIGH if oled else M3_SURFACE_HIGH
    pill_fg = OLED_TEXT_DIM if oled else M3_TEXT_DIM
    lbl_w = max(46.0, len(label) * 7.8 + 8.0)
    return Group(
        name=name,
        x=x,
        y=y,
        children=[
            Text(f"{name}_Lbl", 2, 3, label, font_size=9.5, color=accent, font_weight="Bold", width=lbl_w),
            Line(f"{name}_Line", lbl_w + 8, 9, w - 42, 9, stroke=line_col, stroke_width=0.9, opacity=0.65),
            Rect(f"{name}_PillBg", w - 34, 0, 32, 18, fill=pill_bg, radius=9),
            Text(f"{name}_PillTxt", w - 34, 3, str(count), font_size=9.0, color=pill_fg, font_weight="Semibold", align="center", width=32),
        ],
    )


def _real_queue_row(
    name: str,
    x: float,
    y: float,
    w: float,
    title: str,
    subtitle: str,
    art_palette: str | None = "nebula",
    use_logo_fallback: bool = False,
    oled: bool = False,
    link_to: str | None = None,
) -> Group:
    row_bg = "#111116" if oled else M3_SURFACE
    row_stroke = OLED_BORDER if oled else M3_OUTLINE_VAR
    txt_col = OLED_TEXT if oled else M3_TEXT
    dim_col = OLED_TEXT_DIM if oled else M3_TEXT_DIM
    thumb_node = (
        _logo_thumb(f"{name}_Thumb", 10, 9, 44, use_m3=(not oled), bg="#0f1722" if oled else "#171b28", radius=10, pad=5)
        if use_logo_fallback or art_palette is None
        else _album_art_card(f"{name}_Thumb", 10, 9, 44, radius=10, palette=art_palette, use_demo_image=(art_palette == "nebula"))
    )
    return Group(
        name=name,
        x=x,
        y=y,
        link_to=link_to,
        children=[
            Rect(f"{name}_Bg", 0, 0, w, 62, fill=row_bg, stroke=row_stroke, stroke_width=0.7 if oled else 0.5, stroke_alpha=0.55 if oled else 0.35, radius=14),
            thumb_node,
            Text(f"{name}_Title", 66, 13, title, font_size=12.8, color=txt_col, font_weight="Semibold", width=w - 134),
            Text(f"{name}_Sub", 66, 33, subtitle, font_size=9.8, color=dim_col, width=w - 134),
            # Drag handle (two subtle bars) + remove X
            Line(f"{name}_DragA", w - 54, 27, w - 38, 27, stroke=dim_col, stroke_width=1.6, opacity=0.75),
            Line(f"{name}_DragB", w - 54, 34, w - 38, 34, stroke=dim_col, stroke_width=1.6, opacity=0.75),
            make_icon("close", w - 28, 23, size=15, color=dim_col, opacity=0.8),
        ],
    )


def _player_top_bar(
    split_or_collapsed: str,
    oled: bool = False,
) -> Group:
    """Exact PlayerScreen.kt:748-782 top chrome: QueueTogglePill left, [Edit tags] + [Settings] right."""
    w_pill = 122.0
    pill_target = "a02-android-now-playing-collapsed" if split_or_collapsed == "split" else "a01-android-now-playing-m3"
    pill_bg = OLED_SURFACE_HIGH if oled else M3_SURFACE_HIGH
    pill_alpha = 1.0 if oled else 0.72
    pill_stroke = OLED_BORDER if oled else M3_OUTLINE
    fg = OLED_TEXT if oled else M3_TEXT
    btn_blur = None if oled else Blur(14.0, 2.0, 0.72, True)
    return Group(
        name="PlayerTopBar",
        x=0,
        y=42,
        children=[
            _pill_chip(
                "QueueTogglePill",
                20,
                0,
                w_pill,
                42,
                "Queue · 12",
                fill=pill_bg,
                fill_alpha=pill_alpha,
                fg=fg,
                stroke=pill_stroke,
                stroke_alpha=0.75 if oled else 0.55,
                font_size=11.5,
                icon_name="play_queue",
                icon_size=16,
                radius=21,
                blur=btn_blur,
                link_to=pill_target,
            ),
            Group(
                name="TopEditTagsBtn",
                x=278,
                y=0,
                link_to="a05-android-tag-editor-and-dialogs",
                children=[
                    Rect("TET_Bg", 0, 0, 42, 42, fill=pill_bg, fill_alpha=pill_alpha, stroke=pill_stroke, stroke_width=1.0, radius=21, blur=btn_blur),
                    make_icon("metadata", 12, 12, size=18, color=fg),
                ],
            ),
            Group(
                name="TopSettingsBtn",
                x=328,
                y=0,
                link_to="a07-android-settings-root-menu",
                children=[
                    Rect("TS_Bg", 0, 0, 42, 42, fill=pill_bg, fill_alpha=pill_alpha, stroke=pill_stroke, stroke_width=1.0, radius=21, blur=btn_blur),
                    make_icon("settings", 12, 12, size=18, color=fg),
                ],
            ),
        ],
    )


def _pinned_transport_dock(
    y: float,
    oled: bool = False,
    compact: bool = False,
) -> Group:
    """Exact PlayerScreen.kt:907-1138 pinned transport & volume dock centered on cx=195.0.

    Transport button order (5 circles): Loop (44) · SkipPrevious (52) · Pause (64) · SkipNext (52) · Shuffle (44).
    """
    accent = OLED_CYAN if oled else M3_PRIMARY
    accent_cont = "#0c1f36" if oled else M3_PRIMARY_CONT
    on_accent = OLED_ON_ACCENT if oled else M3_ON_PRIMARY
    surf_high = OLED_SURFACE_HIGH if oled else M3_SURFACE_HIGH
    border = OLED_BORDER if oled else M3_OUTLINE
    txt = OLED_TEXT if oled else M3_TEXT
    dim = OLED_TEXT_DIM if oled else M3_TEXT_DIM
    bg = OLED_BG if oled else M3_BG

    # Exact symmetric center x=195.0 with 10..12px gaps
    gap = 10.0 if compact else 12.0
    # Center Pause: cx=195 (r=32 -> 163..227)
    # Prev: right edge = 163 - gap -> cx = 163 - gap - 26
    # Loop: right edge = prev_left - gap -> cx = prev_left - gap - 22
    play_cx = 195.0
    prev_cx = play_cx - 32.0 - gap - 26.0
    loop_cx = prev_cx - 26.0 - gap - 22.0
    next_cx = play_cx + 32.0 + gap + 26.0
    shuf_cx = next_cx + 26.0 + gap + 22.0
    ty = 96.0 if compact else 108.0

    # Volume row
    vy = ty + 46.0
    vol_children: list = [
        make_icon("volume", 26, vy + 2, size=18, color=dim),
    ]
    if oled:
        vol_children.extend(
            [
                Rect("VolTrack", 56, vy + 9, 224, 4, fill=surf_high, radius=2),
                Rect("VolFill", 56, vy + 9, 224, 4, fill=accent, radius=2),
                Circle("VolThumb", 280, vy + 11, 6.5, fill=accent),
                _pill_chip("DspBypassPill", 290, vy + 1, 78, 20, "DSP bypass", fill=accent_cont, fg=accent, stroke=accent, stroke_alpha=0.45, font_size=8.4, radius=10),
            ]
        )
    else:
        vol_children.extend(
            [
                Rect("VolTrack", 56, vy + 9, 306, 4, fill=surf_high, radius=2),
                Rect("VolFill", 56, vy + 9, 238, 4, fill=accent, radius=2),
                Circle("VolThumb", 294, vy + 11, 6.5, fill=accent),
            ]
        )

    return Group(
        name="PinnedTransportDock",
        x=0,
        y=y,
        children=[
            # Centered SingleChoiceSegmentedButtonRow: [✓ Track | Album]
            Rect("ScrubSegBg", 115, 0, 160, 30, fill=surf_high, stroke=border, stroke_width=0.9, stroke_alpha=0.65, radius=15),
            Rect("ScrubSegOn", 116, 1, 79, 28, fill=accent_cont, radius=(14, 0, 0, 14)),
            Line("ScrubSegDiv", 195, 0, 195, 30, stroke=border, stroke_width=0.9, opacity=0.65),
            Path("ScrubSegChk", 126, 10, "M1 5 L4 8 L9 2", width=10, height=10, viewbox_w=11, viewbox_h=10, stroke=accent if oled else M3_ON_PRIMARY_CONT, stroke_width=1.8),
            Text("ScrubSegTrack", 139, 8, "Track", font_size=10.2, color=accent if oled else M3_ON_PRIMARY_CONT, font_weight="Bold"),
            Text("ScrubSegAlbum", 195, 8, "Album", font_size=10.2, color=dim, align="center", width=80),
            # Full-width seek Slider with subtle album-track boundary ticks
            Rect("SeekTrack", 22, 42, 346, 5, fill=surf_high, radius=2.5),
            Rect("SeekFill", 22, 42, 172, 5, fill=accent, radius=2.5),
            Rect("SeekTick1", 92, 39, 1.5, 11, fill=txt, opacity=0.45, radius=0.8),
            Rect("SeekTick2", 168, 39, 1.5, 11, fill=txt, opacity=0.45, radius=0.8),
            Rect("SeekTick3", 244, 39, 1.5, 11, fill=txt, opacity=0.45, radius=0.8),
            Rect("SeekTick4", 312, 39, 1.5, 11, fill=txt, opacity=0.45, radius=0.8),
            Circle("SeekThumb", 194, 44.5, 8.0, fill=accent, stroke=bg, stroke_width=2.0),
            Text("SeekElapsed", 24, 54, "02:48", font_size=10.0, color=dim),
            Text("SeekDuration", 304, 54, "05:37", font_size=10.0, color=dim, align="right", width=62),
            # Exact 5-circle transport order: Loop · Prev · Pause · Next · Shuffle
            Circle("TransportLoopBg", loop_cx, ty, 22, fill=accent_cont, stroke=accent, stroke_width=1.0, opacity=0.95),
            make_icon("loop", loop_cx - 10, ty - 10, size=20, color=accent),
            Rect("LoopAllBadge", loop_cx + 4, ty + 9, 21, 11, fill=accent, radius=5.5),
            Text("LoopAllTxt", loop_cx + 4, ty + 10.5, "ALL", font_size=6.5, color=on_accent, font_weight="Bold", align="center", width=21),
            Circle("TransportPrevBg", prev_cx, ty, 26, fill=surf_high),
            make_icon("prev", prev_cx - 13, ty - 13, size=26, color=txt),
            Circle("TransportPlayBg", play_cx, ty, 32, fill=accent, shadow=None if oled else DropShadow(0, 6, 16, "#000000", 0.42)),
            make_icon("pause", play_cx - 16, ty - 16, size=32, color=on_accent),
            Circle("TransportNextBg", next_cx, ty, 26, fill=surf_high),
            make_icon("next", next_cx - 13, ty - 13, size=26, color=txt),
            Circle("TransportShuffleBg", shuf_cx, ty, 22, fill=surf_high, stroke=border, stroke_width=1.0),
            make_icon("shuffle", shuf_cx - 10, ty - 10, size=20, color=dim),
            *vol_children,
        ],
    )


def _split_queue_panel(y: float, h: float, oled: bool = False) -> Group:
    """Lower QueuePanel in Split View (PlayerScreen.kt:1735-2040)."""
    panel_bg = OLED_SURFACE if oled else "#171922"
    panel_stroke = OLED_BORDER if oled else M3_OUTLINE_VAR
    txt = OLED_TEXT if oled else M3_TEXT
    dim = OLED_TEXT_DIM if oled else M3_TEXT_DIM
    accent = OLED_CYAN if oled else M3_PRIMARY
    add_bg = "#0c1f36" if oled else M3_PRIMARY_CONT
    add_fg = OLED_CYAN if oled else M3_ON_PRIMARY_CONT
    ctrl_bg = OLED_SURFACE_HIGH if oled else M3_SURFACE_HIGH
    return Group(
        name="SplitQueuePanel",
        x=0,
        y=y,
        children=[
            Rect("SQP_Bg", 0, 0, 390, h, fill=panel_bg, stroke=panel_stroke, stroke_width=0.9 if oled else 0.7, stroke_alpha=0.6 if oled else 0.36, radius=(28, 28, 0, 0)),
            # Centered 36x4 accent-tinted grab handle (-> a04)
            Rect("SQP_Handle", (390 - 36) / 2, 10, 36, 4, fill=accent, radius=2, opacity=0.72, link_to="a04-android-queue-and-add-menu"),
            # Queue header row: title + summary pill left; 4 circular 36px buttons right
            Text("SQP_Title", 18, 26, "Queue", font_size=19.0, color=txt, font_weight="Semibold"),
            _pill_chip("SQP_Summary", 84, 29, 108, 22, "12 songs · 48:12", fill=ctrl_bg, fg=dim, font_size=9.0, radius=11),
            Group(
                name="SQP_AddBtn",
                x=208,
                y=22,
                link_to="a04-android-queue-and-add-menu",
                children=[
                    Circle("SQP_AddBg", 18, 18, 18, fill=add_bg),
                    make_icon("plus", 9, 9, size=18, color=add_fg),
                ],
            ),
            Group(
                name="SQP_ClearBtn",
                x=252,
                y=22,
                children=[
                    Circle("SQP_ClrBg", 18, 18, 18, fill="#7f1d1d"),
                    make_icon("trash", 9, 9, size=18, color="#fecaca"),
                ],
            ),
            Group(
                name="SQP_ExpandBtn",
                x=296,
                y=22,
                link_to="a04-android-queue-and-add-menu",
                children=[
                    Circle("SQP_ExpBg", 18, 18, 18, fill=ctrl_bg),
                    Path("SQP_ExpArr", 10, 10, "M3 11 L8 6 L13 11", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke=dim, stroke_width=1.8),
                ],
            ),
            Group(
                name="SQP_CollapseBtn",
                x=340,
                y=22,
                link_to="a02-android-now-playing-collapsed",
                children=[
                    Circle("SQP_ColBg", 18, 18, 18, fill=ctrl_bg),
                    Path("SQP_ColArr", 10, 10, "M3 6 L8 11 L13 6", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke=dim, stroke_width=1.8),
                ],
            ),
            # QueueSectionDivider: UP NEXT ────── 9
            _queue_section_divider("SQP_UpNextDiv", 18, 70, 354, "UP NEXT", 9, oled=oled),
            _real_queue_row("SQP_Row1", 16, 98, 358, "05 · Glass Horizon", "M. Takahashi • Single (.7ZLAF v7)", art_palette="amber", oled=oled),
            _real_queue_row("SQP_Row2", 16, 168, 358, "01 · Opening Signal", "TenPanda Ensemble • Nebula Sessions", art_palette="nebula", oled=oled),
            _real_queue_row("SQP_Row3", 16, 238, 358, "02 · Cobalt Rain", "TenPanda Ensemble • Nebula Sessions", art_palette=None, use_logo_fallback=True, oled=oled),
        ],
    )


def _build_a01_now_playing_m3_split() -> Artboard:
    """Flow 1 home artboard: Split View (58% / 42%) matching PlayerScreen.kt 1:1 with 16px float blur."""
    w, h = 390.0, 844.0
    art_s = 136.0
    children: list = [
        *_blurred_art_backdrop(w, h, blur_px=16.0, scrim_alpha=0.52),
        _status_bar(w),
        _player_top_bar("split", oled=False),
        # Full-bleed centered hero stack (cx = 195.0) — NO outer card border!
        _album_art_card("HeroCover", (w - art_s) / 2, 92, art_s, radius=28, palette="nebula", shadow=DropShadow(0, 10, 24, "#000000", 0.5)),
        Text("HeroTitle", 24, 238, "04 · Solar Drift (Live Master)", font_size=17.5, color="#ffffff", font_weight="Semibold", align="center", width=342),
        Text("HeroSubtitle", 24, 262, "TenPanda Ensemble • Nebula Sessions", font_size=12.0, color=M3_TEXT_DIM, align="center", width=342),
        _pill_chip(
            "HeroFormatPill",
            72,
            284,
            246,
            22,
            "96 kHz • 24-bit · v7 · Cov-LPC-36",
            fill=M3_SURFACE_HIGH,
            fill_alpha=0.62,
            fg=M3_TEXT_DIM,
            stroke=M3_OUTLINE_VAR,
            stroke_alpha=0.45,
            font_size=9.5,
            radius=11,
        ),
        _spectrum_bars("HeroSpectrum15", (w - art_s) / 2, 314, art_s, 30, low_hex=M3_TERTIARY, high_hex=M3_PRIMARY, tick_hex=M3_TEXT_DIM, bars=_SPECTRUM_15),
        # Pinned transport & volume dock (y=350..520)
        _pinned_transport_dock(350, oled=False, compact=True),
        # Lower QueuePanel (y=526..844, ~42% split)
        _split_queue_panel(526, h - 526, oled=False),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a01-android-now-playing-m3",
        name="Android — Now Playing (Split View, 16px Float Blur, M3 Expressive)",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_PLAYER,
    )


def _build_a02_now_playing_collapsed() -> Artboard:
    """Full-screen 100% collapsed Now Playing matching PlayerScreen.kt 1:1 with 16px float blur."""
    w, h = 390.0, 844.0
    art_s = 240.0
    children: list = [
        *_blurred_art_backdrop(w, h, blur_px=16.0, scrim_alpha=0.52),
        _status_bar(w),
        _player_top_bar("collapsed", oled=False),
        # Full-bleed centered hero stack (cx = 195.0)
        _album_art_card("CollapsedCover", (w - art_s) / 2, 118, art_s, radius=28, palette="nebula", shadow=DropShadow(0, 14, 34, "#000000", 0.56)),
        Text("CollapsedTitle", 24, 382, "04 · Solar Drift (Live Master)", font_size=21.0, color="#ffffff", font_weight="Semibold", align="center", width=342),
        Text("CollapsedSubtitle", 24, 412, "TenPanda Ensemble • Nebula Sessions", font_size=13.5, color=M3_TEXT_DIM, align="center", width=342),
        _pill_chip(
            "CollapsedFormatPill",
            68,
            442,
            254,
            24,
            "96 kHz • 24-bit · v7 · Cov-LPC-36",
            fill=M3_SURFACE_HIGH,
            fill_alpha=0.62,
            fg=M3_TEXT_DIM,
            stroke=M3_OUTLINE_VAR,
            stroke_alpha=0.45,
            font_size=10.0,
            radius=12,
        ),
        _spectrum_bars("CollapsedSpectrum15", (w - art_s) / 2, 484, art_s, 48, low_hex=M3_TERTIARY, high_hex=M3_PRIMARY, tick_hex=M3_TEXT_DIM, bars=_SPECTRUM_15),
        # Pinned transport & volume dock (y=612..810)
        _pinned_transport_dock(612, oled=False, compact=False),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a02-android-now-playing-collapsed",
        name="Android — Now Playing (Collapsed Full-Screen 16px Blurred Art)",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_PLAYER,
    )


def _build_a03_now_playing_oled() -> Artboard:
    """OLED Pure Black #000000 mode (blur strictly OFF!) matching PlayerScreen.kt split view 1:1."""
    w, h = 390.0, 844.0
    art_s = 136.0
    children: list = [
        Rect("OledBackdrop", 0, 0, w, h, fill=OLED_BG),
        _status_bar(w, fg=OLED_TEXT),
        _player_top_bar("split", oled=True),
        # Centered ANDROID_LOGO_PATH fallback inside #0a0a0e rounded-28 square (PlayerScreen.kt:828)
        Rect("OledHeroBox", (w - art_s) / 2, 92, art_s, art_s, fill=OLED_SURFACE, stroke=OLED_BORDER, stroke_width=0.9, radius=28),
        ImageRect("OledHeroLogo", (w - art_s) / 2 + 16, 108, art_s - 32, art_s - 32, image_path=ANDROID_LOGO_PATH, scale_behavior="contain"),
        Text("OledTitle", 24, 238, "04 · Solar Drift (Live Master)", font_size=17.5, color=OLED_TEXT, font_weight="Semibold", align="center", width=342),
        Text("OledSubtitle", 24, 262, "TenPanda Ensemble • Nebula Sessions", font_size=12.0, color=OLED_TEXT_DIM, align="center", width=342),
        _pill_chip(
            "OledFormatPill",
            58,
            284,
            274,
            22,
            "96 kHz • 24-bit · OLED #000000 · Blur off",
            fill=OLED_SURFACE_HIGH,
            fg=OLED_CYAN,
            stroke=OLED_BORDER,
            font_size=9.2,
            radius=11,
        ),
        _spectrum_bars("OledSpectrum15", (w - art_s) / 2, 314, art_s, 30, low_hex=OLED_COBALT, high_hex=OLED_CYAN, tick_hex=OLED_TEXT_DIM, bars=_SPECTRUM_15),
        _pinned_transport_dock(350, oled=True, compact=True),
        _split_queue_panel(526, h - 526, oled=True),
        _nav_bar_pill(w, h, color=OLED_TEXT),
    ]
    return Artboard(
        slug="a03-android-now-playing-oled",
        name="Android — Now Playing (OLED Pure Black #000000 Mode)",
        width=w,
        height=h,
        fill=OLED_BG,
        children=children,
        category=CAT_ANDROID_PLAYER,
    )


def _build_a04_queue_and_add_menu() -> Artboard:
    """QueueSheetState.EXPANDED matching QueuePanel(expanded=true) with open '+' DropdownMenu (NO EQ)."""
    w, h = 390.0, 844.0

    open_add_menu = Group(
        name="AddMediaDropdownMenu",
        x=156,
        y=106,
        children=[
            Rect("AddDropBg", 0, 0, 176, 98, fill="#282c3a", stroke=M3_PRIMARY, stroke_width=1.1, radius=14, shadow=DropShadow(0, 10, 26, "#000000", 0.58)),
            Group(
                name="AddFilesItem",
                x=6,
                y=6,
                link_to="a01-android-now-playing-m3",
                children=[
                    Rect("AddDropHi", 0, 0, 164, 40, fill=M3_PRIMARY_CONT, radius=9),
                    make_icon("single_track", 10, 11, size=18, color=M3_ON_PRIMARY_CONT),
                    Text("AddFilesLbl", 38, 12, "Add files", font_size=12.5, color=M3_ON_PRIMARY_CONT, font_weight="Bold"),
                ],
            ),
            Line("AddDropSep", 12, 49, 164, 49, stroke=M3_OUTLINE_VAR, stroke_width=0.8),
            Group(
                name="AddFolderItem",
                x=6,
                y=52,
                link_to="a01-android-now-playing-m3",
                children=[
                    Rect("AddFolderBg", 0, 0, 164, 40, fill="#282c3a", radius=9),
                    make_icon("folder", 10, 10, size=18, color=M3_TEXT),
                    Text("AddFolderLbl", 38, 11, "Add folder", font_size=12.5, color=M3_TEXT, font_weight="Semibold"),
                ],
            ),
        ],
    )

    children: list = [
        _status_bar(w),
        # Grab handle (accent pill, toggles EXPANDED -> SPLIT)
        Rect("QExpHandle", (w - 36) / 2, 42, 36, 4, fill=M3_PRIMARY, radius=2, opacity=0.72, link_to="a01-android-now-playing-m3"),
        # Hero Queue Header Row: "Queue" + summary pill left; 3 circular 42px buttons right
        Text("QExpTitle", 18, 56, "Queue", font_size=26.0, color=M3_TEXT, font_weight="Semibold"),
        _pill_chip("QExpSummary", 18, 92, 118, 22, "12 songs · 48:12", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, stroke=M3_OUTLINE_VAR, stroke_alpha=0.35, font_size=9.5, radius=11),
        Circle("QExpAddBg", 252, 79, 21, fill=M3_PRIMARY_CONT, stroke=M3_PRIMARY, stroke_width=1.0),
        make_icon("plus", 242, 69, size=20, color=M3_ON_PRIMARY_CONT),
        Circle("QExpClrBg", 302, 79, 21, fill="#7f1d1d"),
        make_icon("trash", 292, 69, size=20, color="#fecaca"),
        Group(
            name="QExpCollapseBtn",
            x=331,
            y=58,
            link_to="a01-android-now-playing-m3",
            children=[
                Circle("QExpColBg", 21, 21, 21, fill=M3_SURFACE_HIGH),
                Path("QExpColArr", 12, 12, "M3 7 L9 13 L15 7", width=18, height=18, viewbox_w=18, viewbox_h=18, stroke=M3_TEXT_DIM, stroke_width=1.9),
            ],
        ),
        # Prominent NowPlayingQueueCard (#333f80 rounded-18 card, 52x52 thumb, MusicNote icon)
        Group(
            name="NowPlayingQueueCard",
            x=16,
            y=130,
            link_to="a01-android-now-playing-m3",
            children=[
                Rect("NPQC_Bg", 0, 0, 358, 76, fill=M3_PRIMARY_CONT, radius=18),
                _album_art_card("NPQC_Art", 14, 12, 52, radius=12, palette="nebula"),
                Text("NPQC_Kicker", 78, 13, "NOW PLAYING", font_size=8.6, color=M3_ON_PRIMARY_CONT, font_weight="Bold", opacity=0.82),
                Text("NPQC_Title", 78, 28, "04 · Solar Drift (Live Master)", font_size=14.2, color=M3_ON_PRIMARY_CONT, font_weight="Semibold", width=230),
                Text("NPQC_Sub", 78, 49, "TenPanda Ensemble • Nebula Sessions", font_size=10.2, color=M3_ON_PRIMARY_CONT, opacity=0.82, width=230),
                make_icon("single_track", 322, 27, size=22, color=M3_ON_PRIMARY_CONT),
            ],
        ),
        # UP NEXT ────── 9
        _queue_section_divider("QExpUpNext", 18, 224, 354, "UP NEXT", 9),
        _real_queue_row("QExp_R1", 16, 250, 358, "05 · Glass Horizon", "M. Takahashi • Single (.7ZLAF v7)", art_palette="amber"),
        _real_queue_row("QExp_R2", 16, 320, 358, "01 · Opening Signal", "TenPanda Ensemble • Nebula Sessions", art_palette="nebula"),
        _real_queue_row("QExp_R3", 16, 390, 358, "02 · Cobalt Rain", "TenPanda Ensemble • Nebula Sessions", art_palette=None, use_logo_fallback=True),
        _real_queue_row("QExp_R4", 16, 460, 358, "03 · Quiet Orbit", "TenPanda Ensemble • Nebula Sessions", art_palette="nebula"),
        _real_queue_row("QExp_R5", 16, 530, 358, "06 · Amber Meridian", "M. Takahashi • Single (FLAC 24/96)", art_palette="amber"),
        # EARLIER ────── 2
        _queue_section_divider("QExpEarlier", 18, 614, 354, "EARLIER", 2),
        _real_queue_row("QExp_E1", 16, 642, 358, "02 · Harbour Echoes", "TenPanda Ensemble • Early Sessions", art_palette=None, use_logo_fallback=True),
        _real_queue_row("QExp_E2", 16, 712, 358, "03 · Night Ferry", "TenPanda Ensemble • Early Sessions", art_palette="nebula"),
        # Open floating '+' DropdownMenu sits above hero card
        open_add_menu,
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a04-android-queue-and-add-menu",
        name="Android Menu — Expanded Queue & Open '+' Add Media DropdownMenu",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_PLAYER,
    )


def _build_a05_tag_editor_and_dialogs() -> Artboard:
    """In-place TagEditorDialog (M3 28px AlertDialog) + secondary Lookup results AlertDialog."""
    w, h = 390.0, 844.0

    fields = [
        ("Title", "Solar Drift (Live Master)"),
        ("Artist", "TenPanda Ensemble"),
        ("Album", "Nebula Sessions"),
        ("Genre", "Ambient Electronic"),
        ("Comment", "Remastered from 96 kHz / 24-bit analog tape"),
    ]
    field_groups: list = []
    pos_y = [138.0, 188.0, 238.0, 338.0, 388.0]
    for (lbl, val), py in zip(fields, pos_y):
        fh = 44.0 if lbl != "Comment" else 50.0
        field_groups.append(
            Group(
                name=f"TagField_{lbl}",
                x=28,
                y=py,
                children=[
                    Rect(f"TF_Bg_{lbl}", 0, 4, 334, fh - 4, fill=M3_BG, stroke=M3_PRIMARY if lbl == "Title" else M3_OUTLINE_VAR, stroke_width=1.4 if lbl == "Title" else 1.0, radius=6),
                    Rect(f"TF_Cut_{lbl}", 10, 0, len(lbl) * 6.5 + 10, 12, fill="#222532"),
                    Text(f"TF_Lbl_{lbl}", 14, 0, lbl, font_size=8.6, color=M3_PRIMARY if lbl == "Title" else M3_TEXT_DIM, font_weight="Semibold"),
                    Text(f"TF_Val_{lbl}", 14, 17, val, font_size=11.5, color=M3_TEXT, width=306),
                ],
            )
        )

    children: list = [
        *_blurred_art_backdrop(w, h, blur_px=20.0, scrim_alpha=0.72),
        _status_bar(w, fg=M3_TEXT_DIM),
        # Main TagEditorDialog (M3 28px AlertDialog)
        Rect("TagDlgBg", 14, 58, 362, 514, fill="#222532", stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=28, shadow=DropShadow(0, 14, 34, "#000000", 0.58)),
        Text("TagDlgTitle", 30, 80, "Edit tags", font_size=21.0, color=M3_TEXT, font_weight="Semibold"),
        Text("TagDlgFile", 30, 108, "04_solar_drift_master.7zlaf", font_size=10.5, color=M3_TEXT_DIM, font_family="Consolas"),
        *field_groups,
        # Side-by-side Year + Track # OutlinedTextFields
        Group(
            name="TagField_YearTrack",
            x=28,
            y=288,
            children=[
                Rect("TF_YBg", 0, 4, 161, 40, fill=M3_BG, stroke=M3_OUTLINE_VAR, stroke_width=1.0, radius=6),
                Rect("TF_YCut", 10, 0, 34, 12, fill="#222532"),
                Text("TF_YL", 14, 0, "Year", font_size=8.6, color=M3_TEXT_DIM, font_weight="Semibold"),
                Text("TF_YV", 14, 17, "2026", font_size=11.5, color=M3_TEXT),
                Rect("TF_TBg", 173, 4, 161, 40, fill=M3_BG, stroke=M3_OUTLINE_VAR, stroke_width=1.0, radius=6),
                Rect("TF_TCut", 183, 0, 48, 12, fill="#222532"),
                Text("TF_TL", 187, 0, "Track #", font_size=8.6, color=M3_TEXT_DIM, font_weight="Semibold"),
                Text("TF_TV", 187, 17, "04", font_size=11.5, color=M3_TEXT),
            ],
        ),
        # FlowRow: [Cover art] [✓ Remove cover] [Lookup]
        _pill_chip("TagCoverBtn", 28, 452, 92, 32, "Cover art", fill="#222532", fg=M3_PRIMARY, stroke=M3_OUTLINE, font_size=10.0),
        _pill_chip("TagRemoveCov", 128, 452, 134, 32, "✓ Remove cover", fill=M3_PRIMARY, fg=M3_ON_PRIMARY, font_size=10.0, radius=8),
        _pill_chip("TagLookupBtn", 270, 452, 92, 32, "Lookup", fill="#222532", fg=M3_PRIMARY, stroke=M3_OUTLINE, font_size=10.0, link_to="a11-android-settings-privacy-about"),
        Text("TagCoverNote", 28, 492, "Embedded/sidecar cover art will be removed in the saved copy.", font_size=9.0, color=M3_TEXT_DIM, width=334),
        # Confirm buttons: Cancel + Save copy
        _pill_chip("TagCancelBtn", 162, 520, 88, 34, "Cancel", fill="#222532", fg=M3_PRIMARY, font_size=11.2, link_to="a01-android-now-playing-m3"),
        _pill_chip("TagSaveBtn", 258, 520, 104, 34, "Save copy", fill=M3_PRIMARY, fg=M3_ON_PRIMARY, font_size=11.2, font_weight="Bold", link_to="a01-android-now-playing-m3"),

        # Floating secondary AlertDialog: Lookup results (TagEditorSheet.kt:180)
        Group(
            name="LookupResultsAlertDialog",
            x=18,
            y=592,
            children=[
                Rect("LR_Bg", 0, 0, 354, 212, fill="#242736", stroke=M3_PRIMARY, stroke_width=1.1, radius=28, shadow=DropShadow(0, 12, 30, "#000000", 0.62)),
                Text("LR_Title", 24, 22, "Lookup results", font_size=18.0, color=M3_TEXT, font_weight="Semibold"),
                Rect("LR_C1", 18, 56, 318, 46, fill=M3_PRIMARY_CONT, stroke=M3_PRIMARY, stroke_width=0.9, radius=12),
                Text("LR_C1T", 28, 65, "Solar Drift (Live Master) — TenPanda Ensemble", font_size=10.2, color=M3_ON_PRIMARY_CONT, font_weight="Bold"),
                Text("LR_C1S", 28, 82, "(MusicBrainz)", font_size=9.0, color=M3_PRIMARY),
                Rect("LR_C2", 18, 110, 318, 46, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.7, radius=12),
                Text("LR_C2T", 28, 119, "Nebula Sessions (Deluxe) — TenPanda Ensemble", font_size=10.2, color=M3_TEXT, font_weight="Semibold"),
                Text("LR_C2S", 28, 136, "(iTunes)", font_size=9.0, color=M3_TEXT_DIM),
                _pill_chip("LR_Close", 254, 168, 78, 30, "Close", fill="#242736", fg=M3_PRIMARY, font_size=10.8, link_to="a01-android-now-playing-m3"),
            ],
        ),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a05-android-tag-editor-and-dialogs",
        name="Android Menu — In-Place Tag/7ZART Editor & Online Lookup AlertDialog",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_PLAYER,
    )


def _build_a06_changelog_and_licenses_sheet() -> Artboard:
    """Full-screen SettingsScreen subpage: Software changelog + Open-source licences preview."""
    w, h = 390.0, 844.0
    licences = [
        ("7ZLAF Player & Native V7 Codec", "MIT", "C++23 lib7zlaf_v7_jni.so (Cov-LPC-36)", "#2c4c7a", "#cde4ff"),
        ("Symphonia 0.5.5 & Rust JNI", "MPL-2.0", "Isolated libzlaf_symphonia_jni.so · §§3.1–3.2", "#54346a", "#f0d4ff"),
        ("Transitive Cargo Crates", "56 Audited", "1 local + 13 Symphonia + 42 permissive · 0 GPL", "#1e4c44", "#a9f5e1"),
        ("liblzma 5.8.5 & XZ for Java 1.12", "0BSD", "Tukaani LZMA2 decoder + 7ZART support", "#3d4659", "#dee1ff"),
        ("AndroidX / Compose / Media3", "Apache-2.0", "UI, Material 3, MediaLibraryService & Kotlin", "#3a404f", "#d7e0f2"),
    ]
    lic_cards: list = []
    ly = 434.0
    for idx, (title_txt, badge, summary, b_bg, b_fg) in enumerate(licences):
        rad = (24, 24, 4, 4) if idx == 0 else ((4, 4, 24, 24) if idx == len(licences) - 1 else (4, 4, 4, 4))
        lic_cards.append(
            Group(
                name=f"LicenceCard_{idx}",
                x=16,
                y=ly,
                children=[
                    Rect(f"LC_Bg_{idx}", 0, 0, 358, 66, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.6, stroke_alpha=0.35, radius=rad),
                    Text(f"LC_Title_{idx}", 16, 12, title_txt, font_size=11.6, color=M3_TEXT, font_weight="Bold", width=244),
                    _pill_chip(f"LC_Badge_{idx}", 270, 11, 74, 20, badge, fill=b_bg, fg=b_fg, font_size=8.6, radius=8),
                    Text(f"LC_Sum_{idx}", 16, 33, summary, font_size=9.3, color=M3_TEXT_DIM, width=326),
                    Text(f"LC_More_{idx}", 16, 48, "View verbatim licence text ▾", font_size=8.9, color=M3_PRIMARY, font_weight="Semibold"),
                ],
            )
        )
        ly += 69.0

    children: list = [
        _status_bar(w),
        _settings_top_bar("Software changelog", "a07-android-settings-root-menu", w),
        Text("CL_Lead", 20, 96, "Release notes for 7ZLAF Player on Android.", font_size=12.5, color=M3_TEXT_DIM, width=350),
        # M3 Expressive 24/4px segmented release cards
        Group(
            name="ChangelogCard1",
            x=16,
            y=124,
            children=[
                Rect("CL1_Bg", 0, 0, 358, 134, fill=M3_SURFACE, radius=(24, 24, 4, 4)),
                Text("CL1_V", 18, 16, "v0.0.0.8-a", font_size=11.5, color=M3_PRIMARY, font_weight="Bold"),
                Text("CL1_T", 18, 34, "Native V7 Codec & Tiered In-Process Decoding", font_size=13.0, color=M3_TEXT, font_weight="Semibold"),
                Text("CL1_B1", 18, 58, "• C++23 7ZLAF v7 (Cov-LPC-36) JNI + liblzma 5.8.5", font_size=9.8, color=M3_TEXT_DIM),
                Text("CL1_B2", 18, 78, "• Symphonia 0.5.5 Rust/JNI (MPL-2.0) + c2.android.inproc", font_size=9.8, color=M3_TEXT_DIM),
                Text("CL1_B3", 18, 98, "• Offline searchable Open-source licences viewer", font_size=9.8, color=M3_TEXT_DIM),
            ],
        ),
        Group(
            name="ChangelogCard2",
            x=16,
            y=262,
            children=[
                Rect("CL2_Bg", 0, 0, 358, 102, fill=M3_SURFACE, radius=(4, 4, 24, 24)),
                Text("CL2_V", 18, 14, "v0.0.0.7-a", font_size=11.5, color=M3_PRIMARY, font_weight="Bold"),
                Text("CL2_T", 18, 32, "Android Auto & AGSL Float Blur", font_size=13.0, color=M3_TEXT, font_weight="Semibold"),
                Text("CL2_B1", 18, 56, "• MediaLibraryService browse tree (Queue & Albums)", font_size=9.8, color=M3_TEXT_DIM),
                Text("CL2_B2", 18, 75, "• 15-band spectrum & TPDF-dithered RGBA_F16 blur", font_size=9.8, color=M3_TEXT_DIM),
            ],
        ),
        # Inset Open-source licences preview (OPEN_SOURCE_LICENSES.txt)
        Text("LicListHdr", 20, 380, "Open-source licences", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Group(
            name="LicSearchBar",
            x=16,
            y=399,
            children=[
                Rect("LS_Bg", 0, 0, 358, 28, fill=M3_SURFACE_HIGH, radius=14),
                make_icon("search", 12, 7, size=14, color=M3_TEXT_DIM),
                Text("LS_Hint", 34, 7, "Search OPEN_SOURCE_LICENSES.txt...", font_size=10.0, color=M3_TEXT_DIM),
            ],
        ),
        *lic_cards,
        Text("LicFoot", 16, 796, "Bundled offline · Hard gate: 0 GPL / 0 LGPL / 0 AGPL", font_size=9.0, color=M3_TEXT_DIM, align="center", width=358),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a06-android-changelog-and-licenses-sheet",
        name="Android Menu — Software Changelog & Open-Source Licences",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_PLAYER,
    )


def _root_category_row(
    name: str,
    x: float,
    y: float,
    title: str,
    subtitle: str,
    icon_name: str,
    badge_bg: str,
    radius: tuple[float, float, float, float],
    link_to: str,
) -> Group:
    return Group(
        name=name,
        x=x,
        y=y,
        link_to=link_to,
        children=[
            Rect(f"{name}_Bg", 0, 0, 358, 72, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.6, stroke_alpha=0.45, radius=radius),
            Circle(f"{name}_Badge", 34, 36, 19, fill=badge_bg),
            make_icon(icon_name, 25, 27, size=18, color="#ffffff"),
            Text(f"{name}_T", 66, 18, title, font_size=14.0, color=M3_TEXT, font_weight="Semibold", width=250),
            Text(f"{name}_S", 66, 39, subtitle, font_size=10.2, color=M3_TEXT_DIM, width=250),
            Path(f"{name}_Chv", 328, 28, "M5 3 L11 8 L5 13", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke=M3_TEXT_DIM, stroke_width=1.8),
        ],
    )


def _build_a07_settings_root_menu() -> Artboard:
    """Settings Root Hierarchy with live search + all 4 segmented GroupContainer groups."""
    w, h = 390.0, 844.0
    children: list = [
        _status_bar(w),
        _settings_top_bar("Settings", "a01-android-now-playing-m3", w),
        Group(
            name="SettingsSearchBar",
            x=16,
            y=98,
            children=[
                Rect("SSB_Bg", 0, 0, 358, 46, fill=M3_SURFACE_HIGH, radius=23),
                make_icon("search", 16, 14, size=18, color=M3_TEXT_DIM),
                Text("SSB_Txt", 44, 15, "Search settings", font_size=13.5, color=M3_TEXT_DIM),
            ],
        ),
        # Group 1: Display, Playback, Audio (24/4px)
        _root_category_row("RC_Appearance", 16, 162, "Display & appearance", "Material 3 Expressive • System (Dark)", "music_player", "#4a73e8", (24, 24, 4, 4), "a08-android-settings-appearance"),
        _root_category_row("RC_Playback", 16, 236, "Playback", "Loop: All • Shuffle off", "loop", "#2e9e6b", (4, 4, 4, 4), "a09-android-settings-playback"),
        _root_category_row("RC_Audio", 16, 310, "Audio & equalizer", "10-band EQ on • ReplayGain: Auto", "equalizer", "#e0943a", (4, 4, 24, 24), "a10-android-settings-audio-dsp"),
        # Group 2: Security & privacy
        _root_category_row("RC_Privacy", 16, 398, "Security & privacy", "Online metadata lookup (off) • Permissions", "globe", "#3ca39c", (24, 24, 24, 24), "a11-android-settings-privacy-about"),
        # Group 3: Software changelog & About 7ZLAF Player
        _root_category_row("RC_Changelog", 16, 486, "Software changelog", "What's new in v0.0.0.8-a • Release history", "info", "#7b61ff", (24, 24, 4, 4), "a06-android-changelog-and-licenses-sheet"),
        _root_category_row("RC_About", 16, 560, "About 7ZLAF Player", "v0.0.0.8-a • Open-source licences • GitHub", "single_track", "#5f7d95", (4, 4, 24, 24), "a11-android-settings-privacy-about"),
        # Group 4: Developer options
        _root_category_row("RC_Developer", 16, 648, "Developer options", "OLED Black mode off • Experimental controls", "benchmark", "#26a69a", (24, 24, 24, 24), "a12-android-developer-menu"),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a07-android-settings-root-menu",
        name="Android Menu — Settings Root Hierarchy & Live Search",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_SETTINGS,
    )


def _build_a08_settings_appearance() -> Artboard:
    """Display & appearance matching SettingsScreen.kt:515-645 verbatim."""
    w, h = 390.0, 844.0
    schemes = [
        ("Automatic (Match Android OS)", "Auto • Android 16+", True, M3_PRIMARY, M3_PRIMARY_CONT, M3_BG, 24),
        ("Material 3 Expressive", "Android 16+", False, M3_PRIMARY, M3_PRIMARY_CONT, M3_BG, 24),
        ("Material You (Dynamic Monet)", "Android 12 – 15", False, MY_PRIMARY, MY_CONTAINER, MY_BG, 20),
        ("Material 3 Classic", "Android 12 – 15", False, M3C_PRIMARY, M3C_CONTAINER, "#0f1417", 16),
        ("Google Material 2", "Android 10 – 11", False, "#8ab4f8", "#174ea6", "#121212", 12),
        ("Android 9 Pie", "Android 9.0", False, "#669df6", "#1957b8", "#202124", 12),
        ("Material 1 (Quantum Paper)", "Android 8.0 – 8.1", False, "#80cbc4", "#00695c", "#212121", 4),
        ("Holo Classic (Heritage)", "Android 4.x", False, HOLO_BLUE, "#006b8f", HOLO_BG, 2),
    ]
    scheme_cards: list = []
    sy = 278.0
    for i, (t, badge, active, acc, cont, sw_bg, rad) in enumerate(schemes):
        scheme_cards.append(
            Group(
                name=f"DesignSchemeCard_{i}",
                x=16,
                y=sy,
                link_to="a03-android-now-playing-oled" if i == 7 else None,
                children=[
                    Rect(f"DSC_Bg_{i}", 0, 0, 358, 60, fill=M3_SECONDARY_CONT if active else M3_SURFACE, fill_alpha=0.55 if active else 0.7, stroke=M3_PRIMARY if active else M3_OUTLINE_VAR, stroke_width=2.0 if active else 0.9, radius=max(4.0, float(rad) * 0.75)),
                    Rect(f"DSC_Sw_{i}", 12, 12, 46, 36, fill=sw_bg, stroke=acc, stroke_width=0.9, radius=max(2.0, float(rad) * 0.35)),
                    Rect(f"DSC_Pill_{i}", 16, 17, 24, 9, fill=cont, radius=4),
                    Circle(f"DSC_Dot_{i}", 48, 36, 5.5, fill=acc),
                    Text(f"DSC_T_{i}", 70, 12, t, font_size=12.0, color=M3_TEXT, font_weight="Bold", width=250),
                    Text(f"DSC_B_{i}", 70, 32, badge, font_size=9.2, color=acc if active else M3_TEXT_DIM),
                    *(
                        [
                            Circle(f"DSC_Chk_{i}", 334, 30, 10, fill=M3_PRIMARY),
                            Path(f"DSC_Mk_{i}", 328, 24, "M2 6 L5 9 L10 3", width=12, height=12, viewbox_w=12, viewbox_h=12, stroke=M3_ON_PRIMARY, stroke_width=2.0),
                        ]
                        if active
                        else []
                    ),
                ],
            )
        )
        sy += 67.0

    children: list = [
        _status_bar(w),
        _settings_top_bar("Display & appearance", "a07-android-settings-root-menu", w),
        Text("ModeLbl", 20, 94, "Dark & light theme", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("ModeCard", 16, 114, 358, 62, fill=M3_SURFACE, radius=24),
        _pill_chip("ModeSys", 26, 125, 108, 40, "System", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=11.5),
        _pill_chip("ModeLight", 141, 125, 108, 40, "Light", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=11.5),
        _pill_chip("ModeDark", 256, 125, 108, 40, "Dark", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=11.5),
        Text("VisLbl", 20, 186, "Visualizer", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("SpecCard", 16, 204, 358, 52, fill=M3_SURFACE, radius=24),
        Text("SpecT", 32, 212, "Spectrum visualizer", font_size=12.8, color=M3_TEXT, font_weight="Semibold"),
        Text("SpecS", 32, 230, "15-band log-frequency post-EQ bars", font_size=9.2, color=M3_TEXT_DIM),
        _toggle_switch("SpecSw", 316, 218, checked=True),
        Text("EraLbl", 20, 260, "Android design scheme (tap preview to select)", font_size=10.5, color=M3_PRIMARY, font_weight="Semibold"),
        *scheme_cards,
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a08-android-settings-appearance",
        name="Android Menu — Display & Appearance (All 8 Era Previews)",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_SETTINGS,
    )


def _build_a09_settings_playback() -> Artboard:
    """Playback matching SettingsScreen.kt:648-735 verbatim."""
    w, h = 390.0, 844.0
    children: list = [
        _status_bar(w),
        _settings_top_bar("Playback", "a07-android-settings-root-menu", w),
        Text("PbSec1", 20, 96, "Queue behaviour", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("LoopCard", 16, 118, 358, 124, fill=M3_SURFACE, radius=(24, 24, 4, 4)),
        make_icon("loop", 34, 134, size=20, color=M3_TEXT_DIM),
        Text("LoopT", 66, 130, "Default loop mode", font_size=13.5, color=M3_TEXT, font_weight="Semibold"),
        Text("LoopS", 66, 150, "Active loop mode applied on startup", font_size=10.0, color=M3_TEXT_DIM),
        _pill_chip("LoopOff", 66, 184, 78, 32, "OFF", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=10.5, radius=8),
        _pill_chip("LoopAll", 152, 184, 78, 32, "ALL", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=10.5, radius=8),
        _pill_chip("LoopOne", 238, 184, 78, 32, "ONE", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=10.5, radius=8),
        Rect("ShufCard", 16, 246, 358, 86, fill=M3_SURFACE, radius=(4, 4, 24, 24)),
        make_icon("shuffle", 34, 270, size=20, color=M3_TEXT_DIM),
        Text("ShufT", 66, 260, "Shuffle new queues", font_size=13.5, color=M3_TEXT, font_weight="Semibold"),
        Text("ShufS", 66, 280, "Fisher-Yates play order permutation while\nkeeping queue list canonical", font_size=9.8, color=M3_TEXT_DIM, line_height=13),
        _toggle_switch("ShufSw", 316, 277, checked=False),

        Text("PbSec2", 20, 358, "Queue sheet preview links", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Group(
            name="StateSplit",
            x=16,
            y=382,
            link_to="a01-android-now-playing-m3",
            children=[
                Rect("St1Bg", 0, 0, 358, 76, fill=M3_SURFACE_HIGH, stroke=M3_PRIMARY, stroke_width=1.2, radius=(24, 24, 4, 4)),
                Text("St1T", 22, 16, "Split View (58% / 42% Default)", font_size=13.0, color=M3_ON_PRIMARY_CONT, font_weight="Bold"),
                Text("St1S", 22, 38, "Full-bleed blurred player + rounded Queue sheet", font_size=9.8, color=M3_TEXT_DIM),
                Path("St1Arr", 328, 30, "M5 3 L11 8 L5 13", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke=M3_PRIMARY, stroke_width=1.8),
            ],
        ),
        Group(
            name="StateCollapsed",
            x=16,
            y=462,
            link_to="a02-android-now-playing-collapsed",
            children=[
                Rect("St2Bg", 0, 0, 358, 76, fill=M3_SURFACE, radius=(4, 4, 4, 4)),
                Text("St2T", 22, 16, "Collapsed (100% Full-Screen)", font_size=13.0, color=M3_TEXT, font_weight="Semibold"),
                Text("St2S", 22, 38, "QueueTogglePill top-left + 240dp album art", font_size=9.8, color=M3_TEXT_DIM),
                Path("St2Arr", 328, 30, "M5 3 L11 8 L5 13", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke=M3_TEXT_DIM, stroke_width=1.8),
            ],
        ),
        Group(
            name="StateExpanded",
            x=16,
            y=542,
            link_to="a04-android-queue-and-add-menu",
            children=[
                Rect("St3Bg", 0, 0, 358, 76, fill=M3_SURFACE, radius=(4, 4, 24, 24)),
                Text("St3T", 22, 16, "Expanded Queue + Add Menu", font_size=13.0, color=M3_TEXT, font_weight="Semibold"),
                Text("St3S", 22, 38, "NOW PLAYING hero, UP NEXT / EARLIER, '+' menu", font_size=9.8, color=M3_TEXT_DIM),
                Path("St3Arr", 328, 30, "M5 3 L11 8 L5 13", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke=M3_TEXT_DIM, stroke_width=1.8),
            ],
        ),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a09-android-settings-playback",
        name="Android Menu — Playback & Queue Behaviour",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_SETTINGS,
    )


def _build_a10_settings_audio_dsp() -> Artboard:
    """Audio & equalizer matching SettingsScreen.kt:737-915 verbatim (incl. 10 horizontal sliders!)."""
    w, h = 390.0, 844.0
    slider_children: list = []
    sy = 414.0
    for i, (lbl, db) in enumerate(_EQ_BANDS):
        frac = (db + 12.0) / 24.0
        knob_x = 114.0 + frac * 194.0
        slider_children.extend(
            [
                Text(f"EqSLbl_{i}", 32, sy, f"{lbl} Hz", font_size=9.2, color=M3_TEXT, font_weight="Semibold", width=48),
                Text(f"EqSVal_{i}", 74, sy, f"{db:+.1f} dB", font_size=8.6, color=M3_PRIMARY, font_family="Consolas", width=44),
                Rect(f"EqSTrk_{i}", 118, sy + 5, 194, 4, fill=M3_SURFACE_HIGH, radius=2),
                Rect(f"EqSFil_{i}", 118, sy + 5, max(4.0, knob_x - 118.0), 4, fill=M3_PRIMARY, radius=2),
                Circle(f"EqSKnb_{i}", knob_x, sy + 7, 5.5, fill=M3_PRIMARY),
            ]
        )
        sy += 34.0

    children: list = [
        _status_bar(w),
        _settings_top_bar("Audio & equalizer", "a07-android-settings-root-menu", w),
        # Pill Switch Card
        Rect("EqTopCard", 16, 96, 358, 60, fill=M3_PRIMARY_CONT, radius=28),
        Text("EqTopT", 34, 108, "Use 10-band equalizer", font_size=14.0, color=M3_ON_PRIMARY_CONT, font_weight="Semibold"),
        Text("EqTopS", 34, 128, "RBJ peaking EQ active", font_size=10.2, color=M3_PRIMARY),
        _toggle_switch("EqTopSw", 314, 114, checked=True),

        # ReplayGain 2.0
        Text("RgHdr", 20, 168, "ReplayGain 2.0", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("RgTop", 16, 188, 358, 86, fill=M3_SURFACE, radius=(24, 24, 4, 4)),
        Text("RgT", 32, 198, "Normalization mode", font_size=13.0, color=M3_TEXT, font_weight="Semibold"),
        Text("RgS", 32, 216, "Auto uses album gain inside .7ZLAF v6 albums", font_size=9.2, color=M3_TEXT_DIM),
        _pill_chip("RgOff", 32, 238, 64, 26, "Off", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.8, radius=8),
        _pill_chip("RgAuto", 104, 238, 72, 26, "Auto", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=9.8, radius=8),
        _pill_chip("RgTrk", 184, 238, 72, 26, "Track", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.8, radius=8),
        _pill_chip("RgAlb", 264, 238, 74, 26, "Album", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.8, radius=8),

        Rect("RgClip", 16, 278, 358, 52, fill=M3_SURFACE, radius=(4, 4, 24, 24)),
        make_icon("equalizer", 32, 294, size=18, color=M3_TEXT_DIM),
        Text("RgClipT", 60, 286, "Prevent clipping", font_size=12.5, color=M3_TEXT, font_weight="Semibold"),
        Text("RgClipS", 60, 304, "Clamp boost using stored track/album peak", font_size=9.2, color=M3_TEXT_DIM),
        _toggle_switch("RgClipSw", 316, 292, checked=True),

        # Equalizer preset + 10 horizontal sliders (31 Hz .. 16k Hz)
        Text("EqPreHdr", 20, 342, "Equalizer preset", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("EqPreCard", 16, 362, 358, 412, fill=M3_SURFACE, radius=24),
        _pill_chip("PreFlat", 26, 374, 52, 26, "Flat", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.4, radius=8),
        _pill_chip("PreBass", 84, 374, 78, 26, "Bass boost", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.4, radius=8),
        _pill_chip("PreVoc", 168, 374, 56, 26, "Vocal", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.4, radius=8),
        _pill_chip("PreTreb", 230, 374, 56, 26, "Treble", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.4, radius=8),
        _pill_chip("PreCust", 292, 374, 70, 26, "✓ Custom", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=9.4, radius=8),
        *slider_children,
        _pill_chip("A10_DevLink", 16, 786, 358, 32, "Decoder Backend & DSP Bypass (Developer options) →", fill=M3_SURFACE_HIGH, fg=M3_PRIMARY, stroke=M3_OUTLINE_VAR, font_size=9.6, link_to="a12-android-developer-menu"),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a10-android-settings-audio-dsp",
        name="Android Menu — Audio & Equalizer (ReplayGain 2.0 & 10 Horizontal Sliders)",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_SETTINGS,
    )


def _build_a11_settings_privacy_about() -> Artboard:
    """About 7ZLAF Player matching SettingsScreen.kt:940-1095 verbatim + Privacy summary & Toast."""
    w, h = 390.0, 844.0
    children: list = [
        _status_bar(w),
        _settings_top_bar("About 7ZLAF Player", "a07-android-settings-root-menu", w),
        # Quad-tap Hero Card with exact 58x58 #0f1722 rounded-16 ANDROID_LOGO_PATH (46x46, 6px pad)
        Group(
            name="AboutHeroCard",
            x=16,
            y=96,
            link_to="a12-android-developer-menu",
            children=[
                Rect("AH_Bg", 0, 0, 358, 102, fill=M3_SURFACE_HIGH, stroke=M3_PRIMARY, stroke_width=1.1, radius=24),
                Rect("AH_LogoBg", 16, 22, 58, 58, fill="#0f1722", radius=16),
                ImageRect("AH_Logo", 22, 28, 46, 46, image_path=ANDROID_LOGO_PATH, scale_behavior="contain"),
                Text("AH_T", 88, 16, "7ZLAF Player", font_size=16.5, color=M3_TEXT, font_weight="Bold"),
                Text("AH_V", 88, 39, "Version 0.0.0.8-a", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
                Text("AH_S", 88, 56, "A player port of 7ZLAF Studio", font_size=9.8, color=M3_TEXT_DIM),
                Text("AH_Hint", 88, 72, "Developer options unlocked", font_size=9.2, color="#7ad0f0", font_weight="Bold"),
            ],
        ),
        # Unlocked Developer options tile (-> a12)
        Group(
            name="DevRowUnlocked",
            x=16,
            y=212,
            link_to="a12-android-developer-menu",
            children=[
                Rect("DRU_Bg", 0, 0, 358, 62, fill="#193433", stroke="#26a69a", stroke_width=1.0, radius=24),
                make_icon("benchmark", 20, 22, size=18, color="#6ef0e3"),
                Text("DRU_T", 52, 14, "Developer options", font_size=13.0, color="#ffffff", font_weight="Bold"),
                Text("DRU_S", 52, 34, "OLED Black mode (off)", font_size=9.8, color="#9debe3"),
                Path("DRU_Arr", 328, 23, "M5 3 L11 8 L5 13", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke="#6ef0e3", stroke_width=1.8),
            ],
        ),
        # Software & links 3-item group (24/4px)
        Text("LinksHdr", 20, 290, "Software & links", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Group(
            name="AbtLinks",
            x=16,
            y=312,
            children=[
                Rect("AL_1", 0, 0, 358, 60, fill=M3_SURFACE, radius=(24, 24, 4, 4), link_to="a06-android-changelog-and-licenses-sheet"),
                make_icon("info", 18, 21, size=18, color=M3_PRIMARY),
                Text("AL_1T", 50, 14, "Software changelog", font_size=12.8, color=M3_TEXT, font_weight="Semibold"),
                Text("AL_1S", 50, 33, "v0.0.0.8-a — Native V7 Codec & Tiered Decode", font_size=9.4, color=M3_TEXT_DIM),

                Rect("AL_2", 0, 64, 358, 60, fill=M3_SURFACE, radius=(4, 4, 4, 4), link_to="a06-android-changelog-and-licenses-sheet"),
                make_icon("single_track", 18, 85, size=18, color=M3_PRIMARY),
                Text("AL_2T", 50, 78, "Open-source licences", font_size=12.8, color=M3_TEXT, font_weight="Semibold"),
                Text("AL_2S", 50, 97, "View full bundled OPEN_SOURCE_LICENSES.txt", font_size=9.4, color=M3_TEXT_DIM),

                Rect("AL_3", 0, 128, 358, 60, fill=M3_SURFACE, radius=(4, 4, 24, 24)),
                make_icon("globe", 18, 149, size=18, color=M3_PRIMARY),
                Text("AL_3T", 50, 142, "GitHub repository", font_size=12.8, color=M3_TEXT, font_weight="Semibold"),
                Text("AL_3S", 50, 161, "github.com/TenPandaBNM/7ZLAF-Studio-Portable", font_size=9.4, color=M3_TEXT_DIM),
            ],
        ),
        # Security & privacy summary card
        Text("PrivHdr", 20, 518, "Security & privacy", font_size=11.0, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("PrivTop", 16, 540, 358, 84, fill=M3_SURFACE, radius=(24, 24, 4, 4)),
        make_icon("globe", 32, 560, size=20, color=M3_PRIMARY),
        Text("PrivT", 62, 554, "Allow online metadata lookup", font_size=12.8, color=M3_TEXT, font_weight="Semibold"),
        Text("PrivS", 62, 574, "Query MusicBrainz, Cover Art Archive & iTunes\nonly when you tap Lookup in Tag Editor", font_size=9.2, color=M3_TEXT_DIM, line_height=13),
        _toggle_switch("PrivSw", 316, 570, checked=False),
        Rect("PrivBot", 16, 628, 358, 64, fill=M3_SURFACE, radius=(4, 4, 24, 24)),
        Text("PrivB", 32, 640, "Zero background telemetry: INTERNET permission is\nnever used during playback or browsing.", font_size=9.5, color=M3_TEXT_DIM, line_height=14),

        # Floating Quad-Tap Android Toast
        Group(
            name="QuadTapUnlockToast",
            x=52,
            y=740,
            link_to="a12-android-developer-menu",
            children=[
                Rect("ToastBg", 0, 0, 286, 46, fill="#2e313c", stroke=M3_PRIMARY, stroke_width=1.0, radius=23, shadow=DropShadow(0, 8, 22, "#000000", 0.52)),
                ImageRect("ToastLogo", 16, 13, 20, 20, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"),
                Text("ToastTxt", 44, 15, "Developer options unlocked!", font_size=12.0, color="#ffffff", font_weight="Bold"),
            ],
        ),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a11-android-settings-privacy-about",
        name="Android Menu — About 7ZLAF Player, Privacy & Quad-Tap Toast",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_SETTINGS,
    )


def _build_a12_developer_menu() -> Artboard:
    """Developer options matching SettingsScreen.kt:1180-1525 verbatim (with 'Developer menu' section)."""
    w, h = 390.0, 844.0
    children: list = [
        _status_bar(w),
        _settings_top_bar("Developer options", "a07-android-settings-root-menu", w),
        # Display & visuals (3-item group)
        Text("DevS1", 20, 90, "Display & visuals", font_size=10.5, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("DevR1", 16, 108, 358, 46, fill=M3_SURFACE, radius=(18, 18, 4, 4), link_to="a03-android-now-playing-oled"),
        Text("DR1T", 32, 114, "OLED Black mode", font_size=11.8, color=M3_TEXT, font_weight="Semibold"),
        Text("DR1S", 32, 131, "Pure #000000 pixel-off surfaces (blur off)", font_size=8.9, color=OLED_CYAN),
        _toggle_switch("SwOled", 316, 119, checked=False),

        Rect("DevR2", 16, 157, 358, 46, fill=M3_SURFACE, radius=4),
        Text("DR2T", 32, 163, "Blurred album art background", font_size=11.8, color=M3_TEXT, font_weight="Semibold"),
        Text("DR2S", 32, 180, "Soft-focus cover art wash behind player", font_size=8.9, color=M3_TEXT_DIM),
        _toggle_switch("SwBlurArt", 316, 168, checked=True),

        Rect("DevR3", 16, 206, 358, 46, fill=M3_SURFACE, radius=(4, 4, 18, 18)),
        Text("DR3T", 32, 212, "Album art colours for visualiser", font_size=11.8, color=M3_TEXT, font_weight="Semibold"),
        Text("DR3S", 32, 229, "15-band dual-hue gradient from cover art", font_size=8.9, color=M3_TEXT_DIM),
        _toggle_switch("SwVisCol", 316, 217, checked=True),

        # Background blur radius slider (4..24 px)
        Rect("DevBlurCard", 16, 260, 358, 48, fill=M3_SURFACE, radius=16),
        Text("DevBlurLbl", 32, 268, "Background blur radius: 16 px", font_size=11.0, color=M3_TEXT, font_weight="Semibold"),
        Rect("DevBlurTrk", 32, 290, 326, 4, fill=M3_SURFACE_HIGH, radius=2),
        Rect("DevBlurFil", 32, 290, 196, 4, fill=M3_PRIMARY, radius=2),
        Circle("DevBlurKnb", 228, 292, 6.5, fill=M3_PRIMARY),

        # UI scale chips
        Rect("DevScaleCard", 16, 314, 358, 54, fill=M3_SURFACE, radius=16),
        Text("DevScaleLbl", 32, 321, "UI scale", font_size=10.5, color=M3_TEXT, font_weight="Semibold"),
        _pill_chip("DS_90", 32, 339, 64, 22, "90%", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.0, radius=8),
        _pill_chip("DS_100", 104, 339, 102, 22, "✓ Auto (100%)", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=8.8, radius=8),
        _pill_chip("DS_110", 214, 339, 64, 22, "110%", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.0, radius=8),
        _pill_chip("DS_125", 286, 339, 64, 22, "125%", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.0, radius=8),

        # Audio & container pipeline (3-item group)
        Text("DevS2", 20, 378, "Audio & container pipeline", font_size=10.5, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("DevR4", 16, 396, 358, 44, fill=M3_SURFACE, radius=(18, 18, 4, 4)),
        Text("DR4T", 32, 402, "Direct DSP bypass", font_size=11.6, color=M3_TEXT, font_weight="Semibold"),
        Text("DR4S", 32, 419, "Write untouched PCM frames to AudioTrack", font_size=8.8, color=M3_TEXT_DIM),
        _toggle_switch("SwDsp", 316, 406, checked=False),

        Rect("DevR5", 16, 443, 358, 44, fill=M3_SURFACE, radius=4),
        Text("DR5T", 32, 449, "Verify V6 chunk CRC-32", font_size=11.6, color=M3_TEXT, font_weight="Semibold"),
        Text("DR5S", 32, 466, "Validate per-chunk CRC-32 on album decode", font_size=8.8, color=M3_TEXT_DIM),
        _toggle_switch("SwCrc", 316, 453, checked=True),

        Rect("DevR6", 16, 490, 358, 86, fill=M3_SURFACE, radius=(4, 4, 18, 18)),
        Text("DR6T", 32, 498, "Standard-format decoder backend", font_size=11.6, color=M3_TEXT, font_weight="Semibold"),
        _pill_chip("DecChip1", 32, 518, 56, 20, "Auto", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, font_size=8.4, radius=7),
        _pill_chip("DecChip2", 94, 518, 84, 20, "OS In-Process", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=8.2, radius=7),
        _pill_chip("DecChip3", 184, 518, 78, 20, "Symphonia", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=8.4, radius=7),
        _pill_chip("DecChip4", 268, 518, 82, 20, "MediaCodec", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=8.4, radius=7),
        Text("DR6Tele", 32, 546, "Active decoder telemetry: c2.android.inproc.flac.decoder", font_size=8.5, color="#7ad0f0", font_family="Consolas"),

        # Diagnostics & hardware inventory
        Text("DevS3", 20, 586, "Diagnostics & hardware inventory", font_size=10.5, color=M3_PRIMARY, font_weight="Semibold"),
        Rect("DiagBox", 16, 604, 358, 148, fill=M3_SURFACE, radius=18),
        Text("DiagHdr", 30, 613, "Verbose diagnostics logging", font_size=11.2, color=M3_TEXT, font_weight="Semibold"),
        _toggle_switch("SwDiag", 316, 609, checked=True),
        Rect("DiagCodeBg", 28, 639, 334, 72, fill="#0c0e14", stroke=M3_OUTLINE_VAR, stroke_width=0.7, radius=10),
        Text(
            "DiagCode",
            36,
            647,
            "Session diagnostics log (pref=Auto)\n"
            "inproc=3 | symphoniaLoaded=true | v7_jni=arm64\n"
            "uiScale=100% | dspBypass=false | v6Crc=true",
            font_size=8.4,
            color="#a9f5e1",
            font_family="Consolas",
            line_height=16,
        ),
        _pill_chip("BtnRef", 28, 720, 96, 24, "Refresh", fill=M3_SURFACE_HIGH, fg=M3_TEXT, stroke=M3_OUTLINE_VAR, font_size=9.2),
        _pill_chip("BtnCopy", 132, 720, 114, 24, "Copy", fill=M3_SURFACE_HIGH, fg=M3_TEXT, stroke=M3_OUTLINE_VAR, font_size=9.2),
        _pill_chip("BtnClr", 254, 720, 108, 24, "Clear", fill=M3_SURFACE_HIGH, fg=M3_TEXT_DIM, font_size=9.2),

        # Developer menu reset / hide footer + preview links (Design System & Android Auto)
        Text("DevMenuSub", 20, 759, "Developer menu", font_size=9.8, color=M3_PRIMARY, font_weight="Bold"),
        _pill_chip("DM_DSLink", 174, 754, 96, 20, "Design Sys ↗", fill=M3_SURFACE_HIGH, fg=M3_PRIMARY, stroke=M3_OUTLINE_VAR, font_size=8.2, radius=10, link_to="a00-android-design-system"),
        _pill_chip("DM_AutoLink", 278, 754, 96, 20, "Android Auto ↗", fill="#19334d", fg="#7ad0f0", stroke="#7ad0f0", font_size=8.2, radius=10, link_to="a13-android-auto-browse-menus"),
        _pill_chip("DM_Reset", 16, 779, 174, 34, "Reset controls", fill=M3_SURFACE_HIGH, fg=M3_TEXT, stroke=M3_OUTLINE_VAR, font_size=9.6, link_to="a01-android-now-playing-m3"),
        _pill_chip("DM_Hide", 200, 779, 174, 34, "Hide Developer options", fill=M3_SURFACE_HIGH, fg="#ffb4ab", stroke=M3_OUTLINE_VAR, font_size=9.2, link_to="a07-android-settings-root-menu"),
        _nav_bar_pill(w, h),
    ]
    return Artboard(
        slug="a12-android-developer-menu",
        name="Android Menu — Developer Options & Diagnostics",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_SETTINGS,
    )

# ---------------------------------------------------------------------------
# Android Auto Automotive UI (2 artboards × 1024x600)
# ---------------------------------------------------------------------------

def _build_a13_android_auto_browse_menus() -> Artboard:
    """MediaLibraryService tabs: Queue & Albums browse tree."""
    w, h = 1024.0, 600.0
    queue_items = [
        ("04 · Solar Drift (Live Master)", "TenPanda Ensemble · Nebula Sessions", "zlaf:track:3:9a4f2c1b", True),
        ("05 · Glass Horizon", "M. Takahashi · Single (.7ZLAF v7)", "zlaf:track:4:7e81d0a4", False),
        ("01 · Opening Signal", "Nebula Sessions · Album #01", "zlaf:track:0:3c92b6e1", False),
        ("02 · Cobalt Rain", "Nebula Sessions · Album #02", "zlaf:track:1:11f0a5c8", False),
        ("03 · Quiet Orbit", "Nebula Sessions · Album #03", "zlaf:track:2:e4a7d902", False),
    ]
    q_rows: list = []
    iy = 166.0
    for idx, (t, s, mid, active) in enumerate(queue_items):
        q_rows.append(
            Group(
                name=f"AutoQueueRow_{idx}",
                x=96,
                y=iy,
                link_to="a14-android-auto-now-playing",
                children=[
                    Rect(f"AQR_Bg_{idx}", 0, 0, 444, 68, fill="#1e2a4a" if active else "#141821", stroke="#7ad0f0" if active else "#2a3140", stroke_width=1.4 if active else 0.8, radius=14),
                    _album_art_card(f"AQR_Art_{idx}", 10, 10, 48, radius=10, palette="nebula" if idx in (0, 2, 4) else ("amber" if idx == 1 else "oled")),
                    Text(f"AQR_T_{idx}", 70, 12, t, font_size=14.2, color="#ffffff", font_weight="Bold" if active else "Semibold", width=310),
                    Text(f"AQR_S_{idx}", 70, 34, s, font_size=11.0, color="#a8b6cf", width=310),
                    Text(f"AQR_Id_{idx}", 70, 50, mid, font_size=8.4, color="#6d819e", font_family="Consolas"),
                    *(
                        [make_icon("play", 404, 22, size=24, color="#7ad0f0")]
                        if active
                        else [Path(f"AQR_Chv_{idx}", 410, 26, "M4 2 L10 8 L4 14", width=16, height=16, viewbox_w=16, viewbox_h=16, stroke="#6d819e", stroke_width=2.0)]
                    ),
                ],
            )
        )
        iy += 78.0

    # Right pane: Albums browse tree (zlaf:albums)
    albums = [
        ("Nebula Sessions", "TenPanda Ensemble · 5 tracks", "zlaf:album:8b12a40e", "nebula"),
        ("Glass Horizon (Single)", "M. Takahashi · 1 track", "zlaf:album:f4c7913d", "amber"),
        ("Cobalt Acoustics", "Live Session · 4 tracks", "zlaf:album:2e90b341", "oled"),
        ("Unknown album", "Misc. .7ZLAF files · 2 tracks", "zlaf:album:77d10ac2", "nebula"),
    ]
    alb_cards: list = []
    for idx, (a_t, a_s, a_id, pal) in enumerate(albums):
        col = idx % 2
        row = idx // 2
        ax = 564.0 + col * 224.0
        ay = 166.0 + row * 194.0
        alb_cards.append(
            Group(
                name=f"AutoAlbumCard_{idx}",
                x=ax,
                y=ay,
                link_to="a14-android-auto-now-playing",
                children=[
                    Rect(f"AAC_Bg_{idx}", 0, 0, 212, 180, fill="#161d2b", stroke="#7ad0f0" if idx == 0 else "#2a3548", stroke_width=1.4 if idx == 0 else 0.9, radius=16),
                    _album_art_card(f"AAC_Art_{idx}", 12, 12, 102, radius=12, palette=pal),
                    Text(f"AAC_T_{idx}", 12, 122, a_t, font_size=12.8, color="#ffffff", font_weight="Bold", width=188),
                    Text(f"AAC_S_{idx}", 12, 141, a_s, font_size=9.8, color="#a8b6cf", width=188),
                    Text(f"AAC_Id_{idx}", 12, 159, a_id, font_size=7.8, color="#6d819e", font_family="Consolas"),
                ],
            )
        )

    children: list = [
        Rect("AutoBg13", 0, 0, w, h, fill=LinearGradient(135, [GradientStop(0.0, "#0b0e14"), GradientStop(1.0, "#101624")])),
        _android_auto_rail(h),
        # Top tabs: Queue & Albums
        Group(
            name="AutoTopBar",
            x=96,
            y=22,
            children=[
                ImageRect("AutoBrandLogo", 0, 9, 28, 28, image_path=ANDROID_LOGO_PATH, scale_behavior="contain", link_to="a01-android-now-playing-m3"),
                Text("AutoBrand", 36, 14, "7ZLAF Player", font_size=18.0, color="#ffffff", font_weight="Bold"),
                _pill_chip("TabQueue", 184, 2, 112, 42, "Queue", fill="#1f3b5c", fg="#7ad0f0", stroke="#7ad0f0", font_size=14.0, icon_name="play_queue", icon_size=17),
                _pill_chip("TabAlbums", 308, 2, 122, 42, "Albums", fill="#181d28", fg="#e2e8f5", stroke="#4d5c78", font_size=14.0, icon_name="folder", icon_size=17),
                _pill_chip("ExitAutoBtn", 452, 2, 152, 42, "← Exit Auto", fill="#181d28", fg="#d6e0f0", stroke="#4d5c78", font_size=12.0, link_to="a01-android-now-playing-m3"),
                _pill_chip("BtnNowPlay", 622, 2, 146, 42, "Now Playing →", fill="#181d28", fg="#7ad0f0", stroke="#7ad0f0", font_size=12.0, link_to="a14-android-auto-now-playing"),
                _pill_chip("VoiceSearch", 778, 2, 130, 42, "Voice Search", fill="#181d28", fg="#e2e8f5", stroke="#353f52", font_size=12.0, icon_name="search", icon_size=15),
            ],
        ),
        Text("QueueTreeHdr", 96, 86, "MEDIA LIBRARY SERVICE  ·  TAB: QUEUE (zlaf:queue)", font_size=11.8, color="#7ad0f0", font_weight="Bold"),
        Text("QueueTreeSub", 96, 108, "Opaque SAF-free IDs (zlaf:track:<idx>:<sha256_16>) · No raw content:// URIs", font_size=10.2, color="#8a98b0"),
        _pill_chip("ChipAll", 96, 132, 132, 24, "Nebula Sessions (5)", fill="#1e2a3d", fg="#c6d9f5", font_size=10.0),
        _pill_chip("ChipSng", 236, 132, 100, 24, "Singles (4)", fill="#141821", fg="#94a3bc", font_size=10.0),
        _pill_chip("ChipHi", 344, 132, 118, 24, "96 kHz / 24-bit", fill="#141821", fg="#7ad0f0", font_size=10.0),
        *q_rows,
        Text("AlbumsTreeHdr", 564, 86, "TAB: ALBUMS BROWSE TREE (zlaf:albums)", font_size=11.8, color="#7ad0f0", font_weight="Bold"),
        Text("AlbumsTreeSub", 564, 108, "Grouped deterministically by albumTitle · 96 KiB art budget", font_size=10.2, color="#8a98b0"),
        *alb_cards,
        _pill_chip("AutoPlayMiniStrip", 564, 548, 436, 36, "Playing: 04 · Solar Drift (Live Master)  ·  02:48 / 05:37", fill="#1d3552", fg="#e6f2ff", stroke="#7ad0f0", font_size=10.8, icon_name="pause", icon_size=15, link_to="a14-android-auto-now-playing"),
    ]
    return Artboard(
        slug="a13-android-auto-browse-menus",
        name="Android Auto Menu — MediaLibraryService Tabs (Queue & Albums Browse Tree)",
        width=w,
        height=h,
        fill="#0b0e14",
        children=children,
        category=CAT_ANDROID_AUTO,
    )


def _build_a14_android_auto_now_playing() -> Artboard:
    """Automotive Now Playing with blurred artwork backdrop & frosted glass card."""
    w, h = 1024.0, 600.0
    children: list = [
        *_blurred_art_backdrop(w, h, blur_px=18.0, scrim_alpha=0.56),
        _android_auto_rail(h),
        # Header
        Group(
            name="AutoNPHeader",
            x=96,
            y=22,
            children=[
                _pill_chip("BackToBrowse", 0, 2, 178, 42, "← Queue & Albums", fill="#192130", fill_alpha=0.78, fg="#e6eef8", stroke="#7ad0f0", font_size=12.5, blur=Blur(16.0, 2.0, 0.78, True), link_to="a13-android-auto-browse-menus"),
                ImageRect("AutoNPBrandLogo", 196, 9, 28, 28, image_path=ANDROID_LOGO_PATH, scale_behavior="contain", link_to="a01-android-now-playing-m3"),
                Text("AutoNPBrand", 232, 15, "7ZLAF Player", font_size=16.0, color="#ffffff", font_weight="Bold"),
                _pill_chip("ExitAutoNP", 488, 6, 170, 34, "← Exit to Phone", fill="#192130", fill_alpha=0.78, fg="#e6eef8", stroke="#4d5c78", font_size=11.0, blur=Blur(14.0, 2.0, 0.78, True), link_to="a01-android-now-playing-m3"),
                _pill_chip("AutoNPProv", 672, 6, 232, 34, "7ZLAF v7 · 96 kHz / 24-bit", fill="#0f253d", fill_alpha=0.8, fg="#7ad0f0", stroke="#5c9eff", font_size=11.0, blur=Blur(14.0, 2.0, 0.8, True)),
            ],
        ),
        # Main Frosted Automotive Now Playing Card
        Group(
            name="AutoFrostedPlayerCard",
            x=108,
            y=86,
            children=[
                _frosted_rect("AFPC_Bg", 0, 0, 886, 408, tint="#141a26", fill_opacity=0.72, blur_amount=18.0, stroke="#ffffff", stroke_alpha=0.2, radius=28, shadow=DropShadow(0, 14, 34, "#000000", 0.5)),
                _album_art_card("AFPC_Art", 34, 34, 340, radius=24, palette="nebula", shadow=DropShadow(0, 12, 28, "#000000", 0.5)),
                Text("AFPC_AlbumTag", 408, 46, "NEBULA SESSIONS  ·  TRACK 04 OF 05", font_size=11.5, color="#7ad0f0", font_weight="Bold"),
                Text("AFPC_Title", 408, 72, "Solar Drift\n(Live Master)", font_size=34.0, color="#ffffff", font_weight="Bold", line_height=40, width=446),
                Text("AFPC_Artist", 408, 162, "TenPanda Ensemble", font_size=18.0, color="#c8d6eb", width=446),
                # Big glove-friendly scrub bar
                Rect("AFPC_Trk", 408, 224, 444, 10, fill="#2a354a", radius=5),
                Rect("AFPC_Fil", 408, 224, 218, 10, fill="#7ad0f0", radius=5),
                Circle("AFPC_Thm", 626, 229, 12, fill="#ffffff"),
                Text("AFPC_T0", 408, 242, "02:48", font_size=13.0, color="#b6c6df"),
                Text("AFPC_T1", 790, 242, "05:37", font_size=13.0, color="#b6c6df", align="right", width=62),
                # Oversized glove-friendly controls
                Circle("AFPC_Shuf", 440, 324, 28, fill="#1f3b5c", stroke="#7ad0f0", stroke_width=1.4),
                make_icon("shuffle", 427, 311, size=26, color="#7ad0f0"),
                Circle("AFPC_Prev", 530, 324, 34, fill="#232c3f"),
                make_icon("prev", 514, 308, size=32, color="#ffffff"),
                Circle("AFPC_Play", 630, 324, 42, fill="#7ad0f0", shadow=DropShadow(0, 8, 20, "#000000", 0.45)),
                make_icon("pause", 611, 305, size=38, color="#001429"),
                Circle("AFPC_Next", 730, 324, 34, fill="#232c3f"),
                make_icon("next", 714, 308, size=32, color="#ffffff"),
                Circle("AFPC_Loop", 820, 324, 28, fill="#1f3b5c", stroke="#7ad0f0", stroke_width=1.4),
                make_icon("loop", 807, 311, size=26, color="#7ad0f0"),
            ],
        ),
        # Bottom Up Next frosted strip
        Group(
            name="AutoUpNextStrip",
            x=108,
            y=514,
            link_to="a13-android-auto-browse-menus",
            children=[
                _frosted_rect("AUN_Bg", 0, 0, 886, 62, tint="#141a26", fill_opacity=0.76, blur_amount=16.0, stroke="#ffffff", stroke_alpha=0.16, radius=18),
                Text("AUN_Lbl", 24, 21, "UP NEXT", font_size=11.0, color="#7ad0f0", font_weight="Bold"),
                Text("AUN_Track", 104, 19, "05 · Glass Horizon  —  M. Takahashi  (04:18)", font_size=14.0, color="#ffffff", font_weight="Semibold"),
                _pill_chip("AUN_Btn", 726, 14, 138, 34, "Open Queue", fill="#1f3b5c", fg="#7ad0f0", stroke="#7ad0f0", font_size=11.5),
            ],
        ),
    ]
    return Artboard(
        slug="a14-android-auto-now-playing",
        name="Android Auto — Automotive Now Playing & Blurred Backdrop",
        width=w,
        height=h,
        fill="#0b0e14",
        children=children,
        category=CAT_ANDROID_AUTO,
    )


def build_android_character_styles() -> list[CharacterStyle]:
    """Return 10 named Material 3, OLED, and monospace typography styles for XD Document Assets."""
    return [
        CharacterStyle("M3 — Headline Medium 24sp Bold", "Segoe UI", "Bold", 24.0, M3_TEXT, line_spacing=30.0),
        CharacterStyle("M3 — Title Large 20sp Bold", "Segoe UI", "Bold", 20.0, M3_TEXT, line_spacing=26.0),
        CharacterStyle("M3 — Title Medium 16sp Semibold", "Segoe UI", "Semibold", 16.0, M3_TEXT, line_spacing=22.0),
        CharacterStyle("M3 — Title Small 14sp Semibold", "Segoe UI", "Semibold", 14.0, M3_TEXT, line_spacing=20.0),
        CharacterStyle("M3 — Body Large 13.5sp Regular", "Segoe UI", "Regular", 13.5, M3_TEXT, line_spacing=19.0),
        CharacterStyle("M3 — Body Medium 12sp Regular", "Segoe UI", "Regular", 12.0, M3_TEXT_DIM, line_spacing=17.0),
        CharacterStyle("M3 — Label Large 11.5sp Semibold", "Segoe UI", "Semibold", 11.5, M3_PRIMARY, line_spacing=16.0),
        CharacterStyle("M3 — Label Small 9.5sp Bold", "Segoe UI", "Bold", 9.5, M3_PRIMARY, char_spacing=0.4, line_spacing=13.0),
        CharacterStyle("OLED — Title Large 20sp Bold", "Segoe UI", "Bold", 20.0, OLED_TEXT, line_spacing=26.0),
        CharacterStyle("Mono — Timecode 11sp Consolas", "Consolas", "Regular", 11.0, M3_TEXT_DIM, line_spacing=14.0),
    ]


def build_android_gradients() -> list[GradientAsset]:
    """Return 4 named Android & Android Auto gradients for XD Document Assets."""
    return [
        GradientAsset(
            "M3 — Expressive Hero Backdrop",
            LinearGradient(
                165.0,
                [
                    GradientStop(0.0, "#1f274d"),
                    GradientStop(0.55, "#171926"),
                    GradientStop(1.0, "#121318"),
                ],
            ),
        ),
        GradientAsset(
            "M3 — Primary Pill Highlight",
            LinearGradient(
                135.0,
                [
                    GradientStop(0.0, "#bac3ff"),
                    GradientStop(1.0, "#8f9bf2"),
                ],
            ),
        ),
        GradientAsset(
            "Holo — Heritage Cyan Bar",
            LinearGradient(
                90.0,
                [
                    GradientStop(0.0, "#33b5e5"),
                    GradientStop(1.0, "#0099cc"),
                ],
            ),
        ),
        GradientAsset(
            "Auto — Automotive Scrim",
            LinearGradient(
                180.0,
                [
                    GradientStop(0.0, "#0b0e14", 0.35),
                    GradientStop(0.5, "#0d1320", 0.62),
                    GradientStop(1.0, "#07090e", 0.90),
                ],
            ),
        ),
    ]


def _m3_center_app_bar(x: float = 0.0, y: float = 0.0, w: float = 390.0, title: str = "Now Playing") -> Group:
    return Group(
        name="M3CenterAlignedTopAppBar",
        x=x,
        y=y,
        children=[
            Rect("CAB_Bg", 0, 0, w, 64, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=14),
            Path("CAB_Back", 16, 23, "M12 4 L6 9 L12 14", width=18, height=18, viewbox_w=18, viewbox_h=18, stroke=M3_TEXT, stroke_width=1.8),
            ImageRect("CAB_Logo", 46, 21, 22, 22, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"),
            Text("CAB_Title", 0, 21, title, font_size=16.5, color=M3_TEXT, font_weight="Semibold", align="center", width=w),
            make_icon("settings", w - 38, 22, size=20, color=M3_TEXT),
        ],
    )


def _m3_navigation_bar(x: float = 0.0, y: float = 0.0, w: float = 390.0) -> Group:
    tabs = [
        ("Player", "music_player", True),
        ("Queue", "play_queue", False),
        ("Settings", "settings", False),
    ]
    cw = w / 3.0
    children: list = [
        Rect("NB_Bg", 0, 0, w, 78, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=14),
    ]
    for i, (lbl, icon_name, active) in enumerate(tabs):
        cx = i * cw + cw / 2.0
        if active:
            children.append(Rect(f"NB_Pill_{i}", cx - 32, 12, 64, 32, fill=M3_PRIMARY_CONT, radius=16))
            children.append(ImageRect(f"NB_Logo_{i}", cx - 10, 18, 20, 20, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"))
        else:
            children.append(make_icon(icon_name, cx - 10, 18, size=20, color=M3_TEXT_DIM))
        children.append(
            Text(
                f"NB_Lbl_{i}",
                i * cw,
                50,
                lbl,
                font_size=11.0,
                color=M3_ON_PRIMARY_CONT if active else M3_TEXT_DIM,
                font_weight="Bold" if active else "Regular",
                align="center",
                width=cw,
            )
        )
    return Group(name="M3NavigationBar", x=x, y=y, children=children)


def _m3_fab_pair(x: float = 0.0, y: float = 0.0, hovered: bool = False) -> Group:
    return Group(
        name="M3FabPair",
        x=x,
        y=y,
        children=[
            Rect("FAB_Sq", 0, 0, 56, 56, fill="#45539e" if hovered else M3_PRIMARY_CONT, stroke="#dee1ff" if hovered else M3_PRIMARY, stroke_width=1.4 if hovered else 0.9, radius=16, shadow=DropShadow(0, 8 if hovered else 6, 20 if hovered else 16, "#000000", 0.52 if hovered else 0.4)),
            make_icon("plus", 16, 16, size=24, color="#ffffff" if hovered else M3_ON_PRIMARY_CONT),
            Rect("EFAB_Bg", 76, 0, 166, 56, fill="#d2d8ff" if hovered else M3_PRIMARY, stroke="#ffffff" if hovered else None, stroke_width=1.0, radius=16, shadow=DropShadow(0, 8 if hovered else 6, 20 if hovered else 16, "#000000", 0.52 if hovered else 0.4)),
            make_icon("plus", 94, 18, size=20, color=M3_ON_PRIMARY),
            Text("EFAB_Lbl", 122, 19, "Add Media", font_size=13.5, color=M3_ON_PRIMARY, font_weight="Bold"),
        ],
    )


def _m3_button_states(x: float = 0.0, y: float = 0.0, hovered: bool = False) -> Group:
    return Group(
        name="M3ButtonStates",
        x=x,
        y=y,
        children=[
            _pill_chip("Btn_Filled", 0, 0, 108, 40, "Filled", fill="#d2d8ff" if hovered else M3_PRIMARY, fg=M3_ON_PRIMARY, stroke="#ffffff" if hovered else None, font_size=11.8, font_weight="Bold"),
            _pill_chip("Btn_Tonal", 120, 0, 108, 40, "Tonal", fill="#545973" if hovered else M3_SECONDARY_CONT, fg="#ffffff" if hovered else M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY if hovered else None, font_size=11.8),
            _pill_chip("Btn_Outlined", 240, 0, 114, 40, "Outlined", fill="#20253a" if hovered else M3_BG, fg="#dee1ff" if hovered else M3_PRIMARY, stroke=M3_PRIMARY if hovered else M3_OUTLINE, font_size=11.8),
            _pill_chip("Btn_Text", 366, 0, 86, 40, "Text", fill="#20253a" if hovered else M3_BG, fg="#dee1ff" if hovered else M3_PRIMARY, font_size=11.8),
        ],
    )


def _m3_segmented_buttons(x: float = 0.0, y: float = 0.0, album_selected: bool = False) -> Group:
    return Group(
        name="M3SegmentedButtons",
        x=x,
        y=y,
        children=[
            # 2-choice Track | Album
            Rect("Seg2_Bg", 0, 0, 184, 38, fill=M3_SURFACE, stroke=M3_OUTLINE, stroke_width=1.0, radius=19),
            Rect("Seg2_On", 92 if album_selected else 1, 1, 91, 36, fill=M3_SECONDARY_CONT, radius=(0, 18, 18, 0) if album_selected else (18, 0, 0, 18)),
            Line("Seg2_Div", 92, 0, 92, 38, stroke=M3_OUTLINE, stroke_width=1.0),
            Path("Seg2_Chk", 106 if album_selected else 16, 13, "M1 5 L4 8 L9 2", width=11, height=11, viewbox_w=11, viewbox_h=10, stroke=M3_ON_PRIMARY_CONT, stroke_width=1.9),
            Text("Seg2_L", 32, 11, "Track", font_size=11.2, color=M3_TEXT_DIM if album_selected else M3_ON_PRIMARY_CONT, font_weight="Regular" if album_selected else "Bold"),
            Text("Seg2_R", 92, 11, "Album", font_size=11.2, color=M3_ON_PRIMARY_CONT if album_selected else M3_TEXT, font_weight="Bold" if album_selected else "Regular", align="center", width=92),
            # 4-choice ReplayGain mode
            Rect("Seg4_Bg", 204, 0, 296, 38, fill=M3_SURFACE, stroke=M3_OUTLINE, stroke_width=1.0, radius=19),
            Rect("Seg4_On", 352 if album_selected else 278, 1, 74, 36, fill=M3_PRIMARY_CONT),
            Line("Seg4_D1", 278, 0, 278, 38, stroke=M3_OUTLINE, stroke_width=1.0),
            Line("Seg4_D2", 352, 0, 352, 38, stroke=M3_OUTLINE, stroke_width=1.0),
            Line("Seg4_D3", 426, 0, 426, 38, stroke=M3_OUTLINE, stroke_width=1.0),
            Text("Seg4_O1", 204, 11, "Off", font_size=10.8, color=M3_TEXT_DIM, align="center", width=74),
            Text("Seg4_O2", 278, 11, "Auto" if album_selected else "✓ Auto", font_size=10.8, color=M3_TEXT_DIM if album_selected else M3_ON_PRIMARY_CONT, font_weight="Regular" if album_selected else "Bold", align="center", width=74),
            Text("Seg4_O3", 352, 11, "✓ Track" if album_selected else "Track", font_size=10.8, color=M3_ON_PRIMARY_CONT if album_selected else M3_TEXT_DIM, font_weight="Bold" if album_selected else "Regular", align="center", width=74),
            Text("Seg4_O4", 426, 11, "Album", font_size=10.8, color=M3_TEXT_DIM, align="center", width=74),
        ],
    )


def _m3_switch_pair(x: float = 0.0, y: float = 0.0, toggled: bool = False) -> Group:
    return Group(
        name="M3SwitchPair",
        x=x,
        y=y,
        children=[
            # Left switch
            Rect("SwOn_Trk", 0, 0, 52, 32, fill=M3_SURFACE_HIGH if toggled else M3_PRIMARY, stroke=M3_OUTLINE if toggled else None, stroke_width=1.8 if toggled else 0.0, radius=16),
            Circle("SwOn_Thm", 16 if toggled else 36, 16, 8 if toggled else 12, fill=M3_OUTLINE if toggled else M3_ON_PRIMARY),
            Path("SwOn_Chk", 10 if toggled else 30, 10, "M2 6 L5 9 L10 3", width=12, height=12, viewbox_w=12, viewbox_h=12, stroke=M3_PRIMARY, stroke_width=2.0, opacity=0.0 if toggled else 1.0),
            Text("SwOn_Lbl", 60, 9, "Off" if toggled else "On", font_size=11.0, color=M3_TEXT_DIM if toggled else M3_TEXT),
            # Right switch
            Rect("SwOff_Trk", 96, 0, 52, 32, fill=M3_PRIMARY if toggled else M3_SURFACE_HIGH, stroke=None if toggled else M3_OUTLINE, stroke_width=0.0 if toggled else 1.8, radius=16),
            Circle("SwOff_Thm", 132 if toggled else 112, 16, 12 if toggled else 8, fill=M3_ON_PRIMARY if toggled else M3_OUTLINE),
            Text("SwOff_Lbl", 156, 9, "On" if toggled else "Off", font_size=11.0, color=M3_TEXT if toggled else M3_TEXT_DIM),
        ],
    )


def _m3_checkbox_radio_group(x: float = 0.0, y: float = 0.0, toggled: bool = False) -> Group:
    return Group(
        name="M3CheckboxRadio",
        x=x,
        y=y,
        children=[
            # Checkbox 1
            Rect("CB_On", 0, 4, 20, 20, fill=None if toggled else M3_PRIMARY, stroke=M3_OUTLINE if toggled else None, stroke_width=1.8 if toggled else 0.0, radius=4),
            Path("CB_OnM", 4, 8, "M1 6 L5 10 L11 2", width=12, height=12, viewbox_w=12, viewbox_h=12, stroke=M3_ON_PRIMARY, stroke_width=2.2, opacity=0.0 if toggled else 1.0),
            Text("CB_OnL", 28, 7, "Off" if toggled else "Checked", font_size=10.2, color=M3_TEXT_DIM if toggled else M3_TEXT),
            # Checkbox 2
            Rect("CB_Off", 86, 4, 20, 20, fill=M3_PRIMARY if toggled else None, stroke=None if toggled else M3_OUTLINE, stroke_width=0.0 if toggled else 1.8, radius=4),
            Text("CB_OffL", 114, 7, "Checked" if toggled else "Unchecked", font_size=10.2, color=M3_TEXT if toggled else M3_TEXT_DIM),
            # Checkbox 3 (Indeterminate / Checked)
            Rect("CB_Ind", 186, 4, 20, 20, fill=M3_PRIMARY, radius=4),
            Rect("CB_IndB", 191, 13, 10, 2.6, fill=M3_ON_PRIMARY, radius=1.2),
            Text("CB_IndL", 214, 7, "Partial", font_size=10.2, color=M3_TEXT),
            # Radio 1 / 2
            Circle("RB_On", 282, 14, 10, fill=None, stroke=M3_OUTLINE if toggled else M3_PRIMARY, stroke_width=1.8 if toggled else 2.0),
            Circle("RB_OnD", 364 if toggled else 282, 14, 5, fill=M3_PRIMARY),
            Text("RB_OnL", 298, 7, "Off" if toggled else "Selected", font_size=10.2, color=M3_TEXT_DIM if toggled else M3_TEXT),
            Circle("RB_Off", 364, 14, 10, fill=None, stroke=M3_PRIMARY if toggled else M3_OUTLINE, stroke_width=2.0 if toggled else 1.8),
            Text("RB_OffL", 380, 7, "On" if toggled else "Off", font_size=10.2, color=M3_TEXT if toggled else M3_TEXT_DIM),
        ],
    )


def _m3_chips_row(x: float = 0.0, y: float = 0.0, hovered: bool = False) -> Group:
    return Group(
        name="M3ChipsRow",
        x=x,
        y=y,
        children=[
            _pill_chip("Chip_Assist", 0, 0, 114, 32, "Queue · 12", fill="#303547" if hovered else M3_SURFACE_HIGH, fg="#ffffff" if hovered else M3_TEXT, stroke=M3_PRIMARY if hovered else M3_OUTLINE_VAR, font_size=10.5, icon_name="play_queue", icon_size=14, radius=8),
            _pill_chip("Chip_Filter", 124, 0, 104, 32, "✓ 7ZLAF v7", fill="#505675" if hovered else M3_SECONDARY_CONT, fg="#ffffff" if hovered else M3_ON_PRIMARY_CONT, stroke="#dee1ff" if hovered else M3_PRIMARY, font_size=10.5, radius=8),
            _pill_chip("Chip_Input", 238, 0, 138, 32, "24-bit · 96 kHz", fill=M3_PRIMARY_CONT if hovered else M3_SURFACE, fg=M3_ON_PRIMARY_CONT if hovered else M3_TEXT_DIM, stroke=M3_PRIMARY if hovered else M3_OUTLINE, font_size=10.2, radius=8),
        ],
    )


def _m3_search_bar(x: float = 0.0, y: float = 0.0, w: float = 358.0, focused: bool = False) -> Group:
    return Group(
        name="M3SearchBar",
        x=x,
        y=y,
        children=[
            Rect("MSB_Bg", 0, 0, w, 48, fill="#282d3f" if focused else M3_SURFACE_HIGH, stroke=M3_PRIMARY if focused else M3_OUTLINE_VAR, stroke_width=1.8 if focused else 0.8, radius=24),
            make_icon("search", 16, 15, size=18, color=M3_PRIMARY if focused else M3_TEXT_DIM),
            Text("MSB_Txt", 44, 16, "ReplayGain" if focused else "Search settings...", font_size=13.0, color=M3_TEXT if focused else M3_TEXT_DIM),
            make_icon("close", w - 34, 16, size=16, color=M3_TEXT if focused else M3_TEXT_DIM),
        ],
    )


def _m3_outlined_text_field(x: float = 0.0, y: float = 0.0, w: float = 300.0, focused: bool = False) -> Group:
    return Group(
        name="M3OutlinedTextField",
        x=x,
        y=y,
        children=[
            Rect("OTF_Box", 0, 8, w, 48, fill="#161822" if focused else M3_BG, stroke="#7ad0f0" if focused else M3_PRIMARY, stroke_width=2.2 if focused else 1.6, radius=6),
            Rect("OTF_Cut", 12, 0, 62, 16, fill=M3_BG),
            Text("OTF_Lbl", 16, 1, "Album Title", font_size=9.5, color="#7ad0f0" if focused else M3_PRIMARY, font_weight="Bold" if focused else "Semibold"),
            Text("OTF_Val", 16, 24, "Nebula Sessions (Live Master)", font_size=12.5, color="#ffffff" if focused else M3_TEXT),
        ],
    )


def _m3_slider_and_progress(x: float = 0.0, y: float = 0.0, w: float = 340.0) -> Group:
    return Group(
        name="M3SliderAndProgress",
        x=x,
        y=y,
        children=[
            Text("MS_L1", 0, 0, "Discrete Float Blur Slider (4–24 px)", font_size=9.6, color=M3_TEXT_DIM),
            Rect("MS_Trk", 0, 22, w, 6, fill=M3_SURFACE_HIGH, radius=3),
            Rect("MS_Fil", 0, 22, w * 0.62, 6, fill=M3_PRIMARY, radius=3),
            Circle("MS_T1", 0 + w * 0.25, 25, 2.0, fill=M3_TEXT_DIM),
            Circle("MS_T2", 0 + w * 0.50, 25, 2.0, fill=M3_BG),
            Circle("MS_T3", 0 + w * 0.75, 25, 2.0, fill=M3_TEXT_DIM),
            Circle("MS_Knb", w * 0.62, 25, 9.5, fill=M3_PRIMARY, stroke=M3_BG, stroke_width=2.0),
            Text("MS_L2", 0, 46, "LinearProgressIndicator (72% buffered)", font_size=9.6, color=M3_TEXT_DIM),
            Rect("MP_Trk", 0, 66, w, 4, fill=M3_PRIMARY_CONT, radius=2),
            Rect("MP_Fil", 0, 66, w * 0.72, 4, fill=M3_PRIMARY, radius=2),
        ],
    )


def _m3_frosted_elevated_card(x: float = 0.0, y: float = 0.0, w: float = 300.0, h: float = 152.0, hovered: bool = False) -> Group:
    return Group(
        name="M3FrostedElevatedCard",
        x=x,
        y=y,
        children=[
            ImageRect("FEC_Art", 0, 0, w, h, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=20, blur=Blur(14.0, -4.0, 1.0, False)),
            _frosted_rect("FEC_Glass", 12, 16, w - 24, h - 32, tint="#24283c" if hovered else "#1a1c28", fill_opacity=0.80 if hovered else 0.72, blur_amount=20.0 if hovered else 16.0, stroke=M3_PRIMARY if hovered else "#ffffff", stroke_alpha=0.68 if hovered else 0.2, stroke_width=1.4 if hovered else 1.0, radius=16),
            Text("FEC_T", 26, 30, "FilledCard (16px Glass)", font_size=12.8, color="#ffffff", font_weight="Bold"),
            Text("FEC_S", 26, 52, "Native Background Blur over\nlinear-light RGBA_F16 artwork", font_size=9.6, color="#d5dcf0", line_height=14),
            _pill_chip("FEC_Btn", 26, 94, 118, 28, "Split View", fill="#45539e" if hovered else M3_PRIMARY_CONT, fg="#ffffff" if hovered else M3_ON_PRIMARY_CONT, font_size=9.8),
        ],
    )


def _m3_queue_track_row(x: float = 0.0, y: float = 0.0, w: float = 358.0, playing: bool = False) -> Group:
    return Group(
        name="M3QueueTrackRow",
        x=x,
        y=y,
        children=[
            Rect("QTR_Bg", 0, 0, w, 58, fill="#27305e" if playing else M3_SURFACE, stroke=M3_PRIMARY if playing else M3_OUTLINE_VAR, stroke_width=1.3 if playing else 0.7, radius=14),
            _logo_thumb("QTR_Logo", 9, 9, 40, use_m3=True, bg="#171b28", radius=9, pad=4),
            Text("QTR_T", 60, 11, "02 · Cobalt Rain", font_size=12.5, color="#ffffff" if playing else M3_TEXT, font_weight="Bold" if playing else "Semibold"),
            Text("QTR_S", 60, 30, "Nebula Sessions · v6 Virtual", font_size=9.8, color=M3_ON_PRIMARY_CONT if playing else M3_TEXT_DIM),
            _pill_chip("QTR_B", w - 108, 18, 64, 22, "PLAYING" if playing else "Album #02", fill=M3_PRIMARY if playing else "#213a4f", fg=M3_ON_PRIMARY if playing else "#7ad0f0", font_size=8.4, radius=8),
            Line("QTR_D1", w - 30, 23, w - 12, 23, stroke=M3_PRIMARY if playing else M3_OUTLINE, stroke_width=1.6),
            Line("QTR_D2", w - 30, 29, w - 12, 29, stroke=M3_PRIMARY if playing else M3_OUTLINE, stroke_width=1.6),
            Line("QTR_D3", w - 30, 35, w - 12, 35, stroke=M3_PRIMARY if playing else M3_OUTLINE, stroke_width=1.6),
        ],
    )


def _m3_modal_bottom_sheet_header(x: float = 0.0, y: float = 0.0, w: float = 340.0) -> Group:
    return Group(
        name="M3ModalBottomSheetHeader",
        x=x,
        y=y,
        children=[
            Rect("MBSH_Bg", 0, 0, w, 92, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=(28, 28, 10, 10)),
            Rect("MBSH_Handle", (w - 32) / 2, 12, 32, 4, fill=M3_OUTLINE, radius=2),
            Text("MBSH_T", 20, 32, "ModalBottomSheet Header", font_size=14.0, color=M3_TEXT, font_weight="Bold"),
            Text("MBSH_S", 20, 54, "32×4 dp drag handle · 28 dp top corners", font_size=9.8, color=M3_TEXT_DIM),
        ],
    )


def _m3_alert_dialog(x: float = 0.0, y: float = 0.0, w: float = 312.0, h: float = 166.0) -> Group:
    return Group(
        name="M3AlertDialog",
        x=x,
        y=y,
        children=[
            Rect("AD_Bg", 0, 0, w, h, fill="#222532", stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=28, shadow=DropShadow(0, 10, 24, "#000000", 0.45)),
            Text("AD_T", 24, 22, "AlertDialog (28dp)", font_size=15.0, color=M3_TEXT, font_weight="Bold"),
            Text("AD_B", 24, 48, "Confirm metadata lookup over HTTPS\nvia MusicBrainz & iTunes Search API.", font_size=10.2, color=M3_TEXT_DIM, line_height=15),
            _pill_chip("AD_Cancel", w - 186, h - 46, 78, 30, "Cancel", fill="#222532", fg=M3_PRIMARY, font_size=10.4),
            _pill_chip("AD_Ok", w - 98, h - 46, 76, 30, "Lookup", fill=M3_PRIMARY, fg=M3_ON_PRIMARY, font_size=10.4),
        ],
    )


def _m3_snackbar_toast(x: float = 0.0, y: float = 0.0, w: float = 336.0) -> Group:
    return Group(
        name="M3SnackbarToast",
        x=x,
        y=y,
        children=[
            Rect("SB_Bg", 0, 0, w, 48, fill="#2f323d", stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=10, shadow=DropShadow(0, 8, 20, "#000000", 0.48)),
            ImageRect("SB_Logo", 14, 14, 20, 20, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"),
            Text("SB_Txt", 42, 16, "Developer options unlocked!", font_size=11.5, color="#f2f0f7", font_weight="Semibold"),
            Text("SB_Act", w - 62, 16, "Open", font_size=11.5, color=M3_PRIMARY, font_weight="Bold", align="right", width=46),
        ],
    )


def build_android_ui_kit_components() -> list[ComponentDef]:
    """Return 16 reusable Google Material 3 & Android Auto UI Kit ComponentDefs (10 with interactive states)."""
    return [
        ComponentDef("m3-center-aligned-top-app-bar", "M3 — CenterAlignedTopAppBar", 390.0, 64.0, [_m3_center_app_bar()], "Material 3"),
        ComponentDef("m3-navigation-bar-3tab", "M3 — NavigationBar (3-Tab)", 390.0, 78.0, [_m3_navigation_bar()], "Material 3"),
        ComponentDef(
            "m3-fab-extended-fab",
            "M3 — Primary FAB + Extended FAB",
            242.0,
            56.0,
            [_m3_fab_pair()],
            "Material 3",
            states=[
                ComponentStateDef("hover-pressed", "Hover Pressed State", [_m3_fab_pair(hovered=True)], trigger="hover"),
            ],
        ),
        ComponentDef(
            "m3-button-states",
            "M3 — Button States (Filled, Tonal, Outlined, Text)",
            452.0,
            40.0,
            [_m3_button_states()],
            "Material 3",
            states=[
                ComponentStateDef("hover", "Hover State", [_m3_button_states(hovered=True)], trigger="hover"),
            ],
        ),
        ComponentDef(
            "m3-segmented-button",
            "M3 — SegmentedButton (Track | Album)",
            500.0,
            38.0,
            [_m3_segmented_buttons()],
            "Material 3",
            states=[
                ComponentStateDef("album-selected", "Album Selected State", [_m3_segmented_buttons(album_selected=True)], trigger="tap", return_trigger="tap"),
            ],
        ),
        ComponentDef(
            "m3-switch-on-off",
            "M3 — Switch (On & Off)",
            196.0,
            32.0,
            [_m3_switch_pair()],
            "Material 3",
            states=[
                ComponentStateDef("toggled", "Toggled State", [_m3_switch_pair(toggled=True)], trigger="tap", return_trigger="tap"),
            ],
        ),
        ComponentDef(
            "m3-checkbox-radiobutton",
            "M3 — Checkbox & RadioButton",
            412.0,
            28.0,
            [_m3_checkbox_radio_group()],
            "Material 3",
            states=[
                ComponentStateDef("toggled", "Toggled State", [_m3_checkbox_radio_group(toggled=True)], trigger="tap", return_trigger="tap"),
            ],
        ),
        ComponentDef(
            "m3-filter-assist-chips",
            "M3 — Filter & Assist Chips",
            376.0,
            32.0,
            [_m3_chips_row()],
            "Material 3",
            states=[
                ComponentStateDef("selected-hover", "Selected Hover State", [_m3_chips_row(hovered=True)], trigger="hover"),
            ],
        ),
        ComponentDef(
            "m3-searchbar",
            "M3 — SearchBar",
            358.0,
            48.0,
            [_m3_search_bar()],
            "Material 3",
            states=[
                ComponentStateDef("focused", "Focused State", [_m3_search_bar(focused=True)], trigger="tap", return_trigger="tap"),
            ],
        ),
        ComponentDef(
            "m3-outlined-textfield",
            "M3 — OutlinedTextField",
            300.0,
            56.0,
            [_m3_outlined_text_field()],
            "Material 3",
            states=[
                ComponentStateDef("focused", "Focused State", [_m3_outlined_text_field(focused=True)], trigger="hover"),
            ],
        ),
        ComponentDef("m3-seekbar-slider", "M3 — Seekbar & Discrete Slider", 340.0, 74.0, [_m3_slider_and_progress()], "Material 3"),
        ComponentDef(
            "m3-frosted-elevated-card",
            "M3 — Frosted ElevatedCard",
            300.0,
            152.0,
            [_m3_frosted_elevated_card()],
            "Material 3",
            states=[
                ComponentStateDef("hover", "Hover State", [_m3_frosted_elevated_card(hovered=True)], trigger="hover"),
            ],
        ),
        ComponentDef(
            "m3-queue-track-row",
            "M3 — Queue Track Row",
            358.0,
            58.0,
            [_m3_queue_track_row()],
            "Material 3",
            states=[
                ComponentStateDef("active-playing", "Active Playing State", [_m3_queue_track_row(playing=True)], trigger="tap", return_trigger="tap"),
            ],
        ),
        ComponentDef("m3-modal-bottom-sheet-header", "M3 — ModalBottomSheet Handle & Header", 340.0, 92.0, [_m3_modal_bottom_sheet_header()], "Material 3"),
        ComponentDef("m3-alert-dialog-28dp", "M3 — AlertDialog (28dp)", 312.0, 166.0, [_m3_alert_dialog()], "Material 3"),
        ComponentDef("m3-snackbar-toast", "M3 — Snackbar Toast", 336.0, 48.0, [_m3_snackbar_toast()], "Material 3"),
    ]


def _build_a00b_google_material_ui_kit_sheet() -> Artboard:
    """Google Material Design 3 UI Kit & 7ZLAF Android Component Library sticker sheet (1440x1240)."""
    w, h = 1440.0, 1240.0

    # Section 1: App Bars, System Bars & Navigation (y=110..384)
    sec1 = Group(
        name="M3Sec1_BarsAndNav",
        x=36,
        y=110,
        children=[
            Text("S1_Hdr", 0, 0, "1. APP BARS, SYSTEM BARS & NAVIGATION  (CenterAlignedTopAppBar, LargeTopAppBar, NavigationBar, NavigationDrawer)", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
            Rect("S1_Panel", 0, 22, 1368, 250, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=20),
            # Left col: Status Bar + CenterAlignedTopAppBar + LargeTopAppBar
            Group(
                name="S1_StatusWrap",
                x=20,
                y=40,
                children=[
                    Rect("S1_StBg", 0, 0, 390, 36, fill=M3_BG, stroke=M3_OUTLINE_VAR, stroke_width=0.7, radius=10),
                    _status_bar(390, fg=M3_TEXT),
                ],
            ),
            _m3_center_app_bar(20, 88, 390, "Now Playing"),
            # LargeTopAppBar
            Group(
                name="S1_LargeBar",
                x=20,
                y=164,
                children=[
                    Rect("LTAB_Bg", 0, 0, 390, 92, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=14),
                    Path("LTAB_Back", 16, 16, "M12 4 L6 9 L12 14", width=18, height=18, viewbox_w=18, viewbox_h=18, stroke=M3_TEXT, stroke_width=1.8),
                    make_icon("search", 316, 15, size=18, color=M3_TEXT),
                    make_icon("settings", 352, 15, size=18, color=M3_TEXT),
                    Text("LTAB_Title", 20, 48, "Settings", font_size=24.0, color=M3_TEXT, font_weight="Bold"),
                    Text("LTAB_Tag", 296, 56, "LargeTopAppBar", font_size=8.8, color=M3_PRIMARY, font_family="Consolas"),
                ],
            ),
            # Middle col: NavigationBar (3-Tab) + label
            Text("S1_NavLbl", 442, 42, "NAVIGATION BAR (3-DESTINATION M3)", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_navigation_bar(442, 62, 390),
            # Android Auto mini tab bar specimen
            Text("S1_AutoLbl", 442, 162, "ANDROID AUTO MEDIALIBRARYSERVICE TABS", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            Rect("S1_AutoBg", 442, 182, 390, 74, fill="#0f141e", stroke="#354863", stroke_width=0.9, radius=14),
            ImageRect("S1_AutoLogo", 458, 205, 28, 28, image_path=ANDROID_LOGO_PATH, scale_behavior="contain"),
            _pill_chip("S1_AutoTabQ", 500, 198, 114, 42, "Queue", fill="#1f3b5c", fg="#7ad0f0", stroke="#7ad0f0", icon_name="play_queue", icon_size=15, font_size=12.0),
            _pill_chip("S1_AutoTabA", 626, 198, 124, 42, "Albums", fill="#181d28", fg="#d6e0f0", stroke="#404d66", icon_name="folder", icon_size=15, font_size=12.0),

            # Right col: NavigationDrawer item tiles
            Text("S1_DrwLbl", 864, 42, "NAVIGATION DRAWER ITEMS", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            Rect("S1_DrwBg", 864, 62, 484, 194, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.8, radius=18),
            Rect("S1_DrwAct", 878, 76, 456, 42, fill=M3_PRIMARY_CONT, radius=21),
            ImageRect("S1_DrwLogo", 894, 87, 20, 20, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"),
            Text("S1_DrwT1", 926, 89, "Now Playing  (Active destination)", font_size=12.0, color=M3_ON_PRIMARY_CONT, font_weight="Bold"),
            make_icon("play_queue", 894, 132, size=18, color=M3_TEXT_DIM),
            Text("S1_DrwT2", 926, 133, "Play Queue · 12 tracks", font_size=12.0, color=M3_TEXT),
            make_icon("equalizer", 894, 174, size=18, color=M3_TEXT_DIM),
            Text("S1_DrwT3", 926, 175, "10-Band Equalizer & ReplayGain 2.0", font_size=12.0, color=M3_TEXT),
            make_icon("settings", 894, 214, size=18, color=M3_TEXT_DIM),
            Text("S1_DrwT4", 926, 215, "Settings & Developer Options", font_size=12.0, color=M3_TEXT),
        ],
    )

    # Section 2: Actions, FABs & Segmented Buttons (y=402..616)
    sec2 = Group(
        name="M3Sec2_ActionsAndFabs",
        x=36,
        y=402,
        children=[
            Text("S2_Hdr", 0, 0, "2. ACTIONS, FABS, ICON BUTTONS & SEGMENTED BUTTONS  (FAB 56dp, ExtendedFAB, Button States, SingleChoiceSegmentedButtonRow)", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
            Rect("S2_Panel", 0, 22, 1368, 190, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=20),
            Text("S2_FabL", 22, 40, "FLOATING ACTION BUTTONS", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_fab_pair(22, 62),
            Text("S2_BtnL", 304, 40, "BUTTON STATES (FILLED / TONAL / OUTLINED / TEXT)", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_button_states(304, 68),
            Text("S2_IconL", 802, 40, "ICON BUTTONS (STD / FILLED / TONAL / OUTLINED)", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            Circle("IB_Std", 826, 86, 20, fill=M3_SURFACE),
            make_icon("play", 816, 76, size=20, color=M3_TEXT),
            Circle("IB_Fill", 886, 86, 20, fill=M3_PRIMARY),
            make_icon("play", 876, 76, size=20, color=M3_ON_PRIMARY),
            Circle("IB_Ton", 946, 86, 20, fill=M3_SECONDARY_CONT),
            make_icon("pause", 936, 76, size=20, color=M3_ON_PRIMARY_CONT),
            Circle("IB_Out", 1006, 86, 20, fill=M3_SURFACE, stroke=M3_OUTLINE, stroke_width=1.2),
            make_icon("next", 996, 76, size=20, color=M3_TEXT),
            Text("S2_SegL", 22, 136, "SINGLE-CHOICE SEGMENTED BUTTON ROWS (Track | Album  &  Off | Auto | Track | Album)", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_segmented_buttons(22, 156),
            _pill_chip("S2_LinkA01", 1070, 156, 274, 38, "Inspect Live in a01 Split View →", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=10.5, link_to="a01-android-now-playing-m3"),
        ],
    )

    # Section 3: Selection, Chips & Sliders (y=634..826)
    sec3 = Group(
        name="M3Sec3_SelectionChipsSliders",
        x=36,
        y=634,
        children=[
            Text("S3_Hdr", 0, 0, "3. SELECTION CONTROLS, CHIPS & SLIDERS  (M3 Switch 24/16dp, Checkbox, RadioButton, Chips, Slider, LinearProgressIndicator)", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
            Rect("S3_Panel", 0, 22, 1368, 168, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=20),
            Text("S3_SwL", 22, 42, "SWITCH (ON 24dp / OFF 16dp)", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_switch_pair(22, 64),
            Text("S3_CbL", 268, 42, "CHECKBOX & RADIOBUTTON STATES", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_checkbox_radio_group(268, 66),
            Text("S3_ChL", 22, 118, "ASSIST / FILTER / INPUT CHIPS", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_chips_row(22, 140),
            Text("S3_SlL", 740, 42, "SLIDERS & PROGRESS INDICATOR", font_size=9.2, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_slider_and_progress(740, 68, 598),
        ],
    )

    # Section 4: Text Fields, Search, Cards, Sheets, Dialogs & Snackbars (y=844..1204)
    sec4 = Group(
        name="M3Sec4_FieldsCardsSheets",
        x=36,
        y=844,
        children=[
            Text("S4_Hdr", 0, 0, "4. TEXT FIELDS, SEARCH, CARDS, BOTTOM SHEETS, DIALOGS & SNACKBARS  (SearchBar, Filled/Outlined Cards, 28dp AlertDialog, Snackbar)", font_size=10.5, color=M3_PRIMARY, font_weight="Bold"),
            Rect("S4_Panel", 0, 22, 1368, 338, fill=M3_SURFACE, stroke=M3_OUTLINE_VAR, stroke_width=0.9, radius=20),
            # Column 1: SearchBar + OutlinedTextField + FilledTextField + QueueTrackRow
            _m3_search_bar(22, 42, 358),
            _m3_outlined_text_field(22, 102, 358),
            # FilledTextField
            Group(
                name="M3FilledTextField",
                x=22,
                y=172,
                children=[
                    Rect("FTF_Bg", 0, 0, 358, 50, fill=M3_SURFACE_HIGH, radius=(6, 6, 0, 0)),
                    Line("FTF_Line", 0, 50, 358, 50, stroke=M3_PRIMARY, stroke_width=2.0),
                    Text("FTF_Lbl", 14, 7, "Artist (FilledTextField)", font_size=9.2, color=M3_PRIMARY, font_weight="Semibold"),
                    Text("FTF_Val", 14, 24, "TenPanda Ensemble", font_size=12.5, color=M3_TEXT),
                ],
            ),
            Text("S4_QtrLbl", 22, 240, "QUEUE TRACK ROW (FALLBACK LOGO THUMB)", font_size=8.8, color=M3_TEXT_DIM, font_weight="Bold"),
            _m3_queue_track_row(22, 258, 358),

            # Column 2: FilledCard (frosted 16px blur) + OutlinedCard (OLED #000000)
            _m3_frosted_elevated_card(406, 42, 300, 152),
            Group(
                name="M3OledOutlinedCard",
                x=406,
                y=208,
                children=[
                    Rect("OOC_Bg", 0, 0, 300, 134, fill=OLED_BG, stroke=OLED_BORDER, stroke_width=1.2, radius=20),
                    ImageRect("OOC_Logo", 16, 18, 32, 32, image_path=ANDROID_LOGO_PATH, scale_behavior="contain"),
                    Text("OOC_T", 58, 18, "OutlinedCard (OLED)", font_size=12.8, color=OLED_TEXT, font_weight="Bold"),
                    Text("OOC_S", 58, 36, "Pure #000000 · Blur OFF", font_size=9.4, color=OLED_CYAN),
                    Text("OOC_B", 16, 62, "1 dp outline container for pixel-off\nAMOLED battery savings & dev mode.", font_size=9.6, color=OLED_TEXT_DIM, line_height=14),
                    _pill_chip("OOC_Btn", 16, 96, 128, 26, "OLED Screen →", fill="#0c1828", fg=OLED_CYAN, stroke=OLED_COBALT, font_size=9.2, link_to="a03-android-now-playing-oled"),
                ],
            ),

            # Column 3: ModalBottomSheet + Snackbar + AlertDialog
            _m3_modal_bottom_sheet_header(732, 42, 300),
            _m3_snackbar_toast(732, 152, 300),
            Text("S4_TyLbl", 732, 218, "DOCUMENT ASSETS INVENTORY", font_size=9.0, color=M3_PRIMARY, font_weight="Bold"),
            Rect("S4_TyBox", 732, 236, 300, 106, fill=M3_SURFACE_HIGH, stroke=M3_OUTLINE_VAR, stroke_width=0.7, radius=14),
            Text(
                "S4_TyTxt",
                746,
                248,
                "• 25 Color Swatches (M3 / Monet / Holo / OLED)\n"
                "• 10 Character Styles (Segoe UI / Consolas)\n"
                "• 4 Gradients (Hero, Pill, Holo, Auto)\n"
                "• 16 Reusable XD Symbols / Components\n"
                "• 16 Artboards (a00–a14 + a00b UI Kit)",
                font_size=9.4,
                color=M3_TEXT_DIM,
                line_height=17,
            ),
            _m3_alert_dialog(1050, 42, 298, 174),
            _pill_chip("S4_LinkA05", 1050, 234, 298, 32, "Tag Editor AlertDialog (a05) →", fill=M3_SURFACE_HIGH, fg=M3_PRIMARY, stroke=M3_OUTLINE_VAR, font_size=9.8, link_to="a05-android-tag-editor-and-dialogs"),
            _pill_chip("S4_LinkA06", 1050, 274, 298, 32, "Changelog Bottom Sheet (a06) →", fill=M3_SURFACE_HIGH, fg=M3_PRIMARY, stroke=M3_OUTLINE_VAR, font_size=9.8, link_to="a06-android-changelog-and-licenses-sheet"),
            _pill_chip("S4_LinkA11", 1050, 314, 298, 30, "About & Unlock Toast (a11) →", fill=M3_SURFACE_HIGH, fg=M3_TEXT, stroke=M3_OUTLINE_VAR, font_size=9.8, link_to="a11-android-settings-privacy-about"),
        ],
    )

    children: list = [
        Rect("A00bBg", 0, 0, w, h, fill=LinearGradient(165, [GradientStop(0.0, "#121318"), GradientStop(1.0, "#0b0d13")])),
        # Header Banner (y_center = 46.0)
        ImageRect("A00bLogo", 36, 22, 48, 48, image_path=ANDROID_M3_LOGO_PATH, scale_behavior="contain"),
        Text("A00bTitle", 96, 22, "Google Material Design 3 UI Kit & 7ZLAF Android Component Library", font_size=22.0, color=M3_TEXT, font_weight="Bold", width=940),
        Text("A00bSub", 96, 54, "Material You / Expressive M3 & OLED Controls  ·  Document Assets Ready  ·  Android 16 + Auto", font_size=11.5, color=M3_TEXT_DIM, width=940),
        _pill_chip("A00b_BackDS", 1074, 30, 158, 32, "← Design System", fill=M3_SURFACE_HIGH, fg=M3_TEXT, stroke=M3_OUTLINE_VAR, font_size=10.2, link_to="a00-android-design-system"),
        _pill_chip("A00b_ToA01", 1244, 30, 160, 32, "Now Playing →", fill=M3_PRIMARY_CONT, fg=M3_ON_PRIMARY_CONT, stroke=M3_PRIMARY, font_size=10.2, link_to="a01-android-now-playing-m3"),
        sec1,
        sec2,
        sec3,
        sec4,
    ]
    return Artboard(
        slug="a00b-google-material-ui-kit-sheet",
        name="Google Material Design 3 UI Kit & 7ZLAF Android Component Library",
        width=w,
        height=h,
        fill=M3_BG,
        children=children,
        category=CAT_ANDROID_DS,
    )


def build_android_artboards() -> list[Artboard]:
    """Return all 16 standalone Android & Android Auto artboards (`a00`, `a00b`, `a01..a14`, internal links ONLY)."""
    return [
        # 01 - Android Design System & Blurs (2)
        _build_a00_android_design_system(),
        _build_a00b_google_material_ui_kit_sheet(),
        # 02 - Android Player, Queue & Sheets (6)
        _build_a01_now_playing_m3_split(),
        _build_a02_now_playing_collapsed(),
        _build_a03_now_playing_oled(),
        _build_a04_queue_and_add_menu(),
        _build_a05_tag_editor_and_dialogs(),
        _build_a06_changelog_and_licenses_sheet(),
        # 03 - Android Hierarchical Settings & Developer Menus (6)
        _build_a07_settings_root_menu(),
        _build_a08_settings_appearance(),
        _build_a09_settings_playback(),
        _build_a10_settings_audio_dsp(),
        _build_a11_settings_privacy_about(),
        _build_a12_developer_menu(),
        # 04 - Android Auto Automotive UI (2)
        _build_a13_android_auto_browse_menus(),
        _build_a14_android_auto_now_playing(),
    ]


def build_mobile_and_platform_artboards() -> list[Artboard]:
    """Convenience helper returning the 4 platform artboards followed by the 15 Android artboards."""
    return build_platform_artboards() + build_android_artboards()
