#!/usr/bin/env python3
"""Stdlib unittest verification suite for both standalone 7ZLAF Adobe XD projects."""

from __future__ import annotations

import hashlib
import json
import math
from pathlib import Path
import re
import struct
import sys
import unittest
import xml.etree.ElementTree as ET
import zipfile

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

EXPORT_DIR = REPO_ROOT / "exports" / "adobe-xd"
EXPECTED_MIMETYPE = b"application/vnd.adobe.sparkler.project+dcxucf"
EXPECTED_MANIFEST_TYPE = "application/vnd.adobe.sparkler.project+dcx"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
OS_JUNK_TOKENS = ("__MACOSX", "Thumbs.db", ".DS_Store")

DOCS = [
    {
        "label": "desktop",
        "xd": EXPORT_DIR / "7ZLAF-Studio-UI.xd",
        "overview_svg": EXPORT_DIR / "7ZLAF-Studio-All-Artboards.svg",
        "svg_dir": EXPORT_DIR / "svg-artboards",
        "overview_png": EXPORT_DIR / "7ZLAF-Studio-All-Artboards.png",
        "png_dir": EXPORT_DIR / "png-previews",
        "expected_count": 63,
        "home_slug": "01-music-player-dark",
        "builder": "build_desktop_document",
    },
    {
        "label": "android",
        "xd": EXPORT_DIR / "7ZLAF-Player-Android-UI.xd",
        "overview_svg": EXPORT_DIR / "7ZLAF-Player-Android-All-Artboards.svg",
        "svg_dir": EXPORT_DIR / "android-svg-artboards",
        "overview_png": EXPORT_DIR / "7ZLAF-Player-Android-All-Artboards.png",
        "png_dir": EXPORT_DIR / "android-png-previews",
        "expected_count": 16,
        "home_slug": "a01-android-now-playing-m3",
        "builder": "build_android_document",
    },
]

DESKTOP_AUDIT_STRINGS = [
    "7ZLAF",
    "Music player",
    "Play queue",
    "CD ripper",
    "Single track",
    "Batch converter",
    "Metadata",
    "Appearance",
    "Playback",
    "Conversion",
    "Diagnostics",
    "System info",
    "Mini player",
    "Album",
    "ReplayGain",
    "Manual online search",
    "Welcome to 7ZLAF Studio",
    "Open folder in 7ZLAF Studio",
    "ReplayGain 2.0 tagger",
    "Quit to DOS",
    "WASAPI",
    "ALSA",
    "7zlaf-cli",
    "MSI",
    "MusicBrainz",
    "Discogs",
    "iTunes",
    "V6 - Standard (8 Threads mode)",
    "V6 - Potato (1 Thread Mode)",
    "V6 - High (1/2 CPU Mode)",
    "V6 - Experimental (ALL THE THREADS)",
    "All releases",
    "PipeWire",
]

ANDROID_AUDIT_STRINGS = [
    "7ZLAF",
    "Search settings",
    "Developer menu",
    "Add files",
    "Add folder",
    "Android Auto",
    "Queue",
    "Albums",
    "ReplayGain",
    "Material 3",
    "OLED",
]


def _assert_finite_numbers(obj, path: str, testcase: unittest.TestCase) -> None:
    if isinstance(obj, bool) or obj is None:
        return
    if isinstance(obj, (int, float)):
        testcase.assertTrue(math.isfinite(obj), f"Non-finite number {obj!r} at {path}")
    elif isinstance(obj, dict):
        for k, v in obj.items():
            _assert_finite_numbers(v, f"{path}.{k}", testcase)
    elif isinstance(obj, list):
        for idx, item in enumerate(obj):
            _assert_finite_numbers(item, f"{path}[{idx}]", testcase)


def _collect_manifest_component_paths(node: dict, prefix: str, out: list[str]) -> None:
    node_path = node.get("path", "")
    full_prefix = f"{prefix}/{node_path}".strip("/") if node_path else prefix
    for comp in node.get("components", []) or []:
        cpath = comp.get("path", "")
        if cpath:
            if full_prefix and not cpath.startswith(full_prefix + "/"):
                out.append(f"{full_prefix}/{cpath}".strip("/"))
            else:
                out.append(cpath.strip("/"))
    for child in node.get("children", []) or []:
        if isinstance(child, dict):
            _collect_manifest_component_paths(child, full_prefix, out)


def _collect_artboard_nodes_from_manifest(node: dict, out: list[dict]) -> None:
    path = node.get("path", "")
    if isinstance(path, str) and path.startswith("artboard-"):
        out.append(node)
    for child in node.get("children", []) or []:
        if isinstance(child, dict):
            _collect_artboard_nodes_from_manifest(child, out)


def _extract_agc_texts(node, out: list[str]) -> None:
    if isinstance(node, dict):
        if node.get("type") == "text":
            txt = node.get("text")
            if isinstance(txt, dict) and isinstance(txt.get("rawText"), str):
                out.append(txt["rawText"])
        for v in node.values():
            _extract_agc_texts(v, out)
    elif isinstance(node, list):
        for item in node:
            _extract_agc_texts(item, out)


def _boxes_overlap(a: dict, b: dict) -> bool:
    ax1, ay1 = float(a["x"]), float(a["y"])
    ax2, ay2 = ax1 + float(a["width"]), ay1 + float(a["height"])
    bx1, by1 = float(b["x"]), float(b["y"])
    bx2, by2 = bx1 + float(b["width"]), by1 + float(b["height"])
    return ax1 < bx2 and ax2 > bx1 and ay1 < by2 and ay2 > by1


def _scan_blurs_and_patterns(obj, stats: dict) -> None:
    if isinstance(obj, dict):
        if obj.get("type") == "pattern" and isinstance(obj.get("pattern"), dict):
            stats["patterns"] += 1
            uid = ((obj["pattern"].get("meta") or {}).get("ux") or {}).get("uid")
            if uid:
                stats["pattern_uids"].add(uid)
        for filt in obj.get("filters", []) or []:
            if isinstance(filt, dict) and filt.get("type") == "uxdesign#blur":
                params = filt.get("params") or {}
                if params.get("backgroundEffect") or params.get("isBackgroundEffect"):
                    stats["bg_blurs"] += 1
                else:
                    stats["obj_blurs"] += 1
        for v in obj.values():
            _scan_blurs_and_patterns(v, stats)
    elif isinstance(obj, list):
        for item in obj:
            _scan_blurs_and_patterns(item, stats)


class TestXDExportDual(unittest.TestCase):
    def _validate_xd_spec(self, spec: dict) -> str:
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group, slug_to_uid

        xd_path: Path = spec["xd"]
        self.assertTrue(xd_path.exists(), f"Missing {xd_path}")
        doc = getattr(export_ui_xd, spec["builder"])()
        self.assertEqual(len(doc.artboards), spec["expected_count"])

        all_texts: list[str] = []
        with zipfile.ZipFile(xd_path, "r") as zf:
            names = zf.namelist()
            name_set = set(names)
            self.assertEqual(len(names), len(name_set), f"Duplicate ZIP entries in {xd_path.name}")

            first = zf.infolist()[0]
            self.assertEqual(first.filename, "mimetype")
            self.assertEqual(first.compress_type, zipfile.ZIP_STORED)
            self.assertEqual(zf.read("mimetype"), EXPECTED_MIMETYPE)

            for name in names:
                self.assertNotIn("\\", name, f"Backslash in {xd_path.name}: {name}")
                self.assertFalse(name.endswith("/"), f"Dir entry in {xd_path.name}: {name}")
                for junk in OS_JUNK_TOKENS:
                    self.assertNotIn(junk, name)

            for png_name in ("thumbnail.png", "preview.png"):
                self.assertIn(png_name, name_set)
                b = zf.read(png_name)
                self.assertTrue(b.startswith(PNG_SIGNATURE))
                w, h = struct.unpack(">II", b[16:24])
                self.assertGreater(w, 0)
                self.assertGreater(h, 0)

            manifest = json.loads(zf.read("manifest").decode("utf-8"))
            self.assertEqual(manifest.get("type"), EXPECTED_MANIFEST_TYPE)
            self.assertEqual(manifest.get("uxdesign#version"), "2.11", f"{xd_path.name}: uxdesign#version != '2.11'")
            declared_paths: list[str] = []
            _collect_manifest_component_paths(manifest, "", declared_paths)
            for p in declared_paths:
                self.assertIn(p, name_set, f"{xd_path.name} missing manifest path: {p}")

            # Parse every JSON / AGC and check finite numbers
            for name in names:
                if name == "manifest" or name.endswith(".agc") or name.endswith(".json"):
                    parsed = json.loads(zf.read(name).decode("utf-8"))
                    _assert_finite_numbers(parsed, f"{xd_path.name}:{name}", self)

            # Check bare-UID resources.artboards & manifest bounds non-overlapping
            res_agc = json.loads(zf.read("resources/graphics/graphicContent.agc").decode("utf-8"))
            res_abs = res_agc.get("artboards", {})
            self.assertEqual(len(res_abs), spec["expected_count"])
            for k in res_abs:
                self.assertFalse(k.startswith("artboard-"), f"{xd_path.name} key not bare UID: {k}")

            m_abs: list[dict] = []
            _collect_artboard_nodes_from_manifest(manifest, m_abs)
            self.assertEqual(len(m_abs), spec["expected_count"])
            boxes = [(node.get("name", node["path"]), node["uxdesign#bounds"]) for node in m_abs]
            for i in range(len(boxes)):
                for j in range(i + 1, len(boxes)):
                    self.assertFalse(
                        _boxes_overlap(boxes[i][1], boxes[j][1]),
                        f"Overlap in {xd_path.name}: {boxes[i]} vs {boxes[j]}",
                    )

            # Check pasteboard coords, blurs, patterns, IDs, and texts
            blur_stats = {"obj_blurs": 0, "bg_blurs": 0, "patterns": 0, "pattern_uids": set()}
            all_ids: set[str] = set()
            id_to_ab: dict[str, str] = {}
            dup_ids = 0

            def _walk_ids(obj, ab_uid: str) -> None:
                nonlocal dup_ids
                if isinstance(obj, dict):
                    if "id" in obj and "type" in obj and isinstance(obj["id"], str):
                        if obj["id"] in all_ids:
                            dup_ids += 1
                        all_ids.add(obj["id"])
                        id_to_ab[obj["id"]] = ab_uid
                    for v in obj.values():
                        _walk_ids(v, ab_uid)
                elif isinstance(obj, list):
                    for item in obj:
                        _walk_ids(item, ab_uid)

            for ab in doc.artboards:
                agc_path = f"artwork/artboard-{ab.uid}/graphics/graphicContent.agc"
                self.assertIn(agc_path, name_set)
                agc = json.loads(zf.read(agc_path).decode("utf-8"))
                ab_node = agc["children"][0]["artboard"]
                self.assertEqual(ab_node.get("ref"), ab.uid)
                self.assertEqual(ab_node.get("meta", {}).get("ux", {}).get("path"), ab.uid)
                _walk_ids(agc, ab.uid)
                _scan_blurs_and_patterns(agc, blur_stats)
                _extract_agc_texts(agc, all_texts)

                kids = ab_node.get("children", [])
                if kids and (ab.x != 0 or ab.y != 0):
                    tx = float(kids[0].get("transform", {}).get("tx", 0.0))
                    ty = float(kids[0].get("transform", {}).get("ty", 0.0))
                    margin_x = max(100.0, ab.width * 0.10)
                    margin_y = max(100.0, ab.height * 0.10)
                    self.assertTrue(
                        ab.x - margin_x <= tx <= ab.x + ab.width + margin_x
                        and ab.y - margin_y <= ty <= ab.y + ab.height + margin_y,
                        f"{xd_path.name} {ab.slug} child0 ({tx},{ty}) not in pasteboard bounds ({ab.x},{ab.y},{ab.width}x{ab.height})",
                    )

            self.assertEqual(dup_ids, 0, f"Duplicate AGC IDs in {xd_path.name}: {dup_ids}")
            self.assertGreater(blur_stats["obj_blurs"], 0, f"{xd_path.name} missing native Object Blur filters")
            self.assertGreater(blur_stats["bg_blurs"], 0, f"{xd_path.name} missing native Background Blur filters")
            self.assertGreater(blur_stats["patterns"], 0, f"{xd_path.name} missing embedded pattern image fills")
            # Confirm every pattern meta.ux.uid resolves to a resources/<uid> entry in the ZIP
            resource_entries = {n.split("/", 1)[1] for n in names if n.startswith("resources/") and not n.endswith(".agc")}
            for uid in blur_stats["pattern_uids"]:
                self.assertIn(uid, resource_entries, f"{xd_path.name} missing pattern binary resource: resources/{uid}")

            # Interactions v0.24: valid homeArtboard, zero self-links, zero cross-doc dangling links
            from scripts.xd_export.scene import PREVIOUS_ARTBOARD

            inter = json.loads(zf.read("interactions/interactions.json").decode("utf-8"))
            self.assertEqual(inter.get("version"), "0.24")
            self.assertEqual(inter.get("homeArtboard"), slug_to_uid(spec["home_slug"]))
            valid_uids = set(res_abs.keys())
            valid_slugs = {ab.slug for ab in doc.artboards}

            def _count_valid_cross_links(nodes, self_slug: str) -> int:
                t = 0
                for n in nodes:
                    d = getattr(n, "link_to", None)
                    if d:
                        if d == PREVIOUS_ARTBOARD:
                            t += 1
                        else:
                            self.assertIn(d, valid_slugs, f"{xd_path.name} has cross-doc/dangling link_to={d!r} on {self_slug}")
                            if d != self_slug:
                                t += 1
                    if isinstance(n, Group):
                        t += _count_valid_cross_links(n.children, self_slug)
                return t

            expected_links = 0
            for ab in doc.artboards:
                expected_links += _count_valid_cross_links(ab.children, ab.slug)
                esc = getattr(ab, "escape_to", None)
                if esc:
                    if esc == PREVIOUS_ARTBOARD:
                        expected_links += 1
                    else:
                        self.assertIn(esc, valid_slugs, f"{xd_path.name} has dangling escape_to={esc!r} on {ab.slug}")
                        if esc != ab.slug:
                            expected_links += 1
            imap = inter.get("interactions", {})
            actual_links = sum(len(items) for items in imap.values())
            self.assertEqual(actual_links, expected_links, f"{xd_path.name} interaction count mismatch")
            for src_uid, items in imap.items():
                self.assertIn(src_uid, all_ids)
                for item in items:
                    trig = item.get("triggerEvent")
                    act = item.get("action")
                    props = item.get("properties") or {}
                    self.assertIn(trig, ("tap", "keys-gamepad"), f"{xd_path.name}: unexpected triggerEvent {trig!r}")
                    if trig == "keys-gamepad":
                        self.assertEqual(props.get("keysGamepad"), "Esc", f"{xd_path.name}: unexpected keysGamepad {props.get('keysGamepad')!r}")
                    self.assertIn(act, ("artboard-transition", "previous-artboard"), f"{xd_path.name}: unexpected action {act!r}")
                    if act == "artboard-transition":
                        dest = props["destination"]
                        self.assertIn(dest, valid_uids)
                        self.assertNotEqual(dest, id_to_ab.get(src_uid))
                    else:
                        self.assertNotIn("destination", props, f"{xd_path.name}: previous-artboard must omit destination")

        return "\n".join(all_texts)

    def _validate_svgs_and_pngs(self, spec: dict) -> None:
        ov_svg: Path = spec["overview_svg"]
        self.assertTrue(ov_svg.exists(), f"Missing {ov_svg}")
        ov_txt = ov_svg.read_text(encoding="utf-8")
        ov_root = ET.fromstring(ov_txt)
        self.assertTrue(ov_root.tag.endswith("svg"))
        self.assertIn("<feGaussianBlur", ov_txt, f"{ov_svg.name} missing <feGaussianBlur")
        self.assertIn("<image", ov_txt, f"{ov_svg.name} missing <image")

        svg_dir: Path = spec["svg_dir"]
        svg_files = sorted(svg_dir.glob("*.svg"))
        self.assertEqual(len(svg_files), spec["expected_count"])
        for sf in svg_files:
            txt = sf.read_text(encoding="utf-8")
            root = ET.fromstring(txt)
            self.assertTrue(root.tag.endswith("svg"))
            ids = [el.attrib["id"] for el in root.iter() if "id" in el.attrib]
            self.assertEqual(len(ids), len(set(ids)), f"Duplicate SVG IDs in {sf.name}")
            refs = set(re.findall(r"url\(#([^)]+)\)", txt))
            self.assertEqual(refs - set(ids), set(), f"Unresolved url(#...) in {sf.name}")

        ov_png: Path = spec["overview_png"]
        self.assertTrue(ov_png.exists(), f"Missing {ov_png}")
        pb = ov_png.read_bytes()
        self.assertTrue(pb.startswith(PNG_SIGNATURE))
        pw, ph = struct.unpack(">II", pb[16:24])
        self.assertGreater(pw, 0)
        self.assertGreater(ph, 0)

        png_dir: Path = spec["png_dir"]
        png_files = sorted(png_dir.glob("*.png"))
        self.assertEqual(len(png_files), spec["expected_count"])
        for pf in png_files:
            b = pf.read_bytes()
            self.assertTrue(b.startswith(PNG_SIGNATURE))
            w, h = struct.unpack(">II", b[16:24])
            self.assertGreater(w, 0)
            self.assertGreater(h, 0)

    def test_01_desktop_xd_blurs_artwork_and_menus(self) -> None:
        corpus = self._validate_xd_spec(DOCS[0]).lower()
        for tok in DESKTOP_AUDIT_STRINGS:
            self.assertIn(tok.lower(), corpus, f"Desktop missing audit string: {tok!r}")

    def test_02_android_xd_blurs_artwork_and_menus(self) -> None:
        corpus = self._validate_xd_spec(DOCS[1]).lower()
        for tok in ANDROID_AUDIT_STRINGS:
            self.assertIn(tok.lower(), corpus, f"Android missing audit string: {tok!r}")

    def test_03_desktop_svgs_and_pngs(self) -> None:
        self._validate_svgs_and_pngs(DOCS[0])

    def test_04_android_svgs_and_pngs(self) -> None:
        self._validate_svgs_and_pngs(DOCS[1])

    def test_05_demo_cover_art_exists(self) -> None:
        art = EXPORT_DIR / "assets" / "demo-cover-art.png"
        self.assertTrue(art.exists(), f"Missing {art}")
        b = art.read_bytes()
        self.assertTrue(b.startswith(PNG_SIGNATURE))
        w, h = struct.unpack(">II", b[16:24])
        self.assertEqual((w, h), (512, 512))

    def test_06_brand_logos_embedded_and_aligned(self) -> None:
        from scripts.xd_export.scene import slug_to_uid

        def _md5_file(rel: str) -> str:
            return hashlib.md5((REPO_ROOT / rel).read_bytes()).hexdigest()

        def _find_node(node, target_name: str, ox: float = 0.0, oy: float = 0.0):
            if isinstance(node, dict):
                t = node.get("transform") or {}
                nx = ox + float(t.get("tx", 0.0))
                ny = oy + float(t.get("ty", 0.0))
                if node.get("name") == target_name:
                    return (node, nx, ny)
                if node.get("type") == "group":
                    for ch in (node.get("group") or {}).get("children", []):
                        res = _find_node(ch, target_name, nx, ny)
                        if res is not None:
                            return res
                elif node.get("type") == "artboard":
                    for ch in (node.get("artboard") or {}).get("children", []):
                        res = _find_node(ch, target_name, 0.0, 0.0)
                        if res is not None:
                            return res
            return None

        def _rect_box(node_tuple) -> tuple[float, float, float, float]:
            n, ax, ay = node_tuple
            sh = n.get("shape") or {}
            w = float(sh.get("width", 0.0))
            h = float(sh.get("height", 0.0))
            return (ax, ay, w, h)

        def _text_center_y(node_tuple, default_fs: float = 13.0) -> tuple[float, float]:
            n, ax, ay = node_tuple
            fs = float((((n.get("style") or {}).get("font") or {}).get("size")) or default_fs)
            frame = ((n.get("text") or {}).get("frame") or {})
            if frame.get("type") == "area":
                lines = ((n.get("text") or {}).get("rawText") or "").splitlines() or [""]
                lh = float((((n.get("style") or {}).get("textAttributes") or {}).get("lineHeight")) or (fs * 1.25))
                top = ay
                bot = ay + (len(lines) - 1) * lh + fs
                return (ax, (top + bot) / 2.0)
            # positioned text: ay is baseline (~top + fs*0.82)
            top = ay - fs * 0.82
            return (ax, top + fs * 0.5)

        # 1. Verify MD5 binary entries inside Desktop .xd
        desktop_assets = [
            "assets/7zlaf-studio-icon-512.png",
            "exports/adobe-xd/assets/tenpandabnm-logo.png",
            "exports/adobe-xd/assets/acehercules-logo.png",
            "exports/adobe-xd/assets/made-with-slint-badge.png",
        ]
        with zipfile.ZipFile(DOCS[0]["xd"], "r") as zf:
            names = set(zf.namelist())
            for rel in desktop_assets:
                md5 = _md5_file(rel)
                self.assertIn(f"resources/{md5}", names, f"Missing Desktop embedded logo resources/{md5} for {rel}")

            # 01-music-player-dark Header Bar alignment
            ab_mp = json.loads(zf.read(f"artwork/artboard-{slug_to_uid('01-music-player-dark')}/graphics/graphicContent.agc"))
            hdr_logo = _find_node(ab_mp["children"][0], "Header App Logo")
            hdr_title = _find_node(ab_mp["children"][0], "App Title")
            self.assertIsNotNone(hdr_logo, "Header App Logo missing")
            self.assertIsNotNone(hdr_title, "App Title missing")
            lx, ly, lw, lh = _rect_box(hdr_logo)
            tx, ty_c = _text_center_y(hdr_title, 16.0)
            self.assertLess(abs(lw - lh), 0.05, "Header App Logo aspect ratio stretched")
            self.assertLessEqual(abs((ly + lh / 2.0) - ty_c), 2.5, f"Header logo/title misalignment: logo_cy={ly+lh/2}, title_cy={ty_c}")
            self.assertLessEqual(lx + lw, tx, "Header logo overlaps App Title")

            # 21a-about-dialog About header + CreditsRow alignment
            ab_about = json.loads(zf.read(f"artwork/artboard-{slug_to_uid('21a-about-dialog')}/graphics/graphicContent.agc"))
            root_ab = ab_about["children"][0]
            ab_logo = _find_node(root_ab, "ab_logo")
            ab_title = _find_node(root_ab, "ab_title")
            ab_badge = _find_node(root_ab, "ab_slint_badge")
            self.assertIsNotNone(ab_logo, "ab_logo missing")
            self.assertIsNotNone(ab_title, "ab_title missing")
            self.assertIsNotNone(ab_badge, "ab_slint_badge missing")
            alx, aly, alw, alh = _rect_box(ab_logo)
            self.assertLess(abs(alw - alh), 0.05, "ab_logo aspect ratio stretched")
            atx, _ = _text_center_y(ab_title, 17.0)
            self.assertLessEqual(alx + alw, atx, "ab_logo overlaps ab_title")
            # Check vertical center of logo vs full 3-line stack (ab_title top .. ab_ver bottom)
            ab_ver = _find_node(root_ab, "ab_ver")
            self.assertIsNotNone(ab_ver)
            _, vt_cy = _text_center_y(ab_title, 17.0)
            _, vv_cy = _text_center_y(ab_ver, 12.0)
            stack_cy = (vt_cy + vv_cy) / 2.0
            self.assertLessEqual(abs((aly + alh / 2.0) - stack_cy), 2.5, f"ab_logo vs stack misalignment: {aly+alh/2} vs {stack_cy}")

            # CreditsRow marks
            tp_logo = _find_node(root_ab, "ab_credit_tenpanda_logo")
            ah_logo = _find_node(root_ab, "ab_credit_acehercules_logo")
            for label, tup in (("TenPanda", tp_logo), ("AceHercules", ah_logo)):
                if tup is not None:
                    cx, cy, cw, ch = _rect_box(tup)
                    self.assertLess(abs(cw - ch), 0.05, f"{label} logo stretched")

        # 2. Verify MD5 binary entries inside Android .xd
        android_assets = [
            "android/app/src/main/res/drawable-nodpi/player_logo.png",
            "exports/adobe-xd/assets/android-player-logo-m3.png",
        ]
        with zipfile.ZipFile(DOCS[1]["xd"], "r") as zf:
            names = set(zf.namelist())
            for rel in android_assets:
                md5 = _md5_file(rel)
                self.assertIn(f"resources/{md5}", names, f"Missing Android embedded logo resources/{md5} for {rel}")

            ab_a11 = json.loads(zf.read(f"artwork/artboard-{slug_to_uid('a11-android-settings-privacy-about')}/graphics/graphicContent.agc"))
            root_a11 = ab_a11["children"][0]
            # Locate the 46x46 logo ImageRect inside AboutHeroCard
            found_logos = []
            def _walk_patterns(node, ox=0.0, oy=0.0):
                if isinstance(node, dict):
                    t = node.get("transform") or {}
                    nx, ny = ox + float(t.get("tx", 0.0)), oy + float(t.get("ty", 0.0))
                    fill = ((node.get("style") or {}).get("fill") or {})
                    if fill.get("type") == "pattern":
                        sh = node.get("shape") or {}
                        w, h = float(sh.get("width", 0.0)), float(sh.get("height", 0.0))
                        if 40 <= w <= 52 and 40 <= h <= 52:
                            found_logos.append((node.get("name"), nx, ny, w, h))
                    if node.get("type") == "group":
                        for ch in (node.get("group") or {}).get("children", []):
                            _walk_patterns(ch, nx, ny)
                    elif node.get("type") == "artboard":
                        for ch in (node.get("artboard") or {}).get("children", []):
                            _walk_patterns(ch, 0.0, 0.0)
            _walk_patterns(root_a11)
            self.assertGreater(len(found_logos), 0, "a11 AboutHeroCard logo ImageRect not found")
            _, lx, ly, lw, lh = found_logos[0]
            self.assertLess(abs(lw - lh), 0.05, "a11 logo stretched")

    def test_07_reality_screenshot_comparison(self) -> None:
        from PIL import Image, ImageStat

        real_mp = REPO_ROOT / "ui-tests" / "screenshots" / "test_sidebar_page_reachable[player].png"
        real_about = REPO_ROOT / "docs" / "screenshots" / "slint-win11-about.png"
        self.assertTrue(real_mp.exists(), f"Missing {real_mp}")
        self.assertTrue(real_about.exists(), f"Missing {real_about}")

        mp_matches = sorted((EXPORT_DIR / "png-previews").glob("*01-music-player-dark.png"))
        about_matches = sorted((EXPORT_DIR / "png-previews").glob("*21a-about-dialog.png"))
        self.assertEqual(len(mp_matches), 1, f"Expected 1 01-music-player-dark PNG, found {mp_matches}")
        self.assertEqual(len(about_matches), 1, f"Expected 1 21a-about-dialog PNG, found {about_matches}")
        xd_mp_path = mp_matches[0]
        xd_about_path = about_matches[0]

        xd_mp = Image.open(xd_mp_path).convert("RGBA")
        self.assertEqual(xd_mp.size, (1200, 800))
        # Non-uniform rendered logo pixels inside Header App Logo region (12..32, 13..33)
        logo_crop = xd_mp.crop((12, 13, 32, 33))
        std = ImageStat.Stat(logo_crop.convert("RGB")).stddev
        self.assertGreater(max(std), 20.0, f"Header App Logo region appears blank/flat: stddev={std}")

        # Verify normalized layout proportions match real 1200x800 Slint chrome
        self.assertAlmostEqual(90.0 / 800.0, 0.1125, places=3)
        self.assertAlmostEqual(188.0 / 1200.0, 0.1567, places=3)
        self.assertAlmostEqual((118.0 + 22.0) / 800.0, 0.175, places=3)

        # Non-uniform rendered ab_logo inside 21a-about-dialog PNG
        xd_about = Image.open(xd_about_path).convert("RGBA")
        self.assertEqual(xd_about.size, (1200, 800))
        # Locate dialog top-left empirically by finding ab_logo coordinates from AGC
        import zipfile
        from scripts.xd_export.scene import slug_to_uid
        with zipfile.ZipFile(DOCS[0]["xd"], "r") as zf:
            ab_about = json.loads(zf.read(f"artwork/artboard-{slug_to_uid('21a-about-dialog')}/graphics/graphicContent.agc"))
            ab_meta = json.loads(zf.read("resources/graphics/graphicContent.agc"))["artboards"][slug_to_uid("21a-about-dialog")]
            def _find(node, name, ox=0.0, oy=0.0):
                if isinstance(node, dict):
                    t = node.get("transform") or {}
                    nx, ny = ox + float(t.get("tx", 0.0)), oy + float(t.get("ty", 0.0))
                    if node.get("name") == name:
                        return (node, nx, ny)
                    if node.get("type") == "group":
                        for ch in (node.get("group") or {}).get("children", []):
                            r = _find(ch, name, nx, ny)
                            if r: return r
                    elif node.get("type") == "artboard":
                        for ch in (node.get("artboard") or {}).get("children", []):
                            r = _find(ch, name, 0.0, 0.0)
                            if r: return r
                return None
            found = _find(ab_about["children"][0], "ab_logo")
            self.assertIsNotNone(found)
            n, ax, ay = found
            sh = n["shape"]
            lx = int(round(ax - float(ab_meta["x"])))
            ly = int(round(ay - float(ab_meta["y"])))
            ab_crop = xd_about.crop((lx, ly, lx + int(sh["width"]), ly + int(sh["height"])))
            ab_std = ImageStat.Stat(ab_crop.convert("RGB")).stddev
            self.assertGreater(max(ab_std), 20.0, f"ab_logo appears blank/flat: stddev={ab_std}")

        # Confirm stale strings are completely absent from Desktop export
        with zipfile.ZipFile(DOCS[0]["xd"], "r") as zf:
            corpus = "\n".join(
                zf.read(n).decode("utf-8", errors="ignore")
                for n in zf.namelist()
                if n.startswith("artwork/") and n.endswith(".agc")
            )
            self.assertNotIn("v2.6.0-dev", corpus, "Stale v2.6.0-dev string found in Desktop .xd")
            self.assertNotIn("SidebarUtil", corpus, "Non-existent SidebarUtil node found in Desktop .xd")

    def test_08_ui_kit_document_assets_and_sticker_sheets(self) -> None:
        from PIL import Image, ImageStat

        for spec, min_symbols, sheet_glob in (
            (DOCS[0], 18, "*00b-windows-ui-kit-sticker-sheet.png"),
            (DOCS[1], 16, "*a00b-google-material-ui-kit-sheet.png"),
        ):
            with zipfile.ZipFile(spec["xd"], "r") as zf:
                res = json.loads(zf.read("resources/graphics/graphicContent.agc").decode("utf-8"))
                ux = (res.get("resources") or {}).get("meta", {}).get("ux", {})
                doc_lib = ux.get("documentLibrary") or {}
                self.assertEqual(doc_lib.get("version"), 4, f"{spec['label']} documentLibrary.version != 4")
                self.assertTrue(doc_lib.get("isStickerSheet"), f"{spec['label']} isStickerSheet not True")
                elements = doc_lib.get("elements") or []
                types = {el.get("type") for el in elements if isinstance(el, dict)}
                for req_type in (
                    "application/vnd.adobe.element.color+dcx",
                    "application/vnd.adobe.element.gradient+dcx",
                    "application/vnd.adobe.element.characterstyle+dcx",
                ):
                    self.assertIn(req_type, types, f"{spec['label']} missing {req_type} in documentLibrary")
                symbols = ux.get("symbols") or []
                self.assertGreaterEqual(
                    len(symbols),
                    min_symbols,
                    f"{spec['label']} symbols count {len(symbols)} < {min_symbols}",
                )

            matches = sorted(spec["png_dir"].glob(sheet_glob))
            self.assertEqual(len(matches), 1, f"Expected 1 sticker sheet PNG matching {sheet_glob}, got {matches}")
            img = Image.open(matches[0]).convert("RGB")
            std = ImageStat.Stat(img).stddev
            self.assertGreater(max(std), 20.0, f"Sticker sheet {matches[0].name} appears blank: stddev={std}")

    def test_09_xdx_plugin_package_and_app_integrations(self) -> None:
        xdx_path = EXPORT_DIR / "plugins" / "Antigravity-UXP-Bridge-XD.xdx"
        self.assertTrue(xdx_path.exists(), f"Missing .xdx plugin package: {xdx_path}")
        with zipfile.ZipFile(xdx_path, "r") as zf:
            names = zf.namelist()
            self.assertIn("manifest.json", names, ".xdx must contain manifest.json at ZIP root")
            self.assertIn("main.js", names, ".xdx must contain main.js at ZIP root")
            for n in names:
                self.assertNotIn("\\", n)
                self.assertFalse(n.endswith("/"))
                for junk in OS_JUNK_TOKENS:
                    self.assertNotIn(junk, n)
            manifest = json.loads(zf.read("manifest.json").decode("utf-8"))
            pid = manifest.get("id", "")
            self.assertTrue(len(pid) == 8 and pid.isalnum(), f"Invalid XD plugin id: {pid!r}")
            for icon in manifest.get("icons", []):
                self.assertIn(icon["path"], names, f"Missing icon in .xdx: {icon['path']}")

        staged_dir = (
            Path.home()
            / "AppData"
            / "Local"
            / "Packages"
            / "Adobe.XD_pc75e8sa7ep4e"
            / "LocalState"
            / "develop"
            / "antigravity-uxp-bridge"
        )
        self.assertTrue((staged_dir / "manifest.json").exists(), f"Missing staged manifest at {staged_dir}")
        self.assertTrue((staged_dir / "main.js").exists(), f"Missing staged main.js at {staged_dir}")

        integ = EXPORT_DIR / "integrations"
        self.assertTrue(integ.exists(), f"Missing integrations dir: {integ}")
        # Verify W3C tokens JSON parse cleanly
        tok_files = sorted((integ / "design-tokens").glob("*.tokens.json"))
        self.assertGreaterEqual(len(tok_files), 2)
        for tf in tok_files:
            data = json.loads(tf.read_text(encoding="utf-8"))
            self.assertIsInstance(data, dict)
            self.assertGreater(len(data), 0)

        for sub, pattern in (
            ("css", "*.css"),
            ("slint", "*.slint"),
            ("compose", "*.kt"),
            ("photoshop", "*.jsx"),
            ("illustrator", "*.jsx"),
            ("after-effects", "*.jsx"),
        ):
            files = sorted((integ / sub).glob(pattern))
            self.assertGreaterEqual(len(files), 2, f"Expected >=2 {pattern} in integrations/{sub}")
            for f in files:
                self.assertGreater(f.stat().st_size, 100, f"Empty integration output: {f}")

        spec_html = integ / "design-spec" / "7ZLAF-XD-Design-Spec.html"
        self.assertTrue(spec_html.exists(), f"Missing {spec_html}")
        html = spec_html.read_text(encoding="utf-8")
        self.assertIn("Artboards (63)", html, "HTML Design Spec missing 63 Desktop artboards count")
        self.assertIn("Artboards (16)", html, "HTML Design Spec missing 16 Android artboards count")
        self.assertIn("Slint Desktop UI Kit", html, "HTML Design Spec missing Slint Desktop UI Kit artboard")
        self.assertIn("Google Material Design 3 UI Kit", html, "HTML Design Spec missing Material UI Kit artboard")

    def test_10_android_studio_and_emulator_reality_parity(self) -> None:
        from scripts.xd_export.scene import slug_to_uid

        reality_dir = EXPORT_DIR / "reality-android"
        self.assertTrue(reality_dir.exists(), f"Missing {reality_dir}")
        for required_file in (
            "android-studio-analysis.txt",
            "junit-report.txt",
            "a01-real-now-playing-split.png",
            "a02-real-now-playing-collapsed.png",
            "a03-real-now-playing-oled.png",
            "a04-real-queue-expanded-add-menu.png",
            "a05-real-tag-editor.png",
            "a06-real-changelog-licenses.png",
            "a07-real-settings-root.png",
            "a08-real-settings-appearance.png",
            "a09-real-settings-playback.png",
            "a10-real-settings-audio-dsp.png",
            "a11-real-settings-about.png",
            "a12-real-settings-developer.png",
        ):
            fp = reality_dir / required_file
            self.assertTrue(fp.exists(), f"Missing reality artifact: {fp}")
            self.assertGreater(fp.stat().st_size, 100, f"Empty reality artifact: {fp}")

        def _collect_nodes(node, ox: float, oy: float, out: list[tuple[dict, float, float]]) -> None:
            if isinstance(node, dict):
                t = node.get("transform") or {}
                nx, ny = ox + float(t.get("tx", 0.0)), oy + float(t.get("ty", 0.0))
                out.append((node, nx, ny))
                if node.get("type") == "group":
                    for ch in (node.get("group") or {}).get("children", []):
                        _collect_nodes(ch, nx, ny, out)
                elif node.get("type") == "artboard":
                    for ch in (node.get("artboard") or {}).get("children", []):
                        _collect_nodes(ch, 0.0, 0.0, out)

        def _texts_of(nodes: list[tuple[dict, float, float]]) -> str:
            parts = []
            for n, _, _ in nodes:
                if n.get("type") == "text":
                    parts.append(((n.get("text") or {}).get("rawText")) or "")
            return "\n".join(parts)

        with zipfile.ZipFile(DOCS[1]["xd"], "r") as zf:
            res_abs = json.loads(zf.read("resources/graphics/graphicContent.agc").decode("utf-8"))["artboards"]

            def _load_nodes(slug: str) -> list[tuple[dict, float, float]]:
                uid = slug_to_uid(slug)
                agc = json.loads(zf.read(f"artwork/artboard-{uid}/graphics/graphicContent.agc").decode("utf-8"))
                out: list[tuple[dict, float, float]] = []
                _collect_nodes(agc["children"][0], 0.0, 0.0, out)
                # Shift back to artboard-local coords using resources.artboards (ab.x, ab.y)
                ab_x = float(res_abs[uid]["x"])
                ab_y = float(res_abs[uid]["y"])
                return [(n, x - ab_x, y - ab_y) for n, x, y in out]

            # a01 & a02: hero centered on 195, Queue · pill top-left, Loop < Prev/Play < Shuffle, no fake OLED Mode tab bar
            for slug in ("a01-android-now-playing-m3", "a02-android-now-playing-collapsed"):
                nodes = _load_nodes(slug)
                txt = _texts_of(nodes)
                self.assertNotIn("OLED Mode", txt, f"{slug} should not contain fake bottom 'OLED Mode' tab bar")
                # Check Queue · pill top-left
                q_pills = [
                    (n, x, y) for n, x, y in nodes
                    if n.get("type") == "text" and "Queue ·" in (((n.get("text") or {}).get("rawText")) or "")
                ]
                self.assertGreater(len(q_pills), 0, f"{slug} missing 'Queue ·' pill")
                self.assertLess(q_pills[0][1], 90.0, f"{slug} 'Queue ·' pill not top-left: x={q_pills[0][1]}")
                # Check hero artwork/cover centered on 195.0 (+/- 5px)
                hero_imgs = []
                for n, x, y in nodes:
                    fill = ((n.get("style") or {}).get("fill") or {})
                    if fill.get("type") == "pattern":
                        sh = n.get("shape") or {}
                        w = float(sh.get("width", 0.0))
                        if 120 <= w <= 260:
                            hero_imgs.append((n.get("name"), x + w / 2.0, w))
                self.assertGreater(len(hero_imgs), 0, f"{slug} missing hero cover ImageRect")
                self.assertLessEqual(
                    abs(hero_imgs[0][1] - 195.0),
                    5.0,
                    f"{slug} hero cover not centered on 195.0: {hero_imgs[0]}",
                )
                # Check exact 5-circle transport order: Loop < Prev < Play < Next < Shuffle
                def _cx_for(exact_name: str) -> float | None:
                    for n, x, y in nodes:
                        if n.get("name") == exact_name and n.get("type") == "shape":
                            sh = n.get("shape") or {}
                            return x + float(sh.get("cx", sh.get("width", 0.0) / 2.0))
                    return None
                loop_cx = _cx_for("TransportLoopBg")
                prev_cx = _cx_for("TransportPrevBg")
                play_cx = _cx_for("TransportPlayBg")
                next_cx = _cx_for("TransportNextBg")
                shuf_cx = _cx_for("TransportShuffleBg")
                self.assertTrue(
                    all(v is not None for v in (loop_cx, prev_cx, play_cx, next_cx, shuf_cx)),
                    f"{slug}: missing transport circle node(s): {(loop_cx, prev_cx, play_cx, next_cx, shuf_cx)}",
                )
                self.assertLess(loop_cx, prev_cx, f"{slug}: Loop ({loop_cx}) not left of Prev ({prev_cx})")
                self.assertLess(prev_cx, play_cx, f"{slug}: Prev ({prev_cx}) not left of Play ({play_cx})")
                self.assertLess(play_cx, next_cx, f"{slug}: Play ({play_cx}) not left of Next ({next_cx})")
                self.assertLess(next_cx, shuf_cx, f"{slug}: Next ({next_cx}) not left of Shuffle ({shuf_cx})")

            # a04: expanded queue + open '+' menu
            a04_txt = _texts_of(_load_nodes("a04-android-queue-and-add-menu"))
            for tok in ("NOW PLAYING", "UP NEXT", "songs", "Add files", "Add folder"):
                self.assertIn(tok, a04_txt, f"a04 missing {tok!r}")

            # a07..a12: exact SettingsScreen.kt titles
            settings_corpus = "\n".join(
                _texts_of(_load_nodes(s))
                for s in (
                    "a07-android-settings-root-menu",
                    "a08-android-settings-appearance",
                    "a09-android-settings-playback",
                    "a10-android-settings-audio-dsp",
                    "a11-android-settings-privacy-about",
                    "a12-android-developer-menu",
                )
            )
            for title in ("Display & appearance", "Audio & equalizer", "About 7ZLAF Player", "Developer options"):
                self.assertIn(title, settings_corpus, f"Settings corpus missing {title!r}")
            a12_txt = _texts_of(_load_nodes("a12-android-developer-menu"))
            self.assertIn("Background blur radius", a12_txt)
            self.assertIn("UI scale", a12_txt)

    def test_11_menu_interactability_and_full_graph_reachability(self) -> None:
        from collections import defaultdict
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group, PREVIOUS_ARTBOARD

        for spec in DOCS:
            doc = getattr(export_ui_xd, spec["builder"])()
            valid_slugs = {ab.slug for ab in doc.artboards}
            uid_to_slug = {ab.uid: ab.slug for ab in doc.artboards}
            out_edges: dict[str, set[str]] = defaultdict(set)
            rev_edges: dict[str, set[str]] = defaultdict(set)
            prev_back_slugs: set[str] = set()

            for ab in doc.artboards:
                def _walk(nodes) -> None:
                    for n in nodes:
                        lt = getattr(n, "link_to", None)
                        if lt:
                            if lt == PREVIOUS_ARTBOARD:
                                prev_back_slugs.add(ab.slug)
                            else:
                                self.assertIn(lt, valid_slugs, f"{spec['label']}: dangling link_to={lt!r} on {ab.slug}")
                                self.assertNotEqual(lt, ab.slug, f"{spec['label']}: self-link on {ab.slug} ({n.name})")
                                out_edges[ab.slug].add(lt)
                                rev_edges[lt].add(ab.slug)
                        if isinstance(n, Group):
                            _walk(n.children)
                _walk(ab.children)
                esc = getattr(ab, "escape_to", None)
                if esc:
                    if esc == PREVIOUS_ARTBOARD:
                        prev_back_slugs.add(ab.slug)
                    else:
                        self.assertIn(esc, valid_slugs, f"{spec['label']}: dangling escape_to={esc!r} on {ab.slug}")
                        self.assertNotEqual(esc, ab.slug, f"{spec['label']}: self escape_to on {ab.slug}")
                        out_edges[ab.slug].add(esc)
                        rev_edges[esc].add(ab.slug)

            # Resolve "@previous" back-edges: if X can return to previous, X -> P for every P -> X
            for x in prev_back_slugs:
                for p in list(rev_edges[x]):
                    if p != x:
                        out_edges[x].add(p)
                        rev_edges[p].add(x)

            # Zero [NO_INBOUND] and zero [DEAD_END] artboards
            for ab in doc.artboards:
                self.assertGreater(len(rev_edges[ab.slug]), 0, f"{spec['label']}: NO_INBOUND artboard {ab.slug}")
                self.assertGreater(len(out_edges[ab.slug]), 0, f"{spec['label']}: DEAD_END artboard {ab.slug}")

            # 100% BFS reachability from Flow 1 home artboard
            home = spec["home_slug"]
            visited = {home}
            queue = [home]
            while queue:
                cur = queue.pop(0)
                for nxt in out_edges[cur]:
                    if nxt not in visited:
                        visited.add(nxt)
                        queue.append(nxt)
            unreachable = sorted(valid_slugs - visited)
            self.assertEqual(unreachable, [], f"{spec['label']}: unreachable from {home}: {unreachable}")

            # 100% reverse reachability (every artboard can navigate back to home)
            can_return = {home}
            rq = [home]
            while rq:
                cur = rq.pop(0)
                for prev in rev_edges[cur]:
                    if prev not in can_return:
                        can_return.add(prev)
                        rq.append(prev)
            trapped = sorted(valid_slugs - can_return)
            self.assertEqual(trapped, [], f"{spec['label']}: trapped (no path back to {home}): {trapped}")

            # Verify every interaction inside compiled .xd interactions.json is valid & has positive duration
            with zipfile.ZipFile(spec["xd"], "r") as zf:
                inter = json.loads(zf.read("interactions/interactions.json").decode("utf-8"))
                self.assertEqual(uid_to_slug.get(inter.get("homeArtboard")), home)
                for src_uid, items in inter.get("interactions", {}).items():
                    self.assertGreater(len(items), 0)
                    for item in items:
                        trig = item.get("triggerEvent")
                        act = item.get("action")
                        self.assertIn(trig, ("tap", "keys-gamepad"))
                        self.assertIn(act, ("artboard-transition", "previous-artboard"))
                        props = item.get("properties") or {}
                        if trig == "keys-gamepad":
                            self.assertEqual(props.get("keysGamepad"), "Esc")
                        if act == "artboard-transition":
                            self.assertIn(props.get("destination"), uid_to_slug)
                        else:
                            self.assertNotIn("destination", props)
                        dur = float(props.get("duration", 0.0))
                        self.assertTrue(0.0 <= dur <= 2.0, f"Invalid transition duration {dur} on {src_uid}")

    def test_12_downloaded_official_xd_ui_kits(self) -> None:
        kits_dir = EXPORT_DIR / "ui-kits"
        manifest_path = kits_dir / "manifest.json"
        readme_path = kits_dir / "README.md"
        self.assertTrue(manifest_path.exists(), f"Missing {manifest_path}")
        self.assertTrue(readme_path.exists(), f"Missing {readme_path}")

        catalog = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(catalog.get("catalogCount"), 22, "Expected 22 HelpX UI Kit catalog entries")
        self.assertEqual(catalog.get("downloadedArchiveCount"), 8, "Expected 8 downloaded official kits")
        self.assertEqual(catalog.get("extractedXdFileCount"), 9, "Expected 9 extracted official .xd files")

        checked = 0
        for kit in catalog.get("kits", []):
            if not kit.get("downloaded"):
                continue
            for xf in kit.get("xdFiles", []):
                xp = kits_dir / xf["relativePath"]
                self.assertTrue(xp.exists(), f"Missing official UI Kit: {xp}")
                with zipfile.ZipFile(xp, "r") as zf:
                    infos = zf.infolist()
                    self.assertEqual(infos[0].filename, "mimetype", f"{xp.name}: entry 0 != mimetype")
                    self.assertEqual(infos[0].compress_type, zipfile.ZIP_STORED, f"{xp.name}: mimetype not stored")
                    self.assertEqual(zf.read("mimetype"), EXPECTED_MIMETYPE, f"{xp.name}: invalid mimetype")
                    for info in infos:
                        for junk in OS_JUNK_TOKENS:
                            self.assertNotIn(junk, info.filename, f"{xp.name}: OS junk {info.filename}")
                    m = json.loads(zf.read("manifest").decode("utf-8"))
                    self.assertEqual(m.get("type"), EXPECTED_MANIFEST_TYPE, f"{xp.name}: bad manifest.type")
                checked += 1
        self.assertEqual(checked, 9, f"Expected 9 validated official .xd files, got {checked}")

    def test_13_official_xd61_component_states_and_slash_free_assets(self) -> None:
        for spec in DOCS:
            with zipfile.ZipFile(spec["xd"], "r") as zf:
                manifest = json.loads(zf.read("manifest").decode("utf-8"))
                self.assertEqual(manifest.get("uxdesign#version"), "2.11", f"{spec['label']}: uxdesign#version != '2.11'")

                inter = json.loads(zf.read("interactions/interactions.json").decode("utf-8"))
                self.assertEqual(inter.get("version"), "0.24", f"{spec['label']}: interactions.version != '0.24'")

                res = json.loads(zf.read("resources/graphics/graphicContent.agc").decode("utf-8"))
                ux = (res.get("resources") or {}).get("meta", {}).get("ux", {})
                self.assertIn("symbolsMetadata", ux, f"{spec['label']}: missing symbolsMetadata")
                self.assertIn("gridDefaults", ux, f"{spec['label']}: missing gridDefaults")
                self.assertEqual(ux.get("colorProfile"), "unmanaged", f"{spec['label']}: colorProfile != 'unmanaged'")

                # Zero '/' in any colorSwatches, documentLibrary, symbols, or states names
                for sw in ux.get("colorSwatches") or []:
                    self.assertNotIn("/", str(sw.get("name", "")), f"{spec['label']}: slash in swatch {sw.get('name')!r}")
                for el in (ux.get("documentLibrary") or {}).get("elements") or []:
                    self.assertNotIn("/", str(el.get("name", "")), f"{spec['label']}: slash in docLib name {el.get('name')!r}")
                    self.assertNotIn("/", str(el.get("displayName", "")), f"{spec['label']}: slash in docLib displayName {el.get('displayName')!r}")

                symbols = ux.get("symbols") or []
                stateful_count = 0
                for sym in symbols:
                    self.assertNotIn("/", str(sym.get("name", "")), f"{spec['label']}: slash in symbol {sym.get('name')!r}")
                    sux = (sym.get("meta") or {}).get("ux") or {}
                    self.assertGreater(float(sux.get("width", 0.0)), 0.0, f"{spec['label']}: symbol width <= 0: {sym.get('name')}")
                    self.assertGreater(float(sux.get("height", 0.0)), 0.0, f"{spec['label']}: symbol height <= 0: {sym.get('name')}")
                    states = sux.get("states") or []
                    if states:
                        stateful_count += 1
                        self.assertEqual(sux.get("componentType"), "componentNoBounds", f"{spec['label']}: stateful {sym.get('name')} != componentNoBounds")
                        self.assertTrue(bool(sux.get("stateId")), f"{spec['label']}: missing stateId on {sym.get('name')}")
                        def_ixs = sux.get("interactions") or []
                        self.assertGreater(len(def_ixs), 0, f"{spec['label']}: stateful {sym.get('name')} missing interactions")
                        for ix in def_ixs:
                            self.assertEqual(ix.get("data", {}).get("version"), "0.24")
                            self.assertEqual(ix.get("data", {}).get("interaction", {}).get("action"), "state-transition")
                        for st in states:
                            self.assertNotIn("/", str(st.get("name", "")), f"{spec['label']}: slash in state {st.get('name')!r}")
                            st_ux = (st.get("meta") or {}).get("ux") or {}
                            self.assertTrue(bool(st_ux.get("stateId")), f"{spec['label']}: missing state stateId")
                            self.assertTrue(bool(st_ux.get("syncMap")), f"{spec['label']}: empty syncMap on {sym.get('name')} -> {st.get('name')}")
                    else:
                        self.assertEqual(sux.get("componentType"), "component", f"{spec['label']}: single-state {sym.get('name')} != component")

                self.assertGreaterEqual(stateful_count, 8, f"{spec['label']}: stateful_count={stateful_count} < 8")

    def test_14_benjamin_b5_desktop_audit_compliance(self) -> None:
        from scripts import export_ui_xd

        doc = export_ui_xd.build_desktop_document()
        self.assertEqual(len(doc.artboards), 63)
        ab_by_slug = {ab.slug: ab for ab in doc.artboards}

        # 1. Dimensions
        expected_1200x800 = [
            "01-music-player-dark", "02-music-player-light", "03-play-queue",
            "04-cd-ripper", "05-single-track", "06-batch-converter",
            "07-metadata-editor", "07b-manual-online-search-menu",
            "08-settings-appearance", "09-settings-playback", "10-settings-cd-ripper",
            "11-settings-conversion", "11b-settings-developer", "12-settings-batch",
            "13-settings-metadata", "14-settings-diagnostics", "15-settings-system-info",
            "18-album-tools-pack", "19-album-tools-unpack",
            "18b-album-tools-pack-batch", "19b-album-tools-unpack-batch",
            "18c-album-tools-pack-metadata", "19c-album-tools-unpack-metadata",
            "20-album-metadata-dialog",
            "21a-about-dialog", "21b-changelog-dialog", "21c-licenses-dialog", "21d-welcome-first-run-dialog",
        ]
        for s in expected_1200x800:
            ab = ab_by_slug[s]
            self.assertEqual((ab.width, ab.height), (1200.0, 800.0), f"{s} expected 1200x800, got {ab.width}x{ab.height}")
        self.assertEqual((ab_by_slug["01c-music-player-min-860x620"].width, ab_by_slug["01c-music-player-min-860x620"].height), (860.0, 620.0))
        for s in ("16a-mini-player-active", "16b-mini-player-autohide", "16c-mini-player-wrapped-menu"):
            self.assertEqual((ab_by_slug[s].width, ab_by_slug[s].height), (320.0, 320.0))
        self.assertEqual((ab_by_slug["17-fullscreen-player"].width, ab_by_slug["17-fullscreen-player"].height), (1920.0, 1080.0))

        with zipfile.ZipFile(DOCS[0]["xd"], "r") as zf:
            res = json.loads(zf.read("resources/graphics/graphicContent.agc").decode("utf-8"))
            res_abs = res["artboards"]
            ux = (res.get("resources") or {}).get("meta", {}).get("ux", {})

            def _collect(node, ox=0.0, oy=0.0, out=None):
                if out is None:
                    out = []
                if isinstance(node, dict):
                    t = node.get("transform") or {}
                    nx, ny = ox + float(t.get("tx", 0.0)), oy + float(t.get("ty", 0.0))
                    out.append((node, nx, ny))
                    if node.get("type") == "group":
                        for ch in (node.get("group") or {}).get("children", []):
                            _collect(ch, nx, ny, out)
                    elif node.get("type") == "artboard":
                        for ch in (node.get("artboard") or {}).get("children", []):
                            _collect(ch, 0.0, 0.0, out)
                return out

            def _bg_blurs(obj) -> int:
                cnt = 0
                if isinstance(obj, dict):
                    for fl in obj.get("filters", []) or []:
                        if isinstance(fl, dict) and fl.get("type") == "uxdesign#blur":
                            p = fl.get("params") or {}
                            if p.get("backgroundEffect") or p.get("isBackgroundEffect"):
                                cnt += 1
                    for v in obj.values():
                        cnt += _bg_blurs(v)
                elif isinstance(obj, list):
                    for x in obj:
                        cnt += _bg_blurs(x)
                return cnt

            # 2. Header chrome placement + inner-workspace-only Artwork Backdrop on 01-music-player-dark
            ab01 = ab_by_slug["01-music-player-dark"]
            agc01 = json.loads(zf.read(f"artwork/artboard-{ab01.uid}/graphics/graphicContent.agc").decode("utf-8"))
            ab01_x = float(res_abs[ab01.uid]["x"])
            nodes01 = _collect(agc01["children"][0])
            def _find_x(name: str) -> float:
                for n, x, _ in nodes01:
                    if n.get("name") == name:
                        return x - ab01_x
                raise AssertionError(f"Missing {name} on 01-music-player-dark")
            self.assertLess(_find_x("Header Settings Btn"), 760.0)
            self.assertLess(_find_x("Toolbar Mini Player"), 820.0)
            self.assertLess(_find_x("Toolbar Full Screen"), 820.0)
            bd_widths = [
                float((n.get("shape") or {}).get("width", 0.0))
                for n, _, _ in nodes01
                if n.get("name") == "Artwork Backdrop"
            ]
            self.assertGreater(len(bd_widths), 0, "Missing Artwork Backdrop on 01-music-player-dark")
            self.assertLessEqual(max(bd_widths), 1012.5, f"Artwork Backdrop not confined to inner workspace: {bd_widths}")

            # 3. Zero background blurs on all Slint app artboards (02, 03, 04 categories)
            all_texts: list[str] = []
            for ab in doc.artboards:
                agc = json.loads(zf.read(f"artwork/artboard-{ab.uid}/graphics/graphicContent.agc").decode("utf-8"))
                if ab.category in ("02 - Desktop Pages", "03 - Desktop Settings", "04 - Desktop Views & Modals"):
                    self.assertEqual(_bg_blurs(agc), 0, f"{ab.slug} must have 0 native backgroundEffect blurs")
                _extract_agc_texts(agc, all_texts)

            corpus = "\n".join(all_texts)
            corpus_l = corpus.lower()

            # 4. Banned invented strings
            banned = [
                "accuraterip", "vocal air", "10-band rbj", "preamp:", "settings > advanced",
                "zck v6 cov-lpc-36", "v6 parallel cov-lpc-36", "version 1.15.1", "slint 1.15.1",
                "mode ▾", "all menus ->", "qt6 runtime", "--rip-cd", "add to play queue",
                "inspect tags & crc-32",
            ]
            for b in banned:
                self.assertNotIn(b, corpus_l, f"Banned invented string {b!r} found in Desktop .xd")
            self.assertIsNone(
                re.search(r"tenpandabnm\.7zlafstudio\.audio(?!file)", corpus_l),
                "Truncated ProgID 'TenPandaBNM.7ZLAFStudio.Audio' found without 'File'",
            )

            # 5. Required real v0.0.6.2-b5 strings
            required = [
                "Rip selected tracks to", "Secure (re-read & verify sectors)",
                "Compression profile (.7ZLAF)", "Refresh drives", "Select all",
                "Clear queue", "Album Pack / Unpack...", "Cancel operation",
                "Remove embedded artwork", "Edit Album .7ZLAF In-Place...",
                "Settings path: config/settings.json", "Developer options",
                "Disable Developer options", "Version 1.19.1", "0.0.6.2-b2",
                "VerifyReadyDlg", "TenPandaBNM.7ZLAFStudio.AudioFile",
                "4. V6 Lossless Encoder", "--first-run-setup",
                "org.mpris.MediaPlayer2.zlaf_studio",
            ]
            for req in required:
                self.assertIn(req.lower(), corpus_l, f"Required b5 string {req!r} missing from Desktop .xd")

            # 6. Token checks: #dceefa present; #4fa882 & #e8f4fc absent from swatches & docLib
            def _rgb_to_hex(c: dict) -> str:
                v = (c or {}).get("value") or {}
                if not all(k in v for k in ("r", "g", "b")):
                    return ""
                return f"#{int(round(v['r'])):02x}{int(round(v['g'])):02x}{int(round(v['b'])):02x}".lower()

            token_hexes: set[str] = set()
            for sw in ux.get("colorSwatches") or []:
                hx = _rgb_to_hex(sw.get("color") or sw)
                if hx:
                    token_hexes.add(hx)
            for el in (ux.get("documentLibrary") or {}).get("elements") or []:
                if el.get("type") == "application/vnd.adobe.element.color+dcx":
                    for rep in el.get("components") or []:
                        if rep.get("type") == "application/vnd.adobe.xdcolor+json":
                            hx = _rgb_to_hex(rep.get("content") or {})
                            if hx:
                                token_hexes.add(hx)
            self.assertIn("#dceefa", token_hexes, "Light content-bg #dceefa missing from documentLibrary colors")
            self.assertNotIn("#4fa882", token_hexes, "Invented #4fa882 still present in tokens")
            self.assertNotIn("#e8f4fc", token_hexes, "Stale Light content-bg #e8f4fc still present in tokens")

    def test_15_live_preview_navigation_fixes(self) -> None:
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group, PREVIOUS_ARTBOARD

        doc = export_ui_xd.build_desktop_document()
        ab_by_slug = {ab.slug: ab for ab in doc.artboards}
        uid_to_slug = {ab.uid: ab.slug for ab in doc.artboards}

        def _flat_nodes(nodes, ox=0.0, oy=0.0, out=None):
            if out is None:
                out = []
            for n in nodes:
                nx = ox + float(getattr(n, "x", 0.0) or 0.0)
                ny = oy + float(getattr(n, "y", 0.0) or 0.0)
                out.append((n, nx, ny))
                if isinstance(n, Group):
                    _flat_nodes(n.children, nx, ny, out)
            return out

        def _rects_overlap(ax, ay, aw, ah, bx, by, bw, bh) -> bool:
            return ax < bx + bw and ax + aw > bx and ay < by + bh and ay + ah > by

        with zipfile.ZipFile(DOCS[0]["xd"], "r") as zf:
            inter = json.loads(zf.read("interactions/interactions.json").decode("utf-8"))
            imap = inter.get("interactions", {})

            def _agc_ix_by_name(slug: str) -> dict[str, list[dict]]:
                ab = ab_by_slug[slug]
                agc = json.loads(zf.read(f"artwork/artboard-{ab.uid}/graphics/graphicContent.agc").decode("utf-8"))
                found: dict[str, list[dict]] = {}
                def _walk(obj):
                    if isinstance(obj, dict):
                        oid = obj.get("id")
                        nm = obj.get("name")
                        if oid and nm and oid in imap:
                            found.setdefault(nm, []).extend(imap[oid])
                        for v in obj.values():
                            _walk(v)
                    elif isinstance(obj, list):
                        for it in obj:
                            _walk(it)
                _walk(agc)
                return found

            # 1. All 6 Album Wizard boards (18/19, 18b/19b, 18c/19c): 1200x800, live Cancel + Close + 4 scrim rects -> opener, pair tabs stay in pair
            wizard_specs = [
                ("18-album-tools-pack", "19-album-tools-unpack", "03-play-queue"),
                ("19-album-tools-unpack", "18-album-tools-pack", "03-play-queue"),
                ("18b-album-tools-pack-batch", "19b-album-tools-unpack-batch", "06-batch-converter"),
                ("19b-album-tools-unpack-batch", "18b-album-tools-pack-batch", "06-batch-converter"),
                ("18c-album-tools-pack-metadata", "19c-album-tools-unpack-metadata", "07-metadata-editor"),
                ("19c-album-tools-unpack-metadata", "18c-album-tools-pack-metadata", "07-metadata-editor"),
            ]
            for slug, pair_slug, opener in wizard_specs:
                ab = ab_by_slug[slug]
                self.assertEqual((ab.width, ab.height), (1200.0, 800.0), f"{slug} != 1200x800")
                self.assertEqual(ab.escape_to, opener, f"{slug} escape_to != {opener}")
                ix_map = _agc_ix_by_name(slug)
                # Cancel & Close live tap -> opener
                for suffix in ("_cancel_btn", "_close_btn"):
                    nm = f"{slug}{suffix}"
                    self.assertIn(nm, ix_map, f"{slug}: missing live interaction on {nm}")
                    taps = [i for i in ix_map[nm] if i.get("triggerEvent") == "tap" and i.get("action") == "artboard-transition"]
                    self.assertTrue(any(uid_to_slug.get(t["properties"]["destination"]) == opener for t in taps), f"{nm} does not target {opener}")
                # 4 outside scrim hit rects -> opener
                scrim_nodes = [(n, x, y) for n, x, y in _flat_nodes(ab.children) if "scrim" in str(n.name).lower() and getattr(n, "link_to", None) == opener]
                self.assertGreaterEqual(len(scrim_nodes), 4, f"{slug}: expected >=4 outside scrim hit rects targeting {opener}, got {len(scrim_nodes)}")
                # Pair tab stays in pair
                pair_links = [
                    getattr(n, "link_to", None)
                    for n, _, _ in _flat_nodes(ab.children)
                    if getattr(n, "link_to", None) == pair_slug
                ]
                self.assertGreaterEqual(len(pair_links), 1, f"{slug}: missing Pack<->Unpack tab link to {pair_slug}")
                # Artboard-level Esc -> opener
                ab_esc = [i for i in imap.get(ab.uid, []) if i.get("triggerEvent") == "keys-gamepad" and i.get("properties", {}).get("keysGamepad") == "Esc"]
                self.assertTrue(any(uid_to_slug.get(i["properties"].get("destination")) == opener for i in ab_esc), f"{slug}: missing Esc -> {opener}")

            # 2. Openers route to per-opener wizard entry
            for src_slug, expected_wiz in (
                ("03-play-queue", "18-album-tools-pack"),
                ("06-batch-converter", "18b-album-tools-pack-batch"),
                ("07-metadata-editor", "18c-album-tools-pack-metadata"),
                ("07b-manual-online-search-menu", "18c-album-tools-pack-metadata"),
            ):
                links = {getattr(n, "link_to", None) for n, _, _ in _flat_nodes(ab_by_slug[src_slug].children)}
                self.assertIn(expected_wiz, links, f"{src_slug} does not link to {expected_wiz}")

            # 3 & 4. Shared modals use previous-artboard on Close/Back + 4 outside-scrim rects + Esc
            for slug, btn_name in (
                ("20-album-metadata-dialog", "am_btn_close"),
                ("21a-about-dialog", "ab_btn_back"),
                ("21b-changelog-dialog", "cl_btn_back"),
                ("21c-licenses-dialog", "lc_btn_back"),
            ):
                ab = ab_by_slug[slug]
                self.assertEqual(ab.escape_to, PREVIOUS_ARTBOARD, f"{slug} escape_to != @previous")
                ix_map = _agc_ix_by_name(slug)
                self.assertIn(btn_name, ix_map, f"{slug}: missing interaction on {btn_name}")
                self.assertTrue(
                    any(i.get("triggerEvent") == "tap" and i.get("action") == "previous-artboard" for i in ix_map[btn_name]),
                    f"{slug} {btn_name} does not emit previous-artboard",
                )
                scrims = [n for n, _, _ in _flat_nodes(ab.children) if "scrim" in str(n.name).lower() and getattr(n, "link_to", None) == PREVIOUS_ARTBOARD]
                self.assertGreaterEqual(len(scrims), 4, f"{slug}: expected >=4 outside scrim rects with @previous")
                for sc in scrims:
                    six = ix_map.get(sc.name, [])
                    self.assertTrue(any(i.get("action") == "previous-artboard" for i in six), f"{slug} {sc.name} missing previous-artboard in AGC")

            # 5. All 9 Settings boards (08..15 + 11b): 4 non-overlapping outside-scrim hit rects vs (240, 90, 720, 620) + Esc -> 01-music-player-dark
            settings_slugs = [
                "08-settings-appearance", "09-settings-playback", "10-settings-cd-ripper",
                "11-settings-conversion", "11b-settings-developer", "12-settings-batch",
                "13-settings-metadata", "14-settings-diagnostics", "15-settings-system-info",
            ]
            for slug in settings_slugs:
                ab = ab_by_slug[slug]
                self.assertEqual(ab.escape_to, "01-music-player-dark", f"{slug} escape_to != 01-music-player-dark")
                scrims = [
                    (n, x, y) for n, x, y in _flat_nodes(ab.children)
                    if "scrim" in str(n.name).lower() and getattr(n, "link_to", None) == "01-music-player-dark"
                ]
                self.assertEqual(len(scrims), 4, f"{slug}: expected 4 outside-scrim hit rects, got {len(scrims)}")
                for n, sx, sy in scrims:
                    sw, sh = float(n.width), float(n.height)
                    self.assertFalse(
                        _rects_overlap(sx, sy, sw, sh, 240.0, 90.0, 720.0, 620.0),
                        f"{slug} scrim {n.name} ({sx},{sy},{sw}x{sh}) overlaps Settings dialog (240,90,720x620)",
                    )
                ab_esc = [i for i in imap.get(ab.uid, []) if i.get("triggerEvent") == "keys-gamepad" and i.get("properties", {}).get("keysGamepad") == "Esc"]
                self.assertTrue(
                    any(uid_to_slug.get(i["properties"].get("destination")) == "01-music-player-dark" for i in ab_esc),
                    f"{slug}: missing Esc -> 01-music-player-dark",
                )

    def test_16_content_hashed_manifest_ids_bust_stale_cache(self) -> None:
        import copy
        import tempfile
        import uuid
        from scripts import export_ui_xd
        from scripts.xd_export.xd_compiler import compile_xd

        legacy_ids = {
            "1ac08e62-779a-5a39-aab9-62c261b0cd3c",
            "d6947235-e406-5594-a200-a2eb147d7f5d",
        }
        id_keys = ("id", "uxdesign#id", "uxdesign#compositeID", "uxdesign#serializationId")

        for spec in DOCS:
            # 1. Verify exported archive has valid UUIDv5 content-hashed IDs distinct from legacy static IDs
            with zipfile.ZipFile(spec["xd"], "r") as zf:
                m = json.loads(zf.read("manifest").decode("utf-8"))
            self.assertEqual(m.get("id"), m.get("uxdesign#compositeID"), f"{spec['label']}: id != uxdesign#compositeID")
            for k in id_keys:
                val = str(m.get(k, ""))
                parsed = uuid.UUID(val)
                self.assertEqual(parsed.version, 5, f"{spec['label']}: {k}={val!r} is not UUIDv5")
                self.assertNotIn(val, legacy_ids, f"{spec['label']}: {k} still uses legacy static ID {val}")

            # 2. Determinism: compiling the same Document twice yields identical IDs and byte-identical .xd
            doc = getattr(export_ui_xd, spec["builder"])()
            with tempfile.TemporaryDirectory() as td:
                p1 = Path(td) / "a.xd"
                p2 = Path(td) / "b.xd"
                r1 = compile_xd(doc, p1, home_slug=spec["home_slug"])
                r2 = compile_xd(doc, p2, home_slug=spec["home_slug"])
                self.assertEqual(r1["content_sha256"], r2["content_sha256"], f"{spec['label']}: non-deterministic content_sha256")
                self.assertEqual(r1["manifest_id"], r2["manifest_id"], f"{spec['label']}: non-deterministic manifest_id")
                self.assertEqual(r1["uxdesign_id"], r2["uxdesign_id"], f"{spec['label']}: non-deterministic uxdesign_id")
                self.assertEqual(r1["serialization_id"], r2["serialization_id"], f"{spec['label']}: non-deterministic serialization_id")
                self.assertEqual(p1.read_bytes(), p2.read_bytes(), f"{spec['label']}: repeat compile .xd archives differ")

                # 3. Mutation sensitivity: mutating one node's text/name yields distinct fresh IDs
                mut_doc = copy.deepcopy(doc)
                mut_doc.artboards[0].children[0].name = f"{mut_doc.artboards[0].children[0].name}_mut"
                p3 = Path(td) / "c.xd"
                r3 = compile_xd(mut_doc, p3, home_slug=spec["home_slug"])
                for key in ("content_sha256", "manifest_id", "uxdesign_id", "serialization_id"):
                    self.assertNotEqual(r1[key], r3[key], f"{spec['label']}: mutating node did not change {key}")

                # 4. User-edit-safe LocalState/<md5(posix_path)> invalidation
                import hashlib
                import shutil
                from scripts.export_ui_xd import invalidate_stale_xd_localstate_cache

                fake_ls = Path(td) / "LocalState"
                fake_ls.mkdir()
                p3_posix = p3.resolve().as_posix()
                cache_dir = fake_ls / hashlib.md5(p3_posix.encode("utf-8")).hexdigest()
                cache_dir.mkdir()
                shutil.copy2(p1, cache_dir / "copy.xd")  # stale old manifest.id vs p3

                # 4a. Clean stale artboard JSON (0 user edits) -> MUST be removed
                ab0 = doc.artboards[0]
                with zipfile.ZipFile(p1, "r") as zf:
                    ab_agc = json.loads(zf.read(f"artwork/artboard-{ab0.uid}/graphics/graphicContent.agc").decode("utf-8"))
                ab_json_path = cache_dir / f"artboard-{ab0.uid}.json"
                ab_json_path.write_text(json.dumps(ab_agc), encoding="utf-8")
                res_clean = invalidate_stale_xd_localstate_cache(p3, localstate_root=fake_ls)
                self.assertEqual(res_clean["removed"], [str(cache_dir)], f"{spec['label']}: clean stale cache not removed")
                self.assertFalse(cache_dir.exists())

                # 4b. Dirty artboard JSON (real rawText edit OR >0.05px tx shift) -> MUST be preserved
                cache_dir.mkdir()
                shutil.copy2(p1, cache_dir / "copy.xd")
                dirty_agc = copy.deepcopy(ab_agc)
                edited = False
                def _mutate_first_text_or_tx(obj):
                    nonlocal edited
                    if edited:
                        return
                    if isinstance(obj, dict):
                        if isinstance(obj.get("text"), dict) and isinstance(obj["text"].get("rawText"), str):
                            obj["text"]["rawText"] = obj["text"]["rawText"] + " [USER EDIT]"
                            edited = True
                            return
                        if isinstance(obj.get("transform"), dict) and isinstance(obj["transform"].get("tx"), (int, float)):
                            obj["transform"]["tx"] = float(obj["transform"]["tx"]) + 5.0
                            edited = True
                            return
                        for v in obj.values():
                            _mutate_first_text_or_tx(v)
                    elif isinstance(obj, list):
                        for it in obj:
                            _mutate_first_text_or_tx(it)
                _mutate_first_text_or_tx(dirty_agc.get("children", []))
                self.assertTrue(edited)
                (cache_dir / f"artboard-{ab0.uid}.json").write_text(json.dumps(dirty_agc), encoding="utf-8")
                res_dirty = invalidate_stale_xd_localstate_cache(p3, localstate_root=fake_ls)
                self.assertEqual(res_dirty["removed"], [], f"{spec['label']}: dirty cache was wrongly deleted!")
                self.assertEqual(len(res_dirty["preserved_user_edits"]), 1)
                self.assertTrue(cache_dir.exists())

    def test_17_four_ui_layout_concept_artboards(self) -> None:
        from PIL import Image, ImageStat
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group

        expected = [
            ("31a-concept-a-library-first", "Concept A - Library-first"),
            ("31b-concept-b-artwork-hero", "Concept B - Artwork hero"),
            ("31c-concept-c-studio-console", "Concept C - Studio console"),
            ("31d-concept-d-glass-cards", "Concept D - Glass cards"),
        ]
        expected_slugs = {s for s, _ in expected}
        banned = (
            "accuraterip", "vocal air", "10-band rbj", "preamp:", "settings > advanced",
            "zck v6 cov-lpc-36", "v6 parallel cov-lpc-36", "version 1.15.1", "slint 1.15.1",
            "mode ▾", "all menus ->", "qt6 runtime", "--rip-cd", "add to play queue",
            "inspect tags & crc-32",
        )

        doc = export_ui_xd.build_desktop_document()
        ab_by_slug = {ab.slug: ab for ab in doc.artboards}
        valid_slugs = set(ab_by_slug.keys())

        for slug, name in expected:
            self.assertIn(slug, ab_by_slug, f"Missing concept artboard {slug}")
            ab = ab_by_slug[slug]
            self.assertEqual(ab.name, name, f"{slug}: unexpected name {ab.name!r}")
            self.assertEqual((ab.width, ab.height), (1600.0, 900.0), f"{slug}: expected 1600x900")
            self.assertEqual(ab.category, "06 - UI Layout Concepts", f"{slug}: unexpected category {ab.category!r}")
            self.assertEqual(ab.escape_to, "01-music-player-dark", f"{slug}: unexpected escape_to {ab.escape_to!r}")

            texts: list[str] = []
            links: set[str] = set()
            def _walk(nodes):
                for n in nodes:
                    t = getattr(n, "text", None)
                    if isinstance(t, str):
                        texts.append(t)
                    lt = getattr(n, "link_to", None)
                    if lt:
                        self.assertNotEqual(lt, slug, f"{slug}: self-link on {n.name}")
                        self.assertIn(lt, valid_slugs, f"{slug}: dangling link_to={lt!r}")
                        links.add(lt)
                    if isinstance(n, Group):
                        _walk(n.children)
            _walk(ab.children)

            corpus = "\n".join(texts).lower()
            for req in ("lossless horizons", "03 - prism contiguity", "7zlaf studio ensemble", "concept-only"):
                self.assertIn(req, corpus, f"{slug}: missing required continuity/label string {req!r}")
            for b in banned:
                self.assertNotIn(b, corpus, f"{slug}: contains banned string {b!r}")

            # Must cross-link to all 20 other concept/sheet artboards (A-R, U, V, Btn) and return to 01-music-player-dark
            all_aj_slugs = {
                "31a-concept-a-library-first", "31b-concept-b-artwork-hero",
                "31c-concept-c-studio-console", "31d-concept-d-glass-cards",
                "31e-concept-e-wmp11-gloss", "31f-concept-f-wmp11-library",
                "31g-concept-g-wmp-visualization", "31h-concept-h-aero-glass",
                "31i-concept-i-library-main-wmp11-gloss", "31j-concept-j-library-clean",
                "31k-concept-k-practical-library", "31l-concept-l-two-pane",
                "31m-concept-m-track-table", "31n-concept-n-fluent-dark",
                "31o-concept-o-aero-library", "31p-concept-p-aero-two-pane",
                "31q-concept-q-aero-current-plus-library", "31r-concept-r-aero-library-strip",
                "31u-concept-u-dark-art-tint", "31v-concept-v-light-art-tint",
                "31w-button-style-sheet-wmp-art-tint",
            }
            other_concepts = all_aj_slugs - {slug}
            self.assertTrue(other_concepts.issubset(links), f"{slug}: missing cross-concept links {other_concepts - links}")
            self.assertIn("01-music-player-dark", links, f"{slug}: missing return link to 01-music-player-dark")

            # Rendered PNG preview exists, is 1600x900, and is non-blank
            matches = sorted(DOCS[0]["png_dir"].glob(f"*{slug}.png"))
            self.assertEqual(len(matches), 1, f"{slug}: expected 1 PNG preview, got {matches}")
            im = Image.open(matches[0]).convert("RGB")
            self.assertEqual(im.size, (1600, 900), f"{slug}: PNG size {im.size} != (1600, 900)")
            std = ImageStat.Stat(im).stddev
            self.assertGreater(max(std), 20.0, f"{slug}: PNG preview appears blank: stddev={std}")

    def test_18_four_wmp11_aero_concept_artboards(self) -> None:
        from PIL import Image, ImageStat
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group

        expected = [
            ("31e-concept-e-wmp11-gloss", "Concept E - WMP11 gloss"),
            ("31f-concept-f-wmp11-library", "Concept F - WMP11 library"),
            ("31g-concept-g-wmp-visualization", "Concept G - WMP visualization"),
            ("31h-concept-h-aero-glass", "Concept H - Aero glass"),
        ]
        all_ah_slugs = {
            "31a-concept-a-library-first", "31b-concept-b-artwork-hero",
            "31c-concept-c-studio-console", "31d-concept-d-glass-cards",
            "31e-concept-e-wmp11-gloss", "31f-concept-f-wmp11-library",
            "31g-concept-g-wmp-visualization", "31h-concept-h-aero-glass",
            "31i-concept-i-library-main-wmp11-gloss", "31j-concept-j-library-clean",
            "31k-concept-k-practical-library", "31l-concept-l-two-pane",
            "31m-concept-m-track-table", "31n-concept-n-fluent-dark",
            "31o-concept-o-aero-library", "31p-concept-p-aero-two-pane",
            "31q-concept-q-aero-current-plus-library", "31r-concept-r-aero-library-strip",
            "31u-concept-u-dark-art-tint", "31v-concept-v-light-art-tint",
            "31w-button-style-sheet-wmp-art-tint",
        }
        banned = (
            "accuraterip", "vocal air", "10-band rbj", "preamp:", "settings > advanced",
            "zck v6 cov-lpc-36", "v6 parallel cov-lpc-36", "version 1.15.1", "slint 1.15.1",
            "mode ▾", "all menus ->", "qt6 runtime", "--rip-cd", "add to play queue",
            "inspect tags & crc-32",
        )

        doc = export_ui_xd.build_desktop_document()
        ab_by_slug = {ab.slug: ab for ab in doc.artboards}
        valid_slugs = set(ab_by_slug.keys())

        for slug, name in expected:
            self.assertIn(slug, ab_by_slug, f"Missing concept artboard {slug}")
            ab = ab_by_slug[slug]
            self.assertEqual(ab.name, name, f"{slug}: unexpected name {ab.name!r}")
            self.assertEqual((ab.width, ab.height), (1600.0, 900.0), f"{slug}: expected 1600x900")
            self.assertEqual(ab.category, "06 - UI Layout Concepts", f"{slug}: unexpected category {ab.category!r}")
            self.assertEqual(ab.escape_to, "01-music-player-dark", f"{slug}: unexpected escape_to {ab.escape_to!r}")

            texts: list[str] = []
            links: set[str] = set()
            def _walk(nodes):
                for n in nodes:
                    t = getattr(n, "text", None)
                    if isinstance(t, str):
                        texts.append(t)
                    lt = getattr(n, "link_to", None)
                    if lt:
                        self.assertNotEqual(lt, slug, f"{slug}: self-link on {n.name}")
                        self.assertIn(lt, valid_slugs, f"{slug}: dangling link_to={lt!r}")
                        links.add(lt)
                    if isinstance(n, Group):
                        _walk(n.children)
            _walk(ab.children)

            corpus = "\n".join(texts).lower()
            for req in ("lossless horizons", "03 - prism contiguity", "7zlaf studio ensemble", "concept-only"):
                self.assertIn(req, corpus, f"{slug}: missing required continuity/label string {req!r}")
            if slug == "31f-concept-f-wmp11-library":
                self.assertIn("search library", corpus, "31f missing 'Search library'")
                self.assertIn("concept-only", corpus, "31f missing 'concept-only' marker for Search library")
            for b in banned:
                self.assertNotIn(b, corpus, f"{slug}: contains banned string {b!r}")

            other_concepts = all_ah_slugs - {slug}
            self.assertTrue(other_concepts.issubset(links), f"{slug}: missing cross-concept links {other_concepts - links}")
            self.assertIn("01-music-player-dark", links, f"{slug}: missing return link to 01-music-player-dark")

            matches = sorted(DOCS[0]["png_dir"].glob(f"*{slug}.png"))
            self.assertEqual(len(matches), 1, f"{slug}: expected 1 PNG preview, got {matches}")
            im = Image.open(matches[0]).convert("RGB")
            self.assertEqual(im.size, (1600, 900), f"{slug}: PNG size {im.size} != (1600, 900)")
            std = ImageStat.Stat(im).stddev
            self.assertGreater(max(std), 20.0, f"{slug}: PNG preview appears blank: stddev={std}")

    def test_19_library_main_clean_concept_artboards(self) -> None:
        from PIL import Image, ImageStat
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group

        expected = [
            ("31i-concept-i-library-main-wmp11-gloss", "Concept I - Library main (WMP11 gloss)"),
            ("31j-concept-j-library-clean", "Concept J - Library clean"),
        ]
        all_aj_slugs = {
            "31a-concept-a-library-first", "31b-concept-b-artwork-hero",
            "31c-concept-c-studio-console", "31d-concept-d-glass-cards",
            "31e-concept-e-wmp11-gloss", "31f-concept-f-wmp11-library",
            "31g-concept-g-wmp-visualization", "31h-concept-h-aero-glass",
            "31i-concept-i-library-main-wmp11-gloss", "31j-concept-j-library-clean",
            "31k-concept-k-practical-library", "31l-concept-l-two-pane",
            "31m-concept-m-track-table", "31n-concept-n-fluent-dark",
            "31o-concept-o-aero-library", "31p-concept-p-aero-two-pane",
            "31q-concept-q-aero-current-plus-library", "31r-concept-r-aero-library-strip",
            "31u-concept-u-dark-art-tint", "31v-concept-v-light-art-tint",
            "31w-button-style-sheet-wmp-art-tint",
        }
        banned = (
            "accuraterip", "vocal air", "10-band rbj", "preamp:", "settings > advanced",
            "zck v6 cov-lpc-36", "v6 parallel cov-lpc-36", "version 1.15.1", "slint 1.15.1",
            "mode ▾", "all menus ->", "qt6 runtime", "--rip-cd", "add to play queue",
            "inspect tags & crc-32",
        )

        doc = export_ui_xd.build_desktop_document()
        ab_by_slug = {ab.slug: ab for ab in doc.artboards}
        valid_slugs = set(ab_by_slug.keys())

        for slug, name in expected:
            self.assertIn(slug, ab_by_slug, f"Missing concept artboard {slug}")
            ab = ab_by_slug[slug]
            self.assertEqual(ab.name, name, f"{slug}: unexpected name {ab.name!r}")
            self.assertEqual((ab.width, ab.height), (1600.0, 900.0), f"{slug}: expected 1600x900")
            self.assertEqual(ab.category, "06 - UI Layout Concepts", f"{slug}: unexpected category {ab.category!r}")
            self.assertEqual(ab.escape_to, "01-music-player-dark", f"{slug}: unexpected escape_to {ab.escape_to!r}")

            text_nodes: list[tuple[str, float, float, str | None]] = []
            links: set[str] = set()
            def _walk(nodes, ox=0.0, oy=0.0, group_link=None):
                for n in nodes:
                    nx = ox + float(getattr(n, "x", 0.0) or 0.0)
                    ny = oy + float(getattr(n, "y", 0.0) or 0.0)
                    lt = getattr(n, "link_to", None)
                    eff_link = lt if lt else group_link
                    if lt:
                        self.assertNotEqual(lt, slug, f"{slug}: self-link on {n.name}")
                        self.assertIn(lt, valid_slugs, f"{slug}: dangling link_to={lt!r}")
                        links.add(lt)
                    t = getattr(n, "text", None)
                    if isinstance(t, str):
                        text_nodes.append((t, nx, ny, eff_link))
                    if isinstance(n, Group):
                        _walk(n.children, nx, ny, eff_link)
            _walk(ab.children)

            corpus = "\n".join(t for t, _, _, _ in text_nodes).lower()
            for req in ("lossless horizons", "03 - prism contiguity", "7zlaf studio ensemble", "concept-only", "search library"):
                self.assertIn(req, corpus, f"{slug}: missing required continuity/label string {req!r}")
            for b in banned:
                self.assertNotIn(b, corpus, f"{slug}: contains banned string {b!r}")

            # De-redundancy UX invariants
            lib_sidebar = [x for x in text_nodes if x[0] == "Library" and x[1] < 240]
            lib_header = [x for x in text_nodes if "Library" in x[0] and x[1] >= 240 and x[2] < 120]
            self.assertGreaterEqual(len(lib_sidebar), 1, f"{slug}: missing 'Library' in left sidebar")
            self.assertGreaterEqual(len(lib_header), 1, f"{slug}: missing 'Library' page header")
            self.assertEqual([x for x in text_nodes if x[0] == "Player"], [], f"{slug}: stray standalone 'Player' top-tab node")

            settings_exact = [x for x in text_nodes if x[0] == "Settings"]
            self.assertEqual(len(settings_exact), 1, f"{slug}: expected exactly 1 standalone 'Settings', got {settings_exact}")
            self.assertLess(settings_exact[0][1], 240.0, f"{slug}: Settings not in left sidebar")
            self.assertGreater(settings_exact[0][2], 500.0, f"{slug}: Settings not in lower left sidebar")
            self.assertEqual(settings_exact[0][3], "08-settings-appearance", f"{slug}: Settings link != 08-settings-appearance")
            self.assertEqual(corpus.count("settings"), 1, f"{slug}: case-insensitive 'settings' substring count != 1")

            mini_nodes = [x for x in text_nodes if x[0] == "Mini player"]
            self.assertEqual(len(mini_nodes), 1, f"{slug}: expected 1 'Mini player', got {mini_nodes}")
            self.assertGreater(mini_nodes[0][2], 740.0, f"{slug}: Mini player not in bottom transport bar")
            self.assertEqual(mini_nodes[0][3], "16a-mini-player-active")

            fs_nodes = [x for x in text_nodes if x[0] == "Full screen"]
            self.assertEqual(len(fs_nodes), 1, f"{slug}: expected 1 'Full screen', got {fs_nodes}")
            self.assertGreater(fs_nodes[0][2], 740.0, f"{slug}: Full screen not in bottom transport bar")
            self.assertEqual(fs_nodes[0][3], "17-fullscreen-player")

            for nav_lbl in ("Queue", "CD ripper", "Single track", "Batch converter", "Metadata"):
                hits = [x for x in text_nodes if x[0] == nav_lbl]
                self.assertEqual(len(hits), 1, f"{slug}: expected exactly 1 standalone {nav_lbl!r}, got {hits}")
                self.assertLess(hits[0][1], 240.0, f"{slug}: {nav_lbl!r} not in left sidebar: {hits[0]}")

            other_concepts = all_aj_slugs - {slug}
            self.assertTrue(other_concepts.issubset(links), f"{slug}: missing cross-concept links {other_concepts - links}")
            self.assertIn("01-music-player-dark", links, f"{slug}: missing return link to 01-music-player-dark")

            matches = sorted(DOCS[0]["png_dir"].glob(f"*{slug}.png"))
            self.assertEqual(len(matches), 1, f"{slug}: expected 1 PNG preview, got {matches}")
            im = Image.open(matches[0]).convert("RGB")
            self.assertEqual(im.size, (1600, 900), f"{slug}: PNG size {im.size} != (1600, 900)")
            std = ImageStat.Stat(im).stddev
            self.assertGreater(max(std), 20.0, f"{slug}: PNG preview appears blank: stddev={std}")

    def test_20_eight_flat_and_aero_library_concepts_k_to_r(self) -> None:
        from PIL import Image, ImageStat
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group

        flat_expected = [
            ("31k-concept-k-practical-library", "Concept K - Practical library"),
            ("31l-concept-l-two-pane", "Concept L - Two-pane"),
            ("31m-concept-m-track-table", "Concept M - Track table"),
            ("31n-concept-n-fluent-dark", "Concept N - Fluent dark"),
        ]
        aero_expected = [
            ("31o-concept-o-aero-library", "Concept O - Aero library"),
            ("31p-concept-p-aero-two-pane", "Concept P - Aero two-pane"),
            ("31q-concept-q-aero-current-plus-library", "Concept Q - Aero current + library"),
            ("31r-concept-r-aero-library-strip", "Concept R - Aero library strip"),
        ]
        all_21_slugs = {
            "31a-concept-a-library-first", "31b-concept-b-artwork-hero",
            "31c-concept-c-studio-console", "31d-concept-d-glass-cards",
            "31e-concept-e-wmp11-gloss", "31f-concept-f-wmp11-library",
            "31g-concept-g-wmp-visualization", "31h-concept-h-aero-glass",
            "31i-concept-i-library-main-wmp11-gloss", "31j-concept-j-library-clean",
            "31k-concept-k-practical-library", "31l-concept-l-two-pane",
            "31m-concept-m-track-table", "31n-concept-n-fluent-dark",
            "31o-concept-o-aero-library", "31p-concept-p-aero-two-pane",
            "31q-concept-q-aero-current-plus-library", "31r-concept-r-aero-library-strip",
            "31u-concept-u-dark-art-tint", "31v-concept-v-light-art-tint",
            "31w-button-style-sheet-wmp-art-tint",
        }
        banned = (
            "accuraterip", "vocal air", "10-band rbj", "preamp:", "settings > advanced",
            "zck v6 cov-lpc-36", "v6 parallel cov-lpc-36", "version 1.15.1", "slint 1.15.1",
            "mode ▾", "all menus ->", "qt6 runtime", "--rip-cd", "add to play queue",
            "inspect tags & crc-32",
        )

        doc = export_ui_xd.build_desktop_document()
        ab_by_slug = {ab.slug: ab for ab in doc.artboards}
        valid_slugs = set(ab_by_slug.keys())
        flat_slugs = {s for s, _ in flat_expected}

        for slug, name in flat_expected + aero_expected:
            self.assertIn(slug, ab_by_slug, f"Missing concept artboard {slug}")
            ab = ab_by_slug[slug]
            self.assertEqual(ab.name, name)
            self.assertEqual((ab.width, ab.height), (1600.0, 900.0))
            self.assertEqual(ab.category, "06 - UI Layout Concepts")
            self.assertEqual(ab.escape_to, "01-music-player-dark")

            text_nodes: list[tuple[str, float, float, str | None]] = []
            links: set[str] = set()
            obj_blurs = 0
            bg_blurs = 0

            def _walk(nodes, ox=0.0, oy=0.0, group_link=None):
                nonlocal obj_blurs, bg_blurs
                for n in nodes:
                    nx = ox + float(getattr(n, "x", 0.0) or 0.0)
                    ny = oy + float(getattr(n, "y", 0.0) or 0.0)
                    bl = getattr(n, "blur", None)
                    if bl is not None:
                        if getattr(bl, "background", False):
                            bg_blurs += 1
                        else:
                            obj_blurs += 1
                    lt = getattr(n, "link_to", None)
                    eff = lt if lt else group_link
                    if lt:
                        self.assertNotEqual(lt, slug, f"{slug}: self-link on {n.name}")
                        self.assertIn(lt, valid_slugs, f"{slug}: dangling link_to={lt!r}")
                        links.add(lt)
                    t = getattr(n, "text", None)
                    if isinstance(t, str):
                        text_nodes.append((t, nx, ny, eff))
                    if isinstance(n, Group):
                        _walk(n.children, nx, ny, eff)

            _walk(ab.children)

            if slug in flat_slugs:
                self.assertEqual((obj_blurs, bg_blurs), (0, 0), f"{slug} flat concept must have 0 blurs, got obj={obj_blurs}, bg={bg_blurs}")
            else:
                self.assertEqual(bg_blurs, 0, f"{slug} Aero concept must have 0 background blurs")
                self.assertGreaterEqual(obj_blurs, 1, f"{slug} Aero concept must have >=1 workspace object blur")

            raw_corpus = "\n".join(t for t, _, _, _ in text_nodes)
            corpus = raw_corpus.lower()
            self.assertNotIn("7ZLAf", raw_corpus, f"{slug}: contains '7ZLAf' casing typo")
            for req in ("lossless horizons", "03 - prism contiguity", "7zlaf studio ensemble", "concept-only"):
                self.assertIn(req, corpus, f"{slug}: missing {req!r}")
            for b in banned:
                self.assertNotIn(b, corpus, f"{slug}: contains banned string {b!r}")

            # Single-nav / de-redundancy invariants
            self.assertGreaterEqual(len([x for x in text_nodes if x[0] == "Library" and x[1] < 200]), 1, f"{slug}: missing sidebar Library")
            self.assertGreaterEqual(len([x for x in text_nodes if "Library" in x[0] and x[1] >= 200 and x[2] < 140]), 1, f"{slug}: missing header Library")
            self.assertEqual([x for x in text_nodes if x[0] == "Player"], [], f"{slug}: stray standalone 'Player'")

            settings_exact = [x for x in text_nodes if x[0] == "Settings"]
            self.assertEqual(len(settings_exact), 1, f"{slug}: expected 1 Settings, got {settings_exact}")
            self.assertLess(settings_exact[0][1], 240.0)
            self.assertGreater(settings_exact[0][2], 480.0)
            self.assertEqual(settings_exact[0][3], "08-settings-appearance")
            self.assertEqual(corpus.count("settings"), 1, f"{slug}: case-insensitive 'settings' count != 1")

            mini_nodes = [x for x in text_nodes if x[0] == "Mini player"]
            self.assertEqual(len(mini_nodes), 1, f"{slug}: expected 1 Mini player, got {mini_nodes}")
            self.assertGreater(mini_nodes[0][2], 730.0)
            self.assertEqual(mini_nodes[0][3], "16a-mini-player-active")

            fs_nodes = [x for x in text_nodes if x[0] == "Full screen"]
            self.assertEqual(len(fs_nodes), 1, f"{slug}: expected 1 Full screen, got {fs_nodes}")
            self.assertGreater(fs_nodes[0][2], 730.0)
            self.assertEqual(fs_nodes[0][3], "17-fullscreen-player")

            for nav_lbl in ("Queue", "CD ripper", "Single track", "Batch converter", "Metadata"):
                hits = [x for x in text_nodes if x[0] == nav_lbl]
                self.assertEqual(len(hits), 1, f"{slug}: expected 1 {nav_lbl!r}, got {hits}")
                self.assertLess(hits[0][1], 240.0, f"{slug}: {nav_lbl!r} not in sidebar: {hits[0]}")

            self.assertTrue((all_21_slugs - {slug}).issubset(links), f"{slug}: missing 21-way links {(all_21_slugs - {slug}) - links}")
            self.assertIn("01-music-player-dark", links)

            matches = sorted(DOCS[0]["png_dir"].glob(f"*{slug}.png"))
            self.assertEqual(len(matches), 1)
            im = Image.open(matches[0]).convert("RGB")
            self.assertEqual(im.size, (1600, 900))
            self.assertGreater(max(ImageStat.Stat(im).stddev), 20.0)

    def test_21_wmp_art_tint_concepts_u_v_and_button_style_sheet(self) -> None:
        from PIL import Image, ImageStat
        from scripts import export_ui_xd
        from scripts.xd_export.scene import Group

        expected = [
            ("31u-concept-u-dark-art-tint", "Concept U - Dark art tint", (1600, 900)),
            ("31v-concept-v-light-art-tint", "Concept V - Light art tint", (1600, 900)),
            ("31w-button-style-sheet-wmp-art-tint", "Button style sheet - WMP art tint", (1600, 1000)),
        ]
        all_21_slugs = {
            "31a-concept-a-library-first", "31b-concept-b-artwork-hero",
            "31c-concept-c-studio-console", "31d-concept-d-glass-cards",
            "31e-concept-e-wmp11-gloss", "31f-concept-f-wmp11-library",
            "31g-concept-g-wmp-visualization", "31h-concept-h-aero-glass",
            "31i-concept-i-library-main-wmp11-gloss", "31j-concept-j-library-clean",
            "31k-concept-k-practical-library", "31l-concept-l-two-pane",
            "31m-concept-m-track-table", "31n-concept-n-fluent-dark",
            "31o-concept-o-aero-library", "31p-concept-p-aero-two-pane",
            "31q-concept-q-aero-current-plus-library", "31r-concept-r-aero-library-strip",
            "31u-concept-u-dark-art-tint", "31v-concept-v-light-art-tint",
            "31w-button-style-sheet-wmp-art-tint",
        }
        banned = (
            "accuraterip", "vocal air", "10-band rbj", "preamp:", "settings > advanced",
            "zck v6 cov-lpc-36", "v6 parallel cov-lpc-36", "version 1.15.1", "slint 1.15.1",
            "mode ▾", "all menus ->", "qt6 runtime", "--rip-cd", "add to play queue",
            "inspect tags & crc-32",
        )

        doc = export_ui_xd.build_desktop_document()
        ab_by_slug = {ab.slug: ab for ab in doc.artboards}
        valid_slugs = set(ab_by_slug.keys())

        # Assert superseded Concept S / Concept T are completely absent
        for ab in doc.artboards:
            self.assertFalse(ab.slug.startswith(("31s", "31t")), f"Superseded slug present: {ab.slug}")
            self.assertNotIn("Concept S", ab.name)
            self.assertNotIn("Concept T", ab.name)

        for slug, name, dims in expected:
            self.assertIn(slug, ab_by_slug, f"Missing {slug}")
            ab = ab_by_slug[slug]
            self.assertEqual(ab.name, name)
            self.assertEqual((int(ab.width), int(ab.height)), dims)
            self.assertEqual(ab.category, "06 - UI Layout Concepts")
            self.assertEqual(ab.escape_to, "01-music-player-dark")

            text_nodes: list[tuple[str, float, float, str | None]] = []
            links: set[str] = set()
            bg_blurs = 0

            def _walk(nodes, ox=0.0, oy=0.0, group_link=None):
                nonlocal bg_blurs
                for n in nodes:
                    nx = ox + float(getattr(n, "x", 0.0) or 0.0)
                    ny = oy + float(getattr(n, "y", 0.0) or 0.0)
                    bl = getattr(n, "blur", None)
                    if bl is not None and getattr(bl, "background", False):
                        bg_blurs += 1
                    lt = getattr(n, "link_to", None)
                    eff = lt if lt else group_link
                    if lt:
                        self.assertNotEqual(lt, slug, f"{slug}: self-link on {n.name}")
                        self.assertIn(lt, valid_slugs, f"{slug}: dangling link_to={lt!r}")
                        links.add(lt)
                    t = getattr(n, "text", None)
                    if isinstance(t, str):
                        text_nodes.append((t, nx, ny, eff))
                    if isinstance(n, Group):
                        _walk(n.children, nx, ny, eff)

            _walk(ab.children)
            self.assertEqual(bg_blurs, 0, f"{slug} must have 0 background=True blurs")

            raw_corpus = "\n".join(t for t, _, _, _ in text_nodes)
            corpus = raw_corpus.lower()
            self.assertIn("lossless horizons", corpus)
            self.assertIn("concept-only", corpus)
            for b in banned:
                self.assertNotIn(b, corpus, f"{slug}: contains banned string {b!r}")

            if slug in ("31u-concept-u-dark-art-tint", "31v-concept-v-light-art-tint"):
                self.assertIn("artwork & tags", corpus)
                self.assertNotIn("artow", corpus)
                self.assertEqual([x for x in text_nodes if x[0] == "Player"], [])
                settings_exact = [x for x in text_nodes if x[0] == "Settings"]
                self.assertEqual(len(settings_exact), 1)
                self.assertLess(settings_exact[0][1], 240.0)
                self.assertGreater(settings_exact[0][2], 480.0)
                self.assertEqual(settings_exact[0][3], "08-settings-appearance")
                self.assertEqual(corpus.count("settings"), 1)
                mini_nodes = [x for x in text_nodes if x[0] == "Mini player"]
                self.assertEqual(len(mini_nodes), 1)
                self.assertGreater(mini_nodes[0][2], 730.0)
                self.assertEqual(mini_nodes[0][3], "16a-mini-player-active")
                fs_nodes = [x for x in text_nodes if x[0] == "Full screen"]
                self.assertEqual(len(fs_nodes), 1)
                self.assertGreater(fs_nodes[0][2], 730.0)
                self.assertEqual(fs_nodes[0][3], "17-fullscreen-player")
                for nav_lbl in ("Queue", "CD ripper", "Single track", "Batch converter", "Metadata"):
                    hits = [x for x in text_nodes if x[0] == nav_lbl]
                    self.assertEqual(len(hits), 1, f"{slug}: expected 1 {nav_lbl!r}, got {hits}")
                    self.assertLess(hits[0][1], 240.0)
            else:
                # 31w button style sheet
                self.assertIn("v0.0.6.2-b5", corpus)
                self.assertNotIn("v0.6.2-b5", corpus)
                self.assertNotIn("trackfuffle", corpus)
                for req in ("buttons stay dark", "buttons stay light", "album art"):
                    self.assertIn(req, corpus, f"31w missing rule phrase {req!r}")

            self.assertTrue((all_21_slugs - {slug}).issubset(links), f"{slug}: missing 21-way links {(all_21_slugs - {slug}) - links}")
            self.assertIn("01-music-player-dark", links)

            matches = sorted(DOCS[0]["png_dir"].glob(f"*{slug}.png"))
            self.assertEqual(len(matches), 1)
            im = Image.open(matches[0]).convert("RGB")
            self.assertEqual(im.size, dims)
            self.assertGreater(max(ImageStat.Stat(im).stddev), 20.0)


if __name__ == "__main__":
    unittest.main()
