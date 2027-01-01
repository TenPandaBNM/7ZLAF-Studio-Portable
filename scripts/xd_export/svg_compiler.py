"""SVG artboard and master pasteboard compiler for 7ZLAF Studio UI scenegraphs.

Supports embedded raster `ImageRect` artwork (base64 data URIs with rounded
clip paths), native Object Blur (`<feGaussianBlur>`), and frosted-glass
Background Blur (clipped blurred backdrop underlay + fillOpacity tint +
specular highlight edge).
"""

from __future__ import annotations

import base64
from pathlib import Path as FilePath
import re
from xml.sax.saxutils import escape, quoteattr

from .scene import (
    Artboard,
    Blur,
    Circle,
    Document,
    DropShadow,
    FillType,
    Group,
    ImageRect,
    Line,
    LinearGradient,
    Path,
    RadialGradient,
    Rect,
    Text,
)
from .xd_compiler import (
    _clamp01,
    _css_angle_to_endpoints,
    _finite,
    _num,
    color_to_hex,
    read_image_info,
    scale_svg_path_d,
)


def _safe_id(raw: str) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9_.:-]+", "-", (raw or "layer").strip()).strip("-")
    return cleaned or "layer"


def _rounded_rect_path_d(
    x: float, y: float, w: float, h: float, radii: tuple[float, float, float, float]
) -> str:
    tl, tr, br, bl = (max(0.0, min(float(r), w / 2.0, h / 2.0)) for r in radii)
    return (
        f"M{_num(x + tl)} {_num(y)} "
        f"H{_num(x + w - tr)} "
        f"Q{_num(x + w)} {_num(y)} {_num(x + w)} {_num(y + tr)} "
        f"V{_num(y + h - br)} "
        f"Q{_num(x + w)} {_num(y + h)} {_num(x + w - br)} {_num(y + h)} "
        f"H{_num(x + bl)} "
        f"Q{_num(x)} {_num(y + h)} {_num(x)} {_num(y + h - bl)} "
        f"V{_num(y + tl)} "
        f"Q{_num(x)} {_num(y)} {_num(x + tl)} {_num(y)} Z"
    )


def _preserve_aspect_ratio(scale_behavior: str) -> str:
    sb = (scale_behavior or "cover").lower()
    if sb in ("contain", "fit"):
        return "xMidYMid meet"
    if sb == "fill":
        return "none"
    return "xMidYMid slice"


def _shape_clip_geom(
    x: float, y: float, w: float, h: float, radius: float | tuple[float, float, float, float]
) -> str:
    if isinstance(radius, (tuple, list)) and len(radius) == 4:
        d = _rounded_rect_path_d(x, y, w, h, tuple(float(v) for v in radius))  # type: ignore[arg-type]
        return f'<path d="{d}"/>'
    rx = _num(max(0.0, _finite(radius if isinstance(radius, (int, float)) else 0.0)))
    rx_attr = f' rx="{rx}" ry="{rx}"' if rx > 0 else ""
    return f'<rect x="{_num(x)}" y="{_num(y)}" width="{_num(w)}" height="{_num(h)}"{rx_attr}/>'


class _SvgRenderer:
    def __init__(self) -> None:
        self.defs: list[str] = []
        self._def_cache: dict[str, str] = {}
        self._used_ids: dict[str, int] = {}
        self._image_uri_cache: dict[str, str] = {}
        self._active_backdrop: ImageRect | None = None

    def _unique_id(self, prefix: str) -> str:
        base = _safe_id(prefix)
        cnt = self._used_ids.get(base, 0) + 1
        self._used_ids[base] = cnt
        return base if cnt == 1 else f"{base}-{cnt}"

    def _image_data_uri(self, image_path: str) -> str:
        key = str(image_path)
        if key not in self._image_uri_cache:
            mime, raw_bytes, _w, _h, _fn = read_image_info(image_path)
            b64 = base64.b64encode(raw_bytes).decode("ascii")
            self._image_uri_cache[key] = f"data:{mime};base64,{b64}"
        return self._image_uri_cache[key]

    def _ensure_gradient(self, grad: LinearGradient | RadialGradient) -> str:
        if isinstance(grad, LinearGradient):
            key = f"lg:{_num(grad.angle_deg)}:" + ",".join(
                f"{_num(s.offset, 4)}:{color_to_hex(s.hex_color)}:{_num(s.alpha, 3)}"
                for s in grad.stops
            )
            if key in self._def_cache:
                return self._def_cache[key]
            gid = self._unique_id("grad-lin")
            x1, y1, x2, y2 = _css_angle_to_endpoints(grad.angle_deg)
            stops = "".join(
                f'<stop offset="{_num(max(0.0, min(1.0, s.offset)) * 100.0, 2)}%" '
                f'stop-color="{color_to_hex(s.hex_color)}" '
                + (
                    f'stop-opacity="{_num(max(0.0, min(1.0, s.alpha)), 3)}" '
                    if s.alpha < 0.999
                    else ""
                )
                + "/>"
                for s in grad.stops
            )
            self.defs.append(
                f'<linearGradient id="{gid}" x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}">'
                f"{stops}</linearGradient>"
            )
            self._def_cache[key] = gid
            return gid

        key = f"rg:{_num(grad.cx)}:{_num(grad.cy)}:{_num(grad.r)}:" + ",".join(
            f"{_num(s.offset, 4)}:{color_to_hex(s.hex_color)}:{_num(s.alpha, 3)}"
            for s in grad.stops
        )
        if key in self._def_cache:
            return self._def_cache[key]
        gid = self._unique_id("grad-rad")
        stops = "".join(
            f'<stop offset="{_num(max(0.0, min(1.0, s.offset)) * 100.0, 2)}%" '
            f'stop-color="{color_to_hex(s.hex_color)}" '
            + (
                f'stop-opacity="{_num(max(0.0, min(1.0, s.alpha)), 3)}" '
                if s.alpha < 0.999
                else ""
            )
            + "/>"
            for s in grad.stops
        )
        self.defs.append(
            f'<radialGradient id="{gid}" cx="{_num(grad.cx, 4)}" cy="{_num(grad.cy, 4)}" '
            f'r="{_num(max(0.01, grad.r), 4)}">{stops}</radialGradient>'
        )
        self._def_cache[key] = gid
        return gid

    def _ensure_filter(self, shadow: DropShadow | None, blur: Blur | None) -> str | None:
        obj_blur = blur if (blur is not None and not blur.background and _finite(blur.amount, 0.0) > 0) else None
        if shadow is None and obj_blur is None:
            return None

        parts_key = []
        if shadow is not None:
            parts_key.append(
                f"sh:{_num(shadow.dx)}:{_num(shadow.dy)}:{_num(shadow.blur)}:"
                f"{color_to_hex(shadow.hex_color)}:{_num(shadow.alpha, 3)}"
            )
        if obj_blur is not None:
            parts_key.append(f"bl:{_num(obj_blur.amount, 2)}")
        key = "|".join(parts_key)
        if key in self._def_cache:
            return self._def_cache[key]

        fid = self._unique_id("fx")
        if obj_blur is not None and shadow is None:
            std = _num(max(0.0, _finite(obj_blur.amount, 0.0) * 0.5), 2)
            self.defs.append(
                f'<filter id="{fid}" x="-25%" y="-25%" width="150%" height="150%">'
                f'<feGaussianBlur stdDeviation="{std}"/></filter>'
            )
        elif shadow is not None and obj_blur is None:
            std_dev = _num(max(0.0, _finite(shadow.blur, 0.0) / 2.0), 2)
            self.defs.append(
                f'<filter id="{fid}" x="-35%" y="-35%" width="170%" height="170%">'
                f'<feDropShadow dx="{_num(shadow.dx, 2)}" dy="{_num(shadow.dy, 2)}" '
                f'stdDeviation="{std_dev}" flood-color="{color_to_hex(shadow.hex_color)}" '
                f'flood-opacity="{_num(max(0.0, min(1.0, shadow.alpha)), 3)}"/></filter>'
            )
        else:
            assert obj_blur is not None and shadow is not None
            bstd = _num(max(0.0, _finite(obj_blur.amount, 0.0) * 0.5), 2)
            sstd = _num(max(0.0, _finite(shadow.blur, 0.0) / 2.0), 2)
            self.defs.append(
                f'<filter id="{fid}" x="-35%" y="-35%" width="170%" height="170%">'
                f'<feGaussianBlur in="SourceGraphic" stdDeviation="{bstd}" result="blurred"/>'
                f'<feDropShadow in="blurred" dx="{_num(shadow.dx, 2)}" dy="{_num(shadow.dy, 2)}" '
                f'stdDeviation="{sstd}" flood-color="{color_to_hex(shadow.hex_color)}" '
                f'flood-opacity="{_num(max(0.0, min(1.0, shadow.alpha)), 3)}"/></filter>'
            )
        self._def_cache[key] = fid
        return fid

    def _ensure_bg_blur_filter(self, blur: Blur) -> str:
        amt = max(0.0, min(50.0, _finite(blur.amount, 16.0)))
        bright = max(-50.0, min(50.0, _finite(blur.brightness, 0.0)))
        key = f"bgbl:{_num(amt, 2)}:{_num(bright, 2)}"
        if key in self._def_cache:
            return self._def_cache[key]
        fid = self._unique_id("bg-blur")
        std = _num(amt * 0.5, 2)
        intercept = _num(bright / 100.0, 3)
        if abs(bright) > 0.5:
            self.defs.append(
                f'<filter id="{fid}" x="-20%" y="-20%" width="140%" height="140%">'
                f'<feGaussianBlur stdDeviation="{std}" result="b"/>'
                f'<feComponentTransfer in="b">'
                f'<feFuncR type="linear" slope="1" intercept="{intercept}"/>'
                f'<feFuncG type="linear" slope="1" intercept="{intercept}"/>'
                f'<feFuncB type="linear" slope="1" intercept="{intercept}"/>'
                f'</feComponentTransfer></filter>'
            )
        else:
            self.defs.append(
                f'<filter id="{fid}" x="-20%" y="-20%" width="140%" height="140%">'
                f'<feGaussianBlur stdDeviation="{std}"/></filter>'
            )
        self._def_cache[key] = fid
        return fid

    def _fill_attrs(self, fill: FillType, alpha: float = 1.0) -> str:
        if fill is None:
            return 'fill="none"'
        if isinstance(fill, (LinearGradient, RadialGradient)):
            gid = self._ensure_gradient(fill)
            out = f'fill="url(#{gid})"'
            if alpha < 0.999:
                out += f' fill-opacity="{_num(_clamp01(alpha), 3)}"'
            return out
        out = f'fill="{color_to_hex(fill)}"'
        if alpha < 0.999:
            out += f' fill-opacity="{_num(_clamp01(alpha), 3)}"'
        return out

    def _stroke_attrs(
        self,
        stroke: str | None,
        width: float = 1.0,
        alpha: float = 1.0,
        dash: list[float] | None = None,
    ) -> str:
        if stroke is None or width <= 0:
            return ""
        parts = [
            f'stroke="{color_to_hex(stroke)}"',
            f'stroke-width="{_num(max(0.0, _finite(width, 1.0)), 2)}"',
        ]
        if alpha < 0.999:
            parts.append(f'stroke-opacity="{_num(_clamp01(alpha), 3)}"')
        if dash:
            parts.append(f'stroke-dasharray="{" ".join(str(_num(d, 2)) for d in dash)}"')
        return " ".join(parts)

    def _common_attrs(
        self,
        opacity: float = 1.0,
        shadow: DropShadow | None = None,
        blur: Blur | None = None,
    ) -> str:
        parts: list[str] = []
        if opacity < 0.999:
            parts.append(f'opacity="{_num(_clamp01(opacity), 3)}"')
        fid = self._ensure_filter(shadow, blur)
        if fid is not None:
            parts.append(f'filter="url(#{fid})"')
        return (" " + " ".join(parts)) if parts else ""

    def render_node(
        self, node, indent: str = "  ", origin_x: float = 0.0, origin_y: float = 0.0
    ) -> str:
        if isinstance(node, ImageRect):
            gid = self._unique_id(node.name)
            x = _finite(node.x)
            y = _finite(node.y)
            w = max(0.0, _finite(node.width))
            h = max(0.0, _finite(node.height))
            par = _preserve_aspect_ratio(node.scale_behavior)
            href = self._image_data_uri(node.image_path)
            clip_id = self._unique_id(f"img-clip-{node.name}")
            self.defs.append(
                f'<clipPath id="{clip_id}">{_shape_clip_geom(x, y, w, h, node.radius)}</clipPath>'
            )
            extra = self._common_attrs(node.opacity, node.shadow, node.blur)
            stroke_el = ""
            if node.stroke and node.stroke_width > 0:
                stroke_s = self._stroke_attrs(node.stroke, node.stroke_width)
                geom = _shape_clip_geom(x, y, w, h, node.radius).replace("/>", f' fill="none" {stroke_s}/>')
                stroke_el = f"\n{indent}  {geom}"
            return (
                f'{indent}<g id="{gid}"{extra}>'
                f'\n{indent}  <image href="{href}" x="{_num(x)}" y="{_num(y)}" '
                f'width="{_num(w)}" height="{_num(h)}" preserveAspectRatio="{par}" '
                f'clip-path="url(#{clip_id})"/>'
                f"{stroke_el}"
                f"\n{indent}</g>"
            )

        if isinstance(node, Rect):
            gid = self._unique_id(node.name)
            x_f, y_f = _finite(node.x), _finite(node.y)
            w_f, h_f = max(0.0, _finite(node.width)), max(0.0, _finite(node.height))
            x, y, w, h = _num(x_f), _num(y_f), _num(w_f), _num(h_f)

            if node.blur is not None and node.blur.background and _finite(node.blur.amount, 0.0) > 0:
                # Frosted glass approximation: clipped blurred backdrop underlay + tinted fill + specular edge.
                eff_fill_alpha = node.fill_alpha * _clamp01(node.blur.fill_opacity)
                fill_s = self._fill_attrs(node.fill if node.fill is not None else "#203847", eff_fill_alpha)
                stroke_s = self._stroke_attrs(node.stroke, node.stroke_width, node.stroke_alpha, node.dash)
                shadow_extra = self._common_attrs(node.opacity, node.shadow, None)
                if isinstance(node.radius, (tuple, list)) and len(node.radius) == 4:
                    d = _rounded_rect_path_d(x_f, y_f, w_f, h_f, tuple(float(v) for v in node.radius))  # type: ignore[arg-type]
                    main_shape = f'<path d="{d}" {fill_s}' + (f" {stroke_s}" if stroke_s else "") + "/>"
                    spec_shape = f'<path d="{d}" fill="none" stroke="#ffffff" stroke-opacity="0.16" stroke-width="1"/>'
                else:
                    rx = _num(max(0.0, _finite(node.radius if isinstance(node.radius, (int, float)) else 0.0)))
                    rx_attr = f' rx="{rx}" ry="{rx}"' if rx > 0 else ""
                    main_shape = (
                        f'<rect x="{x}" y="{y}" width="{w}" height="{h}"{rx_attr} {fill_s}'
                        + (f" {stroke_s}" if stroke_s else "")
                        + "/>"
                    )
                    spec_shape = (
                        f'<rect x="{x}" y="{y}" width="{w}" height="{h}"{rx_attr} '
                        'fill="none" stroke="#ffffff" stroke-opacity="0.16" stroke-width="1"/>'
                    )
                underlay = ""
                if self._active_backdrop is not None:
                    bd = self._active_backdrop
                    clip_id = self._unique_id(f"frost-clip-{node.name}")
                    self.defs.append(
                        f'<clipPath id="{clip_id}">{_shape_clip_geom(x_f, y_f, w_f, h_f, node.radius)}</clipPath>'
                    )
                    bg_fid = self._ensure_bg_blur_filter(node.blur)
                    href = self._image_data_uri(bd.image_path)
                    par = _preserve_aspect_ratio(bd.scale_behavior)
                    bx = _num(_finite(bd.x) - origin_x)
                    by = _num(_finite(bd.y) - origin_y)
                    bd_op = _num(_clamp01(bd.opacity) * 0.92, 3)
                    underlay = (
                        f'\n{indent}  <g clip-path="url(#{clip_id})">'
                        f'<image href="{href}" x="{bx}" y="{by}" '
                        f'width="{_num(bd.width)}" height="{_num(bd.height)}" '
                        f'preserveAspectRatio="{par}" opacity="{bd_op}" filter="url(#{bg_fid})"/>'
                        f"</g>"
                    )
                return (
                    f'{indent}<g id="{gid}"{shadow_extra}>'
                    f"{underlay}"
                    f"\n{indent}  {main_shape}"
                    f"\n{indent}  {spec_shape}"
                    f"\n{indent}</g>"
                )

            fill_s = self._fill_attrs(node.fill, node.fill_alpha)
            stroke_s = self._stroke_attrs(node.stroke, node.stroke_width, node.stroke_alpha, node.dash)
            extra = self._common_attrs(node.opacity, node.shadow, node.blur)
            if isinstance(node.radius, (tuple, list)) and len(node.radius) == 4:
                d = _rounded_rect_path_d(x_f, y_f, w_f, h_f, tuple(float(v) for v in node.radius))  # type: ignore[arg-type]
                return f'{indent}<path id="{gid}" d="{d}" {fill_s}' + (f" {stroke_s}" if stroke_s else "") + f"{extra}/>"
            rx = _num(max(0.0, _finite(node.radius if isinstance(node.radius, (int, float)) else 0.0)))
            rx_attr = f' rx="{rx}" ry="{rx}"' if rx > 0 else ""
            return (
                f'{indent}<rect id="{gid}" x="{x}" y="{y}" width="{w}" height="{h}"'
                f"{rx_attr} {fill_s}"
                + (f" {stroke_s}" if stroke_s else "")
                + f"{extra}/>"
            )

        if isinstance(node, Circle):
            gid = self._unique_id(node.name)
            fill_alpha = node.fill_alpha
            if node.blur is not None and node.blur.background:
                fill_alpha *= _clamp01(node.blur.fill_opacity)
            fill_s = self._fill_attrs(node.fill, fill_alpha)
            stroke_s = self._stroke_attrs(node.stroke, node.stroke_width)
            extra = self._common_attrs(node.opacity, node.shadow, node.blur)
            return (
                f'{indent}<circle id="{gid}" cx="{_num(node.cx)}" cy="{_num(node.cy)}" '
                f'r="{_num(max(0.0, node.r))}" {fill_s}'
                + (f" {stroke_s}" if stroke_s else "")
                + f"{extra}/>"
            )

        if isinstance(node, Line):
            gid = self._unique_id(node.name)
            stroke_s = self._stroke_attrs(node.stroke, node.stroke_width, 1.0, node.dash)
            extra = self._common_attrs(node.opacity, None, None)
            return (
                f'{indent}<line id="{gid}" x1="{_num(node.x1)}" y1="{_num(node.y1)}" '
                f'x2="{_num(node.x2)}" y2="{_num(node.y2)}" {stroke_s}{extra}/>'
            )

        if isinstance(node, Path):
            gid = self._unique_id(node.name)
            vb_w = _finite(node.viewbox_w, 24.0) or 24.0
            vb_h = _finite(node.viewbox_h, 24.0) or 24.0
            sx = _finite(node.width, vb_w) / vb_w
            sy = _finite(node.height, vb_h) / vb_h
            scaled_d = scale_svg_path_d(node.d, sx, sy)
            fill_s = self._fill_attrs(node.fill, 1.0)
            stroke_s = self._stroke_attrs(node.stroke, node.stroke_width)
            extra = self._common_attrs(node.opacity, None, node.blur)
            tx, ty = _num(node.x), _num(node.y)
            tr = f' transform="translate({tx},{ty})"' if (tx or ty) else ""
            return (
                f'{indent}<path id="{gid}"{tr} d={quoteattr(scaled_d)} {fill_s}'
                + (f" {stroke_s}" if stroke_s else "")
                + f"{extra}/>"
            )

        if isinstance(node, Text):
            gid = self._unique_id(node.name)
            fs = max(1.0, _finite(node.font_size, 13.0))
            baseline_y = _num(_finite(node.y) + fs * 0.82, 2)
            anchor = {"left": "start", "center": "middle", "right": "end"}.get(node.align, "start")
            text_x = _finite(node.x)
            if node.width is not None and _finite(node.width, 0.0) > 0:
                box_w = _finite(node.width, 0.0)
                if node.align == "center":
                    text_x += box_w / 2.0
                elif node.align == "right":
                    text_x += box_w
            tx = _num(text_x)
            wl = (node.font_weight or "Regular").lower()
            if wl == "consolas":
                fam = "Consolas, monospace"
                fw = "400"
            else:
                fam = node.font_family or "Segoe UI"
                fw = "700" if wl in ("bold", "700") else ("600" if wl in ("semibold", "600") else "400")
            extra = self._common_attrs(node.opacity, None, None)
            lines = str(node.text).split("\n")
            lh = _finite(node.line_height, fs * 1.32) if node.line_height else fs * 1.32
            if len(lines) == 1:
                return (
                    f'{indent}<text id="{gid}" x="{tx}" y="{baseline_y}" '
                    f'font-family={quoteattr(fam)} font-size="{_num(fs, 2)}" font-weight="{fw}" '
                    f'text-anchor="{anchor}" fill="{color_to_hex(node.color)}"{extra}>'
                    f"{escape(lines[0])}</text>"
                )
            tspans = "".join(
                f'<tspan x="{tx}" dy="{0 if i == 0 else _num(lh, 2)}">{escape(line)}</tspan>'
                for i, line in enumerate(lines)
            )
            return (
                f'{indent}<text id="{gid}" x="{tx}" y="{baseline_y}" '
                f'font-family={quoteattr(fam)} font-size="{_num(fs, 2)}" font-weight="{fw}" '
                f'text-anchor="{anchor}" fill="{color_to_hex(node.color)}"{extra}>'
                f"{tspans}</text>"
            )

        if isinstance(node, Group):
            gid = self._unique_id(node.name)
            gx, gy = _finite(node.x), _finite(node.y)
            tx, ty = _num(gx), _num(gy)
            tr = f' transform="translate({tx},{ty})"' if (tx or ty) else ""
            extra = self._common_attrs(node.opacity, node.shadow, node.blur)
            body = "\n".join(
                self.render_node(c, indent + "  ", origin_x + gx, origin_y + gy)
                for c in node.children
            )
            if not body:
                return f'{indent}<g id="{gid}"{tr}{extra}/>'
            return f'{indent}<g id="{gid}"{tr}{extra}>\n{body}\n{indent}</g>'

        return ""

    def _find_artboard_backdrop(self, ab: Artboard) -> ImageRect | None:
        """Pick the root full-artboard ImageRect backdrop (if any) for frosted glass underlay."""
        for child in ab.children:
            if isinstance(child, ImageRect):
                if child.width >= ab.width * 0.6 and child.height >= ab.height * 0.6:
                    return child
        return None

    def render_artboard_group(self, ab: Artboard, translate: bool = False) -> str:
        ab_id = _safe_id(ab.slug)
        clip_id = self._unique_id(f"clip-{ab_id}")
        w = _num(max(1.0, ab.width))
        h = _num(max(1.0, ab.height))
        self.defs.append(
            f'<clipPath id="{clip_id}"><rect x="0" y="0" width="{w}" height="{h}"/></clipPath>'
        )
        tr = f' transform="translate({_num(ab.x)},{_num(ab.y)})"' if translate else ""
        bg_fill = self._fill_attrs(ab.fill, 1.0)
        prev_backdrop = self._active_backdrop
        self._active_backdrop = self._find_artboard_backdrop(ab)
        try:
            lines = [
                f'<g id="artboard-{ab_id}"{tr}>',
                f'  <rect id="bg-{ab_id}" x="0" y="0" width="{w}" height="{h}" {bg_fill}/>',
                f'  <g id="content-{ab_id}" clip-path="url(#{clip_id})">',
            ]
            for child in ab.children:
                rendered = self.render_node(child, "    ", 0.0, 0.0)
                if rendered:
                    lines.append(rendered)
            lines.append("  </g>")
            lines.append("</g>")
        finally:
            self._active_backdrop = prev_backdrop
        return "\n".join(lines)


def _render_single_artboard_svg(ab: Artboard) -> str:
    renderer = _SvgRenderer()
    body = renderer.render_artboard_group(ab, translate=False)
    w = _num(max(1.0, ab.width))
    h = _num(max(1.0, ab.height))
    defs_block = ""
    if renderer.defs:
        defs_block = "  <defs>\n" + "\n".join(f"    {d}" for d in renderer.defs) + "\n  </defs>\n"
    return (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" '
        f'viewBox="0 0 {w} {h}">\n'
        f"  <title>{escape(ab.name)}</title>\n"
        f"{defs_block}"
        f"{body}\n"
        "</svg>\n"
    )


def _render_overview_svg(doc: Document) -> str:
    if not doc.artboards:
        return (
            '<?xml version="1.0" encoding="UTF-8"?>\n'
            '<svg xmlns="http://www.w3.org/2000/svg" width="800" height="600" viewBox="0 0 800 600">'
            f"<title>{escape(doc.title)}</title></svg>\n"
        )

    pad = 160.0
    min_x = min(ab.x for ab in doc.artboards) - pad
    min_y = min(ab.y for ab in doc.artboards) - pad - 120.0
    max_x = max(ab.x + ab.width for ab in doc.artboards) + pad
    max_y = max(ab.y + ab.height for ab in doc.artboards) + pad
    vb_w = _num(max(100.0, max_x - min_x))
    vb_h = _num(max(100.0, max_y - min_y))

    renderer = _SvgRenderer()
    labels: list[str] = []
    groups: list[str] = []
    seen_categories: dict[str, tuple[float, float]] = {}

    for ab in doc.artboards:
        cat = ab.category
        if cat not in seen_categories:
            seen_categories[cat] = (ab.x, ab.y - 96.0)
        else:
            cx, cy = seen_categories[cat]
            seen_categories[cat] = (min(cx, ab.x), min(cy, ab.y - 96.0))

        full_label = f"{ab.name} ({_num(ab.width)}×{_num(ab.height)})"
        label_max_w = max(80.0, _finite(ab.width, 320.0) + 60.0)
        label_fs = 20 if ab.width < 460 else 24
        max_chars = max(12, int(label_max_w / (label_fs * 0.54)))
        if len(full_label) > max_chars:
            short_label = full_label[: max_chars - 1].rstrip() + "…"
        else:
            short_label = full_label
        lbl_clip_id = renderer._unique_id(f"lbl-clip-{ab.slug}")
        renderer.defs.append(
            f'<clipPath id="{lbl_clip_id}"><rect x="{_num(ab.x)}" y="{_num(ab.y - 54)}" '
            f'width="{_num(label_max_w)}" height="48"/></clipPath>'
        )
        labels.append(
            f'<g clip-path="url(#{lbl_clip_id})">'
            f'<text x="{_num(ab.x)}" y="{_num(ab.y - 20)}" '
            f'font-family="Segoe UI" font-size="{label_fs}" font-weight="600" fill="#a2c1d1">'
            f"{escape(short_label)}</text></g>"
        )
        groups.append(
            f'<rect x="{_num(ab.x - 2)}" y="{_num(ab.y - 2)}" '
            f'width="{_num(ab.width + 4)}" height="{_num(ab.height + 4)}" '
            'fill="none" stroke="#3c5e70" stroke-width="2"/>'
        )
        groups.append(renderer.render_artboard_group(ab, translate=True))

    cat_headers = [
        f'<text x="{_num(cx)}" y="{_num(cy)}" '
        'font-family="Segoe UI" font-size="44" font-weight="700" fill="#29b9f0">'
        f"{escape(cat)}</text>"
        for cat, (cx, cy) in seen_categories.items()
    ]

    defs_block = ""
    if renderer.defs:
        defs_block = "  <defs>\n" + "\n".join(f"    {d}" for d in renderer.defs) + "\n  </defs>\n"

    return (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{vb_w}" height="{vb_h}" '
        f'viewBox="{_num(min_x)} {_num(min_y)} {vb_w} {vb_h}">\n'
        f"  <title>{escape(doc.title)}</title>\n"
        f"{defs_block}"
        f'  <rect x="{_num(min_x)}" y="{_num(min_y)}" width="{vb_w}" height="{vb_h}" fill="#0f1d26"/>\n'
        + "\n".join(f"  {c}" for c in cat_headers)
        + "\n"
        + "\n".join(f"  {l}" for l in labels)
        + "\n"
        + "\n".join(f"  {g}" for g in groups)
        + "\n</svg>\n"
    )


def compile_svgs(
    doc: Document,
    out_dir: str | FilePath,
    overview_name: str = "7ZLAF-Studio-All-Artboards.svg",
    artboards_subdir: str = "svg-artboards",
) -> dict:
    """Compile every Artboard into individual SVG files plus a master pasteboard SVG."""
    root = FilePath(out_dir)
    artboard_dir = root / artboards_subdir
    artboard_dir.mkdir(parents=True, exist_ok=True)
    for stale in artboard_dir.glob("*.svg"):
        stale.unlink()

    written_files: list[str] = []
    total_bytes = 0
    for idx, ab in enumerate(doc.artboards, start=1):
        svg_text = _render_single_artboard_svg(ab)
        out_file = artboard_dir / f"{idx:02d}-{_safe_id(ab.slug)}.svg"
        out_file.write_text(svg_text, encoding="utf-8")
        written_files.append(str(out_file))
        total_bytes += out_file.stat().st_size

    overview_path = root / overview_name
    overview_text = _render_overview_svg(doc)
    overview_path.write_text(overview_text, encoding="utf-8")
    total_bytes += overview_path.stat().st_size

    return {
        "out_dir": str(root),
        "artboard_dir": str(artboard_dir),
        "overview_path": str(overview_path),
        "overview_bytes": overview_path.stat().st_size,
        "artboard_files": written_files,
        "artboard_count": len(written_files),
        "total_bytes": total_bytes,
    }
