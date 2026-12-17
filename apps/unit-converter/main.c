#include "xslate_api.h"
#include "xslate_fmt.h"

typedef struct {
  const char* label;
  const char* from_unit;
  const char* to_unit;
  int32_t scale_num;  // multiplied by 1000
  int32_t scale_den;
  int32_t is_temp;  // 1 = F->C, 2 = C->F
} ConvMode;

static const ConvMode kModes[] = {
    {"MI -> KM", "MI", "KM", 1609, 1000, 0},
    {"KM -> MI", "KM", "MI", 621, 1000, 0},
    {"FT -> M", "FT", "M", 305, 1000, 0},
    {"M -> FT", "M", "FT", 3281, 1000, 0},
    {"IN -> CM", "IN", "CM", 2540, 1000, 0},
    {"LB -> KG", "LB", "KG", 454, 1000, 0},
    {"KG -> LB", "KG", "LB", 2205, 1000, 0},
    {"F -> C", "F", "C", 1, 1, 1},
    {"C -> F", "C", "F", 1, 1, 2},
};
#define NUM_MODES 9

static int32_t g_mode = 0;
static int32_t g_input = 10;
static int32_t g_neg = 0;
static int32_t g_deep = 1;

static void format_fixed1(char* out, size_t cap, int32_t tenths) {
  size_t p = 0;
  if (tenths < 0) {
    out[p++] = '-';
    tenths = -tenths;
  }
  p = x_append_int(out, p, cap, tenths / 10, 1);
  p = x_append_str(out, p, cap, ".");
  x_append_int(out, p, cap, tenths % 10, 1);
}

static int32_t compute_tenths(void) {
  const ConvMode* m = &kModes[g_mode];
  int32_t v = g_neg ? -g_input : g_input;
  if (m->is_temp == 1) {
    return ((v - 32) * 50) / 9;
  }
  if (m->is_temp == 2) {
    return (v * 18) + 320;
  }
  int64_t scaled = (int64_t)v * (int64_t)m->scale_num * 10;
  return (int32_t)(scaled / m->scale_den);
}

static void save_state(void) {
  int32_t buf[3] = {g_mode, g_input, g_neg};
  fs_write("state.bin", buf, (int32_t)sizeof(buf));
}

XSLATE_EXPORT(app_init)
void app_init(void) {
  int32_t buf[3] = {0, 10, 0};
  if (fs_read("state.bin", buf, (int32_t)sizeof(buf)) == (int32_t)sizeof(buf)) {
    g_mode = x_clamp(buf[0], 0, NUM_MODES - 1);
    g_input = x_clamp(buf[1], 0, 99999);
    g_neg = buf[2] ? 1 : 0;
  }
  g_deep = 1;
}

static void press_key(int idx) {
  if (idx >= 0 && idx <= 8) {
    int32_t d = idx + 1;
    if (g_input < 10000) g_input = g_input * 10 + d;
  } else if (idx == 9) {
    g_input = 0;
    g_neg = 0;
  } else if (idx == 10) {
    if (g_input < 10000) g_input = g_input * 10;
  } else if (idx == 11) {
    g_input /= 10;
    if (g_input == 0) g_neg = 0;
  }
}

XSLATE_EXPORT(app_loop)
void app_loop(uint32_t now_ms) {
  (void)now_ms;
  if (input_was_released(XSLATE_BTN_BACK)) {
    save_state();
    sys_leave();
    return;
  }

  int32_t changed = 0;
  if (input_was_pressed(XSLATE_BTN_UP) || input_was_pressed(XSLATE_BTN_RIGHT)) {
    g_mode = (g_mode + 1) % NUM_MODES;
    changed = 1;
  } else if (input_was_pressed(XSLATE_BTN_DOWN) || input_was_pressed(XSLATE_BTN_LEFT)) {
    g_mode = (g_mode + NUM_MODES - 1) % NUM_MODES;
    changed = 1;
  } else if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    g_neg = !g_neg;
    changed = 1;
  }

  int32_t tx = 0, ty = 0;
  const int32_t chromeH = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT);
  if (input_was_touch_down(&tx, &ty) && ty >= chromeH) {
    const int32_t sw = gfx_screen_w();
    const int32_t sh = gfx_screen_h();
    const int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    const int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
    const int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);

    const int32_t modeH = 60;
    if (ty >= bodyTop && ty < bodyTop + modeH) {
      if (tx < sw / 3) {
        g_mode = (g_mode + NUM_MODES - 1) % NUM_MODES;
      } else if (tx > (sw * 2) / 3) {
        g_mode = (g_mode + 1) % NUM_MODES;
      } else {
        g_neg = !g_neg;
      }
      input_swallow_touch();
      changed = 1;
    } else {
      const int32_t padTop = bodyTop + modeH + 150;
      const int32_t padH = sh - margin - padTop;
      const int32_t keyH = (padH - 3 * gap) / 4;
      const int32_t keyW = (sw - 2 * margin - 2 * gap) / 3;
      if (ty >= padTop && ty < sh - margin && tx >= margin && tx < sw - margin) {
        int col = (tx - margin) / (keyW + gap);
        int row = (ty - padTop) / (keyH + gap);
        if (col >= 0 && col < 3 && row >= 0 && row < 4) {
          press_key(row * 3 + col);
          input_swallow_touch();
          changed = 1;
        }
      }
    }
  }

  if (changed) {
    save_state();
    sys_request_update();
  }
}

XSLATE_EXPORT(app_render)
void app_render(void) {
  const int32_t sw = gfx_screen_w();
  const int32_t sh = gfx_screen_h();
  const int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  const int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  const int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  const int32_t full = sw - 2 * margin;

  gfx_clear(0);
  gfx_header_band("UNIT CONVERTER");

  // Mode selector bar
  const ConvMode* m = &kModes[g_mode];
  const int32_t modeH = 60;
  gfx_fill_rect(margin, bodyTop, full, modeH, 1);
  char hdr[40];
  size_t p = 0;
  p = x_append_str(hdr, p, sizeof(hdr), "<  ");
  p = x_append_str(hdr, p, sizeof(hdr), m->label);
  x_append_str(hdr, p, sizeof(hdr), "  >");
  const int32_t hw = gfx_text_w(XSLATE_FONT_UI, hdr);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - hw) / 2, bodyTop, modeH, hdr, 0);

  // Input & output readout
  int32_t y = bodyTop + modeH + 14;
  char inStr[40];
  p = 0;
  if (g_neg && g_input > 0) p = x_append_str(inStr, p, sizeof(inStr), "-");
  p = x_append_int(inStr, p, sizeof(inStr), g_input, 1);
  p = x_append_str(inStr, p, sizeof(inStr), " ");
  x_append_str(inStr, p, sizeof(inStr), m->from_unit);
  const int32_t iw = gfx_text_w(XSLATE_FONT_LARGE, inStr);
  gfx_draw_caps_centered(XSLATE_FONT_LARGE, sw - margin - iw, y, 48, inStr, 1);

  y += 52;
  char outStr[48];
  char numStr[24];
  format_fixed1(numStr, sizeof(numStr), compute_tenths());
  p = 0;
  p = x_append_str(outStr, p, sizeof(outStr), "= ");
  p = x_append_str(outStr, p, sizeof(outStr), numStr);
  p = x_append_str(outStr, p, sizeof(outStr), " ");
  x_append_str(outStr, p, sizeof(outStr), m->to_unit);
  const int32_t ow = gfx_text_w(XSLATE_FONT_LARGE, outStr);
  gfx_draw_caps_centered(XSLATE_FONT_LARGE, sw - margin - ow, y, 56, outStr, 1);
  gfx_fill_rect(margin, y + 66, full, 3, 1);

  // 3x4 keypad
  static const char* const kKeys[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "CLR", "0", "DEL"};
  const int32_t padTop = bodyTop + modeH + 150;
  const int32_t padH = sh - margin - padTop;
  const int32_t keyH = (padH - 3 * gap) / 4;
  const int32_t keyW = (full - 2 * gap) / 3;
  for (int i = 0; i < 12; ++i) {
    const int col = i % 3;
    const int row = i / 3;
    const int32_t kx = margin + col * (keyW + gap);
    const int32_t ky = padTop + row * (keyH + gap);
    const int filled = (i == 9);
    if (filled) {
      gfx_fill_rect(kx, ky, keyW, keyH, 1);
    } else {
      gfx_rect(kx, ky, keyW, keyH, 2, 1);
    }
    const int32_t kw = gfx_text_w(XSLATE_FONT_UI, kKeys[i]);
    gfx_draw_caps_centered(XSLATE_FONT_UI, kx + (keyW - kw) / 2, ky, keyH, kKeys[i], !filled);
  }

  gfx_commit(g_deep ? XSLATE_REFRESH_HALF : XSLATE_REFRESH_FAST);
  g_deep = 0;
}

XSLATE_EXPORT(app_on_exit)
void app_on_exit(void) { save_state(); }
