#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int N = 6;

enum : uint8_t {
  CELL_EMPTY = 0,
  CELL_TRACK = 1,
  CELL_MARK = 2,
};

struct SaveData {
  uint32_t magic;
  uint32_t solved;
  uint32_t streak;
};

static uint32_t gRng = 0x54524149u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x67452301u;
  return gRng;
}

static uint8_t gSol[N][N];
static uint8_t gFixed[N][N];  // 1 = locked clue (A, B, or anchor)
static uint8_t gGrid[N][N];
static int gRowClue[N], gColClue[N];
static int gStartR = 0, gStartC = 0;
static int gEndR = N - 1, gEndC = N - 1;
static int gCurR = 0, gCurC = 0;
static int gToolMark = 0;
static int gSolved = 0;
static SaveData gSave = {0x54524B53u, 0, 0};

static constexpr int kDr[4] = {-1, 1, 0, 0};
static constexpr int kDc[4] = {0, 0, -1, 1};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x54524B53u) {
    gSave = tmp;
  }
}

static bool rowOk(int r) {
  int cnt = 0;
  for (int c = 0; c < N; ++c)
    if (gGrid[r][c] == CELL_TRACK) cnt++;
  return cnt == gRowClue[r];
}

static bool colOk(int c) {
  int cnt = 0;
  for (int r = 0; r < N; ++r)
    if (gGrid[r][c] == CELL_TRACK) cnt++;
  return cnt == gColClue[c];
}

static bool checkWin() {
  for (int i = 0; i < N; ++i) {
    if (!rowOk(i) || !colOk(i)) return false;
  }
  if (gGrid[gStartR][gStartC] != CELL_TRACK || gGrid[gEndR][gEndC] != CELL_TRACK) return false;

  // Verify every track forms a single non-branching path from A to B
  int totalTracks = 0;
  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      if (gGrid[r][c] != CELL_TRACK) continue;
      totalTracks++;
      int deg = 0;
      for (int d = 0; d < 4; ++d) {
        int nr = r + kDr[d], nc = c + kDc[d];
        if (nr >= 0 && nr < N && nc >= 0 && nc < N && gGrid[nr][nc] == CELL_TRACK) deg++;
      }
      bool isEnd = (r == gStartR && c == gStartC) || (r == gEndR && c == gEndC);
      if (isEnd && deg != 1) return false;
      if (!isEnd && deg != 2) return false;
    }
  }

  // BFS from A must visit every track cell and reach B
  uint8_t vis[N][N];
  x_memset(vis, 0, sizeof(vis));
  int qR[N * N], qC[N * N], head = 0, tail = 0;
  vis[gStartR][gStartC] = 1;
  qR[tail] = gStartR;
  qC[tail] = gStartC;
  tail++;
  int visited = 0;
  while (head < tail) {
    int r = qR[head], c = qC[head];
    head++;
    visited++;
    for (int d = 0; d < 4; ++d) {
      int nr = r + kDr[d], nc = c + kDc[d];
      if (nr >= 0 && nr < N && nc >= 0 && nc < N && !vis[nr][nc] && gGrid[nr][nc] == CELL_TRACK) {
        vis[nr][nc] = 1;
        qR[tail] = nr;
        qC[tail] = nc;
        tail++;
      }
    }
  }
  return visited == totalTracks && vis[gEndR][gEndC] == 1;
}

static void generatePuzzle() {
  // Build a guaranteed non-branching simple path from Left edge (A) to Right edge (B)
  int pathR[N * N], pathC[N * N], pathLen = 0;
  for (int attempt = 0; attempt < 200; ++attempt) {
    x_memset(gSol, 0, sizeof(gSol));
    int r = (int)(rngNext() % (uint32_t)N);
    int c = 0;
    pathLen = 0;
    gSol[r][c] = 1;
    pathR[pathLen] = r;
    pathC[pathLen] = c;
    pathLen++;

    bool reached = false;
    for (int step = 0; step < 30; ++step) {
      if (c == N - 1 && pathLen >= 10) {
        reached = true;
        break;
      }
      int candD[4], nCand = 0;
      for (int d = 0; d < 4; ++d) {
        int nr = r + kDr[d], nc = c + kDc[d];
        if (nr < 0 || nr >= N || nc < 0 || nc >= N || gSol[nr][nc]) continue;
        // Ensure nr,nc has no OTHER already-visited neighbor (prevents touching/branching)
        int adj = 0;
        for (int k = 0; k < 4; ++k) {
          int ar = nr + kDr[k], ac = nc + kDc[k];
          if (ar >= 0 && ar < N && ac >= 0 && ac < N && gSol[ar][ac]) adj++;
        }
        if (adj == 1) candD[nCand++] = d;
      }
      if (nCand == 0) break;
      int d = candD[rngNext() % (uint32_t)nCand];
      r += kDr[d];
      c += kDc[d];
      gSol[r][c] = 1;
      pathR[pathLen] = r;
      pathC[pathLen] = c;
      pathLen++;
    }
    if (reached && pathLen >= 11 && pathLen <= 20) break;
  }

  gStartR = pathR[0];
  gStartC = pathC[0];
  gEndR = pathR[pathLen - 1];
  gEndC = pathC[pathLen - 1];

  x_memset(gFixed, 0, sizeof(gFixed));
  x_memset(gGrid, CELL_EMPTY, sizeof(gGrid));
  gFixed[gStartR][gStartC] = 1;
  gFixed[gEndR][gEndC] = 1;
  gGrid[gStartR][gStartC] = CELL_TRACK;
  gGrid[gEndR][gEndC] = CELL_TRACK;

  // Reveal 2 middle anchor clues so puzzle is crisp & deductive
  if (pathLen > 6) {
    int a1 = pathLen / 3;
    int a2 = (pathLen * 2) / 3;
    gFixed[pathR[a1]][pathC[a1]] = 1;
    gGrid[pathR[a1]][pathC[a1]] = CELL_TRACK;
    gFixed[pathR[a2]][pathC[a2]] = 1;
    gGrid[pathR[a2]][pathC[a2]] = CELL_TRACK;
  }

  for (int r = 0; r < N; ++r) {
    gRowClue[r] = 0;
    for (int c = 0; c < N; ++c)
      if (gSol[r][c]) gRowClue[r]++;
  }
  for (int c = 0; c < N; ++c) {
    gColClue[c] = 0;
    for (int r = 0; r < N; ++r)
      if (gSol[r][c]) gColClue[c]++;
  }

  gSolved = 0;
  gCurR = gStartR;
  gCurC = gStartC;
}

static void toggleCell(int r, int c) {
  if (gSolved || r < 0 || r >= N || c < 0 || c >= N) return;
  if (gFixed[r][c]) return;
  gCurR = r;
  gCurC = c;
  if (gToolMark) {
    gGrid[r][c] = (gGrid[r][c] == CELL_MARK) ? CELL_EMPTY : CELL_MARK;
  } else {
    gGrid[r][c] = (gGrid[r][c] == CELL_TRACK) ? CELL_EMPTY : CELL_TRACK;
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
      if (gFixed[r][c]) continue;
      bool want = (gSol[r][c] == 1);
      bool has = (gGrid[r][c] == CELL_TRACK);
      if (want != has) {
        gGrid[r][c] = want ? CELL_TRACK : CELL_MARK;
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

static void drawTrackCell(int r, int c, int32_t x, int32_t y, int32_t cell) {
  int32_t mx = x + cell / 2;
  int32_t my = y + cell / 2;
  bool up = (r > 0 && gGrid[r - 1][c] == CELL_TRACK);
  bool dn = (r + 1 < N && gGrid[r + 1][c] == CELL_TRACK);
  bool lt = (c > 0 && gGrid[r][c - 1] == CELL_TRACK) || (r == gStartR && c == gStartC);
  bool rt = (c + 1 < N && gGrid[r][c + 1] == CELL_TRACK) || (r == gEndR && c == gEndC);

  // Center sleeper hub
  gfx_fill_rect(mx - 6, my - 6, 12, 12, 1);
  if (up) {
    gfx_fill_rect(mx - 6, y, 4, cell / 2, 1);
    gfx_fill_rect(mx + 2, y, 4, cell / 2, 1);
  }
  if (dn) {
    gfx_fill_rect(mx - 6, my, 4, cell / 2, 1);
    gfx_fill_rect(mx + 2, my, 4, cell / 2, 1);
  }
  if (lt) {
    gfx_fill_rect(x, my - 6, cell / 2, 4, 1);
    gfx_fill_rect(x, my + 2, cell / 2, 4, 1);
  }
  if (rt) {
    gfx_fill_rect(mx, my - 6, cell / 2, 4, 1);
    gfx_fill_rect(mx, my + 2, cell / 2, 4, 1);
  }

  if (r == gStartR && c == gStartC) {
    gfx_fill_rect(mx - 12, my - 12, 24, 24, 1);
    int32_t aw = gfx_text_w(XSLATE_FONT_TILE, "A");
    gfx_draw_caps_centered(XSLATE_FONT_TILE, mx - aw / 2, my - 12, 24, "A", 0);
  } else if (r == gEndR && c == gEndC) {
    gfx_fill_rect(mx - 12, my - 12, 24, 24, 1);
    int32_t bw = gfx_text_w(XSLATE_FONT_TILE, "B");
    gfx_draw_caps_centered(XSLATE_FONT_TILE, mx - bw / 2, my - 12, 24, "B", 0);
  } else if (gFixed[r][c]) {
    gfx_fill_rect(mx - 4, my - 4, 8, 8, 0);
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x54524149u;
  if (gRng == 0) gRng = 0x13243546u;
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
    if (gSolved)
      generatePuzzle();
    else
      toggleCell(gCurR, gCurC);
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
        int c = (tx - l.boardX) / l.cell;
        int r = (ty - l.boardY) / l.cell;
        toggleCell(r, c);
      }
      dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Layout l = computeLayout();
  gfx_clear(0);
  gfx_header_band("TRAIN TRACKS");

  char msg[80];
  size_t p = 0;
  if (gSolved) {
    p = x_append_str(msg, p, sizeof(msg), "ALL ABOARD! SOLVED (STREAK ");
    p = x_append_int(msg, p, sizeof(msg), (int32_t)gSave.streak, 0);
    p = x_append_str(msg, p, sizeof(msg), ")");
  } else {
    p = x_append_str(msg, p, sizeof(msg), "ROUTE A TO B   SOLVED:");
    p = x_append_int(msg, p, sizeof(msg), (int32_t)gSave.solved, 0);
  }
  int32_t mw = gfx_text_w(XSLATE_FONT_UI, msg);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (l.sw - mw) / 2, l.bodyTop + 8, 28, msg, 1);

  // Column clues (top) & Row clues (left)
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

  // Board grid
  gfx_rect(l.boardX, l.boardY, l.boardSize, l.boardSize, 3, 1);
  for (int i = 1; i < N; ++i) {
    gfx_line(l.boardX + i * l.cell, l.boardY, l.boardX + i * l.cell, l.boardY + l.boardSize, 1);
    gfx_line(l.boardX, l.boardY + i * l.cell, l.boardX + l.boardSize, l.boardY + i * l.cell, 1);
  }

  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      int32_t cx = l.boardX + c * l.cell;
      int32_t cy = l.boardY + r * l.cell;
      if (gGrid[r][c] == CELL_TRACK) {
        drawTrackCell(r, c, cx, cy, l.cell);
      } else if (gGrid[r][c] == CELL_MARK) {
        int32_t pad = l.cell / 3;
        gfx_line(cx + pad, cy + pad, cx + l.cell - pad, cy + l.cell - pad, 1);
        gfx_line(cx + l.cell - pad, cy + pad, cx + pad, cy + l.cell - pad, 1);
      }
      if (!gSolved && r == gCurR && c == gCurC) {
        gfx_rect(cx + 2, cy + 2, l.cell - 4, l.cell - 4, 2, 1);
      }
    }
  }

  // Bottom bar: [TRACK/MARK] [HINT] [NEW] [EXIT]
  int32_t bx = l.margin;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gToolMark ? "MARK X" : "TRACK", gToolMark != 0);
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
