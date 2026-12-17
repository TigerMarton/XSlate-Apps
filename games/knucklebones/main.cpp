// Knucklebones — standalone WASM (.xapp) for XSlate.
#include "xslate_api.h"
#include "xslate_fmt.h"

namespace {
static uint8_t g_player[3][3];  // [col][slot]
static uint8_t g_ai[3][3];
static uint8_t g_die = 1;
static int g_cursor = 1;
static bool g_over = false;
static int32_t g_wins = 0;
static int32_t g_losses = 0;
static bool g_deep = true;
static uint32_t g_rng = 0xD1CEB04Eu;

static uint32_t nextRand() {
  uint32_t x = g_rng ? g_rng : 0xD1CEB04Eu;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static uint8_t rollDie() { return (uint8_t)(1 + (nextRand() % 6u)); }

static int colScore(const uint8_t col[3]) {
  int total = 0;
  for (int i = 0; i < 3; ++i) {
    if (col[i] == 0) continue;
    int mult = 0;
    for (int j = 0; j < 3; ++j)
      if (col[j] == col[i]) ++mult;
    total += col[i] * mult;
  }
  return total;
}

static int boardScore(const uint8_t b[3][3]) { return colScore(b[0]) + colScore(b[1]) + colScore(b[2]); }

static bool isFull(const uint8_t b[3][3]) {
  for (int c = 0; c < 3; ++c)
    for (int s = 0; s < 3; ++s)
      if (b[c][s] == 0) return false;
  return true;
}

static bool placeDie(uint8_t own[3][3], uint8_t opp[3][3], int col, uint8_t val) {
  int slot = -1;
  for (int s = 0; s < 3; ++s)
    if (own[col][s] == 0) {
      slot = s;
      break;
    }
  if (slot < 0) return false;
  own[col][slot] = val;
  // Destroy matching dice in opponent's column and compact
  int out = 0;
  for (int s = 0; s < 3; ++s) {
    if (opp[col][s] != 0 && opp[col][s] != val) opp[col][out++] = opp[col][s];
  }
  while (out < 3) opp[col][out++] = 0;
  return true;
}

static void saveStats() {
  int32_t buf[2] = {g_wins, g_losses};
  fs_write("stats.bin", buf, (int32_t)sizeof(buf));
}

static void loadStats() {
  int32_t buf[2] = {0, 0};
  if (fs_read("stats.bin", buf, (int32_t)sizeof(buf)) == (int32_t)sizeof(buf)) {
    g_wins = buf[0];
    g_losses = buf[1];
  }
}

static void resetGame() {
  x_memset(g_player, 0, sizeof(g_player));
  x_memset(g_ai, 0, sizeof(g_ai));
  g_die = rollDie();
  g_over = false;
  g_cursor = 1;
  g_deep = true;
}

static void aiTurn() {
  uint8_t d = rollDie();
  int bestCol = -1, bestGain = -10000;
  for (int c = 0; c < 3; ++c) {
    uint8_t aCopy[3][3], pCopy[3][3];
    x_memcpy(aCopy, g_ai, sizeof(aCopy));
    x_memcpy(pCopy, g_player, sizeof(pCopy));
    if (!placeDie(aCopy, pCopy, c, d)) continue;
    int gain = (boardScore(aCopy) - boardScore(pCopy)) + (int)(nextRand() & 1u);
    if (gain > bestGain) {
      bestGain = gain;
      bestCol = c;
    }
  }
  if (bestCol >= 0) placeDie(g_ai, g_player, bestCol, d);
}

static void playerMove(int col) {
  if (g_over) return;
  if (!placeDie(g_player, g_ai, col, g_die)) return;
  if (isFull(g_player)) {
    g_over = true;
  } else {
    aiTurn();
    if (isFull(g_ai)) g_over = true;
    else g_die = rollDie();
  }
  if (g_over) {
    int ps = boardScore(g_player), as = boardScore(g_ai);
    if (ps > as) ++g_wins;
    else if (as > ps) ++g_losses;
    saveStats();
  }
  sys_request_update();
}

static void drawDieBox(int32_t x, int32_t y, int32_t s, uint8_t val, bool filled) {
  if (filled) gfx_fill_rect(x, y, s, s, 1);
  else {
    gfx_fill_rect(x, y, s, s, 0);
    gfx_rect(x, y, s, s, 2, 1);
  }
  if (val == 0) return;
  int32_t pip = x_max(5, s / 7);
  int32_t q1 = x + s / 4 - pip / 2;
  int32_t q2 = x + s / 2 - pip / 2;
  int32_t q3 = x + (3 * s) / 4 - pip / 2;
  int32_t r1 = y + s / 4 - pip / 2;
  int32_t r2 = y + s / 2 - pip / 2;
  int32_t r3 = y + (3 * s) / 4 - pip / 2;
  int32_t col = filled ? 0 : 1;
  if (val == 1 || val == 3 || val == 5) gfx_fill_rect(q2, r2, pip, pip, col);
  if (val >= 2) {
    gfx_fill_rect(q1, r1, pip, pip, col);
    gfx_fill_rect(q3, r3, pip, pip, col);
  }
  if (val >= 4) {
    gfx_fill_rect(q3, r1, pip, pip, col);
    gfx_fill_rect(q1, r3, pip, pip, col);
  }
  if (val == 6) {
    gfx_fill_rect(q1, r2, pip, pip, col);
    gfx_fill_rect(q3, r2, pip, pip, col);
  }
}

}  // namespace

XSLATE_EXPORT(app_init)
void app_init(void) {
  g_rng = (uint32_t)sys_seed();
  loadStats();
  resetGame();
}

XSLATE_EXPORT(app_loop)
void app_loop(uint32_t now_ms) {
  (void)now_ms;
  if (input_was_released(XSLATE_BTN_BACK)) {
    saveStats();
    sys_leave();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_LEFT)) {
    g_cursor = (g_cursor + 2) % 3;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    g_cursor = (g_cursor + 1) % 3;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (g_over) {
      resetGame();
      sys_request_update();
    } else {
      playerMove(g_cursor);
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty) && ty >= gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT)) {
    int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
    int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t btnY = sh - margin - 72;
    if (ty >= btnY) {
      resetGame();
      sys_request_update();
      input_swallow_touch();
      return;
    }
    int32_t colW = (sw - 2 * margin) / 3;
    if (tx >= margin && tx < sw - margin) {
      int col = x_clamp((tx - margin) / colW, 0, 2);
      if (g_over) {
        resetGame();
        sys_request_update();
      } else {
        g_cursor = col;
        playerMove(col);
      }
      input_swallow_touch();
    }
  }
}

XSLATE_EXPORT(app_render)
void app_render(void) {
  int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * margin;
  int32_t btnH = 72, btnY = sh - margin - btnH;

  gfx_clear(0);
  gfx_header_band("KNUCKLEBONES");

  // Score strip
  char hdr[48];
  int ps = boardScore(g_player), as = boardScore(g_ai);
  size_t p = x_append_str(hdr, 0, sizeof(hdr), "YOU ");
  p = x_append_int(hdr, p, sizeof(hdr), ps, 1);
  p = x_append_str(hdr, p, sizeof(hdr), "  VS  AI ");
  p = x_append_int(hdr, p, sizeof(hdr), as, 1);
  p = x_append_str(hdr, p, sizeof(hdr), "   W:");
  x_append_int(hdr, p, sizeof(hdr), g_wins, 1);
  int32_t hw = gfx_text_w(XSLATE_FONT_TILE, hdr);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - hw) / 2, bodyTop, 28, hdr, 1);

  int32_t gridTop = bodyTop + 36;
  int32_t availH = btnY - gap - gridTop;
  int32_t cell = x_min((full - 2 * gap) / 3, (availH - 96) / 6);
  int32_t colStep = cell + gap;
  int32_t gx = (sw - (cell * 3 + gap * 2)) / 2;

  // AI 3x3 board (top)
  for (int c = 0; c < 3; ++c) {
    for (int s = 0; s < 3; ++s) {
      drawDieBox(gx + c * colStep, gridTop + s * (cell + 4), cell, g_ai[c][s], false);
    }
    char cs[8];
    x_append_int(cs, 0, sizeof(cs), colScore(g_ai[c]), 1);
    int32_t cw = gfx_text_w(XSLATE_FONT_TILE, cs);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, gx + c * colStep + (cell - cw) / 2, gridTop + 3 * (cell + 4) + 2, 22, cs,
                           1);
  }

  // Middle active die / result banner
  int32_t midY = gridTop + 3 * (cell + 4) + 28;
  if (g_over) {
    const char* res = ps > as ? "YOU WIN!" : (as > ps ? "AI WINS!" : "DRAW!");
    int32_t rw = gfx_text_w(XSLATE_FONT_LARGE, res);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, (sw - rw) / 2, midY, 54, res, 1);
  } else {
    const char* lbl = "PLACE DIE:";
    int32_t lw = gfx_text_w(XSLATE_FONT_UI, lbl);
    gfx_draw_caps_centered(XSLATE_FONT_UI, sw / 2 - lw - 10, midY + 12, 34, lbl, 1);
    drawDieBox(sw / 2 + 12, midY, 54, g_die, true);
  }

  // Player 3x3 board (bottom)
  int32_t pTop = midY + 64;
  for (int c = 0; c < 3; ++c) {
    char cs[8];
    x_append_int(cs, 0, sizeof(cs), colScore(g_player[c]), 1);
    int32_t cw = gfx_text_w(XSLATE_FONT_TILE, cs);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, gx + c * colStep + (cell - cw) / 2, pTop - 22, 20, cs, 1);
    for (int s = 0; s < 3; ++s) {
      drawDieBox(gx + c * colStep, pTop + s * (cell + 4), cell, g_player[c][s], g_player[c][s] != 0);
    }
  }

  // Bottom New Game bar
  gfx_fill_rect(margin, btnY, full, btnH, 1);
  const char* bl = "NEW GAME";
  int32_t bw = gfx_text_w(XSLATE_FONT_UI, bl);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - bw) / 2, btnY, btnH, bl, 0);

  gfx_commit(g_deep ? XSLATE_REFRESH_HALF : XSLATE_REFRESH_FAST);
  g_deep = false;
}

XSLATE_EXPORT(app_on_exit)
void app_on_exit(void) { saveStats(); }
