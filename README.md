# XSlate Apps Store (`glintux/XSlate-Apps`)

Official WebAssembly (`.xapp`) catalog for **XSlate 2.0+**.

## Structure
- `games/<id>/` — Installable Games (`"category": "game"`, installed to `/.crosspoint/apps/games/<id>/`)
- `apps/<id>/` — Installable Apps (`"category": "app"`, installed to `/.crosspoint/apps/apps/<id>/`)
- `sdk/` — Freestanding `xslate_v1` C/C++ WASM headers and `build_xapp.sh` packager
- `scripts/build_catalog.py` — Compiles all packages, computes SHA-256 checksums, and regenerates `catalog.json`
- `catalog.json` — Machine-readable catalog fetched directly by XSlate's on-device App Store

## Building Locally
```bash
python3 scripts/build_catalog.py
```
Requires `clang` / `clang++` with `wasm32` target (`lld`/`wasm-ld`) and `zip`.
