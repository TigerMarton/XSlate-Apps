#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

// Card encoding: 0..51 -> suit = c / 13 (0=C, 1=D, 2=S, 3=H), rank = c % 13 (0=2 .. 12=A)
static constexpr const char* kSuitStr[4] = {"C", "D", "S", "H"};
static constexpr const char* kRankStr[13] = {"2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K", "A"};
static constexpr const char* kPlayerName[4] = {"YOU", "WEST", "NORTH", "EAST"};

struct SaveData {
  uint32_t magic;
  uint32_t wins;
  uint32_t played;
};

static uint32_t gRng = 0x48454152u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x13572468u;
  return gRng;
}

static int8_t gHand[4][13];
static int gHandCnt[4];
static int8_t gTrick[4];  // card played by player p in current trick, -1 if none
static int gTrickLead = 0;
static int gTrickTurn = 0;
static int gTrickPlayed = 0;
static int gTrickNum = 0;
static bool gHeartsBroken = false;
static bool gWaitingTrickAck = false;
static int gLastTrickWinner = 0;

static int gRoundPts[4];
static int gTotalPts[4];
static bool gHandOver = false;
static bool gMatchOver = false;
static int gCursor = 0;
static char gBanner[64] = "PLAY 2C TO LEAD";
static SaveData gSave = {0x48525453u, 0, 0};

static inline int cardSuit(int c) { return c / 13; }
static inline int cardRank(int c) { return c % 13; }
static inline int cardPoints(int c) {
  if (cardSuit(c) == 3) return 1;            // Heart = 1
  if (cardSuit(c) == 2 && cardRank(c) == 10) return 13;  // Queen of Spades = 13
  return 0;
}

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x48525453u) {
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

static void formatCard(int c, char* out, size_t cap) {
  size_t p = 0;
  p = x_append_str(out, p, cap, kRankStr[cardRank(c)]);
  x_append_str(out, p, cap, kSuitStr[cardSuit(c)]);
}

static void sortHand(int p) {
  for (int i = 0; i < gHandCnt[p]; ++i) {
    for (int j = i + 1; j < gHandCnt[p]; ++j) {
      if (gHand[p][j] < gHand[p][i]) {
        int8_t tmp = gHand[p][i];
        gHand[p][i] = gHand[p][j];
        gHand[p][j] = tmp;
      }
    }
  }
}

static bool hasSuit(int p, int suit) {
  for (int i = 0; i < gHandCnt[p]; ++i)
    if (cardSuit(gHand[p][i]) == suit) return true;
  return false;
}

static bool hasNonHeart(int p) {
  for (int i = 0; i < gHandCnt[p]; ++i)
    if (cardSuit(gHand[p][i]) != 3) return true;
  return false;
}

static bool hasNonPoint(int p) {
  for (int i = 0; i < gHandCnt[p]; ++i)
    if (cardPoints(gHand[p][i]) == 0) return true;
  return false;
}

static bool isLegalPlay(int p, int card) {
  if (gTrickPlayed == 0) {
    if (gTrickNum == 0) return card == 0;  // 2 of Clubs leads first trick
    if (cardSuit(card) == 3 && !gHeartsBroken && hasNonHeart(p)) return false;
    return true;
  }
  int leadSuit = cardSuit(gTrick[gTrickLead]);
  if (hasSuit(p, leadSuit)) return cardSuit(card) == leadSuit;
  if (gTrickNum == 0 && cardPoints(card) > 0 && hasNonPoint(p)) return false;
  return true;
}

static void finishTrick() {
  int leadSuit = cardSuit(gTrick[gTrickLead]);
  int winP = gTrickLead;
  int winRank = cardRank(gTrick[gTrickLead]);
  int pts = 0;
  for (int p = 0; p < 4; ++p) {
    int c = gTrick[p];
    pts += cardPoints(c);
    if (cardSuit(c) == leadSuit && cardRank(c) > winRank) {
      winRank = cardRank(c);
      winP = p;
    }
  }
  gRoundPts[winP] += pts;
  gLastTrickWinner = winP;
  gWaitingTrickAck = true;

  char msg[64];
  size_t pos = 0;
  pos = x_append_str(msg, pos, sizeof(msg), kPlayerName[winP]);
  pos = x_append_str(msg, pos, sizeof(msg), " WON TRICK");
  if (pts > 0) {
    pos = x_append_str(msg, pos, sizeof(msg), " (+");
    pos = x_append_int(msg, pos, sizeof(msg), pts, 0);
    pos = x_append_str(msg, pos, sizeof(msg), ")");
  }
  pos = x_append_str(msg, pos, sizeof(msg), " - TAP NEXT");
  setBanner(msg);
}

static void playCardFromHand(int p, int idx) {
  int c = gHand[p][idx];
  for (int i = idx; i + 1 < gHandCnt[p]; ++i) gHand[p][i] = gHand[p][i + 1];
  gHandCnt[p]--;
  gTrick[p] = (int8_t)c;
  if (cardSuit(c) == 3) gHeartsBroken = true;
  gTrickPlayed++;
  gTrickTurn = (gTrickTurn + 1) % 4;
  if (p == 0 && gCursor >= gHandCnt[0] && gHandCnt[0] > 0) gCursor = gHandCnt[0] - 1;
}

static int chooseAiCard(int p) {
  int bestIdx = -1;
  int bestScore = -10000;
  int leadSuit = (gTrickPlayed > 0) ? cardSuit(gTrick[gTrickLead]) : -1;
  int highestLeadRank = -1;
  if (leadSuit >= 0) {
    for (int i = 0; i < 4; ++i) {
      if (gTrick[i] >= 0 && cardSuit(gTrick[i]) == leadSuit) {
        highestLeadRank = x_max(highestLeadRank, cardRank(gTrick[i]));
      }
    }
  }

  for (int i = 0; i < gHandCnt[p]; ++i) {
    int c = gHand[p][i];
    if (!isLegalPlay(p, c)) continue;
    int s = cardSuit(c), r = cardRank(c);
    int score = 0;
    if (gTrickPlayed == 0) {
      // Lead low non-hearts
      score = 100 - r * 5 - (s == 3 ? 25 : 0);
    } else if (s == leadSuit) {
      // Duck below highest if possible; else dump low (avoid QS)
      if (r < highestLeadRank)
        score = 200 + r * 4;
      else
        score = 80 - r * 4 - (cardPoints(c) * 15);
    } else {
      // Void! Dump Queen of Spades, then high Hearts, then high cards
      if (s == 2 && r == 10)
        score = 500;
      else if (s == 3)
        score = 300 + r * 5;
      else
        score = 100 + r * 3;
    }
    if (score > bestScore) {
      bestScore = score;
      bestIdx = i;
    }
  }
  return bestIdx >= 0 ? bestIdx : 0;
}

static void advanceAiUntilHuman() {
  while (!gWaitingTrickAck && !gHandOver && !gMatchOver) {
    if (gTrickPlayed == 4) {
      finishTrick();
      return;
    }
    if (gTrickTurn == 0) {
      setBanner(gTrickPlayed == 0 ? "YOUR LEAD - TAP A CARD" : "YOUR TURN - TAP A CARD");
      return;
    }
    int idx = chooseAiCard(gTrickTurn);
    playCardFromHand(gTrickTurn, idx);
  }
}

static void dealHand() {
  int8_t deck[52];
  for (int i = 0; i < 52; ++i) deck[i] = (int8_t)i;
  for (int i = 51; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    int8_t t = deck[i];
    deck[i] = deck[j];
    deck[j] = t;
  }
  for (int p = 0; p < 4; ++p) {
    gHandCnt[p] = 13;
    gRoundPts[p] = 0;
    gTrick[p] = -1;
    for (int i = 0; i < 13; ++i) gHand[p][i] = deck[p * 13 + i];
    sortHand(p);
  }
  gHeartsBroken = false;
  gWaitingTrickAck = false;
  gHandOver = false;
  gTrickNum = 0;
  gTrickPlayed = 0;
  gCursor = 0;

  // Who has 2 of Clubs (card 0)?
  gTrickLead = 0;
  for (int p = 0; p < 4; ++p) {
    for (int i = 0; i < 13; ++i) {
      if (gHand[p][i] == 0) gTrickLead = p;
    }
  }
  gTrickTurn = gTrickLead;
  advanceAiUntilHuman();
}

static void startNewMatch() {
  for (int p = 0; p < 4; ++p) gTotalPts[p] = 0;
  gMatchOver = false;
  dealHand();
}

static void continueAfterTrick() {
  gWaitingTrickAck = false;
  for (int p = 0; p < 4; ++p) gTrick[p] = -1;
  gTrickPlayed = 0;
  gTrickNum++;
  if (gTrickNum >= 13) {
    // Shoot the moon check
    int moon = -1;
    for (int p = 0; p < 4; ++p)
      if (gRoundPts[p] == 26) moon = p;
    if (moon >= 0) {
      for (int p = 0; p < 4; ++p) gRoundPts[p] = (p == moon) ? 0 : 26;
    }
    int maxScore = 0;
    for (int p = 0; p < 4; ++p) {
      gTotalPts[p] += gRoundPts[p];
      if (gTotalPts[p] > maxScore) maxScore = gTotalPts[p];
    }
    gHandOver = true;
    if (maxScore >= 100) {
      gMatchOver = true;
      gSave.played++;
      int minP = 0;
      for (int p = 1; p < 4; ++p)
        if (gTotalPts[p] < gTotalPts[minP]) minP = p;
      if (minP == 0) gSave.wins++;
      saveStats();
      setBanner(minP == 0 ? "YOU WIN THE MATCH! TAP NEW" : "MATCH OVER - TAP NEW");
    } else {
      setBanner(moon >= 0 ? "SHOT THE MOON! TAP NEXT HAND" : "HAND COMPLETE - TAP NEXT HAND");
    }
    return;
  }
  gTrickLead = gLastTrickWinner;
  gTrickTurn = gTrickLead;
  advanceAiUntilHuman();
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

static void drawCard(int32_t x, int32_t y, int32_t w, int32_t h, int card, bool playable, bool selected) {
  bool isPoint = (cardPoints(card) > 0);
  if (selected) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, playable ? 3 : 1, 1);
  }
  char txt[8];
  formatCard(card, txt, sizeof(txt));
  int32_t tw = gfx_text_w(XSLATE_FONT_UI, txt);
  gfx_draw_caps_centered(XSLATE_FONT_UI, x + (w - tw) / 2, y + 6, h / 2, txt, selected ? 0 : 1);
  if (isPoint) {
    const char* pt = (cardSuit(card) == 2) ? "-13" : "-1";
    int32_t pw = gfx_text_w(XSLATE_FONT_TILE, pt);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (w - pw) / 2, y + h / 2, h / 2 - 4, pt, selected ? 0 : 1);
  }
}

struct HandGeom {
  int32_t sw, sh, margin, bodyTop, btnY, btnH, btnW;
  int32_t handTop, cardW, cardH, gap;
};

static HandGeom computeGeom() {
  HandGeom g;
  g.sw = gfx_screen_w();
  g.sh = gfx_screen_h();
  g.margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  g.bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  g.btnH = 52;
  g.btnY = g.sh - g.margin - g.btnH;
  g.btnW = (g.sw - 2 * g.margin - 16) / 3;
  g.gap = 6;
  g.cardW = (g.sw - 2 * g.margin - 6 * g.gap) / 7;
  g.cardH = 74;
  g.handTop = g.btnY - 2 * g.cardH - g.gap - 14;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x48454152u;
  if (gRng == 0) gRng = 0x10203040u;
  loadStats();
  startNewMatch();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_LEFT) && gHandCnt[0] > 0) {
    gCursor = (gCursor + gHandCnt[0] - 1) % gHandCnt[0];
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT) && gHandCnt[0] > 0) {
    gCursor = (gCursor + 1) % gHandCnt[0];
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gMatchOver) {
      startNewMatch();
    } else if (gHandOver) {
      dealHand();
    } else if (gWaitingTrickAck) {
      continueAfterTrick();
    } else if (gTrickTurn == 0 && gCursor < gHandCnt[0]) {
      if (isLegalPlay(0, gHand[0][gCursor])) {
        playCardFromHand(0, gCursor);
        advanceAiUntilHuman();
      } else {
        setBanner("MUST FOLLOW SUIT / NO PTS T1");
      }
    }
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    HandGeom g = computeGeom();
    if (ty >= g.btnY && ty <= g.btnY + g.btnH) {
      int32_t b0 = g.margin;
      int32_t b1 = b0 + g.btnW + 8;
      int32_t b2 = b1 + g.btnW + 8;
      if (tx >= b0 && tx < b0 + g.btnW) {
        if (gMatchOver) startNewMatch();
        else if (gHandOver) dealHand();
        else if (gWaitingTrickAck) continueAfterTrick();
        dirty = true;
      } else if (tx >= b1 && tx < b1 + g.btnW) {
        startNewMatch();
        dirty = true;
      } else if (tx >= b2 && tx < b2 + g.btnW) {
        sys_leave();
        return;
      }
    } else if (gMatchOver) {
      startNewMatch();
      dirty = true;
    } else if (gHandOver) {
      dealHand();
      dirty = true;
    } else if (gWaitingTrickAck) {
      continueAfterTrick();
      dirty = true;
    } else if (ty >= g.handTop && ty < g.btnY && gTrickTurn == 0) {
      int row = (ty - g.handTop) / (g.cardH + g.gap);
      int col = (tx - g.margin) / (g.cardW + g.gap);
      int idx = row * 7 + col;
      if (row >= 0 && row < 2 && col >= 0 && col < 7 && idx < gHandCnt[0]) {
        gCursor = idx;
        if (isLegalPlay(0, gHand[0][idx])) {
          playCardFromHand(0, idx);
          advanceAiUntilHuman();
        } else {
          setBanner("ILLEGAL CARD - FOLLOW SUIT");
        }
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  HandGeom g = computeGeom();
  gfx_clear(0);
  gfx_header_band("HEARTS");

  // Scoreboard strip
  char sc[96];
  size_t p = 0;
  for (int i = 0; i < 4; ++i) {
    if (i > 0) p = x_append_str(sc, p, sizeof(sc), "  ");
    p = x_append_str(sc, p, sizeof(sc), i == 0 ? "Y:" : (i == 1 ? "W:" : (i == 2 ? "N:" : "E:")));
    p = x_append_int(sc, p, sizeof(sc), gTotalPts[i], 0);
    p = x_append_str(sc, p, sizeof(sc), "(+");
    p = x_append_int(sc, p, sizeof(sc), gRoundPts[i], 0);
    p = x_append_str(sc, p, sizeof(sc), ")");
  }
  int32_t sw = gfx_text_w(XSLATE_FONT_TILE, sc);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (g.sw - sw) / 2, g.bodyTop + 4, 24, sc, 1);

  int32_t bw = gfx_text_w(XSLATE_FONT_UI, gBanner);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (g.sw - bw) / 2, g.bodyTop + 30, 28, gBanner, 1);

  // Trick table box
  int32_t tableTop = g.bodyTop + 68;
  int32_t tableH = g.handTop - tableTop - 16;
  int32_t tableW = g.sw - 2 * g.margin;
  gfx_rect(g.margin, tableTop, tableW, tableH, 2, 1);

  int32_t cx = g.margin + tableW / 2;
  int32_t cy = tableTop + tableH / 2;
  int32_t tcW = 74, tcH = 74;
  int32_t posX[4] = {cx - tcW / 2, g.margin + 18, cx - tcW / 2, g.margin + tableW - tcW - 18};
  int32_t posY[4] = {tableTop + tableH - tcH - 12, cy - tcH / 2, tableTop + 12, cy - tcH / 2};

  for (int pl = 0; pl < 4; ++pl) {
    if (gTrick[pl] >= 0) {
      drawCard(posX[pl], posY[pl], tcW, tcH, gTrick[pl], true, gWaitingTrickAck && pl == gLastTrickWinner);
    } else {
      gfx_rect(posX[pl], posY[pl], tcW, tcH, 1, 1);
      int32_t nw = gfx_text_w(XSLATE_FONT_TILE, kPlayerName[pl]);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, posX[pl] + (tcW - nw) / 2, posY[pl], tcH, kPlayerName[pl], 1);
    }
  }

  // Human hand (2 rows x 7 cards)
  for (int i = 0; i < gHandCnt[0]; ++i) {
    int row = i / 7;
    int col = i % 7;
    int32_t x = g.margin + col * (g.cardW + g.gap);
    int32_t y = g.handTop + row * (g.cardH + g.gap);
    bool legal = (!gWaitingTrickAck && !gHandOver && gTrickTurn == 0 && isLegalPlay(0, gHand[0][i]));
    drawCard(x, y, g.cardW, g.cardH, gHand[0][i], legal, i == gCursor && legal);
  }

  // Bottom bar: [NEXT/CONTINUE] [NEW] [EXIT]
  int32_t b0 = g.margin;
  int32_t b1 = b0 + g.btnW + 8;
  int32_t b2 = b1 + g.btnW + 8;
  const char* actLbl = gMatchOver ? "NEW MATCH" : (gHandOver ? "NEXT HAND" : (gWaitingTrickAck ? "NEXT TRICK" : "PLAY"));
  drawButton(b0, g.btnY, g.btnW, g.btnH, actLbl, gWaitingTrickAck || gHandOver || gMatchOver);
  drawButton(b1, g.btnY, g.btnW, g.btnH, "NEW", false);
  drawButton(b2, g.btnY, g.btnW, g.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
