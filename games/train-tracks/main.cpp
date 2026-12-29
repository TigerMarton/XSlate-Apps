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

// ---------------------------------------------------------------------------
// CrossPlay TrainTracksScreens layout constants (480x800 & 552x768 safe)
// ---------------------------------------------------------------------------
constexpr int32_t kSide = 6;       // page margin left/right of board; buttons keep kMargin
constexpr int32_t kClueW = 38;     // row-clue gutter width ("10" fits cleanly in UI cut)
constexpr int32_t kClueH = 34;     // column-clue band height
constexpr int32_t kTab = 10;       // station margin outside the board frame
constexpr int32_t kFrameW = 4;     // solid board frame weight
constexpr int32_t kRule = 3;       // rail, tie, bracket, and mark weight
constexpr int32_t kMaxCell = 64;   // cap so 6x6 stays a board, not giant tiles
constexpr int32_t kStatusH = 34;   // status line band height
constexpr int32_t kStatusGap = 10; // gap below bottom station band
constexpr int32_t kPillH = 48;     // standard button row height
constexpr int32_t kThumbRow = 72;  // tall thumb buttons (CONTINUE / PLAY / UNDO / REDO)

constexpr uint32_t kSaveMagic = 0x54545632u;  // "TTV2" (compatible with v2.0.0)
constexpr int32_t kMaxAttempts = 400;
constexpr int32_t kGenBudgetMs = 10000;
constexpr int32_t kHoldMs = 400;      // hold-to-cross threshold (matches CrossPlay)
constexpr int32_t kHoldShowMs = 250;  // when to show hold frame feedback
constexpr int32_t kSaveQuietMs = 1500;
constexpr int32_t kSaveMaxMs = 10000;

struct SaveRecord {
  uint32_t magic;
  int32_t solvedTotal;
  uint8_t level;
  uint8_t hasGame;
  uint8_t pad[2];
  tt::Game game;
};

struct Pt {
  int32_t x;
  int32_t y;
};

struct Rect {
  int32_t x;
  int32_t y;
  int32_t w;
  int32_t h;
  bool contains(int32_t px, int32_t py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

struct Geometry {
  int n;
  int32_t cell;
  int32_t gridX;
  int32_t gridY;
  int32_t rowClueX;
  int32_t colClueY;
  int32_t statusY;
  int32_t controlsY;
};

struct Marks {
  const uint8_t* wrong = nullptr;
  int hintCell = -1;
  int holdCell = -1;
  bool clues = true;
  bool solved = false;
};

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
static tt::Screen gScreen = tt::Screen::Menu;
static tt::Game gGame{};
static tt::Game gPreview{};
static tt::Board gHintProbe{};
static tt::GenWork gWork{};
static SaveRecord gSave{};

static tt::Level gMenuLevel = tt::Level::Easy;
static bool gPreviewReady = false;
static bool gGenerating = false;
static bool gGenDeferred = false;
static uint16_t gNextAttempt = 0;
static uint32_t gSeed = 0x54524149u;
static int32_t gGenStartMs = 0;

static int gHowToPage = 0;
static int gHintCell = -1;
static int gHeldCell = -1;
static int32_t gHoldSinceMs = 0;
static bool gHoldFired = false;
static bool gHoldShown = false;

static char gNotice[64] = "";
static int32_t gLastTickMs = 0;
static bool gUnsaved = false;
static int32_t gLastChangeMs = 0;
static int32_t gUnsavedSinceMs = 0;
static int32_t gRefreshMode = XSLATE_REFRESH_FULL;

static void requestDraw(int32_t mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

static bool unfinished() { return gSave.hasGame != 0 && !gGame.solved && tt::validPuzzle(gGame.puzzle); }

static const char* levelName(tt::Level level) {
  switch (level) {
    case tt::Level::Easy:
      return "EASY";
    case tt::Level::Medium:
      return "MEDIUM";
    case tt::Level::Hard:
      return "HARD";
  }
  return "";
}

static void formatClock(uint32_t ms, char* out, size_t size) {
  uint32_t seconds = ms / 1000u;
  uint32_t hours = seconds / 3600u;
  if (hours > 0) {
    std::snprintf(out, size, "%u:%02u:%02u", (unsigned)hours, (unsigned)((seconds / 60u) % 60u),
                  (unsigned)(seconds % 60u));
  } else {
    std::snprintf(out, size, "%u:%02u", (unsigned)(seconds / 60u), (unsigned)(seconds % 60u));
  }
}

static void saveAll() {
  gUnsaved = false;
  gSave.magic = kSaveMagic;
  gSave.level = static_cast<uint8_t>(gMenuLevel);
  if (gSave.hasGame) gSave.game = gGame;
  fs_write("traintracks_v2.sav", &gSave, static_cast<int32_t>(sizeof(gSave)));
}

static void loadAll() {
  SaveRecord tmp{};
  if (fs_read("traintracks_v2.sav", &tmp, static_cast<int32_t>(sizeof(tmp))) == static_cast<int32_t>(sizeof(tmp)) &&
      tmp.magic == kSaveMagic) {
    gSave = tmp;
    gMenuLevel = static_cast<tt::Level>(gSave.level <= 2 ? gSave.level : 0);
    if (gSave.hasGame && tt::validPuzzle(gSave.game.puzzle)) {
      gGame = gSave.game;
    } else {
      gSave.hasGame = 0;
    }
  } else {
    std::memset(&gSave, 0, sizeof(gSave));
    gSave.magic = kSaveMagic;
    gSave.level = static_cast<uint8_t>(tt::Level::Easy);
    gMenuLevel = tt::Level::Easy;
  }
}

static void touchSave() {
  int32_t now = sys_millis();
  if (!gUnsaved) gUnsavedSinceMs = now;
  gUnsaved = true;
  gLastChangeMs = now;
}

static void maybeSave() {
  if (!gUnsaved || gHeldCell >= 0) return;
  int32_t now = sys_millis();
  if (now - gLastChangeMs < kSaveQuietMs && now - gUnsavedSinceMs < kSaveMaxMs) return;
  saveAll();
}

static void tickClock() {
  int32_t now = sys_millis();
  int32_t delta = now - gLastTickMs;
  gLastTickMs = now;
  if (delta < 0 || delta > 60000) return;
  if (gScreen == tt::Screen::Board && unfinished()) {
    gGame.elapsedMs += static_cast<uint32_t>(delta);
  }
}

// ---------------------------------------------------------------------------
// Navigation & puzzle generation (1 attempt per loop pass, non-blocking)
// ---------------------------------------------------------------------------
static void cancelGeneration() {
  gGenerating = false;
  gGenDeferred = false;
}

static void startPreview(tt::Level level) {
  gMenuLevel = level;
  gPreviewReady = false;
  gGenerating = true;
  gGenDeferred = true;
  gNextAttempt = 0;
  gGenStartMs = sys_millis();
  gSeed = (static_cast<uint32_t>(sys_seed()) ^ static_cast<uint32_t>(gGenStartMs) * 2654435761u) + 1u;
  if (gSeed == 0) gSeed = 0x9E3779B9u;
  requestDraw(XSLATE_REFRESH_FULL);
}

static void goTo(tt::Screen next) {
  if (next == tt::Screen::NewGame && gScreen == tt::Screen::HowTo && gGenerating) {
    gGenStartMs = sys_millis();
  } else if (next != tt::Screen::NewGame && next != tt::Screen::HowTo) {
    cancelGeneration();
  }
  gHeldCell = -1;
  gHoldFired = false;
  gHoldShown = false;
  gScreen = next;
  gNotice[0] = '\0';
  requestDraw(XSLATE_REFRESH_FULL);
}

static void enterNewGame(tt::Level level) {
  goTo(tt::Screen::NewGame);
  startPreview(level);
}

static void stepGeneration() {
  if (!gGenerating || gScreen != tt::Screen::NewGame) return;
  if (gGenDeferred) {
    gGenDeferred = false;
    return;
  }

  tt::Generated made{};
  int32_t elapsed = sys_millis() - gGenStartMs;
  bool timedOut = (elapsed > kGenBudgetMs || gNextAttempt >= kMaxAttempts);
  bool ok = false;
  if (timedOut) {
    ok = tt::loadFallback(gMenuLevel, static_cast<int>(gSeed % tt::kFallbackPerLevel), made, gWork);
  } else {
    ok = tt::generateAttempt(gMenuLevel, gSeed, gNextAttempt++, made, gWork);
  }
  if (!ok && !timedOut) return;

  gGenerating = false;
  if (!ok) {
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }

  std::memset(&gPreview, 0, sizeof(gPreview));
  gPreview.level = gMenuLevel;
  gPreview.seed = made.seed;
  gPreview.attempt = made.attempt;
  gPreview.puzzle = made.puzzle;
  tt::resetBoard(gPreview.board, gPreview.puzzle);
  gPreviewReady = true;
  requestDraw(XSLATE_REFRESH_FULL);
}

static void playPreview() {
  if (!gPreviewReady) return;
  gGame = gPreview;
  gSave.hasGame = 1;
  gPreviewReady = false;
  gHintCell = -1;
  gLastTickMs = sys_millis();
  goTo(tt::Screen::Board);
  saveAll();
}

static void afterMove() {
  gHintCell = -1;
  gNotice[0] = '\0';
  touchSave();
  tt::settle(gGame.board, gGame.puzzle);
  if (tt::isSolved(gGame.puzzle, gGame.board, gWork.solver)) {
    tt::tidySolved(gGame.board, gGame.puzzle);
    gGame.solved = true;
    gSave.solvedTotal++;
    std::memset(gGame.marked, 0, sizeof(gGame.marked));
    gHeldCell = -1;
    gHoldShown = false;
    saveAll();
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  requestDraw(XSLATE_REFRESH_FAST);
}

static void doCheck() {
  if (gGame.checks < 0xFFFFu) ++gGame.checks;
  touchSave();
  gHintCell = -1;
  int count = tt::checkBoard(gGame.puzzle, gGame.board, gGame.marked);
  if (count == 0) {
    std::snprintf(gNotice, sizeof(gNotice), "NOTHING WRONG SO FAR");
  } else {
    std::snprintf(gNotice, sizeof(gNotice), "%d WRONG", count);
  }
  requestDraw(XSLATE_REFRESH_FAST);
}

static void doHint() {
  tt::Hint found = tt::findHint(gGame.puzzle, gGame.board, gWork.solver);
  if (found.kind == tt::HintKind::None) return;
  if (tt::hintSolves(gGame, found, gHintProbe, gWork.solver)) {
    gHintCell = -1;
    std::snprintf(gNotice, sizeof(gNotice), "LAST MOVE IS YOURS");
    requestDraw(XSLATE_REFRESH_FAST);
    return;
  }
  if (!tt::applyHint(gGame, found)) return;
  if (gGame.hints < 0xFFFFu) ++gGame.hints;
  gGame.marked[found.cell] = 0;
  afterMove();
  if (gGame.solved) return;
  gHintCell = found.cell;
  std::snprintf(gNotice, sizeof(gNotice), "%u%s HINT", (unsigned)gGame.hints, tt::ordinalSuffix(gGame.hints));
}

// ---------------------------------------------------------------------------
// Geometry (matching CrossPlay TrainTracksScreens.cpp + EEGO A4 height cap)
// ---------------------------------------------------------------------------
static int32_t bodyTop() { return gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP); }
static int32_t pageMargin() { return gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN); }
static int32_t gridSide(const Geometry& g) { return g.n * g.cell; }

static Rect cellRect(const Geometry& g, int row, int col) {
  return Rect{g.gridX + col * g.cell, g.gridY + row * g.cell, g.cell, g.cell};
}

static bool cellAt(const Geometry& g, int32_t x, int32_t y, int& row, int& col) {
  if (x < g.gridX || y < g.gridY) return false;
  int c = (x - g.gridX) / g.cell;
  int r = (y - g.gridY) / g.cell;
  if (c >= g.n || r >= g.n) return false;
  row = r;
  col = c;
  return true;
}

static Geometry boardGeometry(int n) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = pageMargin();
  int32_t gutter = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER);
  if (gutter < 8) gutter = 8;
  int32_t top = bodyTop() + gutter;
  int32_t bottom = sh - m;
  int32_t controlsY = bottom - kThumbRow - 8 - kPillH;

  int32_t availW = sw - 2 * kSide - kClueW - 2 * kTab - 2 * kFrameW;
  int32_t availH = controlsY - top - kClueH - 2 * kTab - 2 * kFrameW - kStatusGap - kStatusH;
  int32_t cell = std::min(availW / n, availH / n);
  if (cell > kMaxCell) cell = kMaxCell;
  if (cell < 28) cell = 28;

  Geometry g{};
  g.n = n;
  g.cell = cell;
  int32_t side = n * cell;
  int32_t blockW = kClueW + 2 * kTab + 2 * kFrameW + side;
  g.rowClueX = kSide + (sw - 2 * kSide - blockW) / 2;
  g.gridX = g.rowClueX + kClueW + kTab + kFrameW;
  g.colClueY = top;
  g.gridY = top + kClueH + kTab + kFrameW;
  g.statusY = g.gridY + side + kFrameW + kTab + kStatusGap;
  g.controlsY = controlsY;
  return g;
}

static Geometry fitGeometry(const Rect& room, int n, bool clues) {
  Geometry g{};
  g.n = n;
  int32_t left = clues ? kClueW : 0;
  int32_t top = clues ? kClueH : 0;
  int32_t pad = kTab + kFrameW;
  int32_t across = room.w - left - 2 * pad;
  int32_t down = room.h - top - 2 * pad;
  int32_t cell = std::min(across, down) / n;
  if (cell > kMaxCell) cell = kMaxCell;
  if (cell < 20) cell = 20;
  g.cell = cell;
  int32_t side = n * cell;
  g.rowClueX = room.x + (room.w - (left + 2 * pad + side)) / 2;
  g.gridX = g.rowClueX + left + pad;
  g.colClueY = room.y + (room.h - (top + 2 * pad + side)) / 2;
  g.gridY = g.colClueY + top + pad;
  return g;
}

// ---------------------------------------------------------------------------
// Drawing primitives (exact port of CrossPlay TrainTracksScreens.cpp)
// ---------------------------------------------------------------------------
static Pt centreOf(const Rect& box) { return Pt{box.x + box.w / 2, box.y + box.h / 2}; }

static Pt toward(Pt p, int dir, int32_t dist) {
  return Pt{p.x + tt::kDCol[dir] * dist, p.y + tt::kDRow[dir] * dist};
}

static void drawTie(Pt at, int dir, int32_t length) {
  bool vertical = (dir == tt::kNorth || dir == tt::kSouth);
  int32_t half = length / 2;
  if (vertical) {
    gfx_fill_rect(at.x - half, at.y - kRule / 2, length, kRule, 1);
  } else {
    gfx_fill_rect(at.x - kRule / 2, at.y - half, kRule, length, 1);
  }
}

static void drawRail(const Rect& box, uint8_t mask) {
  Pt c = centreOf(box);
  int32_t half = box.w / 2;
  int32_t tieLen = (box.w * 45) / 100;
  int count = tt::popcount4(mask);

  if (count >= 3) {
    int32_t inset = box.w / 4;
    gfx_rect(box.x + inset, box.y + inset, box.w - 2 * inset, box.h - 2 * inset, kRule, 1);
    return;
  }
  if (count == 0) {
    int32_t side = box.w / 4;
    gfx_fill_rect(c.x - side / 2, c.y - side / 2, side, side, 1);
    return;
  }

  int dirs[2] = {-1, -1};
  int k = 0;
  for (int d = 0; d < 4; ++d) {
    if (mask & tt::dirBit(d)) dirs[k++] = d;
  }

  if (count == 1) {
    Pt edge = toward(c, dirs[0], half);
    xui_draw_thick_line(c.x, c.y, edge.x, edge.y, kRule, 1);
    drawTie(toward(c, dirs[0], half / 2), dirs[0], tieLen);
    gfx_fill_rect(c.x - 4, c.y - 4, 9, 9, 1);
    return;
  }

  if (dirs[1] == tt::opposite(dirs[0])) {
    Pt a = toward(c, dirs[0], half);
    Pt b = toward(c, dirs[1], half);
    xui_draw_thick_line(a.x, a.y, b.x, b.y, kRule, 1);
    drawTie(toward(c, dirs[0], half / 2), dirs[0], tieLen);
    drawTie(toward(c, dirs[1], half / 2), dirs[1], tieLen);
    return;
  }

  // Smooth quarter-circle curve centered on the shared corner, 6 chords + 2 radial sleepers.
  static const int16_t kCos[7] = {1000, 966, 866, 707, 500, 259, 0};
  Pt corner = toward(toward(c, dirs[0], half), dirs[1], half);
  auto arcPt = [&](int step, int32_t radius) -> Pt {
    int32_t along1 = (radius * kCos[step]) / 1000;
    int32_t along0 = (radius * kCos[6 - step]) / 1000;
    return Pt{corner.x - tt::kDCol[dirs[1]] * along1 - tt::kDCol[dirs[0]] * along0,
              corner.y - tt::kDRow[dirs[1]] * along1 - tt::kDRow[dirs[0]] * along0};
  };
  for (int step = 0; step < 6; ++step) {
    Pt p0 = arcPt(step, half);
    Pt p1 = arcPt(step + 1, half);
    xui_draw_thick_line(p0.x, p0.y, p1.x, p1.y, kRule, 1);
  }
  int32_t inner = half - tieLen / 2;
  int32_t outer = half + tieLen / 2;
  Pt s2a = arcPt(2, inner), s2b = arcPt(2, outer);
  Pt s4a = arcPt(4, inner), s4b = arcPt(4, outer);
  xui_draw_thick_line(s2a.x, s2a.y, s2b.x, s2b.y, kRule, 1);
  xui_draw_thick_line(s4a.x, s4a.y, s4b.x, s4b.y, kRule, 1);
}

static void drawCross(const Rect& box) {
  Pt c = centreOf(box);
  int32_t arm = (box.w * 16) / 100;
  if (arm < 5) arm = 5;
  xui_draw_thick_line(c.x - arm, c.y - arm, c.x + arm, c.y + arm, 5, 1);
  xui_draw_thick_line(c.x - arm, c.y + arm, c.x + arm, c.y - arm, 5, 1);
}

static void drawUnknown(const Rect& box) {
  xui_draw_fitted_centered(XSLATE_FONT_UI, box.x, box.y, box.w, box.h, "?", 1);
}

static void drawWrong(const Rect& box) {
  // Crisp solid right-angle notch in the top-right corner (clear of curve sleepers).
  int32_t k = box.w / 4;
  int32_t right = box.x + box.w - 1;
  for (int32_t dy = 0; dy <= k; ++dy) {
    int32_t len = (k - dy) + 1;
    gfx_fill_rect(right - (k - dy), box.y + 1 + dy, len, 1, 1);
  }
}

static void edgeRun(const Rect& box, int side, int32_t from, int32_t to) {
  int32_t half = kRule / 2;
  int32_t len = to - from;
  if (side == tt::kNorth) {
    gfx_fill_rect(box.x + from, box.y - half, len, kRule, 1);
  } else if (side == tt::kSouth) {
    gfx_fill_rect(box.x + from, box.y + box.h - half, len, kRule, 1);
  } else if (side == tt::kWest) {
    gfx_fill_rect(box.x - half, box.y + from, kRule, len, 1);
  } else {
    gfx_fill_rect(box.x + box.w - half, box.y + from, kRule, len, 1);
  }
}

static void drawHintMark(const Rect& box) {
  int32_t arm = box.w / 5;
  for (int side = 0; side < 4; ++side) {
    edgeRun(box, side, -1, arm);
    edgeRun(box, side, box.w - arm, box.w + 2);
  }
}

static void drawFrame(const Geometry& g) {
  int32_t side = gridSide(g);
  gfx_fill_rect(g.gridX - kFrameW, g.gridY - kFrameW, side + 2 * kFrameW, side + 2 * kFrameW, 1);
  gfx_fill_rect(g.gridX, g.gridY, side, side, 0);
}

static void drawHairlines(const Geometry& g) {
  int32_t side = gridSide(g);
  for (int k = 1; k < g.n; ++k) {
    int32_t off = k * g.cell;
    gfx_fill_rect(g.gridX + off, g.gridY, 1, side, 1);
    gfx_fill_rect(g.gridX, g.gridY + off, side, 1, 1);
  }
}

static void drawHoldFrame(const Geometry& g) {
  int32_t out = kFrameW + 3 + kRule;
  int32_t span = gridSide(g) + 2 * out;
  int32_t left = g.gridX - out;
  int32_t top = g.gridY - out;
  int32_t far = span - kRule;
  gfx_fill_rect(left, top, span, kRule, 1);
  gfx_fill_rect(left, top + far, span, kRule, 1);
  gfx_fill_rect(left, top, kRule, span, 1);
  gfx_fill_rect(left + far, top, kRule, span, 1);
}

static void drawGate(const Geometry& g, const tt::Gate& gate) {
  Rect box = cellRect(g, gate.row, gate.col);
  int s = gate.side;
  Pt mid = toward(centreOf(box), s, g.cell / 2);
  int32_t gap = g.cell / 2;
  bool vertical = (s == tt::kNorth || s == tt::kSouth);
  Pt frameMid = toward(mid, s, kFrameW / 2);
  if (vertical) {
    gfx_fill_rect(frameMid.x - gap / 2, (s == tt::kNorth) ? (mid.y - kFrameW) : mid.y, gap, kFrameW, 0);
  } else {
    gfx_fill_rect((s == tt::kWest) ? (mid.x - kFrameW) : mid.x, frameMid.y - gap / 2, kFrameW, gap, 0);
  }
  // Subway-map ringed station dot centered on the opening.
  int32_t r = kTab + kFrameW / 2 - 1;
  Pt c = toward(mid, s, kFrameW / 2);
  xui_draw_ring_disc(c.x, c.y, r, kRule + 1, 0);
}

static void drawClue(const Rect& box, int clue, tt::ClueState state) {
  char text[12];
  std::snprintf(text, sizeof(text), "%d", clue);
  int32_t inkH = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_INK_HEIGHT);
  if (inkH < 14) inkH = 18;
  constexpr int32_t kInset = 4;
  int32_t chipW = (clue >= 10) ? 42 : 32;
  int32_t chipH = inkH + 2 * kInset;
  if (chipW > box.w) chipW = box.w;
  if (chipH > box.h) chipH = box.h;
  int32_t cx = box.x + (box.w - chipW) / 2;
  int32_t cy = box.y + (box.h - chipH) / 2;

  bool inv = false;
  if (state == tt::ClueState::Over) {
    gfx_fill_rect(cx, cy, chipW, chipH, 1);
    inv = true;
  } else if (state == tt::ClueState::Met) {
    gfx_rect(cx, cy, chipW, chipH, 2, 1);
  }
  xui_draw_fitted_centered(XSLATE_FONT_UI, cx, cy, chipW, chipH, text, inv ? 0 : 1);
}

static void drawSurface(const Geometry& g, const tt::Puzzle& p, const tt::Board& b, const Marks& marks) {
  drawFrame(g);
  if (marks.holdCell >= 0) drawHoldFrame(g);

  uint8_t shapes[tt::kMaxCells];
  if (marks.solved) {
    for (int i = 0; i < tt::kMaxCells; ++i) shapes[i] = p.solution[i];
  } else {
    tt::inferShapes(b, p, shapes);
  }

  for (int r = 0; r < g.n; ++r) {
    for (int c = 0; c < g.n; ++c) {
      int i = tt::cellIndex(r, c);
      Rect box = cellRect(g, r, c);
      if (p.given[i]) {
        xui_fill_dither(box.x, box.y, box.w, box.h, 0);
      }
      if (b.cell[i] == tt::kTrack && b.pin[i] == tt::kPinUnknown && !marks.solved) {
        drawUnknown(box);
      } else if (b.cell[i] == tt::kTrack) {
        drawRail(box, shapes[i]);
      } else if (b.cell[i] == tt::kCross) {
        drawCross(box);
      }
      if (marks.wrong != nullptr && marks.wrong[i]) drawWrong(box);
      if (marks.hintCell == i) drawHintMark(box);
      if (marks.holdCell == i) {
        for (int side = 0; side < 4; ++side) edgeRun(box, side, -1, box.w + 2);
      }
    }
  }

  // Draw hairlines AFTER cells so dithered givens never overwrite grid lines.
  drawHairlines(g);
  drawGate(g, p.start);
  drawGate(g, p.end);

  if (!marks.clues) return;
  for (int k = 0; k < g.n; ++k) {
    Rect rowBox{g.rowClueX, g.gridY + k * g.cell, kClueW, g.cell};
    drawClue(rowBox, p.rowClue[k], tt::clueState(tt::rowCount(b, p, k), p.rowClue[k]));
    Rect colBox{g.gridX + k * g.cell, g.colClueY, g.cell, kClueH};
    drawClue(colBox, p.colClue[k], tt::clueState(tt::colCount(b, p, k), p.colClue[k]));
  }
}

static void drawBracket(const Rect& r, int32_t arm, int32_t w) {
  gfx_fill_rect(r.x, r.y, arm, w, 1);
  gfx_fill_rect(r.x, r.y, w, arm, 1);
  gfx_fill_rect(r.x + r.w - arm, r.y, arm, w, 1);
  gfx_fill_rect(r.x + r.w - w, r.y, w, arm, 1);
  gfx_fill_rect(r.x, r.y + r.h - w, arm, w, 1);
  gfx_fill_rect(r.x, r.y + r.h - arm, w, arm, 1);
  gfx_fill_rect(r.x + r.w - arm, r.y + r.h - w, arm, w, 1);
  gfx_fill_rect(r.x + r.w - w, r.y + r.h - arm, w, arm, 1);
}

static void drawDisabledButton(const Rect& r, const char* label, int32_t font) {
  gfx_fill_rect(r.x, r.y, r.w, r.h, 0);
  gfx_rect(r.x, r.y, r.w, r.h, 2, 1);
  xui_fill_dither(r.x + 2, r.y + 2, r.w - 4, r.h - 4, 0);
  xui_draw_fitted_centered(font, r.x, r.y, r.w, r.h, label, 1);
}

static void drawOrnament(const Rect& room, const tt::Game* game, int emptySize, bool brackets) {
  int n = game != nullptr ? game->puzzle.size : emptySize;
  int32_t reach = brackets ? 14 : 0;
  Rect inner{room.x + reach, room.y + reach, room.w - 2 * reach, room.h - 2 * reach};
  Geometry g = fitGeometry(inner, n, false);
  int32_t side = gridSide(g);
  int32_t pad = kTab + kFrameW;
  if (brackets) {
    drawBracket(Rect{g.gridX - pad - reach, g.gridY - pad - reach, side + 2 * (pad + reach), side + 2 * (pad + reach)},
                20, kRule);
  }
  if (game != nullptr) {
    Marks marks;
    marks.clues = false;
    marks.solved = game->solved;
    drawSurface(g, game->puzzle, game->board, marks);
    return;
  }
  drawFrame(g);
  drawHairlines(g);
}

static void helpText(uint16_t hints, uint16_t checks, char* out, size_t size) {
  unsigned h = hints;
  unsigned c = checks;
  if (h == 0 && c == 0) {
    std::snprintf(out, size, "CLEAN WIN");
  } else if (c == 0) {
    std::snprintf(out, size, "%u HINT%s", h, h == 1 ? "" : "S");
  } else if (h == 0) {
    std::snprintf(out, size, "%u CHECK%s", c, c == 1 ? "" : "S");
  } else {
    std::snprintf(out, size, "%u HINT%s, %u CHECK%s", h, h == 1 ? "" : "S", c, c == 1 ? "" : "S");
  }
}

// ---------------------------------------------------------------------------
// How to Play (exact 4-page visual tutorial from CrossPlay)
// ---------------------------------------------------------------------------
struct Lesson {
  const char* lines[3];
  const char* under[2];
  const char* face;
};

static const Lesson kLessons[] = {
    {{"CONNECT THE STATIONS", "WITH A CONTINUOUS SET", "OF TRAIN TRACKS"},
     {"NUMBERS INDICATE TRACKS", "PER COLUMN OR ROW"},
     ".TT."
     "TGT."
     "..TT"
     "...."},
    {{"TAP TO LAY TRACK,", "AGAIN TO CHANGE IT", nullptr},
     {"HOLD TO CLEAR", nullptr},
     ".TT."
     "TG.."
     "...."
     "...."},
    {{"HOLD EMPTY BOX", "TO CROSS OUT", nullptr},
     {"TAP AGAIN TO MARK ?", "AS POSSIBLE TRACK"},
     "x?T."
     "TG?."
     "x..."
     "xxxx"},
    {{"OUTLINED NUMBER", "MEANS MET", nullptr},
     {"FILLED NUMBER", "MEANS TOO MANY"},
     ".TT."
     "TGT."
     "...."
     ".T.."},
};
constexpr int kLessonCount = static_cast<int>(sizeof(kLessons) / sizeof(kLessons[0]));

static void lessonPuzzle(tt::Puzzle& p, tt::Board& b, const char* face) {
  const uint8_t path[] = {
      static_cast<uint8_t>(tt::cellIndex(1, 0)), static_cast<uint8_t>(tt::cellIndex(1, 1)),
      static_cast<uint8_t>(tt::cellIndex(0, 1)), static_cast<uint8_t>(tt::cellIndex(0, 2)),
      static_cast<uint8_t>(tt::cellIndex(1, 2)), static_cast<uint8_t>(tt::cellIndex(2, 2)),
      static_cast<uint8_t>(tt::cellIndex(2, 3)),
  };
  tt::buildFromPath(p, 4, path, static_cast<int>(sizeof(path)), tt::kWest, tt::kEast);
  b = tt::Board{};
  for (int k = 0; k < 16; ++k) {
    int i = tt::cellIndex(k / 4, k % 4);
    if (face[k] == 'G') {
      p.given[i] = p.solution[i];
      b.cell[i] = tt::kTrack;
    } else if (face[k] == 'T') {
      b.cell[i] = tt::kTrack;
    } else if (face[k] == 'x') {
      b.cell[i] = tt::kCross;
    } else if (face[k] == '?') {
      b.cell[i] = tt::kTrack;
      b.pin[i] = tt::kPinUnknown;
    }
  }
}

// ---------------------------------------------------------------------------
// Screen builders
// ---------------------------------------------------------------------------
static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = pageMargin();
  int32_t top = bodyTop();
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("TRAIN TRACKS");

  char state[48];
  char clock[16];
  formatClock(gGame.elapsedMs, clock, sizeof(clock));
  std::snprintf(state, sizeof(state), "%s IN PROGRESS, %s", levelName(gGame.level), clock);
  xui_draw_fitted_centered(XSLATE_FONT_UI, m, top + 6, full, 32, state, 1);
  gfx_fill_rect(m, top + 44, full, kRule, 1);

  Rect newBtn{m, sh - m - kPillH, full, kPillH};
  Rect contBtn{m, newBtn.y - 8 - kThumbRow, full, kThumbRow};
  Rect room{m, top + 64, full, contBtn.y - 16 - (top + 64)};
  drawOrnament(room, &gGame, tt::spec(tt::Level::Easy).size, true);

  xui_draw_button(contBtn.x, contBtn.y, contBtn.w, contBtn.h, "CONTINUE", 1, XSLATE_FONT_UI);
  xui_draw_button(newBtn.x, newBtn.y, newBtn.w, newBtn.h, "NEW PUZZLE", 0, XSLATE_FONT_UI);
}

static void renderNewGame() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = pageMargin();
  int32_t top = bodyTop();
  int32_t full = sw - 2 * m;
  constexpr int32_t gap = 8;

  gfx_clear(0);
  gfx_header_band("NEW PUZZLE");

  Rect howBtn{m, sh - m - kPillH, full, kPillH};
  Rect playBtn{m, howBtn.y - gap - kThumbRow, full, kThumbRow};
  Rect lvlBand{m, playBtn.y - gap - kPillH, full, kPillH};
  Rect room{m, top + 16, full, lvlBand.y - 16 - (top + 16)};
  drawOrnament(room, gPreviewReady ? &gPreview : nullptr, tt::spec(gMenuLevel).size, false);

  int32_t each = (full - 2 * gap) / 3;
  for (int k = 0; k < tt::kLevelCount; ++k) {
    tt::Level lvl = static_cast<tt::Level>(k);
    xui_draw_button(m + k * (each + gap), lvlBand.y, each, lvlBand.h, levelName(lvl), lvl == gMenuLevel ? 1 : 0,
                    XSLATE_FONT_UI);
  }
  if (gPreviewReady) {
    xui_draw_button(playBtn.x, playBtn.y, playBtn.w, playBtn.h, "PLAY PUZZLE", 1, XSLATE_FONT_UI);
  } else {
    drawDisabledButton(playBtn, "LAYING TRACK", XSLATE_FONT_UI);
  }
  xui_draw_button(howBtn.x, howBtn.y, howBtn.w, howBtn.h, "HOW TO PLAY", 0, XSLATE_FONT_UI);
}

static void renderBoard() {
  int32_t sw = gfx_screen_w();
  int32_t m = pageMargin();
  int32_t full = sw - 2 * m;
  constexpr int32_t gap = 8;

  gfx_clear(0);
  char hdr[40];
  if (gGame.solved) {
    std::snprintf(hdr, sizeof(hdr), "SOLVED - %s", levelName(gGame.level));
  } else {
    std::snprintf(hdr, sizeof(hdr), "TRAIN TRACKS");
  }
  gfx_header_band(hdr);

  Geometry g = boardGeometry(gGame.puzzle.size);
  Marks marks;
  marks.solved = gGame.solved;
  if (!gGame.solved) {
    marks.wrong = gGame.marked;
    marks.hintCell = gHintCell;
    marks.holdCell = gHoldShown ? gHeldCell : -1;
  }
  drawSurface(g, gGame.puzzle, gGame.board, marks);

  int32_t thumbsY = g.controlsY + kPillH + gap;
  if (gGame.solved) {
    char clock[16];
    formatClock(gGame.elapsedMs, clock, sizeof(clock));
    char help[32];
    helpText(gGame.hints, gGame.checks, help, sizeof(help));
    int32_t bandH = thumbsY - g.statusY;
    int32_t bigH = gfx_font_metric(XSLATE_FONT_LARGE, XSLATE_METRIC_INK_HEIGHT);
    int32_t smlH = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_INK_HEIGHT);
    if (bigH < 24) bigH = 30;
    if (smlH < 14) smlH = 18;
    int32_t pairGap = bigH / 3;
    int32_t stackY = g.statusY + std::max<int32_t>(0, (bandH - (bigH + pairGap + smlH)) / 2);
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, kSide, stackY, sw - 2 * kSide, bigH + 6, clock, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, kSide, stackY + bigH + pairGap, sw - 2 * kSide, smlH + 6, help, 1);
    xui_draw_button(m, thumbsY, full, kThumbRow, "NEW PUZZLE", 1, XSLATE_FONT_UI);
    return;
  }

  if (gNotice[0]) {
    xui_draw_fitted_centered(XSLATE_FONT_UI, kSide, g.statusY, sw - 2 * kSide, kStatusH, gNotice, 1);
  }

  int32_t small = (full - 2 * gap) / 3;
  xui_draw_button(m, g.controlsY, small, kPillH, "CHECK", 0, XSLATE_FONT_UI);
  xui_draw_button(m + small + gap, g.controlsY, small, kPillH, "HINT", 0, XSLATE_FONT_UI);
  xui_draw_button(m + 2 * (small + gap), g.controlsY, small, kPillH, "MENU", 0, XSLATE_FONT_UI);

  int32_t big = (full - gap) / 2;
  Rect undoBtn{m, thumbsY, big, kThumbRow};
  Rect redoBtn{m + big + gap, thumbsY, big, kThumbRow};
  if (tt::canUndo(gGame.board)) {
    xui_draw_button(undoBtn.x, undoBtn.y, undoBtn.w, undoBtn.h, "UNDO", 0, XSLATE_FONT_UI);
  } else {
    drawDisabledButton(undoBtn, "UNDO", XSLATE_FONT_UI);
  }
  if (tt::canRedo(gGame.board)) {
    xui_draw_button(redoBtn.x, redoBtn.y, redoBtn.w, redoBtn.h, "REDO", 0, XSLATE_FONT_UI);
  } else {
    drawDisabledButton(redoBtn, "REDO", XSLATE_FONT_UI);
  }
}

static void renderHowTo() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = pageMargin();
  int32_t top = bodyTop();
  int32_t full = sw - 2 * m;

  int page = gHowToPage;
  if (page < 0) page = 0;
  if (page >= kLessonCount) page = kLessonCount - 1;
  const Lesson& lesson = kLessons[page];

  gfx_clear(0);
  char hdr[32];
  std::snprintf(hdr, sizeof(hdr), "HOW TO PLAY (%d/%d)", page + 1, kLessonCount);
  gfx_header_band(hdr);

  Rect nextBtn{m, sh - m - kPillH, full, kPillH};
  int32_t lineH = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_INK_HEIGHT) + 8;
  if (lineH < 24) lineH = 26;
  int32_t aboveH = 3 * lineH;
  int32_t belowH = 2 * lineH;
  int32_t aboveY = top + 12;
  int32_t belowY = nextBtn.y - 12 - belowH;

  for (int i = 0; i < 3; ++i) {
    if (lesson.lines[i] != nullptr) {
      xui_draw_fitted_centered(XSLATE_FONT_UI, m, aboveY + i * lineH, full, lineH, lesson.lines[i], 1);
    }
  }
  for (int i = 0; i < 2; ++i) {
    if (lesson.under[i] != nullptr) {
      xui_draw_fitted_centered(XSLATE_FONT_UI, m, belowY + i * lineH, full, lineH, lesson.under[i], 1);
    }
  }

  tt::Puzzle p{};
  tt::Board b{};
  lessonPuzzle(p, b, lesson.face);
  Rect room{m, aboveY + aboveH + 8, full, belowY - 8 - (aboveY + aboveH + 8)};
  Geometry g = fitGeometry(room, 4, true);
  drawSurface(g, p, b, Marks{});

  xui_draw_button(nextBtn.x, nextBtn.y, nextBtn.w, nextBtn.h, page + 1 < kLessonCount ? "NEXT" : "GOT IT", 1,
                  XSLATE_FONT_UI);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gLastTickMs = sys_millis();
  loadAll();
  gScreen = tt::frontDoor(unfinished());
  if (gScreen == tt::Screen::NewGame) {
    startPreview(gMenuLevel);
  }
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  tickClock();
  maybeSave();

  if (input_was_pressed(XSLATE_BTN_BACK) || input_was_released(XSLATE_BTN_BACK)) {
    bool unf = unfinished();
    if (tt::leavesApp(gScreen, unf)) {
      saveAll();
      sys_leave();
      return;
    }
    tt::Screen from = gScreen;
    tt::Screen to = tt::back(from, unf);
    if (to == tt::Screen::NewGame && from != tt::Screen::HowTo) {
      enterNewGame(from == tt::Screen::Board && gSave.hasGame ? gGame.level : gMenuLevel);
    } else {
      goTo(to);
    }
    saveAll();
    return;
  }

  if (gGenerating && gScreen == tt::Screen::NewGame) {
    stepGeneration();
  }

  bool up = input_was_released(XSLATE_BTN_UP);
  bool down = input_was_released(XSLATE_BTN_DOWN);
  if (up || down) {
    if (gScreen == tt::Screen::Board && unfinished()) {
      int r = up ? tt::undo(gGame.board) : tt::redo(gGame.board);
      if (r >= 0) afterMove();
    } else if (gScreen == tt::Screen::HowTo) {
      int next = gHowToPage + (down ? 1 : -1);
      if (next >= 0 && next < kLessonCount) {
        gHowToPage = next;
        requestDraw(XSLATE_REFRESH_FULL);
      }
    }
    return;
  }

  // Native hold-to-cross on the board (400ms threshold, visual ring at 250ms).
  if (gScreen == tt::Screen::Board && unfinished()) {
    Geometry g = boardGeometry(gGame.puzzle.size);
    int32_t hx = 0, hy = 0;
    int row = 0, col = 0;
    if (input_is_touch_held(&hx, &hy) && cellAt(g, hx, hy, row, col)) {
      int cell = tt::cellIndex(row, col);
      int32_t now = sys_millis();
      if (cell != gHeldCell) {
        if (gHoldShown) requestDraw(XSLATE_REFRESH_FAST);
        gHeldCell = cell;
        gHoldSinceMs = now;
        gHoldFired = false;
        gHoldShown = false;
      } else if (!gHoldFired && now - gHoldSinceMs >= kHoldMs) {
        gHoldFired = true;
        gHoldShown = false;
        if (tt::holdCell(gGame.board, gGame.puzzle, row, col)) {
          gGame.marked[cell] = 0;
          afterMove();
        } else {
          requestDraw(XSLATE_REFRESH_FAST);
        }
        input_swallow_touch();
      } else if (!gHoldFired && !gHoldShown && now - gHoldSinceMs >= kHoldShowMs) {
        gHoldShown = true;
        requestDraw(XSLATE_REFRESH_FAST);
      }
      return;
    }
    if (gHeldCell >= 0) {
      if (gHoldShown) requestDraw(XSLATE_REFRESH_FAST);
      gHeldCell = -1;
      gHoldShown = false;
    }
  }

  int32_t tx = 0, ty = 0;
  if (!input_was_tapped(&tx, &ty)) return;

  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = pageMargin();
  int32_t top = bodyTop();
  int32_t full = sw - 2 * m;
  constexpr int32_t gap = 8;

  if (gScreen == tt::Screen::Menu) {
    Rect newBtn{m, sh - m - kPillH, full, sh - (sh - m - kPillH)};  // extend to bottom edge
    Rect contBtn{m, (sh - m - kPillH) - gap - kThumbRow, full, kThumbRow};
    Rect room{m, top + 64, full, contBtn.y - 16 - (top + 64)};
    if (newBtn.contains(tx, ty)) {
      enterNewGame(gMenuLevel);
    } else if (contBtn.contains(tx, ty) || room.contains(tx, ty)) {
      if (unfinished()) goTo(tt::Screen::Board);
    }
    return;
  }

  if (gScreen == tt::Screen::NewGame) {
    Rect howBtn{m, sh - m - kPillH, full, sh - (sh - m - kPillH)};  // extend to bottom edge
    Rect playBtn{m, (sh - m - kPillH) - gap - kThumbRow, full, kThumbRow};
    Rect lvlBand{m, playBtn.y - gap - kPillH, full, kPillH};
    Rect room{m, top + 16, full, lvlBand.y - 16 - (top + 16)};
    if (howBtn.contains(tx, ty)) {
      gHowToPage = 0;
      goTo(tt::Screen::HowTo);
      return;
    }
    if (lvlBand.contains(tx, ty)) {
      int32_t each = (full - 2 * gap) / 3;
      int idx = (tx - m) / (each + gap);
      if (idx >= 0 && idx < tt::kLevelCount) {
        startPreview(static_cast<tt::Level>(idx));
      }
      return;
    }
    if (gPreviewReady && (playBtn.contains(tx, ty) || room.contains(tx, ty))) {
      playPreview();
    }
    return;
  }

  if (gScreen == tt::Screen::HowTo) {
    Rect nextBtn{m, sh - m - kPillH, full, sh - (sh - m - kPillH)};
    if (nextBtn.contains(tx, ty)) {
      if (gHowToPage + 1 < kLessonCount) {
        ++gHowToPage;
        requestDraw(XSLATE_REFRESH_FULL);
      } else {
        goTo(tt::Screen::NewGame);
      }
    }
    return;
  }

  // Board screen
  Geometry g = boardGeometry(gGame.puzzle.size);
  int row = 0, col = 0;
  if (!gGame.solved && cellAt(g, tx, ty, row, col)) {
    if (tt::tapCell(gGame.board, gGame.puzzle, row, col)) {
      gGame.marked[tt::cellIndex(row, col)] = 0;
      afterMove();
    }
    return;
  }

  int32_t thumbsY = g.controlsY + kPillH + gap;
  if (gGame.solved) {
    Rect newBtn{m, thumbsY, full, sh - thumbsY};
    if (newBtn.contains(tx, ty)) enterNewGame(gGame.level);
    return;
  }

  int32_t small = (full - 2 * gap) / 3;
  Rect checkBtn{m, g.controlsY, small, kPillH};
  Rect hintBtn{m + small + gap, g.controlsY, small, kPillH};
  Rect menuBtn{m + 2 * (small + gap), g.controlsY, small, kPillH};
  int32_t big = (full - gap) / 2;
  Rect undoBtn{m, thumbsY, big, sh - thumbsY};
  Rect redoBtn{m + big + gap, thumbsY, big, sh - thumbsY};

  if (checkBtn.contains(tx, ty)) {
    doCheck();
  } else if (hintBtn.contains(tx, ty)) {
    doHint();
  } else if (menuBtn.contains(tx, ty)) {
    saveAll();
    goTo(tt::Screen::Menu);
  } else if (undoBtn.contains(tx, ty) && tt::canUndo(gGame.board)) {
    if (tt::undo(gGame.board) >= 0) afterMove();
  } else if (redoBtn.contains(tx, ty) && tt::canRedo(gGame.board)) {
    if (tt::redo(gGame.board) >= 0) afterMove();
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case tt::Screen::Menu:
      renderMenu();
      break;
    case tt::Screen::NewGame:
      renderNewGame();
      break;
    case tt::Screen::Board:
      renderBoard();
      break;
    case tt::Screen::HowTo:
      renderHowTo();
      break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveAll(); }

}  // extern "C"
