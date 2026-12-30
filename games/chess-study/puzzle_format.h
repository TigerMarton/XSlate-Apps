#pragma once

#include <cstddef>
#include <cstdint>

#include "chess_board.h"

namespace cs {

// 16 puzzle themes matching the CPZ1 uint16_t bitmask.
enum PuzzleTheme : uint16_t {
  THEME_MATE_IN_1      = 1u << 0,
  THEME_MATE_IN_2_PLUS = 1u << 1,
  THEME_FORK           = 1u << 2,
  THEME_PIN            = 1u << 3,
  THEME_SKEWER         = 1u << 4,
  THEME_DISCOVERED     = 1u << 5,
  THEME_BACK_RANK      = 1u << 6,
  THEME_DEFLECTION     = 1u << 7,
  THEME_HANGING        = 1u << 8,
  THEME_SACRIFICE      = 1u << 9,
  THEME_PROMOTION      = 1u << 10,
  THEME_ENDGAME        = 1u << 11,
  THEME_OPENING        = 1u << 12,
  THEME_MIDDLEGAME     = 1u << 13,
  THEME_DEFENSIVE      = 1u << 14,
  THEME_QUIET          = 1u << 15,
};

struct CpzHeader {
  char magic[4];      // "CPZ1"
  uint16_t version;   // 1
  uint16_t flags;     // 0
  uint32_t count;
  uint32_t indexOffset;
  uint32_t dataOffset;
  uint32_t themeMaskAll;
  uint32_t reserved[2];
};
static_assert(sizeof(CpzHeader) == 32, "CpzHeader must be 32 bytes");

struct CpzIndexEntry {
  uint32_t recordOffset;
  uint16_t rating;
  uint16_t themeBits;
};
static_assert(sizeof(CpzIndexEntry) == 8, "CpzIndexEntry must be 8 bytes");

struct PuzzleRecord {
  char fen[96]{};
  char id[6]{};
  uint16_t rating = 1200;
  uint16_t themeBits = 0;
  uint8_t moveCount = 0;  // moves[0] = opponent's setup move; moves[1..] = solution/reply alternating
  Move moves[12]{};
};

// Random-access reader callback for streaming .cpz packs off SD via dsn_fs_read_at.
using ReadAtFn = int (*)(void* ctx, uint32_t offset, uint8_t* out, uint32_t len);

class PuzzlePack {
 public:
  bool openMemory(const uint8_t* data, size_t len);
  bool openStream(ReadAtFn readAt, void* ctx);
  void close();

  bool isOpen() const { return open_; }
  uint32_t count() const { return header_.count; }
  uint32_t themeMaskAll() const { return header_.themeMaskAll; }

  bool readIndex(uint32_t idx, CpzIndexEntry& out) const;
  bool readPuzzle(uint32_t idx, PuzzleRecord& out) const;

  static const char* primaryThemeName(uint16_t themeBits);

 private:
  bool readBytes(uint32_t offset, uint8_t* out, uint32_t len) const;

  bool open_ = false;
  const uint8_t* mem_ = nullptr;
  size_t memLen_ = 0;
  ReadAtFn readAt_ = nullptr;
  void* ctx_ = nullptr;
  CpzHeader header_{};
};

}  // namespace cs
