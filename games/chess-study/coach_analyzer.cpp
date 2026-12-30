#include "coach_analyzer.h"

#include <cstdio>
#include <cstring>

namespace cs {
namespace {

inline int ctz64(uint64_t b) { return __builtin_ctzll(b); }
inline int absInt(int v) { return v < 0 ? -v : v; }

constexpr int kPtVal[6] = {100, 320, 330, 500, 900, 20000};

const char* ptName(PieceType pt) {
  switch (pt) {
    case PAWN: return "pawn";
    case KNIGHT: return "knight";
    case BISHOP: return "bishop";
    case ROOK: return "rook";
    case QUEEN: return "queen";
    case KING: return "king";
    default: return "piece";
  }
}

void sqName(int s, char out[3]) {
  out[0] = char('a' + sqFile(s));
  out[1] = char('1' + sqRank(s));
  out[2] = '\0';
}

// Precomputed 50 + 50*(2/(1+exp(-0.00368208*cp))-1) for cp = 0, 50, ..., 1000.
constexpr uint8_t kWinPctPos[21] = {
    50, 55, 59, 64, 68, 71, 75, 78, 81, 84, 86, 88, 90, 92, 93, 94, 95, 96, 97, 97, 98,
};

bool isFork(const ChessBoard& after, Color mover, int movedSq, PieceType movedPt) {
  if (movedSq < 0 || movedPt == KING) return false;
  const Color opp = flipColor(mover);
  const Piece p = makePiece(mover, movedPt);
  const uint64_t atk = pieceAttacks(p, movedSq, after.occAll) & after.occ[opp];
  int goodTargets = 0;
  uint64_t t = atk;
  while (t) {
    const int sq = ctz64(t);
    t &= t - 1;
    const PieceType tpt = pieceType(after.sq[sq]);
    if (tpt == KING) {
      ++goodTargets;
    } else if (tpt > movedPt) {
      ++goodTargets;
    } else if (!after.isAttacked(sq, opp)) {
      ++goodTargets;
    }
  }
  return goodTargets >= 2;
}

bool isSliderPinOrSkewer(const ChessBoard& after, Color mover, int movedSq, PieceType movedPt, bool& outSkewer) {
  outSkewer = false;
  if (movedPt != BISHOP && movedPt != ROOK && movedPt != QUEEN) return false;
  const Color opp = flipColor(mover);
  const int f0 = sqFile(movedSq), r0 = sqRank(movedSq);
  static constexpr int kDirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
  const int dStart = (movedPt == BISHOP) ? 4 : 0;
  const int dEnd = (movedPt == ROOK) ? 4 : 8;
  for (int d = dStart; d < dEnd; ++d) {
    int df = kDirs[d][0], dr = kDirs[d][1];
    int f = f0 + df, r = r0 + dr;
    Piece first = NO_PIECE;
    while (f >= 0 && f < 8 && r >= 0 && r < 8) {
      const Piece p = after.sq[makeSq(f, r)];
      if (p != NO_PIECE) {
        if (pieceColor(p) != opp) break;
        if (first == NO_PIECE) {
          first = p;
        } else {
          const PieceType t1 = pieceType(first);
          const PieceType t2 = pieceType(p);
          if ((t2 == KING || t2 == QUEEN || t2 == ROOK) && kPtVal[t2] > kPtVal[t1]) return true;
          if ((t1 == KING || t1 == QUEEN) && kPtVal[t1] > kPtVal[t2] && t2 >= ROOK) {
            outSkewer = true;
            return true;
          }
          break;
        }
      }
      f += df;
      r += dr;
    }
  }
  return false;
}

bool isBackRankThreat(const ChessBoard& after, Color mover, int movedSq, PieceType movedPt) {
  if (movedPt != ROOK && movedPt != QUEEN) return false;
  const int backRank = (mover == WHITE) ? 7 : 0;
  if (sqRank(movedSq) != backRank) return false;
  const int ksq = after.kingSq(flipColor(mover));
  if (ksq < 0 || sqRank(ksq) != backRank) return false;
  return after.inCheck(flipColor(mover));
}

bool isHangingBefore(const ChessBoard& board, Color c, int sq) {
  if (sq < 0 || board.sq[sq] == NO_PIECE || pieceColor(board.sq[sq]) != c) return false;
  const PieceType pt = pieceType(board.sq[sq]);
  if (pt == KING || pt == PAWN) return false;
  if (!board.isAttacked(sq, flipColor(c))) return false;
  return !board.isAttacked(sq, c);
}

bool isDiscoveredCheck(ChessBoard& before, Move m, Color mover) {
  const int ksq = before.kingSq(flipColor(mover));
  if (ksq < 0) return false;
  UndoInfo u;
  before.makeMove(m, u);
  const bool chk = before.inCheck(flipColor(mover));
  const bool direct = chk && (pieceAttacks(before.sq[m.to()], m.to(), before.occAll) & sqBB(ksq));
  before.unmakeMove(m, u);
  return chk && !direct;
}

}  // namespace

int CoachAnalyzer::winPct(int scoreCp) {
  if (scoreCp >= kMateScore - 100) return 100;
  if (scoreCp <= -(kMateScore - 100)) return 0;
  const bool neg = scoreCp < 0;
  int a = absInt(scoreCp);
  if (a >= 1000) return neg ? 2 : 98;
  const int idx = a / 50;
  const int rem = a % 50;
  const int w = kWinPctPos[idx] + ((kWinPctPos[idx + 1] - kWinPctPos[idx]) * rem) / 50;
  return neg ? (100 - w) : w;
}

MoveQuality CoachAnalyzer::classifyLoss(int cpLoss, bool allowedMate) {
  if (allowedMate || cpLoss > 250) return MoveQuality::Blunder;
  if (cpLoss > 120) return MoveQuality::Mistake;
  if (cpLoss > 50) return MoveQuality::Inaccuracy;
  if (cpLoss > 15) return MoveQuality::Good;
  return MoveQuality::Best;
}

const char* CoachAnalyzer::qualityBadge(MoveQuality q) {
  switch (q) {
    case MoveQuality::Inaccuracy: return "?!";
    case MoveQuality::Mistake: return "?";
    case MoveQuality::Blunder: return "??";
    default: return "";
  }
}

int CoachAnalyzer::moveAccuracy(int winPctBefore, int winPctAfter) {
  const int drop = winPctBefore - winPctAfter;
  if (drop <= 0) return 100;
  int acc = 100 - drop * 3;
  if (acc < 0) acc = 0;
  return acc;
}

Motif CoachAnalyzer::detectMotif(ChessBoard& board, Move move, int mateIn, const PvLine*) {
  if (move.isNull()) return Motif::None;
  if (mateIn > 0) return Motif::ForcedMate;
  const Color mover = board.side;
  const Piece moved = board.pieceAt(move.from());
  const PieceType movedPt = pieceType(moved);
  const Piece captured = move.isEnPassant() ? makePiece(flipColor(mover), PAWN) : board.pieceAt(move.to());

  if (movedPt == PAWN && (move.promo() != 0 || sqRank(move.to()) == (mover == WHITE ? 6 : 1))) {
    return Motif::Promotion;
  }

  if (isDiscoveredCheck(board, move, mover)) return Motif::DiscoveredAttack;

  const bool savedHanging = isHangingBefore(board, mover, move.from());

  UndoInfo u;
  board.makeMove(move, u);
  const bool backRank = isBackRankThreat(board, mover, move.to(), movedPt);
  const bool fork = isFork(board, mover, move.to(), movedPt);
  bool skewer = false;
  const bool pin = isSliderPinOrSkewer(board, mover, move.to(), movedPt, skewer);
  const bool safeAfter = !board.isAttacked(move.to(), flipColor(mover)) ||
                         board.isAttacked(move.to(), mover);
  board.unmakeMove(move, u);

  if (backRank) return Motif::BackRank;
  if (captured != NO_PIECE && board.see(move) >= 150) return Motif::HangingPiece;
  if (fork) return Motif::Fork;
  if (pin) return skewer ? Motif::Skewer : Motif::Pin;
  if (savedHanging && safeAfter) return Motif::SavesPiece;

  if (movedPt == KING && absInt(move.to() - move.from()) == 2) return Motif::Castle;
  if ((movedPt == KNIGHT || movedPt == BISHOP) &&
      sqRank(move.from()) == (mover == WHITE ? 0 : 7)) {
    return Motif::Development;
  }
  if (movedPt == PAWN && (move.to() == 27 || move.to() == 28 || move.to() == 35 || move.to() == 36)) {
    return Motif::CenterControl;
  }
  if (movedPt == ROOK && sqRank(move.to()) == (mover == WHITE ? 6 : 1)) {
    return Motif::OpenFile;
  }
  if (movedPt == PAWN && sqRank(move.to()) >= (mover == WHITE ? 4 : 2)) {
    return Motif::PassedPawn;
  }
  if (movedPt == KING && board.fullmove >= 25) return Motif::KingEndgame;
  return Motif::None;
}

CoachHint CoachAnalyzer::buildHint(ChessBoard& board, const SearchResult& result) {
  CoachHint h{};
  if (result.pvCount == 0 && result.bestMove.isNull()) {
    std::strcpy(h.nudge, "Hint: no legal move available.");
    return h;
  }
  const PvLine* pv = result.pvCount > 0 ? &result.pvs[0] : nullptr;
  h.bestMove = !result.bestMove.isNull() ? result.bestMove : pv->moves[0];
  const int mateIn = pv ? pv->mateIn : 0;
  h.motif = detectMotif(board, h.bestMove, mateIn, pv);

  const Piece moved = board.pieceAt(h.bestMove.from());
  const PieceType pt = pieceType(moved);
  const Piece cap = h.bestMove.isEnPassant() ? makePiece(flipColor(board.side), PAWN) : board.pieceAt(h.bestMove.to());
  char fromStr[3], toStr[3], san[16] = {};
  sqName(h.bestMove.from(), fromStr);
  sqName(h.bestMove.to(), toStr);
  board.moveToSan(h.bestMove, san, sizeof(san));

  switch (h.motif) {
    case Motif::ForcedMate:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: look for a forced checkmate.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: start with the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s forces mate in %d move%s.", san,
                    mateIn > 0 ? mateIn : 1, mateIn == 1 ? "" : "s");
      break;
    case Motif::Promotion:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: push your passed pawn.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: advance the pawn on %s.", fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s threatens immediate promotion.", san);
      break;
    case Motif::HangingPiece:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: look for an undefended piece.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s wins the %s on %s.", san,
                    ptName(pieceType(cap)), toStr);
      break;
    case Motif::Fork:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: look for a %s fork.", ptName(pt));
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s attacks two targets at once.", san);
      break;
    case Motif::Pin:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: look for a pin along a line.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s pins an enemy piece to a higher target.", san);
      break;
    case Motif::Skewer:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: look for a skewer.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s skewers a valuable piece behind it.", san);
      break;
    case Motif::DiscoveredAttack:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: look for a discovered check.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s uncovers a check from behind.", san);
      break;
    case Motif::BackRank:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: target the enemy back rank.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: use the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s exploits a weak back rank.", san);
      break;
    case Motif::SavesPiece:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: rescue a piece under attack.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s moves your hanging %s to safety.", san, ptName(pt));
      break;
    case Motif::Castle:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: secure your king.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the king on %s.", fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s tucks the king away and activates the rook.", san);
      break;
    case Motif::Development:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: develop a minor piece.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: develop the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s develops actively toward the center.", san);
      break;
    case Motif::CenterControl:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: fight for the center.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: advance the pawn on %s.", fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s claims central space.", san);
      break;
    case Motif::OpenFile:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: activate your rook.");
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: move the rook on %s.", fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s invades the 7th rank.", san);
      break;
    default:
      std::snprintf(h.nudge, sizeof(h.nudge), "Hint: improve your %s.", ptName(pt));
      std::snprintf(h.highlight, sizeof(h.highlight), "Hint: consider the %s on %s.", ptName(pt), fromStr);
      std::snprintf(h.why, sizeof(h.why), "%s is the strongest move here.", san);
      break;
  }

  // Format up to 6 plies of PV in SAN.
  if (pv && pv->moveCount > 0) {
    ChessBoard copy = board;
    size_t pos = 0;
    const int n = pv->moveCount < 6 ? pv->moveCount : 6;
    for (int i = 0; i < n; ++i) {
      char msan[16];
      if (!copy.moveToSan(pv->moves[i], msan, sizeof(msan))) break;
      const int w = std::snprintf(h.pvSan + pos, sizeof(h.pvSan) - pos, "%s%s", i > 0 ? " " : "", msan);
      if (w <= 0 || pos + static_cast<size_t>(w) >= sizeof(h.pvSan)) break;
      pos += static_cast<size_t>(w);
      UndoInfo u;
      copy.makeMove(pv->moves[i], u);
    }
  }
  return h;
}

void CoachAnalyzer::explainBlunder(ChessBoard& board, Move played, Move, int cpLoss,
                                   Move oppReply, int oppMateIn, char out[128]) {
  if (!out) return;
  char playSan[16] = {}, replySan[16] = {};
  board.moveToSan(played, playSan, sizeof(playSan));
  if (oppReply.isNull()) {
    std::snprintf(out, 128, "%s loses ~%.1f pawns.", playSan, cpLoss / 100.0f);
    return;
  }
  UndoInfo u;
  board.makeMove(played, u);
  board.moveToSan(oppReply, replySan, sizeof(replySan));
  const Motif oppMotif = detectMotif(board, oppReply, oppMateIn);
  const Piece cap = oppReply.isEnPassant() ? makePiece(flipColor(board.side), PAWN) : board.pieceAt(oppReply.to());
  char sqStr[3];
  sqName(oppReply.to(), sqStr);
  board.unmakeMove(played, u);

  if (oppMateIn > 0) {
    std::snprintf(out, 128, "Allows mate in %d after %s.", oppMateIn, replySan);
  } else if (oppMotif == Motif::Fork) {
    std::snprintf(out, 128, "Allows %s forking two pieces.", replySan);
  } else if (cap != NO_PIECE && pieceType(cap) >= KNIGHT) {
    std::snprintf(out, 128, "Hangs %s on %s (after %s).", ptName(pieceType(cap)), sqStr, replySan);
  } else {
    std::snprintf(out, 128, "%s loses advantage (after %s).", playSan, replySan);
  }
}

}  // namespace cs
