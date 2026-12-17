// Wordle — standalone WASM (.xapp) for XSlate.
#include "xslate_api.h"
#include "xslate_fmt.h"

namespace {
static const char* const kWords[] = {
    "APPLE", "BRAVE", "CRANE", "DELTA", "EAGER", "FLAME", "GRAPE", "HOUSE", "IVORY", "JOKER",
    "KNIFE", "LEMON", "MANGO", "NOBLE", "OCEAN", "PEARL", "QUILT", "RIVER", "SLATE", "TIGER",
    "ULTRA", "VIVID", "WHALE", "YOUTH", "ZEBRA", "AMBER", "BLOOM", "CLOUD", "DRIFT", "EMBER",
    "FROST", "GLEAM", "HAVEN", "INDEX", "JELLY", "KOALA", "LUNAR", "MAPLE", "NIGHT", "OLIVE",
    "PRISM", "QUEST", "ROBIN", "SPARK", "TRAIL", "UNITY", "VAULT", "WALTZ", "PIXEL", "PAPER",
    "STONE", "CHARM", "GLIDE", "STORM", "CROWN", "PLUME", "SHORE", "BLAZE", "CEDAR", "DUNE",
    "FLINT", "GROVE", "HONEY", "INLET", "JAZZY", "KNACK", "LILAC", "MIRTH", "NEXUS", "ORBIT",
    "PLUSH", "QUART", "RIDGE", "SWIFT", "THORN", "UMBRA", "VIGOR", "WREN",  "YIELD", "ZESTY",
    "ACORN", "BIRCH", "CORAL", "DAISY", "ELFIN", "FERNS", "GECKO", "HERON", "IGLOO", "JOLLY",
    "KAYAK", "LLAMA", "MOSSY", "OTTER", "PANDA", "QUAIL", "RAVEN", "SHARK", "TULIP", "VIPER",
};
constexpr int kWordCount = (int)(sizeof(kWords) / sizeof(kWords[0]));

// 0=unknown, 1=absent, 2=present, 3=exact
static char g_target[6];
static char g_grid[6][6];
static uint8_t g_eval[6][5];
static uint8_t g_keyState[26];
static int g_row = 0;
static int g_col = 0;
static int g_status = 0;  // 0=playing, 1=won, 2=lost
static int32_t g_streak = 0;
static int32_t g_bestStreak = 0;
static bool g_deep = true;
static uint32_t g_rng = 0x5708D1Eu;

static uint32_t nextRand() {
  uint32_t x = g_rng ? g_rng : 0x5708D1Eu;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng = x;
  return x;
}

static void saveStats() {
  int32_t buf[2] = {g_streak, g_bestStreak};
  fs_write("streak.bin", buf, (int32_t)sizeof(buf));
}

static void loadStats() {
  int32_t buf[2] = {0, 0};
  if (fs_read("streak.bin", buf, (int32_t)sizeof(buf)) == (int32_t)sizeof(buf)) {
    g_streak = buf[0];
    g_bestStreak = buf[1];
  }
}

static void startWord() {
  const char* w = kWords[nextRand() % (uint32_t)kWordCount];
  while (x_strlen(w) != 5) w = kWords[nextRand() % (uint32_t)kWordCount];
  x_memcpy(g_target, w, 6);
  x_memset(g_grid, 0, sizeof(g_grid));
  x_memset(g_eval, 0, sizeof(g_eval));
  x_memset(g_keyState, 0, sizeof(g_keyState));
  g_row = 0;
  g_col = 0;
  g_status = 0;
  g_deep = true;
}

static void submitRow() {
  if (g_status != 0 || g_col < 5) return;
  bool used[5] = {};
  int exact = 0;
  for (int i = 0; i < 5; ++i) {
    if (g_grid[g_row][i] == g_target[i]) {
      g_eval[g_row][i] = 3;
      used[i] = true;
      ++exact;
      g_keyState[g_grid[g_row][i] - 'A'] = 3;
    }
  }
  for (int i = 0; i < 5; ++i) {
    if (g_eval[g_row][i] == 3) continue;
    bool found = false;
    for (int j = 0; j < 5; ++j) {
      if (!used[j] && g_grid[g_row][i] == g_target[j]) {
        used[j] = true;
        found = true;
        break;
      }
    }
    uint8_t st = found ? 2 : 1;
    g_eval[g_row][i] = st;
    int ki = g_grid[g_row][i] - 'A';
    if (st > g_keyState[ki]) g_keyState[ki] = st;
  }

  if (exact == 5) {
    g_status = 1;
    ++g_streak;
    if (g_streak > g_bestStreak) g_bestStreak = g_streak;
    saveStats();
  } else if (g_row == 5) {
    g_status = 2;
    g_streak = 0;
    saveStats();
  } else {
    ++g_row;
    g_col = 0;
  }
  sys_request_update();
}

static const char* const kKbRows[3] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};

static void drawTile(int32_t x, int32_t y, int32_t s, char ch, uint8_t state) {
  if (state == 3) {
    gfx_fill_rect(x, y, s, s, 1);
  } else if (state == 2) {
    gfx_fill_rect(x, y, s, s, 0);
    gfx_rect(x, y, s, s, 4, 1);
    for (int32_t i = 4; i < s - 4; i += 6) {
      gfx_pixel(x + i, y + 5, 1);
      gfx_pixel(x + i, y + s - 6, 1);
    }
  } else if (state == 1) {
    gfx_fill_rect(x, y, s, s, 0);
    gfx_rect(x, y, s, s, 1, 1);
  } else {
    gfx_fill_rect(x, y, s, s, 0);
    gfx_rect(x, y, s, s, 2, 1);
  }
  if (ch) {
    char str[2] = {ch, '\0'};
    int32_t tw = gfx_text_w(XSLATE_FONT_LARGE, str);
    gfx_draw_caps_centered(XSLATE_FONT_LARGE, x + (s - tw) / 2, y, s, str, state == 3 ? 0 : 1);
  }
}

}  // namespace

XSLATE_EXPORT(app_init)
void app_init(void) {
  g_rng = (uint32_t)sys_seed();
  loadStats();
  startWord();
}

XSLATE_EXPORT(app_loop)
void app_loop(uint32_t now_ms) {
  (void)now_ms;
  if (input_was_released(XSLATE_BTN_BACK)) {
    saveStats();
    sys_leave();
    return;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM) && g_status != 0) {
    startWord();
    sys_request_update();
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty) && ty >= gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT)) {
    int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
    int32_t margin = 8;
    int32_t kbH = 56;
    int32_t kbTop = sh - margin - 3 * kbH - 2 * 6;
    if (g_status != 0 && ty >= kbTop) {
      startWord();
      sys_request_update();
      input_swallow_touch();
      return;
    }
    if (ty >= kbTop && ty < sh - margin) {
      int r = (ty - kbTop) / (kbH + 6);
      if (r >= 0 && r < 3) {
        const char* keys = kKbRows[r];
        int len = (int)x_strlen(keys);
        int cols = (r == 2) ? (len + 2) : len;
        int32_t keyW = (sw - 2 * margin - (cols - 1) * 4) / cols;
        int32_t startX = (sw - (cols * keyW + (cols - 1) * 4)) / 2;
        int c = (tx - startX) / (keyW + 4);
        if (c >= 0 && c < cols) {
          if (r == 2 && c == 0) {
            submitRow();
          } else if (r == 2 && c == cols - 1) {
            if (g_col > 0) {
              g_grid[g_row][--g_col] = '\0';
              sys_request_update();
            }
          } else {
            int idx = (r == 2) ? (c - 1) : c;
            if (idx >= 0 && idx < len && g_col < 5) {
              g_grid[g_row][g_col++] = keys[idx];
              sys_request_update();
            }
          }
          input_swallow_touch();
        }
      }
    }
  }
}

XSLATE_EXPORT(app_render)
void app_render(void) {
  int32_t sw = gfx_screen_w(), sh = gfx_screen_h();
  int32_t margin = 8;
  int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t kbH = 56;
  int32_t kbTop = sh - margin - 3 * kbH - 2 * 6;

  gfx_clear(0);
  gfx_header_band("WORDLE");

  char hdr[48];
  if (g_status == 1) {
    size_t p = x_append_str(hdr, 0, sizeof(hdr), "SOLVED! STREAK: ");
    x_append_int(hdr, p, sizeof(hdr), g_streak, 1);
  } else if (g_status == 2) {
    size_t p = x_append_str(hdr, 0, sizeof(hdr), "WORD WAS: ");
    x_append_str(hdr, p, sizeof(hdr), g_target);
  } else {
    size_t p = x_append_str(hdr, 0, sizeof(hdr), "STREAK: ");
    p = x_append_int(hdr, p, sizeof(hdr), g_streak, 1);
    p = x_append_str(hdr, p, sizeof(hdr), "   BEST: ");
    x_append_int(hdr, p, sizeof(hdr), g_bestStreak, 1);
  }
  int32_t hw = gfx_text_w(XSLATE_FONT_TILE, hdr);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - hw) / 2, bodyTop, 26, hdr, 1);

  int32_t gridTop = bodyTop + 32;
  int32_t tile = x_min((sw - 40 - 4 * 8) / 5, (kbTop - 16 - gridTop - 5 * 8) / 6);
  int32_t gx = (sw - (5 * tile + 4 * 8)) / 2;
  for (int r = 0; r < 6; ++r) {
    for (int c = 0; c < 5; ++c) {
      drawTile(gx + c * (tile + 8), gridTop + r * (tile + 8), tile, g_grid[r][c], g_eval[r][c]);
    }
  }

  if (g_status != 0) {
    gfx_fill_rect(16, kbTop + 40, sw - 32, 84, 1);
    const char* btn = "TAP FOR NEXT WORD";
    int32_t bw = gfx_text_w(XSLATE_FONT_UI, btn);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - bw) / 2, kbTop + 40, 84, btn, 0);
  } else {
    for (int r = 0; r < 3; ++r) {
      const char* keys = kKbRows[r];
      int len = (int)x_strlen(keys);
      int cols = (r == 2) ? (len + 2) : len;
      int32_t keyW = (sw - 2 * margin - (cols - 1) * 4) / cols;
      int32_t startX = (sw - (cols * keyW + (cols - 1) * 4)) / 2;
      int32_t ky = kbTop + r * (kbH + 6);
      for (int c = 0; c < cols; ++c) {
        int32_t kx = startX + c * (keyW + 4);
        const char* lbl = "";
        char one[2] = {};
        uint8_t ks = 0;
        if (r == 2 && c == 0) {
          lbl = "OK";
          ks = 3;
        } else if (r == 2 && c == cols - 1) {
          lbl = "<";
        } else {
          int idx = (r == 2) ? (c - 1) : c;
          one[0] = keys[idx];
          lbl = one;
          ks = g_keyState[keys[idx] - 'A'];
        }
        if (ks == 3) gfx_fill_rect(kx, ky, keyW, kbH, 1);
        else gfx_rect(kx, ky, keyW, kbH, ks == 2 ? 3 : 1, 1);
        int32_t lw = gfx_text_w(XSLATE_FONT_TILE, lbl);
        gfx_draw_caps_centered(XSLATE_FONT_TILE, kx + (keyW - lw) / 2, ky, kbH, lbl, ks == 3 ? 0 : 1);
      }
    }
  }

  gfx_commit(g_deep ? XSLATE_REFRESH_HALF : XSLATE_REFRESH_FAST);
  g_deep = false;
}

XSLATE_EXPORT(app_on_exit)
void app_on_exit(void) { saveStats(); }
