#include "uci_parser.h"

#include <cstdlib>
#include <cstring>

namespace cs {
namespace {

const char* nextToken(const char*& p, char* out, size_t cap) {
  while (*p == ' ' || *p == '\t') ++p;
  if (!*p) return nullptr;
  size_t n = 0;
  while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
    if (n + 1 < cap) out[n++] = *p;
    ++p;
  }
  out[n] = '\0';
  return out;
}

}  // namespace

void UciParser::reset() {
  result = SearchResult{};
  gotBestMove = false;
  gotReadyOk = false;
  gotUciOk = false;
  lineLen = 0;
  lineBuf[0] = '\0';
}

void UciParser::feed(const char* data, int len, const char* rootFen) {
  if (!data || len <= 0) return;
  for (int i = 0; i < len; ++i) {
    const char c = data[i];
    if (c == '\r') continue;
    if (c == '\n') {
      lineBuf[lineLen] = '\0';
      if (lineLen > 0) parseLine(lineBuf, rootFen);
      lineLen = 0;
    } else if (lineLen < static_cast<int>(sizeof(lineBuf)) - 1) {
      lineBuf[lineLen++] = c;
    }
  }
}

void UciParser::parseLine(const char* line, const char* rootFen) {
  if (!line || !line[0]) return;
  const char* p = line;
  char tok[32];
  if (!nextToken(p, tok, sizeof(tok))) return;

  if (std::strcmp(tok, "uciok") == 0) {
    gotUciOk = true;
    return;
  }
  if (std::strcmp(tok, "readyok") == 0) {
    gotReadyOk = true;
    return;
  }
  if (std::strcmp(tok, "bestmove") == 0) {
    if (nextToken(p, tok, sizeof(tok)) && std::strcmp(tok, "(none)") != 0) {
      ChessBoard b;
      if (rootFen && rootFen[0]) b.setFen(rootFen);
      result.bestMove = b.parseUci(tok);
    }
    gotBestMove = true;
    return;
  }
  if (std::strcmp(tok, "info") != 0) return;

  int depth = 0;
  int multipv = 1;
  int scoreCp = 0;
  int mateIn = 0;
  uint32_t nodes = 0;
  bool hasScore = false;
  bool isBound = false;
  bool hasPv = false;
  PvLine pv{};

  while (nextToken(p, tok, sizeof(tok))) {
    if (std::strcmp(tok, "depth") == 0) {
      if (nextToken(p, tok, sizeof(tok))) depth = std::atoi(tok);
    } else if (std::strcmp(tok, "multipv") == 0) {
      if (nextToken(p, tok, sizeof(tok))) multipv = std::atoi(tok);
    } else if (std::strcmp(tok, "nodes") == 0) {
      if (nextToken(p, tok, sizeof(tok))) nodes = static_cast<uint32_t>(std::strtoul(tok, nullptr, 10));
    } else if (std::strcmp(tok, "score") == 0) {
      if (nextToken(p, tok, sizeof(tok))) {
        if (std::strcmp(tok, "cp") == 0 && nextToken(p, tok, sizeof(tok))) {
          scoreCp = std::atoi(tok);
          hasScore = true;
        } else if (std::strcmp(tok, "mate") == 0 && nextToken(p, tok, sizeof(tok))) {
          mateIn = std::atoi(tok);
          scoreCp = mateIn > 0 ? (kMateScore - mateIn * 2) : -(kMateScore + mateIn * 2);
          hasScore = true;
        }
      }
    } else if (std::strcmp(tok, "upperbound") == 0 || std::strcmp(tok, "lowerbound") == 0) {
      isBound = true;
    } else if (std::strcmp(tok, "pv") == 0) {
      ChessBoard b;
      if (rootFen && rootFen[0]) b.setFen(rootFen);
      while (pv.moveCount < 12 && nextToken(p, tok, sizeof(tok))) {
        Move m = b.parseUci(tok);
        if (m.isNull()) break;
        pv.moves[pv.moveCount++] = m;
        UndoInfo u;
        b.makeMove(m, u);
      }
      hasPv = pv.moveCount > 0;
      break;
    }
  }

  if (nodes > result.nodes) result.nodes = nodes;
  if (!isBound && hasScore && hasPv && multipv >= 1 && multipv <= 3 && depth > 0) {
    pv.depth = static_cast<uint8_t>(depth > 255 ? 255 : depth);
    pv.scoreCp = static_cast<int16_t>(scoreCp < -kMateScore ? -kMateScore : (scoreCp > kMateScore ? kMateScore : scoreCp));
    pv.mateIn = static_cast<int16_t>(mateIn);
    const int idx = multipv - 1;
    if (depth >= result.pvs[idx].depth) {
      result.pvs[idx] = pv;
      if (multipv > result.pvCount) result.pvCount = static_cast<uint8_t>(multipv);
    }
  }
}

}  // namespace cs
