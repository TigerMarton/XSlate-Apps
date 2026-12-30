#pragma once

#include <cstdint>

#include "builtin_engine.h"
#include "chess_board.h"

namespace cs {

enum class MoveQuality : uint8_t {
  Best = 0,
  Good,
  Inaccuracy,  // ?! (51..120 cp loss)
  Mistake,     // ?  (121..250 cp loss)
  Blunder,     // ?? (>250 cp loss or allows forced mate)
};

enum class Motif : uint8_t {
  None = 0,
  ForcedMate,
  Promotion,
  HangingPiece,
  Fork,
  Pin,
  Skewer,
  DiscoveredAttack,
  BackRank,
  SavesPiece,
  Castle,
  Development,
  CenterControl,
  OpenFile,
  PassedPawn,
  KingEndgame,
};

struct CoachHint {
  Motif motif = Motif::None;
  Move bestMove{};
  char nudge[64]{};      // Level 1: category only (no square)
  char highlight[64]{};  // Level 2: origin square + concept
  char why[128]{};       // Level 3: plain-English explanation + move
  char pvSan[80]{};      // Top PV line in SAN (up to 6 plies)
};

class CoachAnalyzer {
 public:
  // Lichess-style Win% (0..100) using precomputed logistic curve (no libm exp()).
  static int winPct(int scoreCp);
  static MoveQuality classifyLoss(int cpLoss, bool allowedMate = false);
  static const char* qualityBadge(MoveQuality q);  // "", "?!", "?", "??"
  static int moveAccuracy(int winPctBefore, int winPctAfter);

  // Detect primary tactical/positional motif for `move` on `board`.
  static Motif detectMotif(ChessBoard& board, Move move, int mateIn = 0, const PvLine* pv = nullptr);

  // Build progressive 3-level CoachHint from an engine SearchResult.
  static CoachHint buildHint(ChessBoard& board, const SearchResult& result);

  // Build a blunder/mistake warning explaining why `played` is bad via opponent's `reply`.
  static void explainBlunder(ChessBoard& board, Move played, Move bestMove, int cpLoss,
                             Move oppReply, int oppMateIn, char out[128]);
};

}  // namespace cs
