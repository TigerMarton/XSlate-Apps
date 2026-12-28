#pragma once

// Sending one event or task to another device, and receiving one, over the
// firmware's nearby radio (LinkPlay). The radio is built for two-player games: a
// session where the turn passes back and forth, each turn carrying up to 192 bytes.
// Here every turn carries one small frame: HELLO (who sends, who receives), CHUNK,
// ACK, DONE. Both devices open the same game id; one taps Send, the other Receive.

#include "dbforms.h"

namespace app {

enum NbFrame : uint8_t { kHello = 1, kChunk = 2, kAck = 3, kDone = 4, kPing = 5 };
constexpr uint8_t kMagic = 0xDB;
constexpr size_t kChunkData = 170;

struct Nearby {
  bool active = false;
  bool sending = false;
  int phase = 0;  // 0 looking, 1 transferring, 2 done, 3 failed
  std::string out, in;
  size_t chunkIdx = 0;
  size_t gotChunks = 0, wantChunks = 0;
  bool helloSent = false, peerHello = false, needAck = false, doneSent = false;
  size_t ackIdx = 0;
  int32_t startedAt = 0, lastProgress = 0, closeAt = 0;
  std::string peer, result;
  int openKind = 0;  // 1: an event arrived, 2: a task
};

inline Nearby g_nb;

inline void stopNearby() {
  if (g_nb.active) link_stop();
  g_nb.active = false;
}

inline bool startNearby(const bool sending, const std::string& payload) {
  stopNearby();
  g_nb = Nearby{};
  g_nb.sending = sending;
  g_nb.out = payload;
  if (sending && payload.size() > kMaxPayload) {
    g_nb.phase = 3;
    g_nb.result = "Too big to send";
    return true;
  }
  if (link_start(kGameId) != 1) {
    g_nb.phase = 3;
    g_nb.result = "The nearby radio is not available";
    return true;
  }
  g_nb.active = true;
  g_nb.startedAt = g_nb.lastProgress = sys_millis();
  return true;
}

inline void nbFail(const std::string& why) {
  if (g_nb.phase >= 2) return;
  g_nb.phase = 3;
  g_nb.result = why;
  g_nb.closeAt = sys_millis() + 2500;  // stay a moment: our HELLO may still have to tell the other side
}

inline void nbHandle(const uint8_t* b, const int n) {
  const int32_t now = sys_millis();
  const uint8_t type = b[1];
  if (type == kHello) {
    const bool theirSend = b[2] == 1;
    if (theirSend == g_nb.sending) {
      nbFail(g_nb.sending ? "Both devices are sending. Tap Receive on one." : "Both devices are receiving. Tap Send on one.");
      return;
    }
    g_nb.peerHello = true;
    g_nb.phase = std::max(g_nb.phase, 1);
    g_nb.lastProgress = now;
    char name[40] = {};
    link_peer_name(name, sizeof name);
    g_nb.peer = name;
  } else if (type == kChunk && !g_nb.sending && n >= 5) {
    const size_t idx = b[3], cnt = b[4];
    if (cnt == 0 || cnt > 16) return;
    if (idx == g_nb.gotChunks && g_nb.gotChunks < cnt) {
      g_nb.in.append(reinterpret_cast<const char*>(b + 5), static_cast<size_t>(n - 5));
      ++g_nb.gotChunks;
      g_nb.wantChunks = cnt;
      g_nb.lastProgress = now;
    }
    g_nb.needAck = true;
    g_nb.ackIdx = idx;
    if (g_nb.wantChunks != 0 && g_nb.gotChunks == g_nb.wantChunks && g_nb.phase < 2) {
      g_nb.result = takeAny(g_nb.in, g_nb.peer.empty() ? std::string() : g_nb.peer);
      g_nb.openKind = g_nb.result.compare(0, 9, "Got event") == 0 ? 1 : (g_nb.result.compare(0, 8, "Got task") == 0 ? 2 : 0);
      g_nb.phase = 2;
      g_nb.closeAt = now + 6000;  // stay long enough for the last ACK and the sender's DONE
    }
  } else if (type == kAck && g_nb.sending && n >= 4) {
    if (b[3] == g_nb.chunkIdx && g_nb.chunkIdx < (g_nb.out.size() + kChunkData - 1) / kChunkData) {
      ++g_nb.chunkIdx;
      g_nb.lastProgress = now;
    }
  } else if (type == kDone && !g_nb.sending) {
    g_nb.closeAt = now + 400;
  }
}

inline int nbFrame(uint8_t* f) {
  f[0] = kMagic;
  f[2] = g_nb.sending ? 1 : 0;
  f[3] = f[4] = 0;
  if (!g_nb.helloSent) {
    g_nb.helloSent = true;
    f[1] = kHello;
    return 5;
  }
  f[1] = kPing;
  if (!g_nb.peerHello) return 5;
  if (g_nb.sending) {
    const size_t total = (g_nb.out.size() + kChunkData - 1) / kChunkData;
    if (g_nb.chunkIdx < total) {
      const size_t at = g_nb.chunkIdx * kChunkData;
      const size_t len = std::min(kChunkData, g_nb.out.size() - at);
      f[1] = kChunk;
      f[3] = static_cast<uint8_t>(g_nb.chunkIdx);
      f[4] = static_cast<uint8_t>(total);
      std::memcpy(f + 5, g_nb.out.data() + at, len);
      return static_cast<int>(5 + len);
    }
    f[1] = kDone;
    if (!g_nb.doneSent) {
      g_nb.doneSent = true;
      g_nb.phase = 2;
      g_nb.result = "Sent to " + (g_nb.peer.empty() ? std::string("the other device") : show(g_nb.peer));
      g_nb.closeAt = sys_millis() + 1800;
    }
    return 5;
  }
  if (g_nb.needAck) {
    g_nb.needAck = false;
    f[1] = kAck;
    f[3] = static_cast<uint8_t>(g_nb.ackIdx);
  }
  return 5;
}

// Called every loop pass. Returns true when the screen should repaint.
inline bool nbTick() {
  if (!g_nb.active) return false;
  const int32_t now = sys_millis();
  const int phaseBefore = g_nb.phase;
  const size_t chunkBefore = g_nb.chunkIdx, gotBefore = g_nb.gotChunks;
  if (g_nb.closeAt != 0 && now - g_nb.closeAt >= 0) {
    stopNearby();
    return true;
  }
  if (g_nb.phase < 2 && now - g_nb.lastProgress > (g_nb.phase == 0 ? 90000 : 25000)) {
    nbFail(g_nb.phase == 0 ? "No other device found" : "Lost the other device");
  }
  // Pump the radio first: the firmware adopts the other device's frame inside link_update, and it
  // refuses our reply (link_send returns 0) until that frame has been read with link_recv.
  const int st = link_update();
  uint8_t buf[192];
  const int n = link_recv(buf, sizeof buf);
  if (n >= 5 && buf[0] == kMagic) nbHandle(buf, n);
  if (st == 2) {
    uint8_t f[192];
    // A frame that was not accepted must not count as sent (a lost HELLO or ACK stalls the transfer).
    const bool helloSent = g_nb.helloSent, needAck = g_nb.needAck, doneSent = g_nb.doneSent;
    const int phase = g_nb.phase, closeAt = g_nb.closeAt;
    const std::string result = g_nb.result;
    const int len = nbFrame(f);
    if (!link_send(f, len)) {
      g_nb.helloSent = helloSent;
      g_nb.needAck = needAck;
      g_nb.doneSent = doneSent;
      g_nb.phase = phase;
      g_nb.closeAt = closeAt;
      g_nb.result = result;
    }
  } else if ((st == 4 || st == 0) && g_nb.phase < 2 && g_nb.active) {
    nbFail("The other device left");
  }
  // Progress is repainted at most about once a second: every repaint holds the radio loop for a panel refresh.
  static int32_t lastPaint = 0;
  if (g_nb.phase != phaseBefore) {
    lastPaint = now;
    return true;
  }
  if ((g_nb.chunkIdx != chunkBefore || g_nb.gotChunks != gotBefore) && now - lastPaint >= 1100) {
    lastPaint = now;
    return true;
  }
  return false;
}

inline void drawNearby() {
  header("Nearby");
  const int mid = S.H / 2 - 120;
  std::string l1, l2;
  if (g_nb.phase == 0) {
    l1 = g_nb.sending ? "Looking for a device to send to..." : "Looking for a device to receive from...";
    l2 = g_nb.sending ? "On the other device: Settings, Receive from nearby." : "On the other device: open the item and tap Send.";
  } else if (g_nb.phase == 1) {
    l1 = "Connected to " + show(g_nb.peer);
    if (g_nb.sending) {
      const size_t total = (g_nb.out.size() + kChunkData - 1) / kChunkData;
      l2 = "Sending " + std::to_string(std::min(g_nb.chunkIdx + 1, total)) + " of " + std::to_string(total);
    } else {
      l2 = g_nb.wantChunks > 1 ? "Receiving " + std::to_string(g_nb.gotChunks) + " of " + std::to_string(g_nb.wantChunks) : std::string("Receiving...");
    }
  } else {
    l1 = g_nb.result;
  }
  const std::vector<std::string> a = wrap(kU, l1, S.W - 2 * S.M - 20, 4);
  int y = mid;
  for (const std::string& line : a) {
    text(kU, S.M + 10, y, S.W - 2 * S.M - 20, 38, line, 1);
    y += 40;
  }
  y += 10;
  const std::vector<std::string> b = wrap(kT, l2, S.W - 2 * S.M - 20, 3);
  for (const std::string& line : b) {
    text(kT, S.M + 10, y, S.W - 2 * S.M - 20, 28, line, 1);
    y += 30;
  }
  if (g_nb.phase >= 2 && g_nb.openKind != 0 && g_nb.phase == 2) {
    const char* labels[2] = {"Close", "Open it"};
    const Act acts[2] = {Act::Back, Act::Edit};
    bottomBar(2, labels, acts);
  } else {
    const char* labels[1] = {g_nb.phase >= 2 ? "Close" : "Cancel"};
    const Act acts[1] = {Act::Back};
    bottomBar(1, labels, acts);
  }
}

}  // namespace app
