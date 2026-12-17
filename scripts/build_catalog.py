#!/usr/bin/env python3
"""Build all .xapp packages under games/ and apps/ and generate catalog.json."""
import base64
import datetime
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SDK_BUILD = ROOT / "sdk" / "build_xapp.sh"
DIST = ROOT / "dist"
REPO = os.environ.get("XSLATE_APPS_REPO", "glintux/XSlate-Apps")
RELEASE_TAG = os.environ.get("XSLATE_APPS_TAG", "store-v1")

DIST.mkdir(exist_ok=True)
packages = []

for folder_name, expected_cat in (("games", "game"), ("apps", "app")):
    base = ROOT / folder_name
    if not base.is_dir():
        continue
    for app_dir in sorted(base.iterdir()):
        manifest_path = app_dir / "manifest.json"
        if not app_dir.is_dir() or not manifest_path.is_file():
            continue
        m = json.loads(manifest_path.read_text(encoding="utf-8"))
        assert m["category"] == expected_cat, f"{app_dir}: category mismatch"
        pkg_id = m["id"]
        ver = m["version"]
        out_name = f"{pkg_id}-{ver}.xapp"
        out_path = DIST / out_name
        subprocess.run([str(SDK_BUILD), str(app_dir), str(out_path)], check=True)
        raw = out_path.read_bytes()
        sha = hashlib.sha256(raw).hexdigest()
        icon_b64 = ""
        icon_path = app_dir / m.get("icon", "icon32.bin")
        if icon_path.is_file():
            icon_bytes = icon_path.read_bytes()
            assert len(icon_bytes) == 128, f"{icon_path}: expected 128 bytes"
            icon_b64 = base64.b64encode(icon_bytes).decode("ascii")
        packages.append({
            "id": pkg_id,
            "name": m["name"],
            "category": m["category"],
            "subcategory": m.get("subcategory", ""),
            "version": ver,
            "abi": m.get("abi", 1),
            "min_firmware": m.get("min_firmware", "2.0.0"),
            "author": m.get("author", "XSlate"),
            "summary": m.get("description", ""),
            "controls": m.get("controls", ["touch", "buttons"]),
            "permissions": m.get("permissions", []),
            "size_bytes": len(raw),
            "sha256": sha,
            "download_url": f"https://github.com/{REPO}/releases/download/{RELEASE_TAG}/{out_name}",
            "icon_b64": icon_b64,
        })

catalog = {
    "schema_version": 1,
    "updated_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    "catalog_name": "XSlate Official Store",
    "categories": [
        {"id": "game", "label": "Games", "install_dir": "games", "shelf": "Games"},
        {"id": "app", "label": "Apps", "install_dir": "apps", "shelf": "Apps"},
    ],
    "packages": packages,
}

out_catalog = ROOT / "catalog.json"
out_catalog.write_text(json.dumps(catalog, indent=2) + "\n", encoding="utf-8")
print(f"Generated {out_catalog} with {len(packages)} packages.")
