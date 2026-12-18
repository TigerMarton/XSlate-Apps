#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "daybook_core.h"

namespace {

enum class View : uint8_t {
  Year = 0,
  Month,
  Week,
  Todo,
  Feeds,
};

enum class KbPurpose : uint8_t {
  None = 0,
  AddEvent,
  AddTask,
  AddFeedUrl,
};

int gW = 480, gH = 800;
View gView = View::Month;
KbPurpose gKbPurpose = KbPurpose::None;

db::Store gStore{};
int gTodayY = 2026, gTodayM = 12, gTodayD = 17;
int gSelY = 2026, gSelM = 12, gSelD = 17;
int gTodoList = 0;
int gTodoPage = 0;

char gToast[72] = "";
int32_t gToastUntil = 0;
int gRefreshMode = XSLATE_REFRESH_FULL;

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void setToast(const char* msg, int32_t dur = 2600) {
  std::snprintf(gToast, sizeof(gToast), "%s", msg);
  gToastUntil = sys_millis() + dur;
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void initToday() {
  int32_t d6[6] = {};
  if (sys_local_date(d6) && d6[0] >= 2020 && d6[1] >= 1 && d6[1] <= 12 && d6[2] >= 1 && d6[2] <= 31) {
    gTodayY = d6[0];
    gTodayM = d6[1];
    gTodayD = d6[2];
  }
  gSelY = gTodayY;
  gSelM = gTodayM;
  gSelD = gTodayD;
}

void clampSelDay() {
  int dim = db::daysInMonth(gSelY, gSelM);
  if (gSelD < 1) gSelD = 1;
  if (gSelD > dim) gSelD = dim;
}

void shiftMonth(int delta) {
  gSelM += delta;
  while (gSelM < 1) { gSelM += 12; --gSelY; }
  while (gSelM > 12) { gSelM -= 12; ++gSelY; }
  clampSelDay();
}

void pushSleepAgenda() {
  char out[512] = {};
  size_t pos = 0;
  const int32_t todayYmd = db::makeYmd(gTodayY, gTodayM, gTodayD);
  pos += static_cast<size_t>(std::snprintf(out + pos, sizeof(out) - pos, "DAYBOOK · %s %d, %d\n",
                                           db::kMonthShort[gTodayM - 1], gTodayD, gTodayY));
  int lines = 0;
  db::Event evs[5];
  const int nEv = db::collectDayEvents(gStore, todayYmd, evs, 5);
  for (int i = 0; i < nEv && lines < 4 && pos + 80 < sizeof(out); ++i) {
    if (evs[i].hhmm >= 0) {
      pos += static_cast<size_t>(std::snprintf(out + pos, sizeof(out) - pos, "%02d:%02d %s\n",
                                               evs[i].hhmm / 100, evs[i].hhmm % 100, evs[i].title));
    } else {
      pos += static_cast<size_t>(std::snprintf(out + pos, sizeof(out) - pos, "* %s\n", evs[i].title));
    }
    ++lines;
  }
  for (int i = 0; i < gStore.taskCount && lines < 5 && pos + 80 < sizeof(out); ++i) {
    if (!gStore.tasks[i].done) {
      pos += static_cast<size_t>(std::snprintf(out + pos, sizeof(out) - pos, "[ ] %s\n", gStore.tasks[i].title));
      ++lines;
    }
  }
  if (lines == 0) {
    sys_set_sleep_agenda("");
  } else {
    sys_set_sleep_agenda(out);
  }
}

void syncAllFeeds() {
  if (!net_is_connected()) {
    setToast("CONNECT WI-FI FIRST TO SYNC FEEDS");
    return;
  }
  if (gStore.feedCount == 0) {
    setToast("NO FEEDS ADDED YET");
    return;
  }
  gStore.syncedCount = 0;
  const int32_t todayYmd = db::makeYmd(gTodayY, gTodayM, gTodayD);
  const int32_t minYmd = db::addDays(todayYmd, -35);
  const int32_t maxYmd = db::addDays(todayYmd, 365);

  int okFeeds = 0, totalEv = 0;
  for (int i = 0; i < gStore.feedCount; ++i) {
    char url[240];
    if (std::strncmp(gStore.feeds[i].url, "webcal://", 9) == 0) {
      std::snprintf(url, sizeof(url), "https://%s", gStore.feeds[i].url + 9);
    } else {
      std::snprintf(url, sizeof(url), "%s", gStore.feeds[i].url);
    }
    if (net_download_file(url, "_feed.ics") > 0) {
      totalEv += db::parseIcsIntoSynced(gStore, "_feed.ics", static_cast<uint8_t>(i), minYmd, maxYmd);
      fs_delete("_feed.ics");
      ++okFeeds;
    }
  }
  db::saveSynced(gStore);
  pushSleepAgenda();
  char msg[72];
  std::snprintf(msg, sizeof(msg), "SYNCED %d/%d FEEDS (%d EVENTS)", okFeeds, gStore.feedCount, totalEv);
  setToast(msg, 3200);
}

// ---------------------------------------------------------------------------
// Shared Chrome
// ---------------------------------------------------------------------------

void drawTopTabs() {
  const char* labels[5] = {"YEAR", "MONTH", "WEEK", "TODO", "FEEDS"};
  const int y = 10, h = 40;
  const int gap = 4;
  const int w = (gW - 24 - gap * 4) / 5;
  for (int i = 0; i < 5; ++i) {
    xui_draw_button(12 + i * (w + gap), y, w, h, labels[i], static_cast<int>(gView) == i ? 1 : 0, XSLATE_FONT_TILE);
  }
}

void drawToastBar() {
  if (gToast[0] && sys_millis() < gToastUntil) {
    gfx_fill_rect(12, gH - 96, gW - 24, 26, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 16, gH - 96, gW - 32, 26, gToast, 0);
  }
}

// ---------------------------------------------------------------------------
// 1. YEAR VIEW (3x4 12-Month Grid)
// ---------------------------------------------------------------------------

void drawYearView() {
  // Nav strip: < PREV | YYYY | NEXT >
  const int ny = 58;
  xui_draw_button(12, ny, 88, 38, "< PREV", 0, XSLATE_FONT_TILE);
  char yr[16];
  std::snprintf(yr, sizeof(yr), "%d", gSelY);
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, 104, ny - 4, gW - 208, 46, yr, 1);
  xui_draw_button(gW - 100, ny, 88, 38, "NEXT >", 0, XSLATE_FONT_TILE);

  const int topY = 106;
  const int botPad = 76;
  const int cols = 3, rows = 4;
  const int gapX = 8, gapY = 8;
  const int mw = (gW - 24 - gapX * (cols - 1)) / cols;
  const int mh = (gH - topY - botPad - gapY * (rows - 1)) / rows;

  for (int m = 1; m <= 12; ++m) {
    const int r = (m - 1) / cols;
    const int c = (m - 1) % cols;
    const int mx = 12 + c * (mw + gapX);
    const int my = topY + r * (mh + gapY);
    const bool isCur = (gSelY == gTodayY && m == gTodayM);
    const bool isSel = (m == gSelM);

    gfx_fill_rect(mx, my, mw, mh, 0);
    gfx_rect(mx, my, mw, mh, isSel ? 3 : 1, 1);

    // Month header bar
    gfx_fill_rect(mx, my, mw, 22, isCur ? 1 : 0);
    gfx_line(mx, my + 22, mx + mw, my + 22, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, mx + 2, my + 1, mw - 4, 20, db::kMonthShort[m - 1], isCur ? 0 : 1);

    // Mini 7x6 day matrix
    const int dim = db::daysInMonth(gSelY, m);
    const int startWd = db::dayOfWeek(gSelY, m, 1);
    const int cellW = (mw - 8) / 7;
    const int cellH = (mh - 28) / 6;
    const int gx = mx + (mw - cellW * 7) / 2;
    const int gy = my + 26;

    for (int d = 1; d <= dim; ++d) {
      const int idx = startWd + (d - 1);
      const int dr = idx / 7;
      const int dc = idx % 7;
      if (dr >= 6) break;
      const int cx = gx + dc * cellW + cellW / 2;
      const int cy = gy + dr * cellH + cellH / 2;
      const int32_t ymd = db::makeYmd(gSelY, m, d);
      const bool today = (gSelY == gTodayY && m == gTodayM && d == gTodayD);
      const bool busy = db::dayHasActivity(gStore, ymd);

      if (today) {
        gfx_fill_rect(gx + dc * cellW + 1, gy + dr * cellH + 1, cellW - 2, cellH - 2, 1);
      } else if (busy) {
        gfx_fill_circle(cx, cy, cellW / 3 > 2 ? cellW / 3 : 2, 1);
      } else {
        gfx_fill_rect(cx - 1, cy - 1, 2, 2, 1);
      }
    }
  }

  // Footer
  const int fy = gH - 64;
  xui_draw_button(12, fy, (gW - 34) / 2, 50, "TODAY", 0, XSLATE_FONT_UI);
  xui_draw_button(22 + (gW - 34) / 2, fy, (gW - 34) / 2, 50, "EXIT", 0, XSLATE_FONT_UI);
}

// ---------------------------------------------------------------------------
// 2. MONTH VIEW
// ---------------------------------------------------------------------------

void drawMonthView() {
  const int ny = 58;
  xui_draw_button(12, ny, 76, 38, "<", 0, XSLATE_FONT_UI);
  char hdr[32];
  std::snprintf(hdr, sizeof(hdr), "%s %d", db::kMonthFull[gSelM - 1], gSelY);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 92, ny, gW - 184, 38, hdr, 1);
  xui_draw_button(gW - 88, ny, 76, 38, ">", 0, XSLATE_FONT_UI);

  // Weekday headers
  const int gx = 12, gw = gW - 24;
  const int cw = gw / 7;
  const int wy = 102;
  for (int i = 0; i < 7; ++i) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, gx + i * cw, wy, cw, 22, db::kWdayShort[i], 1);
  }

  // 7x6 grid
  const int gridTop = 126;
  const int ch = 56;
  const int dim = db::daysInMonth(gSelY, gSelM);
  const int startWd = db::dayOfWeek(gSelY, gSelM, 1);

  for (int d = 1; d <= dim; ++d) {
    const int idx = startWd + (d - 1);
    const int r = idx / 7, c = idx % 7;
    if (r >= 6) break;
    const int x = gx + c * cw;
    const int y = gridTop + r * ch;
    const int32_t ymd = db::makeYmd(gSelY, gSelM, d);
    const bool today = (gSelY == gTodayY && gSelM == gTodayM && d == gTodayD);
    const bool sel = (d == gSelD);
    const bool busy = db::dayHasActivity(gStore, ymd);

    gfx_fill_rect(x, y, cw, ch, today ? 1 : 0);
    gfx_rect(x, y, cw, ch, sel ? 3 : 1, 1);
    if (sel && today) gfx_rect(x + 3, y + 3, cw - 6, ch - 6, 2, 0);

    char ds[8];
    std::snprintf(ds, sizeof(ds), "%d", d);
    xui_draw_fitted_centered(XSLATE_FONT_UI, x + 2, y + 4, cw - 4, 30, ds, today ? 0 : 1);
    if (busy) {
      gfx_fill_circle(x + cw / 2, y + ch - 10, 4, today ? 0 : 1);
    }
  }
  gfx_rect(gx, gridTop, cw * 7, ch * 6, 2, 1);

  // Selected day agenda preview
  const int prevY = gridTop + ch * 6 + 10;
  const int prevH = (gH - 72) - prevY;
  gfx_rect(12, prevY, gW - 24, prevH, 2, 1);

  const int32_t selYmd = db::makeYmd(gSelY, gSelM, gSelD);
  db::Event evs[8];
  const int nEv = db::collectDayEvents(gStore, selYmd, evs, 8);
  char dayHdr[40];
  std::snprintf(dayHdr, sizeof(dayHdr), "%s %d (%d EVENT%s)", db::kMonthShort[gSelM - 1], gSelD, nEv, nEv == 1 ? "" : "S");
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 18, prevY + 4, gW - 36, 22, dayHdr, 1);
  gfx_line(18, prevY + 28, gW - 18, prevY + 28, 1);

  if (nEv == 0) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 18, prevY + 38, gW - 36, 36, "NO EVENTS - TAP + EVENT", 1);
  } else {
    int ry = prevY + 34;
    for (int i = 0; i < nEv && ry + 26 <= prevY + prevH - 4; ++i) {
      char line[80];
      if (evs[i].hhmm >= 0) {
        std::snprintf(line, sizeof(line), "%02d:%02d %s%s", evs[i].hhmm / 100, evs[i].hhmm % 100,
                      evs[i].isSynced ? "[ICS] " : "", evs[i].title);
      } else {
        std::snprintf(line, sizeof(line), "%s%s", evs[i].isSynced ? "[ICS] " : "* ", evs[i].title);
      }
      xui_draw_fitted_centered(XSLATE_FONT_TILE, 18, ry, gW - 36, 26, line, 1);
      ry += 28;
    }
  }

  // Footer
  const int fy = gH - 64;
  const int bw = (gW - 44) / 3;
  xui_draw_button(12, fy, bw, 50, "+ EVENT", 1, XSLATE_FONT_TILE);
  xui_draw_button(22 + bw, fy, bw, 50, "TODAY", 0, XSLATE_FONT_TILE);
  xui_draw_button(32 + bw * 2, fy, bw, 50, gStore.hasUndoEvent ? "UNDO DEL" : "DEL DAY", 0, XSLATE_FONT_TILE);
}

// ---------------------------------------------------------------------------
// 3. WEEK VIEW
// ---------------------------------------------------------------------------

void drawWeekView() {
  const int32_t selYmd = db::makeYmd(gSelY, gSelM, gSelD);
  const int wd = db::dayOfWeek(gSelY, gSelM, gSelD);
  const int32_t sunYmd = db::addDays(selYmd, -wd);
  const int32_t satYmd = db::addDays(sunYmd, 6);

  const int ny = 58;
  xui_draw_button(12, ny, 76, 38, "<", 0, XSLATE_FONT_UI);
  char hdr[48];
  std::snprintf(hdr, sizeof(hdr), "%s %d - %s %d", db::kMonthShort[db::ymdMonth(sunYmd) - 1], db::ymdDay(sunYmd),
                db::kMonthShort[db::ymdMonth(satYmd) - 1], db::ymdDay(satYmd));
  xui_draw_fitted_centered(XSLATE_FONT_UI, 92, ny, gW - 184, 38, hdr, 1);
  xui_draw_button(gW - 88, ny, 76, 38, ">", 0, XSLATE_FONT_UI);

  const int topY = 104;
  const int rowH = (gH - topY - 76) / 7;
  const int32_t todayYmd = db::makeYmd(gTodayY, gTodayM, gTodayD);

  for (int i = 0; i < 7; ++i) {
    const int32_t ymd = db::addDays(sunYmd, i);
    const int ry = topY + i * rowH;
    const bool sel = (ymd == selYmd);
    const bool today = (ymd == todayYmd);

    gfx_fill_rect(12, ry, gW - 24, rowH - 6, 0);
    gfx_rect(12, ry, gW - 24, rowH - 6, sel ? 3 : 1, 1);

    // Date badge on left
    gfx_fill_rect(12, ry, 84, rowH - 6, today ? 1 : 0);
    gfx_line(96, ry, 96, ry + rowH - 6, 1);
    char dLbl[16];
    std::snprintf(dLbl, sizeof(dLbl), "%s %d", db::kWdayShort[i], db::ymdDay(ymd));
    xui_draw_fitted_centered(XSLATE_FONT_UI, 14, ry, 80, rowH - 6, dLbl, today ? 0 : 1);

    db::Event evs[4];
    const int nEv = db::collectDayEvents(gStore, ymd, evs, 4);
    if (nEv == 0) {
      xui_draw_fitted_centered(XSLATE_FONT_TILE, 102, ry, gW - 120, rowH - 6, "-", 1);
    } else {
      char line[96];
      std::snprintf(line, sizeof(line), "%s%s%s", evs[0].isSynced ? "[ICS] " : "", evs[0].title,
                    nEv > 1 ? " (+MORE)" : "");
      xui_draw_fitted_centered(XSLATE_FONT_TILE, 102, ry, gW - 120, rowH - 6, line, 1);
    }
  }

  const int fy = gH - 64;
  const int bw = (gW - 34) / 2;
  xui_draw_button(12, fy, bw, 50, "+ EVENT", 1, XSLATE_FONT_UI);
  xui_draw_button(22 + bw, fy, bw, 50, "TODAY", 0, XSLATE_FONT_UI);
}

// ---------------------------------------------------------------------------
// 4. TO-DO VIEW
// ---------------------------------------------------------------------------

int collectListTasks(int listIdx, int* outIndices, int maxOut) {
  int n = 0;
  for (int i = 0; i < gStore.taskCount && n < maxOut; ++i) {
    if (gStore.tasks[i].listIdx == listIdx) outIndices[n++] = i;
  }
  return n;
}

void drawTodoView() {
  // List selector pills
  const int ly = 58, lh = 38;
  const int lw = (gW - 24 - 12) / db::kMaxLists;
  for (int i = 0; i < db::kMaxLists; ++i) {
    xui_draw_button(12 + i * (lw + 4), ly, lw, lh, db::kListNames[i], gTodoList == i ? 1 : 0, XSLATE_FONT_TILE);
  }

  int indices[db::kMaxTasks];
  const int total = collectListTasks(gTodoList, indices, db::kMaxTasks);
  const int perPage = 8;
  const int pages = total > 0 ? (total + perPage - 1) / perPage : 1;
  if (gTodoPage >= pages) gTodoPage = pages - 1;

  const int topY = 106;
  const int rowH = (gH - topY - 116) / perPage;
  if (total == 0) {
    xui_draw_fitted_centered(XSLATE_FONT_UI, 20, topY + 80, gW - 40, 48, "NO TASKS - TAP + TASK", 1);
  } else {
    const int start = gTodoPage * perPage;
    for (int i = 0; i < perPage; ++i) {
      if (start + i >= total) break;
      const db::Task& tk = gStore.tasks[indices[start + i]];
      const int ry = topY + i * rowH;
      if (tk.done) xui_fill_dither(12, ry, gW - 24, rowH - 6, 0);
      else gfx_fill_rect(12, ry, gW - 24, rowH - 6, 0);
      gfx_rect(12, ry, gW - 24, rowH - 6, 2, 1);

      // Checkbox
      gfx_fill_rect(20, ry + (rowH - 30) / 2, 24, 24, tk.done ? 1 : 0);
      gfx_rect(20, ry + (rowH - 30) / 2, 24, 24, 2, 1);
      if (tk.done) xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, ry + (rowH - 30) / 2, 24, 24, "X", 0);

      // Title
      xui_draw_fitted_centered(XSLATE_FONT_UI, 52, ry, gW - 120, rowH - 6, tk.title, 1);

      // Star button on right
      xui_draw_button(gW - 60, ry + 4, 42, rowH - 14, tk.star ? "*" : ".", tk.star ? 1 : 0, XSLATE_FONT_UI);
    }
  }

  // Page + Footer controls
  const int fy = gH - 64;
  const int bw = (gW - 44) / 3;
  xui_draw_button(12, fy, bw, 50, "+ TASK", 1, XSLATE_FONT_TILE);
  xui_draw_button(22 + bw, fy, bw, 50, "CLEAR DONE", 0, XSLATE_FONT_TILE);
  xui_draw_button(32 + bw * 2, fy, bw, 50, pages > 1 ? "NEXT PAGE" : "EXIT", 0, XSLATE_FONT_TILE);
}

// ---------------------------------------------------------------------------
// 5. FEEDS VIEW (Google & iCloud .ics Sync)
// ---------------------------------------------------------------------------

void drawFeedsView() {
  xui_draw_fitted_centered(XSLATE_FONT_UI, 14, 58, gW - 28, 34, "GOOGLE & ICLOUD .ICS FEEDS", 1);

  const bool hasPlugin = (sys_has_plugin("daybook-web") != 0);
  const char* tip = hasPlugin
                        ? "TIP: PASTE PRIVATE .ICS URLS IN WEB UI -> PLUGINS -> DAYBOOK, OR ADD BELOW."
                        : "PASTE GOOGLE (SECRET ICAL) OR ICLOUD (PUBLIC WEBCAL) .ICS URLS BELOW OR IN FEEDS.TXT.";
  xui_draw_wrapped(XSLATE_FONT_TILE, 16, 94, gW - 32, 48, tip, 1, 1);

  const int topY = 148;
  const int rowH = 62;
  if (gStore.feedCount == 0) {
    gfx_rect(16, topY, gW - 32, 120, 2, 1);
    xui_draw_wrapped(XSLATE_FONT_UI, 24, topY + 24, gW - 48, 80,
                     "NO CALENDAR FEEDS YET.\nTAP + ADD FEED TO SUBSCRIBE.", 1, 1);
  } else {
    for (int i = 0; i < gStore.feedCount && i < 6; ++i) {
      const int ry = topY + i * (rowH + 8);
      gfx_rect(14, ry, gW - 28, rowH, 2, 1);
      xui_draw_fitted_centered(XSLATE_FONT_UI, 20, ry + 4, gW - 110, 26, gStore.feeds[i].name, 1);
      xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, ry + 32, gW - 110, 24, gStore.feeds[i].url, 1);
      xui_draw_button(gW - 82, ry + 10, 62, 42, "DEL", 0, XSLATE_FONT_TILE);
    }
  }

  char status[64];
  std::snprintf(status, sizeof(status), "SYNCED EVENTS: %d  ·  LOCAL EVENTS: %d",
                gStore.syncedCount, gStore.eventCount);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, gH - 134, gW - 28, 24, status, 1);

  const int fy = gH - 64;
  const int bw = (gW - 44) / 3;
  xui_draw_button(12, fy, bw, 50, "+ ADD FEED", 0, XSLATE_FONT_TILE);
  xui_draw_button(22 + bw, fy, bw, 50, "SYNC FEEDS", 1, XSLATE_FONT_TILE);
  xui_draw_button(32 + bw * 2, fy, bw, 50, "EXPORT .ICS", 0, XSLATE_FONT_TILE);
}

// ---------------------------------------------------------------------------
// Input & Keyboard Result Handling
// ---------------------------------------------------------------------------

void pollKeyboardResult() {
  if (gKbPurpose == KbPurpose::None) return;
  char buf[240] = {};
  const int32_t res = ui_keyboard_poll(buf, static_cast<int32_t>(sizeof(buf)));
  if (res == 0) return;

  const KbPurpose purpose = gKbPurpose;
  gKbPurpose = KbPurpose::None;

  if (res > 0 && buf[0]) {
    if (purpose == KbPurpose::AddEvent && gStore.eventCount < db::kMaxEvents) {
      db::Event& e = gStore.events[gStore.eventCount++];
      e = db::Event{};
      e.ymd = db::makeYmd(gSelY, gSelM, gSelD);
      e.hhmm = -1;
      e.repeat = db::kRepNone;
      std::snprintf(e.title, sizeof(e.title), "%s", buf);
      db::saveEvents(gStore);
      setToast("EVENT ADDED");
    } else if (purpose == KbPurpose::AddTask && gStore.taskCount < db::kMaxTasks) {
      db::Task& tk = gStore.tasks[gStore.taskCount++];
      tk = db::Task{};
      tk.listIdx = static_cast<uint8_t>(gTodoList);
      tk.dueYmd = db::makeYmd(gSelY, gSelM, gSelD);
      std::snprintf(tk.title, sizeof(tk.title), "%s", buf);
      db::saveTasks(gStore);
      setToast("TASK ADDED");
    } else if (purpose == KbPurpose::AddFeedUrl && gStore.feedCount < db::kMaxFeeds) {
      db::Feed& fd = gStore.feeds[gStore.feedCount++];
      fd = db::Feed{};
      std::snprintf(fd.name, sizeof(fd.name), "CALENDAR %d", gStore.feedCount);
      std::snprintf(fd.url, sizeof(fd.url), "%s", buf);
      db::saveFeeds(gStore);
      setToast("FEED SAVED - TAP SYNC FEEDS");
    }
  }
  requestDraw(XSLATE_REFRESH_FULL);
}

void handleTap(int x, int y) {
  // Top 5 view tabs
  if (y >= 10 && y < 50) {
    const int gap = 4;
    const int w = (gW - 24 - gap * 4) / 5;
    for (int i = 0; i < 5; ++i) {
      if (hit(x, y, 12 + i * (w + gap), 10, w, 40)) {
        gView = static_cast<View>(i);
        requestDraw(XSLATE_REFRESH_FULL);
        return;
      }
    }
  }

  const int fy = gH - 64;

  if (gView == View::Year) {
    if (hit(x, y, 12, 58, 88, 38)) { --gSelY; requestDraw(); return; }
    if (hit(x, y, gW - 100, 58, 88, 38)) { ++gSelY; requestDraw(); return; }
    if (hit(x, y, 12, fy, (gW - 34) / 2, 50)) { gSelY = gTodayY; gSelM = gTodayM; gSelD = gTodayD; requestDraw(); return; }
    if (hit(x, y, 22 + (gW - 34) / 2, fy, (gW - 34) / 2, 50)) { sys_leave(); return; }

    // Tap any of the 12 months -> zoom into Month View
    const int topY = 106, botPad = 76, cols = 3, rows = 4, gapX = 8, gapY = 8;
    const int mw = (gW - 24 - gapX * (cols - 1)) / cols;
    const int mh = (gH - topY - botPad - gapY * (rows - 1)) / rows;
    for (int m = 1; m <= 12; ++m) {
      const int r = (m - 1) / cols, c = (m - 1) % cols;
      if (hit(x, y, 12 + c * (mw + gapX), topY + r * (mh + gapY), mw, mh)) {
        gSelM = m;
        clampSelDay();
        gView = View::Month;
        requestDraw(XSLATE_REFRESH_FULL);
        return;
      }
    }
    return;
  }

  if (gView == View::Month) {
    if (hit(x, y, 12, 58, 76, 38)) { shiftMonth(-1); requestDraw(); return; }
    if (hit(x, y, gW - 88, 58, 76, 38)) { shiftMonth(1); requestDraw(); return; }
    if (hit(x, y, 92, 58, gW - 184, 38)) { gView = View::Year; requestDraw(XSLATE_REFRESH_FULL); return; }

    // Day grid tap
    const int gx = 12, cw = (gW - 24) / 7, gridTop = 126, ch = 56;
    if (x >= gx && x < gx + cw * 7 && y >= gridTop && y < gridTop + ch * 6) {
      const int c = (x - gx) / cw, r = (y - gridTop) / ch;
      const int startWd = db::dayOfWeek(gSelY, gSelM, 1);
      const int d = r * 7 + c - startWd + 1;
      if (d >= 1 && d <= db::daysInMonth(gSelY, gSelM)) {
        gSelD = d;
        requestDraw();
      }
      return;
    }

    const int bw = (gW - 44) / 3;
    if (hit(x, y, 12, fy, bw, 50)) {
      gKbPurpose = KbPurpose::AddEvent;
      ui_keyboard_open("NEW EVENT", "", 52, XSLATE_KB_TEXT);
      return;
    }
    if (hit(x, y, 22 + bw, fy, bw, 50)) {
      gSelY = gTodayY; gSelM = gTodayM; gSelD = gTodayD;
      requestDraw();
      return;
    }
    if (hit(x, y, 32 + bw * 2, fy, bw, 50)) {
      if (gStore.hasUndoEvent && gStore.eventCount < db::kMaxEvents) {
        gStore.events[gStore.eventCount++] = gStore.undoEvent;
        gStore.hasUndoEvent = false;
        db::saveEvents(gStore);
        setToast("RESTORED EVENT");
      } else {
        const int32_t selYmd = db::makeYmd(gSelY, gSelM, gSelD);
        for (int i = gStore.eventCount - 1; i >= 0; --i) {
          if (gStore.events[i].ymd == selYmd) {
            gStore.undoEvent = gStore.events[i];
            gStore.hasUndoEvent = true;
            for (int j = i; j < gStore.eventCount - 1; ++j) gStore.events[j] = gStore.events[j + 1];
            --gStore.eventCount;
            db::saveEvents(gStore);
            setToast("DELETED EVENT (TAP UNDO)");
            break;
          }
        }
      }
      requestDraw();
      return;
    }
    return;
  }

  if (gView == View::Week) {
    const int32_t selYmd = db::makeYmd(gSelY, gSelM, gSelD);
    if (hit(x, y, 12, 58, 76, 38)) {
      const int32_t n = db::addDays(selYmd, -7);
      gSelY = db::ymdYear(n); gSelM = db::ymdMonth(n); gSelD = db::ymdDay(n);
      requestDraw();
      return;
    }
    if (hit(x, y, gW - 88, 58, 76, 38)) {
      const int32_t n = db::addDays(selYmd, 7);
      gSelY = db::ymdYear(n); gSelM = db::ymdMonth(n); gSelD = db::ymdDay(n);
      requestDraw();
      return;
    }
    const int topY = 104, rowH = (gH - topY - 76) / 7;
    const int32_t sunYmd = db::addDays(selYmd, -db::dayOfWeek(gSelY, gSelM, gSelD));
    for (int i = 0; i < 7; ++i) {
      if (hit(x, y, 12, topY + i * rowH, gW - 24, rowH - 6)) {
        const int32_t d = db::addDays(sunYmd, i);
        gSelY = db::ymdYear(d); gSelM = db::ymdMonth(d); gSelD = db::ymdDay(d);
        requestDraw();
        return;
      }
    }
    const int bw = (gW - 34) / 2;
    if (hit(x, y, 12, fy, bw, 50)) {
      gKbPurpose = KbPurpose::AddEvent;
      ui_keyboard_open("NEW EVENT", "", 52, XSLATE_KB_TEXT);
      return;
    }
    if (hit(x, y, 22 + bw, fy, bw, 50)) {
      gSelY = gTodayY; gSelM = gTodayM; gSelD = gTodayD;
      requestDraw();
    }
    return;
  }

  if (gView == View::Todo) {
    const int lw = (gW - 24 - 12) / db::kMaxLists;
    if (y >= 58 && y < 96) {
      for (int i = 0; i < db::kMaxLists; ++i) {
        if (hit(x, y, 12 + i * (lw + 4), 58, lw, 38)) {
          gTodoList = i;
          gTodoPage = 0;
          requestDraw();
          return;
        }
      }
    }

    int indices[db::kMaxTasks];
    const int total = collectListTasks(gTodoList, indices, db::kMaxTasks);
    const int perPage = 8;
    const int pages = total > 0 ? (total + perPage - 1) / perPage : 1;
    const int topY = 106, rowH = (gH - topY - 116) / perPage;
    const int start = gTodoPage * perPage;
    for (int i = 0; i < perPage; ++i) {
      if (start + i >= total) break;
      const int ry = topY + i * rowH;
      if (hit(x, y, gW - 60, ry + 4, 42, rowH - 14)) {
        gStore.tasks[indices[start + i]].star ^= 1;
        db::saveTasks(gStore);
        requestDraw();
        return;
      }
      if (hit(x, y, 12, ry, gW - 76, rowH - 6)) {
        gStore.tasks[indices[start + i]].done ^= 1;
        db::saveTasks(gStore);
        requestDraw();
        return;
      }
    }

    const int bw = (gW - 44) / 3;
    if (hit(x, y, 12, fy, bw, 50)) {
      gKbPurpose = KbPurpose::AddTask;
      ui_keyboard_open("NEW TASK", "", 52, XSLATE_KB_TEXT);
      return;
    }
    if (hit(x, y, 22 + bw, fy, bw, 50)) {
      int dst = 0;
      for (int i = 0; i < gStore.taskCount; ++i) {
        if (!(gStore.tasks[i].listIdx == gTodoList && gStore.tasks[i].done)) {
          gStore.tasks[dst++] = gStore.tasks[i];
        }
      }
      gStore.taskCount = dst;
      db::saveTasks(gStore);
      setToast("CLEARED COMPLETED TASKS");
      requestDraw();
      return;
    }
    if (hit(x, y, 32 + bw * 2, fy, bw, 50)) {
      if (pages > 1) { gTodoPage = (gTodoPage + 1) % pages; requestDraw(); }
      else { sys_leave(); }
    }
    return;
  }

  if (gView == View::Feeds) {
    const int topY = 148, rowH = 62;
    for (int i = 0; i < gStore.feedCount && i < 6; ++i) {
      const int ry = topY + i * (rowH + 8);
      if (hit(x, y, gW - 82, ry + 10, 62, 42)) {
        for (int j = i; j < gStore.feedCount - 1; ++j) gStore.feeds[j] = gStore.feeds[j + 1];
        --gStore.feedCount;
        db::saveFeeds(gStore);
        setToast("FEED REMOVED");
        requestDraw();
        return;
      }
    }

    const int bw = (gW - 44) / 3;
    if (hit(x, y, 12, fy, bw, 50)) {
      gKbPurpose = KbPurpose::AddFeedUrl;
      ui_keyboard_open("ICS FEED URL", "https://", 220, XSLATE_KB_URL);
      return;
    }
    if (hit(x, y, 22 + bw, fy, bw, 50)) {
      syncAllFeeds();
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    if (hit(x, y, 32 + bw * 2, fy, bw, 50)) {
      setToast(db::exportLocalIcs(gStore) ? "EXPORTED DAYBOOK.ICS" : "EXPORT FAILED");
      requestDraw();
    }
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gW = gfx_screen_w();
  gH = gfx_screen_h();
  initToday();
  db::loadAll(gStore);
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  pollKeyboardResult();

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  const int32_t swp = input_was_swipe();
  if (swp == 1) {  // Up -> Next
    if (gView == View::Year) { ++gSelY; requestDraw(); }
    else if (gView == View::Month) { shiftMonth(1); requestDraw(); }
    else if (gView == View::Week) {
      const int32_t n = db::addDays(db::makeYmd(gSelY, gSelM, gSelD), 7);
      gSelY = db::ymdYear(n); gSelM = db::ymdMonth(n); gSelD = db::ymdDay(n);
      requestDraw();
    }
    return;
  } else if (swp == 2) {  // Down -> Prev
    if (gView == View::Year) { --gSelY; requestDraw(); }
    else if (gView == View::Month) { shiftMonth(-1); requestDraw(); }
    else if (gView == View::Week) {
      const int32_t n = db::addDays(db::makeYmd(gSelY, gSelM, gSelD), -7);
      gSelY = db::ymdYear(n); gSelM = db::ymdMonth(n); gSelD = db::ymdDay(n);
      requestDraw();
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_tapped(&tx, &ty)) {
    handleTap(tx, ty);
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  gfx_clear(0);
  drawTopTabs();
  switch (gView) {
    case View::Year: drawYearView(); break;
    case View::Month: drawMonthView(); break;
    case View::Week: drawWeekView(); break;
    case View::Todo: drawTodoView(); break;
    case View::Feeds: drawFeedsView(); break;
  }
  drawToastBar();
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  pushSleepAgenda();
}

}  // extern "C"
