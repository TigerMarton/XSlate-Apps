#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "HeartsCore.h"
#include "HeartsBrain.h"

namespace h = hearts;

namespace {

enum class Screen : uint8_t {
  Title = 0,
  Playing,
  Rules,
};

struct SaveBlob {
  uint32_t magic;
  uint8_t skill;
  uint8_t pad[3];
  uint32_t seed;
  h::Game game;
};
constexpr uint32_t kSaveMagic = 0x48525432u;  // "HRT2"

const char* kSeatNames[h::kSeats] = {"YOU", "WEST", "NORTH", "EAST"};
const char* kPassNames[4] = {"PASS LEFT", "PASS RIGHT", "PASS ACROSS", "HOLD (NO PASS)"};
const char* kRanks[13] = {"A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"};
const char* kSuitAscii[4] = {"S", "H", "D", "C"};

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
Screen gRulesBack = Screen::Title;
h::Skill gSkill = h::Skill::Sharp;
uint32_t gSeed = 0x51A7E123u;
h::Game gGame{};
bool gHasSave = false;

uint8_t gPassSel[h::kPassCount] = {h::kNoCard, h::kNoCard, h::kNoCard};
int gPassSelCount = 0;

int32_t gNextActionMs = 0;
int gRefreshMode = XSLATE_REFRESH_FULL;
char gStatus[64] = "";

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void saveState() {
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.skill = static_cast<uint8_t>(gSkill);
  b.seed = gSeed;
  b.game = gGame;
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
  gHasSave = (gGame.phase != h::Phase::GameOver);
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic && h::isConsistent(b.game)) {
    gSkill = (b.skill == 0) ? h::Skill::Rookie : h::Skill::Sharp;
    gSeed = b.seed ? b.seed : 0x51A7E123u;
    gGame = b.game;
    gHasSave = (gGame.phase != h::Phase::GameOver);
  }
}

void clearPassSel() {
  gPassSelCount = 0;
  for (int i = 0; i < h::kPassCount; ++i) gPassSel[i] = h::kNoCard;
}

void fillAiPasses() {
  for (int s = 1; s < h::kSeats; ++s) {
    h::Observation obs{};
    h::observe(gGame, static_cast<h::Seat>(s), obs);
    uint8_t picks[h::kPassCount] = {};
    h::decidePass(obs, gSkill, gSeed, picks);
    h::setPass(gGame, static_cast<h::Seat>(s), picks, h::kPassCount);
  }
}

void startNewGame() {
  gSeed ^= static_cast<uint32_t>(sys_millis()) ^ static_cast<uint32_t>(sys_seed());
  if (gSeed == 0) gSeed = 1u;
  h::newGame(gGame, gSeed);
  clearPassSel();
  if (gGame.phase == h::Phase::Passing) fillAiPasses();
  gNextActionMs = sys_millis() + 300;
  gScreen = Screen::Playing;
  saveState();
}

bool isPassSelected(uint8_t card) {
  for (int i = 0; i < gPassSelCount; ++i) {
    if (gPassSel[i] == card) return true;
  }
  return false;
}

bool isReceivedCard(uint8_t card) {
  if (gGame.trickNumber > 0 || gGame.phase != h::Phase::Playing) return false;
  for (int i = 0; i < gGame.receivedCount[0]; ++i) {
    if (gGame.received[0][i] == card) return true;
  }
  return false;
}

void togglePassCard(uint8_t card) {
  for (int i = 0; i < gPassSelCount; ++i) {
    if (gPassSel[i] == card) {
      for (int j = i; j < gPassSelCount - 1; ++j) gPassSel[j] = gPassSel[j + 1];
      --gPassSelCount;
      gPassSel[gPassSelCount] = h::kNoCard;
      return;
    }
  }
  if (gPassSelCount < h::kPassCount) {
    gPassSel[gPassSelCount++] = card;
  }
}

// Vector suit pip renderer (crisp 1bpp, works at any card size)
void drawSuitPip(int cx, int cy, int r, cards::Suit suit, int black) {
  switch (suit) {
    case cards::Suit::Hearts: {
      // Two top circles + downward triangle
      int d = r / 2;
      if (d < 2) d = 2;
      gfx_fill_circle(cx - d, cy - d / 2, d, black);
      gfx_fill_circle(cx + d, cy - d / 2, d, black);
      for (int row = 0; row <= r + 1; ++row) {
        int half = ((r + 1 - row) * (r + 1)) / (r + 2);
        gfx_line(cx - half, cy + row - 1, cx + half, cy + row - 1, black);
      }
      break;
    }
    case cards::Suit::Diamonds: {
      for (int dy = -r; dy <= r; ++dy) {
        int half = r - (dy < 0 ? -dy : dy);
        gfx_line(cx - half, cy + dy, cx + half, cy + dy, black);
      }
      break;
    }
    case cards::Suit::Spades: {
      for (int row = 0; row <= r; ++row) {
        int half = (row * (r + 1)) / (r + 1);
        gfx_line(cx - half, cy - r + row, cx + half, cy - r + row, black);
      }
      int d = r / 2;
      if (d < 2) d = 2;
      gfx_fill_circle(cx - d, cy + 1, d, black);
      gfx_fill_circle(cx + d, cy + 1, d, black);
      gfx_fill_rect(cx - 2, cy + 2, 4, r / 2 + 2, black);
      gfx_fill_rect(cx - d, cy + r / 2 + 3, d * 2 + 1, 2, black);
      break;
    }
    case cards::Suit::Clubs: {
      int d = r / 2;
      if (d < 2) d = 2;
      gfx_fill_circle(cx, cy - d, d, black);
      gfx_fill_circle(cx - d, cy + 1, d, black);
      gfx_fill_circle(cx + d, cy + 1, d, black);
      gfx_fill_rect(cx - 2, cy + 2, 4, r / 2 + 2, black);
      gfx_fill_rect(cx - d, cy + r / 2 + 3, d * 2 + 1, 2, black);
      break;
    }
  }
}

void drawCard(int x, int y, int w, int h, uint8_t card, bool selected, bool dimmed, bool highlight) {
  if (dimmed) {
    xui_fill_dither(x, y, w, h, 0);
  } else {
    gfx_fill_rect(x, y, w, h, selected ? 1 : 0);
  }
  gfx_rect(x, y, w, h, selected ? 3 : (highlight ? 3 : 2), 1);
  if (card == h::kNoCard) return;

  const cards::Suit suit = cards::suitOf(card);
  const int rank = cards::rankOf(card);
  const int fg = selected ? 0 : 1;

  // Rank top
  xui_draw_fitted_centered(XSLATE_FONT_UI, x + 2, y + 4, w - 4, 28, kRanks[rank], fg);
  // Suit pip center-bottom
  const int pipR = (w >= 58) ? 8 : 6;
  drawSuitPip(x + w / 2, y + h - pipR - 14, pipR, suit, fg);
  // Penalty indicator dot on Q♠ and ♥
  if (h::isQueenOfSpades(card)) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, x + 2, y + h - 18, w - 4, 16, "13", fg);
  } else if (highlight && !selected) {
    gfx_fill_rect(x + 4, y + h - 6, w - 8, 3, 1);
  }
}

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 48, gW - 40, 88, "HEARTS", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 144, gW - 48, 30, "CLASSIC 4-PLAYER TRICK-TAKING", 1);
  gfx_fill_rect(60, 182, gW - 120, 2, 1);

  const int bx = 52, bw = gW - 104, bh = 56, gap = 14;
  int y = 216;
  if (gHasSave) {
    xui_draw_button(bx, y, bw, bh, "RESUME GAME", 1, XSLATE_FONT_UI);
    y += bh + gap;
  }
  xui_draw_button(bx, y, bw, bh, "NEW GAME", !gHasSave ? 1 : 0, XSLATE_FONT_UI);
  y += bh + gap;

  char skLbl[40];
  std::snprintf(skLbl, sizeof(skLbl), "OPPONENTS: %s", gSkill == h::Skill::Sharp ? "SHARP" : "ROOKIE");
  xui_draw_button(bx, y, bw, bh, skLbl, 0, XSLATE_FONT_UI);
  y += bh + gap;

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
      "AVOID PENALTY POINTS! EACH HEART COSTS 1 POINT AND THE QUEEN OF SPADES COSTS 13 POINTS. LOWEST SCORE WHEN SOMEONE REACHES 100 WINS.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 178, gW - 36, 92,
      "BEFORE EACH HAND, PASS 3 CARDS (LEFT, RIGHT, ACROSS, THEN HOLD). THE 2 OF CLUBS ALWAYS LEADS TRICK 1.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 280, gW - 36, 100,
      "FOLLOW THE LED SUIT IF YOU CAN. NO PENALTY CARDS ON TRICK 1, AND YOU CANNOT LEAD HEARTS UNTIL HEARTS ARE BROKEN.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 390, gW - 36, 100,
      "SHOOT THE MOON: TAKE ALL 13 HEARTS AND THE QUEEN OF SPADES (26 PTS) TO GIVE EVERY OTHER PLAYER +26 INSTEAD!",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 500, gW - 36, 90,
      "SHARP AI TRACKS PLAYED CARDS, DETECTS VOIDS, HUNTS THE QUEEN, AND DEFENDS AGAINST MOON ATTEMPTS.",
      1, 0);
}

// Hand card grid geometry (up to 13 cards in 2 rows: 7 top, 6 bottom)
struct HandCardBox {
  int x, y, w, h;
  uint8_t card;
};

int layoutHand(HandCardBox* out) {
  const h::Hand& hand = gGame.hands[0];
  const int n = hand.count;
  if (n <= 0) return 0;

  const int topRow = (n > 7) ? 7 : n;
  const int botRow = (n > 7) ? (n - 7) : 0;
  const int gap = 6;
  const int padX = 12;
  const int cw = (gW - padX * 2 - gap * 6) / 7;
  const int ch = 84;
  const int baseY = gH - 188;

  int idx = 0;
  const int topTotalW = topRow * cw + (topRow - 1) * gap;
  const int topStartX = (gW - topTotalW) / 2;
  for (int i = 0; i < topRow; ++i) {
    out[idx++] = {topStartX + i * (cw + gap), baseY, cw, ch, hand.cards[i]};
  }
  if (botRow > 0) {
    const int botTotalW = botRow * cw + (botRow - 1) * gap;
    const int botStartX = (gW - botTotalW) / 2;
    for (int i = 0; i < botRow; ++i) {
      out[idx++] = {botStartX + i * (cw + gap), baseY + ch + 8, cw, ch, hand.cards[topRow + i]};
    }
  }
  return idx;
}

void drawScoreOverlay() {
  const int mx = 24, my = 100, mw = gW - 48, mh = gH - 220;
  gfx_fill_rect(mx, my, mw, mh, 0);
  gfx_rect(mx, my, mw, mh, 3, 1);

  const bool over = (gGame.phase == h::Phase::GameOver);
  char title[48];
  if (over) {
    if (h::isTied(gGame)) {
      std::snprintf(title, sizeof(title), "GAME OVER - TIED!");
    } else {
      std::snprintf(title, sizeof(title), "%s WINS!", kSeatNames[h::seatIndex(h::leader(gGame))]);
    }
  } else {
    std::snprintf(title, sizeof(title), "HAND %d COMPLETE", gGame.handNumber + 1);
  }
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, mx + 12, my + 16, mw - 24, 54, title, 1);

  int y = my + 82;
  if (gGame.lastHand.moon) {
    char mMsg[48];
    std::snprintf(mMsg, sizeof(mMsg), "%s SHOT THE MOON!", kSeatNames[h::seatIndex(gGame.lastHand.shooter)]);
    gfx_fill_rect(mx + 18, y, mw - 36, 36, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, mx + 22, y, mw - 44, 36, mMsg, 0);
    y += 48;
  }

  // Table header
  xui_draw_fitted_centered(XSLATE_FONT_TILE, mx + 16, y, 110, 26, "PLAYER", 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, mx + 130, y, 90, 26, "HAND", 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, mx + mw - 110, y, 94, 26, "TOTAL", 1);
  y += 28;
  gfx_fill_rect(mx + 16, y, mw - 32, 2, 1);
  y += 10;

  for (int s = 0; s < h::kSeats; ++s) {
    char hPts[16], tPts[16];
    std::snprintf(hPts, sizeof(hPts), "+%d", gGame.lastHand.scored[s]);
    std::snprintf(tPts, sizeof(tPts), "%d", gGame.total[s]);
    xui_draw_fitted_centered(XSLATE_FONT_UI, mx + 16, y, 110, 38, kSeatNames[s], 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, mx + 130, y, 90, 38, hPts, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, mx + mw - 110, y, 94, 38, tPts, 1);
    y += 44;
  }

  const int btnY = my + mh - 68;
  if (over) {
    xui_draw_button(mx + 18, btnY, (mw - 46) / 2, 52, "NEW GAME", 1, XSLATE_FONT_UI);
    xui_draw_button(mx + 28 + (mw - 46) / 2, btnY, (mw - 46) / 2, 52, "MENU", 0, XSLATE_FONT_UI);
  } else {
    xui_draw_button(mx + 24, btnY, mw - 48, 52, "NEXT HAND", 1, XSLATE_FONT_UI);
  }
}

void drawPlaying() {
  gfx_clear(0);
  // Header
  xui_draw_button(12, 10, 88, 38, "< MENU", 0, XSLATE_FONT_TILE);
  xui_draw_button(gW - 90, 10, 78, 38, "RULES", 0, XSLATE_FONT_TILE);

  char hdr[48];
  std::snprintf(hdr, sizeof(hdr), "HAND %d - %s", gGame.handNumber + 1,
                gGame.heartsBroken ? "HEARTS BROKEN" : "HEARTS");
  xui_draw_fitted_centered(XSLATE_FONT_UI, 104, 10, gW - 200, 38, hdr, 1);

  // Scoreboard strip (4 seats)
  const int sbW = (gW - 24) / 4;
  for (int s = 0; s < h::kSeats; ++s) {
    const int sx = 12 + s * sbW;
    const bool active = (gGame.phase == h::Phase::Playing && h::seatIndex(gGame.turn) == s);
    gfx_fill_rect(sx, 54, sbW - 2, 42, active ? 1 : 0);
    gfx_rect(sx, 54, sbW - 2, 42, 2, 1);
    char l1[24], l2[24];
    std::snprintf(l1, sizeof(l1), "%s", kSeatNames[s]);
    std::snprintf(l2, sizeof(l2), "%d (+%d)", gGame.total[s], gGame.taken[s]);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, sx + 2, 56, sbW - 6, 18, l1, active ? 0 : 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, sx + 2, 74, sbW - 6, 20, l2, active ? 0 : 1);
  }

  if (gGame.phase == h::Phase::HandOver || gGame.phase == h::Phase::GameOver) {
    drawScoreOverlay();
    return;
  }

  // Table center area
  const int tblTop = 104;
  const int tblH = (gH - 224) - tblTop;
  const int cx = gW / 2;
  const int cy = tblTop + tblH / 2;
  gfx_rect(12, tblTop, gW - 24, tblH, 2, 1);

  if (gGame.phase == h::Phase::Passing) {
    char pTitle[40];
    std::snprintf(pTitle, sizeof(pTitle), "%s", kPassNames[static_cast<int>(gGame.passDirection())]);
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, 24, tblTop + 26, gW - 48, 56, pTitle, 1);
    xui_draw_wrapped(XSLATE_FONT_UI, 36, tblTop + 92, gW - 72, 64,
                     "SELECT 3 CARDS FROM YOUR HAND BELOW, THEN TAP PASS.", 1, 1);
    char pBtn[32];
    std::snprintf(pBtn, sizeof(pBtn), "PASS 3 CARDS (%d/3)", gPassSelCount);
    xui_draw_button(gW / 2 - 140, tblTop + tblH - 72, 280, 52, pBtn, gPassSelCount == 3 ? 1 : 0, XSLATE_FONT_UI);
  } else {
    // Draw 4 compass trick slots
    const int cw = 72, ch = 96;
    const int posX[4] = {cx - cw / 2, cx - cw - 52, cx - cw / 2, cx + 52};
    const int posY[4] = {cy + 26, cy - ch / 2, cy - ch - 26, cy - ch / 2};

    for (int s = 0; s < h::kSeats; ++s) {
      const uint8_t c = gGame.trick.played[s];
      const bool won = (gGame.phase == h::Phase::TrickTaken && h::seatIndex(gGame.trick.winner()) == s);
      if (c != h::kNoCard) {
        drawCard(posX[s], posY[s], cw, ch, c, won, false, false);
      } else {
        gfx_rect(posX[s], posY[s], cw, ch, 1, 1);
        xui_draw_fitted_centered(XSLATE_FONT_TILE, posX[s], posY[s], cw, ch, kSeatNames[s], 1);
      }
    }

    if (gGame.phase == h::Phase::TrickTaken) {
      char winMsg[48];
      std::snprintf(winMsg, sizeof(winMsg), "%s TAKES TRICK (+%d) - TAP",
                    kSeatNames[h::seatIndex(gGame.trick.winner())], gGame.trick.points());
      xui_draw_fitted_centered(XSLATE_FONT_TILE, 16, tblTop + tblH - 28, gW - 32, 24, winMsg, 1);
    }
  }

  // Prompt strip above hand
  const int promptY = gH - 216;
  const char* prompt = gStatus;
  if (gGame.phase == h::Phase::Passing) {
    prompt = "TAP 3 CARDS TO PASS";
  } else if (gGame.phase == h::Phase::TrickTaken) {
    prompt = "TAP TABLE TO CONTINUE";
  } else if (gGame.turn == h::Seat::South) {
    prompt = (gGame.trick.empty() && gGame.firstTrick()) ? "LEAD THE 2 OF CLUBS" : "YOUR TURN - TAP A LEGAL CARD";
  } else {
    prompt = "OPPONENTS PLAYING...";
  }
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 12, promptY, gW - 24, 22, prompt, 1);

  // Human hand
  HandCardBox boxes[h::kHandSize];
  const int n = layoutHand(boxes);
  for (int i = 0; i < n; ++i) {
    const uint8_t c = boxes[i].card;
    bool sel = false;
    bool dim = false;
    bool hi = isReceivedCard(c);
    if (gGame.phase == h::Phase::Passing) {
      sel = isPassSelected(c);
    } else if (gGame.phase == h::Phase::Playing && gGame.turn == h::Seat::South) {
      dim = !h::isLegalPlay(gGame, h::Seat::South, c);
    }
    drawCard(boxes[i].x, boxes[i].y, boxes[i].w, boxes[i].h, c, sel, dim, hi);
  }
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void handleTitleTap(int x, int y) {
  const int bx = 52, bw = gW - 104, bh = 56, gap = 14;
  int cy = 216;
  if (gHasSave) {
    if (hit(x, y, bx, cy, bw, bh)) {
      gScreen = Screen::Playing;
      gNextActionMs = sys_millis() + 300;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    cy += bh + gap;
  }
  if (hit(x, y, bx, cy, bw, bh)) {
    startNewGame();
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    gSkill = (gSkill == h::Skill::Sharp) ? h::Skill::Rookie : h::Skill::Sharp;
    requestDraw();
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    gRulesBack = Screen::Title;
    gScreen = Screen::Rules;
    requestDraw(XSLATE_REFRESH_FULL);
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

  if (gGame.phase == h::Phase::HandOver || gGame.phase == h::Phase::GameOver) {
    const int mx = 24, my = 100, mw = gW - 48, mh = gH - 220;
    const int btnY = my + mh - 68;
    if (gGame.phase == h::Phase::GameOver) {
      if (hit(x, y, mx + 18, btnY, (mw - 46) / 2, 52)) {
        startNewGame();
        requestDraw(XSLATE_REFRESH_FULL);
      } else if (hit(x, y, mx + 28 + (mw - 46) / 2, btnY, (mw - 46) / 2, 52)) {
        gScreen = Screen::Title;
        requestDraw(XSLATE_REFRESH_FULL);
      }
    } else {
      if (hit(x, y, mx + 24, btnY, mw - 48, 52)) {
        h::nextHand(gGame, gSeed);
        clearPassSel();
        if (gGame.phase == h::Phase::Passing) fillAiPasses();
        gNextActionMs = sys_millis() + 300;
        saveState();
        requestDraw(XSLATE_REFRESH_FULL);
      }
    }
    return;
  }

  if (gGame.phase == h::Phase::TrickTaken) {
    h::sweepTrick(gGame);
    gNextActionMs = sys_millis() + 260;
    saveState();
    requestDraw();
    return;
  }

  if (gGame.phase == h::Phase::Passing) {
    const int tblTop = 104;
    const int tblH = (gH - 224) - tblTop;
    if (gPassSelCount == 3 && hit(x, y, gW / 2 - 140, tblTop + tblH - 72, 280, 52)) {
      if (h::setPass(gGame, h::Seat::South, gPassSel, 3) && h::passReady(gGame)) {
        h::commitPass(gGame);
        clearPassSel();
        gNextActionMs = sys_millis() + 350;
        saveState();
        requestDraw(XSLATE_REFRESH_FULL);
      }
      return;
    }
  }

  // Hand tap
  HandCardBox boxes[h::kHandSize];
  const int n = layoutHand(boxes);
  for (int i = 0; i < n; ++i) {
    if (hit(x, y, boxes[i].x, boxes[i].y, boxes[i].w, boxes[i].h)) {
      if (gGame.phase == h::Phase::Passing) {
        togglePassCard(boxes[i].card);
        requestDraw();
      } else if (gGame.phase == h::Phase::Playing && gGame.turn == h::Seat::South) {
        if (h::playCard(gGame, boxes[i].card)) {
          gNextActionMs = sys_millis() + 280;
          saveState();
          requestDraw();
        }
      }
      return;
    }
  }
}

void stepAi() {
  if (gScreen != Screen::Playing) return;
  const int32_t now = sys_millis();
  if (now < gNextActionMs) return;

  if (gGame.phase == h::Phase::TrickTaken) {
    // Auto-sweep after 1.6s if user doesn't tap
    if (now >= gNextActionMs + 1300) {
      h::sweepTrick(gGame);
      gNextActionMs = now + 260;
      saveState();
      requestDraw();
    }
    return;
  }

  if (gGame.phase == h::Phase::Playing && gGame.turn != h::Seat::South) {
    h::Observation obs{};
    h::observe(gGame, gGame.turn, obs);
    const uint8_t card = h::decidePlay(obs, gSkill, gSeed);
    if (h::playCard(gGame, card)) {
      gNextActionMs = now + 280;
      saveState();
      requestDraw();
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
  stepAi();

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
