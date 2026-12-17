#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

struct Choice {
  const char* label;
  int8_t dFood, dGold, dRelic, dCult, dSusp;
};

struct EventCard {
  const char* title;
  const char* desc;
  Choice opt[2];
};

static const EventCard kEvents[] = {
    {"MIDNIGHT HARVEST", "VILLAGERS OFFER GRAIN FOR PROTECTION",
     {{"ACCEPT (+2 FOOD, +1 SUSP)", 2, 0, 0, 0, 1}, {"BUY QUIETLY (-1 GOLD, +2 FOOD)", 2, -1, 0, 0, 0}}},
    {"BLACK MARKET", "A SMUGGLER DISPLAYS AN ANCIENT IDOL",
     {{"PURCHASE (-2 GOLD, +1 RELIC)", 0, -2, 1, 0, 0}, {"SEIZE IT (+1 RELIC, +2 SUSP)", 0, 0, 1, 0, 2}}},
    {"POLICE PATROL", "INSPECTORS QUESTION YOUR FOLLOWERS",
     {{"BRIBE (-2 GOLD, -2 SUSP)", 0, -2, 0, 0, -2}, {"HIDE (-1 CULT, -1 SUSP)", 0, 0, 0, -1, -1}}},
    {"SECRET SERMON", "SEEKERS GATHER UNDER THE NEW MOON",
     {{"RECRUIT (-1 FOOD, +2 CULT)", -1, 0, 0, 2, 0}, {"COLLECT TITHES (+2 GOLD)", 0, 2, 0, 0, 0}}},
    {"SUNKEN ARCHIVE", "FLOODED VAULT HOLDS FORBIDDEN TEXTS",
     {{"SEND CULTISTS (-1 CULT, +2 RELIC)", 0, 0, 2, -1, 1}, {"SALVAGE COIN (+2 GOLD)", 0, 2, 0, 0, 0}}},
    {"FAMINE RUMORS", "THE CELLAR RUNS DANGEROUSLY LOW",
     {{"FORAGE (+2 FOOD, -1 CULT)", 2, 0, 0, -1, 0}, {"RATION (-1 FOOD, -1 SUSP)", -1, 0, 0, 0, -1}}},
    {"NOBLE PATRON", "A WEALTHY DUKE SEEKS ARCANE FAVORS",
     {{"GRANT BLESSING (+3 GOLD, +1 SUSP)", 0, 3, 0, 0, 1}, {"DECLINE (-1 SUSP)", 0, 0, 0, 0, -1}}},
    {"DARK RITUAL", "THE STARS ALIGN FOR AN OFFERING",
     {{"PERFORM (-2 FOOD, +2 RELIC, +1 SUSP)", -2, 0, 2, 0, 1}, {"DELAY (+1 CULT)", 0, 0, 0, 1, 0}}},
    {"WHISTLEBLOWER", "A NOVICE THREATENS TO TALK",
     {{"PAY OFF (-2 GOLD, -1 SUSP)", 0, -2, 0, 0, -1}, {"EXILE (-1 CULT, +1 SUSP)", 0, 0, 0, -1, 1}}},
    {"SHIPWRECK", "CARGO WASHES ASHORE AT DAWN",
     {{"LOOT SUPPLIES (+2 FOOD, +1 GOLD)", 2, 1, 0, 0, 1}, {"SEARCH RELICS (+1 RELIC)", 0, 0, 1, 0, 0}}},
    {"FESTIVAL NIGHT", "THE CITY CELEBRATES IN TORCHLIGHT",
     {{"BLEND IN (-1 SUSP, +1 CULT)", 0, 0, 0, 1, -1}, {"PICKPOCKET (+2 GOLD, +1 SUSP)", 0, 2, 0, 0, 1}}},
    {"ELDER WHISPER", "A VOICE CALLS FROM BELOW",
     {{"OFFER GOLD (-2 GOLD, +2 RELIC)", 0, -2, 2, 0, 0}, {"OFFER FEAST (-2 FOOD, +2 CULT)", -2, 0, 0, 2, 0}}},
};

static constexpr int kNumEvents = (int)(sizeof(kEvents) / sizeof(kEvents[0]));

struct SaveData {
  uint32_t magic;
  uint32_t wins;
  uint32_t runs;
};

static uint32_t gRng = 0x554E4445u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0xA1B2C3D4u;
  return gRng;
}

static int gFood = 3, gGold = 3, gRelic = 0, gCult = 3, gSusp = 0;
static uint8_t gOrder[kNumEvents];
static int gCardPos = 0;
static int gGameOver = 0;  // 0 playing, 1 win (6 relics), 2 busted (susp >= 6), 3 starved/collapsed
static char gEndMsg[64] = "";
static SaveData gSave = {0x554E4445u, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x554E4445u) {
    gSave = tmp;
  }
}

static void setEndMsg(const char* s) {
  size_t i = 0;
  while (s[i] && i + 1 < sizeof(gEndMsg)) {
    gEndMsg[i] = s[i];
    ++i;
  }
  gEndMsg[i] = '\0';
}

static void startNewRun() {
  gFood = 3;
  gGold = 3;
  gRelic = 0;
  gCult = 3;
  gSusp = 0;
  gGameOver = 0;
  for (int i = 0; i < kNumEvents; ++i) gOrder[i] = (uint8_t)i;
  for (int i = kNumEvents - 1; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    uint8_t t = gOrder[i];
    gOrder[i] = gOrder[j];
    gOrder[j] = t;
  }
  gCardPos = 0;
}

static void pickChoice(int idx) {
  if (gGameOver) {
    startNewRun();
    return;
  }
  const Choice& c = kEvents[gOrder[gCardPos]].opt[idx];
  gFood = x_clamp(gFood + c.dFood, 0, 9);
  gGold = x_clamp(gGold + c.dGold, 0, 9);
  gRelic = x_clamp(gRelic + c.dRelic, 0, 9);
  gCult = x_clamp(gCult + c.dCult, 0, 9);
  gSusp = x_clamp(gSusp + c.dSusp, 0, 6);

  if (gRelic >= 6) {
    gGameOver = 1;
    gSave.wins++;
    gSave.runs++;
    saveStats();
    setEndMsg("THE ELDER AWAKENS! VICTORY");
    return;
  }
  if (gSusp >= 6) {
    gGameOver = 2;
    gSave.runs++;
    saveStats();
    setEndMsg("RAIDED BY POLICE! SUSPICION MAX");
    return;
  }
  if (gCult <= 0 || gFood <= 0) {
    gGameOver = 3;
    gSave.runs++;
    saveStats();
    setEndMsg(gCult <= 0 ? "NO CULTISTS REMAIN!" : "ORDER STARVED OUT!");
    return;
  }

  gCardPos++;
  if (gCardPos >= kNumEvents) {
    // Reshuffle deck if still short of 6 relics
    for (int i = kNumEvents - 1; i > 0; --i) {
      int j = (int)(rngNext() % (uint32_t)(i + 1));
      uint8_t t = gOrder[i];
      gOrder[i] = gOrder[j];
      gOrder[j] = t;
    }
    gCardPos = 0;
  }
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
  int32_t cardY, cardH;
  int32_t optY[2], optH;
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
  g.btnW = (g.fullW - 10) / 2;
  g.cardY = g.bodyTop + 110;
  g.cardH = 180;
  g.optH = 82;
  g.optY[0] = g.cardY + g.cardH + 26;
  g.optY[1] = g.optY[0] + g.optH + 16;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x554E4445u;
  if (gRng == 0) gRng = 0x12349876u;
  loadStats();
  startNewRun();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_UP)) {
    pickChoice(0);
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    pickChoice(1);
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Geom gm = computeGeom();
    if (ty >= gm.btnY && ty <= gm.btnY + gm.btnH) {
      if (tx >= gm.margin && tx < gm.margin + gm.btnW) {
        startNewRun();
        dirty = true;
      } else if (tx >= gm.margin + gm.btnW + 10 && tx < gm.margin + gm.fullW) {
        sys_leave();
        return;
      }
    } else if (gGameOver) {
      startNewRun();
      dirty = true;
    } else if (ty >= gm.optY[0] && ty < gm.optY[0] + gm.optH) {
      pickChoice(0);
      dirty = true;
    } else if (ty >= gm.optY[1] && ty < gm.optY[1] + gm.optH) {
      pickChoice(1);
      dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  gfx_clear(0);
  gfx_header_band("UNDERHAND");

  // Resource bar (5 boxes)
  static const char* kResLbl[5] = {"FOOD", "GOLD", "RELIC", "CULT", "SUSP"};
  int vals[5] = {gFood, gGold, gRelic, gCult, gSusp};
  int32_t rw = (gm.fullW - 24) / 5;
  for (int i = 0; i < 5; ++i) {
    int32_t x = gm.margin + i * (rw + 6);
    bool danger = (i == 4 && vals[i] >= 4) || ((i == 0 || i == 3) && vals[i] <= 1);
    if (danger || (i == 2 && vals[i] >= 4)) {
      gfx_fill_rect(x, gm.bodyTop + 10, rw, 78, 1);
    } else {
      gfx_rect(x, gm.bodyTop + 10, rw, 78, 2, 1);
    }
    bool inv = danger || (i == 2 && vals[i] >= 4);
    int32_t lw = gfx_text_w(XSLATE_FONT_TILE, kResLbl[i]);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (rw - lw) / 2, gm.bodyTop + 14, 24, kResLbl[i], inv ? 0 : 1);

    char vbuf[12];
    size_t vp = x_append_int(vbuf, 0, sizeof(vbuf), vals[i], 0);
    if (i == 2 || i == 4) x_append_str(vbuf, vp, sizeof(vbuf), "/6");
    int32_t vw = gfx_text_w(XSLATE_FONT_UI, vbuf);
    gfx_draw_caps_centered(XSLATE_FONT_UI, x + (rw - vw) / 2, gm.bodyTop + 44, 34, vbuf, inv ? 0 : 1);
  }

  if (gGameOver) {
    gfx_fill_rect(gm.margin, gm.cardY, gm.fullW, 240, 1);
    const char* hdr = (gGameOver == 1) ? "RITUAL COMPLETE!" : "ORDER FALLEN";
    int32_t hw = gfx_text_w(XSLATE_FONT_LARGE, hdr);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, (gm.sw - hw) / 2, gm.cardY + 34, 48, hdr, 0);

    int32_t mw = gfx_text_w(XSLATE_FONT_UI, gEndMsg);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - mw) / 2, gm.cardY + 110, 36, gEndMsg, 0);

    char rec[48];
    size_t rp = x_append_str(rec, 0, sizeof(rec), "WINS: ");
    rp = x_append_int(rec, rp, sizeof(rec), (int32_t)gSave.wins, 0);
    rp = x_append_str(rec, rp, sizeof(rec), " / RUNS: ");
    x_append_int(rec, rp, sizeof(rec), (int32_t)gSave.runs, 0);
    int32_t recw = gfx_text_w(XSLATE_FONT_TILE, rec);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - recw) / 2, gm.cardY + 174, 28, rec, 0);
  } else {
    const EventCard& ev = kEvents[gOrder[gCardPos]];
    gfx_rect(gm.margin, gm.cardY, gm.fullW, gm.cardH, 3, 1);
    gfx_fill_rect(gm.margin, gm.cardY, gm.fullW, 42, 1);
    int32_t tw = gfx_text_w(XSLATE_FONT_UI, ev.title);
    gfx_draw_caps_centered(XSLATE_FONT_UI, gm.margin + (gm.fullW - tw) / 2, gm.cardY, 42, ev.title, 0);

    int32_t dw = gfx_text_w(XSLATE_FONT_TILE, ev.desc);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin + (gm.fullW - dw) / 2, gm.cardY + 64, 44, ev.desc, 1);

    const char* goal = "GOAL: REACH 6 RELICS WITHOUT MAX SUSP";
    int32_t gw = gfx_text_w(XSLATE_FONT_TILE, goal);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin + (gm.fullW - gw) / 2, gm.cardY + 130, 30, goal, 1);

    drawButton(gm.margin, gm.optY[0], gm.fullW, gm.optH, ev.opt[0].label, false, XSLATE_FONT_TILE);
    drawButton(gm.margin, gm.optY[1], gm.fullW, gm.optH, ev.opt[1].label, false, XSLATE_FONT_TILE);
  }

  drawButton(gm.margin, gm.btnY, gm.btnW, gm.btnH, "NEW RUN", false);
  drawButton(gm.margin + gm.btnW + 10, gm.btnY, gm.btnW, gm.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
