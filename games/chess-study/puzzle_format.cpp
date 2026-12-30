#include "puzzle_format.h"

#include <cstring>

namespace cs {
namespace {

uint16_t rdU16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
uint32_t rdU32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

}  // namespace

bool PuzzlePack::readBytes(uint32_t offset, uint8_t* out, uint32_t len) const {
  if (mem_) {
    if (static_cast<size_t>(offset) + len > memLen_) return false;
    std::memcpy(out, mem_ + offset, len);
    return true;
  }
  if (readAt_) {
    return readAt_(ctx_, offset, out, len) == static_cast<int>(len);
  }
  return false;
}

bool PuzzlePack::openMemory(const uint8_t* data, size_t len) {
  close();
  if (!data || len < sizeof(CpzHeader)) return false;
  mem_ = data;
  memLen_ = len;
  uint8_t buf[32];
  if (!readBytes(0, buf, 32)) {
    close();
    return false;
  }
  std::memcpy(header_.magic, buf, 4);
  header_.version = rdU16(buf + 4);
  header_.flags = rdU16(buf + 6);
  header_.count = rdU32(buf + 8);
  header_.indexOffset = rdU32(buf + 12);
  header_.dataOffset = rdU32(buf + 16);
  header_.themeMaskAll = rdU32(buf + 20);
  if (std::memcmp(header_.magic, "CPZ1", 4) != 0 || header_.version != 1) {
    close();
    return false;
  }
  open_ = true;
  return true;
}

bool PuzzlePack::openStream(ReadAtFn readAt, void* ctx) {
  close();
  if (!readAt) return false;
  readAt_ = readAt;
  ctx_ = ctx;
  uint8_t buf[32];
  if (!readBytes(0, buf, 32)) {
    close();
    return false;
  }
  std::memcpy(header_.magic, buf, 4);
  header_.version = rdU16(buf + 4);
  header_.flags = rdU16(buf + 6);
  header_.count = rdU32(buf + 8);
  header_.indexOffset = rdU32(buf + 12);
  header_.dataOffset = rdU32(buf + 16);
  header_.themeMaskAll = rdU32(buf + 20);
  if (std::memcmp(header_.magic, "CPZ1", 4) != 0 || header_.version != 1) {
    close();
    return false;
  }
  open_ = true;
  return true;
}

void PuzzlePack::close() {
  open_ = false;
  mem_ = nullptr;
  memLen_ = 0;
  readAt_ = nullptr;
  ctx_ = nullptr;
  header_ = CpzHeader{};
}

bool PuzzlePack::readIndex(uint32_t idx, CpzIndexEntry& out) const {
  if (!open_ || idx >= header_.count) return false;
  uint8_t buf[8];
  if (!readBytes(header_.indexOffset + idx * 8u, buf, 8)) return false;
  out.recordOffset = rdU32(buf);
  out.rating = rdU16(buf + 4);
  out.themeBits = rdU16(buf + 6);
  return true;
}

bool PuzzlePack::readPuzzle(uint32_t idx, PuzzleRecord& out) const {
  CpzIndexEntry ie{};
  if (!readIndex(idx, ie)) return false;
  uint8_t hdr[2];
  if (!readBytes(ie.recordOffset, hdr, 2)) return false;
  const uint8_t fenLen = hdr[0];
  const uint8_t moveCount = hdr[1];
  if (fenLen == 0 || fenLen >= sizeof(out.fen) || moveCount < 2 || moveCount > 12) return false;

  uint8_t raw[160];
  const uint32_t total = static_cast<uint32_t>(fenLen) + static_cast<uint32_t>(moveCount) * 2u + 5u;
  if (total > sizeof(raw)) return false;
  if (!readBytes(ie.recordOffset + 2u, raw, total)) return false;

  out = PuzzleRecord{};
  std::memcpy(out.fen, raw, fenLen);
  out.fen[fenLen] = '\0';
  out.rating = ie.rating;
  out.themeBits = ie.themeBits;
  out.moveCount = moveCount;
  const uint8_t* mp = raw + fenLen;
  for (uint8_t i = 0; i < moveCount; ++i) {
    out.moves[i] = Move(rdU16(mp + i * 2u));
  }
  const uint8_t* idp = mp + moveCount * 2u;
  std::memcpy(out.id, idp, 5);
  out.id[5] = '\0';
  return true;
}

const char* PuzzlePack::primaryThemeName(uint16_t bits) {
  if (bits & THEME_MATE_IN_1) return "Mate in 1";
  if (bits & THEME_MATE_IN_2_PLUS) return "Checkmate";
  if (bits & THEME_BACK_RANK) return "Back Rank";
  if (bits & THEME_FORK) return "Fork";
  if (bits & THEME_PIN) return "Pin";
  if (bits & THEME_SKEWER) return "Skewer";
  if (bits & THEME_DISCOVERED) return "Discovered";
  if (bits & THEME_DEFLECTION) return "Deflection";
  if (bits & THEME_HANGING) return "Hanging Piece";
  if (bits & THEME_SACRIFICE) return "Sacrifice";
  if (bits & THEME_PROMOTION) return "Promotion";
  if (bits & THEME_ENDGAME) return "Endgame";
  if (bits & THEME_OPENING) return "Opening";
  if (bits & THEME_DEFENSIVE) return "Defense";
  if (bits & THEME_QUIET) return "Quiet Move";
  return "Tactics";
}

}  // namespace cs
