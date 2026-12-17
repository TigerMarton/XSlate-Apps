#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

struct Unit {
  const char* name;
  int cost;
  int power;
};

static constexpr int kNumUnits = 6;
static const Unit kUnits[kNumUnits] = {
    {"SCOUT", 1, 2},
    {"ARCHER", 2, 3},
    {"KNIGHT", 3, 5},
    {"WIZARD", 3, 6},
    {"TANK", 4, 8},
    {"CANNON", 5, 11},
};

struct SaveData {
  uint32_t magic;
  uint32_t wins;
  uint32_t losses;
};

static uint32_t gRng = 0x544F5942u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x55443322u;
  return gRng;
}

static int gRound = 1;  // 1..5
static int gEnergy = 2;
static int gPlayerPower[3];
static int gAiPower[3];
static int gHand[3];  // 3 unit ids
static int gSelectedCard = 0;
static int gGameOver = 0;  // 0 playing, 1 win, 2 loss, 3 draw
static char gBanner[64] = "PICK A UNIT, THEN TAP A LANE";
static SaveData gSave = {0x544F5942u, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x544F5942u) {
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

static void drawHand() {
  for (int i = 0; i < 3; ++i) gHand[i] = (int)(rngNext() % (uint32_t)kNumUnits);
  gSelectedCard = 0;
}

static void startNewGame() {
  gRound = 1;
  gEnergy = 2;
  for (int i = 0; i < 3; ++i) gPlayerPower[i] = gAiPower[i] = 0;
  gGameOver = 0;
  drawHand();
  setBanner("PICK A UNIT, THEN TAP A LANE");
}

static void deployToLane(int lane) {
  if (gGameOver || lane < 0 || lane >= 3 || gSelectedCard < 0) return;
  int uid = gHand[gSelectedCard];
  if (uid < 0) return;
  const Unit& u = kUnits[uid];
  if (u.cost > gEnergy) {
    setBanner("NOT ENOUGH ENERGY!");
    return;
  }
  gEnergy -= u.cost;
  gPlayerPower[lane] += u.power;
  gHand[gSelectedCard] = (int)(rngNext() % (uint32_t)kNumUnits);
  char msg[64];
  size_t p = x_append_str(msg, 0, sizeof(msg), "DEPLOYED ");
  p = x_append_str(msg, p, sizeof(msg), u.name);
  p = x_append_str(msg, p, sizeof(msg), " (+");
  p = x_append_int(msg, p, sizeof(msg), u.power, 0);
  x_append_str(msg, p, sizeof(msg), ")");
  setBanner(msg);
}

static void endTurn() {
  if (gGameOver) return;
  // AI spends (gRound + 1) energy smartly across lanes
  int aiE = gRound + 1;
  while (aiE > 0) {
    // Pick best affordable unit
    int bestU = 0;
    for (int u = 0; u < kNumUnits; ++u) {
      if (kUnits[u].cost <= aiE && (u > bestU || (rngNext() & 1u))) bestU = u;
    }
    // Pick lane where AI is close or contesting
    int lane = (int)(rngNext() % 3u);
    int bestGap = 999;
    for (int l = 0; l < 3; ++l) {
      int gap = gPlayerPower[l] - gAiPower[l];
      if (gap >= 0 && gap < bestGap) {
        bestGap = gap;
        lane = l;
      }
    }
    aiE -= kUnits[bestU].cost;
    gAiPower[lane] += kUnits[bestU].power;
  }

  if (gRound >= 5) {
    int pLanes = 0, aLanes = 0;
    for (int l = 0; l < 3; ++l) {
      if (gPlayerPower[l] > gAiPower[l]) pLanes++;
      else if (gAiPower[l] > gPlayerPower[l]) aLanes++;
    }
    if (pLanes > aLanes) {
      gGameOver = 1;
      gSave.wins++;
      saveStats();
      setBanner("VICTORY! YOU WON THE BATTLE");
    } else if (aLanes > pLanes) {
      gGameOver = 2;
      gSave.losses++;
      saveStats();
      setBanner("DEFEAT! AI CLAIMED 2 LANES");
    } else {
      gGameOver = 3;
      setBanner("DRAW! TAP NEW FOR REMATCH");
    }
    return;
  }

  gRound++;
  gEnergy = gRound + 1;
  drawHand();
  setBanner("NEW ROUND - DEPLOY YOUR TOYS!");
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
  int32_t laneY, laneW, laneH;
  int32_t cardY, cardW, cardH;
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
  g.laneY = g.bodyTop + 76;
  g.laneW = (g.fullW - 16) / 3;
  g.laneH = 220;
  g.cardY = g.laneY + g.laneH + 44;
  g.cardW = (g.fullW - 16) / 3;
  g.cardH = 112;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x544F5942u;
  if (gRng == 0) gRng = 0x10102020u;
  loadStats();
  startNewGame();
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
        if (gGameOver) startNewGame();
        else endTurn();
        dirty = true;
      } else if (tx >= b1 && tx < b1 + gm.btnW) {
        startNewGame();
        dirty = true;
      } else if (tx >= b2 && tx < b2 + gm.btnW) {
        sys_leave();
        return;
      }
    } else if (gGameOver) {
      startNewGame();
      dirty = true;
    } else if (ty >= gm.cardY && ty < gm.cardY + gm.cardH) {
      int c = (tx - gm.margin) / (gm.cardW + 8);
      if (c >= 0 && c < 3) {
        gSelectedCard = c;
        dirty = true;
      }
    } else if (ty >= gm.laneY && ty < gm.laneY + gm.laneH) {
      int lane = (tx - gm.margin) / (gm.laneW + 8);
      if (lane >= 0 && lane < 3) {
        deployToLane(lane);
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  gfx_clear(0);
  gfx_header_band("TOY BATTLE");

  char st[80];
  size_t sp = x_append_str(st, 0, sizeof(st), "ROUND ");
  sp = x_append_int(st, sp, sizeof(st), gRound, 0);
  sp = x_append_str(st, sp, sizeof(st), "/5   ENERGY: ");
  sp = x_append_int(st, sp, sizeof(st), gEnergy, 0);
  sp = x_append_str(st, sp, sizeof(st), "   W:");
  sp = x_append_int(st, sp, sizeof(st), (int32_t)gSave.wins, 0);
  sp = x_append_str(st, sp, sizeof(st), " L:");
  x_append_int(st, sp, sizeof(st), (int32_t)gSave.losses, 0);
  int32_t sw = gfx_text_w(XSLATE_FONT_TILE, st);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - sw) / 2, gm.bodyTop + 4, 24, st, 1);

  int32_t bw = gfx_text_w(XSLATE_FONT_UI, gBanner);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - bw) / 2, gm.bodyTop + 32, 28, gBanner, 1);

  // 3 Lanes
  static const char* kLaneNames[3] = {"LEFT", "CENTER", "RIGHT"};
  for (int l = 0; l < 3; ++l) {
    int32_t x = gm.margin + l * (gm.laneW + 8);
    bool winning = gPlayerPower[l] > gAiPower[l];
    gfx_rect(x, gm.laneY, gm.laneW, gm.laneH, winning ? 3 : 2, 1);

    // AI top half
    gfx_fill_rect(x, gm.laneY, gm.laneW, 32, 1);
    int32_t lnw = gfx_text_w(XSLATE_FONT_TILE, kLaneNames[l]);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (gm.laneW - lnw) / 2, gm.laneY, 32, kLaneNames[l], 0);

    char aiStr[16];
    size_t ap = x_append_str(aiStr, 0, sizeof(aiStr), "AI: ");
    x_append_int(aiStr, ap, sizeof(aiStr), gAiPower[l], 0);
    int32_t aw = gfx_text_w(XSLATE_FONT_UI, aiStr);
    gfx_draw_caps_centered(XSLATE_FONT_UI, x + (gm.laneW - aw) / 2, gm.laneY + 46, 36, aiStr, 1);

    gfx_line(x + 12, gm.laneY + 114, x + gm.laneW - 12, gm.laneY + 114, 1);

    char youStr[16];
    size_t yp = x_append_str(youStr, 0, sizeof(youStr), "YOU: ");
    x_append_int(youStr, yp, sizeof(youStr), gPlayerPower[l], 0);
    int32_t yw = gfx_text_w(XSLATE_FONT_UI, youStr);
    gfx_draw_caps_centered(XSLATE_FONT_UI, x + (gm.laneW - yw) / 2, gm.laneY + 132, 36, youStr, 1);

    const char* tag = winning ? "WINNING" : (gPlayerPower[l] < gAiPower[l] ? "LOSING" : "TIED");
    int32_t tw = gfx_text_w(XSLATE_FONT_TILE, tag);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (gm.laneW - tw) / 2, gm.laneY + 180, 26, tag, 1);
  }

  // Hand of 3 Toy Units
  gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin, gm.cardY - 24, 20, "YOUR TOYS (TAP TO SELECT)", 1);
  for (int i = 0; i < 3; ++i) {
    int32_t x = gm.margin + i * (gm.cardW + 8);
    const Unit& u = kUnits[gHand[i]];
    bool sel = (i == gSelectedCard);
    if (sel) {
      gfx_fill_rect(x, gm.cardY, gm.cardW, gm.cardH, 1);
    } else {
      gfx_rect(x, gm.cardY, gm.cardW, gm.cardH, 2, 1);
    }
    int32_t nw = gfx_text_w(XSLATE_FONT_UI, u.name);
    gfx_draw_caps_centered(XSLATE_FONT_UI, x + (gm.cardW - nw) / 2, gm.cardY + 14, 34, u.name, sel ? 0 : 1);

    char stat[24];
    size_t p = x_append_str(stat, 0, sizeof(stat), "COST:");
    p = x_append_int(stat, p, sizeof(stat), u.cost, 0);
    p = x_append_str(stat, p, sizeof(stat), "  PWR:");
    x_append_int(stat, p, sizeof(stat), u.power, 0);
    int32_t stw = gfx_text_w(XSLATE_FONT_TILE, stat);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (gm.cardW - stw) / 2, gm.cardY + 62, 28, stat, sel ? 0 : 1);
  }

  int32_t b0 = gm.margin;
  int32_t b1 = b0 + gm.btnW + 8;
  int32_t b2 = b1 + gm.btnW + 8;
  drawButton(b0, gm.btnY, gm.btnW, gm.btnH, gGameOver ? "REMATCH" : "END TURN", true);
  drawButton(b1, gm.btnY, gm.btnW, gm.btnH, "NEW", false);
  drawButton(b2, gm.btnY, gm.btnW, gm.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
