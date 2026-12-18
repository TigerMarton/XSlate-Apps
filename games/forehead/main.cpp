#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "ForeheadCore.h"

namespace fh = forehead;

namespace {

enum class Screen : uint8_t {
  Title = 0,
  Categories,
  Ready,
  Playing,
  Results,
  Rules,
};

struct SaveBlob {
  uint32_t magic;
  uint8_t roundLenIdx;
  uint8_t lastCat;
  uint8_t tiltMode;  // 0 = ON, 1 = INVERT, 2 = OFF
  uint8_t pad;
  fh::Record record;
  uint8_t mask[fh::Deck::kMaskBytes];
};
constexpr uint32_t kSaveMagic = 0x46484432u;  // "FHD2"

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
int gRoundLenIdx = 1;  // 60s default
int gCat = 0;
int gCatPage = 0;
int gResPage = 0;
bool gHasImu = false;
uint8_t gTiltMode = 0;  // 0 = ON, 1 = INVERT, 2 = OFF

// Baseline-relative tilt state for Playing screen
bool gTiltActive = false;
bool gTiltCalibrated = false;
bool gTiltArmed = true;
int32_t gBaseZ = 0;
int32_t gCalSumZ = 0;
int gCalSamples = 0;
int32_t gTiltLastPollMs = 0;
int32_t gTiltCooldownUntil = 0;

constexpr int32_t kTiltPollMs = 60;
constexpr int32_t kTiltSettleMs = 600;
constexpr int32_t kTiltTriggerMg = 420;
constexpr int32_t kTiltNeutralMg = 180;
constexpr int32_t kTiltCooldownMs = 700;

fh::Deck gDeck;
fh::Record gRec{};
fh::Round gRound;
fh::Rng gRng(0x464F5245u);

int32_t gRoundEndMs = 0;
int gLastBarSegs = -1;
int gRefreshMode = XSLATE_REFRESH_FULL;

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void saveState() {
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.roundLenIdx = static_cast<uint8_t>(gRoundLenIdx);
  b.lastCat = static_cast<uint8_t>(gCat);
  b.tiltMode = gTiltMode;
  b.record = gRec;
  std::memcpy(b.mask, gDeck.mask(), sizeof(b.mask));
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic) {
    gRoundLenIdx = b.roundLenIdx % fh::kRoundLengthCount;
    gCat = b.lastCat % fh::kCategoryCount;
    gTiltMode = (b.tiltMode <= 2) ? b.tiltMode : 0;
    gRec = b.record;
    gDeck.setMask(b.mask);
  }
}

void stopTilt() {
  if (gTiltActive) {
    sys_imu_enable(0);
    gTiltActive = false;
  }
  gTiltCalibrated = false;
  gTiltArmed = true;
}

void startRound() {
  gRng = fh::Rng(static_cast<uint32_t>(sys_millis()) ^ static_cast<uint32_t>(sys_seed()) ^ gRng.state());
  const int lenSec = fh::kRoundLengths[gRoundLenIdx];
  gRound.begin(gCat, lenSec, gDeck, gRng);
  const int32_t now = sys_millis();
  gRoundEndMs = now + lenSec * 1000;
  gLastBarSegs = fh::kBarSegments;
  sys_prevent_sleep(1);
  if (gHasImu && gTiltMode != 2) {
    gTiltActive = (sys_imu_enable(1) != 0);
    gTiltCalibrated = false;
    gTiltArmed = true;
    gBaseZ = 0;
    gCalSumZ = 0;
    gCalSamples = 0;
    gTiltLastPollMs = now;
    gTiltCooldownUntil = now + kTiltSettleMs;
  } else {
    stopTilt();
  }
  gScreen = Screen::Playing;
  saveState();
  requestDraw(XSLATE_REFRESH_FULL);
}

void finishRound() {
  gRound.expire();
  stopTilt();
  sys_prevent_sleep(0);
  gRec.push(gCat, gRound.score());
  gResPage = 0;
  gScreen = Screen::Results;
  saveState();
  requestDraw(XSLATE_REFRESH_FULL);
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 44, gW - 40, 88, "FOREHEAD", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 140, gW - 48, 30, "17 DECKS · 2,474 WORDS", 1);
  gfx_fill_rect(60, 178, gW - 120, 2, 1);

  char stat[64];
  std::snprintf(stat, sizeof(stat), "ROUNDS: %d  BEST: %d  WORDS: %d", gRec.rounds, gRec.best, gRec.words);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 16, 192, gW - 32, 24, stat, 1);

  const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
  int y = 232;
  char playLbl[48];
  std::snprintf(playLbl, sizeof(playLbl), "PLAY: %s", fh::kCategories[gCat].title);
  xui_draw_button(bx, y, bw, bh, playLbl, 1, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "CHOOSE CATEGORY (17)", 0, XSLATE_FONT_UI);
  y += bh + gap;

  char lenLbl[40];
  std::snprintf(lenLbl, sizeof(lenLbl), "ROUND TIME: %ds", fh::kRoundLengths[gRoundLenIdx]);
  xui_draw_button(bx, y, bw, bh, lenLbl, 0, XSLATE_FONT_UI);
  y += bh + gap;

  if (gHasImu) {
    const char* tiltLbl = (gTiltMode == 0) ? "TILT CONTROLS: ON"
                        : (gTiltMode == 1) ? "TILT CONTROLS: INVERT"
                                           : "TILT CONTROLS: OFF";
    xui_draw_button(bx, y, bw, bh, tiltLbl, 0, XSLATE_FONT_UI);
    y += bh + gap;
  }

  xui_draw_button(bx, y, bw, bh, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, gH - 36, gW - 40, 24, "BACK TO EXIT", 1);
}

void drawCategories() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< BACK", 0, XSLATE_FONT_TILE);
  const int perPage = 6;
  const int totalPages = (fh::kCategoryCount + perPage - 1) / perPage;
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "DECKS (%d/%d)", gCatPage + 1, totalPages);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 118, 14, gW - 132, 40, hdr, 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  const int rowH = (gH - 152) / perPage;
  const int start = gCatPage * perPage;
  for (int i = 0; i < perPage; ++i) {
    const int ci = start + i;
    if (ci >= fh::kCategoryCount) break;
    const int ry = 72 + i * rowH;
    const bool sel = (ci == gCat);
    gfx_fill_rect(16, ry, gW - 32, rowH - 8, sel ? 1 : 0);
    gfx_rect(16, ry, gW - 32, rowH - 8, 2, 1);

    char t1[48], t2[64];
    std::snprintf(t1, sizeof(t1), "%s (%d)", fh::kCategories[ci].title, gDeck.remainingIn(ci));
    if (gRec.everPlayed(ci)) {
      std::snprintf(t2, sizeof(t2), "%s · BEST %d", fh::kCategories[ci].hint, gRec.bestIn[ci]);
    } else {
      std::snprintf(t2, sizeof(t2), "%s", fh::kCategories[ci].hint);
    }
    xui_draw_fitted_centered(XSLATE_FONT_UI, 24, ry + 4, gW - 48, (rowH - 16) / 2, t1, sel ? 0 : 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 24, ry + 4 + (rowH - 16) / 2, gW - 48, (rowH - 16) / 2, t2, sel ? 0 : 1);
  }

  const int navY = gH - 68;
  xui_draw_button(16, navY, (gW - 44) / 2, 50, "< PREV", 0, XSLATE_FONT_UI);
  xui_draw_button(28 + (gW - 44) / 2, navY, (gW - 44) / 2, 50, "NEXT >", 0, XSLATE_FONT_UI);
}

void drawReady() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, 110, gW - 40, 64, fh::kCategories[gCat].title, 1);
  xui_draw_wrapped(XSLATE_FONT_UI, 32, 186, gW - 64, 72, fh::kCategories[gCat].hint, 1, 1);

  gfx_rect(32, 286, gW - 64, 210, 3, 1);
  const char* readyHint =
      (gHasImu && gTiltMode != 2)
          ? "HOLD THE SCREEN FACING OUT ON YOUR FOREHEAD.\n\nTILT DOWN / BOTTOM = GOT IT\nTILT UP / TOP = PASS"
          : "HOLD THE SCREEN FACING OUT ON YOUR FOREHEAD.\n\nBOTTOM / DOWN = GOT IT\nTOP / UP = PASS";
  xui_draw_wrapped(XSLATE_FONT_UI, 46, 306, gW - 92, 170, readyHint, 1, 1);

  xui_draw_button(48, gH - 110, gW - 96, 64, "START ROUND", 1, XSLATE_FONT_UI);
}

void drawPlaying() {
  gfx_clear(0);
  // 8-segment timer bar along top
  const int segs = gLastBarSegs < 0 ? fh::kBarSegments : gLastBarSegs;
  const int barMargin = 16;
  const int segGap = 6;
  const int segW = (gW - barMargin * 2 - segGap * (fh::kBarSegments - 1)) / fh::kBarSegments;
  for (int i = 0; i < fh::kBarSegments; ++i) {
    const int sx = barMargin + i * (segW + segGap);
    if (i < segs) {
      gfx_fill_rect(sx, 18, segW, 18, 1);
    } else {
      gfx_rect(sx, 18, segW, 18, 2, 1);
    }
  }

  // Top PASS tap zone hint
  xui_draw_button(16, 48, gW - 32, 54, "PASS (UP)", 0, XSLATE_FONT_UI);

  // Huge center word card
  gfx_rect(16, 118, gW - 32, gH - 256, 3, 1);
  xui_draw_wrapped(XSLATE_FONT_HUGE, 28, 134, gW - 56, gH - 288, gRound.cardText(), 1, 1);

  // Bottom GOT IT tap zone
  char gotLbl[32];
  std::snprintf(gotLbl, sizeof(gotLbl), "GOT IT! (%d)", gRound.score());
  xui_draw_button(16, gH - 122, gW - 32, 102, gotLbl, 1, XSLATE_FONT_LARGE);
}

void drawResults() {
  gfx_clear(0);
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "SCORE: %d", gRound.score());
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 24, gW - 40, 84, hdr, 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, 112, gW - 40, 24, fh::kCategories[gCat].title, 1);
  gfx_fill_rect(20, 142, gW - 40, 2, 1);

  const int perPage = 8;
  const int total = gRound.cards();
  const int totalPages = total > 0 ? (total + perPage - 1) / perPage : 1;
  if (gResPage >= totalPages) gResPage = totalPages - 1;

  const int start = gResPage * perPage;
  const int rowH = (gH - 290) / perPage;
  for (int i = 0; i < perPage; ++i) {
    const int ci = start + i;
    if (ci >= total) break;
    const int ry = 152 + i * rowH;
    const fh::Mark m = gRound.markAt(ci);
    const char* tag = (m == fh::Mark::Got) ? "GOT" : (m == fh::Mark::Missed ? "PASS" : "TIME");
    gfx_fill_rect(18, ry + 2, 70, rowH - 6, m == fh::Mark::Got ? 1 : 0);
    gfx_rect(18, ry + 2, 70, rowH - 6, 2, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 18, ry + 2, 70, rowH - 6, tag, m == fh::Mark::Got ? 0 : 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, 96, ry + 2, gW - 114, rowH - 6, gRound.textAt(ci), 1);
  }

  if (totalPages > 1) {
    const int py = gH - 128;
    xui_draw_button(18, py, 110, 42, "< PREV", 0, XSLATE_FONT_TILE);
    char pLbl[24];
    std::snprintf(pLbl, sizeof(pLbl), "%d / %d", gResPage + 1, totalPages);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 134, py, gW - 268, 42, pLbl, 1);
    xui_draw_button(gW - 128, py, 110, 42, "NEXT >", 0, XSLATE_FONT_TILE);
  }

  const int by = gH - 70;
  const int bw = (gW - 42) / 2;
  xui_draw_button(16, by, bw, 54, "PLAY AGAIN", 1, XSLATE_FONT_UI);
  xui_draw_button(26 + bw, by, bw, 54, "MENU", 0, XSLATE_FONT_UI);
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, "HOW TO PLAY", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 80, gW - 36, 110,
      "ONE PLAYER HOLDS THE DEVICE AGAINST THEIR FOREHEAD WITH THE SCREEN FACING OUT. EVERYONE ELSE SHOUTS CLUES WITHOUT SAYING THE WORD.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 200, gW - 36, 110,
      "NOD FORWARD / DOWN (OR PRESS DOWN / TAP BOTTOM) WHEN YOU GUESS IT. TILT BACK / UP (OR PRESS UP / TAP TOP) TO PASS.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 320, gW - 36, 120,
      "THE 8-SEGMENT BAR AT THE TOP TRACKS REMAINING TIME WITH MINIMAL E-INK FLASHES. WORDS NEVER REPEAT UNTIL A DECK IS FINISHED.",
      1, 0);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gW = gfx_screen_w();
  gH = gfx_screen_h();
  loadState();
  gHasImu = (sys_imu_enable(1) != 0);
  if (gHasImu) {
    sys_imu_enable(0);
  }
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gScreen == Screen::Playing && gRound.live()) {
    const int32_t now = sys_millis();
    const int32_t remMs = gRoundEndMs - now;
    if (remMs <= 0) {
      finishRound();
      return;
    }
    const int remSec = (remMs + 999) / 1000;
    const int segs = fh::barSegments(remSec, gRound.lengthSeconds());
    if (segs != gLastBarSegs) {
      gLastBarSegs = segs;
      requestDraw();
    }
    if (input_was_pressed(XSLATE_BTN_DOWN) || input_was_pressed(XSLATE_BTN_CONFIRM)) {
      gRound.got(gDeck, gRng);
      if (!gRound.live()) finishRound();
      else requestDraw();
      return;
    }
    if (input_was_pressed(XSLATE_BTN_UP)) {
      gRound.missed(gDeck, gRng);
      if (!gRound.live()) finishRound();
      else requestDraw();
      return;
    }
    if (gTiltActive && (now - gTiltLastPollMs) >= kTiltPollMs) {
      gTiltLastPollMs = now;
      int32_t xyz[3] = {0, 0, 0};
      if (sys_imu_accel(xyz)) {
        if (!gTiltCalibrated) {
          if (now >= gTiltCooldownUntil) {
            gCalSumZ += xyz[2];
            ++gCalSamples;
            if (gCalSamples >= 3) {
              gBaseZ = gCalSumZ / gCalSamples;
              gTiltCalibrated = true;
              gTiltArmed = true;
            }
          }
        } else {
          int32_t dz = xyz[2] - gBaseZ;
          if (gTiltMode == 1) dz = -dz;
          const int32_t absDz = dz < 0 ? -dz : dz;
          if (!gTiltArmed) {
            if (absDz <= kTiltNeutralMg && now >= gTiltCooldownUntil) {
              gTiltArmed = true;
            }
          } else if (now >= gTiltCooldownUntil) {
            // Nod forward/down tips +Z toward the floor (dz <= -420 mg) -> GOT IT
            // Tilt back/up tips +Z toward the ceiling (dz >= +420 mg) -> PASS
            if (dz <= -kTiltTriggerMg) {
              gTiltArmed = false;
              gTiltCooldownUntil = now + kTiltCooldownMs;
              gRound.got(gDeck, gRng);
              if (!gRound.live()) finishRound();
              else requestDraw();
              return;
            } else if (dz >= kTiltTriggerMg) {
              gTiltArmed = false;
              gTiltCooldownUntil = now + kTiltCooldownMs;
              gRound.missed(gDeck, gRng);
              if (!gRound.live()) finishRound();
              else requestDraw();
              return;
            }
          }
        }
      }
    }
  }

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Title) {
      sys_leave();
      return;
    }
    if (gScreen == Screen::Playing) {
      stopTilt();
      sys_prevent_sleep(0);
    }
    gScreen = Screen::Title;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }

  int32_t tx = 0, ty = 0;
  if (!input_was_tapped(&tx, &ty)) return;

  if (gScreen == Screen::Title) {
    const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
    int y = 232;
    if (hit(tx, ty, bx, y, bw, bh)) { gScreen = Screen::Ready; requestDraw(XSLATE_REFRESH_FULL); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { gScreen = Screen::Categories; requestDraw(XSLATE_REFRESH_FULL); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { gRoundLenIdx = (gRoundLenIdx + 1) % fh::kRoundLengthCount; saveState(); requestDraw(); return; }
    y += bh + gap;
    if (gHasImu) {
      if (hit(tx, ty, bx, y, bw, bh)) { gTiltMode = static_cast<uint8_t>((gTiltMode + 1) % 3); saveState(); requestDraw(); return; }
      y += bh + gap;
    }
    if (hit(tx, ty, bx, y, bw, bh)) { gScreen = Screen::Rules; requestDraw(XSLATE_REFRESH_FULL); return; }
  } else if (gScreen == Screen::Categories) {
    if (hit(tx, ty, 14, 14, 96, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); return; }
    const int perPage = 6;
    const int totalPages = (fh::kCategoryCount + perPage - 1) / perPage;
    const int rowH = (gH - 152) / perPage;
    for (int i = 0; i < perPage; ++i) {
      const int ci = gCatPage * perPage + i;
      if (ci >= fh::kCategoryCount) break;
      if (hit(tx, ty, 16, 72 + i * rowH, gW - 32, rowH - 8)) {
        gCat = ci;
        saveState();
        gScreen = Screen::Ready;
        requestDraw(XSLATE_REFRESH_FULL);
        return;
      }
    }
    const int navY = gH - 68;
    if (hit(tx, ty, 16, navY, (gW - 44) / 2, 50) && gCatPage > 0) { --gCatPage; requestDraw(); }
    else if (hit(tx, ty, 28 + (gW - 44) / 2, navY, (gW - 44) / 2, 50) && gCatPage + 1 < totalPages) { ++gCatPage; requestDraw(); }
  } else if (gScreen == Screen::Ready) {
    if (hit(tx, ty, 14, 14, 96, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); return; }
    if (hit(tx, ty, 48, gH - 110, gW - 96, 64)) { startRound(); return; }
  } else if (gScreen == Screen::Playing) {
    if (ty < gH / 2) {
      gRound.missed(gDeck, gRng);
    } else {
      gRound.got(gDeck, gRng);
    }
    if (!gRound.live()) finishRound();
    else requestDraw();
  } else if (gScreen == Screen::Results) {
    const int perPage = 8;
    const int totalPages = gRound.cards() > 0 ? (gRound.cards() + perPage - 1) / perPage : 1;
    if (totalPages > 1) {
      const int py = gH - 128;
      if (hit(tx, ty, 18, py, 110, 42) && gResPage > 0) { --gResPage; requestDraw(); return; }
      if (hit(tx, ty, gW - 128, py, 110, 42) && gResPage + 1 < totalPages) { ++gResPage; requestDraw(); return; }
    }
    const int by = gH - 70, bw = (gW - 42) / 2;
    if (hit(tx, ty, 16, by, bw, 54)) { gScreen = Screen::Ready; requestDraw(XSLATE_REFRESH_FULL); }
    else if (hit(tx, ty, 26 + bw, by, bw, 54)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
  } else if (gScreen == Screen::Rules) {
    if (hit(tx, ty, 14, 14, 100, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Title: drawTitle(); break;
    case Screen::Categories: drawCategories(); break;
    case Screen::Ready: drawReady(); break;
    case Screen::Playing: drawPlaying(); break;
    case Screen::Results: drawResults(); break;
    case Screen::Rules: drawRules(); break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  stopTilt();
  sys_prevent_sleep(0);
  saveState();
}

}  // extern "C"
