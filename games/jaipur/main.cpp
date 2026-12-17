#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

// Goods: 0=DIA, 1=GLD, 2=SLV, 3=CLT, 4=SPC, 5=LTH, 6=CML (camel)
static constexpr int kNumGoods = 6;
static constexpr int CARD_CAMEL = 6;
static constexpr const char* kGoodShort[7] = {"DIA", "GLD", "SLV", "CLT", "SPC", "LTH", "CML"};
static constexpr int kDeckCounts[7] = {6, 6, 6, 8, 8, 10, 11};

static constexpr int kTokenVals[6][9] = {
    {7, 7, 5, 5, 5, 0, 0, 0, 0},  // DIA (5)
    {6, 6, 5, 5, 5, 0, 0, 0, 0},  // GLD (5)
    {5, 5, 5, 5, 5, 0, 0, 0, 0},  // SLV (5)
    {5, 3, 3, 2, 2, 1, 1, 0, 0},  // CLT (7)
    {5, 3, 3, 2, 2, 1, 1, 0, 0},  // SPC (7)
    {4, 3, 2, 1, 1, 1, 1, 1, 1},  // LTH (9)
};
static constexpr int kTokenCount[6] = {5, 5, 5, 7, 7, 9};

struct SaveData {
  uint32_t magic;
  uint32_t wins;
  uint32_t losses;
};

static uint32_t gRng = 0x4A414950u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0xCAFE1234u;
  return gRng;
}

static uint8_t gDeck[55];
static int gDeckTop = 0;
static int gDeckLen = 0;
static int8_t gMarket[5];
static int gTokLeft[6];

static int gHandCnt[2][6];  // player 0=you, 1=AI -> count of each good
static int gCamels[2];
static int gPts[2];
static int gSeals[2];
static bool gRoundOver = false;
static bool gMatchOver = false;
static char gBanner[64] = "TAP MARKET TO TAKE OR GOOD TO SELL";
static SaveData gSave = {0x4A414950u, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x4A414950u) {
    gSave = tmp;
  }
}

static void setBanner(const char* s) {
  size_t i = 0;
  while (s[i] && i + 1 < sizeof(gBanner)) {
    gBanner[i] = s[i];
    ++i;
  }
  gBanner[i] = '\0';
}

static int handSize(int p) {
  int n = 0;
  for (int g = 0; g < kNumGoods; ++g) n += gHandCnt[p][g];
  return n;
}

static void refillMarket() {
  for (int i = 0; i < 5; ++i) {
    if (gMarket[i] < 0 && gDeckTop < gDeckLen) {
      gMarket[i] = (int8_t)gDeck[gDeckTop++];
    }
  }
}

static bool checkRoundEnd() {
  int emptyStacks = 0;
  for (int g = 0; g < kNumGoods; ++g)
    if (gTokLeft[g] <= 0) emptyStacks++;
  if (emptyStacks >= 3 || gDeckTop >= gDeckLen) {
    if (gCamels[0] > gCamels[1]) gPts[0] += 5;
    else if (gCamels[1] > gCamels[0]) gPts[1] += 5;
    gRoundOver = true;
    if (gPts[0] >= gPts[1])
      gSeals[0]++;
    else
      gSeals[1]++;
    if (gSeals[0] >= 2 || gSeals[1] >= 2) {
      gMatchOver = true;
      if (gSeals[0] >= 2) gSave.wins++;
      else gSave.losses++;
      saveStats();
      setBanner(gSeals[0] >= 2 ? "YOU WIN JAIPUR! TAP NEW" : "AI WINS JAIPUR! TAP NEW");
    } else {
      setBanner(gPts[0] >= gPts[1] ? "YOU WON ROUND! TAP NEXT" : "AI WON ROUND! TAP NEXT");
    }
    return true;
  }
  return false;
}

static int sellGood(int p, int g) {
  int cnt = gHandCnt[p][g];
  if (cnt <= 0) return 0;
  if (g < 3 && cnt < 2) return 0;  // DIA/GLD/SLV require >= 2
  int earned = 0;
  for (int i = 0; i < cnt; ++i) {
    if (gTokLeft[g] > 0) {
      int idx = kTokenCount[g] - gTokLeft[g];
      earned += kTokenVals[g][idx];
      gTokLeft[g]--;
    }
  }
  if (cnt >= 5) earned += 9;
  else if (cnt == 4) earned += 5;
  else if (cnt == 3) earned += 2;
  gHandCnt[p][g] = 0;
  gPts[p] += earned;
  return earned;
}

static void aiTurn() {
  if (checkRoundEnd()) return;

  // 1. Sell any good with >= 3 cards, or >= 2 precious goods
  int bestSellG = -1, bestSellVal = 0;
  for (int g = 0; g < kNumGoods; ++g) {
    int c = gHandCnt[1][g];
    if ((g < 3 && c >= 2) || c >= 3 || (handSize(1) == 7 && c >= 1 && g >= 3)) {
      int v = c * (6 - g) + (c >= 3 ? 6 : 0);
      if (v > bestSellVal) {
        bestSellVal = v;
        bestSellG = g;
      }
    }
  }
  if (bestSellG >= 0) {
    int pts = sellGood(1, bestSellG);
    char msg[64];
    size_t pos = x_append_str(msg, 0, sizeof(msg), "AI SOLD ");
    pos = x_append_str(msg, pos, sizeof(msg), kGoodShort[bestSellG]);
    pos = x_append_str(msg, pos, sizeof(msg), " (+");
    pos = x_append_int(msg, pos, sizeof(msg), pts, 0);
    x_append_str(msg, pos, sizeof(msg), ")");
    setBanner(msg);
    checkRoundEnd();
    return;
  }

  // 2. Take highest-value good from market if hand < 7
  if (handSize(1) < 7) {
    int bestSlot = -1, bestScore = -1;
    for (int i = 0; i < 5; ++i) {
      int c = gMarket[i];
      if (c >= 0 && c < kNumGoods) {
        int s = (6 - c) * 3 + gHandCnt[1][c] * 5;
        if (s > bestScore) {
          bestScore = s;
          bestSlot = i;
        }
      }
    }
    if (bestSlot >= 0) {
      int g = gMarket[bestSlot];
      gHandCnt[1][g]++;
      gMarket[bestSlot] = -1;
      refillMarket();
      char msg[64];
      size_t pos = x_append_str(msg, 0, sizeof(msg), "AI TOOK ");
      x_append_str(msg, pos, sizeof(msg), kGoodShort[g]);
      setBanner(msg);
      checkRoundEnd();
      return;
    }
  }

  // 3. Take all camels if any in market
  int tookC = 0;
  for (int i = 0; i < 5; ++i) {
    if (gMarket[i] == CARD_CAMEL) {
      gCamels[1]++;
      gMarket[i] = -1;
      tookC++;
    }
  }
  if (tookC > 0) {
    refillMarket();
    setBanner("AI TOOK CAMELS");
    checkRoundEnd();
    return;
  }

  // Fallback: sell any single non-precious good
  for (int g = 3; g < kNumGoods; ++g) {
    if (gHandCnt[1][g] > 0) {
      sellGood(1, g);
      setBanner("AI SOLD GOODS");
      checkRoundEnd();
      return;
    }
  }
}

static void startRound() {
  // Build deck: 3 camels start in market, rest shuffled
  gDeckLen = 0;
  for (int c = 0; c < 7; ++c) {
    int cnt = kDeckCounts[c] - (c == CARD_CAMEL ? 3 : 0);
    for (int i = 0; i < cnt; ++i) gDeck[gDeckLen++] = (uint8_t)c;
  }
  for (int i = gDeckLen - 1; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    uint8_t t = gDeck[i];
    gDeck[i] = gDeck[j];
    gDeck[j] = t;
  }
  gDeckTop = 0;
  for (int g = 0; g < kNumGoods; ++g) {
    gTokLeft[g] = kTokenCount[g];
    gHandCnt[0][g] = gHandCnt[1][g] = 0;
  }
  gCamels[0] = gCamels[1] = 0;
  gPts[0] = gPts[1] = 0;
  gRoundOver = false;

  // Market: 3 camels + 2 drawn
  gMarket[0] = gMarket[1] = gMarket[2] = CARD_CAMEL;
  gMarket[3] = gMarket[4] = -1;
  refillMarket();

  // Deal 5 cards each
  for (int p = 0; p < 2; ++p) {
    for (int i = 0; i < 5; ++i) {
      uint8_t c = gDeck[gDeckTop++];
      if (c == CARD_CAMEL) gCamels[p]++;
      else gHandCnt[p][c]++;
    }
  }
  setBanner("TAP MARKET TO TAKE OR GOOD TO SELL");
}

static void startNewMatch() {
  gSeals[0] = gSeals[1] = 0;
  gMatchOver = false;
  startRound();
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(XSLATE_FONT_TILE, label);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

struct Geom {
  int32_t sw, sh, margin, bodyTop, fullW;
  int32_t mktY, mktW, mktH;
  int32_t handY, handW, handH;
  int32_t btnY, btnH, btnW;
};

static Geom computeGeom() {
  Geom g;
  g.sw = gfx_screen_w();
  g.sh = gfx_screen_h();
  g.margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  g.bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  g.fullW = g.sw - 2 * g.margin;
  g.btnH = 52;
  g.btnY = g.sh - g.margin - g.btnH;
  g.btnW = (g.fullW - 16) / 3;
  g.mktY = g.bodyTop + 148;
  g.mktW = (g.fullW - 32) / 5;
  g.mktH = 110;
  g.handY = g.mktY + g.mktH + 54;
  g.handW = (g.fullW - 16) / 3;
  g.handH = 88;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x4A414950u;
  if (gRng == 0) gRng = 0x55667788u;
  loadStats();
  startNewMatch();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Geom gm = computeGeom();
    if (ty >= gm.btnY && ty <= gm.btnY + gm.btnH) {
      int32_t b0 = gm.margin;
      int32_t b1 = b0 + gm.btnW + 8;
      int32_t b2 = b1 + gm.btnW + 8;
      if (tx >= b0 && tx < b0 + gm.btnW) {
        if (gMatchOver) startNewMatch();
        else if (gRoundOver) startRound();
        else {
          // Take all camels
          int took = 0;
          for (int i = 0; i < 5; ++i) {
            if (gMarket[i] == CARD_CAMEL) {
              gCamels[0]++;
              gMarket[i] = -1;
              took++;
            }
          }
          if (took > 0) {
            refillMarket();
            aiTurn();
          } else {
            setBanner("NO CAMELS IN MARKET");
          }
        }
        dirty = true;
      } else if (tx >= b1 && tx < b1 + gm.btnW) {
        startNewMatch();
        dirty = true;
      } else if (tx >= b2 && tx < b2 + gm.btnW) {
        sys_leave();
        return;
      }
    } else if (gMatchOver) {
      startNewMatch();
      dirty = true;
    } else if (gRoundOver) {
      startRound();
      dirty = true;
    } else if (ty >= gm.mktY && ty < gm.mktY + gm.mktH) {
      // Tap market card
      int slot = (tx - gm.margin) / (gm.mktW + 8);
      if (slot >= 0 && slot < 5 && gMarket[slot] >= 0) {
        int c = gMarket[slot];
        if (c == CARD_CAMEL) {
          for (int i = 0; i < 5; ++i) {
            if (gMarket[i] == CARD_CAMEL) {
              gCamels[0]++;
              gMarket[i] = -1;
            }
          }
          refillMarket();
          aiTurn();
        } else if (handSize(0) < 7) {
          gHandCnt[0][c]++;
          gMarket[slot] = -1;
          refillMarket();
          aiTurn();
        } else {
          setBanner("HAND FULL (7) - SELL A GOOD");
        }
        dirty = true;
      }
    } else if (ty >= gm.handY && ty < gm.handY + 2 * gm.handH + 8) {
      // Tap good in your hand to sell all of that good
      int row = (ty - gm.handY) / (gm.handH + 8);
      int col = (tx - gm.margin) / (gm.handW + 8);
      int g = row * 3 + col;
      if (row >= 0 && row < 2 && col >= 0 && col < 3 && g < kNumGoods) {
        if (gHandCnt[0][g] <= 0) {
          setBanner("NONE IN HAND TO SELL");
        } else if (g < 3 && gHandCnt[0][g] < 2) {
          setBanner("NEED 2+ FOR DIA / GLD / SLV");
        } else {
          sellGood(0, g);
          aiTurn();
        }
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  gfx_clear(0);
  gfx_header_band("JAIPUR");

  // Score & Seals bar
  char sc[96];
  size_t p = 0;
  p = x_append_str(sc, p, sizeof(sc), "YOU:");
  p = x_append_int(sc, p, sizeof(sc), gPts[0], 0);
  p = x_append_str(sc, p, sizeof(sc), " (S:");
  p = x_append_int(sc, p, sizeof(sc), gSeals[0], 0);
  p = x_append_str(sc, p, sizeof(sc), ")   AI:");
  p = x_append_int(sc, p, sizeof(sc), gPts[1], 0);
  p = x_append_str(sc, p, sizeof(sc), " (S:");
  p = x_append_int(sc, p, sizeof(sc), gSeals[1], 0);
  p = x_append_str(sc, p, sizeof(sc), ")   DECK:");
  p = x_append_int(sc, p, sizeof(sc), gDeckLen - gDeckTop, 0);
  int32_t sw = gfx_text_w(XSLATE_FONT_TILE, sc);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - sw) / 2, gm.bodyTop + 4, 24, sc, 1);

  int32_t bw = gfx_text_w(XSLATE_FONT_UI, gBanner);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - bw) / 2, gm.bodyTop + 30, 28, gBanner, 1);

  // Token stacks summary strip
  char toks[96];
  p = 0;
  for (int g = 0; g < kNumGoods; ++g) {
    if (g > 0) p = x_append_str(toks, p, sizeof(toks), " ");
    p = x_append_str(toks, p, sizeof(toks), kGoodShort[g]);
    p = x_append_str(toks, p, sizeof(toks), ":");
    int topV = (gTokLeft[g] > 0) ? kTokenVals[g][kTokenCount[g] - gTokLeft[g]] : 0;
    p = x_append_int(toks, p, sizeof(toks), topV, 0);
  }
  int32_t tw = gfx_text_w(XSLATE_FONT_TILE, toks);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - tw) / 2, gm.bodyTop + 68, 22, toks, 1);

  // Camels & hand count
  char cml[80];
  p = 0;
  p = x_append_str(cml, p, sizeof(cml), "YOUR HAND:");
  p = x_append_int(cml, p, sizeof(cml), handSize(0), 0);
  p = x_append_str(cml, p, sizeof(cml), "/7  CAMELS:");
  p = x_append_int(cml, p, sizeof(cml), gCamels[0], 0);
  p = x_append_str(cml, p, sizeof(cml), "  |  AI CAMELS:");
  p = x_append_int(cml, p, sizeof(cml), gCamels[1], 0);
  int32_t cw = gfx_text_w(XSLATE_FONT_TILE, cml);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - cw) / 2, gm.bodyTop + 96, 22, cml, 1);

  // Market header + 5 cards
  const char* mHdr = "MARKET (TAP TO TAKE)";
  gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin, gm.mktY - 24, 20, mHdr, 1);
  for (int i = 0; i < 5; ++i) {
    int32_t x = gm.margin + i * (gm.mktW + 8);
    int c = gMarket[i];
    if (c >= 0) {
      bool isCml = (c == CARD_CAMEL);
      if (isCml) {
        gfx_fill_rect(x, gm.mktY, gm.mktW, gm.mktH, 1);
      } else {
        gfx_rect(x, gm.mktY, gm.mktW, gm.mktH, 2, 1);
      }
      const char* nm = kGoodShort[c];
      int32_t nw = gfx_text_w(XSLATE_FONT_UI, nm);
      gfx_draw_caps_centered(XSLATE_FONT_UI, x + (gm.mktW - nw) / 2, gm.mktY + 18, 34, nm, isCml ? 0 : 1);
      if (!isCml) {
        char val[12];
        int topV = (gTokLeft[c] > 0) ? kTokenVals[c][kTokenCount[c] - gTokLeft[c]] : 0;
        size_t vp = x_append_str(val, 0, sizeof(val), "TOP ");
        x_append_int(val, vp, sizeof(val), topV, 0);
        int32_t vw = gfx_text_w(XSLATE_FONT_TILE, val);
        gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (gm.mktW - vw) / 2, gm.mktY + 62, 24, val, 1);
      }
    } else {
      gfx_rect(x, gm.mktY, gm.mktW, gm.mktH, 1, 1);
    }
  }

  // Your Hand (6 good buckets, 2x3 grid - tap to sell)
  const char* hHdr = "YOUR GOODS (TAP TO SELL)";
  gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin, gm.handY - 24, 20, hHdr, 1);
  for (int g = 0; g < kNumGoods; ++g) {
    int row = g / 3;
    int col = g % 3;
    int32_t x = gm.margin + col * (gm.handW + 8);
    int32_t y = gm.handY + row * (gm.handH + 8);
    int cnt = gHandCnt[0][g];
    bool canSell = (cnt > 0 && (g >= 3 || cnt >= 2));
    if (canSell) {
      gfx_fill_rect(x, y, gm.handW, gm.handH, 1);
    } else {
      gfx_rect(x, y, gm.handW, gm.handH, cnt > 0 ? 2 : 1, 1);
    }
    char lbl[24];
    size_t lp = x_append_str(lbl, 0, sizeof(lbl), kGoodShort[g]);
    lp = x_append_str(lbl, lp, sizeof(lbl), " X");
    x_append_int(lbl, lp, sizeof(lbl), cnt, 0);
    int32_t lw = gfx_text_w(XSLATE_FONT_UI, lbl);
    gfx_draw_caps_centered(XSLATE_FONT_UI, x + (gm.handW - lw) / 2, y + 10, 34, lbl, canSell ? 0 : 1);

    char sub[24];
    size_t sp = x_append_str(sub, 0, sizeof(sub), "LEFT:");
    x_append_int(sub, sp, sizeof(sub), gTokLeft[g], 0);
    int32_t subw = gfx_text_w(XSLATE_FONT_TILE, sub);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (gm.handW - subw) / 2, y + 50, 24, sub, canSell ? 0 : 1);
  }

  // Bottom bar: [CAMELS/NEXT] [NEW] [EXIT]
  int32_t b0 = gm.margin;
  int32_t b1 = b0 + gm.btnW + 8;
  int32_t b2 = b1 + gm.btnW + 8;
  const char* act = gMatchOver ? "NEW MATCH" : (gRoundOver ? "NEXT ROUND" : "TAKE CAMELS");
  drawButton(b0, gm.btnY, gm.btnW, gm.btnH, act, gRoundOver || gMatchOver);
  drawButton(b1, gm.btnY, gm.btnW, gm.btnH, "NEW", false);
  drawButton(b2, gm.btnY, gm.btnW, gm.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
