"""Adobe XD (.xd) UCF/AGC container compiler for 7ZLAF Studio UI scenegraphs.

Produces genuine, Error-86-free Adobe XD 61.0.12.1 UCF ZIP containers with:
  - Entry 0: `mimetype` (ZIP_STORED, no extra fields, exact ASCII payload)
  - `manifest` (UCF JSON v6 with artwork, resources incl. embedded images, interactions, renditions)
  - `META-INF/metadata.xml` (XMP RDF metadata)
  - `resources/<md5>` (embedded raster artwork referenced by pattern fills)
  - `resources/graphics/graphicContent.agc` (gradients, colorSwatches, documentLibrary, bare-UID artboards)
  - `artwork/pasteboard/graphics/graphicContent.agc`
  - `artwork/artboard-<uid>/graphics/graphicContent.agc` (global pasteboard coords for top-level children)
  - `interactions/interactions.json` (v0.22 tap-to-artboard links, self-links skipped)
  - `thumbnail.png` and `preview.png` (ZIP_STORED PNG renditions)
"""

from __future__ import annotations

from datetime import datetime, timezone
import hashlib
import json
import math
from pathlib import Path as FilePath
import re
import struct
import uuid
import zipfile
import zlib

from .scene import (
    PREVIOUS_ARTBOARD,
    XD_NAMESPACE,
    Artboard,
    Blur,
    CharacterStyle,
    Circle,
    ComponentDef,
    ComponentStateDef,
    Document,
    DropShadow,
    FillType,
    GradientAsset,
    Group,
    ImageRect,
    Line,
    LinearGradient,
    Path,
    RadialGradient,
    Rect,
    Text,
    slug_to_uid,
)

XD_MIMETYPE = b"application/vnd.adobe.sparkler.project+dcxucf"
XD_MIMETYPE_STR = "application/vnd.adobe.sparkler.project+dcx"
_REPO_ROOT = FilePath(__file__).resolve().parents[2]
_APP_ICON_PNG = _REPO_ROOT / "assets" / "7zlaf-studio-icon-512.png"

_PATH_TOKEN_RE = re.compile(
    r"[MmZzLlHhVvCcSsQqTtAa]|[-+]?(?:\d*\.\d+|\d+)(?:[eE][-+]?\d+)?"
)
_HEX_RE = re.compile(r"^#?([0-9a-fA-F]{3}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$")


def _finite(value: float | int, default: float = 0.0) -> float:
    f = float(value)
    if not math.isfinite(f):
        return default
    return f


def _num(value: float | int, digits: int = 3) -> int | float:
    f = _finite(value, 0.0)
    r = round(f, digits)
    if abs(r) < 1e-9:
        return 0
    if r.is_integer():
        return int(r)
    return r


def _clamp01(value: float) -> float:
    return max(0.0, min(1.0, _finite(value, 1.0)))


def parse_color_rgba(raw: str) -> tuple[int, int, int, float]:
    """Parse hex or rgb/rgba color string into (r, g, b, alpha)."""
    s = (raw or "").strip()
    m = _HEX_RE.match(s)
    if m:
        h = m.group(1)
        if len(h) == 3:
            r = int(h[0] * 2, 16)
            g = int(h[1] * 2, 16)
            b = int(h[2] * 2, 16)
            return r, g, b, 1.0
        if len(h) == 6:
            return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), 1.0
        return int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), int(h[6:8], 16) / 255.0

    lower = s.lower()
    if lower.startswith("rgb(") or lower.startswith("rgba("):
        nums = [float(x) for x in re.findall(r"[-+]?(?:\d*\.\d+|\d+)", s)]
        if len(nums) >= 3:
            r = max(0, min(255, int(round(nums[0]))))
            g = max(0, min(255, int(round(nums[1]))))
            b = max(0, min(255, int(round(nums[2]))))
            a = _clamp01(nums[3]) if len(nums) >= 4 else 1.0
            return r, g, b, a

    named = {
        "black": (0, 0, 0, 1.0),
        "white": (255, 255, 255, 1.0),
        "red": (255, 0, 0, 1.0),
        "green": (0, 128, 0, 1.0),
        "blue": (0, 0, 255, 1.0),
        "transparent": (0, 0, 0, 0.0),
    }
    return named.get(lower, (228, 240, 247, 1.0))


def color_to_hex(raw: str) -> str:
    r, g, b, _a = parse_color_rgba(raw)
    return f"#{r:02x}{g:02x}{b:02x}"


def clean_xd_asset_name(raw: str) -> str:
    """Replace '/' in XD asset/component names so XD 61 never prompts 'Convert / to groups'."""
    cleaned = re.sub(r"\s+/\s+", " — ", str(raw or ""))
    return cleaned.replace("/", "·")


def _build_sync_map(default_children: list[dict], state_children: list[dict]) -> dict[str, str]:
    """Map default-state descendant node IDs to state-variant node IDs in lockstep."""
    sync_map: dict[str, str] = {}

    def _walk(def_list: list[dict], st_list: list[dict]) -> None:
        # Index fallback candidates by (type, name) for any index-shifted nodes.
        st_by_key: dict[tuple[str | None, str | None], list[dict]] = {}
        for sn in st_list:
            if not isinstance(sn, dict):
                continue
            key = (sn.get("type"), sn.get("name"))
            st_by_key.setdefault(key, []).append(sn)

        used_st_ids: set[str] = set()
        paired: list[tuple[dict, dict]] = []

        for idx, dn in enumerate(def_list):
            if not isinstance(dn, dict):
                continue
            d_id = dn.get("id")
            if not d_id:
                continue
            sn_match: dict | None = None
            if idx < len(st_list) and isinstance(st_list[idx], dict):
                cand = st_list[idx]
                if cand.get("type") == dn.get("type") and cand.get("id") and cand.get("id") not in used_st_ids:
                    sn_match = cand
            if sn_match is None:
                cands = st_by_key.get((dn.get("type"), dn.get("name")), [])
                for cand in cands:
                    if cand.get("id") and cand.get("id") not in used_st_ids:
                        sn_match = cand
                        break
            if sn_match is not None:
                s_id = sn_match["id"]
                used_st_ids.add(s_id)
                sync_map[d_id] = s_id
                paired.append((dn, sn_match))

        for dn, sn in paired:
            dg = dn.get("group")
            sg = sn.get("group")
            if isinstance(dg, dict) and isinstance(sg, dict):
                _walk(dg.get("children", []), sg.get("children", []))

    _walk(default_children, state_children)
    return sync_map


def resolve_image_file(image_path: str | FilePath) -> FilePath:
    """Resolve an ImageRect path against CWD and repo root."""
    p = FilePath(image_path)
    if p.is_file():
        return p
    if not p.is_absolute():
        repo_p = _REPO_ROOT / p
        if repo_p.is_file():
            return repo_p
    raise FileNotFoundError(f"ImageRect asset not found: {image_path}")


def read_image_info(image_path: str | FilePath) -> tuple[str, bytes, int, int, str]:
    """Return (mime_type, raw_bytes, width, height, filename) for a raster asset."""
    p = resolve_image_file(image_path)
    data = p.read_bytes()
    ext = p.suffix.lower()
    if data[:8] == b"\x89PNG\r\n\x1a\n":
        mime = "image/png"
        w, h = _png_dimensions(data)
    elif data[:3] == b"\xff\xd8\xff" or ext in (".jpg", ".jpeg"):
        mime = "image/jpeg"
        w, h = _pil_dimensions(data)
    elif data[:4] == b"RIFF" and data[8:12] == b"WEBP":
        mime = "image/webp"
        w, h = _pil_dimensions(data)
    else:
        mime = "image/png"
        w, h = _pil_dimensions(data)
    return mime, data, w, h, p.name


def _pil_dimensions(data: bytes) -> tuple[int, int]:
    try:
        import io
        from PIL import Image

        with Image.open(io.BytesIO(data)) as im:
            return int(im.size[0]), int(im.size[1])
    except Exception:
        return 512, 512


def _agc_color(hex_color: str, alpha: float = 1.0) -> dict:
    r, g, b, base_a = parse_color_rgba(hex_color)
    eff_a = _clamp01(base_a * alpha)
    out: dict = {
        "mode": "RGB",
        "value": {"r": r, "g": g, "b": b},
    }
    if eff_a < 0.999:
        out["alpha"] = _num(eff_a, 4)
    return out


def _css_angle_to_endpoints(angle_deg: float) -> tuple[float, float, float, float]:
    """Convert CSS linear-gradient angle (180=top->bottom, 90=left->right) to unit box."""
    rad = math.radians(_finite(angle_deg, 180.0) - 90.0)
    dx = math.cos(rad) * 0.5
    dy = math.sin(rad) * 0.5
    return _num(0.5 - dx, 4), _num(0.5 - dy, 4), _num(0.5 + dx, 4), _num(0.5 + dy, 4)


def scale_svg_path_d(d: str, sx: float, sy: float) -> str:
    """Scale an SVG path `d` string along X and Y (supporting all standard commands)."""
    sx = _finite(sx, 1.0)
    sy = _finite(sy, 1.0)
    if abs(sx - 1.0) < 1e-6 and abs(sy - 1.0) < 1e-6:
        return d.strip()

    tokens = _PATH_TOKEN_RE.findall(d)
    if not tokens:
        return ""

    out: list[str] = []
    i = 0
    cmd = ""
    n = len(tokens)

    def _is_cmd(tok: str) -> bool:
        return len(tok) == 1 and tok.isalpha()

    def _take_float() -> float:
        nonlocal i
        val = float(tokens[i])
        i += 1
        return val

    def _fmt(val: float) -> str:
        return str(_num(val, 3))

    while i < n:
        if _is_cmd(tokens[i]):
            cmd = tokens[i]
            i += 1
            if cmd in ("Z", "z"):
                out.append(cmd)
                continue
        elif not cmd:
            break

        if cmd in ("M", "m", "L", "l", "T", "t"):
            first = True
            while i + 1 < n and not _is_cmd(tokens[i]):
                x = _take_float() * sx
                y = _take_float() * sy
                op = cmd if first else ("L" if cmd == "M" else ("l" if cmd == "m" else cmd))
                out.append(f"{op}{_fmt(x)} {_fmt(y)}")
                first = False
        elif cmd in ("H", "h"):
            while i < n and not _is_cmd(tokens[i]):
                x = _take_float() * sx
                out.append(f"{cmd}{_fmt(x)}")
        elif cmd in ("V", "v"):
            while i < n and not _is_cmd(tokens[i]):
                y = _take_float() * sy
                out.append(f"{cmd}{_fmt(y)}")
        elif cmd in ("C", "c"):
            while i + 5 < n and not _is_cmd(tokens[i]):
                x1, y1 = _take_float() * sx, _take_float() * sy
                x2, y2 = _take_float() * sx, _take_float() * sy
                x, y = _take_float() * sx, _take_float() * sy
                out.append(f"{cmd}{_fmt(x1)} {_fmt(y1)} {_fmt(x2)} {_fmt(y2)} {_fmt(x)} {_fmt(y)}")
        elif cmd in ("S", "s", "Q", "q"):
            while i + 3 < n and not _is_cmd(tokens[i]):
                x1, y1 = _take_float() * sx, _take_float() * sy
                x, y = _take_float() * sx, _take_float() * sy
                out.append(f"{cmd}{_fmt(x1)} {_fmt(y1)} {_fmt(x)} {_fmt(y)}")
        elif cmd in ("A", "a"):
            while i + 6 < n and not _is_cmd(tokens[i]):
                rx, ry = abs(_take_float() * sx), abs(_take_float() * sy)
                rot = _take_float()
                large_arc = int(_take_float())
                sweep = int(_take_float())
                x, y = _take_float() * sx, _take_float() * sy
                out.append(
                    f"{cmd}{_fmt(rx)} {_fmt(ry)} {_fmt(rot)} {large_arc} {sweep} {_fmt(x)} {_fmt(y)}"
                )
        else:
            break

    return " ".join(out)


def _node_uid(scope: str, index_path: str, name: str) -> str:
    return str(uuid.uuid5(XD_NAMESPACE, f"node:{scope}:{index_path}:{name}"))


def _font_meta(family: str, weight: str) -> tuple[str, str, str]:
    """Return (family, postscriptName, style) for AGC style.font."""
    w = (weight or "Regular").strip()
    wl = w.lower()
    if wl == "consolas":
        return "Consolas", "Consolas", "Regular"
    fam = (family or "Segoe UI").strip()
    if fam.lower() == "consolas":
        if wl in ("bold", "700"):
            return "Consolas", "Consolas-Bold", "Bold"
        return "Consolas", "Consolas", "Regular"
    if fam.lower() == "segoe ui":
        if wl in ("bold", "700"):
            return "Segoe UI", "SegoeUI-Bold", "Bold"
        if wl in ("semibold", "600"):
            return "Segoe UI", "SegoeUI-Semibold", "Semibold"
        return "Segoe UI", "SegoeUI", "Regular"
    ps_fam = re.sub(r"\s+", "", fam)
    if wl in ("bold", "700"):
        return fam, f"{ps_fam}-Bold", "Bold"
    if wl in ("semibold", "600"):
        return fam, f"{ps_fam}-Semibold", "Semibold"
    return fam, ps_fam, "Regular"


def _png_chunk(chunk_type: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(chunk_type + data) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + chunk_type + data + struct.pack(">I", crc)


def _make_fallback_png(width: int = 256, height: int = 256) -> bytes:
    """Generate a valid pure-Python PNG gradient icon when app PNG asset is missing."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        t = y / max(1, height - 1)
        r = int(round(32 * (1 - t) + 19 * t))
        g = int(round(56 * (1 - t) + 36 * t))
        b = int(round(71 * (1 - t) + 46 * t))
        for x in range(width):
            dx = (x - width / 2) / (width * 0.36)
            dy = (y - height / 2) / (height * 0.36)
            d = dx * dx + dy * dy
            if d < 1.0 and d > 0.78:
                raw.extend((41, 185, 240))
            else:
                raw.extend((r, g, b))
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    return (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", idat)
        + _png_chunk(b"IEND", b"")
    )


def _png_dimensions(png_bytes: bytes) -> tuple[int, int]:
    if len(png_bytes) >= 24 and png_bytes[:8] == b"\x89PNG\r\n\x1a\n":
        w, h = struct.unpack(">II", png_bytes[16:24])
        return int(w), int(h)
    return 512, 512


def _load_rendition_png() -> tuple[bytes, int, int]:
    if _APP_ICON_PNG.is_file():
        data = _APP_ICON_PNG.read_bytes()
        if data[:8] == b"\x89PNG\r\n\x1a\n":
            w, h = _png_dimensions(data)
            return data, w, h
    data = _make_fallback_png(256, 256)
    return data, 256, 256


def _build_metadata_xml(doc_id: str, title: str, now_iso: str) -> bytes:
    esc_title = (
        title.replace("&", "&amp;")
        .replace("<", "&lt;")
        .replace(">", "&gt;")
        .replace('"', "&quot;")
    )
    xml = (
        '<?xpacket begin="\ufeff" id="W5M0MpCehiHzreSzNTczkc9d"?>\n'
        '<x:xmpmeta xmlns:x="adobe:ns:meta/" x:xmptk="7ZLAF Studio XD Exporter">\n'
        ' <rdf:RDF xmlns:rdf="http://www.w3.org/1999/02/22-rdf-syntax-ns#">\n'
        '  <rdf:Description rdf:about=""\n'
        '    xmlns:xmp="http://ns.adobe.com/xap/1.0/"\n'
        '    xmlns:dc="http://purl.org/dc/elements/1.1/"\n'
        '    xmlns:xmpMM="http://ns.adobe.com/xap/1.0/mm/"\n'
        f'   xmp:CreatorTool="7ZLAF Studio XD Exporter"\n'
        f'   xmp:CreateDate="{now_iso}"\n'
        f'   xmp:ModifyDate="{now_iso}"\n'
        f'   xmp:MetadataDate="{now_iso}"\n'
        f'   dc:format="{XD_MIMETYPE_STR}"\n'
        f'   xmpMM:DocumentID="{doc_id}"\n'
        f'   xmpMM:OriginalDocumentID="{doc_id}"\n'
        f'   xmpMM:InstanceID="{slug_to_uid(doc_id + ":instance")}">\n'
        '   <dc:title>\n'
        '    <rdf:Alt>\n'
        f'     <rdf:li xml:lang="x-default">{esc_title}</rdf:li>\n'
        '    </rdf:Alt>\n'
        '   </dc:title>\n'
        '  </rdf:Description>\n'
        ' </rdf:RDF>\n'
        '</x:xmpmeta>\n'
        '<?xpacket end="w"?>'
    )
    return xml.encode("utf-8")


class _XdBuilder:
    def __init__(self, doc: Document, home_slug: str | None = None) -> None:
        self.doc = doc
        self.gradients: dict[str, dict] = {}
        self.grad_key_to_uid: dict[str, str] = {}
        self.image_resources: dict[str, tuple[str, bytes, int, int, str]] = {}
        self.image_path_to_md5: dict[str, str] = {}
        self.interactions: dict[str, list[dict]] = {}
        self.artboard_uid_by_slug: dict[str, str] = {ab.slug: ab.uid for ab in doc.artboards}
        self.skipped_links: list[tuple[str, str]] = []
        self.self_links_skipped = 0
        self.node_count = 0
        self.link_count = 0
        self.previous_links_count = 0
        self.escape_links_count = 0
        self.object_blurs = 0
        self.background_blurs = 0

        if home_slug and home_slug in self.artboard_uid_by_slug:
            self.home_artboard_uid = self.artboard_uid_by_slug[home_slug]
        elif "01-music-player-dark" in self.artboard_uid_by_slug:
            self.home_artboard_uid = self.artboard_uid_by_slug["01-music-player-dark"]
        elif doc.artboards:
            self.home_artboard_uid = doc.artboards[0].uid
        else:
            self.home_artboard_uid = ""

    def _register_image(self, image_path: str, scale_behavior: str = "cover") -> dict:
        key = str(image_path)
        if key not in self.image_path_to_md5:
            mime, raw_bytes, w, h, filename = read_image_info(image_path)
            md5 = hashlib.md5(raw_bytes).hexdigest()
            self.image_path_to_md5[key] = md5
            self.image_resources.setdefault(md5, (mime, raw_bytes, w, h, filename))
        md5 = self.image_path_to_md5[key]
        _mime, _raw, w, h, filename = self.image_resources[md5]
        sb = scale_behavior if scale_behavior in ("cover", "fill") else "cover"
        return {
            "type": "pattern",
            "pattern": {
                "width": w,
                "height": h,
                "meta": {
                    "ux": {
                        "scaleBehavior": sb,
                        "uid": md5,
                        "hrefLastModifiedDate": 0,
                    }
                },
                "href": filename,
            },
        }

    def _register_gradient(self, fill: LinearGradient | RadialGradient) -> dict:
        if isinstance(fill, LinearGradient):
            stops_sig = [
                (_num(_clamp01(s.offset), 4), color_to_hex(s.hex_color), _num(_clamp01(s.alpha), 4))
                for s in fill.stops
            ]
            key = json.dumps({"t": "linear", "s": stops_sig}, separators=(",", ":"))
            if key not in self.grad_key_to_uid:
                uid = str(uuid.uuid5(XD_NAMESPACE, f"grad:{key}"))
                self.grad_key_to_uid[key] = uid
                self.gradients[uid] = {
                    "type": "linear",
                    "stops": [
                        {
                            "offset": _num(_clamp01(s.offset), 4),
                            "color": _agc_color(s.hex_color, s.alpha),
                        }
                        for s in fill.stops
                    ],
                }
            ref = self.grad_key_to_uid[key]
            x1, y1, x2, y2 = _css_angle_to_endpoints(fill.angle_deg)
            return {
                "type": "gradient",
                "gradient": {
                    "x1": x1,
                    "y1": y1,
                    "x2": x2,
                    "y2": y2,
                    "units": "objectBoundingBox",
                    "ref": ref,
                },
            }

        stops_sig = [
            (_num(_clamp01(s.offset), 4), color_to_hex(s.hex_color), _num(_clamp01(s.alpha), 4))
            for s in fill.stops
        ]
        key = json.dumps({"t": "radial", "s": stops_sig}, separators=(",", ":"))
        if key not in self.grad_key_to_uid:
            uid = str(uuid.uuid5(XD_NAMESPACE, f"grad:{key}"))
            self.grad_key_to_uid[key] = uid
            self.gradients[uid] = {
                "type": "radial",
                "stops": [
                    {
                        "offset": _num(_clamp01(s.offset), 4),
                        "color": _agc_color(s.hex_color, s.alpha),
                    }
                    for s in fill.stops
                ],
            }
        ref = self.grad_key_to_uid[key]
        cx = _num(fill.cx, 4)
        cy = _num(fill.cy, 4)
        r = _num(max(0.01, _finite(fill.r, 0.5)), 4)
        return {
            "type": "gradient",
            "gradient": {
                "cx": cx,
                "cy": cy,
                "fx": cx,
                "fy": cy,
                "r": r,
                "units": "objectBoundingBox",
                "ref": ref,
            },
        }

    def _compile_fill(self, fill: FillType, alpha: float = 1.0) -> dict:
        if fill is None:
            return {"type": "none"}
        if isinstance(fill, (LinearGradient, RadialGradient)):
            return self._register_gradient(fill)
        return {"type": "solid", "color": _agc_color(fill, alpha)}

    def _compile_stroke(
        self,
        stroke: str | None,
        width: float = 1.0,
        alpha: float = 1.0,
        dash: list[float] | None = None,
    ) -> dict | None:
        if stroke is None or width <= 0:
            return None
        out: dict = {
            "type": "solid",
            "color": _agc_color(stroke, alpha),
            "width": _num(max(0.0, _finite(width, 1.0)), 3),
            "align": "inside",
        }
        if dash:
            out["dash"] = [_num(max(0.0, _finite(d, 0.0)), 2) for d in dash]
        return out

    def _compile_filters(
        self,
        shadow: DropShadow | None = None,
        blur: Blur | None = None,
    ) -> list[dict] | None:
        filters: list[dict] = []
        if shadow is not None:
            filters.append(
                {
                    "type": "dropShadow",
                    "global": True,
                    "params": {
                        "dropShadows": [
                            {
                                "dx": _num(shadow.dx, 2),
                                "dy": _num(shadow.dy, 2),
                                "r": _num(max(0.0, _finite(shadow.blur, 0.0)), 2),
                                "color": _agc_color(shadow.hex_color, shadow.alpha),
                            }
                        ]
                    },
                    "visible": True,
                }
            )
        if blur is not None and _finite(blur.amount, 0.0) > 0:
            amt = max(0.0, min(50.0, _finite(blur.amount, 16.0)))
            is_bg = bool(blur.background)
            if is_bg:
                self.background_blurs += 1
                bright = max(-50.0, min(50.0, _finite(blur.brightness, 0.0)))
                fill_op = _clamp01(blur.fill_opacity)
            else:
                self.object_blurs += 1
                bright = 0.0
                fill_op = 1.0
            filters.append(
                {
                    "type": "uxdesign#blur",
                    "global": True,
                    "params": {
                        "blurAmount": _num(amt, 2),
                        "brightnessAmount": _num(bright, 2),
                        "fillOpacity": _num(fill_op, 4),
                        "backgroundEffect": is_bg,
                    },
                    "visible": True,
                }
            )
        return filters if filters else None

    def _record_link(self, node_uid: str, source_ab_slug: str, link_to: str | None) -> None:
        if not link_to:
            return
        if link_to == PREVIOUS_ARTBOARD:
            bucket = self.interactions.setdefault(node_uid, [])
            ix_uid = str(uuid.uuid5(XD_NAMESPACE, f"ix:{node_uid}:{len(bucket)}:previous"))
            bucket.append(
                {
                    "id": ix_uid,
                    "triggerEvent": "tap",
                    "action": "previous-artboard",
                    "properties": {
                        "transition": "dissolve",
                        "duration": 0.2,
                        "easing": "ease-out",
                        "preserveScrollPosition": False,
                        "voiceLocale": "en-us",
                    },
                }
            )
            self.link_count += 1
            self.previous_links_count += 1
            return
        dest_uid = self.artboard_uid_by_slug.get(link_to)
        if dest_uid is None:
            self.skipped_links.append((source_ab_slug, link_to))
            return
        src_ab_uid = self.artboard_uid_by_slug.get(source_ab_slug)
        if dest_uid == src_ab_uid:
            self.self_links_skipped += 1
            return
        bucket = self.interactions.setdefault(node_uid, [])
        ix_uid = str(uuid.uuid5(XD_NAMESPACE, f"ix:{node_uid}:{len(bucket)}:{dest_uid}"))
        bucket.append(
            {
                "id": ix_uid,
                "triggerEvent": "tap",
                "action": "artboard-transition",
                "properties": {
                    "destination": dest_uid,
                    "transition": "dissolve",
                    "duration": 0.25,
                    "easing": "ease-out",
                    "preserveScrollPosition": False,
                    "voiceLocale": "en-us",
                },
            }
        )
        self.link_count += 1

    def _record_artboard_escape(self, ab: Artboard) -> None:
        target = ab.escape_to
        if not target:
            return
        if target == PREVIOUS_ARTBOARD:
            bucket = self.interactions.setdefault(ab.uid, [])
            ix_uid = str(uuid.uuid5(XD_NAMESPACE, f"ix:{ab.uid}:{len(bucket)}:esc:previous"))
            bucket.append(
                {
                    "id": ix_uid,
                    "triggerEvent": "keys-gamepad",
                    "action": "previous-artboard",
                    "properties": {
                        "keysGamepadDevice": "keyboard",
                        "keysGamepad": "Esc",
                        "keysGamepadPrintedBaseKey": "Esc",
                        "transition": "dissolve",
                        "duration": 0.2,
                        "easing": "ease-out",
                        "preserveScrollPosition": False,
                        "voiceLocale": "en-us",
                    },
                }
            )
            self.link_count += 1
            self.escape_links_count += 1
            return
        dest_uid = self.artboard_uid_by_slug.get(target)
        if dest_uid is None:
            self.skipped_links.append((ab.slug, target))
            return
        if dest_uid == ab.uid:
            self.self_links_skipped += 1
            return
        bucket = self.interactions.setdefault(ab.uid, [])
        ix_uid = str(uuid.uuid5(XD_NAMESPACE, f"ix:{ab.uid}:{len(bucket)}:esc:{dest_uid}"))
        bucket.append(
            {
                "id": ix_uid,
                "triggerEvent": "keys-gamepad",
                "action": "artboard-transition",
                "properties": {
                    "destination": dest_uid,
                    "keysGamepadDevice": "keyboard",
                    "keysGamepad": "Esc",
                    "keysGamepadPrintedBaseKey": "Esc",
                    "transition": "dissolve",
                    "duration": 0.2,
                    "easing": "ease-out",
                    "preserveScrollPosition": False,
                    "voiceLocale": "en-us",
                },
            }
        )
        self.link_count += 1
        self.escape_links_count += 1

    def _apply_radii(self, shape: dict, radius: float | tuple[float, float, float, float]) -> None:
        if isinstance(radius, (tuple, list)):
            radii = [_num(max(0.0, _finite(r, 0.0)), 3) for r in radius[:4]]
            while len(radii) < 4:
                radii.append(0)
            if any(r > 0 for r in radii):
                shape["r"] = radii
        elif _finite(radius, 0.0) > 0:
            rv = _num(max(0.0, _finite(radius, 0.0)), 3)
            shape["r"] = [rv, rv, rv, rv]

    def _compile_node(self, node, ab_slug: str, path_idx: str) -> dict | None:
        self.node_count += 1
        uid = _node_uid(ab_slug, path_idx, getattr(node, "name", type(node).__name__))

        if isinstance(node, ImageRect):
            x_pos = _finite(node.x, 0.0)
            y_pos = _finite(node.y, 0.0)
            box_w = max(0.0, _finite(node.width, 0.0))
            box_h = max(0.0, _finite(node.height, 0.0))
            sb_raw = (node.scale_behavior or "cover").lower()
            if sb_raw in ("contain", "fit"):
                _mime, _raw, src_w, src_h, _fn = read_image_info(node.image_path)
                if src_w > 0 and src_h > 0 and box_w > 0 and box_h > 0:
                    fit_scale = min(box_w / src_w, box_h / src_h)
                    fit_w = src_w * fit_scale
                    fit_h = src_h * fit_scale
                    x_pos += (box_w - fit_w) / 2.0
                    y_pos += (box_h - fit_h) / 2.0
                    box_w = fit_w
                    box_h = fit_h
                pattern_sb = "cover"
            elif sb_raw == "fill":
                pattern_sb = "fill"
            else:
                pattern_sb = "cover"

            shape: dict = {
                "type": "rect",
                "x": 0,
                "y": 0,
                "width": _num(box_w, 3),
                "height": _num(box_h, 3),
            }
            self._apply_radii(shape, node.radius)
            style: dict = {"fill": self._register_image(node.image_path, pattern_sb)}
            st = self._compile_stroke(node.stroke, node.stroke_width, 1.0)
            if st is not None:
                style["stroke"] = st
            op = _clamp01(node.opacity)
            if op < 0.999:
                style["opacity"] = _num(op, 4)
            flt = self._compile_filters(node.shadow, node.blur)
            if flt is not None:
                style["filters"] = flt

            self._record_link(uid, ab_slug, node.link_to)
            return {
                "type": "shape",
                "id": uid,
                "name": node.name,
                "meta": {"ux": {"nameL10N": "SHAPE_RECTANGLE", "hasCustomName": True}},
                "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": _num(x_pos), "ty": _num(y_pos)},
                "style": style,
                "shape": shape,
            }

        if isinstance(node, Rect):
            shape = {
                "type": "rect",
                "x": 0,
                "y": 0,
                "width": _num(max(0.0, _finite(node.width, 0.0)), 3),
                "height": _num(max(0.0, _finite(node.height, 0.0)), 3),
            }
            self._apply_radii(shape, node.radius)

            fill_val = node.fill
            if node.blur is not None and node.blur.background and fill_val is None:
                fill_val = "#203847"
            style = {"fill": self._compile_fill(fill_val, node.fill_alpha)}
            st = self._compile_stroke(node.stroke, node.stroke_width, node.stroke_alpha, node.dash)
            if st is not None:
                style["stroke"] = st
            op = _clamp01(node.opacity)
            if op < 0.999:
                style["opacity"] = _num(op, 4)
            flt = self._compile_filters(node.shadow, node.blur)
            if flt is not None:
                style["filters"] = flt

            self._record_link(uid, ab_slug, node.link_to)
            return {
                "type": "shape",
                "id": uid,
                "name": node.name,
                "meta": {"ux": {"nameL10N": "SHAPE_RECTANGLE", "hasCustomName": True}},
                "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": _num(node.x), "ty": _num(node.y)},
                "style": style,
                "shape": shape,
            }

        if isinstance(node, Circle):
            r = _num(max(0.0, _finite(node.r, 0.0)), 3)
            fill_val = node.fill
            if node.blur is not None and node.blur.background and fill_val is None:
                fill_val = "#203847"
            style = {"fill": self._compile_fill(fill_val, node.fill_alpha)}
            st = self._compile_stroke(node.stroke, node.stroke_width, 1.0)
            if st is not None:
                style["stroke"] = st
            op = _clamp01(node.opacity)
            if op < 0.999:
                style["opacity"] = _num(op, 4)
            flt = self._compile_filters(node.shadow, node.blur)
            if flt is not None:
                style["filters"] = flt

            self._record_link(uid, ab_slug, node.link_to)
            return {
                "type": "shape",
                "id": uid,
                "name": node.name,
                "meta": {"ux": {"nameL10N": "SHAPE_ELLIPSE", "hasCustomName": True}},
                "transform": {
                    "a": 1,
                    "b": 0,
                    "c": 0,
                    "d": 1,
                    "tx": _num(node.cx - node.r),
                    "ty": _num(node.cy - node.r),
                },
                "style": style,
                "shape": {"type": "circle", "cx": r, "cy": r, "r": r},
            }

        if isinstance(node, Line):
            min_x = min(_finite(node.x1), _finite(node.x2))
            min_y = min(_finite(node.y1), _finite(node.y2))
            style = {}
            st = self._compile_stroke(node.stroke, node.stroke_width, 1.0, node.dash)
            if st is not None:
                st["align"] = "center"
                style["stroke"] = st
            op = _clamp01(node.opacity)
            if op < 0.999:
                style["opacity"] = _num(op, 4)

            return {
                "type": "shape",
                "id": uid,
                "name": node.name,
                "meta": {"ux": {"nameL10N": "SHAPE_LINE", "hasCustomName": True}},
                "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": _num(min_x), "ty": _num(min_y)},
                "style": style,
                "shape": {
                    "type": "line",
                    "x1": _num(_finite(node.x1) - min_x),
                    "y1": _num(_finite(node.y1) - min_y),
                    "x2": _num(_finite(node.x2) - min_x),
                    "y2": _num(_finite(node.y2) - min_y),
                },
            }

        if isinstance(node, Path):
            vb_w = _finite(node.viewbox_w, 24.0) or 24.0
            vb_h = _finite(node.viewbox_h, 24.0) or 24.0
            sx = _finite(node.width, vb_w) / vb_w
            sy = _finite(node.height, vb_h) / vb_h
            scaled_d = scale_svg_path_d(node.d, sx, sy)
            fill_val = node.fill
            if node.blur is not None and node.blur.background and fill_val is None:
                fill_val = "#203847"
            style = {"fill": self._compile_fill(fill_val, 1.0)}
            st = self._compile_stroke(node.stroke, node.stroke_width, 1.0)
            if st is not None:
                st["align"] = "center"
                style["stroke"] = st
            op = _clamp01(node.opacity)
            if op < 0.999:
                style["opacity"] = _num(op, 4)
            flt = self._compile_filters(None, node.blur)
            if flt is not None:
                style["filters"] = flt

            self._record_link(uid, ab_slug, node.link_to)
            return {
                "type": "shape",
                "id": uid,
                "name": node.name,
                "meta": {"ux": {"nameL10N": "SHAPE_PATH", "hasCustomName": True}},
                "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": _num(node.x), "ty": _num(node.y)},
                "style": style,
                "shape": {"type": "path", "path": scaled_d},
            }

        if isinstance(node, Text):
            fs = max(1.0, _finite(node.font_size, 13.0))
            fam, ps_name, fstyle = _font_meta(node.font_family, node.font_weight)
            raw_text = str(node.text)
            lines_raw = raw_text.split("\n")
            lh = _finite(node.line_height, fs * 1.32) if node.line_height else fs * 1.32
            has_width = node.width is not None and _finite(node.width, 0.0) > 0
            box_w = _finite(node.width, 0.0) if has_width else 0.0

            estimated_w = len(raw_text) * fs * 0.56
            is_area = ("\n" in raw_text) or (has_width and estimated_w > box_w * 1.05)

            r, g, b, base_a = parse_color_rgba(node.color)
            fill_argb = (int(round(_clamp01(base_a) * 255)) << 24) | (r << 16) | (g << 8) | b

            style = {
                "fill": {"type": "solid", "color": _agc_color(node.color, 1.0)},
                "font": {
                    "postscriptName": ps_name,
                    "family": fam,
                    "style": fstyle,
                    "size": _num(fs, 2),
                },
            }
            text_attrs: dict = {}
            if node.align in ("left", "center", "right"):
                text_attrs["paragraphAlign"] = node.align
            op = _clamp01(node.opacity)
            if op < 0.999:
                style["opacity"] = _num(op, 4)

            if is_area:
                area_w = box_w if has_width else max(estimated_w, fs * 2.0)
                area_h = (
                    _finite(node.height, max(lh * len(lines_raw), fs * 1.4))
                    if node.height
                    else max(lh * len(lines_raw), fs * 1.4)
                )
                frame = {
                    "type": "area",
                    "width": _num(area_w, 2),
                    "height": _num(area_h, 2),
                }
                text_attrs["lineHeight"] = _num(lh, 2)
                tx = _finite(node.x, 0.0)
                ty = _finite(node.y, 0.0)
                paragraphs: list[dict] = []
                cursor = 0
                for li, line_str in enumerate(lines_raw):
                    start = cursor
                    end = start + len(line_str)
                    cursor = end + 1
                    paragraphs.append(
                        {
                            "lines": [
                                [
                                    {
                                        "from": start,
                                        "to": end,
                                        "x": 0,
                                        "y": _num(fs * 0.85 + li * lh, 3),
                                    }
                                ]
                            ]
                        }
                    )
            else:
                frame = {"type": "positioned"}
                tx = _finite(node.x, 0.0)
                if has_width:
                    if node.align == "center":
                        tx += box_w / 2.0
                    elif node.align == "right":
                        tx += box_w
                ty = _finite(node.y, 0.0) + fs * 0.82
                paragraphs = [
                    {
                        "lines": [
                            [
                                {
                                    "from": 0,
                                    "to": len(raw_text),
                                    "x": 0,
                                    "y": 0,
                                }
                            ]
                        ]
                    }
                ]

            if text_attrs:
                style["textAttributes"] = text_attrs

            self._record_link(uid, ab_slug, node.link_to)
            return {
                "type": "text",
                "id": uid,
                "name": node.name,
                "meta": {
                    "ux": {
                        "hasCustomName": True,
                        "singleTextObject": True,
                        "rangedStyles": [
                            {
                                "length": len(raw_text),
                                "fontFamily": fam,
                                "fontStyle": fstyle,
                                "fontSize": _num(fs, 2),
                                "charSpacing": 0,
                                "underline": False,
                                "textTransform": "none",
                                "fill": {"value": fill_argb},
                            }
                        ],
                    }
                },
                "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": _num(tx, 3), "ty": _num(ty, 3)},
                "style": style,
                "text": {
                    "frame": frame,
                    "paragraphs": paragraphs,
                    "rawText": raw_text,
                },
            }

        if isinstance(node, Group):
            compiled_children = []
            for ci, child in enumerate(node.children):
                cc = self._compile_node(child, ab_slug, f"{path_idx}.{ci}")
                if cc is not None:
                    compiled_children.append(cc)

            out: dict = {
                "type": "group",
                "id": uid,
                "name": node.name,
                "meta": {"ux": {"nameL10N": "SHAPE_GROUP", "hasCustomName": True}},
                "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": _num(node.x), "ty": _num(node.y)},
                "group": {"children": compiled_children},
            }
            style = {}
            op = _clamp01(node.opacity)
            if op < 0.999:
                style["opacity"] = _num(op, 4)
            flt = self._compile_filters(node.shadow, node.blur)
            if flt is not None:
                style["filters"] = flt
            if style:
                out["style"] = style

            self._record_link(uid, ab_slug, node.link_to)
            return out

        return None

    def compile_artboard_agc(self, ab: Artboard) -> dict:
        self._record_artboard_escape(ab)
        children = []
        ab_x = _finite(ab.x, 0.0)
        ab_y = _finite(ab.y, 0.0)
        for idx, child in enumerate(ab.children):
            cc = self._compile_node(child, ab.slug, str(idx))
            if cc is not None:
                # Adobe XD expects direct top-level children of artboard.children in
                # global pasteboard coordinates; nested group children remain relative.
                tr = cc.get("transform")
                if isinstance(tr, dict):
                    tr["tx"] = _num(_finite(tr.get("tx", 0.0)) + ab_x, 3)
                    tr["ty"] = _num(_finite(tr.get("ty", 0.0)) + ab_y, 3)
                children.append(cc)
        return {
            "version": "1.5.0",
            "children": [
                {
                    "type": "artboard",
                    "id": ab.uid,
                    "name": ab.name,
                    "meta": {
                        "ux": {
                            "nameL10N": "SHAPE_RECTANGLE",
                            "hasCustomName": True,
                            "constraintsDisabled": True,
                        }
                    },
                    "style": {"fill": self._compile_fill(ab.fill, 1.0)},
                    "artboard": {
                        "children": children,
                        "meta": {"ux": {"path": ab.uid}},
                        "ref": ab.uid,
                    },
                }
            ],
            "resources": {"href": "/resources/graphics/graphicContent.agc"},
            "artboards": {"href": "/resources/graphics/graphicContent.agc"},
        }

    def compile_resources_agc(self) -> dict:
        ts_ms = 1735426800000
        swatches_out = []
        elements: list[dict] = []
        elem_idx = 0

        for idx, sw in enumerate(self.doc.swatches):
            r, g, b, base_a = parse_color_rgba(sw.hex_color)
            eff_a = _clamp01(base_a * sw.alpha)
            sw_name = clean_xd_asset_name(sw.name)
            sw_uid = slug_to_uid(f"swatch:{idx}:{sw.name}:{sw.hex_color}")
            swatches_out.append(
                {
                    "id": sw_uid,
                    "name": sw_name,
                    "mode": "RGB",
                    "value": {"r": r, "g": g, "b": b},
                    "alpha": _num(eff_a, 4),
                }
            )
            elements.append(
                {
                    "id": slug_to_uid(f"dl:color:{idx}:{sw.name}:{sw.hex_color}"),
                    "type": "application/vnd.adobe.element.color+dcx",
                    "name": sw_name,
                    "displayName": sw_name,
                    "created": ts_ms,
                    "modified": ts_ms,
                    "index": elem_idx,
                    "listViewPosition": idx,
                    "representations": [
                        {
                            "id": slug_to_uid(f"dl:color:rep:{idx}:{sw.name}:{sw.hex_color}"),
                            "type": "application/vnd.adobe.xdcolor+json",
                            "relationship": "primary",
                            "content": _agc_color(sw.hex_color, sw.alpha),
                        }
                    ],
                }
            )
            elem_idx += 1

        for gidx, ga in enumerate(self.doc.gradients):
            grad = ga.gradient
            ga_name = clean_xd_asset_name(ga.name)
            rep_type = (
                "application/vnd.adobe.xdlineargradient+json"
                if isinstance(grad, LinearGradient)
                else "application/vnd.adobe.xdradialgradient+json"
            )
            stops_content = [
                {
                    "stop": _num(_clamp01(s.offset), 4),
                    "color": _agc_color(s.hex_color, s.alpha),
                }
                for s in grad.stops
            ]
            elements.append(
                {
                    "id": slug_to_uid(f"dl:gradient:{gidx}:{ga.name}"),
                    "type": "application/vnd.adobe.element.gradient+dcx",
                    "name": ga_name,
                    "displayName": ga_name,
                    "created": ts_ms,
                    "modified": ts_ms,
                    "index": elem_idx,
                    "listViewPosition": gidx,
                    "representations": [
                        {
                            "id": slug_to_uid(f"dl:gradient:rep:{gidx}:{ga.name}"),
                            "type": rep_type,
                            "relationship": "primary",
                            "content": stops_content,
                        }
                    ],
                }
            )
            elem_idx += 1

        for cidx, cs in enumerate(self.doc.character_styles):
            fam, _ps_name, fstyle = _font_meta(cs.font_family, cs.font_weight)
            cs_name = clean_xd_asset_name(cs.name)
            elements.append(
                {
                    "id": slug_to_uid(f"dl:charstyle:{cidx}:{cs.name}"),
                    "type": "application/vnd.adobe.element.characterstyle+dcx",
                    "name": cs_name,
                    "displayName": cs_name,
                    "created": ts_ms,
                    "modified": ts_ms,
                    "index": elem_idx,
                    "listViewPosition": cidx,
                    "representations": [
                        {
                            "id": slug_to_uid(f"dl:charstyle:rep:{cidx}:{cs.name}"),
                            "type": "application/vnd.adobe.characterstyle+json",
                            "relationship": "primary",
                            "content": {
                                "fontFamily": fam,
                                "fontStyle": fstyle,
                                "fontSize": _num(max(1.0, _finite(cs.font_size, 13.0)), 2),
                                "fontColor": _agc_color(cs.color, 1.0),
                                "charSpacing": _num(_finite(cs.char_spacing, 0.0), 2),
                                "lineSpacing": _num(_finite(cs.line_spacing, 0.0), 2),
                                "underline": bool(cs.underline),
                                "strikethrough": bool(cs.strikethrough),
                                "linkId": "",
                                "textTransform": cs.text_transform or "none",
                                "textScript": "none",
                            },
                        }
                    ],
                }
            )
            elem_idx += 1

        symbols_out: list[dict] = []
        stateful_symbols = 0
        component_states = 0
        saved_nodes = self.node_count
        saved_links = self.link_count
        saved_prev_links = self.previous_links_count
        saved_esc_links = self.escape_links_count
        saved_ix = dict(self.interactions)
        saved_skipped = list(self.skipped_links)
        saved_self_skipped = self.self_links_skipped
        saved_obj_b = self.object_blurs
        saved_bg_b = self.background_blurs
        for sidx, comp in enumerate(self.doc.components):
            sym_children = []
            scope = f"symbol:{comp.slug}"
            for ch_i, child in enumerate(comp.children):
                cc = self._compile_node(child, scope, str(ch_i))
                if cc is not None:
                    sym_children.append(cc)
            sym_id = slug_to_uid(f"symbol:{comp.slug}")
            sym_w = _num(max(0.0, _finite(comp.width, 0.0)), 2)
            sym_h = _num(max(0.0, _finite(comp.height, 0.0)), 2)
            sym_meta_ux: dict = {
                "nameL10N": "SHAPE_SYMBOL",
                "hasCustomName": True,
                "symbolId": sym_id,
                "width": sym_w,
                "height": sym_h,
                "modTime": ts_ms,
                "listViewPosition": sidx,
            }
            if comp.states:
                stateful_symbols += 1
                default_ix_list: list[dict] = []
                compiled_states: list[dict] = []
                for st_idx, st in enumerate(comp.states):
                    component_states += 1
                    st_id = slug_to_uid(f"symbol:state:{comp.slug}:{st.slug}")
                    st_scope = f"symbol:{comp.slug}:state:{st.slug}"
                    st_children = []
                    for ch_i, child in enumerate(st.children):
                        cc = self._compile_node(child, st_scope, str(ch_i))
                        if cc is not None:
                            st_children.append(cc)
                    st_w = _num(
                        max(0.0, _finite(st.width if st.width is not None else comp.width, 0.0)),
                        2,
                    )
                    st_h = _num(
                        max(0.0, _finite(st.height if st.height is not None else comp.height, 0.0)),
                        2,
                    )
                    sync_map = _build_sync_map(sym_children, st_children)
                    state_meta_ux: dict = {
                        "hasCustomName": True,
                        "symbolId": sym_id,
                        "width": st_w,
                        "height": st_h,
                        "componentType": "componentNoBounds",
                        "modTime": ts_ms,
                        "syncMap": sync_map,
                        "stateId": st_id,
                        "listViewPosition": st_idx,
                    }
                    if st.return_trigger:
                        state_meta_ux["interactions"] = [
                            {
                                "guid": slug_to_uid(
                                    f"symbol:state:ret:{comp.slug}:{st.slug}:{st.return_trigger}"
                                ),
                                "inherited": False,
                                "enabled": True,
                                "valid": True,
                                "data": {
                                    "interaction": {
                                        "triggerEvent": st.return_trigger,
                                        "action": "state-transition",
                                        "properties": {
                                            "transition": st.transition,
                                            "duration": _num(max(0.0, _finite(st.duration, 0.2)), 2),
                                            "easing": st.easing,
                                            "preserveScrollPosition": False,
                                            "voiceLocale": "en-us",
                                            "destination": sym_id,
                                        },
                                    },
                                    "version": "0.24",
                                },
                            }
                        ]
                    compiled_states.append(
                        {
                            "type": "group",
                            "name": clean_xd_asset_name(st.name),
                            "id": st_id,
                            "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": 0, "ty": 0},
                            "meta": {"ux": state_meta_ux},
                            "group": {"children": st_children},
                        }
                    )
                    if st.trigger in ("hover", "tap"):
                        default_ix_list.append(
                            {
                                "guid": slug_to_uid(
                                    f"symbol:state:ix:{comp.slug}:{st.slug}:{st.trigger}"
                                ),
                                "inherited": False,
                                "enabled": True,
                                "valid": True,
                                "data": {
                                    "interaction": {
                                        "triggerEvent": st.trigger,
                                        "action": "state-transition",
                                        "properties": {
                                            "transition": st.transition,
                                            "duration": _num(max(0.0, _finite(st.duration, 0.2)), 2),
                                            "easing": st.easing,
                                            "preserveScrollPosition": False,
                                            "voiceLocale": "en-us",
                                            "destination": st_id,
                                        },
                                    },
                                    "version": "0.24",
                                },
                            }
                        )
                sym_meta_ux["componentType"] = "componentNoBounds"
                sym_meta_ux["stateId"] = sym_id
                sym_meta_ux["interactions"] = default_ix_list
                sym_meta_ux["states"] = compiled_states
            else:
                sym_meta_ux["componentType"] = "component"

            symbols_out.append(
                {
                    "type": "group",
                    "name": clean_xd_asset_name(comp.name),
                    "meta": {"ux": sym_meta_ux},
                    "id": slug_to_uid(f"symbol:node:{comp.slug}"),
                    "transform": {"a": 1, "b": 0, "c": 0, "d": 1, "tx": 0, "ty": 0},
                    "group": {"children": sym_children},
                }
            )
        # Keep artboard node/link stats unaffected by reusable symbol master compilation.
        self.node_count = saved_nodes
        self.link_count = saved_links
        self.previous_links_count = saved_prev_links
        self.escape_links_count = saved_esc_links
        self.interactions = saved_ix
        self.skipped_links = saved_skipped
        self.self_links_skipped = saved_self_skipped
        self.object_blurs = saved_obj_b
        self.background_blurs = saved_bg_b

        artboards_dict = {}
        for ab in self.doc.artboards:
            vp_h = ab.viewport_height if ab.viewport_height is not None else ab.height
            artboards_dict[ab.uid] = {
                "name": ab.name,
                "x": _num(ab.x),
                "y": _num(ab.y),
                "width": _num(ab.width),
                "height": _num(ab.height),
                "viewportHeight": _num(vp_h),
                "hasCustomName": True,
            }

        self._dl_element_count = len(elements)
        self._symbol_count = len(symbols_out)
        self._stateful_symbol_count = stateful_symbols
        self._component_state_count = component_states
        return {
            "version": "1.5.0",
            "children": [],
            "resources": {
                "gradients": self.gradients,
                "clipPaths": {},
                "meta": {
                    "ux": {
                        "symbols": symbols_out,
                        "symbolsMetadata": {
                            "haveNestedSymbolsBeenMigrated": True,
                            "usingNestedSymbolSyncing": True,
                        },
                        "colorSwatches": swatches_out,
                        "documentLibrary": {
                            "version": 4,
                            "isStickerSheet": bool(self.doc.is_sticker_sheet),
                            "elements": elements,
                        },
                        "gridDefaults": {
                            "defaultGrid": None,
                            "layoutOverrides": None,
                        },
                        "colorProfile": "unmanaged",
                    }
                },
            },
            "artboards": artboards_dict,
        }


def _json_bytes(obj: dict) -> bytes:
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def _new_zipinfo(arcname: str, compress_type: int) -> zipfile.ZipInfo:
    zi = zipfile.ZipInfo(filename=arcname, date_time=(2026, 1, 1, 0, 0, 0))
    zi.compress_type = compress_type
    zi.create_system = 0
    zi.external_attr = 0
    zi.extra = b""
    zi.flag_bits = 0x800
    return zi


def compile_xd(doc: Document, out_path: str | FilePath, home_slug: str | None = None) -> dict:
    """Compile a Document scenegraph into a genuine Adobe XD (.xd) UCF archive."""
    out_file = FilePath(out_path)
    out_file.parent.mkdir(parents=True, exist_ok=True)

    builder = _XdBuilder(doc, home_slug=home_slug)
    artboard_agcs: dict[str, bytes] = {}
    artwork_children: list[dict] = [
        {
            "id": slug_to_uid("manifest:pasteboard"),
            "name": "pasteboard",
            "path": "pasteboard",
            "children": [
                {
                    "id": slug_to_uid("manifest:pasteboard:graphics"),
                    "name": "graphics",
                    "path": "graphics",
                    "components": [
                        {
                            "id": slug_to_uid("manifest:pasteboard:agc"),
                            "state": "unmodified",
                            "name": "",
                            "path": "graphicContent.agc",
                            "type": "application/vnd.adobe.agc.graphicsTree+json",
                            "rel": "primary",
                        }
                    ],
                }
            ],
        }
    ]

    for ab in doc.artboards:
        ab_folder = f"artboard-{ab.uid}"
        arc_path = f"artwork/{ab_folder}/graphics/graphicContent.agc"
        artboard_agcs[arc_path] = _json_bytes(builder.compile_artboard_agc(ab))
        vp_h = ab.viewport_height if ab.viewport_height is not None else ab.height
        artwork_children.append(
            {
                "id": ab.uid,
                "name": ab.name,
                "path": ab_folder,
                "uxdesign#bounds": {
                    "x": _num(ab.x),
                    "y": _num(ab.y),
                    "width": _num(ab.width),
                    "height": _num(ab.height),
                },
                "uxdesign#viewport": {"height": _num(vp_h)},
                "children": [
                    {
                        "id": slug_to_uid(f"manifest:{ab.uid}:graphics"),
                        "name": "graphics",
                        "path": "graphics",
                        "components": [
                            {
                                "id": slug_to_uid(f"manifest:{ab.uid}:agc"),
                                "state": "unmodified",
                                "name": "",
                                "path": "graphicContent.agc",
                                "type": "application/vnd.adobe.agc.graphicsTree+json",
                                "rel": "primary",
                            }
                        ],
                    }
                ],
            }
        )

    resources_agc_bytes = _json_bytes(builder.compile_resources_agc())
    pasteboard_agc_bytes = _json_bytes(
        {
            "version": "1.5.0",
            "children": [],
            "resources": {"href": "/resources/graphics/graphicContent.agc"},
            "artboards": {"href": "/resources/graphics/graphicContent.agc"},
        }
    )
    interactions_bytes = _json_bytes(
        {
            "version": "0.24",
            "homeArtboard": builder.home_artboard_uid,
            "interactions": builder.interactions,
        }
    )

    h = hashlib.sha256()
    h.update(b"7zlaf-xd-v1\x00")
    h.update(doc.title.encode("utf-8"))
    h.update(b"\x00")
    h.update(doc.version.encode("utf-8"))
    h.update(b"\x00")
    for label, blob in (
        (b"resources", resources_agc_bytes),
        (b"pasteboard", pasteboard_agc_bytes),
    ):
        h.update(label + b":" + str(len(blob)).encode("ascii") + b":")
        h.update(blob)
        h.update(b"\x00")
    for arc_path in sorted(artboard_agcs.keys()):
        blob = artboard_agcs[arc_path]
        h.update(b"artboard:" + arc_path.encode("utf-8") + b":" + str(len(blob)).encode("ascii") + b":")
        h.update(blob)
        h.update(b"\x00")
    h.update(b"interactions:" + str(len(interactions_bytes)).encode("ascii") + b":")
    h.update(interactions_bytes)
    h.update(b"\x00")
    for md5 in sorted(builder.image_resources.keys()):
        h.update(b"image:" + md5.encode("ascii") + b"\x00")
    content_sha256 = h.hexdigest()
    digest32 = content_sha256[:32]

    doc_id = slug_to_uid(f"document:{doc.title}:{doc.version}:{digest32}")
    ux_id = slug_to_uid(f"uxdesign:{doc.title}:{doc.version}:{digest32}")
    serial_id = slug_to_uid(f"serial:{doc.title}:{doc.version}:{digest32}")
    fixed_iso = "2026-12-29T00:00:00Z"

    thumb_bytes, thumb_w, thumb_h = _load_rendition_png()
    metadata_bytes = _build_metadata_xml(doc_id, doc.title, fixed_iso)

    resource_components = [
        {
            "id": slug_to_uid(f"manifest:res:{md5}"),
            "state": "unmodified",
            "name": "",
            "path": md5,
            "type": mime,
            "rel": "primary",
        }
        for md5, (mime, _raw, _w, _h, _fn) in sorted(builder.image_resources.items())
    ]

    manifest = {
        "id": doc_id,
        "name": doc.title,
        "type": XD_MIMETYPE_STR,
        "version": "1.5.0",
        "manifest-format-version": 6,
        "state": "unmodified",
        "uxdesign#id": ux_id,
        "uxdesign#compositeID": doc_id,
        "uxdesign#version": "2.11",
        "uxdesign#prototypeName": doc.title,
        "uxdesign#specName": doc.title,
        "uxdesign#hotspotHints": "true",
        "uxdesign#allowComments": "true",
        "uxdesign#includeAssets": "true",
        "uxdesign#serializationId": serial_id,
        "children": [
            {
                "id": slug_to_uid("manifest:artwork"),
                "name": "artwork",
                "path": "artwork",
                "children": artwork_children,
            },
            {
                "id": slug_to_uid("manifest:resources"),
                "name": "resources",
                "path": "resources",
                "components": resource_components,
                "children": [
                    {
                        "id": slug_to_uid("manifest:resources:graphics"),
                        "name": "graphics",
                        "path": "graphics",
                        "components": [
                            {
                                "id": slug_to_uid("manifest:resources:agc"),
                                "state": "unmodified",
                                "name": "",
                                "path": "graphicContent.agc",
                                "type": "application/vnd.adobe.agc.graphicsTree+json",
                                "rel": "primary",
                            }
                        ],
                    }
                ],
            },
            {
                "id": slug_to_uid("manifest:interactions"),
                "name": "interactions",
                "path": "interactions",
                "components": [
                    {
                        "id": slug_to_uid("manifest:interactions:json"),
                        "state": "unmodified",
                        "name": "interactions",
                        "path": "interactions.json",
                        "type": "application/vnd.adobe.uxdesign.interactions+json",
                        "rel": "primary",
                    }
                ],
            },
        ],
        "components": [
            {
                "id": slug_to_uid("manifest:thumbnail"),
                "state": "unmodified",
                "path": "thumbnail.png",
                "name": "thumbnail",
                "type": "image/png",
                "width": thumb_w,
                "height": thumb_h,
                "rel": "thumbnail",
            },
            {
                "id": slug_to_uid("manifest:preview"),
                "state": "unmodified",
                "path": "preview.png",
                "name": "preview",
                "type": "image/png",
                "width": thumb_w,
                "height": thumb_h,
                "rel": "preview",
            },
            {
                "id": slug_to_uid("manifest:metadata"),
                "state": "unmodified",
                "path": "META-INF/metadata.xml",
                "name": "xmp-metadata",
                "type": "application/rdf+xml",
                "rel": "metadata",
            },
        ],
    }
    manifest_bytes = _json_bytes(manifest)

    with zipfile.ZipFile(out_file, mode="w", allowZip64=False) as zf:
        # Entry 0 MUST be uncompressed mimetype with no extra fields.
        mi = zipfile.ZipInfo(filename="mimetype", date_time=(2026, 1, 1, 0, 0, 0))
        mi.compress_type = zipfile.ZIP_STORED
        mi.create_system = 0
        mi.external_attr = 0
        mi.extra = b""
        mi.flag_bits = 0
        zf.writestr(mi, XD_MIMETYPE, compress_type=zipfile.ZIP_STORED)

        zf.writestr(_new_zipinfo("manifest", zipfile.ZIP_DEFLATED), manifest_bytes)
        zf.writestr(_new_zipinfo("META-INF/metadata.xml", zipfile.ZIP_STORED), metadata_bytes)
        zf.writestr(
            _new_zipinfo("artwork/pasteboard/graphics/graphicContent.agc", zipfile.ZIP_DEFLATED),
            pasteboard_agc_bytes,
        )
        for arc_path in sorted(artboard_agcs.keys()):
            zf.writestr(_new_zipinfo(arc_path, zipfile.ZIP_DEFLATED), artboard_agcs[arc_path])
        zf.writestr(_new_zipinfo("interactions/interactions.json", zipfile.ZIP_DEFLATED), interactions_bytes)
        for md5 in sorted(builder.image_resources.keys()):
            _mime, raw_bytes, _w, _h, _fn = builder.image_resources[md5]
            zf.writestr(_new_zipinfo(f"resources/{md5}", zipfile.ZIP_STORED), raw_bytes)
        zf.writestr(_new_zipinfo("resources/graphics/graphicContent.agc", zipfile.ZIP_DEFLATED), resources_agc_bytes)
        zf.writestr(_new_zipinfo("thumbnail.png", zipfile.ZIP_STORED), thumb_bytes)
        zf.writestr(_new_zipinfo("preview.png", zipfile.ZIP_STORED), thumb_bytes)

    return {
        "path": str(out_file),
        "bytes": out_file.stat().st_size,
        "artboards": len(doc.artboards),
        "swatches": len(doc.swatches),
        "character_styles": len(doc.character_styles),
        "gradient_assets": len(doc.gradients),
        "components": len(doc.components),
        "document_library_elements": getattr(builder, "_dl_element_count", 0),
        "symbols": getattr(builder, "_symbol_count", 0),
        "stateful_symbols": getattr(builder, "_stateful_symbol_count", 0),
        "component_states": getattr(builder, "_component_state_count", 0),
        "gradients": len(builder.gradients),
        "images": len(builder.image_resources),
        "object_blurs": builder.object_blurs,
        "background_blurs": builder.background_blurs,
        "nodes": builder.node_count,
        "links": builder.link_count,
        "previous_links": builder.previous_links_count,
        "escape_links": builder.escape_links_count,
        "skipped_links": builder.skipped_links,
        "self_links_skipped": builder.self_links_skipped,
        "home_artboard_uid": builder.home_artboard_uid,
        "content_sha256": content_sha256,
        "manifest_id": doc_id,
        "uxdesign_id": ux_id,
        "serialization_id": serial_id,
    }
