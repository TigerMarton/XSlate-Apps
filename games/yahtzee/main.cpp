#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_link.h"
#include "../../sdk/xslate_ui.h"
#include "YahtzeeBrain.h"
#include "YahtzeeCore.h"

namespace yz = yahtzee;

static_assert(sizeof(yz::Game) == 40, "yahtzee::Game must be 40 bytes for CrossPlay LinkPlay parity");

namespace {

enum class Screen : uint8_t { Menu, Play, Result, HowTo };
enum class Mode : uint8_t { Solo, PassAndPlay, Nearby };

struct SaveRecord {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
  int32_t draws;
  int32_t highScore;
};

static constexpr uint32_t kSaveMagic = 0x595A5632u;  // "YZV2"

static const char* kCatShort[yz::kCategories] = {
    "ONES", "TWOS", "THREES", "FOURS", "FIVES", "SIXES",
    "3 OF A KIND", "4 OF A KIND", "FULL HOUSE", "SM STRAIGHT", "LG STRAIGHT", "YAHTZEE", "CHANCE",
};

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static yz::Game gGame{};
static int gSeat = 0;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;

static int gLinkPhase = XSLATE_LINK_OFF;
static char gPeerName[24] = "";
static XSlateRematch gRematch = {0, 0, 0};

static uint32_t gSeed = 0x59414854u;
static SaveRecord gSave = {kSaveMagic, 0, 0, 0, 0};

static void saveStats() { fs_write("yahtzee_v2.sav", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveRecord tmp{};
  if (fs_read("yahtzee_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
  }
}

static void recordResult() {
  if (gResultRecorded || !yz::over(gGame)) return;
  gResultRecorded = true;
  if (gMode != Mode::PassAndPlay) {
    int my = yz::total(gGame.card[gSeat]);
    int th = yz::total(gGame.card[1 - gSeat]);
    if (my > gSave.highScore) gSave.highScore = my;
    if (my > th) gSave.wins++;
    else if (my < th) gSave.losses++;
    else gSave.draws++;
    saveStats();
  }
}

static void startRematchInLink() {
  gSeat = link_is_first() ? 0 : 1;
  gResultRecorded = false;
  xlink_rematch_reset(&gRematch);
  yz::nextRandom(gSeed);
  yz::start(gGame, gSeed);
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
  yz::nextRandom(gSeed);
  yz::start(gGame, gSeed);
  if (mode == Mode::Nearby) {
    if (link_start(XSLATE_GAME_ID_YAHTZEE)) {
      gLinkPhase = XSLATE_LINK_SEARCHING;
    }
  }
  gScreen = Screen::Play;
}

static void playAiTurn() {
  if (yz::over(gGame) || gGame.turn == gSeat) return;
  const int aiSeat = gGame.turn;
  yz::roll(gGame);
  for (int r = 0; r < 2; ++r) {
    uint8_t hold = yz::chooseHold(gGame.card[aiSeat], gGame.die);
    gGame.held = hold;
    if (hold == 0x1Fu) break;
    yz::roll(gGame);
  }
  yz::Category box = yz::chooseBox(gGame.card[aiSeat], gGame.die);
  yz::take(gGame, box);
}

static void drawDie(int32_t x, int32_t y, int32_t size, uint8_t val, bool held) {
  if (held) {
    gfx_fill_rounded_rect(x, y, size, size, 8, 1);
  } else {
    gfx_fill_rounded_rect(x, y, size, size, 8, 0);
    gfx_rounded_rect(x, y, size, size, 8, 3, 1);
  }
  if (val < 1 || val > 6) return;
  int32_t ink = held ? 0 : 1;
  int32_t r = std::max<int32_t>(3, size / 11);
  int32_t c1 = x + size / 4, c2 = x + size / 2, c3 = x + (size * 3) / 4;
  int32_t r1 = y + size / 4, r2 = y + size / 2, r3 = y + (size * 3) / 4;
  auto pip = [&](int32_t px, int32_t py) { gfx_fill_circle(px, py, r, ink); };
  if (val == 1) { pip(c2, r2); }
  else if (val == 2) { pip(c1, r1); pip(c3, r3); }
  else if (val == 3) { pip(c1, r1); pip(c2, r2); pip(c3, r3); }
  else if (val == 4) { pip(c1, r1); pip(c3, r1); pip(c1, r3); pip(c3, r3); }
  else if (val == 5) { pip(c1, r1); pip(c3, r1); pip(c2, r2); pip(c1, r3); pip(c3, r3); }
  else { pip(c1, r1); pip(c3, r1); pip(c1, r2); pip(c3, r2); pip(c1, r3); pip(c3, r3); }
}

// ---- Screens ----

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("YAHTZEE");

  char rec[64];
  std::snprintf(rec, sizeof(rec), "W:%d  L:%d  D:%d  |  HIGH: %d", (int)gSave.wins, (int)gSave.losses,
                (int)gSave.draws, (int)gSave.highScore);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, rec, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  int32_t rowH = 68, gap = 14, y = top + 56;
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
  gfx_header_band(gMode == Mode::Nearby ? "YAHTZEE - NEARBY"
                                        : (gMode == Mode::PassAndPlay ? "YAHTZEE - 2P" : "YAHTZEE"));

  if (gMode == Mode::Nearby && gLinkPhase == XSLATE_LINK_SEARCHING) {
    xui_draw_link_searching("YAHTZEE");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }
  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  int activeSeat = (gMode == Mode::PassAndPlay) ? (int)gGame.turn : gSeat;
  int otherSeat = 1 - activeSeat;
  bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN)
                  : (gMode == Mode::PassAndPlay ? true : (gGame.turn == gSeat));

  // Score summary bar
  char scBar[72];
  const char* oppName = (gMode == Mode::PassAndPlay) ? (activeSeat == 0 ? "P2" : "P1")
                        : (gMode == Mode::Nearby && gPeerName[0] ? gPeerName : "THEM");
  std::snprintf(scBar, sizeof(scBar), "%s: %d (UP %d/63)  |  %s: %d",
                gMode == Mode::PassAndPlay ? (activeSeat == 0 ? "P1" : "P2") : "YOU",
                yz::total(gGame.card[activeSeat]), yz::upperTotal(gGame.card[activeSeat]),
                oppName, yz::total(gGame.card[otherSeat]));
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 2, full, 22, scBar, 1);

  // 5 Dice strip
  int32_t dieGap = 8;
  int32_t dieSz = std::min<int32_t>(70, (full - 4 * dieGap) / 5);
  int32_t diceW = dieSz * 5 + 4 * dieGap;
  int32_t dx0 = (sw - diceW) / 2;
  int32_t dy0 = top + 28;
  for (int i = 0; i < yz::kDice; ++i) {
    int32_t x = dx0 + i * (dieSz + dieGap);
    bool held = (gGame.rollsUsed > 0) && ((gGame.held & (1u << i)) != 0);
    if (gGame.rollsUsed == 0) {
      xui_fill_dither(x, dy0, dieSz, dieSz, 0);
      gfx_rounded_rect(x, dy0, dieSz, dieSz, 8, 2, 1);
      xui_draw_fitted_centered(XSLATE_FONT_UI, x, dy0, dieSz, dieSz, "?", 1);
    } else {
      drawDie(x, dy0, dieSz, gGame.die[i], held);
    }
  }

  // 2-column scorecard (Left: Upper 0..5 + Bonus; Right: Lower 6..12)
  int32_t cardTop = dy0 + dieSz + 12;
  int32_t btnH = 50;
  int32_t btnY = sh - m - btnH;
  int32_t cardH = btnY - cardTop - 10;
  int32_t rowH = std::min<int32_t>(52, cardH / 7);
  int32_t colGap = 10;
  int32_t colW = (full - colGap) / 2;

  for (int idx = 0; idx < yz::kCategories; ++idx) {
    bool leftCol = (idx < 6);
    int r = leftCol ? idx : (idx - 6);
    int32_t cx = leftCol ? m : (m + colW + colGap);
    int32_t cy = cardTop + r * rowH;
    int32_t bh = rowH - 5;

    auto cat = (yz::Category)idx;
    bool isScored = yz::scored(gGame.card[activeSeat], cat);
    bool canTake = yourTurn && gGame.rollsUsed > 0 && yz::canScore(gGame.card[activeSeat], gGame.die, cat);

    if (isScored) {
      xui_fill_dither(cx, cy, colW, bh, 0);
      gfx_rect(cx, cy, colW, bh, 1, 1);
    } else {
      gfx_rect(cx, cy, colW, bh, canTake ? 2 : 1, 1);
    }

    char valStr[12];
    if (isScored) {
      std::snprintf(valStr, sizeof(valStr), "%d", (int)gGame.card[activeSeat].box[idx]);
    } else if (canTake) {
      std::snprintf(valStr, sizeof(valStr), "+%d", yz::scoreFor(gGame.card[activeSeat], gGame.die, cat));
    } else {
      std::snprintf(valStr, sizeof(valStr), "-");
    }

    char rowLbl[32];
    std::snprintf(rowLbl, sizeof(rowLbl), "%s  %s", kCatShort[idx], valStr);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx + 4, cy, colW - 8, bh, rowLbl, 1);
  }

  // Row 6 of Left Column: Upper Bonus + Yahtzee Bonus summary
  {
    int32_t cx = m;
    int32_t cy = cardTop + 6 * rowH;
    int32_t bh = rowH - 5;
    gfx_rect(cx, cy, colW, bh, 1, 1);
    char bLbl[32];
    int bEarned = yz::bonusEarned(gGame.card[activeSeat]);
    int yb = gGame.card[activeSeat].yahtzeeBonuses * yz::kYahtzeeBonus;
    if (yb > 0) std::snprintf(bLbl, sizeof(bLbl), "BONUS +%d  YB +%d", bEarned, yb);
    else std::snprintf(bLbl, sizeof(bLbl), bEarned > 0 ? "UPPER BONUS: +35" : "UP BONUS: %d/63",
                       yz::upperTotal(gGame.card[activeSeat]));
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx + 4, cy, colW - 8, bh, bLbl, 1);
  }

  // Bottom controls: [ROLL (N LEFT)] [MENU]
  int32_t menuW = 104;
  int32_t rollW = full - menuW - 10;
  char rollLbl[40];
  if (!yourTurn) {
    std::snprintf(rollLbl, sizeof(rollLbl), gMode == Mode::Nearby ? "THEIR TURN..." : "AI TURN...");
  } else if (gGame.rollsUsed == 0) {
    std::snprintf(rollLbl, sizeof(rollLbl), "ROLL DICE (3 LEFT)");
  } else if (gGame.rollsUsed < yz::kRollsPerTurn) {
    std::snprintf(rollLbl, sizeof(rollLbl), "ROLL AGAIN (%d LEFT)", yz::kRollsPerTurn - gGame.rollsUsed);
  } else {
    std::snprintf(rollLbl, sizeof(rollLbl), "PICK A BOX TO SCORE");
  }
  bool rollActive = yourTurn && yz::canRoll(gGame);
  xui_draw_button(m, btnY, rollW, btnH, rollLbl, rollActive ? 1 : 0, XSLATE_FONT_UI);
  xui_draw_button(m + rollW + 10, btnY, menuW, btnH, "MENU", 0, XSLATE_FONT_TILE);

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
  int my = yz::total(gGame.card[gSeat]);
  int th = yz::total(gGame.card[1 - gSeat]);
  char hdr[48];
  if (my == th) std::snprintf(hdr, sizeof(hdr), "A DRAW (%d)", my);
  else if (gMode == Mode::PassAndPlay) std::snprintf(hdr, sizeof(hdr), my > th ? "P1 WINS!" : "P2 WINS!");
  else if (my > th) std::snprintf(hdr, sizeof(hdr), "YOU WIN!");
  else if (gMode == Mode::Nearby && gPeerName[0]) std::snprintf(hdr, sizeof(hdr), "%s WINS", gPeerName);
  else std::snprintf(hdr, sizeof(hdr), "THEY WIN");
  gfx_header_band(hdr);

  int32_t btnH = 50;
  int32_t doneY = sh - m - btnH;
  int32_t againY = doneY - btnH - 10;

  gfx_rect(m, top + 36, full, 240, 3, 1);
  char body[160];
  std::snprintf(body, sizeof(body), "%s: %d  (UPPER %d, BONUS +%d)\n\n%s: %d  (UPPER %d, BONUS +%d)",
                gMode == Mode::PassAndPlay ? "PLAYER 1" : "YOU", my, yz::upperTotal(gGame.card[gSeat]),
                yz::bonusEarned(gGame.card[gSeat]),
                gMode == Mode::PassAndPlay ? "PLAYER 2" : (gMode == Mode::Nearby && gPeerName[0] ? gPeerName : "OPPONENT"),
                th, yz::upperTotal(gGame.card[1 - gSeat]), yz::bonusEarned(gGame.card[1 - gSeat]));
  xui_draw_wrapped(XSLATE_FONT_UI, m + 16, top + 52, full - 32, 208, body, 1, 1);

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
  gfx_header_band("HOW TO PLAY YAHTZEE");
  static const char* kRules =
      "ROLL UP TO 3 TIMES PER TURN. TAP ANY DIE TO HOLD IT (SHOWN INVERTED) BEFORE ROLLING AGAIN.\n\n"
      "TAP ANY OPEN CATEGORY BOX TO SCORE YOUR CURRENT DICE. SCORE 63+ IN THE UPPER SECTION FOR A +35 BONUS.\n\n"
      "FULL HASBRO RULES INCLUDING +100 YAHTZEE BONUSES AND JOKER SCORING. PLAY NEARBY INTEROPERATES WITH CROSSPLAY YAHTZEE.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gSeed = (uint32_t)sys_seed() ^ 0x59414854u;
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

  if (gScreen == Screen::Play && gMode == Mode::Solo && gAiPending && gAiRendered) {
    gAiPending = false;
    gAiRendered = false;
    playAiTurn();
    if (yz::over(gGame)) {
      recordResult();
      gScreen = Screen::Result;
    }
    dirty = true;
  }

  if ((gScreen == Screen::Play || gScreen == Screen::Result) && gMode == Mode::Nearby) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (prev == XSLATE_LINK_SEARCHING &&
          (gLinkPhase == XSLATE_LINK_YOUR_TURN || gLinkPhase == XSLATE_LINK_THEIR_TURN)) {
        gSeat = link_is_first() ? 0 : 1;
        gResultRecorded = false;
        yz::nextRandom(gSeed);
        yz::start(gGame, gSeed);
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Play;
      }
      dirty = true;
    }

    yz::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      if (yz::plausible(arriving)) {
        gGame = arriving;
        if (yz::over(gGame)) {
          recordResult();
          gScreen = Screen::Result;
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
      if (gMode == Mode::Nearby &&
          (gLinkPhase == XSLATE_LINK_SEARCHING || gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
        if (ty >= sh - m - 52) { xlink_leave(); gScreen = Screen::Menu; dirty = true; }
      } else {
        int32_t btnH = 50, btnY = sh - m - btnH;
        int32_t menuW = 104, rollW = full - menuW - 10;
        bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN)
                        : (gMode == Mode::PassAndPlay ? true : (gGame.turn == gSeat));
        if (ty >= btnY) {
          if (tx >= m + rollW + 10) {
            if (gMode == Mode::Nearby) xlink_leave();
            else link_stop();
            gAiPending = false;
            gScreen = Screen::Menu;
          } else if (yourTurn && yz::canRoll(gGame)) {
            yz::roll(gGame);
          }
          dirty = true;
        } else if (yourTurn) {
          int32_t dieGap = 8;
          int32_t dieSz = std::min<int32_t>(70, (full - 4 * dieGap) / 5);
          int32_t diceW = dieSz * 5 + 4 * dieGap;
          int32_t dx0 = (sw - diceW) / 2;
          int32_t dy0 = top + 28;
          if (ty >= dy0 && ty < dy0 + dieSz && tx >= dx0 && tx < dx0 + diceW) {
            int i = (tx - dx0) / (dieSz + dieGap);
            if (i >= 0 && i < yz::kDice && yz::toggleHold(gGame, i)) dirty = true;
          } else if (gGame.rollsUsed > 0) {
            int32_t cardTop = dy0 + dieSz + 12;
            int32_t cardH = btnY - cardTop - 10;
            int32_t rowH = std::min<int32_t>(52, cardH / 7);
            int32_t colGap = 10, colW = (full - colGap) / 2;
            if (ty >= cardTop && ty < cardTop + 7 * rowH && tx >= m && tx < m + full) {
              int r = (ty - cardTop) / rowH;
              bool leftCol = (tx < m + colW);
              int catIdx = leftCol ? (r < 6 ? r : -1) : (6 + r);
              if (catIdx >= 0 && catIdx < yz::kCategories) {
                if (yz::take(gGame, (yz::Category)catIdx)) {
                  if (gMode == Mode::Nearby) {
                    link_send(&gGame, (int32_t)sizeof(gGame));
                    gLinkPhase = XSLATE_LINK_THEIR_TURN;
                  }
                  if (yz::over(gGame)) {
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
