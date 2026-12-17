#pragma once

#include "tabletop_common.h"

namespace tt {

inline reversi::Game gRev{};
inline mancala::Game gMan{};
inline morris::Game gMor{};
inline onitama::Game gOni{};
inline liarsdice::Game gLiar{};

// Selection state for multi-tap games
inline int gOniSelCell = -1;
inline int gOniSelCard = 0;  // 0 or 1
inline int gLiarBidCount = 1;
inline int gLiarBidFace = 2;

inline void sendStateBuf(const void* buf, int32_t len) {
  if (gMode == PlayMode::Link && gLinkConnected) {
    link_send(buf, len);
  }
}

inline void scheduleAi(int32_t ms = 320) {
  if (gMode == PlayMode::Solo) {
    gAiPending = true;
    gAiDueMs = sys_millis() + ms;
  }
}

// ===========================================================================
// 0. REVERSI
// ===========================================================================
inline void revInit() {
  reversi::start(gRev);
  gAiPending = false;
}

inline bool revIsMyTurn() {
  if (gRev.isOver) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const uint8_t myColor = (gMySeat == 0) ? reversi::kBlack : reversi::kWhite;
  return gRev.turn == myColor;
}

inline void revDraw() {
  char st[64];
  if (gRev.isOver) {
    auto oc = reversi::outcome(gRev);
    std::snprintf(st, sizeof(st), "%s  (B:%d W:%d)",
                  oc == reversi::Outcome::BlackWon ? "BLACK WINS!"
                  : (oc == reversi::Outcome::WhiteWon ? "WHITE WINS!" : "DRAW!"),
                  reversi::blackCount(gRev), reversi::whiteCount(gRev));
  } else {
    std::snprintf(st, sizeof(st), "%s TURN  ·  BLACK %d - %d WHITE",
                  gRev.turn == reversi::kBlack ? "BLACK" : "WHITE",
                  reversi::blackCount(gRev), reversi::whiteCount(gRev));
  }
  drawGameHeader("REVERSI", st);

  const int span = (gW - 28 < gH - 220) ? (gW - 28) : (gH - 220);
  const int cell = span / 8;
  const int bx = (gW - cell * 8) / 2;
  const int by = 96;
  const uint64_t legal = revIsMyTurn() ? reversi::legalMoves(gRev, gRev.turn) : 0ULL;

  for (int r = 0; r < 8; ++r) {
    for (int c = 0; c < 8; ++c) {
      const int x = bx + c * cell, y = by + r * cell;
      gfx_rect(x, y, cell, cell, 1, 1);
      const uint8_t v = reversi::cellAt(gRev, c, r);
      if (v != reversi::kEmpty) {
        xui_draw_ring_disc(x + cell / 2, y + cell / 2, cell / 2 - 5, 3, v == reversi::kBlack ? 1 : 0);
      } else if (legal & (1ULL << (r * 8 + c))) {
        gfx_fill_circle(x + cell / 2, y + cell / 2, 4, 1);
      }
    }
  }
  gfx_rect(bx, by, cell * 8, cell * 8, 3, 1);
  drawGameOverFooter(gRev.isOver);
}

inline void revTap(int x, int y) {
  if (!revIsMyTurn()) return;
  const int span = (gW - 28 < gH - 220) ? (gW - 28) : (gH - 220);
  const int cell = span / 8;
  const int bx = (gW - cell * 8) / 2, by = 96;
  if (x < bx || x >= bx + cell * 8 || y < by || y >= by + cell * 8) return;
  const int c = (x - bx) / cell, r = (y - by) / cell;
  if (reversi::playMove(gRev, c, r)) {
    if (!gRev.isOver && !reversi::hasLegalMoves(gRev, gRev.turn)) {
      reversi::passTurn(gRev);
      setToast("NO MOVES - TURN PASSED");
    }
    sendStateBuf(&gRev, sizeof(gRev));
    if (!gRev.isOver && gMode == PlayMode::Solo && gRev.turn == reversi::kWhite) scheduleAi();
    requestDraw();
  }
}

inline void revAiStep() {
  if (gRev.isOver || gRev.turn != reversi::kWhite) return;
  if (!reversi::hasLegalMoves(gRev, reversi::kWhite)) {
    reversi::passTurn(gRev);
    setToast("AI PASSED");
    requestDraw();
    return;
  }
  auto diff = static_cast<reversi::Difficulty>(gDiff);
  auto bm = reversi::findBestMove(gRev, reversi::kWhite, diff);
  if (bm.col >= 0) reversi::playMove(gRev, bm.col, bm.row);
  if (!gRev.isOver && !reversi::hasLegalMoves(gRev, reversi::kBlack)) {
    reversi::passTurn(gRev);
    setToast("NO MOVES - AI PLAYS AGAIN");
    scheduleAi();
  }
  requestDraw();
}

// ===========================================================================
// 1. MANCALA
// ===========================================================================
inline void manInit() {
  mancala::start(gMan);
  gAiPending = false;
}

inline bool manIsMyTurn() {
  if (gMan.isOver) return false;
  if (gMode == PlayMode::PassPlay) return true;
  return gMan.turn == static_cast<uint8_t>(gMySeat);
}

inline void manDraw() {
  char st[64];
  if (gMan.isOver) {
    auto oc = mancala::outcome(gMan);
    std::snprintf(st, sizeof(st), "%s (%d - %d)",
                  oc == mancala::Outcome::Player1Won ? "P1 WINS!"
                  : (oc == mancala::Outcome::Player2Won ? "P2 WINS!" : "DRAW!"),
                  gMan.pits[mancala::kStore1], gMan.pits[mancala::kStore2]);
  } else {
    std::snprintf(st, sizeof(st), "%s TURN%s",
                  gMan.turn == mancala::kPlayer1 ? "SOUTH (P1)" : "NORTH (P2)",
                  gMan.extraTurn ? " · EXTRA TURN!" : "");
  }
  drawGameHeader("MANCALA", st);

  // Vertical Mancala board: North store at top, 6 rows of 2 columns (Left=North 12..7, Right=South 0..5), South store at bottom
  const int bx = 42, bw = gW - 84;
  const int storeH = 66;
  const int topY = 98;
  // North Store (pit 13)
  gfx_fill_rect(bx, topY, bw, storeH, gMan.turn == mancala::kPlayer2 ? 1 : 0);
  gfx_rect(bx, topY, bw, storeH, 3, 1);
  char s2[32];
  std::snprintf(s2, sizeof(s2), "NORTH STORE: %d", gMan.pits[mancala::kStore2]);
  xui_draw_fitted_centered(XSLATE_FONT_UI, bx, topY, bw, storeH, s2, gMan.turn == mancala::kPlayer2 ? 0 : 1);

  const int pitTop = topY + storeH + 12;
  const int pitAreaH = gH - 258 - storeH * 2;
  const int rowH = pitAreaH / 6;
  const int colW = (bw - 18) / 2;

  for (int i = 0; i < 6; ++i) {
    const int ry = pitTop + i * rowH;
    const int northPit = 12 - i;  // top-to-bottom: 12,11,10,9,8,7
    const int southPit = i;       // top-to-bottom: 0,1,2,3,4,5 (Wait: counter-clockwise around vertical board: South goes down? Better: 5..0 down or 0..5 up!)
    // Actually counter-clockwise: Left column goes DOWN (12->11->10->9->8->7->Store1 at bottom? No, Store2 is North!).
    // Standard vertical layout: North Store (13) at top, South Store (6) at bottom.
    // Counter-clockwise from South Store (6) -> up right side (7,8,9,10,11,12) -> North Store (13) -> down left side (0,1,2,3,4,5) -> South Store (6)!
    const int leftPit = i;         // 0..5 (South, player 1) going down toward South Store (6)
    const int rightPit = 12 - i;   // 12..7 (North, player 2) going up toward North Store (13)
    const bool lLegal = manIsMyTurn() && mancala::isLegalMove(gMan, gMan.turn, leftPit);
    const bool rLegal = manIsMyTurn() && mancala::isLegalMove(gMan, gMan.turn, rightPit);

    gfx_fill_rect(bx, ry, colW, rowH - 8, 0);
    gfx_rect(bx, ry, colW, rowH - 8, lLegal ? 3 : 1, 1);
    char n1[12];
    std::snprintf(n1, sizeof(n1), "%d", gMan.pits[leftPit]);
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, bx, ry, colW, rowH - 8, n1, 1);

    gfx_fill_rect(bx + colW + 18, ry, colW, rowH - 8, 0);
    gfx_rect(bx + colW + 18, ry, colW, rowH - 8, rLegal ? 3 : 1, 1);
    char n2[12];
    std::snprintf(n2, sizeof(n2), "%d", gMan.pits[rightPit]);
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, bx + colW + 18, ry, colW, rowH - 8, n2, 1);
    (void)northPit;
    (void)southPit;
  }

  // Labels on left/right margins
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 2, pitTop, 38, pitAreaH, "P1", 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, gW - 40, pitTop, 38, pitAreaH, "P2", 1);

  // South Store (pit 6)
  const int botStoreY = pitTop + rowH * 6 + 6;
  gfx_fill_rect(bx, botStoreY, bw, storeH, gMan.turn == mancala::kPlayer1 ? 1 : 0);
  gfx_rect(bx, botStoreY, bw, storeH, 3, 1);
  char s1[32];
  std::snprintf(s1, sizeof(s1), "SOUTH STORE: %d", gMan.pits[mancala::kStore1]);
  xui_draw_fitted_centered(XSLATE_FONT_UI, bx, botStoreY, bw, storeH, s1, gMan.turn == mancala::kPlayer1 ? 0 : 1);

  drawGameOverFooter(gMan.isOver);
}

inline void manTap(int x, int y) {
  if (!manIsMyTurn()) return;
  const int bx = 42, bw = gW - 84, storeH = 66, topY = 98;
  const int pitTop = topY + storeH + 12;
  const int pitAreaH = gH - 258 - storeH * 2;
  const int rowH = pitAreaH / 6;
  const int colW = (bw - 18) / 2;

  for (int i = 0; i < 6; ++i) {
    const int ry = pitTop + i * rowH;
    int pit = -1;
    if (hit(x, y, bx, ry, colW, rowH - 8)) pit = i;
    else if (hit(x, y, bx + colW + 18, ry, colW, rowH - 8)) pit = 12 - i;
    if (pit >= 0 && mancala::playMove(gMan, pit)) {
      sendStateBuf(&gMan, sizeof(gMan));
      if (!gMan.isOver && gMode == PlayMode::Solo && gMan.turn == mancala::kPlayer2) scheduleAi();
      requestDraw();
      return;
    }
  }
}

inline void manAiStep() {
  if (gMan.isOver || gMan.turn != mancala::kPlayer2) return;
  auto diff = static_cast<mancala::Difficulty>(gDiff);
  auto bm = mancala::findBestMove(gMan, mancala::kPlayer2, diff);
  if (bm.pit >= 0) mancala::playMove(gMan, bm.pit);
  if (!gMan.isOver && gMan.turn == mancala::kPlayer2) scheduleAi(380);
  requestDraw();
}

// ===========================================================================
// 2. NINE MEN'S MORRIS
// ===========================================================================
inline void morInit() {
  morris::start(gMor);
  gAiPending = false;
}

inline bool morIsMyTurn() {
  if (gMor.isOver) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const uint8_t myColor = (gMySeat == 0) ? morris::kWhite : morris::kBlack;
  return gMor.turn == myColor;
}

inline void morVertexPos(int v, int& vx, int& vy) {
  static constexpr uint8_t kCoords[24][2] = {
      {0, 0}, {3, 0}, {6, 0}, {6, 3}, {6, 6}, {3, 6}, {0, 6}, {0, 3},  // outer
      {1, 1}, {3, 1}, {5, 1}, {5, 3}, {5, 5}, {3, 5}, {1, 5}, {1, 3},  // mid
      {2, 2}, {3, 2}, {4, 2}, {4, 3}, {4, 4}, {3, 4}, {2, 4}, {2, 3},  // inner
  };
  const int span = (gW - 72 < gH - 250) ? (gW - 72) : (gH - 250);
  const int step = span / 6;
  const int ox = (gW - step * 6) / 2;
  const int oy = 114;
  vx = ox + kCoords[v][0] * step;
  vy = oy + kCoords[v][1] * step;
}

inline void morDraw() {
  char st[72];
  if (gMor.isOver) {
    auto oc = morris::outcome(gMor);
    std::snprintf(st, sizeof(st), "%s",
                  oc == morris::Outcome::WhiteWon ? "WHITE WINS!"
                  : (oc == morris::Outcome::BlackWon ? "BLACK WINS!" : "DRAW!"));
  } else if (gMor.pendingRemoval) {
    std::snprintf(st, sizeof(st), "%s MILL! TAP ENEMY TO REMOVE",
                  gMor.turn == morris::kWhite ? "WHITE" : "BLACK");
  } else {
    auto ph = morris::playerPhase(gMor, gMor.turn);
    const char* pStr = (ph == morris::Phase::Placing) ? "PLACE" : (ph == morris::Phase::Flying ? "FLY" : "MOVE");
    std::snprintf(st, sizeof(st), "%s %s  ·  LEFT W:%d B:%d",
                  gMor.turn == morris::kWhite ? "WHITE" : "BLACK", pStr,
                  9 - gMor.placed[morris::kWhite], 9 - gMor.placed[morris::kBlack]);
  }
  drawGameHeader("NINE MEN'S MORRIS", st);

  // Draw edges from adjacency masks
  for (int v = 0; v < 24; ++v) {
    int x1, y1;
    morVertexPos(v, x1, y1);
    for (int u = v + 1; u < 24; ++u) {
      if (morris::kAdjacentMask[v] & (1u << u)) {
        int x2, y2;
        morVertexPos(u, x2, y2);
        gfx_line(x1, y1, x2, y2, 1);
      }
    }
  }

  uint32_t hiMask = 0;
  if (morIsMyTurn()) {
    if (gMor.pendingRemoval) {
      hiMask = morris::removablePieces(gMor, morris::opponent(gMor.turn));
    } else if (morris::playerPhase(gMor, gMor.turn) == morris::Phase::Placing) {
      hiMask = morris::legalPlacements(gMor);
    } else if (gMor.selected >= 0) {
      hiMask = morris::legalDestinations(gMor, gMor.selected);
    }
  }

  for (int v = 0; v < 24; ++v) {
    int vx, vy;
    morVertexPos(v, vx, vy);
    const uint8_t p = morris::pieceAt(gMor, v);
    if (hiMask & (1u << v)) {
      gfx_circle(vx, vy, 21, 1);
      gfx_circle(vx, vy, 20, 1);
    }
    if (gMor.selected == v) {
      gfx_rect(vx - 22, vy - 22, 44, 44, 3, 1);
    }
    if (p != morris::kNone) {
      xui_draw_ring_disc(vx, vy, 16, 3, p == morris::kBlack ? 1 : 0);
    } else {
      gfx_fill_circle(vx, vy, 6, 1);
    }
  }
  drawGameOverFooter(gMor.isOver);
}

inline void morTap(int x, int y) {
  if (!morIsMyTurn()) return;
  int best = -1, bestD2 = 30 * 30;
  for (int v = 0; v < 24; ++v) {
    int vx, vy;
    morVertexPos(v, vx, vy);
    int dx = x - vx, dy = y - vy;
    if (dx * dx + dy * dy < bestD2) { bestD2 = dx * dx + dy * dy; best = v; }
  }
  if (best < 0) return;

  bool acted = false;
  if (gMor.pendingRemoval) {
    acted = morris::removePiece(gMor, best);
  } else if (morris::playerPhase(gMor, gMor.turn) == morris::Phase::Placing) {
    acted = morris::placePiece(gMor, best);
  } else {
    if (morris::pieceAt(gMor, best) == gMor.turn) {
      gMor.selected = (gMor.selected == best) ? -1 : static_cast<int8_t>(best);
      requestDraw();
      return;
    } else if (gMor.selected >= 0) {
      acted = morris::movePiece(gMor, gMor.selected, best);
      if (acted) gMor.selected = -1;
    }
  }
  if (acted) {
    sendStateBuf(&gMor, sizeof(gMor));
    if (!gMor.isOver && gMode == PlayMode::Solo && gMor.turn == morris::kBlack) scheduleAi();
    requestDraw();
  }
}

inline void morAiStep() {
  if (gMor.isOver || gMor.turn != morris::kBlack) return;
  auto diff = static_cast<morris::Difficulty>(gDiff);
  auto bm = morris::findBestMove(gMor, morris::kBlack, diff);
  if (bm.kind == morris::BestMove::Place) morris::placePiece(gMor, bm.to);
  else if (bm.kind == morris::BestMove::Slide) morris::movePiece(gMor, bm.from, bm.to);
  else if (bm.kind == morris::BestMove::Remove) morris::removePiece(gMor, bm.to);
  if (!gMor.isOver && gMor.turn == morris::kBlack) scheduleAi(350);
  requestDraw();
}

// ===========================================================================
// 3. ONITAMA
// ===========================================================================
inline void oniInit() {
  gOni = onitama::initGame(nextSeed());
  gOniSelCell = -1;
  gOniSelCard = 0;
  gAiPending = false;
}

inline bool oniIsMyTurn() {
  if (gOni.isOver) return false;
  if (gMode == PlayMode::PassPlay) return true;
  const uint8_t myP = (gMySeat == 0) ? onitama::kPlayer1 : onitama::kPlayer2;
  return gOni.turn == myP;
}

inline void drawOniCard(int x, int y, int w, int h, uint8_t cardId, bool sel, bool flip) {
  const onitama::CardDef& cd = onitama::kCards[cardId % 16];
  gfx_fill_rect(x, y, w, h, sel ? 1 : 0);
  gfx_rect(x, y, w, h, sel ? 3 : 2, 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, x + 2, y + 2, w - 4, 20, cd.name, sel ? 0 : 1);

  const int gs = (h - 28 < w - 16) ? (h - 28) : (w - 16);
  const int cell = gs / 5;
  const int gx = x + (w - cell * 5) / 2;
  const int gy = y + 24;
  for (int r = 0; r < 5; ++r) {
    for (int c = 0; c < 5; ++c) {
      gfx_rect(gx + c * cell, gy + r * cell, cell, cell, 1, sel ? 0 : 1);
    }
  }
  // Center piece dot
  gfx_fill_circle(gx + 2 * cell + cell / 2, gy + 2 * cell + cell / 2, cell / 3, sel ? 0 : 1);
  // Offsets
  for (int i = 0; i < cd.moveCount; ++i) {
    int dx = cd.moves[i][0];
    int dy = cd.moves[i][1];
    if (flip) { dx = -dx; dy = -dy; }
    const int tc = 2 + dx;
    const int tr = 2 - dy;
    if (tc >= 0 && tc < 5 && tr >= 0 && tr < 5) {
      gfx_fill_rect(gx + tc * cell + 2, gy + tr * cell + 2, cell - 4, cell - 4, sel ? 0 : 1);
    }
  }
}

inline void oniDraw() {
  char st[64];
  if (gOni.isOver) {
    std::snprintf(st, sizeof(st), "PLAYER %d WINS (%s)!", gOni.winner,
                  gOni.winReason == onitama::WinReason::Stone ? "STONE" : "STREAM");
  } else {
    std::snprintf(st, sizeof(st), "P%d TURN · TAP PIECE & CARD", gOni.turn);
  }
  drawGameHeader("ONITAMA", st);

  // Top row: P2 cards + Table card
  const int cardH = 104, cardW = (gW - 40) / 3;
  drawOniCard(12, 86, cardW, cardH, gOni.p2Cards[0], gOni.turn == onitama::kPlayer2 && gOniSelCard == 0, true);
  drawOniCard(20 + cardW, 86, cardW, cardH, gOni.p2Cards[1], gOni.turn == onitama::kPlayer2 && gOniSelCard == 1, true);
  drawOniCard(28 + cardW * 2, 86, cardW, cardH, gOni.tableCard, false, false);

  // 5x5 Board
  const int bSpan = (gW - 60 < gH - 410) ? (gW - 60) : (gH - 410);
  const int cell = bSpan / 5;
  const int bx = (gW - cell * 5) / 2;
  const int by = 202;

  for (int r = 0; r < 5; ++r) {
    for (int c = 0; c < 5; ++c) {
      const int idx = r * 5 + c;
      const int cx = bx + c * cell, cy = by + r * cell;
      if (idx == onitama::kP1Temple || idx == onitama::kP2Temple) {
        xui_fill_dither(cx, cy, cell, cell, 0);
      } else {
        gfx_fill_rect(cx, cy, cell, cell, 0);
      }
      gfx_rect(cx, cy, cell, cell, gOniSelCell == idx ? 3 : 1, 1);

      if (oniIsMyTurn() && gOniSelCell >= 0) {
        onitama::Move m{static_cast<uint8_t>(gOniSelCell), static_cast<uint8_t>(idx), static_cast<uint8_t>(gOniSelCard)};
        if (onitama::isLegalMove(gOni, m)) {
          gfx_circle(cx + cell / 2, cy + cell / 2, cell / 2 - 4, 1);
          gfx_circle(cx + cell / 2, cy + cell / 2, cell / 2 - 5, 1);
        }
      }

      const uint8_t p = gOni.cells[idx];
      if (p != onitama::kEmpty) {
        const bool dark = onitama::isP1(p);
        const int rad = onitama::isMaster(p) ? (cell / 2 - 7) : (cell / 3);
        xui_draw_ring_disc(cx + cell / 2, cy + cell / 2, rad, 3, dark ? 1 : 0);
        if (onitama::isMaster(p)) {
          xui_draw_fitted_centered(XSLATE_FONT_TILE, cx, cy, cell, cell, "M", dark ? 0 : 1);
        }
      }
    }
  }
  gfx_rect(bx, by, cell * 5, cell * 5, 3, 1);

  // Bottom row: P1 cards
  const int botY = by + cell * 5 + 12;
  const int p1W = (gW - 36) / 2;
  drawOniCard(12, botY, p1W, cardH, gOni.p1Cards[0], gOni.turn == onitama::kPlayer1 && gOniSelCard == 0, false);
  drawOniCard(24 + p1W, botY, p1W, cardH, gOni.p1Cards[1], gOni.turn == onitama::kPlayer1 && gOniSelCard == 1, false);

  drawGameOverFooter(gOni.isOver);
}

inline void oniTap(int x, int y) {
  if (!oniIsMyTurn()) return;
  const int cardH = 104, cardW = (gW - 40) / 3;
  const int bSpan = (gW - 60 < gH - 410) ? (gW - 60) : (gH - 410);
  const int cell = bSpan / 5;
  const int bx = (gW - cell * 5) / 2, by = 202;
  const int botY = by + cell * 5 + 12;
  const int p1W = (gW - 36) / 2;

  if (gOni.turn == onitama::kPlayer1) {
    if (hit(x, y, 12, botY, p1W, cardH)) { gOniSelCard = 0; requestDraw(); return; }
    if (hit(x, y, 24 + p1W, botY, p1W, cardH)) { gOniSelCard = 1; requestDraw(); return; }
  } else {
    if (hit(x, y, 12, 86, cardW, cardH)) { gOniSelCard = 0; requestDraw(); return; }
    if (hit(x, y, 20 + cardW, 86, cardW, cardH)) { gOniSelCard = 1; requestDraw(); return; }
  }

  if (x >= bx && x < bx + cell * 5 && y >= by && y < by + cell * 5) {
    const int idx = ((y - by) / cell) * 5 + ((x - bx) / cell);
    const uint8_t p = gOni.cells[idx];
    const bool own = (gOni.turn == onitama::kPlayer1) ? onitama::isP1(p) : onitama::isP2(p);
    if (own) {
      gOniSelCell = (gOniSelCell == idx) ? -1 : idx;
      requestDraw();
      return;
    }
    if (gOniSelCell >= 0) {
      onitama::Move m{static_cast<uint8_t>(gOniSelCell), static_cast<uint8_t>(idx), static_cast<uint8_t>(gOniSelCard)};
      if (onitama::applyMove(gOni, m)) {
        gOniSelCell = -1;
        sendStateBuf(&gOni, sizeof(gOni));
        if (!gOni.isOver && gMode == PlayMode::Solo && gOni.turn == onitama::kPlayer2) scheduleAi();
        requestDraw();
      }
    }
  }
}

inline void oniAiStep() {
  if (gOni.isOver || gOni.turn != onitama::kPlayer2) return;
  auto diff = static_cast<onitama::Difficulty>(gDiff);
  auto m = onitama::chooseMove(gOni, diff);
  onitama::applyMove(gOni, m);
  requestDraw();
}

// ===========================================================================
// 4. LIAR'S DICE
// ===========================================================================
inline void liarSyncMinBid() {
  if (gLiar.currentBid.count == 0) {
    gLiarBidCount = 1;
    gLiarBidFace = 2;
  } else {
    gLiarBidCount = gLiar.currentBid.count;
    gLiarBidFace = gLiar.currentBid.face + 1;
    if (gLiarBidFace > 6) { ++gLiarBidCount; gLiarBidFace = 2; }
  }
}

inline void liarInit() {
  liarsdice::initGame(gLiar, (gMode == PlayMode::Solo) ? 3 : 2, nextSeed());
  if (gMode != PlayMode::Solo) {
    for (int i = 0; i < gLiar.playerCount; ++i) gLiar.players[i].isAi = false;
  }
  liarSyncMinBid();
  gAiPending = false;
}

inline bool liarIsMyTurn() {
  if (gLiar.phase != liarsdice::Phase::Bidding) return false;
  if (gMode == PlayMode::PassPlay) return true;
  return gLiar.activePlayer == static_cast<uint8_t>(gMySeat);
}

inline void liarDraw() {
  char st[64];
  if (gLiar.phase == liarsdice::Phase::GameOver) {
    std::snprintf(st, sizeof(st), "PLAYER %d WINS!", gLiar.winner + 1);
  } else if (gLiar.phase == liarsdice::Phase::Showdown || gLiar.phase == liarsdice::Phase::RoundOver) {
    std::snprintf(st, sizeof(st), "FOUND %d MATCHING · P%d LOST A DIE",
                  gLiar.totalMatchingDice, gLiar.roundLoser + 1);
  } else {
    std::snprintf(st, sizeof(st), "P%d TURN · TOTAL DICE: %d (1s WILD)",
                  gLiar.activePlayer + 1, liarsdice::countTotalActiveDice(gLiar));
  }
  drawGameHeader("LIAR'S DICE", st);

  // Player dice rows
  const int viewSeat = (gMode == PlayMode::PassPlay) ? gLiar.activePlayer : gMySeat;
  const bool revealAll = (gLiar.phase != liarsdice::Phase::Bidding);
  int y = 92;
  for (int p = 0; p < gLiar.playerCount; ++p) {
    const bool act = (gLiar.phase == liarsdice::Phase::Bidding && gLiar.activePlayer == p);
    gfx_rect(14, y, gW - 28, 72, act ? 3 : 1, 1);
    char pLbl[24];
    std::snprintf(pLbl, sizeof(pLbl), "P%d (%d)", p + 1, gLiar.players[p].diceCount);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, y, 86, 72, pLbl, 1);

    const bool show = revealAll || (p == viewSeat);
    for (int d = 0; d < gLiar.players[p].diceCount; ++d) {
      const int dx = 114 + d * 56;
      if (show) {
        drawPipDie(dx, y + 12, 48, gLiar.players[p].dice[d], false);
      } else {
        gfx_fill_rect(dx, y + 12, 48, 48, 1);
        xui_draw_fitted_centered(XSLATE_FONT_UI, dx, y + 12, 48, 48, "?", 0);
      }
    }
    y += 80;
  }

  // Current bid box
  gfx_rect(18, y + 8, gW - 36, 70, 2, 1);
  char bidStr[64];
  if (gLiar.currentBid.count == 0) {
    std::snprintf(bidStr, sizeof(bidStr), "CURRENT BID: NONE");
  } else {
    std::snprintf(bidStr, sizeof(bidStr), "CURRENT BID: %d x %d's (BY P%d)",
                  gLiar.currentBid.count, gLiar.currentBid.face, gLiar.currentBid.bidder + 1);
  }
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, y + 10, gW - 48, 66, bidStr, 1);

  if (gLiar.phase == liarsdice::Phase::Showdown || gLiar.phase == liarsdice::Phase::RoundOver) {
    xui_draw_button(24, gH - 84, gW - 48, 60, "NEXT ROUND", 1, XSLATE_FONT_UI);
  } else if (gLiar.phase == liarsdice::Phase::Bidding && liarIsMyTurn()) {
    const int cy = gH - 196;
    char qStr[24], fStr[24];
    std::snprintf(qStr, sizeof(qStr), "QTY: %d", gLiarBidCount);
    std::snprintf(fStr, sizeof(fStr), "FACE: %d", gLiarBidFace);
    xui_draw_button(16, cy, 64, 52, "-", 0, XSLATE_FONT_LARGE);
    xui_draw_fitted_centered(XSLATE_FONT_UI, 84, cy, 86, 52, qStr, 1);
    xui_draw_button(174, cy, 64, 52, "+", 0, XSLATE_FONT_LARGE);

    xui_draw_button(gW - 238, cy, 64, 52, "-", 0, XSLATE_FONT_LARGE);
    xui_draw_fitted_centered(XSLATE_FONT_UI, gW - 170, cy, 86, 52, fStr, 1);
    xui_draw_button(gW - 80, cy, 64, 52, "+", 0, XSLATE_FONT_LARGE);

    const int by = gH - 126, bw = (gW - 42) / 2;
    xui_draw_button(16, by, bw, 58, "RAISE BID", 1, XSLATE_FONT_UI);
    xui_draw_button(26 + bw, by, bw, 58, "CALL LIAR!", gLiar.currentBid.count > 0 ? 0 : 0, XSLATE_FONT_UI);
  }
  drawGameOverFooter(gLiar.phase == liarsdice::Phase::GameOver);
}

inline void liarTap(int x, int y) {
  if (gLiar.phase == liarsdice::Phase::Showdown || gLiar.phase == liarsdice::Phase::RoundOver) {
    if (hit(x, y, 24, gH - 84, gW - 48, 60)) {
      liarsdice::startNewRound(gLiar, nextSeed());
      liarSyncMinBid();
      sendStateBuf(&gLiar, sizeof(gLiar));
      if (gMode == PlayMode::Solo && gLiar.players[gLiar.activePlayer].isAi) scheduleAi();
      requestDraw();
    }
    return;
  }
  if (!liarIsMyTurn()) return;
  const int cy = gH - 196;
  if (hit(x, y, 16, cy, 64, 52) && gLiarBidCount > 1) { --gLiarBidCount; requestDraw(); return; }
  if (hit(x, y, 174, cy, 64, 52) && gLiarBidCount < 20) { ++gLiarBidCount; requestDraw(); return; }
  if (hit(x, y, gW - 238, cy, 64, 52) && gLiarBidFace > 1) { --gLiarBidFace; requestDraw(); return; }
  if (hit(x, y, gW - 80, cy, 64, 52) && gLiarBidFace < 6) { ++gLiarBidFace; requestDraw(); return; }

  const int by = gH - 126, bw = (gW - 42) / 2;
  if (hit(x, y, 16, by, bw, 58)) {
    liarsdice::Bid b{static_cast<uint8_t>(gLiarBidCount), static_cast<uint8_t>(gLiarBidFace), gLiar.activePlayer};
    if (liarsdice::makeBid(gLiar, b)) {
      liarSyncMinBid();
      sendStateBuf(&gLiar, sizeof(gLiar));
      if (gMode == PlayMode::Solo && gLiar.players[gLiar.activePlayer].isAi) scheduleAi();
      requestDraw();
    } else {
      setToast("BID MUST BE HIGHER");
      requestDraw();
    }
  } else if (hit(x, y, 26 + bw, by, bw, 58) && gLiar.currentBid.count > 0) {
    if (liarsdice::challenge(gLiar)) {
      sendStateBuf(&gLiar, sizeof(gLiar));
      requestDraw();
    }
  }
}

inline void liarAiStep() {
  if (gLiar.phase != liarsdice::Phase::Bidding || !gLiar.players[gLiar.activePlayer].isAi) return;
  auto dec = liarsdice::decideBotMove(gLiar, gLiar.activePlayer, nextSeed());
  if (dec.action == liarsdice::BotActionType::Challenge && gLiar.currentBid.count > 0) {
    liarsdice::challenge(gLiar);
  } else {
    if (!liarsdice::makeBid(gLiar, dec.bid) && gLiar.currentBid.count > 0) {
      liarsdice::challenge(gLiar);
    }
  }
  liarSyncMinBid();
  if (gLiar.phase == liarsdice::Phase::Bidding && gLiar.players[gLiar.activePlayer].isAi) scheduleAi(480);
  requestDraw();
}

}  // namespace tt
