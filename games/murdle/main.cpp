#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

static const char* kSuspects[3] = {"SCARLET", "MUSTARD", "PLUM"};
static const char* kWeapons[3] = {"DAGGER", "ROPE", "POISON"};
static const char* kPlaces[3] = {"LIBRARY", "KITCHEN", "STUDY"};
static const char* kShortW[3] = {"DAG", "ROP", "POI"};
static const char* kShortP[3] = {"LIB", "KIT", "STU"};

struct SaveData {
  uint32_t magic;
  uint32_t solved;
  uint32_t streak;
};

static uint32_t gRng = 0x4D555244u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x43218765u;
  return gRng;
}

// Solution: suspect i has weapon gSolW[i] and place gSolP[i]; culprit is suspect gCulprit
static int gSolW[3];
static int gSolP[3];
static int gCulprit = 0;

// Player deduction grid: 3 suspects x 6 columns (0..2 weapons, 3..5 places): 0=blank, 1=X, 2=O
static uint8_t gGrid[3][6];
static int gAccuseS = 0, gAccuseW = 0, gAccuseP = 0;
static int gModeAccuse = 0;
static int gResult = 0;  // 0 playing, 1 win, 2 wrong
static char gClues[4][64];
static SaveData gSave = {0x4D555244u, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x4D555244u) {
    gSave = tmp;
  }
}

static void shuffle3(int a[3]) {
  a[0] = 0;
  a[1] = 1;
  a[2] = 2;
  for (int i = 2; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    int t = a[i];
    a[i] = a[j];
    a[j] = t;
  }
}

static void generateCase() {
  shuffle3(gSolW);
  shuffle3(gSolP);
  gCulprit = (int)(rngNext() % 3u);
  int o1 = (gCulprit + 1) % 3;
  int o2 = (gCulprit + 2) % 3;

  // Build 4 clean, unambiguous deductive clues:
  // 1. o1 was in gSolP[o1]
  size_t p = x_append_str(gClues[0], 0, 64, "1. ");
  p = x_append_str(gClues[0], p, 64, kSuspects[o1]);
  p = x_append_str(gClues[0], p, 64, " WAS IN THE ");
  x_append_str(gClues[0], p, 64, kPlaces[gSolP[o1]]);

  // 2. The person with gSolW[o2] was NOT in gSolP[gCulprit]
  p = x_append_str(gClues[1], 0, 64, "2. ");
  p = x_append_str(gClues[1], p, 64, kSuspects[o2]);
  p = x_append_str(gClues[1], p, 64, " CARRIED THE ");
  x_append_str(gClues[1], p, 64, kWeapons[gSolW[o2]]);

  // 3. The gSolW[gCulprit] was found in gSolP[gCulprit]
  p = x_append_str(gClues[2], 0, 64, "3. ");
  p = x_append_str(gClues[2], p, 64, kWeapons[gSolW[gCulprit]]);
  p = x_append_str(gClues[2], p, 64, " WAS IN THE ");
  x_append_str(gClues[2], p, 64, kPlaces[gSolP[gCulprit]]);

  // 4. The murder took place in gSolP[gCulprit] (and o2 was not there)
  p = x_append_str(gClues[3], 0, 64, "4. BODY FOUND IN ");
  p = x_append_str(gClues[3], p, 64, kPlaces[gSolP[gCulprit]]);
  p = x_append_str(gClues[3], p, 64, " (NOT ");
  p = x_append_str(gClues[3], p, 64, kSuspects[o2]);
  x_append_str(gClues[3], p, 64, ")");

  x_memset(gGrid, 0, sizeof(gGrid));
  gAccuseS = gAccuseW = gAccuseP = 0;
  gModeAccuse = 0;
  gResult = 0;
}

static void submitAccusation() {
  if (gAccuseS == gCulprit && gAccuseW == gSolW[gCulprit] && gAccuseP == gSolP[gCulprit]) {
    gResult = 1;
    gSave.solved++;
    gSave.streak++;
    saveStats();
  } else {
    gResult = 2;
    gSave.streak = 0;
    saveStats();
  }
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv, int32_t font = XSLATE_FONT_TILE) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(font, label);
  gfx_draw_caps_centered(font, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

struct Geom {
  int32_t sw, sh, margin, bodyTop, fullW;
  int32_t gridX, gridY, cellW, cellH;
  int32_t btnY, btnH, btnW;
};

static Geom computeGeom() {
  Geom g;
  g.sw = gfx_screen_w();
  g.sh = gfx_screen_h();
  g.margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  g.bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  g.fullW = g.sw - 2 * g.margin;
  g.btnH = 52;
  g.btnY = g.sh - g.margin - g.btnH;
  g.btnW = (g.fullW - 16) / 3;
  int32_t lblW = 92;
  g.gridX = g.margin + lblW;
  g.cellW = (g.fullW - lblW) / 6;
  g.cellH = 56;
  g.gridY = g.bodyTop + 216;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x4D555244u;
  if (gRng == 0) gRng = 0x89ABCDEFu;
  loadStats();
  generateCase();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Geom gm = computeGeom();
    if (ty >= gm.btnY && ty <= gm.btnY + gm.btnH) {
      int32_t b0 = gm.margin;
      int32_t b1 = b0 + gm.btnW + 8;
      int32_t b2 = b1 + gm.btnW + 8;
      if (tx >= b0 && tx < b0 + gm.btnW) {
        if (gResult != 0) generateCase();
        else gModeAccuse = !gModeAccuse;
        dirty = true;
      } else if (tx >= b1 && tx < b1 + gm.btnW) {
        generateCase();
        dirty = true;
      } else if (tx >= b2 && tx < b2 + gm.btnW) {
        sys_leave();
        return;
      }
    } else if (gResult != 0) {
      generateCase();
      dirty = true;
    } else if (!gModeAccuse) {
      if (tx >= gm.gridX && tx < gm.gridX + 6 * gm.cellW && ty >= gm.gridY && ty < gm.gridY + 3 * gm.cellH) {
        int col = (tx - gm.gridX) / gm.cellW;
        int row = (ty - gm.gridY) / gm.cellH;
        gGrid[row][col] = (uint8_t)((gGrid[row][col] + 1) % 3);
        dirty = true;
      }
    } else {
      // Accuse selector rows
      int32_t top = gm.bodyTop + 210;
      int32_t colW = (gm.fullW - 16) / 3;
      if (ty >= top && ty < top + 54) {
        int c = (tx - gm.margin) / (colW + 8);
        if (c >= 0 && c < 3) { gAccuseS = c; dirty = true; }
      } else if (ty >= top + 74 && ty < top + 128) {
        int c = (tx - gm.margin) / (colW + 8);
        if (c >= 0 && c < 3) { gAccuseW = c; dirty = true; }
      } else if (ty >= top + 148 && ty < top + 202) {
        int c = (tx - gm.margin) / (colW + 8);
        if (c >= 0 && c < 3) { gAccuseP = c; dirty = true; }
      } else if (ty >= top + 224 && ty < top + 290) {
        submitAccusation();
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  gfx_clear(0);
  gfx_header_band(gModeAccuse ? "MURDLE - ACCUSE" : "MURDLE - CLUES");

  char st[64];
  size_t sp = x_append_str(st, 0, sizeof(st), "CASES SOLVED: ");
  sp = x_append_int(st, sp, sizeof(st), (int32_t)gSave.solved, 0);
  sp = x_append_str(st, sp, sizeof(st), "   STREAK: ");
  x_append_int(st, sp, sizeof(st), (int32_t)gSave.streak, 0);
  int32_t sw = gfx_text_w(XSLATE_FONT_TILE, st);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - sw) / 2, gm.bodyTop + 4, 22, st, 1);

  // Clues box
  gfx_rect(gm.margin, gm.bodyTop + 32, gm.fullW, 146, 2, 1);
  for (int i = 0; i < 4; ++i) {
    gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin + 10, gm.bodyTop + 40 + i * 33, 30, gClues[i], 1);
  }

  if (gResult != 0) {
    int32_t boxY = gm.bodyTop + 204;
    gfx_fill_rect(gm.margin, boxY, gm.fullW, 210, 1);
    const char* hdr = (gResult == 1) ? "CASE SOLVED!" : "WRONG ACCUSATION!";
    int32_t hw = gfx_text_w(XSLATE_FONT_LARGE, hdr);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, (gm.sw - hw) / 2, boxY + 26, 48, hdr, 0);

    char sol[64];
    size_t p = x_append_str(sol, 0, sizeof(sol), kSuspects[gCulprit]);
    p = x_append_str(sol, p, sizeof(sol), " + ");
    p = x_append_str(sol, p, sizeof(sol), kWeapons[gSolW[gCulprit]]);
    p = x_append_str(sol, p, sizeof(sol), " IN ");
    x_append_str(sol, p, sizeof(sol), kPlaces[gSolP[gCulprit]]);
    int32_t solw = gfx_text_w(XSLATE_FONT_UI, sol);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - solw) / 2, boxY + 100, 36, sol, 0);

    const char* tap = "TAP ANYWHERE FOR NEXT CASE";
    int32_t tw = gfx_text_w(XSLATE_FONT_TILE, tap);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - tw) / 2, boxY + 154, 28, tap, 0);
  } else if (!gModeAccuse) {
    // Deduction Grid Headers
    for (int c = 0; c < 6; ++c) {
      const char* lbl = (c < 3) ? kShortW[c] : kShortP[c - 3];
      int32_t cw = gfx_text_w(XSLATE_FONT_TILE, lbl);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.gridX + c * gm.cellW + (gm.cellW - cw) / 2, gm.gridY - 26, 24, lbl, 1);
    }
    gfx_rect(gm.gridX, gm.gridY, 6 * gm.cellW, 3 * gm.cellH, 2, 1);
    for (int r = 0; r < 3; ++r) {
      gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin, gm.gridY + r * gm.cellH, gm.cellH, kSuspects[r], 1);
      for (int c = 0; c < 6; ++c) {
        int32_t cx = gm.gridX + c * gm.cellW;
        int32_t cy = gm.gridY + r * gm.cellH;
        gfx_rect(cx, cy, gm.cellW, gm.cellH, 1, 1);
        if (gGrid[r][c] == 1) {
          int32_t xw = gfx_text_w(XSLATE_FONT_UI, "X");
          gfx_draw_caps_centered(XSLATE_FONT_UI, cx + (gm.cellW - xw) / 2, cy, gm.cellH, "X", 1);
        } else if (gGrid[r][c] == 2) {
          gfx_fill_rect(cx + 4, cy + 4, gm.cellW - 8, gm.cellH - 8, 1);
          int32_t ow = gfx_text_w(XSLATE_FONT_UI, "O");
          gfx_draw_caps_centered(XSLATE_FONT_UI, cx + (gm.cellW - ow) / 2, cy, gm.cellH, "O", 0);
        }
      }
    }
    // Bold divider between Weapons and Places
    gfx_fill_rect(gm.gridX + 3 * gm.cellW - 1, gm.gridY, 3, 3 * gm.cellH, 1);

    const char* tip = "TAP CELLS TO MARK X / O, THEN TAP ACCUSE";
    int32_t tw = gfx_text_w(XSLATE_FONT_TILE, tip);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - tw) / 2, gm.gridY + 3 * gm.cellH + 22, 26, tip, 1);
  } else {
    int32_t top = gm.bodyTop + 210;
    int32_t colW = (gm.fullW - 16) / 3;
    for (int i = 0; i < 3; ++i) {
      drawButton(gm.margin + i * (colW + 8), top, colW, 54, kSuspects[i], gAccuseS == i);
      drawButton(gm.margin + i * (colW + 8), top + 74, colW, 54, kWeapons[i], gAccuseW == i);
      drawButton(gm.margin + i * (colW + 8), top + 148, colW, 54, kPlaces[i], gAccuseP == i);
    }
    drawButton(gm.margin, top + 224, gm.fullW, 66, "MAKE ACCUSATION!", true, XSLATE_FONT_UI);
  }

  int32_t b0 = gm.margin;
  int32_t b1 = b0 + gm.btnW + 8;
  int32_t b2 = b1 + gm.btnW + 8;
  drawButton(b0, gm.btnY, gm.btnW, gm.btnH, gResult ? "NEXT CASE" : (gModeAccuse ? "GRID" : "ACCUSE"), gModeAccuse || gResult != 0);
  drawButton(b1, gm.btnY, gm.btnW, gm.btnH, "NEW", false);
  drawButton(b2, gm.btnY, gm.btnW, gm.btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
