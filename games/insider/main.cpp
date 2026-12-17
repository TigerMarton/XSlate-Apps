#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static const char* kWords[] = {
    "TELESCOPE", "SUBMARINE", "LIGHTHOUSE", "COMPASS",   "VOLCANO",   "GLACIER",   "UMBRELLA",  "PENDULUM",
    "PYRAMID",   "CATHEDRAL", "WINDMILL",   "TRAMPOLINE","SAXOPHONE", "ACCORDION", "ESPRESSO",  "CROISSANT",
    "AVALANCHE", "ECLIPSE",   "SATELLITE",  "ASTEROID",  "CHAMELEON", "FLAMINGO",  "PLATYPUS",  "HEDGEHOG",
    "BACKPACK",  "HAMMOCK",   "LANTERN",    "BINOCULARS","SCARECROW", "FOUNTAIN",  "LABYRINTH", "CAROUSEL",
    "ORIGAMI",   "TYPEWRITER","KALEIDOSCOPE","HOURGLASS", "ANCHOR",   "PARACHUTE", "WATERFALL", "CACTUS",
};
static constexpr int kNumWords = (int)(sizeof(kWords) / sizeof(kWords[0]));

enum {
  PHASE_SETUP = 0,
  PHASE_DEAL = 1,
  PHASE_TIMER = 2,
  PHASE_VOTE = 3,
  PHASE_REVEAL = 4,
};

enum : uint8_t {
  ROLE_COMMON = 0,
  ROLE_MASTER = 1,
  ROLE_INSIDER = 2,
};

static uint32_t gRng = 0x494E5349u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x91827364u;
  return gRng;
}

static int gPlayers = 5;  // 4..8
static int gPhase = PHASE_SETUP;
static uint8_t gRoles[8];
static int gMasterIdx = 0;
static int gInsiderIdx = 1;
static int gWordIdx = 0;
static int gDealPlayer = 0;
static bool gRoleVisible = false;

static int32_t gTimerStartMs = 0;
static int32_t gTimerDurationSec = 300;  // 5 minutes
static int32_t gLastSecShown = -1;
static bool gWordGuessed = false;

static void dealGame() {
  for (int i = 0; i < gPlayers; ++i) gRoles[i] = ROLE_COMMON;
  gMasterIdx = (int)(rngNext() % (uint32_t)gPlayers);
  gRoles[gMasterIdx] = ROLE_MASTER;
  do {
    gInsiderIdx = (int)(rngNext() % (uint32_t)gPlayers);
  } while (gInsiderIdx == gMasterIdx);
  gRoles[gInsiderIdx] = ROLE_INSIDER;

  gWordIdx = (int)(rngNext() % (uint32_t)kNumWords);
  gDealPlayer = 0;
  gRoleVisible = false;
  gWordGuessed = false;
  gPhase = PHASE_DEAL;
}

static void startTimer() {
  gTimerStartMs = sys_millis();
  gLastSecShown = gTimerDurationSec;
  gPhase = PHASE_TIMER;
}

static int32_t remainingSec() {
  int32_t elapsed = (sys_millis() - gTimerStartMs) / 1000;
  int32_t rem = gTimerDurationSec - elapsed;
  return rem < 0 ? 0 : rem;
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv, int32_t font = XSLATE_FONT_UI) {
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
  g.cardY = g.bodyTop + 36;
  g.cardH = 310;
  g.actY = g.cardY + g.cardH + 34;
  g.actH = 74;
  g.btnH = 52;
  g.btnY = g.sh - g.margin - g.btnH;
  g.btnW = (g.fullW - 10) / 2;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x494E5349u;
  if (gRng == 0) gRng = 0x51627384u;
  gPhase = PHASE_SETUP;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;

  // Periodic timer tick every 5 seconds on e-ink (or every 1s in final 15s)
  if (gPhase == PHASE_TIMER) {
    int32_t rem = remainingSec();
    if (rem == 0) {
      gWordGuessed = false;
      gPhase = PHASE_REVEAL;
      dirty = true;
    } else if ((rem <= 15 && rem != gLastSecShown) || (gLastSecShown - rem >= 5)) {
      gLastSecShown = rem;
      dirty = true;
    }
  }

  if (input_was_pressed(XSLATE_BTN_LEFT) && gPhase == PHASE_SETUP && gPlayers > 4) {
    gPlayers--;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT) && gPhase == PHASE_SETUP && gPlayers < 8) {
    gPlayers++;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gPhase == PHASE_SETUP) dealGame();
    else if (gPhase == PHASE_DEAL) {
      if (!gRoleVisible) gRoleVisible = true;
      else {
        gRoleVisible = false;
        gDealPlayer++;
        if (gDealPlayer >= gPlayers) startTimer();
      }
    } else if (gPhase == PHASE_TIMER) {
      gWordGuessed = true;
      gPhase = PHASE_VOTE;
    } else if (gPhase == PHASE_VOTE) {
      gPhase = PHASE_REVEAL;
    } else {
      gPhase = PHASE_SETUP;
    }
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Geom gm = computeGeom();
    if (ty >= gm.btnY && ty <= gm.btnY + gm.btnH) {
      if (tx >= gm.margin && tx < gm.margin + gm.btnW) {
        gPhase = PHASE_SETUP;
        dirty = true;
      } else if (tx >= gm.margin + gm.btnW + 10 && tx < gm.margin + gm.fullW) {
        sys_leave();
        return;
      }
    } else if (gPhase == PHASE_SETUP) {
      // Player count - / + inside card
      int32_t midY = gm.cardY + 170;
      if (ty >= midY && ty <= midY + 70) {
        if (tx < gm.sw / 2 && gPlayers > 4) {
          gPlayers--;
          dirty = true;
        } else if (tx >= gm.sw / 2 && gPlayers < 8) {
          gPlayers++;
          dirty = true;
        }
      } else if (ty >= gm.actY && ty <= gm.actY + gm.actH) {
        dealGame();
        dirty = true;
      }
    } else if (ty >= gm.actY && ty <= gm.actY + gm.actH) {
      if (gPhase == PHASE_DEAL) {
        if (!gRoleVisible) gRoleVisible = true;
        else {
          gRoleVisible = false;
          gDealPlayer++;
          if (gDealPlayer >= gPlayers) startTimer();
        }
      } else if (gPhase == PHASE_TIMER) {
        gWordGuessed = true;
        gPhase = PHASE_VOTE;
      } else if (gPhase == PHASE_VOTE) {
        gPhase = PHASE_REVEAL;
      } else {
        gPhase = PHASE_SETUP;
      }
      dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  gfx_clear(0);
  gfx_header_band("INSIDER");

  gfx_rect(gm.margin, gm.cardY, gm.fullW, gm.cardH, 3, 1);

  if (gPhase == PHASE_SETUP) {
    const char* t = "PLAYERS (4 TO 8)";
    int32_t tw = gfx_text_w(XSLATE_FONT_UI, t);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - tw) / 2, gm.cardY + 26, 32, t, 1);

    char num[8];
    x_append_int(num, 0, sizeof(num), gPlayers, 0);
    int32_t nw = gfx_text_w(XSLATE_FONT_HUGE, num);
    gfx_draw_caps_centered(XSLATE_FONT_HUGE, (gm.sw - nw) / 2, gm.cardY + 74, 84, num, 1);

    int32_t bw = (gm.fullW - 48) / 2;
    drawButton(gm.margin + 16, gm.cardY + 180, bw, 60, "- PLAYER", false);
    drawButton(gm.margin + 32 + bw, gm.cardY + 180, bw, 60, "+ PLAYER", false);

    drawButton(gm.margin, gm.actY, gm.fullW, gm.actH, "DEAL SECRET ROLES", true);
  } else if (gPhase == PHASE_DEAL) {
    char hdr[32];
    size_t hp = x_append_str(hdr, 0, sizeof(hdr), "PLAYER ");
    x_append_int(hdr, hp, sizeof(hdr), gDealPlayer + 1, 0);
    int32_t hw = gfx_text_w(XSLATE_FONT_LARGE, hdr);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, (gm.sw - hw) / 2, gm.cardY + 32, 48, hdr, 1);

    if (!gRoleVisible) {
      const char* sub = "PASS DEVICE, THEN TAP BELOW";
      int32_t sw = gfx_text_w(XSLATE_FONT_UI, sub);
      gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - sw) / 2, gm.cardY + 140, 36, sub, 1);
      drawButton(gm.margin, gm.actY, gm.fullW, gm.actH, "SHOW MY ROLE", true);
    } else {
      uint8_t role = gRoles[gDealPlayer];
      const char* rName = (role == ROLE_MASTER) ? "MASTER" : (role == ROLE_INSIDER ? "INSIDER" : "COMMON");
      int32_t rw = gfx_text_w(XSLATE_FONT_HUGE, rName);
      gfx_draw_caps_centered(XSLATE_FONT_HUGE, (gm.sw - rw) / 2, gm.cardY + 100, 84, rName, 1);

      if (role == ROLE_MASTER || role == ROLE_INSIDER) {
        char wline[48];
        size_t wp = x_append_str(wline, 0, sizeof(wline), "SECRET: ");
        x_append_str(wline, wp, sizeof(wline), kWords[gWordIdx]);
        gfx_fill_rect(gm.margin + 20, gm.cardY + 210, gm.fullW - 40, 56, 1);
        int32_t ww = gfx_text_w(XSLATE_FONT_UI, wline);
        gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - ww) / 2, gm.cardY + 210, 56, wline, 0);
      } else {
        const char* hint = "ASK YES/NO QUESTIONS TO GUESS";
        int32_t hiw = gfx_text_w(XSLATE_FONT_TILE, hint);
        gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - hiw) / 2, gm.cardY + 220, 36, hint, 1);
      }

      const char* nextLbl = (gDealPlayer + 1 < gPlayers) ? "HIDE & PASS NEXT" : "HIDE & START TIMER";
      drawButton(gm.margin, gm.actY, gm.fullW, gm.actH, nextLbl, true);
    }
  } else if (gPhase == PHASE_TIMER) {
    char mLbl[32];
    size_t mp = x_append_str(mLbl, 0, sizeof(mLbl), "MASTER IS PLAYER ");
    x_append_int(mLbl, mp, sizeof(mLbl), gMasterIdx + 1, 0);
    int32_t mw = gfx_text_w(XSLATE_FONT_UI, mLbl);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - mw) / 2, gm.cardY + 34, 34, mLbl, 1);

    int32_t rem = remainingSec();
    char clk[16];
    size_t cp = x_append_int(clk, 0, sizeof(clk), rem / 60, 0);
    cp = x_append_str(clk, cp, sizeof(clk), ":");
    x_append_int(clk, cp, sizeof(clk), rem % 60, 2);
    int32_t cw = gfx_text_w(XSLATE_FONT_HUGE, clk);
    gfx_draw_caps_centered(XSLATE_FONT_HUGE, (gm.sw - cw) / 2, gm.cardY + 108, 96, clk, 1);

    const char* sub = "ASK YES/NO QUESTIONS!";
    int32_t sw = gfx_text_w(XSLATE_FONT_TILE, sub);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - sw) / 2, gm.cardY + 236, 30, sub, 1);

    drawButton(gm.margin, gm.actY, gm.fullW, gm.actH, "WORD GUESSED!", true);
  } else if (gPhase == PHASE_VOTE) {
    const char* t = "WORD GUESSED IN TIME!";
    int32_t tw = gfx_text_w(XSLATE_FONT_UI, t);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - tw) / 2, gm.cardY + 46, 36, t, 1);

    const char* t2 = "DISCUSS & VOTE:";
    int32_t t2w = gfx_text_w(XSLATE_FONT_LARGE, t2);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, (gm.sw - t2w) / 2, gm.cardY + 116, 48, t2, 1);

    const char* t3 = "WHO IS THE INSIDER?";
    int32_t t3w = gfx_text_w(XSLATE_FONT_LARGE, t3);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, (gm.sw - t3w) / 2, gm.cardY + 180, 48, t3, 1);

    drawButton(gm.margin, gm.actY, gm.fullW, gm.actH, "REVEAL INSIDER", true);
  } else {
    const char* hdr = gWordGuessed ? "THE INSIDER WAS..." : "TIME UP! EVERYONE LOSES";
    int32_t hw = gfx_text_w(XSLATE_FONT_UI, hdr);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - hw) / 2, gm.cardY + 36, 34, hdr, 1);

    char ins[32];
    size_t ip = x_append_str(ins, 0, sizeof(ins), "PLAYER ");
    x_append_int(ins, ip, sizeof(ins), gInsiderIdx + 1, 0);
    int32_t iw = gfx_text_w(XSLATE_FONT_HUGE, ins);
    gfx_draw_caps_centered(XSLATE_FONT_HUGE, (gm.sw - iw) / 2, gm.cardY + 100, 84, ins, 1);

    char wline[48];
    size_t wp = x_append_str(wline, 0, sizeof(wline), "WORD: ");
    x_append_str(wline, wp, sizeof(wline), kWords[gWordIdx]);
    gfx_fill_rect(gm.margin + 20, gm.cardY + 216, gm.fullW - 40, 56, 1);
    int32_t ww = gfx_text_w(XSLATE_FONT_UI, wline);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - ww) / 2, gm.cardY + 216, 56, wline, 0);

    drawButton(gm.margin, gm.actY, gm.fullW, gm.actH, "PLAY AGAIN", true);
  }

  // Bottom bar
  drawButton(gm.margin, gm.btnY, gm.btnW, gm.btnH, "NEW GAME", false, XSLATE_FONT_TILE);
  drawButton(gm.margin + gm.btnW + 10, gm.btnY, gm.btnW, gm.btnH, "EXIT", false, XSLATE_FONT_TILE);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {}

}  // extern "C"
