#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

struct Category {
  const char* title;
  const char* words[4];
};

struct Puzzle {
  Category cats[4];
};

static const Puzzle kPuzzles[] = {
    {{{"FRUITS", {"APPLE", "MANGO", "PEACH", "PLUM"}},
      {"PLANETS", {"MARS", "VENUS", "SATURN", "EARTH"}},
      {"CHESS PIECES", {"KING", "ROOK", "BISHOP", "KNIGHT"}},
      {"SHADES OF BLUE", {"NAVY", "CYAN", "COBALT", "INDIGO"}}}},
    {{{"CARD SUITS", {"HEART", "SPADE", "CLUB", "DIAMOND"}},
      {"METALS", {"IRON", "GOLD", "SILVER", "COPPER"}},
      {"WEATHER", {"SLEET", "HAIL", "FROST", "MIST"}},
      {"THINGS WITH KEYS", {"PIANO", "MAP", "LOCK", "LAPTOP"}}}},
    {{{"COFFEE DRINKS", {"LATTE", "MOCHA", "ESPRESSO", "LUNGO"}},
      {"BOARD GAMES", {"RISK", "CLUE", "SORRY", "LIFE"}},
      {"OCEAN CREATURES", {"SQUID", "CORAL", "OTTER", "WHALE"}},
      {"TYPES OF CLOUD", {"CIRRUS", "STRATUS", "CUMULUS", "NIMBUS"}}}},
    {{{"KITCHEN TOOLS", {"WHISK", "LADLE", "GRATER", "TONGS"}},
      {"MUSICAL TEMPOS", {"PRESTO", "LARGO", "ADAGIO", "ALLEGRO"}},
      {"GEMSTONES", {"RUBY", "OPAL", "TOPAZ", "GARNET"}},
      {"UNITS OF TIME", {"EPOCH", "ERA", "DECADE", "FORTNIGHT"}}}},
    {{{"TREES", {"CEDAR", "BIRCH", "MAPLE", "WILLOW"}},
      {"PASTA SHAPES", {"PENNE", "ORZO", "FUSILLI", "RIGATONI"}},
      {"DANCES", {"SALSA", "TANGO", "WALTZ", "POLKA"}},
      {"PARTS OF A BOOK", {"SPINE", "COVER", "INDEX", "LEAF"}}}},
    {{{"CITRUS", {"LEMON", "LIME", "POMELO", "YUZU"}},
      {"FABRICS", {"LINEN", "DENIM", "TWEED", "VELVET"}},
      {"GREEK LETTERS", {"ALPHA", "DELTA", "SIGMA", "OMEGA"}},
      {"WORDS BEFORE BOX", {"SAND", "TOOL", "MAIL", "JUKE"}}}},
    {{{"BIRDS OF PREY", {"HAWK", "FALCON", "OSPREY", "EAGLE"}},
      {"CHEESES", {"BRIE", "GOUDA", "CHEDDAR", "FETA"}},
      {"SHAPES", {"PRISM", "CONE", "TORUS", "CUBE"}},
      {"THINGS THAT RING", {"BELL", "PHONE", "ALARM", "EAR"}}}},
    {{{"SPICES", {"CUMIN", "THYME", "CLOVE", "SAFFRON"}},
      {"CURRENCIES", {"EURO", "PESO", "RUPEE", "FRANC"}},
      {"MOUNTAIN RANGES", {"ALPS", "ANDES", "URALS", "ROCKIES"}},
      {"WORDS AFTER FIRE", {"FLY", "WORK", "PLACE", "WALL"}}}},
    {{{"CAMPING GEAR", {"TENT", "TORCH", "CANTEEN", "COMPASS"}},
      {"TYPES OF TEA", {"OOLONG", "MATCHA", "CHAI", "SENCHA"}},
      {"SPORTS BALLS", {"PUCK", "SHUTTLE", "BOCCE", "WALLY"}},
      {"WORDS BEFORE LIGHT", {"FLASH", "MOON", "SPOT", "STAR"}}}},
    {{{"BAKED GOODS", {"SCONE", "BAGEL", "BRIOCHE", "MUFFIN"}},
      {"DOG BREEDS", {"BEAGLE", "CORGI", "HUSKY", "POODLE"}},
      {"RIVERS", {"NILE", "SEINE", "THAMES", "DANUBE"}},
      {"THINGS WITH WINGS", {"PLANE", "MOTH", "STAGE", "ANGEL"}}}},
    {{{"CAR PARTS", {"AXLE", "CLUTCH", "PISTON", "BUMPER"}},
      {"CONSTELLATIONS", {"ORION", "DRACO", "LYRA", "CYGNUS"}},
      {"BERRIES", {"ELDER", "GOOSE", "HOLLY", "JUNIPER"}},
      {"THINGS THAT GROW", {"MOSS", "DEBT", "HAIR", "TRUST"}}}},
    {{{"SCHOOL SUBJECTS", {"CIVICS", "ALGEBRA", "PHYSICS", "BIOLOGY"}},
      {"TYPES OF HAT", {"BERET", "FEDORA", "BEANIE", "BOWLER"}},
      {"SAILING TERMS", {"STERN", "KEEL", "MAST", "RUDDER"}},
      {"WORDS AFTER SUN", {"RISE", "BURN", "DIAL", "FLOWER"}}}},
};

static constexpr int kNumPuzzles = (int)(sizeof(kPuzzles) / sizeof(kPuzzles[0]));

struct SaveData {
  uint32_t magic;
  uint32_t solved;
  uint32_t streak;
  uint32_t nextIdx;
};

static uint32_t gRng = 0x1A2B3C4Du;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x99887766u;
  return gRng;
}

struct Tile {
  uint8_t cat;
  uint8_t wordIdx;
  bool selected;
};

static int gPuzzleIdx = 0;
static Tile gTiles[16];
static int gTileCount = 16;
static uint8_t gSolvedOrder[4];
static int gSolvedCount = 0;
static int gMistakesLeft = 4;
static int gGameOver = 0;  // 0 playing, 1 win, 2 loss
static int gCursor = 0;
static char gBanner[64] = "SELECT 4 RELATED WORDS";
static SaveData gSave = {0x434F4E4Eu, 0, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x434F4E4Eu) {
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

static void shuffleTiles() {
  for (int i = gTileCount - 1; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    Tile tmp = gTiles[i];
    gTiles[i] = gTiles[j];
    gTiles[j] = tmp;
  }
}

static void startPuzzle(int idx) {
  gPuzzleIdx = idx % kNumPuzzles;
  gTileCount = 0;
  for (int c = 0; c < 4; ++c) {
    for (int w = 0; w < 4; ++w) {
      gTiles[gTileCount++] = {(uint8_t)c, (uint8_t)w, false};
    }
  }
  shuffleTiles();
  gSolvedCount = 0;
  gMistakesLeft = 4;
  gGameOver = 0;
  gCursor = 0;
  setBanner("SELECT 4 RELATED WORDS");
}

static int selectedCount() {
  int n = 0;
  for (int i = 0; i < gTileCount; ++i)
    if (gTiles[i].selected) n++;
  return n;
}

static void clearSelection() {
  for (int i = 0; i < gTileCount; ++i) gTiles[i].selected = false;
}

static void toggleTile(int idx) {
  if (gGameOver || idx < 0 || idx >= gTileCount) return;
  gCursor = idx;
  if (gTiles[idx].selected) {
    gTiles[idx].selected = false;
  } else if (selectedCount() < 4) {
    gTiles[idx].selected = true;
  }
}

static void submitSelection() {
  if (gGameOver) return;
  if (selectedCount() != 4) {
    setBanner("PICK EXACTLY 4 WORDS");
    return;
  }

  int counts[4] = {0, 0, 0, 0};
  for (int i = 0; i < gTileCount; ++i) {
    if (gTiles[i].selected) counts[gTiles[i].cat]++;
  }

  int matchedCat = -1;
  bool oneAway = false;
  for (int c = 0; c < 4; ++c) {
    if (counts[c] == 4) matchedCat = c;
    if (counts[c] == 3) oneAway = true;
  }

  if (matchedCat >= 0) {
    gSolvedOrder[gSolvedCount++] = (uint8_t)matchedCat;
    int dst = 0;
    for (int i = 0; i < gTileCount; ++i) {
      if (gTiles[i].cat != matchedCat) {
        gTiles[dst++] = gTiles[i];
      }
    }
    gTileCount = dst;
    if (gCursor >= gTileCount && gTileCount > 0) gCursor = gTileCount - 1;

    if (gSolvedCount == 4) {
      gGameOver = 1;
      gSave.solved++;
      gSave.streak++;
      gSave.nextIdx = (uint32_t)((gPuzzleIdx + 1) % kNumPuzzles);
      saveStats();
      setBanner("PERFECT! ALL 4 GROUPS FOUND");
    } else {
      setBanner(kPuzzles[gPuzzleIdx].cats[matchedCat].title);
    }
  } else {
    gMistakesLeft--;
    clearSelection();
    if (gMistakesLeft <= 0) {
      // Reveal remaining categories
      for (int c = 0; c < 4; ++c) {
        bool already = false;
        for (int s = 0; s < gSolvedCount; ++s)
          if (gSolvedOrder[s] == c) already = true;
        if (!already) gSolvedOrder[gSolvedCount++] = (uint8_t)c;
      }
      gTileCount = 0;
      gGameOver = 2;
      gSave.streak = 0;
      gSave.nextIdx = (uint32_t)((gPuzzleIdx + 1) % kNumPuzzles);
      saveStats();
      setBanner("OUT OF MISTAKES - ANSWERS SHOWN");
    } else {
      setBanner(oneAway ? "ONE AWAY! TRY AGAIN" : "NOT A GROUP - TRY AGAIN");
    }
  }
}

struct Layout {
  int32_t sw, sh, margin, bodyTop;
  int32_t gridTop, rowH, tileW, gap;
  int32_t btnY, btnH, btnW;
};

static Layout computeLayout() {
  Layout l;
  l.sw = gfx_screen_w();
  l.sh = gfx_screen_h();
  l.margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  l.bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  l.btnH = 52;
  l.btnY = l.sh - l.margin - l.btnH;
  l.btnW = (l.sw - 2 * l.margin - 24) / 4;
  l.gap = 8;
  l.gridTop = l.bodyTop + 74;
  int32_t availH = l.btnY - l.gridTop - 44;
  l.rowH = x_min(110, (availH - 3 * l.gap) / 4);
  l.tileW = (l.sw - 2 * l.margin - 3 * l.gap) / 4;
  return l;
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

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0xA1B2C3D4u;
  if (gRng == 0) gRng = 0x77665544u;
  loadStats();
  startPuzzle((int)gSave.nextIdx);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (!gGameOver && gTileCount > 0) {
    if (input_was_pressed(XSLATE_BTN_LEFT)) {
      gCursor = (gCursor + gTileCount - 1) % gTileCount;
      dirty = true;
    }
    if (input_was_pressed(XSLATE_BTN_RIGHT)) {
      gCursor = (gCursor + 1) % gTileCount;
      dirty = true;
    }
    if (input_was_pressed(XSLATE_BTN_UP)) {
      gCursor = (gCursor + gTileCount - 4) % gTileCount;
      dirty = true;
    }
    if (input_was_pressed(XSLATE_BTN_DOWN)) {
      gCursor = (gCursor + 4) % gTileCount;
      dirty = true;
    }
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gGameOver)
      startPuzzle(gPuzzleIdx + 1);
    else if (selectedCount() == 4)
      submitSelection();
    else
      toggleTile(gCursor);
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Layout l = computeLayout();
    if (ty >= l.btnY && ty <= l.btnY + l.btnH) {
      int32_t bx = l.margin;
      for (int i = 0; i < 4; ++i) {
        if (tx >= bx && tx < bx + l.btnW) {
          if (i == 0) {
            if (gGameOver)
              startPuzzle(gPuzzleIdx + 1);
            else
              submitSelection();
            dirty = true;
          } else if (i == 1) {
            shuffleTiles();
            dirty = true;
          } else if (i == 2) {
            if (gGameOver)
              startPuzzle(gPuzzleIdx + 1);
            else
              clearSelection();
            dirty = true;
          } else if (i == 3) {
            sys_leave();
            return;
          }
          break;
        }
        bx += l.btnW + 8;
      }
    } else if (!gGameOver) {
      int32_t y0 = l.gridTop + gSolvedCount * (l.rowH + l.gap);
      if (ty >= y0 && tx >= l.margin && tx <= l.sw - l.margin) {
        int row = (ty - y0) / (l.rowH + l.gap);
        int col = (tx - l.margin) / (l.tileW + l.gap);
        int idx = row * 4 + col;
        if (row >= 0 && col >= 0 && col < 4 && idx < gTileCount) {
          toggleTile(idx);
          dirty = true;
        }
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Layout l = computeLayout();
  gfx_clear(0);
  char hdr[32];
  size_t hp = 0;
  hp = x_append_str(hdr, hp, sizeof(hdr), "CONNECTIONS #");
  hp = x_append_int(hdr, hp, sizeof(hdr), gPuzzleIdx + 1, 0);
  gfx_header_band(hdr);

  int32_t bw = gfx_text_w(XSLATE_FONT_UI, gBanner);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (l.sw - bw) / 2, l.bodyTop + 8, 28, gBanner, 1);

  // Mistakes dots + streak
  char sub[48];
  size_t sp = 0;
  sp = x_append_str(sub, sp, sizeof(sub), "MISTAKES LEFT: ");
  sp = x_append_int(sub, sp, sizeof(sub), gMistakesLeft, 0);
  sp = x_append_str(sub, sp, sizeof(sub), "   STREAK: ");
  sp = x_append_int(sub, sp, sizeof(sub), (int32_t)gSave.streak, 0);
  int32_t sw = gfx_text_w(XSLATE_FONT_TILE, sub);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (l.sw - sw) / 2, l.bodyTop + 40, 22, sub, 1);

  const Puzzle& pz = kPuzzles[gPuzzleIdx];
  int32_t fullW = l.sw - 2 * l.margin;

  // Solved category banners
  for (int s = 0; s < gSolvedCount; ++s) {
    int cat = gSolvedOrder[s];
    int32_t y = l.gridTop + s * (l.rowH + l.gap);
    gfx_fill_rect(l.margin, y, fullW, l.rowH, 1);

    const char* title = pz.cats[cat].title;
    int32_t tw = gfx_text_w(XSLATE_FONT_UI, title);
    gfx_draw_caps_centered(XSLATE_FONT_UI, l.margin + (fullW - tw) / 2, y + 6, l.rowH / 2 - 4, title, 0);

    char wordsLine[96];
    size_t wp = 0;
    for (int w = 0; w < 4; ++w) {
      if (w > 0) wp = x_append_str(wordsLine, wp, sizeof(wordsLine), ", ");
      wp = x_append_str(wordsLine, wp, sizeof(wordsLine), pz.cats[cat].words[w]);
    }
    int32_t ww = gfx_text_w(XSLATE_FONT_TILE, wordsLine);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, l.margin + (fullW - ww) / 2, y + l.rowH / 2, l.rowH / 2 - 6, wordsLine, 0);
  }

  // Remaining word tiles
  int32_t y0 = l.gridTop + gSolvedCount * (l.rowH + l.gap);
  for (int i = 0; i < gTileCount; ++i) {
    int row = i / 4;
    int col = i % 4;
    int32_t x = l.margin + col * (l.tileW + l.gap);
    int32_t y = y0 + row * (l.rowH + l.gap);
    bool sel = gTiles[i].selected;
    if (sel) {
      gfx_fill_rect(x, y, l.tileW, l.rowH, 1);
    } else {
      gfx_fill_rect(x, y, l.tileW, l.rowH, 0);
      gfx_rect(x, y, l.tileW, l.rowH, (i == gCursor) ? 3 : 2, 1);
    }
    const char* word = pz.cats[gTiles[i].cat].words[gTiles[i].wordIdx];
    int32_t ww = gfx_text_w(XSLATE_FONT_TILE, word);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, x + (l.tileW - ww) / 2, y, l.rowH, word, sel ? 0 : 1);
  }

  // Bottom bar: [SUBMIT/NEXT] [SHUFFLE] [CLEAR] [EXIT]
  int32_t bx = l.margin;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gGameOver ? "NEXT" : "SUBMIT", selectedCount() == 4 || gGameOver != 0);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "SHUFFLE", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "CLEAR", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
