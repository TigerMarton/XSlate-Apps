#pragma once

#include "tabletop_games_a.h"

namespace tt {

inline dobutsu::Game gDob{};
inline backgammon::Game gBg{};
inline santorini::State gSan{};
inline quoridor::State gQuo{};
inline dominoes::State gDom{};

inline int8_t gDobSel = 127;  // 0..11 board, -1/-2/-3 reserve drop, 127 none
inline int8_t gBgSel = 127;   // 0..23 point, -1 bar, 127 none

// ===========================================================================
// 5. DOBUTSU SHOGI
// ===========================================================================
inline void dobInit() {
  dobutsu::initGame(gDob);
  gDobSel = 127;
  gAiPending = false;
}

inline bool dobIsMyTurn() {
  if (gDob.isOver) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const auto myP = (gMySeat == 0) ? dobutsu::Player::P1 : dobutsu::Player::P2;
  return gDob.turn == myP;
}

inline const char* dobLabel(dobutsu::PieceType t) {
  switch (t) {
    case dobutsu::PieceType::Lion: return "LION";
    case dobutsu::PieceType::Giraffe: return "GIR";
    case dobutsu::PieceType::Elephant: return "ELE";
    case dobutsu::PieceType::Chick: return "CHK";
    case dobutsu::PieceType::Hen: return "HEN";
    default: return "";
  }
}

inline void dobDraw() {
  char st[64];
  if (gDob.isOver) {
    std::snprintf(st, sizeof(st), "PLAYER %d WINS!", gDob.winner == dobutsu::Player::P1 ? 1 : 2);
  } else {
    std::snprintf(st, sizeof(st), "P%d TURN · TAP PIECE OR RESERVE",
                  gDob.turn == dobutsu::Player::P1 ? 1 : 2);
  }
  drawGameHeader("DOBUTSU SHOGI", st);

  // P2 Reserve strip (top)
  const int resW = (gW - 44) / 3;
  const char* rNames[3] = {"GIR", "ELE", "CHK"};
  for (int i = 0; i < 3; ++i) {
    char lbl[24];
    std::snprintf(lbl, sizeof(lbl), "P2 %s x%d", rNames[i], gDob.reserves[1][i]);
    const int8_t dropIdx = static_cast<int8_t>(-(i + 1));
    const bool sel = (gDob.turn == dobutsu::Player::P2 && gDobSel == dropIdx);
    xui_draw_button(14 + i * (resW + 8), 88, resW, 44, lbl, sel ? 1 : 0, XSLATE_FONT_TILE);
  }

  // 3x4 Board
  const int cellH = (gH - 310) / 4;
  const int cellW = (gW - 72) / 3;
  const int cell = cellW < cellH ? cellW : cellH;
  const int bx = (gW - cell * 3) / 2;
  const int by = 144;

  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 3; ++c) {
      const int idx = r * 3 + c;
      const int x = bx + c * cell, y = by + r * cell;
      gfx_fill_rect(x, y, cell, cell, 0);
      gfx_rect(x, y, cell, cell, (gDobSel == idx) ? 4 : 2, 1);

      if (dobIsMyTurn() && gDobSel != 127) {
        dobutsu::Move m{gDobSel, static_cast<int8_t>(idx), false};
        dobutsu::Move mp{gDobSel, static_cast<int8_t>(idx), true};
        if (dobutsu::isLegalMove(gDob, m) || dobutsu::isLegalMove(gDob, mp)) {
          gfx_circle(x + cell / 2, y + cell / 2, cell / 2 - 6, 1);
          gfx_circle(x + cell / 2, y + cell / 2, cell / 2 - 7, 1);
        }
      }

      const dobutsu::Cell pc = gDob.board[idx];
      if (pc != 0) {
        const bool dark = dobutsu::isP1(pc);
        gfx_fill_rect(x + 10, y + 10, cell - 20, cell - 20, dark ? 1 : 0);
        gfx_rect(x + 10, y + 10, cell - 20, cell - 20, 2, 1);
        xui_draw_fitted_centered(XSLATE_FONT_UI, x + 12, y + 12, cell - 24, cell - 24,
                                 dobLabel(dobutsu::pieceType(pc)), dark ? 0 : 1);
      }
    }
  }
  gfx_rect(bx, by, cell * 3, cell * 4, 3, 1);

  // P1 Reserve strip (bottom)
  const int p1ResY = by + cell * 4 + 14;
  for (int i = 0; i < 3; ++i) {
    char lbl[24];
    std::snprintf(lbl, sizeof(lbl), "P1 %s x%d", rNames[i], gDob.reserves[0][i]);
    const int8_t dropIdx = static_cast<int8_t>(-(i + 1));
    const bool sel = (gDob.turn == dobutsu::Player::P1 && gDobSel == dropIdx);
    xui_draw_button(14 + i * (resW + 8), p1ResY, resW, 48, lbl, sel ? 1 : 0, XSLATE_FONT_TILE);
  }
  drawGameOverFooter(gDob.isOver);
}

inline void dobTap(int x, int y) {
  if (!dobIsMyTurn()) return;
  const int resW = (gW - 44) / 3;
  const int cellH = (gH - 310) / 4;
  const int cellW = (gW - 72) / 3;
  const int cell = cellW < cellH ? cellW : cellH;
  const int bx = (gW - cell * 3) / 2, by = 144;
  const int p1ResY = by + cell * 4 + 14;

  // Reserve tap
  const int seatIdx = (gDob.turn == dobutsu::Player::P1) ? 0 : 1;
  const int resY = (seatIdx == 0) ? p1ResY : 88;
  for (int i = 0; i < 3; ++i) {
    if (hit(x, y, 14 + i * (resW + 8), resY, resW, 48) && gDob.reserves[seatIdx][i] > 0) {
      const int8_t d = static_cast<int8_t>(-(i + 1));
      gDobSel = (gDobSel == d) ? 127 : d;
      requestDraw();
      return;
    }
  }

  if (x >= bx && x < bx + cell * 3 && y >= by && y < by + cell * 4) {
    const int idx = ((y - by) / cell) * 3 + ((x - bx) / cell);
    const dobutsu::Cell pc = gDob.board[idx];
    if (pc != 0 && dobutsu::pieceOwner(pc) == gDob.turn) {
      gDobSel = (gDobSel == idx) ? 127 : static_cast<int8_t>(idx);
      requestDraw();
      return;
    }
    if (gDobSel != 127) {
      dobutsu::Move mp{gDobSel, static_cast<int8_t>(idx), true};
      dobutsu::Move m{gDobSel, static_cast<int8_t>(idx), false};
      bool ok = dobutsu::applyMove(gDob, mp) || dobutsu::applyMove(gDob, m);
      if (ok) {
        gDobSel = 127;
        sendStateBuf(&gDob, sizeof(gDob));
        if (!gDob.isOver && gMode == PlayMode::Solo && gDob.turn == dobutsu::Player::P2) scheduleAi();
        requestDraw();
      }
    }
  }
}

inline void dobAiStep() {
  if (gDob.isOver || gDob.turn != dobutsu::Player::P2) return;
  auto diff = static_cast<dobutsu::Difficulty>(gDiff);
  auto m = dobutsu::chooseBotMove(gDob, diff, nextSeed());
  dobutsu::applyMove(gDob, m);
  requestDraw();
}

// ===========================================================================
// 6. BACKGAMMON
// ===========================================================================
inline void bgInit() {
  backgammon::initGame(gBg);
  gBgSel = 127;
  gAiPending = false;
}

inline bool bgIsMyTurn() {
  if (gBg.isOver) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const auto myP = (gMySeat == 0) ? backgammon::Player::White : backgammon::Player::Black;
  return gBg.turn == myP;
}

inline void bgPointRect(int pt, int& rx, int& ry, int& rw, int& rh) {
  // Top row: points 12..23 (left to right). Bottom row: points 11..0 (left to right).
  const int barW = 28;
  const int bw = gW - 24;
  rw = (bw - barW) / 12;
  rh = (gH - 270) / 2;
  const int topY = 96;
  const bool isTop = (pt >= 12);
  const int col = isTop ? (pt - 12) : (11 - pt);
  rx = 12 + col * rw + (col >= 6 ? barW : 0);
  ry = isTop ? topY : (topY + rh + 24);
}

inline void bgDraw() {
  char st[72];
  if (gBg.isOver) {
    std::snprintf(st, sizeof(st), "%s WINS!", gBg.winner == backgammon::Player::White ? "WHITE" : "BLACK");
  } else {
    std::snprintf(st, sizeof(st), "%s · PIP W:%d B:%d · OFF %d/%d",
                  gBg.turn == backgammon::Player::White ? "WHITE" : "BLACK",
                  backgammon::calculatePipCount(gBg, backgammon::Player::White),
                  backgammon::calculatePipCount(gBg, backgammon::Player::Black),
                  gBg.borneOff[0], gBg.borneOff[1]);
  }
  drawGameHeader("BACKGAMMON", st);

  // Legal destinations from gBgSel
  backgammon::Move legals[32];
  size_t nLegal = (bgIsMyTurn() && gBg.isRolled) ? backgammon::generateLegalMoves(gBg, legals, 32) : 0;

  // Draw 24 points
  for (int pt = 0; pt < 24; ++pt) {
    int rx, ry, rw, rh;
    bgPointRect(pt, rx, ry, rw, rh);
    const bool isTop = (pt >= 12);
    if ((pt & 1) == 0) xui_fill_dither(rx, ry, rw, rh, 0);
    else gfx_fill_rect(rx, ry, rw, rh, 0);

    bool isTarget = false;
    for (size_t i = 0; i < nLegal; ++i) {
      if (legals[i].from == gBgSel && legals[i].to == pt) { isTarget = true; break; }
    }
    gfx_rect(rx, ry, rw, rh, (gBgSel == pt || isTarget) ? 3 : 1, 1);

    const int8_t val = gBg.board[pt];
    if (val != 0) {
      const bool dark = (val < 0);
      const int cnt = val < 0 ? -val : val;
      const int shown = cnt > 5 ? 5 : cnt;
      const int r = (rw / 2) - 3;
      const int step = (rh - r * 2 - 8) / 5;
      for (int k = 0; k < shown; ++k) {
        const int cy = isTop ? (ry + r + 4 + k * step) : (ry + rh - r - 4 - k * step);
        xui_draw_ring_disc(rx + rw / 2, cy, r, 2, dark ? 1 : 0);
      }
      if (cnt > 5) {
        char cs[8];
        std::snprintf(cs, sizeof(cs), "%d", cnt);
        const int cy = isTop ? (ry + rh - 20) : (ry + 4);
        xui_draw_fitted_centered(XSLATE_FONT_TILE, rx, cy, rw, 18, cs, 1);
      }
    }
  }

  // Center bar
  const int barX = 12 + ((gW - 24 - 28) / 12) * 6;
  const int topY = 96, rh = (gH - 270) / 2;
  gfx_fill_rect(barX, topY, 28, rh * 2 + 24, gBgSel == backgammon::kFromBar ? 1 : 0);
  gfx_rect(barX, topY, 28, rh * 2 + 24, 2, 1);
  char bStr[16];
  std::snprintf(bStr, sizeof(bStr), "W%d\nB%d", gBg.bar[0], gBg.bar[1]);
  xui_draw_wrapped(XSLATE_FONT_TILE, barX + 2, topY + rh - 16, 24, 56, bStr, gBgSel == backgammon::kFromBar ? 0 : 1, 1);

  // Bottom dice & action bar
  const int botY = gH - 134;
  if (gBg.isRolled) {
    drawPipDie(16, botY, 48, gBg.dice[0], false);
    drawPipDie(72, botY, 48, gBg.dice[1], false);
    char ml[32];
    std::snprintf(ml, sizeof(ml), "MOVES: %d", gBg.moveCount);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 126, botY, 120, 48, ml, 1);

    bool canOff = false;
    for (size_t i = 0; i < nLegal; ++i) {
      if (legals[i].from == gBgSel && legals[i].to == backgammon::kToOff) { canOff = true; break; }
    }
    if (canOff) {
      xui_draw_button(gW - 180, botY, 166, 48, "BEAR OFF", 1, XSLATE_FONT_UI);
    } else if (bgIsMyTurn() && nLegal == 0) {
      xui_draw_button(gW - 180, botY, 166, 48, "PASS TURN", 1, XSLATE_FONT_UI);
    }
  } else if (bgIsMyTurn() && !gBg.isOver) {
    xui_draw_button(24, botY, gW - 48, 52, "ROLL DICE", 1, XSLATE_FONT_UI);
  }
  drawGameOverFooter(gBg.isOver);
}

inline void bgFinishTurnCheck() {
  sendStateBuf(&gBg, sizeof(gBg));
  if (!gBg.isOver && gMode == PlayMode::Solo && gBg.turn == backgammon::Player::Black) scheduleAi();
}

inline void bgTap(int x, int y) {
  if (!bgIsMyTurn()) return;
  const int botY = gH - 134;
  if (!gBg.isRolled) {
    if (hit(x, y, 24, botY, gW - 48, 52)) {
      backgammon::rollDice(gBg, nextSeed());
      gBgSel = (gBg.bar[static_cast<int>(gBg.turn)] > 0) ? backgammon::kFromBar : 127;
      backgammon::Move legals[32];
      if (backgammon::generateLegalMoves(gBg, legals, 32) == 0) {
        setToast("NO LEGAL MOVES - TAP PASS");
      }
      sendStateBuf(&gBg, sizeof(gBg));
      requestDraw();
    }
    return;
  }

  backgammon::Move legals[32];
  size_t nLegal = backgammon::generateLegalMoves(gBg, legals, 32);
  if (nLegal == 0 && hit(x, y, gW - 180, botY, 166, 48)) {
    backgammon::passTurn(gBg);
    gBgSel = 127;
    bgFinishTurnCheck();
    requestDraw();
    return;
  }

  // Bear off button
  if (hit(x, y, gW - 180, botY, 166, 48)) {
    for (size_t i = 0; i < nLegal; ++i) {
      if (legals[i].from == gBgSel && legals[i].to == backgammon::kToOff) {
        if (backgammon::applyMove(gBg, legals[i])) {
          gBgSel = (gBg.bar[static_cast<int>(gBg.turn)] > 0) ? backgammon::kFromBar : 127;
          bgFinishTurnCheck();
          requestDraw();
        }
        return;
      }
    }
  }

  // Bar tap
  const int barX = 12 + ((gW - 24 - 28) / 12) * 6;
  const int topY = 96, rh = (gH - 270) / 2;
  if (hit(x, y, barX, topY, 28, rh * 2 + 24) && gBg.bar[static_cast<int>(gBg.turn)] > 0) {
    gBgSel = backgammon::kFromBar;
    requestDraw();
    return;
  }

  // Point tap
  for (int pt = 0; pt < 24; ++pt) {
    int rx, ry, rw, rh2;
    bgPointRect(pt, rx, ry, rw, rh2);
    if (!hit(x, y, rx, ry, rw, rh2)) continue;

    // Try moving from gBgSel to pt
    if (gBgSel != 127) {
      for (size_t i = 0; i < nLegal; ++i) {
        if (legals[i].from == gBgSel && legals[i].to == pt) {
          if (backgammon::applyMove(gBg, legals[i])) {
            gBgSel = (gBg.bar[static_cast<int>(gBg.turn)] > 0) ? backgammon::kFromBar : 127;
            bgFinishTurnCheck();
            requestDraw();
          }
          return;
        }
      }
    }
    // Otherwise select pt if own checker
    const bool own = (gBg.turn == backgammon::Player::White) ? (gBg.board[pt] > 0) : (gBg.board[pt] < 0);
    if (own && gBg.bar[static_cast<int>(gBg.turn)] == 0) {
      gBgSel = (gBgSel == pt) ? 127 : static_cast<int8_t>(pt);
      requestDraw();
    }
    return;
  }
}

inline void bgAiStep() {
  if (gBg.isOver || gBg.turn != backgammon::Player::Black) return;
  if (!gBg.isRolled) {
    backgammon::rollDice(gBg, nextSeed());
    scheduleAi(320);
    requestDraw();
    return;
  }
  backgammon::Move legals[32];
  if (backgammon::generateLegalMoves(gBg, legals, 32) == 0) {
    backgammon::passTurn(gBg);
    requestDraw();
    return;
  }
  auto diff = static_cast<backgammon::Difficulty>(gDiff);
  auto m = backgammon::chooseBotMove(gBg, diff, nextSeed());
  if (!backgammon::applyMove(gBg, m)) {
    backgammon::applyMove(gBg, legals[0]);
  }
  if (!gBg.isOver && gBg.turn == backgammon::Player::Black) scheduleAi(340);
  requestDraw();
}

// ===========================================================================
// 7. SANTORINI
// ===========================================================================
inline void sanInit() {
  santorini::initGame(gSan);
  gSan.mode = (gMode == PlayMode::Solo) ? santorini::Mode::Solo
              : (gMode == PlayMode::PassPlay ? santorini::Mode::TwoPlayer : santorini::Mode::Nearby);
  gAiPending = false;
}

inline bool sanIsMyTurn() {
  if (gSan.phase == santorini::Phase::GameOver) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const auto myP = (gMySeat == 0) ? santorini::Player::White : santorini::Player::Black;
  return gSan.turn == myP;
}

inline void sanDraw() {
  char st[64];
  if (gSan.phase == santorini::Phase::GameOver) {
    std::snprintf(st, sizeof(st), "%s WINS!", gSan.winner == santorini::Player::White ? "WHITE" : "BLACK");
  } else {
    const char* ph = (gSan.phase == santorini::Phase::SelectWorker) ? "SELECT WORKER"
                     : (gSan.phase == santorini::Phase::SelectMove ? "TAP MOVE CELL" : "TAP BUILD CELL");
    std::snprintf(st, sizeof(st), "%s · %s", gSan.turn == santorini::Player::White ? "WHITE" : "BLACK", ph);
  }
  drawGameHeader("SANTORINI", st);

  const int span = (gW - 36 < gH - 230) ? (gW - 36) : (gH - 230);
  const int cell = span / 5;
  const int bx = (gW - cell * 5) / 2, by = 104;

  for (int r = 0; r < 5; ++r) {
    for (int c = 0; c < 5; ++c) {
      const int idx = r * 5 + c;
      const int x = bx + c * cell, y = by + r * cell;
      const uint8_t lvl = gSan.board[idx];
      gfx_fill_rect(x, y, cell, cell, 0);
      gfx_rect(x, y, cell, cell, 1, 1);

      // Draw stacked tower tiers
      if (lvl >= 1) gfx_rect(x + 6, y + 6, cell - 12, cell - 12, 2, 1);
      if (lvl >= 2) gfx_rect(x + 13, y + 13, cell - 26, cell - 26, 2, 1);
      if (lvl >= 3) gfx_rect(x + 20, y + 20, cell - 40, cell - 40, 2, 1);
      if (lvl == 4) {
        gfx_fill_circle(x + cell / 2, y + cell / 2, cell / 4, 1);  // Dome
      } else if (lvl > 0) {
        char ls[4];
        std::snprintf(ls, sizeof(ls), "%d", lvl);
        xui_draw_fitted_centered(XSLATE_FONT_TILE, x + 2, y + 2, 20, 20, ls, 1);
      }

      // Highlight legal targets
      bool hi = false;
      if (sanIsMyTurn()) {
        if (gSan.phase == santorini::Phase::SelectMove && gSan.selectedWorker >= 0) {
          hi = santorini::isLegalMove(gSan, gSan.selectedWorker, idx);
        } else if (gSan.phase == santorini::Phase::SelectBuild) {
          hi = santorini::isLegalBuild(gSan, idx);
        }
      }
      if (hi) gfx_rect(x + 3, y + 3, cell - 6, cell - 6, 3, 1);

      santorini::Player owner = santorini::Player::None;
      const int wi = santorini::workerAt(gSan, idx, owner);
      if (wi >= 0) {
        const bool dark = (owner == santorini::Player::Black);
        const bool sel = (owner == gSan.turn && wi == gSan.selectedWorker);
        xui_draw_ring_disc(x + cell / 2, y + cell / 2, cell / 4, 3, dark ? 1 : 0);
        if (sel) gfx_circle(x + cell / 2, y + cell / 2, cell / 4 + 5, 1);
      }
    }
  }
  gfx_rect(bx, by, cell * 5, cell * 5, 3, 1);
  drawGameOverFooter(gSan.phase == santorini::Phase::GameOver);
}

inline void sanTap(int x, int y) {
  if (!sanIsMyTurn()) return;
  const int span = (gW - 36 < gH - 230) ? (gW - 36) : (gH - 230);
  const int cell = span / 5;
  const int bx = (gW - cell * 5) / 2, by = 104;
  if (x < bx || x >= bx + cell * 5 || y < by || y >= by + cell * 5) return;
  const int idx = ((y - by) / cell) * 5 + ((x - bx) / cell);

  if (gSan.phase == santorini::Phase::SelectWorker || gSan.phase == santorini::Phase::SelectMove) {
    santorini::Player owner = santorini::Player::None;
    const int wi = santorini::workerAt(gSan, idx, owner);
    if (wi >= 0 && owner == gSan.turn) {
      if (santorini::selectWorker(gSan, wi)) requestDraw();
      return;
    }
    if (gSan.phase == santorini::Phase::SelectMove && santorini::executeMove(gSan, idx)) {
      if (gSan.phase == santorini::Phase::GameOver) sendStateBuf(&gSan, sizeof(gSan));
      requestDraw();
      return;
    }
  } else if (gSan.phase == santorini::Phase::SelectBuild) {
    if (santorini::executeBuild(gSan, idx)) {
      sendStateBuf(&gSan, sizeof(gSan));
      if (gSan.phase != santorini::Phase::GameOver && gMode == PlayMode::Solo && gSan.turn == santorini::Player::Black) {
        scheduleAi();
      }
      requestDraw();
    }
  }
}

inline void sanAiStep() {
  if (gSan.phase == santorini::Phase::GameOver || gSan.turn != santorini::Player::Black) return;
  santorini::Move m{};
  if (santorini::SantoriniBrain::findBestMove(gSan, m, gDiff + 1)) {
    santorini::executeFullMove(gSan, m);
  }
  requestDraw();
}

// ===========================================================================
// 8. QUORIDOR
// ===========================================================================
inline void quoInit() {
  quoridor::initGame(gQuo);
  gQuo.mode = (gMode == PlayMode::Solo) ? quoridor::Mode::Solo
              : (gMode == PlayMode::PassPlay ? quoridor::Mode::TwoPlayer : quoridor::Mode::Nearby);
  gAiPending = false;
}

inline bool quoIsMyTurn() {
  if (gQuo.winner != quoridor::Player::None) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const auto myP = (gMySeat == 0) ? quoridor::Player::White : quoridor::Player::Black;
  return gQuo.turn == myP;
}

inline void quoDraw() {
  char st[64];
  if (gQuo.winner != quoridor::Player::None) {
    std::snprintf(st, sizeof(st), "%s WINS!", gQuo.winner == quoridor::Player::White ? "WHITE" : "BLACK");
  } else {
    std::snprintf(st, sizeof(st), "%s · WALLS W:%d B:%d",
                  gQuo.turn == quoridor::Player::White ? "WHITE" : "BLACK",
                  gQuo.wallsLeft[0], gQuo.wallsLeft[1]);
  }
  drawGameHeader("QUORIDOR", st);

  const int span = (gW - 28 < gH - 246) ? (gW - 28) : (gH - 246);
  const int cell = span / 9;
  const int bx = (gW - cell * 9) / 2, by = 96;

  for (int r = 0; r < 9; ++r) {
    for (int c = 0; c < 9; ++c) {
      const int idx = r * 9 + c;
      const int x = bx + c * cell, y = by + r * cell;
      gfx_rect(x, y, cell, cell, 1, 1);
      if (quoIsMyTurn() && !gQuo.wallPlacementMode && quoridor::isLegalPawnMove(gQuo, idx)) {
        gfx_fill_circle(x + cell / 2, y + cell / 2, 5, 1);
      }
      if (gQuo.pawn[0] == idx) xui_draw_ring_disc(x + cell / 2, y + cell / 2, cell / 2 - 6, 3, 0);
      if (gQuo.pawn[1] == idx) xui_draw_ring_disc(x + cell / 2, y + cell / 2, cell / 2 - 6, 3, 1);
    }
  }
  gfx_rect(bx, by, cell * 9, cell * 9, 2, 1);

  // Placed walls (thick black bars spanning 2 cells)
  for (int gy = 0; gy < 8; ++gy) {
    for (int gx = 0; gx < 8; ++gx) {
      const int ix = bx + (gx + 1) * cell;
      const int iy = by + (gy + 1) * cell;
      if (quoridor::hasHWall(gQuo.hWalls, gx, gy)) {
        gfx_fill_rect(ix - cell + 2, iy - 3, cell * 2 - 4, 6, 1);
      }
      if (quoridor::hasVWall(gQuo.vWalls, gx, gy)) {
        gfx_fill_rect(ix - 3, iy - cell + 2, 6, cell * 2 - 4, 1);
      }
    }
  }

  // Wall mode controls
  if (gQuo.winner == quoridor::Player::None && quoIsMyTurn()) {
    const int cy = gH - 122, bw = (gW - 42) / 2;
    xui_draw_button(14, cy, bw, 48, gQuo.wallPlacementMode ? "MODE: WALL" : "MODE: MOVE",
                    gQuo.wallPlacementMode ? 1 : 0, XSLATE_FONT_UI);
    xui_draw_button(28 + bw, cy, bw, 48,
                    gQuo.curOrient == quoridor::WallOrientation::Horizontal ? "WALL: HORIZ" : "WALL: VERT",
                    0, XSLATE_FONT_UI);
  }
  drawGameOverFooter(gQuo.winner != quoridor::Player::None);
}

inline void quoTap(int x, int y) {
  if (!quoIsMyTurn()) return;
  const int cy = gH - 122, bw = (gW - 42) / 2;
  if (hit(x, y, 14, cy, bw, 48)) {
    gQuo.wallPlacementMode = !gQuo.wallPlacementMode;
    requestDraw();
    return;
  }
  if (hit(x, y, 28 + bw, cy, bw, 48)) {
    gQuo.curOrient = (gQuo.curOrient == quoridor::WallOrientation::Horizontal)
                         ? quoridor::WallOrientation::Vertical
                         : quoridor::WallOrientation::Horizontal;
    requestDraw();
    return;
  }

  const int span = (gW - 28 < gH - 246) ? (gW - 28) : (gH - 246);
  const int cell = span / 9;
  const int bx = (gW - cell * 9) / 2, by = 96;
  if (x < bx || x >= bx + cell * 9 || y < by || y >= by + cell * 9) return;

  bool acted = false;
  if (!gQuo.wallPlacementMode) {
    const int idx = ((y - by) / cell) * 9 + ((x - bx) / cell);
    acted = quoridor::executePawnMove(gQuo, idx);
  } else {
    int gx = (x - bx - cell / 2) / cell;
    int gy = (y - by - cell / 2) / cell;
    if (gx < 0) gx = 0;
    if (gx > 7) gx = 7;
    if (gy < 0) gy = 0;
    if (gy > 7) gy = 7;
    acted = quoridor::executeWallPlacement(gQuo, gx, gy, gQuo.curOrient);
    if (!acted) setToast("ILLEGAL WALL POSITION");
    else gQuo.wallPlacementMode = false;
  }
  if (acted) {
    sendStateBuf(&gQuo, sizeof(gQuo));
    if (gQuo.winner == quoridor::Player::None && gMode == PlayMode::Solo && gQuo.turn == quoridor::Player::Black) {
      scheduleAi();
    }
  }
  requestDraw();
}

inline void quoAiStep() {
  if (gQuo.winner != quoridor::Player::None || gQuo.turn != quoridor::Player::Black) return;
  quoridor::Move m{};
  if (quoridor::QuoridorBrain::findBestMove(gQuo, m, gDiff >= 2 ? 2 : 1)) {
    quoridor::executeMove(gQuo, m);
  }
  requestDraw();
}

// ===========================================================================
// 9. DOMINOES
// ===========================================================================
inline void domInit() {
  dominoes::initGame(gDom, nextSeed());
  gDom.mode = (gMode == PlayMode::Solo) ? dominoes::Mode::Solo
              : (gMode == PlayMode::PassPlay ? dominoes::Mode::TwoPlayer : dominoes::Mode::Nearby);
  gDom.selectedHandIdx = -1;
  gAiPending = false;
}

inline bool domIsMyTurn() {
  if (gDom.roundOver || gDom.winner != dominoes::Player::None) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const auto myP = (gMySeat == 0) ? dominoes::Player::P1 : dominoes::Player::P2;
  return gDom.turn == myP;
}

inline void drawDominoTile(int x, int y, int w, int h, int p0, int p1, bool sel) {
  gfx_fill_rect(x, y, w, h, sel ? 1 : 0);
  gfx_rect(x, y, w, h, sel ? 3 : 2, 1);
  const int fg = sel ? 0 : 1;
  char s0[4], s1[4];
  std::snprintf(s0, sizeof(s0), "%d", p0);
  std::snprintf(s1, sizeof(s1), "%d", p1);
  if (w >= h) {
    gfx_line(x + w / 2, y + 3, x + w / 2, y + h - 4, fg);
    xui_draw_fitted_centered(XSLATE_FONT_UI, x + 2, y + 2, w / 2 - 4, h - 4, s0, fg);
    xui_draw_fitted_centered(XSLATE_FONT_UI, x + w / 2 + 2, y + 2, w / 2 - 4, h - 4, s1, fg);
  } else {
    gfx_line(x + 3, y + h / 2, x + w - 4, y + h / 2, fg);
    xui_draw_fitted_centered(XSLATE_FONT_UI, x + 2, y + 2, w - 4, h / 2 - 4, s0, fg);
    xui_draw_fitted_centered(XSLATE_FONT_UI, x + 2, y + h / 2 + 2, w - 4, h / 2 - 4, s1, fg);
  }
}

inline void domDraw() {
  char st[72];
  if (gDom.roundOver || gDom.winner != dominoes::Player::None) {
    std::snprintf(st, sizeof(st), "%s WINS! (P1:%d P2:%d)",
                  gDom.winner == dominoes::Player::P1 ? "P1" : (gDom.winner == dominoes::Player::P2 ? "P2" : "DRAW"),
                  dominoes::getHandPipSum(gDom, dominoes::Player::P1),
                  dominoes::getHandPipSum(gDom, dominoes::Player::P2));
  } else {
    std::snprintf(st, sizeof(st), "P%d TURN · BONEYARD: %d · P1:%d P2:%d",
                  gDom.turn == dominoes::Player::P1 ? 1 : 2, gDom.boneyardCount,
                  gDom.handCount[0], gDom.handCount[1]);
  }
  drawGameHeader("DOMINOES", st);

  // Train area (shows up to 14 recent tiles cleanly in 2 rows + Left/Right end badges)
  gfx_rect(12, 88, gW - 24, 240, 2, 1);
  if (gDom.trainCount == 0) {
    xui_draw_fitted_centered(XSLATE_FONT_UI, 20, 180, gW - 40, 48, "TAP ANY TILE TO START TRAIN", 1);
  } else {
    char ends[40];
    std::snprintf(ends, sizeof(ends), "LEFT END: [%d]   RIGHT END: [%d]", gDom.leftEnd, gDom.rightEnd);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 16, 94, gW - 32, 26, ends, 1);

    const int cols = 5;
    const int tw = (gW - 56) / cols;
    const int th = 44;
    const int start = (gDom.trainCount > 15) ? (gDom.trainCount - 15) : 0;
    for (int i = start; i < gDom.trainCount; ++i) {
      const int k = i - start;
      const int r = k / cols, c = k % cols;
      drawDominoTile(20 + c * (tw + 4), 128 + r * (th + 8), tw, th,
                     gDom.train[i].pips[0], gDom.train[i].pips[1], false);
    }
  }

  // Active player's hand
  const int seat = (gMode == PlayMode::PassPlay) ? static_cast<int>(gDom.turn) : gMySeat;
  const int cnt = gDom.handCount[seat];
  const int cols = 7;
  const int cw = (gW - 24 - (cols - 1) * 4) / cols;
  const int ch = 82;
  const int hy = 346;
  for (int i = 0; i < cnt && i < 14; ++i) {
    const int r = i / cols, c = i % cols;
    const int8_t ti = gDom.hand[seat][i];
    drawDominoTile(12 + c * (cw + 4), hy + r * (ch + 8), cw, ch,
                   dominoes::kTiles[ti].pips[0], dominoes::kTiles[ti].pips[1], gDom.selectedHandIdx == i);
  }

  // Action buttons
  if (!gDom.roundOver && gDom.winner == dominoes::Player::None && domIsMyTurn()) {
    const int ay = gH - 124;
    const int bw = (gW - 44) / 3;
    const bool hasSel = (gDom.selectedHandIdx >= 0 && gDom.selectedHandIdx < cnt);
    const int8_t ti = hasSel ? gDom.hand[seat][gDom.selectedHandIdx] : -1;
    const bool okL = hasSel && dominoes::canPlayLeft(gDom, ti);
    const bool okR = hasSel && dominoes::canPlayRight(gDom, ti);

    xui_draw_button(14, ay, bw, 52, "PLAY LEFT", okL ? 1 : 0, XSLATE_FONT_TILE);
    xui_draw_button(22 + bw, ay, bw, 52, "PLAY RIGHT", okR ? 1 : 0, XSLATE_FONT_TILE);
    const bool canDraw = (gDom.boneyardCount > 0 && !dominoes::hasAnyLegalPlay(gDom, gDom.turn));
    xui_draw_button(30 + bw * 2, ay, bw, 52, canDraw ? "DRAW" : "PASS",
                    (!dominoes::hasAnyLegalPlay(gDom, gDom.turn)) ? 1 : 0, XSLATE_FONT_TILE);
  }
  drawGameOverFooter(gDom.roundOver || gDom.winner != dominoes::Player::None);
}

inline void domTap(int x, int y) {
  if (!domIsMyTurn()) return;
  const int seat = (gMode == PlayMode::PassPlay) ? static_cast<int>(gDom.turn) : gMySeat;
  const int cnt = gDom.handCount[seat];

  // Hand tap
  const int cols = 7;
  const int cw = (gW - 24 - (cols - 1) * 4) / cols;
  const int ch = 82, hy = 346;
  for (int i = 0; i < cnt && i < 14; ++i) {
    const int r = i / cols, c = i % cols;
    if (hit(x, y, 12 + c * (cw + 4), hy + r * (ch + 8), cw, ch)) {
      gDom.selectedHandIdx = (gDom.selectedHandIdx == i) ? -1 : static_cast<int8_t>(i);
      requestDraw();
      return;
    }
  }

  // Action buttons
  const int ay = gH - 124, bw = (gW - 44) / 3;
  bool acted = false;
  if (hit(x, y, 14, ay, bw, 52) && gDom.selectedHandIdx >= 0) {
    acted = dominoes::playTile(gDom, gDom.selectedHandIdx, dominoes::PlaySide::Left);
    if (acted) gDom.selectedHandIdx = -1;
  } else if (hit(x, y, 22 + bw, ay, bw, 52) && gDom.selectedHandIdx >= 0) {
    acted = dominoes::playTile(gDom, gDom.selectedHandIdx, dominoes::PlaySide::Right);
    if (acted) gDom.selectedHandIdx = -1;
  } else if (hit(x, y, 30 + bw * 2, ay, bw, 52)) {
    if (gDom.boneyardCount > 0 && !dominoes::hasAnyLegalPlay(gDom, gDom.turn)) {
      acted = dominoes::drawFromBoneyard(gDom);
    } else if (!dominoes::hasAnyLegalPlay(gDom, gDom.turn)) {
      acted = dominoes::passTurn(gDom);
    }
  }

  if (acted) {
    sendStateBuf(&gDom, sizeof(gDom));
    if (!gDom.roundOver && gDom.winner == dominoes::Player::None && gMode == PlayMode::Solo &&
        gDom.turn == dominoes::Player::P2) {
      scheduleAi();
    }
    requestDraw();
  }
}

inline void domAiStep() {
  if (gDom.roundOver || gDom.winner != dominoes::Player::None || gDom.turn != dominoes::Player::P2) return;
  dominoes::Move m{};
  if (dominoes::DominoesBrain::findBestMove(gDom, m)) {
    dominoes::playTile(gDom, m.handIdx, m.side);
  } else if (gDom.boneyardCount > 0) {
    dominoes::drawFromBoneyard(gDom);
    if (gDom.turn == dominoes::Player::P2) scheduleAi(300);
  } else {
    dominoes::passTurn(gDom);
  }
  requestDraw();
}

}  // namespace tt
