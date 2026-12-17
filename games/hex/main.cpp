#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_link.h"
#include "../../sdk/xslate_ui.h"
#include "HexBrain.h"
#include "HexCore.h"
#include "HexFlow.h"

static_assert(sizeof(hex::Game) == 162, "hex::Game must be 162 bytes for CrossPlay LinkPlay parity");

namespace {

enum class Screen : uint8_t { Menu, Play, Result, HowTo };
enum class Mode : uint8_t { Solo, PassAndPlay, Nearby };

struct SaveRecord {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
  uint8_t level;  // hex::Level
  uint8_t hasSavedSolo;
  uint8_t pad[2];
  hex::Game savedSolo;
};

static constexpr uint32_t kSaveMagic = 0x48455832u;  // "HEX2"
static constexpr uint32_t kPoolSize = 8192;

static hexbrain::Node gPool[kPoolSize];
static hexbrain::Search gSearch(gPool, kPoolSize);

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static hex::Game gGame{};
static uint8_t gSeat = hex::kBlack;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;

static int gLinkPhase = XSLATE_LINK_OFF;
static char gPeerName[24] = "";
static XSlateRematch gRematch = {0, 0, 0};

static uint32_t gRng = 0x48455831u;
static SaveRecord gSave{};

static uint32_t wasmClockMs() { return (uint32_t)sys_millis(); }

static void saveAll() {
  gSave.magic = kSaveMagic;
  if (gMode == Mode::Solo && !hex::over(gGame) && gGame.moveNumber > 0) {
    gSave.hasSavedSolo = 1;
    gSave.savedSolo = gGame;
  } else if (gMode == Mode::Solo && hex::over(gGame)) {
    gSave.hasSavedSolo = 0;
  }
  fs_write("hex_v2.sav", &gSave, (int32_t)sizeof(gSave));
}

static void loadAll() {
  SaveRecord tmp{};
  if (fs_read("hex_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
    if (gSave.level >= (uint8_t)hex::Level::Count_) gSave.level = (uint8_t)hex::Level::Normal;
  } else {
    std::memset(&gSave, 0, sizeof(gSave));
    gSave.magic = kSaveMagic;
    gSave.level = (uint8_t)hex::Level::Normal;
  }
}

static bool plausibleHexGame(const hex::Game& g) {
  if (g.toMove != hex::kBlack && g.toMove != hex::kWhite) return false;
  if (g.winner != hex::kEmpty && g.winner != hex::kBlack && g.winner != hex::kWhite) return false;
  if (g.lastMove != hex::kNoCell && g.lastMove >= hex::kCells) return false;
  int black = 0, white = 0;
  for (int i = 0; i < hex::kCells; ++i) {
    uint8_t v = g.at(i);
    if (v == hex::kBlack) black++;
    else if (v == hex::kWhite) white++;
    else if (v != hex::kEmpty) return false;
  }
  if (black != white && black != white + 1) return false;
  for (int i = 0; i < hex::kNodes; ++i) {
    if (g.parent[i] >= hex::kNodes) return false;
  }
  return true;
}

static void recordResult() {
  if (gResultRecorded || !hex::over(gGame)) return;
  gResultRecorded = true;
  if (gMode != Mode::PassAndPlay) {
    if (gGame.winner == gSeat) gSave.wins++;
    else gSave.losses++;
  }
  saveAll();
}

static void startRematchInLink() {
  gSeat = link_is_first() ? hex::kBlack : hex::kWhite;
  hex::reset(gGame);
  gResultRecorded = false;
  xlink_rematch_reset(&gRematch);
  gScreen = Screen::Play;
}

static void startMatch(Mode mode, bool resumeSolo = false) {
  if (gMode == Mode::Nearby) xlink_leave();
  else link_stop();
  gMode = mode;
  gSearch.reset();
  gResultRecorded = false;
  gAiPending = false;
  gAiRendered = false;
  gLinkPhase = XSLATE_LINK_OFF;
  gPeerName[0] = '\0';
  xlink_rematch_reset(&gRematch);

  if (mode == Mode::Solo && resumeSolo && gSave.hasSavedSolo && plausibleHexGame(gSave.savedSolo)) {
    gGame = gSave.savedSolo;
    gSeat = hex::kBlack;
  } else {
    hex::reset(gGame);
    gSeat = hex::kBlack;
  }
  if (mode == Mode::Nearby) {
    if (link_start(XSLATE_GAME_ID_HEX)) {
      gLinkPhase = XSLATE_LINK_SEARCHING;
    }
  }
  gScreen = Screen::Play;
}

// ---- Rhombus Hex Geometry (pointy-top hexes, 11x11 tilted rhombus) ----
// Total width = 16 * pitchX (11 + 0.5*10 = 16 columns of pitchX)
struct HexGeom {
  int32_t pitchX;   // horizontal center-to-center spacing
  int32_t pitchY;   // vertical row-to-row spacing
  int32_t rad;      // hex circumradius
  int32_t originX;  // center of cell (0,0)
  int32_t originY;  // center of cell (0,0)
};

static HexGeom computeHexGeom(bool isResult) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  HexGeom g{};
  int32_t bottomReserve = isResult ? 132 : 84;
  int32_t availH = sh - m - bottomReserve - (top + 38);
  // Width spanned by centers = 15 * pitchX + pitchX = 16 * pitchX
  int32_t pxW = (full - 16) / 16;
  int32_t pxH = (availH - 24) / 10;
  g.pitchX = std::min(pxW, (pxH * 115) / 100);
  if (g.pitchX < 24) g.pitchX = 24;
  g.pitchY = (g.pitchX * 87) / 100;
  g.rad = (g.pitchX * 58) / 100;

  int32_t totalW = 15 * g.pitchX;
  int32_t totalH = 10 * g.pitchY;
  g.originX = (sw - totalW) / 2;
  g.originY = top + 36 + (availH - totalH) / 2;
  return g;
}

static void cellCenter(const HexGeom& g, int row, int col, int32_t& cx, int32_t& cy) {
  cx = g.originX + col * g.pitchX + (row * g.pitchX) / 2;
  cy = g.originY + row * g.pitchY;
}

static void drawHexOutline(int32_t cx, int32_t cy, int32_t r) {
  int32_t dx = (r * 866) / 1000;
  int32_t dy = r / 2;
  int32_t vx[6] = {cx, cx + dx, cx + dx, cx, cx - dx, cx - dx};
  int32_t vy[6] = {cy - r, cy - dy, cy + dy, cy + r, cy + dy, cy - dy};
  for (int i = 0; i < 6; ++i) {
    int j = (i + 1) % 6;
    gfx_line(vx[i], vy[i], vx[j], vy[j], 1);
  }
}

static int cellAtPoint(const HexGeom& g, int32_t px, int32_t py) {
  int best = -1;
  int32_t bestD2 = g.rad * g.rad + g.rad * 4;
  for (int r = 0; r < hex::kSize; ++r) {
    for (int c = 0; c < hex::kSize; ++c) {
      int32_t cx, cy;
      cellCenter(g, r, c, cx, cy);
      int32_t dx = px - cx;
      int32_t dy = py - cy;
      int32_t d2 = dx * dx + dy * dy;
      if (d2 < bestD2) {
        bestD2 = d2;
        best = hex::cellAt(r, c);
      }
    }
  }
  return best;
}

static void drawBoard(const HexGeom& g, const uint8_t* winMask) {
  // Border rails: TOP & BOTTOM = thick solid black (Black connects Top-Bottom)
  //               LEFT & RIGHT = thick double-outline white (White connects Left-Right)
  int32_t xTL, yTL, xTR, yTR, xBL, yBL, xBR, yBR;
  cellCenter(g, 0, 0, xTL, yTL);
  cellCenter(g, 0, hex::kSize - 1, xTR, yTR);
  cellCenter(g, hex::kSize - 1, 0, xBL, yBL);
  cellCenter(g, hex::kSize - 1, hex::kSize - 1, xBR, yBR);

  int32_t off = g.rad + 5;
  xui_draw_thick_line(xTL - g.rad / 2, yTL - off, xTR + g.rad / 2, yTR - off, 6, 1);
  xui_draw_thick_line(xBL - g.rad / 2, yBL + off, xBR + g.rad / 2, yBR + off, 6, 1);

  // White edges: thick black casing with white core
  xui_draw_thick_line(xTL - off, yTL - 2, xBL - off, yBL + 2, 7, 1);
  xui_draw_thick_line(xTL - off, yTL - 2, xBL - off, yBL + 2, 3, 0);
  xui_draw_thick_line(xTR + off, yTR - 2, xBR + off, yBR + 2, 7, 1);
  xui_draw_thick_line(xTR + off, yTR - 2, xBR + off, yBR + 2, 3, 0);

  int32_t stoneR = std::max<int32_t>(7, (g.pitchX * 38) / 100);
  for (int r = 0; r < hex::kSize; ++r) {
    for (int c = 0; c < hex::kSize; ++c) {
      int32_t cx, cy;
      cellCenter(g, r, c, cx, cy);
      drawHexOutline(cx, cy, g.rad);
      int idx = hex::cellAt(r, c);
      uint8_t v = gGame.at(idx);
      if (v != hex::kEmpty) {
        xui_draw_ring_disc(cx, cy, stoneR, 3, v == hex::kBlack ? 1 : 0);
        if (winMask != nullptr && hex::marked(winMask, idx)) {
          gfx_fill_circle(cx, cy, std::max<int32_t>(3, stoneR / 2), v == hex::kBlack ? 0 : 1);
        } else if (winMask == nullptr && idx == gGame.lastMove) {
          gfx_fill_circle(cx, cy, std::max<int32_t>(3, stoneR / 3), v == hex::kBlack ? 0 : 1);
        }
      }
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
  gfx_header_band("HEX");

  char rec[64];
  std::snprintf(rec, sizeof(rec), "%d PLAYED   %d WON  |  11X11", (int)(gSave.wins + gSave.losses), (int)gSave.wins);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, rec, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  bool hasResume = (gSave.hasSavedSolo != 0);
  char aiLbl[32];
  std::snprintf(aiLbl, sizeof(aiLbl), "AI LEVEL: %s", hex::levelName((hex::Level)gSave.level));

  int32_t rowH = hasResume ? 54 : 62;
  int32_t gap = 10;
  int32_t y = top + 50;
  if (hasResume) {
    xui_draw_button(m, y, full, rowH, "RESUME GAME", 1, XSLATE_FONT_UI);
    y += rowH + gap;
  }
  xui_draw_button(m, y, full, rowH, hasResume ? "NEW SOLO GAME" : "PLAY VS AI", hasResume ? 0 : 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, aiLbl, 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PLAY NEARBY", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PASS & PLAY (2P)", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_button(m, sh - m - 50, full, 50, "EXIT", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band(gMode == Mode::Nearby ? "HEX - NEARBY" : (gMode == Mode::PassAndPlay ? "HEX - 2P" : "HEX"));

  if (gMode == Mode::Nearby && gLinkPhase == XSLATE_LINK_SEARCHING) {
    xui_draw_link_searching("HEX");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }
  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  // Edge legend line
  const char* legend = (gMode == Mode::PassAndPlay)
                           ? "BLACK: TOP-BOTTOM   WHITE: LEFT-RIGHT"
                           : (gSeat == hex::kBlack ? "YOU ARE BLACK (TOP-BOTTOM)" : "YOU ARE WHITE (LEFT-RIGHT)");
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 24, legend, 1);

  HexGeom bg = computeHexGeom(false);
  drawBoard(bg, nullptr);

  bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN)
                  : (gMode == Mode::PassAndPlay ? true : (gGame.toMove == gSeat));
  char status[64];
  if (gMode == Mode::PassAndPlay) {
    std::snprintf(status, sizeof(status), gGame.toMove == hex::kBlack ? "BLACK TO MOVE" : "WHITE TO MOVE");
  } else if (gMode == Mode::Nearby) {
    if (yourTurn) std::snprintf(status, sizeof(status), "YOUR MOVE");
    else if (gPeerName[0]) std::snprintf(status, sizeof(status), "%s'S MOVE", gPeerName);
    else std::snprintf(status, sizeof(status), "THEIR MOVE");
  } else {
    std::snprintf(status, sizeof(status), yourTurn ? "YOUR MOVE" : "THINKING...");
  }

  int32_t pillH = 50;
  int32_t pillY = sh - m - pillH;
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
  char hdr[48];
  if (gMode == Mode::PassAndPlay) {
    std::snprintf(hdr, sizeof(hdr), gGame.winner == hex::kBlack ? "BLACK WINS" : "WHITE WINS");
  } else if (gGame.winner == gSeat) {
    std::snprintf(hdr, sizeof(hdr), "YOU WIN");
  } else if (gMode == Mode::Nearby && gPeerName[0]) {
    std::snprintf(hdr, sizeof(hdr), "%s WINS", gPeerName);
  } else {
    std::snprintf(hdr, sizeof(hdr), "THEY WIN");
  }
  gfx_header_band(hdr);

  uint8_t winMask[hex::kMaskBytes] = {};
  hex::winningChain(gGame, winMask);
  HexGeom bg = computeHexGeom(true);
  drawBoard(bg, winMask);

  int32_t btnH = 50;
  int32_t doneY = sh - m - btnH;
  int32_t againY = doneY - btnH - 10;
  const char* againLbl = "PLAY AGAIN";
  if (gMode == Mode::Nearby) {
    if (gRematch.peer_left || gLinkPhase == XSLATE_LINK_OVER) againLbl = "OPPONENT LEFT";
    else if (gRematch.we_asked) againLbl = "WAITING FOR REMATCH...";
    else if (gRematch.they_asked) againLbl = "ACCEPT REMATCH";
  }
  xui_draw_button(m, againY, full, btnH, againLbl,
                  (gMode == Mode::Nearby && (gRematch.we_asked || gRematch.peer_left)) ? 0 : 1, XSLATE_FONT_UI);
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
  gfx_header_band("HOW TO PLAY HEX");
  static const char* kRules =
      "TAKE TURNS PLACING ONE STONE ON ANY EMPTY HEXAGON OF THE 11X11 BOARD.\n\n"
      "BLACK (SOLID) WINS BY CONNECTING THE TOP AND BOTTOM BLACK EDGES.\n\n"
      "WHITE (RINGED) WINS BY CONNECTING THE LEFT AND RIGHT WHITE EDGES.\n\n"
      "NO CAPTURES, NO DRAWS. PLAY NEARBY CONNECTS DIRECTLY TO ANY XSLATE OR CROSSPLAY DEVICE OVER ESP-NOW.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x48455831u;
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
    if (gMode == Mode::Nearby) xlink_leave();
    else {
      saveAll();
      link_stop();
    }
    gAiPending = false;
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;

  if (gScreen == Screen::Play && gMode == Mode::Solo && gAiPending && gAiRendered) {
    gAiPending = false;
    gAiRendered = false;
    if (!hex::over(gGame) && gGame.toMove != gSeat) {
      hexbrain::Settings cfg = hexbrain::settingsFor((hex::Level)gSave.level);
      // Cap wall-clock budget for crisp e-ink responsiveness in WASM
      if (gSave.level == (uint8_t)hex::Level::Easy) { cfg.simulations = 600; cfg.budgetMs = 250; }
      else if (gSave.level == (uint8_t)hex::Level::Normal) { cfg.simulations = 2000; cfg.budgetMs = 500; }
      else { cfg.simulations = 4500; cfg.budgetMs = 950; }
      int mv = gSearch.choose(gGame, cfg, gRng, wasmClockMs);
      if (mv != hex::kNoCell && hex::play(gGame, mv)) {
        if (hex::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
        } else {
          saveAll();
        }
        dirty = true;
      }
    }
  }

  if ((gScreen == Screen::Play || gScreen == Screen::Result) && gMode == Mode::Nearby) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (prev == XSLATE_LINK_SEARCHING &&
          (gLinkPhase == XSLATE_LINK_YOUR_TURN || gLinkPhase == XSLATE_LINK_THEIR_TURN)) {
        gSeat = link_is_first() ? hex::kBlack : hex::kWhite;
        hex::reset(gGame);
        gResultRecorded = false;
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Play;
      }
      dirty = true;
    }

    hex::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      if (plausibleHexGame(arriving)) {
        gGame = arriving;
        if (hex::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
        }
        dirty = true;
      }
    }

    int32_t rm = xlink_rematch_poll(&gRematch);
    if (rm == 1) {
      startRematchInLink();
      dirty = true;
    } else if (rm == 2 || rm == 3) {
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

    if (gScreen == Screen::Menu) {
      if (ty >= sh - m - 50) {
        sys_leave();
        return;
      }
      bool hasResume = (gSave.hasSavedSolo != 0);
      int32_t rowH = hasResume ? 54 : 62;
      int32_t gap = 10;
      int32_t y = top + 50;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        int base = hasResume ? 1 : 0;
        if (hasResume && idx == 0) startMatch(Mode::Solo, true);
        else if (idx == base) startMatch(Mode::Solo, false);
        else if (idx == base + 1) { gSave.level = (uint8_t)((gSave.level + 1) % (uint8_t)hex::Level::Count_); saveAll(); }
        else if (idx == base + 2) startMatch(Mode::Nearby);
        else if (idx == base + 3) startMatch(Mode::PassAndPlay);
        else if (idx == base + 4) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t pillH = 50;
      int32_t pillY = sh - m - pillH;
      if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_SEARCHING || gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
        if (ty >= sh - m - 52) {
          xlink_leave();
          gScreen = Screen::Menu;
          dirty = true;
        }
      } else if (ty >= pillY) {
        int32_t menuW = 104;
        int32_t capW = full - menuW - 10;
        if (tx >= m + capW + 10) {
          if (gMode == Mode::Nearby) xlink_leave();
          else { saveAll(); link_stop(); }
          gAiPending = false;
          gScreen = Screen::Menu;
          dirty = true;
        }
      } else {
        bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN)
                        : (gMode == Mode::PassAndPlay ? true : (gGame.toMove == gSeat));
        if (yourTurn && !hex::over(gGame)) {
          HexGeom bg = computeHexGeom(false);
          int cell = cellAtPoint(bg, tx, ty);
          if (cell >= 0 && hex::play(gGame, cell)) {
            if (gMode == Mode::Nearby) {
              link_send(&gGame, (int32_t)sizeof(gGame));
              gLinkPhase = XSLATE_LINK_THEIR_TURN;
            }
            if (hex::over(gGame)) {
              recordResult();
              gScreen = Screen::Result;
            } else if (gMode == Mode::Solo) {
              saveAll();
              gAiPending = true;
              gAiRendered = false;
            }
            dirty = true;
          }
        }
      }
    } else if (gScreen == Screen::Result) {
      int32_t btnH = 50;
      int32_t doneY = sh - m - btnH;
      int32_t againY = doneY - btnH - 10;
      if (ty >= doneY) {
        if (gMode == Mode::Nearby) xlink_leave();
        else link_stop();
        gScreen = Screen::Menu;
        dirty = true;
      } else if (ty >= againY && ty < doneY) {
        if (gMode == Mode::Nearby) {
          if (!gRematch.peer_left && gLinkPhase != XSLATE_LINK_OVER && !gRematch.we_asked) {
            if (xlink_rematch_propose(&gRematch)) startRematchInLink();
          }
        } else {
          startMatch(gMode, false);
        }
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
    case Screen::Play: renderPlay(); break;
    case Screen::Result: renderResult(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  if (gMode == Mode::Nearby) xlink_leave();
  else link_stop();
  saveAll();
}

}  // extern "C"
