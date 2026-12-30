#pragma once

#include <cstdint>

#include "builtin_engine.h"
#include "chess_board.h"

namespace cs {

class UciParser {
 public:
  SearchResult result{};
  bool gotBestMove = false;
  bool gotReadyOk = false;
  bool gotUciOk = false;
  char lineBuf[512]{};
  int lineLen = 0;

  void reset();
  // Feed a chunk of stdout bytes from xs_worker_step().
  void feed(const char* data, int len, const char* rootFen);
  // Process one complete NUL-terminated UCI line.
  void parseLine(const char* line, const char* rootFen);
};

}  // namespace cs
