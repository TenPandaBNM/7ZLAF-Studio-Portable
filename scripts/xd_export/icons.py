"""SVG icon and brand mark loader for the 7ZLAF Studio Adobe XD & SVG exporter.

Extracts real vector geometry (<path>, <rect>, <circle>, <polyline>, <polygon>,
<line>) from:
  - assets/icons/svgrepo/*.svg
  - assets/icons/stop_square.svg
  - assets/brand/*.svg
  - aliases defined in apps/studio/slint/icons.slint
"""

from __future__ import annotations

from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path as FilePath
import re
import xml.etree.ElementTree as ET

from .scene import Circle, Group, Line, Path, Rect

_REPO_ROOT = FilePath(__file__).resolve().parents[2]
_SVGREPO_DIR = _REPO_ROOT / "assets" / "icons" / "svgrepo"
_ICONS_DIR = _REPO_ROOT / "assets" / "icons"
_BRAND_DIR = _REPO_ROOT / "assets" / "brand"
_SLINT_ICONS = _REPO_ROOT / "apps" / "studio" / "slint" / "icons.slint"


@dataclass(frozen=True)
class _ParsedShape:
    kind: str
    attrs: dict[str, str | float | bool | None]


@dataclass(frozen=True)
class _ParsedSvg:
    name: str
    viewbox_x: float
    viewbox_y: float
    viewbox_w: float
    viewbox_h: float
    shapes: tuple[_ParsedShape, ...]
    is_brand: bool = False


def _local_tag(tag: str) -> str:
    return tag.rsplit("}", 1)[-1] if "}" in tag else tag


def _parse_float(raw: str | None, default: float = 0.0) -> float:
    if raw is None:
        return default
    cleaned = raw.strip().replace("px", "").replace("pt", "")
    if not cleaned:
        return default
    try:
        return float(cleaned)
    except ValueError:
        return default


def _normalize_hex(color: str | None) -> str | None:
    if color is None:
        return None
    val = color.strip()
    if not val or val.lower() in ("none", "transparent"):
        return None
    if val.lower() == "currentcolor":
        return "currentColor"
    if val.startswith("#"):
        hex_part = val[1:]
        if len(hex_part) == 3:
            return "#" + "".join(c * 2 for c in hex_part).lower()
        if len(hex_part) == 6:
            return "#" + hex_part.lower()
        if len(hex_part) == 8:
            return "#" + hex_part[:6].lower()
    named = {
        "black": "#000000",
        "white": "#ffffff",
        "red": "#ff0000",
        "green": "#008000",
        "blue": "#0000ff",
    }
    return named.get(val.lower(), val)


def _points_to_path_d(raw_points: str, closed: bool) -> str:
    nums = [float(n) for n in re.findall(r"[-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?", raw_points)]
    if len(nums) < 4:
        return ""
    pairs = [(nums[i], nums[i + 1]) for i in range(0, len(nums) - 1, 2)]
    cmds = [f"M{pairs[0][0]:g} {pairs[0][1]:g}"]
    for px, py in pairs[1:]:
        cmds.append(f"L{px:g} {py:g}")
    if closed:
        cmds.append("Z")
    return " ".join(cmds)


def _parse_style_attr(style_str: str | None) -> dict[str, str]:
    out: dict[str, str] = {}
    if not style_str:
        return out
    for part in style_str.split(";"):
        if ":" in part:
            k, v = part.split(":", 1)
            out[k.strip().lower()] = v.strip()
    return out


def _effective_attr(
    el: ET.Element,
    style: dict[str, str],
    key: str,
    inherited: str | None,
) -> str | None:
    if key in style:
        return style[key]
    if key in el.attrib:
        return el.attrib[key]
    return inherited


def _parse_viewbox(root: ET.Element) -> tuple[float, float, float, float]:
    vb = root.attrib.get("viewBox")
    if vb:
        parts = [float(x) for x in re.split(r"[\s,]+", vb.strip()) if x]
        if len(parts) == 4 and parts[2] > 0 and parts[3] > 0:
            return parts[0], parts[1], parts[2], parts[3]
    w = _parse_float(root.attrib.get("width"), 32.0)
    h = _parse_float(root.attrib.get("height"), 32.0)
    return 0.0, 0.0, (w if w > 0 else 32.0), (h if h > 0 else 32.0)


def _parse_svg_file(name: str, path: FilePath, is_brand: bool = False) -> _ParsedSvg:
    root = ET.fromstring(path.read_text(encoding="utf-8"))
    vx, vy, vw, vh = _parse_viewbox(root)
    shapes: list[_ParsedShape] = []

    root_style = _parse_style_attr(root.attrib.get("style"))
    root_fill = root_style.get("fill", root.attrib.get("fill", "currentColor" if not is_brand else "#000000"))
    root_stroke = root_style.get("stroke", root.attrib.get("stroke"))
    root_sw = root_style.get("stroke-width", root.attrib.get("stroke-width"))
    root_op = _parse_float(root_style.get("opacity", root.attrib.get("opacity")), 1.0)

    def walk(
        el: ET.Element,
        cur_fill: str | None,
        cur_stroke: str | None,
        cur_sw: str | None,
        cur_op: float,
    ) -> None:
        tag = _local_tag(el.tag)
        style = _parse_style_attr(el.attrib.get("style"))
        fill = _effective_attr(el, style, "fill", cur_fill)
        stroke = _effective_attr(el, style, "stroke", cur_stroke)
        sw = _effective_attr(el, style, "stroke-width", cur_sw)
        op = cur_op * _parse_float(style.get("opacity", el.attrib.get("opacity")), 1.0)

        if tag in ("svg", "g"):
            for child in list(el):
                walk(child, fill, stroke, sw, op)
            return

        if tag == "path":
            d = (el.attrib.get("d") or "").strip()
            if d:
                shapes.append(
                    _ParsedShape(
                        kind="path",
                        attrs={
                            "d": d,
                            "fill": _normalize_hex(fill),
                            "stroke": _normalize_hex(stroke),
                            "stroke_width": _parse_float(sw, 1.5),
                            "opacity": op,
                        },
                    )
                )
        elif tag == "rect":
            rx = _parse_float(el.attrib.get("rx"), 0.0)
            shapes.append(
                _ParsedShape(
                    kind="rect",
                    attrs={
                        "x": _parse_float(el.attrib.get("x"), 0.0),
                        "y": _parse_float(el.attrib.get("y"), 0.0),
                        "width": _parse_float(el.attrib.get("width"), 0.0),
                        "height": _parse_float(el.attrib.get("height"), 0.0),
                        "rx": rx,
                        "fill": _normalize_hex(fill),
                        "stroke": _normalize_hex(stroke),
                        "stroke_width": _parse_float(sw, 1.5),
                        "opacity": op,
                    },
                )
            )
        elif tag == "circle":
            shapes.append(
                _ParsedShape(
                    kind="circle",
                    attrs={
                        "cx": _parse_float(el.attrib.get("cx"), 0.0),
                        "cy": _parse_float(el.attrib.get("cy"), 0.0),
                        "r": _parse_float(el.attrib.get("r"), 0.0),
                        "fill": _normalize_hex(fill),
                        "stroke": _normalize_hex(stroke),
                        "stroke_width": _parse_float(sw, 1.5),
                        "opacity": op,
                    },
                )
            )
        elif tag == "line":
            shapes.append(
                _ParsedShape(
                    kind="line",
                    attrs={
                        "x1": _parse_float(el.attrib.get("x1"), 0.0),
                        "y1": _parse_float(el.attrib.get("y1"), 0.0),
                        "x2": _parse_float(el.attrib.get("x2"), 0.0),
                        "y2": _parse_float(el.attrib.get("y2"), 0.0),
                        "stroke": _normalize_hex(stroke or fill or "currentColor"),
                        "stroke_width": _parse_float(sw, 1.5),
                        "opacity": op,
                    },
                )
            )
        elif tag in ("polyline", "polygon"):
            d = _points_to_path_d(el.attrib.get("points", ""), closed=(tag == "polygon"))
            if d:
                shapes.append(
                    _ParsedShape(
                        kind="path",
                        attrs={
                            "d": d,
                            "fill": _normalize_hex(fill) if tag == "polygon" else None,
                            "stroke": _normalize_hex(stroke),
                            "stroke_width": _parse_float(sw, 1.5),
                            "opacity": op,
                        },
                    )
                )

    for child in list(root):
        walk(child, root_fill, root_stroke, root_sw, root_op)

    return _ParsedSvg(
        name=name,
        viewbox_x=vx,
        viewbox_y=vy,
        viewbox_w=vw,
        viewbox_h=vh,
        shapes=tuple(shapes),
        is_brand=is_brand,
    )


@lru_cache(maxsize=1)
def _load_registry() -> tuple[dict[str, FilePath], dict[str, str], set[str]]:
    files: dict[str, FilePath] = {}
    aliases: dict[str, str] = {}
    brand_keys: set[str] = set()

    if _SVGREPO_DIR.is_dir():
        for p in sorted(_SVGREPO_DIR.glob("*.svg")):
            key = p.stem.lower()
            files[key] = p
            hyphen = key.replace("_", "-")
            if hyphen != key:
                aliases[hyphen] = key

    stop_svg = _ICONS_DIR / "stop_square.svg"
    if stop_svg.is_file():
        files["stop_square"] = stop_svg
        aliases["stop-square"] = "stop_square"
        aliases["stop"] = "stop_square"

    if _BRAND_DIR.is_dir():
        for p in sorted(_BRAND_DIR.glob("*.svg")):
            key = p.stem.lower()
            files[key] = p
            brand_keys.add(key)
            under = key.replace("-", "_")
            if under != key:
                aliases[under] = key

    # Parse Slint icon declarations for authoritative aliases (e.g. disc -> cd_ripper).
    if _SLINT_ICONS.is_file():
        text = _SLINT_ICONS.read_text(encoding="utf-8")
        pattern = re.compile(
            r'out\s+property\s+<image>\s+([A-Za-z0-9_-]+)\s*:\s*@image-url\("([^"]+)"\)'
        )
        for prop_name, rel_url in pattern.findall(text):
            if not rel_url.lower().endswith(".svg"):
                continue
            target_path = (_SLINT_ICONS.parent / rel_url).resolve()
            if not target_path.is_file():
                continue
            canonical = target_path.stem.lower()
            if canonical not in files:
                files[canonical] = target_path
            if "brand" in target_path.parts:
                brand_keys.add(canonical)
            alias = prop_name.lower()
            if alias != canonical:
                aliases[alias] = canonical
            alias_under = alias.replace("-", "_")
            if alias_under != canonical:
                aliases[alias_under] = canonical

    # Helpful extra shorthand aliases.
    aliases.setdefault("cd-ripper", "cd_ripper")
    aliases.setdefault("cd", "cd_ripper")
    aliases.setdefault("batch-converter", "batch_converter")
    aliases.setdefault("queue", "play_queue")
    aliases.setdefault("single", "single_track")
    aliases.setdefault("mini", "mini_player")
    aliases.setdefault("actual-size", "actual_size")
    aliases.setdefault("eq", "equalizer")
    aliases.setdefault("tag", "metadata")
    aliases.setdefault("add", "plus")
    aliases.setdefault("delete", "trash")
    aliases.setdefault("repeat", "loop")
    aliases.setdefault("reload", "refresh")
    aliases.setdefault("warning", "info")
    aliases.setdefault("chevron-right", "next")
    aliases.setdefault("chevron-left", "prev")
    aliases.setdefault("player", "music_player")
    aliases.setdefault("network", "globe")
    aliases.setdefault("speed", "benchmark")
    aliases.setdefault("acehercules", "acehercules-logo")
    aliases.setdefault("tenpandabnm", "tenpandabnm-logo")

    return files, aliases, brand_keys


@lru_cache(maxsize=64)
def _get_parsed_svg(canonical_name: str) -> _ParsedSvg | None:
    files, _aliases, brand_keys = _load_registry()
    path = files.get(canonical_name)
    if path is None:
        return None
    return _parse_svg_file(canonical_name, path, is_brand=(canonical_name in brand_keys))


def list_icon_names() -> list[str]:
    """Return sorted list of canonical icon and brand SVG names available."""
    files, _aliases, _brand_keys = _load_registry()
    return sorted(files.keys())


def _resolve_icon_name(name: str) -> str | None:
    files, aliases, _brand_keys = _load_registry()
    key = name.strip().lower()
    if key in files:
        return key
    if key in aliases:
        target = aliases[key]
        if target in files:
            return target
    key_under = key.replace("-", "_")
    if key_under in files:
        return key_under
    if key_under in aliases and aliases[key_under] in files:
        return aliases[key_under]
    return None


def _resolve_paint(paint: str | None, fallback_color: str, is_brand: bool) -> str | None:
    if paint is None:
        return None
    if paint == "currentColor":
        return fallback_color
    if not is_brand and paint in ("#000000", "#ffffff", "#111111"):
        # Monochrome SVGRepo icons sometimes hard-code black; tint to requested color.
        return fallback_color
    return paint


def make_icon(
    name: str,
    x: float,
    y: float,
    size: float = 18.0,
    color: str = "#e4f0f7",
    opacity: float = 1.0,
) -> Group:
    """Build a scaled vector Group for the named 7ZLAF icon or brand mark."""
    canonical = _resolve_icon_name(name)
    if canonical is None:
        # Graceful fallback glyph: rounded frame + center diamond dot.
        inset = size * 0.14
        inner = size - inset * 2.0
        half = size / 2.0
        return Group(
            name=f"icon-{name}",
            x=x,
            y=y,
            opacity=opacity,
            children=[
                Rect(
                    name="fallback-frame",
                    x=inset,
                    y=inset,
                    width=inner,
                    height=inner,
                    fill=None,
                    stroke=color,
                    stroke_width=max(1.2, size * 0.08),
                    radius=max(2.0, size * 0.18),
                ),
                Circle(
                    name="fallback-dot",
                    cx=half,
                    cy=half,
                    r=max(1.4, size * 0.14),
                    fill=color,
                ),
            ],
        )

    parsed = _get_parsed_svg(canonical)
    if parsed is None or not parsed.shapes:
        return Group(name=f"icon-{canonical}", x=x, y=y, opacity=opacity, children=[])

    scale = min(size / parsed.viewbox_w, size / parsed.viewbox_h)
    draw_w = parsed.viewbox_w * scale
    draw_h = parsed.viewbox_h * scale
    off_x = (size - draw_w) / 2.0 - parsed.viewbox_x * scale
    off_y = (size - draw_h) / 2.0 - parsed.viewbox_y * scale

    children = []
    for idx, shape in enumerate(parsed.shapes):
        a = shape.attrs
        sh_op = float(a.get("opacity", 1.0))  # type: ignore[arg-type]
        if shape.kind == "path":
            fill = _resolve_paint(a.get("fill"), color, parsed.is_brand)  # type: ignore[arg-type]
            stroke = _resolve_paint(a.get("stroke"), color, parsed.is_brand)  # type: ignore[arg-type]
            if fill is None and stroke is None:
                fill = color
            sw = max(0.5, float(a.get("stroke_width", 1.5)) * scale)  # type: ignore[arg-type]
            children.append(
                Path(
                    name=f"{canonical}-p{idx}",
                    x=off_x,
                    y=off_y,
                    d=str(a["d"]),
                    width=draw_w,
                    height=draw_h,
                    viewbox_w=parsed.viewbox_w,
                    viewbox_h=parsed.viewbox_h,
                    fill=fill,
                    stroke=stroke,
                    stroke_width=sw,
                    opacity=sh_op,
                )
            )
        elif shape.kind == "rect":
            fill = _resolve_paint(a.get("fill"), color, parsed.is_brand)  # type: ignore[arg-type]
            stroke = _resolve_paint(a.get("stroke"), color, parsed.is_brand)  # type: ignore[arg-type]
            sw = max(0.5, float(a.get("stroke_width", 1.5)) * scale)  # type: ignore[arg-type]
            children.append(
                Rect(
                    name=f"{canonical}-r{idx}",
                    x=off_x + float(a["x"]) * scale,  # type: ignore[arg-type]
                    y=off_y + float(a["y"]) * scale,  # type: ignore[arg-type]
                    width=float(a["width"]) * scale,  # type: ignore[arg-type]
                    height=float(a["height"]) * scale,  # type: ignore[arg-type]
                    fill=fill,
                    stroke=stroke,
                    stroke_width=sw,
                    radius=float(a.get("rx", 0.0)) * scale,  # type: ignore[arg-type]
                    opacity=sh_op,
                )
            )
        elif shape.kind == "circle":
            fill = _resolve_paint(a.get("fill"), color, parsed.is_brand)  # type: ignore[arg-type]
            stroke = _resolve_paint(a.get("stroke"), color, parsed.is_brand)  # type: ignore[arg-type]
            sw = max(0.5, float(a.get("stroke_width", 1.5)) * scale)  # type: ignore[arg-type]
            children.append(
                Circle(
                    name=f"{canonical}-c{idx}",
                    cx=off_x + float(a["cx"]) * scale,  # type: ignore[arg-type]
                    cy=off_y + float(a["cy"]) * scale,  # type: ignore[arg-type]
                    r=float(a["r"]) * scale,  # type: ignore[arg-type]
                    fill=fill,
                    stroke=stroke,
                    stroke_width=sw,
                    opacity=sh_op,
                )
            )
        elif shape.kind == "line":
            stroke = _resolve_paint(a.get("stroke"), color, parsed.is_brand) or color  # type: ignore[arg-type]
            sw = max(0.5, float(a.get("stroke_width", 1.5)) * scale)  # type: ignore[arg-type]
            children.append(
                Line(
                    name=f"{canonical}-l{idx}",
                    x1=off_x + float(a["x1"]) * scale,  # type: ignore[arg-type]
                    y1=off_y + float(a["y1"]) * scale,  # type: ignore[arg-type]
                    x2=off_x + float(a["x2"]) * scale,  # type: ignore[arg-type]
                    y2=off_y + float(a["y2"]) * scale,  # type: ignore[arg-type]
                    stroke=stroke,
                    stroke_width=sw,
                    opacity=sh_op,
                )
            )

    return Group(
        name=f"icon-{canonical}",
        x=x,
        y=y,
        children=children,
        opacity=opacity,
    )
