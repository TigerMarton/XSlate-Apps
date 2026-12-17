#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int MAX_N = 8;

enum : uint8_t {
  CELL_EMPTY = 0,
  CELL_FILL = 1,
  CELL_MARK = 2,
};

struct SaveData {
  uint32_t magic;
  uint32_t solved5;
  uint32_t solved8;
  uint32_t streak;
};

static uint32_t gRng = 0x9E3779B9u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0xA5A55A5Au;
  return gRng;
}

static int gSize = 5;  // 5 or 8
static uint8_t gSol[MAX_N][MAX_N];
static uint8_t gGrid[MAX_N][MAX_N];
static int gRowClues[MAX_N][4], gRowCnt[MAX_N];
static int gColClues[MAX_N][4], gColCnt[MAX_N];
static int gCurX = 0, gCurY = 0;
static int gToolMark = 0;  // 0 = FILL, 1 = MARK X
static int gSolved = 0;
static int gHintsUsed = 0;
static SaveData gSave = {0x50494352u, 0, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x50494352u) {
    gSave = tmp;
  }
}

static int computeLineClues(const uint8_t* line, int n, int out[4]) {
  int cnt = 0, run = 0;
  for (int i = 0; i < n; ++i) {
    if (line[i] == 1) {
      run++;
    } else if (run > 0) {
      if (cnt < 4) out[cnt++] = run;
      run = 0;
    }
  }
  if (run > 0 && cnt < 4) out[cnt++] = run;
  if (cnt == 0) {
    out[0] = 0;
    cnt = 1;
  }
  return cnt;
}

static bool lineMatchesClue(const uint8_t* line, int n, const int clue[4], int clueCnt) {
  int cur[4];
  int cnt = computeLineClues(line, n, cur);
  if (cnt != clueCnt) return false;
  for (int i = 0; i < cnt; ++i)
    if (cur[i] != clue[i]) return false;
  return true;
}

static bool rowSatisfied(int y) {
  uint8_t line[MAX_N];
  for (int x = 0; x < gSize; ++x) line[x] = (gGrid[y][x] == CELL_FILL) ? 1 : 0;
  return lineMatchesClue(line, gSize, gRowClues[y], gRowCnt[y]);
}

static bool colSatisfied(int x) {
  uint8_t line[MAX_N];
  for (int y = 0; y < gSize; ++y) line[y] = (gGrid[y][x] == CELL_FILL) ? 1 : 0;
  return lineMatchesClue(line, gSize, gColClues[x], gColCnt[x]);
}

static void checkSolved() {
  for (int i = 0; i < gSize; ++i) {
    if (!rowSatisfied(i) || !colSatisfied(i)) return;
  }
  if (!gSolved) {
    gSolved = 1;
    if (gSize == 5)
      gSave.solved5++;
    else
      gSave.solved8++;
    gSave.streak++;
    saveStats();
  }
}

static void generatePuzzle() {
  x_memset(gSol, 0, sizeof(gSol));
  x_memset(gGrid, CELL_EMPTY, sizeof(gGrid));
  int targetFill = (gSize == 5) ? 14 : 36;
  int filled = 0;
  // Seed a connected organic shape so puzzles feel interesting & solvable
  int sx = (int)(rngNext() % (uint32_t)gSize);
  int sy = (int)(rngNext() % (uint32_t)gSize);
  gSol[sy][sx] = 1;
  filled = 1;

  for (int tries = 0; tries < 600 && filled < targetFill; ++tries) {
    int x = (int)(rngNext() % (uint32_t)gSize);
    int y = (int)(rngNext() % (uint32_t)gSize);
    if (gSol[y][x]) continue;
    int adj = 0;
    if (x > 0 && gSol[y][x - 1]) adj++;
    if (x + 1 < gSize && gSol[y][x + 1]) adj++;
    if (y > 0 && gSol[y - 1][x]) adj++;
    if (y + 1 < gSize && gSol[y + 1][x]) adj++;
    if (adj > 0 || (rngNext() % 5u) == 0u) {
      gSol[y][x] = 1;
      filled++;
    }
  }

  for (int y = 0; y < gSize; ++y) {
    gRowCnt[y] = computeLineClues(gSol[y], gSize, gRowClues[y]);
  }
  for (int x = 0; x < gSize; ++x) {
    uint8_t col[MAX_N];
    for (int y = 0; y < gSize; ++y) col[y] = gSol[y][x];
    gColCnt[x] = computeLineClues(col, gSize, gColClues[x]);
  }

  gSolved = 0;
  gHintsUsed = 0;
  gCurX = 0;
  gCurY = 0;
}

static void applyCell(int x, int y) {
  if (gSolved || x < 0 || x >= gSize || y < 0 || y >= gSize) return;
  gCurX = x;
  gCurY = y;
  if (gToolMark) {
    gGrid[y][x] = (gGrid[y][x] == CELL_MARK) ? CELL_EMPTY : CELL_MARK;
  } else {
    gGrid[y][x] = (gGrid[y][x] == CELL_FILL) ? CELL_EMPTY : CELL_FILL;
  }
  checkSolved();
}

static void applyHint() {
  if (gSolved) return;
  // Find first mismatched cell
  for (int y = 0; y < gSize; ++y) {
    for (int x = 0; x < gSize; ++x) {
      bool want = (gSol[y][x] == 1);
      bool has = (gGrid[y][x] == CELL_FILL);
      if (want != has) {
        gGrid[y][x] = want ? CELL_FILL : CELL_MARK;
        gCurX = x;
        gCurY = y;
        gHintsUsed++;
        checkSolved();
        return;
      }
    }
  }
}

struct Layout {
  int32_t sw, sh, margin, bodyTop;
  int32_t clueLeft, clueTop;
  int32_t boardX, boardY, cell, boardSize;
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
  l.clueLeft = (gSize == 5) ? 76 : 92;
  l.clueTop = (gSize == 5) ? 72 : 94;

  int32_t availW = l.sw - 2 * l.margin - l.clueLeft;
  int32_t availH = l.btnY - l.bodyTop - 72 - l.clueTop;
  int32_t side = x_min(availW, availH);
  l.cell = x_max(28, side / gSize);
  l.boardSize = l.cell * gSize;
  int32_t totalW = l.clueLeft + l.boardSize;
  l.boardX = (l.sw - totalW) / 2 + l.clueLeft;
  l.boardY = l.bodyTop + 44 + l.clueTop;
  l.btnW = (l.sw - 2 * l.margin - 24) / 4;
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
  gRng = (uint32_t)sys_seed() ^ 0x243F6A88u;
  if (gRng == 0) gRng = 0xDEADBEEFu;
  loadStats();
  generatePuzzle();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_LEFT)) {
    gCurX = (gCurX + gSize - 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    gCurX = (gCurX + 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_UP)) {
    gCurY = (gCurY + gSize - 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    gCurY = (gCurY + 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gSolved)
      generatePuzzle();
    else
      applyCell(gCurX, gCurY);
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
            gToolMark = !gToolMark;
            dirty = true;
          } else if (i == 1) {
            applyHint();
            dirty = true;
          } else if (i == 2) {
            gSize = (gSize == 5) ? 8 : 5;
            generatePuzzle();
            dirty = true;
          } else if (i == 3) {
            sys_leave();
            return;
          }
          break;
        }
        bx += l.btnW + 8;
      }
    } else if (tx >= l.boardX && tx < l.boardX + l.boardSize && ty >= l.boardY && ty < l.boardY + l.boardSize) {
      if (gSolved) {
        generatePuzzle();
      } else {
        int gx = (tx - l.boardX) / l.cell;
        int gy = (ty - l.boardY) / l.cell;
        applyCell(gx, gy);
      }
      dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Layout l = computeLayout();
  gfx_clear(0);
  gfx_header_band(gSize == 5 ? "PICROSS 5X5" : "PICROSS 8X8");

  // Status banner
  char msg[80];
  size_t p = 0;
  if (gSolved) {
    p = x_append_str(msg, p, sizeof(msg), "SOLVED! TAP BOARD FOR NEXT  (STREAK ");
    p = x_append_int(msg, p, sizeof(msg), (int32_t)gSave.streak, 0);
    p = x_append_str(msg, p, sizeof(msg), ")");
  } else {
    p = x_append_str(msg, p, sizeof(msg), "5X5:");
    p = x_append_int(msg, p, sizeof(msg), (int32_t)gSave.solved5, 0);
    p = x_append_str(msg, p, sizeof(msg), "  8X8:");
    p = x_append_int(msg, p, sizeof(msg), (int32_t)gSave.solved8, 0);
    p = x_append_str(msg, p, sizeof(msg), "  MODE: ");
    p = x_append_str(msg, p, sizeof(msg), gToolMark ? "MARK X" : "FILL");
  }
  int32_t mw = gfx_text_w(XSLATE_FONT_TILE, msg);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (l.sw - mw) / 2, l.bodyTop + 8, 26, msg, 1);

  // Row clues (left of board)
  for (int y = 0; y < gSize; ++y) {
    char buf[24];
    size_t bp = 0;
    for (int i = 0; i < gRowCnt[y]; ++i) {
      if (i > 0) bp = x_append_str(buf, bp, sizeof(buf), " ");
      bp = x_append_int(buf, bp, sizeof(buf), gRowClues[y][i], 0);
    }
    bool done = rowSatisfied(y);
    int32_t cw = gfx_text_w(XSLATE_FONT_TILE, buf);
    int32_t ry = l.boardY + y * l.cell;
    if (done) {
      gfx_fill_rect(l.boardX - cw - 12, ry + 4, cw + 8, l.cell - 8, 1);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, l.boardX - cw - 8, ry, l.cell, buf, 0);
    } else {
      gfx_draw_caps_centered(XSLATE_FONT_TILE, l.boardX - cw - 8, ry, l.cell, buf, 1);
    }
  }

  // Column clues (above board)
  for (int x = 0; x < gSize; ++x) {
    bool done = colSatisfied(x);
    int32_t cx = l.boardX + x * l.cell;
    int32_t step = 20;
    int32_t topY = l.boardY - gColCnt[x] * step - 4;
    if (done) {
      gfx_fill_rect(cx + 4, topY, l.cell - 8, gColCnt[x] * step, 1);
    }
    for (int i = 0; i < gColCnt[x]; ++i) {
      char num[4];
      x_append_int(num, 0, sizeof(num), gColClues[x][i], 0);
      int32_t nw = gfx_text_w(XSLATE_FONT_TILE, num);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, cx + (l.cell - nw) / 2, topY + i * step, step, num, done ? 0 : 1);
    }
  }

  // Grid border and lines
  gfx_rect(l.boardX, l.boardY, l.boardSize, l.boardSize, 3, 1);
  for (int i = 1; i < gSize; ++i) {
    int thick = (gSize == 8 && i == 4) ? 2 : 1;
    for (int t = 0; t < thick; ++t) {
      gfx_line(l.boardX + i * l.cell + t, l.boardY, l.boardX + i * l.cell + t, l.boardY + l.boardSize, 1);
      gfx_line(l.boardX, l.boardY + i * l.cell + t, l.boardX + l.boardSize, l.boardY + i * l.cell + t, 1);
    }
  }

  // Cells
  for (int y = 0; y < gSize; ++y) {
    for (int x = 0; x < gSize; ++x) {
      int32_t cx = l.boardX + x * l.cell;
      int32_t cy = l.boardY + y * l.cell;
      if (gGrid[y][x] == CELL_FILL) {
        gfx_fill_rect(cx + 4, cy + 4, l.cell - 8, l.cell - 8, 1);
      } else if (gGrid[y][x] == CELL_MARK) {
        int32_t pad = l.cell / 4;
        gfx_line(cx + pad, cy + pad, cx + l.cell - pad, cy + l.cell - pad, 1);
        gfx_line(cx + l.cell - pad, cy + pad, cx + pad, cy + l.cell - pad, 1);
      }
      if (!gSolved && x == gCurX && y == gCurY) {
        gfx_rect(cx + 2, cy + 2, l.cell - 4, l.cell - 4, 2, 1);
      }
    }
  }

  // Bottom bar: [FILL/MARK] [HINT] [5X5/8X8] [EXIT]
  int32_t bx = l.margin;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gToolMark ? "MARK X" : "FILL", gToolMark != 0);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "HINT", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gSize == 5 ? "8X8" : "5X5", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
