#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int N = 9;
// 0 = empty, 1 = BLACK, 2 = WHITE

struct SaveData {
  uint32_t magic;
  uint32_t blackWins;
  uint32_t whiteWins;
};

static uint32_t gRng = 0x5A17E123u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x87654321u;
  return gRng;
}

static uint8_t gBoard[N][N];
static uint8_t gPrevBoard[N][N];
static int gTurn = 1;
static int gVsAi = 1;
static int gCapBlack = 0;  // stones captured BY black
static int gCapWhite = 0;  // stones captured BY white
static int gConsecPasses = 0;
static int gGameOver = 0;
static int gLastR = -1, gLastC = -1;
static int gCurR = 4, gCurC = 4;
static char gStatus[64] = "BLACK TO PLAY";
static SaveData gSave = {0x474F3939u, 0, 0};

static constexpr int kDr[4] = {-1, 1, 0, 0};
static constexpr int kDc[4] = {0, 0, -1, 1};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x474F3939u) {
    gSave = tmp;
  }
}

static void setStatus(const char* s) {
  size_t i = 0;
  while (s[i] && i + 1 < sizeof(gStatus)) {
    gStatus[i] = s[i];
    ++i;
  }
  gStatus[i] = '\0';
}

static int countGroupLiberties(const uint8_t b[N][N], int sr, int sc, int* groupSize, uint8_t outGroup[N][N]) {
  uint8_t color = b[sr][sc];
  if (color == 0) return 0;
  uint8_t vis[N][N];
  uint8_t libVis[N][N];
  x_memset(vis, 0, sizeof(vis));
  x_memset(libVis, 0, sizeof(libVis));
  if (outGroup) x_memset(outGroup, 0, N * N);

  int qR[N * N], qC[N * N], head = 0, tail = 0;
  vis[sr][sc] = 1;
  qR[tail] = sr;
  qC[tail] = sc;
  tail++;
  int libs = 0, gsz = 0;

  while (head < tail) {
    int r = qR[head], c = qC[head];
    head++;
    gsz++;
    if (outGroup) outGroup[r][c] = 1;
    for (int d = 0; d < 4; ++d) {
      int nr = r + kDr[d], nc = c + kDc[d];
      if (nr < 0 || nr >= N || nc < 0 || nc >= N) continue;
      if (b[nr][nc] == 0) {
        if (!libVis[nr][nc]) {
          libVis[nr][nc] = 1;
          libs++;
        }
      } else if (b[nr][nc] == color && !vis[nr][nc]) {
        vis[nr][nc] = 1;
        qR[tail] = nr;
        qC[tail] = nc;
        tail++;
      }
    }
  }
  if (groupSize) *groupSize = gsz;
  return libs;
}

static bool boardsEqual(const uint8_t a[N][N], const uint8_t b[N][N]) {
  for (int r = 0; r < N; ++r)
    for (int c = 0; c < N; ++c)
      if (a[r][c] != b[r][c]) return false;
  return true;
}

// Try playing at (r,c) on a scratch copy. Returns captured count, or -1 if illegal.
static int tryPlay(const uint8_t cur[N][N], const uint8_t prev[N][N], int r, int c, uint8_t color, uint8_t out[N][N]) {
  if (r < 0 || r >= N || c < 0 || c >= N || cur[r][c] != 0) return -1;
  x_memcpy(out, cur, N * N);
  out[r][c] = color;
  uint8_t opp = (color == 1) ? 2 : 1;
  int captured = 0;

  for (int d = 0; d < 4; ++d) {
    int nr = r + kDr[d], nc = c + kDc[d];
    if (nr < 0 || nr >= N || nc < 0 || nc >= N) continue;
    if (out[nr][nc] == opp) {
      uint8_t grp[N][N];
      int gsz = 0;
      if (countGroupLiberties(out, nr, nc, &gsz, grp) == 0) {
        for (int rr = 0; rr < N; ++rr)
          for (int cc = 0; cc < N; ++cc)
            if (grp[rr][cc]) out[rr][cc] = 0;
        captured += gsz;
      }
    }
  }

  // Suicide check
  if (countGroupLiberties(out, r, c, nullptr, nullptr) == 0) return -1;
  // Ko check
  if (boardsEqual(out, prev)) return -1;
  return captured;
}

static void scoreGame() {
  int bScore = 0, wScore = 0;
  uint8_t vis[N][N];
  x_memset(vis, 0, sizeof(vis));

  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      if (gBoard[r][c] == 1)
        bScore++;
      else if (gBoard[r][c] == 2)
        wScore++;
      else if (!vis[r][c]) {
        // Flood empty territory
        int qR[N * N], qC[N * N], head = 0, tail = 0;
        vis[r][c] = 1;
        qR[tail] = r;
        qC[tail] = c;
        tail++;
        int region = 0;
        bool touchB = false, touchW = false;
        while (head < tail) {
          int cr = qR[head], cc = qC[head];
          head++;
          region++;
          for (int d = 0; d < 4; ++d) {
            int nr = cr + kDr[d], nc = cc + kDc[d];
            if (nr < 0 || nr >= N || nc < 0 || nc >= N) continue;
            if (gBoard[nr][nc] == 1)
              touchB = true;
            else if (gBoard[nr][nc] == 2)
              touchW = true;
            else if (!vis[nr][nc]) {
              vis[nr][nc] = 1;
              qR[tail] = nr;
              qC[tail] = nc;
              tail++;
            }
          }
        }
        if (touchB && !touchW) bScore += region;
        if (touchW && !touchB) wScore += region;
      }
    }
  }

  // Chinese area scoring + 5.5 komi for White (bScore*2 vs wScore*2 + 11)
  int b2 = bScore * 2;
  int w2 = wScore * 2 + 11;
  gGameOver = 1;
  if (b2 > w2) {
    gSave.blackWins++;
    saveStats();
  } else {
    gSave.whiteWins++;
    saveStats();
  }

  char buf[64];
  size_t p = 0;
  p = x_append_str(buf, p, sizeof(buf), b2 > w2 ? "BLACK WINS " : "WHITE WINS ");
  p = x_append_int(buf, p, sizeof(buf), bScore, 0);
  p = x_append_str(buf, p, sizeof(buf), "-");
  p = x_append_int(buf, p, sizeof(buf), wScore, 0);
  p = x_append_str(buf, p, sizeof(buf), ".5");
  setStatus(buf);
}

static bool isOwnEye(const uint8_t b[N][N], int r, int c, uint8_t color) {
  for (int d = 0; d < 4; ++d) {
    int nr = r + kDr[d], nc = c + kDc[d];
    if (nr >= 0 && nr < N && nc >= 0 && nc < N && b[nr][nc] != color) return false;
  }
  return true;
}

static void aiMove() {
  int bestScore = -100000;
  int bestR = -1, bestC = -1;
  uint8_t nextB[N][N];

  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      if (gBoard[r][c] != 0) continue;
      if (isOwnEye(gBoard, r, c, 2)) continue;
      int cap = tryPlay(gBoard, gPrevBoard, r, c, 2, nextB);
      if (cap < 0) continue;

      int myLibs = countGroupLiberties(nextB, r, c, nullptr, nullptr);
      int score = cap * 350 + (int)(rngNext() & 15u);
      if (myLibs == 1 && cap == 0) score -= 240;  // avoid self-atari
      if (myLibs >= 3) score += 25;

      // Check if we put enemy in atari or save our own atari group
      for (int d = 0; d < 4; ++d) {
        int nr = r + kDr[d], nc = c + kDc[d];
        if (nr < 0 || nr >= N || nc < 0 || nc >= N) continue;
        if (gBoard[nr][nc] == 1) {
          int oppLibsAfter = countGroupLiberties(nextB, nr, nc, nullptr, nullptr);
          if (oppLibsAfter == 1) score += 160;
          else if (oppLibsAfter == 2) score += 35;
        } else if (gBoard[nr][nc] == 2) {
          int beforeLibs = countGroupLiberties(gBoard, nr, nc, nullptr, nullptr);
          if (beforeLibs == 1 && myLibs >= 2) score += 260;
        }
      }

      // Prefer 3rd/4th line & star points early
      int dr = (r < 4) ? r : (8 - r);
      int dc = (c < 4) ? c : (8 - c);
      if (dr >= 2 && dc >= 2) score += 30;
      if ((r == 2 || r == 6 || r == 4) && (c == 2 || c == 6 || c == 4)) score += 18;

      if (score > bestScore) {
        bestScore = score;
        bestR = r;
        bestC = c;
      }
    }
  }

  if (bestR < 0 || bestScore < -100) {
    gConsecPasses++;
    if (gConsecPasses >= 2) {
      scoreGame();
    } else {
      gTurn = 1;
      setStatus("WHITE PASSED - BLACK TURN");
    }
    return;
  }

  int cap = tryPlay(gBoard, gPrevBoard, bestR, bestC, 2, nextB);
  x_memcpy(gPrevBoard, gBoard, sizeof(gBoard));
  x_memcpy(gBoard, nextB, sizeof(gBoard));
  gCapWhite += cap;
  gConsecPasses = 0;
  gLastR = bestR;
  gLastC = bestC;
  gCurR = bestR;
  gCurC = bestC;
  gTurn = 1;
  setStatus(cap > 0 ? "WHITE CAPTURED! BLACK TURN" : "BLACK TO PLAY");
}

static void startNewGame() {
  x_memset(gBoard, 0, sizeof(gBoard));
  x_memset(gPrevBoard, 0, sizeof(gPrevBoard));
  gTurn = 1;
  gCapBlack = gCapWhite = 0;
  gConsecPasses = 0;
  gGameOver = 0;
  gLastR = gLastC = -1;
  gCurR = gCurC = 4;
  setStatus("BLACK TO PLAY");
}

static void playMove(int r, int c) {
  if (gGameOver) return;
  uint8_t nextB[N][N];
  int cap = tryPlay(gBoard, gPrevBoard, r, c, (uint8_t)gTurn, nextB);
  if (cap < 0) {
    setStatus("ILLEGAL MOVE (KO / SUICIDE)");
    return;
  }
  x_memcpy(gPrevBoard, gBoard, sizeof(gBoard));
  x_memcpy(gBoard, nextB, sizeof(gBoard));
  if (gTurn == 1)
    gCapBlack += cap;
  else
    gCapWhite += cap;
  gConsecPasses = 0;
  gLastR = r;
  gLastC = c;
  gCurR = r;
  gCurC = c;
  gTurn = (gTurn == 1) ? 2 : 1;
  if (gVsAi && gTurn == 2) {
    aiMove();
  } else {
    setStatus(gTurn == 1 ? "BLACK TO PLAY" : "WHITE TO PLAY");
  }
}

static void passTurn() {
  if (gGameOver) return;
  gConsecPasses++;
  if (gConsecPasses >= 2) {
    scoreGame();
    return;
  }
  gTurn = (gTurn == 1) ? 2 : 1;
  if (gVsAi && gTurn == 2) {
    aiMove();
  } else {
    setStatus(gTurn == 1 ? "WHITE PASSED - BLACK TURN" : "BLACK PASSED - WHITE TURN");
  }
}

struct Layout {
  int32_t sw, sh, margin, bodyTop;
  int32_t boardX, boardY, step, boardSize;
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

  int32_t availW = l.sw - 2 * l.margin - 24;
  int32_t availH = l.btnY - l.bodyTop - 110;
  int32_t side = x_min(availW, availH);
  l.step = x_max(32, side / N);
  l.boardSize = l.step * (N - 1);
  l.boardX = (l.sw - l.boardSize) / 2;
  l.boardY = l.bodyTop + 72 + (availH - l.boardSize) / 2;
  return l;
}

static void drawDisc(int32_t cx, int32_t cy, int32_t r, bool filled, bool mark) {
  for (int32_t y = -r; y <= r; ++y) {
    for (int32_t x = -r; x <= r; ++x) {
      int32_t d2 = x * x + y * y;
      if (d2 > r * r) continue;
      if (filled) {
        gfx_pixel(cx + x, cy + y, 1);
      } else {
        gfx_pixel(cx + x, cy + y, d2 >= (r - 2) * (r - 2) ? 1 : 0);
      }
    }
  }
  if (mark) {
    gfx_fill_rect(cx - 3, cy - 3, 6, 6, filled ? 0 : 1);
  }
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
  gRng = (uint32_t)sys_seed() ^ 0xBB67AE85u;
  if (gRng == 0) gRng = 0x55AA55AAu;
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
    if (gGameOver)
      startNewGame();
    else
      playMove(gCurR, gCurC);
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
            passTurn();
            dirty = true;
          } else if (i == 1) {
            gVsAi = !gVsAi;
            startNewGame();
            dirty = true;
          } else if (i == 2) {
            startNewGame();
            dirty = true;
          } else if (i == 3) {
            sys_leave();
            return;
          }
          break;
        }
        bx += l.btnW + 8;
      }
    } else if (gGameOver) {
      startNewGame();
      dirty = true;
    } else {
      int c = (tx - l.boardX + l.step / 2) / l.step;
      int r = (ty - l.boardY + l.step / 2) / l.step;
      if (r >= 0 && r < N && c >= 0 && c < N) {
        int32_t ix = l.boardX + c * l.step;
        int32_t iy = l.boardY + r * l.step;
        int32_t dx = tx - ix, dy = ty - iy;
        if (dx * dx + dy * dy <= (l.step * l.step) / 2) {
          playMove(r, c);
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
  gfx_header_band(gVsAi ? "GO 9X9 - VS AI" : "GO 9X9 - 2P");

  int32_t sw = gfx_text_w(XSLATE_FONT_UI, gStatus);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (l.sw - sw) / 2, l.bodyTop + 6, 28, gStatus, 1);

  char cap[80];
  size_t p = 0;
  p = x_append_str(cap, p, sizeof(cap), "CAP B:");
  p = x_append_int(cap, p, sizeof(cap), gCapBlack, 0);
  p = x_append_str(cap, p, sizeof(cap), " W:");
  p = x_append_int(cap, p, sizeof(cap), gCapWhite, 0);
  p = x_append_str(cap, p, sizeof(cap), "  |  WINS B:");
  p = x_append_int(cap, p, sizeof(cap), (int32_t)gSave.blackWins, 0);
  p = x_append_str(cap, p, sizeof(cap), " W:");
  p = x_append_int(cap, p, sizeof(cap), (int32_t)gSave.whiteWins, 0);
  int32_t cw = gfx_text_w(XSLATE_FONT_TILE, cap);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (l.sw - cw) / 2, l.bodyTop + 36, 22, cap, 1);

  // Outer frame
  gfx_rect(l.boardX - 10, l.boardY - 10, l.boardSize + 20, l.boardSize + 20, 2, 1);

  // Grid lines
  for (int i = 0; i < N; ++i) {
    gfx_line(l.boardX + i * l.step, l.boardY, l.boardX + i * l.step, l.boardY + l.boardSize, 1);
    gfx_line(l.boardX, l.boardY + i * l.step, l.boardX + l.boardSize, l.boardY + i * l.step, 1);
  }

  // Star points (hoshi)
  static constexpr int kStar[5][2] = {{2, 2}, {2, 6}, {4, 4}, {6, 2}, {6, 6}};
  for (int i = 0; i < 5; ++i) {
    int32_t sx = l.boardX + kStar[i][1] * l.step;
    int32_t sy = l.boardY + kStar[i][0] * l.step;
    gfx_fill_rect(sx - 3, sy - 3, 7, 7, 1);
  }

  // Stones
  int32_t rad = (l.step * 44) / 100;
  for (int r = 0; r < N; ++r) {
    for (int c = 0; c < N; ++c) {
      int32_t cx = l.boardX + c * l.step;
      int32_t cy = l.boardY + r * l.step;
      if (gBoard[r][c] == 1) {
        drawDisc(cx, cy, rad, true, r == gLastR && c == gLastC);
      } else if (gBoard[r][c] == 2) {
        drawDisc(cx, cy, rad, false, r == gLastR && c == gLastC);
      }
      if (!gGameOver && r == gCurR && c == gCurC && gBoard[r][c] == 0) {
        gfx_rect(cx - 8, cy - 8, 17, 17, 2, 1);
      }
    }
  }

  // Bottom bar: [PASS] [AI/2P] [NEW] [EXIT]
  int32_t bx = l.margin;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "PASS", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gVsAi ? "VS AI" : "2P", gVsAi != 0);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "NEW", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
