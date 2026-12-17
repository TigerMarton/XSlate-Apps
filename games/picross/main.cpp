#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "PicrossCore.h"

namespace {

enum class Screen : uint8_t { Menu, Picker, Play, Win, HowTo };

struct SizeGroup {
  int size;
  int firstIdx;
  int count;
};

struct SaveData {
  uint32_t magic;
  picross::Progress progress;
  int32_t activeIndex;
  int32_t activeMistakes;
  uint8_t activeCells[picross::kMaxSize * picross::kMaxSize];
  uint8_t rules;  // 0=Punish, 1=FreeErase
  uint8_t hasActive;
  uint8_t pad[2];
};

static constexpr uint32_t kSaveMagic = 0x50494332u;  // "PIC2"

static Screen gScreen = Screen::Menu;
static picross::Board gBoard;
static SaveData gSave{};
static bool gMarkMode = false;

static SizeGroup gGroups[picross::kSizeGroupCount];
static int gGroupCount = 0;
static int gPickGroup = 0;
static int gPickPage = 0;

static void buildSizeGroups() {
  gGroupCount = 0;
  int i = 0;
  while (i < picross::kPuzzleCount && gGroupCount < picross::kSizeGroupCount) {
    int sz = picross::kPuzzles[i].size;
    int start = i;
    while (i < picross::kPuzzleCount && picross::kPuzzles[i].size == sz) ++i;
    gGroups[gGroupCount++] = {sz, start, i - start};
  }
}

static void saveAll() {
  gSave.magic = kSaveMagic;
  gSave.rules = (uint8_t)gBoard.rules();
  if (gBoard.touched() && !gBoard.solved()) {
    gSave.hasActive = 1;
    gSave.activeIndex = gBoard.index();
    gSave.activeMistakes = gBoard.mistakes();
    std::memcpy(gSave.activeCells, gBoard.cells(), sizeof(gSave.activeCells));
  } else if (gBoard.solved()) {
    gSave.hasActive = 0;
  }
  fs_write("picross_v2.sav", &gSave, (int32_t)sizeof(gSave));
}

static void loadAll() {
  SaveData tmp{};
  if (fs_read("picross_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
    gBoard.setRules(gSave.rules == 1 ? picross::Rules::FreeErase : picross::Rules::Punish);
    if (gSave.hasActive && picross::isPlayable(gSave.activeIndex)) {
      gBoard.restore(gSave.activeIndex, gSave.activeCells, gSave.activeMistakes);
    } else {
      gBoard.load(gSave.progress.nextUnsolved());
    }
  } else {
    std::memset(&gSave, 0, sizeof(gSave));
    gSave.magic = kSaveMagic;
    gBoard.load(0);
  }
}

static void openPuzzle(int idx) {
  if (!picross::isPlayable(idx)) idx = 0;
  gBoard.load(idx);
  gMarkMode = false;
  gScreen = Screen::Play;
}

// ---- Board geometry ----
struct GridGeom {
  int32_t clueLeftW;
  int32_t clueTopH;
  int32_t cell;
  int32_t gx;
  int32_t gy;
  int32_t gSize;
};

static GridGeom computeGridGeom(int n) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  GridGeom g{};
  g.clueLeftW = (n <= 5) ? 88 : 112;
  g.clueTopH = (n <= 5) ? 76 : 116;
  int32_t bottomH = 68;
  int32_t availW = full - g.clueLeftW;
  int32_t availH = sh - m - bottomH - (top + 32) - g.clueTopH;
  g.cell = std::min(availW / n, availH / n);
  if (g.cell > 56) g.cell = 56;
  if (g.cell < 24) g.cell = 24;
  g.gSize = g.cell * n;
  int32_t totalW = g.clueLeftW + g.gSize;
  int32_t totalH = g.clueTopH + g.gSize;
  int32_t left0 = (sw - totalW) / 2;
  int32_t top0 = top + 30 + std::max<int32_t>(0, (sh - m - bottomH - (top + 30) - totalH) / 2);
  g.gx = left0 + g.clueLeftW;
  g.gy = top0 + g.clueTopH;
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
  gfx_header_band("PICROSS");

  char prog[64];
  std::snprintf(prog, sizeof(prog), "SOLVED: %d / %d PUZZLES", gSave.progress.solvedCount(), picross::kPuzzleCount);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, prog, 1);

  // Progress bar
  int32_t barY = top + 36;
  gfx_rect(m, barY, full, 16, 2, 1);
  int32_t fillW = ((full - 6) * gSave.progress.solvedCount()) / std::max(1, picross::kPuzzleCount);
  if (fillW > 0) gfx_fill_rect(m + 3, barY + 3, fillW, 10, 1);

  bool canResume = gBoard.touched() && !gBoard.solved();
  int32_t rowH = canResume ? 58 : 66;
  int32_t gap = 12;
  int32_t y = barY + 34;

  if (canResume) {
    char resLbl[40];
    std::snprintf(resLbl, sizeof(resLbl), "RESUME #%d (%dX%d)", gBoard.index() + 1, gBoard.size(), gBoard.size());
    xui_draw_button(m, y, full, rowH, resLbl, 1, XSLATE_FONT_UI);
    y += rowH + gap;
  }
  xui_draw_button(m, y, full, rowH, "PLAY NEXT UNSOLVED", canResume ? 0 : 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "CHOOSE PUZZLE", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH,
                  gBoard.rules() == picross::Rules::Punish ? "RULES: CLASSIC (MISTAKES)" : "RULES: FREE ERASE", 0,
                  XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_button(m, sh - m - 52, full, 52, "EXIT", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPicker() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("CHOOSE PUZZLE");

  // Size group tabs
  int32_t tabH = 44;
  int32_t tabGap = 8;
  int32_t tabW = (full - (gGroupCount - 1) * tabGap) / std::max(1, gGroupCount);
  for (int i = 0; i < gGroupCount; ++i) {
    char tLbl[16];
    std::snprintf(tLbl, sizeof(tLbl), "%dX%d", gGroups[i].size, gGroups[i].size);
    xui_draw_button(m + i * (tabW + tabGap), top + 4, tabW, tabH, tLbl, i == gPickGroup ? 1 : 0, XSLATE_FONT_TILE);
  }

  const SizeGroup& grp = gGroups[gPickGroup];
  const int cols = 4;
  const int rows = 5;
  const int perPage = cols * rows;
  int pages = (grp.count + perPage - 1) / perPage;
  if (pages < 1) pages = 1;
  if (gPickPage >= pages) gPickPage = pages - 1;

  int32_t gridTop = top + tabH + 16;
  int32_t btnY = sh - m - 52;
  int32_t gridH = btnY - gridTop - 16;
  int32_t cw = (full - (cols - 1) * 8) / cols;
  int32_t ch = (gridH - (rows - 1) * 8) / rows;

  int startOff = gPickPage * perPage;
  for (int i = 0; i < perPage; ++i) {
    int off = startOff + i;
    if (off >= grp.count) break;
    int pIdx = grp.firstIdx + off;
    int r = i / cols;
    int c = i % cols;
    int32_t x = m + c * (cw + 8);
    int32_t y = gridTop + r * (ch + 8);
    bool solved = gSave.progress.isSolved(pIdx);
    char lbl[16];
    std::snprintf(lbl, sizeof(lbl), solved ? "#%d OK" : "#%d", off + 1);
    xui_draw_button(x, y, cw, ch, lbl, solved ? 1 : 0, XSLATE_FONT_TILE);
  }

  int32_t bw = (full - 16) / 3;
  xui_draw_button(m, btnY, bw, 52, "PREV", 0, XSLATE_FONT_TILE);
  char pgLbl[20];
  std::snprintf(pgLbl, sizeof(pgLbl), "%d / %d", gPickPage + 1, pages);
  xui_draw_button(m + bw + 8, btnY, bw, 52, gPickPage + 1 < pages ? "NEXT" : pgLbl, 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 2 * (bw + 8), btnY, bw, 52, "BACK", 1, XSLATE_FONT_TILE);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  int n = gBoard.size();
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "PICROSS #%d (%dX%d)", gBoard.index() + 1, n, n);
  gfx_header_band(hdr);

  char st[64];
  std::snprintf(st, sizeof(st), "MODE: %s   |   MISTAKES: %d", gMarkMode ? "MARK X" : "FILL", gBoard.mistakes());
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, st, 1);

  GridGeom gg = computeGridGeom(n);

  // Row clues (left of grid)
  uint8_t runs[picross::kMaxSize];
  for (int r = 0; r < n; ++r) {
    int cnt = gBoard.rowClues(r, runs);
    bool sat = gBoard.rowSatisfied(r);
    int32_t ry = gg.gy + r * gg.cell;
    if (sat) {
      xui_fill_dither(gg.gx - gg.clueLeftW, ry + 2, gg.clueLeftW - 4, gg.cell - 4, 0);
    }
    char buf[40];
    int pos = 0;
    if (cnt == 0) {
      buf[pos++] = '0';
    } else {
      for (int k = 0; k < cnt; ++k) {
        if (k > 0 && pos < 36) buf[pos++] = ' ';
        pos += std::snprintf(buf + pos, sizeof(buf) - (size_t)pos, "%u", runs[k]);
      }
    }
    buf[pos] = '\0';
    int32_t tw = gfx_text_w(XSLATE_FONT_TILE, buf);
    int32_t drawX = std::max(gg.gx - gg.clueLeftW + 2, gg.gx - 8 - tw);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, drawX, ry, gg.cell, buf, 1);
  }

  // Column clues (above grid, stacked bottom-up)
  for (int c = 0; c < n; ++c) {
    int cnt = gBoard.colClues(c, runs);
    bool sat = gBoard.colSatisfied(c);
    int32_t cx = gg.gx + c * gg.cell;
    if (sat) {
      xui_fill_dither(cx + 2, gg.gy - gg.clueTopH, gg.cell - 4, gg.clueTopH - 4, 0);
    }
    int displayCnt = (cnt == 0) ? 1 : cnt;
    int32_t stepY = std::min<int32_t>(20, (gg.clueTopH - 6) / displayCnt);
    for (int k = 0; k < displayCnt; ++k) {
      char num[4];
      std::snprintf(num, sizeof(num), "%u", cnt == 0 ? 0u : runs[k]);
      int32_t ny = gg.gy - 4 - (displayCnt - k) * stepY;
      xui_draw_fitted_centered(XSLATE_FONT_TILE, cx, ny, gg.cell, stepY, num, 1);
    }
  }

  // Grid cells
  gfx_rect(gg.gx, gg.gy, gg.gSize, gg.gSize, 3, 1);
  for (int i = 1; i < n; ++i) {
    int thick = (i % 5 == 0) ? 3 : 1;
    for (int t = 0; t < thick; ++t) {
      gfx_line(gg.gx + i * gg.cell + t, gg.gy, gg.gx + i * gg.cell + t, gg.gy + gg.gSize, 1);
      gfx_line(gg.gx, gg.gy + i * gg.cell + t, gg.gx + gg.gSize, gg.gy + i * gg.cell + t, 1);
    }
  }

  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      int32_t x = gg.gx + c * gg.cell;
      int32_t y = gg.gy + r * gg.cell;
      auto cell = gBoard.cell(r, c);
      if (cell == picross::Cell::Filled) {
        gfx_fill_rect(x + 3, y + 3, gg.cell - 6, gg.cell - 6, 1);
      } else if (cell == picross::Cell::Crossed) {
        int32_t pad = std::max<int32_t>(5, gg.cell / 4);
        gfx_line(x + pad, y + pad, x + gg.cell - pad, y + gg.cell - pad, 1);
        gfx_line(x + gg.cell - pad, y + pad, x + pad, y + gg.cell - pad, 1);
      } else if (cell == picross::Cell::Mistake) {
        xui_fill_dither(x + 2, y + 2, gg.cell - 4, gg.cell - 4, 0);
        gfx_line(x + 4, y + 4, x + gg.cell - 4, y + gg.cell - 4, 1);
        gfx_line(x + gg.cell - 4, y + 4, x + 4, y + gg.cell - 4, 1);
      }
    }
  }

  // Bottom bar: [FILL / MARK X] [RESET] [MENU]
  int32_t btnY = sh - m - 52;
  int32_t bw = (full - 16) / 3;
  xui_draw_button(m, btnY, bw, 52, gMarkMode ? "MARK X" : "FILL", gMarkMode ? 0 : 1, XSLATE_FONT_TILE);
  xui_draw_button(m + bw + 8, btnY, bw, 52, "RESET", 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 2 * (bw + 8), btnY, bw, 52, "MENU", 0, XSLATE_FONT_TILE);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderWin() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("PUZZLE SOLVED!");

  const auto& pz = gBoard.puzzle();
  int n = pz.size;
  int32_t btnH = 52;
  int32_t menuY = sh - m - btnH;
  int32_t nextY = menuY - btnH - 10;

  // Reveal clean finished pixel art
  int32_t availH = nextY - (top + 80) - 24;
  int32_t px = std::min((full - 40) / n, availH / n);
  if (px > 38) px = 38;
  int32_t artSz = px * n;
  int32_t ax = (sw - artSz) / 2;
  int32_t ay = top + 20;

  gfx_rect(ax - 8, ay - 8, artSz + 16, artSz + 16, 3, 1);
  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      if (gBoard.solid(r, c)) {
        gfx_fill_rect(ax + c * px, ay + r * px, px, px, 1);
      }
    }
  }

  int32_t titleY = ay + artSz + 22;
  if (pz.name && pz.name[0]) {
    char up[32];
    size_t i = 0;
    for (; pz.name[i] && i + 1 < sizeof(up); ++i) {
      char c = pz.name[i];
      up[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    }
    up[i] = '\0';
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, m, titleY, full, 44, up, 1);
  }
  char stat[48];
  std::snprintf(stat, sizeof(stat), "MISTAKES: %d   |   SOLVED: %d / %d", gBoard.mistakes(),
                gSave.progress.solvedCount(), picross::kPuzzleCount);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, titleY + 50, full, 24, stat, 1);

  xui_draw_button(m, nextY, full, btnH, "NEXT PUZZLE", 1, XSLATE_FONT_UI);
  xui_draw_button(m, menuY, full, btnH, "MENU", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderHowTo() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("HOW TO PLAY PICROSS");
  static const char* kRules =
      "THE NUMBERS BESIDE EACH ROW AND ABOVE EACH COLUMN TELL YOU THE LENGTHS OF CONSECUTIVE FILLED SQUARES IN ORDER.\n\n"
      "USE FILL MODE TO SHADE SOLID SQUARES AND MARK X MODE TO NOTE SQUARES THAT MUST BE EMPTY.\n\n"
      "COMPLETED LINES DIM AUTOMATICALLY AND AUTO-CROSS THEIR REMAINING EMPTY SQUARES. SOLVE THE GRID TO REVEAL THE HIDDEN PICTURE!";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  buildSizeGroups();
  loadAll();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) {
      sys_leave();
      return;
    }
    if (gScreen == Screen::Play) saveAll();
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;
  if (gScreen == Screen::Picker) {
    int32_t swipe = input_was_swipe();
    const SizeGroup& grp = gGroups[gPickGroup];
    int pages = std::max(1, (grp.count + 19) / 20);
    if ((swipe == 1 || input_was_pressed(XSLATE_BTN_DOWN)) && gPickPage + 1 < pages) { gPickPage++; dirty = true; }
    if ((swipe == 2 || input_was_pressed(XSLATE_BTN_UP)) && gPickPage > 0) { gPickPage--; dirty = true; }
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;

    if (gScreen == Screen::Menu) {
      if (ty >= sh - m - 52) {
        sys_leave();
        return;
      }
      bool canResume = gBoard.touched() && !gBoard.solved();
      int32_t rowH = canResume ? 58 : 66;
      int32_t gap = 12;
      int32_t y = top + 36 + 34;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        int base = canResume ? 1 : 0;
        if (canResume && idx == 0) {
          gScreen = Screen::Play;
        } else if (idx == base) {
          openPuzzle(gSave.progress.nextUnsolved());
        } else if (idx == base + 1) {
          gScreen = Screen::Picker;
        } else if (idx == base + 2) {
          gBoard.setRules(gBoard.rules() == picross::Rules::Punish ? picross::Rules::FreeErase : picross::Rules::Punish);
          saveAll();
        } else if (idx == base + 3) {
          gScreen = Screen::HowTo;
        }
        dirty = true;
      }
    } else if (gScreen == Screen::Picker) {
      int32_t tabH = 44, tabGap = 8;
      int32_t btnY = sh - m - 52;
      if (ty >= top + 4 && ty < top + 4 + tabH) {
        int32_t tabW = (full - (gGroupCount - 1) * tabGap) / std::max(1, gGroupCount);
        int gIdx = (tx - m) / (tabW + tabGap);
        if (gIdx >= 0 && gIdx < gGroupCount) {
          gPickGroup = gIdx;
          gPickPage = 0;
          dirty = true;
        }
      } else if (ty >= btnY) {
        int32_t bw = (full - 16) / 3;
        const SizeGroup& grp = gGroups[gPickGroup];
        int pages = std::max(1, (grp.count + 19) / 20);
        if (tx < m + bw) {
          if (gPickPage > 0) gPickPage--;
        } else if (tx < m + 2 * bw + 8) {
          if (gPickPage + 1 < pages) gPickPage++;
        } else {
          gScreen = Screen::Menu;
        }
        dirty = true;
      } else {
        int32_t gridTop = top + tabH + 16;
        int32_t gridH = btnY - gridTop - 16;
        int32_t cw = (full - 3 * 8) / 4;
        int32_t ch = (gridH - 4 * 8) / 5;
        if (ty >= gridTop && tx >= m && tx < m + full) {
          int c = (tx - m) / (cw + 8);
          int r = (ty - gridTop) / (ch + 8);
          if (c >= 0 && c < 4 && r >= 0 && r < 5) {
            const SizeGroup& grp = gGroups[gPickGroup];
            int off = gPickPage * 20 + r * 4 + c;
            if (off < grp.count) {
              openPuzzle(grp.firstIdx + off);
              dirty = true;
            }
          }
        }
      }
    } else if (gScreen == Screen::Play) {
      int32_t btnY = sh - m - 52;
      if (ty >= btnY) {
        int32_t bw = (full - 16) / 3;
        if (tx < m + bw) gMarkMode = !gMarkMode;
        else if (tx < m + 2 * bw + 8) { gBoard.reset(); saveAll(); }
        else { saveAll(); gScreen = Screen::Menu; }
        dirty = true;
      } else {
        int n = gBoard.size();
        GridGeom gg = computeGridGeom(n);
        if (tx >= gg.gx && tx < gg.gx + gg.gSize && ty >= gg.gy && ty < gg.gy + gg.gSize) {
          int c = (tx - gg.gx) / gg.cell;
          int r = (ty - gg.gy) / gg.cell;
          bool changed = gMarkMode ? gBoard.mark(r, c) : gBoard.fill(r, c);
          if (changed) {
            if (gBoard.solved()) {
              gSave.progress.markSolved(gBoard.index());
              saveAll();
              gScreen = Screen::Win;
            } else {
              saveAll();
            }
            dirty = true;
          }
        }
      }
    } else if (gScreen == Screen::Win) {
      int32_t btnH = 52;
      int32_t menuY = sh - m - btnH;
      int32_t nextY = menuY - btnH - 10;
      if (ty >= menuY) {
        gScreen = Screen::Menu;
        dirty = true;
      } else if (ty >= nextY && ty < menuY) {
        int nxt = gSave.progress.nextUnsolvedAtSize(gBoard.size());
        if (nxt < 0) nxt = gSave.progress.nextUnsolved();
        openPuzzle(nxt);
        dirty = true;
      }
    } else if (gScreen == Screen::HowTo) {
      if (ty >= sh - m - 52) {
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
    case Screen::Picker: renderPicker(); break;
    case Screen::Play: renderPlay(); break;
    case Screen::Win: renderWin(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveAll(); }

}  // extern "C"
