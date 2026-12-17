#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

struct Spectrum {
  const char* left;
  const char* right;
};

static const Spectrum kCards[] = {
    {"COLD", "HOT"},
    {"UNDERRATED", "OVERRATED"},
    {"SAFE", "DANGEROUS"},
    {"VILLAIN", "HERO"},
    {"BORING", "EXCITING"},
    {"CHEAP", "EXPENSIVE"},
    {"LIGHT", "HEAVY"},
    {"QUIET", "LOUD"},
    {"ANCIENT", "FUTURISTIC"},
    {"BAD HABIT", "GOOD HABIT"},
    {"GUILTY PLEASURE", "MASTERPIECE"},
    {"USELESS", "ESSENTIAL"},
    {"FRAGILE", "INDESTRUCTIBLE"},
    {"NORMAL", "WEIRD"},
    {"HARD TO SPELL", "EASY TO SPELL"},
    {"SCARY", "CUTE"},
    {"SLOW", "FAST"},
    {"SOFT", "HARD"},
    {"TINY", "GIGANTIC"},
    {"TRASHY", "CLASSY"},
    {"UNPOPULAR", "POPULAR"},
    {"DRY", "WET"},
    {"SIMPLE", "COMPLEX"},
    {"FORGETTABLE", "ICONIC"},
};
static constexpr int kNumCards = (int)(sizeof(kCards) / sizeof(kCards[0]));

enum {
  PHASE_PEEK = 0,    // Psychic peeks at target
  PHASE_GUESS = 1,   // Team slides dial
  PHASE_REVEAL = 2,  // Score shown
};

static uint32_t gRng = 0x57415645u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x42424242u;
  return gRng;
}

static int gPhase = PHASE_PEEK;
static bool gPeekOpen = false;
static int gCardIdx = 0;
static int gTarget = 50;  // 10..90
static int gGuess = 50;   // 0..100
static int gScore = 0;
static int gRound = 1;
static int gLastPts = 0;

static void nextRound() {
  gCardIdx = (int)(rngNext() % (uint32_t)kNumCards);
  gTarget = 10 + (int)(rngNext() % 81u);  // 10..90
  gGuess = 50;
  gPhase = PHASE_PEEK;
  gPeekOpen = false;
  gLastPts = 0;
}

static void lockInGuess() {
  int diff = gGuess - gTarget;
  if (diff < 0) diff = -diff;
  if (diff <= 4)
    gLastPts = 4;
  else if (diff <= 10)
    gLastPts = 3;
  else if (diff <= 16)
    gLastPts = 2;
  else
    gLastPts = 0;
  gScore += gLastPts;
  gPhase = PHASE_REVEAL;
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
  int32_t barY, barH;
  int32_t nudgeY, nudgeH, nudgeW;
  int32_t actY, actH;
  int32_t btnY, btnH, btnW;
};

static Geom computeGeom() {
  Geom g;
  g.sw = gfx_screen_w();
  g.sh = gfx_screen_h();
  g.margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  g.bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  g.fullW = g.sw - 2 * g.margin;
  g.barY = g.bodyTop + 210;
  g.barH = 96;
  g.nudgeY = g.barY + g.barH + 40;
  g.nudgeH = 54;
  g.nudgeW = (g.fullW - 24) / 4;
  g.actY = g.nudgeY + g.nudgeH + 24;
  g.actH = 66;
  g.btnH = 52;
  g.btnY = g.sh - g.margin - g.btnH;
  g.btnW = (g.fullW - 10) / 2;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x57415645u;
  if (gRng == 0) gRng = 0x77777777u;
  gScore = 0;
  gRound = 1;
  nextRound();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (gPhase == PHASE_GUESS) {
    if (input_was_pressed(XSLATE_BTN_LEFT)) {
      gGuess = x_clamp(gGuess - 5, 0, 100);
      dirty = true;
    }
    if (input_was_pressed(XSLATE_BTN_RIGHT)) {
      gGuess = x_clamp(gGuess + 5, 0, 100);
      dirty = true;
    }
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gPhase == PHASE_PEEK) {
      if (!gPeekOpen) gPeekOpen = true;
      else gPhase = PHASE_GUESS;
    } else if (gPhase == PHASE_GUESS) {
      lockInGuess();
    } else {
      gRound++;
      nextRound();
    }
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Geom gm = computeGeom();
    // Bottom bar: [NEW CARD / RESET] [EXIT]
    if (ty >= gm.btnY && ty <= gm.btnY + gm.btnH) {
      if (tx >= gm.margin && tx < gm.margin + gm.btnW) {
        gScore = 0;
        gRound = 1;
        nextRound();
        dirty = true;
      } else if (tx >= gm.margin + gm.btnW + 10 && tx < gm.margin + gm.fullW) {
        sys_leave();
        return;
      }
    } else if (ty >= gm.actY && ty <= gm.actY + gm.actH) {
      if (gPhase == PHASE_PEEK) {
        if (!gPeekOpen) gPeekOpen = true;
        else gPhase = PHASE_GUESS;
      } else if (gPhase == PHASE_GUESS) {
        lockInGuess();
      } else {
        gRound++;
        nextRound();
      }
      dirty = true;
    } else if (gPhase == PHASE_GUESS) {
      // Tap directly on spectrum bar to set needle
      if (ty >= gm.barY - 16 && ty <= gm.barY + gm.barH + 16 && tx >= gm.margin && tx <= gm.margin + gm.fullW) {
        gGuess = x_clamp(((tx - gm.margin) * 100) / gm.fullW, 0, 100);
        dirty = true;
      } else if (ty >= gm.nudgeY && ty <= gm.nudgeY + gm.nudgeH) {
        int idx = (tx - gm.margin) / (gm.nudgeW + 8);
        if (idx == 0) gGuess = x_clamp(gGuess - 10, 0, 100);
        else if (idx == 1) gGuess = x_clamp(gGuess - 2, 0, 100);
        else if (idx == 2) gGuess = x_clamp(gGuess + 2, 0, 100);
        else if (idx == 3) gGuess = x_clamp(gGuess + 10, 0, 100);
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  const Spectrum& sp = kCards[gCardIdx];
  gfx_clear(0);
  gfx_header_band("WAVELENGTH");

  // Score & Round
  char st[64];
  size_t p = x_append_str(st, 0, sizeof(st), "ROUND ");
  p = x_append_int(st, p, sizeof(st), gRound, 0);
  p = x_append_str(st, p, sizeof(st), "     TEAM SCORE: ");
  x_append_int(st, p, sizeof(st), gScore, 0);
  int32_t sw = gfx_text_w(XSLATE_FONT_UI, st);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - sw) / 2, gm.bodyTop + 8, 28, st, 1);

  // Spectrum Card Header
  int32_t cardY = gm.bodyTop + 56;
  int32_t halfW = (gm.fullW - 12) / 2;
  gfx_rect(gm.margin, cardY, halfW, 92, 2, 1);
  gfx_rect(gm.margin + halfW + 12, cardY, halfW, 92, 2, 1);
  int32_t lw = gfx_text_w(XSLATE_FONT_UI, sp.left);
  gfx_draw_caps_centered(XSLATE_FONT_UI, gm.margin + (halfW - lw) / 2, cardY, 92, sp.left, 1);
  int32_t rw = gfx_text_w(XSLATE_FONT_UI, sp.right);
  gfx_draw_caps_centered(XSLATE_FONT_UI, gm.margin + halfW + 12 + (halfW - rw) / 2, cardY, 92, sp.right, 1);

  // Phase prompt
  const char* prompt = (gPhase == PHASE_PEEK)
                           ? (gPeekOpen ? "PSYCHIC: MEMORIZE & HIDE" : "PASS TO PSYCHIC TO PEEK")
                           : (gPhase == PHASE_GUESS ? "TEAM: TAP BAR TO DIAL GUESS"
                                                    : (gLastPts == 4 ? "BULLSEYE! +4 POINTS"
                                                       : gLastPts == 3 ? "SO CLOSE! +3 POINTS"
                                                       : gLastPts == 2 ? "NICE! +2 POINTS"
                                                                       : "MISSED! +0 POINTS"));
  int32_t pw = gfx_text_w(XSLATE_FONT_UI, prompt);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - pw) / 2, gm.barY - 40, 28, prompt, 1);

  // Spectrum Bar
  gfx_rect(gm.margin, gm.barY, gm.fullW, gm.barH, 3, 1);

  bool showTarget = (gPhase == PHASE_REVEAL) || (gPhase == PHASE_PEEK && gPeekOpen);
  if (showTarget) {
    // Outer 2pt zone (+-16), Mid 3pt (+-10), Bullseye 4pt (+-4)
    auto xOf = [&](int pct) { return gm.margin + (x_clamp(pct, 0, 100) * gm.fullW) / 100; };
    int32_t x2L = xOf(gTarget - 16), x2R = xOf(gTarget + 16);
    int32_t x3L = xOf(gTarget - 10), x3R = xOf(gTarget + 10);
    int32_t x4L = xOf(gTarget - 4), x4R = xOf(gTarget + 4);
    gfx_rect(x2L, gm.barY + 4, x2R - x2L, gm.barH - 8, 2, 1);
    gfx_rect(x3L, gm.barY + 4, x3R - x3L, gm.barH - 8, 3, 1);
    gfx_fill_rect(x4L, gm.barY + 4, x4R - x4L, gm.barH - 8, 1);
    int32_t tx4 = (x4L + x4R) / 2;
    int32_t w4 = gfx_text_w(XSLATE_FONT_TILE, "4");
    gfx_draw_caps_centered(XSLATE_FONT_TILE, tx4 - w4 / 2, gm.barY + 8, gm.barH - 16, "4", 0);
  } else {
    const char* hid = (gPhase == PHASE_PEEK) ? "SCREEN HIDDEN" : "TARGET HIDDEN";
    int32_t hw = gfx_text_w(XSLATE_FONT_TILE, hid);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin + (gm.fullW - hw) / 2, gm.barY, gm.barH, hid, 1);
  }

  // Draw Guess Needle in GUESS & REVEAL phases
  if (gPhase == PHASE_GUESS || gPhase == PHASE_REVEAL) {
    int32_t nx = gm.margin + (gGuess * gm.fullW) / 100;
    gfx_fill_rect(nx - 3, gm.barY - 12, 7, gm.barH + 24, 1);
    gfx_fill_rect(nx - 1, gm.barY - 8, 3, gm.barH + 16, 0);
  }

  // Nudge buttons in GUESS phase
  if (gPhase == PHASE_GUESS) {
    drawButton(gm.margin, gm.nudgeY, gm.nudgeW, gm.nudgeH, "-10", false, XSLATE_FONT_UI);
    drawButton(gm.margin + gm.nudgeW + 8, gm.nudgeY, gm.nudgeW, gm.nudgeH, "-2", false, XSLATE_FONT_UI);
    drawButton(gm.margin + 2 * (gm.nudgeW + 8), gm.nudgeY, gm.nudgeW, gm.nudgeH, "+2", false, XSLATE_FONT_UI);
    drawButton(gm.margin + 3 * (gm.nudgeW + 8), gm.nudgeY, gm.nudgeW, gm.nudgeH, "+10", false, XSLATE_FONT_UI);
  }

  // Primary Action Button
  const char* actLbl = (gPhase == PHASE_PEEK)
                           ? (gPeekOpen ? "HIDE & PASS TO TEAM" : "PEEK AT TARGET")
                           : (gPhase == PHASE_GUESS ? "LOCK IN GUESS" : "NEXT SPECTRUM");
  drawButton(gm.margin, gm.actY, gm.fullW, gm.actH, actLbl, true, XSLATE_FONT_UI);

  // Bottom bar
  drawButton(gm.margin, gm.btnY, gm.btnW, gm.btnH, "RESET GAME", false);
  drawButton(gm.margin + gm.btnW + 10, gm.btnY, gm.btnW, gm.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {}

}  // extern "C"
