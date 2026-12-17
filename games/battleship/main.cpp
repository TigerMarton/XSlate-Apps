#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int N = 10;
static constexpr int kNumShips = 5;
static constexpr int kShipLen[kNumShips] = {5, 4, 3, 3, 2};
static constexpr const char* kShipName[kNumShips] = {"CARRIER", "BATTLESHIP", "CRUISER", "SUBMARINE", "DESTROYER"};

// Cell states
enum : uint8_t {
  CELL_EMPTY = 0,
  CELL_MISS = 1,
  CELL_HIT = 2,
  CELL_SUNK = 3,
};

struct SaveData {
  uint32_t magic;
  uint32_t wins;
  uint32_t losses;
  uint32_t bestShots;
};

static uint32_t gRng = 0x71A2B3C4u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x13579BDFu;
  return gRng;
}

static int8_t gEnemyShip[N][N];  // -1 none, 0..4 ship id
static int8_t gPlayerShip[N][N];
static uint8_t gEnemyView[N][N];   // player's shots at enemy
static uint8_t gPlayerView[N][N];  // AI's shots at player
static int gEnemyHitsLeft[kNumShips];
static int gPlayerHitsLeft[kNumShips];

static int gCursorX = 0;
static int gCursorY = 0;
static int gViewFleet = 0;  // 0 = RADAR (attack enemy), 1 = FLEET (your ships)
static int gShots = 0;
static int gGameOver = 0;  // 0 playing, 1 win, 2 loss
static int gLastAiX = -1, gLastAiY = -1;
static char gBanner[64] = "TAP RADAR TO FIRE";
static SaveData gSave = {0x42534850u, 0, 0, 0};

// Smart Hunt/Target AI queue
static int8_t gAiQueueX[128];
static int8_t gAiQueueY[128];
static int gAiQHead = 0, gAiQTail = 0;

static void aiPush(int x, int y) {
  if (x < 0 || x >= N || y < 0 || y >= N) return;
  if (gPlayerView[y][x] != CELL_EMPTY) return;
  for (int i = gAiQHead; i < gAiQTail; ++i) {
    if (gAiQueueX[i] == x && gAiQueueY[i] == y) return;
  }
  if (gAiQTail < 128) {
    gAiQueueX[gAiQTail] = (int8_t)x;
    gAiQueueY[gAiQTail] = (int8_t)y;
    gAiQTail++;
  }
}

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x42534850u) {
    gSave = tmp;
  }
}

static void placeFleetRandom(int8_t grid[N][N], int hitsLeft[kNumShips]) {
  for (int y = 0; y < N; ++y)
    for (int x = 0; x < N; ++x) grid[y][x] = -1;

  for (int s = 0; s < kNumShips; ++s) {
    int len = kShipLen[s];
    hitsLeft[s] = len;
    for (int tries = 0; tries < 400; ++tries) {
      int horiz = (int)(rngNext() & 1u);
      int x = (int)(rngNext() % (uint32_t)(horiz ? (N - len + 1) : N));
      int y = (int)(rngNext() % (uint32_t)(horiz ? N : (N - len + 1)));
      bool ok = true;
      for (int i = 0; i < len; ++i) {
        int cx = x + (horiz ? i : 0);
        int cy = y + (horiz ? 0 : i);
        if (grid[cy][cx] != -1) {
          ok = false;
          break;
        }
      }
      if (ok) {
        for (int i = 0; i < len; ++i) {
          grid[y + (horiz ? 0 : i)][x + (horiz ? i : 0)] = (int8_t)s;
        }
        break;
      }
    }
  }
}

static void markShipSunk(int8_t shipGrid[N][N], uint8_t view[N][N], int sid) {
  for (int y = 0; y < N; ++y)
    for (int x = 0; x < N; ++x)
      if (shipGrid[y][x] == sid) view[y][x] = CELL_SUNK;
}

static void setBanner(const char* s) {
  size_t n = 0;
  while (s[n] && n + 1 < sizeof(gBanner)) {
    gBanner[n] = s[n];
    ++n;
  }
  gBanner[n] = '\0';
}

static void startNewGame() {
  placeFleetRandom(gEnemyShip, gEnemyHitsLeft);
  placeFleetRandom(gPlayerShip, gPlayerHitsLeft);
  x_memset(gEnemyView, CELL_EMPTY, sizeof(gEnemyView));
  x_memset(gPlayerView, CELL_EMPTY, sizeof(gPlayerView));
  gAiQHead = gAiQTail = 0;
  gShots = 0;
  gGameOver = 0;
  gViewFleet = 0;
  gLastAiX = gLastAiY = -1;
  gCursorX = 4;
  gCursorY = 4;
  setBanner("TAP RADAR TO FIRE");
}

static bool allSunk(const int hitsLeft[kNumShips]) {
  for (int i = 0; i < kNumShips; ++i)
    if (hitsLeft[i] > 0) return false;
  return true;
}

static void aiTurn() {
  int ax = -1, ay = -1;
  while (gAiQHead < gAiQTail) {
    int tx = gAiQueueX[gAiQHead];
    int ty = gAiQueueY[gAiQHead];
    gAiQHead++;
    if (gPlayerView[ty][tx] == CELL_EMPTY) {
      ax = tx;
      ay = ty;
      break;
    }
  }
  if (ax < 0) {
    // Parity checkerboard hunt first
    int candsX[100], candsY[100], nCands = 0;
    for (int pass = 0; pass < 2 && nCands == 0; ++pass) {
      for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
          if (gPlayerView[y][x] != CELL_EMPTY) continue;
          if (pass == 0 && ((x + y) & 1) != 0) continue;
          candsX[nCands] = x;
          candsY[nCands] = y;
          nCands++;
        }
      }
    }
    if (nCands > 0) {
      int idx = (int)(rngNext() % (uint32_t)nCands);
      ax = candsX[idx];
      ay = candsY[idx];
    }
  }
  if (ax < 0) return;

  gLastAiX = ax;
  gLastAiY = ay;
  int sid = gPlayerShip[ay][ax];
  if (sid >= 0) {
    gPlayerView[ay][ax] = CELL_HIT;
    gPlayerHitsLeft[sid]--;
    if (gPlayerHitsLeft[sid] <= 0) {
      markShipSunk(gPlayerShip, gPlayerView, sid);
    } else {
      aiPush(ax + 1, ay);
      aiPush(ax - 1, ay);
      aiPush(ax, ay + 1);
      aiPush(ax, ay - 1);
    }
    if (allSunk(gPlayerHitsLeft)) {
      gGameOver = 2;
      gSave.losses++;
      saveStats();
      setBanner("DEFEAT! YOUR FLEET SUNK");
    }
  } else {
    gPlayerView[ay][ax] = CELL_MISS;
  }
}

static void fireAt(int x, int y) {
  if (gGameOver || gViewFleet) return;
  if (x < 0 || x >= N || y < 0 || y >= N) return;
  if (gEnemyView[y][x] != CELL_EMPTY) return;

  gCursorX = x;
  gCursorY = y;
  gShots++;
  int sid = gEnemyShip[y][x];
  if (sid >= 0) {
    gEnemyView[y][x] = CELL_HIT;
    gEnemyHitsLeft[sid]--;
    if (gEnemyHitsLeft[sid] <= 0) {
      markShipSunk(gEnemyShip, gEnemyView, sid);
      char msg[64];
      size_t p = 0;
      p = x_append_str(msg, p, sizeof(msg), "SUNK ENEMY ");
      p = x_append_str(msg, p, sizeof(msg), kShipName[sid]);
      setBanner(msg);
    } else {
      setBanner("DIRECT HIT!");
    }
    if (allSunk(gEnemyHitsLeft)) {
      gGameOver = 1;
      gSave.wins++;
      if (gSave.bestShots == 0 || (uint32_t)gShots < gSave.bestShots) gSave.bestShots = (uint32_t)gShots;
      saveStats();
      char msg[64];
      size_t p = 0;
      p = x_append_str(msg, p, sizeof(msg), "VICTORY IN ");
      p = x_append_int(msg, p, sizeof(msg), gShots, 0);
      p = x_append_str(msg, p, sizeof(msg), " SHOTS!");
      setBanner(msg);
      return;
    }
  } else {
    gEnemyView[y][x] = CELL_MISS;
    setBanner("SPLASH - MISS");
  }

  aiTurn();
}

struct Layout {
  int32_t sw, sh, margin, bodyTop;
  int32_t boardX, boardY, cell, boardSize;
  int32_t btnY, btnH;
  int32_t btnW;
};

static Layout computeLayout() {
  Layout l;
  l.sw = gfx_screen_w();
  l.sh = gfx_screen_h();
  l.margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  l.bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  l.btnH = 54;
  l.btnY = l.sh - l.margin - l.btnH;
  int32_t availW = l.sw - 2 * l.margin - 26;
  int32_t availH = l.btnY - l.bodyTop - 132;
  int32_t side = x_min(availW, availH);
  l.cell = x_max(24, side / N);
  l.boardSize = l.cell * N;
  l.boardX = (l.sw - l.boardSize) / 2 + 10;
  l.boardY = l.bodyTop + 68;
  l.btnW = (l.sw - 2 * l.margin - 20) / 3;
  return l;
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inverted) {
  if (inverted) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(XSLATE_FONT_UI, label);
  gfx_draw_caps_centered(XSLATE_FONT_UI, x + (w - tw) / 2, y, h, label, inverted ? 0 : 1);
}

static void drawXMark(int32_t x, int32_t y, int32_t sz, int32_t black) {
  int32_t pad = sz / 5;
  for (int d = -1; d <= 1; ++d) {
    gfx_line(x + pad + d, y + pad, x + sz - pad + d, y + sz - pad, black);
    gfx_line(x + sz - pad + d, y + pad, x + pad + d, y + sz - pad, black);
  }
}

static void drawCell(int32_t cx, int32_t cy, int32_t cell, uint8_t state, int8_t shipId, bool showShip, bool cursor) {
  if (state == CELL_SUNK) {
    gfx_fill_rect(cx + 2, cy + 2, cell - 4, cell - 4, 1);
    drawXMark(cx + 3, cy + 3, cell - 6, 0);
  } else if (state == CELL_HIT) {
    if (showShip && shipId >= 0) {
      gfx_rect(cx + 3, cy + 3, cell - 6, cell - 6, 2, 1);
    }
    drawXMark(cx + 2, cy + 2, cell - 4, 1);
  } else if (state == CELL_MISS) {
    int32_t dot = x_max(5, cell / 5);
    gfx_fill_rect(cx + (cell - dot) / 2, cy + (cell - dot) / 2, dot, dot, 1);
  } else if (showShip && shipId >= 0) {
    gfx_fill_rect(cx + 4, cy + 4, cell - 8, cell - 8, 1);
    gfx_fill_rect(cx + 8, cy + 8, cell - 16, cell - 16, 0);
  }

  if (cursor) {
    gfx_rect(cx + 1, cy + 1, cell - 2, cell - 2, 3, 1);
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x517CC1B7u;
  if (gRng == 0) gRng = 0x12345678u;
  loadStats();
  startNewGame();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_LEFT)) {
    gCursorX = (gCursorX + N - 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    gCursorX = (gCursorX + 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_UP)) {
    gCursorY = (gCursorY + N - 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    gCursorY = (gCursorY + 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gGameOver) {
      startNewGame();
    } else if (gViewFleet) {
      gViewFleet = 0;
    } else {
      fireAt(gCursorX, gCursorY);
    }
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Layout l = computeLayout();
    // Bottom buttons: [RADAR/FLEET] [NEW] [EXIT]
    if (ty >= l.btnY && ty <= l.btnY + l.btnH) {
      int32_t b0 = l.margin;
      int32_t b1 = b0 + l.btnW + 10;
      int32_t b2 = b1 + l.btnW + 10;
      if (tx >= b0 && tx < b0 + l.btnW) {
        gViewFleet = !gViewFleet;
        dirty = true;
      } else if (tx >= b1 && tx < b1 + l.btnW) {
        startNewGame();
        dirty = true;
      } else if (tx >= b2 && tx < b2 + l.btnW) {
        sys_leave();
        return;
      }
    } else if (tx >= l.boardX && tx < l.boardX + l.boardSize && ty >= l.boardY && ty < l.boardY + l.boardSize) {
      int gx = (tx - l.boardX) / l.cell;
      int gy = (ty - l.boardY) / l.cell;
      if (gGameOver) {
        startNewGame();
      } else if (!gViewFleet) {
        fireAt(gx, gy);
      } else {
        gViewFleet = 0;
      }
      dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Layout l = computeLayout();
  gfx_clear(0);
  gfx_header_band(gViewFleet ? "BATTLESHIP - FLEET" : "BATTLESHIP - RADAR");

  // Status bar
  int enemyAlive = 0, playerAlive = 0;
  for (int i = 0; i < kNumShips; ++i) {
    if (gEnemyHitsLeft[i] > 0) enemyAlive++;
    if (gPlayerHitsLeft[i] > 0) playerAlive++;
  }
  char stat[80];
  size_t p = 0;
  p = x_append_str(stat, p, sizeof(stat), "SHOTS:");
  p = x_append_int(stat, p, sizeof(stat), gShots, 0);
  p = x_append_str(stat, p, sizeof(stat), "  ENEMY:");
  p = x_append_int(stat, p, sizeof(stat), enemyAlive, 0);
  p = x_append_str(stat, p, sizeof(stat), "/5  YOU:");
  p = x_append_int(stat, p, sizeof(stat), playerAlive, 0);
  p = x_append_str(stat, p, sizeof(stat), "/5");
  int32_t stw = gfx_text_w(XSLATE_FONT_TILE, stat);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (l.sw - stw) / 2, l.bodyTop + 4, 24, stat, 1);

  int32_t bw = gfx_text_w(XSLATE_FONT_UI, gBanner);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (l.sw - bw) / 2, l.bodyTop + 30, 28, gBanner, 1);

  // Column labels A-J & Row labels 1-10
  for (int i = 0; i < N; ++i) {
    char col[2] = {(char)('A' + i), '\0'};
    int32_t cw = gfx_text_w(XSLATE_FONT_TILE, col);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, l.boardX + i * l.cell + (l.cell - cw) / 2, l.boardY - 22, 20, col, 1);

    char row[4];
    x_append_int(row, 0, sizeof(row), i + 1, 0);
    int32_t rw = gfx_text_w(XSLATE_FONT_TILE, row);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, l.boardX - rw - 6, l.boardY + i * l.cell, l.cell, row, 1);
  }

  // Board grid
  gfx_rect(l.boardX, l.boardY, l.boardSize, l.boardSize, 2, 1);
  for (int i = 1; i < N; ++i) {
    gfx_line(l.boardX + i * l.cell, l.boardY, l.boardX + i * l.cell, l.boardY + l.boardSize, 1);
    gfx_line(l.boardX, l.boardY + i * l.cell, l.boardX + l.boardSize, l.boardY + i * l.cell, 1);
  }

  for (int y = 0; y < N; ++y) {
    for (int x = 0; x < N; ++x) {
      int32_t cx = l.boardX + x * l.cell;
      int32_t cy = l.boardY + y * l.cell;
      if (gViewFleet) {
        drawCell(cx, cy, l.cell, gPlayerView[y][x], gPlayerShip[y][x], true, x == gLastAiX && y == gLastAiY);
      } else {
        drawCell(cx, cy, l.cell, gEnemyView[y][x], gEnemyShip[y][x], gGameOver != 0, x == gCursorX && y == gCursorY);
      }
    }
  }

  // Ship roster footer
  int32_t infoY = l.boardY + l.boardSize + 14;
  char rec[80];
  p = 0;
  p = x_append_str(rec, p, sizeof(rec), "W:");
  p = x_append_int(rec, p, sizeof(rec), (int32_t)gSave.wins, 0);
  p = x_append_str(rec, p, sizeof(rec), "  L:");
  p = x_append_int(rec, p, sizeof(rec), (int32_t)gSave.losses, 0);
  if (gSave.bestShots > 0) {
    p = x_append_str(rec, p, sizeof(rec), "  BEST:");
    p = x_append_int(rec, p, sizeof(rec), (int32_t)gSave.bestShots, 0);
  }
  int32_t rw = gfx_text_w(XSLATE_FONT_TILE, rec);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (l.sw - rw) / 2, infoY, 24, rec, 1);

  // Bottom action buttons
  int32_t b0 = l.margin;
  int32_t b1 = b0 + l.btnW + 10;
  int32_t b2 = b1 + l.btnW + 10;
  drawButton(b0, l.btnY, l.btnW, l.btnH, gViewFleet ? "RADAR" : "FLEET", gViewFleet != 0);
  drawButton(b1, l.btnY, l.btnW, l.btnH, "NEW", false);
  drawButton(b2, l.btnY, l.btnW, l.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
