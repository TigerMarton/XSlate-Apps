#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int MAX_N = 9;
// 0 = empty, 1 = BLACK (connects TOP <-> BOTTOM), 2 = WHITE (connects LEFT <-> RIGHT)

struct SaveData {
  uint32_t magic;
  uint32_t blackWins;
  uint32_t whiteWins;
};

static uint32_t gRng = 0x31415926u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0xCAFEBABEu;
  return gRng;
}

static int gSize = 7;  // 7 or 9
static int gVsAi = 1;  // 1 = vs AI (AI plays White), 0 = 2P
static uint8_t gBoard[MAX_N][MAX_N];
static int gTurn = 1;  // 1 black, 2 white
static int gWinner = 0;
static int gCurR = 3, gCurC = 3;
static SaveData gSave = {0x48455831u, 0, 0};

static constexpr int kDr[6] = {-1, -1, 0, 0, 1, 1};
static constexpr int kDc[6] = {0, 1, -1, 1, -1, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x48455831u) {
    gSave = tmp;
  }
}

static bool checkWinner(uint8_t player) {
  uint8_t vis[MAX_N][MAX_N];
  x_memset(vis, 0, sizeof(vis));
  int qR[MAX_N * MAX_N], qC[MAX_N * MAX_N], head = 0, tail = 0;

  if (player == 1) {
    // Top row (r == 0) to bottom row (r == gSize - 1)
    for (int c = 0; c < gSize; ++c) {
      if (gBoard[0][c] == 1) {
        vis[0][c] = 1;
        qR[tail] = 0;
        qC[tail] = c;
        tail++;
      }
    }
  } else {
    // Left col (c == 0) to right col (c == gSize - 1)
    for (int r = 0; r < gSize; ++r) {
      if (gBoard[r][0] == 2) {
        vis[r][0] = 1;
        qR[tail] = r;
        qC[tail] = 0;
        tail++;
      }
    }
  }

  while (head < tail) {
    int r = qR[head], c = qC[head];
    head++;
    if (player == 1 && r == gSize - 1) return true;
    if (player == 2 && c == gSize - 1) return true;
    for (int d = 0; d < 6; ++d) {
      int nr = r + kDr[d], nc = c + kDc[d];
      if (nr >= 0 && nr < gSize && nc >= 0 && nc < gSize && !vis[nr][nc] && gBoard[nr][nc] == player) {
        vis[nr][nc] = 1;
        qR[tail] = nr;
        qC[tail] = nc;
        tail++;
      }
    }
  }
  return false;
}

// Shortest-path distance (0-1 BFS) for a player to connect their edges
static int shortestPathDist(uint8_t player) {
  int dist[MAX_N][MAX_N];
  for (int r = 0; r < gSize; ++r)
    for (int c = 0; c < gSize; ++c) dist[r][c] = 999;

  int dqR[256], dqC[256];
  int head = 128, tail = 128;

  if (player == 1) {
    for (int c = 0; c < gSize; ++c) {
      if (gBoard[0][c] == 2) continue;
      int w = (gBoard[0][c] == 1) ? 0 : 1;
      dist[0][c] = w;
      if (w == 0) {
        --head;
        dqR[head] = 0;
        dqC[head] = c;
      } else {
        dqR[tail] = 0;
        dqC[tail] = c;
        ++tail;
      }
    }
  } else {
    for (int r = 0; r < gSize; ++r) {
      if (gBoard[r][0] == 1) continue;
      int w = (gBoard[r][0] == 2) ? 0 : 1;
      dist[r][0] = w;
      if (w == 0) {
        --head;
        dqR[head] = r;
        dqC[head] = 0;
      } else {
        dqR[tail] = r;
        dqC[tail] = 0;
        ++tail;
      }
    }
  }

  while (head < tail) {
    int r = dqR[head], c = dqC[head];
    head++;
    for (int d = 0; d < 6; ++d) {
      int nr = r + kDr[d], nc = c + kDc[d];
      if (nr < 0 || nr >= gSize || nc < 0 || nc >= gSize) continue;
      if (gBoard[nr][nc] != 0 && gBoard[nr][nc] != player) continue;
      int w = (gBoard[nr][nc] == player) ? 0 : 1;
      if (dist[r][c] + w < dist[nr][nc]) {
        dist[nr][nc] = dist[r][c] + w;
        if (w == 0 && head > 0) {
          --head;
          dqR[head] = nr;
          dqC[head] = nc;
        } else if (tail < 256) {
          dqR[tail] = nr;
          dqC[tail] = nc;
          ++tail;
        }
      }
    }
  }

  int best = 999;
  if (player == 1) {
    for (int c = 0; c < gSize; ++c) best = x_min(best, dist[gSize - 1][c]);
  } else {
    for (int r = 0; r < gSize; ++r) best = x_min(best, dist[r][gSize - 1]);
  }
  return best;
}

static void aiMove() {
  int bestScore = -100000;
  int bestR = -1, bestC = -1;
  int center = gSize / 2;

  for (int r = 0; r < gSize; ++r) {
    for (int c = 0; c < gSize; ++c) {
      if (gBoard[r][c] != 0) continue;
      gBoard[r][c] = 2;
      int myDist = shortestPathDist(2);
      int oppDist = shortestPathDist(1);
      gBoard[r][c] = 0;

      int centerBonus = 10 - (r > center ? r - center : center - r) - (c > center ? c - center : center - c);
      int score = (oppDist * 140) - (myDist * 150) + centerBonus * 3 + (int)(rngNext() & 7u);
      if (myDist == 0) score += 50000;
      if (score > bestScore) {
        bestScore = score;
        bestR = r;
        bestC = c;
      }
    }
  }

  if (bestR >= 0) {
    gBoard[bestR][bestC] = 2;
    gCurR = bestR;
    gCurC = bestC;
    if (checkWinner(2)) {
      gWinner = 2;
      gSave.whiteWins++;
      saveStats();
    } else {
      gTurn = 1;
    }
  }
}

static void startNewGame() {
  x_memset(gBoard, 0, sizeof(gBoard));
  gTurn = 1;
  gWinner = 0;
  gCurR = gSize / 2;
  gCurC = gSize / 2;
}

static void playAt(int r, int c) {
  if (gWinner || r < 0 || r >= gSize || c < 0 || c >= gSize) return;
  if (gBoard[r][c] != 0) return;

  gBoard[r][c] = (uint8_t)gTurn;
  gCurR = r;
  gCurC = c;
  if (checkWinner((uint8_t)gTurn)) {
    gWinner = gTurn;
    if (gWinner == 1)
      gSave.blackWins++;
    else
      gSave.whiteWins++;
    saveStats();
    return;
  }

  gTurn = (gTurn == 1) ? 2 : 1;
  if (gVsAi && gTurn == 2) {
    aiMove();
  }
}

struct Layout {
  int32_t sw, sh, margin, bodyTop;
  int32_t ox, oy, dx, dy, rad;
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

  // Width spans (gSize - 1) * dx + (gSize - 1) * (dx / 2) = 1.5 * (gSize - 1) * dx
  int32_t availW = l.sw - 2 * l.margin - 24;
  int32_t availH = l.btnY - l.bodyTop - 110;
  int32_t dxW = (availW * 2) / (3 * gSize);
  int32_t dyH = availH / (gSize + 1);
  l.dx = x_min(dxW, (dyH * 115) / 100);
  if (l.dx < 24) l.dx = 24;
  l.dy = (l.dx * 87) / 100;
  l.rad = (l.dx * 46) / 100;

  int32_t totalW = (gSize - 1) * l.dx + ((gSize - 1) * l.dx) / 2;
  int32_t totalH = (gSize - 1) * l.dy;
  l.ox = (l.sw - totalW) / 2;
  l.oy = l.bodyTop + 64 + (availH - totalH) / 2;
  return l;
}

static void cellCenter(const Layout& l, int r, int c, int32_t* cx, int32_t* cy) {
  *cx = l.ox + c * l.dx + (r * l.dx) / 2;
  *cy = l.oy + r * l.dy;
}

static void drawHexOutline(int32_t cx, int32_t cy, int32_t r, int32_t black) {
  int32_t dx = (r * 866) / 1000;
  int32_t dy = r / 2;
  int32_t vx[6] = {cx, cx + dx, cx + dx, cx, cx - dx, cx - dx};
  int32_t vy[6] = {cy - r, cy - dy, cy + dy, cy + r, cy + dy, cy - dy};
  for (int i = 0; i < 6; ++i) {
    gfx_line(vx[i], vy[i], vx[(i + 1) % 6], vy[(i + 1) % 6], black);
  }
}

static void drawDisc(int32_t cx, int32_t cy, int32_t r, bool filled) {
  for (int32_t y = -r; y <= r; ++y) {
    for (int32_t x = -r; x <= r; ++x) {
      int32_t d2 = x * x + y * y;
      if (filled) {
        if (d2 <= r * r) gfx_pixel(cx + x, cy + y, 1);
      } else {
        if (d2 <= r * r && d2 >= (r - 3) * (r - 3))
          gfx_pixel(cx + x, cy + y, 1);
        else if (d2 < (r - 3) * (r - 3))
          gfx_pixel(cx + x, cy + y, 0);
      }
    }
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
  gRng = (uint32_t)sys_seed() ^ 0x6A09E667u;
  if (gRng == 0) gRng = 0x11223344u;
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
    gCurC = (gCurC + gSize - 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    gCurC = (gCurC + 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_UP)) {
    gCurR = (gCurR + gSize - 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    gCurR = (gCurR + 1) % gSize;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (gWinner)
      startNewGame();
    else
      playAt(gCurR, gCurC);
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
            gVsAi = !gVsAi;
            startNewGame();
            dirty = true;
          } else if (i == 1) {
            gSize = (gSize == 7) ? 9 : 7;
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
    } else if (gWinner) {
      startNewGame();
      dirty = true;
    } else {
      // Find nearest hex center within radius
      int bestR = -1, bestC = -1;
      int32_t bestD2 = l.rad * l.rad * 2;
      for (int r = 0; r < gSize; ++r) {
        for (int c = 0; c < gSize; ++c) {
          int32_t cx, cy;
          cellCenter(l, r, c, &cx, &cy);
          int32_t d2 = (tx - cx) * (tx - cx) + (ty - cy) * (ty - cy);
          if (d2 < bestD2) {
            bestD2 = d2;
            bestR = r;
            bestC = c;
          }
        }
      }
      if (bestR >= 0) {
        playAt(bestR, bestC);
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Layout l = computeLayout();
  gfx_clear(0);
  gfx_header_band(gVsAi ? "HEX - VS AI" : "HEX - 2 PLAYER");

  const char* status = gWinner == 1 ? "BLACK WINS (TOP-BOTTOM)!"
                       : gWinner == 2 ? "WHITE WINS (LEFT-RIGHT)!"
                       : gTurn == 1   ? "BLACK TURN (TOP <-> BOTTOM)"
                                      : "WHITE TURN (LEFT <-> RIGHT)";
  int32_t sw = gfx_text_w(XSLATE_FONT_UI, status);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (l.sw - sw) / 2, l.bodyTop + 6, 28, status, 1);

  char rec[64];
  size_t p = 0;
  p = x_append_str(rec, p, sizeof(rec), "BLACK:");
  p = x_append_int(rec, p, sizeof(rec), (int32_t)gSave.blackWins, 0);
  p = x_append_str(rec, p, sizeof(rec), "   WHITE:");
  p = x_append_int(rec, p, sizeof(rec), (int32_t)gSave.whiteWins, 0);
  int32_t rw = gfx_text_w(XSLATE_FONT_TILE, rec);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (l.sw - rw) / 2, l.bodyTop + 34, 22, rec, 1);

  // Draw solid BLACK edge bars along Top & Bottom
  int32_t x0, y0, x1, y1;
  cellCenter(l, 0, 0, &x0, &y0);
  cellCenter(l, 0, gSize - 1, &x1, &y1);
  for (int t = 0; t < 4; ++t) gfx_line(x0 - l.rad, y0 - l.rad - 6 - t, x1 + l.rad, y1 - l.rad - 6 - t, 1);

  cellCenter(l, gSize - 1, 0, &x0, &y0);
  cellCenter(l, gSize - 1, gSize - 1, &x1, &y1);
  for (int t = 0; t < 4; ++t) gfx_line(x0 - l.rad, y0 + l.rad + 6 + t, x1 + l.rad, y1 + l.rad + 6 + t, 1);

  // Draw double-line WHITE edge bars along Left & Right
  cellCenter(l, 0, 0, &x0, &y0);
  cellCenter(l, gSize - 1, 0, &x1, &y1);
  gfx_line(x0 - l.rad - 8, y0, x1 - l.rad - 8, y1, 1);
  gfx_line(x0 - l.rad - 13, y0, x1 - l.rad - 13, y1, 1);

  cellCenter(l, 0, gSize - 1, &x0, &y0);
  cellCenter(l, gSize - 1, gSize - 1, &x1, &y1);
  gfx_line(x0 + l.rad + 8, y0, x1 + l.rad + 8, y1, 1);
  gfx_line(x0 + l.rad + 13, y0, x1 + l.rad + 13, y1, 1);

  // Hexes + stones
  for (int r = 0; r < gSize; ++r) {
    for (int c = 0; c < gSize; ++c) {
      int32_t cx, cy;
      cellCenter(l, r, c, &cx, &cy);
      drawHexOutline(cx, cy, l.rad + 2, 1);
      if (gBoard[r][c] == 1) {
        drawDisc(cx, cy, l.rad - 5, true);
      } else if (gBoard[r][c] == 2) {
        drawDisc(cx, cy, l.rad - 5, false);
      }
      if (!gWinner && r == gCurR && c == gCurC) {
        drawHexOutline(cx, cy, l.rad - 1, 1);
      }
    }
  }

  // Bottom bar: [AI/2P] [7X7/9X9] [NEW] [EXIT]
  int32_t bx = l.margin;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gVsAi ? "VS AI" : "2P", gVsAi != 0);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, gSize == 7 ? "9X9" : "7X7", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "NEW", false);
  bx += l.btnW + 8;
  drawButton(bx, l.btnY, l.btnW, l.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
