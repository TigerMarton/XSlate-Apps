#pragma once

#include <cstdint>

#include "chess_board.h"

namespace cs {

constexpr int kMateScore = 30000;
constexpr int kInfScore = 32000;

struct PvLine {
  int16_t scoreCp = 0;  // from side-to-move perspective
  int16_t mateIn = 0;   // 0 if not mate; +N mate for stm (in moves), -N mated
  uint8_t depth = 0;
  uint8_t moveCount = 0;
  Move moves[12]{};
};

struct SearchResult {
  Move bestMove{};
  uint8_t pvCount = 0;  // 0..3
  PvLine pvs[3]{};
  uint32_t nodes = 0;
  bool cancelled = false;
};

struct SearchOptions {
  int maxDepth = 4;
  uint32_t maxNodes = 0;       // 0 = unlimited
  uint8_t multiPv = 1;         // 1..3
  uint8_t skillLevel = 8;      // 1..8 (8 = full strength)
  uint32_t rngSeed = 0x12345u;
  bool (*shouldStop)(void* ctx) = nullptr;
  void* stopCtx = nullptr;
};

class BuiltInEngine {
 public:
  // 8,192 * 16 bytes = 128 KB fixed TT inside static/BSS storage.
  static constexpr int kTtSize = 8192;
  static constexpr int kTtMask = kTtSize - 1;
  static constexpr int kMaxPly = 32;

  BuiltInEngine();
  void clear();

  // Static evaluation from side-to-move perspective (centipawns).
  static int evaluate(const ChessBoard& board);

  // Full iterative-deepening search (supports Multi-PV 1..3 and Levels 1..8).
  SearchResult search(ChessBoard& board, const SearchOptions& opts);

  // Convenience search for a Lichess-like level (1..8).
  SearchResult searchLevel(ChessBoard& board, int level, uint32_t rngSeed,
                           bool (*shouldStop)(void*) = nullptr, void* stopCtx = nullptr);

  static int16_t scoreToMateIn(int scoreCp);

 private:
  struct TTEntry {
    uint64_t key = 0;
    int16_t score = 0;
    uint16_t bestMove = 0;
    int8_t depth = -1;
    uint8_t flag = 0;  // 0=empty, 1=exact, 2=lower, 3=upper
    uint16_t pad = 0;
  };
  static_assert(sizeof(TTEntry) == 16, "TTEntry must be 16 bytes for 128 KB TT");

  TTEntry tt_[kTtSize]{};
  Move killers_[kMaxPly][2]{};
  int16_t history_[2][64][64]{};
  uint32_t nodes_ = 0;
  bool stop_ = false;
  uint32_t maxNodes_ = 0;
  bool (*shouldStop_)(void*) = nullptr;
  void* stopCtx_ = nullptr;

  bool checkStop();
  int qsearch(ChessBoard& board, int alpha, int beta, int ply);
  int negamax(ChessBoard& board, int depth, int alpha, int beta, int ply, bool allowNull,
              Move pvOut[12], int& pvLenOut);
  int scoreMove(const ChessBoard& board, Move m, Move ttMove, int ply) const;
  void sortNext(MoveList& list, int scores[], int startIdx) const;
  bool hasNonPawnMaterial(const ChessBoard& board, Color c) const;
};

}  // namespace cs
