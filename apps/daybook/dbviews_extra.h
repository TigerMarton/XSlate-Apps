#pragma once

// Extra views retained from XSlate Daybook 1.0.1 alongside TigerMarton's 2.5.2:
// - Year View (3x4 12-month mini-calendar grid)
// - Week View (7-day schedule view)
// - Calendar Feeds (.ics sync screen)
// Kept in separate functions to stay safely under wasm3's 40-block nesting limit.

#include "dbfeeds.h"
#include "dbscreens.h"

namespace app {

inline void drawYear() {
  int y = header(std::to_string(S.year));
  const int nh = 44;
  const std::string prevYr = "< " + std::to_string(S.year - 1);
  const std::string nextYr = std::to_string(S.year + 1) + " >";
  button(S.M, y, 76, nh, prevYr.c_str(), Act::YearPrev);
  button(S.W - S.M - 76, y, 76, nh, nextYr.c_str(), Act::YearNext);
  text(kU, S.M + 82, y, S.W - 2 * S.M - 164, nh, "Year Overview", 1);
  y += nh + 10;

  const int cols = 3, rows = 4, gap = 8;
  const int availH = S.H - S.M - 54 - y;
  const int cw = (S.W - 2 * S.M - gap * (cols - 1)) / cols;
  const int ch = (availH - gap * (rows - 1)) / rows;

  const cal::Date todayDate = cal::civilFromDays(S.today);
  for (int m = 1; m <= 12; ++m) {
    const int col = (m - 1) % cols;
    const int row = (m - 1) / cols;
    const int mx = S.M + col * (cw + gap);
    const int my = y + row * (ch + gap);
    const bool curMonth = S.clockKnown && S.year == todayDate.y && m == todayDate.m;
    rbox(mx, my, cw, ch, curMonth ? 3 : 1, 6);
    if (m == S.month) {
      rfill(mx + 2, my + 2, cw - 4, 24, true, 4);
      text(kT, mx + 2, my + 2, cw - 4, 24, kMonth[m - 1], 1, false);
    } else {
      text(kT, mx + 2, my + 2, cw - 4, 24, kMonth[m - 1], 1, true);
    }

    const cal::Day first = cal::daysFromCivil(S.year, m, 1);
    const int offset = (cal::weekday(first) + 7 - S.firstDay) % 7;
    const int dim = cal::daysInMonth(S.year, m);
    const uint64_t busy = cal::busyDays(S.events, first);
    const int gx = mx + 6;
    const int gy = my + 30;
    const int dx = (cw - 12) / 7;
    const int dy = (ch - 36) / 6;

    for (int d = 1; d <= dim; ++d) {
      const int idx = offset + (d - 1);
      const int dc = idx % 7;
      const int dr = idx / 7;
      const int px = gx + dc * dx + dx / 2;
      const int py = gy + dr * dy + dy / 2;
      const bool hasEv = ((busy >> (d - 1)) & 1) != 0;
      const bool isTd = S.clockKnown && (first + d - 1) == S.today;
      if (isTd) {
        gfx_fill_rect(px - 5, py - 4, 10, 8, 1);
      } else if (hasEv) {
        gfx_fill_circle(px, py, 3, 1);
      } else {
        gfx_fill_rect(px - 1, py - 1, 2, 2, 1);
      }
    }
    addHit(mx, my, cw, ch, Act::YearPickMonth, m);
  }

  button(S.M, S.H - S.M - 46, S.W - 2 * S.M, 46, "Back to Month", Act::Back);
}

inline void drawWeek() {
  const int offset = (cal::weekday(S.selected) + 7 - S.firstDay) % 7;
  const cal::Day wkStart = S.selected - offset;
  const cal::Date sD = cal::civilFromDays(wkStart);
  const cal::Date eD = cal::civilFromDays(wkStart + 6);
  const std::string title = std::string(kMon[sD.m - 1]) + " " + std::to_string(sD.d) + " - " +
                            kMon[eD.m - 1] + " " + std::to_string(eD.d);
  int y = header(title);
  const int nh = 44;
  button(S.M, y, 76, nh, "< WK", Act::WeekPrev);
  button(S.W - S.M - 76, y, 76, nh, "WK >", Act::WeekNext);
  button(S.M + 84, y, S.W - 2 * S.M - 168, nh, "Month View", Act::Back);
  y += nh + 8;

  const int availH = S.H - S.M - 8 - y;
  const int rowH = availH / 7;
  for (int i = 0; i < 7; ++i) {
    const cal::Day day = wkStart + i;
    const cal::Date d = cal::civilFromDays(day);
    const bool isToday = S.clockKnown && day == S.today;
    const int ry = y + i * rowH;
    rbox(S.M, ry, S.W - 2 * S.M, rowH - 6, isToday ? 3 : 1, 6);

    const int badgeW = 92;
    if (isToday) {
      rfill(S.M + 2, ry + 2, badgeW, rowH - 10, true, 4);
      text(kT, S.M + 4, ry + 4, badgeW - 4, rowH - 14,
           std::string(kDow[cal::weekday(day)]) + " " + std::to_string(d.d), 1, false);
    } else {
      text(kT, S.M + 4, ry + 4, badgeW - 4, rowH - 14,
           std::string(kDow[cal::weekday(day)]) + " " + std::to_string(d.d), 1, true);
      gfx_line(S.M + badgeW + 2, ry + 6, S.M + badgeW + 2, ry + rowH - 12, 1);
    }

    std::vector<cal::Occurrence> occ;
    cal::occurrencesOn(S.events, day, occ);
    std::vector<size_t> due;
    cal::tasksDueOn(S.tasks, day, due);
    std::string summary;
    for (size_t j = 0; j < occ.size() && j < 2; ++j) {
      if (!summary.empty()) summary += " · ";
      const auto& ev = S.events[occ[j].event];
      if (!ev.allDay) summary += clockText(ev.startMin) + " ";
      summary += ev.title;
    }
    if (summary.empty() && !due.empty()) {
      summary = "[ ] " + S.tasks[due[0]].title;
    } else if (occ.size() > 2) {
      summary += " (+" + std::to_string(occ.size() - 2) + ")";
    }
    if (summary.empty()) summary = "-";
    text(kT, S.M + badgeW + 10, ry + 2, S.W - 2 * S.M - badgeW - 18, rowH - 10, summary, 0, true);
    addHit(S.M, ry, S.W - 2 * S.M, rowH - 6, Act::WeekOpenDay, day);
  }
}

inline void drawFeeds() {
  loadFeeds();
  int y = header("Calendar Feeds (.ics)");
  const int w = S.W - 2 * S.M;
  text(kT, S.M, y, w, 24, "Google / iCloud private .ics URLs", 0);
  y += 28;

  const int rowH = 60;
  for (size_t i = 0; i < g_feeds.size(); ++i) {
    if (y + rowH > S.H - S.BH * 2 - 48) break;
    rbox(S.M, y, w, rowH - 6, 1, 6);
    text(kU, S.M + 10, y + 2, w - 92, 26, g_feeds[i].name, 0);
    text(kT, S.M + 10, y + 28, w - 92, 22, g_feeds[i].url, 0);
    button(S.W - S.M - 74, y + 8, 66, 38, "Del", Act::FeedDel, static_cast<int32_t>(i));
    y += rowH;
  }
  if (g_feeds.empty()) {
    text(kT, S.M, y + 20, w, 30, "No feeds yet. Tap + Add Feed below.", 1);
  }

  if (!g_feedStatus.empty()) {
    text(kT, S.M, S.H - S.BH * 2 - 44, w, 26, g_feedStatus, 1);
  }

  const int gap = 8;
  const int bw = (w - gap) / 2;
  const int y1 = S.H - S.BH - S.M;
  const int y2 = y1 - S.BH - gap;
  button(S.M, y2, bw, S.BH, "+ Add Feed", Act::FeedAdd);
  button(S.M + bw + gap, y2, bw, S.BH, g_feedSyncStep > 0 ? "Syncing..." : "Sync Now", Act::FeedSync, 0, true);
  button(S.M, y1, w, S.BH, "Back", Act::Back);
  if (g_feedSyncStep == 2) {
    g_feedSyncStep = 3;
    sys_request_update();
  }
}

inline void handleFeedUrlKb(const std::string& url) {
  loadFeeds();
  if (url.empty() || static_cast<int>(g_feeds.size()) >= kMaxFeeds) return;
  FeedEntry fe;
  fe.name = "Calendar " + std::to_string(g_feeds.size() + 1);
  fe.url = url;
  g_feeds.push_back(std::move(fe));
  saveFeeds();
  g_feedStatus = "Feed added. Tap Sync Now.";
}

inline int routeExtra(const Act act, const int32_t value) {
  switch (act) {
    case Act::OpenYear:
      S.view = View::Year;
      break;
    case Act::YearPrev:
      --S.year;
      break;
    case Act::YearNext:
      ++S.year;
      break;
    case Act::YearPickMonth:
      S.month = value;
      S.selected = cal::daysFromCivil(S.year, S.month, 1);
      S.view = View::Month;
      break;
    case Act::OpenWeek:
      S.view = View::Week;
      break;
    case Act::WeekPrev:
      S.selected -= 7;
      break;
    case Act::WeekNext:
      S.selected += 7;
      break;
    case Act::WeekOpenDay:
      S.selected = value;
      S.view = View::Day;
      break;
    case Act::OpenFeeds:
      loadFeeds();
      S.view = View::Feeds;
      break;
    case Act::FeedAdd:
      if (static_cast<int>(g_feeds.size()) >= kMaxFeeds) {
        g_feedStatus = "Feed limit reached (8).";
        break;
      }
      S.kb = Kb::FeedUrl;
      ui_keyboard_open("ICS FEED URL", "", 220, XSLATE_KB_URL);
      return 2;
    case Act::FeedDel:
      if (value >= 0 && static_cast<size_t>(value) < g_feeds.size()) {
        g_feeds.erase(g_feeds.begin() + value);
        saveFeeds();
        g_feedStatus = "Feed removed.";
      }
      break;
    case Act::FeedSync:
      return beginFeedSync();
    default:
      return 0;
  }
  return 1;
}

}  // namespace app
