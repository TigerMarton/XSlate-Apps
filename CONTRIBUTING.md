# Contributing New Games & Apps to XSlate-Apps

We welcome community-built games and utilities for XSlate 2.0+!

## 1. Choose a Folder & ID
- Put games under `games/<id>/` with `"category": "game"` in `manifest.json`.
- Put utilities/apps under `apps/<id>/` with `"category": "app"` in `manifest.json`.
- Use lowercase letters, digits, and hyphens for `<id>` (e.g. `my-puzzle`).

## 2. Start from the Template
```bash
cp -r templates/starter-app games/my-puzzle
```
Include:
- `manifest.json` (valid JSON, `abi: 1`, `min_firmware: "2.0.0"`, explicit `permissions`)
- `main.cpp` or `main.c` (exporting `app_init`, `app_loop`, `app_render`, `app_on_exit`)
- `icon32.bin` (128-byte raw 32×32 1bpp monochrome bitmap, row-major MSB-first)

## 3. Guidelines for Great E-Ink Apps
- **Dynamic Layout & Text Safety (`sdk/xslate_ui.h`):** Always compute positions from `gfx_screen_w()` / `gfx_screen_h()` and `gfx_font_metric(...)`, and use `xui_draw_wrapped()`, `xui_draw_fitted_centered()`, and `xui_draw_button()` from `sdk/xslate_ui.h` so text never overflows cards, grid cells, or buttons on EEGO A4 (`552×768`), X4 Pro (`480×800`), or BOOX Picco (`480×800`).
- **LinkPlay Wire Compatibility (`sdk/xslate_link.h`):** Use official `XSLATE_GAME_ID_*` IDs (or `>= 0x8000` for new community games), `static_assert` the wire struct size against CrossPlay when interoperating, and use `xui_draw_link_searching()` / `xlink_rematch_*` for consistent lobbies and rematches.
- **Always Provide an Exit Path:** Handle `input_was_pressed(XSLATE_BTN_BACK)` AND include a visible on-screen `EXIT` button calling `sys_leave()`.
- **Minimal Refreshes:** Only call `sys_request_update()` when state actually changes; use `XSLATE_REFRESH_FAST` for interactive updates.
- **No External Libc:** Keep `-nostdlib -fno-builtin` (handled automatically by `sdk/build_xapp.sh`) and use `sdk/xslate_fmt.h` helpers.

## 4. Build, Verify & Open a PR
```bash
python3 scripts/build_catalog.py
```
`build_catalog.py` compiles every package, verifies zero unsupported WASM imports (`verify_wasm_imports`), checks 128-byte icon sizes, and updates `catalog.json`. Commit your package directory and updated `catalog.json` (do **not** commit `dist/*.xapp` binaries — those are attached to GitHub Releases) and open a Pull Request!
