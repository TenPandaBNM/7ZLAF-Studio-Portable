#!/usr/bin/env python3
"""Package Antigravity UXP Bridge v1.1.0 (.xdx) and generate cross-app integration bundles."""

from __future__ import annotations

import json
from pathlib import Path
import shutil
import sys

PLUGIN_MCP_DIR = Path(r"C:\Users\TenPa\.gemini\config\plugins\adobe-uxp\mcp")
if str(PLUGIN_MCP_DIR) not in sys.path:
    sys.path.insert(0, str(PLUGIN_MCP_DIR))

import backends  # type: ignore[import-not-found]
import integrations  # type: ignore[import-not-found]

REPO_ROOT = Path(__file__).resolve().parent.parent
XD_EXPORT_DIR = REPO_ROOT / "exports" / "adobe-xd"
PLUGINS_OUT_DIR = XD_EXPORT_DIR / "plugins"
INTEGRATIONS_OUT_DIR = XD_EXPORT_DIR / "integrations"

DIST_XDX = Path(r"C:\Users\TenPa\.gemini\config\plugins\adobe-uxp\dist\Antigravity-UXP-Bridge-XD.xdx")
EXPORT_XDX = PLUGINS_OUT_DIR / "Antigravity-UXP-Bridge-XD.xdx"

XD_FILES = [
    XD_EXPORT_DIR / "7ZLAF-Studio-UI.xd",
    XD_EXPORT_DIR / "7ZLAF-Player-Android-UI.xd",
]


def main() -> int:
    print("=== 1. Packaging Antigravity-UXP-Bridge-XD.xdx (v1.1.0) & deploying to XD ===")
    pkg_res = backends.package_xdx_plugin(output_path=DIST_XDX, deploy=True)
    if not pkg_res.get("ok"):
        print("ERROR packaging .xdx:", pkg_res, file=sys.stderr)
        return 1

    PLUGINS_OUT_DIR.mkdir(parents=True, exist_ok=True)
    shutil.copy2(DIST_XDX, EXPORT_XDX)
    print(f"  dist  : {DIST_XDX} ({DIST_XDX.stat().st_size:,} B)")
    print(f"  export: {EXPORT_XDX} ({EXPORT_XDX.stat().st_size:,} B)")
    print(f"  entries ({pkg_res['entryCount']}): {pkg_res['entries']}")
    print(f"  deploy: {pkg_res['deployed']['deployed']['XD']['destination']} ({pkg_res['deployed']['deployed']['XD']['action']})")

    existing_xd = [p for p in XD_FILES if p.is_file()]
    if not existing_xd:
        print("ERROR: No .xd files found under exports/adobe-xd/", file=sys.stderr)
        return 1

    print("\n=== 2. Generating cross-app integration bundle ===")
    int_res = integrations.generate_integrations(
        xd_paths=existing_xd,
        output_dir=INTEGRATIONS_OUT_DIR,
        target="all",
        execute_live=False,
    )
    if not int_res.get("ok"):
        print("ERROR generating integrations:", int_res, file=sys.stderr)
        return 1

    print(f"  outputDir: {int_res['outputDir']}")
    print(f"  projects : {json.dumps(int_res['projects'], indent=2)}")
    print(f"  generated ({int_res['generatedCount']} files):")
    for f in int_res["generatedFiles"]:
        fp = Path(f)
        print(f"    - {fp.relative_to(INTEGRATIONS_OUT_DIR)} ({fp.stat().st_size:,} B)")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
