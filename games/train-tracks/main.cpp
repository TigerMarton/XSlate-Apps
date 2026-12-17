#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "TrainTracksFallback.h"
#include "TrainTracksFlow.h"
#include "TrainTracksGame.h"

namespace tt = traintracks;

namespace {

enum class Screen : uint8_t { Menu, Play, HowTo };

struct SaveRecord {
  uint32_t magic;
  int32_t solvedTotal;
  uint8_t level;
  uint8_t hasGame;
  uint8_t pad[2];
  tt::Game game;
};

static constexpr uint32_t kSaveMagic = 0x54545632u;  // "TTV2"

static Screen gScreen = Screen::Menu;
static tt::Game gGame{};
static tt::GenWork gWork{};
static tt::Solver gSolver{};
static SaveRecord gSave{};
static bool gCrossMode = false;
static char gNotice[64] = "";
static uint32_t gRng = 0x54524149u;

static uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  gRng = x ? x : 0x9E3779B9u;
  return gRng;
}

static void saveAll() {
  gSave.magic = kSaveMagic;
  if (gSave.hasGame) gSave.game = gGame;
  fs_write("traintracks_v2.sav", &gSave, (int32_t)sizeof(gSave));
}

static void loadAll() {
  SaveRecord tmp{};
  if (fs_read("traintracks_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
    if (gSave.hasGame && tt::validPuzzle(gSave.game.puzzle)) {
      gGame = gSave.game;
    } else {
      gSave.hasGame = 0;
    }
  } else {
    std::memset(&gSave, 0, sizeof(gSave));
    gSave.magic = kSaveMagic;
    gSave.level = (uint8_t)tt::Level::Easy;
  }
}

static void startNewPuzzle(tt::Level lvl) {
  tt::Generated gen{};
  uint32_t seed = rngNext();
  bool ok = tt::generate(lvl, seed, 24, gen, gWork);
  if (!ok) {
    tt::loadFallback(lvl, (int)(seed % tt::kFallbackPerLevel), gen, gWork);
  }
  std::memset(&gGame, 0, sizeof(gGame));
  gGame.level = lvl;
  gGame.seed = seed;
  gGame.attempt = gen.attempt;
  gGame.puzzle = gen.puzzle;
  tt::resetBoard(gGame.board, gGame.puzzle);
  gGame.solved = false;
  gSave.hasGame = 1;
  gCrossMode = false;
  gNotice[0] = '\0';
  saveAll();
  gScreen = Screen::Play;
}

static const char* levelNameStr(tt::Level lvl) {
  switch (lvl) {
    case tt::Level::Easy: return "EASY (6X6)";
    case tt::Level::Medium: return "MEDIUM (8X8)";
    default: return "HARD (10X10)";
  }
}

static void drawTrackPiece(int32_t x, int32_t y, int32_t cell, uint8_t mask) {
  int32_t cx = x + cell / 2;
  int32_t cy = y + cell / 2;
  int32_t w = std::max<int32_t>(4, cell / 7);
  if (mask == 0) {
    // Undecided track square: bold dot in center
    gfx_fill_circle(cx, cy, std::max<int32_t>(4, cell / 6), 1);
    return;
  }
  if (mask & tt::dirBit(tt::kNorth)) xui_draw_thick_line(cx, cy, cx, y, w, 1);
  if (mask & tt::dirBit(tt::kSouth)) xui_draw_thick_line(cx, cy, cx, y + cell, w, 1);
  if (mask & tt::dirBit(tt::kWest)) xui_draw_thick_line(cx, cy, x, cy, w, 1);
  if (mask & tt::dirBit(tt::kEast)) xui_draw_thick_line(cx, cy, x + cell, cy, w, 1);
  gfx_fill_circle(cx, cy, w / 2 + 1, 1);
}

struct GridGeom {
  int32_t cell;
  int32_t gx;
  int32_t gy;
  int32_t sizePx;
};

static GridGeom computeGridGeom(int n) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  int32_t cluePad = 32;
  int32_t availW = full - cluePad - 24;
  int32_t availH = sh - m - 74 - (top + 32) - cluePad - 24;
  GridGeom g{};
  g.cell = std::min(availW / n, availH / n);
  if (g.cell > 56) g.cell = 56;
  if (g.cell < 28) g.cell = 28;
  g.sizePx = g.cell * n;
  g.gx = (sw - (g.sizePx + cluePad)) / 2 + 10;
  g.gy = top + 34 + (sh - m - 74 - (top + 34) - (g.sizePx + cluePad)) / 2;
  return g;
}

// ---- Screens ----

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("TRAIN TRACKS");

  char sub[64];
  std::snprintf(sub, sizeof(sub), "TOTAL SOLVED: %d   |   UNIQUE LOGIC PUZZLES", (int)gSave.solvedTotal);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, sub, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  bool canResume = (gSave.hasGame != 0 && !gGame.solved);
  char lvlLbl[40];
  std::snprintf(lvlLbl, sizeof(lvlLbl), "DIFFICULTY: %s", levelNameStr((tt::Level)gSave.level));

  int32_t rowH = canResume ? 60 : 68;
  int32_t gap = 12;
  int32_t y = top + 52;
  if (canResume) {
    xui_draw_button(m, y, full, rowH, "RESUME PUZZLE", 1, XSLATE_FONT_UI);
    y += rowH + gap;
  }
  xui_draw_button(m, y, full, rowH, "NEW PUZZLE", canResume ? 0 : 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, lvlLbl, 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_button(m, sh - m - 52, full, 52, "EXIT", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  const auto& pz = gGame.puzzle;
  int n = pz.size;
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), gGame.solved ? "TRAIN TRACKS - SOLVED!" : "TRAIN TRACKS (%dX%d)", n, n);
  gfx_header_band(hdr);

  char st[64];
  if (gGame.solved) {
    std::snprintf(st, sizeof(st), "ROUTE COMPLETE! HINTS: %u  CHECKS: %u", gGame.hints, gGame.checks);
  } else if (gNotice[0]) {
    std::snprintf(st, sizeof(st), "%s", gNotice);
  } else {
    std::snprintf(st, sizeof(st), "MODE: %s   (CONNECT A TO B)", gCrossMode ? "MARK X" : "LAY TRACK");
  }
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, st, 1);

  GridGeom gg = computeGridGeom(n);
  uint8_t shapes[tt::kMaxCells] = {};
  tt::inferShapes(gGame.board, pz, shapes);

  gfx_rect(gg.gx, gg.gy, gg.sizePx, gg.sizePx, 3, 1);
  for (int i = 1; i < n; ++i) {
    gfx_line(gg.gx + i * gg.cell, gg.gy, gg.gx + i * gg.cell, gg.gy + gg.sizePx, 1);
    gfx_line(gg.gx, gg.gy + i * gg.cell, gg.gx + gg.sizePx, gg.gy + i * gg.cell, 1);
  }

  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      int idx = tt::cellIndex(r, c);
      int32_t x = gg.gx + c * gg.cell;
      int32_t y = gg.gy + r * gg.cell;
      if (pz.given[idx] != 0) {
        xui_fill_dither(x + 2, y + 2, gg.cell - 4, gg.cell - 4, 0);
      }
      if (gGame.board.cell[idx] == tt::kTrack) {
        drawTrackPiece(x, y, gg.cell, shapes[idx]);
      } else if (gGame.board.cell[idx] == tt::kCross) {
        int32_t pad = std::max<int32_t>(6, gg.cell / 4);
        gfx_line(x + pad, y + pad, x + gg.cell - pad, y + gg.cell - pad, 1);
        gfx_line(x + gg.cell - pad, y + pad, x + pad, y + gg.cell - pad, 1);
      }
      if (gGame.marked[idx]) {
        gfx_rect(x + 2, y + 2, gg.cell - 4, gg.cell - 4, 3, 1);
      }
    }
  }

  // Row clues (right of grid) and Column clues (below grid)
  for (int r = 0; r < n; ++r) {
    char num[4];
    std::snprintf(num, sizeof(num), "%u", pz.rowClue[r]);
    bool met = (tt::rowCount(gGame.board, pz, r) == pz.rowClue[r]);
    int32_t rx = gg.gx + gg.sizePx + 4;
    int32_t ry = gg.gy + r * gg.cell;
    if (met) gfx_fill_rect(rx, ry + 4, 28, gg.cell - 8, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, rx, ry, 28, gg.cell, num, met ? 0 : 1);
  }
  for (int c = 0; c < n; ++c) {
    char num[4];
    std::snprintf(num, sizeof(num), "%u", pz.colClue[c]);
    bool met = (tt::colCount(gGame.board, pz, c) == pz.colClue[c]);
    int32_t cx = gg.gx + c * gg.cell;
    int32_t cy = gg.gy + gg.sizePx + 4;
    if (met) gfx_fill_rect(cx + 4, cy, gg.cell - 8, 26, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx, cy, gg.cell, 26, num, met ? 0 : 1);
  }

  // Draw Gate A and Gate B labels outside the border
  auto drawGate = [&](const tt::Gate& gt, const char* lbl) {
    int32_t cx = gg.gx + gt.col * gg.cell + gg.cell / 2;
    int32_t cy = gg.gy + gt.row * gg.cell + gg.cell / 2;
    if (gt.side == tt::kNorth) cy = gg.gy - 14;
    else if (gt.side == tt::kSouth) cy = gg.gy + gg.sizePx + 42;
    else if (gt.side == tt::kWest) cx = gg.gx - 14;
    else cx = gg.gx + gg.sizePx + 44;
    gfx_fill_circle(cx, cy, 11, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx - 10, cy - 10, 20, 20, lbl, 0);
  };
  drawGate(pz.start, "A");
  drawGate(pz.end, "B");

  // Bottom bar: 5 buttons [TRACK/X] [UNDO] [HINT] [CHK] [MENU]
  int32_t btnH = 50, btnY = sh - m - btnH;
  if (gGame.solved) {
    int32_t half = (full - 10) / 2;
    xui_draw_button(m, btnY, half, btnH, "NEXT PUZZLE", 1, XSLATE_FONT_UI);
    xui_draw_button(m + half + 10, btnY, half, btnH, "MENU", 0, XSLATE_FONT_UI);
  } else {
    int32_t bw = (full - 24) / 5;
    xui_draw_button(m, btnY, bw, btnH, gCrossMode ? "MARK X" : "TRACK", gCrossMode ? 0 : 1, XSLATE_FONT_TILE);
    xui_draw_button(m + (bw + 6), btnY, bw, btnH, "UNDO", 0, XSLATE_FONT_TILE);
    xui_draw_button(m + 2 * (bw + 6), btnY, bw, btnH, "HINT", 0, XSLATE_FONT_TILE);
    xui_draw_button(m + 3 * (bw + 6), btnY, bw, btnH, "CHECK", 0, XSLATE_FONT_TILE);
    xui_draw_button(m + 4 * (bw + 6), btnY, bw, btnH, "MENU", 0, XSLATE_FONT_TILE);
  }
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderHowTo() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("HOW TO PLAY");
  static const char* kRules =
      "BUILD ONE CONTINUOUS RAILWAY FROM GATE A TO GATE B WITHOUT BRANCHES OR LOOPS.\n\n"
      "THE NUMBERS ALONG THE RIGHT AND BOTTOM SHOW EXACTLY HOW MANY TRACK SQUARES BELONG IN EACH ROW AND COLUMN.\n\n"
      "SHADED SQUARES ARE FIXED CLUES. USE MARK X FOR EMPTY SQUARES, CHECK TO SPOT MISTAKES, AND HINT FOR THE NEXT LOGICAL TRACK.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x54524149u;
  if (gRng == 0) gRng = 0x9E3779B9u;
  loadAll();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) { sys_leave(); return; }
    if (gScreen == Screen::Play) saveAll();
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;
  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;

    if (gScreen == Screen::Menu) {
      if (ty >= sh - m - 52) { sys_leave(); return; }
      bool canResume = (gSave.hasGame != 0 && !gGame.solved);
      int32_t rowH = canResume ? 60 : 68, gap = 12, y = top + 52;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        int base = canResume ? 1 : 0;
        if (canResume && idx == 0) gScreen = Screen::Play;
        else if (idx == base) startNewPuzzle((tt::Level)gSave.level);
        else if (idx == base + 1) { gSave.level = (uint8_t)((gSave.level + 1) % 3); saveAll(); }
        else if (idx == base + 2) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t btnH = 50, btnY = sh - m - btnH;
      if (ty >= btnY) {
        if (gGame.solved) {
          int32_t half = (full - 10) / 2;
          if (tx < m + half) startNewPuzzle((tt::Level)gSave.level);
          else gScreen = Screen::Menu;
        } else {
          int32_t bw = (full - 24) / 5;
          int idx = (tx - m) / (bw + 6);
          if (idx == 0) {
            gCrossMode = !gCrossMode;
          } else if (idx == 1) {
            tt::undo(gGame.board);
            std::memset(gGame.marked, 0, sizeof(gGame.marked));
            gNotice[0] = '\0';
            saveAll();
          } else if (idx == 2) {
            tt::Hint h = tt::findHint(gGame.puzzle, gGame.board, gSolver);
            if (h.kind != tt::HintKind::None && tt::applyHint(gGame, h)) {
              gGame.hints++;
              std::snprintf(gNotice, sizeof(gNotice), "HINT APPLIED");
              if (tt::isSolved(gGame.puzzle, gGame.board, gSolver)) {
                tt::tidySolved(gGame.board, gGame.puzzle);
                gGame.solved = true;
                gSave.solvedTotal++;
              }
              saveAll();
            }
          } else if (idx == 3) {
            int bad = tt::checkBoard(gGame.puzzle, gGame.board, gGame.marked);
            gGame.checks++;
            std::snprintf(gNotice, sizeof(gNotice), bad == 0 ? "LOOKS GOOD SO FAR!" : "%d MISTAKE(S) FRAMED", bad);
            saveAll();
          } else {
            saveAll();
            gScreen = Screen::Menu;
          }
        }
        dirty = true;
      } else if (!gGame.solved) {
        int n = gGame.puzzle.size;
        GridGeom gg = computeGridGeom(n);
        if (tx >= gg.gx && tx < gg.gx + gg.sizePx && ty >= gg.gy && ty < gg.gy + gg.sizePx) {
          int c = (tx - gg.gx) / gg.cell;
          int r = (ty - gg.gy) / gg.cell;
          bool changed = gCrossMode ? tt::holdCell(gGame.board, gGame.puzzle, r, c)
                                    : tt::tapCell(gGame.board, gGame.puzzle, r, c);
          if (changed) {
            gGame.marked[tt::cellIndex(r, c)] = 0;
            gNotice[0] = '\0';
            if (tt::isSolved(gGame.puzzle, gGame.board, gSolver)) {
              tt::tidySolved(gGame.board, gGame.puzzle);
              gGame.solved = true;
              gSave.solvedTotal++;
            }
            saveAll();
            dirty = true;
          }
        }
      }
    } else if (gScreen == Screen::HowTo) {
      if (ty >= sh - m - 52) { gScreen = Screen::Menu; dirty = true; }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Menu: renderMenu(); break;
    case Screen::Play: renderPlay(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveAll(); }

}  // extern "C"
