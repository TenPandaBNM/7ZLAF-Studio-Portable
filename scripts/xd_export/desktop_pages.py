"""Design System + Slint UI Kit + Desktop Page artboards for the 7ZLAF Studio Adobe XD export.

Artboards exported by `build_desktop_page_artboards()` (10 total — original 9 + new 01c):
1.  00-design-system                 (1600x1200, "01 - Design System")
2.  00b-windows-ui-kit-sticker-sheet (1600x1320, "01 - Design System")
3.  01-music-player-dark             (1200x800,  "02 - Desktop Pages")
4.  01c-music-player-min-860x620     (860x620,   "02 - Desktop Pages")
5.  02-music-player-light            (1200x800,  "02 - Desktop Pages")
6.  03-play-queue                    (1200x800,  "02 - Desktop Pages")
7.  04-cd-ripper                     (1200x800,  "02 - Desktop Pages")
8.  05-single-track                  (1200x800,  "02 - Desktop Pages")
9.  06-batch-converter               (1200x800,  "02 - Desktop Pages")
10. 07-metadata-editor               (1200x800,  "02 - Desktop Pages")
"""

from __future__ import annotations

from typing import Any

from .icons import list_icon_names, make_icon
from .scene import (
    ACEHERCULES_LOGO_PATH,
    APP_LOGO_PATH,
    Artboard,
    Blur,
    DEFAULT_ALBUM_ART_PATH,
    DEMO_COVER_ART_PATH,
    Group,
    ImageRect,
    Line,
    Path,
    Rect,
    TENPANDABNM_LOGO_PATH,
    Text,
)
from .theme_tokens import (
    DARK_THEME,
    LIGHT_THEME,
    _make_infobar_banner,
    aero_shaft_gradient,
    button_gloss_gradient,
    make_album_scrubber,
    make_badge,
    make_checkbox,
    make_desktop_shell,
    make_info_tooltip,
    make_input_box,
    make_open_dropdown_menu,
    make_panel_card,
    make_progress_bar,
    make_queue_track_row,
    make_rect_button,
    make_slider,
    make_spectrum_visualizer,
    make_transport_orb,
    soft_shadow,
)

# ---------------------------------------------------------------------------
# Unified Demo Album Data ("Lossless Horizons" — matches b1-album-queue.png)
# ---------------------------------------------------------------------------

DEMO_ALBUM_TITLE = "Lossless Horizons"
DEMO_ARTIST = "7ZLAF Studio Ensemble"
DEMO_YEAR = "2026"
DEMO_ACTIVE_TRACK = 3
DEMO_TOTAL_TRACKS = 6
DEMO_TRACK_TITLE = "03 - Prism Contiguity"
DEMO_TIME_LABEL = "0:10 / 0:27"
DEMO_PROGRESS_NORM = 10.0 / 27.0

LOSSLESS_HORIZONS_TRACKS: list[tuple[str, str, str, str]] = [
    ("01", "01 - Overture in Cobalt Glass", DEMO_ARTIST, "0:04"),
    ("02", "02 - Signal Over the Horizon", DEMO_ARTIST, "0:05"),
    ("03", "03 - Prism Contiguity", DEMO_ARTIST, "0:05"),
    ("04", "04 - Nocturne for Gapless Streams", DEMO_ARTIST, "0:04"),
    ("05", "05 - True-Peak Horizon (-0.3 dBFS)", DEMO_ARTIST, "0:05"),
    ("06", "06 - Lead-Out Verification", DEMO_ARTIST, "0:04"),
]

LOSSLESS_HORIZONS_MARKERS: list[tuple[int, str, float, float, str]] = [
    (1, "Overture in Cobalt Glass", 0.0 / 27.0, 4.0 / 27.0, "0:00"),
    (2, "Signal Over the Horizon", 4.0 / 27.0, 9.0 / 27.0, "0:04"),
    (3, "Prism Contiguity", 9.0 / 27.0, 14.0 / 27.0, "0:09"),
    (4, "Nocturne for Gapless Streams", 14.0 / 27.0, 18.0 / 27.0, "0:14"),
    (5, "True-Peak Horizon (-0.3 dBFS)", 18.0 / 27.0, 23.0 / 27.0, "0:18"),
    (6, "Lead-Out Verification", 23.0 / 27.0, 27.0 / 27.0, "0:23"),
]

V6_BACKEND_NOTE = (
    "Uses V6 - Standard (8 Threads mode) (target 8 thread(s); resolved budget 8 worker(s); "
    "256K-frame streaming chunks, shared-memory Rice pilot, bounded 4-8 MiB LZMA2 streams, SHA-256 verification)."
)

WASAPI_SHARED_NOTE = (
    "Shared: Headphones (Realtek USB Audio) (Windows WASAPI) "
    "[bit-perfect] (OS mixer active; not bit-perfect)"
)

EQ_BAND_CAPTIONS = ("31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k")
EQ_BAND_DEMO_NORMS = (0.58, 0.65, 0.54, 0.46, 0.50, 0.52, 0.60, 0.66, 0.58, 0.54)


# ---------------------------------------------------------------------------
# Local Helpers
# ---------------------------------------------------------------------------

def _page_heading(
    name: str,
    x: float,
    y: float,
    w: float,
    title: str,
    subtitle: str,
    t: dict[str, str],
) -> Group:
    return Group(
        name,
        x,
        y,
        [
            Text(
                f"{name} Title",
                0,
                0,
                title,
                font_size=18.0,
                color=t["text_primary"],
                font_weight="SemiBold",
                width=w,
            ),
            Text(
                f"{name} Sub",
                0,
                23,
                subtitle,
                font_size=11.5,
                color=t["text_muted"],
                width=w,
            ),
        ],
    )


def _text_link(
    name: str,
    x: float,
    y: float,
    w: float,
    label: str,
    t: dict[str, str],
    link_to: str,
    font_size: float = 11.0,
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
                color=t["link"],
                font_weight="SemiBold",
                align=align,
                width=w,
            )
        ],
        link_to=link_to,
    )


def _eq_panel(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    t: dict[str, str],
    slider_h: float = 78.0,
    helper_text: str = "Shared output only; bypassed in bit-perfect and CD bypass modes.",
    helper_h: float = 28.0,
    norms: tuple[float, ...] = EQ_BAND_DEMO_NORMS,
) -> Group:
    """Exact StudioShell Equalizer card (title 'Equalizer', 'Flat' button only)."""
    card = make_panel_card(name, x, y, w, h, t)
    card.children.extend(
        [
            make_icon("equalizer", 12, 11, size=15.0, color=t["text_primary"]),
            Text(
                f"{name} Title",
                33,
                10.5,
                "Equalizer",
                font_size=13.0,
                color=t["text_primary"],
                font_weight="SemiBold",
                width=max(60.0, w - 106.0),
            ),
            make_rect_button(
                f"{name} Flat",
                w - 64.0,
                7.0,
                52.0,
                24.0,
                "Flat",
                t,
                font_size=11.0,
            ),
            Text(
                f"{name} Note",
                12,
                35,
                helper_text,
                font_size=10.5,
                color=t["text_muted"],
                width=w - 24.0,
                line_height=13.0,
            ),
        ]
    )
    band_top = 35.0 + helper_h
    band_w = (w - 20.0) / 10.0
    for i, (cap, norm) in enumerate(zip(EQ_BAND_CAPTIONS, norms)):
        bx = 10.0 + i * band_w
        card.children.append(
            make_slider(
                f"{name} Band {cap}",
                bx + (band_w - 20.0) / 2.0,
                band_top,
                20.0,
                slider_h,
                norm,
                t,
                vertical=True,
                fill_color=t["eq_amber"],
                thumb_size=10.0,
                groove_thickness=3.5,
            )
        )
        card.children.append(
            Text(
                f"{name} Cap {cap}",
                bx,
                band_top + slider_h + 2.0,
                cap,
                font_size=9.0,
                color=t["text_muted"],
                align="center",
                width=band_w,
            )
        )
    return card


def _telemetry_card(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    status_label: str,
    log_text: str,
    t: dict[str, str],
    progress_norm: float = 0.0,
) -> Group:
    """Exact Slint TelemetryCard matching b1-single-track.png & b1-batch-converter.png."""
    card = make_panel_card(name, x, y, w, h, t, title="Operation telemetry & log")
    log_y = 68.0
    log_h = max(44.0, h - log_y - 12.0)
    card.children.extend(
        [
            Text(
                f"{name} Status",
                12,
                32,
                status_label,
                font_size=11.5,
                color=t["text_muted"],
                width=w - 24.0,
            ),
            make_progress_bar(
                f"{name} Progress",
                12,
                50,
                w - 24.0,
                10.0,
                progress_norm,
                t,
            ),
            Rect(
                f"{name} Log Well",
                12,
                log_y,
                w - 24.0,
                log_h,
                fill=t["table_bg"],
                stroke=t["steel_border"],
                stroke_width=1.0,
                radius=4.0,
            ),
            Text(
                f"{name} Log Text",
                22,
                log_y + 10.0,
                log_text,
                font_size=11.0,
                color=t["text_muted"],
                font_family="Consolas",
                width=w - 44.0,
                line_height=15.0,
            ),
        ]
    )
    return card


def _queue_header_bar(name: str, x: float, y: float, w: float, t: dict[str, str], h: float = 30.0) -> Group:
    """Exact studio_shell.slint QueueGridRow header: # · Source · Track / File · Artist · Length (NO Codec!)."""
    track_col_w = max(180.0, w - 468.0)
    artist_x = w - 260.0
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} BG", 0, 0, w, h, fill=t["table_header_bg"]),
            Line(f"{name} Bottom", 0, h, w, h, stroke=t["steel_border"], stroke_width=1.0),
            Text(f"{name} Idx", 48, 8.5, "#", font_size=11.5, color=t["text_primary"], font_weight="SemiBold", width=40),
            Text(f"{name} Src", 94, 8.5, "Source", font_size=11.5, color=t["text_primary"], font_weight="SemiBold", width=84),
            Text(f"{name} Track", 190, 8.5, "Track / File", font_size=11.5, color=t["text_primary"], font_weight="SemiBold", width=track_col_w),
            Text(f"{name} Artist", artist_x, 8.5, "Artist", font_size=11.5, color=t["text_primary"], font_weight="SemiBold", width=174),
            Text(f"{name} Len", w - 74, 8.5, "Length", font_size=11.5, color=t["text_primary"], font_weight="SemiBold", align="right", width=60),
        ],
    )


def _cd_track_row(
    name: str,
    x: float,
    y: float,
    w: float,
    track_num: str,
    duration: str,
    title: str,
    t: dict[str, str],
    checked: bool = True,
    row_h: float = 28.0,
) -> Group:
    """Exact 4-column CD ripper track row (Rip · Track · Duration · Track title)."""
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} CB Box", 10, (row_h - 15.0) / 2.0, 15.0, 15.0, fill="#e2cfa8" if checked else t["input_bg"], stroke="#668b9e" if checked else t["steel_border"], stroke_width=1.0, radius=3.5),
            *(
                [
                    Path(
                        f"{name} CB Tick",
                        12.0,
                        (row_h - 15.0) / 2.0 + 2.5,
                        "M 1 5 L 4.5 8.5 L 10 1.5",
                        width=10.5,
                        height=10.5,
                        viewbox_w=12.0,
                        viewbox_h=12.0,
                        stroke="#1b2832",
                        stroke_width=2.0,
                    )
                ]
                if checked
                else []
            ),
            Text(f"{name} Track", 54, (row_h - 11.5) / 2.0 - 0.5, track_num, font_size=11.5, color=t["text_primary"], width=48),
            Text(f"{name} Dur", 110, (row_h - 11.5) / 2.0 - 0.5, duration, font_size=11.5, color=t["text_primary"], width=68),
            make_input_box(f"{name} Title", 186, 2.0, w - 196.0, row_h - 4.0, title, theme=t, font_size=11.5),
        ],
    )


def _scroll_indicator(name: str, x: float, y: float, track_h: float, thumb_frac: float, t: dict[str, str]) -> Group:
    """Subtle 6px ScrollView scrollbar indicator matching theme.slint."""
    th = max(32.0, track_h * thumb_frac)
    return Group(
        name,
        x,
        y,
        [
            Rect(f"{name} Track", 0, 0, 5.0, track_h, fill=t["scrollbar_track"], radius=2.5, opacity=0.65),
            Rect(f"{name} Thumb", 0, 0, 5.0, th, fill=t["scrollbar_thumb"], radius=2.5, opacity=0.90),
        ],
    )


# ---------------------------------------------------------------------------
# 1. Design System (1600 x 1200) — Zero background blurs, exact v0.0.6.2-b5 truth
# ---------------------------------------------------------------------------

def _build_design_system() -> Artboard:
    t = DARK_THEME
    w, h = 1600.0, 1200.0
    children: list[Any] = [
        Rect("DS Window Base", 0, 0, w, h, fill=t["window_bg"]),
        ImageRect(
            "DS Artwork Backdrop",
            0,
            68,
            w,
            h - 68,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            opacity=0.14,
            blur=Blur(amount=16.0, background=False),
        ),
        Rect("DS Aero Shafts", 0, 68, w, h - 68, fill=aero_shaft_gradient(t), opacity=0.58),
        # Solid header banner (height = 68)
        Rect("DS Header BG", 0, 0, w, 68, fill=t["header_bg"], stroke=t["toolbar_border"], stroke_width=1.0),
        ImageRect("DS Header Logo", 20, 12, 44, 44, image_path=APP_LOGO_PATH, scale_behavior="contain"),
        Text(
            "DS Title",
            76,
            13,
            "7ZLAF Studio — Design System, Tokens & Slint Rendering Truth",
            font_size=20.0,
            color=t["text_title"],
            font_weight="Bold",
            width=670,
        ),
        Text(
            "DS Subtitle",
            76,
            40,
            "theme.slint Dark & Light globals  ·  Hardcoded C++/Slint literals  ·  0 backdrop-filter (3-pass CPU workspace blur)",
            font_size=11.5,
            color=t["text_muted"],
            width=670,
        ),
        make_rect_button("DS Link Concepts", w - 842, 19, 144, 30, "UI Concepts (A–D)", t, icon_name="fullscreen", link_to="31a-concept-a-library-first", font_size=11.0),
        make_rect_button("DS Link Player", w - 690, 19, 134, 30, "Music Player", t, icon_name="music_player", link_to="01-music-player-dark", font_size=11.0),
        make_rect_button("DS Link Min", w - 548, 19, 140, 30, "Min 860×620", t, icon_name="mini_player", link_to="01c-music-player-min-860x620", font_size=11.0),
        make_rect_button("DS Link Kit", w - 400, 19, 168, 30, "Slint Desktop UI Kit", t, icon_name="settings", link_to="00b-windows-ui-kit-sticker-sheet", font_size=11.0),
        make_badge("DS Badge", w - 220, 20, 192, 28, "SLINT PARITY · v0.0.6.2-b5", t["accent_button_face"], t["accent"], t["accent_button_fg"], font_size=10.5),
    ]

    # --- Section A: Theme Tokens vs Hardcoded C++/Slint Literals ---
    dark_tokens = [
        ("window-bg", DARK_THEME["window_bg"]),
        ("content-bg", DARK_THEME["content_bg"]),
        ("sidebar-bg", DARK_THEME["sidebar_bg"]),
        ("panel-bg", DARK_THEME["panel_bg"]),
        ("panel-border", DARK_THEME["panel_border"]),
        ("header-bg", DARK_THEME["header_bg"]),
        ("dialog-bg", DARK_THEME["dialog_bg"]),
        ("input-bg", DARK_THEME["input_bg"]),
        ("table-bg", DARK_THEME["table_bg"]),
        ("text-primary", DARK_THEME["text_primary"]),
        ("text-muted", DARK_THEME["text_muted"]),
        ("accent", DARK_THEME["accent"]),
        ("accent-btn", DARK_THEME["accent_button_face"]),
        ("eq-amber", DARK_THEME["eq_amber"]),
        ("nav-selected", DARK_THEME["nav_selected"]),
        ("steel-border", DARK_THEME["steel_border"]),
    ]
    light_tokens = [
        ("window-bg", LIGHT_THEME["window_bg"]),
        ("content-bg", LIGHT_THEME["content_bg"]),
        ("sidebar-bg", LIGHT_THEME["sidebar_bg"]),
        ("panel-bg", LIGHT_THEME["panel_bg"]),
        ("panel-border", LIGHT_THEME["panel_border"]),
        ("header-bg", LIGHT_THEME["header_bg"]),
        ("dialog-bg", LIGHT_THEME["dialog_bg"]),
        ("input-bg", LIGHT_THEME["input_bg"]),
        ("table-bg", LIGHT_THEME["table_bg"]),
        ("text-primary", LIGHT_THEME["text_primary"]),
        ("text-muted", LIGHT_THEME["text_muted"]),
        ("accent", LIGHT_THEME["accent"]),
        ("accent-btn", LIGHT_THEME["accent_button_face"]),
        ("eq-amber", LIGHT_THEME["eq_amber"]),
        ("notice-bg", LIGHT_THEME["notice_bg"]),
        ("nav-selected", LIGHT_THEME["nav_selected"]),
    ]
    literal_tokens = [
        ("Warning", "#d98750", "studio_shell.slint:993"),
        ("Error", "#c94a4a", "album_dialogs.slint:46"),
        ("RMS L Mint", "#6ec8a0", "visualizer.slint:18"),
        ("RMS R Ice", "#6ea0c8", "visualizer.slint:19"),
        ("CheckBox Tan", "#e2cfa8", "ControlledCheckBox"),
        ("CheckBox Ink", "#1b2832", "Tick mark stroke"),
    ]

    sw_card = make_panel_card(
        "DS Swatches Card",
        24,
        84,
        936,
        388,
        t,
        title="Color Tokens — Theme Globals (theme.slint) vs Hardcoded C++/Slint Literals",
        radius=4.0,
    )
    sw_card.children.append(Text("DS Dark Lbl", 14, 34, "DARK THEME GLOBALS (ship default)", font_size=10.0, color=t["accent"], font_weight="Bold", width=360))
    for i, (tok_name, hex_val) in enumerate(dark_tokens):
        sx = 14 + (i % 8) * 114
        sy = 50 + (i // 8) * 56
        sw_card.children.extend(
            [
                Rect(f"Sw D {tok_name}", sx, sy, 104, 28, fill=hex_val, stroke=t["panel_border"], stroke_width=0.9, radius=3.5),
                Text(f"Sw DN {tok_name}", sx, sy + 30, tok_name, font_size=9.5, color=t["text_primary"], width=104),
                Text(f"Sw DH {tok_name}", sx, sy + 41, hex_val, font_size=8.8, color=t["text_muted"], font_family="Consolas", width=104),
            ]
        )

    sw_card.children.append(Line("DS Sw Div 1", 14, 165, 922, 165, stroke=t["steel_border"], stroke_width=0.75))
    sw_card.children.append(Text("DS Light Lbl", 14, 173, "LIGHT THEME GLOBALS (content-bg = #dceefa)", font_size=10.0, color=t["accent"], font_weight="Bold", width=400))
    for i, (tok_name, hex_val) in enumerate(light_tokens):
        sx = 14 + (i % 8) * 114
        sy = 189 + (i // 8) * 56
        sw_card.children.extend(
            [
                Rect(f"Sw L {tok_name}", sx, sy, 104, 28, fill=hex_val, stroke="#8da7b7", stroke_width=0.9, radius=3.5),
                Text(f"Sw LN {tok_name}", sx, sy + 30, tok_name, font_size=9.5, color=t["text_primary"], width=104),
                Text(f"Sw LH {tok_name}", sx, sy + 41, hex_val, font_size=8.8, color=t["text_muted"], font_family="Consolas", width=104),
            ]
        )

    sw_card.children.append(Line("DS Sw Div 2", 14, 304, 922, 304, stroke=t["steel_border"], stroke_width=0.75))
    sw_card.children.append(
        Text(
            "DS Lit Lbl",
            14,
            312,
            "HARDCODED C++/SLINT LITERALS (not Theme tokens — no OK Green global exists in theme.slint)",
            font_size=10.0,
            color=t["eq_amber"],
            font_weight="Bold",
            width=820,
        )
    )
    for i, (tok_name, hex_val, origin) in enumerate(literal_tokens):
        sx = 14 + i * 152
        sy = 330
        sw_card.children.extend(
            [
                Rect(f"Sw Lit {i}", sx, sy, 140, 24, fill=hex_val, stroke=t["panel_border"], stroke_width=0.9, radius=3.5),
                Text(f"Sw Lit N {i}", sx, sy + 27, f"{tok_name}  {hex_val}", font_size=9.2, color=t["text_primary"], font_family="Consolas", width=140),
                Text(f"Sw Lit O {i}", sx, sy + 39, origin, font_size=8.5, color=t["text_muted"], width=140),
            ]
        )
    children.append(sw_card)

    # --- Section B: Typography Reality (.slint sets NO font-family) ---
    typo_card = make_panel_card(
        "DS Typography Card",
        976,
        84,
        600,
        388,
        t,
        title="Typography Scale — Platform Default Sans (NO font-family in .slint)",
        radius=4.0,
    )
    typo_card.children.append(
        Rect("Typo Reality Banner", 14, 36, 572, 46, fill=t["notice_bg"], stroke=t["notice_border"], stroke_width=1.0, radius=4.0)
    )
    typo_card.children.append(
        Text(
            "Typo Reality Text",
            24,
            43,
            "Slint sets NO font-family globally — OS default sans-serif renders UI labels.\nOnly 3 rules set generic \"monospace\" (studio_shell.slint:789, 4316; album_dialogs.slint:569).\nSegoe UI & Consolas are Qt/Win32 stylesheet fonts only (not Slint declarations).",
            font_size=9.8,
            color=t["text_primary"],
            width=552,
            line_height=13.5,
        )
    )
    specimens = [
        ("PageHeading Title (18px SemiBold)", "Segoe UI", "SemiBold", 18.0, t["text_primary"], "Music player · 18px"),
        ("Header Bar Title (16px Bold)", "Segoe UI", "Bold", 16.0, t["text_title"], "7ZLAF Studio · 16px"),
        ("Card Title / NavItem (13px SemiBold)", "Segoe UI", "SemiBold", 13.0, t["text_primary"], "CD playback · Play queue · 13px"),
        ("Slint Body Default (12px Regular)", "Segoe UI", "Regular", 12.0, t["text_primary"], "Standard labels, table rows, buttons & inputs · 12px"),
        ("Helper / Badge / Notice (11px Regular)", "Segoe UI", "Regular", 11.0, t["text_muted"], "Shared output only; bypassed in bit-perfect mode · 11px"),
        ("Generic \"monospace\" ×3 (11px)", "Consolas", "Regular", 11.0, t["input_fg"], "0:10 / 0:27 · SHA-256 verified · Encoder telemetry"),
        ("Accent Timecode / Active (12px Bold)", "Consolas", "Bold", 12.0, t["eq_amber"], "Track 3 / 6  ·  03 - Prism Contiguity  ·  0:10 / 0:27"),
    ]
    ty = 96.0
    for idx, (role, ff, fw, fs, col, sample) in enumerate(specimens):
        typo_card.children.append(Text(f"Typo Role {idx}", 14, ty, role, font_size=9.5, color=t["text_muted"], width=300))
        typo_card.children.append(Text(f"Typo Sample {idx}", 14, ty + 13, sample, font_size=fs, color=col, font_family=ff, font_weight=fw, width=572))
        if idx < len(specimens) - 1:
            typo_card.children.append(Line(f"Typo Rule {idx}", 14, ty + 35, 586, ty + 35, stroke=t["steel_border"], stroke_width=0.5, opacity=0.5))
        ty += 41.0
    children.append(typo_card)

    # --- Section C: Orchid Line Icon Grid ---
    icon_names = list_icon_names()
    icon_card = make_panel_card(
        "DS Icons Card",
        24,
        486,
        936,
        214,
        t,
        title=f"Orchid Line Iconography ({len(icon_names)} vector glyphs via icons.py)",
        radius=4.0,
    )
    cols = 12
    cell_w = 75.5
    cell_h = 54.0
    for i, icon_name in enumerate(icon_names):
        c = i % cols
        r = i // cols
        ix = 15 + c * cell_w
        iy = 38 + r * cell_h
        if iy + cell_h > 208:
            break
        icon_card.children.append(
            Rect(f"Icon Cell {icon_name}", ix, iy, cell_w - 5, cell_h - 6, fill=t["table_bg"], stroke=t["steel_border"], stroke_width=0.75, radius=3.5)
        )
        icon_card.children.append(make_icon(icon_name, ix + (cell_w - 5 - 18.0) / 2.0, iy + 7, size=18.0, color=t["text_primary"]))
        short_lbl = icon_name.replace("_", " ").replace("-logo", "")
        icon_card.children.append(
            Text(f"Icon Lbl {icon_name}", ix + 2, iy + 31, short_lbl, font_size=8.0, color=t["text_muted"], align="center", width=cell_w - 9)
        )
    children.append(icon_card)

    # --- Section D: Real StudioShell Controls ---
    ctrl_card = make_panel_card(
        "DS Controls Card",
        976,
        486,
        600,
        214,
        t,
        title="RectButton (Grey Aero Gloss), ControlledCheckBox & SettingInfoIcon",
        radius=4.0,
    )
    ctrl_card.children.extend(
        [
            make_rect_button("DS Btn Normal", 14, 38, 108, 30, "Normal", t, icon_name="plus", state="normal"),
            make_rect_button("DS Btn Hover", 130, 38, 108, 30, "Hover", t, icon_name="plus", state="hover"),
            make_rect_button("DS Btn Pressed", 246, 38, 108, 30, "Pressed", t, icon_name="plus", state="pressed"),
            make_rect_button("DS Btn Disabled", 362, 38, 108, 30, "Disabled", t, icon_name="plus", state="disabled"),
            make_rect_button("DS Btn Flat", 478, 38, 108, 30, "Flat", t, state="normal"),
            make_checkbox("DS CB Unchecked", 14, 82, "Embed cover art", t, checked=False, width=250),
            make_checkbox("DS CB Checked", 14, 108, "C2 error pointers", t, checked=True, info_icon=True, width=260),
            make_checkbox(
                "DS CB Disabled",
                14,
                134,
                "Use V7 chunked container (.7ZLAF v7)",
                t,
                checked=False,
                enabled=False,
                subtitle="Requires Settings > Developer (quad-tap unlocked)",
                width=292,
            ),
            make_info_tooltip(
                "DS Info Popup",
                312,
                80,
                274,
                "SettingInfoIcon (opaque popup)",
                "Hover previews; click, tap, Enter or Space pins open until dismissed.",
                t,
                height=66.0,
                pinned=True,
            ),
            make_input_box("DS Input Rest", 14, 174, 278, 28, "D:\\Masters\\PrismContiguity.7zlaf", theme=t, monospace=True),
            make_input_box("DS Combo Rest", 308, 174, 278, 28, "V6 - Standard (8 Threads mode)", theme=t, dropdown=True, link_to="07c-desktop-dropdown-menus-1"),
        ]
    )
    children.append(ctrl_card)

    # --- Section E: Blur Reality (0 backdrop-filter — inner CPU box blur + OS DWM) ---
    blur_card = make_panel_card(
        "DS Blur Reality Card",
        24,
        714,
        772,
        240,
        t,
        title="Blur Architecture — 0 backdrop-filter in Slint (CPU Box Blur + Scrim + OS DWM)",
        radius=4.0,
    )
    blur_card.children.extend(
        [
            Rect("DS Blur Note BG", 14, 36, 744, 42, fill=t["notice_bg"], stroke=t["notice_border"], stroke_width=1.0, radius=4.0),
            Text(
                "DS Blur Note",
                24,
                42,
                "Slint has 0 CSS/XD backdrop-filter support. Chrome (Header, Tab Bar, Sidebar, Dock) and popups are solid opaque rects.\n"
                "Inner workspace only: 3-pass CPU box blur on album art (0–24 px, default 8 px) + content-bg scrim + optional OS DWM blur-behind.",
                font_size=10.2,
                color=t["text_primary"],
                width=724,
                line_height=14.0,
            ),
        ]
    )
    blur_specs = [
        ("0 px", None, "Sharp art"),
        ("8 px", Blur(amount=8.0, background=False), "Ship default"),
        ("16 px", Blur(amount=16.0, background=False), "Mid ambient"),
        ("24 px", Blur(amount=24.0, background=False), "Deep ambient"),
    ]
    for i, (lbl, bl, note) in enumerate(blur_specs):
        bx = 14 + i * 188
        blur_card.children.extend(
            [
                ImageRect(f"DS ObjBlur {i}", bx, 88, 174, 88, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0, blur=bl, stroke=t["refraction_border"], stroke_width=1.0),
                Text(f"DS ObjBlur Lbl {i}", bx, 180, f"CPU Box Blur: {lbl} ({note})", font_size=10.0, color=t["accent"], font_weight="SemiBold", align="center", width=174),
            ]
        )
    blur_card.children.append(
        make_rect_button(
            "DS Open Blur Matrix",
            14,
            202,
            744,
            26,
            "Open 2×2 Blur Comparison Matrix (0px / 8px / 24px / Off)",
            t,
            icon_name="fullscreen",
            link_to="01b-blur-comparison-matrix",
            font_size=11.0,
        )
    )
    children.append(blur_card)

    # --- Section F: ComboBox (Closed vs Opaque Open Popup) + Scrubber & Orbs ---
    combo_card = make_panel_card(
        "DS ComboBox Card",
        812,
        714,
        764,
        240,
        t,
        title="ComboBox (Closed vs Open Opaque Popup), TransportOrbs & Album Scrubber",
        radius=4.0,
    )
    combo_card.children.extend(
        [
            make_input_box("DS CB Closed", 14, 38, 226, 28, "MusicBrainz + Cover Art", theme=t, dropdown=True, link_to="07b-manual-online-search-menu"),
            make_rect_button("DS Link Search", 14, 74, 226, 26, "Manual Search Panel", t, icon_name="search", link_to="07b-manual-online-search-menu", font_size=10.5),
            make_rect_button("DS Link Menus 1", 14, 106, 226, 26, "Optical & Encoder Menus", t, icon_name="cd_ripper", link_to="07c-desktop-dropdown-menus-1", font_size=10.5),
            make_rect_button("DS Link Menus 2", 14, 138, 226, 26, "DAC, RG & System Menus", t, icon_name="settings", link_to="07d-desktop-dropdown-menus-2", font_size=10.5),
            make_open_dropdown_menu(
                "DS CB Open",
                254,
                38,
                222,
                ["MusicBrainz + Cover Art", "iTunes", "Discogs (personal token)"],
                selected_index=0,
                theme=t,
                row_height=24.0,
                font_size=11.0,
                link_to="07b-manual-online-search-menu",
            ),
            # Transport orb preview
            Text("DS Orbs Lbl", 494, 38, "Shell TransportOrb Cluster", font_size=10.0, color=t["text_muted"], width=250),
            make_transport_orb("DS Orb Prev", 522, 82, 32, "prev", t, shell=True),
            make_transport_orb("DS Orb Play", 574, 82, 46, "pause", t, accent=True, shell=True),
            make_transport_orb("DS Orb Stop", 626, 82, 30, "stop", t, shell=True, square=True),
            make_transport_orb("DS Orb Next", 674, 82, 32, "next", t, shell=True),
            make_transport_orb("DS Orb Loop", 722, 82, 30, "loop", t, engaged=True, shell=True, badge="1"),
            make_slider("DS Vol Demo", 494, 126, 250, 20, 0.78, t, fill_color=t["eq_amber"]),
            Text("DS Vol Note", 494, 148, "EQ / Volume accent = eq-amber (#d9a760)", font_size=9.5, color=t["text_muted"], width=250),
            make_album_scrubber(
                "DS Mini Scrubber",
                14,
                178,
                736,
                t,
                value_norm=DEMO_PROGRESS_NORM,
                is_album_container=True,
                album_mode=True,
                active_track=DEMO_ACTIVE_TRACK,
                total_tracks=DEMO_TOTAL_TRACKS,
                active_summary=f"{DEMO_TRACK_TITLE} · {DEMO_ALBUM_TITLE} (v6 Gapless Edition)",
                markers=LOSSLESS_HORIZONS_MARKERS,
            ),
        ]
    )
    children.append(combo_card)

    # --- Section G: Brand & Navigation Footer Card ---
    brand_card = make_panel_card(
        "DS Brand Assets Card",
        24,
        968,
        1552,
        118,
        t,
        title="Official Brand, Default Album Art & Creator Assets",
        radius=4.0,
    )
    brand_specs = [
        ("App Icon (Header / About)", APP_LOGO_PATH, "assets/7zlaf-studio-icon-512.png", "512×512 RGBA"),
        ("Default Album Art", DEFAULT_ALBUM_ART_PATH, "assets/default-album-art.png", "CoverArtWell idle fallback"),
        ("TenPandaBNM Logo", TENPANDABNM_LOGO_PATH, "exports/adobe-xd/assets/tenpandabnm-logo.png", "256×256 RGBA"),
        ("AceHercules1196 Logo", ACEHERCULES_LOGO_PATH, "exports/adobe-xd/assets/acehercules-logo.png", "256×256 RGBA"),
    ]
    slot_w = (1552.0 - 28.0 - 16.0 * 3.0) / 4.0
    for i, (btitle, bpath, bsrc, bmeta) in enumerate(brand_specs):
        bx = 14.0 + i * (slot_w + 16.0)
        brand_card.children.extend(
            [
                Rect(f"DS Brand Slot {i}", bx, 36, slot_w, 68, fill=t["table_bg"], stroke=t["steel_border"], stroke_width=0.9, radius=4.0),
                ImageRect(f"DS Brand Img {i}", bx + 10, 42, 56, 56, image_path=bpath, scale_behavior="contain"),
                Text(f"DS Brand T {i}", bx + 78, 46, btitle, font_size=11.5, color=t["text_title"], font_weight="SemiBold", width=slot_w - 88),
                Text(f"DS Brand S {i}", bx + 78, 65, bsrc, font_size=9.2, color=t["accent"], font_family="Consolas", width=slot_w - 88),
                Text(f"DS Brand M {i}", bx + 78, 82, bmeta, font_size=9.5, color=t["text_muted"], width=slot_w - 88),
            ]
        )
    children.append(brand_card)

    # Bottom navigation strip (quick links to key artboards)
    nav_card = make_panel_card("DS Quick Links", 24, 1100, 1552, 76, t, radius=4.0)
    nav_items = [
        ("Slint Desktop UI Kit", "00b-windows-ui-kit-sticker-sheet", "settings"),
        ("Music Player (Dark)", "01-music-player-dark", "music_player"),
        ("Music Player (Light)", "02-music-player-light", "music_player"),
        ("Min Window (860×620)", "01c-music-player-min-860x620", "mini_player"),
        ("Blur Matrix (2×2)", "01b-blur-comparison-matrix", "fullscreen"),
        ("Play Queue", "03-play-queue", "play_queue"),
        ("Platform Installers & CLI →", "29a-windows-msi-wizard-menus", "folder"),
    ]
    nw = (1552.0 - 28.0 - 10.0 * (len(nav_items) - 1)) / len(nav_items)
    for i, (lbl, target, ico) in enumerate(nav_items):
        nav_card.children.append(
            make_rect_button(f"DS Nav {i}", 14 + i * (nw + 10.0), 23, nw, 30, lbl, t, icon_name=ico, link_to=target, font_size=11.0)
        )
    children.append(nav_card)

    return Artboard(
        slug="00-design-system",
        name="Design System — Tokens, Typography & Slint Rendering Truth",
        width=w,
        height=h,
        fill=t["window_bg"],
        children=children,
        category="01 - Design System",
    )


# ---------------------------------------------------------------------------
# 2. Slint Desktop UI Kit — Actual StudioShell v0.0.6.2-b5 Components (1600 x 1320)
# ---------------------------------------------------------------------------

def _build_windows_ui_kit_sticker_sheet() -> Artboard:
    t = DARK_THEME
    w, h = 1600.0, 1320.0
    children: list[Any] = [
        Rect("WK Base BG", 0, 0, w, h, fill=t["window_bg"]),
        # Solid header banner (height = 70)
        Rect("WK Header BG", 0, 0, w, 70, fill=t["header_bg"], stroke=t["toolbar_border"], stroke_width=1.0),
        ImageRect("WK Header Logo", 20, 13, 44, 44, image_path=APP_LOGO_PATH, scale_behavior="contain"),
        Text(
            "WK Title",
            76,
            14,
            "Slint Desktop UI Kit — Actual StudioShell v0.0.6.2-b5 Components",
            font_size=20.0,
            color=t["text_title"],
            font_weight="Bold",
            width=960,
        ),
        Text(
            "WK Subtitle",
            76,
            42,
            "Exact app geometry only  ·  Zero non-app WinUI widgets  ·  Zero backdrop-filter blurs  ·  Grey Aero buttons & tan/cream CheckBoxes",
            font_size=11.5,
            color=t["text_muted"],
            width=1020,
        ),
        make_rect_button("WK Back DS", w - 456, 20, 138, 30, "Design System", t, link_to="00-design-system", font_size=11.0),
        make_rect_button("WK Open Player", w - 310, 20, 138, 30, "Music Player", t, icon_name="music_player", link_to="01-music-player-dark", font_size=11.0),
        make_rect_button("WK Open Min", w - 164, 20, 138, 30, "Min 860×620", t, icon_name="mini_player", link_to="01c-music-player-min-860x620", font_size=11.0),
    ]

    # --- Section 1: Exact 1200x46 Header Bar & 1200x44 Tab Bar + 188px SidebarNav ---
    s1 = make_panel_card("WK S1 Shell", 24, 86, 1552, 246, t, title="1. Shell Chrome at Exact App Geometry — 1200×46 Header · 1200×44 Tab Bar · 188px SidebarNav", radius=4.0)
    # 1200x46 left-aligned Header Bar specimen
    hdr_x, hdr_y = 16.0, 38.0
    s1.children.extend(
        [
            Text("WK Hdr Spec", hdr_x, hdr_y, "Header Bar — 1200×46 px (alignment: start; Settings sits immediately after tagline)", font_size=10.0, color=t["accent"], font_weight="Bold", width=700),
            Rect("WK Hdr BG", hdr_x, hdr_y + 18, 1200, 46, fill=t["header_bg"], stroke=t["toolbar_border"], stroke_width=1.0),
            ImageRect("WK Hdr Logo", hdr_x + 12, hdr_y + 31, 20, 20, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text("WK Hdr Title", hdr_x + 40, hdr_y + 33, "7ZLAF Studio", font_size=16.0, color=t["text_title"], font_weight="Bold", width=110),
            Text("WK Hdr Ver", hdr_x + 152, hdr_y + 35, "0.0.6.2-b5", font_size=12.0, color=t["text_muted"], width=68),
            Text("WK Hdr Tag", hdr_x + 222, hdr_y + 35.8, "Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF ripping", font_size=11.0, color=t["text_muted"], width=344),
            make_rect_button("WK Hdr Settings", hdr_x + 576, hdr_y + 26, 102, 30, "Settings", t, icon_name="settings", link_to="09-settings-playback"),
            # 1200x44 left-aligned Tab Bar specimen
            Text("WK Tab Spec", hdr_x, hdr_y + 78, "Tab Bar — 1200×44 px (alignment: start; Mini player & Full screen sit immediately after Metadata)", font_size=10.0, color=t["accent"], font_weight="Bold", width=760),
            Rect("WK Tab BG", hdr_x, hdr_y + 96, 1200, 44, fill=t["toolbar_bg"], stroke=t["toolbar_border"], stroke_width=1.0),
        ]
    )
    tx = hdr_x + 8.0
    for idx_t, (lbl, sel, tgt) in enumerate(
        [
            ("Player", True, "01-music-player-dark"),
            ("Queue", False, "03-play-queue"),
            ("CD ripper", False, "04-cd-ripper"),
            ("Single track", False, "05-single-track"),
            ("Batch converter", False, "06-batch-converter"),
            ("Metadata", False, "07-metadata-editor"),
        ]
    ):
        tw = max(68.0, len(lbl) * 7.2 + 22.0)
        s1.children.append(
            Group(
                f"WK Tab {idx_t}",
                tx,
                hdr_y + 104,
                [
                    Rect(f"WK Tab BG {idx_t}", 0, 0, tw, 28, fill=button_gloss_gradient(t, "active") if sel else None, stroke=t["refraction_border"] if sel else None, stroke_width=1.0 if sel else 0.0, radius=4.0),
                    Text(f"WK Tab L {idx_t}", 4, 7.8, lbl, font_size=12.0, color=t["text_primary"] if sel else t["text_muted"], font_weight="Bold" if sel else "Regular", align="center", width=tw - 8),
                ],
                link_to=tgt,
            )
        )
        tx += tw + 6.0
    s1.children.append(make_rect_button("WK Tab Mini", tx + 4, hdr_y + 103, 108, 30, "Mini player", t, icon_name="mini_player"))
    s1.children.append(make_rect_button("WK Tab Full", tx + 120, hdr_y + 103, 108, 30, "Full screen", t, icon_name="fullscreen"))
    s1.children.append(
        Text(
            "WK S1 Note",
            hdr_x,
            hdr_y + 156,
            "Header & Tab Bar remain solid Theme.header-bg / Theme.toolbar-bg — only real StudioShell chrome shown.",
            font_size=11.0,
            color=t["text_muted"],
            width=1180,
        )
    )

    # 188px SidebarNav specimen on right side of Section 1
    sbx, sby = 1238.0, 38.0
    s1.children.append(Rect("WK SB BG", sbx, sby, 188.0, 194.0, fill=t["sidebar_bg"], stroke=t["toolbar_border"], stroke_width=1.0, radius=4.0))
    for i, (lbl, ico, sel) in enumerate(
        [
            ("Music player", "music_player", True),
            ("Play queue", "play_queue", False),
            ("CD ripper", "cd_ripper", False),
            ("Single track", "single_track", False),
            ("Batch converter", "batch_converter", False),
        ]
    ):
        ry = sby + 8 + i * 36
        s1.children.append(Rect(f"WK SB Row {i}", sbx + 8, ry, 172, 32, fill=t["nav_selected"] if sel else None, stroke=t["nav_selected_border"] if sel else None, stroke_width=1.0 if sel else 0.0, radius=4.0))
        s1.children.append(make_icon(ico, sbx + 18, ry + 8, size=15.0, color=t["text_primary"]))
        s1.children.append(Text(f"WK SB Lbl {i}", sbx + 42, ry + 9, lbl, font_size=12.0, color=t["text_primary"], font_weight="SemiBold" if sel else "Regular", width=130))
    s1.children.append(Text("WK SB Cap", sbx + 200, sby + 10, "SidebarNav\nwidth: 188px\nsolid chrome\n6 nav rows +\nnotice card", font_size=10.5, color=t["text_muted"], width=104, line_height=15.0))
    children.append(s1)

    # --- Section 2: 30px Grey Aero RectButton States, 28px LineEdit/ComboBox, CheckBox, SettingInfoIcon ---
    s2 = make_panel_card("WK S2 Controls", 24, 348, 1552, 268, t, title="2. RectButton (30px Grey Aero Gloss), LineEdit & ComboBox (28px), Tan/Cream ControlledCheckBox & SettingInfoIcon", radius=4.0)
    s2.children.extend(
        [
            Text("WK Btn Lbl", 16, 38, "RECTBUTTON STATES (30px height · split-horizon grey Aero gloss)", font_size=9.5, color=t["accent"], font_weight="Bold", width=480),
            make_rect_button("WK Btn Norm", 16, 56, 118, 30, "Normal", t, icon_name="plus", state="normal"),
            make_rect_button("WK Btn Hov", 144, 56, 118, 30, "Hover", t, icon_name="plus", state="hover"),
            make_rect_button("WK Btn Prs", 272, 56, 118, 30, "Pressed", t, icon_name="plus", state="pressed"),
            make_rect_button("WK Btn Dis", 400, 56, 118, 30, "Disabled", t, icon_name="plus", state="disabled"),
            Text("WK CB Lbl", 16, 102, "CONTROLLEDCHECKBOX (#e2cfa8 tan/cream checked fill)", font_size=9.5, color=t["accent"], font_weight="Bold", width=480),
            make_checkbox("WK CB 1", 16, 122, "C2 error pointers", t, checked=True, width=220),
            make_checkbox("WK CB 2", 16, 148, "Embed cover art", t, checked=False, width=220),
            make_checkbox("WK CB 3", 16, 174, "CTDB whole-disc verify and repair", t, checked=True, info_icon=True, width=280),
            make_checkbox("WK CB 4", 16, 200, "Use V7 chunked container (.7ZLAF v7)", t, checked=False, enabled=False, subtitle="Disabled until Developer mode unlocked", width=290),
            make_info_tooltip(
                "WK Tip Card",
                312,
                118,
                258,
                "SettingInfoIcon + Popup",
                "Opaque Theme.dialog-bg card. Hover previews; click/Enter/Space pins open.",
                t,
                height=78.0,
                pinned=True,
            ),
            # 28px LineEdit & ComboBox (closed + opaque open popup)
            Text("WK In Lbl", 602, 38, "LINEEDIT & COMBOBOX (28px height)", font_size=9.5, color=t["accent"], font_weight="Bold", width=340),
            make_input_box("WK LE Rest", 602, 56, 330, 28, "D:\\Masters\\LosslessHorizons.7zlaf", theme=t, monospace=True),
            make_input_box("WK LE Place", 602, 94, 330, 28, "Keep source tag", placeholder=True, theme=t),
            make_input_box("WK LE Dis", 602, 132, 330, 28, "Disabled input field", theme=t, enabled=False),
            make_input_box("WK CB Closed", 602, 176, 330, 28, "Secure (re-read & verify sectors)", theme=t, dropdown=True, link_to="07c-desktop-dropdown-menus-1"),
            make_rect_button("WK CB Link", 602, 214, 330, 28, "Inspect All 15 Desktop ComboBoxes", t, link_to="07d-desktop-dropdown-menus-2", font_size=11.0),
            Text("WK Open Lbl", 956, 38, "COMBOBOX OPEN POPUP (opaque · no keyboard shortcuts)", font_size=9.5, color=t["accent"], font_weight="Bold", width=400),
            make_open_dropdown_menu(
                "WK Open Menu",
                956,
                56,
                310,
                [
                    "Secure (re-read & verify sectors)",
                    "Fast / Burst (single pass, unverified)",
                ],
                selected_index=0,
                theme=t,
                row_height=26.0,
                font_size=11.0,
                link_to="07c-desktop-dropdown-menus-1",
            ),
            make_open_dropdown_menu(
                "WK Open Menu 2",
                956,
                148,
                310,
                [
                    "MusicBrainz + Cover Art",
                    "iTunes",
                    "Discogs (personal token)",
                ],
                selected_index=0,
                theme=t,
                row_height=24.0,
                font_size=11.0,
                link_to="07b-manual-online-search-menu",
            ),
            # Transport cluster mini preview
            Text("WK Orb Lbl", 1292, 38, "TRANSPORT ORBS (shell)", font_size=9.5, color=t["accent"], font_weight="Bold", width=240),
            make_transport_orb("WK Orb Prev", 1326, 86, 34, "prev", t, shell=True),
            make_transport_orb("WK Orb Play", 1380, 86, 48, "pause", t, accent=True, shell=True),
            make_transport_orb("WK Orb Stop", 1434, 86, 32, "stop", t, shell=True, square=True),
            make_transport_orb("WK Orb Next", 1484, 86, 34, "next", t, shell=True),
            make_slider("WK Vol Sl", 1292, 134, 244, 20, 0.78, t, fill_color=t["eq_amber"]),
            Text("WK Vol Cap", 1292, 158, "DragSlider (Volume / EQ amber)", font_size=10.0, color=t["text_muted"], width=244),
            make_rect_button("WK Link Search", 1292, 198, 244, 30, "Manual Online Search Panel", t, icon_name="search", link_to="07b-manual-online-search-menu", font_size=11.0),
        ]
    )
    children.append(s2)

    # --- Section 3: AlbumScrubber (Track | Album) + Equalizer (Flat only) ---
    s3 = make_panel_card("WK S3 Playback", 24, 632, 1552, 242, t, title="3. AlbumScrubber (Track | Album · Lossless Horizons 3/6) & Equalizer ('Flat' Button Only)", radius=4.0)
    s3.children.extend(
        [
            make_album_scrubber(
                "WK Scrubber",
                16,
                42,
                1100,
                t,
                value_norm=DEMO_PROGRESS_NORM,
                is_album_container=True,
                album_mode=True,
                active_track=DEMO_ACTIVE_TRACK,
                total_tracks=DEMO_TOTAL_TRACKS,
                active_summary=f"Prism Contiguity · {DEMO_ALBUM_TITLE} (v6 Gapless Edition)",
                markers=LOSSLESS_HORIZONS_MARKERS,
            ),
            make_spectrum_visualizer(
                "WK Viz",
                16,
                104,
                1100,
                122,
                t,
                audible_label="Audible: 0:10 / 0:27  ·  15-band SpectrumVisualiser + stereo RMS (Mint #6ec8a0 / Ice #6ea0c8)",
            ),
            _eq_panel("WK EQ Panel", 1134, 38, 402, 188, t, slider_h=88.0, helper_h=30.0),
        ]
    )
    children.append(s3)

    # --- Section 4: QueueGridRow (NO Codec), PanelCard, TelemetryCard & Real Notice Banners ---
    s4 = make_panel_card("WK S4 Data", 24, 890, 1552, 404, t, title="4. QueueGridRow (NO Codec Column), PanelCard, TelemetryCard & Real StudioShell / WASAPI Notice Banners", radius=4.0)
    s4.children.extend(
        [
            # Left column: QueueGridRow specimens + TelemetryCard
            Text("WK Q Lbl", 16, 38, "QUEUEGRIDROW (columns: # · Source · Track / File · Artist · Length — NO Codec column)", font_size=9.5, color=t["accent"], font_weight="Bold", width=760),
            Rect("WK Q Frame", 16, 56, 980, 140, fill=t["table_bg"], stroke=t["steel_border"], stroke_width=1.0, radius=4.0),
            _queue_header_bar("WK Q Hdr", 16, 56, 980, t, h=30.0),
            make_queue_track_row("WK Q R1", 16, 86, 980, "1", "Single", "Cobalt_Prelude_Single.7zlaf", "TenPanda Ensemble", "0:04", t, row_height=36.0),
            make_queue_track_row("WK Q R2", 16, 122, 980, "3", "Album #03", DEMO_TRACK_TITLE, DEMO_ARTIST, "0:05", t, is_album_track=True, connect_prev=True, connect_next=True, playing=True, selected=True, row_height=36.0),
            make_queue_track_row("WK Q R3", 16, 158, 980, "8", "Album #01", "[File Missing] 01 - Midnight Tape Calibration", "Archive Quartet", "3:34", t, is_album_track=True, unresolved=True, unresolved_badge="File Missing", show_relink=True, row_height=36.0),
            _telemetry_card(
                "WK Telemetry",
                16,
                212,
                980,
                176,
                "Idle",
                "Encoder phases, ratios, speed and SHA-256 verification appear here during conversion.",
                t,
                progress_norm=0.0,
            ),
            # Right column: Solid PanelCard + Real Semantic Notice Banners
            make_panel_card("WK PanelCard Demo", 1012, 38, 524, 126, t, title="PanelCard (solid Theme.panel-bg)", radius=4.0),
            Text(
                "WK PanelCard Body",
                1024,
                72,
                "Solid #263f4f fill (Dark) / #f7fcff (Light), 1 px #668b9e border, 4 px radius.\nNo backdrop-filter blur. Top 1 px glass-highlight sheen line.",
                font_size=11.0,
                color=t["text_muted"],
                width=500,
                line_height=16.0,
            ),
            make_rect_button("WK PC Btn1", 1024, 118, 136, 30, "Open queue", t, link_to="03-play-queue", font_size=11.0),
            make_rect_button("WK PC Btn2", 1170, 118, 168, 30, "Settings > Playback", t, link_to="09-settings-playback", font_size=11.0),
            Text("WK Notice Lbl", 1012, 180, "REAL SEMANTIC NOTICES (CTDB · WASAPI Exclusive · Warning · Error)", font_size=9.5, color=t["accent"], font_weight="Bold", width=524),
            _make_infobar_banner("WK IB Info", 1012, 200, 524, 42, "Notice", "CTDB whole-disc verify and repair ready (optional).", t["notice_bg"], t["notice_border"], t["accent"]),
            _make_infobar_banner("WK IB WASAPI", 1012, 250, 524, 42, "Exclusive", "WASAPI Exclusive bit-perfect: No shared fallback.", t["notice_bg"], t["accent"], t["text_title"]),
            _make_infobar_banner("WK IB Warn", 1012, 300, 524, 42, "Warning", "Hardcoded #d98750: File Missing — click Relink...", t["warn_bg"], t["warn_border"], t["warn_fg"]),
            _make_infobar_banner("WK IB Err", 1012, 350, 524, 42, "Error", "Hardcoded #c94a4a: Optical drive disconnected.", t["error_bg"], t["error_border"], t["error_fg"]),
        ]
    )
    children.append(s4)

    return Artboard(
        slug="00b-windows-ui-kit-sticker-sheet",
        name="Slint Desktop UI Kit — Actual StudioShell v0.0.6.2-b5 Components",
        width=w,
        height=h,
        fill=t["window_bg"],
        children=children,
        category="01 - Design System",
    )


# ---------------------------------------------------------------------------
# 3 & 4. Music Player (Dark & Light Themes — 1200 x 800, exact studio_shell.slint:2255-2538)
# ---------------------------------------------------------------------------

def _build_music_player(slug: str, name: str, t: dict[str, str]) -> Artboard:
    is_dark = t["is_dark"] == "true"
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug=slug,
        name=name,
        active_page="player",
        theme=t,
        width=1200.0,
        height=800.0,
        show_watermark=True,
        show_art_backdrop=True,
        backdrop_blur=8.0,
        transport_kwargs={
            "is_album_container": True,
            "album_mode": True,
            "active_track": DEMO_ACTIVE_TRACK,
            "total_tracks": DEMO_TOTAL_TRACKS,
            "playing": True,
            "track_status": f"{DEMO_TRACK_TITLE} — {DEMO_ARTIST}  ·  {DEMO_ALBUM_TITLE}",
            "time_label": DEMO_TIME_LABEL,
            "value_norm": DEMO_PROGRESS_NORM,
            "volume_norm": 0.78,
        },
    )
    # Replace scrubber inside Transport Dock with unified Lossless Horizons markers
    for child in artboard.children:
        if isinstance(child, Group) and child.name == "Transport Dock":
            for i, sub in enumerate(child.children):
                if isinstance(sub, Group) and sub.name == "Transport Dock Scrubber":
                    child.children[i] = make_album_scrubber(
                        "Transport Dock Scrubber",
                        14,
                        7,
                        1200.0 - 28.0,
                        t,
                        value_norm=DEMO_PROGRESS_NORM,
                        is_album_container=True,
                        album_mode=True,
                        active_track=DEMO_ACTIVE_TRACK,
                        total_tracks=DEMO_TOTAL_TRACKS,
                        active_summary=f"Prism Contiguity · {DEMO_ALBUM_TITLE} (v6 Gapless Edition)",
                        markers=LOSSLESS_HORIZONS_MARKERS,
                    )

    pad = 12.0
    gap = 12.0
    right_w = 300.0
    left_w = cw - pad * 2.0 - gap - right_w  # 1012 - 24 - 12 - 300 = 676px
    lx = cx + pad
    rx = lx + left_w + gap
    top_y = cy + pad  # 102px, available height = ch - 24 = 546px

    # --- Main Column (~676px) ---
    left_children: list[Any] = [
        _page_heading("MP Heading", 0, 0, left_w, "Music player", "A place for your music collection", t),
    ]

    # Track card (exact CoverArtWell 120x120 + Add audio files / Add folder / Artwork & tags)
    np_card = make_panel_card("MP Track Card", 0, 50, left_w, 144, t)
    np_card.children.extend(
        [
            ImageRect(
                "MP Cover Art Well",
                12,
                12,
                120,
                120,
                image_path=DEMO_COVER_ART_PATH,
                scale_behavior="cover",
                radius=4.0,
                stroke=t["panel_border"],
                stroke_width=1.0,
            ),
            Text("MP Track Title", 144, 12, DEMO_TRACK_TITLE, font_size=14.0, color=t["accent"], font_weight="SemiBold", width=left_w - 156),
            Text("MP Track Detail", 144, 32, f"{DEMO_ARTIST}  ·  {DEMO_ALBUM_TITLE} (Track 3 / 6)", font_size=12.0, color=t["text_muted"], width=left_w - 156),
            Text("MP Track Codec", 144, 50, "7ZLAF v6 · 16-bit / 44.1 kHz · Stereo · Gapless Album Container", font_size=11.0, color=t["text_primary"], width=left_w - 156),
            make_rect_button("MP Add Files", 144, 72, left_w - 156, 28, "Add audio files", t, icon_name="plus", font_size=11.5),
            make_rect_button("MP Add Folder", 144, 105, (left_w - 162) / 2.0, 28, "Add folder", t, icon_name="folder", font_size=11.5),
            make_rect_button("MP Artwork Tags", 144 + (left_w - 162) / 2.0 + 6.0, 105, (left_w - 162) / 2.0, 28, "Artwork & tags", t, icon_name="metadata", link_to="07-metadata-editor", font_size=11.5),
        ]
    )
    left_children.append(np_card)

    # CD playback card
    cd_card = make_panel_card("MP CD Playback Card", 0, 202, left_w, 162, t, title="CD playback")
    cd_btn_w = (left_w - 24 - 18) / 4.0
    cd_card.children.extend(
        [
            ImageRect("MP CD Disc Icon", 12, 34, 28, 28, image_path=DEMO_COVER_ART_PATH, scale_behavior="cover", radius=4.0, stroke=t["steel_border"], stroke_width=0.8),
            Text("MP CD Status", 48, 33, "Found 1 optical drive; monitoring H:.", font_size=12.0, color=t["text_primary"], width=left_w - 62),
            _text_link("MP CD Settings Link", 48, 50, 240, "Settings > Playback > CD playback", t, link_to="09-settings-playback", font_size=11.0),
            make_input_box("MP CD Drive Combo", 12, 82, left_w - 24, 28, "H:", theme=t, dropdown=True, link_to="07c-desktop-dropdown-menus-1"),
            make_rect_button("MP CD Refresh", 12, 120, cd_btn_w, 30, "Refresh", t, font_size=11.5),
            make_rect_button("MP CD Load", 12 + (cd_btn_w + 6), 120, cd_btn_w, 30, "Load CD", t, font_size=11.5),
            make_rect_button("MP CD Play", 12 + (cd_btn_w + 6) * 2, 120, cd_btn_w, 30, "Play CD", t, font_size=11.5),
            make_rect_button("MP CD Eject", 12 + (cd_btn_w + 6) * 3, 120, cd_btn_w, 30, "Eject", t, font_size=11.5),
        ]
    )
    left_children.append(cd_card)

    # Visualizer card (exact title "Visualizer")
    viz_card = make_panel_card("MP Visualizer Card", 0, 372, left_w, 174, t, title="Visualizer")
    viz_card.children.extend(
        [
            _text_link(
                "MP Viz Blur Link",
                left_w - 134,
                11,
                122,
                "Backdrop blur: 8 px",
                t,
                link_to="01b-blur-comparison-matrix",
                font_size=10.0,
                align="right",
            ),
            make_spectrum_visualizer(
                "MP Spectrum",
                12,
                34,
                left_w - 24,
                128,
                t,
                audible_label=f"Audible: {DEMO_TIME_LABEL}  ·  16-bit / 44.1 kHz  ·  WASAPI Shared",
            ),
        ]
    )
    left_children.append(viz_card)

    # --- Right Rail (~300px) ---
    right_children: list[Any] = []

    # Now playing + Play queue card
    npq = make_panel_card("MP Now Playing Queue", 0, 0, right_w, 200, t, title="Now playing")
    npq.children.extend(
        [
            Text("MP NPQ Title", 12, 32, DEMO_TRACK_TITLE, font_size=12.5, color=t["text_primary"], font_weight="SemiBold", width=right_w - 24),
            Text("MP NPQ Detail", 12, 50, f"{DEMO_ARTIST} · {DEMO_ALBUM_TITLE}", font_size=11.5, color=t["text_muted"], width=right_w - 24),
            Text("MP NPQ Sub", 12, 72, "Play queue", font_size=12.0, color=t["text_primary"], font_weight="SemiBold", width=right_w - 24),
            Text("MP NPQ Row 1", 12, 94, "▶ 03  [Album #03]  03 - Prism Contiguity", font_size=11.5, color=t["accent"], font_weight="SemiBold", width=right_w - 24),
            Text("MP NPQ Row 2", 12, 114, "04  [Album #04]  04 - Nocturne for Gapless Streams", font_size=11.5, color=t["text_muted"], width=right_w - 24),
            Text("MP NPQ Count", 12, 138, "8 queued tracks", font_size=11.5, color=t["text_muted"], width=right_w - 24),
            make_rect_button("MP Clear Queue", 12, 160, (right_w - 32) / 2.0, 28, "Clear queue", t, font_size=11.0),
            make_rect_button("MP Open Queue", 12 + (right_w - 32) / 2.0 + 8.0, 160, (right_w - 32) / 2.0, 28, "Open queue", t, link_to="03-play-queue", font_size=11.0),
        ]
    )
    right_children.append(npq)

    # Output card (with subtle theme preview link so 01 <-> 02 stay connected without fake toolbar buttons)
    out_card = make_panel_card("MP Output Card", 0, 208, right_w, 78, t, title="Output")
    out_card.children.extend(
        [
            _text_link(
                "MP Theme Link",
                right_w - 116,
                11,
                104,
                "Light theme" if is_dark else "Dark theme",
                t,
                link_to="02-music-player-light" if is_dark else "01-music-player-dark",
                font_size=10.0,
                align="right",
            ),
            Text("MP Output Text", 12, 32, WASAPI_SHARED_NOTE, font_size=11.0, color=t["text_muted"], width=right_w - 24, line_height=14.0),
        ]
    )
    right_children.append(out_card)

    # Equalizer card (exact title "Equalizer", "Flat" button only)
    right_children.append(_eq_panel("MP EQ Card", 0, 294, right_w, 174, t, slider_h=78.0, helper_h=30.0))

    # Activity card (with subtle link to 01c-music-player-min-860x620)
    act_card = make_panel_card("MP Activity Card", 0, 476, right_w, 70, t, title="Activity")
    act_card.children.extend(
        [
            _text_link(
                "MP Min Link",
                right_w - 104,
                11,
                92,
                "Min 860×620",
                t,
                link_to="01c-music-player-min-860x620",
                font_size=10.0,
                align="right",
            ),
            Text("MP Activity Text", 12, 32, "Playing 03 - Prism Contiguity (Track 3 / 6).", font_size=11.0, color=t["text_muted"], width=right_w - 24, line_height=14.0),
        ]
    )
    right_children.append(act_card)

    artboard.children.append(Group("MP Left Column", lx, top_y, left_children))
    artboard.children.append(Group("MP Right Rail", rx, top_y, right_children))
    return artboard


# ---------------------------------------------------------------------------
# 5. NEW: Music Player Minimum Window Size (860 x 620, idle "No track loaded")
# ---------------------------------------------------------------------------

def _build_music_player_min() -> Artboard:
    """Exact minimum window size (studio_shell.slint:1381-1384: 860x620) idle state."""
    t = DARK_THEME
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug="01c-music-player-min-860x620",
        name="Desktop — Music Player (Min 860×620 · Idle)",
        active_page="player",
        theme=t,
        width=860.0,
        height=620.0,
        show_watermark=True,
        show_art_backdrop=False,
        transport_kwargs={
            "is_album_container": False,
            "album_mode": False,
            "playing": False,
            "track_status": "No track loaded",
            "time_label": "0:00 / 0:00",
            "value_norm": 0.0,
            "volume_norm": 0.78,
        },
    )

    pad = 12.0
    gap = 12.0
    right_w = 268.0  # studio_shell.slint min right rail width
    left_w = cw - pad * 2.0 - gap - right_w  # 672 - 24 - 12 - 268 = 368px
    lx = cx + pad
    rx = lx + left_w + gap
    top_y = cy + pad
    avail_h = ch - pad * 2.0  # 366px

    # --- Left column (368px, stacked <1000px buttons, zero overflow) ---
    left_children: list[Any] = [
        _page_heading("Min Heading", 0, 0, left_w, "Music player", "A place for your music collection", t),
    ]
    np_card = make_panel_card("Min Track Card", 0, 48, left_w, 162, t)
    np_card.children.extend(
        [
            ImageRect(
                "Min App Logo Well",
                12,
                14,
                104,
                104,
                image_path=APP_LOGO_PATH,
                scale_behavior="contain",
                radius=4.0,
                stroke=t["panel_border"],
                stroke_width=1.0,
            ),
            Text("Min Track Title", 128, 12, "No track loaded", font_size=13.0, color=t["accent"], font_weight="SemiBold", width=left_w - 140),
            Text("Min Track Sub", 128, 30, "Select a queued track to play.", font_size=11.0, color=t["text_muted"], width=left_w - 140),
            # < 1000px responsive stack: 3 vertical buttons (studio_shell.slint:2298-2305)
            make_rect_button("Min Add Files", 128, 56, left_w - 140, 28, "Add audio files", t, icon_name="plus", font_size=11.0),
            make_rect_button("Min Add Folder", 128, 90, left_w - 140, 28, "Add folder", t, icon_name="folder", font_size=11.0),
            make_rect_button("Min Artwork Tags", 128, 124, left_w - 140, 28, "Artwork & tags", t, icon_name="metadata", link_to="07-metadata-editor", font_size=11.0),
        ]
    )
    left_children.append(np_card)

    cd_card = make_panel_card("Min CD Card", 0, 218, left_w, 148, t, title="CD playback")
    btn_w = (left_w - 24 - 12) / 4.0
    cd_card.children.extend(
        [
            ImageRect("Min CD Icon", 12, 34, 24, 24, image_path=APP_LOGO_PATH, scale_behavior="contain"),
            Text("Min CD Status", 44, 32, "Found 1 optical drive; monitoring H:.", font_size=11.0, color=t["text_primary"], width=left_w - 56),
            _text_link("Min CD Link", 44, 48, 230, "Settings > Playback > CD playback", t, link_to="09-settings-playback", font_size=10.5),
            make_input_box("Min CD Combo", 12, 74, left_w - 24, 28, "H:", theme=t, dropdown=True, link_to="07c-desktop-dropdown-menus-1"),
            make_rect_button("Min CD Ref", 12, 110, btn_w, 28, "Refresh", t, font_size=10.5),
            make_rect_button("Min CD Load", 12 + (btn_w + 4), 110, btn_w, 28, "Load CD", t, font_size=10.5),
            make_rect_button("Min CD Play", 12 + (btn_w + 4) * 2, 110, btn_w, 28, "Play CD", t, font_size=10.5),
            make_rect_button("Min CD Eject", 12 + (btn_w + 4) * 3, 110, btn_w, 28, "Eject", t, font_size=10.5),
        ]
    )
    left_children.append(cd_card)
    left_children.append(_scroll_indicator("Min Left Scroll", left_w + 3, 0, avail_h, 0.72, t))

    # --- Right rail (268px, fits cleanly inside 366px height) ---
    right_children: list[Any] = []
    npq = make_panel_card("Min NPQ Card", 0, 0, right_w, 160, t, title="Now playing")
    npq.children.extend(
        [
            Text("Min NPQ Title", 12, 30, "No track loaded", font_size=12.0, color=t["text_primary"], font_weight="SemiBold", width=right_w - 24),
            Text("Min NPQ Sub", 12, 47, "Select a queued track to play.", font_size=10.5, color=t["text_muted"], width=right_w - 24),
            Text("Min NPQ QLbl", 12, 66, "Play queue", font_size=11.0, color=t["text_primary"], font_weight="SemiBold", width=right_w - 24),
            Text("Min NPQ Empty", 12, 84, "Queue empty — Add audio files or a folder.", font_size=10.5, color=t["text_muted"], width=right_w - 24),
            Text("Min NPQ Count", 12, 102, "0 queued tracks", font_size=10.5, color=t["text_muted"], width=right_w - 24),
            make_rect_button("Min Clear Q", 12, 122, (right_w - 30) / 2.0, 28, "Clear queue", t, state="disabled", font_size=10.5),
            make_rect_button("Min Open Q", 12 + (right_w - 30) / 2.0 + 6.0, 122, (right_w - 30) / 2.0, 28, "Open queue", t, link_to="03-play-queue", font_size=10.5),
        ]
    )
    right_children.append(npq)

    out_card = make_panel_card("Min Output Card", 0, 168, right_w, 64, t, title="Output")
    out_card.children.extend(
        [
            _text_link("Min Back 1200", right_w - 92, 11, 80, "1200×800", t, link_to="01-music-player-dark", font_size=9.5, align="right"),
            Text("Min Out Txt", 12, 30, "Shared: Realtek USB Audio (WASAPI)", font_size=10.5, color=t["text_muted"], width=right_w - 24),
        ]
    )
    right_children.append(out_card)

    right_children.append(
        _eq_panel(
            "Min EQ Card",
            0,
            240,
            right_w,
            126,
            t,
            slider_h=48.0,
            helper_text="Shared output only; bypassed in bit-perfect modes.",
            helper_h=22.0,
            norms=(0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, 0.5),
        )
    )
    right_children.append(_scroll_indicator("Min Right Scroll", right_w + 3, 0, avail_h, 0.80, t))

    artboard.children.append(Group("Min Left Column", lx, top_y, left_children))
    artboard.children.append(Group("Min Right Rail", rx, top_y, right_children))
    return artboard


# ---------------------------------------------------------------------------
# 6. Play Queue (1200 x 800 — exact b1-album-queue.png & studio_shell.slint:2540-2698)
# ---------------------------------------------------------------------------

def _build_play_queue() -> Artboard:
    t = DARK_THEME
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug="03-play-queue",
        name="Desktop — Play Queue (Gapless Album & Relink)",
        active_page="queue",
        theme=t,
        width=1200.0,
        height=800.0,
        show_art_backdrop=True,
        backdrop_blur=8.0,
        transport_kwargs={
            "is_album_container": True,
            "album_mode": True,
            "active_track": DEMO_ACTIVE_TRACK,
            "total_tracks": DEMO_TOTAL_TRACKS,
            "playing": True,
            "track_status": "Prism Contiguity",
            "time_label": DEMO_TIME_LABEL,
            "value_norm": DEMO_PROGRESS_NORM,
            "volume_norm": 0.78,
        },
    )
    # Match b1-album-queue.png Lossless Horizons markers in dock
    for child in artboard.children:
        if isinstance(child, Group) and child.name == "Transport Dock":
            for i, sub in enumerate(child.children):
                if isinstance(sub, Group) and sub.name == "Transport Dock Scrubber":
                    child.children[i] = make_album_scrubber(
                        "Transport Dock Scrubber",
                        14,
                        7,
                        1200.0 - 28.0,
                        t,
                        value_norm=DEMO_PROGRESS_NORM,
                        is_album_container=True,
                        album_mode=True,
                        active_track=DEMO_ACTIVE_TRACK,
                        total_tracks=DEMO_TOTAL_TRACKS,
                        active_summary=f"Prism Contiguity · {DEMO_ALBUM_TITLE} (v6 Gapless Edition)",
                        markers=LOSSLESS_HORIZONS_MARKERS,
                    )

    pad = 12.0
    tw = cw - pad * 2.0
    tx = cx + pad
    ty = cy + pad

    body_children: list[Any] = [
        _page_heading(
            "PQ Heading",
            0,
            0,
            tw,
            "Play queue",
            "Double-click a track to play. Drag grip or Move up/down to reorder. Gapless connector links contiguous 7ZLAF v6 album tracks.",
            t,
        ),
    ]

    # Queue table frame (NO top Add-files toolbar, NO Codec column, NO missing-file top banner)
    table_y = 48.0
    table_h = ch - pad * 2.0 - table_y - 42.0
    table_group = Group(
        "PQ Table Frame",
        0,
        table_y,
        [
            Rect("PQ Table BG", 0, 0, tw, table_h, fill=t["table_bg"], stroke=t["steel_border"], stroke_width=1.0, radius=4.0),
            _queue_header_bar("PQ Table Header", 0, 0, tw, t, h=30.0),
        ],
    )

    row_h = 38.0
    ry = 30.0
    # 1 Single row
    table_group.children.append(
        make_queue_track_row(
            "PQ Row 1",
            0,
            ry,
            tw,
            "1",
            "Single",
            "Cobalt_Prelude_Single.7zlaf",
            "TenPanda Ensemble",
            "0:04",
            t,
            row_height=row_h,
        )
    )
    ry += row_h

    # 6-track Lossless Horizons gapless Album #01..#06 block (Track 3 active & selected)
    for idx_a, (tnum, title, artist, dur) in enumerate(LOSSLESS_HORIZONS_TRACKS):
        track_i = idx_a + 1
        is_act = track_i == DEMO_ACTIVE_TRACK
        table_group.children.append(
            make_queue_track_row(
                f"PQ Row {idx_a + 2}",
                0,
                ry,
                tw,
                str(idx_a + 2),
                f"Album #{tnum}",
                title,
                artist,
                dur,
                t,
                is_album_track=True,
                connect_prev=idx_a > 0,
                connect_next=idx_a < len(LOSSLESS_HORIZONS_TRACKS) - 1,
                playing=is_act,
                selected=is_act,
                row_height=row_h,
                alt_bg=(idx_a % 2 == 1),
            )
        )
        ry += row_h

    # 1 missing row with inline [File Missing] + [Relink...]
    table_group.children.append(
        make_queue_track_row(
            "PQ Row 8 Missing",
            0,
            ry,
            tw,
            "8",
            "Album #01",
            "[File Missing] 01 - Midnight Tape Calibration (Moved Container)",
            "Archive Quartet",
            "3:34",
            t,
            is_album_track=True,
            unresolved=True,
            unresolved_badge="File Missing",
            show_relink=True,
            row_height=row_h,
        )
    )
    body_children.append(table_group)

    # Exact 8 bottom buttons verbatim (studio_shell.slint:2645-2695)
    by = table_y + table_h + 10.0
    left_btns: list[tuple[str, float, str | None]] = [
        ("Move up", 78.0, None),
        ("Move down", 92.0, None),
        ("Remove", 74.0, None),
        ("Clear queue", 92.0, None),
        ("Relink...", 76.0, None),
    ]
    bx = 0.0
    for lbl, bw, tgt in left_btns:
        body_children.append(make_rect_button(f"PQ Btn {lbl}", bx, by, bw, 32, lbl, t, link_to=tgt, font_size=11.5))
        bx += bw + 6.0

    right_btns: list[tuple[str, float, str | None]] = [
        ("Load playlist...", 108.0, None),
        ("Save playlist...", 108.0, None),
        ("Album Pack / Unpack...", 152.0, "18-album-tools-pack"),
    ]
    rbx = tw - sum(bw for _, bw, _ in right_btns) - 6.0 * (len(right_btns) - 1)
    for lbl, bw, tgt in right_btns:
        body_children.append(make_rect_button(f"PQ Btn {lbl}", rbx, by, bw, 32, lbl, t, link_to=tgt, font_size=11.5))
        rbx += bw + 6.0

    artboard.children.append(Group("PQ Content", tx, ty, body_children))
    return artboard


# ---------------------------------------------------------------------------
# 7. CD Ripper (1200 x 800 — exact slint-win11-cd-ripper.png & studio_shell.slint:2700-3030)
# ---------------------------------------------------------------------------

def _build_cd_ripper() -> Artboard:
    t = DARK_THEME
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug="04-cd-ripper",
        name="Desktop — CD Ripper",
        active_page="cd_ripper",
        theme=t,
        width=1200.0,
        height=800.0,
        show_art_backdrop=False,
        transport_kwargs={
            "is_album_container": False,
            "album_mode": False,
            "playing": False,
            "track_status": "No track loaded",
            "time_label": "0:00 / 0:00",
            "value_norm": 0.0,
            "volume_norm": 0.78,
        },
    )

    pad = 10.0
    w = cw - pad * 2.0  # 992px
    lbl_w = 176.0
    in_x = lbl_w + 8.0
    in_w = w - in_x

    children: list[Any] = [
        _page_heading(
            "CD Heading",
            0,
            0,
            w,
            "CD ripper",
            "Rip selected tracks to WAV and/or .7ZLAF. Direct CD playback stays on the Music player. Existing files are never overwritten.",
            t,
        ),
    ]

    # Exact form rows (compact vertical rhythm so everything fits cleanly in 550px)
    ry = 44.0
    step = 29.0
    rows: list[tuple[str, str, bool, bool]] = [
        ("Optical drive", "H:  MATSHITA DVD-RAM UJ8E2 (ready)", True, True),
        ("CD read mode", "Secure (re-read & verify sectors)", True, True),
        ("Output format", ".7ZLAF (lossless compressed)", True, True),
        ("Compression profile (.7ZLAF)", "Fast", True, True),
    ]
    for idx_r, (rlbl, rval, is_cb, link_m1) in enumerate(rows):
        children.append(Text(f"CD Lbl {idx_r}", 0, ry + 6, rlbl, font_size=11.5, color=t["text_primary"], width=lbl_w))
        children.append(
            make_input_box(
                f"CD Combo {idx_r}",
                in_x,
                ry,
                in_w,
                25,
                rval,
                theme=t,
                dropdown=is_cb,
                font_size=11.5,
                link_to="07c-desktop-dropdown-menus-1" if link_m1 else None,
            )
        )
        ry += step

    # Save .7ZLAF tracks to + Browse...
    children.append(Text("CD Lbl Out", 0, ry + 6, "Save .7ZLAF tracks to", font_size=11.5, color=t["text_primary"], width=lbl_w))
    children.append(make_input_box("CD Out Path", in_x, ry, in_w - 86, 25, "C:\\Users\\Public\\Music\\7ZLAF CD Rips", theme=t, font_size=11.5))
    children.append(make_rect_button("CD Out Browse", in_x + in_w - 80, ry, 80, 25, "Browse...", t, font_size=11.0))
    ry += step

    # Drive read offset [0] samples
    children.append(Text("CD Lbl Off", 0, ry + 6, "Drive read offset", font_size=11.5, color=t["text_primary"], width=lbl_w))
    children.append(make_input_box("CD Offset Input", in_x, ry, 100, 25, "0", theme=t, font_size=11.5))
    children.append(Text("CD Offset Unit", in_x + 108, ry + 6, "samples", font_size=11.0, color=t["text_muted"], width=80))
    ry += step

    # 2x3 action buttons
    bw = (w - 16.0) / 3.0
    children.extend(
        [
            make_rect_button("CD Btn Refresh", 0, ry, bw, 27, "Refresh drives", t, font_size=11.0),
            make_rect_button("CD Btn Scan", bw + 8, ry, bw, 27, "Load / scan audio CD", t, font_size=11.0),
            make_rect_button("CD Btn Lookup", (bw + 8) * 2, ry, bw, 27, "Look up disc online", t, font_size=11.0),
            make_rect_button("CD Btn Eject", 0, ry + 32, bw, 27, "Eject", t, font_size=11.0),
            make_rect_button("CD Btn Rip", bw + 8, ry + 32, bw, 27, "Rip selected tracks to .7ZLAF", t, font_size=11.0),
            make_rect_button("CD Btn Manual", (bw + 8) * 2, ry + 32, bw, 27, "Manual online search...", t, link_to="07b-manual-online-search-menu", font_size=11.0),
        ]
    )
    ry += 65.0

    # Artist / Album / Year row
    children.extend(
        [
            Text("CD Art L", 0, ry + 6, "Artist", font_size=11.0, color=t["text_muted"], width=40),
            make_input_box("CD Art In", 42, ry, 344, 25, DEMO_ARTIST, theme=t, font_size=11.5),
            Text("CD Alb L", 398, ry + 6, "Album", font_size=11.0, color=t["text_muted"], width=44),
            make_input_box("CD Alb In", 444, ry, 376, 25, DEMO_ALBUM_TITLE, theme=t, font_size=11.5),
            Text("CD Yr L", 832, ry + 6, "Year", font_size=11.0, color=t["text_muted"], width=34),
            make_input_box("CD Yr In", 868, ry, w - 868, 25, DEMO_YEAR, theme=t, font_size=11.5),
        ]
    )
    ry += 30.0

    # 4 checkboxes (C2, CTDB, Embed cover art, Select all)
    children.extend(
        [
            make_checkbox("CD CB C2", 0, ry, "C2 error pointers", t, checked=True, width=165, font_size=11.0),
            make_checkbox("CD CB CTDB", 170, ry, "CTDB whole-disc verify and repair", t, checked=True, width=255, font_size=11.0),
            make_checkbox("CD CB Art", 435, ry, "Embed cover art", t, checked=True, width=155, font_size=11.0),
            make_checkbox("CD CB All", 600, ry, "Select all", t, checked=True, width=120, font_size=11.0),
        ]
    )
    ry += 23.0

    # 4-column table (Rip · Track · Duration · Track title — 6 Lossless Horizons tracks)
    tbl_h = 26.0 + len(LOSSLESS_HORIZONS_TRACKS) * 24.0 + 4.0  # 174px — wait check fit!
    tbl_h = 152.0
    tbl = Group(
        "CD Track Table",
        0,
        ry,
        [
            Rect("CD Tbl BG", 0, 0, w, tbl_h, fill=t["table_bg"], stroke=t["steel_border"], stroke_width=1.0, radius=4.0),
            Rect("CD Tbl Hdr", 0, 0, w, 24, fill=t["table_header_bg"]),
            Line("CD Tbl Div", 0, 24, w, 24, stroke=t["steel_border"], stroke_width=1.0),
            Text("CD H Rip", 8, 5.5, "Rip", font_size=11.0, color=t["text_muted"], width=38),
            Text("CD H Trk", 54, 5.5, "Track", font_size=11.0, color=t["text_muted"], width=48),
            Text("CD H Dur", 110, 5.5, "Duration", font_size=11.0, color=t["text_muted"], width=68),
            Text("CD H Tit", 186, 5.5, "Track title", font_size=11.0, color=t["text_muted"], width=w - 196),
        ],
    )
    for i, (tnum, title, _artist, dur) in enumerate(LOSSLESS_HORIZONS_TRACKS):
        tbl.children.append(_cd_track_row(f"CD Row {i + 1}", 0, 25 + i * 21.0, w, tnum, dur, title, t, checked=True, row_h=21.0))
    children.append(tbl)
    ry += tbl_h + 4.0

    # Progress + Rip log + Cancel operation (fits cleanly before dock_y!)
    # Check remaining height: ch = 570, pad = 10 -> 550. Let's inspect ry:
    # 44 + 4*29(116) + 29 + 29 + 65 + 30 + 23 + 156 = 492 -> 58px left!
    # Trim neatly to fit Idle (16) + Bar (8) + Rip log (28) + Cancel (26) -> adjust compactly inside 550:
    children.extend(
        [
            Text("CD Prog Lbl", 0, ry, "Idle", font_size=10.5, color=t["text_primary"], width=160),
            make_progress_bar("CD Prog Bar", 40, ry + 3, w - 40, 8.0, 0.0, t),
            Rect("CD Log BG", 0, ry + 15, w - 148, 28, fill=t["table_bg"], stroke=t["list_border"], stroke_width=1.0, radius=4.0),
            Text("CD Log Txt", 8, ry + 22, "Rip log", font_size=10.5, color=t["text_muted"], font_family="Consolas", width=w - 164),
            make_rect_button("CD Cancel Btn", w - 140, ry + 15, 140, 28, "Cancel operation", t, state="disabled", font_size=11.0),
        ]
    )

    artboard.children.append(Group("CD Ripper Content", cx + pad, cy + pad, children))
    return artboard


# ---------------------------------------------------------------------------
# 8. Single Track (1200 x 800 — exact b1-single-track.png & studio_shell.slint:3035-3215)
# ---------------------------------------------------------------------------

def _build_single_track() -> Artboard:
    t = DARK_THEME
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug="05-single-track",
        name="Desktop — Single Track Converter",
        active_page="single",
        theme=t,
        width=1200.0,
        height=800.0,
        show_art_backdrop=False,
        transport_kwargs={
            "is_album_container": False,
            "album_mode": False,
            "playing": False,
            "track_status": "No track loaded",
            "time_label": "0:00 / 0:00",
            "value_norm": 0.0,
            "volume_norm": 0.78,
        },
    )

    pad = 12.0
    w = cw - pad * 2.0  # 988px
    lbl_w = 170.0
    in_x = 12.0 + lbl_w + 8.0
    in_w = w - in_x - 12.0

    conv = make_panel_card("ST Conversion Card", 0, 50, w, 282, t, title="Conversion")
    conv.children.extend(
        [
            Text("ST Backend Note", 12, 32, V6_BACKEND_NOTE, font_size=11.0, color=t["text_muted"], width=w - 24, line_height=14.5),
            # Source file
            Text("ST Src L", 12, 74, "Source file", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("ST Src In", in_x, 68, in_w - 86, 28, "Path to source audio", placeholder=True, theme=t),
            make_rect_button("ST Src Br", in_x + in_w - 80, 68, 80, 28, "Browse...", t, font_size=11.0),
            # Output .7ZLAF
            Text("ST Out L", 12, 110, "Output .7ZLAF", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("ST Out In", in_x, 104, in_w - 86, 28, "Destination path", placeholder=True, theme=t),
            make_rect_button("ST Out Br", in_x + in_w - 80, 104, 80, 28, "Browse...", t, font_size=11.0),
            # Title override
            Text("ST Tit L", 12, 146, "Title override", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("ST Tit In", in_x, 140, in_w, 28, "Keep source tag", placeholder=True, theme=t),
            # Artist / Album / Year
            Text("ST Tag L", 12, 182, "Artist / Album / Year", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("ST Art In", in_x, 176, (in_w - 16) * 0.40, 28, "Artist", placeholder=True, theme=t),
            make_input_box("ST Alb In", in_x + (in_w - 16) * 0.40 + 8, 176, (in_w - 16) * 0.40, 28, "Album", placeholder=True, theme=t),
            make_input_box("ST Yr In", in_x + (in_w - 16) * 0.80 + 16, 176, (in_w - 16) * 0.20, 28, "Year", placeholder=True, theme=t),
            # Artwork (optional)
            Text("ST Cov L", 12, 218, "Artwork (optional)", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("ST Cov In", in_x, 212, in_w - 86, 28, "Replacement cover image", placeholder=True, theme=t),
            make_rect_button("ST Cov Br", in_x + in_w - 80, 212, 80, 28, "Browse...", t, font_size=11.0),
            # Buttons row
            make_rect_button("ST Btn Manual", 12, 246, 168, 28, "Manual online search...", t, link_to="07b-manual-online-search-menu", font_size=11.0),
            make_rect_button("ST Btn Start", 188, 246, 132, 28, "Start conversion", t, font_size=11.0),
            make_rect_button("ST Btn Cancel", 328, 246, 132, 28, "Cancel operation", t, state="disabled", font_size=11.0),
        ]
    )

    body = Group(
        "ST Content",
        cx + pad,
        cy + pad,
        [
            _page_heading("ST Heading", 0, 0, w, "Single track", "Convert one audio file to .7ZLAF. Existing files are never overwritten.", t),
            conv,
            _telemetry_card(
                "ST Telemetry",
                0,
                342,
                w,
                164,
                "Idle",
                "Encoder phases, ratios, speed and SHA-256 verification appear here during conversion.",
                t,
                progress_norm=0.0,
            ),
        ],
    )
    artboard.children.append(body)
    return artboard


# ---------------------------------------------------------------------------
# 9. Batch Converter (1200 x 800 — exact b1-batch-converter.png & studio_shell.slint:3220-3315)
# ---------------------------------------------------------------------------

def _build_batch_converter() -> Artboard:
    t = DARK_THEME
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug="06-batch-converter",
        name="Desktop — Batch Converter",
        active_page="batch",
        theme=t,
        width=1200.0,
        height=800.0,
        show_art_backdrop=False,
        transport_kwargs={
            "is_album_container": False,
            "album_mode": False,
            "playing": False,
            "track_status": "No track loaded",
            "time_label": "0:00 / 0:00",
            "value_norm": 0.0,
            "volume_norm": 0.78,
        },
    )

    pad = 12.0
    w = cw - pad * 2.0
    lbl_w = 178.0
    in_x = 12.0 + lbl_w + 8.0
    in_w = w - in_x - 12.0
    half_btn_w = (w - 24.0 - 8.0) / 2.0

    job = make_panel_card("BC Batch Job Card", 0, 50, w, 338, t, title="Batch job")
    job.children.extend(
        [
            Text("BC Backend Note", 12, 32, V6_BACKEND_NOTE, font_size=11.0, color=t["text_muted"], width=w - 24, line_height=14.5),
            # Input folder / CUE + Folder... + .CUE...
            Text("BC In L", 12, 74, "Input folder / CUE", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("BC In Box", in_x, 68, in_w - 166, 28, "Folder containing source audio or .cue sheet", placeholder=True, theme=t),
            make_rect_button("BC In Folder", in_x + in_w - 160, 68, 80, 28, "Folder...", t, font_size=11.0),
            make_rect_button("BC In CUE", in_x + in_w - 74, 68, 74, 28, ".CUE...", t, font_size=11.0),
            # Output folder + Browse...
            Text("BC Out L", 12, 110, "Output folder", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("BC Out Box", in_x, 104, in_w - 86, 28, "Destination folder", placeholder=True, theme=t),
            make_rect_button("BC Out Br", in_x + in_w - 80, 104, 80, 28, "Browse...", t, font_size=11.0),
            # Checkboxes
            make_checkbox("BC CB Sub", 12, 140, "Include subfolders", t, checked=True, width=180, font_size=11.5),
            make_checkbox("BC CB Pack", 204, 140, "Pack into single-file Album .7ZLAF", t, checked=False, width=280, font_size=11.5),
            # Artist / Album / Year override
            Text("BC Ovr L", 12, 174, "Artist / Album / Year override", font_size=11.5, color=t["text_primary"], width=lbl_w),
            make_input_box("BC Art In", in_x, 168, (in_w - 16) * 0.40, 28, "Artist", placeholder=True, theme=t, enabled=False),
            make_input_box("BC Alb In", in_x + (in_w - 16) * 0.40 + 8, 168, (in_w - 16) * 0.40, 28, "Album", placeholder=True, theme=t, enabled=False),
            make_input_box("BC Yr In", in_x + (in_w - 16) * 0.80 + 16, 168, (in_w - 16) * 0.20, 28, "Year", placeholder=True, theme=t, enabled=False),
            # Album artwork (optional)
            Text("BC Cov L", 12, 210, "Album artwork (optional)", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("BC Cov In", in_x, 204, in_w - 86, 28, "Cover image embedded in every output", placeholder=True, theme=t),
            make_rect_button("BC Cov Br", in_x + in_w - 80, 204, 80, 28, "Browse...", t, font_size=11.0),
            # Helper line
            Text(
                "BC Helper",
                12,
                240,
                "Nonempty override fields replace source tags; per-track titles are kept.",
                font_size=11.0,
                color=t["text_muted"],
                width=w - 24,
            ),
            # Split row (lookup | manual search)
            make_rect_button("BC Btn Lookup", 12, 264, half_btn_w, 28, "Look up missing metadata and album art online", t, font_size=11.0),
            make_rect_button("BC Btn Manual", 12 + half_btn_w + 8, 264, half_btn_w, 28, "Manual online search...", t, link_to="07b-manual-online-search-menu", font_size=11.0),
            # Action row
            make_rect_button("BC Btn Start", 12, 300, 134, 28, "Start conversion", t, font_size=11.0),
            make_rect_button("BC Btn Cancel", 154, 300, 134, 28, "Cancel operation", t, state="disabled", font_size=11.0),
            make_rect_button("BC Btn Wizard", 296, 300, 214, 28, "Album Pack / Unpack Wizard...", t, link_to="18b-album-tools-pack-batch", font_size=11.0),
        ]
    )

    body = Group(
        "BC Content",
        cx + pad,
        cy + pad,
        [
            _page_heading("BC Heading", 0, 0, w, "Batch converter", "Convert every supported file in a folder. Existing outputs are skipped.", t),
            job,
            _telemetry_card(
                "BC Telemetry",
                0,
                396,
                w,
                148,
                "Idle",
                "Encoder phases, ratios, speed and SHA-256 verification appear here during conversion.",
                t,
                progress_norm=0.0,
            ),
        ],
    )
    artboard.children.append(body)
    return artboard


# ---------------------------------------------------------------------------
# 10. Metadata Editor (1200 x 800 — exact slint-win11-metadata.png & studio_shell.slint:3318-3395)
# ---------------------------------------------------------------------------

def _build_metadata_editor() -> Artboard:
    t = DARK_THEME
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug="07-metadata-editor",
        name="Desktop — Metadata Editor",
        active_page="metadata",
        theme=t,
        width=1200.0,
        height=800.0,
        show_art_backdrop=False,
        transport_kwargs={
            "is_album_container": False,
            "album_mode": False,
            "playing": False,
            "track_status": "No track loaded",
            "time_label": "0:00 / 0:00",
            "value_norm": 0.0,
            "volume_norm": 0.78,
        },
    )

    pad = 12.0
    w = cw - pad * 2.0
    lbl_w = 170.0
    in_x = 12.0 + lbl_w + 8.0
    in_w = w - in_x - 12.0

    tags = make_panel_card("MD Tags Card", 0, 50, w, 376, t, title="Tags")
    ry = 36.0
    tags.children.extend(
        [
            # Source + Browse... + Load
            Text("MD Src L", 12, ry + 6, "Source", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("MD Src In", in_x, ry, in_w - 156, 28, "Audio file", placeholder=True, theme=t),
            make_rect_button("MD Src Br", in_x + in_w - 150, ry, 84, 28, "Browse...", t, font_size=11.0),
            make_rect_button("MD Src Load", in_x + in_w - 60, ry, 60, 28, "Load", t, font_size=11.0),
            # Title
            Text("MD Tit L", 12, ry + 42, "Title", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("MD Tit In", in_x, ry + 36, in_w, 28, "Title", placeholder=True, theme=t),
            # Artist
            Text("MD Art L", 12, ry + 78, "Artist", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("MD Art In", in_x, ry + 72, in_w, 28, "Artist", placeholder=True, theme=t),
            # Album
            Text("MD Alb L", 12, ry + 114, "Album", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("MD Alb In", in_x, ry + 108, in_w, 28, "Album", placeholder=True, theme=t),
            # Year (compact 120px)
            Text("MD Yr L", 12, ry + 150, "Year", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("MD Yr In", in_x, ry + 144, 120, 28, "Year", placeholder=True, theme=t),
            # Artwork
            Text("MD Cov L", 12, ry + 186, "Artwork", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("MD Cov In", in_x, ry + 180, in_w - 90, 28, "Replacement image (optional)", placeholder=True, theme=t),
            make_rect_button("MD Cov Br", in_x + in_w - 84, ry + 180, 84, 28, "Browse...", t, font_size=11.0),
            # Output .7ZLAF copy
            Text("MD Out L", 12, ry + 222, "Output .7ZLAF copy", font_size=12.0, color=t["text_primary"], width=lbl_w),
            make_input_box("MD Out In", in_x, ry + 216, in_w - 90, 28, "New .7ZLAF (source is not overwritten)", placeholder=True, theme=t),
            make_rect_button("MD Out Br", in_x + in_w - 84, ry + 216, 84, 28, "Browse...", t, font_size=11.0),
            # Checkbox + status line
            make_checkbox("MD CB Remove Art", 12, ry + 256, "Remove embedded artwork", t, checked=False, width=260, font_size=11.5),
            Text("MD Status", 12, ry + 282, "Select a queued file or browse a .7ZLAF to load tags.", font_size=11.5, color=t["text_muted"], width=w - 24),
        ]
    )

    # Exact 5 buttons verbatim (studio_shell.slint:3379-3395)
    btns: list[tuple[str, float, str, str | None]] = [
        ("Manual online search...", 172.0, "normal", "07b-manual-online-search-menu"),
        ("Save edited copy", 142.0, "normal", None),
        ("Cancel operation", 136.0, "disabled", None),
        ("Edit Album .7ZLAF In-Place...", 216.0, "normal", "20-album-metadata-dialog"),
        ("Album Pack / Unpack...", 168.0, "normal", "18c-album-tools-pack-metadata"),
    ]
    bx = 12.0
    for lbl, bw, st, tgt in btns:
        tags.children.append(make_rect_button(f"MD Btn {lbl}", bx, ry + 306, bw, 30, lbl, t, state=st, link_to=tgt, font_size=11.0))
        bx += bw + 8.0

    body = Group(
        "MD Content",
        cx + pad,
        cy + pad,
        [
            _page_heading("MD Heading", 0, 0, w, "Metadata", "Non-destructive metadata copy editor (.7ZLAF v5). The source file is not overwritten.", t),
            tags,
        ],
    )
    artboard.children.append(body)
    return artboard


# ---------------------------------------------------------------------------
# Public Entry Point
# ---------------------------------------------------------------------------

def build_desktop_page_artboards() -> list[Artboard]:
    """Return all 10 Design System + Slint UI Kit + Desktop Page artboards."""
    return [
        _build_design_system(),
        _build_windows_ui_kit_sticker_sheet(),
        _build_music_player(
            "01-music-player-dark",
            "Desktop — Music Player (Dark Theme)",
            DARK_THEME,
        ),
        _build_music_player_min(),
        _build_music_player(
            "02-music-player-light",
            "Desktop — Music Player (Light Theme)",
            LIGHT_THEME,
        ),
        _build_play_queue(),
        _build_cd_ripper(),
        _build_single_track(),
        _build_batch_converter(),
        _build_metadata_editor(),
    ]
