#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int kNumDecks = 6;
static constexpr int kWordsPerDeck = 12;
static const char* kDeckNames[kNumDecks] = {"ANIMALS", "MOVIES", "FOOD", "PLACES", "ACTIONS", "OBJECTS"};

static const char* kDecks[kNumDecks][kWordsPerDeck] = {
    {"PENGUIN", "GIRAFFE", "OCTOPUS", "KANGAROO", "FLAMINGO", "CHAMELEON",
     "HEDGEHOG", "DOLPHIN", "ELEPHANT", "CHEETAH", "PLATYPUS", "PEACOCK"},
    {"TITANIC", "INCEPTION", "JURASSIC", "AVATAR", "GLADIATOR", "MATRIX",
     "FROZEN", "JAWS", "ROCKY", "ALADDIN", "SHREK", "INTERSTELLAR"},
    {"SUSHI", "LASAGNA", "CROISSANT", "AVOCADO", "PANCAKE", "TIRAMISU",
     "BURRITO", "PRETZEL", "RAMEN", "WAFFLE", "POPCORN", "CHURRO"},
    {"PYRAMIDS", "TOKYO", "PARIS", "ANTARCTICA", "AMAZON", "EVEREST",
     "VENICE", "HAWAII", "SAHARA", "LONDON", "ICELAND", "MARS"},
    {"JUGGLING", "SURFING", "SNORING", "WHISTLING", "SKATING", "CLIMBING",
     "DANCING", "FISHING", "COOKING", "BOWLING", "SWIMMING", "PAINTING"},
    {"UMBRELLA", "COMPASS", "TELESCOPE", "GUITAR", "BACKPACK", "BICYCLE",
     "LANTERN", "HAMMOCK", "ANCHOR", "TOASTER", "CAMERA", "VIOLIN"},
};

enum {
  STATE_MENU = 0,
  STATE_PLAY = 1,
  STATE_DONE = 2,
};

struct SaveData {
  uint32_t magic;
  uint32_t bestScore;
};

static uint32_t gRng = 0x464F5245u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x65748392u;
  return gRng;
}

static int gState = STATE_MENU;
static int gDeckIdx = 0;
static uint8_t gOrder[kWordsPerDeck];
static int gWordPos = 0;
static int gScore = 0;
static int gPassed = 0;
static int32_t gStartMs = 0;
static int32_t gLastSec = -1;
static SaveData gSave = {0x464F5245u, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x464F5245u) {
    gSave = tmp;
  }
}

static int32_t remSec() {
  int32_t rem = 60 - (sys_millis() - gStartMs) / 1000;
  return rem < 0 ? 0 : rem;
}

static void startDeck(int d) {
  gDeckIdx = d;
  for (int i = 0; i < kWordsPerDeck; ++i) gOrder[i] = (uint8_t)i;
  for (int i = kWordsPerDeck - 1; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    uint8_t t = gOrder[i];
    gOrder[i] = gOrder[j];
    gOrder[j] = t;
  }
  gWordPos = 0;
  gScore = 0;
  gPassed = 0;
  gStartMs = sys_millis();
  gLastSec = 60;
  gState = STATE_PLAY;
}

static void finishRound() {
  gState = STATE_DONE;
  if ((uint32_t)gScore > gSave.bestScore) {
    gSave.bestScore = (uint32_t)gScore;
    saveStats();
  }
}

static void advanceCard(bool correct) {
  if (correct) gScore++;
  else gPassed++;
  gWordPos++;
  if (gWordPos >= kWordsPerDeck) {
    finishRound();
  }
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

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x464F5245u;
  if (gRng == 0) gRng = 0x718293A4u;
  loadStats();
  gState = STATE_MENU;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gState == STATE_MENU) {
      sys_leave();
      return;
    }
    gState = STATE_MENU;
    sys_request_update();
    return;
  }

  bool dirty = false;
  if (gState == STATE_PLAY) {
    int32_t r = remSec();
    if (r == 0) {
      finishRound();
      dirty = true;
    } else if (gLastSec - r >= 5 || (r <= 10 && r != gLastSec)) {
      gLastSec = r;
      dirty = true;
    }
    if (input_was_pressed(XSLATE_BTN_UP) || input_was_pressed(XSLATE_BTN_CONFIRM)) {
      advanceCard(true);
      dirty = true;
    }
    if (input_was_pressed(XSLATE_BTN_DOWN)) {
      advanceCard(false);
      dirty = true;
    }
  } else if (gState == STATE_DONE && input_was_pressed(XSLATE_BTN_CONFIRM)) {
    gState = STATE_MENU;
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

    if (ty >= btnY && ty <= btnY + btnH) {
      if (gState == STATE_MENU) {
        sys_leave();
        return;
      } else {
        gState = STATE_MENU;
        dirty = true;
      }
    } else if (gState == STATE_MENU) {
      int32_t top = bodyTop + 72;
      int32_t colW = (fullW - 12) / 2;
      int32_t rowH = 110;
      int row = (ty - top) / (rowH + 12);
      int col = (tx - margin) / (colW + 12);
      int idx = row * 2 + col;
      if (row >= 0 && row < 3 && col >= 0 && col < 2 && idx < kNumDecks) {
        startDeck(idx);
        dirty = true;
      }
    } else if (gState == STATE_PLAY) {
      int32_t actY = btnY - 120;
      if (ty >= actY && ty < btnY - 12) {
        if (tx < sw / 2) advanceCard(false);
        else advanceCard(true);
        dirty = true;
      }
    } else {
      startDeck(gDeckIdx);
      dirty = true;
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
  gfx_header_band("FOREHEAD");

  if (gState == STATE_MENU) {
    char sub[64];
    size_t sp = x_append_str(sub, 0, sizeof(sub), "PICK A DECK (60 SEC)   BEST: ");
    x_append_int(sub, sp, sizeof(sub), (int32_t)gSave.bestScore, 0);
    int32_t sw2 = gfx_text_w(XSLATE_FONT_UI, sub);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - sw2) / 2, bodyTop + 16, 30, sub, 1);

    int32_t top = bodyTop + 72;
    int32_t colW = (fullW - 12) / 2;
    int32_t rowH = 110;
    for (int i = 0; i < kNumDecks; ++i) {
      int row = i / 2;
      int col = i % 2;
      drawButton(margin + col * (colW + 12), top + row * (rowH + 12), colW, rowH, kDeckNames[i], false, XSLATE_FONT_LARGE);
    }
    drawButton(margin, btnY, fullW, btnH, "EXIT", false);
  } else if (gState == STATE_PLAY) {
    char hdr[64];
    size_t hp = x_append_str(hdr, 0, sizeof(hdr), kDeckNames[gDeckIdx]);
    hp = x_append_str(hdr, hp, sizeof(hdr), "   TIME: ");
    hp = x_append_int(hdr, hp, sizeof(hdr), remSec(), 0);
    hp = x_append_str(hdr, hp, sizeof(hdr), "S   SCORE: ");
    x_append_int(hdr, hp, sizeof(hdr), gScore, 0);
    int32_t hw = gfx_text_w(XSLATE_FONT_UI, hdr);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - hw) / 2, bodyTop + 12, 30, hdr, 1);

    // Huge Word Card
    int32_t cardY = bodyTop + 68;
    int32_t cardH = btnY - cardY - 146;
    gfx_rect(margin, cardY, fullW, cardH, 4, 1);
    const char* word = kDecks[gDeckIdx][gOrder[gWordPos]];
    int32_t ww = gfx_text_w(XSLATE_FONT_HUGE, word);
    int32_t font = (ww > fullW - 24) ? XSLATE_FONT_LARGE : XSLATE_FONT_HUGE;
    ww = gfx_text_w(font, word);
    gfx_draw_caps_centered(font, margin + (fullW - ww) / 2, cardY, cardH, word, 1);

    int32_t halfW = (fullW - 12) / 2;
    int32_t actY = btnY - 120;
    drawButton(margin, actY, halfW, 96, "PASS", false, XSLATE_FONT_LARGE);
    drawButton(margin + halfW + 12, actY, halfW, 96, "CORRECT +1", true, XSLATE_FONT_LARGE);

    drawButton(margin, btnY, fullW, btnH, "DECKS", false);
  } else {
    gfx_rect(margin, bodyTop + 48, fullW, 280, 3, 1);
    const char* t = "TIME UP!";
    int32_t tw = gfx_text_w(XSLATE_FONT_LARGE, t);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, (sw - tw) / 2, bodyTop + 80, 48, t, 1);

    char sc[32];
    x_append_int(sc, 0, sizeof(sc), gScore, 0);
    int32_t scw = gfx_text_w(XSLATE_FONT_HUGE, sc);
    gfx_draw_caps_centered(XSLATE_FONT_HUGE, (sw - scw) / 2, bodyTop + 148, 84, sc, 1);

    char sub[64];
    size_t sp = x_append_str(sub, 0, sizeof(sub), "PASSED: ");
    sp = x_append_int(sub, sp, sizeof(sub), gPassed, 0);
    sp = x_append_str(sub, sp, sizeof(sub), "   BEST: ");
    x_append_int(sub, sp, sizeof(sub), (int32_t)gSave.bestScore, 0);
    int32_t subw = gfx_text_w(XSLATE_FONT_UI, sub);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - subw) / 2, bodyTop + 258, 32, sub, 1);

    drawButton(margin, bodyTop + 360, fullW, 74, "PLAY SAME DECK AGAIN", true);
    drawButton(margin, btnY, fullW, btnH, "BACK TO DECKS", false);
  }

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
