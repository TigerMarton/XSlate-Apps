#include "builtin_engine.h"

#include <cstring>

namespace cs {
namespace {

inline int popcnt64(uint64_t b) { return __builtin_popcountll(b); }
inline int ctz64(uint64_t b) { return __builtin_ctzll(b); }
inline int absInt(int v) { return v < 0 ? -v : v; }
inline int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Compact PeSTO tapered evaluation tables (from White's perspective, index 0=a8..63=h1;
// mirrored via (sq ^ 56) for White since our ChessBoard uses 0=a1..63=h8).
constexpr int kMgVal[6] = {82, 337, 365, 477, 1025, 0};
constexpr int kEgVal[6] = {94, 281, 297, 512, 936, 0};
constexpr int kPhaseInc[6] = {0, 1, 1, 2, 4, 0};
constexpr int kMvvVal[6] = {100, 320, 330, 500, 900, 10000};

constexpr int16_t kMgPawn[64] = {
      0,   0,   0,   0,   0,   0,   0,   0,
     98, 134,  61,  95,  68, 126,  34, -11,
     -6,   7,  26,  31,  65,  56,  25, -20,
    -14,  13,   6,  21,  23,  12,  17, -23,
    -27,  -2,  -5,  12,  17,   6,  10, -25,
    -26,  -4,  -4, -10,   3,   3,  33, -12,
    -35,  -1, -20, -23, -15,  24,  38, -22,
      0,   0,   0,   0,   0,   0,   0,   0,
};
constexpr int16_t kEgPawn[64] = {
      0,   0,   0,   0,   0,   0,   0,   0,
    127, 127, 127, 127, 127, 127, 127, 127,
     94, 100,  85,  67,  56,  53,  82,  84,
     32,  24,  13,   5,  -2,   4,  17,  17,
     13,   9,  -3,  -7,  -7,  -8,   3,  -1,
      4,   7,  -6,   1,   0,  -5,  -1,  -8,
     13,   8,   8,  10,  13,   0,   2,  -7,
      0,   0,   0,   0,   0,   0,   0,   0,
};
constexpr int16_t kMgKnight[64] = {
   -127, -89, -34, -49,  61, -97, -15,-107,
    -73, -41,  72,  36,  23,  62,   7, -17,
    -47,  60,  37,  65,  84, 127,  73,  44,
     -9,  17,  19,  53,  37,  69,  18,  22,
    -13,   4,  16,  13,  28,  19,  21,  -8,
    -23,  -9,  12,  10,  19,  17,  25, -16,
    -29, -53, -12,  -3,  -1,  18, -14, -19,
   -105, -21, -58, -33, -17, -28, -19, -23,
};
constexpr int16_t kEgKnight[64] = {
    -58, -38, -13, -28, -31, -27, -63, -99,
    -25,  -8, -25,  -2,  -9, -25, -24, -52,
    -24, -20,  10,   9,  -1,  -9, -19, -41,
    -17,   3,  22,  22,  22,  11,   8, -18,
    -18,  -6,  16,  25,  16,  17,   4, -18,
    -23,  -3,  -1,  15,  10,  -3, -20, -22,
    -42, -20, -10,  -5,  -2, -20, -23, -44,
    -29, -51, -23, -15, -22, -18, -50, -64,
};
constexpr int16_t kMgBishop[64] = {
    -29,   4, -82, -37, -25, -42,   7,  -8,
    -26,  16, -18, -13,  30,  59,  18, -47,
    -16,  37,  43,  40,  35,  50,  37,  -2,
     -4,   5,  19,  50,  37,  37,   7,  -2,
     -6,  13,  13,  26,  34,  12,  10,   4,
      0,  15,  15,  15,  14,  27,  18,  10,
      4,  15,  16,   0,   7,  21,  33,   1,
    -33,  -3, -14, -21, -13, -12, -39, -21,
};
constexpr int16_t kEgBishop[64] = {
    -14, -21, -11,  -8,  -7,  -9, -17, -24,
     -8,  -4,   7, -12,  -3, -13,  -4, -14,
      2,  -8,   0,  -1,  -2,   6,   0,   4,
     -3,   9,  12,   9,  14,  10,   3,   2,
     -6,   3,  13,  19,   7,  10,  -3,  -9,
    -12,  -3,   8,  10,  13,   3,  -7, -15,
    -14, -18,  -7,  -1,   4,  -9, -15, -27,
    -23,  -9, -23,  -5,  -9, -16,  -5, -17,
};
constexpr int16_t kMgRook[64] = {
     32,  42,  32,  51,  63,   9,  31,  43,
     27,  32,  58,  62,  80,  67,  26,  44,
     -5,  19,  26,  36,  17,  45,  61,  16,
    -24, -11,   7,  26,  24,  35,  -8, -20,
    -36, -26, -12,  -1,   9,  -7,   6, -23,
    -45, -25, -16, -17,   3,   0,  -5, -33,
    -44, -16, -20,  -9,  -1,  11,  -6, -71,
    -19, -13,   1,  17,  16,   7, -37, -26,
};
constexpr int16_t kEgRook[64] = {
     13,  10,  18,  15,  12,  12,   8,   5,
     11,  13,  13,  11,  -3,   3,   8,   3,
      7,   7,   7,   5,   4,  -3,  -5,  -3,
      4,   3,  13,   1,   2,   1,  -1,   2,
      3,   5,   8,   4,  -5,  -6,  -8, -11,
     -4,   0,  -5,  -1,  -7, -12,  -8, -16,
     -6,  -6,   0,   2,  -9,  -9, -11,  -3,
     -9,   2,   3,  -1,  -5, -13,   4, -20,
};
constexpr int16_t kMgQueen[64] = {
    -28,   0,  29,  12,  59,  44,  43,  45,
    -24, -39,  -5,   1, -16,  57,  28,  54,
    -13, -17,   7,   8,  29,  56,  47,  57,
    -27, -27, -16, -16,  -1,  17,  -2,   1,
     -9, -26,  -9, -10,  -2,  -4,   3,  -3,
    -14,   2, -11,  -2,  -5,   2,  14,   5,
    -35,  -8,  11,   2,   8,  15,  -3,   1,
     -1, -18,  -9,  10, -15, -25, -31, -50,
};
constexpr int16_t kEgQueen[64] = {
     -9,  22,  22,  27,  27,  19,  10,  20,
    -17,  20,  32,  41,  58,  25,  30,   0,
    -20,   6,   9,  49,  47,  35,  19,   9,
      3,  22,  24,  45,  57,  40,  57,  36,
    -18,  28,  19,  47,  31,  34,  39,  23,
    -16, -27,  15,   6,   9,  17,  10,   5,
    -22, -23, -30, -16, -16, -23, -36, -32,
    -33, -28, -22, -43,  -5, -32, -20, -41,
};
constexpr int16_t kMgKing[64] = {
    -65,  23,  16, -15, -56, -34,   2,  13,
     29,  -1, -20,  -7,  -8,  -4, -38, -29,
     -9,  24,   2, -16, -20,   6,  22, -22,
    -17, -20, -12, -27, -30, -25, -14, -36,
    -49,  -1, -27, -39, -46, -44, -33, -51,
    -14, -14, -22, -46, -44, -30, -15, -27,
      1,   7,  -8, -64, -43, -16,   9,   8,
    -15,  36,  12, -54,   8, -28,  24,  14,
};
constexpr int16_t kEgKing[64] = {
    -74, -35, -18, -18, -11,  15,   4, -17,
    -12,  17,  14,  17,  17,  38,  23,  11,
     10,  17,  23,  15,  20,  45,  44,  13,
     -8,  22,  24,  27,  26,  33,  26,   3,
    -18,  -4,  21,  24,  27,  23,   9, -11,
    -19,  -3,  11,  21,  23,  16,   7,  -9,
    -27, -11,   4,  13,  14,   4,  -5, -17,
    -53, -34, -21, -11, -28, -14, -24, -43,
};

constexpr const int16_t* kMgTbl[6] = {kMgPawn, kMgKnight, kMgBishop, kMgRook, kMgQueen, kMgKing};
constexpr const int16_t* kEgTbl[6] = {kEgPawn, kEgKnight, kEgBishop, kEgRook, kEgQueen, kEgKing};

uint32_t xorshift32(uint32_t& s) {
  if (s == 0) s = 0x6d2b79f5u;
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

uint64_t fileMask(int f) { return 0x0101010101010101ULL << f; }

}  // namespace

BuiltInEngine::BuiltInEngine() { clear(); }

void BuiltInEngine::clear() {
  for (int i = 0; i < kTtSize; ++i) tt_[i] = TTEntry{};
  std::memset(killers_, 0, sizeof(killers_));
  std::memset(history_, 0, sizeof(history_));
  nodes_ = 0;
  stop_ = false;
}

int16_t BuiltInEngine::scoreToMateIn(int scoreCp) {
  if (scoreCp > kMateScore - 100) {
    const int plies = kMateScore - scoreCp;
    return static_cast<int16_t>((plies + 1) / 2);
  }
  if (scoreCp < -(kMateScore - 100)) {
    const int plies = kMateScore + scoreCp;
    return static_cast<int16_t>(-((plies + 1) / 2));
  }
  return 0;
}

int BuiltInEngine::evaluate(const ChessBoard& board) {
  int mg[2] = {0, 0};
  int eg[2] = {0, 0};
  int phase = 0;

  for (int c = 0; c < 2; ++c) {
    const int base = c * 6;
    for (int pt = PAWN; pt <= KING; ++pt) {
      uint64_t pieces = board.bb[base + pt];
      while (pieces) {
        const int s = ctz64(pieces);
        pieces &= pieces - 1;
        // PeSTO tables are indexed 0=a8..63=h1; ChessBoard is 0=a1..63=h8.
        const int idx = (c == WHITE) ? (s ^ 56) : s;
        mg[c] += kMgVal[pt] + kMgTbl[pt][idx];
        eg[c] += kEgVal[pt] + kEgTbl[pt][idx];
        phase += kPhaseInc[pt];
      }
    }
    // Bishop pair bonus
    if (popcnt64(board.bb[base + BISHOP]) >= 2) {
      mg[c] += 30;
      eg[c] += 45;
    }
    // Rooks on open / semi-open files + pawn shield for castled king
    const uint64_t ownPawns = board.bb[base + PAWN];
    const uint64_t oppPawns = board.bb[(c ^ 1) * 6 + PAWN];
    uint64_t rooks = board.bb[base + ROOK];
    while (rooks) {
      const int s = ctz64(rooks);
      rooks &= rooks - 1;
      const uint64_t fm = fileMask(sqFile(s));
      if (!(ownPawns & fm)) {
        if (!(oppPawns & fm)) {
          mg[c] += 22;
          eg[c] += 12;
        } else {
          mg[c] += 11;
          eg[c] += 6;
        }
      }
    }
    // Passed pawns
    uint64_t pawns = ownPawns;
    while (pawns) {
      const int s = ctz64(pawns);
      pawns &= pawns - 1;
      const int f = sqFile(s);
      const int r = sqRank(s);
      uint64_t adjFiles = fileMask(f);
      if (f > 0) adjFiles |= fileMask(f - 1);
      if (f < 7) adjFiles |= fileMask(f + 1);
      uint64_t ahead = 0;
      if (c == WHITE) {
        if (r < 7) ahead = ~((1ULL << ((r + 1) * 8)) - 1);
      } else {
        if (r > 0) ahead = (1ULL << (r * 8)) - 1;
      }
      if (!(oppPawns & adjFiles & ahead)) {
        const int adv = (c == WHITE) ? r : (7 - r);
        static constexpr int kPassedEg[8] = {0, 5, 12, 24, 48, 85, 140, 0};
        mg[c] += kPassedEg[adv] / 2;
        eg[c] += kPassedEg[adv];
      }
    }
    // King pawn shield (midgame)
    const int ks = board.kingSq(static_cast<Color>(c));
    if (ks >= 0) {
      const int kf = sqFile(ks);
      const int kr = sqRank(ks);
      if ((c == WHITE && kr == 0 && (kf >= 5 || kf <= 2)) ||
          (c == BLACK && kr == 7 && (kf >= 5 || kf <= 2))) {
        const int sr = (c == WHITE) ? 1 : 6;
        for (int df = -1; df <= 1; ++df) {
          const int f = kf + df;
          if (f >= 0 && f < 8 && (ownPawns & sqBB(makeSq(f, sr)))) {
            mg[c] += 10;
          }
        }
      }
    }
  }

  if (phase > 24) phase = 24;
  const int mgDiff = mg[board.side] - mg[flipColor(board.side)];
  const int egDiff = eg[board.side] - eg[flipColor(board.side)];
  return (mgDiff * phase + egDiff * (24 - phase)) / 24 + 8;  // small tempo bonus
}

bool BuiltInEngine::checkStop() {
  if (stop_) return true;
  if (maxNodes_ > 0 && nodes_ >= maxNodes_) {
    stop_ = true;
    return true;
  }
  if (shouldStop_ && (nodes_ & 255u) == 0 && shouldStop_(stopCtx_)) {
    stop_ = true;
    return true;
  }
  return false;
}

bool BuiltInEngine::hasNonPawnMaterial(const ChessBoard& board, Color c) const {
  const int base = c * 6;
  return (board.bb[base + KNIGHT] | board.bb[base + BISHOP] | board.bb[base + ROOK] | board.bb[base + QUEEN]) != 0;
}

int BuiltInEngine::scoreMove(const ChessBoard& board, Move m, Move ttMove, int ply) const {
  if (m == ttMove) return 1000000;
  const Piece victim = m.isEnPassant() ? makePiece(flipColor(board.side), PAWN) : board.pieceAt(m.to());
  if (victim != NO_PIECE) {
    const Piece attacker = board.pieceAt(m.from());
    return 100000 + kMvvVal[pieceType(victim)] * 10 - kMvvVal[pieceType(attacker)];
  }
  if (m.promo() != 0) return 90000 + m.promo() * 1000;
  if (ply < kMaxPly) {
    if (m == killers_[ply][0]) return 80000;
    if (m == killers_[ply][1]) return 70000;
  }
  return history_[board.side][m.from()][m.to()];
}

void BuiltInEngine::sortNext(MoveList& list, int scores[], int startIdx) const {
  int bestIdx = startIdx;
  int bestScore = scores[startIdx];
  for (int i = startIdx + 1; i < list.count; ++i) {
    if (scores[i] > bestScore) {
      bestScore = scores[i];
      bestIdx = i;
    }
  }
  if (bestIdx != startIdx) {
    Move tm = list.moves[startIdx];
    list.moves[startIdx] = list.moves[bestIdx];
    list.moves[bestIdx] = tm;
    int ts = scores[startIdx];
    scores[startIdx] = scores[bestIdx];
    scores[bestIdx] = ts;
  }
}

int BuiltInEngine::qsearch(ChessBoard& board, int alpha, int beta, int ply) {
  ++nodes_;
  if (checkStop()) return 0;
  if (ply >= kMaxPly - 1) return evaluate(board);

  const int standPat = evaluate(board);
  if (standPat >= beta) return beta;
  if (standPat > alpha) alpha = standPat;

  MoveList caps;
  board.generateLegal(caps, true);
  if (caps.count == 0) return alpha;

  int scores[MoveList::kMaxMoves];
  for (int i = 0; i < caps.count; ++i) {
    scores[i] = scoreMove(board, caps.moves[i], Move{}, ply);
  }
  for (int i = 0; i < caps.count; ++i) {
    sortNext(caps, scores, i);
    const Move m = caps.moves[i];
    // Simple delta/SEE pruning for obviously losing captures (skip promotions).
    if (m.promo() == 0 && board.see(m) < -50) continue;
    UndoInfo u;
    board.makeMove(m, u);
    const int score = -qsearch(board, -beta, -alpha, ply + 1);
    board.unmakeMove(m, u);
    if (stop_) return 0;
    if (score >= beta) return beta;
    if (score > alpha) alpha = score;
  }
  return alpha;
}

int BuiltInEngine::negamax(ChessBoard& board, int depth, int alpha, int beta, int ply, bool allowNull,
                           Move pvOut[12], int& pvLenOut) {
  pvLenOut = 0;
  if (ply >= kMaxPly - 1) return evaluate(board);

  if (ply > 0 && (board.halfmove >= 100 || board.isRepetition() || board.isInsufficientMaterial())) {
    return 0;
  }

  const bool inChk = board.inCheck();
  if (inChk && depth < kMaxPly - 2) ++depth;  // check extension

  if (depth <= 0) {
    return qsearch(board, alpha, beta, ply);
  }

  ++nodes_;
  if (checkStop()) return 0;

  const int origAlpha = alpha;
  TTEntry& tte = tt_[board.hash & kTtMask];
  Move ttMove{};
  if (tte.flag != 0 && tte.key == board.hash) {
    ttMove = Move(tte.bestMove);
    if (ply > 0 && tte.depth >= depth) {
      int ttScore = tte.score;
      if (ttScore > kMateScore - 100) ttScore -= ply;
      else if (ttScore < -(kMateScore - 100)) ttScore += ply;
      if (tte.flag == 1) return ttScore;
      if (tte.flag == 2 && ttScore >= beta) return ttScore;
      if (tte.flag == 3 && ttScore <= alpha) return ttScore;
    }
  }

  // Null-move pruning (with non-pawn endgame guard).
  if (allowNull && !inChk && depth >= 3 && ply > 0 && hasNonPawnMaterial(board, board.side)) {
    UndoInfo u;
    board.makeNullMove(u);
    Move dummyPv[12];
    int dummyLen = 0;
    const int nScore = -negamax(board, depth - 3, -beta, -beta + 1, ply + 1, false, dummyPv, dummyLen);
    board.unmakeNullMove(u);
    if (stop_) return 0;
    if (nScore >= beta) return beta;
  }

  MoveList legal;
  board.generateLegal(legal, false);
  if (legal.count == 0) {
    return inChk ? -(kMateScore - ply) : 0;
  }

  int scores[MoveList::kMaxMoves];
  for (int i = 0; i < legal.count; ++i) {
    scores[i] = scoreMove(board, legal.moves[i], ttMove, ply);
  }

  Move bestMove{};
  int bestScore = -kInfScore;
  Move childPv[12];
  int childPvLen = 0;

  for (int i = 0; i < legal.count; ++i) {
    sortNext(legal, scores, i);
    const Move m = legal.moves[i];
    const bool isQuiet = (board.pieceAt(m.to()) == NO_PIECE && !m.isEnPassant() && m.promo() == 0);
    UndoInfo u;
    board.makeMove(m, u);

    int score = 0;
    if (i == 0) {
      score = -negamax(board, depth - 1, -beta, -alpha, ply + 1, true, childPv, childPvLen);
    } else {
      // Mild LMR for late quiet moves.
      int reduce = (depth >= 3 && i >= 4 && isQuiet && !inChk && !board.inCheck()) ? 1 : 0;
      score = -negamax(board, depth - 1 - reduce, -alpha - 1, -alpha, ply + 1, true, childPv, childPvLen);
      if (score > alpha && reduce > 0 && !stop_) {
        score = -negamax(board, depth - 1, -alpha - 1, -alpha, ply + 1, true, childPv, childPvLen);
      }
      if (score > alpha && score < beta && !stop_) {
        score = -negamax(board, depth - 1, -beta, -alpha, ply + 1, true, childPv, childPvLen);
      }
    }
    board.unmakeMove(m, u);
    if (stop_) return 0;

    if (score > bestScore) {
      bestScore = score;
      bestMove = m;
      if (score > alpha) {
        alpha = score;
        pvOut[0] = m;
        const int copyLen = childPvLen < 11 ? childPvLen : 11;
        for (int k = 0; k < copyLen; ++k) pvOut[k + 1] = childPv[k];
        pvLenOut = copyLen + 1;
        if (alpha >= beta) {
          if (isQuiet && ply < kMaxPly) {
            if (killers_[ply][0] != m) {
              killers_[ply][1] = killers_[ply][0];
              killers_[ply][0] = m;
            }
            int h = history_[board.side][m.from()][m.to()] + depth * depth;
            history_[board.side][m.from()][m.to()] = static_cast<int16_t>(clampInt(h, -16000, 16000));
          }
          break;
        }
      }
    }
  }

  // Store TT entry.
  if (tte.flag == 0 || tte.key != board.hash || depth >= tte.depth) {
    int storeScore = bestScore;
    if (storeScore > kMateScore - 100) storeScore += ply;
    else if (storeScore < -(kMateScore - 100)) storeScore -= ply;
    tte.key = board.hash;
    tte.score = static_cast<int16_t>(storeScore);
    tte.bestMove = bestMove.raw;
    tte.depth = static_cast<int8_t>(depth);
    tte.flag = (bestScore <= origAlpha) ? 3 : (bestScore >= beta ? 2 : 1);
  }
  return bestScore;
}

SearchResult BuiltInEngine::search(ChessBoard& board, const SearchOptions& opts) {
  SearchResult res{};
  nodes_ = 0;
  stop_ = false;
  maxNodes_ = opts.maxNodes;
  shouldStop_ = opts.shouldStop;
  stopCtx_ = opts.stopCtx;

  MoveList legal;
  board.generateLegal(legal, false);
  if (legal.count == 0) return res;

  const int wantPv = clampInt(opts.multiPv, 1, 3);
  const int actualPv = (legal.count < wantPv) ? legal.count : wantPv;
  const int targetDepth = clampInt(opts.maxDepth, 1, 10);

  Move excluded[3]{};
  int excludedCount = 0;

  for (int pvIdx = 0; pvIdx < actualPv; ++pvIdx) {
    PvLine bestLine{};
    bestLine.moveCount = 1;
    bestLine.moves[0] = legal.moves[0];
    bool haveLine = false;

    for (int d = 1; d <= targetDepth; ++d) {
      int bestScore = -kInfScore;
      Move bestRoot{};
      Move bestChildPv[12]{};
      int bestChildLen = 0;
      int alpha = -kInfScore;

      for (int i = 0; i < legal.count; ++i) {
        const Move m = legal.moves[i];
        bool skip = false;
        for (int e = 0; e < excludedCount; ++e) {
          if (excluded[e] == m) {
            skip = true;
            break;
          }
        }
        if (skip) continue;

        UndoInfo u;
        board.makeMove(m, u);
        Move childPv[12]{};
        int childLen = 0;
        const int score = -negamax(board, d - 1, -kInfScore, -alpha, 1, true, childPv, childLen);
        board.unmakeMove(m, u);

        if (stop_) break;
        if (score > bestScore) {
          bestScore = score;
          bestRoot = m;
          bestChildLen = childLen;
          for (int k = 0; k < childLen && k < 11; ++k) bestChildPv[k] = childPv[k];
          if (score > alpha) alpha = score;
        }
      }

      if (stop_) break;
      if (!bestRoot.isNull()) {
        bestLine.scoreCp = static_cast<int16_t>(clampInt(bestScore, -kMateScore, kMateScore));
        bestLine.mateIn = scoreToMateIn(bestScore);
        bestLine.depth = static_cast<uint8_t>(d);
        bestLine.moves[0] = bestRoot;
        int len = bestChildLen < 11 ? bestChildLen : 11;
        for (int k = 0; k < len; ++k) bestLine.moves[k + 1] = bestChildPv[k];
        bestLine.moveCount = static_cast<uint8_t>(len + 1);
        haveLine = true;
        if (bestLine.mateIn > 0 && d >= bestLine.mateIn * 2) break;
      }
    }

    if (haveLine) {
      res.pvs[res.pvCount++] = bestLine;
      if (excludedCount < 3) excluded[excludedCount++] = bestLine.moves[0];
    }
    if (stop_) break;
  }

  res.nodes = nodes_;
  res.cancelled = stop_;
  if (res.pvCount > 0) {
    res.bestMove = res.pvs[0].moves[0];
    // Apply controlled inaccuracy noise on lower skill levels (1..7).
    if (opts.skillLevel < 8 && res.pvCount > 1) {
      uint32_t rng = opts.rngSeed;
      const int pickMax = (opts.skillLevel <= 2) ? 3 : 2;
      const int threshold = (8 - opts.skillLevel) * 14;  // % chance to pick sub-optimal PV
      if (static_cast<int>(xorshift32(rng) % 100) < threshold) {
        const int idx = 1 + static_cast<int>(xorshift32(rng) % static_cast<uint32_t>(pickMax - 1));
        if (idx < res.pvCount && absInt(res.pvs[0].scoreCp - res.pvs[idx].scoreCp) < 350) {
          res.bestMove = res.pvs[idx].moves[0];
        }
      }
    }
  } else {
    res.bestMove = legal.moves[0];
  }
  return res;
}

SearchResult BuiltInEngine::searchLevel(ChessBoard& board, int level, uint32_t rngSeed,
                                        bool (*shouldStop)(void*), void* stopCtx) {
  static constexpr uint8_t kDepthByLevel[8] = {1, 1, 2, 2, 3, 3, 4, 5};
  static constexpr uint32_t kNodesByLevel[8] = {400, 1000, 2500, 6000, 14000, 28000, 55000, 95000};
  const int idx = clampInt(level, 1, 8) - 1;
  SearchOptions opts;
  opts.maxDepth = kDepthByLevel[idx];
  opts.maxNodes = kNodesByLevel[idx];
  opts.multiPv = (level < 8) ? 3 : 1;
  opts.skillLevel = static_cast<uint8_t>(idx + 1);
  opts.rngSeed = rngSeed;
  opts.shouldStop = shouldStop;
  opts.stopCtx = stopCtx;
  return search(board, opts);
}

}  // namespace cs
