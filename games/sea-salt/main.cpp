#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

// Card types:
// 0=CRAB (duo +1), 1=BOAT (duo +1), 2=FISH (duo +1), 3=SHARK (duo w/ SWIM +1),
// 4=SWIM (duo w/ SHARK +1), 5=SHELL (collector 0/2/4/6/8), 6=OCTO (collector 0/3/6/9),
// 7=PENGUIN (collector 1/3/5), 8=MERMAID (+2 bonus)
static constexpr int kNumTypes = 9;
static constexpr const char* kTypeName[kNumTypes] = {
    "CRAB", "BOAT", "FISH", "SHARK", "SWIM", "SHELL", "OCTO", "PENG", "MERM",
};
static constexpr int kDeckQty[kNumTypes] = {9, 8, 7, 5, 5, 6, 5, 4, 4};

struct SaveData {
  uint32_t magic;
  uint32_t wins;
  uint32_t losses;
};

static uint32_t gRng = 0x53454153u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x24681357u;
  return gRng;
}

static uint8_t gDeck[60];
static int gDeckTop = 0, gDeckLen = 0;
static int8_t gDiscard[2];
static int gHand[2][kNumTypes];
static int gDuos[2];
static int gScore[2];
static bool gRoundOver = false;
static bool gMatchOver = false;
static char gBanner[64] = "TAP DECK OR DISCARD TO DRAW";
static SaveData gSave = {0x53454153u, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x53454153u) {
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

static int calcRoundPoints(int p) {
  int pts = gDuos[p] * 2;  // each played duo = 2 pts
  // Shells: 0, 2, 4, 6, 8
  int sh = gHand[p][5];
  if (sh >= 2) pts += (sh - 1) * 2;
  // Octo: 0, 3, 6, 9
  int oc = gHand[p][6];
  if (oc >= 2) pts += (oc - 1) * 3;
  // Penguins: 1, 3, 5
  int pg = gHand[p][7];
  if (pg == 1) pts += 1;
  else if (pg == 2) pts += 3;
  else if (pg >= 3) pts += 5;
  // Mermaids: +2 each
  pts += gHand[p][8] * 2;
  return pts;
}

static int handTotal(int p) {
  int n = 0;
  for (int i = 0; i < kNumTypes; ++i) n += gHand[p][i];
  return n;
}

static void autoPlayDuos(int p) {
  // Crabs, Boats, Fish pair with themselves
  for (int t = 0; t < 3; ++t) {
    while (gHand[p][t] >= 2) {
      gHand[p][t] -= 2;
      gDuos[p]++;
    }
  }
  // Shark + Swimmer pair together
  while (gHand[p][3] >= 1 && gHand[p][4] >= 1) {
    gHand[p][3]--;
    gHand[p][4]--;
    gDuos[p]++;
  }
}

static void endRound(const char* reason) {
  int p0 = calcRoundPoints(0);
  int p1 = calcRoundPoints(1);
  gScore[0] += p0;
  gScore[1] += p1;
  gRoundOver = true;

  if (gScore[0] >= 30 || gScore[1] >= 30) {
    gMatchOver = true;
    if (gScore[0] >= gScore[1]) gSave.wins++;
    else gSave.losses++;
    saveStats();
    setBanner(gScore[0] >= gScore[1] ? "YOU WIN SEA SALT! TAP NEW" : "AI WINS SEA SALT! TAP NEW");
  } else {
    char msg[64];
    size_t pos = x_append_str(msg, 0, sizeof(msg), reason);
    pos = x_append_str(msg, pos, sizeof(msg), " YOU:+");
    pos = x_append_int(msg, pos, sizeof(msg), p0, 0);
    pos = x_append_str(msg, pos, sizeof(msg), " AI:+");
    x_append_int(msg, pos, sizeof(msg), p1, 0);
    setBanner(msg);
  }
}

static void drawFromDeck(int p) {
  if (gDeckTop >= gDeckLen) return;
  uint8_t c1 = gDeck[gDeckTop++];
  if (gDeckTop < gDeckLen) {
    uint8_t c2 = gDeck[gDeckTop++];
    // Keep higher-synergy card, discard other to pile 0 or 1
    int s1 = (c1 >= 5) ? 3 : (gHand[p][c1] > 0 ? 4 : 1);
    int s2 = (c2 >= 5) ? 3 : (gHand[p][c2] > 0 ? 4 : 1);
    uint8_t keep = (s1 >= s2) ? c1 : c2;
    uint8_t drop = (s1 >= s2) ? c2 : c1;
    gHand[p][keep]++;
    gDiscard[rngNext() & 1u] = (int8_t)drop;
  } else {
    gHand[p][c1]++;
  }
  autoPlayDuos(p);
}

static void aiTurn() {
  if (gRoundOver) return;
  if (gDeckTop >= gDeckLen) {
    endRound("DECK EMPTY!");
    return;
  }
  // Check if either discard completes a duo or is a mermaid/collector
  int pick = -1;
  for (int i = 0; i < 2; ++i) {
    int c = gDiscard[i];
    if (c < 0) continue;
    if (c == 8 || (c < 3 && gHand[1][c] >= 1) || (c == 3 && gHand[1][4] >= 1) || (c == 4 && gHand[1][3] >= 1) ||
        (c >= 5 && gHand[1][c] >= 1)) {
      pick = i;
      break;
    }
  }
  if (pick >= 0) {
    int c = gDiscard[pick];
    gHand[1][c]++;
    gDiscard[pick] = -1;
    autoPlayDuos(1);
    char msg[64];
    size_t pos = x_append_str(msg, 0, sizeof(msg), "AI TOOK ");
    x_append_str(msg, pos, sizeof(msg), kTypeName[c]);
    setBanner(msg);
  } else {
    drawFromDeck(1);
    setBanner("AI DREW FROM DECK");
  }

  if (calcRoundPoints(1) >= 8 || gDeckTop >= gDeckLen) {
    endRound("AI CALLED STOP!");
  }
}

static void startRound() {
  gDeckLen = 0;
  for (int t = 0; t < kNumTypes; ++t) {
    for (int i = 0; i < kDeckQty[t]; ++i) gDeck[gDeckLen++] = (uint8_t)t;
  }
  for (int i = gDeckLen - 1; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    uint8_t tmp = gDeck[i];
    gDeck[i] = gDeck[j];
    gDeck[j] = tmp;
  }
  gDeckTop = 0;
  x_memset(gHand, 0, sizeof(gHand));
  gDuos[0] = gDuos[1] = 0;
  gDiscard[0] = (int8_t)gDeck[gDeckTop++];
  gDiscard[1] = (int8_t)gDeck[gDeckTop++];
  gRoundOver = false;
  setBanner("DRAW FROM DECK OR DISCARD");
}

static void startNewMatch() {
  gScore[0] = gScore[1] = 0;
  gMatchOver = false;
  startRound();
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

struct Geom {
  int32_t sw, sh, margin, bodyTop, fullW;
  int32_t pileY, pileW, pileH;
  int32_t gridY, cellW, cellH;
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
  g.pileY = g.bodyTop + 96;
  g.pileW = (g.fullW - 16) / 3;
  g.pileH = 104;
  g.gridY = g.pileY + g.pileH + 46;
  g.cellW = (g.fullW - 16) / 3;
  g.cellH = 74;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x53454153u;
  if (gRng == 0) gRng = 0x11224488u;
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
        else if (calcRoundPoints(0) >= 7) endRound("YOU CALLED STOP!");
        else setBanner("NEED 7+ PTS TO CALL STOP");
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
    } else if (ty >= gm.pileY && ty < gm.pileY + gm.pileH) {
      int idx = (tx - gm.margin) / (gm.pileW + 8);
      if (idx == 0) {
        drawFromDeck(0);
        aiTurn();
        dirty = true;
      } else if (idx == 1 || idx == 2) {
        int d = idx - 1;
        if (gDiscard[d] >= 0) {
          gHand[0][gDiscard[d]]++;
          gDiscard[d] = -1;
          autoPlayDuos(0);
          aiTurn();
          dirty = true;
        }
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  gfx_clear(0);
  gfx_header_band("SEA SALT");

  char sc[96];
  size_t p = 0;
  p = x_append_str(sc, p, sizeof(sc), "MATCH YOU:");
  p = x_append_int(sc, p, sizeof(sc), gScore[0], 0);
  p = x_append_str(sc, p, sizeof(sc), "/30  AI:");
  p = x_append_int(sc, p, sizeof(sc), gScore[1], 0);
  p = x_append_str(sc, p, sizeof(sc), "/30  DECK:");
  x_append_int(sc, p, sizeof(sc), gDeckLen - gDeckTop, 0);
  int32_t sw = gfx_text_w(XSLATE_FONT_TILE, sc);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - sw) / 2, gm.bodyTop + 4, 22, sc, 1);

  int32_t bw = gfx_text_w(XSLATE_FONT_UI, gBanner);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - bw) / 2, gm.bodyTop + 28, 28, gBanner, 1);

  char rsc[80];
  p = x_append_str(rsc, 0, sizeof(rsc), "ROUND PTS: ");
  p = x_append_int(rsc, p, sizeof(rsc), calcRoundPoints(0), 0);
  p = x_append_str(rsc, p, sizeof(rsc), "  DUOS: ");
  p = x_append_int(rsc, p, sizeof(rsc), gDuos[0], 0);
  p = x_append_str(rsc, p, sizeof(rsc), "  |  AI CARDS: ");
  x_append_int(rsc, p, sizeof(rsc), handTotal(1), 0);
  int32_t rw = gfx_text_w(XSLATE_FONT_TILE, rsc);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - rw) / 2, gm.bodyTop + 60, 22, rsc, 1);

  // 3 Draw Piles: [DECK] [DISCARD 1] [DISCARD 2]
  drawButton(gm.margin, gm.pileY, gm.pileW, gm.pileH, "DRAW DECK", true, XSLATE_FONT_UI);
  for (int i = 0; i < 2; ++i) {
    int32_t x = gm.margin + (i + 1) * (gm.pileW + 8);
    const char* lbl = (gDiscard[i] >= 0) ? kTypeName[gDiscard[i]] : "EMPTY";
    drawButton(x, gm.pileY, gm.pileW, gm.pileH, lbl, false, XSLATE_FONT_UI);
  }

  // Your Hand 3x3 Grid
  const char* hHdr = "YOUR COLLECTION (DUOS AUTO-SCORE +2)";
  gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin, gm.gridY - 24, 20, hHdr, 1);
  for (int t = 0; t < kNumTypes; ++t) {
    int row = t / 3;
    int col = t % 3;
    int32_t x = gm.margin + col * (gm.cellW + 8);
    int32_t y = gm.gridY + row * (gm.cellH + 8);
    int cnt = gHand[0][t];
    if (cnt > 0) {
      gfx_fill_rect(x, y, gm.cellW, gm.cellH, 1);
    } else {
      gfx_rect(x, y, gm.cellW, gm.cellH, 1, 1);
    }
    char lbl[24];
    size_t lp = x_append_str(lbl, 0, sizeof(lbl), kTypeName[t]);
    lp = x_append_str(lbl, lp, sizeof(lbl), " X");
    x_append_int(lbl, lp, sizeof(lbl), cnt, 0);
    int32_t lw = gfx_text_w(XSLATE_FONT_UI, lbl);
    gfx_draw_caps_centered(XSLATE_FONT_UI, x + (gm.cellW - lw) / 2, y, gm.cellH, lbl, cnt > 0 ? 0 : 1);
  }

  // Bottom bar: [CALL STOP/NEXT] [NEW] [EXIT]
  int32_t b0 = gm.margin;
  int32_t b1 = b0 + gm.btnW + 8;
  int32_t b2 = b1 + gm.btnW + 8;
  bool canStop = calcRoundPoints(0) >= 7;
  const char* act = gMatchOver ? "NEW MATCH" : (gRoundOver ? "NEXT ROUND" : (canStop ? "CALL STOP!" : "STOP (7+)"));
  drawButton(b0, gm.btnY, gm.btnW, gm.btnH, act, canStop || gRoundOver || gMatchOver);
  drawButton(b1, gm.btnY, gm.btnW, gm.btnH, "NEW", false);
  drawButton(b2, gm.btnY, gm.btnW, gm.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
