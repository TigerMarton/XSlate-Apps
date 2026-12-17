// Connect Four — standalone WASM (.xapp) for XSlate.
#include "xslate_api.h"
#include "xslate_fmt.h"

namespace {
constexpr int kCols = 7;
constexpr int kRows = 6;

static uint8_t g_board[kRows][kCols];  // 0=empty, 1=P1 (solid), 2=P2/AI (ring)
static int g_turn = 1;
static int g_winner = 0;  // 0=playing, 1=P1, 2=P2, 3=draw
static int g_cursor = 3;
static bool g_vsAi = true;
static int32_t g_wins = 0;
static int32_t g_losses = 0;
static bool g_deep = true;
static uint32_t g_rng = 0xC044EC74u;

static uint32_t nextRand() {
  uint32_t x = g_rng ? g_rng : 0xC044EC74u;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static void saveStats() {
  int32_t buf[3] = {g_wins, g_losses, g_vsAi ? 1 : 0};
  fs_write("stats.bin", buf, (int32_t)sizeof(buf));
}

static void loadStats() {
  int32_t buf[3] = {0, 0, 1};
  if (fs_read("stats.bin", buf, (int32_t)sizeof(buf)) == (int32_t)sizeof(buf)) {
    g_wins = buf[0];
    g_losses = buf[1];
    g_vsAi = buf[2] != 0;
  }
}

static int dropRow(int col) {
  if (col < 0 || col >= kCols) return -1;
  for (int r = kRows - 1; r >= 0; --r)
    if (g_board[r][col] == 0) return r;
  return -1;
}

static bool checkWin(uint8_t p) {
  static const int dr[4] = {0, 1, 1, 1};
  static const int dc[4] = {1, 0, 1, -1};
  for (int r = 0; r < kRows; ++r) {
    for (int c = 0; c < kCols; ++c) {
      if (g_board[r][c] != p) continue;
      for (int d = 0; d < 4; ++d) {
        int n = 1;
        for (int k = 1; k < 4; ++k) {
          int nr = r + dr[d] * k, nc = c + dc[d] * k;
          if (nr < 0 || nr >= kRows || nc < 0 || nc >= kCols || g_board[nr][nc] != p) break;
          ++n;
        }
        if (n == 4) return true;
      }
    }
  }
  return false;
}

static bool isFull() {
  for (int c = 0; c < kCols; ++c)
    if (g_board[0][c] == 0) return false;
  return true;
}

static int evalWindow(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  int ai = (a == 2) + (b == 2) + (c == 2) + (d == 2);
  int hu = (a == 1) + (b == 1) + (c == 1) + (d == 1);
  if (ai > 0 && hu > 0) return 0;
  if (ai == 4) return 10000;
  if (ai == 3) return 40;
  if (ai == 2) return 8;
  if (hu == 4) return -10000;
  if (hu == 3) return -55;
  if (hu == 2) return -9;
  return 0;
}

static int evalBoard() {
  int s = 0;
  for (int r = 0; r < kRows; ++r) {
    if (g_board[r][3] == 2) s += 6;
    else if (g_board[r][3] == 1) s -= 6;
  }
  for (int r = 0; r < kRows; ++r)
    for (int c = 0; c <= kCols - 4; ++c)
      s += evalWindow(g_board[r][c], g_board[r][c + 1], g_board[r][c + 2], g_board[r][c + 3]);
  for (int c = 0; c < kCols; ++c)
    for (int r = 0; r <= kRows - 4; ++r)
      s += evalWindow(g_board[r][c], g_board[r + 1][c], g_board[r + 2][c], g_board[r + 3][c]);
  for (int r = 0; r <= kRows - 4; ++r)
    for (int c = 0; c <= kCols - 4; ++c) {
      s += evalWindow(g_board[r][c], g_board[r + 1][c + 1], g_board[r + 2][c + 2], g_board[r + 3][c + 3]);
      s += evalWindow(g_board[r + 3][c], g_board[r + 2][c + 1], g_board[r + 1][c + 2], g_board[r][c + 3]);
    }
  return s;
}

static int minimax(int depth, int alpha, int beta, bool maximizing) {
  if (checkWin(2)) return 100000 + depth;
  if (checkWin(1)) return -100000 - depth;
  if (isFull() || depth == 0) return evalBoard();
  static const int order[kCols] = {3, 2, 4, 1, 5, 0, 6};
  if (maximizing) {
    int best = -1000000;
    for (int i = 0; i < kCols; ++i) {
      int c = order[i], r = dropRow(c);
      if (r < 0) continue;
      g_board[r][c] = 2;
      int val = minimax(depth - 1, alpha, beta, false);
      g_board[r][c] = 0;
      if (val > best) best = val;
      if (best > alpha) alpha = best;
      if (alpha >= beta) break;
    }
    return best;
  } else {
    int best = 1000000;
    for (int i = 0; i < kCols; ++i) {
      int c = order[i], r = dropRow(c);
      if (r < 0) continue;
      g_board[r][c] = 1;
      int val = minimax(depth - 1, alpha, beta, true);
      g_board[r][c] = 0;
      if (val < best) best = val;
      if (best < beta) beta = best;
      if (alpha >= beta) break;
    }
    return best;
  }
}

static int chooseAiCol() {
  static const int order[kCols] = {3, 2, 4, 1, 5, 0, 6};
  int bestCol = -1, bestVal = -2000000;
  for (int i = 0; i < kCols; ++i) {
    int c = order[i], r = dropRow(c);
    if (r < 0) continue;
    g_board[r][c] = 2;
    int val = minimax(4, -2000000, 2000000, false) + (int)(nextRand() & 3u);
    g_board[r][c] = 0;
    if (val > bestVal) {
      bestVal = val;
      bestCol = c;
    }
  }
  return bestCol;
}

static void resetGame() {
  x_memset(g_board, 0, sizeof(g_board));
  g_turn = 1;
  g_winner = 0;
  g_cursor = 3;
  g_deep = true;
}

static void playCol(int col) {
  if (g_winner != 0) return;
  int r = dropRow(col);
  if (r < 0) return;
  g_board[r][col] = (uint8_t)g_turn;
  g_cursor = col;
  if (checkWin((uint8_t)g_turn)) {
    g_winner = g_turn;
    if (g_vsAi) {
      if (g_winner == 1) ++g_wins;
      else ++g_losses;
      saveStats();
    }
    sys_request_update();
    return;
  }
  if (isFull()) {
    g_winner = 3;
    sys_request_update();
    return;
  }
  g_turn = (g_turn == 1) ? 2 : 1;
  if (g_vsAi && g_turn == 2) {
    int aiCol = chooseAiCol();
    if (aiCol >= 0) {
      int ar = dropRow(aiCol);
      g_board[ar][aiCol] = 2;
      if (checkWin(2)) {
        g_winner = 2;
        ++g_losses;
        saveStats();
      } else if (isFull()) {
        g_winner = 3;
      } else {
        g_turn = 1;
      }
    }
  }
  sys_request_update();
}

static void drawDisc(int32_t cx, int32_t cy, int32_t rad, uint8_t p) {
  int32_t r2 = rad * rad;
  int32_t inner2 = (rad - 6) * (rad - 6);
  for (int32_t dy = -rad; dy <= rad; ++dy) {
    for (int32_t dx = -rad; dx <= rad; ++dx) {
      int32_t d2 = dx * dx + dy * dy;
      if (d2 > r2) continue;
      if (p == 1) {
        gfx_pixel(cx + dx, cy + dy, 1);
      } else if (p == 2) {
        if (d2 >= inner2 || (((cx + dx + cy + dy) & 1) == 0)) gfx_pixel(cx + dx, cy + dy, 1);
      }
    }
  }
}

static void drawBtn(int32_t x, int32_t y, int32_t w, int32_t h, const char* lbl, bool fill) {
  if (fill) gfx_fill_rect(x, y, w, h, 1);
  else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(XSLATE_FONT_UI, lbl);
  gfx_draw_caps_centered(XSLATE_FONT_UI, x + (w - tw) / 2, y, h, lbl, fill ? 0 : 1);
}

}  // namespace

XSLATE_EXPORT(app_init)
void app_init(void) {
  g_rng = (uint32_t)sys_seed();
  loadStats();
  resetGame();
}

XSLATE_EXPORT(app_loop)
void app_loop(uint32_t now_ms) {
  (void)now_ms;
  if (input_was_released(XSLATE_BTN_BACK)) {
    saveStats();
    sys_leave();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_LEFT)) {
    g_cursor = (g_cursor + kCols - 1) % kCols;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_RIGHT)) {
    g_cursor = (g_cursor + 1) % kCols;
    sys_request_update();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (g_winner != 0) {
      resetGame();
      sys_request_update();
    } else {
      playCol(g_cursor);
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty) && ty >= gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT)) {
    int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
    int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
    int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t btnH = 74, btnY = sh - margin - btnH;
    int32_t half = (sw - 2 * margin - gap) / 2;
    if (ty >= btnY && ty < btnY + btnH) {
      if (tx < margin + half) {
        g_vsAi = !g_vsAi;
        saveStats();
        resetGame();
        sys_request_update();
      } else {
        resetGame();
        sys_request_update();
      }
      input_swallow_touch();
      return;
    }
    int32_t boardTop = bodyTop + 56;
    int32_t cell = x_min((sw - 2 * margin) / kCols, (btnY - gap - boardTop) / kRows);
    int32_t bx = (sw - cell * kCols) / 2;
    if (tx >= bx && tx < bx + cell * kCols && ty >= boardTop && ty < boardTop + cell * kRows) {
      int col = (tx - bx) / cell;
      if (g_winner != 0) {
        resetGame();
        sys_request_update();
      } else {
        playCol(col);
      }
      input_swallow_touch();
    }
  }
}

XSLATE_EXPORT(app_render)
void app_render(void) {
  int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t gap = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t btnH = 74, btnY = sh - margin - btnH;

  gfx_clear(0);
  gfx_header_band("CONNECT FOUR");

  char status[48];
  if (g_winner == 1) x_append_str(status, 0, sizeof(status), g_vsAi ? "YOU WIN!" : "PLAYER 1 WINS!");
  else if (g_winner == 2) x_append_str(status, 0, sizeof(status), g_vsAi ? "AI WINS!" : "PLAYER 2 WINS!");
  else if (g_winner == 3) x_append_str(status, 0, sizeof(status), "DRAW GAME!");
  else if (g_vsAi) {
    size_t p = x_append_str(status, 0, sizeof(status), "YOUR TURN   W:");
    p = x_append_int(status, p, sizeof(status), g_wins, 1);
    p = x_append_str(status, p, sizeof(status), " L:");
    x_append_int(status, p, sizeof(status), g_losses, 1);
  } else {
    x_append_str(status, 0, sizeof(status), g_turn == 1 ? "PLAYER 1 (SOLID)" : "PLAYER 2 (RING)");
  }
  int32_t stW = gfx_text_w(XSLATE_FONT_UI, status);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - stW) / 2, bodyTop, 42, status, 1);

  int32_t boardTop = bodyTop + 56;
  int32_t cell = x_min((sw - 2 * margin) / kCols, (btnY - gap - boardTop) / kRows);
  int32_t bw = cell * kCols, bh = cell * kRows;
  int32_t bx = (sw - bw) / 2;
  gfx_rect(bx, boardTop, bw, bh, 3, 1);
  for (int c = 1; c < kCols; ++c) gfx_fill_rect(bx + c * cell, boardTop, 2, bh, 1);
  for (int r = 1; r < kRows; ++r) gfx_fill_rect(bx, boardTop + r * cell, bw, 2, 1);

  int32_t rad = cell / 2 - 7;
  for (int r = 0; r < kRows; ++r) {
    for (int c = 0; c < kCols; ++c) {
      if (g_board[r][c] != 0) {
        drawDisc(bx + c * cell + cell / 2, boardTop + r * cell + cell / 2, rad, g_board[r][c]);
      }
    }
  }

  int32_t half = (sw - 2 * margin - gap) / 2;
  drawBtn(margin, btnY, half, btnH, g_vsAi ? "MODE: VS AI" : "MODE: 2P", false);
  drawBtn(margin + half + gap, btnY, half, btnH, "NEW GAME", true);

  gfx_commit(g_deep ? XSLATE_REFRESH_HALF : XSLATE_REFRESH_FAST);
  g_deep = false;
}

XSLATE_EXPORT(app_on_exit)
void app_on_exit(void) { saveStats(); }
