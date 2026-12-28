# XSlate WebAssembly SDK Reference (`xslate_v1`)

XSlate runs `.xapp` packages inside a PSRAM-backed `wasm3` runtime with O(1) C-stack trampoline dispatch. One compiled `app.wasm` runs across all XSlate e-ink devices (EEGO A4 `552×768`, X4 Pro `480×800`, BOOX Picco `480×800`).

---

## 1. Required Exports

Every `app.wasm` must export these four C functions (using `XSLATE_EXPORT`):

```cpp
extern "C" {
XSLATE_EXPORT(app_init)    void app_init(void);    // Called once on launch
XSLATE_EXPORT(app_loop)    void app_loop(void);    // Polled ~20-50 Hz; handle input & call sys_request_update()
XSLATE_EXPORT(app_render)  void app_render(void);  // Draw frame and call gfx_commit()
XSLATE_EXPORT(app_on_exit) void app_on_exit(void); // Called before unload; flush saves here
}
```

> **Tip:** Only call `sys_request_update()` when state changes so the e-ink display stays crisp and battery-friendly.

---

## 2. Host Imports (`sdk/xslate_api.h`)

### Display & Chrome
| Function | Description |
| :--- | :--- |
| `int32_t gfx_screen_w(void)` | Current panel width in pixels |
| `int32_t gfx_screen_h(void)` | Current panel height in pixels |
| `void gfx_clear(int32_t black)` | Clear framebuffer (`0` = white paper, `1` = black ink) |
| `void gfx_pixel(x, y, black)` | Draw a single pixel |
| `void gfx_line(x0, y0, x1, y1, black)` | Draw a 1px line |
| `void gfx_rect(x, y, w, h, stroke, black)` | Draw a stroked rectangle |
| `void gfx_fill_rect(x, y, w, h, black)` | Fill a solid rectangle |
| `void gfx_header_band(const char* title)` | Draw standard XSlate black header band with white title |
| `void gfx_commit(int32_t mode)` | Push framebuffer to e-ink (`XSLATE_REFRESH_FAST=0`, `HALF=1`, `FULL=2`) |

### Typography & Layout Metrics
| Function | Description |
| :--- | :--- |
| `int32_t gfx_text_w(font_id, const char* str)` | Measure string width in pixels |
| `void gfx_draw_caps_centered(font_id, x, y, h, str, black)` | Draw text optically centered vertically in `[y, y+h)` |
| `int32_t gfx_font_metric(font_id, metric)` | Query `LINE_HEIGHT`, `INK_HEIGHT`, `CHROME_HEIGHT`, `BODY_TOP`, `MARGIN`, `GUTTER` |

Fonts: `XSLATE_FONT_TILE (0)` (`13px` ink), `XSLATE_FONT_UI (1)` (`25px` ink), `XSLATE_FONT_LARGE (2)` (`57px` ink), `XSLATE_FONT_HUGE (3)` (`82px` ink).

### Shared UI & Text-Safety Helpers (`sdk/xslate_ui.h`)
Always include `../../sdk/xslate_ui.h` for buttons, grid cells, status banners, modals, and rules screens so text never clips or overflows on `480×800` or `552×768` panels:

| Function | Description |
| :--- | :--- |
| `xui_draw_fitted_centered(max_font, x, y, w, h, text, black)` | Auto-steps down font (`HUGE → LARGE → UI → TILE`) until both text width and `INK_HEIGHT` fit inside `(w-8, h-6)`, then draws centered |
| `xui_draw_wrapped(font, x, y, w, h, text, black, centered)` | Word-wraps inside `[x, x+w) × [y, y+h)`, breaks overlong tokens, honors `\n`, and automatically steps down font size if wrapped lines would exceed `h` |
| `xui_draw_button(x, y, w, h, label, inv, max_font)` | Draws a bordered/filled button with auto-fitted label text |
| `xui_fill_dither(x, y, w, h, dark)` | Fast 1bpp tiled light-gray (`dark=0`) or dark-gray (`dark=1`) dither fill for board slabs and disabled areas |
| `xui_draw_ring_disc(cx, cy, r, weight, dark)` | CrossPlay-style disc/stone (solid black or white with heavy black ring) |
| `xui_draw_dimmed_disc(cx, cy, r)` | Dimmed 50% dithered circle for unavailable slots |
| `xui_draw_thick_line(x0, y0, x1, y1, weight, black)` | Thick square-brush line with uniform weight on diagonals |
| `xui_draw_link_searching(game_name)` / `xui_draw_link_disconnected(reason)` | Uniform word-wrapped LinkPlay lobby and disconnect screens |

### Input (Touch + Hardware Buttons)
| Function | Description |
| :--- | :--- |
| `int32_t input_was_pressed(btn)` | Edge-triggered button press (`BACK=0`, `CONFIRM=1`, `LEFT=2`, `RIGHT=3`, `UP=4`, `DOWN=5`) |
| `int32_t input_was_released(btn)` | Edge-triggered button release |
| `int32_t input_is_pressed(btn)` | Level-triggered button state |
| `int32_t input_was_touch_down(&x, &y)` | Immediate touch-down coordinates (recommended for crisp e-ink responsiveness) |
| `int32_t input_was_tapped(&x, &y)` | Tap-release coordinates |
| `int32_t input_is_touch_held(&x, &y)` | `1` if touch is currently held down (`xslate_v1`, Firmware 2.3.0+) |
| `int32_t input_pop_touch_sample(&x, &y, &flags)` | Pop buffered stroke sample captured outside `RenderLock` (`flags`: `1=down`, `2=move`, `4=up`, Firmware 2.3.0+) |
| `void input_swallow_touch(void)` | Consume pending touch event |

### Sandboxed Storage (requires `"storage"` permission)
Files are jailed strictly to `/.crosspoint/app-data/<id>/<name>` (max 64 KB per file, alphanumeric/`._-` filenames only):
- `int32_t fs_read(const char* name, void* buf, int32_t cap)` → bytes read (`0` if missing/denied)
- `int32_t fs_write(const char* name, const void* buf, int32_t len)` → `1` on success, `0` on failure

### Optional Network (requires `"network"` permission)
| Function | Description |
| :--- | :--- |
| `int32_t net_is_connected(void)` | Returns `1` if `"network"` is granted and Wi-Fi is connected, else `0` |
| `int32_t net_last_status(void)` | Last HTTP status code (e.g. `200`, `404`), or `0` |
| `int32_t net_http_get(url, out_buf, cap)` | HTTPS/HTTP GET streaming up to `min(cap-1, 32768)` bytes (null-terminated). Returns bytes read `>= 0`, or negative error (`-1` denied, `-2` offline, `-3` bad URL/cap, `-4` low heap, `-5` HTTP error) |

### Optional LinkPlay / Nearby ESP-NOW (`sdk/xslate_link.h`, requires `"nearby"` permission)
Include `../../sdk/xslate_link.h` for the official CrossPlay `XSLATE_GAME_ID_*` registry (use `>= 0x8000` for brand-new community games) and native two-sided rematch negotiation:
- `link_start(game_id)`, `link_update()` (`0=Off, 1=Searching, 2=YourTurn, 3=TheirTurn, 4=Over`), `link_is_first()`, `link_peer_name(out, cap)`
- `link_send(buf, len)`, `link_recv(buf, cap)` — exchange shared game state structs (`<= 192` bytes; `static_assert` size & validate with `plausible()` for CrossPlay parity)
- `link_say(note)`, `link_take_say()` — 1-byte out-of-band `Say` channel (`XSLATE_LINK_NOTE_PLAY_AGAIN = 1`, `XSLATE_LINK_NOTE_LEAVING = 2`) wrapped by `xlink_rematch_propose()` / `xlink_rematch_poll()` / `xlink_leave()`
- `link_stop()` — tears down the ESP-NOW session (auto-sleep is automatically suppressed while a LinkPlay session is active)

### System
- `int32_t sys_millis(void)` — Milliseconds since boot
- `int32_t sys_seed(void)` — Hardware entropy seed
- `int32_t sys_is_eego_a4(void)` — `1` on EEGO A4, `0` otherwise
- `void sys_request_update(void)` — Schedule `app_render()`
- `void sys_prevent_sleep(int32_t on)` — Requires `"prevent_sleep"` permission
- `void sys_leave(void)` — Return cleanly to the Games/Apps shelf
- `void sys_log(const char* msg)` — Print to serial log under `[WASM]`

---

## 3. `manifest.json` Schema

```json
{
  "id": "my-app",
  "name": "MY APP",
  "version": "1.0.0",
  "category": "app",
  "subcategory": "utility",
  "abi": 1,
  "min_firmware": "2.0.0",
  "author": "Your Name",
  "description": "Short summary shown in the on-device Store.",
  "controls": ["touch", "buttons"],
  "memory_kb": 128,
  "permissions": ["storage", "network"],
  "entry": "app.wasm",
  "icon": "icon32.bin"
}
```


## Built-In System Keyboard (`xslate_v1`, Firmware 2.2.0+)

Apps can reuse XSlate's built-in multi-layout system keyboard (`KeyboardEntryActivity`) instead of building a custom keyboard:

```c
// Open modal keyboard: input_type = XSLATE_KB_TEXT (0), XSLATE_KB_PASSWORD (1), or XSLATE_KB_URL (2)
ui_keyboard_open("NEW EVENT", "", 64, XSLATE_KB_TEXT);

// Poll inside app_loop():
char buf[128];
int32_t res = ui_keyboard_poll(buf, sizeof(buf));
if (res > 0) {
  // Confirmed: buf contains null-terminated UTF-8 text
} else if (res < 0) {
  // User cancelled
}
```

## Optional Companion Plugins (`category: "plugin"`, Firmware 2.2.0+)

Plugins are optional browser/device add-ons stored under `plugins/<id>/` (`manifest.json`, `plugin.js`, `README.md`) and installed into `/.crosspoint/plugins/<id>/`.

- An app may optionally reference Store plugins in its `manifest.json`:
  ```json
  "recommended_plugins": [
    {
      "id": "daybook-web",
      "reason": "Manage events, tasks, and calendar feeds from your browser."
    }
  ]
  ```
- When a user installs an app with a recommended plugin, the App Store presents an explicit opt-in **`[INSTALL PLUGIN]` / `[NO THANKS]`** prompt.
- Apps **must** function completely without any plugin and may check `sys_has_plugin("daybook-web")` to show optional helper hints.


## Generic Sleep-Screen Agenda (`xslate_v1`, Firmware 2.2.0+)

Calendar or productivity apps with `"storage"` permission can write a short plain-text summary (up to 6 lines, ≤ 512 bytes) to the device's default sleep screen via `sys_set_sleep_agenda()`:

```c
sys_set_sleep_agenda("DAYBOOK · DEC 17, 2026\n09:00 Standup\n[ ] Ship XSlate 2.2.0\n");

// Pass an empty string to clear the sleep-screen agenda card:
sys_set_sleep_agenda("");
```

## Accelerometer / Tilt Input (`xslate_v1`, Firmware 2.2.1+)

Apps can opt into on-demand accelerometer readings for tilt controls (works on both 6-axis IMUs and accelerometer-only devices). The sensor starts in low-power standby and is automatically put back to sleep when the app exits:

```c
// Probe & wake the accelerometer (returns 1 if hardware IMU is available, 0 otherwise)
if (sys_imu_enable(1)) {
  int32_t xyz[3]; // milli-g (1000 ≈ 1g)
  if (sys_imu_accel(xyz)) {
    // xyz[0] = ax, xyz[1] = ay, xyz[2] = az
  }
  sys_imu_enable(0); // Put sensor back into low-power standby when not actively polling
}
```
