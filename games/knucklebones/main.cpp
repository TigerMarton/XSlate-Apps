#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_link.h"
#include "../../sdk/xslate_ui.h"
#include "KnucklebonesBrain.h"
#include "KnucklebonesCore.h"

namespace kb = knucklebones;

static_assert(sizeof(kb::Game) == 24, "knucklebones::Game must be 24 bytes for CrossPlay LinkPlay parity");

namespace {

enum class Screen : uint8_t { Menu, Play, Result, HowTo };
enum class Mode : uint8_t { Solo, PassAndPlay, Nearby };

struct SaveRecord {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
  int32_t draws;
  int32_t bestScore;
};

static constexpr uint32_t kSaveMagic = 0x4B425632u;  // "KBV2"

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static kb::Game gGame{};
static int gSeat = 0;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;

static int gLinkPhase = XSLATE_LINK_OFF;
static char gPeerName[24] = "";
static XSlateRematch gRematch = {0, 0, 0};

static uint32_t gSeed = 0x4B4E5543u;
static SaveRecord gSave = {kSaveMagic, 0, 0, 0, 0};

static void saveStats() { fs_write("kb_v2.sav", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveRecord tmp{};
  if (fs_read("kb_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
  }
}

static void recordResult() {
  if (gResultRecorded || !kb::over(gGame)) return;
  gResultRecorded = true;
  if (gMode != Mode::PassAndPlay) {
    int myScore = kb::score(gGame.grid[gSeat]);
    if (myScore > gSave.bestScore) gSave.bestScore = myScore;
    int w = kb::winner(gGame);
    if (w < 0) gSave.draws++;
    else if (w == gSeat) gSave.wins++;
    else gSave.losses++;
    saveStats();
  }
}

static void startRematchInLink() {
  gSeat = link_is_first() ? 0 : 1;
  gResultRecorded = false;
  xlink_rematch_reset(&gRematch);
  std::memset(&gGame, 0, sizeof(gGame));
  if (gSeat == 0) {
    kb::nextRandom(gSeed);
    kb::start(gGame, gSeed);
  }
  gScreen = Screen::Play;
}

static void startMatch(Mode mode) {
  if (gMode == Mode::Nearby) xlink_leave();
  else link_stop();
  gMode = mode;
  gSeat = 0;
  gResultRecorded = false;
  gAiPending = false;
  gAiRendered = false;
  gLinkPhase = XSLATE_LINK_OFF;
  gPeerName[0] = '\0';
  xlink_rematch_reset(&gRematch);
  std::memset(&gGame, 0, sizeof(gGame));
  if (mode == Mode::Nearby) {
    if (link_start(XSLATE_GAME_ID_KNUCKLEBONES)) {
      gLinkPhase = XSLATE_LINK_SEARCHING;
    }
  } else {
    kb::nextRandom(gSeed);
    kb::start(gGame, gSeed);
  }
  gScreen = Screen::Play;
}

// Draw a crisp e-ink die face (1..6 pips). Inverted when part of a 2x/3x multiplier combo!
static void drawDie(int32_t x, int32_t y, int32_t size, uint8_t val, bool inv) {
  if (val < 1 || val > 6) return;
  if (inv) {
    gfx_fill_rounded_rect(x, y, size, size, 8, 1);
  } else {
    gfx_fill_rounded_rect(x, y, size, size, 8, 0);
    gfx_rounded_rect(x, y, size, size, 8, 3, 1);
  }
  int32_t ink = inv ? 0 : 1;
  int32_t r = std::max<int32_t>(3, size / 11);
  int32_t c1 = x + size / 4;
  int32_t c2 = x + size / 2;
  int32_t c3 = x + (size * 3) / 4;
  int32_t r1 = y + size / 4;
  int32_t r2 = y + size / 2;
  int32_t r3 = y + (size * 3) / 4;

  auto pip = [&](int32_t px, int32_t py) { gfx_fill_circle(px, py, r, ink); };
  if (val == 1) {
    pip(c2, r2);
  } else if (val == 2) {
    pip(c1, r1); pip(c3, r3);
  } else if (val == 3) {
    pip(c1, r1); pip(c2, r2); pip(c3, r3);
  } else if (val == 4) {
    pip(c1, r1); pip(c3, r1); pip(c1, r3); pip(c3, r3);
  } else if (val == 5) {
    pip(c1, r1); pip(c3, r1); pip(c2, r2); pip(c1, r3); pip(c3, r3);
  } else {
    pip(c1, r1); pip(c3, r1); pip(c1, r2); pip(c3, r2); pip(c1, r3); pip(c3, r3);
  }
}

static int countInColumn(const kb::Grid& grid, int col, uint8_t val) {
  int n = 0;
  for (int r = 0; r < kb::kRows; ++r)
    if (grid.cell[col][r] == val) ++n;
  return n;
}

struct Layout {
  int32_t colW;
  int32_t colGap;
  int32_t gridX;
  int32_t gridW;
  int32_t cellH;
  int32_t topGridY;
  int32_t midY;
  int32_t midH;
  int32_t botGridY;
};

static Layout computeLayout(bool isResult) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  Layout l{};
  l.colGap = 12;
  l.gridW = std::min<int32_t>(full, 360);
  l.colW = (l.gridW - 2 * l.colGap) / 3;
  l.gridX = (sw - l.gridW) / 2;

  int32_t bottomReserve = isResult ? 132 : 76;
  int32_t availH = sh - m - bottomReserve - (top + 28);
  l.midH = isResult ? 54 : 84;
  l.cellH = std::min<int32_t>(68, (availH - l.midH - 56) / 6);
  if (l.cellH < 44) l.cellH = 44;

  int32_t trayH = l.cellH * 3;
  int32_t totalH = trayH * 2 + l.midH + 44;
  l.topGridY = top + 28 + std::max<int32_t>(0, (availH - totalH) / 2);
  l.midY = l.topGridY + trayH + 22;
  l.botGridY = l.midY + l.midH + 22;
  return l;
}

static void drawTray(const Layout& l, int32_t trayY, const kb::Grid& grid, bool topSide, bool highlightOpen) {
  int32_t trayH = l.cellH * 3;
  int32_t dieSz = std::min(l.colW - 14, l.cellH - 8);
  for (int c = 0; c < kb::kColumns; ++c) {
    int32_t cx = l.gridX + c * (l.colW + l.colGap);
    bool open = kb::columnHasRoom(grid, c);
    xui_fill_dither(cx, trayY, l.colW, trayH, 0);
    gfx_rect(cx, trayY, l.colW, trayH, (highlightOpen && open) ? 3 : 2, 1);

    for (int r = 0; r < kb::kRows; ++r) {
      // Top tray stacks downward toward center (row 0 at bottom of top tray);
      // Bottom tray stacks upward from center (row 0 at top of bottom tray).
      int drawR = topSide ? (kb::kRows - 1 - r) : r;
      int32_t dx = cx + (l.colW - dieSz) / 2;
      int32_t dy = trayY + drawR * l.cellH + (l.cellH - dieSz) / 2;
      uint8_t v = grid.cell[c][r];
      if (v != kb::kEmpty) {
        bool combo = countInColumn(grid, c, v) >= 2;
        drawDie(dx, dy, dieSz, v, combo);
      } else {
        gfx_fill_rounded_rect(dx + 6, dy + 6, dieSz - 12, dieSz - 12, 4, 0);
      }
    }

    // Column score badge just outside the tray toward the middle
    char sc[8];
    std::snprintf(sc, sizeof(sc), "%d", kb::columnScore(grid, c));
    int32_t sy = topSide ? (trayY + trayH + 2) : (trayY - 20);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx, sy, l.colW, 18, sc, 1);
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
  gfx_header_band("KNUCKLEBONES");

  char rec[64];
  std::snprintf(rec, sizeof(rec), "W:%d  L:%d  D:%d  |  BEST: %d", (int)gSave.wins, (int)gSave.losses,
                (int)gSave.draws, (int)gSave.bestScore);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, rec, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  int32_t rowH = 68;
  int32_t gap = 14;
  int32_t y = top + 56;
  xui_draw_button(m, y, full, rowH, "PLAY VS AI", 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PLAY NEARBY", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PASS & PLAY (2P)", 0, XSLATE_FONT_UI);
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
  gfx_header_band(gMode == Mode::Nearby ? "KNUCKLEBONES - NEARBY"
                                        : (gMode == Mode::PassAndPlay ? "KNUCKLEBONES - 2P" : "KNUCKLEBONES"));

  if (gMode == Mode::Nearby && gLinkPhase == XSLATE_LINK_SEARCHING) {
    xui_draw_link_searching("KNUCKLEBONES");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }
  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  int botSeat = (gMode == Mode::PassAndPlay) ? 0 : gSeat;
  int topSeat = 1 - botSeat;

  char topHdr[64];
  const char* topName = (gMode == Mode::PassAndPlay) ? "P2" : (gMode == Mode::Nearby && gPeerName[0] ? gPeerName : "THEM");
  std::snprintf(topHdr, sizeof(topHdr), "%s: %d    |    %s: %d", topName, kb::score(gGame.grid[topSeat]),
                gMode == Mode::PassAndPlay ? "P1" : "YOU", kb::score(gGame.grid[botSeat]));
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 2, full, 22, topHdr, 1);

  Layout l = computeLayout(false);
  bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN)
                  : (gMode == Mode::PassAndPlay ? true : (gGame.turn == gSeat));

  drawTray(l, l.topGridY, gGame.grid[topSeat], true, gMode == Mode::PassAndPlay && gGame.turn == topSeat);
  drawTray(l, l.botGridY, gGame.grid[botSeat], false,
           (gMode == Mode::PassAndPlay && gGame.turn == botSeat) || (gMode != Mode::PassAndPlay && yourTurn));

  // Center band: active rolled die + turn label
  int32_t dieSz = std::min<int32_t>(58, l.midH - 12);
  int32_t dieX = (sw - dieSz) / 2;
  int32_t dieY = l.midY + (l.midH - dieSz) / 2;
  if (gGame.die >= 1 && gGame.die <= 6) {
    drawDie(dieX, dieY, dieSz, gGame.die, false);
  } else {
    gfx_rounded_rect(dieX, dieY, dieSz, dieSz, 8, 2, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, dieX, dieY, dieSz, dieSz, "...", 1);
  }

  int32_t pillH = 50;
  int32_t pillY = sh - m - pillH;
  int32_t menuW = 104;
  int32_t capW = full - menuW - 10;
  char status[64];
  if (gMode == Mode::PassAndPlay) {
    std::snprintf(status, sizeof(status), gGame.turn == 0 ? "P1: TAP BOTTOM COLUMN" : "P2: TAP TOP COLUMN");
  } else if (yourTurn) {
    std::snprintf(status, sizeof(status), "YOUR ROLL: TAP A COLUMN");
  } else if (gMode == Mode::Nearby && gPeerName[0]) {
    std::snprintf(status, sizeof(status), "WAITING ON %s...", gPeerName);
  } else {
    std::snprintf(status, sizeof(status), "THEIR TURN...");
  }
  xui_draw_button(m, pillY, capW, pillH, status, yourTurn ? 1 : 0, XSLATE_FONT_UI);
  xui_draw_button(m + capW + 10, pillY, menuW, pillH, "MENU", 0, XSLATE_FONT_TILE);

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
  int w = kb::winner(gGame);
  char hdr[48];
  if (w < 0) std::snprintf(hdr, sizeof(hdr), "A DRAW");
  else if (gMode == Mode::PassAndPlay) std::snprintf(hdr, sizeof(hdr), w == 0 ? "P1 WINS" : "P2 WINS");
  else if (w == gSeat) std::snprintf(hdr, sizeof(hdr), "YOU WIN");
  else if (gMode == Mode::Nearby && gPeerName[0]) std::snprintf(hdr, sizeof(hdr), "%s WINS", gPeerName);
  else std::snprintf(hdr, sizeof(hdr), "THEY WIN");
  gfx_header_band(hdr);

  int botSeat = (gMode == Mode::PassAndPlay) ? 0 : gSeat;
  int topSeat = 1 - botSeat;
  char scLine[64];
  std::snprintf(scLine, sizeof(scLine), "FINAL SCORE: %d  VS  %d", kb::score(gGame.grid[botSeat]),
                kb::score(gGame.grid[topSeat]));
  xui_draw_fitted_centered(XSLATE_FONT_UI, m, top + 2, full, 24, scLine, 1);

  Layout l = computeLayout(true);
  drawTray(l, l.topGridY, gGame.grid[topSeat], true, false);
  drawTray(l, l.botGridY, gGame.grid[botSeat], false, false);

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
      "PLACE YOUR ROLLED DIE INTO ONE OF YOUR THREE COLUMNS.\n\n"
      "MATCHING DICE IN THE SAME COLUMN MULTIPLY THEIR VALUE (2X FOR A PAIR, 3X FOR TRIPS — SHOWN INVERTED).\n\n"
      "PLACING A DIE DESTROYS ALL MATCHING DICE IN YOUR OPPONENT'S OPPOSITE COLUMN.\n\n"
      "THE GAME ENDS AS SOON AS EITHER 3X3 GRID FILLS UP. HIGHEST SCORE WINS!";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gSeed = (uint32_t)sys_seed() ^ 0x4B4E5543u;
  if (gSeed == 0) gSeed = 0x9E3779B9u;
  loadStats();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) {
      sys_leave();
      return;
    }
    if (gMode == Mode::Nearby) xlink_leave();
    else link_stop();
    gAiPending = false;
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;

  if (gScreen == Screen::Play && gMode == Mode::Solo && gAiPending && gAiRendered) {
    gAiPending = false;
    gAiRendered = false;
    if (!kb::over(gGame) && gGame.turn != gSeat) {
      int col = kb::chooseColumn(gGame);
      if (col >= 0 && kb::place(gGame, col)) {
        if (kb::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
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
        gSeat = link_is_first() ? 0 : 1;
        gResultRecorded = false;
        std::memset(&gGame, 0, sizeof(gGame));
        if (gSeat == 0) {
          kb::nextRandom(gSeed);
          kb::start(gGame, gSeed);
        }
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Play;
      }
      dirty = true;
    }

    kb::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      if (kb::plausible(arriving)) {
        gGame = arriving;
        if (kb::over(gGame)) {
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
      if (ty >= sh - m - 52) {
        sys_leave();
        return;
      }
      int32_t y = top + 56, rowH = 68, gap = 14;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        if (idx == 0) startMatch(Mode::Solo);
        else if (idx == 1) startMatch(Mode::Nearby);
        else if (idx == 2) startMatch(Mode::PassAndPlay);
        else if (idx == 3) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t pillH = 50;
      int32_t pillY = sh - m - pillH;
      if (gMode == Mode::Nearby &&
          (gLinkPhase == XSLATE_LINK_SEARCHING || gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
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
          else link_stop();
          gAiPending = false;
          gScreen = Screen::Menu;
          dirty = true;
        }
      } else {
        Layout l = computeLayout(false);
        int32_t trayH = l.cellH * 3;
        bool inTop = (ty >= l.topGridY && ty < l.topGridY + trayH);
        bool inBot = (ty >= l.botGridY && ty < l.botGridY + trayH);
        bool validTap = false;
        if (gMode == Mode::PassAndPlay) {
          validTap = (gGame.turn == 0 && inBot) || (gGame.turn == 1 && inTop);
        } else if (gMode == Mode::Nearby) {
          validTap = (gLinkPhase == XSLATE_LINK_YOUR_TURN) && inBot;
        } else {
          validTap = (gGame.turn == gSeat) && inBot;
        }
        if (validTap && tx >= l.gridX && tx < l.gridX + l.gridW) {
          int col = (tx - l.gridX) / (l.colW + l.colGap);
          if (col >= 0 && col < kb::kColumns && kb::place(gGame, col)) {
            if (gMode == Mode::Nearby) {
              link_send(&gGame, (int32_t)sizeof(gGame));
              gLinkPhase = XSLATE_LINK_THEIR_TURN;
            }
            if (kb::over(gGame)) {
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
  saveStats();
}

}  // extern "C"
