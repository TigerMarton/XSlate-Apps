#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_link.h"
#include "../../sdk/xslate_ui.h"
#include "BattleshipCore.h"

static_assert(sizeof(bship::Game) == 50, "bship::Game must be 50 bytes for CrossPlay LinkPlay parity");

namespace {

enum class Screen : uint8_t { Menu, Place, Battle, Result, HowTo };
enum class Mode : uint8_t { Solo, Nearby };

struct SaveRecord {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
};

static constexpr uint32_t kSaveMagic = 0x42535632u;  // "BSV2"

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static bship::Game gGame{};
static bship::Fleet gDraft{};
static int gSelectedShip = 0;
static int gSeat = 0;
static bool gViewingOwn = false;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;
static char gBanner[64] = "";

static int gLinkPhase = XSLATE_LINK_OFF;
static char gPeerName[24] = "";
static XSlateRematch gRematch = {0, 0, 0};

static uint32_t gSeed = 0x42534850u;
static SaveRecord gSave = {kSaveMagic, 0, 0};

static void saveStats() { fs_write("bship_v2.sav", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveRecord tmp{};
  if (fs_read("bship_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
  }
}

static bool plausibleGame(const bship::Game& g) {
  if (g.turn > 1) return false;
  if (g.lastShot > bship::kCells) return false;
  if (g.side[0].placed > 1 || g.side[1].placed > 1) return false;
  return true;
}

static void updateBannerFromLastShot() {
  if (gGame.lastShot == 0) {
    gBanner[0] = '\0';
    return;
  }
  char coord[8] = {};
  bship::cellName((int)gGame.lastShot - 1, coord);
  int sank = bship::lastShotSank(gGame);
  if (sank >= 0) {
    std::snprintf(gBanner, sizeof(gBanner), "SANK %s AT %s!", bship::shipName(sank), coord);
  } else if (bship::lastShotHit(gGame)) {
    std::snprintf(gBanner, sizeof(gBanner), "HIT AT %s!", coord);
  } else {
    std::snprintf(gBanner, sizeof(gBanner), "MISS AT %s", coord);
  }
}

static void recordResult() {
  if (gResultRecorded || !bship::over(gGame)) return;
  gResultRecorded = true;
  if (bship::winner(gGame) == gSeat) gSave.wins++;
  else gSave.losses++;
  saveStats();
}

static void initDraftFleet() {
  bship::randomFleet(gDraft, gSeed);
  gSelectedShip = 0;
}

static void startRematchInLink() {
  gSeat = link_is_first() ? 0 : 1;
  bship::reset(gGame);
  initDraftFleet();
  gViewingOwn = false;
  gResultRecorded = false;
  gBanner[0] = '\0';
  xlink_rematch_reset(&gRematch);
  gScreen = Screen::Place;
}

static void startMatch(Mode mode) {
  if (gMode == Mode::Nearby) xlink_leave();
  else link_stop();
  gMode = mode;
  bship::reset(gGame);
  gSeat = 0;
  initDraftFleet();
  gViewingOwn = false;
  gResultRecorded = false;
  gAiPending = false;
  gAiRendered = false;
  gBanner[0] = '\0';
  gLinkPhase = XSLATE_LINK_OFF;
  gPeerName[0] = '\0';
  xlink_rematch_reset(&gRematch);
  if (mode == Mode::Nearby) {
    if (link_start(XSLATE_GAME_ID_BATTLESHIP)) {
      gLinkPhase = XSLATE_LINK_SEARCHING;
    }
  }
  gScreen = Screen::Place;
}

struct GridGeom {
  int32_t cell;
  int32_t gx;
  int32_t gy;
  int32_t sizePx;
};

static GridGeom computeGridGeom(int32_t topOffset, int32_t bottomReserve) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP) + topOffset;
  int32_t full = sw - 2 * m - 22;
  int32_t availH = sh - m - bottomReserve - top - 22;
  GridGeom g{};
  g.cell = std::min(full / bship::kSize, availH / bship::kSize);
  if (g.cell > 44) g.cell = 44;
  if (g.cell < 28) g.cell = 28;
  g.sizePx = g.cell * bship::kSize;
  g.gx = (sw - g.sizePx) / 2 + 10;
  g.gy = top + 20 + std::max<int32_t>(0, (availH - g.sizePx) / 2);
  return g;
}

static void drawGridAxes(const GridGeom& g) {
  for (int i = 0; i < bship::kSize; ++i) {
    char colCh[2] = {(char)('A' + i), '\0'};
    xui_draw_fitted_centered(XSLATE_FONT_TILE, g.gx + i * g.cell, g.gy - 20, g.cell, 18, colCh, 1);
    char rowNum[4];
    std::snprintf(rowNum, sizeof(rowNum), "%d", i + 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, g.gx - 24, g.gy + i * g.cell, 22, g.cell, rowNum, 1);
  }
  gfx_rect(g.gx, g.gy, g.sizePx, g.sizePx, 3, 1);
  for (int i = 1; i < bship::kSize; ++i) {
    gfx_line(g.gx + i * g.cell, g.gy, g.gx + i * g.cell, g.gy + g.sizePx, 1);
    gfx_line(g.gx, g.gy + i * g.cell, g.gx + g.sizePx, g.gy + i * g.cell, 1);
  }
}

static void drawFleetOnGrid(const GridGeom& g, const bship::Fleet& fleet, int highlightShip) {
  for (int s = 0; s < bship::kShipCount; ++s) {
    int len = bship::kShipLength[s];
    for (int k = 0; k < len; ++k) {
      int cIdx = bship::shipCell(fleet.ships[s], k);
      int r = bship::rowOf(cIdx), c = bship::colOf(cIdx);
      int32_t x = g.gx + c * g.cell;
      int32_t y = g.gy + r * g.cell;
      if (s == highlightShip) {
        gfx_fill_rect(x + 3, y + 3, g.cell - 6, g.cell - 6, 1);
      } else {
        xui_fill_dither(x + 3, y + 3, g.cell - 6, g.cell - 6, 1);
        gfx_rect(x + 3, y + 3, g.cell - 6, g.cell - 6, 2, 1);
      }
    }
  }
}

static void drawSideGrid(const GridGeom& g, const bship::Side& side, bool revealShips) {
  drawGridAxes(g);
  if (revealShips) {
    drawFleetOnGrid(g, side.fleet, -1);
  }
  for (int cIdx = 0; cIdx < bship::kCells; ++cIdx) {
    int r = bship::rowOf(cIdx), c = bship::colOf(cIdx);
    int32_t x = g.gx + c * g.cell;
    int32_t y = g.gy + r * g.cell;
    int sIdx = bship::shipAt(side.fleet, cIdx);
    bool shot = bship::shotAt(side, cIdx);
    if (!shot) continue;
    if (sIdx >= 0) {
      bool isSunk = bship::sunk(side, sIdx);
      gfx_fill_rect(x + 2, y + 2, g.cell - 4, g.cell - 4, 1);
      int32_t pad = std::max<int32_t>(5, g.cell / 4);
      gfx_line(x + pad, y + pad, x + g.cell - pad, y + g.cell - pad, 0);
      gfx_line(x + g.cell - pad, y + pad, x + pad, y + g.cell - pad, 0);
      if (isSunk) {
        gfx_rect(x + 4, y + 4, g.cell - 8, g.cell - 8, 1, 0);
      }
    } else {
      gfx_fill_circle(x + g.cell / 2, y + g.cell / 2, std::max<int32_t>(3, g.cell / 7), 1);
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
  gfx_header_band("BATTLESHIP");

  char rec[48];
  std::snprintf(rec, sizeof(rec), "%d PLAYED   %d WON  |  10X10 FLEET", (int)(gSave.wins + gSave.losses),
                (int)gSave.wins);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, rec, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  int32_t rowH = 72, gap = 14, y = top + 60;
  xui_draw_button(m, y, full, rowH, "PLAY VS AI", 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PLAY NEARBY", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_button(m, sh - m - 52, full, 52, "EXIT", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlace() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("PLACE YOUR FLEET");

  if (gMode == Mode::Nearby && gLinkPhase == XSLATE_LINK_SEARCHING) {
    xui_draw_link_searching("BATTLESHIP");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }
  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  bool waitingPeerPlace = (gMode == Mode::Nearby && gGame.side[gSeat].placed != 0);
  char st[64];
  if (waitingPeerPlace) {
    std::snprintf(st, sizeof(st), "FLEET READY! WAITING ON %s...", gPeerName[0] ? gPeerName : "OPPONENT");
  } else {
    std::snprintf(st, sizeof(st), "SELECTED: %s (%u) — TAP GRID TO MOVE", bship::shipName(gSelectedShip),
                  bship::kShipLength[gSelectedShip]);
  }
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, st, 1);

  GridGeom gg = computeGridGeom(30, 126);
  drawGridAxes(gg);
  drawFleetOnGrid(gg, gDraft, waitingPeerPlace ? -1 : gSelectedShip);

  int32_t btnH = 48;
  int32_t row2Y = sh - m - btnH;
  int32_t row1Y = row2Y - btnH - 8;
  int32_t bw = (full - 16) / 3;
  xui_draw_button(m, row1Y, bw, btnH, "NEXT SHIP", 0, XSLATE_FONT_TILE);
  xui_draw_button(m + bw + 8, row1Y, bw, btnH, "ROTATE", 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 2 * (bw + 8), row1Y, bw, btnH, "RANDOM", 0, XSLATE_FONT_TILE);

  int32_t half = (full - 10) / 2;
  bool canConfirm = !waitingPeerPlace && (gMode != Mode::Nearby || gLinkPhase == XSLATE_LINK_YOUR_TURN);
  xui_draw_button(m, row2Y, half, btnH, waitingPeerPlace ? "WAITING..." : (canConfirm ? "DEPLOY!" : "WAIT TURN"),
                  canConfirm ? 1 : 0, XSLATE_FONT_UI);
  xui_draw_button(m + half + 10, row2Y, half, btnH, "MENU", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderBattle() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band(gViewingOwn ? "BATTLESHIP - MY FLEET" : "BATTLESHIP - RADAR");

  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  int opp = 1 - gSeat;
  bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN) : (gGame.turn == gSeat);

  char st[72];
  if (gBanner[0]) {
    std::snprintf(st, sizeof(st), "%s   |   SUNK: %d/5", gBanner, bship::sunkCount(gGame.side[opp]));
  } else {
    std::snprintf(st, sizeof(st), "%s   |   ENEMY SUNK: %d/5", yourTurn ? "YOUR SHOT" : "THEIR SHOT",
                  bship::sunkCount(gGame.side[opp]));
  }
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, st, 1);

  GridGeom gg = computeGridGeom(30, 74);
  if (gViewingOwn) {
    drawSideGrid(gg, gGame.side[gSeat], true);
  } else {
    drawSideGrid(gg, gGame.side[opp], false);
  }

  int32_t btnH = 50;
  int32_t btnY = sh - m - btnH;
  int32_t half = (full - 10) / 2;
  xui_draw_button(m, btnY, half, btnH, gViewingOwn ? "VIEW RADAR" : "VIEW MY FLEET", gViewingOwn ? 1 : 0,
                  XSLATE_FONT_TILE);
  xui_draw_button(m + half + 10, btnY, half, btnH, "MENU", 0, XSLATE_FONT_TILE);

  gfx_commit(XSLATE_REFRESH_FAST);
  if (gAiPending) gAiRendered = true;
}

static void renderResult() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  bool won = (bship::winner(gGame) == gSeat);
  char hdr[48];
  if (won) std::snprintf(hdr, sizeof(hdr), "VICTORY!");
  else if (gMode == Mode::Nearby && gPeerName[0]) std::snprintf(hdr, sizeof(hdr), "%s WINS", gPeerName);
  else std::snprintf(hdr, sizeof(hdr), "FLEET LOST");
  gfx_header_band(hdr);

  int opp = 1 - gSeat;
  char sub[64];
  std::snprintf(sub, sizeof(sub), "ENEMY FLEET REVEALED  |  SHOTS: %d", bship::shotsTaken(gGame.side[opp]));
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, sub, 1);

  GridGeom gg = computeGridGeom(28, 126);
  drawSideGrid(gg, gGame.side[opp], true);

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
  gfx_header_band("HOW TO PLAY");
  static const char* kRules =
      "DEPLOY YOUR 5 SHIPS (CARRIER 5, BATTLESHIP 4, CRUISER 3, SUBMARINE 3, DESTROYER 2) ON THE 10X10 GRID.\n\n"
      "TAKE TURNS FIRING AT YOUR OPPONENT'S RADAR GRID. HITS SHOW AS SOLID X CELLS, MISSES AS DOTS.\n\n"
      "SINK ALL 5 ENEMY SHIPS FIRST TO WIN! PLAY NEARBY INTEROPERATES DIRECTLY WITH CROSSPLAY BATTLESHIP.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gSeed = (uint32_t)sys_seed() ^ 0x42534850u;
  if (gSeed == 0) gSeed = 0x9E3779B9u;
  loadStats();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) { sys_leave(); return; }
    if (gMode == Mode::Nearby) xlink_leave();
    else link_stop();
    gAiPending = false;
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;

  if (gScreen == Screen::Battle && gMode == Mode::Solo && gAiPending && gAiRendered) {
    gAiPending = false;
    gAiRendered = false;
    if (!bship::over(gGame) && gGame.turn != gSeat) {
      int cell = bship::chooseShot(gGame.side[gSeat], gSeed);
      if (cell >= 0 && bship::fire(gGame, cell)) {
        updateBannerFromLastShot();
        if (bship::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
        }
        dirty = true;
      }
    }
  }

  if ((gScreen == Screen::Place || gScreen == Screen::Battle || gScreen == Screen::Result) && gMode == Mode::Nearby) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (prev == XSLATE_LINK_SEARCHING &&
          (gLinkPhase == XSLATE_LINK_YOUR_TURN || gLinkPhase == XSLATE_LINK_THEIR_TURN)) {
        gSeat = link_is_first() ? 0 : 1;
        bship::reset(gGame);
        initDraftFleet();
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Place;
      }
      dirty = true;
    }

    bship::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      if (plausibleGame(arriving)) {
        gGame = arriving;
        updateBannerFromLastShot();
        if (bship::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
        } else if (bship::bothPlaced(gGame) && gScreen == Screen::Place) {
          gScreen = Screen::Battle;
        }
        dirty = true;
      }
    }

    int32_t rm = xlink_rematch_poll(&gRematch);
    if (rm == 1) { startRematchInLink(); dirty = true; }
    else if (rm == 2 || rm == 3) { dirty = true; }
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;

    if (gScreen == Screen::Menu) {
      if (ty >= sh - m - 52) { sys_leave(); return; }
      int32_t y = top + 60, rowH = 72, gap = 14;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        if (idx == 0) startMatch(Mode::Solo);
        else if (idx == 1) startMatch(Mode::Nearby);
        else if (idx == 2) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Place) {
      if (gMode == Mode::Nearby &&
          (gLinkPhase == XSLATE_LINK_SEARCHING || gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
        if (ty >= sh - m - 52) { xlink_leave(); gScreen = Screen::Menu; dirty = true; }
      } else {
        int32_t btnH = 48;
        int32_t row2Y = sh - m - btnH;
        int32_t row1Y = row2Y - btnH - 8;
        bool waitingPeerPlace = (gMode == Mode::Nearby && gGame.side[gSeat].placed != 0);
        if (ty >= row2Y) {
          int32_t half = (full - 10) / 2;
          if (tx < m + half) {
            bool canConfirm = !waitingPeerPlace && (gMode != Mode::Nearby || gLinkPhase == XSLATE_LINK_YOUR_TURN);
            if (canConfirm && bship::place(gGame, gSeat, gDraft)) {
              if (gMode == Mode::Solo) {
                bship::Fleet aiFleet{};
                bship::randomFleet(aiFleet, gSeed);
                bship::place(gGame, 1, aiFleet);
                gScreen = Screen::Battle;
              } else {
                link_send(&gGame, (int32_t)sizeof(gGame));
                gLinkPhase = XSLATE_LINK_THEIR_TURN;
                if (bship::bothPlaced(gGame)) gScreen = Screen::Battle;
              }
              dirty = true;
            }
          } else {
            if (gMode == Mode::Nearby) xlink_leave();
            else link_stop();
            gScreen = Screen::Menu;
            dirty = true;
          }
        } else if (!waitingPeerPlace && ty >= row1Y && ty < row2Y) {
          int32_t bw = (full - 16) / 3;
          if (tx < m + bw) {
            gSelectedShip = (gSelectedShip + 1) % bship::kShipCount;
          } else if (tx < m + 2 * bw + 8) {
            bship::Ship cand = gDraft.ships[gSelectedShip];
            cand.horizontal = cand.horizontal ? 0 : 1;
            if (bship::canPlace(gDraft, gSelectedShip, cand)) gDraft.ships[gSelectedShip] = cand;
          } else {
            bship::randomFleet(gDraft, gSeed);
          }
          dirty = true;
        } else if (!waitingPeerPlace) {
          GridGeom gg = computeGridGeom(30, 126);
          if (tx >= gg.gx && tx < gg.gx + gg.sizePx && ty >= gg.gy && ty < gg.gy + gg.sizePx) {
            int c = (tx - gg.gx) / gg.cell;
            int r = (ty - gg.gy) / gg.cell;
            int cell = bship::cellOf(r, c);
            int hitShip = bship::shipAt(gDraft, cell);
            if (hitShip >= 0) {
              gSelectedShip = hitShip;
            } else {
              bship::Ship cand = gDraft.ships[gSelectedShip];
              cand.bow = (uint8_t)cell;
              if (bship::canPlace(gDraft, gSelectedShip, cand)) gDraft.ships[gSelectedShip] = cand;
            }
            dirty = true;
          }
        }
      }
    } else if (gScreen == Screen::Battle) {
      if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
        if (ty >= sh - m - 52) { xlink_leave(); gScreen = Screen::Menu; dirty = true; }
      } else {
        int32_t btnY = sh - m - 50;
        if (ty >= btnY) {
          int32_t half = (full - 10) / 2;
          if (tx < m + half) gViewingOwn = !gViewingOwn;
          else {
            if (gMode == Mode::Nearby) xlink_leave();
            else link_stop();
            gAiPending = false;
            gScreen = Screen::Menu;
          }
          dirty = true;
        } else if (!gViewingOwn) {
          bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN) : (gGame.turn == gSeat);
          if (yourTurn && !bship::over(gGame)) {
            GridGeom gg = computeGridGeom(30, 74);
            if (tx >= gg.gx && tx < gg.gx + gg.sizePx && ty >= gg.gy && ty < gg.gy + gg.sizePx) {
              int c = (tx - gg.gx) / gg.cell;
              int r = (ty - gg.gy) / gg.cell;
              int cell = bship::cellOf(r, c);
              if (bship::fire(gGame, cell)) {
                updateBannerFromLastShot();
                if (gMode == Mode::Nearby) {
                  link_send(&gGame, (int32_t)sizeof(gGame));
                  gLinkPhase = XSLATE_LINK_THEIR_TURN;
                }
                if (bship::over(gGame)) {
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
          startMatch(gMode);
        }
        dirty = true;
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
    case Screen::Place: renderPlace(); break;
    case Screen::Battle: renderBattle(); break;
    case Screen::Result: renderResult(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  if (gMode == Mode::Nearby) xlink_leave();
  else link_stop();
  saveStats();
}

}  // extern "C"
