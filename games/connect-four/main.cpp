#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "ConnectFourBrain.h"
#include "ConnectFourCore.h"

namespace c4 = connectfour;

static_assert(sizeof(c4::Game) == 46, "connectfour::Game must be 46 bytes for CrossPlay LinkPlay parity");

namespace {

enum class Screen : uint8_t { Menu, Play, Result, HowTo };
enum class Mode : uint8_t { Solo, PassAndPlay, Nearby };

struct SaveData {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
  int32_t draws;
  int32_t lastOutcome;  // 0=won, 1=lost, 2=draw, -1=none
  int32_t lastLine[c4::kLine];
  uint8_t lastCells[c4::kCells];
  uint8_t hasHistory;
  uint8_t aiLevel;  // 0=Easy, 1=Medium, 2=Hard
  uint8_t pad[2];
};

static constexpr uint32_t kSaveMagic = 0x43345632u;  // "C4V2"
static constexpr int32_t kGameIdConnectFour = 0x0201;
static constexpr int kDiscsPerSide = c4::kCells / 2;

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static c4::Game gGame{};
static uint8_t gSeat = c4::kLight;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;
static int gHowToPage = 0;

// Nearby LinkPlay state
static int gLinkPhase = 0;  // 0=Off, 1=Searching, 2=YourTurn, 3=TheirTurn, 4=Ended
static char gPeerName[24] = "";

static uint32_t gRng = 0x43463231u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x13579BDFu;
  return gRng;
}

static SaveData gSave = {kSaveMagic, 0, 0, 0, -1, {-1, -1, -1, -1}, {}, 0, 2, {0, 0}};

// 64x16 LightGray 25% dither tile (128 bytes) for fast CrossPlay board slab rendering
static uint8_t gLightDitherTile[8 * 16];
static bool gDitherInit = false;

static void ensureDitherTile() {
  if (gDitherInit) return;
  for (int row = 0; row < 16; ++row) {
    uint8_t b = 0x00;
    if ((row & 3) == 0) b = 0x88;       // pixel at col 0, 4
    else if ((row & 3) == 2) b = 0x22;  // pixel at col 2, 6
    for (int i = 0; i < 8; ++i) gLightDitherTile[row * 8 + i] = b;
  }
  gDitherInit = true;
}

static void fillLightDither(int32_t x, int32_t y, int32_t w, int32_t h) {
  ensureDitherTile();
  gfx_fill_rect(x, y, w, h, 0);
  for (int32_t yy = 0; yy < h; yy += 16) {
    int32_t bh = std::min<int32_t>(16, h - yy);
    for (int32_t xx = 0; xx < w; xx += 64) {
      int32_t bw = std::min<int32_t>(64, w - xx);
      gfx_blit_1bpp(gLightDitherTile, bw, bh, x + xx, y + yy, 1);
    }
  }
}

// Draws a CrossPlay-style disc: dark = solid black, light = white with heavy black ring
static void drawRingDisc(int32_t cx, int32_t cy, int32_t radius, int32_t weight, bool dark) {
  if (dark) {
    gfx_fill_circle(cx, cy, radius, 1);
  } else {
    gfx_fill_circle(cx, cy, radius, 1);
    if (radius > weight) {
      gfx_fill_circle(cx, cy, radius - weight, 0);
    }
  }
}

// Draws a dimmed/dithered circle for unavailable lip slots
static void drawDimmedDisc(int32_t cx, int32_t cy, int32_t radius) {
  gfx_fill_circle(cx, cy, radius, 0);
  const int32_t r2 = radius * radius;
  for (int32_t dy = -radius; dy <= radius; ++dy) {
    for (int32_t dx = -radius; dx <= radius; ++dx) {
      if (dx * dx + dy * dy <= r2 && ((dx + dy) & 1) == 0) {
        gfx_pixel(cx + dx, cy + dy, 1);
      }
    }
  }
}

// Thick brush line through the 4 winning discs, matching ConnectFourScreens.cpp
static void drawThickLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t weight, int32_t black) {
  int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
  int32_t dy = y1 > y0 ? y1 - y0 : y0 - y1;
  int32_t steps = dx > dy ? dx : dy;
  if (steps == 0) steps = 1;
  int32_t half = weight / 2;
  for (int32_t step = 0; step <= steps; ++step) {
    int32_t x = x0 + ((x1 - x0) * step) / steps;
    int32_t y = y0 + ((y1 - y0) * step) / steps;
    gfx_fill_rect(x - half, y - half, weight, weight, black);
  }
}

static void saveStats() { fs_write("c4_v2.sav", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp{};
  if (fs_read("c4_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
    if (gSave.aiLevel > 2) gSave.aiLevel = 2;
  }
}

static void recordResult() {
  if (gResultRecorded || !c4::over(gGame)) return;
  gResultRecorded = true;

  const bool won = (gSeat == c4::kLight && gGame.outcome == c4::Outcome::LightWins) ||
                   (gSeat == c4::kDark && gGame.outcome == c4::Outcome::DarkWins);
  if (gGame.outcome == c4::Outcome::Draw) {
    gSave.draws++;
    gSave.lastOutcome = 2;
  } else if (won) {
    gSave.wins++;
    gSave.lastOutcome = 0;
  } else {
    gSave.losses++;
    gSave.lastOutcome = 1;
  }

  for (int col = 0; col < c4::kColumns; ++col) {
    for (int row = 0; row < c4::kRows; ++row) {
      uint8_t cell = gGame.cell[col][row];
      if (gSeat == c4::kDark && cell != c4::kEmpty) cell = c4::other(cell);
      gSave.lastCells[col * c4::kRows + row] = cell;
    }
  }
  for (int i = 0; i < c4::kLine; ++i) gSave.lastLine[i] = -1;
  int lineTmp[c4::kLine] = {-1, -1, -1, -1};
  if (gGame.outcome == c4::Outcome::LightWins) {
    c4::winningLine(gGame, c4::kLight, lineTmp);
  } else if (gGame.outcome == c4::Outcome::DarkWins) {
    c4::winningLine(gGame, c4::kDark, lineTmp);
  }
  for (int i = 0; i < c4::kLine; ++i) gSave.lastLine[i] = lineTmp[i];
  gSave.hasHistory = 1;
  saveStats();
}

static int chooseAiColumn() {
  if (gSave.aiLevel == 2) {
    // Full CrossPlay 7-ply alpha-beta brain
    return c4::chooseColumn(gGame);
  }
  // Easy / Medium: still take immediate win or block immediate loss, else shallower search
  const uint8_t side = gGame.turn;
  const uint8_t enemy = c4::other(side);
  for (int col = 0; col < c4::kColumns; ++col) {
    if (!c4::canDrop(gGame, col)) continue;
    c4::Game test = gGame;
    c4::drop(test, col);
    if ((side == c4::kLight && test.outcome == c4::Outcome::LightWins) ||
        (side == c4::kDark && test.outcome == c4::Outcome::DarkWins)) {
      return col;
    }
  }
  if (gSave.aiLevel == 0) {
    // Easy: 50% chance to block immediate threat, otherwise random legal column
    if ((rngNext() & 1u) != 0) {
      for (int col = 0; col < c4::kColumns; ++col) {
        if (!c4::canDrop(gGame, col)) continue;
        c4::Game test = gGame;
        test.turn = enemy;
        c4::drop(test, col);
        if ((enemy == c4::kLight && test.outcome == c4::Outcome::LightWins) ||
            (enemy == c4::kDark && test.outcome == c4::Outcome::DarkWins)) {
          return col;
        }
      }
    }
    int legal[c4::kColumns];
    int n = 0;
    for (int col = 0; col < c4::kColumns; ++col)
      if (c4::canDrop(gGame, col)) legal[n++] = col;
    return n > 0 ? legal[rngNext() % (uint32_t)n] : c4::kNoColumn;
  }

  // Medium: 3-ply negamax using CrossPlay's exact evaluation
  int bestCol = c4::kNoColumn;
  int bestScore = -c4::kWinScore * 2;
  static constexpr int kOrder[c4::kColumns] = {3, 2, 4, 1, 5, 0, 6};
  for (int col : kOrder) {
    if (!c4::canDrop(gGame, col)) continue;
    c4::Game next = gGame;
    c4::drop(next, col);
    int score = -c4::negamax(next, next.turn, 2, -c4::kWinScore * 2, c4::kWinScore * 2);
    if (score > bestScore) {
      bestScore = score;
      bestCol = col;
    }
  }
  return bestCol;
}

static uint8_t openColumnsMask(const c4::Game& g) {
  uint8_t mask = 0;
  for (int col = 0; col < c4::kColumns; ++col) {
    if (c4::canDrop(g, col)) mask |= (uint8_t)(1u << col);
  }
  return mask;
}

static void startMatch(Mode mode) {
  link_stop();
  gMode = mode;
  c4::start(gGame);
  gSeat = c4::kLight;
  gResultRecorded = false;
  gAiPending = false;
  gAiRendered = false;
  gLinkPhase = 0;
  gPeerName[0] = '\0';
  if (gMode == Mode::Nearby) {
    if (link_start(kGameIdConnectFour)) {
      gLinkPhase = 1;
    }
  }
  gScreen = Screen::Play;
}

// ---- Board geometry (shared between drawing and hit testing) ----

struct BoardGeom {
  int32_t cell;
  int32_t gridW;
  int32_t gridH;
  int32_t lipH;
  int32_t left;
  int32_t lipTop;
  int32_t gridTop;
  int32_t frame;
};

static BoardGeom computeBoardGeom(bool includeLip) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  BoardGeom g{};
  g.frame = 4;
  int32_t maxCellW = (full - g.frame * 2) / c4::kColumns;
  // Reserve bottom space for disc trays + status capsule (play) or two buttons (result)
  int32_t bottomReserve = includeLip ? 156 : 148;
  int32_t lipH = includeLip ? 42 : 0;
  int32_t availH = sh - m - bottomReserve - (top + 8) - lipH - g.frame * 2;
  int32_t maxCellH = availH / c4::kRows;
  g.cell = std::min<int32_t>(64, std::min(maxCellW, maxCellH));
  if (g.cell < 44) g.cell = 44;
  g.gridW = g.cell * c4::kColumns;
  g.gridH = g.cell * c4::kRows;
  g.lipH = includeLip ? std::max<int32_t>(34, (g.cell * 42) / 64) : 0;
  g.left = (sw - g.gridW) / 2;
  g.lipTop = top + 10 + g.frame;
  g.gridTop = g.lipTop + g.lipH;
  return g;
}

static void drawBoardSlab(const BoardGeom& g, const c4::Game& game, uint8_t waitingMask, uint8_t seat,
                          const int* markLine) {
  int32_t slabH = g.gridH + g.lipH;
  gfx_rect(g.left - g.frame, g.lipTop - g.frame, g.gridW + g.frame * 2, slabH + g.frame * 2, g.frame, 1);
  fillLightDither(g.left, g.lipTop, g.gridW, slabH);

  int32_t discRad = (g.cell * 26) / 64;
  int32_t ringW = std::max<int32_t>(3, (g.cell * 4) / 64);
  int32_t lipRad = (g.cell * 16) / 64;

  // Drop lip channel above the grid
  if (g.lipH > 0) {
    for (int col = 0; col < c4::kColumns; ++col) {
      int32_t cx = g.left + col * g.cell + g.cell / 2;
      int32_t cy = g.lipTop + g.lipH / 2;
      if ((waitingMask & (1u << col)) != 0) {
        drawRingDisc(cx, cy, lipRad, ringW, seat == c4::kDark);
      } else {
        drawDimmedDisc(cx, cy, lipRad);
      }
    }
    gfx_fill_rect(g.left, g.gridTop - 3, g.gridW, 3, 1);
  }

  // 42 punched holes + placed discs
  for (int col = 0; col < c4::kColumns; ++col) {
    for (int row = 0; row < c4::kRows; ++row) {
      int drawRow = c4::kRows - 1 - row;
      int32_t cx = g.left + col * g.cell + g.cell / 2;
      int32_t cy = g.gridTop + drawRow * g.cell + g.cell / 2;
      gfx_fill_circle(cx, cy, discRad, 0);
      uint8_t piece = game.cell[col][row];
      if (piece != c4::kEmpty) {
        drawRingDisc(cx, cy, discRad, ringW, piece == c4::kDark);
      }
    }
  }

  // Last-move dot marker (suppressed on Result screen)
  if (markLine == nullptr && game.lastColumn >= 0 && game.lastColumn < c4::kColumns &&
      game.lastRow >= 0 && game.lastRow < c4::kRows) {
    int drawRow = c4::kRows - 1 - game.lastRow;
    int32_t cx = g.left + game.lastColumn * g.cell + g.cell / 2;
    int32_t cy = g.gridTop + drawRow * g.cell + g.cell / 2;
    bool dark = game.cell[game.lastColumn][game.lastRow] == c4::kDark;
    int32_t dotR = std::max<int32_t>(5, g.cell / 8);
    gfx_fill_circle(cx, cy, dotR, dark ? 0 : 1);
  }

  // Winning 4-in-a-row thick contrasting line
  if (markLine != nullptr && markLine[0] >= 0 && markLine[c4::kLine - 1] >= 0) {
    int c0 = markLine[0] / c4::kRows;
    int r0 = markLine[0] % c4::kRows;
    int c1 = markLine[c4::kLine - 1] / c4::kRows;
    int r1 = markLine[c4::kLine - 1] % c4::kRows;
    bool darkWin = game.cell[c0][r0] == c4::kDark;
    int32_t x0 = g.left + c0 * g.cell + g.cell / 2;
    int32_t y0 = g.gridTop + (c4::kRows - 1 - r0) * g.cell + g.cell / 2;
    int32_t x1 = g.left + c1 * g.cell + g.cell / 2;
    int32_t y1 = g.gridTop + (c4::kRows - 1 - r1) * g.cell + g.cell / 2;
    drawThickLine(x0, y0, x1, y1, 7, darkWin ? 0 : 1);
  }
}

static void drawMiniSlab(int32_t left, int32_t top, int32_t cell, const uint8_t* cells, const int32_t* line) {
  int32_t w = cell * c4::kColumns;
  int32_t h = cell * c4::kRows;
  gfx_rect(left - 3, top - 3, w + 6, h + 6, 3, 1);
  fillLightDither(left, top, w, h);
  int32_t rad = std::max<int32_t>(4, (cell * 26) / 64);
  for (int col = 0; col < c4::kColumns; ++col) {
    for (int row = 0; row < c4::kRows; ++row) {
      int32_t cx = left + col * cell + cell / 2;
      int32_t cy = top + (c4::kRows - 1 - row) * cell + cell / 2;
      gfx_fill_circle(cx, cy, rad, 0);
      uint8_t p = cells[col * c4::kRows + row];
      if (p != c4::kEmpty) {
        drawRingDisc(cx, cy, rad, 2, p == c4::kDark);
      }
    }
  }
  if (line && line[0] >= 0) {
    int32_t wt = std::max<int32_t>(2, cell / 10);
    for (int i = 0; i < c4::kLine; ++i) {
      if (line[i] < 0) continue;
      int col = line[i] / c4::kRows;
      int row = line[i] % c4::kRows;
      int32_t cx = left + col * cell + cell / 2;
      int32_t cy = top + (c4::kRows - 1 - row) * cell + cell / 2;
      bool dark = cells[col * c4::kRows + row] == c4::kDark;
      gfx_fill_rect(cx - wt, cy - wt, wt * 2, wt * 2, dark ? 0 : 1);
    }
  }
}

// ---- Screens ----

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("CONNECT FOUR");

  // Record band + rule
  char rec[48];
  std::snprintf(rec, sizeof(rec), "%d PLAYED   %d WON", (int)(gSave.wins + gSave.losses + gSave.draws),
                (int)gSave.wins);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, m, top + 4, 22, rec, 1);
  int32_t ruleY = top + 30;
  gfx_fill_rect(m, ruleY, full, 2, 1);

  // Bottom-anchored menu buttons
  int32_t btnH = 54;
  int32_t gap = 10;
  int32_t exitY = sh - m - 48;
  int32_t menuCount = 5;
  int32_t menuTop = exitY - 12 - menuCount * btnH - (menuCount - 1) * gap;

  // Mini-slab ornament of last finished game if room allows
  int32_t availOrnH = menuTop - (ruleY + 8);
  if (gSave.hasHistory && availOrnH >= 130) {
    int32_t miniCell = std::min<int32_t>(26, (availOrnH - 36) / c4::kRows);
    if (miniCell >= 14) {
      int32_t slabW = miniCell * c4::kColumns;
      int32_t slabH = miniCell * c4::kRows;
      int32_t blockH = slabH + 26;
      int32_t slabY = ruleY + 8 + (availOrnH - blockH) / 2;
      drawMiniSlab((sw - slabW) / 2, slabY, miniCell, gSave.lastCells, gSave.lastLine);
      const char* cap = gSave.lastOutcome == 0 ? "LAST GAME: YOU WON"
                        : (gSave.lastOutcome == 1 ? "LAST GAME: THEY WON" : "LAST GAME: A DRAW");
      xui_draw_fitted_centered(XSLATE_FONT_TILE, m, slabY + slabH + 6, full, 20, cap, 1);
    }
  }

  char aiLbl[32];
  std::snprintf(aiLbl, sizeof(aiLbl), "AI LEVEL: %s",
                gSave.aiLevel == 0 ? "EASY" : (gSave.aiLevel == 1 ? "MEDIUM" : "HARD"));

  const char* items[5] = {"PLAY", aiLbl, "PLAY NEARBY", "PASS & PLAY (2P)", "HOW TO PLAY"};
  for (int i = 0; i < 5; ++i) {
    xui_draw_button(m, menuTop + i * (btnH + gap), full, btnH, items[i], i == 0 ? 1 : 0, XSLATE_FONT_UI);
  }
  xui_draw_button(m, exitY, full, 48, "EXIT", 0, XSLATE_FONT_UI);

  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band(gMode == Mode::Nearby ? "CONNECT FOUR - NEARBY"
                                        : (gMode == Mode::PassAndPlay ? "CONNECT FOUR - 2P" : "CONNECT FOUR"));

  if (gMode == Mode::Nearby && gLinkPhase == 1) {
    gfx_rect(m, top + 60, full, 260, 3, 1);
    xui_draw_wrapped(XSLATE_FONT_UI, m + 18, top + 84, full - 36, 96, "LOOKING FOR A PLAYER...", 1, 1);
    xui_draw_wrapped(XSLATE_FONT_TILE, m + 18, top + 188, full - 36, 108,
                     "OPEN CONNECT FOUR -> PLAY NEARBY ON ANOTHER XSLATE DEVICE.", 1, 1);
    xui_draw_button(m, sh - m - 52, full, 52, "CANCEL", 1, XSLATE_FONT_UI);
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  if (gMode == Mode::Nearby && gLinkPhase == 4) {
    gfx_rect(m, top + 80, full, 200, 3, 1);
    xui_draw_wrapped(XSLATE_FONT_UI, m + 18, top + 110, full - 36, 140, "OPPONENT DISCONNECTED.", 1, 1);
    xui_draw_button(m, sh - m - 52, full, 52, "BACK TO MENU", 1, XSLATE_FONT_UI);
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == 2)
                  : (gMode == Mode::PassAndPlay ? true : (gGame.turn == gSeat));
  uint8_t activeDiscColor = (gMode == Mode::PassAndPlay) ? gGame.turn : gSeat;

  BoardGeom bg = computeBoardGeom(true);
  drawBoardSlab(bg, gGame, yourTurn ? openColumnsMask(gGame) : 0, activeDiscColor, nullptr);

  // Remaining disc trays (theirs on top, yours on bottom)
  int played[2] = {0, 0};
  for (int col = 0; col < c4::kColumns; ++col) {
    for (int row = 0; row < c4::kRows; ++row) {
      if (gGame.cell[col][row] == c4::kLight) played[0]++;
      else if (gGame.cell[col][row] == c4::kDark) played[1]++;
    }
  }

  int32_t pillH = 50;
  int32_t pillY = sh - m - pillH;
  int32_t smallR = 7;
  int32_t rowPitch = 24;
  int32_t trayTop = pillY - 14 - rowPitch * 2;
  int32_t dotPitch = std::min<int32_t>(18, (bg.gridW - 44) / kDiscsPerSide);
  if (dotPitch < 12) dotPitch = 12;

  for (int strip = 0; strip < 2; ++strip) {
    uint8_t side = (strip == 0) ? c4::other(gSeat) : gSeat;
    int held = kDiscsPerSide - played[side == c4::kLight ? 0 : 1];
    if (held < 0) held = 0;
    int32_t cy = trayTop + strip * rowPitch + smallR + 2;
    char lead[8];
    std::snprintf(lead, sizeof(lead), "%d", held);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, bg.left, cy - 10, 20, lead, 1);
    for (int i = 0; i < held; ++i) {
      drawRingDisc(bg.left + 38 + smallR + i * dotPitch, cy, smallR, 2, side == c4::kDark);
    }
  }

  // Bottom status capsule + Menu button
  char status[64];
  if (gMode == Mode::PassAndPlay) {
    std::snprintf(status, sizeof(status), gGame.turn == c4::kLight ? "LIGHT DROP" : "DARK DROP");
  } else if (gMode == Mode::Nearby) {
    if (yourTurn) {
      std::snprintf(status, sizeof(status), "YOUR DROP");
    } else if (gPeerName[0]) {
      std::snprintf(status, sizeof(status), "%s'S DROP", gPeerName);
    } else {
      std::snprintf(status, sizeof(status), "THEIR DROP");
    }
  } else {
    std::snprintf(status, sizeof(status), yourTurn ? "YOUR DROP" : "THEIR DROP");
  }
  int32_t menuW = 104;
  int32_t capW = full - menuW - 10;
  xui_draw_button(m, pillY, capW, pillH, status, yourTurn ? 1 : 0, XSLATE_FONT_UI);
  xui_draw_button(m + capW + 10, pillY, menuW, pillH, "MENU", 0, XSLATE_FONT_TILE);

  gfx_commit(XSLATE_REFRESH_FAST);
  if (gAiPending) gAiRendered = true;
}

static void renderResult() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  const bool won = (gSeat == c4::kLight && gGame.outcome == c4::Outcome::LightWins) ||
                   (gSeat == c4::kDark && gGame.outcome == c4::Outcome::DarkWins);
  char hdr[48];
  if (gGame.outcome == c4::Outcome::Draw) {
    std::snprintf(hdr, sizeof(hdr), "A DRAW");
  } else if (gMode == Mode::PassAndPlay) {
    std::snprintf(hdr, sizeof(hdr), gGame.outcome == c4::Outcome::LightWins ? "LIGHT WINS" : "DARK WINS");
  } else if (!won && gMode == Mode::Nearby && gPeerName[0]) {
    std::snprintf(hdr, sizeof(hdr), "%s WINS", gPeerName);
  } else {
    std::snprintf(hdr, sizeof(hdr), won ? "YOU WIN" : "THEY WIN");
  }
  gfx_header_band(hdr);

  int line[c4::kLine] = {-1, -1, -1, -1};
  const int* markLine = nullptr;
  if (gGame.outcome == c4::Outcome::LightWins && c4::winningLine(gGame, c4::kLight, line)) {
    markLine = line;
  } else if (gGame.outcome == c4::Outcome::DarkWins && c4::winningLine(gGame, c4::kDark, line)) {
    markLine = line;
  }

  BoardGeom bg = computeBoardGeom(false);
  drawBoardSlab(bg, gGame, 0, gSeat, markLine);

  int32_t btnH = 52;
  int32_t doneY = sh - m - btnH;
  int32_t againY = doneY - btnH - 10;
  xui_draw_button(m, againY, full, btnH, "PLAY AGAIN", 1, XSLATE_FONT_UI);
  xui_draw_button(m, doneY, full, btnH, "DONE", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderHowTo() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  char hdr[32];
  std::snprintf(hdr, sizeof(hdr), "HOW TO PLAY (%d/3)", gHowToPage + 1);
  gfx_header_band(hdr);

  static const char* kLines[3] = {
      "TAP A COLUMN. YOUR DISC FALLS TO THE LOWEST FREE PLACE IN IT.",
      "FOUR IN A LINE WINS. ACROSS, UP, OR ON EITHER DIAGONAL LIKE THIS ONE.",
      "A FULL COLUMN STOPS TAKING DISCS, AND ITS SLOT AT THE TOP GOES GREY.",
  };
  xui_draw_wrapped(XSLATE_FONT_UI, m, top + 12, full, 120, kLines[gHowToPage], 1, 1);

  // 4x4 real-scale board fragment illustrating each rule
  static const char* const kBoards[3][4] = {
      {"....", "....", ".L..", ".D.."},
      {"...L", "..LD", ".LDD", "LDLD"},
      {"D...", "L...", "D...", "LD.."},
  };
  int32_t cell = 56;
  int32_t fragW = cell * 4;
  int32_t fx = (sw - fragW) / 2;
  int32_t btnY = sh - m - 52;
  int32_t fy = top + 148 + std::max<int32_t>(28, (btnY - (top + 148) - fragW) / 2);

  gfx_rect(fx - 4, fy - 4, fragW + 8, fragW + 8, 4, 1);
  fillLightDither(fx, fy, fragW, fragW);
  int32_t rad = (cell * 26) / 64;
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) {
      int32_t cx = fx + c * cell + cell / 2;
      int32_t cy = fy + r * cell + cell / 2;
      gfx_fill_circle(cx, cy, rad, 0);
      char ch = kBoards[gHowToPage][r][c];
      if (ch == 'L' || ch == 'D') drawRingDisc(cx, cy, rad, 4, ch == 'D');
    }
  }
  if (gHowToPage == 0) {
    drawRingDisc(fx + cell + cell / 2, fy - 24, 14, 3, false);
  } else if (gHowToPage == 1) {
    drawThickLine(fx + cell / 2, fy + 3 * cell + cell / 2, fx + 3 * cell + cell / 2, fy + cell / 2, 7, 1);
  } else {
    drawDimmedDisc(fx + cell / 2, fy - 24, 14);
  }

  xui_draw_button(m, btnY, full, 52, gHowToPage < 2 ? "NEXT" : "GOT IT", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x43463231u;
  loadStats();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) {
      sys_leave();
      return;
    }
    link_stop();
    gAiPending = false;
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;

  // Execute AI turn after player's move has painted
  if (gScreen == Screen::Play && gMode == Mode::Solo && gAiPending && gAiRendered) {
    gAiPending = false;
    gAiRendered = false;
    if (!c4::over(gGame) && gGame.turn != gSeat) {
      int col = chooseAiColumn();
      if (col != c4::kNoColumn) {
        c4::drop(gGame, col);
        if (c4::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
        }
        dirty = true;
      }
    }
  }

  // Pump LinkPlay ESP-NOW session (exact 46-byte connectfour::Game wire protocol!)
  if ((gScreen == Screen::Play || gScreen == Screen::Result) && gMode == Mode::Nearby) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (prev == 1 && (gLinkPhase == 2 || gLinkPhase == 3)) {
        // Match just started: both sides start empty board, host goes first (Light)
        gSeat = link_is_first() ? c4::kLight : c4::kDark;
        c4::start(gGame);
        gResultRecorded = false;
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Play;
      }
      dirty = true;
    }

    c4::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      if (c4::plausible(arriving)) {
        gGame = arriving;
        if (c4::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
        }
        dirty = true;
      }
    }
  }

  // Side buttons for HowTo paging
  if (gScreen == Screen::HowTo) {
    if (input_was_pressed(XSLATE_BTN_DOWN)) {
      gHowToPage = (gHowToPage + 1) % 3;
      dirty = true;
    } else if (input_was_pressed(XSLATE_BTN_UP)) {
      gHowToPage = (gHowToPage + 2) % 3;
      dirty = true;
    }
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t full = sw - 2 * m;

    if (gScreen == Screen::Menu) {
      int32_t btnH = 54, gap = 10;
      int32_t exitY = sh - m - 48;
      int32_t menuTop = exitY - 12 - 5 * btnH - 4 * gap;
      if (ty >= exitY) {
        sys_leave();
        return;
      }
      if (ty >= menuTop && ty < exitY - 12) {
        int idx = (ty - menuTop) / (btnH + gap);
        if (idx == 0) startMatch(Mode::Solo);
        else if (idx == 1) { gSave.aiLevel = (uint8_t)((gSave.aiLevel + 1) % 3); saveStats(); }
        else if (idx == 2) startMatch(Mode::Nearby);
        else if (idx == 3) startMatch(Mode::PassAndPlay);
        else if (idx == 4) { gHowToPage = 0; gScreen = Screen::HowTo; }
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t pillH = 50;
      int32_t pillY = sh - m - pillH;
      if (gMode == Mode::Nearby && (gLinkPhase == 1 || gLinkPhase == 4)) {
        if (ty >= sh - m - 52) {
          link_stop();
          gScreen = Screen::Menu;
          dirty = true;
        }
      } else if (ty >= pillY) {
        int32_t menuW = 104;
        int32_t capW = full - menuW - 10;
        if (tx >= m + capW + 10) {
          link_stop();
          gAiPending = false;
          gScreen = Screen::Menu;
          dirty = true;
        }
      } else {
        BoardGeom bg = computeBoardGeom(true);
        if (tx >= bg.left && tx < bg.left + bg.gridW && ty >= bg.lipTop && ty < bg.gridTop + bg.gridH + bg.frame) {
          int col = (tx - bg.left) / bg.cell;
          bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == 2)
                          : (gMode == Mode::PassAndPlay ? true : (gGame.turn == gSeat));
          if (yourTurn && !c4::over(gGame) && c4::drop(gGame, col)) {
            if (gMode == Mode::Nearby) {
              link_send(&gGame, (int32_t)sizeof(gGame));
              gLinkPhase = 3;
            }
            if (c4::over(gGame)) {
              recordResult();
              gScreen = Screen::Result;
            } else if (gMode == Mode::Solo) {
              gAiPending = true;
              gAiRendered = false;
            }
            dirty = true;
          }
        }
      }
    } else if (gScreen == Screen::Result) {
      int32_t btnH = 52;
      int32_t doneY = sh - m - btnH;
      int32_t againY = doneY - btnH - 10;
      if (ty >= doneY) {
        link_stop();
        gScreen = Screen::Menu;
        dirty = true;
      } else if (ty >= againY && ty < doneY) {
        startMatch(gMode);
        dirty = true;
      }
    } else if (gScreen == Screen::HowTo) {
      if (ty >= sh - m - 52) {
        if (gHowToPage < 2) gHowToPage++;
        else gScreen = Screen::Menu;
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Menu: renderMenu(); break;
    case Screen::Play: renderPlay(); break;
    case Screen::Result: renderResult(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  link_stop();
  saveStats();
}

}  // extern "C"
