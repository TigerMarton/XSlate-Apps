#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "DungeonCore.h"

namespace dg = dungeon;

namespace {

enum class Screen : uint8_t {
  Title = 0,
  Picker,
  Playing,
  Rules,
};

struct SaveBlob {
  uint32_t magic;
  int32_t currentIndex;
  uint64_t walls;
  uint64_t floors;
  dg::Progress progress;
};
constexpr uint32_t kSaveMagic = 0x444E4732u;  // "DNG2"

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
Screen gRulesBack = Screen::Title;

dg::Board gBoard;
dg::Progress gProg{};
int gPickerTier = 1;  // 1..8
char gToast[64] = "";
int32_t gToastUntil = 0;
int gRefreshMode = XSLATE_REFRESH_FULL;

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void setToast(const char* msg, int32_t dur = 2400) {
  std::snprintf(gToast, sizeof(gToast), "%s", msg);
  gToastUntil = sys_millis() + dur;
}

void saveState() {
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.currentIndex = gBoard.index();
  b.walls = gBoard.wallMask();
  b.floors = gBoard.floorMask();
  b.progress = gProg;
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic) {
    gProg = b.progress;
    gBoard.restore(b.currentIndex, b.walls, b.floors);
  } else {
    gBoard.load(gProg.nextUnsolved());
  }
}

void openPuzzle(int idx) {
  gBoard.load(idx);
  gToast[0] = '\0';
  gScreen = Screen::Playing;
  saveState();
}

void drawMonsterIcon(int x, int y, int s) {
  const int cx = x + s / 2;
  const int cy = y + s / 2;
  const int r = s / 4;
  // Horns
  gfx_line(cx - r, cy - r + 2, cx - r - 4, cy - r - 5, 1);
  gfx_line(cx + r, cy - r + 2, cx + r + 4, cy - r - 5, 1);
  // Head
  gfx_fill_circle(cx, cy, r, 1);
  // Eyes (white)
  int er = r / 4;
  if (er < 2) er = 2;
  gfx_fill_circle(cx - r / 2 + 1, cy - 1, er, 0);
  gfx_fill_circle(cx + r / 2 - 1, cy - 1, er, 0);
  // Jaw teeth
  gfx_fill_rect(cx - r / 2, cy + r / 2, r, 2, 0);
}

void drawChestIcon(int x, int y, int s) {
  const int pad = s / 5;
  const int cw = s - pad * 2;
  const int ch = (cw * 3) / 4;
  const int cx = x + pad;
  const int cy = y + (s - ch) / 2;
  gfx_fill_rect(cx, cy, cw, ch, 0);
  gfx_rect(cx, cy, cw, ch, 2, 1);
  // Lid line
  const int lidY = cy + ch / 3;
  gfx_fill_rect(cx, lidY, cw, 2, 1);
  // Lock clasp
  gfx_fill_rect(cx + cw / 2 - 3, lidY - 2, 6, 7, 1);
}

void drawWallTile(int x, int y, int s) {
  gfx_fill_rect(x + 2, y + 2, s - 4, s - 4, 1);
  // Subtle brick mortar lines in white
  const int midY = y + s / 2;
  gfx_line(x + 4, midY, x + s - 5, midY, 0);
  gfx_line(x + s / 2, y + 4, x + s / 2, midY, 0);
  gfx_line(x + s / 4, midY, x + s / 4, y + s - 5, 0);
  gfx_line(x + (s * 3) / 4, midY, x + (s * 3) / 4, y + s - 5, 0);
}

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 48, gW - 40, 88, "DUNGEON", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 144, gW - 48, 30, "D&DIAGRAMS LOGIC PUZZLE", 1);
  gfx_fill_rect(60, 182, gW - 120, 2, 1);

  char stat[40];
  std::snprintf(stat, sizeof(stat), "%d / %d DUNGEONS SOLVED", gProg.solvedCount(), dg::kCampaignCount);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 24, 194, gW - 48, 24, stat, 1);

  const int bx = 52, bw = gW - 104, bh = 54, gap = 14;
  int y = 232;
  if (gBoard.touched() && !gBoard.solved()) {
    xui_draw_button(bx, y, bw, bh, "RESUME DUNGEON", 1, XSLATE_FONT_UI);
    y += bh + gap;
  }
  xui_draw_button(bx, y, bw, bh, "PLAY NEXT UNSOLVED", !(gBoard.touched() && !gBoard.solved()) ? 1 : 0, XSLATE_FONT_UI);
  y += bh + gap;
  xui_draw_button(bx, y, bw, bh, "SELECT DUNGEON (64)", 0, XSLATE_FONT_UI);
  y += bh + gap;
  xui_draw_button(bx, y, bw, bh, "ADVENTURER'S GUIDE (6x6)", 0, XSLATE_FONT_UI);
  y += bh + gap;
  xui_draw_button(bx, y, bw, bh, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, gH - 36, gW - 40, 24, "BACK TO EXIT", 1);
}

void drawPicker() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< BACK", 0, XSLATE_FONT_TILE);
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "TIER %d OF 8", gPickerTier);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 118, 14, gW - 132, 40, hdr, 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  const int firstIdx = 1 + (gPickerTier - 1) * 8;
  const int rowH = (gH - 160) / 8;
  for (int i = 0; i < 8; ++i) {
    const int idx = firstIdx + i;
    if (idx >= dg::kPuzzleCount) break;
    const int ry = 72 + i * rowH;
    const bool done = gProg.isSolved(idx);
    char label[64];
    std::snprintf(label, sizeof(label), "%s#%d %s", done ? "[X] " : "[ ] ", idx, dg::kPuzzles[idx].name);
    xui_draw_button(16, ry, gW - 32, rowH - 8, label, done ? 1 : 0, XSLATE_FONT_TILE);
  }

  const int navY = gH - 68;
  xui_draw_button(16, navY, (gW - 44) / 2, 50, "< PREV TIER", gPickerTier > 1 ? 0 : 0, XSLATE_FONT_UI);
  xui_draw_button(28 + (gW - 44) / 2, navY, (gW - 44) / 2, 50, "NEXT TIER >", gPickerTier < 8 ? 0 : 0, XSLATE_FONT_UI);
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, "HOW TO PLAY", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 76, gW - 36, 76,
      "TAP ANY EMPTY CELL TO CYCLE: UNKNOWN -> WALL -> FLOOR DOT -> UNKNOWN. EVERY PUZZLE HAS ONE UNIQUE SOLUTION.",
      1, 0);
  xui_draw_wrapped(XSLATE_FONT_TILE, 18, 162, gW - 36, 68,
                   "1. CLUE NUMBERS SHOW HOW MANY WALLS BELONG IN THAT ROW OR COLUMN.", 1, 0);
  xui_draw_wrapped(XSLATE_FONT_TILE, 18, 236, gW - 36, 80,
                   "2. EVERY DEAD END (3 SURROUNDING WALLS) HOLDS A MONSTER, AND EVERY MONSTER SITS IN A DEAD END.", 1, 0);
  xui_draw_wrapped(XSLATE_FONT_TILE, 18, 326, gW - 36, 80,
                   "3. EVERY TREASURE CHEST SITS INSIDE A 3x3 ROOM OF FLOOR WITH EXACTLY ONE DOORWAY IN.", 1, 0);
  xui_draw_wrapped(XSLATE_FONT_TILE, 18, 416, gW - 36, 80,
                   "4. CORRIDORS ARE 1 CELL WIDE: NO 2x2 BLOCK OF FLOOR OUTSIDE A TREASURE ROOM.", 1, 0);
  xui_draw_wrapped(XSLATE_FONT_TILE, 18, 506, gW - 36, 64,
                   "5. ALL FLOOR CELLS MUST FORM ONE SINGLE CONNECTED DUNGEON.", 1, 0);
}

struct GridGeom {
  int ox, oy, cell, clueSz, n;
};

GridGeom gridGeom() {
  GridGeom gg{};
  gg.n = gBoard.size();
  gg.clueSz = 36;
  const int maxW = gW - 28 - gg.clueSz;
  const int maxH = (gH - 220) - gg.clueSz;
  const int span = maxW < maxH ? maxW : maxH;
  gg.cell = span / gg.n;
  const int totalW = gg.clueSz + gg.cell * gg.n;
  gg.ox = (gW - totalW) / 2 + gg.clueSz;
  gg.oy = 112 + gg.clueSz;
  return gg;
}

void drawPlaying() {
  gfx_clear(0);
  const dg::Puzzle& p = gBoard.puzzle();

  // Header
  xui_draw_button(12, 10, 88, 38, "< MENU", 0, XSLATE_FONT_TILE);
  xui_draw_button(gW - 90, 10, 78, 38, "RULES", 0, XSLATE_FONT_TILE);
  char hdr[64];
  if (gBoard.index() == 0) {
    std::snprintf(hdr, sizeof(hdr), "TUTORIAL");
  } else {
    std::snprintf(hdr, sizeof(hdr), "#%d · TIER %d", gBoard.index(), p.tier);
  }
  xui_draw_fitted_centered(XSLATE_FONT_UI, 104, 10, gW - 200, 38, hdr, 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, 54, gW - 28, 24, p.name, 1);

  const GridGeom gg = gridGeom();

  // Column clues
  for (int c = 0; c < gg.n; ++c) {
    const int cx = gg.ox + c * gg.cell;
    const int cy = gg.oy - gg.clueSz;
    const int cur = gBoard.colWalls(c);
    const int target = p.colClues[c];
    const bool over = cur > target;
    const bool ok = cur == target;
    if (over) {
      gfx_fill_rect(cx + 2, cy + 2, gg.cell - 4, gg.clueSz - 4, 1);
    } else if (ok) {
      xui_fill_dither(cx + 2, cy + 2, gg.cell - 4, gg.clueSz - 4, 0);
    }
    char num[8];
    std::snprintf(num, sizeof(num), "%d", target);
    xui_draw_fitted_centered(XSLATE_FONT_UI, cx, cy, gg.cell, gg.clueSz, num, over ? 0 : 1);
  }

  // Row clues
  for (int r = 0; r < gg.n; ++r) {
    const int rx = gg.ox - gg.clueSz;
    const int ry = gg.oy + r * gg.cell;
    const int cur = gBoard.rowWalls(r);
    const int target = p.rowClues[r];
    const bool over = cur > target;
    const bool ok = cur == target;
    if (over) {
      gfx_fill_rect(rx + 2, ry + 2, gg.clueSz - 4, gg.cell - 4, 1);
    } else if (ok) {
      xui_fill_dither(rx + 2, ry + 2, gg.clueSz - 4, gg.cell - 4, 0);
    }
    char num[8];
    std::snprintf(num, sizeof(num), "%d", target);
    xui_draw_fitted_centered(XSLATE_FONT_UI, rx, ry, gg.clueSz, gg.cell, num, over ? 0 : 1);
  }

  // Grid cells
  for (int r = 0; r < gg.n; ++r) {
    for (int c = 0; c < gg.n; ++c) {
      const int x = gg.ox + c * gg.cell;
      const int y = gg.oy + r * gg.cell;
      gfx_rect(x, y, gg.cell, gg.cell, 1, 1);
      if (gBoard.isMonster(r, c)) {
        drawMonsterIcon(x, y, gg.cell);
      } else if (gBoard.isChest(r, c)) {
        drawChestIcon(x, y, gg.cell);
      } else {
        const dg::Mark m = gBoard.mark(r, c);
        if (m == dg::Mark::Wall) {
          drawWallTile(x, y, gg.cell);
        } else if (m == dg::Mark::Floor) {
          gfx_fill_circle(x + gg.cell / 2, y + gg.cell / 2, 4, 1);
        }
      }
    }
  }
  gfx_rect(gg.ox, gg.oy, gg.cell * gg.n, gg.cell * gg.n, 3, 1);

  // Toast / status
  const int toastY = gH - 114;
  if (gBoard.solved()) {
    gfx_fill_rect(16, toastY - 4, gW - 32, 34, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, 20, toastY - 4, gW - 40, 34, "DUNGEON SOLVED!", 0);
  } else if (gToast[0] && sys_millis() < gToastUntil) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 16, toastY, gW - 32, 26, gToast, 1);
  } else {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 16, toastY, gW - 32, 26, "TAP CELL: WALL -> FLOOR -> CLEAR", 1);
  }

  // Bottom action buttons
  const int by = gH - 68;
  const int bh = 52;
  if (gBoard.solved()) {
    const int bw = (gW - 38) / 2;
    xui_draw_button(14, by, bw, bh, "NEXT DUNGEON", 1, XSLATE_FONT_UI);
    xui_draw_button(24 + bw, by, bw, bh, "PICKER", 0, XSLATE_FONT_UI);
  } else {
    const int bw = (gW - 44) / 3;
    xui_draw_button(14, by, bw, bh, "HINT", 0, XSLATE_FONT_UI);
    xui_draw_button(22 + bw, by, bw, bh, "CHECK", 0, XSLATE_FONT_UI);
    xui_draw_button(30 + bw * 2, by, bw, bh, "RESET", 0, XSLATE_FONT_UI);
  }
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void doHint() {
  const int n = gBoard.size();
  const uint64_t sol = gBoard.puzzle().walls;
  // First fix any wrongly placed wall
  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      const uint64_t bit = uint64_t{1} << (r * 8 + c);
      if (gBoard.mark(r, c) == dg::Mark::Wall && !(sol & bit)) {
        gBoard.tap(r, c);  // Wall -> Floor
        char msg[48];
        std::snprintf(msg, sizeof(msg), "HINT: R%d C%d IS FLOOR", r + 1, c + 1);
        setToast(msg);
        saveState();
        return;
      }
    }
  }
  // Otherwise place one missing wall
  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      const uint64_t bit = uint64_t{1} << (r * 8 + c);
      if ((sol & bit) && gBoard.mark(r, c) != dg::Mark::Wall) {
        while (gBoard.mark(r, c) != dg::Mark::Wall) gBoard.tap(r, c);
        if (gBoard.solved()) gProg.markSolved(gBoard.index());
        char msg[48];
        std::snprintf(msg, sizeof(msg), "HINT: WALL AT R%d C%d", r + 1, c + 1);
        setToast(msg);
        saveState();
        return;
      }
    }
  }
}

void doCheck() {
  const int n = gBoard.size();
  const uint64_t sol = gBoard.puzzle().walls;
  int wrong = 0, missing = 0;
  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      const uint64_t bit = uint64_t{1} << (r * 8 + c);
      const bool shouldWall = (sol & bit) != 0;
      const dg::Mark m = gBoard.mark(r, c);
      if (m == dg::Mark::Wall && !shouldWall) ++wrong;
      else if (m == dg::Mark::Floor && shouldWall) ++wrong;
      else if (shouldWall && m != dg::Mark::Wall) ++missing;
    }
  }
  char msg[64];
  if (wrong == 0) {
    std::snprintf(msg, sizeof(msg), "NO MISTAKES! %d WALLS LEFT.", missing);
  } else {
    std::snprintf(msg, sizeof(msg), "%d MISTAKE%s FOUND.", wrong, wrong == 1 ? "" : "S");
  }
  setToast(msg);
}

void handleTitleTap(int x, int y) {
  const int bx = 52, bw = gW - 104, bh = 54, gap = 14;
  int cy = 232;
  if (gBoard.touched() && !gBoard.solved()) {
    if (hit(x, y, bx, cy, bw, bh)) {
      gScreen = Screen::Playing;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    cy += bh + gap;
  }
  if (hit(x, y, bx, cy, bw, bh)) {
    openPuzzle(gProg.nextUnsolved());
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    gScreen = Screen::Picker;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    openPuzzle(0);
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    gRulesBack = Screen::Title;
    gScreen = Screen::Rules;
    requestDraw(XSLATE_REFRESH_FULL);
  }
}

void handlePickerTap(int x, int y) {
  if (hit(x, y, 14, 14, 96, 40)) {
    gScreen = Screen::Title;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  const int firstIdx = 1 + (gPickerTier - 1) * 8;
  const int rowH = (gH - 160) / 8;
  for (int i = 0; i < 8; ++i) {
    const int idx = firstIdx + i;
    if (idx >= dg::kPuzzleCount) break;
    const int ry = 72 + i * rowH;
    if (hit(x, y, 16, ry, gW - 32, rowH - 8)) {
      openPuzzle(idx);
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
  }
  const int navY = gH - 68;
  if (hit(x, y, 16, navY, (gW - 44) / 2, 50) && gPickerTier > 1) {
    --gPickerTier;
    requestDraw();
  } else if (hit(x, y, 28 + (gW - 44) / 2, navY, (gW - 44) / 2, 50) && gPickerTier < 8) {
    ++gPickerTier;
    requestDraw();
  }
}

void handlePlayingTap(int x, int y) {
  if (hit(x, y, 12, 10, 88, 38)) {
    saveState();
    gScreen = Screen::Title;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  if (hit(x, y, gW - 90, 10, 78, 38)) {
    gRulesBack = Screen::Playing;
    gScreen = Screen::Rules;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }

  const int by = gH - 68, bh = 52;
  if (gBoard.solved()) {
    const int bw = (gW - 38) / 2;
    if (hit(x, y, 14, by, bw, bh)) {
      int next = gBoard.index() + 1;
      if (next >= dg::kPuzzleCount) next = gProg.nextUnsolved();
      openPuzzle(next);
      requestDraw(XSLATE_REFRESH_FULL);
    } else if (hit(x, y, 24 + bw, by, bw, bh)) {
      gScreen = Screen::Picker;
      requestDraw(XSLATE_REFRESH_FULL);
    }
    return;
  }

  const int bw = (gW - 44) / 3;
  if (hit(x, y, 14, by, bw, bh)) {
    doHint();
    requestDraw();
    return;
  }
  if (hit(x, y, 22 + bw, by, bw, bh)) {
    doCheck();
    requestDraw();
    return;
  }
  if (hit(x, y, 30 + bw * 2, by, bw, bh)) {
    gBoard.reset();
    setToast("BOARD CLEARED");
    saveState();
    requestDraw();
    return;
  }

  const GridGeom gg = gridGeom();
  if (x >= gg.ox && x < gg.ox + gg.cell * gg.n && y >= gg.oy && y < gg.oy + gg.cell * gg.n) {
    const int c = (x - gg.ox) / gg.cell;
    const int r = (y - gg.oy) / gg.cell;
    gBoard.tap(r, c);
    if (gBoard.solved()) {
      gProg.markSolved(gBoard.index());
    }
    saveState();
    requestDraw();
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gW = gfx_screen_w();
  gH = gfx_screen_h();
  loadState();
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Title) {
      sys_leave();
      return;
    } else if (gScreen == Screen::Rules) {
      gScreen = gRulesBack;
      requestDraw(XSLATE_REFRESH_FULL);
    } else {
      saveState();
      gScreen = Screen::Title;
      requestDraw(XSLATE_REFRESH_FULL);
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_tapped(&tx, &ty)) {
    switch (gScreen) {
      case Screen::Title: handleTitleTap(tx, ty); break;
      case Screen::Picker: handlePickerTap(tx, ty); break;
      case Screen::Playing: handlePlayingTap(tx, ty); break;
      case Screen::Rules:
        if (hit(tx, ty, 14, 14, 100, 40)) {
          gScreen = gRulesBack;
          requestDraw(XSLATE_REFRESH_FULL);
        }
        break;
    }
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Title: drawTitle(); break;
    case Screen::Picker: drawPicker(); break;
    case Screen::Playing: drawPlaying(); break;
    case Screen::Rules: drawRules(); break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  saveState();
}

}  // extern "C"
