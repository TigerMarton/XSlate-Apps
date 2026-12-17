#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "MurdleCore.h"
#include "MurdleCast.h"
#include "MurdleText.h"

namespace md = murdle;
namespace mt = murdletext;

namespace {

enum class Screen : uint8_t {
  Title = 0,
  Case,
  Rules,
};

enum class Tab : uint8_t {
  Clues = 0,
  Dossier,
  Grid,
  Accuse,
};

struct SaveBlob {
  uint32_t magic;
  uint32_t seed;
  uint32_t fp;
  uint8_t tier;
  uint8_t active;
  uint8_t solvedFlag;
  uint8_t wrongFlag;
  uint32_t clueTicks;
  uint16_t solvedByTier[md::kTierCount];
  uint8_t entered[md::kMaxBlocks][md::kMaxItems][md::kMaxItems];
};
constexpr uint32_t kSaveMagic = 0x4D524432u;  // "MRD2"

const char* kTierNames[md::kTierCount] = {"ELEMENTARY", "NOSY", "HARD-BOILED", "IMPOSSIBLE"};
const char* kTierSub[md::kTierCount] = {
    "3x3 · DIRECT CLUES",
    "3x4 · ATTRIBUTE CLUES",
    "4x4 · MOTIVES & EITHER/OR",
    "4x4 · THE MURDERER LIES",
};

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
Screen gRulesBack = Screen::Title;
Tab gTab = Tab::Clues;
md::Tier gTier = md::Tier::Elementary;

md::Scratch gScratch{};
md::Puzzle gPuzzle{};
md::Marks gMarks{};
bool gHasActive = false;
bool gCaseSolved = false;
bool gCaseWrong = false;
uint32_t gClueTicks = 0;
uint16_t gSolvedByTier[md::kTierCount] = {};

int gCluePage = 0;
int gDossierCat = 0;
int gGridBlock = 0;  // For 4-cat puzzles, select which pair or show compact L-grid
uint8_t gAccusePicks[md::kMaxCats] = {};
char gToast[64] = "";
int32_t gToastUntil = 0;
int gRefreshMode = XSLATE_REFRESH_FULL;

uint32_t gSeedRng = 0x4D555244u;
uint32_t nextSeed() {
  gSeedRng ^= static_cast<uint32_t>(sys_millis()) ^ static_cast<uint32_t>(sys_seed()) ^ 0x9E3779B9u;
  gSeedRng ^= gSeedRng << 13;
  gSeedRng ^= gSeedRng >> 17;
  gSeedRng ^= gSeedRng << 5;
  return gSeedRng ? gSeedRng : 1u;
}

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void setToast(const char* msg, int32_t dur = 2400) {
  std::snprintf(gToast, sizeof(gToast), "%s", msg);
  gToastUntil = sys_millis() + dur;
}

// Block index pairs for display (ordered cleanly: SxW, SxL, WxL, SxM, WxM, LxM)
struct BlockPair {
  int catA;
  int catB;
};

int listBlockPairs(md::Shape sh, BlockPair* out) {
  int n = 0;
  for (int a = 0; a < sh.cats; ++a) {
    for (int b = a + 1; b < sh.cats; ++b) {
      out[n++] = {a, b};
    }
  }
  return n;
}

void saveState() {
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.seed = gPuzzle.seed;
  b.fp = gHasActive ? md::fingerprint(gPuzzle) : 0;
  b.tier = static_cast<uint8_t>(gTier);
  b.active = gHasActive ? 1 : 0;
  b.solvedFlag = gCaseSolved ? 1 : 0;
  b.wrongFlag = gCaseWrong ? 1 : 0;
  b.clueTicks = gClueTicks;
  for (int i = 0; i < md::kTierCount; ++i) b.solvedByTier[i] = gSolvedByTier[i];
  if (gHasActive) {
    BlockPair pairs[md::kMaxBlocks];
    const int nb = listBlockPairs(gPuzzle.shape, pairs);
    for (int bi = 0; bi < nb; ++bi) {
      for (int r = 0; r < gPuzzle.shape.items; ++r) {
        for (int c = 0; c < gPuzzle.shape.items; ++c) {
          b.entered[bi][r][c] = static_cast<uint8_t>(gMarks.entered(pairs[bi].catA, r, pairs[bi].catB, c));
        }
      }
    }
  }
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
}

bool buildCase(md::Tier tier, uint32_t seed) {
  const md::Shape sh = md::shapeOf(tier);
  uint8_t cast[md::kMaxCats][md::kMaxItems] = {};
  if (!md::drawCast(seed, sh, cast)) return false;
  const md::AttrMasks attrs = md::attrMasksFor(cast, sh);
  if (!md::generate(tier, seed, cast, attrs, gScratch, gPuzzle)) return false;
  gMarks.reset(gPuzzle.shape);
  gClueTicks = 0;
  gCluePage = 0;
  gDossierCat = 0;
  gGridBlock = 0;
  gCaseSolved = false;
  gCaseWrong = false;
  for (int c = 0; c < md::kMaxCats; ++c) gAccusePicks[c] = 0;
  gHasActive = true;
  return true;
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic) {
    if (b.tier < md::kTierCount) gTier = static_cast<md::Tier>(b.tier);
    for (int i = 0; i < md::kTierCount; ++i) gSolvedByTier[i] = b.solvedByTier[i];
    if (b.active && buildCase(gTier, b.seed) && md::fingerprint(gPuzzle) == b.fp) {
      gClueTicks = b.clueTicks;
      gCaseSolved = b.solvedFlag != 0;
      gCaseWrong = b.wrongFlag != 0;
      BlockPair pairs[md::kMaxBlocks];
      const int nb = listBlockPairs(gPuzzle.shape, pairs);
      for (int bi = 0; bi < nb; ++bi) {
        for (int r = 0; r < gPuzzle.shape.items; ++r) {
          for (int c = 0; c < gPuzzle.shape.items; ++c) {
            const md::Mark m = static_cast<md::Mark>(b.entered[bi][r][c]);
            if (m != md::Mark::Unknown) gMarks.enter(pairs[bi].catA, r, pairs[bi].catB, c, m);
          }
        }
      }
    } else {
      gHasActive = false;
    }
  }
}

void startNewCase() {
  for (int attempt = 0; attempt < 8; ++attempt) {
    if (buildCase(gTier, nextSeed())) {
      gTab = Tab::Clues;
      gScreen = Screen::Case;
      saveState();
      return;
    }
  }
  setToast("GENERATOR BUSY - TRY AGAIN");
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 44, gW - 40, 88, "MURDLE", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 140, gW - 48, 30, "DEDUCTION MYSTERY LOGIC GRID", 1);
  gfx_fill_rect(60, 178, gW - 120, 2, 1);

  int totalSolved = 0;
  for (int i = 0; i < md::kTierCount; ++i) totalSolved += gSolvedByTier[i];
  char stat[48];
  std::snprintf(stat, sizeof(stat), "CASES SOLVED: %d", totalSolved);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 24, 190, gW - 48, 24, stat, 1);

  const int bx = 48, bw = gW - 96, bh = 54, gap = 12;
  int y = 228;
  if (gHasActive && !gCaseSolved) {
    xui_draw_button(bx, y, bw, bh, "RESUME CASE", 1, XSLATE_FONT_UI);
    y += bh + gap;
  }
  xui_draw_button(bx, y, bw, bh, "NEW CASE", !(gHasActive && !gCaseSolved) ? 1 : 0, XSLATE_FONT_UI);
  y += bh + gap;

  char tLbl[48];
  std::snprintf(tLbl, sizeof(tLbl), "TIER: %s", kTierNames[static_cast<int>(gTier)]);
  xui_draw_button(bx, y, bw, bh, tLbl, 0, XSLATE_FONT_UI);
  y += bh + 4;
  xui_draw_fitted_centered(XSLATE_FONT_TILE, bx, y, bw, 22, kTierSub[static_cast<int>(gTier)], 1);
  y += 30;

  xui_draw_button(bx, y, bw, bh, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, gH - 36, gW - 40, 24, "BACK TO EXIT", 1);
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, "HOW TO PLAY", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 76, gW - 36, 92,
      "EVERY SUSPECT HAD ONE WEAPON, ONE LOCATION (AND ONE MOTIVE ON HARD/IMPOSSIBLE). EXACTLY ONE SUSPECT IS THE MURDERER.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 176, gW - 36, 92,
      "READ THE CLUES AND CHECK THE DOSSIER FOR SUSPECT ATTRIBUTES AND LOCATION/WEAPON TRAITS. TAP A CLUE TO TICK IT OFF.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 276, gW - 36, 96,
      "USE THE DEDUCTION GRID: TAP ANY CELL TO CYCLE BLANK -> X (NO) -> CHECK (YES) -> BLANK. DERIVED CROSSES APPEAR AUTOMATICALLY.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 382, gW - 36, 100,
      "ON IMPOSSIBLE TIER, SPOKEN STATEMENTS ARE TRUE FOR INNOCENT SUSPECTS AND FALSE FOR THE MURDERER. WHEN READY, OPEN ACCUSE!",
      1, 0);
}

void drawTabs() {
  const char* names[4] = {"CLUES", "DOSSIER", "GRID", "ACCUSE"};
  const int y = 54;
  const int h = 42;
  const int w = (gW - 24 - 12) / 4;
  for (int i = 0; i < 4; ++i) {
    const int x = 12 + i * (w + 4);
    xui_draw_button(x, y, w, h, names[i], static_cast<int>(gTab) == i ? 1 : 0, XSLATE_FONT_TILE);
  }
}

void drawCluesTab() {
  const int topY = 108;
  const int perPage = 4;
  const int totalPages = (gPuzzle.clueCount + perPage - 1) / perPage;
  if (gCluePage >= totalPages) gCluePage = totalPages > 0 ? totalPages - 1 : 0;

  const int cardH = (gH - topY - 82) / perPage;
  const int start = gCluePage * perPage;
  for (int i = 0; i < perPage; ++i) {
    const int ci = start + i;
    if (ci >= gPuzzle.clueCount) break;
    const int cy = topY + i * cardH;
    const bool ticked = (gClueTicks & (1u << ci)) != 0;

    if (ticked) {
      xui_fill_dither(14, cy, gW - 28, cardH - 8, 0);
    } else {
      gfx_fill_rect(14, cy, gW - 28, cardH - 8, 0);
    }
    gfx_rect(14, cy, gW - 28, cardH - 8, 2, 1);

    // Tick box
    gfx_fill_rect(22, cy + 12, 24, 24, ticked ? 1 : 0);
    gfx_rect(22, cy + 12, 24, 24, 2, 1);
    if (ticked) {
      xui_draw_fitted_centered(XSLATE_FONT_TILE, 22, cy + 12, 24, 24, "X", 0);
    }

    char line[mt::kLineMax];
    mt::clueLine(gPuzzle, ci, line, sizeof(line));
    xui_draw_wrapped(XSLATE_FONT_TILE, 54, cy + 8, gW - 76, cardH - 22, line, 1, 0);
  }

  // Page nav
  const int navY = gH - 66;
  char pgLbl[32];
  std::snprintf(pgLbl, sizeof(pgLbl), "PAGE %d / %d", gCluePage + 1, totalPages > 0 ? totalPages : 1);
  xui_draw_button(14, navY, 120, 50, "< PREV", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 138, navY, gW - 276, 50, pgLbl, 1);
  xui_draw_button(gW - 134, navY, 120, 50, "NEXT >", 0, XSLATE_FONT_TILE);
}

void drawDossierTab() {
  const int cats = gPuzzle.shape.cats;
  if (gDossierCat >= cats) gDossierCat = 0;

  // Category sub-tabs
  const int subY = 106;
  const int subW = (gW - 24 - (cats - 1) * 4) / cats;
  for (int c = 0; c < cats; ++c) {
    xui_draw_button(12 + c * (subW + 4), subY, subW, 38, mt::categoryName(c), gDossierCat == c ? 1 : 0,
                    XSLATE_FONT_TILE);
  }

  const int topY = 154;
  const int items = gPuzzle.shape.items;
  const int cardH = (gH - topY - 24) / items;
  char letters[md::kMaxItems + 1] = {};
  mt::axisLetters(gPuzzle, gDossierCat, letters);

  for (int i = 0; i < items; ++i) {
    const int cy = topY + i * cardH;
    gfx_fill_rect(14, cy, gW - 28, cardH - 10, 0);
    gfx_rect(14, cy, gW - 28, cardH - 10, 2, 1);

    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "[%c] %s", letters[i], mt::label(gPuzzle, gDossierCat, i));
    xui_draw_fitted_centered(XSLATE_FONT_UI, 22, cy + 8, gW - 44, 34, hdr, 1);

    char detail[128] = "";
    if (gDossierCat == static_cast<int>(md::Cat::Suspect)) {
      mt::suspectAttributes(gPuzzle, i, detail, sizeof(detail));
    } else {
      const char* tr = mt::trait(gPuzzle, gDossierCat, i);
      if (tr && tr[0]) {
        std::snprintf(detail, sizeof(detail), "TRAIT: %s", tr);
      } else {
        std::snprintf(detail, sizeof(detail), "%s", mt::categoryName(gDossierCat));
      }
    }
    xui_draw_wrapped(XSLATE_FONT_TILE, 24, cy + 46, gW - 48, cardH - 60, detail, 1, 1);
  }
}

struct GridLayout {
  int ox, oy, cell, items;
  int catA, catB;
};

GridLayout gridLayout() {
  BlockPair pairs[md::kMaxBlocks];
  const int nb = listBlockPairs(gPuzzle.shape, pairs);
  if (gGridBlock >= nb) gGridBlock = 0;
  GridLayout gl{};
  gl.catA = pairs[gGridBlock].catA;
  gl.catB = pairs[gGridBlock].catB;
  gl.items = gPuzzle.shape.items;
  const int labelW = 132;
  const int maxGridW = gW - 28 - labelW;
  const int maxGridH = 300;
  const int span = maxGridW < maxGridH ? maxGridW : maxGridH;
  gl.cell = span / gl.items;
  if (gl.cell > 72) gl.cell = 72;
  gl.ox = 14 + labelW;
  gl.oy = 212;
  return gl;
}

void drawGridTab() {
  BlockPair pairs[md::kMaxBlocks];
  const int nb = listBlockPairs(gPuzzle.shape, pairs);
  if (gGridBlock >= nb) gGridBlock = 0;

  // Block selector row (3 or 6 buttons)
  const int cols = (nb <= 3) ? nb : 3;
  const int rows = (nb + cols - 1) / cols;
  const int bw = (gW - 24 - (cols - 1) * 4) / cols;
  for (int i = 0; i < nb; ++i) {
    const int r = i / cols, c = i % cols;
    char lbl[32];
    std::snprintf(lbl, sizeof(lbl), "%c x %c", mt::categoryName(pairs[i].catA)[0], mt::categoryName(pairs[i].catB)[0]);
    xui_draw_button(12 + c * (bw + 4), 104 + r * 40, bw, 36, lbl, gGridBlock == i ? 1 : 0, XSLATE_FONT_TILE);
  }

  const GridLayout gl = gridLayout();
  char colLetters[md::kMaxItems + 1] = {};
  mt::axisLetters(gPuzzle, gl.catB, colLetters);

  // Column headers
  for (int c = 0; c < gl.items; ++c) {
    char s[2] = {colLetters[c], '\0'};
    xui_draw_fitted_centered(XSLATE_FONT_UI, gl.ox + c * gl.cell, gl.oy - 36, gl.cell, 34, s, 1);
  }

  // Row labels & cells
  for (int r = 0; r < gl.items; ++r) {
    const int ry = gl.oy + r * gl.cell;
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, ry, gl.ox - 18, gl.cell, mt::label(gPuzzle, gl.catA, r), 1);
    for (int c = 0; c < gl.items; ++c) {
      const int cx = gl.ox + c * gl.cell;
      const md::Mark m = gMarks.shown(gl.catA, r, gl.catB, c);
      const bool drv = gMarks.derived(gl.catA, r, gl.catB, c);
      gfx_fill_rect(cx, ry, gl.cell, gl.cell, m == md::Mark::Yes ? 1 : 0);
      gfx_rect(cx, ry, gl.cell, gl.cell, 2, 1);
      if (m == md::Mark::Yes) {
        xui_draw_fitted_centered(XSLATE_FONT_UI, cx, ry, gl.cell, gl.cell, "YES", 0);
      } else if (m == md::Mark::No) {
        const int pad = drv ? gl.cell / 3 : gl.cell / 4;
        gfx_line(cx + pad, ry + pad, cx + gl.cell - pad, ry + gl.cell - pad, 1);
        gfx_line(cx + gl.cell - pad, ry + pad, cx + pad, ry + gl.cell - pad, 1);
        if (!drv) {
          gfx_line(cx + pad + 1, ry + pad, cx + gl.cell - pad + 1, ry + gl.cell - pad, 1);
          gfx_line(cx + gl.cell - pad - 1, ry + pad, cx + pad - 1, ry + gl.cell - pad, 1);
        }
      }
    }
  }
  gfx_rect(gl.ox, gl.oy, gl.cell * gl.items, gl.cell * gl.items, 3, 1);

  // Column legend below grid
  int legY = gl.oy + gl.cell * gl.items + 14;
  char leg[160] = "";
  int pos = 0;
  for (int c = 0; c < gl.items; ++c) {
    pos += std::snprintf(leg + pos, sizeof(leg) - static_cast<size_t>(pos), "%s%c=%s",
                         c > 0 ? "  " : "", colLetters[c], mt::label(gPuzzle, gl.catB, c));
  }
  xui_draw_wrapped(XSLATE_FONT_TILE, 16, legY, gW - 32, 64, leg, 1, 1);

  // Notice / progress line
  const int footY = gH - 96;
  if (gToast[0] && sys_millis() < gToastUntil) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, footY, gW - 28, 28, gToast, 1);
  } else {
    char prog[48];
    std::snprintf(prog, sizeof(prog), "GRID: %d / %d DECIDED", gMarks.decided(), gMarks.cells());
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, footY, gW - 28, 28, prog, 1);
  }

  xui_draw_button(16, gH - 60, gW - 32, 46, "CLEAR GRID", 0, XSLATE_FONT_TILE);
}

void drawAccuseTab() {
  const int cats = gPuzzle.shape.cats;
  int y = 110;

  if (gCaseSolved || gCaseWrong) {
    gfx_fill_rect(18, y, gW - 36, 56, gCaseSolved ? 1 : 0);
    gfx_rect(18, y, gW - 36, 56, 3, 1);
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, 22, y, gW - 44, 56,
                             gCaseSolved ? "CASE SOLVED!" : "WRONG ACCUSATION", gCaseSolved ? 0 : 1);
    y += 72;

    uint8_t truth[md::kMaxCats] = {};
    for (int c = 0; c < cats; ++c) truth[c] = gPuzzle.assign[c][gPuzzle.murderRow];
    char truthLine[mt::kLineMax];
    mt::accusationLine(gPuzzle, truth, truthLine, sizeof(truthLine));
    xui_draw_wrapped(XSLATE_FONT_UI, 24, y, gW - 48, 120, truthLine, 1, 1);
    y += 136;

    if (gCaseWrong) {
      xui_draw_button(48, y, gW - 96, 52, "TRY AGAIN", 1, XSLATE_FONT_UI);
      y += 66;
    }
    xui_draw_button(48, y, gW - 96, 52, "NEW CASE", gCaseSolved ? 1 : 0, XSLATE_FONT_UI);
    return;
  }

  for (int c = 0; c < cats; ++c) {
    char rowLbl[48];
    std::snprintf(rowLbl, sizeof(rowLbl), "%s: %s", mt::categoryName(c), mt::label(gPuzzle, c, gAccusePicks[c]));
    xui_draw_button(20, y, gW - 40, 56, rowLbl, 0, XSLATE_FONT_UI);
    y += 68;
  }

  char accLine[mt::kLineMax];
  mt::accusationLine(gPuzzle, gAccusePicks, accLine, sizeof(accLine));
  gfx_rect(20, y + 6, gW - 40, 108, 2, 1);
  xui_draw_wrapped(XSLATE_FONT_TILE, 28, y + 14, gW - 56, 92, accLine, 1, 1);

  xui_draw_button(20, gH - 72, gW - 40, 56, "SUBMIT ACCUSATION", 1, XSLATE_FONT_UI);
}

void drawCase() {
  gfx_clear(0);
  xui_draw_button(12, 10, 88, 38, "< MENU", 0, XSLATE_FONT_TILE);
  xui_draw_button(gW - 90, 10, 78, 38, "RULES", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 104, 10, gW - 200, 38, kTierNames[static_cast<int>(gPuzzle.tier)], 1);

  drawTabs();
  switch (gTab) {
    case Tab::Clues: drawCluesTab(); break;
    case Tab::Dossier: drawDossierTab(); break;
    case Tab::Grid: drawGridTab(); break;
    case Tab::Accuse: drawAccuseTab(); break;
  }
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void handleTitleTap(int x, int y) {
  const int bx = 48, bw = gW - 96, bh = 54, gap = 12;
  int cy = 228;
  if (gHasActive && !gCaseSolved) {
    if (hit(x, y, bx, cy, bw, bh)) {
      gScreen = Screen::Case;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    cy += bh + gap;
  }
  if (hit(x, y, bx, cy, bw, bh)) {
    startNewCase();
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    gTier = static_cast<md::Tier>((static_cast<int>(gTier) + 1) % md::kTierCount);
    requestDraw();
    return;
  }
  cy += bh + 34;
  if (hit(x, y, bx, cy, bw, bh)) {
    gRulesBack = Screen::Title;
    gScreen = Screen::Rules;
    requestDraw(XSLATE_REFRESH_FULL);
  }
}

void handleCaseTap(int x, int y) {
  if (hit(x, y, 12, 10, 88, 38)) {
    saveState();
    gScreen = Screen::Title;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  if (hit(x, y, gW - 90, 10, 78, 38)) {
    gRulesBack = Screen::Case;
    gScreen = Screen::Rules;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }

  // Tab bar
  const int tw = (gW - 24 - 12) / 4;
  if (y >= 54 && y < 96) {
    for (int i = 0; i < 4; ++i) {
      if (hit(x, y, 12 + i * (tw + 4), 54, tw, 42)) {
        gTab = static_cast<Tab>(i);
        requestDraw();
        return;
      }
    }
  }

  if (gTab == Tab::Clues) {
    const int topY = 108;
    const int perPage = 4;
    const int totalPages = (gPuzzle.clueCount + perPage - 1) / perPage;
    const int cardH = (gH - topY - 82) / perPage;
    const int start = gCluePage * perPage;
    for (int i = 0; i < perPage; ++i) {
      const int ci = start + i;
      if (ci >= gPuzzle.clueCount) break;
      if (hit(x, y, 14, topY + i * cardH, gW - 28, cardH - 8)) {
        gClueTicks ^= (1u << ci);
        saveState();
        requestDraw();
        return;
      }
    }
    const int navY = gH - 66;
    if (hit(x, y, 14, navY, 120, 50) && gCluePage > 0) {
      --gCluePage;
      requestDraw();
    } else if (hit(x, y, gW - 134, navY, 120, 50) && gCluePage + 1 < totalPages) {
      ++gCluePage;
      requestDraw();
    }
    return;
  }

  if (gTab == Tab::Dossier) {
    const int cats = gPuzzle.shape.cats;
    const int subW = (gW - 24 - (cats - 1) * 4) / cats;
    if (y >= 106 && y < 144) {
      for (int c = 0; c < cats; ++c) {
        if (hit(x, y, 12 + c * (subW + 4), 106, subW, 38)) {
          gDossierCat = c;
          requestDraw();
          return;
        }
      }
    }
    return;
  }

  if (gTab == Tab::Grid) {
    BlockPair pairs[md::kMaxBlocks];
    const int nb = listBlockPairs(gPuzzle.shape, pairs);
    const int cols = (nb <= 3) ? nb : 3;
    const int bw = (gW - 24 - (cols - 1) * 4) / cols;
    for (int i = 0; i < nb; ++i) {
      const int r = i / cols, c = i % cols;
      if (hit(x, y, 12 + c * (bw + 4), 104 + r * 40, bw, 36)) {
        gGridBlock = i;
        requestDraw();
        return;
      }
    }

    if (hit(x, y, 16, gH - 60, gW - 32, 46)) {
      gMarks.reset(gPuzzle.shape);
      setToast("GRID CLEARED");
      saveState();
      requestDraw();
      return;
    }

    const GridLayout gl = gridLayout();
    if (x >= gl.ox && x < gl.ox + gl.cell * gl.items && y >= gl.oy && y < gl.oy + gl.cell * gl.items) {
      const int c = (x - gl.ox) / gl.cell;
      const int r = (y - gl.oy) / gl.cell;
      const md::TapResult res = gMarks.tap(gl.catA, r, gl.catB, c);
      if (res.blocked()) {
        char msg[64];
        mt::blockedLine(res, msg, sizeof(msg));
        setToast(msg);
      } else {
        gToast[0] = '\0';
        saveState();
      }
      requestDraw();
    }
    return;
  }

  if (gTab == Tab::Accuse) {
    const int cats = gPuzzle.shape.cats;
    int cy = 110;
    if (gCaseSolved || gCaseWrong) {
      cy += 208;
      if (gCaseWrong) {
        if (hit(x, y, 48, cy, gW - 96, 52)) {
          gCaseWrong = false;
          requestDraw();
          return;
        }
        cy += 66;
      }
      if (hit(x, y, 48, cy, gW - 96, 52)) {
        startNewCase();
        requestDraw(XSLATE_REFRESH_FULL);
      }
      return;
    }

    for (int c = 0; c < cats; ++c) {
      if (hit(x, y, 20, cy, gW - 40, 56)) {
        gAccusePicks[c] = static_cast<uint8_t>((gAccusePicks[c] + 1) % gPuzzle.shape.items);
        requestDraw();
        return;
      }
      cy += 68;
    }

    if (hit(x, y, 20, gH - 72, gW - 40, 56)) {
      bool ok = true;
      for (int c = 0; c < cats; ++c) {
        if (gAccusePicks[c] != gPuzzle.assign[c][gPuzzle.murderRow]) ok = false;
      }
      if (ok) {
        gCaseSolved = true;
        gCaseWrong = false;
        ++gSolvedByTier[static_cast<int>(gPuzzle.tier)];
      } else {
        gCaseWrong = true;
      }
      saveState();
      requestDraw(XSLATE_REFRESH_FULL);
    }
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
      case Screen::Case: handleCaseTap(tx, ty); break;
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
    case Screen::Case: drawCase(); break;
    case Screen::Rules: drawRules(); break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  saveState();
}

}  // extern "C"
