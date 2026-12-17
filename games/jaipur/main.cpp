#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_link.h"
#include "../../sdk/xslate_ui.h"
#include "JaipurBrain.h"
#include "JaipurCore.h"
#include "JaipurLink.h"

namespace jp = jaipur;

namespace {

enum class Screen : uint8_t { Menu, Play, RoundEnd, Result, HowTo };
enum class Mode : uint8_t { Solo, Nearby };

struct SaveRecord {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
  uint8_t skill;  // 0=Merchant, 1=Maharaja
  uint8_t pad[3];
};

static constexpr uint32_t kSaveMagic = 0x4A505632u;  // "JPV2"
static const char* kGoodShort[jp::kGoodCount] = {"DIAM", "GOLD", "SILV", "CLTH", "SPIC", "LTHR"};

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static jp::Game gGame{};
static int gSeat = 0;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;

// Selection state for Exchange or Sell
static uint8_t gSelMarket = 0;  // bitmask 0..4
static uint8_t gSelGive[jp::kGoodCount] = {};
static uint8_t gSelCamels = 0;
static int gSelSellGood = -1;
static char gNotice[72] = "";

static int gLinkPhase = XSLATE_LINK_OFF;
static char gPeerName[24] = "";
static XSlateRematch gRematch = {0, 0, 0};

static uint32_t gRng = 0x4A414950u;
static SaveRecord gSave = {kSaveMagic, 0, 0, 1, {0, 0, 0}};

static uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  gRng = x ? x : 0x9E3779B9u;
  return gRng;
}

static void clearSelection() {
  gSelMarket = 0;
  std::memset(gSelGive, 0, sizeof(gSelGive));
  gSelCamels = 0;
  gSelSellGood = -1;
}

static void saveStats() { fs_write("jaipur_v2.sav", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveRecord tmp{};
  if (fs_read("jaipur_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
    if (gSave.skill > 1) gSave.skill = 1;
  }
}

static void describeLastMove() {
  if (!gGame.hasLastMove()) { gNotice[0] = '\0'; return; }
  const char* who = (gGame.lastMover() == gSeat) ? "YOU" : (gMode == Mode::Nearby && gPeerName[0] ? gPeerName : "THEY");
  auto k = (jp::Move::Kind)(gGame.lastKind & 0x7Fu);
  if (k == jp::Move::Kind::TakeOne && gGame.lastCard < jp::kGoodCount) {
    std::snprintf(gNotice, sizeof(gNotice), "%s TOOK %s", who, kGoodShort[gGame.lastCard]);
  } else if (k == jp::Move::Kind::TakeCamels) {
    std::snprintf(gNotice, sizeof(gNotice), "%s TOOK %u CAMEL(S)", who, gGame.lastCount);
  } else if (k == jp::Move::Kind::Exchange) {
    std::snprintf(gNotice, sizeof(gNotice), "%s TRADED %u CARDS", who, gGame.lastCount);
  } else if (k == jp::Move::Kind::Sell && gGame.lastCard < jp::kGoodCount) {
    std::snprintf(gNotice, sizeof(gNotice), "%s SOLD %u %s (+%u%s)", who, gGame.lastCount, kGoodShort[gGame.lastCard],
                  gGame.lastSaleValue(), gGame.lastTookBonus() ? "+B" : "");
  }
}

static void recordResult() {
  if (gResultRecorded || gGame.currentPhase() != jp::Phase::GameOver) return;
  gResultRecorded = true;
  if (gGame.matchWinner() == gSeat) gSave.wins++;
  else gSave.losses++;
  saveStats();
}

static void syncScreenFromPhase() {
  auto ph = gGame.currentPhase();
  if (ph == jp::Phase::GameOver) {
    recordResult();
    gScreen = Screen::Result;
  } else if (ph == jp::Phase::RoundOver) {
    gScreen = Screen::RoundEnd;
  } else {
    gScreen = Screen::Play;
  }
}

static void startRematchInLink() {
  gSeat = link_is_first() ? 0 : 1;
  gResultRecorded = false;
  clearSelection();
  xlink_rematch_reset(&gRematch);
  gGame.newGame(rngNext(), 0);
  gNotice[0] = '\0';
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
  clearSelection();
  gNotice[0] = '\0';
  gLinkPhase = XSLATE_LINK_OFF;
  gPeerName[0] = '\0';
  xlink_rematch_reset(&gRematch);
  gGame.newGame(rngNext(), 0);
  if (mode == Mode::Nearby) {
    if (link_start(XSLATE_GAME_ID_JAIPUR)) gLinkPhase = XSLATE_LINK_SEARCHING;
  }
  gScreen = Screen::Play;
}

static int popcount5(uint8_t m) {
  int c = 0;
  for (int i = 0; i < 5; ++i) if (m & (1u << i)) ++c;
  return c;
}

static int totalSelectedGive() {
  int t = gSelCamels;
  for (int i = 0; i < jp::kGoodCount; ++i) t += gSelGive[i];
  return t;
}

static void commitMove(const jp::Move& mv) {
  if (!gGame.apply(mv)) return;
  clearSelection();
  describeLastMove();
  if (gMode == Mode::Nearby) {
    link_send(&gGame, (int32_t)sizeof(gGame));
    gLinkPhase = XSLATE_LINK_THEIR_TURN;
  }
  syncScreenFromPhase();
  if (gMode == Mode::Solo && gGame.currentPhase() == jp::Phase::Playing && gGame.turn != gSeat) {
    gAiPending = true;
    gAiRendered = false;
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
  gfx_header_band("JAIPUR");

  char rec[64];
  std::snprintf(rec, sizeof(rec), "%d PLAYED   %d WON  |  BEST OF 3 ROUNDS", (int)(gSave.wins + gSave.losses),
                (int)gSave.wins);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, rec, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  int32_t rowH = 64, gap = 12, y = top + 52;
  xui_draw_button(m, y, full, rowH, "PLAY VS AI", 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, gSave.skill == 0 ? "AI SKILL: MERCHANT" : "AI SKILL: MAHARAJA", 0, XSLATE_FONT_UI);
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
  std::snprintf(hdr, sizeof(hdr), "JAIPUR R%u  SEALS %u-%u  DECK:%d", gGame.round, gGame.seals[gSeat],
                gGame.seals[1 - gSeat], gGame.deckRemaining());
  gfx_header_band(hdr);

  if (gMode == Mode::Nearby && gLinkPhase == XSLATE_LINK_SEARCHING) {
    xui_draw_link_searching("JAIPUR");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }
  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  int opp = 1 - gSeat;
  bool myTurn = (gMode == Mode::Nearby) ? (jp::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == jp::LinkAction::Move)
                                        : (gGame.turn == gSeat);

  // Opponent + notice strip
  char oppLine[80];
  std::snprintf(oppLine, sizeof(oppLine), "%s: %d RP | %d CARDS | %u CAMELS",
                gMode == Mode::Nearby && gPeerName[0] ? gPeerName : "THEM",
                gGame.visibleScore(gSeat, opp), gGame.handSize(opp), gGame.herd[opp]);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 2, full, 22, oppLine, 1);

  if (gNotice[0]) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 24, full, 20, gNotice, 1);
  }

  // Market (5 slots)
  int32_t mktY = top + 48;
  int32_t mktH = 88;
  int32_t mGap = 6;
  int32_t mW = (full - 4 * mGap) / 5;
  for (int i = 0; i < jp::kMarketSlots; ++i) {
    int32_t x = m + i * (mW + mGap);
    uint8_t c = gGame.market[i];
    bool sel = (gSelMarket & (1u << i)) != 0;
    const char* lbl = (c == jp::kCamel) ? "CAMEL" : (c < jp::kGoodCount ? kGoodShort[c] : "-");
    xui_draw_button(x, mktY, mW, mktH, lbl, sel ? 1 : 0, XSLATE_FONT_TILE);
    if (c < jp::kGoodCount) {
      int topVal = gGame.nextTokenValue((jp::Good)c, gGame.goodsDepth[c]);
      char tv[8];
      std::snprintf(tv, sizeof(tv), "$%d", topVal);
      xui_draw_fitted_centered(XSLATE_FONT_TILE, x, mktY + mktH - 22, mW, 20, tv, sel ? 0 : 1);
    }
  }

  // Token strip (top value of all 6 goods piles)
  int32_t tokY = mktY + mktH + 8;
  char tokBar[80];
  std::snprintf(tokBar, sizeof(tokBar), "NEXT: D:%d G:%d S:%d C:%d P:%d L:%d  (EMPTY:%d/3)",
                gGame.nextTokenValue(jp::Good::Diamond, gGame.goodsDepth[0]),
                gGame.nextTokenValue(jp::Good::Gold, gGame.goodsDepth[1]),
                gGame.nextTokenValue(jp::Good::Silver, gGame.goodsDepth[2]),
                gGame.nextTokenValue(jp::Good::Cloth, gGame.goodsDepth[3]),
                gGame.nextTokenValue(jp::Good::Spice, gGame.goodsDepth[4]),
                gGame.nextTokenValue(jp::Good::Leather, gGame.goodsDepth[5]),
                gGame.emptyPiles());
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, tokY, full, 22, tokBar, 1);

  // Player's Hand (6 goods + Camels = 7 buttons in 2 rows)
  int32_t handTop = tokY + 30;
  char myBar[72];
  std::snprintf(myBar, sizeof(myBar), "YOUR HAND (%d/7)  |  YOUR RUPEES: %d  |  CAMELS: %u",
                gGame.handSize(gSeat), gGame.score(gSeat), gGame.herd[gSeat]);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, handTop, full, 22, myBar, 1);

  int32_t hRow1Y = handTop + 26;
  int32_t hRowH = 66;
  int32_t hW = (full - 12) / 3;
  for (int g = 0; g < jp::kGoodCount; ++g) {
    int r = g / 3, c = g % 3;
    int32_t x = m + c * (hW + 6);
    int32_t y = hRow1Y + r * (hRowH + 8);
    uint8_t cnt = gGame.hand[gSeat][g];
    bool sel = (gSelSellGood == g) || (gSelGive[g] > 0);
    char lbl[24];
    if (gSelGive[g] > 0) std::snprintf(lbl, sizeof(lbl), "%s %u(-%u)", kGoodShort[g], cnt, gSelGive[g]);
    else std::snprintf(lbl, sizeof(lbl), "%s x%u", kGoodShort[g], cnt);
    xui_draw_button(x, y, hW, hRowH, lbl, sel ? 1 : 0, XSLATE_FONT_TILE);
  }

  // Camel give toggle row
  int32_t camY = hRow1Y + 2 * (hRowH + 8);
  int32_t camH = 48;
  int32_t half = (full - 10) / 2;
  char camGiveLbl[32];
  std::snprintf(camGiveLbl, sizeof(camGiveLbl), "TRADE CAMELS: %u/%u", gSelCamels, gGame.herd[gSeat]);
  xui_draw_button(m, camY, half, camH, camGiveLbl, gSelCamels > 0 ? 1 : 0, XSLATE_FONT_TILE);
  int mktCams = gGame.marketCamels();
  char takeCamLbl[28];
  std::snprintf(takeCamLbl, sizeof(takeCamLbl), "TAKE %d CAMEL(S)", mktCams);
  xui_draw_button(m + half + 10, camY, half, camH, takeCamLbl, (myTurn && mktCams > 0) ? 1 : 0, XSLATE_FONT_TILE);

  // Bottom Action Bar: [ACTION / TRADE / SELL] [CLEAR] [MENU]
  int32_t btnH = 50, btnY = sh - m - btnH;
  int32_t bw = (full - 16) / 3;
  char actLbl[32] = "YOUR TURN";
  bool actReady = false;
  if (!myTurn) {
    std::snprintf(actLbl, sizeof(actLbl), "THEIR TURN...");
  } else if (gSelSellGood >= 0) {
    int cnt = gGame.hand[gSeat][gSelSellGood];
    jp::Move mv = jp::Move::sell((jp::Good)gSelSellGood, cnt);
    actReady = gGame.isLegal(mv);
    std::snprintf(actLbl, sizeof(actLbl), actReady ? "SELL (+$%d)" : "NEED 2+",
                  gGame.saleValue((jp::Good)gSelSellGood, cnt));
  } else if (popcount5(gSelMarket) >= 2) {
    jp::Move mv{};
    mv.kind = jp::Move::Kind::Exchange;
    mv.marketMask = gSelMarket;
    std::memcpy(mv.give, gSelGive, sizeof(mv.give));
    mv.giveCamels = gSelCamels;
    actReady = gGame.isLegal(mv);
    std::snprintf(actLbl, sizeof(actLbl), "EXCHANGE (%d/%d)", totalSelectedGive(), popcount5(gSelMarket));
  } else if (popcount5(gSelMarket) == 1) {
    int slot = 0;
    for (int i = 0; i < 5; ++i) if (gSelMarket & (1u << i)) slot = i;
    actReady = gGame.isLegal(jp::Move::takeOne(slot));
    std::snprintf(actLbl, sizeof(actLbl), actReady ? "TAKE CARD" : "HAND FULL");
  }
  xui_draw_button(m, btnY, bw, btnH, actLbl, actReady ? 1 : 0, XSLATE_FONT_TILE);
  xui_draw_button(m + bw + 8, btnY, bw, btnH, "CLEAR", 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 2 * (bw + 8), btnY, bw, btnH, "MENU", 0, XSLATE_FONT_TILE);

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
  int rw = gGame.roundWinner();
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "ROUND %u: %s", gGame.round, rw == gSeat ? "YOU WON SEAL!" : "THEIR SEAL");
  gfx_header_band(hdr);

  gfx_rect(m, top + 40, full, 240, 3, 1);
  char body[180];
  std::snprintf(body, sizeof(body), "YOUR SCORE: %d  (SEALS: %u)\n\nTHEIR SCORE: %d  (SEALS: %u)\n\nCAMEL BONUS: %s",
                gGame.score(gSeat), gGame.seals[gSeat], gGame.score(1 - gSeat), gGame.seals[1 - gSeat],
                gGame.camelTokenSeat() == gSeat ? "YOU (+5)" : (gGame.camelTokenSeat() == 1 - gSeat ? "THEM (+5)" : "TIE"));
  xui_draw_wrapped(XSLATE_FONT_UI, m + 16, top + 56, full - 32, 208, body, 1, 1);

  bool canDeal = (gMode == Mode::Solo) || (jp::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == jp::LinkAction::Deal);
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
  gfx_header_band(won ? "MAHARAJA VICTORY!" : "MATCH LOST");

  gfx_rect(m, top + 40, full, 220, 3, 1);
  char body[160];
  std::snprintf(body, sizeof(body), "FINAL SEALS: YOU %u  -  THEM %u\n\nLAST ROUND: %d  VS  %d",
                gGame.seals[gSeat], gGame.seals[1 - gSeat], gGame.score(gSeat), gGame.score(1 - gSeat));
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
  gfx_header_band("HOW TO PLAY JAIPUR");
  static const char* kRules =
      "ON YOUR TURN: TAKE 1 GOOD FROM THE MARKET, TAKE ALL CAMELS, EXCHANGE 2+ MARKET GOODS WITH YOUR HAND/CAMELS, OR SELL ONE TYPE OF GOOD.\n\n"
      "DIAMONDS, GOLD, AND SILVER REQUIRE AT LEAST 2 CARDS TO SELL. SELLING 3, 4, OR 5+ EARNS BONUS RUPEES!\n\n"
      "ROUND ENDS WHEN 3 TOKEN PILES OR THE DECK EMPTIES. FIRST TO 2 SEALS WINS!";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x4A414950u;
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
    if (gGame.currentPhase() == jp::Phase::Playing && gGame.turn != gSeat) {
      jp::Observation obs = jp::observe(gGame, 1 - gSeat);
      jp::Move mv = jp::chooseMove(obs, (jp::Skill)gSave.skill, gRng);
      gGame.apply(mv);
      describeLastMove();
      syncScreenFromPhase();
      dirty = true;
    }
  }

  if (gMode == Mode::Nearby && (gScreen == Screen::Play || gScreen == Screen::RoundEnd || gScreen == Screen::Result)) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (prev == XSLATE_LINK_SEARCHING &&
          (gLinkPhase == XSLATE_LINK_YOUR_TURN || gLinkPhase == XSLATE_LINK_THEIR_TURN)) {
        gSeat = link_is_first() ? 0 : 1;
        gResultRecorded = false;
        clearSelection();
        gGame.newGame(rngNext(), 0);
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Play;
      }
      dirty = true;
    }

    jp::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      gGame = arriving;
      clearSelection();
      describeLastMove();
      syncScreenFromPhase();
      dirty = true;
    }

    // Handle Pass transport turn automatically if round starter differs from transport turn
    if (gLinkPhase == XSLATE_LINK_YOUR_TURN &&
        jp::linkAction(gGame, gSeat, true) == jp::LinkAction::Pass) {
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
        bool myTurn = (gMode == Mode::Nearby)
                          ? (jp::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == jp::LinkAction::Move)
                          : (gGame.turn == gSeat);
        int32_t mktY = top + 48, mktH = 88;
        int32_t tokY = mktY + mktH + 8;
        int32_t handTop = tokY + 30;
        int32_t hRow1Y = handTop + 26, hRowH = 66;
        int32_t camY = hRow1Y + 2 * (hRowH + 8), camH = 48;

        if (ty >= btnY) {
          int32_t bw = (full - 16) / 3;
          if (tx < m + bw) {
            if (myTurn) {
              if (gSelSellGood >= 0) {
                commitMove(jp::Move::sell((jp::Good)gSelSellGood, gGame.hand[gSeat][gSelSellGood]));
              } else if (popcount5(gSelMarket) >= 2) {
                jp::Move mv{};
                mv.kind = jp::Move::Kind::Exchange;
                mv.marketMask = gSelMarket;
                std::memcpy(mv.give, gSelGive, sizeof(mv.give));
                mv.giveCamels = gSelCamels;
                commitMove(mv);
              } else if (popcount5(gSelMarket) == 1) {
                for (int i = 0; i < 5; ++i)
                  if (gSelMarket & (1u << i)) { commitMove(jp::Move::takeOne(i)); break; }
              }
            }
          } else if (tx < m + 2 * bw + 8) {
            clearSelection();
          } else {
            if (gMode == Mode::Nearby) xlink_leave();
            else link_stop();
            gAiPending = false;
            gScreen = Screen::Menu;
          }
          dirty = true;
        } else if (myTurn) {
          if (ty >= mktY && ty < mktY + mktH) {
            int32_t mGap = 6, mW = (full - 4 * mGap) / 5;
            int slot = (tx - m) / (mW + mGap);
            if (slot >= 0 && slot < 5 && gGame.market[slot] < jp::kGoodCount) {
              gSelSellGood = -1;
              gSelMarket ^= (uint8_t)(1u << slot);
              dirty = true;
            }
          } else if (ty >= hRow1Y && ty < camY) {
            int r = (ty - hRow1Y) / (hRowH + 8);
            int32_t hW = (full - 12) / 3;
            int c = (tx - m) / (hW + 6);
            int g = r * 3 + c;
            if (r >= 0 && r < 2 && c >= 0 && c < 3 && gGame.hand[gSeat][g] > 0) {
              if (popcount5(gSelMarket) >= 2) {
                gSelGive[g] = (uint8_t)((gSelGive[g] + 1) % (gGame.hand[gSeat][g] + 1));
              } else {
                gSelMarket = 0;
                std::memset(gSelGive, 0, sizeof(gSelGive));
                gSelCamels = 0;
                gSelSellGood = (gSelSellGood == g) ? -1 : g;
              }
              dirty = true;
            }
          } else if (ty >= camY && ty < camY + camH) {
            int32_t half = (full - 10) / 2;
            if (tx < m + half) {
              if (gGame.herd[gSeat] > 0) {
                gSelSellGood = -1;
                gSelCamels = (uint8_t)((gSelCamels + 1) % (gGame.herd[gSeat] + 1));
                dirty = true;
              }
            } else {
              if (gGame.marketCamels() > 0) {
                commitMove(jp::Move::takeCamels());
                dirty = true;
              }
            }
          }
        }
      }
    } else if (gScreen == Screen::RoundEnd) {
      if (ty >= sh - m - 52) {
        bool canDeal = (gMode == Mode::Solo) ||
                       (jp::linkAction(gGame, gSeat, gLinkPhase == XSLATE_LINK_YOUR_TURN) == jp::LinkAction::Deal);
        if (canDeal) {
          gGame.startNextRound(rngNext());
          clearSelection();
          if (gMode == Mode::Nearby) {
            link_send(&gGame, (int32_t)sizeof(gGame));
            gLinkPhase = XSLATE_LINK_THEIR_TURN;
          } else if (gGame.turn != gSeat) {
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
