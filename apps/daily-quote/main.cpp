#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

struct OfflineQuote {
  const char* text;
  const char* author;
};

static const OfflineQuote kOffline[] = {
    {"WE READ TO KNOW WE ARE NOT ALONE.", "C.S. LEWIS"},
    {"A ROOM WITHOUT BOOKS IS LIKE A BODY WITHOUT A SOUL.", "CICERO"},
    {"SIMPLICITY IS THE ULTIMATE SOPHISTICATION.", "LEONARDO DA VINCI"},
    {"NOT ALL THOSE WHO WANDER ARE LOST.", "J.R.R. TOLKIEN"},
    {"THE ONLY WAY TO DO GREAT WORK IS TO LOVE WHAT YOU DO.", "STEVE JOBS"},
    {"KNOWLEDGE SPEAKS, BUT WISDOM LISTENS.", "JIMI HENDRIX"},
};
static constexpr int kNumOffline = (int)(sizeof(kOffline) / sizeof(kOffline[0]));

static char gQuote[220] = "WE READ TO KNOW WE ARE NOT ALONE.";
static char gAuthor[64] = "C.S. LEWIS";
static char gStatus[64] = "TAP FETCH FOR LIVE QUOTE";
static char gHttpBuf[2048];
static int gOfflineIdx = 0;

static void copyStr(char* dst, size_t cap, const char* src) {
  size_t i = 0;
  while (src && src[i] && i + 1 < cap) {
    char c = src[i];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    dst[i++] = c;
  }
  dst[i] = '\0';
}

// Extract JSON string field value like "q":"..." or "a":"..."
static bool extractJsonField(const char* json, const char* key, char* out, size_t cap) {
  size_t klen = x_strlen(key);
  for (size_t i = 0; json[i]; ++i) {
    if (json[i] == '"' && x_strncmp(json + i + 1, key, klen) == 0 && json[i + 1 + klen] == '"') {
      size_t p = i + 2 + klen;
      while (json[p] == ' ' || json[p] == ':') ++p;
      if (json[p] != '"') continue;
      ++p;
      size_t o = 0;
      while (json[p] && json[p] != '"' && o + 1 < cap) {
        if (json[p] == '\\' && json[p + 1]) ++p;
        char c = json[p++];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        out[o++] = c;
      }
      out[o] = '\0';
      return o > 0;
    }
  }
  return false;
}

static void saveCache() {
  char buf[300];
  size_t p = x_append_str(buf, 0, sizeof(buf), gQuote);
  p = x_append_str(buf, p, sizeof(buf), "\n");
  p = x_append_str(buf, p, sizeof(buf), gAuthor);
  fs_write("last.txt", buf, (int32_t)p);
}

static void loadCache() {
  char buf[300];
  int32_t n = fs_read("last.txt", buf, (int32_t)sizeof(buf) - 1);
  if (n <= 0) return;
  buf[n] = '\0';
  int nl = -1;
  for (int i = 0; i < n; ++i) {
    if (buf[i] == '\n') {
      nl = i;
      break;
    }
  }
  if (nl > 0) {
    buf[nl] = '\0';
    copyStr(gQuote, sizeof(gQuote), buf);
    copyStr(gAuthor, sizeof(gAuthor), buf + nl + 1);
  }
}

static int gFetchState = 0;  // 0=idle, 1=wait_wifi, 2=render_fetching, 3=do_http

static void showOfflineQuote(const char* status) {
  gOfflineIdx = (gOfflineIdx + 1) % kNumOffline;
  copyStr(gQuote, sizeof(gQuote), kOffline[gOfflineIdx].text);
  copyStr(gAuthor, sizeof(gAuthor), kOffline[gOfflineIdx].author);
  copyStr(gStatus, sizeof(gStatus), status);
}

static void doHttpFetch() {
  int32_t n = net_http_get("https://zenquotes.io/api/random", gHttpBuf, (int32_t)sizeof(gHttpBuf));
  if (n > 0) {
    char q[220], a[64];
    if (extractJsonField(gHttpBuf, "q", q, sizeof(q)) && extractJsonField(gHttpBuf, "a", a, sizeof(a))) {
      copyStr(gQuote, sizeof(gQuote), q);
      copyStr(gAuthor, sizeof(gAuthor), a);
      copyStr(gStatus, sizeof(gStatus), "LIVE VIA WI-FI (ZENQUOTES)");
      saveCache();
      return;
    }
  }

  // Fallback on HTTP error
  char msg[64];
  size_t p = x_append_str(msg, 0, sizeof(msg), "FETCH ERR (HTTP ");
  p = x_append_int(msg, p, sizeof(msg), net_last_status(), 0);
  x_append_str(msg, p, sizeof(msg), ") - OFFLINE FALLBACK");
  showOfflineQuote(msg);
}

static bool startFetch() {
  const int32_t r = net_connect();
  if (r == 1) {
    gFetchState = 2;
    copyStr(gStatus, sizeof(gStatus), "FETCHING LIVE QUOTE...");
    return true;
  }
  if (r == 0) {
    gFetchState = 1;
    copyStr(gStatus, sizeof(gStatus), "CONNECTING TO WI-FI...");
    return false;
  }
  showOfflineQuote("OFFLINE - SHOWING BUILT-IN QUOTE");
  return true;
}

static void drawWrappedText(int32_t x, int32_t y, int32_t maxW, int32_t lineH, const char* text) {
  char line[96];
  size_t pos = 0;
  int32_t curY = y;
  int linesDrawn = 0;

  while (text[pos] && linesDrawn < 7) {
    while (text[pos] == ' ') ++pos;
    if (!text[pos]) break;
    size_t len = 0;
    size_t lastSpace = 0;
    while (text[pos + len] && len + 1 < sizeof(line)) {
      line[len] = text[pos + len];
      line[len + 1] = '\0';
      if (text[pos + len] == ' ') lastSpace = len;
      if (gfx_text_w(XSLATE_FONT_UI, line) > maxW) {
        if (lastSpace > 0) len = lastSpace;
        break;
      }
      ++len;
    }
    line[len] = '\0';
    int32_t lw = gfx_text_w(XSLATE_FONT_UI, line);
    gfx_draw_caps_centered(XSLATE_FONT_UI, x + (maxW - lw) / 2, curY, lineH, line, 1);
    curY += lineH;
    pos += len;
    linesDrawn++;
  }
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(XSLATE_FONT_UI, label);
  gfx_draw_caps_centered(XSLATE_FONT_UI, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  loadCache();
  copyStr(gStatus, sizeof(gStatus), "TAP FETCH FOR A NEW QUOTE");
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gFetchState == 1) {
    const int32_t r = net_poll();
    if (r == 1) {
      gFetchState = 2;
      copyStr(gStatus, sizeof(gStatus), "FETCHING LIVE QUOTE...");
      sys_request_update();
    } else if (r < 0) {
      gFetchState = 0;
      showOfflineQuote("OFFLINE - SHOWING BUILT-IN QUOTE");
      sys_request_update();
    }
    return;
  }
  if (gFetchState == 2) return;
  if (gFetchState == 3) {
    gFetchState = 0;
    doHttpFetch();
    sys_request_update();
    return;
  }

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    if (startFetch()) dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t btnH = 54;
    int32_t btnY = sh - margin - btnH;
    int32_t fullW = sw - 2 * margin;
    int32_t halfW = (fullW - 12) / 2;

    if (ty >= btnY && ty <= btnY + btnH) {
      if (tx < margin + halfW) {
        if (startFetch()) dirty = true;
      } else {
        sys_leave();
        return;
      }
    } else {
      if (startFetch()) dirty = true;
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t fullW = sw - 2 * margin;
  int32_t btnH = 54;
  int32_t btnY = sh - margin - btnH;
  int32_t halfW = (fullW - 12) / 2;

  gfx_clear(0);
  gfx_header_band("DAILY QUOTE");

  int32_t stw = gfx_text_w(XSLATE_FONT_TILE, gStatus);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - stw) / 2, bodyTop + 10, 26, gStatus, 1);

  int32_t cardY = bodyTop + 52;
  int32_t cardH = btnY - cardY - 24;
  gfx_rect(margin, cardY, fullW, cardH, 3, 1);

  drawWrappedText(margin + 20, cardY + 46, fullW - 40, 42, gQuote);

  char attr[72];
  size_t ap = x_append_str(attr, 0, sizeof(attr), "-- ");
  x_append_str(attr, ap, sizeof(attr), gAuthor);
  int32_t aw = gfx_text_w(XSLATE_FONT_UI, attr);
  gfx_draw_caps_centered(XSLATE_FONT_UI, margin + (fullW - aw) / 2, cardY + cardH - 64, 36, attr, 1);

  drawButton(margin, btnY, halfW, btnH, gFetchState > 0 ? "FETCHING..." : "FETCH QUOTE", true);
  drawButton(margin + halfW + 12, btnY, halfW, btnH, "EXIT", false);

  gfx_commit(XSLATE_REFRESH_FAST);
  if (gFetchState == 2) {
    gFetchState = 3;
    sys_request_update();
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {}

}  // extern "C"
