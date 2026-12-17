#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

struct SaveState {
  uint32_t magic;
  int32_t count;
};

static SaveState gState = {0x53545254u, 0};

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(XSLATE_FONT_UI, label);
  gfx_draw_caps_centered(XSLATE_FONT_UI, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  SaveState tmp;
  if (fs_read("state.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x53545254u) {
    gState = tmp;
  }
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_UP) || input_was_pressed(XSLATE_BTN_CONFIRM)) {
    gState.count++;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    gState.count--;
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t btnH = 54;
    int32_t btnY = sh - margin - btnH;
    int32_t fullW = sw - 2 * margin;
    int32_t halfW = (fullW - 12) / 2;

    if (ty >= btnY && ty <= btnY + btnH) {
      if (tx < margin + halfW) {
        gState.count = 0;
        dirty = true;
      } else {
        sys_leave();
        return;
      }
    } else {
      gState.count++;
      dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t fullW = sw - 2 * margin;
  int32_t btnH = 54;
  int32_t btnY = sh - margin - btnH;
  int32_t halfW = (fullW - 12) / 2;

  gfx_clear(0);
  gfx_header_band("STARTER APP");

  gfx_rect(margin, bodyTop + 40, fullW, 240, 3, 1);
  char num[16];
  x_append_int(num, 0, sizeof(num), gState.count, 0);
  int32_t nw = gfx_text_w(XSLATE_FONT_HUGE, num);
  gfx_draw_caps_centered(XSLATE_FONT_HUGE, margin + (fullW - nw) / 2, bodyTop + 84, 96, num, 1);

  const char* hint = "TAP ANYWHERE TO INCREMENT";
  int32_t hw = gfx_text_w(XSLATE_FONT_UI, hint);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - hw) / 2, bodyTop + 210, 36, hint, 1);

  drawButton(margin, btnY, halfW, btnH, "RESET", false);
  drawButton(margin + halfW + 12, btnY, halfW, btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  fs_write("state.bin", &gState, (int32_t)sizeof(gState));
}

}  // extern "C"
