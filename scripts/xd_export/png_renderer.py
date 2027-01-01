"""PNG preview and overview rasterizer for 7ZLAF Studio SVG & Adobe XD exports.

Uses `resvg_py` and `Pillow` (installed in `.venv`) to render:
  - `<out_dir>/<previews_subdir>/<stem>.png` for every `<out_dir>/<artboards_subdir>/*.svg`
  - `<out_dir>/<overview_png_name>` (~3200px wide overview canvas)
  - Optional update of `preview.png` (max 1024px) and `thumbnail.png` (max 512px)
    inside an existing `.xd` archive while preserving entry 0 `mimetype`
    (`ZIP_STORED`, `extra=b""`, exact ASCII bytes).
"""

from __future__ import annotations

import io
import json
from pathlib import Path as FilePath
import xml.etree.ElementTree as ET
from xml.sax.saxutils import quoteattr
import zipfile

from PIL import Image
import resvg_py

from .scene import (
    ACEHERCULES_LOGO_PATH,
    ANDROID_M3_LOGO_PATH,
    SLINT_BADGE_PATH,
    TENPANDABNM_LOGO_PATH,
)
from .xd_compiler import XD_MIMETYPE, _new_zipinfo

_REPO_ROOT = FilePath(__file__).resolve().parents[2]
_ANDROID_NS = "{http://schemas.android.com/apk/res/android}"


def _build_android_m3_logo_svg(xml_path: FilePath) -> str:
    root = ET.parse(xml_path).getroot()
    vw = float(root.attrib.get(f"{_ANDROID_NS}viewportWidth", "512"))
    vh = float(root.attrib.get(f"{_ANDROID_NS}viewportHeight", "512"))
    path_els: list[str] = []
    for el in root.iter():
        if not el.tag.endswith("path"):
            continue
        d = el.attrib.get(f"{_ANDROID_NS}pathData", "").strip()
        if not d:
            continue
        name = el.attrib.get(f"{_ANDROID_NS}name", "")
        if name == "primary":
            fill = "#bac3ff"
        elif name == "detail":
            fill = "#e3e1e9"
        else:
            fill = el.attrib.get(f"{_ANDROID_NS}fillColor", "#bac3ff")
        fill_alpha = el.attrib.get(f"{_ANDROID_NS}fillAlpha")
        fill_type = (el.attrib.get(f"{_ANDROID_NS}fillType") or "").lower()
        attrs = [f'd={quoteattr(d)}', f'fill="{fill}"']
        if fill_alpha is not None:
            attrs.append(f'fill-opacity="{float(fill_alpha):.4g}"')
        if fill_type in ("evenodd", "even_odd"):
            attrs.append('fill-rule="evenodd"')
        path_els.append(f"  <path {' '.join(attrs)}/>")
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {vw:g} {vh:g}" '
        f'width="512" height="512">\n'
        + "\n".join(path_els)
        + "\n</svg>\n"
    )


def _build_slint_badge_svg() -> str:
    # Matches AboutSlint in docs/screenshots/slint-win11-about.png:
    # white #f4f8fc rounded-14 card at top y=0..124, royal-blue diamond-S mark,
    # dark "slint" wordmark, "#MadeWithSlint" subtitle, and muted light version/URL below.
    return (
        '<svg xmlns="http://www.w3.org/2000/svg" width="400" height="192" viewBox="0 0 400 192">\n'
        '  <rect x="0" y="0" width="400" height="124" rx="14" ry="14" fill="#f4f8fc"/>\n'
        '  <g transform="translate(80,22)">\n'
        '    <path d="M40 2 L74 28 L55 41 L39 29 L21 41 L4 29 Z" fill="#2379f4"/>\n'
        '    <path d="M36 78 L2 52 L21 39 L37 51 L55 39 L72 51 Z" fill="#1d5fd6"/>\n'
        '    <path d="M21 41 L39 29 L55 39 L37 51 Z" fill="#63a4ff" fill-opacity="0.92"/>\n'
        '  </g>\n'
        '  <text x="174" y="68" font-family="Segoe UI" font-size="50" font-weight="700" '
        'letter-spacing="-1" fill="#101828">slint</text>\n'
        '  <text x="176" y="96" font-family="Segoe UI" font-size="20" font-weight="600" '
        'fill="#334155">#MadeWithSlint</text>\n'
        '  <text x="200" y="156" font-family="Segoe UI" font-size="20" font-weight="400" '
        'text-anchor="middle" fill="#b8cedc">Version 1.19.1</text>\n'
        '  <text x="200" y="182" font-family="Segoe UI" font-size="18" font-weight="400" '
        'text-anchor="middle" fill="#9fb9c9">https://slint.dev/</text>\n'
        '</svg>\n'
    )


def ensure_brand_assets() -> dict[str, str]:
    """Deterministically generate RGBA PNG brand/logo assets under exports/adobe-xd/assets/."""
    assets_dir = _REPO_ROOT / "exports" / "adobe-xd" / "assets"
    assets_dir.mkdir(parents=True, exist_ok=True)

    outputs: dict[str, str] = {}

    ten_svg = _REPO_ROOT / "assets" / "brand" / "tenpandabnm-logo.svg"
    ten_png = _REPO_ROOT / TENPANDABNM_LOGO_PATH
    ten_png.write_bytes(
        resvg_py.svg_to_bytes(svg_path=str(ten_svg), width=256, height=256)
    )
    outputs["tenpandabnm"] = str(ten_png)

    ace_svg = _REPO_ROOT / "assets" / "brand" / "acehercules-logo.svg"
    ace_png = _REPO_ROOT / ACEHERCULES_LOGO_PATH
    ace_png.write_bytes(
        resvg_py.svg_to_bytes(svg_path=str(ace_svg), width=256, height=256)
    )
    outputs["acehercules"] = str(ace_png)

    android_xml = _REPO_ROOT / "android" / "app" / "src" / "main" / "res" / "drawable" / "player_logo_vector.xml"
    android_png = _REPO_ROOT / ANDROID_M3_LOGO_PATH
    android_svg = _build_android_m3_logo_svg(android_xml)
    android_png.write_bytes(
        resvg_py.svg_to_bytes(svg_string=android_svg, width=512, height=512)
    )
    outputs["android_m3"] = str(android_png)

    slint_png = _REPO_ROOT / SLINT_BADGE_PATH
    slint_png.write_bytes(
        resvg_py.svg_to_bytes(
            svg_string=_build_slint_badge_svg(),
            width=400,
            height=192,
            sans_serif_family="Segoe UI",
        )
    )
    outputs["slint_badge"] = str(slint_png)

    return outputs


def _fit_resize(img: Image.Image, max_dim: int) -> Image.Image:
    w, h = img.size
    if w <= max_dim and h <= max_dim:
        return img
    scale = max_dim / max(w, h)
    nw = max(1, int(round(w * scale)))
    nh = max(1, int(round(h * scale)))
    return img.resize((nw, nh), Image.Resampling.LANCZOS)


def _img_to_png_bytes(img: Image.Image) -> bytes:
    buf = io.BytesIO()
    img.save(buf, format="PNG", optimize=True)
    return buf.getvalue()


def _update_xd_renditions(
    xd_file: FilePath,
    preview_bytes: bytes,
    preview_size: tuple[int, int],
    thumb_bytes: bytes,
    thumb_size: tuple[int, int],
) -> None:
    """Replace preview.png & thumbnail.png inside an .xd archive preserving UCF invariants."""
    tmp_path = xd_file.with_suffix(".xd.tmp")
    with zipfile.ZipFile(xd_file, "r") as zin:
        entries: list[tuple[zipfile.ZipInfo, bytes]] = []
        for zi in zin.infolist():
            data = zin.read(zi.filename)
            if zi.filename == "manifest":
                manifest = json.loads(data.decode("utf-8"))
                for comp in manifest.get("components", []):
                    path = comp.get("path")
                    if path == "preview.png":
                        comp["width"], comp["height"] = preview_size
                    elif path == "thumbnail.png":
                        comp["width"], comp["height"] = thumb_size
                data = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
            elif zi.filename == "preview.png":
                data = preview_bytes
            elif zi.filename == "thumbnail.png":
                data = thumb_bytes
            entries.append((zi, data))

    with zipfile.ZipFile(tmp_path, mode="w", allowZip64=False) as zout:
        mi = zipfile.ZipInfo(filename="mimetype", date_time=(2026, 1, 1, 0, 0, 0))
        mi.compress_type = zipfile.ZIP_STORED
        mi.create_system = 0
        mi.external_attr = 0
        mi.extra = b""
        mi.flag_bits = 0
        zout.writestr(mi, XD_MIMETYPE, compress_type=zipfile.ZIP_STORED)

        for zi, data in entries:
            if zi.filename == "mimetype":
                continue
            ct = (
                zipfile.ZIP_STORED
                if (
                    zi.filename in ("thumbnail.png", "preview.png", "META-INF/metadata.xml")
                    or (zi.filename.startswith("resources/") and not zi.filename.endswith(".agc"))
                )
                else zipfile.ZIP_DEFLATED
            )
            zout.writestr(_new_zipinfo(zi.filename, ct), data)

    tmp_path.replace(xd_file)


def render_png_previews(
    out_dir: str | FilePath,
    xd_path: str | FilePath | None = None,
    overview_svg_name: str = "7ZLAF-Studio-All-Artboards.svg",
    overview_png_name: str = "7ZLAF-Studio-All-Artboards.png",
    artboards_subdir: str = "svg-artboards",
    previews_subdir: str = "png-previews",
    preview_slug: str | None = None,
) -> dict:
    """Rasterize exported SVG artboards and master overview into PNGs."""
    root = FilePath(out_dir)
    svg_dir = root / artboards_subdir
    png_dir = root / previews_subdir
    png_dir.mkdir(parents=True, exist_ok=True)
    for stale in png_dir.glob("*.png"):
        stale.unlink()

    svg_files = sorted(svg_dir.glob("*.svg"))
    rendered_paths: list[str] = []
    hero_png_path: FilePath | None = None

    for svg_file in svg_files:
        png_bytes = resvg_py.svg_to_bytes(
            svg_path=str(svg_file),
            sans_serif_family="Segoe UI",
            monospace_family="Consolas",
        )
        out_png = png_dir / f"{svg_file.stem}.png"
        out_png.write_bytes(png_bytes)
        rendered_paths.append(str(out_png))
        if preview_slug and preview_slug in svg_file.stem:
            hero_png_path = out_png
        elif hero_png_path is None and (
            "01-music-player-dark" in svg_file.stem
            or "a01-android-now-playing-m3" in svg_file.stem
        ):
            hero_png_path = out_png

    if hero_png_path is None and rendered_paths:
        hero_png_path = FilePath(rendered_paths[0])

    overview_svg = root / overview_svg_name
    overview_png = root / overview_png_name
    overview_size = (0, 0)
    if overview_svg.is_file():
        ov_bytes = resvg_py.svg_to_bytes(
            svg_path=str(overview_svg),
            width=3200,
            background="#0f1d26",
            sans_serif_family="Segoe UI",
            monospace_family="Consolas",
        )
        overview_png.write_bytes(ov_bytes)
        with Image.open(io.BytesIO(ov_bytes)) as ov_img:
            overview_size = ov_img.size

    updated_xd = False
    preview_size = (0, 0)
    thumb_size = (0, 0)
    if xd_path is not None and hero_png_path is not None and hero_png_path.is_file():
        xd_file = FilePath(xd_path)
        if xd_file.is_file():
            with Image.open(hero_png_path) as hero_img:
                hero_rgba = hero_img.convert("RGBA")
                preview_img = _fit_resize(hero_rgba, 1024)
                thumb_img = _fit_resize(hero_rgba, 512)
                preview_size = preview_img.size
                thumb_size = thumb_img.size
                preview_bytes = _img_to_png_bytes(preview_img)
                thumb_bytes = _img_to_png_bytes(thumb_img)
            _update_xd_renditions(xd_file, preview_bytes, preview_size, thumb_bytes, thumb_size)
            updated_xd = True

    return {
        "png_dir": str(png_dir),
        "count": len(rendered_paths),
        "rendered_files": rendered_paths,
        "overview_path": str(overview_png) if overview_png.is_file() else None,
        "overview_size": overview_size,
        "xd_updated": updated_xd,
        "preview_size": preview_size,
        "thumbnail_size": thumb_size,
    }
