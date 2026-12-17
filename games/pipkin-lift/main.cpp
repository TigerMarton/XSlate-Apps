// Pipkin Lift — standalone WebAssembly (.xapp) edition for XSlate.
// Freestanding C++17 (no libc/STL) compiling to a ~16 KB .wasm module.
#include "xslate_api.h"
#include "xslate_fmt.h"

namespace {

constexpr int kMaxFloors = 7;
constexpr int kMaxCapacity = 4;
constexpr int kMaxWaitingPerFloor = 3;
constexpr int kMaxStrikes = 3;
constexpr int kSpeciesCount = 6;
constexpr int kHighScoreCount = 5;
constexpr int kSpriteSize = 9;
constexpr int kTitleMenuCount = 5;
constexpr uint32_t kDeepCleanEvery = 40;

enum PlayMode : uint8_t { MODE_TURN_BASED = 0, MODE_REAL_TIME = 1 };
enum Page : uint8_t { PAGE_TITLE, PAGE_PLAYING, PAGE_PAUSED, PAGE_CAST, PAGE_HELP, PAGE_SCORES, PAGE_WIN, PAGE_OVER };

struct Species {
  const char* name;
  const char* role;
  const char* desc1;
  const char* desc2;
  int points;
  int patiencePct;
  int weight;
  bool speedBonus;
  const char* frames[2][kSpriteSize];
};

static const Species kSpecies[kSpeciesCount] = {
    {"PIP", "REGULAR", "BOUNCY SPRING-ANTENNA BUDDY", "WITH SHINY EYES.", 100, 100, 22, false,
     {{"...33....", "....3....", "..33333..", ".3111113.", ".3130313.", ".3111113.", "..32223..", "..3.3.3..",
       "........."},
      {"....33...", "....3....", ".........", "..33333..", ".3111113.", ".3130313.", ".3122213.", "..3...3..",
       "........."}}},
    {"LOPPY", "REGULAR", "CHUBBY LOP-EARED BUNNY-CAT", "WITH A TWITCHY SNOUT.", 100, 100, 22, false,
     {{".........", ".33...33.", "323333323", "321111123", ".3131313.", ".3113113.", "..31113..", "..33.33..",
       "........."},
      {".........", ".........", ".3333333.", "321111123", "321313123", ".3113113.", "..32223..", ".33...33.",
       "........."}}},
    {"SPROUT", "REGULAR", "SQUISHY JELLY-DROP WITH A", "TWIN-LEAF SPROUT.", 100, 105, 22, false,
     {{"..3.3....", "...3.....", "..33333..", ".3011113.", ".3031313.", ".3113113.", "311222113", ".3333333.",
       "........."},
      {"...3.3...", "....3....", ".........", "..33333..", ".3011113.", ".3031313.", "311131113", ".3333333.",
       "........."}}},
    {"DOZY", "COZY (+WAIT)", "SLEEPY BEAR-POTATO IN A", "NIGHTCAP. EXTRA PATIENT!", 120, 145, 14, false,
     {{"...3333..", "..3222230", ".3333333.", ".3111113.", ".3231323.", ".3111113.", "..32223..", "..33.33..",
       "........."},
      {"....333..", "...322230", ".3333333.", ".3111113.", ".3231323.", ".3112113.", "..32223..", "..3...3..",
       "........."}}},
    {"SIR PUFF", "VIP (2X PTS)", "DAPPER PUFFBALL IN TOP HAT", "AND MONOCLE. DOUBLE POINTS!", 200, 95, 10, false,
     {{"..33333..", "..32223..", ".3333333.", ".3000003.", ".3030303.", ".3033303.", "..31113..", "..33.33..",
       "........."},
      {"..33333..", "..32223..", ".3333333.", ".3000003.", ".3030303.", ".3033303.", "..32223..", "...3.3...",
       "........."}}},
    {"ZIPPY", "RUSH (+50)", "CAFFEINATED FUZZBALL! LOW", "PATIENCE, BIG SPEED BONUS.", 160, 72, 10, true,
     {{".3.....3.", "..3.3.3..", ".3333333.", ".3203023.", ".3231323.", "..32223..", "..3.3.3..", ".........",
       "........."},
      {".........", ".3.3.3.3.", ".3333333.", ".3203023.", ".3231323.", "..32223..", ".3.....3.", ".........",
       "........."}}},
};

struct Rider {
  uint8_t dest;
  uint8_t species;
  uint8_t waitRatioPct;
};

struct WaitingPipkin {
  uint8_t dest;
  uint8_t species;
  int32_t patience;
  int32_t maxPatience;
};

struct SaveBlob {
  uint32_t magic;
  uint8_t mode;
  uint8_t pad[3];
  int32_t scores[kHighScoreCount];
  int32_t levels[kHighScoreCount];
};

static constexpr uint32_t kSaveMagic = 0x504B4C32u;

struct Rect {
  int32_t x, y, w, h;
  bool contains(int32_t px, int32_t py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

struct PlayLayout {
  int32_t hudY, hudH, towerTop, towerH, floorH;
  int32_t leftX, leftW, shaftX, shaftW, lobbyX, lobbyW, stopsX, stopsW;
  int32_t railY, railH;
  Rect btnUp, btnDoors, btnDown, btnPause;
  int32_t floorY(int f, int nFloors) const { return towerTop + ((nFloors - 1) - f) * floorH; }
};

// Game state
static Page g_page = PAGE_TITLE;
static Page g_returnPage = PAGE_TITLE;
static PlayMode g_mode = MODE_TURN_BASED;
static int g_menuCursor = 0;
static int g_castIdx = 0;
static bool g_newRecord = false;
static bool g_deepClean = true;
static uint32_t g_lastTickMs = 0;
static uint32_t g_refreshCount = 0;

static uint32_t g_rng = 0x5A17BEEFu;
static int g_level = 1;
static int g_numFloors = 5;
static int32_t g_score = 0;
static int g_delivered = 0;
static int g_target = 9;
static int g_strikes = 0;
static int g_combo = 0;
static int g_animFrame = 0;
static int g_cabFloor = 0;
static bool g_doorsOpen = false;
static Rider g_cab[kMaxCapacity];
static int g_cabCount = 0;
static WaitingPipkin g_waiting[kMaxFloors][kMaxWaitingPerFloor];
static int g_waitingCount[kMaxFloors];
static int32_t g_spawnCountdown = 2;
static int g_noticeFloor = -1;
static char g_noticeText[16];
static int32_t g_noticeRem = 0;

static SaveBlob g_save;

static int floorsForLevel(int lvl) { return lvl <= 2 ? 5 : (lvl <= 4 ? 6 : 7); }
static int targetForLevel(int lvl) { return 6 + lvl * 3; }
static int comboMult(int c) { return c <= 1 ? 1 : x_min(4, 1 + (c - 1) / 2); }

static uint32_t nextRand() {
  uint32_t x = g_rng ? g_rng : 0x5A17BEEFu;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static int randRange(int bound) { return bound > 1 ? (int)(nextRand() % (uint32_t)bound) : 0; }

static uint8_t pickSpecies() {
  int total = 0;
  for (int i = 0; i < kSpeciesCount; ++i) total += kSpecies[i].weight;
  int r = randRange(total);
  for (int i = 0; i < kSpeciesCount; ++i) {
    r -= kSpecies[i].weight;
    if (r < 0) return (uint8_t)i;
  }
  return 0;
}

static void initDefaultSave() {
  g_save.magic = kSaveMagic;
  g_save.mode = MODE_TURN_BASED;
  static const int32_t kDefS[kHighScoreCount] = {2600, 1900, 1300, 850, 450};
  static const int32_t kDefL[kHighScoreCount] = {3, 2, 2, 1, 1};
  for (int i = 0; i < kHighScoreCount; ++i) {
    g_save.scores[i] = kDefS[i];
    g_save.levels[i] = kDefL[i];
  }
}

static void loadSave() {
  initDefaultSave();
  SaveBlob tmp;
  if (fs_read("save.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    g_save = tmp;
    g_mode = (g_save.mode == MODE_REAL_TIME) ? MODE_REAL_TIME : MODE_TURN_BASED;
  }
}

static void writeSave() {
  g_save.magic = kSaveMagic;
  g_save.mode = (uint8_t)g_mode;
  fs_write("save.bin", &g_save, (int32_t)sizeof(g_save));
}

static void recordHighScore() {
  g_newRecord = false;
  if (g_score <= 0) return;
  for (int i = 0; i < kHighScoreCount; ++i) {
    if (g_score > g_save.scores[i]) {
      for (int j = kHighScoreCount - 1; j > i; --j) {
        g_save.scores[j] = g_save.scores[j - 1];
        g_save.levels[j] = g_save.levels[j - 1];
      }
      g_save.scores[i] = g_score;
      g_save.levels[i] = g_level;
      g_newRecord = true;
      writeSave();
      return;
    }
  }
}

static int totalWaiting() {
  int n = 0;
  for (int f = 0; f < g_numFloors; ++f) n += g_waitingCount[f];
  return n;
}

static int ridersForFloor(int f) {
  int n = 0;
  for (int i = 0; i < g_cabCount; ++i)
    if (g_cab[i].dest == f) ++n;
  return n;
}

static bool needsStopAt(int f) { return ridersForFloor(f) > 0 || (g_waitingCount[f] > 0 && g_cabCount < kMaxCapacity); }

static void spawnPassenger() {
  int open[kMaxFloors];
  int cnt = 0;
  for (int f = 0; f < g_numFloors; ++f)
    if (g_waitingCount[f] < kMaxWaitingPerFloor) open[cnt++] = f;
  if (cnt == 0) return;
  int origin = open[randRange(cnt)];
  int dest = origin;
  while (dest == origin) dest = randRange(g_numFloors);
  uint8_t sp = pickSpecies();
  int32_t maxP = 1;
  if (g_mode == MODE_REAL_TIME) {
    int32_t baseMs = x_max(18000, 30000 - g_level * 1500);
    maxP = x_max(5000, (baseMs * kSpecies[sp].patiencePct) / 100);
  } else {
    int32_t baseT = x_max(8, 15 - g_level);
    maxP = x_max(5, (baseT * kSpecies[sp].patiencePct + 50) / 100);
  }
  WaitingPipkin& w = g_waiting[origin][g_waitingCount[origin]++];
  w.dest = (uint8_t)dest;
  w.species = sp;
  w.patience = maxP;
  w.maxPatience = maxP;
}

static void initLevel(int lvl) {
  g_level = lvl;
  g_numFloors = floorsForLevel(lvl);
  g_delivered = 0;
  g_target = targetForLevel(lvl);
  g_cabFloor = 0;
  g_doorsOpen = false;
  g_cabCount = 0;
  g_animFrame = 0;
  for (int f = 0; f < kMaxFloors; ++f) g_waitingCount[f] = 0;
  g_spawnCountdown = (g_mode == MODE_REAL_TIME) ? 2000 : 2;
  g_noticeFloor = -1;
  g_noticeText[0] = '\0';
  g_noticeRem = 0;
  spawnPassenger();
  spawnPassenger();
}

static void startNewGame() {
  g_rng = (uint32_t)sys_seed();
  if (!g_rng) g_rng = 0x5A17BEEFu;
  g_score = 0;
  g_strikes = 0;
  g_combo = 0;
  g_newRecord = false;
  initLevel(1);
  g_page = PAGE_PLAYING;
  g_lastTickMs = (uint32_t)sys_millis();
  g_deepClean = true;
  sys_prevent_sleep(g_mode == MODE_REAL_TIME ? 1 : 0);
  sys_request_update();
}

static void setNoticeInt(int floor, const char* prefix, int32_t val) {
  g_noticeFloor = floor;
  size_t p = x_append_str(g_noticeText, 0, sizeof(g_noticeText), prefix);
  x_append_int(g_noticeText, p, sizeof(g_noticeText), val, 1);
  g_noticeRem = (g_mode == MODE_REAL_TIME) ? 2000 : 2;
}

static bool processExchange() {
  int dropped = 0;
  int32_t ptsSum = 0;
  int kept = 0;
  for (int i = 0; i < g_cabCount; ++i) {
    if (g_cab[i].dest == g_cabFloor) {
      ++dropped;
      ++g_delivered;
      ++g_combo;
      const Species& sp = kSpecies[g_cab[i].species];
      int bonus = (sp.speedBonus && g_cab[i].waitRatioPct > 50) ? 50 : 0;
      int32_t pts = (sp.points + bonus) * comboMult(g_combo);
      g_score += pts;
      ptsSum += pts;
    } else {
      g_cab[kept++] = g_cab[i];
    }
  }
  g_cabCount = kept;

  if (dropped > 0) {
    setNoticeInt(g_cabFloor, "+", ptsSum);
    if (g_delivered >= g_target) {
      g_score += 300 * g_level;
      g_page = PAGE_WIN;
      g_deepClean = true;
      sys_prevent_sleep(0);
      return true;
    }
  }

  while (g_waitingCount[g_cabFloor] > 0 && g_cabCount < kMaxCapacity) {
    WaitingPipkin next = g_waiting[g_cabFloor][0];
    for (int i = 1; i < g_waitingCount[g_cabFloor]; ++i) g_waiting[g_cabFloor][i - 1] = g_waiting[g_cabFloor][i];
    --g_waitingCount[g_cabFloor];
    Rider& r = g_cab[g_cabCount++];
    r.dest = next.dest;
    r.species = next.species;
    r.waitRatioPct = (uint8_t)x_clamp((next.patience * 100) / x_max(1, next.maxPatience), 0, 100);
  }
  return false;
}

static void stepSimulation(int32_t delta) {
  if (g_page != PAGE_PLAYING) return;
  if (g_noticeRem > 0) {
    g_noticeRem -= delta;
    if (g_noticeRem <= 0) {
      g_noticeRem = 0;
      g_noticeFloor = -1;
      g_noticeText[0] = '\0';
    }
  }

  for (int f = 0; f < g_numFloors; ++f) {
    int out = 0;
    for (int i = 0; i < g_waitingCount[f]; ++i) {
      g_waiting[f][i].patience -= delta;
      if (g_waiting[f][i].patience <= 0) {
        ++g_strikes;
        g_combo = 0;
        g_noticeFloor = f;
        x_append_str(g_noticeText, 0, sizeof(g_noticeText), "MISS!");
        g_noticeRem = (g_mode == MODE_REAL_TIME) ? 2000 : 2;
      } else {
        g_waiting[f][out++] = g_waiting[f][i];
      }
    }
    g_waitingCount[f] = out;
    if (g_strikes >= kMaxStrikes) {
      recordHighScore();
      g_page = PAGE_OVER;
      g_deepClean = true;
      sys_prevent_sleep(0);
      return;
    }
  }

  g_spawnCountdown -= delta;
  if (g_spawnCountdown <= 0 || (totalWaiting() == 0 && g_cabCount == 0)) {
    spawnPassenger();
    if (g_mode == MODE_REAL_TIME) {
      g_spawnCountdown = x_max(3000, 5500 - g_level * 350) + randRange(1500);
    } else {
      g_spawnCountdown = (g_level >= 4 ? 1 : 2) + randRange(2);
    }
  }
}

static void toggleDoors() {
  if (g_page != PAGE_PLAYING) return;
  g_doorsOpen = !g_doorsOpen;
  if (g_doorsOpen) {
    if (!processExchange() && g_mode == MODE_TURN_BASED) {
      stepSimulation(1);
    }
  }
  sys_request_update();
}

static void dispatchToFloor(int target) {
  if (g_page != PAGE_PLAYING || target < 0 || target >= g_numFloors) return;
  if (target == g_cabFloor) {
    toggleDoors();
    return;
  }
  g_doorsOpen = false;
  g_cabFloor = target;
  if (g_mode == MODE_TURN_BASED) stepSimulation(1);
  sys_request_update();
}

// ---- Drawing Helpers -------------------------------------------------------

static inline bool shadePixel(char shade, int32_t px, int32_t py) {
  if (shade == '3') return true;
  if (shade == '2') return ((px + py) & 1) == 0;
  if (shade == '1') return ((px & 1) == 0) && ((py & 1) == 0);
  return false;
}

static void drawTinyArrow(int32_t cx, int32_t cy, int32_t halfW, bool up, int32_t black) {
  for (int32_t row = 0; row <= halfW; ++row) {
    int32_t y = up ? (cy - halfW + row) : (cy + halfW - row);
    gfx_fill_rect(cx - row, y, row * 2 + 1, 1, black);
  }
}

static void drawLeftArrow(int32_t tipX, int32_t cy, int32_t halfH, int32_t black) {
  for (int32_t col = 0; col <= halfH; ++col) {
    gfx_fill_rect(tipX + col, cy - col, 1, col * 2 + 1, black);
  }
}

static void drawPipkin(int spIdx, int32_t x, int32_t y, int frameIdx, int32_t scale, bool grumpy) {
  const Species& sp = kSpecies[x_clamp(spIdx, 0, kSpeciesCount - 1)];
  int f = frameIdx & 1;
  for (int r = 0; r < kSpriteSize; ++r) {
    const char* row = sp.frames[f][r];
    for (int c = 0; c < kSpriteSize; ++c) {
      char ch = row[c];
      if (ch == '.') continue;
      if (ch == '3') {
        gfx_fill_rect(x + c * scale, y + r * scale, scale, scale, 1);
      } else if (ch == '0') {
        gfx_fill_rect(x + c * scale, y + r * scale, scale, scale, 0);
      } else {
        for (int32_t dy = 0; dy < scale; ++dy) {
          for (int32_t dx = 0; dx < scale; ++dx) {
            int32_t px = x + c * scale + dx;
            int32_t py = y + r * scale + dy;
            gfx_pixel(px, py, shadePixel(ch, px, py) ? 1 : 0);
          }
        }
      }
    }
  }
  if (grumpy) {
    int32_t gx = x + kSpriteSize * scale - scale;
    int32_t gy = y - scale - 2;
    gfx_fill_rect(gx, gy, scale, scale * 2, 1);
    gfx_fill_rect(gx, gy + scale * 2 + 2, scale, scale, 1);
  }
}

static void drawButton(const Rect& r, const char* label, bool filled, int32_t fontId) {
  if (filled) {
    gfx_fill_rect(r.x, r.y, r.w, r.h, 1);
  } else {
    gfx_fill_rect(r.x, r.y, r.w, r.h, 0);
    gfx_rect(r.x, r.y, r.w, r.h, 2, 1);
  }
  int32_t tw = gfx_text_w(fontId, label);
  gfx_draw_caps_centered(fontId, r.x + (r.w - tw) / 2, r.y, r.h, label, filled ? 0 : 1);
}

static PlayLayout computeLayout() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  int32_t chrome = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT);

  PlayLayout L;
  L.hudY = chrome + 6;
  L.hudH = 38;
  L.railH = 78;
  L.railY = sh - margin - L.railH;
  L.towerTop = L.hudY + L.hudH + 8;
  L.towerH = L.railY - 10 - L.towerTop;
  L.floorH = L.towerH / x_max(1, g_numFloors);

  L.leftX = margin;
  L.leftW = 36;
  L.shaftX = L.leftX + L.leftW;
  L.shaftW = 158;
  L.stopsW = 78;
  L.stopsX = sw - margin - L.stopsW;
  L.lobbyX = L.shaftX + L.shaftW + 4;
  L.lobbyW = L.stopsX - L.lobbyX - 6;

  int32_t full = sw - 2 * margin;
  int32_t pauseW = 92;
  int32_t navW = full - pauseW - 3 * gap;
  int32_t upW = (navW * 28) / 100;
  int32_t dnW = upW;
  int32_t drW = navW - upW - dnW;
  int32_t x = margin;
  L.btnUp = {x, L.railY, upW, L.railH};
  x += upW + gap;
  L.btnDoors = {x, L.railY, drW, L.railH};
  x += drW + gap;
  L.btnDown = {x, L.railY, dnW, L.railH};
  x += dnW + gap;
  L.btnPause = {x, L.railY, pauseW, L.railH};
  return L;
}

static void renderTitle(int32_t sw, int32_t sh) {
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t largeInk = gfx_font_metric(XSLATE_FONT_LARGE, XSLATE_METRIC_INK_HEIGHT);
  int32_t tileLine = gfx_font_metric(XSLATE_FONT_TILE, XSLATE_METRIC_LINE_HEIGHT);
  int32_t full = sw - 2 * margin;

  const char* sub = "THE PIPKINS";
  int32_t subW = gfx_text_w(XSLATE_FONT_LARGE, sub);
  gfx_draw_caps_centered(XSLATE_FONT_LARGE, (sw - subW) / 2, top, largeInk, sub, 1);

  int32_t boxY = top + largeInk + 16;
  int32_t boxH = 128;
  int32_t boxW = x_min(full, 290);
  int32_t boxX = (sw - boxW) / 2;
  gfx_fill_rect(sw / 2 - 2, boxY - 12, 4, 12, 1);
  gfx_rect(boxX, boxY, boxW, boxH, 4, 1);
  gfx_fill_rect(boxX + 4, boxY + 4, boxW - 8, 22, 1);
  const char* cabHdr = "PIPKIN LIFT  1  3  5";
  int32_t cabW = gfx_text_w(XSLATE_FONT_TILE, cabHdr);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, boxX + (boxW - cabW) / 2, boxY + 4, 22, cabHdr, 0);

  int32_t spScale = 6;
  int32_t spW = kSpriteSize * spScale;
  int32_t spGap = 20;
  int32_t sx = (sw - (spW * 3 + spGap * 2)) / 2;
  int32_t sy = boxY + boxH - spW - 14;
  drawPipkin(0, sx, sy, 0, spScale, false);
  drawPipkin(4, sx + spW + spGap, sy, 0, spScale, false);
  drawPipkin(5, sx + (spW + spGap) * 2, sy, 0, spScale, false);

  char best[40];
  size_t p = x_append_str(best, 0, sizeof(best), "BEST: ");
  p = x_append_int(best, p, sizeof(best), g_save.scores[0], 1);
  p = x_append_str(best, p, sizeof(best), "  (LV ");
  p = x_append_int(best, p, sizeof(best), g_save.levels[0], 1);
  x_append_str(best, p, sizeof(best), ")");
  int32_t bestY = boxY + boxH + 14;
  int32_t bestW = gfx_text_w(XSLATE_FONT_TILE, best);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - bestW) / 2, bestY, tileLine, best, 1);

  const char* modeLbl = (g_mode == MODE_REAL_TIME) ? "MODE: REAL-TIME" : "MODE: TURN-BASED";
  const char* labels[kTitleMenuCount] = {"PLAY", modeLbl, "MEET THE PIPKINS", "HOW TO PLAY", "HIGH SCORES"};
  int32_t menuTop = bestY + tileLine + 14;
  int32_t menuAvail = sh - margin - menuTop;
  int32_t btnH = x_min(72, (menuAvail - (kTitleMenuCount - 1) * gap) / kTitleMenuCount);
  for (int i = 0; i < kTitleMenuCount; ++i) {
    drawButton({margin, menuTop + i * (btnH + gap), full, btnH}, labels[i], i == g_menuCursor, XSLATE_FONT_UI);
  }
}

static void renderPlaying(int32_t sw) {
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  PlayLayout L = computeLayout();
  int nF = g_numFloors;

  gfx_fill_rect(margin, L.hudY, sw - 2 * margin, L.hudH, 1);
  char hud[48];
  size_t p = x_append_int(hud, 0, sizeof(hud), g_score, 5);
  p = x_append_str(hud, p, sizeof(hud), "  LV");
  p = x_append_int(hud, p, sizeof(hud), g_level, 1);
  p = x_append_str(hud, p, sizeof(hud), "  ");
  p = x_append_int(hud, p, sizeof(hud), g_delivered, 1);
  p = x_append_str(hud, p, sizeof(hud), "/");
  p = x_append_int(hud, p, sizeof(hud), g_target, 1);
  int mult = comboMult(g_combo);
  if (mult > 1) {
    p = x_append_str(hud, p, sizeof(hud), "  X");
    x_append_int(hud, p, sizeof(hud), mult, 1);
  }
  gfx_draw_caps_centered(XSLATE_FONT_TILE, margin + 10, L.hudY, L.hudH, hud, 0);

  // 3 hearts
  int lives = x_max(0, kMaxStrikes - g_strikes);
  static const uint8_t kHeart[5] = {0b01010, 0b11111, 0b11111, 0b01110, 0b00100};
  int32_t hs = 3;
  int32_t hy = L.hudY + (L.hudH - 5 * hs) / 2;
  for (int i = 0; i < kMaxStrikes; ++i) {
    int32_t hx = sw - margin - 12 - (kMaxStrikes - i) * 20;
    for (int r = 0; r < 5; ++r) {
      for (int c = 0; c < 5; ++c) {
        if ((kHeart[r] & (1 << (4 - c))) == 0) continue;
        if (i < lives) {
          gfx_fill_rect(hx + c * hs, hy + r * hs, hs, hs, 0);
        } else {
          for (int32_t dy = 0; dy < hs; ++dy)
            for (int32_t dx = 0; dx < hs; ++dx)
              if (((hx + c * hs + dx + hy + r * hs + dy) & 1) == 0) gfx_pixel(hx + c * hs + dx, hy + r * hs + dy, 0);
        }
      }
    }
  }

  // Left floor badges
  int32_t shaftH = L.floorH * nF;
  gfx_fill_rect(L.shaftX - 2, L.towerTop, 2, shaftH, 1);
  for (int f = 0; f < nF; ++f) {
    int32_t fy = L.floorY(f, nF);
    char num[4];
    x_append_int(num, 0, sizeof(num), f + 1, 1);
    int32_t tw = gfx_text_w(XSLATE_FONT_TILE, num);
    int32_t by = fy + (L.floorH - 30) / 2;
    if (ridersForFloor(f) > 0) {
      gfx_fill_rect(L.leftX, by, L.leftW - 6, 30, 1);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, L.leftX + (L.leftW - 6 - tw) / 2, by, 30, num, 0);
    } else {
      gfx_draw_caps_centered(XSLATE_FONT_TILE, L.leftX + (L.leftW - 6 - tw) / 2, by, 30, num, 1);
    }
  }

  // Shaft & car
  gfx_fill_rect(L.shaftX + L.shaftW, L.towerTop, 2, shaftH, 1);
  int32_t cabY = L.floorY(g_cabFloor, nF);
  if (cabY > L.towerTop) gfx_fill_rect(L.shaftX + L.shaftW / 2 - 2, L.towerTop, 4, cabY - L.towerTop, 1);
  int32_t carX = L.shaftX + 4, carW = L.shaftW - 8, carH = L.floorH - 2;
  gfx_fill_rect(carX, cabY + 1, carW, carH, 0);
  gfx_rect(carX, cabY + 1, carW, carH, 3, 1);
  gfx_fill_rect(carX + 3, cabY + 4, carW - 6, 20, 1);

  char roof[24];
  roof[0] = '\0';
  size_t rp = 0;
  for (int f = 0; f < nF; ++f) {
    if (ridersForFloor(f) > 0) {
      if (rp > 0) rp = x_append_str(roof, rp, sizeof(roof), " ");
      rp = x_append_int(roof, rp, sizeof(roof), f + 1, 1);
    }
  }
  const char* roofLbl = rp > 0 ? roof : (g_doorsOpen ? "OPEN" : "READY");
  int32_t rw = gfx_text_w(XSLATE_FONT_TILE, roofLbl);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, carX + (carW - rw) / 2, cabY + 4, 20, roofLbl, 0);

  int32_t cabScale = x_min(4, x_max(3, (carH - 32) / kSpriteSize));
  int32_t cabSpW = kSpriteSize * cabScale;
  int32_t cabSpY = cabY + carH - cabSpW - 5;
  int carFrame = (g_mode == MODE_REAL_TIME) ? g_animFrame : 0;
  for (int i = 0; i < g_cabCount; ++i) {
    drawPipkin(g_cab[i].species, carX + 4 + i * (cabSpW + 1), cabSpY, carFrame, cabScale, false);
  }

  int32_t doorTop = cabY + 26;
  int32_t doorH = (cabY + carH - 3) - doorTop;
  if (!g_doorsOpen && doorH > 6) {
    gfx_fill_rect(carX + carW / 2 - 1, doorTop, 2, doorH, 1);
    if (needsStopAt(g_cabFloor)) {
      int32_t px = carX + (carW - 86) / 2;
      int32_t py = doorTop + (doorH - 22) / 2;
      gfx_fill_rect(px, py, 86, 22, 1);
      int32_t cw = gfx_text_w(XSLATE_FONT_TILE, "< OPEN >");
      gfx_draw_caps_centered(XSLATE_FONT_TILE, px + (86 - cw) / 2, py, 22, "< OPEN >", 0);
    }
  } else if (g_doorsOpen && doorH > 0) {
    gfx_fill_rect(carX + 3, doorTop, 4, doorH, 1);
    gfx_fill_rect(carX + carW - 7, doorTop, 4, doorH, 1);
  }

  // Lobbies
  int32_t spScale = (L.lobbyW >= 210 && L.floorH >= 74) ? 4 : 3;
  int32_t spSize = kSpriteSize * spScale;
  int32_t slotW = L.lobbyW / kMaxWaitingPerFloor;
  for (int f = 0; f < nF; ++f) {
    int32_t fy = L.floorY(f, nF);
    int32_t flY = fy + L.floorH - 2;
    gfx_fill_rect(L.lobbyX, flY, L.lobbyW, 2, 1);
    for (int i = 0; i < g_waitingCount[f]; ++i) {
      const WaitingPipkin& w = g_waiting[f][i];
      int32_t sx = L.lobbyX + 4 + i * slotW;
      int32_t sy = flY - 8 - spSize;
      int32_t pct = (w.patience * 100) / x_max(1, w.maxPatience);
      int fr = (g_mode == MODE_REAL_TIME) ? (g_animFrame ^ (i & 1)) : 0;
      drawPipkin(w.species, sx, sy, fr, spScale, pct < 30);

      int32_t tx = sx + spSize + 2, ty = sy + 2;
      gfx_fill_rect(tx, ty, 18, 22, 1);
      char ds[4];
      x_append_int(ds, 0, sizeof(ds), w.dest + 1, 1);
      int32_t dw = gfx_text_w(XSLATE_FONT_TILE, ds);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, tx + (18 - dw) / 2, ty, 22, ds, 0);
      drawTinyArrow(tx + 9, w.dest > f ? ty - 5 : ty + 26, 3, w.dest > f, 1);

      int32_t bw = x_min(slotW - 8, spSize + 18);
      gfx_rect(sx, flY - 7, bw, 5, 1, 1);
      int32_t fw = ((bw - 2) * x_clamp(pct, 0, 100)) / 100;
      if (fw > 0) gfx_fill_rect(sx + 1, flY - 6, fw, 3, 1);
    }
    if (g_noticeFloor == f && g_noticeText[0]) {
      int32_t nw = gfx_text_w(XSLATE_FONT_TILE, g_noticeText);
      int32_t nx = L.lobbyX + L.lobbyW - nw - 10;
      gfx_fill_rect(nx - 4, fy + 4, nw + 8, 22, 1);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, nx, fy + 4, 22, g_noticeText, 0);
    }
  }

  // Right STOPS panel
  gfx_fill_rect(L.stopsX - 3, L.towerTop, 2, shaftH, 1);
  for (int f = 0; f < nF; ++f) {
    int32_t fy = L.floorY(f, nF);
    int rHere = ridersForFloor(f);
    int32_t bh = x_min(52, L.floorH - 8);
    Rect r = {L.stopsX + 2, fy + (L.floorH - bh) / 2, L.stopsW - 14, bh};
    char num[4];
    x_append_int(num, 0, sizeof(num), f + 1, 1);
    drawButton(r, num, rHere > 0, XSLATE_FONT_UI);
    if (rHere >= 2) {
      for (int k = 0; k < x_min(3, rHere); ++k) gfx_fill_rect(r.x + r.w - 8, r.y + 6 + k * 8, 5, 5, 0);
    } else if (g_waitingCount[f] > 0 && rHere == 0) {
      gfx_fill_rect(r.x + r.w - 10, r.y + 6, 6, 6, 1);
    }
    if (f == g_cabFloor) drawLeftArrow(r.x + r.w + 3, r.y + r.h / 2, 5, 1);
  }

  drawButton(L.btnUp, "UP", false, XSLATE_FONT_UI);
  const char* dl = g_doorsOpen ? "CLOSE" : (needsStopAt(g_cabFloor) ? "OPEN!" : "DOORS");
  drawButton(L.btnDoors, dl, needsStopAt(g_cabFloor) && !g_doorsOpen, XSLATE_FONT_UI);
  drawButton(L.btnDown, "DN", false, XSLATE_FONT_UI);
  drawButton(L.btnPause, "PAUSE", false, XSLATE_FONT_TILE);
}

static void renderModal(int32_t sw, int32_t sh, const char* head, const char* l1, const char* l2, const char* l3,
                        const char* pri, const char* sec) {
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  int32_t mw = sw - 4 * margin, mh = 340, mx = (sw - mw) / 2, my = (sh - mh) / 2;
  gfx_fill_rect(mx, my, mw, mh, 0);
  gfx_rect(mx, my, mw, mh, 4, 1);
  gfx_fill_rect(mx, my, mw, 54, 1);
  int32_t hw = gfx_text_w(XSLATE_FONT_UI, head);
  gfx_draw_caps_centered(XSLATE_FONT_UI, mx + (mw - hw) / 2, my, 54, head, 0);
  const char* lines[3] = {l1, l2, l3};
  int32_t y = my + 74;
  for (int i = 0; i < 3; ++i) {
    if (lines[i] && lines[i][0]) {
      int32_t lw = gfx_text_w(XSLATE_FONT_TILE, lines[i]);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, mx + (mw - lw) / 2, y, 28, lines[i], 1);
      y += 38;
    }
  }
  int32_t btnY = my + mh - 88;
  if (sec && sec[0]) {
    int32_t half = (mw - 3 * gap) / 2;
    drawButton({mx + gap, btnY, half, 68}, sec, false, XSLATE_FONT_UI);
    drawButton({mx + 2 * gap + half, btnY, half, 68}, pri, true, XSLATE_FONT_UI);
  } else {
    drawButton({mx + gap, btnY, mw - 2 * gap, 68}, pri, true, XSLATE_FONT_UI);
  }
}

static void renderCast(int32_t sw, int32_t sh) {
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * margin;
  const Species& sp = kSpecies[x_clamp(g_castIdx, 0, kSpeciesCount - 1)];

  char cnt[24];
  size_t p = x_append_str(cnt, 0, sizeof(cnt), "PIPKIN ");
  p = x_append_int(cnt, p, sizeof(cnt), g_castIdx + 1, 1);
  p = x_append_str(cnt, p, sizeof(cnt), " OF ");
  x_append_int(cnt, p, sizeof(cnt), kSpeciesCount, 1);
  int32_t cw = gfx_text_w(XSLATE_FONT_TILE, cnt);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - cw) / 2, top, 24, cnt, 1);

  int32_t px = (sw - 114) / 2, py = top + 36;
  gfx_rect(px, py, 114, 114, 4, 1);
  drawPipkin(g_castIdx, px + 12, py + 12, 0, 10, false);

  int32_t y = py + 132;
  int32_t nw = gfx_text_w(XSLATE_FONT_LARGE, sp.name);
  gfx_draw_caps_centered(XSLATE_FONT_LARGE, (sw - nw) / 2, y, 42, sp.name, 1);
  y += 50;
  int32_t rw = gfx_text_w(XSLATE_FONT_UI, sp.role);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - rw) / 2, y, 30, sp.role, 1);
  y += 46;
  gfx_rect(margin, y, full, 84, 2, 1);
  int32_t d1 = gfx_text_w(XSLATE_FONT_TILE, sp.desc1);
  int32_t d2 = gfx_text_w(XSLATE_FONT_TILE, sp.desc2);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - d1) / 2, y + 14, 24, sp.desc1, 1);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - d2) / 2, y + 46, 24, sp.desc2, 1);

  int32_t barY = sh - margin - 78;
  int32_t third = (full - 2 * gap) / 3;
  drawButton({margin, barY, third, 78}, "PREV", false, XSLATE_FONT_UI);
  drawButton({margin + third + gap, barY, third, 78}, "BACK", true, XSLATE_FONT_UI);
  drawButton({margin + 2 * (third + gap), barY, third, 78}, "NEXT", false, XSLATE_FONT_UI);
}

static void renderHelp(int32_t sw, int32_t sh) {
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t y = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  static const char* const kLines[] = {
      "DISPATCH THE ELEVATOR FOR THE PIPKINS!",
      "",
      "CONTROLS:",
      "- TAP ANY FLOOR ON THE STOPS PANEL",
      "  OR USE UP / DOWN BUTTONS TO MOVE.",
      "- TAP DOORS (OR CONFIRM) TO OPEN.",
      "- TAPPING YOUR CURRENT FLOOR OPENS IT.",
      "",
      "HOW TO SCORE:",
      "- MODES: TURN-BASED OR LIVE REAL-TIME.",
      "- SOLID BLACK FLOOR = RIDER DROP-OFF.",
      "- DOT / ARROW = PIPKIN WAITING.",
      "- CHAIN DROPS FOR UP TO X4 COMBO!",
      "- 3 IMPATIENT MISSES = GAME OVER.",
  };
  for (int i = 0; i < 14; ++i) {
    if (kLines[i][0]) gfx_draw_caps_centered(XSLATE_FONT_TILE, margin, y, 26, kLines[i], 1);
    y += 30;
  }
  drawButton({margin, sh - margin - 78, sw - 2 * margin, 78}, "BACK", true, XSLATE_FONT_UI);
}

static void renderScores(int32_t sw, int32_t sh) {
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t y = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  const char* hdr = "TOP 5 OPERATORS";
  int32_t hw = gfx_text_w(XSLATE_FONT_UI, hdr);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - hw) / 2, y, 36, hdr, 1);
  y += 54;
  gfx_fill_rect(margin, y, sw - 2 * margin, 3, 1);
  y += 20;
  for (int i = 0; i < kHighScoreCount; ++i) {
    char row[40];
    size_t p = x_append_int(row, 0, sizeof(row), i + 1, 1);
    p = x_append_str(row, p, sizeof(row), ".   ");
    p = x_append_int(row, p, sizeof(row), g_save.scores[i], 5);
    p = x_append_str(row, p, sizeof(row), "   LV ");
    x_append_int(row, p, sizeof(row), g_save.levels[i], 1);
    int32_t rw = gfx_text_w(XSLATE_FONT_UI, row);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - rw) / 2, y, 48, row, 1);
    y += 58;
  }
  drawButton({margin, sh - margin - 78, sw - 2 * margin, 78}, "BACK", true, XSLATE_FONT_UI);
}

static void handleConfirm() {
  switch (g_page) {
    case PAGE_TITLE:
      if (g_menuCursor == 0) {
        startNewGame();
      } else if (g_menuCursor == 1) {
        g_mode = (g_mode == MODE_TURN_BASED) ? MODE_REAL_TIME : MODE_TURN_BASED;
        writeSave();
        sys_request_update();
      } else if (g_menuCursor == 2) {
        g_returnPage = PAGE_TITLE;
        g_castIdx = 0;
        g_page = PAGE_CAST;
        g_deepClean = true;
        sys_request_update();
      } else if (g_menuCursor == 3) {
        g_returnPage = PAGE_TITLE;
        g_page = PAGE_HELP;
        g_deepClean = true;
        sys_request_update();
      } else {
        g_returnPage = PAGE_TITLE;
        g_page = PAGE_SCORES;
        g_deepClean = true;
        sys_request_update();
      }
      break;
    case PAGE_PLAYING:
      toggleDoors();
      break;
    case PAGE_PAUSED:
      g_page = PAGE_PLAYING;
      g_lastTickMs = (uint32_t)sys_millis();
      sys_prevent_sleep(g_mode == MODE_REAL_TIME ? 1 : 0);
      sys_request_update();
      break;
    case PAGE_WIN:
      initLevel(g_level + 1);
      g_page = PAGE_PLAYING;
      g_lastTickMs = (uint32_t)sys_millis();
      g_deepClean = true;
      sys_prevent_sleep(g_mode == MODE_REAL_TIME ? 1 : 0);
      sys_request_update();
      break;
    case PAGE_OVER:
      startNewGame();
      break;
    default:
      g_page = g_returnPage;
      g_deepClean = true;
      sys_request_update();
      break;
  }
}

static bool handleTouch(int32_t x, int32_t y) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  int32_t full = sw - 2 * margin;

  if (g_page == PAGE_TITLE) {
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t largeInk = gfx_font_metric(XSLATE_FONT_LARGE, XSLATE_METRIC_INK_HEIGHT);
    int32_t tileLine = gfx_font_metric(XSLATE_FONT_TILE, XSLATE_METRIC_LINE_HEIGHT);
    int32_t menuTop = top + largeInk + 16 + 128 + 14 + tileLine + 14;
    int32_t btnH = x_min(72, (sh - margin - menuTop - (kTitleMenuCount - 1) * gap) / kTitleMenuCount);
    for (int i = 0; i < kTitleMenuCount; ++i) {
      if (Rect{margin, menuTop + i * (btnH + gap), full, btnH}.contains(x, y)) {
        g_menuCursor = i;
        handleConfirm();
        return true;
      }
    }
    return false;
  }
  if (g_page == PAGE_CAST) {
    int32_t barY = sh - margin - 78, third = (full - 2 * gap) / 3;
    if (Rect{margin, barY, third, 78}.contains(x, y)) {
      g_castIdx = (g_castIdx + kSpeciesCount - 1) % kSpeciesCount;
      sys_request_update();
      return true;
    }
    if (Rect{margin + third + gap, barY, third, 78}.contains(x, y)) {
      g_page = g_returnPage;
      g_deepClean = true;
      sys_request_update();
      return true;
    }
    if (Rect{margin + 2 * (third + gap), barY, third, 78}.contains(x, y)) {
      g_castIdx = (g_castIdx + 1) % kSpeciesCount;
      sys_request_update();
      return true;
    }
    return false;
  }
  if (g_page == PAGE_HELP || g_page == PAGE_SCORES) {
    if (Rect{margin, sh - margin - 78, full, 78}.contains(x, y)) {
      g_page = g_returnPage;
      g_deepClean = true;
      sys_request_update();
      return true;
    }
    return false;
  }
  if (g_page == PAGE_PAUSED || g_page == PAGE_WIN || g_page == PAGE_OVER) {
    int32_t mw = sw - 4 * margin, mh = 340, mx = (sw - mw) / 2, my = (sh - mh) / 2;
    int32_t btnY = my + mh - 88;
    if (g_page == PAGE_WIN) {
      if (Rect{mx + gap, btnY, mw - 2 * gap, 68}.contains(x, y)) {
        handleConfirm();
        return true;
      }
      return false;
    }
    int32_t half = (mw - 3 * gap) / 2;
    if (Rect{mx + 2 * gap + half, btnY, half, 68}.contains(x, y)) {
      handleConfirm();
      return true;
    }
    if (Rect{mx + gap, btnY, half, 68}.contains(x, y)) {
      if (g_page == PAGE_PAUSED) startNewGame();
      else {
        g_page = PAGE_TITLE;
        g_deepClean = true;
        sys_request_update();
      }
      return true;
    }
    return false;
  }
  if (g_page == PAGE_PLAYING) {
    PlayLayout L = computeLayout();
    if (L.btnUp.contains(x, y)) {
      dispatchToFloor(g_cabFloor + 1);
      return true;
    }
    if (L.btnDown.contains(x, y)) {
      dispatchToFloor(g_cabFloor - 1);
      return true;
    }
    if (L.btnDoors.contains(x, y)) {
      toggleDoors();
      return true;
    }
    if (L.btnPause.contains(x, y)) {
      g_page = PAGE_PAUSED;
      sys_prevent_sleep(0);
      sys_request_update();
      return true;
    }
    int32_t shaftBot = L.towerTop + L.floorH * g_numFloors;
    if (y >= L.towerTop && y < shaftBot) {
      int32_t row = (y - L.towerTop) / x_max(1, L.floorH);
      int fl = (g_numFloors - 1) - row;
      if (fl >= 0 && fl < g_numFloors) {
        dispatchToFloor(fl);
        return true;
      }
    }
  }
  return false;
}

}  // namespace

XSLATE_EXPORT(app_init)
void app_init(void) {
  loadSave();
  g_page = PAGE_TITLE;
  g_menuCursor = 0;
  g_deepClean = true;
  g_lastTickMs = (uint32_t)sys_millis();
}

XSLATE_EXPORT(app_loop)
void app_loop(uint32_t now_ms) {
  if (input_was_released(XSLATE_BTN_BACK)) {
    if (g_page == PAGE_TITLE) {
      sys_leave();
      return;
    }
    if (g_page == PAGE_PLAYING) {
      g_page = PAGE_PAUSED;
      sys_prevent_sleep(0);
      sys_request_update();
    } else if (g_page == PAGE_PAUSED) {
      g_page = PAGE_PLAYING;
      g_lastTickMs = now_ms;
      sys_prevent_sleep(g_mode == MODE_REAL_TIME ? 1 : 0);
      sys_request_update();
    } else {
      g_page = (g_page == PAGE_CAST || g_page == PAGE_HELP || g_page == PAGE_SCORES) ? g_returnPage : PAGE_TITLE;
      g_deepClean = true;
      sys_request_update();
    }
    return;
  }

  bool playing = (g_page == PAGE_PLAYING);
  bool up = playing ? input_was_pressed(XSLATE_BTN_UP) : input_was_released(XSLATE_BTN_UP);
  bool dn = playing ? input_was_pressed(XSLATE_BTN_DOWN) : input_was_released(XSLATE_BTN_DOWN);
  bool lf = input_was_released(XSLATE_BTN_LEFT);
  bool rt = input_was_released(XSLATE_BTN_RIGHT);
  bool ok = playing ? input_was_pressed(XSLATE_BTN_CONFIRM) : input_was_released(XSLATE_BTN_CONFIRM);

  if (g_page == PAGE_TITLE) {
    if (up) {
      g_menuCursor = (g_menuCursor + kTitleMenuCount - 1) % kTitleMenuCount;
      sys_request_update();
      return;
    }
    if (dn) {
      g_menuCursor = (g_menuCursor + 1) % kTitleMenuCount;
      sys_request_update();
      return;
    }
    if ((lf || rt) && g_menuCursor == 1) {
      handleConfirm();
      return;
    }
  } else if (g_page == PAGE_CAST) {
    if (lf || up) {
      g_castIdx = (g_castIdx + kSpeciesCount - 1) % kSpeciesCount;
      sys_request_update();
      return;
    }
    if (rt || dn) {
      g_castIdx = (g_castIdx + 1) % kSpeciesCount;
      sys_request_update();
      return;
    }
  } else if (playing) {
    if (up) {
      dispatchToFloor(g_cabFloor + 1);
      return;
    }
    if (dn) {
      dispatchToFloor(g_cabFloor - 1);
      return;
    }
  }
  if (ok) {
    handleConfirm();
    return;
  }

  int32_t tx = 0, ty = 0;
  if (playing) {
    if (input_was_touch_down(&tx, &ty) && ty >= gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT)) {
      if (handleTouch(tx, ty)) input_swallow_touch();
      return;
    }
  } else if (input_was_tapped(&tx, &ty)) {
    handleTouch(tx, ty);
    return;
  }

  if (playing && g_mode == MODE_REAL_TIME) {
    uint32_t interval = sys_is_eego_a4() ? 2000u : 1500u;
    if (now_ms - g_lastTickMs >= interval) {
      int32_t elapsed = (int32_t)x_min((int32_t)(now_ms - g_lastTickMs), 4000);
      g_lastTickMs = now_ms;
      g_animFrame ^= 1;
      if (g_doorsOpen && g_waitingCount[g_cabFloor] > 0 && g_cabCount < kMaxCapacity) {
        processExchange();
      }
      stepSimulation(elapsed);
      sys_request_update();
    }
  }
}

XSLATE_EXPORT(app_render)
void app_render(void) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  gfx_clear(0);
  gfx_header_band("PIPKIN LIFT");
  switch (g_page) {
    case PAGE_TITLE:
      renderTitle(sw, sh);
      break;
    case PAGE_PLAYING:
      renderPlaying(sw);
      break;
    case PAGE_CAST:
      renderCast(sw, sh);
      break;
    case PAGE_HELP:
      renderHelp(sw, sh);
      break;
    case PAGE_SCORES:
      renderScores(sw, sh);
      break;
    case PAGE_PAUSED:
      renderPlaying(sw);
      renderModal(sw, sh, "PAUSED", "TAKE A BREATHER!", "TAP RESUME TO CONTINUE", "OR RESTART YOUR SHIFT.", "RESUME",
                  "RESTART");
      break;
    case PAGE_WIN: {
      renderPlaying(sw);
      char l1[40], l2[40];
      size_t p = x_append_str(l1, 0, sizeof(l1), "SHIFT ");
      p = x_append_int(l1, p, sizeof(l1), g_level, 1);
      x_append_str(l1, p, sizeof(l1), " COMPLETE!");
      p = x_append_str(l2, 0, sizeof(l2), "SCORE: ");
      x_append_int(l2, p, sizeof(l2), g_score, 1);
      renderModal(sw, sh, "SHIFT CLEAR!", l1, l2, "READY FOR NEXT SHIFT?", "NEXT SHIFT", nullptr);
      break;
    }
    case PAGE_OVER: {
      renderPlaying(sw);
      char l1[40], l2[40];
      size_t p = x_append_str(l1, 0, sizeof(l1), "FINAL SCORE: ");
      x_append_int(l1, p, sizeof(l1), g_score, 1);
      p = x_append_str(l2, 0, sizeof(l2), "SHIFT REACHED: LV ");
      x_append_int(l2, p, sizeof(l2), g_level, 1);
      renderModal(sw, sh, "GAME OVER", l1, l2, g_newRecord ? "NEW HIGH SCORE SAVED!" : "3 STRIKES REACHED",
                  "PLAY AGAIN", "TITLE");
      break;
    }
  }
  bool deep = g_deepClean || (++g_refreshCount % kDeepCleanEvery == 0);
  g_deepClean = false;
  gfx_commit(deep ? XSLATE_REFRESH_HALF : XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit)
void app_on_exit(void) { sys_prevent_sleep(0); }
