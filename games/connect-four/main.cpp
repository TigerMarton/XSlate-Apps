#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static constexpr int COLS = 7;
static constexpr int ROWS = 6;
static constexpr int32_t kGameIdConnectFour = 0x0201;

enum { SCR_MENU = 0, SCR_PLAY = 1, SCR_RULES = 2 };
enum { MODE_AI = 0, MODE_2P = 1, MODE_NEARBY = 2 };

struct SaveData {
  uint32_t magic;
  uint32_t p1Wins;
  uint32_t p2Wins;
  uint32_t draws;
};

struct NetState {
  uint8_t board[ROWS][COLS];
  uint8_t turn;
  uint8_t winner;
  uint8_t lastCol;
};

static uint32_t gRng = 0x43463434u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x13579BDFu;
  return gRng;
}

static int gScreen = SCR_MENU;
static int gMode = MODE_AI;
static int gAiLevel = 1;  // 0=Easy, 1=Medium, 2=Hard
static int gMenuCur = 0;

static uint8_t gBoard[ROWS][COLS];
static int gTurn = 1;
static int gWinner = 0;  // 0 none, 1 black, 2 white, 3 draw
static int gCurCol = 3;
static int gLastCol = -1;

// Nearby LinkPlay state
static int gLinkPhase = 0;  // 0=Off, 1=Searching, 2=YourTurn, 3=TheirTurn, 4=Over
static int gMyPiece = 1;
static char gPeerName[24] = "";

static SaveData gSave = {0x43463230u, 0, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x43463230u) {
    gSave = tmp;
  }
}

static bool checkWin(uint8_t p) {
  static constexpr int dr[4] = {0, 1, 1, 1};
  static constexpr int dc[4] = {1, 0, 1, -1};
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      if (gBoard[r][c] != p) continue;
      for (int d = 0; d < 4; ++d) {
        int cnt = 1;
        for (int k = 1; k < 4; ++k) {
          int nr = r + dr[d] * k, nc = c + dc[d] * k;
          if (nr >= 0 && nr < ROWS && nc >= 0 && nc < COLS && gBoard[nr][nc] == p) cnt++;
          else break;
        }
        if (cnt >= 4) return true;
      }
    }
  }
  return false;
}

static bool boardFull() {
  for (int c = 0; c < COLS; ++c)
    if (gBoard[0][c] == 0) return false;
  return true;
}

static int dropRow(int col) {
  if (col < 0 || col >= COLS) return -1;
  for (int r = ROWS - 1; r >= 0; --r)
    if (gBoard[r][col] == 0) return r;
  return -1;
}

static int evalBoard(uint8_t ai) {
  uint8_t opp = (ai == 1) ? 2 : 1;
  int score = 0;
  for (int r = 0; r < ROWS; ++r) {
    if (gBoard[r][3] == ai) score += 6;
    else if (gBoard[r][3] == opp) score -= 6;
  }
  static constexpr int dr[4] = {0, 1, 1, 1};
  static constexpr int dc[4] = {1, 0, 1, -1};
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      for (int d = 0; d < 4; ++d) {
        int er = r + dr[d] * 3, ec = c + dc[d] * 3;
        if (er < 0 || er >= ROWS || ec < 0 || ec >= COLS) continue;
        int ca = 0, co = 0;
        for (int k = 0; k < 4; ++k) {
          uint8_t v = gBoard[r + dr[d] * k][c + dc[d] * k];
          if (v == ai) ca++;
          else if (v == opp) co++;
        }
        if (ca > 0 && co == 0) score += (ca == 3 ? 40 : (ca == 2 ? 8 : 1));
        if (co > 0 && ca == 0) score -= (co == 3 ? 45 : (co == 2 ? 9 : 1));
      }
    }
  }
  return score;
}

static int minimax(int depth, int alpha, int beta, bool maximizing) {
  if (checkWin(2)) return 10000 + depth;
  if (checkWin(1)) return -10000 - depth;
  if (boardFull() || depth == 0) return evalBoard(2);

  static constexpr int order[COLS] = {3, 2, 4, 1, 5, 0, 6};
  if (maximizing) {
    int best = -100000;
    for (int i = 0; i < COLS; ++i) {
      int c = order[i];
      int r = dropRow(c);
      if (r < 0) continue;
      gBoard[r][c] = 2;
      int val = minimax(depth - 1, alpha, beta, false);
      gBoard[r][c] = 0;
      if (val > best) best = val;
      if (best > alpha) alpha = best;
      if (alpha >= beta) break;
    }
    return best;
  } else {
    int best = 100000;
    for (int i = 0; i < COLS; ++i) {
      int c = order[i];
      int r = dropRow(c);
      if (r < 0) continue;
      gBoard[r][c] = 1;
      int val = minimax(depth - 1, alpha, beta, true);
      gBoard[r][c] = 0;
      if (val < best) best = val;
      if (best < beta) beta = best;
      if (alpha >= beta) break;
    }
    return best;
  }
}

static void aiMove() {
  if (gWinner) return;
  int depth = (gAiLevel == 0) ? 1 : (gAiLevel == 1 ? 3 : 5);
  int bestCol = -1, bestScore = -100000;
  static constexpr int order[COLS] = {3, 2, 4, 1, 5, 0, 6};
  for (int i = 0; i < COLS; ++i) {
    int c = order[i];
    int r = dropRow(c);
    if (r < 0) continue;
    gBoard[r][c] = 2;
    int s = minimax(depth - 1, -100000, 100000, false);
    if (gAiLevel == 0) s += (int)(rngNext() % 60u) - 30;
    gBoard[r][c] = 0;
    if (s > bestScore) {
      bestScore = s;
      bestCol = c;
    }
  }
  if (bestCol >= 0) {
    int r = dropRow(bestCol);
    gBoard[r][bestCol] = 2;
    gLastCol = bestCol;
    if (checkWin(2)) {
      gWinner = 2;
      gSave.p2Wins++;
      saveStats();
    } else if (boardFull()) {
      gWinner = 3;
      gSave.draws++;
      saveStats();
    } else {
      gTurn = 1;
    }
  }
}

static void startMatch(int mode) {
  link_stop();
  gMode = mode;
  x_memset(gBoard, 0, sizeof(gBoard));
  gTurn = 1;
  gWinner = 0;
  gCurCol = 3;
  gLastCol = -1;
  gLinkPhase = 0;
  gPeerName[0] = '\0';
  if (gMode == MODE_NEARBY) {
    if (link_start(kGameIdConnectFour)) {
      gLinkPhase = 1;
    }
  }
  gScreen = SCR_PLAY;
}

static void playCol(int col) {
  if (gWinner) return;
  if (gMode == MODE_NEARBY) {
    if (gLinkPhase != 2) return;  // not our turn over LinkPlay
  }
  int r = dropRow(col);
  if (r < 0) return;

  uint8_t piece = (gMode == MODE_NEARBY) ? (uint8_t)gMyPiece : (uint8_t)gTurn;
  gBoard[r][col] = piece;
  gLastCol = col;
  gCurCol = col;

  if (checkWin(piece)) {
    gWinner = piece;
    if (piece == 1) gSave.p1Wins++;
    else gSave.p2Wins++;
    saveStats();
  } else if (boardFull()) {
    gWinner = 3;
    gSave.draws++;
    saveStats();
  } else {
    gTurn = (gTurn == 1) ? 2 : 1;
  }

  if (gMode == MODE_NEARBY) {
    NetState st;
    x_memcpy(st.board, gBoard, sizeof(gBoard));
    st.turn = (uint8_t)gTurn;
    st.winner = (uint8_t)gWinner;
    st.lastCol = (uint8_t)col;
    link_send(&st, (int32_t)sizeof(st));
    gLinkPhase = 3;
  } else if (gMode == MODE_AI && !gWinner && gTurn == 2) {
    aiMove();
  }
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv,
                       int32_t font = XSLATE_FONT_UI) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(font, label);
  gfx_draw_caps_centered(font, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("CONNECT FOUR");

  char rec[64];
  size_t p = x_append_str(rec, 0, sizeof(rec), "WINS P1:");
  p = x_append_int(rec, p, sizeof(rec), (int32_t)gSave.p1Wins, 0);
  p = x_append_str(rec, p, sizeof(rec), "  P2/AI:");
  p = x_append_int(rec, p, sizeof(rec), (int32_t)gSave.p2Wins, 0);
  p = x_append_str(rec, p, sizeof(rec), "  DRAW:");
  x_append_int(rec, p, sizeof(rec), (int32_t)gSave.draws, 0);
  int32_t rw = gfx_text_w(XSLATE_FONT_TILE, rec);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - rw) / 2, top + 6, 24, rec, 1);

  char aiLbl[32];
  size_t ap = x_append_str(aiLbl, 0, sizeof(aiLbl), "AI LEVEL: ");
  x_append_str(aiLbl, ap, sizeof(aiLbl), gAiLevel == 0 ? "EASY" : (gAiLevel == 1 ? "MEDIUM" : "HARD"));

  const char* items[5] = {"PLAY VS AI", aiLbl, "PASS & PLAY (2P)", "PLAY NEARBY", "RULES"};
  int32_t rowH = 72, gap = 14, y = top + 46;
  for (int i = 0; i < 5; ++i) {
    drawButton(m, y + i * (rowH + gap), full, rowH, items[i], i == gMenuCur);
  }

  drawButton(m, sh - m - 52, full, 52, "EXIT", false);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band(gMode == MODE_NEARBY ? "CONNECT FOUR - NEARBY" : (gMode == MODE_2P ? "CONNECT FOUR - 2P" : "CONNECT FOUR - AI"));

  if (gMode == MODE_NEARBY && gLinkPhase == 1) {
    gfx_rect(m, top + 80, full, 220, 3, 1);
    const char* t1 = "SEARCHING FOR NEARBY PLAYER...";
    int32_t w1 = gfx_text_w(XSLATE_FONT_UI, t1);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - w1) / 2, top + 140, 36, t1, 1);
    const char* t2 = "OPEN CONNECT FOUR -> PLAY NEARBY ON OTHER XSLATE";
    int32_t w2 = gfx_text_w(XSLATE_FONT_TILE, t2);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - w2) / 2, top + 200, 28, t2, 1);
    drawButton(m, sh - m - 52, full, 52, "CANCEL", true);
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  char status[64];
  if (gMode == MODE_NEARBY && gLinkPhase == 4) {
    x_append_str(status, 0, sizeof(status), "OPPONENT DISCONNECTED");
  } else if (gWinner == 1) {
    x_append_str(status, 0, sizeof(status), "BLACK WINS!");
  } else if (gWinner == 2) {
    x_append_str(status, 0, sizeof(status), gMode == MODE_AI ? "AI WINS!" : "WHITE WINS!");
  } else if (gWinner == 3) {
    x_append_str(status, 0, sizeof(status), "DRAW GAME!");
  } else if (gMode == MODE_NEARBY) {
    size_t p = x_append_str(status, 0, sizeof(status), gLinkPhase == 2 ? "YOUR TURN VS " : "WAITING ON ");
    x_append_str(status, p, sizeof(status), gPeerName[0] ? gPeerName : "PEER");
  } else {
    x_append_str(status, 0, sizeof(status), gTurn == 1 ? "BLACK TURN - TAP A COLUMN" : "WHITE TURN - TAP A COLUMN");
  }
  int32_t sw2 = gfx_text_w(XSLATE_FONT_UI, status);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - sw2) / 2, top + 10, 28, status, 1);

  int32_t btnH = 52;
  int32_t btnY = sh - m - btnH;
  int32_t availH = btnY - (top + 54) - 16;
  int32_t cell = x_min(full / COLS, availH / ROWS);
  int32_t bw = cell * COLS, bh = cell * ROWS;
  int32_t bx = (sw - bw) / 2;
  int32_t by = top + 54 + (availH - bh) / 2;

  gfx_rect(bx, by, bw, bh, 3, 1);
  for (int c = 1; c < COLS; ++c) gfx_line(bx + c * cell, by, bx + c * cell, by + bh, 1);
  for (int r = 1; r < ROWS; ++r) gfx_line(bx, by + r * cell, bx + bw, by + r * cell, 1);

  int32_t rad = (cell * 38) / 100;
  for (int r = 0; r < ROWS; ++r) {
    for (int c = 0; c < COLS; ++c) {
      int32_t cx = bx + c * cell + cell / 2;
      int32_t cy = by + r * cell + cell / 2;
      if (gBoard[r][c] == 1) {
        gfx_fill_circle(cx, cy, rad, 1);
      } else if (gBoard[r][c] == 2) {
        gfx_circle(cx, cy, rad, 1);
        gfx_circle(cx, cy, rad - 1, 1);
        gfx_circle(cx, cy, rad - 2, 1);
      }
    }
  }

  int32_t half = (full - 12) / 2;
  drawButton(m, btnY, half, btnH, "NEW GAME", false);
  drawButton(m + half + 12, btnY, half, btnH, "MENU", true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderRules() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("CONNECT FOUR RULES");
  static const char* kLines[] = {
      "DROP DISCS INTO ANY OF THE 7 COLUMNS.",
      "FIRST PLAYER TO CONNECT 4 IN A ROW",
      "(HORIZONTAL, VERTICAL, OR DIAGONAL) WINS.",
      "",
      "PLAY NEARBY CONNECTS TWO XSLATE DEVICES",
      "DIRECTLY OVER ESP-NOW WITH NO WI-FI NEEDED.",
  };
  int32_t y = top + 30;
  for (int i = 0; i < 6; ++i) {
    if (kLines[i][0]) gfx_draw_caps_centered(XSLATE_FONT_TILE, m, y, 32, kLines[i], 1);
    y += 40;
  }
  drawButton(m, sh - m - 52, full, 52, "BACK", true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x43463434u;
  loadStats();
  gScreen = SCR_MENU;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == SCR_MENU) {
      sys_leave();
      return;
    }
    link_stop();
    gScreen = SCR_MENU;
    sys_request_update();
    return;
  }

  bool dirty = false;

  // Pump LinkPlay ESP-NOW session when in Nearby mode
  if (gScreen == SCR_PLAY && gMode == MODE_NEARBY) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (gLinkPhase == 2 || gLinkPhase == 3) {
        gMyPiece = link_is_first() ? 1 : 2;
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
      }
      dirty = true;
    }
    NetState st;
    if (link_recv(&st, (int32_t)sizeof(st)) == (int32_t)sizeof(st)) {
      x_memcpy(gBoard, st.board, sizeof(gBoard));
      gTurn = st.turn;
      gWinner = st.winner;
      gLastCol = st.lastCol;
      dirty = true;
    }
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;
    int32_t btnY = sh - m - 52;

    if (gScreen == SCR_MENU) {
      if (ty >= btnY) {
        sys_leave();
        return;
      }
      int idx = (ty - (top + 46)) / (72 + 14);
      if (ty >= top + 46 && idx >= 0 && idx < 5) {
        gMenuCur = idx;
        if (idx == 0) startMatch(MODE_AI);
        else if (idx == 1) gAiLevel = (gAiLevel + 1) % 3;
        else if (idx == 2) startMatch(MODE_2P);
        else if (idx == 3) startMatch(MODE_NEARBY);
        else gScreen = SCR_RULES;
        dirty = true;
      }
    } else if (gScreen == SCR_PLAY) {
      if (gMode == MODE_NEARBY && gLinkPhase == 1) {
        if (ty >= btnY) {
          link_stop();
          gScreen = SCR_MENU;
          dirty = true;
        }
      } else if (ty >= btnY) {
        int32_t half = (full - 12) / 2;
        if (tx < m + half) startMatch(gMode);
        else { link_stop(); gScreen = SCR_MENU; }
        dirty = true;
      } else {
        int32_t availH = btnY - (top + 54) - 16;
        int32_t cell = x_min(full / COLS, availH / ROWS);
        int32_t bw = cell * COLS, bh = cell * ROWS;
        int32_t bx = (sw - bw) / 2;
        int32_t by = top + 54 + (availH - bh) / 2;
        if (tx >= bx && tx < bx + bw && ty >= by && ty < by + bh) {
          playCol((tx - bx) / cell);
          dirty = true;
        }
      }
    } else {
      if (ty >= btnY) {
        gScreen = SCR_MENU;
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  if (gScreen == SCR_MENU) renderMenu();
  else if (gScreen == SCR_PLAY) renderPlay();
  else renderRules();
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  link_stop();
  saveStats();
}

}  // extern "C"
