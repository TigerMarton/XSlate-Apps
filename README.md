# XSlate Apps & Games Store (`glintux/XSlate-Apps`)

Official WebAssembly (`.xapp`) catalog for **XSlate 2.0+** e-ink firmware (EEGO A4, X4 Pro, BOOX Picco).

Every package in this repository compiles from freestanding C/C++ (or `wasi-sdk` C++17) into a deterministic `.xapp` ZIP bundle that installs directly to the SD card (`/.crosspoint/apps/games/`, `/.crosspoint/apps/apps/`, or `/.crosspoint/plugins/`) via XSlate's on-device **`+` Store** button.

## Repository Layout

```text
XSlate-Apps/
├── catalog.json                  # Auto-generated store index consumed by XSlate
├── sdk/
│   ├── xslate_api.h              # xslate_v1 WebAssembly host ABI (gfx, input, keyboard, fs, net, link)
│   ├── xslate_ui.h               # Overflow-proof auto-fitting text, buttons & e-ink helpers
│   ├── xslate_link.h             # CrossPlay LinkPlay GameId registry & live rematch helpers
│   └── xslate_fmt.h              # Freestanding string/int/memory helpers (-nostdlib)
├── scripts/
│   └── build_catalog.py          # Compiles games/, apps/ & plugins/, audits imports, generates catalog.json
├── templates/
│   └── starter-app/              # Copy-paste template for new Games or Apps
├── docs/
│   └── SDK.md                    # Complete xslate_v1 ABI, keyboard & plugin reference
├── games/<id>/                   # Category "game" packages (25 games, full CrossPlay parity)
├── apps/<id>/                    # Category "app" packages (Daybook by TigerMarton & XSlate Team, Daily Quote, Unit Converter)
└── plugins/<id>/                 # Category "plugin" optional Web UI companions (e.g. daybook-web)
```

## Quick Start: Build Your Own App or Game

### Prerequisites
- `clang` with `wasm32` target support + `lld` (`wasm-ld`)
- `python3`

### 1. Copy the Starter Template
```bash
# For a new Game:
cp -r templates/starter-app games/my-game

# Or for a new App:
cp -r templates/starter-app apps/my-app
```

### 2. Edit `manifest.json` and `main.cpp`
- Set `"id"` (lowercase letters, digits, hyphens) and `"category"` (`"game"` or `"app"`).
- Add `"storage"` and/or `"network"` to `"permissions"` if needed.
- Replace `icon32.bin` with any 128-byte raw 32×32 1bpp monochrome bitmap (row-major, MSB-first).

### 3. Build & Package
```bash
python3 scripts/build_catalog.py
```
This compiles every package with `clang --target=wasm32 -nostdlib -Os`, produces `dist/<id>-<version>.xapp`, computes SHA-256 hashes, and regenerates `catalog.json`.

### 4. Test on Device
- **Over Wi-Fi:** Push to your fork and set `/.crosspoint/xslate-store.cfg` on the SD card to your fork's `raw.githubusercontent.com/.../catalog.json` URL.
- **Offline (USB / WebUI):** Copy `dist/<id>-<version>.xapp` into `/.crosspoint/apps/` on the SD card; XSlate auto-extracts it on next open.

See [docs/SDK.md](docs/SDK.md) for the full `xslate_v1` API reference and [CONTRIBUTING.md](CONTRIBUTING.md) for PR submission guidelines.
