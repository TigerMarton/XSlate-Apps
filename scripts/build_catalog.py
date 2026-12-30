#!/usr/bin/env python3
"""Build all .xapp packages under games/ and apps/ and generate catalog.json."""
import base64
import datetime
import hashlib
import json
import os
import subprocess
import sys
import zipfile
from pathlib import Path

KNOWN_IMPORTS = {
    "xslate.gfx_screen_w", "xslate.gfx_screen_h", "xslate.gfx_clear", "xslate.gfx_pixel",
    "xslate.gfx_line", "xslate.gfx_rect", "xslate.gfx_fill_rect",
    "xslate.gfx_rounded_rect", "xslate.gfx_fill_rounded_rect",
    "xslate.gfx_circle", "xslate.gfx_fill_circle", "xslate.gfx_blit_1bpp", "xslate.gfx_draw_text",
    "xslate.gfx_header_band", "xslate.gfx_commit", "xslate.gfx_text_w",
    "xslate.gfx_draw_caps_centered", "xslate.gfx_font_metric",
    "xslate.input_was_pressed", "xslate.input_was_released", "xslate.input_is_pressed",
    "xslate.input_was_tapped", "xslate.input_was_touch_down", "xslate.input_swallow_touch",
    "xslate.input_was_swipe",
    "xslate.fs_read", "xslate.fs_write", "xslate.fs_file_size", "xslate.fs_delete",
    "xslate.sys_millis", "xslate.sys_seed", "xslate.sys_is_eego_a4",
    "xslate.sys_local_date", "xslate.sys_unix_time",
    "xslate.sys_request_update", "xslate.sys_prevent_sleep", "xslate.sys_leave", "xslate.sys_log",
    "xslate.sys_has_plugin", "xslate.sys_set_sleep_agenda",
    "xslate.sys_imu_enable", "xslate.sys_imu_accel",
    "xslate.ui_keyboard_open", "xslate.ui_keyboard_poll",
    "xslate.net_is_connected", "xslate.net_connect", "xslate.net_poll", "xslate.net_last_status", "xslate.net_http_get", "xslate.net_download_file",
    "xslate.link_start", "xslate.link_update", "xslate.link_is_first", "xslate.link_peer_name",
    "xslate.link_send", "xslate.link_recv", "xslate.link_say", "xslate.link_take_say", "xslate.link_stop",
    "xslate.input_is_touch_held", "xslate.input_pop_touch_sample",
    "wasi_snapshot_preview1.proc_exit", "wasi_snapshot_preview1.fd_write",
    "wasi_snapshot_preview1.fd_close", "wasi_snapshot_preview1.fd_seek",
    "wasi_snapshot_preview1.clock_time_get", "wasi_snapshot_preview1.random_get",
    "wasi_snapshot_preview1.environ_sizes_get", "wasi_snapshot_preview1.environ_get",
    "wasi_snapshot_preview1.args_sizes_get", "wasi_snapshot_preview1.args_get",
}


def verify_wasm_imports(xapp_path: Path, permissions: list[str]) -> None:
    with zipfile.ZipFile(xapp_path) as zf:
        wasm = zf.read("app.wasm")
    pos = 8
    bad = []
    imported = set()
    while pos < len(wasm):
        sec_id = wasm[pos]; pos += 1
        size = 0; shift = 0
        while True:
            b = wasm[pos]; pos += 1
            size |= (b & 0x7F) << shift
            if not (b & 0x80):
                break
            shift += 7
        end = pos + size
        if sec_id == 2:
            cnt = 0; shift = 0
            while True:
                b = wasm[pos]; pos += 1
                cnt |= (b & 0x7F) << shift
                if not (b & 0x80):
                    break
                shift += 7
            for _ in range(cnt):
                mlen = wasm[pos]; pos += 1
                mod = wasm[pos:pos + mlen].decode(); pos += mlen
                nlen = wasm[pos]; pos += 1
                name = wasm[pos:pos + nlen].decode(); pos += nlen
                kind = wasm[pos]; pos += 1
                if kind == 0:
                    while wasm[pos] & 0x80:
                        pos += 1
                    pos += 1
                elif kind == 1:
                    pos += 3
                elif kind == 2:
                    flags = wasm[pos]; pos += 1
                    while wasm[pos] & 0x80:
                        pos += 1
                    pos += 1
                    if flags & 1:
                        while wasm[pos] & 0x80:
                            pos += 1
                        pos += 1
                elif kind == 3:
                    pos += 2
                sym = f"{mod}.{name}"
                imported.add(sym)
                if sym not in KNOWN_IMPORTS:
                    bad.append(sym)
        pos = end
    if bad:
        raise RuntimeError(f"{xapp_path.name} has unsupported WASM imports: {bad}")
    perms = set(permissions)
    if any(s.startswith("xslate.link_") for s in imported) and "nearby" not in perms:
        raise RuntimeError(f"{xapp_path.name} imports link_* without 'nearby' permission in manifest.json")
    if any(s.startswith("xslate.net_") for s in imported) and "network" not in perms:
        raise RuntimeError(f"{xapp_path.name} imports net_* without 'network' permission in manifest.json")
    if any(s.startswith("xslate.fs_") for s in imported) and "storage" not in perms:
        raise RuntimeError(f"{xapp_path.name} imports fs_* without 'storage' permission in manifest.json")
    if "xslate.sys_prevent_sleep" in imported and "prevent_sleep" not in perms:
        raise RuntimeError(f"{xapp_path.name} imports sys_prevent_sleep without 'prevent_sleep' permission in manifest.json")

ROOT = Path(__file__).resolve().parent.parent
SDK_BUILD = ROOT / "sdk" / "build_xapp.sh"
SDK_BUILD_DESSEN = ROOT / "sdk" / "build_dessen_native.sh"
DIST = ROOT / "dist"
REPO = os.environ.get("XSLATE_APPS_REPO", "glintux/XSlate-Apps")
RELEASE_TAG = os.environ.get("XSLATE_APPS_TAG", "store-v1")

DIST.mkdir(exist_ok=True)
packages = []

def build_plugin_zip(plugin_dir: Path, out_path: Path) -> None:
    """Create a deterministic .xapp zip for a browser/device plugin."""
    out_path.parent.mkdir(parents=True, exist_ok=True)
    if out_path.exists():
        out_path.unlink()
    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for p in sorted(plugin_dir.iterdir()):
            if not p.is_file() or p.name.startswith("."):
                continue
            zi = zipfile.ZipInfo(p.name, date_time=(2026, 1, 1, 0, 0, 0))
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o644 << 16
            zf.writestr(zi, p.read_bytes())
    print(f"Built {out_path} ({out_path.stat().st_size} bytes plugin xapp)")


for folder_name, expected_cat in (("games", "game"), ("apps", "app"), ("plugins", "plugin")):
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
        if expected_cat == "plugin":
            build_plugin_zip(app_dir, out_path)
        elif m.get("runtime") == "dessen":
            tmp_dvm = DIST / f"{pkg_id}-{ver}.dvm"
            subprocess.run([str(SDK_BUILD_DESSEN), str(app_dir), str(tmp_dvm), str(out_path)], check=True)
            with zipfile.ZipFile(out_path) as zf:
                dvm = zf.read("app.dvm")
            if dvm[:4] != b"DSN1":
                raise RuntimeError(f"{out_path.name}: app.dvm missing DSN1 magic")
            tmp_dvm.unlink(missing_ok=True)
        else:
            subprocess.run([str(SDK_BUILD), str(app_dir), str(out_path)], check=True)
            verify_wasm_imports(out_path, m.get("permissions", []))
        raw = out_path.read_bytes()
        sha = hashlib.sha256(raw).hexdigest()
        icon_b64 = ""
        icon_path = app_dir / m.get("icon", "icon32.bin")
        if icon_path.is_file():
            icon_bytes = icon_path.read_bytes()
            assert len(icon_bytes) == 128, f"{icon_path}: expected 128 bytes"
            icon_b64 = base64.b64encode(icon_bytes).decode("ascii")
        entry = {
            "id": pkg_id,
            "name": m["name"],
            "category": m["category"],
            "subcategory": m.get("subcategory", ""),
            "version": ver,
            "abi": m.get("abi", 1),
            "min_firmware": m.get("min_firmware", "2.2.0" if expected_cat == "plugin" else "2.0.0"),
            "author": m.get("author", "XSlate"),
            "summary": m.get("description", ""),
            "controls": m.get("controls", ["touch", "buttons"]),
            "permissions": m.get("permissions", []),
            "size_bytes": len(raw),
            "sha256": sha,
            "download_url": f"https://github.com/{REPO}/releases/download/{RELEASE_TAG}/{out_name}",
            "icon_b64": icon_b64,
        }
        if m.get("runtime"):
            entry["runtime"] = m["runtime"]
        if m.get("requires"):
            entry["requires"] = m["requires"]
        if m.get("recommended_plugins"):
            entry["recommended_plugins"] = m["recommended_plugins"]
        packages.append(entry)

catalog = {
    "schema_version": 1,
    "updated_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    "catalog_name": "XSlate Official Store",
    "categories": [
        {"id": "game", "label": "Games", "install_dir": "games", "shelf": "Games"},
        {"id": "app", "label": "Apps", "install_dir": "apps", "shelf": "Apps"},
        {"id": "plugin", "label": "Plugins", "install_dir": "plugins", "shelf": "Plugins"},
    ],
    "packages": packages,
}

out_catalog = ROOT / "catalog.json"
out_catalog.write_text(json.dumps(catalog, indent=2) + "\n", encoding="utf-8")
print(f"Generated {out_catalog} with {len(packages)} packages.")
