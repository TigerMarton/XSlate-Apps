#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int N = 6;

enum : uint8_t {
  CELL_EMPTY = 0,
  CELL_WALL = 1,
  CELL_FLOOR = 2,
};

struct SaveData {
  uint32_t magic;
  uint32_t solved;
  uint32_t streak;
};

static uint32_t gRng = 0x44554E47u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x51739284u;
  return gRng;
}

static uint8_t gSolWall[N][N];  // 1 = wall, 0 = floor
static uint8_t gMonster[N][N];  // 1 = monster (must be floor with exactly 3 walls around it)
static uint8_t gGrid[N][N];
static int gRowClue[N], gColClue[N];
static int gCurR = 0, gCurC = 0;
static int gToolFloor = 0;  // 0 = WALL, 1 = MARK FLOOR
static int gSolved = 0;
static SaveData gSave = {0x444E4731u, 0, 0};

static constexpr int kDr[4] = {-1, 1, 0, 0};
static constexpr int kDc[4] = {0, 0, -1, 1};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x444E4731u) {
    gSave = tmp;
  }
}

static bool rowOk(int r) {
  int w = 0;
  for (int c = 0; c < N; ++c)
    if (gGrid[r][c] == CELL_WALL) w++;
  return w == gRowClue[r];
}

static bool colOk(int c) {
  int w = 0;
  for (int r = 0; r < N; ++r)
    if (gGrid[r][c] == CELL_WALL) w++;
  return w == gColClue[c];
}

static int wallDegree(const uint8_t wallMap[N][N], int r, int c) {
  int w = 0;
  for (int d = 0; d < 4; ++d) {
    int nr = r + kDr[d], nc = c + kDc[d];
    if (nr < 0 || nr >= N || nc < 0 || nc >= N || wallMap[nr][nc]) w++;
  }
  return w;
}

static bool checkWin() {
  for (int i = 0; i < N; ++i)
    if (!rowOk(i) || !colOk(i)) return false;

  uint8_t wmap[N][N];
  int openCount = 0, startR = -1, startC = -1;
  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      wmap[r][c] = (gGrid[r][c] == CELL_WALL) ? 1 : 0;
      if (gMonster[r][c] && wmap[r][c]) return false;
      if (!wmap[r][c]) {
        openCount++;
        if (startR < 0) {
          startR = r;
          startC = c;
        }
      }
    }
  }
  if (openCount == 0) return false;

  // Every monster must be in a dead-end (3 surrounding walls)
  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      if (gMonster[r][c] && wallDegree(wmap, r, c) != 3) return false;
    }
  }

  // All open floor cells must be connected
  uint8_t vis[N][N];
  x_memset(vis, 0, sizeof(vis));
  int qR[N * N], qC[N * N], head = 0, tail = 0;
  vis[startR][startC] = 1;
  qR[tail] = startR;
  qC[tail] = startC;
  tail++;
  int visited = 0;
  while (head < tail) {
    int r = qR[head], c = qC[head];
    head++;
    visited++;
    for (int d = 0; d < 4; ++d) {
      int nr = r + kDr[d], nc = c + kDc[d];
      if (nr >= 0 && nr < N && nc >= 0 && nc < N && !vis[nr][nc] && !wmap[nr][nc]) {
        vis[nr][nc] = 1;
        qR[tail] = nr;
        qC[tail] = nc;
        tail++;
      }
    }
  }
  return visited == openCount;
}

static void generatePuzzle() {
  // Carve a connected spanning tree of corridors + a few loops, place monsters at dead ends
  x_memset(gSolWall, 1, sizeof(gSolWall));
  x_memset(gMonster, 0, sizeof(gMonster));
  x_memset(gGrid, CELL_EMPTY, sizeof(gGrid));

  int cr = (int)(rngNext() % (uint32_t)N);
  int cc = (int)(rngNext() % (uint32_t)N);
  gSolWall[cr][cc] = 0;
  int open = 1;

  for (int tries = 0; tries < 500 && open < 20; ++tries) {
    int r = (int)(rngNext() % (uint32_t)N);
    int c = (int)(rngNext() % (uint32_t)N);
    if (gSolWall[r][c] == 0) continue;
    int adjOpen = 0;
    for (int d = 0; d < 4; ++d) {
      int nr = r + kDr[d], nc = c + kDc[d];
      if (nr >= 0 && nr < N && nc >= 0 && nc < N && gSolWall[nr][nc] == 0) adjOpen++;
    }
    if (adjOpen == 1) {
      gSolWall[r][c] = 0;
      open++;
    }
  }

  // Mark dead ends as monsters (up to 4)
  int monsters = 0;
  for (int r = 0; r < N && monsters < 4; ++r) {
    for (int c = 0; c < N && monsters < 4; ++c) {
      if (gSolWall[r][c] == 0 && wallDegree(gSolWall, r, c) == 3) {
        gMonster[r][c] = 1;
        gGrid[r][c] = CELL_FLOOR;
        monsters++;
      }
    }
  }

  for (int r = 0; r < N; ++r) {
    gRowClue[r] = 0;
    for (int c = 0; c < N; ++c)
      if (gSolWall[r][c]) gRowClue[r]++;
  }
  for (int c = 0; c < N; ++c) {
    gColClue[c] = 0;
    for (int r = 0; r < N; ++r)
      if (gSolWall[r][c]) gColClue[c]++;
  }

  gSolved = 0;
  gCurR = 0;
  gCurC = 0;
}

static void toggleCell(int r, int c) {
  if (gSolved || r < 0 || r >= N || c < 0 || c >= N) return;
  if (gMonster[r][c]) return;
  gCurR = r;
  gCurC = c;
  if (gToolFloor) {
    gGrid[r][c] = (gGrid[r][c] == CELL_FLOOR) ? CELL_EMPTY : CELL_FLOOR;
  } else {
    gGrid[r][c] = (gGrid[r][c] == CELL_WALL) ? CELL_EMPTY : CELL_WALL;
  }
  if (checkWin()) {
    gSolved = 1;
    gSave.solved++;
    gSave.streak++;
    saveStats();
  }
}

static void applyHint() {
  if (gSolved) return;
  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      if (gMonster[r][c]) continue;
      bool wantW = (gSolWall[r][c] == 1);
      bool hasW = (gGrid[r][c] == CELL_WALL);
      if (wantW != hasW) {
        gGrid[r][c] = wantW ? CELL_WALL : CELL_FLOOR;
        gCurR = r;
        gCurC = c;
        if (checkWin()) {
          gSolved = 1;
          gSave.solved++;
          gSave.streak++;
          saveStats();
        }
        return;
      }
    }
  }
}

struct Layout {
  int32_t sw, sh, margin, bodyTop;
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
  l.btnW = (l.sw - 2 * l.margin - 24) / 4;

  int32_t availW = l.sw - 2 * l.margin - 48;
  int32_t availH = l.btnY - l.bodyTop - 130;
  int32_t side = x_min(availW, availH);
  l.cell = x_max(40, side / N);
  l.boardSize = l.cell * N;
  l.boardX = (l.sw - l.boardSize) / 2 + 16;
  l.boardY = l.bodyTop + 92;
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
  gRng = (uint32_t)sys_seed() ^ 0x44554E47u;
  if (gRng == 0) gRng = 0x99112233u;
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
    gCurC = (gCurC + N - 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    gCurC = (gCurC + 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_UP)) {
    gCurR = (gCurR + N - 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    gCurR = (gCurR + 1) % N;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gSolved) generatePuzzle();
    else toggleCell(gCurR, gCurC);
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
            gToolFloor = !gToolFloor;
            dirty = true;
          } else if (i == 1) {
            applyHint();
            dirty = true;
          } else if (i == 2) {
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
        toggleCell((ty - l.boardY) / l.cell, (tx - l.boardX) / l.cell);
      }
      dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Layout l = computeLayout();
  gfx_clear(0);
  gfx_header_band("D&DIAGRAMS");

  char msg[80];
  size_t p = 0;
  if (gSolved) {
    p = x_append_str(msg, p, sizeof(msg), "DUNGEON MAPPED! (STREAK ");
    p = x_append_int(msg, p, sizeof(msg), (int32_t)gSave.streak, 0);
    x_append_str(msg, p, sizeof(msg), ")");
  } else {
    p = x_append_str(msg, p, sizeof(msg), "PLACE WALLS - TRAP M IN DEAD ENDS (");
    p = x_append_int(msg, p, sizeof(msg), (int32_t)gSave.solved, 0);
    x_append_str(msg, p, sizeof(msg), ")");
  }
  int32_t mw = gfx_text_w(XSLATE_FONT_TILE, msg);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (l.sw - mw) / 2, l.bodyTop + 10, 26, msg, 1);

  for (int i = 0; i < N; ++i) {
    char num[4];
    x_append_int(num, 0, sizeof(num), gColClue[i], 0);
    int32_t nw = gfx_text_w(XSLATE_FONT_UI, num);
    int32_t cx = l.boardX + i * l.cell;
    bool cok = colOk(i);
    if (cok) gfx_fill_rect(cx + 8, l.boardY - 34, l.cell - 16, 28, 1);
    gfx_draw_caps_centered(XSLATE_FONT_UI, cx + (l.cell - nw) / 2, l.boardY - 34, 28, num, cok ? 0 : 1);

    x_append_int(num, 0, sizeof(num), gRowClue[i], 0);
    nw = gfx_text_w(XSLATE_FONT_UI, num);
    int32_t ry = l.boardY + i * l.cell;
    bool rok = rowOk(i);
    if (rok) gfx_fill_rect(l.boardX - 36, ry + 8, 28, l.cell - 16, 1);
    gfx_draw_caps_centered(XSLATE_FONT_UI, l.boardX - 36 + (28 - nw) / 2, ry, l.cell, num, rok ? 0 : 1);
  }

  gfx_rect(l.boardX, l.boardY, l.boardSize, l.boardSize, 3, 1);
  for (int i = 1; i < N; ++i) {
    gfx_line(l.boardX + i * l.cell, l.boardY, l.boardX + i * l.cell, l.boardY + l.boardSize, 1);
    gfx_line(l.boardX, l.boardY + i * l.cell, l.boardX + l.boardSize, l.boardY + i * l.cell, 1);
  }

  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      int32_t cx = l.boardX + c * l.cell;
      int32_t cy = l.boardY + r * l.cell;
      if (gMonster[r][c]) {
        int32_t w = gfx_text_w(XSLATE_FONT_LARGE, "M");
        gfx_draw_caps_centered(XSLATE_FONT_LARGE, cx + (l.cell - w) / 2, cy, l.cell, "M", 1);
      } else if (gGrid[r][c] == CELL_WALL) {
        gfx_fill_rect(cx + 3, cy + 3, l.cell - 6, l.cell - 6, 1);
      } else if (gGrid[r][c] == CELL_FLOOR) {
        gfx_fill_rect(cx + l.cell / 2 - 3, cy + l.cell / 2 - 3, 6, 6, 1);
      }
      if (!gSolved && r == gCurR && c == gCurC) {
        gfx_rect(cx + 2, cy + 2, l.cell - 4, l.cell - 4, 2, 1);
      }
    }
  }

  int32_t bx = l.margin;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gToolFloor ? "FLOOR" : "WALL", gToolFloor != 0);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "HINT", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "NEW", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
