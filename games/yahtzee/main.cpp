// Yahtzee — standalone WASM (.xapp) for XSlate.
#include "xslate_api.h"
#include "xslate_fmt.h"

namespace {
constexpr int kCats = 13;
static const char* const kCatNames[kCats] = {
    "ONES", "TWOS", "THREES", "FOURS", "FIVES", "SIXES",
    "3 KIND", "4 KIND", "FULL HS", "SM STR", "LG STR", "YAHTZEE", "CHANCE",
};

static uint8_t g_dice[5];
static bool g_hold[5];
static int g_rollsLeft = 3;
static int16_t g_scores[kCats];  // -1 = unscored
static int32_t g_best = 0;
static bool g_deep = true;
static uint32_t g_rng = 0x7A472EEu;

static uint32_t nextRand() {
  uint32_t x = g_rng ? g_rng : 0x7A472EEu;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static void saveBest() { fs_write("best.bin", &g_best, (int32_t)sizeof(g_best)); }
static void loadBest() {
  int32_t b = 0;
  if (fs_read("best.bin", &b, (int32_t)sizeof(b)) == (int32_t)sizeof(b) && b > 0) g_best = b;
}

static void rollDice() {
  if (g_rollsLeft <= 0) return;
  for (int i = 0; i < 5; ++i) {
    if (!g_hold[i]) g_dice[i] = (uint8_t)(1 + (nextRand() % 6u));
  }
  --g_rollsLeft;
}

static int scoreCategory(int cat) {
  int cnt[7] = {};
  int sum = 0;
  for (int i = 0; i < 5; ++i) {
    cnt[g_dice[i]]++;
    sum += g_dice[i];
  }
  if (cat < 6) return cnt[cat + 1] * (cat + 1);
  if (cat == 6) {
    for (int v = 1; v <= 6; ++v)
      if (cnt[v] >= 3) return sum;
    return 0;
  }
  if (cat == 7) {
    for (int v = 1; v <= 6; ++v)
      if (cnt[v] >= 4) return sum;
    return 0;
  }
  if (cat == 8) {
    bool has3 = false, has2 = false;
    for (int v = 1; v <= 6; ++v) {
      if (cnt[v] == 3) has3 = true;
      if (cnt[v] == 2) has2 = true;
    }
    return (has3 && has2) ? 25 : 0;
  }
  if (cat == 9) {
    int mask = 0;
    for (int v = 1; v <= 6; ++v)
      if (cnt[v]) mask |= (1 << v);
    if ((mask & 0b0011110) == 0b0011110 || (mask & 0b0111100) == 0b0111100 || (mask & 0b1111000) == 0b1111000)
      return 30;
    return 0;
  }
  if (cat == 10) {
    int mask = 0;
    for (int v = 1; v <= 6; ++v)
      if (cnt[v]) mask |= (1 << v);
    return (mask == 0b0111110 || mask == 0b1111100) ? 40 : 0;
  }
  if (cat == 11) {
    for (int v = 1; v <= 6; ++v)
      if (cnt[v] == 5) return 50;
    return 0;
  }
  return sum;
}

static int upperSum() {
  int s = 0;
  for (int i = 0; i < 6; ++i)
    if (g_scores[i] > 0) s += g_scores[i];
  return s;
}

static int totalScore() {
  int s = 0;
  for (int i = 0; i < kCats; ++i)
    if (g_scores[i] > 0) s += g_scores[i];
  if (upperSum() >= 63) s += 35;
  return s;
}

static bool allScored() {
  for (int i = 0; i < kCats; ++i)
    if (g_scores[i] < 0) return false;
  return true;
}

static void resetGame() {
  for (int i = 0; i < kCats; ++i) g_scores[i] = -1;
  for (int i = 0; i < 5; ++i) g_hold[i] = false;
  g_rollsLeft = 3;
  rollDice();
  g_deep = true;
}

static void pickCategory(int cat) {
  if (cat < 0 || cat >= kCats || g_scores[cat] >= 0) return;
  g_scores[cat] = (int16_t)scoreCategory(cat);
  if (allScored()) {
    int tot = totalScore();
    if (tot > g_best) {
      g_best = tot;
      saveBest();
    }
  } else {
    for (int i = 0; i < 5; ++i) g_hold[i] = false;
    g_rollsLeft = 3;
    rollDice();
  }
  sys_request_update();
}

static void drawDie(int32_t x, int32_t y, int32_t s, uint8_t val, bool held) {
  if (held) gfx_fill_rect(x, y, s, s, 1);
  else {
    gfx_fill_rect(x, y, s, s, 0);
    gfx_rect(x, y, s, s, 3, 1);
  }
  int32_t pip = x_max(6, s / 7);
  int32_t q1 = x + s / 4 - pip / 2, q2 = x + s / 2 - pip / 2, q3 = x + (3 * s) / 4 - pip / 2;
  int32_t r1 = y + s / 4 - pip / 2, r2 = y + s / 2 - pip / 2, r3 = y + (3 * s) / 4 - pip / 2;
  int32_t col = held ? 0 : 1;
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
  loadBest();
  resetGame();
}

XSLATE_EXPORT(app_loop)
void app_loop(uint32_t now_ms) {
  (void)now_ms;
  if (input_was_released(XSLATE_BTN_BACK)) {
    saveBest();
    sys_leave();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (allScored()) {
      resetGame();
      sys_request_update();
    } else if (g_rollsLeft > 0) {
      rollDice();
      sys_request_update();
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty) && ty >= gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT)) {
    int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
    int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
    int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * margin;
    int32_t btnH = 70, btnY = sh - margin - btnH;

    // Bottom bar: ROLL | NEW
    if (ty >= btnY) {
      int32_t rollW = (full * 2) / 3;
      if (tx < margin + rollW && !allScored() && g_rollsLeft > 0) {
        rollDice();
        sys_request_update();
      } else {
        resetGame();
        sys_request_update();
      }
      input_swallow_touch();
      return;
    }

    // Dice row
    int32_t dieSize = x_min(78, (full - 4 * 8) / 5);
    int32_t diceY = bodyTop + 34;
    int32_t diceX = (sw - (dieSize * 5 + 4 * 8)) / 2;
    if (ty >= diceY && ty < diceY + dieSize) {
      for (int i = 0; i < 5; ++i) {
        int32_t dx = diceX + i * (dieSize + 8);
        if (tx >= dx && tx < dx + dieSize && !allScored()) {
          g_hold[i] = !g_hold[i];
          sys_request_update();
          input_swallow_touch();
          return;
        }
      }
    }

    // 2-column scorecard (left 0..5 + bonus, right 6..12)
    int32_t cardTop = diceY + dieSize + 14;
    int32_t rowH = (btnY - gap - cardTop) / 7;
    int32_t colW = (full - gap) / 2;
    if (ty >= cardTop && ty < btnY - gap && tx >= margin && tx < sw - margin) {
      int row = (ty - cardTop) / rowH;
      bool rightCol = tx >= margin + colW + gap;
      int cat = rightCol ? (6 + row) : (row < 6 ? row : -1);
      if (cat >= 0 && cat < kCats) {
        pickCategory(cat);
        input_swallow_touch();
      }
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
  int32_t btnH = 70, btnY = sh - margin - btnH;

  gfx_clear(0);
  gfx_header_band("YAHTZEE");

  char hdr[48];
  size_t p = x_append_str(hdr, 0, sizeof(hdr), "SCORE: ");
  p = x_append_int(hdr, p, sizeof(hdr), totalScore(), 1);
  p = x_append_str(hdr, p, sizeof(hdr), "   BEST: ");
  x_append_int(hdr, p, sizeof(hdr), g_best, 1);
  int32_t hw = gfx_text_w(XSLATE_FONT_TILE, hdr);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - hw) / 2, bodyTop, 28, hdr, 1);

  int32_t dieSize = x_min(78, (full - 4 * 8) / 5);
  int32_t diceY = bodyTop + 34;
  int32_t diceX = (sw - (dieSize * 5 + 4 * 8)) / 2;
  for (int i = 0; i < 5; ++i) {
    drawDie(diceX + i * (dieSize + 8), diceY, dieSize, g_dice[i], g_hold[i]);
  }

  // Scorecard
  int32_t cardTop = diceY + dieSize + 14;
  int32_t rowH = (btnY - gap - cardTop) / 7;
  int32_t colW = (full - gap) / 2;
  for (int i = 0; i < kCats; ++i) {
    bool rightCol = i >= 6;
    int row = rightCol ? (i - 6) : i;
    int32_t rx = rightCol ? (margin + colW + gap) : margin;
    int32_t ry = cardTop + row * rowH;
    bool scored = g_scores[i] >= 0;
    if (scored) gfx_fill_rect(rx, ry, colW, rowH - 4, 1);
    else gfx_rect(rx, ry, colW, rowH - 4, 2, 1);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, rx + 8, ry, rowH - 4, kCatNames[i], scored ? 0 : 1);
    char val[12];
    int v = scored ? g_scores[i] : scoreCategory(i);
    if (!scored) {
      size_t vp = x_append_str(val, 0, sizeof(val), "+");
      x_append_int(val, vp, sizeof(val), v, 1);
    } else {
      x_append_int(val, 0, sizeof(val), v, 1);
    }
    int32_t vw = gfx_text_w(XSLATE_FONT_TILE, val);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, rx + colW - vw - 8, ry, rowH - 4, val, scored ? 0 : 1);
  }

  // Upper bonus box in bottom-left slot (row 6)
  int32_t by = cardTop + 6 * rowH;
  gfx_rect(margin, by, colW, rowH - 4, 1, 1);
  char bon[24];
  size_t bp = x_append_str(bon, 0, sizeof(bon), "BONUS ");
  bp = x_append_int(bon, bp, sizeof(bon), upperSum(), 1);
  x_append_str(bon, bp, sizeof(bon), "/63");
  int32_t bw = gfx_text_w(XSLATE_FONT_TILE, bon);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, margin + (colW - bw) / 2, by, rowH - 4, bon, 1);

  // Bottom bar
  int32_t rollW = (full * 2) / 3 - gap;
  int32_t newW = full - rollW - gap;
  char rollLbl[24];
  if (allScored()) {
    x_append_str(rollLbl, 0, sizeof(rollLbl), "GAME OVER!");
  } else {
    size_t rp = x_append_str(rollLbl, 0, sizeof(rollLbl), "ROLL (");
    rp = x_append_int(rollLbl, rp, sizeof(rollLbl), g_rollsLeft, 1);
    x_append_str(rollLbl, rp, sizeof(rollLbl), ")");
  }
  bool canRoll = !allScored() && g_rollsLeft > 0;
  if (canRoll) gfx_fill_rect(margin, btnY, rollW, btnH, 1);
  else gfx_rect(margin, btnY, rollW, btnH, 2, 1);
  int32_t rw = gfx_text_w(XSLATE_FONT_UI, rollLbl);
  gfx_draw_caps_centered(XSLATE_FONT_UI, margin + (rollW - rw) / 2, btnY, btnH, rollLbl, canRoll ? 0 : 1);

  gfx_rect(margin + rollW + gap, btnY, newW, btnH, 2, 1);
  int32_t nw = gfx_text_w(XSLATE_FONT_UI, "NEW");
  gfx_draw_caps_centered(XSLATE_FONT_UI, margin + rollW + gap + (newW - nw) / 2, btnY, btnH, "NEW", 1);

  gfx_commit(g_deep ? XSLATE_REFRESH_HALF : XSLATE_REFRESH_FAST);
  g_deep = false;
}

XSLATE_EXPORT(app_on_exit)
void app_on_exit(void) { saveBest(); }
