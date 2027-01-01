#!/usr/bin/env python3
"""Orchestrator to export standalone Desktop (63) and Android (16) Adobe XD projects."""

from __future__ import annotations

from collections import defaultdict
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import zipfile

REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from scripts.xd_export.desktop_concepts import build_desktop_concept_artboards
from scripts.xd_export.desktop_concepts_aero import build_desktop_aero_concept_artboards
from scripts.xd_export.desktop_concepts_art_tint import build_desktop_art_tint_artboards
from scripts.xd_export.desktop_concepts_flat import build_desktop_flat_concept_artboards
from scripts.xd_export.desktop_concepts_library import build_desktop_library_concept_artboards
from scripts.xd_export.desktop_concepts_wmp import build_desktop_wmp_concept_artboards
from scripts.xd_export.desktop_menus import build_desktop_menu_artboards
from scripts.xd_export.desktop_modals import build_desktop_modal_artboards
from scripts.xd_export.desktop_pages import build_desktop_page_artboards
from scripts.xd_export.mobile_and_platform import (
    build_android_artboards,
    build_android_character_styles,
    build_android_gradients,
    build_android_swatches,
    build_android_ui_kit_components,
    build_platform_artboards,
)
from scripts.xd_export.scene import Artboard, Document, Group
from scripts.xd_export.svg_compiler import compile_svgs
from scripts.xd_export.theme_tokens import (
    build_color_swatches,
    build_desktop_character_styles,
    build_desktop_gradients,
    build_desktop_ui_kit_components,
)
from scripts.xd_export.xd_compiler import compile_xd

DOC_VERSION = "0.0.6.2-b5"
HORIZONTAL_GAP = 200.0
VERTICAL_GAP = 320.0
MAX_PER_ROW = 6
DEFAULT_OUT_DIR = REPO_ROOT / "exports" / "adobe-xd"


def _count_nodes_and_links(nodes: list) -> tuple[int, int]:
    """Recursively count total scene nodes and prototype links."""
    node_count = 0
    link_count = 0
    for node in nodes:
        node_count += 1
        if getattr(node, "link_to", None):
            link_count += 1
        if isinstance(node, Group):
            sub_nodes, sub_links = _count_nodes_and_links(node.children)
            node_count += sub_nodes
            link_count += sub_links
    return node_count, link_count


def layout_artboards(
    artboards: list[Artboard],
    h_gap: float = HORIZONTAL_GAP,
    v_gap: float = VERTICAL_GAP,
    max_per_row: int = MAX_PER_ROW,
) -> list[Artboard]:
    """Arrange artboards into compact non-overlapping rows grouped by category."""
    grouped: dict[str, list[Artboard]] = defaultdict(list)
    for ab in artboards:
        grouped[ab.category].append(ab)

    arranged: list[Artboard] = []
    cur_y = 0.0
    for category in sorted(grouped.keys()):
        items = grouped[category]
        for start in range(0, len(items), max_per_row):
            row = items[start : start + max_per_row]
            cur_x = 0.0
            row_max_h = 0.0
            for ab in row:
                ab.x = cur_x
                ab.y = cur_y
                cur_x += float(ab.width) + h_gap
                row_max_h = max(row_max_h, float(ab.height))
                arranged.append(ab)
            cur_y += row_max_h + v_gap

    return arranged


def build_desktop_document() -> Document:
    """Build the 63-artboard Desktop, UI Kit, Menus, Modals, Platform & Concepts A-R, U, V, Btn document."""
    swatches = build_color_swatches()
    artboards = (
        build_desktop_page_artboards()
        + build_desktop_menu_artboards()
        + build_desktop_modal_artboards()
        + build_platform_artboards()
        + build_desktop_concept_artboards()
        + build_desktop_wmp_concept_artboards()
        + build_desktop_library_concept_artboards()
        + build_desktop_flat_concept_artboards()
        + build_desktop_aero_concept_artboards()
        + build_desktop_art_tint_artboards()
    )
    return Document(
        title="7ZLAF Studio — Complete Desktop UI Kit",
        version=DOC_VERSION,
        swatches=swatches,
        artboards=layout_artboards(artboards, max_per_row=6),
        character_styles=build_desktop_character_styles(),
        gradients=build_desktop_gradients(),
        components=build_desktop_ui_kit_components(),
        is_sticker_sheet=True,
    )


def build_android_document() -> Document:
    """Build the standalone 16-artboard Android, Material UI Kit & Auto document."""
    swatches = build_android_swatches()
    artboards = build_android_artboards()
    return Document(
        title="7ZLAF Player — Android & Material 3 UI Kit",
        version="0.0.0.8-a",
        swatches=swatches,
        artboards=layout_artboards(artboards, max_per_row=6),
        character_styles=build_android_character_styles(),
        gradients=build_android_gradients(),
        components=build_android_ui_kit_components(),
        is_sticker_sheet=True,
    )


def build_document() -> Document:
    """Backward-compatible alias returning the primary Desktop Document."""
    return build_desktop_document()


def _fmt_size(num_bytes: int) -> str:
    if num_bytes < 1024:
        return f"{num_bytes} B"
    if num_bytes < 1024 * 1024:
        return f"{num_bytes / 1024:.1f} KB"
    return f"{num_bytes / (1024 * 1024):.2f} MB"


def _snapshot_agc_nodes(obj: object) -> dict[str, tuple[str | None, float | None, float | None, float | None, float | None]]:
    """Collect node id -> (rawText, tx, ty, width, height) from an AGC or LocalState artboard JSON."""
    out: dict[str, tuple[str | None, float | None, float | None, float | None, float | None]] = {}

    def _f(val: object) -> float | None:
        if isinstance(val, (int, float)):
            return float(val)
        return None

    def _walk(node: object) -> None:
        if isinstance(node, dict):
            nid = node.get("id")
            if isinstance(nid, str) and nid:
                tr = node.get("transform") or {}
                sh = node.get("shape") or {}
                tx_obj = node.get("text")
                raw_text = tx_obj.get("rawText") if isinstance(tx_obj, dict) else None
                out[nid] = (
                    raw_text if isinstance(raw_text, str) else None,
                    (_f(tr.get("tx")) if isinstance(tr, dict) and tr.get("tx") is not None else 0.0),
                    (_f(tr.get("ty")) if isinstance(tr, dict) and tr.get("ty") is not None else 0.0),
                    _f(sh.get("width")) if isinstance(sh, dict) else None,
                    _f(sh.get("height")) if isinstance(sh, dict) else None,
                )
            for k in ("children", "group", "artboard"):
                if k in node:
                    _walk(node[k])
        elif isinstance(node, list):
            for item in node:
                _walk(item)

    if isinstance(obj, dict):
        _walk(obj.get("children", []))
    return out


def _detect_localstate_user_edits(cache_dir: Path, copy_xd_path: Path) -> list[str]:
    """Compare LocalState artboard-*.json files against copy.xd AGCs for real user edits."""
    edits: list[str] = []
    ab_files = sorted(cache_dir.glob("artboard-*.json"))
    if not ab_files:
        return edits
    with zipfile.ZipFile(copy_xd_path, "r") as zf:
        znames = set(zf.namelist())
        for af in ab_files:
            uid = af.stem.removeprefix("artboard-")
            agc_path = f"artwork/artboard-{uid}/graphics/graphicContent.agc"
            if agc_path not in znames:
                edits.append(f"{af.name}: artboard missing in copy.xd")
                continue
            ls_nodes = _snapshot_agc_nodes(json.loads(af.read_text(encoding="utf-8")))
            base_nodes = _snapshot_agc_nodes(json.loads(zf.read(agc_path).decode("utf-8")))
            added = sorted(set(ls_nodes.keys()) - set(base_nodes.keys()))
            removed = sorted(set(base_nodes.keys()) - set(ls_nodes.keys()))
            if added or removed:
                edits.append(f"{af.name}: node IDs changed (+{len(added)} / -{len(removed)})")
                continue
            for nid, lval in ls_nodes.items():
                bval = base_nodes[nid]
                if lval[0] != bval[0]:
                    edits.append(f"{af.name}: rawText edited on node {nid}")
                    break
                for label, lv, bv in zip(("tx", "ty", "width", "height"), lval[1:], bval[1:]):
                    if lv is None and bv is None:
                        continue
                    if (lv is None) != (bv is None) or abs(float(lv) - float(bv)) > 0.05:
                        edits.append(f"{af.name}: {label} shifted ({bv} -> {lv}) on node {nid}")
                        break
                if edits and edits[-1].startswith(af.name):
                    break
    return edits


def invalidate_stale_xd_localstate_cache(
    xd_path: Path,
    localstate_root: Path | None = None,
) -> dict:
    """Safely remove stale Adobe XD LocalState/<md5(posix_path)> caches when manifest.id changes.

    Only deletes a cache folder if:
    1. copy.xd's manifest["id"] differs from xd_path's manifest["id"], AND
    2. zero real user edits (node IDs, rawText, or tx/ty/width/height > 0.05 px) exist
       in any artboard-*.json relative to copy.xd.
    """
    result: dict = {
        "checked": [],
        "removed": [],
        "preserved_user_edits": [],
        "preserved_matching_id": [],
        "errors": [],
    }
    if localstate_root is None:
        local_app_data = os.environ.get("LOCALAPPDATA")
        if not local_app_data:
            return result
        localstate_root = Path(local_app_data) / "Packages" / "Adobe.XD_pc75e8sa7ep4e" / "LocalState"
    if not localstate_root.exists() or not xd_path.exists():
        return result

    try:
        with zipfile.ZipFile(xd_path, "r") as zf:
            disk_id = json.loads(zf.read("manifest").decode("utf-8")).get("id")
    except Exception as exc:
        result["errors"].append(f"failed reading disk manifest {xd_path}: {exc}")
        return result

    resolved_posix = xd_path.resolve().as_posix()
    variants = {resolved_posix}
    if len(resolved_posix) >= 2 and resolved_posix[1] == ":":
        variants.add(resolved_posix[0].lower() + resolved_posix[1:])
        variants.add(resolved_posix[0].upper() + resolved_posix[1:])

    seen_dirs: set[Path] = set()
    for path_str in sorted(variants):
        digest = hashlib.md5(path_str.encode("utf-8")).hexdigest()
        cache_dir = localstate_root / digest
        if cache_dir in seen_dirs or not cache_dir.is_dir():
            continue
        seen_dirs.add(cache_dir)
        copy_xd = cache_dir / "copy.xd"
        if not copy_xd.exists():
            continue
        result["checked"].append(str(cache_dir))
        try:
            with zipfile.ZipFile(copy_xd, "r") as zf:
                cached_id = json.loads(zf.read("manifest").decode("utf-8")).get("id")
        except Exception as exc:
            result["errors"].append(f"failed reading cached manifest {copy_xd}: {exc}")
            continue
        if cached_id == disk_id:
            result["preserved_matching_id"].append(str(cache_dir))
            continue
        try:
            user_edits = _detect_localstate_user_edits(cache_dir, copy_xd)
        except Exception as exc:
            result["errors"].append(f"failed inspecting {cache_dir} for user edits: {exc}")
            continue
        if user_edits:
            print(
                f"WARNING: Preserving Adobe XD LocalState cache {cache_dir} "
                f"(detected {len(user_edits)} user edit(s): {user_edits[0]})"
            )
            result["preserved_user_edits"].append({"dir": str(cache_dir), "edits": user_edits})
            continue
        try:
            shutil.rmtree(cache_dir, ignore_errors=False)
            print(
                f"Cleared stale Adobe XD LocalState cache: {cache_dir.name} "
                f"(cached_id={cached_id} != disk_id={disk_id}, 0 user edits)"
            )
            result["removed"].append(str(cache_dir))
        except (PermissionError, OSError) as exc:
            print(
                f"NOTE: Could not remove locked LocalState cache {cache_dir.name} ({exc}). "
                f"Close Adobe XD or re-run scripts/verify_live_adobe_xd.py."
            )
            result["errors"].append(str(exc))

    return result


def _export_one(
    doc: Document,
    out_dir: Path,
    xd_name: str,
    home_slug: str,
    overview_svg_name: str,
    overview_png_name: str,
    svg_subdir: str,
    png_subdir: str,
) -> None:
    xd_path = out_dir / xd_name
    xd_stats = compile_xd(doc, xd_path, home_slug=home_slug)
    svg_stats = compile_svgs(
        doc,
        out_dir,
        overview_name=overview_svg_name,
        artboards_subdir=svg_subdir,
    )
    png_stats = None
    try:
        import PIL  # noqa: F401
        import resvg_py  # noqa: F401
        from scripts.xd_export.png_renderer import render_png_previews

        png_stats = render_png_previews(
            out_dir,
            xd_path,
            overview_svg_name=overview_svg_name,
            overview_png_name=overview_png_name,
            artboards_subdir=svg_subdir,
            previews_subdir=png_subdir,
            preview_slug=home_slug,
        )
    except ImportError:
        print(f"Skipping PNG previews for {xd_name} (install pillow and resvg-py in .venv).")

    total_links = 0
    total_nodes = 0
    print(f"\n=== Exported: {doc.title} (v{doc.version}) -> {xd_name} ===")
    print(f"Swatches: {len(doc.swatches)} | Artboards: {len(doc.artboards)} | Home: {home_slug}")
    print("-" * 110)
    print(f"{'#':>2}  {'Category':<40} {'Slug':<34} {'Size':>10} {'Pos (x, y)':>14} {'N':>4} {'L':>3}")
    print("-" * 110)
    for idx, ab in enumerate(doc.artboards, start=1):
        nodes, links = _count_nodes_and_links(ab.children)
        total_nodes += nodes
        total_links += links
        dim = f"{int(ab.width)}x{int(ab.height)}"
        pos = f"({int(ab.x)}, {int(ab.y)})"
        print(f"{idx:>2}  {ab.category:<40} {ab.slug:<34} {dim:>10} {pos:>14} {nodes:>4} {links:>3}")
    print("-" * 110)
    print(f"Total scene nodes: {total_nodes} | Total declared links: {total_links}")
    print(f"  {xd_path.relative_to(REPO_ROOT).as_posix()}: {_fmt_size(xd_path.stat().st_size)}")
    ov_svg = out_dir / overview_svg_name
    if ov_svg.exists():
        print(f"  {ov_svg.relative_to(REPO_ROOT).as_posix()}: {_fmt_size(ov_svg.stat().st_size)}")
    sdir = out_dir / svg_subdir
    if sdir.exists():
        sf = sorted(sdir.glob("*.svg"))
        print(f"  {sdir.relative_to(REPO_ROOT).as_posix()}/*.svg ({len(sf)} files): {_fmt_size(sum(p.stat().st_size for p in sf))}")
    ov_png = out_dir / overview_png_name
    if ov_png.exists():
        print(f"  {ov_png.relative_to(REPO_ROOT).as_posix()}: {_fmt_size(ov_png.stat().st_size)}")
    pdir = out_dir / png_subdir
    if pdir.exists():
        pf = sorted(pdir.glob("*.png"))
        print(f"  {pdir.relative_to(REPO_ROOT).as_posix()}/*.png ({len(pf)} files): {_fmt_size(sum(p.stat().st_size for p in pf))}")
    if isinstance(xd_stats, dict):
        print(f"  xd stats: {xd_stats}")
    if isinstance(svg_stats, dict):
        print(f"  svg stats: count={svg_stats.get('artboard_count')} total_bytes={svg_stats.get('total_bytes')}")
    if isinstance(png_stats, dict):
        print(f"  png stats: count={png_stats.get('count')} overview_size={png_stats.get('overview_size')} preview={png_stats.get('preview_size')}")
    cache_res = invalidate_stale_xd_localstate_cache(xd_path)
    if cache_res.get("removed"):
        print(f"  localstate cache invalidated: {cache_res['removed']}")


def main() -> int:
    out_dir = DEFAULT_OUT_DIR
    out_dir.mkdir(parents=True, exist_ok=True)
    try:
        from scripts.xd_export.png_renderer import ensure_brand_assets

        brand_assets = ensure_brand_assets()
        print(f"Ensured brand assets: {sorted(brand_assets.keys())}")
    except ImportError as exc:
        print(f"Skipping ensure_brand_assets() (missing optional renderer deps): {exc}")

    desktop_doc = build_desktop_document()
    _export_one(
        doc=desktop_doc,
        out_dir=out_dir,
        xd_name="7ZLAF-Studio-UI.xd",
        home_slug="01-music-player-dark",
        overview_svg_name="7ZLAF-Studio-All-Artboards.svg",
        overview_png_name="7ZLAF-Studio-All-Artboards.png",
        svg_subdir="svg-artboards",
        png_subdir="png-previews",
    )

    android_doc = build_android_document()
    _export_one(
        doc=android_doc,
        out_dir=out_dir,
        xd_name="7ZLAF-Player-Android-UI.xd",
        home_slug="a01-android-now-playing-m3",
        overview_svg_name="7ZLAF-Player-Android-All-Artboards.svg",
        overview_png_name="7ZLAF-Player-Android-All-Artboards.png",
        svg_subdir="android-svg-artboards",
        png_subdir="android-png-previews",
    )

    uxp_venv_py = Path(r"C:\Users\TenPa\.gemini\config\plugins\adobe-uxp\.venv\Scripts\python.exe")
    pkg_script = REPO_ROOT / "scripts" / "package_xd_integrations.py"
    if uxp_venv_py.exists() and pkg_script.exists():
        import subprocess

        proc = subprocess.run([str(uxp_venv_py), str(pkg_script)], check=False)
        if proc.returncode != 0:
            print(f"WARNING: package_xd_integrations.py exited with code {proc.returncode}")
            return proc.returncode
    else:
        try:
            from scripts.package_xd_integrations import main as package_integrations_main

            rc = package_integrations_main()
            if rc != 0:
                print(f"WARNING: package_xd_integrations returned exit code {rc}")
                return rc
        except Exception as exc:
            print(f"WARNING: Skipping .xdx/integrations packaging: {exc}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
