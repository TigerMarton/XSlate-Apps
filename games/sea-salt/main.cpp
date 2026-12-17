#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_link.h"
#include "../../sdk/xslate_ui.h"
#include "SeaSaltBrain.h"
#include "SeaSaltCards.h"
#include "SeaSaltCore.h"
#include "SeaSaltLink.h"

namespace ss = seasalt;

namespace {

enum class Screen : uint8_t { Menu, Play, RoundEnd, Result, HowTo };
enum class Mode : uint8_t { Solo, Nearby };

struct SaveRecord {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
  uint8_t skill;  // 0=Beachcomber, 1=Navigator
  uint8_t pad[3];
};

static constexpr uint32_t kSaveMagic = 0x53535632u;  // "SSV2"

static const char* const kKindNames[ss::kKindCount] = {
    "CRAB", "BOAT", "FISH", "SWIMMER", "SHARK", "SHELL", "OCTOPUS", "PENGUIN", "SAILOR", "CAPTAIN", "LIGHTHS", "SHOAL",
    "COLONY", "MERMAID",
};

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static ss::Game gGame{};
static int gSeat = 0;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;
static char gNotice[80] = "";

static int gLinkPhase = XSLATE_LINK_OFF;
static char gPeerName[24] = "";
static XSlateRematch gRematch = {0, 0, 0};

static uint32_t gRng = 0x53454153u;
static SaveRecord gSave = {kSaveMagic, 0, 0, 1, {0, 0, 0}};

static uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  gRng = x ? x : 0x9E3779B9u;
  return gRng;
}

static void saveStats() { fs_write("seasalt_v2.sav", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveRecord tmp{};
  if (fs_read("seasalt_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
    if (gSave.skill > 1) gSave.skill = 1;
  }
}

static const char* cardLabel(uint8_t card) {
  if (card >= ss::kCards) return "EMPTY";
  int k = (int)ss::kindOf(card);
  return (k >= 0 && k < ss::kKindCount) ? kKindNames[k] : "?";
}

static void recordResult() {
  if (gResultRecorded || gGame.currentPhase() != ss::Phase::GameOver) return;
  gResultRecorded = true;
  if (gGame.matchWinner() == gSeat) gSave.wins++;
  else gSave.losses++;
  saveStats();
}

static void syncScreenFromPhase() {
  auto ph = gGame.currentPhase();
  if (ph == ss::Phase::GameOver) {
    recordResult();
    gScreen = Screen::Result;
  } else if (ph == ss::Phase::RoundOver) {
    gScreen = Screen::RoundEnd;
  } else {
    gScreen = Screen::Play;
  }
}

static void maybeSendLinkAfterTurn() {
  if (gMode != Mode::Nearby) return;
  // Send once our turn completes (turn switched or round/game ended)
  if (gGame.turn != (uint8_t)gSeat || gGame.currentPhase() == ss::Phase::RoundOver ||
      gGame.currentPhase() == ss::Phase::GameOver) {
    link_send(&gGame, (int32_t)sizeof(gGame));
    gLinkPhase = XSLATE_LINK_THEIR_TURN;
  }
}

static bool playDuoByKind(ss::Kind kind) {
  ss::Place h = ss::handOf(gGame.turn);
  uint8_t a = ss::kNoCard, b = ss::kNoCard;
  if (kind == ss::Kind::Swimmer) {
    for (uint8_t c = 0; c < ss::kCards; ++c) {
      if (gGame.place[c] != (uint8_t)h) continue;
      if (ss::kindOf(c) == ss::Kind::Swimmer && a == ss::kNoCard) a = c;
      else if (ss::kindOf(c) == ss::Kind::Shark && b == ss::kNoCard) b = c;
    }
  } else {
    for (uint8_t c = 0; c < ss::kCards; ++c) {
      if (gGame.place[c] != (uint8_t)h || ss::kindOf(c) != kind) continue;
      if (a == ss::kNoCard) a = c;
      else if (b == ss::kNoCard) { b = c; break; }
    }
  }
  if (a == ss::kNoCard || b == ss::kNoCard) return false;
  return gGame.playDuo(a, b);
}

static void runAiTurn() {
  int guard = 0;
  while (guard++ < 24 &&
         (gGame.currentPhase() == ss::Phase::Playing || gGame.currentPhase() == ss::Phase::LastChance) &&
         gGame.turn != (uint8_t)gSeat) {
    ss::Observation obs = ss::observe(gGame, 1 - gSeat);
    ss::Decision d = ss::decide(obs, (ss::Skill)gSave.skill, gRng);
    switch (d.act) {
      case ss::Decision::Act::TakeDeck: gGame.takeFromDeck(); break;
      case ss::Decision::Act::TakePile: gGame.takeFromPile(d.a); break;
      case ss::Decision::Act::Keep: gGame.keepDrawn(d.a); break;
      case ss::Decision::Act::DiscardTo: gGame.discardTo(d.a); break;
      case ss::Decision::Act::LayDuo: playDuoByKind(d.kind); break;
      case ss::Decision::Act::EndTurn: gGame.endTurn(); break;
      case ss::Decision::Act::Stop: gGame.endRound(false); break;
      case ss::Decision::Act::LastChance: gGame.endRound(true); break;
      case ss::Decision::Act::DigPile: gGame.chooseCrabPile(d.a); break;
      case ss::Decision::Act::DigCard: gGame.takeCrabCard(d.a); break;
    }
  }
}

static void startRematchInLink() {
  gSeat = link_is_first() ? 0 : 1;
  gResultRecorded = false;
  gNotice[0] = '\0';
  xlink_rematch_reset(&gRematch);
  gGame.newGame(rngNext(), 0);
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
  gNotice[0] = '\0';
  gLinkPhase = XSLATE_LINK_OFF;
  gPeerName[0] = '\0';
  xlink_rematch_reset(&gRematch);
  gGame.newGame(rngNext(), 0);
  if (mode == Mode::Nearby) {
    if (link_start(XSLATE_GAME_ID_SEA_SALT)) gLinkPhase = XSLATE_LINK_SEARCHING;
  }
  gScreen = Screen::Play;
}

// Collect cards in a Place (for hand / crab pile display)
static int listCardsIn(ss::Place where, uint8_t* out, int cap) {
  int n = 0;
  for (uint8_t c = 0; c < ss::kCards && n < cap; ++c) {
    if (gGame.place[c] == (uint8_t)where) out[n++] = c;
  }
  return n;
}

// ---- Screens ----

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("SEA SALT & PAPER");

  char rec[64];
  std::snprintf(rec, sizeof(rec), "%d PLAYED   %d WON  |  FIRST TO 40 PTS", (int)(gSave.wins + gSave.losses),
                (int)gSave.wins);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, rec, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  int32_t rowH = 64, gap = 12, y = top + 52;
  xui_draw_button(m, y, full, rowH, "PLAY VS AI", 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, gSave.skill == 0 ? "AI SKILL: BEACHCOMBER" : "AI SKILL: NAVIGATOR", 0,
                  XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PLAY NEARBY", 0, XSLATE_FONT_UI);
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
  char hdr[48];
  std::snprintf(hdr, sizeof(hdr), "SEA SALT R%u  SCORE %u-%u", gGame.round, gGame.score[gSeat],
                gGame.score[1 - gSeat]);
  gfx_header_band(hdr);

  if (gMode == Mode::Nearby && gLinkPhase == XSLATE_LINK_SEARCHING) {
    xui_draw_link_searching("SEA SALT");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }
  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  int opp = 1 - gSeat;
  bool myTurn = (gMode == Mode::Nearby)
                    ? (ss::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == ss::LinkAction::Move)
                    : (gGame.turn == (uint8_t)gSeat);
  auto step = (ss::Step)gGame.step;

  // Status / Opponent strip
  char stBar[80];
  std::snprintf(stBar, sizeof(stBar), "THEM: %d HAND %d TABLE  |  YOUR PTS: %d (NEED 7)",
                gGame.handSize(opp), gGame.tableSize(opp), gGame.cardPoints(gSeat));
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 2, full, 22, stBar, 1);
  if (gNotice[0]) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 24, full, 20, gNotice, 1);
  }

  // Table piles strip: [DECK (N)] [PILE A] [PILE B]
  int32_t pY = top + 48, pH = 74;
  int32_t pW = (full - 16) / 3;
  char deckLbl[20], pALbl[24], pBLbl[24];
  std::snprintf(deckLbl, sizeof(deckLbl), "DECK (%d)", gGame.deckRemaining());
  uint8_t topA = gGame.pileTop(0), topB = gGame.pileTop(1);
  std::snprintf(pALbl, sizeof(pALbl), "A: %s", cardLabel(topA));
  std::snprintf(pBLbl, sizeof(pBLbl), "B: %s", cardLabel(topB));
  bool takeStep = myTurn && (step == ss::Step::Take);
  xui_draw_button(m, pY, pW, pH, deckLbl, takeStep && gGame.deckRemaining() > 0 ? 1 : 0, XSLATE_FONT_TILE);
  xui_draw_button(m + pW + 8, pY, pW, pH, pALbl, takeStep && topA != ss::kNoCard ? 1 : 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 2 * (pW + 8), pY, pW, pH, pBLbl, takeStep && topB != ss::kNoCard ? 1 : 0, XSLATE_FONT_TILE);

  // Middle interactive panel (depends on Step)
  int32_t midY = pY + pH + 14;
  int32_t btnH = 50, btnY = sh - m - btnH;

  if (myTurn && step == ss::Step::ChooseKeep) {
    xui_draw_fitted_centered(XSLATE_FONT_UI, m, midY, full, 28, "CHOOSE 1 DRAWN CARD TO KEEP:", 1);
    int32_t half = (full - 10) / 2;
    xui_draw_button(m, midY + 40, half, 90, cardLabel(gGame.drawn[0]), 1, XSLATE_FONT_UI);
    xui_draw_button(m + half + 10, midY + 40, half, 90, cardLabel(gGame.drawn[1]), 1, XSLATE_FONT_UI);
  } else if (myTurn && step == ss::Step::ChoosePile) {
    char msg[64];
    std::snprintf(msg, sizeof(msg), "DISCARD %s TO WHICH PILE?", cardLabel(gGame.pendingDiscard));
    xui_draw_fitted_centered(XSLATE_FONT_UI, m, midY, full, 28, msg, 1);
    int32_t half = (full - 10) / 2;
    xui_draw_button(m, midY + 40, half, 90, "DISCARD TO PILE A", 1, XSLATE_FONT_UI);
    xui_draw_button(m + half + 10, midY + 40, half, 90, "DISCARD TO PILE B", 1, XSLATE_FONT_UI);
  } else if (myTurn && step == ss::Step::CrabPile) {
    xui_draw_fitted_centered(XSLATE_FONT_UI, m, midY, full, 28, "CRAB DUO: PICK A PILE TO DIG!", 1);
    int32_t half = (full - 10) / 2;
    xui_draw_button(m, midY + 40, half, 90, "DIG PILE A", gGame.pileSize(0) > 0 ? 1 : 0, XSLATE_FONT_UI);
    xui_draw_button(m + half + 10, midY + 40, half, 90, "DIG PILE B", gGame.pileSize(1) > 0 ? 1 : 0, XSLATE_FONT_UI);
  } else if (myTurn && step == ss::Step::CrabPick) {
    xui_draw_fitted_centered(XSLATE_FONT_UI, m, midY, full, 28, "TAP ANY CARD FROM THE PILE:", 1);
    uint8_t cards[16];
    int n = listCardsIn(ss::pileAt(gGame.crabPile), cards, 12);
    int32_t cw = (full - 12) / 3, ch = 50;
    for (int i = 0; i < n; ++i) {
      int r = i / 3, c = i % 3;
      xui_draw_button(m + c * (cw + 6), midY + 34 + r * (ch + 6), cw, ch, cardLabel(cards[i]), 1, XSLATE_FONT_TILE);
    }
  } else {
    // Show player's hand + playable Duos
    uint8_t hand[24];
    int hn = listCardsIn(ss::handOf(gSeat), hand, 12);
    char hHdr[48];
    std::snprintf(hHdr, sizeof(hHdr), "YOUR HAND (%d)  |  TABLE PAIRS: %d", gGame.handSize(gSeat),
                  gGame.tableSize(gSeat) / 2);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, m, midY, full, 22, hHdr, 1);

    int32_t cw = (full - 12) / 3, ch = 44;
    for (int i = 0; i < hn && i < 9; ++i) {
      int r = i / 3, c = i % 3;
      xui_draw_button(m + c * (cw + 6), midY + 26 + r * (ch + 6), cw, ch, cardLabel(hand[i]), 0, XSLATE_FONT_TILE);
    }

    // Playable Duos row (4 buttons)
    int32_t duoY = btnY - 58;
    int32_t dw = (full - 18) / 4;
    static constexpr ss::Kind kDuos[4] = {ss::Kind::Crab, ss::Kind::Boat, ss::Kind::Fish, ss::Kind::Swimmer};
    static const char* kDuoLbl[4] = {"CRAB x2", "BOAT x2", "FISH x2", "SWIM+SHRK"};
    for (int i = 0; i < 4; ++i) {
      bool can = myTurn && step == ss::Step::Play && gGame.playablePairs(gSeat, kDuos[i]) > 0;
      xui_draw_button(m + i * (dw + 6), duoY, dw, 48, kDuoLbl[i], can ? 1 : 0, XSLATE_FONT_TILE);
    }
  }

  // Bottom controls: [END TURN] [STOP] [LAST CHC] [MENU]
  int32_t bw = (full - 18) / 4;
  bool canEnd = myTurn && (step == ss::Step::Play || (step == ss::Step::Take && !gGame.canTake()));
  bool canStop = myTurn && step == ss::Step::Play && gGame.currentPhase() == ss::Phase::Playing && gGame.mayEndRound(gSeat);
  xui_draw_button(m, btnY, bw, btnH, "END TURN", canEnd ? 1 : 0, XSLATE_FONT_TILE);
  xui_draw_button(m + (bw + 6), btnY, bw, btnH, "STOP", canStop ? 1 : 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 2 * (bw + 6), btnY, bw, btnH, "LAST CHC", canStop ? 1 : 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 3 * (bw + 6), btnY, bw, btnH, "MENU", 0, XSLATE_FONT_TILE);

  gfx_commit(XSLATE_REFRESH_FAST);
  if (gAiPending) gAiRendered = true;
}

static void renderRoundEnd() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "ROUND %u COMPLETE", gGame.round);
  gfx_header_band(hdr);

  gfx_rect(m, top + 40, full, 240, 3, 1);
  char body[180];
  std::snprintf(body, sizeof(body), "YOUR TOTAL: %u / 40  (+%d THIS ROUND)\n\nTHEIR TOTAL: %u / 40  (+%d THIS ROUND)",
                gGame.score[gSeat], gGame.roundScore(gSeat), gGame.score[1 - gSeat], gGame.roundScore(1 - gSeat));
  xui_draw_wrapped(XSLATE_FONT_UI, m + 16, top + 56, full - 32, 208, body, 1, 1);

  bool canDeal = (gMode == Mode::Solo) ||
                 (ss::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == ss::LinkAction::Deal);
  xui_draw_button(m, sh - m - 52, full, 52, canDeal ? "DEAL NEXT ROUND" : "WAITING FOR DEAL...", canDeal ? 1 : 0,
                  XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderResult() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  bool won = (gGame.matchWinner() == gSeat);
  gfx_header_band(won ? "YOU WIN!" : "THEY WIN");

  gfx_rect(m, top + 40, full, 220, 3, 1);
  char body[160];
  std::snprintf(body, sizeof(body), "FINAL SCORE:\nYOU %u  -  THEM %u", gGame.score[gSeat], gGame.score[1 - gSeat]);
  xui_draw_wrapped(XSLATE_FONT_UI, m + 16, top + 56, full - 32, 188, body, 1, 1);

  int32_t btnH = 50, doneY = sh - m - btnH, againY = doneY - btnH - 10;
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
      "ON YOUR TURN: DRAW 2 FROM THE DECK (KEEP 1, DISCARD 1) OR TAKE THE TOP CARD OF PILE A OR B.\n\n"
      "LAY DUO PAIRS (CRABS, BOATS, FISH, SWIMMER+SHARK) FOR BONUS EFFECTS. AT 7+ POINTS, CALL STOP OR BET LAST CHANCE!\n\n"
      "FIRST TO 40 POINTS (OR 4 MERMAIDS AT ONCE) WINS. PLAY NEARBY INTEROPERATES WITH CROSSPLAY SEA SALT.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x53454153u;
  if (gRng == 0) gRng = 0x9E3779B9u;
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
    ss::Game before = gGame;
    runAiTurn();
    ss::describeTheirTurn(before, gGame, gSeat, kKindNames, gNotice, sizeof(gNotice));
    syncScreenFromPhase();
    dirty = true;
  }

  if (gMode == Mode::Nearby && (gScreen == Screen::Play || gScreen == Screen::RoundEnd || gScreen == Screen::Result)) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (prev == XSLATE_LINK_SEARCHING &&
          (gLinkPhase == XSLATE_LINK_YOUR_TURN || gLinkPhase == XSLATE_LINK_THEIR_TURN)) {
        gSeat = link_is_first() ? 0 : 1;
        gResultRecorded = false;
        gGame.newGame(rngNext(), 0);
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Play;
      }
      dirty = true;
    }

    ss::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      ss::Game before = gGame;
      gGame = arriving;
      ss::describeTheirTurn(before, gGame, gSeat, kKindNames, gNotice, sizeof(gNotice));
      syncScreenFromPhase();
      dirty = true;
    }

    if (gLinkPhase == XSLATE_LINK_YOUR_TURN &&
        ss::linkAction(gGame, gSeat, true) == ss::LinkAction::Pass) {
      link_send(&gGame, (int32_t)sizeof(gGame));
      gLinkPhase = XSLATE_LINK_THEIR_TURN;
      dirty = true;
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
      int32_t y = top + 52, rowH = 64, gap = 12;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        if (idx == 0) startMatch(Mode::Solo);
        else if (idx == 1) { gSave.skill = gSave.skill ? 0 : 1; saveStats(); }
        else if (idx == 2) startMatch(Mode::Nearby);
        else if (idx == 3) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      if (gMode == Mode::Nearby &&
          (gLinkPhase == XSLATE_LINK_SEARCHING || gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
        if (ty >= sh - m - 52) { xlink_leave(); gScreen = Screen::Menu; dirty = true; }
      } else {
        int32_t btnH = 50, btnY = sh - m - btnH;
        int32_t pY = top + 48, pH = 74;
        int32_t midY = pY + pH + 14;
        bool myTurn = (gMode == Mode::Nearby)
                          ? (ss::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == ss::LinkAction::Move)
                          : (gGame.turn == (uint8_t)gSeat);
        auto step = (ss::Step)gGame.step;

        if (ty >= btnY) {
          int32_t bw = (full - 18) / 4;
          int idx = (tx - m) / (bw + 6);
          if (idx == 3) {
            if (gMode == Mode::Nearby) xlink_leave();
            else link_stop();
            gAiPending = false;
            gScreen = Screen::Menu;
          } else if (myTurn) {
            bool acted = false;
            if (idx == 0) acted = gGame.endTurn();
            else if (idx == 1) acted = gGame.endRound(false);
            else if (idx == 2) acted = gGame.endRound(true);
            if (acted) {
              maybeSendLinkAfterTurn();
              syncScreenFromPhase();
              if (gMode == Mode::Solo && gGame.turn != (uint8_t)gSeat &&
                  (gGame.currentPhase() == ss::Phase::Playing || gGame.currentPhase() == ss::Phase::LastChance)) {
                gAiPending = true;
                gAiRendered = false;
              }
            }
          }
          dirty = true;
        } else if (myTurn) {
          if (step == ss::Step::Take && ty >= pY && ty < pY + pH) {
            int32_t pW = (full - 16) / 3;
            int idx = (tx - m) / (pW + 8);
            if (idx == 0) gGame.takeFromDeck();
            else if (idx == 1) gGame.takeFromPile(0);
            else if (idx == 2) gGame.takeFromPile(1);
            dirty = true;
          } else if (step == ss::Step::ChooseKeep && ty >= midY + 40 && ty < midY + 130) {
            int32_t half = (full - 10) / 2;
            gGame.keepDrawn(tx < m + half ? 0 : 1);
            dirty = true;
          } else if (step == ss::Step::ChoosePile && ty >= midY + 40 && ty < midY + 130) {
            int32_t half = (full - 10) / 2;
            gGame.discardTo(tx < m + half ? 0 : 1);
            dirty = true;
          } else if (step == ss::Step::CrabPile && ty >= midY + 40 && ty < midY + 130) {
            int32_t half = (full - 10) / 2;
            gGame.chooseCrabPile(tx < m + half ? 0 : 1);
            dirty = true;
          } else if (step == ss::Step::CrabPick && ty >= midY + 34 && ty < btnY) {
            uint8_t cards[16];
            int n = listCardsIn(ss::pileAt(gGame.crabPile), cards, 12);
            int32_t cw = (full - 12) / 3, ch = 50;
            int r = (ty - (midY + 34)) / (ch + 6);
            int c = (tx - m) / (cw + 6);
            int idx = r * 3 + c;
            if (r >= 0 && c >= 0 && c < 3 && idx < n) {
              gGame.takeCrabCard(cards[idx]);
              dirty = true;
            }
          } else if (step == ss::Step::Play && ty >= btnY - 58 && ty < btnY - 8) {
            int32_t dw = (full - 18) / 4;
            int idx = (tx - m) / (dw + 6);
            static constexpr ss::Kind kDuos[4] = {ss::Kind::Crab, ss::Kind::Boat, ss::Kind::Fish, ss::Kind::Swimmer};
            if (idx >= 0 && idx < 4 && playDuoByKind(kDuos[idx])) {
              dirty = true;
            }
          }
        }
      }
    } else if (gScreen == Screen::RoundEnd) {
      if (ty >= sh - m - 52) {
        bool canDeal = (gMode == Mode::Solo) ||
                       (ss::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == ss::LinkAction::Deal);
        if (canDeal) {
          gGame.deal(rngNext(), (uint8_t)(gGame.roundStarter ^ 1));
          gNotice[0] = '\0';
          if (gMode == Mode::Nearby) {
            link_send(&gGame, (int32_t)sizeof(gGame));
            gLinkPhase = XSLATE_LINK_THEIR_TURN;
          } else if (gGame.turn != (uint8_t)gSeat) {
            gAiPending = true;
            gAiRendered = false;
          }
          gScreen = Screen::Play;
          dirty = true;
        }
      }
    } else if (gScreen == Screen::Result) {
      int32_t btnH = 50, doneY = sh - m - btnH, againY = doneY - btnH - 10;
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
    case Screen::RoundEnd: renderRoundEnd(); break;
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
