#pragma once

#include <cstddef>
#include <cstdint>

namespace cs {

struct Sha256 {
  uint32_t state[8];
  uint64_t bitCount;
  uint8_t buffer[64];
  size_t bufLen;

  void init();
  void update(const uint8_t* data, size_t len);
  void final(uint8_t out[32]);

  static void toHex(const uint8_t digest[32], char outHex[65]);
  static void hashBytes(const uint8_t* data, size_t len, uint8_t out[32]);
  static bool hexEqual(const char* a, const char* b);
};

}  // namespace cs
