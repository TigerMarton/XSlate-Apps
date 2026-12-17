#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "SudokuCore.h"
#include "SudokuGame.h"

namespace {

enum class Screen : uint8_t { Menu, Play, Records, Rules };

static Screen gScreen = Screen::Menu;
static sudoku::Game gGame;
static sudoku::Record gRecord;
static sudoku::Workspace gWork;
static bool gHasSavedGame = false;
static sudoku::Level gMenuLevel = sudoku::Level::Easy;
static bool gPencilMode = false;
static uint32_t gRng = 0x5355444Fu;
static int32_t gSessionStartMs = 0;
static char gNotice[48] = "";

static void saveGame() {
  if (!gHasSavedGame) return;
  fs_write("sudoku.sav", &gGame, (int32_t)sizeof(gGame));
}

static void saveRecord() {
  fs_write("sudoku.rec", &gRecord, (int32_t)sizeof(gRecord));
}

static void loadAll() {
  sudoku::Game tmpG;
  if (fs_read("sudoku.sav", &tmpG, (int32_t)sizeof(tmpG)) == (int32_t)sizeof(tmpG)) {
    gGame = tmpG;
    gHasSavedGame = true;
    gMenuLevel = gGame.puzzle.level;
  }
  sudoku::Record tmpR;
  if (fs_read("sudoku.rec", &tmpR, (int32_t)sizeof(tmpR)) == (int32_t)sizeof(tmpR)) {
    gRecord = tmpR;
  }
}

static void startNewPuzzle(sudoku::Level lvl) {
  sudoku::Puzzle pz;
  bool ok = false;
  for (int batch = 0; batch < 10 && !ok; ++batch) {
    ok = sudoku::generate(pz, lvl, gWork, gRng, 24);
  }
  if (!ok) {
    // Fallback to Easy if Expert took >240 attempts
    sudoku::generate(pz, sudoku::Level::Easy, gWork, gRng, 48);
  }
  sudoku::startGame(gGame, pz);
  gHasSavedGame = true;
  gPencilMode = false;
  gNotice[0] = '\0';
  gSessionStartMs = sys_millis();
  saveGame();
  gScreen = Screen::Play;
}

static void askHint() {
  if (gGame.solvedFlag) return;
  uint8_t cur[sudoku::kCells];
  for (int i = 0; i < sudoku::kCells; ++i) {
    uint8_t v = sudoku::valueAt(gGame, i);
    cur[i] = (v == gGame.puzzle.solution[i]) ? v : 0;
  }
  sudoku::Hint h = sudoku::nextHint(cur, sudoku::Technique::Swordfish);
  if (h.found && h.cell >= 0 && h.cell < sudoku::kCells) {
    gGame.hintCell = (uint8_t)h.cell;
    gGame.hintDigit = (uint8_t)h.digit;
    gGame.hintTechnique = (uint8_t)h.technique;
    gGame.hintsUsed++;
    gGame.armed = (uint8_t)h.digit;
    std::snprintf(gNotice, sizeof(gNotice), "HINT: %s (PUT %d)", sudoku::techniqueName(h.technique), h.digit);
  } else {
    std::snprintf(gNotice, sizeof(gNotice), "NO HINT AVAILABLE");
  }
  saveGame();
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
  gfx_header_band("SUDOKU");

  bool resume = sudoku::canResume(gGame, gHasSavedGame, gMenuLevel);
  char lvlLbl[32];
  std::snprintf(lvlLbl, sizeof(lvlLbl), "DIFFICULTY: %s", sudoku::levelName(gMenuLevel));

  char sub[64];
  std::snprintf(sub, sizeof(sub), "TOTAL SOLVED: %d  |  HUMAN-GRADED", sudoku::totalSolved(gRecord));
  int32_t stw = gfx_text_w(XSLATE_FONT_TILE, sub);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - stw) / 2, top + 8, 24, sub, 1);

  int32_t rowH = 72;
  int32_t gap = 14;
  int32_t y = top + 50;
  drawButton(m, y, full, rowH, resume ? "RESUME GAME" : "NEW GAME", true);
  y += rowH + gap;
  drawButton(m, y, full, rowH, lvlLbl, false);
  y += rowH + gap;
  if (resume) {
    drawButton(m, y, full, rowH, "NEW PUZZLE (REPLACE)", false);
    y += rowH + gap;
  }
  drawButton(m, y, full, rowH, "RECORDS & BEST TIMES", false);
  y += rowH + gap;
  drawButton(m, y, full, rowH, "RULES", false);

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
  char hdr[32];
  std::snprintf(hdr, sizeof(hdr), "SUDOKU - %s", sudoku::levelName(gGame.puzzle.level));
  gfx_header_band(hdr);

  // Status line
  char st[64];
  if (gGame.solvedFlag) {
    std::snprintf(st, sizeof(st), "SOLVED! TAP MENU FOR NEXT");
  } else if (gNotice[0]) {
    std::snprintf(st, sizeof(st), "%s", gNotice);
  } else {
    std::snprintf(st, sizeof(st), "MODE: %s   DIGIT: %d", gPencilMode ? "PENCIL NOTES" : "PEN", gGame.armed);
  }
  int32_t stw = gfx_text_w(XSLATE_FONT_TILE, st);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - stw) / 2, top + 4, 24, st, 1);

  // 9x9 Grid
  int32_t padH = 54;
  int32_t btnH = 50;
  int32_t btnY = sh - m - btnH;
  int32_t padY = btnY - padH - 10;
  int32_t availH = padY - (top + 32) - 10;
  int32_t cell = std::min(full / 9, availH / 9);
  if (cell < 36) cell = 36;
  int32_t bSize = cell * 9;
  int32_t bx = (sw - bSize) / 2;
  int32_t by = top + 32 + (availH - bSize) / 2;

  gfx_rect(bx, by, bSize, bSize, 3, 1);
  for (int i = 1; i < 9; ++i) {
    int thick = (i % 3 == 0) ? 3 : 1;
    for (int t = 0; t < thick; ++t) {
      gfx_line(bx + i * cell + t, by, bx + i * cell + t, by + bSize, 1);
      gfx_line(bx, by + i * cell + t, bx + bSize, by + i * cell + t, 1);
    }
  }

  for (int c = 0; c < sudoku::kCells; ++c) {
    int r = sudoku::rowOf(c);
    int col = sudoku::columnOf(c);
    int32_t cx = bx + col * cell;
    int32_t cy = by + r * cell;
    uint8_t val = sudoku::valueAt(gGame, c);
    bool given = sudoku::isGiven(gGame, c);
    bool clash = sudoku::isClashing(gGame, c);
    bool isHint = (c == gGame.hintCell);

    if (isHint) {
      gfx_rect(cx + 2, cy + 2, cell - 4, cell - 4, 3, 1);
    }
    if (val != 0) {
      bool matchArmed = (val == gGame.armed);
      if (matchArmed) {
        gfx_fill_rect(cx + 3, cy + 3, cell - 6, cell - 6, 1);
      }
      char num[4];
      std::snprintf(num, sizeof(num), "%d", val);
      int32_t font = given ? XSLATE_FONT_LARGE : XSLATE_FONT_UI;
      int32_t nw = gfx_text_w(font, num);
      gfx_draw_caps_centered(font, cx + (cell - nw) / 2, cy, cell, num, !matchArmed);
      if (clash) {
        gfx_line(cx + 4, cy + 4, cx + cell - 4, cy + cell - 4, !matchArmed);
      }
    } else {
      sudoku::Mask notes = sudoku::visibleNotes(gGame, c);
      if (notes != 0) {
        int32_t sub = cell / 3;
        for (int d = 1; d <= 9; ++d) {
          if (notes & sudoku::bitFor(d)) {
            int nr = (d - 1) / 3;
            int nc = (d - 1) % 3;
            int32_t nx = cx + nc * sub + sub / 2;
            int32_t ny = cy + nr * sub + sub / 2;
            gfx_fill_rect(nx - 2, ny - 2, 4, 4, 1);
          }
        }
      }
    }
  }

  // Digit pad 1..9
  int32_t dw = (full - 8 * 4) / 9;
  for (int d = 1; d <= 9; ++d) {
    int32_t dx = m + (d - 1) * (dw + 4);
    char lbl[4];
    std::snprintf(lbl, sizeof(lbl), "%d", d);
    bool done = sudoku::placedCount(gGame, d) >= 9;
    drawButton(dx, padY, dw, padH, done ? "-" : lbl, d == gGame.armed, XSLATE_FONT_UI);
  }

  // Bottom bar: [PEN/NOTES] [UNDO] [HINT] [MENU]
  int32_t bw = (full - 24) / 4;
  drawButton(m, btnY, bw, btnH, gPencilMode ? "NOTES" : "PEN", gPencilMode, XSLATE_FONT_TILE);
  drawButton(m + bw + 8, btnY, bw, btnH, "UNDO", false, XSLATE_FONT_TILE);
  drawButton(m + 2 * (bw + 8), btnY, bw, btnH, "HINT", false, XSLATE_FONT_TILE);
  drawButton(m + 3 * (bw + 8), btnY, bw, btnH, "MENU", false, XSLATE_FONT_TILE);

  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderRecords() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("SUDOKU RECORDS");

  int32_t y = top + 30;
  for (int i = 0; i < sudoku::kLevelCount; ++i) {
    gfx_rect(m, y, full, 74, 2, 1);
    const char* name = sudoku::levelName((sudoku::Level)i);
    gfx_draw_caps_centered(XSLATE_FONT_UI, m + 16, y, 74, name, 1);

    char stat[48];
    if (gRecord.bestMs[i] > 0) {
      uint32_t sec = gRecord.bestMs[i] / 1000u;
      std::snprintf(stat, sizeof(stat), "SOLVED: %u   BEST: %u:%02u", gRecord.solved[i], sec / 60u, sec % 60u);
    } else {
      std::snprintf(stat, sizeof(stat), "SOLVED: %u", gRecord.solved[i]);
    }
    int32_t sw2 = gfx_text_w(XSLATE_FONT_TILE, stat);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, m + full - sw2 - 16, y, 74, stat, 1);
    y += 88;
  }

  drawButton(m, sh - m - 52, full, 52, "BACK", true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderRules() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("SUDOKU RULES");
  static const char* kLines[] = {
      "FILL EVERY ROW, COLUMN, AND 3X3 BOX",
      "WITH THE DIGITS 1 THROUGH 9.",
      "",
      "EVERY PUZZLE IS HUMAN-GRADED BY THE",
      "HARDEST TECHNIQUE IT REQUIRES (SINGLES,",
      "PAIRS, TRIPLES, X-WING, XY-WING, SWORDFISH).",
      "",
      "USE NOTES TO PENCIL CANDIDATE DOTS,",
      "UNDO FOR 24 STEPS, AND HINT TO NAME",
      "THE NEXT LOGICAL DEDUCTION.",
  };
  int32_t y = top + 24;
  for (const char* l : kLines) {
    if (l[0]) gfx_draw_caps_centered(XSLATE_FONT_TILE, m, y, 30, l, 1);
    y += 36;
  }
  drawButton(m, sh - m - 52, full, 52, "BACK", true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x5355444Fu;
  if (gRng == 0) gRng = 0x9E3779B9u;
  loadAll();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) {
      sys_leave();
      return;
    }
    if (gScreen == Screen::Play) saveGame();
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
    int32_t btnY = sh - m - 52;

    if (gScreen == Screen::Menu) {
      if (ty >= btnY) {
        sys_leave();
        return;
      }
      bool resume = sudoku::canResume(gGame, gHasSavedGame, gMenuLevel);
      int32_t rowH = 72, gap = 14, y = top + 50;
      int idx = (ty - y) / (rowH + gap);
      if (ty >= y && idx >= 0) {
        if (idx == 0) {
          if (resume) {
            gSessionStartMs = sys_millis();
            gScreen = Screen::Play;
          } else {
            startNewPuzzle(gMenuLevel);
          }
          dirty = true;
        } else if (idx == 1) {
          gMenuLevel = (sudoku::Level)(((int)gMenuLevel + 1) % sudoku::kLevelCount);
          dirty = true;
        } else if (resume && idx == 2) {
          startNewPuzzle(gMenuLevel);
          dirty = true;
        } else if (idx == (resume ? 3 : 2)) {
          gScreen = Screen::Records;
          dirty = true;
        } else if (idx == (resume ? 4 : 3)) {
          gScreen = Screen::Rules;
          dirty = true;
        }
      }
    } else if (gScreen == Screen::Play) {
      int32_t padH = 54, btnH = 50;
      int32_t bY = sh - m - btnH;
      int32_t padY = bY - padH - 10;
      int32_t availH = padY - (top + 32) - 10;
      int32_t cell = std::min(full / 9, availH / 9);
      if (cell < 36) cell = 36;
      int32_t bSize = cell * 9;
      int32_t bx = (sw - bSize) / 2;
      int32_t by = top + 32 + (availH - bSize) / 2;

      if (ty >= bY) {
        int32_t bw = (full - 24) / 4;
        int idx = (tx - m) / (bw + 8);
        if (idx == 0) gPencilMode = !gPencilMode;
        else if (idx == 1) { sudoku::undoOnce(gGame); gNotice[0] = '\0'; saveGame(); }
        else if (idx == 2) askHint();
        else if (idx == 3) { saveGame(); gScreen = Screen::Menu; }
        dirty = true;
      } else if (ty >= padY && ty < padY + padH) {
        int32_t dw = (full - 8 * 4) / 9;
        int d = (tx - m) / (dw + 4) + 1;
        if (d >= 1 && d <= 9) {
          gGame.armed = (uint8_t)d;
          dirty = true;
        }
      } else if (tx >= bx && tx < bx + bSize && ty >= by && ty < by + bSize) {
        int col = (tx - bx) / cell;
        int row = (ty - by) / cell;
        int cellIdx = sudoku::cellAt(row, col);
        bool wasSolved = gGame.solvedFlag != 0;
        if (gPencilMode) sudoku::holdCell(gGame, cellIdx);
        else sudoku::tapCell(gGame, cellIdx);
        gNotice[0] = '\0';
        if (!wasSolved && gGame.solvedFlag) {
          gGame.elapsedMs += (uint32_t)(sys_millis() - gSessionStartMs);
          sudoku::recordSolve(gRecord, gGame.puzzle.level, gGame.elapsedMs, gGame.hintsUsed);
          saveRecord();
        }
        saveGame();
        dirty = true;
      }
    } else {
      if (ty >= btnY) {
        gScreen = Screen::Menu;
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
    case Screen::Records: renderRecords(); break;
    case Screen::Rules: renderRules(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  saveGame();
  saveRecord();
}

}  // extern "C"
