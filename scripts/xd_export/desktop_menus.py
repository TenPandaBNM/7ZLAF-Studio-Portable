"""Desktop Blur Matrix, Manual Online Search & Open Dropdown/Popup Menu artboards.

Artboards exported by `build_desktop_menu_artboards()`:
1. 01b-blur-comparison-matrix     (1600x1020, "01 - Design System")
2. 07b-manual-online-search-menu  (1200x800,  "02 - Desktop Pages")
3. 07c-desktop-dropdown-menus-1   (1600x1020, "02b - Desktop Menus & Popups")
4. 07d-desktop-dropdown-menus-2   (1600x1020, "02b - Desktop Menus & Popups")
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
    GradientStop,
    Group,
    ImageRect,
    Line,
    LinearGradient,
    PREVIOUS_ARTBOARD,
    Rect,
    Text,
)
from .theme_tokens import (
    DARK_THEME,
    aero_shaft_gradient,
    button_gloss_gradient,
    make_album_scrubber,
    make_badge,
    make_checkbox,
    make_cover_art_card,
    make_desktop_shell,
    make_info_tooltip,
    make_input_box,
    make_open_dropdown_menu,
    make_panel_card,
    make_progress_bar,
    make_rect_button,
    make_transport_orb,
    soft_shadow,
)


def _solid_header(
    w: float,
    title: str,
    subtitle: str,
    theme: dict[str, str],
    nav_buttons: list[tuple[str, str, str, bool]] | None = None,
    show_logo: bool = False,
) -> Group:
    """Solid slate header bar matching Slint RF chrome (zero backdrop blur)."""
    tx = 68.0 if show_logo else 28.0
    children: list[Any] = [
        Rect(
            "Menu Header BG",
            0,
            0,
            w,
            66,
            fill=theme["header_bg"],
            fill_alpha=1.0,
            stroke=theme["toolbar_border"],
            stroke_width=1.0,
            blur=None,
        ),
        Line(
            "Menu Header Sheen",
            0,
            1.0,
            w,
            1.0,
            stroke=theme["glass_highlight"],
            stroke_width=0.9,
            opacity=0.28,
        ),
    ]
    if show_logo:
        children.append(
            ImageRect(
                "BM Header Logo",
                20.0,
                15.0,
                36.0,
                36.0,
                image_path=APP_LOGO_PATH,
                scale_behavior="contain",
                link_to="21a-about-dialog",
            )
        )
    nav_reserved = 620.0 if (nav_buttons and len(nav_buttons) >= 4) else 500.0
    children.extend(
        [
            Text(
                "Menu Header Title",
                tx,
                12,
                title,
                font_size=19.0,
                color=theme["text_title"],
                font_weight="Bold",
                width=w - nav_reserved - (tx - 28.0),
            ),
            Text(
                "Menu Header Sub",
                tx,
                39,
                subtitle,
                font_size=11.0,
                color=theme["text_muted"],
                width=w - nav_reserved - (tx - 28.0),
            ),
        ]
    )
    if nav_buttons:
        bx = w - 28.0
        for label, target, icon_name, is_accent in reversed(nav_buttons):
            bw = max(108.0, len(label) * 6.5 + 34.0)
            bx -= bw
            children.append(
                make_rect_button(
                    f"Menu Nav {label}",
                    bx,
                    19,
                    bw,
                    28,
                    label,
                    theme,
                    icon_name=icon_name,
                    accent=is_accent,
                    link_to=target,
                    font_size=11.0,
                )
            )
            bx -= 8.0
    return Group("Solid Showcase Header", 0, 0, children)


def _backdrop_layers(
    w: float,
    h: float,
    theme: dict[str, str],
    opacity: float = 0.28,
    blur_px: float = 12.0,
) -> list[Any]:
    """Subtle rasterized inner-art wash (Object Blur only — no background=True)."""
    return [
        ImageRect(
            "Showcase Artwork Backdrop",
            0,
            0,
            w,
            h,
            image_path=DEMO_COVER_ART_PATH,
            scale_behavior="cover",
            opacity=opacity,
            blur=Blur(amount=blur_px, background=False),
        ),
        Rect(
            "Showcase Tint Overlay",
            0,
            0,
            w,
            h,
            fill=LinearGradient(
                180.0,
                [
                    GradientStop(0.0, theme["content_bg"], 0.42),
                    GradientStop(1.0, theme["window_bg"], 0.56),
                ],
            ),
        ),
        Rect(
            "Showcase Aero Shafts",
            0,
            0,
            w,
            h,
            fill=aero_shaft_gradient(theme),
            opacity=0.52,
        ),
    ]


def _menu_card_shell(
    name: str,
    x: float,
    y: float,
    w: float,
    h: float,
    title: str,
    source_tag: str,
    theme: dict[str, str],
    link_to: str | None = None,
) -> Group:
    """Solid opaque showcase card that hosts an open dropdown popup (zero blur)."""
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
                fill=theme["panel_bg"],
                fill_alpha=1.0,
                stroke=theme["panel_border"],
                stroke_width=1.0,
                radius=4.0,
                blur=None,
            ),
            Line(
                f"{name} Highlight",
                5,
                1.0,
                w - 5,
                1.0,
                stroke=theme["glass_highlight"],
                stroke_width=0.75,
                opacity=0.28,
            ),
            Text(
                f"{name} Title",
                14,
                10,
                title,
                font_size=12.5,
                color=theme["text_title"],
                font_weight="SemiBold",
                width=w - 140,
            ),
            make_badge(
                f"{name} Tag",
                w - 122,
                9,
                108,
                19,
                source_tag,
                theme["notice_bg"],
                theme["notice_border"],
                theme["accent"],
                font_size=9.2,
                bold=True,
                radius=4.0,
            ),
            Line(
                f"{name} Rule",
                14,
                34,
                w - 14,
                34,
                stroke=theme["steel_border"],
                stroke_width=0.6,
                opacity=0.60,
            ),
        ],
        link_to=link_to,
    )


# ---------------------------------------------------------------------------
# 1. Blur Comparison Matrix (1600 x 1020)
# ---------------------------------------------------------------------------

def _build_blur_comparison_matrix() -> Artboard:
    t = DARK_THEME
    w, h = 1600.0, 1020.0
    children: list[Any] = [
        Rect("Matrix Base", 0, 0, w, h, fill=t["window_bg"]),
        Rect("Matrix Shafts", 0, 0, w, h, fill=aero_shaft_gradient(t), opacity=0.35),
        _solid_header(
            w,
            "Actual Slint v0.0.6.2-b5 CPU Box-Blur (0 px / 8 px default / 24 px / Off)",
            "Honest rendering spec: Slint has NO backdrop-filter — inner workspace uses 3-pass separable CPU box blur + Theme.backdrop-scrim",
            t,
            nav_buttons=[
                ("Design System", "00-design-system", "info", False),
                ("Music Player", "01-music-player-dark", "music_player", True),
            ],
            show_logo=True,
        ),
        # Architecture truth strip
        Rect(
            "Matrix Truth Banner",
            28,
            78,
            w - 56,
            42,
            fill=t["notice_bg"],
            fill_alpha=1.0,
            stroke=t["notice_border"],
            stroke_width=1.0,
            radius=4.0,
        ),
        make_icon("info", 42, 91, size=15.0, color=t["accent"]),
        Text(
            "Matrix Truth Text",
            66,
            85,
            "Slint has NO CSS/GPU backdrop-filter. Outer header (46 px), tab bar (44 px), sidebar (188 px) & transport dock stay solid slate (Theme.header-bg / toolbar-bg / sidebar-bg), paired with OS DWM blur-behind / Windows Mica.\n"
            "Only the inner workspace (188, 90, w-188, h-230 at 1200x800) shows studio_image_blur.cpp's 3-pass separable CPU box blur (max edge 512 px, glass-blur: 0..24 px, default 8 px) under Theme.backdrop-scrim.",
            font_size=10.5,
            color=t["text_primary"],
            width=w - 110,
            line_height=14.0,
        ),
    ]

    quads = [
        (
            "0 px Sharp Artwork",
            "glass-blur: 0 px  ·  album-art-background: true",
            "No CPU box-blur pass applied (radius = 0).\nAlbum art sits directly behind Theme.backdrop-scrim\nand alpha PanelCards inside the inner workspace.",
            "CPU blur: 0 passes  ·  Outer chrome: solid slate",
            True,
            None,
            0.64,
            "0 PX",
            t["warn_bg"],
            t["warn_border"],
            t["warn_fg"],
        ),
        (
            "8 px Default Soft-Focus Blur",
            "glass-blur: 8 px  ·  album-art-background: true (DEFAULT)",
            "Shipping default in studio_shell.slint:1524.\n3-pass separable box blur softens cover art behind\nTheme.backdrop-scrim (0.38..0.50 Dark / 0.55..0.68 Light).",
            "CPU blur: 3-pass (r=8)  ·  kBackdropMaxEdge = 512",
            True,
            Blur(amount=8.0, background=False),
            0.64,
            "DEFAULT (8 PX)",
            t["ok_bg"],
            t["ok_border"],
            t["ok_fg"],
        ),
        (
            "24 px Deep Ambient Blur",
            "glass-blur: 24 px  ·  album-art-background: true (MAX)",
            "Slider maximum on Settings > Appearance (L4079-L4087).\nMaximum softening of the 512 px backdrop buffer;\nouter header/tabs/sidebar/transport remain solid slate.",
            "CPU blur: 3-pass (r=24)  ·  Outer chrome: solid slate",
            True,
            Blur(amount=24.0, background=False),
            0.64,
            "MAX (24 PX)",
            t["notice_bg"],
            t["notice_border"],
            t["accent"],
        ),
        (
            "Artwork Background Off",
            "album-art-background: false  ·  Aero shafts only",
            "Disables main-art-backdrop Image completely.\nShows solid Theme.content-bg plus optional Windows 7\nlight shafts (AeroBackdrop) and idle watermark logo.",
            "CPU blur: skipped  ·  Aero shafts optional",
            False,
            None,
            0.0,
            "OFF",
            t["list_bg"],
            t["steel_border"],
            t["text_muted"],
        ),
    ]

    pad_x = 28.0
    pad_y = 134.0
    gap = 18.0
    qw = (w - pad_x * 2.0 - gap) / 2.0
    qh = 330.0

    for idx, (qtitle, qmeta, qdesc, qstat, has_art, art_blur, art_alpha, badge_txt, b_bg, b_bd, b_fg) in enumerate(quads):
        col = idx % 2
        row = idx // 2
        qx = pad_x + col * (qw + gap)
        qy = pad_y + row * (qh + gap)
        ws_x = 84.0
        ws_y = 32.0
        ws_w = qw - ws_x - 2.0
        ws_h = qh - ws_y - 44.0

        q_children: list[Any] = [
            Rect(
                f"Q{idx} Frame",
                0,
                0,
                qw,
                qh,
                fill=t["window_bg"],
                stroke=t["accent"] if idx == 1 else t["panel_border"],
                stroke_width=1.5 if idx == 1 else 1.0,
                radius=4.0,
                shadow=soft_shadow(0.32, 10.0, 3.0),
            ),
            # Solid inner workspace base
            Rect(f"Q{idx} WS Base", ws_x, ws_y, ws_w, ws_h, fill=t["content_bg"]),
        ]
        if has_art:
            q_children.append(
                ImageRect(
                    f"Q{idx} Artwork",
                    ws_x,
                    ws_y,
                    ws_w,
                    ws_h,
                    image_path=DEMO_COVER_ART_PATH,
                    scale_behavior="cover",
                    opacity=art_alpha,
                    blur=art_blur,
                )
            )
            q_children.append(
                Rect(
                    f"Q{idx} Scrim",
                    ws_x,
                    ws_y,
                    ws_w,
                    ws_h,
                    fill=LinearGradient(
                        180.0,
                        [
                            GradientStop(0.0, t["content_bg"], 0.38),
                            GradientStop(1.0, t["content_bg"], 0.50),
                        ],
                    ),
                )
            )
        else:
            q_children.append(
                Rect(
                    f"Q{idx} NoArt Shafts",
                    ws_x,
                    ws_y,
                    ws_w,
                    ws_h,
                    fill=aero_shaft_gradient(t),
                    opacity=0.72,
                )
            )
            wm_side = 112.0
            q_children.append(
                ImageRect(
                    f"Q{idx} Watermark Logo",
                    ws_x + (ws_w - wm_side) / 2.0,
                    ws_y + (ws_h - wm_side) / 2.0,
                    wm_side,
                    wm_side,
                    image_path=APP_LOGO_PATH,
                    scale_behavior="contain",
                    opacity=0.09,
                )
            )

        # Solid outer mini chrome: header + sidebar + transport dock (ZERO backdrop blur)
        q_children.extend(
            [
                Rect(f"Q{idx} Solid Header", 1, 1, qw - 2, 31, fill=t["header_bg"], stroke=t["toolbar_border"], stroke_width=0.8, radius=3.0, blur=None),
                Text(f"Q{idx} Hdr Title", 12, 9, qtitle, font_size=12.5, color=t["text_title"], font_weight="Bold", width=260),
                Text(f"Q{idx} Hdr Meta", 274, 10, qmeta, font_size=9.5, color=t["accent"], font_family="Consolas", width=qw - 404),
                make_badge(f"Q{idx} Badge", qw - 122, 7, 110, 18, badge_txt, b_bg, b_bd, b_fg, font_size=9.0, radius=4.0),
                Rect(f"Q{idx} Solid Sidebar", 1, ws_y, ws_x - 1, ws_h, fill=t["sidebar_bg"], stroke=t["panel_border"], stroke_width=0.7, blur=None),
                Text(f"Q{idx} Side Note", 9, ws_y + 16, "Sidebar\nsolid slate\n(no blur)", font_size=9.2, color=t["text_muted"], width=ws_x - 16, line_height=13.0),
                # Alpha-tinted PanelCard inside workspace (NO backdrop blur — matches studio_shell.slint:565)
                Rect(
                    f"Q{idx} Content Card",
                    ws_x + 14,
                    ws_y + 16,
                    ws_w - 28,
                    ws_h - 32,
                    fill=t["panel_bg"],
                    fill_alpha=0.76 if has_art else 1.0,
                    stroke=t["panel_border"],
                    stroke_width=1.0,
                    radius=4.0,
                    blur=None,
                ),
                make_cover_art_card(f"Q{idx} Mini Art", ws_x + 28, ws_y + 30, 84, t, title="LH", subtitle="2026"),
                Text(f"Q{idx} Track Title", ws_x + 126, ws_y + 32, "03 - Prism Contiguity", font_size=14.0, color=t["text_title"], font_weight="Bold", width=ws_w - 168),
                Text(f"Q{idx} Track Sub", ws_x + 126, ws_y + 54, "7ZLAF Studio Ensemble  ·  Lossless Horizons", font_size=11.0, color=t["text_muted"], width=ws_w - 168),
                Text(f"Q{idx} Desc", ws_x + 126, ws_y + 78, qdesc, font_size=10.5, color=t["text_primary"], width=ws_w - 168, line_height=14.5),
                Rect(
                    f"Q{idx} Readout Well",
                    ws_x + 28,
                    ws_y + 150,
                    ws_w - 56,
                    36,
                    fill=t["input_bg"],
                    fill_alpha=1.0,
                    stroke=t["steel_border"],
                    stroke_width=0.9,
                    radius=4.0,
                ),
                Text(f"Q{idx} Readout", ws_x + 40, ws_y + 162, qstat, font_size=10.5, color=t["accent"], font_family="Consolas", width=ws_w - 80),
                # Solid transport dock
                Rect(f"Q{idx} Solid Dock", 1, qh - 43, qw - 2, 42, fill=t["toolbar_bg"], stroke=t["toolbar_border"], stroke_width=0.8, radius=3.0, blur=None),
                make_transport_orb(f"Q{idx} Prev", 30, qh - 22, 22, "prev", t, shell=True),
                make_transport_orb(f"Q{idx} Play", 60, qh - 22, 30, "pause", t, accent=True, shell=True),
                make_transport_orb(f"Q{idx} Next", 90, qh - 22, 22, "next", t, shell=True),
                make_progress_bar(f"Q{idx} Dock Seek", 122, qh - 25, qw - 340, 6, 0.37, t),
                Text(f"Q{idx} Dock Label", qw - 208, qh - 29, "Solid TransportDock (no blur)", font_size=9.5, color=t["text_muted"], align="right", width=194),
            ]
        )
        children.append(Group(f"Blur Quadrant {idx + 1}", qx, qy, q_children))

    # EXACTLY ONE native Adobe XD Background Blur reference specimen card in the entire file
    spec_y = pad_y + 2 * qh + gap + 14.0
    spec_h = 152.0
    children.append(
        Group(
            "XD Native Blur Specimen Card",
            pad_x,
            spec_y,
            [
                Rect("XD Spec Frame", 0, 0, w - pad_x * 2, spec_h, fill=t["dialog_bg"], stroke=t["warn_border"], stroke_width=1.2, radius=4.0),
                ImageRect(
                    "XD Spec Backing Art",
                    14,
                    38,
                    w - pad_x * 2 - 28,
                    spec_h - 52,
                    image_path=DEMO_COVER_ART_PATH,
                    scale_behavior="cover",
                    radius=4.0,
                    opacity=0.80,
                ),
                Text(
                    "XD Spec Title",
                    16,
                    10,
                    "XD Native Background Blur (Reference Specimen Only — Not Used in Slint App)",
                    font_size=13.0,
                    color=t["warn_fg"],
                    font_weight="Bold",
                    width=w - pad_x * 2 - 250,
                ),
                make_badge("XD Spec Badge", w - pad_x * 2 - 216, 9, 200, 19, "XD FILTER SPECIMEN ONLY", t["warn_bg"], t["warn_border"], t["warn_fg"], font_size=9.0, radius=4.0),
                # The single background=True Blur rect retained so .xd container tests verify native blur encoding
                Rect(
                    "XD Native Background Blur Reference Pane",
                    36,
                    54,
                    w - pad_x * 2 - 72,
                    68,
                    fill=t["panel_bg"],
                    fill_alpha=0.76,
                    stroke=t["warn_border"],
                    stroke_width=1.0,
                    radius=4.0,
                    blur=Blur(amount=18.0, brightness=-4.0, fill_opacity=0.76, background=True),
                ),
                Text(
                    "XD Spec Body",
                    56,
                    69,
                    "Adobe XD backgroundBlur reference layer (amount=18 px, brightness=-4, fillOpacity=0.76) kept strictly on this specimen card so .xd export tests verify native XD blur serialization.\n"
                    "The real 7ZLAF Studio v0.0.6.2-b5 Slint app does NOT use native backdrop blur anywhere — see the 4 CPU box-blur cards above.",
                    font_size=10.8,
                    color=t["text_title"],
                    width=w - pad_x * 2 - 112,
                    line_height=16.0,
                ),
            ],
        )
    )

    # Footer summary strip
    children.extend(
        [
            Rect("Matrix Footer BG", 0, h - 34, w, 34, fill=t["notice_bg"], fill_alpha=1.0, stroke=t["panel_border"], stroke_width=1.0),
            Text(
                "Matrix Footer Text",
                28,
                h - 23,
                "Refs: studio_shell.slint:1524,2079-2095,4063-4087  ·  theme.slint:122-124 (backdrop-scrim)  ·  studio_image_blur.cpp:14-19 (3-pass separable CPU box blur, max edge 512 px)",
                font_size=10.5,
                color=t["text_muted"],
                width=w - 56,
            ),
        ]
    )

    return Artboard(
        slug="01b-blur-comparison-matrix",
        name="Desktop — Slint CPU Box-Blur Matrix (0px / 8px / 24px / Off)",
        width=w,
        height=h,
        fill=t["window_bg"],
        children=children,
        category="01 - Design System",
    )


# ---------------------------------------------------------------------------
# 2. Manual Online Search & Open Provider Menu (1200 x 800)
# ---------------------------------------------------------------------------

def _build_manual_online_search_menu() -> Artboard:
    t = DARK_THEME
    artboard, (cx, cy, cw, ch) = make_desktop_shell(
        slug="07b-manual-online-search-menu",
        name="Desktop Menu — Manual Online Search & Open Provider Menu",
        active_page="metadata",
        theme=t,
        footer_status="Online catalogue search ready · MusicBrainz / iTunes / Discogs API (audio is never uploaded).",
    )
    pad = 12.0
    ix = cx + pad
    iw = cw - pad * 2.0

    # PageHeading matching studio_shell.slint:3309
    artboard.children.extend(
        [
            Text("MD Title", ix, cy + 8, "Metadata", font_size=18.0, color=t["text_title"], font_weight="Bold", width=260),
            Text(
                "MD Subtitle",
                ix + 96,
                cy + 13,
                "Non-destructive metadata copy editor (.7ZLAF v5). The source file is not overwritten.",
                font_size=11.0,
                color=t["text_muted"],
                width=iw - 104,
            ),
        ]
    )

    # Exact 07 "Tags" PanelCard on top (studio_shell.slint:3310-3395)
    tags_y = cy + 36.0
    tags_h = 236.0
    tags_card = make_panel_card(
        "Tags Card",
        ix,
        tags_y,
        iw,
        tags_h,
        t,
        title="Tags",
        fill_alpha=0.76,
        blur=None,
    )
    lbl_w = 126.0
    inp_x = 12.0 + lbl_w + 8.0
    full_inp_w = iw - inp_x - 14.0
    half_inp_w = (full_inp_w - 84.0) / 2.0
    ry = 30.0
    tags_card.children.extend(
        [
            Text("Tags Src Lbl", 12, ry + 4, "Source", font_size=11.5, color=t["text_primary"], width=lbl_w),
            make_input_box("Tags Src Box", inp_x, ry, full_inp_w - 168.0, 22, "D:\\Music\\Lossless Horizons\\03 - Prism Contiguity.7zlaf", theme=t, font_size=10.5),
            make_rect_button("Tags Browse Src", inp_x + full_inp_w - 162.0, ry, 82, 22, "Browse...", t, font_size=10.5),
            make_rect_button("Tags Load Btn", inp_x + full_inp_w - 74.0, ry, 74, 22, "Load", t, font_size=10.5),
            # Title + Artist row
            Text("Tags Title Lbl", 12, ry + 30, "Title", font_size=11.5, color=t["text_primary"], width=lbl_w),
            make_input_box("Tags Title Box", inp_x, ry + 26, half_inp_w, 22, "03 - Prism Contiguity", theme=t, font_size=10.5),
            Text("Tags Artist Lbl", inp_x + half_inp_w + 18.0, ry + 30, "Artist", font_size=11.5, color=t["text_primary"], width=56),
            make_input_box("Tags Artist Box", inp_x + half_inp_w + 76.0, ry + 26, half_inp_w + 8.0, 22, "7ZLAF Studio Ensemble", theme=t, font_size=10.5),
            # Album + Year row
            Text("Tags Album Lbl", 12, ry + 56, "Album", font_size=11.5, color=t["text_primary"], width=lbl_w),
            make_input_box("Tags Album Box", inp_x, ry + 52, half_inp_w, 22, "Lossless Horizons", theme=t, font_size=10.5),
            Text("Tags Year Lbl", inp_x + half_inp_w + 18.0, ry + 56, "Year", font_size=11.5, color=t["text_primary"], width=56),
            make_input_box("Tags Year Box", inp_x + half_inp_w + 76.0, ry + 52, 120, 22, "2026", theme=t, font_size=10.5),
            # Artwork
            Text("Tags Art Lbl", 12, ry + 82, "Artwork", font_size=11.5, color=t["text_primary"], width=lbl_w),
            make_input_box("Tags Art Box", inp_x, ry + 78, full_inp_w - 88.0, 22, "", placeholder="Replacement image (optional)", theme=t, font_size=10.5),
            make_rect_button("Tags Browse Art", inp_x + full_inp_w - 82.0, ry + 78, 82, 22, "Browse...", t, font_size=10.5),
            # Output .7ZLAF copy
            Text("Tags Out Lbl", 12, ry + 108, "Output .7ZLAF copy", font_size=11.5, color=t["text_primary"], width=lbl_w),
            make_input_box("Tags Out Box", inp_x, ry + 104, full_inp_w - 88.0, 22, "", placeholder="New .7ZLAF (source is not overwritten)", theme=t, font_size=10.5),
            make_rect_button("Tags Browse Out", inp_x + full_inp_w - 82.0, ry + 104, 82, 22, "Browse...", t, font_size=10.5),
            # Remove embedded artwork checkbox + status
            make_checkbox("Tags Remove Art", 12, ry + 134, "Remove embedded artwork", t, checked=False, font_size=11.0, width=220),
            Text("Tags Status", 244, ry + 136, "Loaded metadata from 03 - Prism Contiguity.7zlaf", font_size=10.5, color=t["text_muted"], width=iw - 258),
            # Exact 5 Tags buttons (studio_shell.slint:3375-3394)
            make_rect_button("Tags Manual Search Btn", 12, ry + 162, 168, 28, "Manual online search...", t, state="active", font_size=11.0),
            make_rect_button("Tags Save Btn", 188, ry + 162, 128, 28, "Save edited copy", t, font_size=11.0),
            make_rect_button("Tags Cancel Btn", 324, ry + 162, 126, 28, "Cancel operation", t, state="disabled", font_size=11.0),
            make_rect_button("Tags Edit Album Btn", 458, ry + 162, 198, 28, "Edit Album .7ZLAF In-Place...", t, link_to="20-album-metadata-dialog", font_size=11.0),
            make_rect_button("Tags Pack Wizard Btn", 664, ry + 162, 168, 28, "Album Pack / Unpack...", t, link_to="18c-album-tools-pack-metadata", font_size=11.0),
        ]
    )
    artboard.children.append(tags_card)

    # Real ManualSearchPanel revealed directly below "Tags" (studio_shell.slint:1106-1197 & 3396-3412)
    mos_y = tags_y + tags_h + 8.0
    mos_h = ch - (mos_y - cy) - 8.0
    mos_card = make_panel_card(
        "Manual Search Panel",
        ix,
        mos_y,
        iw,
        mos_h,
        t,
        title="Manual online search",
        border_color=t["accent"],
        fill_alpha=1.0,
        blur=None,
    )
    mos_card.children.extend(
        [
            Text(
                "MOS Desc",
                12,
                28,
                "Queries metadata/artwork catalogues only (never uploads audio). Pick a result, then Apply selected to fill this page's tags and artwork.",
                font_size=10.5,
                color=t["text_muted"],
                width=iw - 24,
            ),
            # Exact query LineEdit
            make_input_box(
                "MOS Query Box",
                12,
                46,
                iw - 24,
                25,
                "7ZLAF Studio Ensemble Lossless Horizons",
                placeholder="Artist / album / title query",
                theme=t,
                font_size=11.0,
            ),
            # Status line below closed/open ComboBox row
            Text(
                "MOS Status",
                444,
                79,
                "3 results found  ·  Double-click a row or click Apply selected",
                font_size=10.5,
                color=t["text_muted"],
                width=iw - 458,
            ),
        ]
    )

    # Results list (clean QueueTrackRow-style rows — NO invented score percentage pills)
    res_x = 12.0
    res_y = 104.0
    res_w = iw - 24.0
    res_h = 104.0
    mos_card.children.append(
        Rect("MOS Results Well", res_x, res_y, res_w, res_h, fill=t["table_bg"], stroke=t["steel_border"], stroke_width=1.0, radius=4.0)
    )
    results = [
        ("7ZLAF Studio Ensemble — Lossless Horizons (2026) · MusicBrainz + CAA Front Cover", True),
        ("7ZLAF Studio Ensemble — Lossless Horizons (2026) · iTunes Catalogue", False),
        ("7ZLAF Studio Ensemble — Lossless Horizons (2026, Cat# LH-003) · Discogs", False),
    ]
    row_h = 30.0
    for idx, (rlabel, is_sel) in enumerate(results):
        ry_row = res_y + 5.0 + idx * (row_h + 2.0)
        mos_card.children.extend(
            [
                Rect(
                    f"MOS Row {idx} BG",
                    res_x + 5,
                    ry_row,
                    res_w - 10,
                    row_h,
                    fill=t["nav_selected"] if is_sel else (t["list_alt_bg"] if idx % 2 == 1 else t["table_bg"]),
                    stroke=t["nav_selected_border"] if is_sel else None,
                    stroke_width=1.0 if is_sel else 0.0,
                    radius=4.0,
                ),
                Text(
                    f"MOS Row {idx} Label",
                    res_x + 420.0,
                    ry_row + 8,
                    rlabel,
                    font_size=10.5,
                    color=t["text_title"] if is_sel else t["text_primary"],
                    font_weight="SemiBold" if is_sel else "Regular",
                    width=res_w - 434.0,
                ),
            ]
        )

    # Discogs attribution link + exact 3 buttons (studio_shell.slint:1178-1196)
    mos_card.children.extend(
        [
            Text(
                "MOS Discogs Link",
                12,
                215,
                "Data provided by Discogs.",
                font_size=11.0,
                color=t["link"],
                font_weight="SemiBold",
                width=220,
            ),
            make_rect_button("MOS Search Btn", 12, 236, 112, 28, "Search", t, font_size=11.0),
            make_rect_button("MOS Apply Btn", 132, 236, 134, 28, "Apply selected", t, link_to="07-metadata-editor", font_size=11.0),
            make_rect_button("MOS Close Btn", 274, 236, 126, 28, "Close search", t, link_to="07-metadata-editor", font_size=11.0),
            # Exact provider ComboBox OPEN (verbatim model from studio_shell.slint:1144), rendered last on top
            make_open_dropdown_menu(
                "MOS Provider Dropdown",
                12,
                75,
                408,
                [
                    "MusicBrainz + Cover Art Archive",
                    "iTunes",
                    "Discogs (personal token)",
                ],
                selected_index=0,
                dark=True,
                height=25.0,
                row_height=26.0,
                font_size=11.5,
                link_to="07-metadata-editor",
                item_links=["07-metadata-editor", "07-metadata-editor", "07-metadata-editor"],
            ),
        ]
    )
    artboard.children.append(mos_card)
    return artboard


# ---------------------------------------------------------------------------
# 3. Optical, CD Ripper, Conversion, Developer, Search & Release Notes (1600 x 1020)
# ---------------------------------------------------------------------------

def _build_desktop_dropdown_menus_1() -> Artboard:
    t = DARK_THEME
    w, h = 1600.0, 1020.0
    children: list[Any] = [
        *_backdrop_layers(w, h, t, opacity=0.26, blur_px=12.0),
        _solid_header(
            w,
            "Desktop Dropdown Menus — Optical, Conversion, Developer & Search",
            "Exact verbatim studio_shell.slint ComboBox model arrays (15 total ComboBoxes verified across apps/studio/slint/*.slint; zero backdrop blur)",
            t,
            nav_buttons=[
                ("CD Ripper", "04-cd-ripper", "cd_ripper", False),
                ("Single Track", "05-single-track", "single_track", False),
                ("Developer (idx 8)", "11b-settings-developer", "settings", False),
                ("Menus Part 2 ->", "07d-desktop-dropdown-menus-2", "settings", True),
            ],
        ),
    ]

    pad = 28.0
    gap = 18.0
    col_w = (w - pad * 2.0 - gap * 3.0) / 4.0

    # Row 1: Optical drive, CD read mode, Output format, Compression profile (.7ZLAF)
    row1_y = 86.0
    row1_h = 308.0
    row1_specs = [
        (
            "Optical drive",
            "L2346 / L2718",
            "CD playback & CD ripper · root.optical-drives",
            [
                "No optical drive",
                "D:\\ PIONEER BD-RW BDR-212V",
                "E:\\ HL-DT-ST DVDRAM GH24NSC0",
            ],
            0,
            "Default fallback is \"No optical drive\"\n(studio_shell.slint:1449). Populated dynamically\nby optical drive enumeration + Refresh.",
        ),
        (
            "CD read mode",
            "L2731",
            "CD ripper · verbatim model array",
            [
                "Secure (re-read & verify sectors)",
                "Fast / Burst (single pass, unverified)",
            ],
            0,
            "Exact verbatim strings from\nstudio_shell.slint:2732.",
        ),
        (
            "Output format",
            "L2746",
            "CD ripper · verbatim model array",
            [
                "WAV (uncompressed PCM)",
                ".7ZLAF (lossless compressed)",
                "Both (WAV + .7ZLAF)",
            ],
            1,
            "Exact verbatim strings from\nstudio_shell.slint:2747.",
        ),
        (
            "Compression profile (.7ZLAF)",
            "L2761",
            "CD ripper · verbatim model array",
            [
                "Fast",
                "Aggressive",
                "Insane",
            ],
            1,
            "Enabled when output format != WAV and\nroot.cd-profile-selectable is true\n(studio_shell.slint:2762-2764).",
        ),
    ]
    for i, (title, tag, sub, items, sel_idx, note) in enumerate(row1_specs):
        cx = pad + i * (col_w + gap)
        children.append(_menu_card_shell(f"M1 Card {i}", cx, row1_y, col_w, row1_h, title, tag, t, link_to="04-cd-ripper"))
        children.append(Text(f"M1 Sub {i}", cx + 14, row1_y + 44, sub, font_size=10.0, color=t["text_muted"], width=col_w - 28))
        children.append(
            make_open_dropdown_menu(
                f"M1 Open {i}",
                cx + 14,
                row1_y + 66,
                col_w - 28,
                items,
                selected_index=sel_idx,
                dark=True,
                row_height=28.0,
                font_size=11.0,
                item_links=["04-cd-ripper"] * len(items),
            )
        )
        children.append(Text(f"M1 Note {i}", cx + 14, row1_y + row1_h - 62, note, font_size=10.0, color=t["text_muted"], width=col_w - 28, line_height=14.0))

    # Row 2: Encoder Backend, Settings > Developer (index 8) V7 pair, ManualSearchPanel provider, What's New filter
    row2_y = row1_y + row1_h + 20.0
    row2_h = 550.0

    # Card 5: Settings > Conversion — Encoder Backend (exact Slint studio_shell.slint:1622-1628 / zlaf_core.h:48-52)
    c5x = pad
    children.append(_menu_card_shell("M2 Card 0", c5x, row2_y, col_w, row2_h, "Encoder Backend", "L1622 / L4281", t, link_to=PREVIOUS_ARTBOARD))
    children.append(Text("M2 Sub 0", c5x + 14, row2_y + 44, "Settings > Conversion (index 3) · encoder-backend-labels", font_size=10.0, color=t["text_muted"], width=col_w - 28))
    encoder_items = [
        "V6 - Standard (8 Threads mode)",
        "V6 - Potato (1 Thread Mode)",
        "V6 - High (1/2 CPU Mode)",
        "V6 - Experimental (ALL THE THREADS)",
        "Standard v5 (multi-core)",
    ]
    children.append(
        make_open_dropdown_menu(
            "M2 Open 0",
            c5x + 14,
            row2_y + 68,
            col_w - 28,
            encoder_items,
            selected_index=0,
            dark=True,
            row_height=30.0,
            font_size=10.8,
            item_links=[PREVIOUS_ARTBOARD] * len(encoder_items),
        )
    )
    children.append(
        Text(
            "M2 Note 0",
            c5x + 14,
            row2_y + 276,
            "Exact verbatim 5 strings from\nstudio_shell.slint:1622-1628 & zlaf_core.h:48-52.\n\n"
            "Note on MSI installer discrepancy:\npackaging/windows/installer_ui.wxs:83 labels\nclassic as \"Classic sequential v5 encoder\".\n\n"
            "Equalizer note:\nMusic player Equalizer (studio_shell.slint:2484)\nhas NO ComboBox — only a \"Flat\" reset button.",
            font_size=10.0,
            color=t["text_muted"],
            width=col_w - 28,
            line_height=14.0,
        )
    )

    # Card 6: Settings > Developer (index 8) — V7 chunk duration + V7 decode workers
    c6x = pad + (col_w + gap)
    children.append(_menu_card_shell("M2 Card 1", c6x, row2_y, col_w, row2_h, "Settings > Developer (idx 8)", "L4437 / L4457", t, link_to=PREVIOUS_ARTBOARD))
    children.append(Text("M2 Sub 1a", c6x + 14, row2_y + 44, "V7 chunk duration (L4437) · conditional tab idx 8", font_size=10.0, color=t["text_muted"], width=col_w - 28))
    v7_chunks = ["Auto (4 s)", "2 s", "4 s", "8 s"]
    children.append(
        make_open_dropdown_menu(
            "M2 Open 1a",
            c6x + 14,
            row2_y + 66,
            col_w - 28,
            v7_chunks,
            selected_index=0,
            dark=True,
            row_height=26.0,
            font_size=11.0,
            item_links=[PREVIOUS_ARTBOARD] * len(v7_chunks),
        )
    )
    children.append(Text("M2 Sub 1b", c6x + 14, row2_y + 226, "V7 decode workers (L4457) · always active for v7", font_size=10.0, color=t["text_muted"], width=col_w - 28))
    v7_workers = ["Auto (physical cores)", "1", "2", "4", "8"]
    children.append(
        make_open_dropdown_menu(
            "M2 Open 1b",
            c6x + 14,
            row2_y + 248,
            col_w - 28,
            v7_workers,
            selected_index=0,
            dark=True,
            row_height=26.0,
            font_size=11.0,
            item_links=[PREVIOUS_ARTBOARD] * len(v7_workers),
        )
    )
    children.append(
        Text(
            "M2 Note 1",
            c6x + 14,
            row2_y + 438,
            "Shown only when root.developer-mode-enabled\nis true (Settings > Developer, index 8).\nEnabled/disabled state tied to V7 encoders toggle.",
            font_size=10.0,
            color=t["text_muted"],
            width=col_w - 28,
            line_height=14.0,
        )
    )
    children.append(make_rect_button("M2 Open Dev", c6x + 14, row2_y + row2_h - 46, col_w - 28, 30, "Open Settings > Developer", t, link_to="11b-settings-developer", font_size=11.0))

    # Card 7: ManualSearchPanel provider ComboBox (L1143)
    c7x = pad + 2 * (col_w + gap)
    children.append(_menu_card_shell("M2 Card 2", c7x, row2_y, col_w, row2_h, "ManualSearchPanel provider", "L1143", t, link_to="07b-manual-online-search-menu"))
    children.append(Text("M2 Sub 2", c7x + 14, row2_y + 44, "Batch converter & Metadata · verbatim model", font_size=10.0, color=t["text_muted"], width=col_w - 28))
    providers = [
        "MusicBrainz + Cover Art Archive",
        "iTunes",
        "Discogs (personal token)",
    ]
    children.append(
        make_open_dropdown_menu(
            "M2 Open 2",
            c7x + 14,
            row2_y + 68,
            col_w - 28,
            providers,
            selected_index=0,
            dark=True,
            row_height=30.0,
            font_size=11.0,
            item_links=["07b-manual-online-search-menu"] * len(providers),
        )
    )
    children.append(
        Text(
            "M2 Note 2",
            c7x + 14,
            row2_y + 216,
            "Exact verbatim strings from\nstudio_shell.slint:1144.\n\n"
            "Queries metadata & cover art only;\naudio is never uploaded.\nDiscogs rows render the required\n\"Data provided by Discogs.\" link.",
            font_size=10.0,
            color=t["text_muted"],
            width=col_w - 28,
            line_height=14.5,
        )
    )
    children.append(make_rect_button("M2 Open MOS", c7x + 14, row2_y + row2_h - 46, col_w - 28, 30, "Open Manual Search (07b)", t, link_to="07b-manual-online-search-menu", font_size=11.0))

    # Card 8: What's New / Changelog filter (L4904) + ComboBox #15 cross-ref
    c8x = pad + 3 * (col_w + gap)
    children.append(_menu_card_shell("M2 Card 3", c8x, row2_y, col_w, row2_h, "What's New filter", "L4904", t, link_to=PREVIOUS_ARTBOARD))
    children.append(Text("M2 Sub 3", c8x + 14, row2_y + 44, "Full change log dialog · verbatim model", font_size=10.0, color=t["text_muted"], width=col_w - 28))
    changelog_filters = [
        "All releases",
        "Studio C++ builds",
        "Classic player history",
    ]
    children.append(
        make_open_dropdown_menu(
            "M2 Open 3",
            c8x + 14,
            row2_y + 68,
            col_w - 28,
            changelog_filters,
            selected_index=0,
            dark=True,
            row_height=30.0,
            font_size=11.0,
            item_links=[PREVIOUS_ARTBOARD] * len(changelog_filters),
        )
    )
    children.append(
        Rect(
            "M2 Count Well",
            c8x + 14,
            row2_y + 220,
            col_w - 28,
            196,
            fill=t["input_bg"],
            stroke=t["steel_border"],
            stroke_width=1.0,
            radius=4.0,
        )
    )
    children.append(
        Text(
            "M2 Count Text",
            c8x + 26,
            row2_y + 232,
            "Verified Slint ComboBox Inventory\n"
            "apps/studio/slint/*.slint = 15 total\n"
            "• This sheet (07c): 10 widgets\n"
            "  L1143, L2346, L2718, L2731,\n"
            "  L2746, L2761, L4281, L4437,\n"
            "  L4457, L4904 (L2346/2718 paired)\n"
            "• Part 2 (07d): 5 widgets\n"
            "  L3989, L4013, L4140, L4185,\n"
            "  L4966 (Licence doc selector)\n"
            "• Equalizer: 0 ComboBoxes (Flat btn)",
            font_size=10.2,
            color=t["accent"],
            font_family="Consolas",
            width=col_w - 52,
            line_height=15.0,
        )
    )
    children.append(make_rect_button("M2 Open Clog", c8x + 14, row2_y + row2_h - 46, col_w - 28, 30, "Open What's New (21b)", t, link_to="21b-changelog-dialog", font_size=11.0))

    # Footer bar
    children.extend(
        [
            Rect("M1 Footer BG", 0, h - 38, w, 38, fill=t["notice_bg"], fill_alpha=1.0, stroke=t["panel_border"], stroke_width=1.0),
            Text(
                "M1 Footer Text",
                28,
                h - 25,
                "Verified exact ComboBox count: 15 across apps/studio/slint/*.slint (all in studio_shell.slint)  ·  Equalizer has NO ComboBox (\"Flat\" button only)  ·  0 native Background Blurs",
                font_size=10.8,
                color=t["text_muted"],
                width=w - 56,
            ),
        ]
    )

    return Artboard(
        slug="07c-desktop-dropdown-menus-1",
        name="Desktop Menus — Optical, Conversion, Developer & Search ComboBoxes",
        width=w,
        height=h,
        fill=t["window_bg"],
        children=children,
        category="02b - Desktop Menus & Popups",
    )


# ---------------------------------------------------------------------------
# 4. Appearance, Playback, Info Popups, File Filters & SMTC/MPRIS2 (1600 x 1020)
# ---------------------------------------------------------------------------

def _build_desktop_dropdown_menus_2() -> Artboard:
    t = DARK_THEME
    w, h = 1600.0, 1020.0
    children: list[Any] = [
        *_backdrop_layers(w, h, t, opacity=0.26, blur_px=12.0),
        _solid_header(
            w,
            "Desktop Menus — Appearance, Playback, File Filters & MPRIS2",
            "Exact verbatim studio_shell.slint & C++ bridge strings (zlaf_slint_bridge.cpp, zlaf_slint_main.cpp, linux_mpris.cpp) · zero backdrop blur",
            t,
            nav_buttons=[
                ("<- Menus Part 1", "07c-desktop-dropdown-menus-1", "cd_ripper", False),
                ("Music Player", "01-music-player-dark", "music_player", True),
            ],
        ),
    ]

    pad = 28.0
    gap = 18.0
    col_w = (w - pad * 2.0 - gap * 3.0) / 4.0

    # Row 1: Colour theme, UI Scale, Audio output device, ReplayGain 2.0 mode
    row1_y = 86.0
    row1_h = 306.0
    row1_specs = [
        (
            "Colour theme",
            "L3989",
            "Settings > Appearance (index 0)",
            ["Dark", "Light"],
            0,
            "Verbatim model from studio_shell.slint:3990.\nDark -> 01-music-player-dark\nLight -> 02-music-player-light",
        ),
        (
            "UI Scale",
            "L4013",
            "Settings > Appearance (index 0)",
            ["Auto", "100%", "125%", "150%", "175%", "200%"],
            0,
            "\"Logical px x factor; Auto follows OS scale-factor.\"\n(studio_shell.slint:4014-4015)",
        ),
        (
            "Audio output device",
            "L4140",
            "Settings > Playback (index 1)",
            [
                "System Default (Shared)",
                "<Device> (<Host API>) [bit-perfect]",
                "Unavailable: <saved_key>",
            ],
            1,
            "Status formats (zlaf_qt_media / studio_player.cpp):\n"
            "Shared: <Hz> -> <dev> (OS mixer active; not bit-perfect)\n"
            "Exclusive (bit-perfect): <Hz> / <bit> -> <dev>\n"
            "No shared fallback on exclusive endpoints.",
        ),
        (
            "ReplayGain 2.0 mode",
            "L4185",
            "Settings > Playback (index 1)",
            ["Off", "Auto (Album / Track)", "Track", "Album"],
            1,
            "ITU-R BS.1770-4 / -18 LUFS (L4181).\nPaired checkbox:\n\"4x True-Peak Limiter (-0.3 dBFS)\" (L4193).",
        ),
    ]
    row3_card_owners = ["08-settings-appearance", PREVIOUS_ARTBOARD, PREVIOUS_ARTBOARD, PREVIOUS_ARTBOARD]
    row3_item_links = [
        ["01-music-player-dark", "02-music-player-light"],
        [PREVIOUS_ARTBOARD] * 6,
        [PREVIOUS_ARTBOARD] * 3,
        [PREVIOUS_ARTBOARD] * 4,
    ]
    for i, (title, tag, sub, items, sel_idx, note) in enumerate(row1_specs):
        cx = pad + i * (col_w + gap)
        children.append(_menu_card_shell(f"M3 Card {i}", cx, row1_y, col_w, row1_h, title, tag, t, link_to=row3_card_owners[i]))
        children.append(Text(f"M3 Sub {i}", cx + 14, row1_y + 42, sub, font_size=10.0, color=t["text_muted"], width=col_w - 28))
        children.append(
            make_open_dropdown_menu(
                f"M3 Open {i}",
                cx + 14,
                row1_y + 62,
                col_w - 28,
                items,
                selected_index=sel_idx,
                dark=True,
                row_height=25.0,
                font_size=10.8,
                item_links=row3_item_links[i],
            )
        )
        note_y = row1_y + row1_h - (66.0 if i == 2 else (42.0 if i == 1 else 52.0))
        children.append(Text(f"M3 Note {i}", cx + 14, note_y, note, font_size=9.6 if i == 2 else 10.0, color=t["text_muted"], width=col_w - 28, line_height=13.5))

    # Row 2: Compact TopTab + Scrubber | Pinned SettingInfoIcon Popups + Licence doc selector (L4966)
    row2_y = row1_y + row1_h + 18.0
    row2_h = 266.0
    half_w = (w - pad * 2.0 - gap) / 2.0

    # Left half: Compact TopTab strip + AlbumTrackScrubber hover & drag bubbles (zero blur)
    children.append(_menu_card_shell("M4 Scrubber Card", pad, row2_y, half_w, row2_h, "Compact TopTab Bar & AlbumTrackScrubber Popups", "album_scrubber", t, link_to="01-music-player-dark"))
    tab_x = pad + 14.0
    tab_y = row2_y + 46.0
    children.append(
        Rect("M4 Tab Bar BG", tab_x, tab_y, half_w - 28, 34, fill=t["toolbar_bg"], fill_alpha=1.0, stroke=t["toolbar_border"], stroke_width=1.0, radius=4.0)
    )
    tx = tab_x + 6.0
    for idx_t, (tlbl, active) in enumerate([("Player", True), ("Queue", False), ("CD ripper", False), ("Single track", False), ("Batch converter", False), ("Metadata", False)]):
        tw = max(62.0, len(tlbl) * 6.5 + 18.0)
        children.append(
            Rect(
                f"M4 Tab {idx_t} BG",
                tx,
                tab_y + 4,
                tw,
                26,
                fill=button_gloss_gradient(t, "active") if active else None,
                stroke=t["refraction_border"] if active else None,
                stroke_width=1.0 if active else 0.0,
                radius=4.0,
            )
        )
        children.append(
            Text(
                f"M4 Tab {idx_t} Lbl",
                tx + 4,
                tab_y + 10,
                tlbl,
                font_size=10.8,
                color=t["text_primary"] if active else t["text_muted"],
                font_weight="Bold" if active else "Regular",
                align="center",
                width=tw - 8,
            )
        )
        tx += tw + 4.0

    children.append(Text("M4 Scrub Hover Lbl", pad + 14, row2_y + 92, "Chapter Hover Jump Bubble (pointer over tick):", font_size=10.5, color=t["accent"], width=half_w - 28))
    children.append(
        make_album_scrubber(
            "M4 Scrubber Hover",
            pad + 14,
            row2_y + 116,
            half_w - 28,
            t,
            value_norm=0.27,
            is_album_container=True,
            album_mode=True,
            active_track=3,
            total_tracks=8,
            show_hover_bubble=True,
            hover_index=3,
        )
    )
    children.append(Text("M4 Scrub Drag Lbl", pad + 14, row2_y + 186, "Active Scrub Drag Bubble (solid dialog_bg, zero backdrop blur):", font_size=10.5, color=t["eq_amber"], width=half_w - 28))
    children.append(Rect("M4 Drag Rail", pad + 22, row2_y + 234, half_w - 44, 6, fill=t["input_bg"], stroke=t["panel_border"], stroke_width=1.0, radius=3.0))
    children.append(Rect("M4 Drag Fill", pad + 22, row2_y + 234, (half_w - 44) * 0.52, 6, fill=t["eq_amber"], radius=3.0))
    drag_thumb_x = pad + 22 + (half_w - 44) * 0.52
    children.append(Circle("M4 Drag Thumb", drag_thumb_x, row2_y + 237, 7.0, fill=t["transport_thumb"], stroke=t["eq_amber"], stroke_width=1.6))
    bubble_w = 248.0
    children.append(
        Rect(
            "M4 Drag Bubble BG",
            drag_thumb_x - bubble_w / 2.0,
            row2_y + 204,
            bubble_w,
            24,
            fill=t["dialog_bg"],
            fill_alpha=1.0,
            stroke=t["eq_amber"],
            stroke_width=1.1,
            radius=4.0,
            shadow=soft_shadow(0.36, 8.0, 2.0),
            blur=None,
        )
    )
    children.append(
        Text(
            "M4 Drag Bubble Text",
            drag_thumb_x - bubble_w / 2.0 + 8,
            row2_y + 209,
            "3. Prism Contiguity  (0:10)  ·  DRAGGING",
            font_size=10.2,
            color=t["text_title"],
            font_weight="SemiBold",
            align="center",
            width=bubble_w - 16,
        )
    )

    # Right half: Opaque SettingInfoIcon Popups + Licence document ComboBox (#15, L4966)
    rx = pad + half_w + gap
    children.append(_menu_card_shell("M4 Popups Card", rx, row2_y, half_w, row2_h, "SettingInfoIcon Popups & Licence Selector", "L1391 / L4966", t, link_to=PREVIOUS_ARTBOARD))
    children.append(
        make_info_tooltip(
            "M4 Info Blur",
            rx + 14,
            row2_y + 46,
            half_w - 28,
            "Blurred album art background (appearance.blur)",
            "Show current track artwork in soft focus behind workspace pages and full-screen\nview while keeping dynamic colour theming.",
            t,
            height=64.0,
            pinned=True,
            blur=None,
        )
    )
    children.append(
        make_info_tooltip(
            "M4 Info Audio",
            rx + 14,
            row2_y + 118,
            half_w - 28,
            "Audio output device (playback.audio-output)",
            "Shared output is not bit-perfect. Bit-perfect requires explicit exclusive WASAPI /\ndirect ALSA hw access at the source rate; no shared or different-device fallback.",
            t,
            height=64.0,
            pinned=True,
            blur=None,
        )
    )
    children.append(Text("M4 License Lbl", rx + 14, row2_y + 200, "Licence document selector (#15, L4966):", font_size=10.5, color=t["text_muted"], width=260))
    children.append(
        make_input_box(
            "M4 License Box",
            rx + 280,
            row2_y + 194,
            half_w - 294,
            26,
            "7ZLAF Studio — MIT License (LICENSE)",
            theme=t,
            dropdown=True,
            font_size=10.3,
            link_to=PREVIOUS_ARTBOARD,
        )
    )
    children.append(
        Text(
            "M4 Pin Hint",
            rx + 14,
            row2_y + 232,
            "Default model: [\"7ZLAF Studio — MIT License (LICENSE)\"] (studio_shell.slint:1434). Hover opens tooltip; click/Enter/Space pins.",
            font_size=10.0,
            color=t["text_muted"],
            width=half_w - 28,
        )
    )

    # Row 3: Exact Native File Chooser Filter Strings | Windows SMTC / Linux MPRIS2 Flyout
    row3_y = row2_y + row2_h + 18.0
    row3_h = h - row3_y - 54.0

    children.append(_menu_card_shell("M5 Files Card", pad, row3_y, half_w, row3_h, "Native File Chooser Filters (C++ Bridge)", "zlaf_slint_bridge", t, link_to="03-play-queue"))
    filter_rows = [
        ("Audio & CUE files", "*.7zlaf;*.wav;*.wave;*.flac;*.mp3;*.m4a;*.aac;*.ogg;*.opus;*.aiff;*.aif;*.wv;*.ape;*.wma;*.caf;*.cue"),
        ("CUE sheets", "*.cue"),
        ("Images", "*.jpg;*.jpeg;*.png;*.webp;*.gif;*.bmp"),
        ("7ZLAF files", "*.7zlaf"),
        ("Playlists (.zlafpl, .m3u8)", "*.zlafpl;*.m3u8;*.m3u"),
        ("7ZLAF JSON playlist (.zlafpl)", "*.zlafpl"),
        ("M3U8 playlist (.m3u8)", "*.m3u8;*.m3u"),
        ("Extended M3U8 playlist (.m3u8)", "*.m3u8"),
        ("Log files", "*.log;*.txt  (All files: *.* Win32 / * POSIX)"),
    ]
    fy = row3_y + 44.0
    children.append(Rect("M5 Filter Well", pad + 14, fy, half_w - 28, row3_h - 86, fill=t["table_bg"], stroke=t["steel_border"], stroke_width=1.0, radius=4.0))
    for idx_f, (flbl, fpat) in enumerate(filter_rows):
        row_fy = fy + 4.0 + idx_f * 20.0
        if idx_f % 2 == 1:
            children.append(Rect(f"M5 FRow {idx_f}", pad + 16, row_fy, half_w - 32, 19, fill=t["list_alt_bg"], radius=2.0))
        children.append(Text(f"M5 FLbl {idx_f}", pad + 22, row_fy + 3, flbl, font_size=9.5, color=t["accent"], font_weight="SemiBold", width=212))
        children.append(Text(f"M5 FPat {idx_f}", pad + 236, row_fy + 3, fpat, font_size=9.0, color=t["text_primary"], font_family="Consolas", width=half_w - 258))
    children.append(
        Text(
            "M5 Portal Note",
            pad + 14,
            row3_y + row3_h - 32,
            "Exact labels from zlaf_slint_bridge.cpp:352-420, zlaf_slint_main.cpp:8546 & studio_track_readout.cpp:735-737. both_case_globs emits lower+upper pairs; Linux uses org.freedesktop.portal.FileChooser.",
            font_size=9.5,
            color=t["text_muted"],
            width=half_w - 28,
        )
    )

    # Right: Windows SMTC / Linux MPRIS2 Media Flyout (solid, zero backdrop blur)
    children.append(_menu_card_shell("M5 SMTC Card", rx, row3_y, half_w, row3_h, "Windows SMTC / Linux MPRIS2 Media Flyout", "linux_mpris.cpp", t, link_to="01-music-player-dark"))
    fly_x = rx + 20.0
    fly_y = row3_y + 46.0
    fly_w = half_w - 40.0
    fly_h = row3_h - 62.0
    children.extend(
        [
            Rect(
                "M5 Flyout Solid",
                fly_x,
                fly_y,
                fly_w,
                fly_h,
                fill="#132534",
                fill_alpha=1.0,
                stroke=t["accent"],
                stroke_width=1.1,
                radius=6.0,
                shadow=soft_shadow(0.42, 14.0, 4.0),
                blur=None,
            ),
            Line("M5 Flyout Sheen", fly_x + 10, fly_y + 1.0, fly_x + fly_w - 10, fly_y + 1.0, stroke=t["glass_highlight"], stroke_width=0.9, opacity=0.35),
            ImageRect(
                "M5 Flyout Cover",
                fly_x + 18,
                fly_y + 18,
                96,
                96,
                image_path=DEMO_COVER_ART_PATH,
                scale_behavior="cover",
                radius=4.0,
                stroke=t["panel_border"],
                stroke_width=1.0,
            ),
            make_badge(
                "M5 Flyout OS",
                fly_x + 130,
                fly_y + 18,
                286,
                19,
                "org.mpris.MediaPlayer2.zlaf_studio",
                t["accent_button_face"],
                t["accent"],
                t["accent_button_fg"],
                font_size=9.5,
                radius=4.0,
            ),
            Text("M5 Flyout Title", fly_x + 130, fly_y + 44, "03 - Prism Contiguity", font_size=16.0, color=t["text_title"], font_weight="Bold", width=fly_w - 300),
            Text("M5 Flyout Artist", fly_x + 130, fly_y + 68, "7ZLAF Studio Ensemble  ·  Lossless Horizons", font_size=11.5, color=t["text_muted"], width=fly_w - 300),
            Text("M5 Flyout Path", fly_x + 130, fly_y + 89, "/org/mpris/MediaPlayer2  ·  Identity: \"7ZLAF Studio\"", font_size=10.0, color=t["accent"], font_family="Consolas", width=fly_w - 300),
            make_transport_orb("M5 Flyout Prev", fly_x + fly_w - 134, fly_y + 64, 34, "prev", t, shell=True),
            make_transport_orb("M5 Flyout Play", fly_x + fly_w - 86, fly_y + 64, 44, "pause", t, accent=True, shell=True),
            make_transport_orb("M5 Flyout Next", fly_x + fly_w - 38, fly_y + 64, 34, "next", t, shell=True),
            make_progress_bar("M5 Flyout Progress", fly_x + 18, fly_y + 134, fly_w - 128, 7, 0.37, t),
            Text("M5 Flyout Time", fly_x + fly_w - 102, fly_y + 130, "0:10 / 0:27", font_size=10.5, color=t["text_primary"], font_family="Consolas", align="right", width=84),
            Text(
                "M5 Flyout Note",
                fly_x + 18,
                fly_y + 158,
                "Exact Linux D-Bus name: org.mpris.MediaPlayer2.zlaf_studio (linux_mpris.cpp:86; secondary instances append .instance<pid> at L818).\n"
                "Windows integrates via SMTC / taskbar thumbnail media controls.",
                font_size=10.0,
                color=t["text_muted"],
                width=fly_w - 36,
                line_height=14.0,
            ),
        ]
    )

    # Footer bar
    children.extend(
        [
            Rect("M2 Footer BG", 0, h - 38, w, 38, fill=t["notice_bg"], fill_alpha=1.0, stroke=t["panel_border"], stroke_width=1.0),
            Text(
                "M2 Footer Text",
                28,
                h - 25,
                "15 ComboBox widgets verified in apps/studio/slint/studio_shell.slint  ·  MPRIS2: org.mpris.MediaPlayer2.zlaf_studio  ·  0 native Background Blurs on menu cards",
                font_size=10.8,
                color=t["text_muted"],
                width=w - 56,
            ),
        ]
    )

    return Artboard(
        slug="07d-desktop-dropdown-menus-2",
        name="Desktop Menus — Appearance, Playback, File Filters & MPRIS2 Flyout",
        width=w,
        height=h,
        fill=t["window_bg"],
        children=children,
        category="02b - Desktop Menus & Popups",
    )


# ---------------------------------------------------------------------------
# Public Entry Point
# ---------------------------------------------------------------------------

def build_desktop_menu_artboards() -> list[Artboard]:
    """Return all 4 Desktop blur matrix, manual search & open menu artboards."""
    return [
        _build_blur_comparison_matrix(),
        _build_manual_online_search_menu(),
        _build_desktop_dropdown_menus_1(),
        _build_desktop_dropdown_menus_2(),
    ]
