#include "chess_board.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace cs {
namespace {

bool g_zobristReady = false;
uint64_t g_zPsq[12][64];
uint64_t g_zCastle[16];
uint64_t g_zEp[9];
uint64_t g_zSide;

uint64_t g_knightAtk[64];
uint64_t g_kingAtk[64];
uint64_t g_pawnAtk[2][64];

uint64_t splitmix64(uint64_t& x) {
  uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}

inline int ctz64(uint64_t b) { return __builtin_ctzll(b); }
inline int popcnt64(uint64_t b) { return __builtin_popcountll(b); }

constexpr int kPieceValCp[6] = {100, 320, 330, 500, 900, 20000};

uint64_t rayAttacks(int sq, uint64_t occ, int df, int dr) {
  uint64_t atk = 0;
  int f = sqFile(sq) + df;
  int r = sqRank(sq) + dr;
  while (f >= 0 && f < 8 && r >= 0 && r < 8) {
    const uint64_t bit = sqBB(makeSq(f, r));
    atk |= bit;
    if (occ & bit) break;
    f += df;
    r += dr;
  }
  return atk;
}

char ptToUpper(int pt) {
  static constexpr char kChars[] = "PNBRQK";
  return (pt >= 0 && pt < 6) ? kChars[pt] : '?';
}

char promoToChar(int p) {
  switch (p) {
    case 1: return 'n';
    case 2: return 'b';
    case 3: return 'r';
    case 4: return 'q';
    default: return '\0';
  }
}

int charToPromo(char c) {
  switch (std::tolower(static_cast<unsigned char>(c))) {
    case 'n': return 1;
    case 'b': return 2;
    case 'r': return 3;
    case 'q': return 4;
    default: return 0;
  }
}

Piece charToPiece(char c) {
  switch (c) {
    case 'P': return WP;
    case 'N': return WN;
    case 'B': return WB;
    case 'R': return WR;
    case 'Q': return WQ;
    case 'K': return WK;
    case 'p': return BP;
    case 'n': return BN;
    case 'b': return BB;
    case 'r': return BR;
    case 'q': return BQ;
    case 'k': return BK;
    default: return NO_PIECE;
  }
}

char pieceToChar(Piece p) {
  static constexpr char kChars[] = "PNBRQKpnbrqk";
  return p < 12 ? kChars[p] : '.';
}

uint8_t castleMaskForSq(int s) {
  uint8_t m = 0xFFu;
  if (s == 0) m &= ~CASTLE_WQ;
  if (s == 7) m &= ~CASTLE_WK;
  if (s == 4) m &= ~(CASTLE_WK | CASTLE_WQ);
  if (s == 56) m &= ~CASTLE_BQ;
  if (s == 63) m &= ~CASTLE_BK;
  if (s == 60) m &= ~(CASTLE_BK | CASTLE_BQ);
  return m;
}

}  // namespace

void initZobrist() {
  if (g_zobristReady) return;
  uint64_t seed = 0x51a7e2026c4e55ULL;
  for (int p = 0; p < 12; ++p)
    for (int s = 0; s < 64; ++s) g_zPsq[p][s] = splitmix64(seed);
  for (int c = 0; c < 16; ++c) g_zCastle[c] = splitmix64(seed);
  for (int e = 0; e < 9; ++e) g_zEp[e] = splitmix64(seed);
  g_zSide = splitmix64(seed);

  static constexpr int kN[8][2] = {{-2, -1}, {-2, 1}, {-1, -2}, {-1, 2}, {1, -2}, {1, 2}, {2, -1}, {2, 1}};
  static constexpr int kK[8][2] = {{-1, -1}, {-1, 0}, {-1, 1}, {0, -1}, {0, 1}, {1, -1}, {1, 0}, {1, 1}};
  for (int s = 0; s < 64; ++s) {
    const int f = sqFile(s), r = sqRank(s);
    uint64_t na = 0, ka = 0;
    for (auto& d : kN) {
      int nf = f + d[0], nr = r + d[1];
      if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) na |= sqBB(makeSq(nf, nr));
    }
    for (auto& d : kK) {
      int nf = f + d[0], nr = r + d[1];
      if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) ka |= sqBB(makeSq(nf, nr));
    }
    g_knightAtk[s] = na;
    g_kingAtk[s] = ka;

    uint64_t wp = 0, bp = 0;
    if (r < 7) {
      if (f > 0) wp |= sqBB(makeSq(f - 1, r + 1));
      if (f < 7) wp |= sqBB(makeSq(f + 1, r + 1));
    }
    if (r > 0) {
      if (f > 0) bp |= sqBB(makeSq(f - 1, r - 1));
      if (f < 7) bp |= sqBB(makeSq(f + 1, r - 1));
    }
    g_pawnAtk[WHITE][s] = wp;
    g_pawnAtk[BLACK][s] = bp;
  }
  g_zobristReady = true;
}

uint64_t knightAttacks(int sq) {
  if (!g_zobristReady) initZobrist();
  return g_knightAtk[sq];
}
uint64_t kingAttacks(int sq) {
  if (!g_zobristReady) initZobrist();
  return g_kingAtk[sq];
}
uint64_t pawnAttacks(Color c, int sq) {
  if (!g_zobristReady) initZobrist();
  return g_pawnAtk[c][sq];
}
uint64_t bishopAttacks(int sq, uint64_t occ) {
  return rayAttacks(sq, occ, 1, 1) | rayAttacks(sq, occ, 1, -1) |
         rayAttacks(sq, occ, -1, 1) | rayAttacks(sq, occ, -1, -1);
}
uint64_t rookAttacks(int sq, uint64_t occ) {
  return rayAttacks(sq, occ, 1, 0) | rayAttacks(sq, occ, -1, 0) |
         rayAttacks(sq, occ, 0, 1) | rayAttacks(sq, occ, 0, -1);
}
uint64_t queenAttacks(int sq, uint64_t occ) { return bishopAttacks(sq, occ) | rookAttacks(sq, occ); }
uint64_t pieceAttacks(Piece p, int sq, uint64_t occ) {
  switch (pieceType(p)) {
    case PAWN: return pawnAttacks(pieceColor(p), sq);
    case KNIGHT: return knightAttacks(sq);
    case BISHOP: return bishopAttacks(sq, occ);
    case ROOK: return rookAttacks(sq, occ);
    case QUEEN: return queenAttacks(sq, occ);
    case KING: return kingAttacks(sq);
    default: return 0;
  }
}

ChessBoard::ChessBoard() {
  initZobrist();
  reset();
}

void ChessBoard::reset() { setFen(kStartFen); }

void ChessBoard::recomputeDerived() {
  occ[WHITE] = occ[BLACK] = 0;
  hash = 0;
  for (int p = 0; p < 6; ++p) occ[WHITE] |= bb[p];
  for (int p = 6; p < 12; ++p) occ[BLACK] |= bb[p];
  occAll = occ[WHITE] | occ[BLACK];
  for (int s = 0; s < 64; ++s) {
    if (sq[s] != NO_PIECE) hash ^= g_zPsq[sq[s]][s];
  }
  hash ^= g_zCastle[castle & 15];
  hash ^= g_zEp[epSq >= 0 ? sqFile(epSq) : 8];
  if (side == BLACK) hash ^= g_zSide;
}

void ChessBoard::putPiece(int s, Piece p) {
  const uint64_t bit = sqBB(s);
  sq[s] = p;
  bb[p] |= bit;
  occ[pieceColor(p)] |= bit;
  occAll |= bit;
  hash ^= g_zPsq[p][s];
}

void ChessBoard::removePiece(int s) {
  const Piece p = sq[s];
  if (p == NO_PIECE) return;
  const uint64_t bit = sqBB(s);
  sq[s] = NO_PIECE;
  bb[p] &= ~bit;
  occ[pieceColor(p)] &= ~bit;
  occAll &= ~bit;
  hash ^= g_zPsq[p][s];
}

void ChessBoard::movePiece(int from, int to) {
  const Piece p = sq[from];
  const uint64_t fromTo = sqBB(from) | sqBB(to);
  sq[from] = NO_PIECE;
  sq[to] = p;
  bb[p] ^= fromTo;
  occ[pieceColor(p)] ^= fromTo;
  occAll ^= fromTo;
  hash ^= g_zPsq[p][from] ^ g_zPsq[p][to];
}

bool ChessBoard::setFen(const char* fen) {
  if (!fen) return false;
  initZobrist();
  std::memset(bb, 0, sizeof(bb));
  for (int i = 0; i < 64; ++i) sq[i] = NO_PIECE;
  side = WHITE;
  castle = 0;
  epSq = -1;
  halfmove = 0;
  fullmove = 1;
  historyLen = 0;

  const char* p = fen;
  while (*p == ' ') ++p;
  int r = 7, f = 0;
  while (*p && *p != ' ') {
    if (*p == '/') {
      if (f != 8 || r == 0) return false;
      --r;
      f = 0;
    } else if (*p >= '1' && *p <= '8') {
      f += (*p - '0');
      if (f > 8) return false;
    } else {
      const Piece pc = charToPiece(*p);
      if (pc == NO_PIECE || f >= 8) return false;
      const int s = makeSq(f, r);
      sq[s] = pc;
      bb[pc] |= sqBB(s);
      ++f;
    }
    ++p;
  }
  if (r != 0 || f != 8) return false;

  while (*p == ' ') ++p;
  if (*p == 'w') side = WHITE;
  else if (*p == 'b') side = BLACK;
  else return false;
  ++p;

  while (*p == ' ') ++p;
  if (*p == '-') {
    ++p;
  } else {
    while (*p && *p != ' ') {
      if (*p == 'K') castle |= CASTLE_WK;
      else if (*p == 'Q') castle |= CASTLE_WQ;
      else if (*p == 'k') castle |= CASTLE_BK;
      else if (*p == 'q') castle |= CASTLE_BQ;
      else return false;
      ++p;
    }
  }

  while (*p == ' ') ++p;
  if (*p == '-') {
    epSq = -1;
    ++p;
  } else if (p[0] >= 'a' && p[0] <= 'h' && p[1] >= '1' && p[1] <= '8') {
    epSq = static_cast<int8_t>(makeSq(p[0] - 'a', p[1] - '1'));
    p += 2;
  } else if (*p != '\0') {
    return false;
  }

  while (*p == ' ') ++p;
  if (std::isdigit(static_cast<unsigned char>(*p))) {
    int v = 0;
    while (std::isdigit(static_cast<unsigned char>(*p))) v = v * 10 + (*p++ - '0');
    halfmove = static_cast<uint16_t>(v);
  }
  while (*p == ' ') ++p;
  if (std::isdigit(static_cast<unsigned char>(*p))) {
    int v = 0;
    while (std::isdigit(static_cast<unsigned char>(*p))) v = v * 10 + (*p++ - '0');
    fullmove = static_cast<uint16_t>(v > 0 ? v : 1);
  }

  if (popcnt64(bb[WK]) != 1 || popcnt64(bb[BK]) != 1) return false;
  recomputeDerived();
  history[historyLen++] = hash;
  return true;
}

int ChessBoard::toFen(char* out, size_t cap) const {
  if (!out || cap < 24) return 0;
  size_t pos = 0;
  for (int r = 7; r >= 0; --r) {
    int empty = 0;
    for (int f = 0; f < 8; ++f) {
      const Piece p = sq[makeSq(f, r)];
      if (p == NO_PIECE) {
        ++empty;
      } else {
        if (empty > 0) {
          if (pos + 1 >= cap) return 0;
          out[pos++] = char('0' + empty);
          empty = 0;
        }
        if (pos + 1 >= cap) return 0;
        out[pos++] = pieceToChar(p);
      }
    }
    if (empty > 0) {
      if (pos + 1 >= cap) return 0;
      out[pos++] = char('0' + empty);
    }
    if (r > 0) {
      if (pos + 1 >= cap) return 0;
      out[pos++] = '/';
    }
  }
  char tail[32];
  char cstr[5] = {};
  int ci = 0;
  if (castle & CASTLE_WK) cstr[ci++] = 'K';
  if (castle & CASTLE_WQ) cstr[ci++] = 'Q';
  if (castle & CASTLE_BK) cstr[ci++] = 'k';
  if (castle & CASTLE_BQ) cstr[ci++] = 'q';
  if (ci == 0) cstr[ci++] = '-';
  char epstr[3] = {'-', '\0', '\0'};
  if (epSq >= 0) {
    epstr[0] = char('a' + sqFile(epSq));
    epstr[1] = char('1' + sqRank(epSq));
  }
  const int n = std::snprintf(tail, sizeof(tail), " %c %s %s %u %u",
                              side == WHITE ? 'w' : 'b', cstr, epstr,
                              unsigned(halfmove), unsigned(fullmove));
  if (n <= 0 || pos + static_cast<size_t>(n) >= cap) return 0;
  std::memcpy(out + pos, tail, static_cast<size_t>(n) + 1);
  return static_cast<int>(pos + static_cast<size_t>(n));
}

int ChessBoard::kingSq(Color c) const {
  const uint64_t k = bb[makePiece(c, KING)];
  return k ? ctz64(k) : -1;
}

bool ChessBoard::isAttacked(int s, Color by) const {
  if (s < 0 || s >= 64) return false;
  const int base = by * 6;
  if (g_pawnAtk[flipColor(by)][s] & bb[base + PAWN]) return true;
  if (g_knightAtk[s] & bb[base + KNIGHT]) return true;
  if (g_kingAtk[s] & bb[base + KING]) return true;
  if (bishopAttacks(s, occAll) & (bb[base + BISHOP] | bb[base + QUEEN])) return true;
  if (rookAttacks(s, occAll) & (bb[base + ROOK] | bb[base + QUEEN])) return true;
  return false;
}

uint64_t ChessBoard::attackersTo(int s, uint64_t occupied) const {
  const uint64_t bishopsW = bb[WB] | bb[WQ];
  const uint64_t bishopsB = bb[BB] | bb[BQ];
  const uint64_t rooksW = bb[WR] | bb[WQ];
  const uint64_t rooksB = bb[BR] | bb[BQ];
  return (g_pawnAtk[BLACK][s] & bb[WP]) |
         (g_pawnAtk[WHITE][s] & bb[BP]) |
         (g_knightAtk[s] & (bb[WN] | bb[BN])) |
         (g_kingAtk[s] & (bb[WK] | bb[BK])) |
         (bishopAttacks(s, occupied) & (bishopsW | bishopsB)) |
         (rookAttacks(s, occupied) & (rooksW | rooksB));
}

bool ChessBoard::inCheck(Color c) const {
  const int k = kingSq(c);
  return k >= 0 && isAttacked(k, flipColor(c));
}

void ChessBoard::generatePseudoLegal(MoveList& out, bool capturesOnly) const {
  out.clear();
  const Color us = side;
  const Color them = flipColor(us);
  const int base = us * 6;
  const uint64_t enemy = occ[them];
  const uint64_t targetMask = capturesOnly ? enemy : ~occ[us];

  // Pawns
  uint64_t pawns = bb[base + PAWN];
  const int fwd = us == WHITE ? 8 : -8;
  const int startRank = us == WHITE ? 1 : 6;
  const int promoRank = us == WHITE ? 7 : 0;
  while (pawns) {
    const int from = ctz64(pawns);
    pawns &= pawns - 1;
    const int to = from + fwd;
    // Pushes
    if (!capturesOnly && to >= 0 && to < 64 && !(occAll & sqBB(to))) {
      if (sqRank(to) == promoRank) {
        out.push(Move(from, to, 4));
        out.push(Move(from, to, 3));
        out.push(Move(from, to, 2));
        out.push(Move(from, to, 1));
      } else {
        out.push(Move(from, to));
        if (sqRank(from) == startRank) {
          const int to2 = from + 2 * fwd;
          if (!(occAll & sqBB(to2))) out.push(Move(from, to2));
        }
      }
    }
    // Captures
    uint64_t caps = g_pawnAtk[us][from] & enemy;
    while (caps) {
      const int cto = ctz64(caps);
      caps &= caps - 1;
      if (sqRank(cto) == promoRank) {
        out.push(Move(from, cto, 4));
        out.push(Move(from, cto, 3));
        out.push(Move(from, cto, 2));
        out.push(Move(from, cto, 1));
      } else {
        out.push(Move(from, cto));
      }
    }
    // En passant
    if (epSq >= 0 && (g_pawnAtk[us][from] & sqBB(epSq))) {
      out.push(Move(from, epSq, 0, true));
    }
    // Also generate quiet promotions during capturesOnly (quiescence).
    if (capturesOnly && to >= 0 && to < 64 && !(occAll & sqBB(to)) && sqRank(to) == promoRank) {
      out.push(Move(from, to, 4));
    }
  }

  // Knights
  uint64_t knights = bb[base + KNIGHT];
  while (knights) {
    const int from = ctz64(knights);
    knights &= knights - 1;
    uint64_t atk = g_knightAtk[from] & targetMask;
    while (atk) {
      out.push(Move(from, ctz64(atk)));
      atk &= atk - 1;
    }
  }

  // Bishops
  uint64_t bishops = bb[base + BISHOP];
  while (bishops) {
    const int from = ctz64(bishops);
    bishops &= bishops - 1;
    uint64_t atk = bishopAttacks(from, occAll) & targetMask;
    while (atk) {
      out.push(Move(from, ctz64(atk)));
      atk &= atk - 1;
    }
  }

  // Rooks
  uint64_t rooks = bb[base + ROOK];
  while (rooks) {
    const int from = ctz64(rooks);
    rooks &= rooks - 1;
    uint64_t atk = rookAttacks(from, occAll) & targetMask;
    while (atk) {
      out.push(Move(from, ctz64(atk)));
      atk &= atk - 1;
    }
  }

  // Queens
  uint64_t queens = bb[base + QUEEN];
  while (queens) {
    const int from = ctz64(queens);
    queens &= queens - 1;
    uint64_t atk = queenAttacks(from, occAll) & targetMask;
    while (atk) {
      out.push(Move(from, ctz64(atk)));
      atk &= atk - 1;
    }
  }

  // King
  const int ksq = kingSq(us);
  if (ksq >= 0) {
    uint64_t atk = g_kingAtk[ksq] & targetMask;
    while (atk) {
      out.push(Move(ksq, ctz64(atk)));
      atk &= atk - 1;
    }
    if (!capturesOnly) {
      if (us == WHITE && ksq == 4) {
        if ((castle & CASTLE_WK) && sq[7] == WR && sq[5] == NO_PIECE && sq[6] == NO_PIECE &&
            !isAttacked(4, BLACK) && !isAttacked(5, BLACK) && !isAttacked(6, BLACK)) {
          out.push(Move(4, 6));
        }
        if ((castle & CASTLE_WQ) && sq[0] == WR && sq[1] == NO_PIECE && sq[2] == NO_PIECE && sq[3] == NO_PIECE &&
            !isAttacked(4, BLACK) && !isAttacked(3, BLACK) && !isAttacked(2, BLACK)) {
          out.push(Move(4, 2));
        }
      } else if (us == BLACK && ksq == 60) {
        if ((castle & CASTLE_BK) && sq[63] == BR && sq[61] == NO_PIECE && sq[62] == NO_PIECE &&
            !isAttacked(60, WHITE) && !isAttacked(61, WHITE) && !isAttacked(62, WHITE)) {
          out.push(Move(60, 62));
        }
        if ((castle & CASTLE_BQ) && sq[56] == BR && sq[57] == NO_PIECE && sq[58] == NO_PIECE && sq[59] == NO_PIECE &&
            !isAttacked(60, WHITE) && !isAttacked(59, WHITE) && !isAttacked(58, WHITE)) {
          out.push(Move(60, 58));
        }
      }
    }
  }
}

void ChessBoard::makeMove(Move m, UndoInfo& u) {
  const int from = m.from();
  const int to = m.to();
  const Piece pc = sq[from];
  const Color us = side;
  const PieceType pt = pieceType(pc);

  u.castleRights = castle;
  u.epSq = epSq;
  u.halfmove = halfmove;
  u.hash = hash;
  u.wasCastle = false;
  u.captured = NO_PIECE;

  // Clear old ep/castle hash terms.
  hash ^= g_zCastle[castle & 15];
  hash ^= g_zEp[epSq >= 0 ? sqFile(epSq) : 8];
  epSq = -1;

  if (m.isEnPassant()) {
    const int capSq = us == WHITE ? (to - 8) : (to + 8);
    u.captured = sq[capSq];
    removePiece(capSq);
  } else if (sq[to] != NO_PIECE) {
    u.captured = sq[to];
    removePiece(to);
  }

  movePiece(from, to);

  // Promotion
  if (m.promo() != 0 && pt == PAWN) {
    const PieceType promoPt = static_cast<PieceType>(m.promo());  // 1=N,2=B,3=R,4=Q
    removePiece(to);
    putPiece(to, makePiece(us, promoPt));
  }

  // Double pawn push sets ep square
  if (pt == PAWN && ((to - from) == 16 || (from - to) == 16)) {
    epSq = static_cast<int8_t>((from + to) / 2);
  }

  // Castling rook move
  if (pt == KING && (to - from == 2 || from - to == 2)) {
    u.wasCastle = true;
    if (to == 6) movePiece(7, 5);
    else if (to == 2) movePiece(0, 3);
    else if (to == 62) movePiece(63, 61);
    else if (to == 58) movePiece(56, 59);
  }

  castle &= castleMaskForSq(from);
  castle &= castleMaskForSq(to);
  halfmove = (pt == PAWN || u.captured != NO_PIECE) ? 0 : uint16_t(halfmove + 1);
  if (us == BLACK) ++fullmove;
  side = flipColor(side);

  hash ^= g_zCastle[castle & 15];
  hash ^= g_zEp[epSq >= 0 ? sqFile(epSq) : 8];
  hash ^= g_zSide;

  if (historyLen < kMaxHistory) {
    history[historyLen++] = hash;
  } else {
    ++historyLen;
  }
}

void ChessBoard::unmakeMove(Move m, const UndoInfo& u) {
  const int from = m.from();
  const int to = m.to();
  side = flipColor(side);
  const Color us = side;
  if (us == BLACK) --fullmove;
  if (historyLen > 0) --historyLen;

  if (u.wasCastle) {
    if (to == 6) movePiece(5, 7);
    else if (to == 2) movePiece(3, 0);
    else if (to == 62) movePiece(61, 63);
    else if (to == 58) movePiece(59, 56);
  }

  if (m.promo() != 0) {
    removePiece(to);
    putPiece(from, makePiece(us, PAWN));
  } else {
    movePiece(to, from);
  }

  if (m.isEnPassant()) {
    const int capSq = us == WHITE ? (to - 8) : (to + 8);
    if (u.captured != NO_PIECE) putPiece(capSq, u.captured);
  } else if (u.captured != NO_PIECE) {
    putPiece(to, u.captured);
  }

  castle = u.castleRights;
  epSq = u.epSq;
  halfmove = u.halfmove;
  hash = u.hash;
}

void ChessBoard::makeNullMove(UndoInfo& u) {
  u.castleRights = castle;
  u.epSq = epSq;
  u.halfmove = halfmove;
  u.hash = hash;
  u.captured = NO_PIECE;
  u.wasCastle = false;
  hash ^= g_zEp[epSq >= 0 ? sqFile(epSq) : 8];
  epSq = -1;
  hash ^= g_zEp[8];
  side = flipColor(side);
  hash ^= g_zSide;
  ++halfmove;
  if (historyLen < kMaxHistory) history[historyLen++] = hash;
  else ++historyLen;
}

void ChessBoard::unmakeNullMove(const UndoInfo& u) {
  side = flipColor(side);
  if (historyLen > 0) --historyLen;
  castle = u.castleRights;
  epSq = u.epSq;
  halfmove = u.halfmove;
  hash = u.hash;
}

void ChessBoard::generateLegal(MoveList& out, bool capturesOnly) {
  MoveList pseudo;
  generatePseudoLegal(pseudo, capturesOnly);
  out.clear();
  const Color us = side;
  for (int i = 0; i < pseudo.count; ++i) {
    UndoInfo u;
    makeMove(pseudo.moves[i], u);
    const bool legal = !inCheck(us);
    unmakeMove(pseudo.moves[i], u);
    if (legal) out.push(pseudo.moves[i]);
  }
}

bool ChessBoard::isLegal(Move m) {
  MoveList legal;
  generateLegal(legal, false);
  for (int i = 0; i < legal.count; ++i) {
    if (legal.moves[i] == m) return true;
  }
  return false;
}

bool ChessBoard::isRepetition() const {
  if (historyLen < 5 || halfmove < 4) return false;
  const int end = (historyLen < kMaxHistory) ? historyLen - 1 : kMaxHistory - 1;
  const int start = end - halfmove;
  int count = 1;
  for (int i = end - 2; i >= 0 && i >= start; i -= 2) {
    if (history[i] == hash) {
      if (++count >= 3) return true;
    }
  }
  return false;
}

bool ChessBoard::isInsufficientMaterial() const {
  if (bb[WP] || bb[BP] || bb[WR] || bb[BR] || bb[WQ] || bb[BQ]) return false;
  const int wn = popcnt64(bb[WN]);
  const int bn = popcnt64(bb[BN]);
  const int wb = popcnt64(bb[WB]);
  const int bbC = popcnt64(bb[BB]);
  const int minorTotal = wn + bn + wb + bbC;
  if (minorTotal <= 1) return true;
  if (wn == 0 && bn == 0 && wb == 1 && bbC == 1) {
    const int ws = ctz64(bb[WB]);
    const int bs = ctz64(bb[BB]);
    if (((sqFile(ws) + sqRank(ws)) & 1) == ((sqFile(bs) + sqRank(bs)) & 1)) return true;
  }
  return false;
}

GameStatus ChessBoard::status() {
  MoveList legal;
  generateLegal(legal, false);
  if (legal.count == 0) {
    if (inCheck(side)) {
      return side == WHITE ? GameStatus::CheckmateBlackWon : GameStatus::CheckmateWhiteWon;
    }
    return GameStatus::Stalemate;
  }
  if (halfmove >= 100) return GameStatus::Draw50Move;
  if (isInsufficientMaterial()) return GameStatus::DrawInsufficientMaterial;
  if (isRepetition()) return GameStatus::DrawRepetition;
  return GameStatus::Playing;
}

int ChessBoard::moveToUci(Move m, char out[6]) const {
  if (!out) return 0;
  if (m.isNull()) {
    out[0] = '\0';
    return 0;
  }
  out[0] = char('a' + sqFile(m.from()));
  out[1] = char('1' + sqRank(m.from()));
  out[2] = char('a' + sqFile(m.to()));
  out[3] = char('1' + sqRank(m.to()));
  int len = 4;
  if (m.promo() != 0) out[len++] = promoToChar(m.promo());
  out[len] = '\0';
  return len;
}

Move ChessBoard::parseUci(const char* uci) {
  if (!uci || std::strlen(uci) < 4) return Move{};
  if (uci[0] < 'a' || uci[0] > 'h' || uci[1] < '1' || uci[1] > '8' ||
      uci[2] < 'a' || uci[2] > 'h' || uci[3] < '1' || uci[3] > '8') return Move{};
  const int from = makeSq(uci[0] - 'a', uci[1] - '1');
  const int to = makeSq(uci[2] - 'a', uci[3] - '1');
  const int promo = (uci[4] != '\0') ? charToPromo(uci[4]) : 0;
  MoveList legal;
  generateLegal(legal, false);
  for (int i = 0; i < legal.count; ++i) {
    const Move m = legal.moves[i];
    if (m.from() == from && m.to() == to && m.promo() == promo) return m;
  }
  return Move{};
}

int ChessBoard::moveToSan(Move m, char* out, size_t cap) {
  if (!out || cap < 8 || m.isNull()) return 0;
  const Piece pc = sq[m.from()];
  if (pc == NO_PIECE) return 0;
  const PieceType pt = pieceType(pc);
  char buf[16];
  int len = 0;

  if (pt == KING && (m.to() - m.from() == 2)) {
    std::strcpy(buf, "O-O");
    len = 3;
  } else if (pt == KING && (m.from() - m.to() == 2)) {
    std::strcpy(buf, "O-O-O");
    len = 5;
  } else {
    const bool isCap = (sq[m.to()] != NO_PIECE) || m.isEnPassant();
    if (pt == PAWN) {
      if (isCap) {
        buf[len++] = char('a' + sqFile(m.from()));
        buf[len++] = 'x';
      }
    } else {
      buf[len++] = ptToUpper(pt);
      MoveList legal;
      generateLegal(legal, false);
      bool other = false, sameFile = false, sameRank = false;
      for (int i = 0; i < legal.count; ++i) {
        const Move o = legal.moves[i];
        if (o == m || o.to() != m.to() || sq[o.from()] != pc) continue;
        other = true;
        if (sqFile(o.from()) == sqFile(m.from())) sameFile = true;
        if (sqRank(o.from()) == sqRank(m.from())) sameRank = true;
      }
      if (other) {
        if (!sameFile) buf[len++] = char('a' + sqFile(m.from()));
        else if (!sameRank) buf[len++] = char('1' + sqRank(m.from()));
        else {
          buf[len++] = char('a' + sqFile(m.from()));
          buf[len++] = char('1' + sqRank(m.from()));
        }
      }
      if (isCap) buf[len++] = 'x';
    }
    buf[len++] = char('a' + sqFile(m.to()));
    buf[len++] = char('1' + sqRank(m.to()));
    if (m.promo() != 0) {
      buf[len++] = '=';
      buf[len++] = ptToUpper(m.promo());
    }
  }

  UndoInfo u;
  makeMove(m, u);
  if (inCheck(side)) {
    MoveList reply;
    generateLegal(reply, false);
    buf[len++] = (reply.count == 0) ? '#' : '+';
  }
  unmakeMove(m, u);
  buf[len] = '\0';
  if (static_cast<size_t>(len) >= cap) return 0;
  std::memcpy(out, buf, static_cast<size_t>(len) + 1);
  return len;
}

Move ChessBoard::parseSan(const char* san) {
  if (!san || !san[0]) return Move{};
  // Try exact UCI first as convenience.
  if (Move u = parseUci(san); !u.isNull()) return u;

  char clean[16];
  int clen = 0;
  for (int i = 0; san[i] && clen < 15; ++i) {
    char c = san[i];
    if (c == '+' || c == '#' || c == '!' || c == '?') continue;
    clean[clen++] = c;
  }
  clean[clen] = '\0';

  MoveList legal;
  generateLegal(legal, false);

  // Castling
  if (std::strcmp(clean, "O-O") == 0 || std::strcmp(clean, "0-0") == 0) {
    const int kFrom = side == WHITE ? 4 : 60;
    const int kTo = side == WHITE ? 6 : 62;
    for (int i = 0; i < legal.count; ++i)
      if (legal.moves[i].from() == kFrom && legal.moves[i].to() == kTo) return legal.moves[i];
    return Move{};
  }
  if (std::strcmp(clean, "O-O-O") == 0 || std::strcmp(clean, "0-0-0") == 0) {
    const int kFrom = side == WHITE ? 4 : 60;
    const int kTo = side == WHITE ? 2 : 58;
    for (int i = 0; i < legal.count; ++i)
      if (legal.moves[i].from() == kFrom && legal.moves[i].to() == kTo) return legal.moves[i];
    return Move{};
  }

  // Fallback: match against moveToSan stripped of +/#/!/?
  for (int i = 0; i < legal.count; ++i) {
    char cand[16];
    moveToSan(legal.moves[i], cand, sizeof(cand));
    char cclean[16];
    int ccl = 0;
    for (int j = 0; cand[j] && ccl < 15; ++j) {
      if (cand[j] == '+' || cand[j] == '#') continue;
      cclean[ccl++] = cand[j];
    }
    cclean[ccl] = '\0';
    if (std::strcmp(clean, cclean) == 0) return legal.moves[i];
  }
  return Move{};
}

uint64_t ChessBoard::perft(int depth) {
  if (depth <= 0) return 1ULL;
  MoveList legal;
  generateLegal(legal, false);
  if (depth == 1) return static_cast<uint64_t>(legal.count);
  uint64_t nodes = 0;
  for (int i = 0; i < legal.count; ++i) {
    UndoInfo u;
    makeMove(legal.moves[i], u);
    nodes += perft(depth - 1);
    unmakeMove(legal.moves[i], u);
  }
  return nodes;
}

int ChessBoard::see(Move m) const {
  const int from = m.from();
  const int to = m.to();
  if (sq[from] == NO_PIECE) return 0;
  int gain[32];
  int d = 0;
  const Piece captured = m.isEnPassant() ? makePiece(flipColor(side), PAWN) : sq[to];
  gain[0] = (captured != NO_PIECE) ? kPieceValCp[pieceType(captured)] : 0;
  if (m.promo() != 0) gain[0] += kPieceValCp[m.promo()] - kPieceValCp[PAWN];

  PieceType attackerPt = m.promo() != 0 ? static_cast<PieceType>(m.promo()) : pieceType(sq[from]);
  uint64_t occupied = occAll ^ sqBB(from);
  if (m.isEnPassant()) occupied ^= sqBB(side == WHITE ? to - 8 : to + 8);
  Color stm = flipColor(side);
  uint64_t attackers = attackersTo(to, occupied) & occupied;

  while (d < 31) {
    const int base = stm * 6;
    uint64_t mine = attackers & occ[stm];
    if (!mine) break;
    int nextSq = -1;
    PieceType nextPt = NO_PT;
    for (int pt = PAWN; pt <= KING; ++pt) {
      uint64_t subset = mine & bb[base + pt];
      if (subset) {
        nextSq = ctz64(subset);
        nextPt = static_cast<PieceType>(pt);
        break;
      }
    }
    if (nextSq < 0) break;
    ++d;
    gain[d] = kPieceValCp[attackerPt] - gain[d - 1];
    if (gain[d] < 0 && -gain[d - 1] < 0) break;
    attackerPt = nextPt;
    occupied ^= sqBB(nextSq);
    // Reveal X-ray sliders behind removed piece.
    attackers = (attackers & occupied) | (bishopAttacks(to, occupied) & (bb[WB] | bb[WQ] | bb[BB] | bb[BQ]) & occupied) |
                (rookAttacks(to, occupied) & (bb[WR] | bb[WQ] | bb[BR] | bb[BQ]) & occupied);
    stm = flipColor(stm);
  }
  while (--d >= 0) {
    gain[d] = -((gain[d + 1] > -gain[d]) ? gain[d + 1] : -gain[d]);
  }
  return gain[0];
}

void PgnGame::clear() {
  std::strcpy(white, "White");
  std::strcpy(black, "Black");
  std::strcpy(result, "*");
  startFen[0] = '\0';
  customStart = false;
  plyCount = 0;
}

int PgnGame::exportPgn(char* out, size_t cap) const {
  if (!out || cap < 64) return 0;
  size_t pos = 0;
  int n = std::snprintf(out + pos, cap - pos,
                        "[Event \"XSlate Chess Study\"]\n[White \"%s\"]\n[Black \"%s\"]\n[Result \"%s\"]\n",
                        white[0] ? white : "White", black[0] ? black : "Black",
                        result[0] ? result : "*");
  if (n < 0 || pos + static_cast<size_t>(n) >= cap) return 0;
  pos += static_cast<size_t>(n);
  if (customStart && startFen[0]) {
    n = std::snprintf(out + pos, cap - pos, "[SetUp \"1\"]\n[FEN \"%s\"]\n", startFen);
    if (n < 0 || pos + static_cast<size_t>(n) >= cap) return 0;
    pos += static_cast<size_t>(n);
  }
  if (pos + 2 >= cap) return 0;
  out[pos++] = '\n';

  ChessBoard b;
  if (customStart && startFen[0]) b.setFen(startFen);
  for (int i = 0; i < plyCount; ++i) {
    char san[16];
    if (!b.moveToSan(moves[i], san, sizeof(san))) break;
    if (b.side == WHITE) {
      n = std::snprintf(out + pos, cap - pos, "%d. %s ", unsigned(b.fullmove), san);
    } else if (i == 0) {
      n = std::snprintf(out + pos, cap - pos, "%d... %s ", unsigned(b.fullmove), san);
    } else {
      n = std::snprintf(out + pos, cap - pos, "%s ", san);
    }
    if (n < 0 || pos + static_cast<size_t>(n) >= cap) break;
    pos += static_cast<size_t>(n);
    UndoInfo u;
    b.makeMove(moves[i], u);
  }
  n = std::snprintf(out + pos, cap - pos, "%s\n", result[0] ? result : "*");
  if (n > 0 && pos + static_cast<size_t>(n) < cap) pos += static_cast<size_t>(n);
  out[pos] = '\0';
  return static_cast<int>(pos);
}

bool PgnGame::importPgn(const char* pgn) {
  if (!pgn) return false;
  clear();
  const char* p = pgn;
  while (*p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p == '[') {
      ++p;
      char tag[24] = {};
      int tl = 0;
      while (*p && *p != ' ' && *p != ']' && tl < 23) tag[tl++] = *p++;
      while (*p && *p != '"' && *p != ']') ++p;
      char val[100] = {};
      int vl = 0;
      if (*p == '"') {
        ++p;
        while (*p && *p != '"' && vl < 95) val[vl++] = *p++;
        if (*p == '"') ++p;
      }
      while (*p && *p != ']') ++p;
      if (*p == ']') ++p;
      if (std::strcmp(tag, "White") == 0) std::strncpy(white, val, sizeof(white) - 1);
      else if (std::strcmp(tag, "Black") == 0) std::strncpy(black, val, sizeof(black) - 1);
      else if (std::strcmp(tag, "Result") == 0) std::strncpy(result, val, sizeof(result) - 1);
      else if (std::strcmp(tag, "FEN") == 0) {
        std::strncpy(startFen, val, sizeof(startFen) - 1);
        customStart = true;
      }
      continue;
    }
    break;
  }

  ChessBoard b;
  if (customStart && startFen[0]) {
    if (!b.setFen(startFen)) return false;
  }

  while (*p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (!*p) break;
    if (*p == '{') {
      while (*p && *p != '}') ++p;
      if (*p == '}') ++p;
      continue;
    }
    if (*p == ';') {
      while (*p && *p != '\n') ++p;
      continue;
    }
    if (*p == '(') {
      int depth = 1;
      ++p;
      while (*p && depth > 0) {
        if (*p == '(') ++depth;
        else if (*p == ')') --depth;
        ++p;
      }
      continue;
    }
    char tok[32] = {};
    int tl = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != '{' && *p != '(' && tl < 31) {
      tok[tl++] = *p++;
    }
    if (tl == 0) continue;
    // Skip move numbers (e.g. "1." or "12...") and NAGs ("$1")
    if (std::isdigit(static_cast<unsigned char>(tok[0])) && (tok[tl - 1] == '.' || std::strchr(tok, '.'))) {
      // Handle "1.e4" without space
      const char* dot = std::strrchr(tok, '.');
      if (dot && dot[1] != '\0') {
        const Move m = b.parseSan(dot + 1);
        if (!m.isNull() && plyCount < kMaxPlies) {
          moves[plyCount++] = m;
          UndoInfo u;
          b.makeMove(m, u);
        }
      }
      continue;
    }
    if (tok[0] == '$') continue;
    if (std::strcmp(tok, "1-0") == 0 || std::strcmp(tok, "0-1") == 0 ||
        std::strcmp(tok, "1/2-1/2") == 0 || std::strcmp(tok, "*") == 0) {
      std::strncpy(result, tok, sizeof(result) - 1);
      break;
    }
    const Move m = b.parseSan(tok);
    if (m.isNull()) break;
    if (plyCount < kMaxPlies) moves[plyCount++] = m;
    UndoInfo u;
    b.makeMove(m, u);
  }
  return true;
}

}  // namespace cs
