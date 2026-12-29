// Translates XSlate's xslate_v1 app ABI onto Extended-Dessen (0..105 + 160..184).
// Apps keep their exact app_init / app_loop / app_render / app_on_exit entry points.
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "dessen.h"
#include "xslate_api.h"

extern void app_init(void) __attribute__((weak));
extern void app_loop(void) __attribute__((weak));
extern void app_render(void) __attribute__((weak));
extern void app_on_exit(void) __attribute__((weak));

static dsn_device_info g_dev;
static int32_t g_panel_w = 480;
static int32_t g_panel_h = 800;
static int32_t g_ox = 0;
static int32_t g_oy = 0;
static char g_app_dir[192] = "/app";

static int g_dirty = 0;
static int g_committed = 0;
static int g_leave = 0;
static int g_link_active = 0;

static uint32_t g_btn_pressed = 0;
static uint32_t g_btn_released = 0;
static int g_tap_pending = 0;
static int g_touch_down_pending = 0;
static int32_t g_tap_x = 0;
static int32_t g_tap_y = 0;
static int32_t g_swipe = 0;

static int32_t g_kb_state = 0;
static char g_kb_buf[513];
static int32_t g_net_status = 0;

static int cstrlen(const char* s) {
  if (!s) return 0;
  int n = 0;
  while (s[n]) ++n;
  return n;
}

static int build_app_path(const char* name, char* out, size_t cap) {
  if (!name || !name[0]) return 0;
  size_t dl = (size_t)cstrlen(g_app_dir);
  size_t nl = (size_t)cstrlen(name);
  if (dl + 1 + nl + 1 > cap) return 0;
  memcpy(out, g_app_dir, dl);
  out[dl] = '/';
  memcpy(out + dl + 1, name, nl + 1);
  return 1;
}

static void xslate_shim_init(void) {
  memset(&g_dev, 0, sizeof(g_dev));
  if (dsn_device(&g_dev, (int)sizeof(g_dev)) >= 8) {
    g_panel_w = g_dev.panel_width ? g_dev.panel_width : g_dev.width;
    g_panel_h = g_dev.panel_height ? g_dev.panel_height : g_dev.height;
    g_ox = g_dev.inset_left;
    g_oy = g_dev.inset_top;
  } else {
    unsigned s = dsn_screen();
    g_panel_w = (int32_t)(s >> 16);
    g_panel_h = (int32_t)(s & 0xffffu);
    g_ox = 0;
    g_oy = 0;
  }
  int n = dsn_fs_app_dir(g_app_dir, (int)sizeof(g_app_dir) - 1);
  if (n > 0) {
    g_app_dir[n] = '\0';
  } else {
    strcpy(g_app_dir, "/app");
  }
}

void _exit(int code) {
  dsn_exit(code);
  for (;;) {}
}

// ---- Display & Chrome -------------------------------------------------------

int32_t gfx_screen_w(void) { return g_panel_w; }
int32_t gfx_screen_h(void) { return g_panel_h; }

void gfx_clear(int32_t black) {
  dsn_clear();
  if (black) {
    dsn_fill(-g_ox, -g_oy, g_panel_w, g_panel_h, DSN_BLACK);
  }
}

void gfx_pixel(int32_t x, int32_t y, int32_t black) {
  dsn_fill(x - g_ox, y - g_oy, 1, 1, black ? DSN_BLACK : DSN_WHITE);
}

void gfx_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t black) {
  dsn_line(x0 - g_ox, y0 - g_oy, x1 - g_ox, y1 - g_oy, 1, black ? DSN_BLACK : DSN_WHITE);
}

void gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t stroke, int32_t black) {
  if (w <= 0 || h <= 0) return;
  dsn_stroke(x - g_ox, y - g_oy, w, h, black ? DSN_BLACK : DSN_WHITE, stroke > 0 ? stroke : 1, 0, 0);
}

void gfx_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t black) {
  if (w <= 0 || h <= 0) return;
  dsn_fill(x - g_ox, y - g_oy, w, h, black ? DSN_BLACK : DSN_WHITE);
}

void gfx_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, int32_t stroke, int32_t black) {
  if (w <= 0 || h <= 0) return;
  if (r < 0) r = 0;
  if (r > 127) r = 127;
  dsn_stroke(x - g_ox, y - g_oy, w, h, black ? DSN_BLACK : DSN_WHITE, stroke > 0 ? stroke : 1, r, DSN_CORNERS_ALL);
}

void gfx_fill_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, int32_t black) {
  if (w <= 0 || h <= 0) return;
  if (r < 0) r = 0;
  if (r > 127) r = 127;
  dsn_fill_round(x - g_ox, y - g_oy, w, h, black ? DSN_BLACK : DSN_WHITE, r, DSN_CORNERS_ALL);
}

void gfx_circle(int32_t cx, int32_t cy, int32_t r, int32_t black) {
  if (r < 0) return;
  int col = black ? DSN_BLACK : DSN_WHITE;
  int32_t x = r, y = 0, err = 1 - r;
  while (x >= y) {
    dsn_fill(cx + x - g_ox, cy + y - g_oy, 1, 1, col);
    dsn_fill(cx + y - g_ox, cy + x - g_oy, 1, 1, col);
    dsn_fill(cx - y - g_ox, cy + x - g_oy, 1, 1, col);
    dsn_fill(cx - x - g_ox, cy + y - g_oy, 1, 1, col);
    dsn_fill(cx - x - g_ox, cy - y - g_oy, 1, 1, col);
    dsn_fill(cx - y - g_ox, cy - x - g_oy, 1, 1, col);
    dsn_fill(cx + y - g_ox, cy - x - g_oy, 1, 1, col);
    dsn_fill(cx + x - g_ox, cy - y - g_oy, 1, 1, col);
    ++y;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      --x;
      err += 2 * (y - x) + 1;
    }
  }
}

void gfx_fill_circle(int32_t cx, int32_t cy, int32_t r, int32_t black) {
  if (r < 0) return;
  int col = black ? DSN_BLACK : DSN_WHITE;
  if (r == 0) {
    dsn_fill(cx - g_ox, cy - g_oy, 1, 1, col);
    return;
  }
  if (r <= 127) {
    dsn_fill_round(cx - r - g_ox, cy - r - g_oy, 2 * r + 1, 2 * r + 1, col, r, DSN_CORNERS_ALL);
    return;
  }
  for (int32_t dy = -r; dy <= r; ++dy) {
    int32_t dx = 0;
    while ((dx + 1) * (dx + 1) + dy * dy <= r * r) ++dx;
    dsn_fill(cx - dx - g_ox, cy + dy - g_oy, 2 * dx + 1, 1, col);
  }
}

void gfx_blit_1bpp(const uint8_t* bits, int32_t w, int32_t h, int32_t x, int32_t y, int32_t black) {
  if (!bits || w <= 0 || h <= 0) return;
  int32_t stride = (w + 7) / 8;
  dsn_bitmap(x - g_ox, y - g_oy, w, h, bits, stride * h, w, h, DSN_BITMAP_BW, DSN_BITMAP_CENTER,
             black ? DSN_BLACK : DSN_WHITE, 0);
}

void gfx_draw_text(int32_t font_id, int32_t x, int32_t y, const char* str, int32_t black) {
  if (!str) return;
  dsn_xs_draw_text(font_id, x - g_ox, y - g_oy, 0, str, cstrlen(str), black ? 1 : 0);
}

void gfx_header_band(const char* title) {
  if (!title) title = "";
  dsn_xs_header_band(title, cstrlen(title));
}

void gfx_commit(int32_t mode) {
  dsn_xs_refresh(mode);
  g_committed = 1;
}

int32_t gfx_text_w(int32_t font_id, const char* str) {
  if (!str) return 0;
  return dsn_xs_measure_text(font_id, str, cstrlen(str));
}

void gfx_draw_caps_centered(int32_t font_id, int32_t x, int32_t y, int32_t h, const char* str, int32_t black) {
  if (!str) return;
  dsn_xs_draw_text(font_id, x - g_ox, y - g_oy, h, str, cstrlen(str), black ? 1 : 0);
}

int32_t gfx_font_metric(int32_t font_id, int32_t metric) {
  return dsn_xs_ui_metric(font_id, metric);
}

// ---- Input ------------------------------------------------------------------

int32_t input_was_pressed(int32_t btn) {
  if (btn < 0 || btn > 31) return 0;
  uint32_t mask = 1u << (unsigned)btn;
  if (g_btn_pressed & mask) {
    g_btn_pressed &= ~mask;
    return 1;
  }
  return 0;
}

int32_t input_was_released(int32_t btn) {
  if (btn < 0 || btn > 31) return 0;
  uint32_t mask = 1u << (unsigned)btn;
  if (g_btn_released & mask) {
    g_btn_released &= ~mask;
    return 1;
  }
  return 0;
}

int32_t input_is_pressed(int32_t btn) {
  (void)btn;
  return 0;
}

int32_t input_was_tapped(int32_t* out_x, int32_t* out_y) {
  if (!g_tap_pending) return 0;
  g_tap_pending = 0;
  if (out_x) *out_x = g_tap_x;
  if (out_y) *out_y = g_tap_y;
  return 1;
}

int32_t input_was_touch_down(int32_t* out_x, int32_t* out_y) {
  if (!g_touch_down_pending) return 0;
  g_touch_down_pending = 0;
  if (out_x) *out_x = g_tap_x;
  if (out_y) *out_y = g_tap_y;
  return 1;
}

void input_swallow_touch(void) {
  g_tap_pending = 0;
  g_touch_down_pending = 0;
}

int32_t input_is_touch_held(int32_t* out_x, int32_t* out_y) {
  (void)out_x;
  (void)out_y;
  return 0;
}

int32_t input_pop_touch_sample(int32_t* out_x, int32_t* out_y, int32_t* out_flags) {
  dsn_touch_sample_t s = {0, 0, 0};
  if (dsn_xs_touch_pop(&s, (int)sizeof(s)) <= 0) return 0;
  if (out_x) *out_x = (int32_t)s.x + g_ox;
  if (out_y) *out_y = (int32_t)s.y + g_oy;
  if (out_flags) *out_flags = (int32_t)s.flags;
  return 1;
}

int32_t input_was_swipe(void) {
  int32_t s = g_swipe;
  g_swipe = 0;
  return s;
}

// ---- Sandboxed Storage ------------------------------------------------------

int32_t fs_read(const char* name, void* buf, int32_t cap) {
  char path[320];
  if (!buf || cap <= 0 || !build_app_path(name, path, sizeof(path))) return -1;
  int n = dsn_fs_read(path, cstrlen(path), buf, cap);
  return n >= 0 ? n : -1;
}

int32_t fs_write(const char* name, const void* buf, int32_t len) {
  char path[320];
  if (len < 0 || (!buf && len > 0) || !build_app_path(name, path, sizeof(path))) return 0;
  static const char kEmpty = 0;
  int r = dsn_fs_write(path, cstrlen(path), buf ? buf : &kEmpty, len);
  return r >= 0 ? 1 : 0;
}

int32_t fs_file_size(const char* name) {
  char path[320];
  if (!build_app_path(name, path, sizeof(path))) return -1;
  int sz = dsn_xs_fs_size(path, cstrlen(path));
  return sz >= 0 ? sz : -1;
}

int32_t fs_delete(const char* name) {
  char path[320];
  if (!build_app_path(name, path, sizeof(path))) return 0;
  return dsn_fs_delete(path, cstrlen(path)) >= 0 ? 1 : 0;
}

// ---- System & Wall Clock ----------------------------------------------------

int32_t sys_millis(void) { return (int32_t)dsn_xs_millis(); }
int32_t sys_seed(void) { return (int32_t)dsn_random(); }
int32_t sys_is_eego_a4(void) { return (g_panel_w == 552 || g_panel_h == 552) ? 1 : 0; }

int32_t sys_local_date(int32_t* out_6) {
  if (!out_6) return 0;
  dsn_clock_t c;
  memset(&c, 0, sizeof(c));
  if (dsn_clock(&c, (int)sizeof(c)) < 0 || c.year == 0) {
    for (int i = 0; i < 6; ++i) out_6[i] = 0;
    return 0;
  }
  out_6[0] = c.year;
  out_6[1] = c.month;
  out_6[2] = c.day;
  out_6[3] = c.hour;
  out_6[4] = c.minute;
  out_6[5] = c.weekday;
  return 1;
}

int32_t sys_unix_time(void) { return (int32_t)dsn_time(); }
void sys_request_update(void) { g_dirty = 1; }
void sys_prevent_sleep(int32_t on) { (void)dsn_xs_prevent_sleep(on ? 1 : 0); }
void sys_leave(void) { g_leave = 1; }

void sys_log(const char* msg) {
  if (!msg) return;
  dsn_xs_log(msg, cstrlen(msg));
}

int32_t sys_has_plugin(const char* plugin_id) {
  if (!plugin_id) return 0;
  return dsn_xs_has_plugin(plugin_id, cstrlen(plugin_id));
}

int32_t sys_set_sleep_agenda(const char* text) {
  if (!text) text = "";
  return dsn_xs_set_sleep_agenda(text, cstrlen(text)) > 0 ? 1 : 0;
}

// ---- Keyboard ---------------------------------------------------------------

int32_t ui_keyboard_open(const char* title, const char* initial, int32_t max_len, int32_t input_type) {
  if (!title) title = "Enter Text";
  if (!initial) initial = "";
  int cap = (max_len > 0 && max_len < (int)sizeof(g_kb_buf)) ? (max_len + 1) : (int)sizeof(g_kb_buf);
  g_kb_buf[0] = '\0';
  int n = dsn_xs_text_input(title, cstrlen(title), initial, cstrlen(initial), g_kb_buf, cap, input_type);
  if (n < 0) {
    g_kb_state = -1;
  } else {
    if (n >= (int)sizeof(g_kb_buf)) n = (int)sizeof(g_kb_buf) - 1;
    g_kb_buf[n] = '\0';
    g_kb_state = n > 0 ? n : 1;
  }
  return 1;
}

int32_t ui_keyboard_poll(char* out_buf, int32_t cap) {
  if (g_kb_state == 0 || !out_buf || cap <= 0) return 0;
  int32_t st = g_kb_state;
  g_kb_state = 0;
  if (st < 0) return -1;
  int len = cstrlen(g_kb_buf);
  if (len >= cap) len = cap - 1;
  if (len > 0) memcpy(out_buf, g_kb_buf, (size_t)len);
  out_buf[len] = '\0';
  return len > 0 ? len : 1;
}

// ---- IMU --------------------------------------------------------------------

int32_t sys_imu_enable(int32_t on) {
  (void)on;
  int16_t xyz[3] = {0, 0, 0};
  return dsn_accel(xyz, (int)sizeof(xyz)) >= 6 ? 1 : 0;
}

int32_t sys_imu_accel(int32_t* out_3) {
  if (!out_3) return 0;
  int16_t xyz[3] = {0, 0, 0};
  if (dsn_accel(xyz, (int)sizeof(xyz)) < 6) return 0;
  out_3[0] = xyz[0];
  out_3[1] = xyz[1];
  out_3[2] = xyz[2];
  return 1;
}

// ---- Network ----------------------------------------------------------------

int32_t net_is_connected(void) { return dsn_wifi_connect() == 0 ? 1 : 0; }
int32_t net_connect(void) { return dsn_wifi_connect() == 0 ? 1 : -1; }
int32_t net_poll(void) { return net_is_connected() ? 1 : -1; }
int32_t net_last_status(void) { return g_net_status; }

int32_t net_http_get(const char* url, void* out_buf, int32_t cap) {
  if (!url || !out_buf || cap <= 0) return -3;
  int work_cap = cap + 512;
  char* work = (char*)malloc((size_t)work_cap);
  if (!work) return -4;
  int n = dsn_request_get(work, work_cap, url);
  int status = 0;
  n = dsn_request_send(work, work_cap, n, "", 0, &status);
  g_net_status = status;
  if (n < 0) {
    free(work);
    return -5;
  }
  int take = n < cap - 1 ? n : cap - 1;
  if (take > 0) memcpy(out_buf, work, (size_t)take);
  ((char*)out_buf)[take] = '\0';
  free(work);
  return take;
}

int32_t net_download_file(const char* url, const char* filename) {
  char path[320];
  char req[512];
  if (!url || !build_app_path(filename, path, sizeof(path))) return -3;
  int n = dsn_request_get(req, (int)sizeof(req), url);
  if (n < 0) return -3;
  return dsn_request_save(req, n, path) > 0 ? 1 : -5;
}

// ---- LinkPlay / Nearby ESP-NOW ----------------------------------------------

int32_t link_start(int32_t game_id) {
  int r = dsn_xs_link_start(game_id);
  if (r > 0) g_link_active = 1;
  return r;
}
int32_t link_update(void) { return dsn_xs_link_update(); }
int32_t link_is_first(void) { return dsn_xs_link_is_first(); }
int32_t link_peer_name(char* out, int32_t cap) {
  if (!out || cap <= 0) return 0;
  return dsn_xs_link_peer_name(out, cap);
}
int32_t link_send(const void* buf, int32_t len) {
  if (!buf || len < 0 || len > 192) return 0;
  return dsn_xs_link_send(buf, len);
}
int32_t link_recv(void* buf, int32_t cap) {
  if (!buf || cap <= 0) return 0;
  return dsn_xs_link_recv(buf, cap);
}
int32_t link_say(int32_t note) { return dsn_xs_link_say(note); }
int32_t link_take_say(void) { return dsn_xs_link_take_say(); }
void link_stop(void) {
  g_link_active = 0;
  dsn_xs_link_stop();
}

// ---- Event Loop -------------------------------------------------------------

static void decode_event(unsigned ev) {
  g_btn_pressed = 0;
  g_btn_released = 0;
  g_tap_pending = 0;
  g_touch_down_pending = 0;
  g_swipe = 0;
  if (!ev) return;

  unsigned type = DSN_EV_TYPE(ev);
  int btn = -1;
  switch (type) {
    case DSN_EV_CONFIRM:
      btn = XSLATE_BTN_CONFIRM;
      break;
    case DSN_EV_BACK:
      btn = XSLATE_BTN_BACK;
      break;
    case DSN_EV_PREV:
      btn = (ev & DSN_EV_SIDEWAYS) ? XSLATE_BTN_LEFT : XSLATE_BTN_UP;
      break;
    case DSN_EV_NEXT:
      btn = (ev & DSN_EV_SIDEWAYS) ? XSLATE_BTN_RIGHT : XSLATE_BTN_DOWN;
      break;
    case DSN_EV_TAP:
    case DSN_EV_LONG_PRESS:
      g_tap_x = (int32_t)DSN_EV_X(ev) + g_ox;
      g_tap_y = (int32_t)DSN_EV_Y(ev) + g_oy;
      g_tap_pending = 1;
      g_touch_down_pending = 1;
      break;
    case DSN_EV_SWIPE_UP:
      g_swipe = 1;
      break;
    case DSN_EV_SWIPE_DOWN:
      g_swipe = 2;
      break;
    case DSN_EV_SWIPE_LEFT:
      g_swipe = 3;
      break;
    case DSN_EV_SWIPE_RIGHT:
      g_swipe = 4;
      break;
    default:
      break;
  }
  if (btn >= 0) {
    uint32_t mask = 1u << (unsigned)btn;
    g_btn_pressed |= mask;
    g_btn_released |= mask;
  }
}

int main(void) {
  xslate_shim_init();
  if (app_init) app_init();
  g_dirty = 1;

  int just_rendered = 0;
  while (!g_leave) {
    if (g_dirty) {
      g_dirty = 0;
      g_committed = 0;
      if (app_render) app_render();
      if (!g_committed) dsn_xs_refresh(XSLATE_REFRESH_FAST);
      just_rendered = 1;
    }
    unsigned ev = dsn_xs_wait_event_timeout(just_rendered ? 0u : (g_link_active ? 30u : 250u));
    just_rendered = 0;
    decode_event(ev);
    if (app_loop) app_loop();
    g_btn_pressed = 0;
    g_btn_released = 0;
    g_tap_pending = 0;
    g_touch_down_pending = 0;
    g_swipe = 0;
  }

  if (app_on_exit) app_on_exit();
  return 0;
}
