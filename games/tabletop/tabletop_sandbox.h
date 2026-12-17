#pragma once

#include "tabletop_common.h"
#include "SandboxCore.h"

namespace tt {

inline sandbox::SandboxState gSbx{};
inline bool gSbxInitDone = false;

inline void sbxEnsureInit() {
  if (!gSbxInitDone) {
    gSbx = sandbox::makeDefault(nextSeed());
    gSbxInitDone = true;
  }
}

inline const char* sbxCardRank(uint8_t card) {
  static constexpr const char* kR[13] = {"A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "J", "Q", "K"};
  return kR[cards::rankOf(card) % 13];
}

inline const char* sbxCardSuit(uint8_t card) {
  switch (cards::suitOf(card)) {
    case cards::Suit::Spades: return "S";
    case cards::Suit::Hearts: return "H";
    case cards::Suit::Diamonds: return "D";
    case cards::Suit::Clubs: return "C";
  }
  return "?";
}

inline void sbxDrawCardBox(int x, int y, int w, int h, uint8_t card, bool hidden) {
  if (hidden) {
    xui_fill_dither(x, y, w, h, 1);
    gfx_rect(x, y, w, h, 2, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, x, y, w, h, "?", 1);
    return;
  }
  gfx_fill_rect(x, y, w, h, 0);
  gfx_rect(x, y, w, h, 2, 1);
  if (card == cards::kNoCard) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, x, y, w, h, "-", 1);
    return;
  }
  char txt[12];
  std::snprintf(txt, sizeof(txt), "%s%s", sbxCardRank(card), sbxCardSuit(card));
  xui_draw_fitted_centered(XSLATE_FONT_UI, x + 2, y + 4, w - 4, h - 8, txt, 1);
}

inline void sbxDraw() {
  sbxEnsureInit();
  gfx_clear(0);
  xui_draw_button(12, 10, 88, 38, "< HUB", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 104, 10, gW - 120, 38, "TABLETOP SANDBOX", 1);

  // 4 Tool Tabs
  const char* tabs[4] = {"DICE", "CARDS", "SCORES", "BOARD"};
  const int tw = (gW - 24 - 12) / 4;
  for (int i = 0; i < 4; ++i) {
    xui_draw_button(12 + i * (tw + 4), 56, tw, 42, tabs[i],
                    static_cast<int>(gSbx.mode) == i ? 1 : 0, XSLATE_FONT_TILE);
  }

  if (gSbx.mode == sandbox::ToolMode::Dice) {
    char sumStr[48];
    std::snprintf(sumStr, sizeof(sumStr), "D%d  ·  SUM: %d", static_cast<int>(gSbx.dieType), gSbx.lastRollSum);
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, 114, gW - 40, 56, sumStr, 1);

    char hist[64];
    std::snprintf(hist, sizeof(hist), "RECENT: %d, %d, %d",
                  gSbx.rollHistory[0], gSbx.rollHistory[1], gSbx.rollHistory[2]);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, 174, gW - 40, 24, hist, 1);

    // Dice grid (3 cols x 2 rows)
    const int ds = 96, gap = 18;
    const int gridW = ds * 3 + gap * 2;
    const int ox = (gW - gridW) / 2, oy = 220;
    for (int i = 0; i < gSbx.diceCount; ++i) {
      const int r = i / 3, c = i % 3;
      const int dx = ox + c * (ds + gap);
      const int dy = oy + r * (ds + gap + 18);
      const bool held = (gSbx.heldMask & (1u << i)) != 0;
      if (gSbx.dieType == sandbox::DieType::D6) {
        drawPipDie(dx, dy, ds, gSbx.diceValues[i], held);
      } else {
        gfx_fill_rect(dx, dy, ds, ds, held ? 1 : 0);
        gfx_rect(dx, dy, ds, ds, 3, 1);
        char v[8];
        std::snprintf(v, sizeof(v), "%d", gSbx.diceValues[i]);
        xui_draw_fitted_centered(XSLATE_FONT_LARGE, dx + 4, dy + 4, ds - 8, ds - 8, v, held ? 0 : 1);
      }
      if (held) {
        xui_draw_fitted_centered(XSLATE_FONT_TILE, dx, dy + ds + 2, ds, 18, "HELD", 1);
      }
    }

    // Controls
    const int cy = gH - 148;
    const int cw = (gW - 44) / 3;
    xui_draw_button(14, cy, cw, 50, "- DIE", 0, XSLATE_FONT_UI);
    xui_draw_button(22 + cw, cy, cw, 50, "+ DIE", 0, XSLATE_FONT_UI);
    char tLbl[16];
    std::snprintf(tLbl, sizeof(tLbl), "TYPE: D%d", static_cast<int>(gSbx.dieType));
    xui_draw_button(30 + cw * 2, cy, cw, 50, tLbl, 0, XSLATE_FONT_TILE);

    xui_draw_button(14, gH - 82, gW - 28, 62, "ROLL DICE", 1, XSLATE_FONT_LARGE);
  } else if (gSbx.mode == sandbox::ToolMode::Cards) {
    char dStr[48];
    std::snprintf(dStr, sizeof(dStr), "DECK: %d LEFT  ·  HAND: %d / 5", gSbx.deckCount, gSbx.handCount);
    xui_draw_fitted_centered(XSLATE_FONT_UI, 16, 114, gW - 32, 34, dStr, 1);

    // Deck & Discard piles
    const int pw = 110, ph = 148;
    const int px1 = gW / 2 - pw - 20;
    const int px2 = gW / 2 + 20;
    gfx_fill_rect(px1, 164, pw, ph, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, px1, 164, pw, ph, "DECK", 0);
    sbxDrawCardBox(px2, 164, pw, ph, gSbx.discardTop, false);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, px2, 316, pw, 22, "DISCARD", 1);

    // Hand (up to 5 cards, tap to discard)
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 16, 356, gW - 32, 24,
                             gSbx.handHidden ? "HAND HIDDEN (TAP SHOW)" : "YOUR HAND (TAP CARD TO DISCARD)", 1);
    const int cw = (gW - 24 - 24) / 5;
    const int ch = 116;
    for (int i = 0; i < gSbx.handCount; ++i) {
      sbxDrawCardBox(12 + i * (cw + 6), 388, cw, ch, gSbx.hand[i], gSbx.handHidden);
    }

    // Actions
    const int r1 = gH - 150, r2 = gH - 82;
    const int bw2 = (gW - 38) / 2;
    const int bw3 = (gW - 44) / 3;
    xui_draw_button(14, r1, bw2, 54, "DRAW CARD", 1, XSLATE_FONT_UI);
    xui_draw_button(24 + bw2, r1, bw2, 54, gSbx.handHidden ? "SHOW HAND" : "HIDE HAND", 0, XSLATE_FONT_UI);

    xui_draw_button(14, r2, bw3, 54, "SHUFFLE", 0, XSLATE_FONT_TILE);
    xui_draw_button(22 + bw3, r2, bw3, 54, "DISCARD ALL", 0, XSLATE_FONT_TILE);
    xui_draw_button(30 + bw3 * 2, r2, bw3, 54, "RESET DECK", 0, XSLATE_FONT_TILE);
  } else if (gSbx.mode == sandbox::ToolMode::Counters) {
    const int rowH = 118;
    for (int p = 0; p < sandbox::kMaxPlayers; ++p) {
      const int ry = 114 + p * (rowH + 10);
      const bool act = (gSbx.activePlayer == p);
      gfx_rect(14, ry, gW - 28, rowH, act ? 4 : 2, 1);

      char pHdr[32];
      std::snprintf(pHdr, sizeof(pHdr), "%sPLAYER %d", act ? "* " : "", p + 1);
      xui_draw_fitted_centered(XSLATE_FONT_TILE, 22, ry + 6, 140, 26, pHdr, 1);

      char sc[16];
      std::snprintf(sc, sizeof(sc), "%d", gSbx.scores[p]);
      xui_draw_fitted_centered(XSLATE_FONT_LARGE, 22, ry + 36, 140, 72, sc, 1);

      const int bx = 172;
      const int bw = (gW - bx - 22 - 18) / 4;
      xui_draw_button(bx, ry + 26, bw, 66, "-5", 0, XSLATE_FONT_UI);
      xui_draw_button(bx + (bw + 6), ry + 26, bw, 66, "-1", 0, XSLATE_FONT_UI);
      xui_draw_button(bx + (bw + 6) * 2, ry + 26, bw, 66, "+1", 0, XSLATE_FONT_UI);
      xui_draw_button(bx + (bw + 6) * 3, ry + 26, bw, 66, "+5", 0, XSLATE_FONT_UI);
    }

    const int by = gH - 76, bw = (gW - 44) / 3;
    xui_draw_button(14, by, bw, 54, "NEXT TURN", 1, XSLATE_FONT_TILE);
    xui_draw_button(22 + bw, by, bw, 54, "RESET 20", 0, XSLATE_FONT_TILE);
    xui_draw_button(30 + bw * 2, by, bw, 54, "RESET 0", 0, XSLATE_FONT_TILE);
  } else if (gSbx.mode == sandbox::ToolMode::Board) {
    const int span = (gW - 28 < gH - 250) ? (gW - 28) : (gH - 250);
    const int cell = span / 8;
    const int bx = (gW - cell * 8) / 2, by = 110;

    for (int r = 0; r < 8; ++r) {
      for (int c = 0; c < 8; ++c) {
        const int x = bx + c * cell, y = by + r * cell;
        if ((r + c) & 1) xui_fill_dither(x, y, cell, cell, 0);
        else gfx_fill_rect(x, y, cell, cell, 0);
        gfx_rect(x, y, cell, cell, 1, 1);
      }
    }
    gfx_rect(bx, by, cell * 8, cell * 8, 3, 1);

    for (int i = 0; i < gSbx.tokenCount; ++i) {
      const int r = gSbx.tokens[i].pos / 8;
      const int c = gSbx.tokens[i].pos % 8;
      const int cx = bx + c * cell + cell / 2;
      const int cy = by + r * cell + cell / 2;
      xui_draw_ring_disc(cx, cy, cell / 2 - 6, 3, gSbx.tokens[i].color ? 1 : 0);
      if (gSbx.selectedToken == i) {
        gfx_rect(bx + c * cell + 2, by + r * cell + 2, cell - 4, cell - 4, 3, 1);
      }
    }

    xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, gH - 122, gW - 28, 24,
                             "TAP EMPTY: SPAWN  ·  TAP TOKEN: MOVE / TAP AGAIN: REMOVE", 1);

    const int cy = gH - 82, bw = (gW - 44) / 3;
    xui_draw_button(14, cy, bw, 54, gSbx.spawnColor ? "SPAWN: BLK" : "SPAWN: WHT", 1, XSLATE_FONT_TILE);
    xui_draw_button(22 + bw, cy, bw, 54, "CHECKERS", 0, XSLATE_FONT_TILE);
    xui_draw_button(30 + bw * 2, cy, bw, 54, "CLEAR", 0, XSLATE_FONT_TILE);
  }
}

inline void sbxTap(int x, int y) {
  sbxEnsureInit();
  // Tabs
  const int tw = (gW - 24 - 12) / 4;
  if (y >= 56 && y < 98) {
    for (int i = 0; i < 4; ++i) {
      if (hit(x, y, 12 + i * (tw + 4), 56, tw, 42)) {
        gSbx.mode = static_cast<sandbox::ToolMode>(i);
        requestDraw();
        return;
      }
    }
  }

  if (gSbx.mode == sandbox::ToolMode::Dice) {
    const int ds = 96, gap = 18;
    const int gridW = ds * 3 + gap * 2;
    const int ox = (gW - gridW) / 2, oy = 220;
    for (int i = 0; i < gSbx.diceCount; ++i) {
      const int r = i / 3, c = i % 3;
      if (hit(x, y, ox + c * (ds + gap), oy + r * (ds + gap + 18), ds, ds)) {
        sandbox::toggleHoldDie(gSbx, i);
        requestDraw();
        return;
      }
    }
    const int cy = gH - 148, cw = (gW - 44) / 3;
    if (hit(x, y, 14, cy, cw, 50)) { sandbox::removeDie(gSbx); requestDraw(); return; }
    if (hit(x, y, 22 + cw, cy, cw, 50)) { sandbox::addDie(gSbx); requestDraw(); return; }
    if (hit(x, y, 30 + cw * 2, cy, cw, 50)) { sandbox::cycleDieType(gSbx); requestDraw(); return; }
    if (hit(x, y, 14, gH - 82, gW - 28, 62)) { sandbox::rollDice(gSbx); requestDraw(); return; }
  } else if (gSbx.mode == sandbox::ToolMode::Cards) {
    const int cw = (gW - 24 - 24) / 5, ch = 116;
    if (!gSbx.handHidden) {
      for (int i = 0; i < gSbx.handCount; ++i) {
        if (hit(x, y, 12 + i * (cw + 6), 388, cw, ch)) {
          sandbox::discardCard(gSbx, i);
          requestDraw();
          return;
        }
      }
    }
    const int r1 = gH - 150, r2 = gH - 82;
    const int bw2 = (gW - 38) / 2, bw3 = (gW - 44) / 3;
    if (hit(x, y, 14, r1, bw2, 54)) { sandbox::drawCard(gSbx); requestDraw(); return; }
    if (hit(x, y, 24 + bw2, r1, bw2, 54)) { sandbox::toggleHandHidden(gSbx); requestDraw(); return; }
    if (hit(x, y, 14, r2, bw3, 54)) { sandbox::shuffleDeck(gSbx); requestDraw(); return; }
    if (hit(x, y, 22 + bw3, r2, bw3, 54)) { sandbox::discardHand(gSbx); requestDraw(); return; }
    if (hit(x, y, 30 + bw3 * 2, r2, bw3, 54)) { sandbox::initDeck(gSbx); requestDraw(); return; }
  } else if (gSbx.mode == sandbox::ToolMode::Counters) {
    const int rowH = 118;
    const int bx = 172;
    const int bw = (gW - bx - 22 - 18) / 4;
    const int deltas[4] = {-5, -1, 1, 5};
    for (int p = 0; p < sandbox::kMaxPlayers; ++p) {
      const int ry = 114 + p * (rowH + 10);
      for (int d = 0; d < 4; ++d) {
        if (hit(x, y, bx + d * (bw + 6), ry + 26, bw, 66)) {
          sandbox::changeScore(gSbx, p, deltas[d]);
          requestDraw();
          return;
        }
      }
    }
    const int by = gH - 76, bw3 = (gW - 44) / 3;
    if (hit(x, y, 14, by, bw3, 54)) { sandbox::nextPlayer(gSbx); requestDraw(); return; }
    if (hit(x, y, 22 + bw3, by, bw3, 54)) { sandbox::resetScores(gSbx, 20); requestDraw(); return; }
    if (hit(x, y, 30 + bw3 * 2, by, bw3, 54)) { sandbox::resetScores(gSbx, 0); requestDraw(); return; }
  } else if (gSbx.mode == sandbox::ToolMode::Board) {
    const int cy = gH - 82, bw = (gW - 44) / 3;
    if (hit(x, y, 14, cy, bw, 54)) { sandbox::toggleSpawnColor(gSbx); requestDraw(); return; }
    if (hit(x, y, 22 + bw, cy, bw, 54)) { sandbox::setupCheckersPreset(gSbx); requestDraw(); return; }
    if (hit(x, y, 30 + bw * 2, cy, bw, 54)) { sandbox::clearTokens(gSbx); requestDraw(); return; }

    const int span = (gW - 28 < gH - 250) ? (gW - 28) : (gH - 250);
    const int cell = span / 8;
    const int bx = (gW - cell * 8) / 2, by = 110;
    if (x >= bx && x < bx + cell * 8 && y >= by && y < by + cell * 8) {
      const uint8_t pos = static_cast<uint8_t>(((y - by) / cell) * 8 + ((x - bx) / cell));
      const int existing = sandbox::findTokenAt(gSbx, pos);
      if (gSbx.selectedToken >= 0) {
        if (existing == gSbx.selectedToken) {
          sandbox::removeToken(gSbx, gSbx.selectedToken);
          gSbx.selectedToken = -1;
        } else if (existing < 0) {
          sandbox::moveToken(gSbx, gSbx.selectedToken, pos);
          gSbx.selectedToken = -1;
        } else {
          gSbx.selectedToken = static_cast<int8_t>(existing);
        }
      } else {
        if (existing >= 0) {
          gSbx.selectedToken = static_cast<int8_t>(existing);
        } else {
          sandbox::spawnToken(gSbx, pos, gSbx.spawnColor);
        }
      }
      requestDraw();
    }
  }
}

}  // namespace tt
