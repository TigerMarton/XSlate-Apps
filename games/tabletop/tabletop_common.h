#pragma once

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "../../sdk/xslate_link.h"

#include "ReversiCore.h"
#include "ReversiBrain.h"
#include "MancalaCore.h"
#include "MancalaBrain.h"
#include "MorrisCore.h"
#include "MorrisBrain.h"
#include "OnitamaCore.h"
#include "OnitamaBrain.h"
#include "LiarsDiceCore.h"
#include "LiarsDiceBrain.h"
#include "DobutsuCore.h"
#include "DobutsuBrain.h"
#include "BackgammonCore.h"
#include "BackgammonBrain.h"
#include "SantoriniCore.h"
#include "SantoriniBrain.h"
#include "QuoridorCore.h"
#include "QuoridorBrain.h"
#include "DominoesCore.h"
#include "DominoesBrain.h"

// Verify LinkPlay packet budget on all 10 upstream wire structs
static_assert(sizeof(reversi::Game) <= 192, "Reversi state <= 192");
static_assert(sizeof(mancala::Game) <= 192, "Mancala state <= 192");
static_assert(sizeof(morris::Game) <= 192, "Morris state <= 192");
static_assert(sizeof(onitama::Game) <= 192, "Onitama state <= 192");
static_assert(sizeof(liarsdice::Game) <= 192, "LiarsDice state <= 192");
static_assert(sizeof(dobutsu::Game) <= 192, "Dobutsu state <= 192");
static_assert(sizeof(backgammon::Game) <= 192, "Backgammon state <= 192");
static_assert(sizeof(santorini::State) <= 192, "Santorini state <= 192");
static_assert(sizeof(quoridor::State) <= 192, "Quoridor state <= 192");
static_assert(sizeof(dominoes::State) <= 192, "Dominoes state <= 192");

namespace tt {

enum GameIdx : int {
  kReversi = 0,
  kMancala = 1,
  kMorris = 2,
  kOnitama = 3,
  kLiarsDice = 4,
  kDobutsu = 5,
  kBackgammon = 6,
  kSantorini = 7,
  kQuoridor = 8,
  kDominoes = 9,
  kGameCount = 10,
};

enum class PlayMode : uint8_t { Solo = 0, PassPlay = 1, Link = 2 };

struct GameMeta {
  const char* name;
  const char* subtitle;
  const char* rules;
  int32_t linkId;
};

inline constexpr GameMeta kGames[kGameCount] = {
    {"REVERSI", "8x8 DISC FLIPPING",
     "PLACE A DISC TO SANDWICH ENEMY DISCS IN ANY DIRECTION AND FLIP THEM. MOST DISCS WHEN THE BOARD FILLS WINS.",
     XSLATE_GAME_ID_TABLETOP_REVERSI},
    {"MANCALA", "KALAH SEED SOWING",
     "TAP ONE OF YOUR 6 PITS TO SOW SEEDS COUNTER-CLOCKWISE. LAND IN YOUR STORE FOR AN EXTRA TURN; LAND IN AN EMPTY OWN PIT TO CAPTURE OPPOSITE SEEDS.",
     XSLATE_GAME_ID_TABLETOP_MANCALA},
    {"NINE MEN'S MORRIS", "MILLS & CAPTURES",
     "PLACE 9 MEN, THEN SLIDE ALONG LINES (FLY AT 3 MEN). FORM A ROW OF 3 (A MILL) TO REMOVE AN ENEMY PIECE. REDUCE FOE TO 2 MEN OR BLOCK THEM TO WIN.",
     XSLATE_GAME_ID_TABLETOP_MORRIS},
    {"ONITAMA", "MARTIAL ARTS DUEL",
     "PICK ONE OF YOUR 2 MOVE CARDS AND MOVE A PIECE BY THAT PATTERN. AFTER MOVING, SWAP YOUR CARD WITH THE TABLE CARD. CAPTURE THE ENEMY MASTER OR REACH THEIR TEMPLE TO WIN.",
     XSLATE_GAME_ID_TABLETOP_ONITAMA},
    {"LIAR'S DICE", "BLUFFING DICE CUP",
     "EVERY PLAYER ROLLS 5 HIDDEN DICE (1s ARE WILD). BID A HIGHER QUANTITY OR FACE OF DICE ACROSS ALL CUPS, OR CALL 'LIAR!' TO REVEAL.",
     XSLATE_GAME_ID_TABLETOP_LIARS_DICE},
    {"DOBUTSU SHOGI", "MINI ANIMAL CHESS",
     "3x4 SHOGI! LION=ALL 8, GIRAFFE=ORTHO, ELEPHANT=DIAG, CHICK=FWD (PROMOTES TO HEN). CAPTURED PIECES CAN BE DROPPED ON EMPTY SQUARES. CAPTURE THE LION OR REACH THE FAR ROW TO WIN.",
     XSLATE_GAME_ID_TABLETOP_DOBUTSU},
    {"BACKGAMMON", "CLASSIC RACE GAME",
     "ROLL DICE AND MOVE CHECKERS TOWARD HOME, THEN BEAR OFF ALL 15. HIT LONE ENEMY BLOTS TO THE BAR. FIRST TO BEAR OFF ALL 15 WINS.",
     XSLATE_GAME_ID_TABLETOP_BACKGAMMON},
    {"SANTORINI", "3D TOWER BUILDER",
     "EACH TURN: SELECT A WORKER, MOVE TO AN ADJACENT CELL (UP AT MOST 1 LEVEL), THEN BUILD A BLOCK OR DOME ON AN ADJACENT CELL. FIRST TO STEP ON LEVEL 3 WINS.",
     XSLATE_GAME_ID_TABLETOP_SANTORINI},
    {"QUORIDOR", "MAZE RACE & WALLS",
     "RACE YOUR PAWN TO THE OPPOSITE EDGE! EACH TURN EITHER MOVE YOUR PAWN OR PLACE ONE OF YOUR 10 WALLS (WITHOUT COMPLETELY BLOCKING ANY PATH).",
     XSLATE_GAME_ID_TABLETOP_QUORIDOR},
    {"DOMINOES", "DOUBLE-SIX TRAIN",
     "MATCH PIP ENDS ON THE LEFT OR RIGHT OF THE TRAIN. IF YOU CANNOT PLAY, DRAW FROM THE BONEYARD OR PASS. FIRST TO EMPTY THEIR HAND (OR LOWEST PIPS ON BLOCK) WINS.",
     XSLATE_GAME_ID_TABLETOP_DOMINOES},
};

inline int gW = 480;
inline int gH = 800;
inline int gCurGame = kReversi;
inline PlayMode gMode = PlayMode::Solo;
inline int gDiff = 1;  // 0=Easy/Casual, 1=Standard, 2=Hard/Master
inline int gMySeat = 0;  // 0 = P1/Black/White(first), 1 = P2(second)

inline bool gLinkActive = false;
inline bool gLinkConnected = false;
inline bool gLinkIsFirst = false;
inline XSlateRematch gRematch{};
inline char gDiscReason[64] = "OPPONENT DISCONNECTED.";

inline bool gAiPending = false;
inline int32_t gAiDueMs = 0;
inline int gRefreshMode = XSLATE_REFRESH_FULL;
inline char gToast[64] = "";
inline int32_t gToastUntil = 0;

inline uint32_t gRngState = 0x7A81E70Bu;
inline uint32_t nextSeed() {
  gRngState ^= static_cast<uint32_t>(sys_millis()) ^ static_cast<uint32_t>(sys_seed()) ^ 0x9E3779B9u;
  gRngState ^= gRngState << 13;
  gRngState ^= gRngState >> 17;
  gRngState ^= gRngState << 5;
  return gRngState ? gRngState : 1u;
}

inline bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

inline void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

inline void setToast(const char* msg, int32_t dur = 2200) {
  std::snprintf(gToast, sizeof(gToast), "%s", msg);
  gToastUntil = sys_millis() + dur;
}

inline void drawPipDie(int x, int y, int s, int face, bool inv) {
  gfx_fill_rect(x, y, s, s, inv ? 1 : 0);
  gfx_rect(x, y, s, s, 2, 1);
  if (face < 1 || face > 6) return;
  const int fg = inv ? 0 : 1;
  const int r = s / 10 > 2 ? s / 10 : 2;
  const int q1 = x + s / 4, q2 = x + s / 2, q3 = x + (s * 3) / 4;
  const int r1 = y + s / 4, r2 = y + s / 2, r3 = y + (s * 3) / 4;
  if (face == 1 || face == 3 || face == 5) gfx_fill_circle(q2, r2, r, fg);
  if (face >= 2) { gfx_fill_circle(q1, r1, r, fg); gfx_fill_circle(q3, r3, r, fg); }
  if (face >= 4) { gfx_fill_circle(q3, r1, r, fg); gfx_fill_circle(q1, r3, r, fg); }
  if (face == 6) { gfx_fill_circle(q1, r2, r, fg); gfx_fill_circle(q3, r2, r, fg); }
}

inline void drawGameHeader(const char* title, const char* status) {
  xui_draw_button(12, 10, 88, 38, "< MENU", 0, XSLATE_FONT_TILE);
  xui_draw_button(gW - 90, 10, 78, 38, "RULES", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 104, 10, gW - 200, 38, title, 1);
  if (gToast[0] && sys_millis() < gToastUntil) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 12, 54, gW - 24, 26, gToast, 1);
  } else {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 12, 54, gW - 24, 26, status, 1);
  }
}

inline void drawGameOverFooter(bool isOver) {
  if (!isOver) return;
  const int y = gH - 68, bw = (gW - 38) / 2;
  if (gMode == PlayMode::Link) {
    const char* rem = gRematch.we_asked ? "WAITING..." : (gRematch.they_asked ? "ACCEPT REMATCH" : "PLAY AGAIN");
    xui_draw_button(14, y, bw, 52, rem, !gRematch.we_asked ? 1 : 0, XSLATE_FONT_UI);
    xui_draw_button(24 + bw, y, bw, 52, "LEAVE", 0, XSLATE_FONT_UI);
  } else {
    xui_draw_button(14, y, bw, 52, "PLAY AGAIN", 1, XSLATE_FONT_UI);
    xui_draw_button(24 + bw, y, bw, 52, "MENU", 0, XSLATE_FONT_UI);
  }
}

}  // namespace tt
