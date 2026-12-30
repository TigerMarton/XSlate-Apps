#pragma once

#include <cstddef>
#include <cstdint>

namespace cs {

enum Color : uint8_t { WHITE = 0, BLACK = 1 };
enum PieceType : uint8_t { PAWN = 0, KNIGHT = 1, BISHOP = 2, ROOK = 3, QUEEN = 4, KING = 5, NO_PT = 6 };
enum Piece : uint8_t {
  WP = 0, WN = 1, WB = 2, WR = 3, WQ = 4, WK = 5,
  BP = 6, BN = 7, BB = 8, BR = 9, BQ = 10, BK = 11,
  NO_PIECE = 12
};

inline Color pieceColor(Piece p) { return p < 6 ? WHITE : BLACK; }
inline PieceType pieceType(Piece p) { return p == NO_PIECE ? NO_PT : static_cast<PieceType>(p % 6); }
inline Piece makePiece(Color c, PieceType pt) { return static_cast<Piece>(c * 6 + pt); }
inline Color flipColor(Color c) { return static_cast<Color>(c ^ 1); }

inline int sqFile(int sq) { return sq & 7; }
inline int sqRank(int sq) { return sq >> 3; }
inline int makeSq(int f, int r) { return r * 8 + f; }
inline uint64_t sqBB(int sq) { return 1ULL << sq; }

// Compact 16-bit move encoding: from(0..5) | to(6..11) | promo(12..14, 0=none, 1=N,2=B,3=R,4=Q) | ep(15)
struct Move {
  uint16_t raw = 0;

  constexpr Move() = default;
  constexpr explicit Move(uint16_t r) : raw(r) {}
  constexpr Move(int from, int to, int promo = 0, bool isEp = false)
      : raw(static_cast<uint16_t>((from & 63) | ((to & 63) << 6) | ((promo & 7) << 12) | (isEp ? 0x8000u : 0u))) {}

  constexpr int from() const { return raw & 63; }
  constexpr int to() const { return (raw >> 6) & 63; }
  constexpr int promo() const { return (raw >> 12) & 7; }  // 0=none, 1=N, 2=B, 3=R, 4=Q
  constexpr bool isEnPassant() const { return (raw & 0x8000u) != 0; }
  constexpr bool isNull() const { return raw == 0; }
  constexpr bool operator==(Move o) const { return raw == o.raw; }
  constexpr bool operator!=(Move o) const { return raw != o.raw; }
};

struct MoveList {
  static constexpr int kMaxMoves = 256;
  Move moves[kMaxMoves];
  int count = 0;

  void push(Move m) {
    if (count < kMaxMoves) moves[count++] = m;
  }
  void clear() { count = 0; }
};

struct UndoInfo {
  Piece captured = NO_PIECE;
  uint8_t castleRights = 0;
  int8_t epSq = -1;
  uint16_t halfmove = 0;
  uint64_t hash = 0;
  bool wasCastle = false;
};

enum CastleBits : uint8_t {
  CASTLE_WK = 1,
  CASTLE_WQ = 2,
  CASTLE_BK = 4,
  CASTLE_BQ = 8,
};

enum class GameStatus : uint8_t {
  Playing = 0,
  CheckmateWhiteWon,
  CheckmateBlackWon,
  Stalemate,
  Draw50Move,
  DrawRepetition,
  DrawInsufficientMaterial,
};

inline constexpr char kStartFen[] = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

// Attack helpers (zero large lookup tables).
uint64_t knightAttacks(int sq);
uint64_t kingAttacks(int sq);
uint64_t pawnAttacks(Color c, int sq);
uint64_t bishopAttacks(int sq, uint64_t occ);
uint64_t rookAttacks(int sq, uint64_t occ);
uint64_t queenAttacks(int sq, uint64_t occ);
uint64_t pieceAttacks(Piece p, int sq, uint64_t occ);
void initZobrist();

class ChessBoard {
 public:
  static constexpr int kMaxHistory = 512;

  uint64_t bb[12]{};
  uint64_t occ[2]{};
  uint64_t occAll = 0;
  Piece sq[64]{};
  Color side = WHITE;
  uint8_t castle = 0;
  int8_t epSq = -1;
  uint16_t halfmove = 0;
  uint16_t fullmove = 1;
  uint64_t hash = 0;

  // Repetition history (Zobrist hashes of positions up to current ply).
  uint64_t history[kMaxHistory]{};
  int historyLen = 0;

  ChessBoard();

  void reset();
  bool setFen(const char* fen);
  int toFen(char* out, size_t cap) const;

  Piece pieceAt(int s) const { return (s >= 0 && s < 64) ? sq[s] : NO_PIECE; }
  int kingSq(Color c) const;
  bool isAttacked(int s, Color by) const;
  bool inCheck(Color c) const;
  bool inCheck() const { return inCheck(side); }
  uint64_t attackersTo(int s, uint64_t occupied) const;

  void generatePseudoLegal(MoveList& out, bool capturesOnly = false) const;
  void generateLegal(MoveList& out, bool capturesOnly = false);
  bool isLegal(Move m);

  void makeMove(Move m, UndoInfo& u);
  void unmakeMove(Move m, const UndoInfo& u);
  void makeNullMove(UndoInfo& u);
  void unmakeNullMove(const UndoInfo& u);

  bool isRepetition() const;
  bool isInsufficientMaterial() const;
  GameStatus status();

  // Move formatting & parsing
  int moveToUci(Move m, char out[6]) const;
  Move parseUci(const char* uci);
  int moveToSan(Move m, char* out, size_t cap);
  Move parseSan(const char* san);

  // Perft (for automated verification)
  uint64_t perft(int depth);

  // Static Exchange Evaluation (simple, signed material gain in cp for move m).
  int see(Move m) const;

 private:
  void recomputeDerived();
  void putPiece(int s, Piece p);
  void removePiece(int s);
  void movePiece(int from, int to);
};

// Minimal PGN serializer/parser helpers (fixed buffers, no heap allocation).
struct PgnGame {
  static constexpr int kMaxPlies = 256;
  char white[32]{};
  char black[32]{};
  char result[8]{};
  char startFen[96]{};
  bool customStart = false;
  Move moves[kMaxPlies]{};
  int plyCount = 0;

  void clear();
  int exportPgn(char* out, size_t cap) const;
  bool importPgn(const char* pgn);
};

}  // namespace cs
