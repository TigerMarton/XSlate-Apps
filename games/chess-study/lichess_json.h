#pragma once

#include <cstddef>
#include <cstdint>

namespace cs {

// Exact 100-byte LinkPlay wire payload matching built-in XSlate CHESS
// (src/apps_local/chess/ChessWire.h, GameId::Chess = 0x0101).
struct ChessWire {
  char fen[90];
  char lastMove[10];
};
static_assert(sizeof(ChessWire) == 100, "ChessWire must be exactly 100 bytes");
inline constexpr uint16_t kLinkGameIdChess = 0x0101u;

struct LichessGame {
  char gameId[16]{};
  char opponent[32]{};
  char fen[96]{};
  char lastMove[12]{};
  int32_t secondsLeft = 0;
  uint16_t opponentRating = 0;
  bool myTurn = false;
  bool playWhite = true;
};

struct LichessChallenge {
  char id[16]{};
  char challenger[32]{};
  uint16_t rating = 0;
  uint8_t days = 3;
};

struct PackManifestEntry {
  char id[24]{};
  char name[40]{};
  char filename[32]{};
  char sha256[65]{};
  char url[160]{};
  char version[16]{};
  uint32_t sizeBytes = 0;
  uint16_t arenaKb = 0;
  bool isEngine = false;
};

// Zero-allocation bounded scanners for Lichess REST responses & packs_manifest.json.
bool parseLichessAccount(const char* json, char outUser[32]);
int parseLichessPlaying(const char* json, LichessGame* out, int maxOut);
int parseLichessChallenges(const char* json, LichessChallenge* out, int maxOut);
int parsePacksManifest(const char* json, PackManifestEntry* out, int maxOut);

}  // namespace cs
