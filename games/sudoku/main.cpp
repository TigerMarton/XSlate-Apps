// Sudoku — standalone WASM (.xapp) for XSlate.
#include "xslate_api.h"
#include "xslate_fmt.h"

namespace {
static uint8_t g_sol[81];
static uint8_t g_grid[81];
static bool g_fixed[81];
static int g_sel = 40;
static bool g_won = false;
static int32_t g_solved = 0;
static bool g_deep = true;
static uint32_t g_rng = 0x50D0C0u;

static uint32_t nextRand() {
  uint32_t x = g_rng ? g_rng : 0x50D0C0u;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static void saveStats() { fs_write("solved.bin", &g_solved, (int32_t)sizeof(g_solved)); }
static void loadStats() {
  int32_t s = 0;
  if (fs_read("solved.bin", &s, (int32_t)sizeof(s)) == (int32_t)sizeof(s) && s > 0) g_solved = s;
}

// Generate a valid Sudoku by permuting a canonical Latin-band solution (instant, zero recursion).
static void generatePuzzle() {
  static const uint8_t kBase[81] = {
      1, 2, 3, 4, 5, 6, 7, 8, 9,  4, 5, 6, 7, 8, 9, 1, 2, 3,  7, 8, 9, 1, 2, 3, 4, 5, 6,
      2, 3, 4, 5, 6, 7, 8, 9, 1,  5, 6, 7, 8, 9, 1, 2, 3, 4,  8, 9, 1, 2, 3, 4, 5, 6, 7,
      3, 4, 5, 6, 7, 8, 9, 1, 2,  6, 7, 8, 9, 1, 2, 3, 4, 5,  9, 1, 2, 3, 4, 5, 6, 7, 8,
  };
  uint8_t map[10] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
  for (int i = 9; i > 1; --i) {
    int j = 1 + (int)(nextRand() % (uint32_t)i);
    uint8_t t = map[i];
    map[i] = map[j];
    map[j] = t;
  }
  int rowPerm[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
  int colPerm[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
  for (int b = 0; b < 3; ++b) {
    for (int i = 2; i > 0; --i) {
      int j = (int)(nextRand() % (uint32_t)(i + 1));
      int tr = rowPerm[b * 3 + i];
      rowPerm[b * 3 + i] = rowPerm[b * 3 + j];
      rowPerm[b * 3 + j] = tr;
      int tc = colPerm[b * 3 + i];
      colPerm[b * 3 + i] = colPerm[b * 3 + j];
      colPerm[b * 3 + j] = tc;
    }
  }
  for (int r = 0; r < 9; ++r) {
    for (int c = 0; c < 9; ++c) {
      uint8_t v = map[kBase[rowPerm[r] * 9 + colPerm[c]]];
      g_sol[r * 9 + c] = v;
      g_grid[r * 9 + c] = v;
      g_fixed[r * 9 + c] = true;
    }
  }
  // Remove ~42 cells symmetrically for a pleasant medium puzzle
  int holes = 0;
  for (int tries = 0; tries < 200 && holes < 42; ++tries) {
    int idx = (int)(nextRand() % 81u);
    if (g_fixed[idx]) {
      g_fixed[idx] = false;
      g_grid[idx] = 0;
      ++holes;
    }
  }
  g_won = false;
  g_sel = 40;
  for (int i = 0; i < 81; ++i)
    if (!g_fixed[i]) {
      g_sel = i;
      break;
    }
  g_deep = true;
}

static bool hasConflict(int idx) {
  uint8_t v = g_grid[idx];
  if (v == 0) return false;
  int r = idx / 9, c = idx % 9;
  for (int k = 0; k < 9; ++k) {
    if (k != c && g_grid[r * 9 + k] == v) return true;
    if (k != r && g_grid[k * 9 + c] == v) return true;
  }
  int br = (r / 3) * 3, bc = (c / 3) * 3;
  for (int dr = 0; dr < 3; ++dr)
    for (int dc = 0; dc < 3; ++dc) {
      int ni = (br + dr) * 9 + (bc + dc);
      if (ni != idx && g_grid[ni] == v) return true;
    }
  return false;
}

static bool checkWin() {
  for (int i = 0; i < 81; ++i)
    if (g_grid[i] == 0 || hasConflict(i)) return false;
  return true;
}

static void enterDigit(uint8_t d) {
  if (g_won || g_fixed[g_sel]) return;
  g_grid[g_sel] = d;
  if (checkWin()) {
    g_won = true;
    ++g_solved;
    saveStats();
  }
  sys_request_update();
}

}  // namespace

XSLATE_EXPORT(app_init)
void app_init(void) {
  g_rng = (uint32_t)sys_seed();
  loadStats();
  generatePuzzle();
}

XSLATE_EXPORT(app_loop)
void app_loop(uint32_t now_ms) {
  (void)now_ms;
  if (input_was_released(XSLATE_BTN_BACK)) {
    saveStats();
    sys_leave();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_UP)) {
    g_sel = (g_sel + 72) % 81;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    g_sel = (g_sel + 9) % 81;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_LEFT)) {
    g_sel = (g_sel / 9) * 9 + ((g_sel % 9) + 8) % 9;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    g_sel = (g_sel / 9) * 9 + ((g_sel % 9) + 1) % 9;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM) && g_won) {
    generatePuzzle();
    sys_request_update();
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty) && ty >= gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT)) {
    int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
    int32_t margin = 12;
    int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t padH = 60;
    int32_t padTop = sh - margin - 2 * padH - 8;
    int32_t gridTop = bodyTop + 34;
    int32_t cell = x_min((sw - 2 * margin) / 9, (padTop - 14 - gridTop) / 9);
    int32_t gx = (sw - cell * 9) / 2;

    if (tx >= gx && tx < gx + cell * 9 && ty >= gridTop && ty < gridTop + cell * 9) {
      int c = (tx - gx) / cell;
      int r = (ty - gridTop) / cell;
      g_sel = r * 9 + c;
      sys_request_update();
      input_swallow_touch();
      return;
    }

    if (ty >= padTop && ty < sh - margin && tx >= margin && tx < sw - margin) {
      int row = (ty - padTop) / (padH + 8);
      int32_t keyW = (sw - 2 * margin - 4 * 6) / 5;
      int col = (tx - margin) / (keyW + 6);
      if (row == 0 && col >= 0 && col < 5) {
        enterDigit((uint8_t)(col + 1));
      } else if (row == 1 && col >= 0 && col < 4) {
        enterDigit((uint8_t)(col + 6));
      } else if (row == 1 && col == 4) {
        if (g_won) {
          generatePuzzle();
          sys_request_update();
        } else {
          enterDigit(0);
        }
      }
      input_swallow_touch();
    }
  }
}

XSLATE_EXPORT(app_render)
void app_render(void) {
  int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
  int32_t margin = 12;
  int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t padH = 60;
  int32_t padTop = sh - margin - 2 * padH - 8;

  gfx_clear(0);
  gfx_header_band("SUDOKU");

  char hdr[40];
  if (g_won) {
    size_t p = x_append_str(hdr, 0, sizeof(hdr), "SOLVED! TOTAL: ");
    x_append_int(hdr, p, sizeof(hdr), g_solved, 1);
  } else {
    size_t p = x_append_str(hdr, 0, sizeof(hdr), "SOLVED: ");
    x_append_int(hdr, p, sizeof(hdr), g_solved, 1);
  }
  int32_t hw = gfx_text_w(XSLATE_FONT_TILE, hdr);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - hw) / 2, bodyTop, 26, hdr, 1);

  int32_t gridTop = bodyTop + 34;
  int32_t cell = x_min((sw - 2 * margin) / 9, (padTop - 14 - gridTop) / 9);
  int32_t gw = cell * 9;
  int32_t gx = (sw - gw) / 2;

  for (int i = 0; i < 81; ++i) {
    int r = i / 9, c = i % 9;
    int32_t cx = gx + c * cell, cy = gridTop + r * cell;
    bool sel = (i == g_sel);
    if (sel) gfx_fill_rect(cx + 1, cy + 1, cell - 2, cell - 2, 1);
    if (g_grid[i] != 0) {
      char d[2] = {(char)('0' + g_grid[i]), '\0'};
      int32_t font = g_fixed[i] ? XSLATE_FONT_UI : XSLATE_FONT_TILE;
      int32_t dw = gfx_text_w(font, d);
      gfx_draw_caps_centered(font, cx + (cell - dw) / 2, cy, cell, d, sel ? 0 : 1);
      if (hasConflict(i)) {
        gfx_fill_rect(cx + 4, cy + cell - 6, cell - 8, 3, sel ? 0 : 1);
      }
    }
  }

  // Grid lines (bold 3x3 borders)
  for (int i = 0; i <= 9; ++i) {
    int32_t t = (i % 3 == 0) ? 3 : 1;
    gfx_fill_rect(gx + i * cell - t / 2, gridTop, t, gw, 1);
    gfx_fill_rect(gx, gridTop + i * cell - t / 2, gw, t, 1);
  }

  // 2x5 keypad: 1..5 / 6..9 + CLR (or NEW when won)
  int32_t keyW = (sw - 2 * margin - 4 * 6) / 5;
  for (int r = 0; r < 2; ++r) {
    for (int c = 0; c < 5; ++c) {
      int32_t kx = margin + c * (keyW + 6);
      int32_t ky = padTop + r * (padH + 8);
      bool isAction = (r == 1 && c == 4);
      if (isAction) gfx_fill_rect(kx, ky, keyW, padH, 1);
      else gfx_rect(kx, ky, keyW, padH, 2, 1);
      char lbl[6];
      if (isAction) {
        x_append_str(lbl, 0, sizeof(lbl), g_won ? "NEW" : "CLR");
      } else {
        lbl[0] = (char)('1' + r * 5 + c);
        lbl[1] = '\0';
      }
      int32_t lw = gfx_text_w(XSLATE_FONT_UI, lbl);
      gfx_draw_caps_centered(XSLATE_FONT_UI, kx + (keyW - lw) / 2, ky, padH, lbl, isAction ? 0 : 1);
    }
  }

  gfx_commit(g_deep ? XSLATE_REFRESH_HALF : XSLATE_REFRESH_FAST);
  g_deep = false;
}

XSLATE_EXPORT(app_on_exit)
void app_on_exit(void) { saveStats(); }
