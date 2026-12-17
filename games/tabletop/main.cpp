#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

enum {
  TAB_DICE = 0,
  TAB_COIN = 1,
  TAB_LIFE = 2,
};

static constexpr int kNumDiceTypes = 7;
static constexpr int kDiceSides[kNumDiceTypes] = {4, 6, 8, 10, 12, 20, 100};
static constexpr const char* kDiceLabel[kNumDiceTypes] = {"D4", "D6", "D8", "D10", "D12", "D20", "D100"};

static uint32_t gRng = 0xD1CE0020u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x51525354u;
  return gRng;
}

static int gTab = TAB_DICE;

// Dice state
static int gDieIdx = 5;  // D20 default
static int gDiceCount = 1;
static int gLastTotal = 20;
static int gLastRolls[6] = {20, 0, 0, 0, 0, 0};
static int gLastCount = 1;
static int gLastSides = 20;
static int gHistTotal[4] = {0, 0, 0, 0};
static int gHistSides[4] = {0, 0, 0, 0};
static int gHistCount[4] = {0, 0, 0, 0};
static int gHistLen = 0;

// Coin state
static int gCoinFace = 0;  // 0 heads, 1 tails
static int gHeadsCount = 0;
static int gTailsCount = 0;

// Life counter state
static int gPlayers = 2;
static int gLife[4] = {20, 20, 20, 20};
static int gStartLife = 20;

static void rollDice() {
  int sides = kDiceSides[gDieIdx];
  int total = 0;
  for (int i = 0; i < gDiceCount; ++i) {
    int r = (int)(rngNext() % (uint32_t)sides) + 1;
    gLastRolls[i] = r;
    total += r;
  }
  gLastTotal = total;
  gLastCount = gDiceCount;
  gLastSides = sides;
  for (int i = 3; i > 0; --i) {
    gHistTotal[i] = gHistTotal[i - 1];
    gHistSides[i] = gHistSides[i - 1];
    gHistCount[i] = gHistCount[i - 1];
  }
  gHistTotal[0] = total;
  gHistSides[0] = sides;
  gHistCount[0] = gDiceCount;
  if (gHistLen < 4) gHistLen++;
}

static void flipCoin() {
  gCoinFace = (int)(rngNext() & 1u);
  if (gCoinFace == 0)
    gHeadsCount++;
  else
    gTailsCount++;
}

static void resetLife(int startVal) {
  gStartLife = startVal;
  for (int i = 0; i < 4; ++i) gLife[i] = startVal;
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv, int32_t font = XSLATE_FONT_TILE) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(font, label);
  gfx_draw_caps_centered(font, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

static bool hit(int32_t tx, int32_t ty, int32_t x, int32_t y, int32_t w, int32_t h) {
  return tx >= x && tx < x + w && ty >= y && ty < y + h;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0xF00DCAFEu;
  if (gRng == 0) gRng = 0x20202020u;
  rollDice();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_LEFT)) {
    gTab = (gTab + 2) % 3;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    gTab = (gTab + 1) % 3;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gTab == TAB_DICE) rollDice();
    else if (gTab == TAB_COIN) flipCoin();
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t fullW = sw - 2 * margin;
    int32_t btnH = 52;
    int32_t btnY = sh - margin - btnH;

    // Bottom navigation tabs: [DICE] [COIN] [LIFE] [EXIT]
    int32_t tabW = (fullW - 24) / 4;
    if (ty >= btnY && ty <= btnY + btnH) {
      for (int i = 0; i < 4; ++i) {
        if (hit(tx, ty, margin + i * (tabW + 8), btnY, tabW, btnH)) {
          if (i < 3) {
            gTab = i;
            dirty = true;
          } else {
            sys_leave();
            return;
          }
          break;
        }
      }
    } else if (gTab == TAB_DICE) {
      // Die type selector row (7 buttons across 2 rows: 4 + 3)
      int32_t dy0 = bodyTop + 260;
      int32_t dw = (fullW - 24) / 4;
      for (int i = 0; i < kNumDiceTypes; ++i) {
        int row = i / 4;
        int col = i % 4;
        int32_t bx = margin + col * (dw + 8);
        int32_t by = dy0 + row * 58;
        if (hit(tx, ty, bx, by, dw, 50)) {
          gDieIdx = i;
          rollDice();
          dirty = true;
        }
      }
      // Count row: [-1] [COUNT] [+1] [ROLL]
      int32_t cy = dy0 + 128;
      int32_t cw = (fullW - 24) / 4;
      if (hit(tx, ty, margin, cy, cw, 54)) {
        if (gDiceCount > 1) gDiceCount--;
        rollDice();
        dirty = true;
      } else if (hit(tx, ty, margin + 2 * (cw + 8), cy, cw, 54)) {
        if (gDiceCount < 6) gDiceCount++;
        rollDice();
        dirty = true;
      } else if (hit(tx, ty, margin + 3 * (cw + 8), cy, cw, 54) ||
                 hit(tx, ty, margin, bodyTop + 12, fullW, 230)) {
        rollDice();
        dirty = true;
      }
    } else if (gTab == TAB_COIN) {
      int32_t flipY = bodyTop + 330;
      if (hit(tx, ty, margin, flipY, fullW, 68) || hit(tx, ty, margin, bodyTop + 20, fullW, 290)) {
        flipCoin();
        dirty = true;
      } else if (hit(tx, ty, margin, flipY + 84, fullW, 50)) {
        gHeadsCount = gTailsCount = 0;
        dirty = true;
      }
    } else if (gTab == TAB_LIFE) {
      // Top preset row: [2P/4P] [20] [40] [RESET]
      int32_t py = bodyTop + 12;
      int32_t pw = (fullW - 24) / 4;
      if (hit(tx, ty, margin, py, pw, 48)) {
        gPlayers = (gPlayers == 2) ? 4 : 2;
        dirty = true;
      } else if (hit(tx, ty, margin + (pw + 8), py, pw, 48)) {
        resetLife(20);
        dirty = true;
      } else if (hit(tx, ty, margin + 2 * (pw + 8), py, pw, 48)) {
        resetLife(40);
        dirty = true;
      } else if (hit(tx, ty, margin + 3 * (pw + 8), py, pw, 48)) {
        resetLife(gStartLife);
        dirty = true;
      }

      // Player cards
      int32_t listTop = py + 64;
      int32_t availH = btnY - listTop - 16;
      int32_t cardH = (availH - (gPlayers - 1) * 12) / gPlayers;
      int32_t bW = 64;
      for (int i = 0; i < gPlayers; ++i) {
        int32_t cy = listTop + i * (cardH + 12);
        if (hit(tx, ty, margin + 8, cy + 8, bW, cardH - 16)) {
          gLife[i] -= 5;
          dirty = true;
        } else if (hit(tx, ty, margin + 16 + bW, cy + 8, bW, cardH - 16)) {
          gLife[i] -= 1;
          dirty = true;
        } else if (hit(tx, ty, margin + fullW - 16 - 2 * bW, cy + 8, bW, cardH - 16)) {
          gLife[i] += 1;
          dirty = true;
        } else if (hit(tx, ty, margin + fullW - 8 - bW, cy + 8, bW, cardH - 16)) {
          gLife[i] += 5;
          dirty = true;
        }
      }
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
  int32_t btnH = 52;
  int32_t btnY = sh - margin - btnH;

  gfx_clear(0);
  gfx_header_band(gTab == TAB_DICE ? "TABLETOP - DICE" : (gTab == TAB_COIN ? "TABLETOP - COIN" : "TABLETOP - LIFE"));

  if (gTab == TAB_DICE) {
    // Big result card
    gfx_rect(margin, bodyTop + 14, fullW, 224, 3, 1);

    char formula[32];
    size_t fp = 0;
    fp = x_append_int(formula, fp, sizeof(formula), gLastCount, 0);
    fp = x_append_str(formula, fp, sizeof(formula), "D");
    fp = x_append_int(formula, fp, sizeof(formula), gLastSides, 0);
    int32_t fw = gfx_text_w(XSLATE_FONT_UI, formula);
    gfx_draw_caps_centered(XSLATE_FONT_UI, margin + (fullW - fw) / 2, bodyTop + 26, 28, formula, 1);

    char big[16];
    x_append_int(big, 0, sizeof(big), gLastTotal, 0);
    int32_t bw = gfx_text_w(XSLATE_FONT_HUGE, big);
    gfx_draw_caps_centered(XSLATE_FONT_HUGE, margin + (fullW - bw) / 2, bodyTop + 68, 96, big, 1);

    // Individual dice breakdown
    char rolls[64];
    size_t rp = 0;
    for (int i = 0; i < gLastCount; ++i) {
      if (i > 0) rp = x_append_str(rolls, rp, sizeof(rolls), " + ");
      rp = x_append_int(rolls, rp, sizeof(rolls), gLastRolls[i], 0);
    }
    int32_t rw = gfx_text_w(XSLATE_FONT_TILE, rolls);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, margin + (fullW - rw) / 2, bodyTop + 186, 28, rolls, 1);

    // Die type buttons
    int32_t dy0 = bodyTop + 260;
    int32_t dw = (fullW - 24) / 4;
    for (int i = 0; i < kNumDiceTypes; ++i) {
      int row = i / 4;
      int col = i % 4;
      drawButton(margin + col * (dw + 8), dy0 + row * 58, dw, 50, kDiceLabel[i], i == gDieIdx, XSLATE_FONT_UI);
    }

    // Count & Roll row
    int32_t cy = dy0 + 128;
    int32_t cw = (fullW - 24) / 4;
    drawButton(margin, cy, cw, 54, "-1", false, XSLATE_FONT_UI);
    char cnt[16];
    size_t cp = x_append_int(cnt, 0, sizeof(cnt), gDiceCount, 0);
    x_append_str(cnt, cp, sizeof(cnt), "X");
    drawButton(margin + cw + 8, cy, cw, 54, cnt, false, XSLATE_FONT_UI);
    drawButton(margin + 2 * (cw + 8), cy, cw, 54, "+1", false, XSLATE_FONT_UI);
    drawButton(margin + 3 * (cw + 8), cy, cw, 54, "ROLL", true, XSLATE_FONT_UI);

    // History strip
    if (gHistLen > 0) {
      char hist[96];
      size_t hp = x_append_str(hist, 0, sizeof(hist), "LAST: ");
      for (int i = 0; i < gHistLen; ++i) {
        if (i > 0) hp = x_append_str(hist, hp, sizeof(hist), "  |  ");
        hp = x_append_int(hist, hp, sizeof(hist), gHistCount[i], 0);
        hp = x_append_str(hist, hp, sizeof(hist), "D");
        hp = x_append_int(hist, hp, sizeof(hist), gHistSides[i], 0);
        hp = x_append_str(hist, hp, sizeof(hist), "=");
        hp = x_append_int(hist, hp, sizeof(hist), gHistTotal[i], 0);
      }
      int32_t hw = gfx_text_w(XSLATE_FONT_TILE, hist);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - hw) / 2, cy + 72, 28, hist, 1);
    }
  } else if (gTab == TAB_COIN) {
    gfx_rect(margin, bodyTop + 24, fullW, 280, 3, 1);
    const char* face = gCoinFace == 0 ? "HEADS" : "TAILS";
    int32_t fw = gfx_text_w(XSLATE_FONT_HUGE, face);
    gfx_draw_caps_centered(XSLATE_FONT_HUGE, margin + (fullW - fw) / 2, bodyTop + 96, 96, face, 1);

    char tally[64];
    size_t tp = 0;
    tp = x_append_str(tally, tp, sizeof(tally), "HEADS: ");
    tp = x_append_int(tally, tp, sizeof(tally), gHeadsCount, 0);
    tp = x_append_str(tally, tp, sizeof(tally), "     TAILS: ");
    tp = x_append_int(tally, tp, sizeof(tally), gTailsCount, 0);
    int32_t tw = gfx_text_w(XSLATE_FONT_UI, tally);
    gfx_draw_caps_centered(XSLATE_FONT_UI, margin + (fullW - tw) / 2, bodyTop + 236, 32, tally, 1);

    drawButton(margin, bodyTop + 330, fullW, 68, "FLIP COIN", true, XSLATE_FONT_LARGE);
    drawButton(margin, bodyTop + 414, fullW, 50, "RESET TALLY", false, XSLATE_FONT_UI);
  } else {
    int32_t py = bodyTop + 12;
    int32_t pw = (fullW - 24) / 4;
    drawButton(margin, py, pw, 48, gPlayers == 2 ? "2P" : "4P", true);
    drawButton(margin + (pw + 8), py, pw, 48, "SET 20", gStartLife == 20);
    drawButton(margin + 2 * (pw + 8), py, pw, 48, "SET 40", gStartLife == 40);
    drawButton(margin + 3 * (pw + 8), py, pw, 48, "RESET", false);

    int32_t listTop = py + 64;
    int32_t availH = btnY - listTop - 16;
    int32_t cardH = (availH - (gPlayers - 1) * 12) / gPlayers;
    int32_t bW = 64;
    for (int i = 0; i < gPlayers; ++i) {
      int32_t cy = listTop + i * (cardH + 12);
      gfx_rect(margin, cy, fullW, cardH, 2, 1);
      drawButton(margin + 8, cy + 8, bW, cardH - 16, "-5", false, XSLATE_FONT_UI);
      drawButton(margin + 16 + bW, cy + 8, bW, cardH - 16, "-1", false, XSLATE_FONT_UI);
      drawButton(margin + fullW - 16 - 2 * bW, cy + 8, bW, cardH - 16, "+1", false, XSLATE_FONT_UI);
      drawButton(margin + fullW - 8 - bW, cy + 8, bW, cardH - 16, "+5", false, XSLATE_FONT_UI);

      char pLbl[16];
      size_t lp = x_append_str(pLbl, 0, sizeof(pLbl), "P");
      x_append_int(pLbl, lp, sizeof(pLbl), i + 1, 0);
      int32_t lw = gfx_text_w(XSLATE_FONT_TILE, pLbl);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, margin + (fullW - lw) / 2, cy + 6, 22, pLbl, 1);

      char num[16];
      x_append_int(num, 0, sizeof(num), gLife[i], 0);
      int32_t nw = gfx_text_w(XSLATE_FONT_LARGE, num);
      gfx_draw_caps_centered(XSLATE_FONT_LARGE, margin + (fullW - nw) / 2, cy + 24, cardH - 28, num, 1);
    }
  }

  // Bottom bar: [DICE] [COIN] [LIFE] [EXIT]
  int32_t tabW = (fullW - 24) / 4;
  drawButton(margin, btnY, tabW, btnH, "DICE", gTab == TAB_DICE);
  drawButton(margin + tabW + 8, btnY, tabW, btnH, "COIN", gTab == TAB_COIN);
  drawButton(margin + 2 * (tabW + 8), btnY, tabW, btnH, "LIFE", gTab == TAB_LIFE);
  drawButton(margin + 3 * (tabW + 8), btnY, tabW, btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {}

}  // extern "C"
