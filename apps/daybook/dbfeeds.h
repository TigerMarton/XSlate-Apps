#pragma once

// Direct Google / iCloud private .ics calendar feed sync for Daybook 2.6.0.
// Stores feed definitions in feeds.txt (one "name|url" per line) in Daybook's
// sandboxed app-data folder. Synced events are tagged via e.from = "ics:<id>" so
// manual events and Nearby-shared events are never overwritten or deleted.

#include "dbdata.h"

namespace app {

struct FeedEntry {
  std::string name;
  std::string url;
};

constexpr const char* kFeedsFile = "feeds.txt";
constexpr int kMaxFeeds = 8;

inline std::vector<FeedEntry> g_feeds;
inline std::string g_feedStatus;
inline int g_feedSyncStep = 0;  // 0=idle, 1=wait_wifi, 2=render_busy, 3=run_download
inline bool g_feedsLoaded = false;

inline void loadFeeds() {
  if (g_feedsLoaded) return;
  g_feedsLoaded = true;
  g_feeds.clear();
  const int32_t sz = fs_file_size(kFeedsFile);
  if (sz <= 0 || sz > 8192) return;
  std::string raw(static_cast<size_t>(sz), '\0');
  const int32_t n = fs_read(kFeedsFile, &raw[0], sz);
  if (n <= 0) return;
  raw.resize(static_cast<size_t>(n));
  size_t pos = 0;
  while (pos < raw.size() && static_cast<int>(g_feeds.size()) < kMaxFeeds) {
    size_t nl = raw.find('\n', pos);
    if (nl == std::string::npos) nl = raw.size();
    std::string line = raw.substr(pos, nl - pos);
    pos = nl + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty()) continue;
    const size_t sep = line.find('|');
    if (sep == std::string::npos) continue;
    FeedEntry fe;
    fe.name = line.substr(0, sep);
    fe.url = line.substr(sep + 1);
    if (!fe.url.empty()) g_feeds.push_back(std::move(fe));
  }
}

inline bool saveFeeds() {
  std::string out;
  for (const auto& fe : g_feeds) {
    out += fe.name;
    out += '|';
    out += fe.url;
    out += '\n';
  }
  return writeText(kFeedsFile, out);
}

inline bool parseIcsDateTime(const std::string& val, cal::Day& outDay, bool& allDay, int16_t& outMin) {
  if (val.size() < 8) return false;
  auto dig = [&](size_t i) -> int { return (val[i] >= '0' && val[i] <= '9') ? (val[i] - '0') : -1; };
  int d[8];
  for (size_t i = 0; i < 8; ++i) {
    d[i] = dig(i);
    if (d[i] < 0) return false;
  }
  const int y = d[0] * 1000 + d[1] * 100 + d[2] * 100 / 10 + d[3];
  const int m = d[4] * 10 + d[5];
  const int day = d[6] * 10 + d[7];
  if (y < 1970 || y > 2100 || m < 1 || m > 12 || day < 1 || day > 31) return false;
  outDay = cal::daysFromCivil(y, m, day);
  if (val.size() >= 13 && val[8] == 'T') {
    const int hh = dig(9) * 10 + dig(10);
    const int mm = dig(11) * 10 + dig(12);
    if (hh >= 0 && hh < 24 && mm >= 0 && mm < 60) {
      allDay = false;
      outMin = static_cast<int16_t>(hh * 60 + mm);
      return true;
    }
  }
  allDay = true;
  outMin = 0;
  return true;
}

inline int importIcsIntoEvents(const std::string& ics, const std::string& tag, const cal::Day minDay,
                               const cal::Day maxDay) {
  // Remove previous entries from this exact feed tag while preserving all other events.
  S.events.erase(
      std::remove_if(S.events.begin(), S.events.end(), [&](const cal::Event& e) { return e.from == tag; }),
      S.events.end());

  // Unfold RFC 5545 folded lines (CRLF + space/tab).
  std::string unfolded;
  unfolded.reserve(ics.size());
  for (size_t i = 0; i < ics.size(); ++i) {
    if (ics[i] == '\r') continue;
    if (ics[i] == '\n' && i + 1 < ics.size() && (ics[i + 1] == ' ' || ics[i + 1] == '\t')) {
      ++i;
      continue;
    }
    unfolded.push_back(ics[i]);
  }

  int added = 0;
  bool inEv = false;
  cal::Event cur{};
  bool hasStart = false;
  size_t pos = 0;
  while (pos < unfolded.size()) {
    size_t nl = unfolded.find('\n', pos);
    if (nl == std::string::npos) nl = unfolded.size();
    const std::string line = unfolded.substr(pos, nl - pos);
    pos = nl + 1;

    if (line == "BEGIN:VEVENT") {
      inEv = true;
      hasStart = false;
      cur = cal::Event{};
      cur.from = tag;
      cur.allDay = true;
      continue;
    }
    if (line == "END:VEVENT") {
      if (inEv && hasStart && !cur.title.empty() && S.events.size() < cal::kMaxEvents) {
        if (cur.end < cur.start) cur.end = cur.start;
        if (cur.repeat != cal::Repeat::None || (cur.end >= minDay && cur.start <= maxDay)) {
          cur.id = cal::nextId(S.events);
          S.events.push_back(std::move(cur));
          ++added;
        }
      }
      inEv = false;
      continue;
    }
    if (!inEv) continue;

    const size_t colon = line.find(':');
    if (colon == std::string::npos) continue;
    std::string key = line.substr(0, colon);
    const std::string val = line.substr(colon + 1);
    const size_t semi = key.find(';');
    if (semi != std::string::npos) key = key.substr(0, semi);

    if (key == "SUMMARY") {
      cur.title = val.substr(0, cal::kMaxTitle);
    } else if (key == "LOCATION") {
      cur.location = val.substr(0, 60);
    } else if (key == "DTSTART") {
      hasStart = parseIcsDateTime(val, cur.start, cur.allDay, cur.startMin);
      cur.end = cur.start;
    } else if (key == "DTEND") {
      cal::Day ed = 0;
      bool eAll = true;
      int16_t eMin = 0;
      if (parseIcsDateTime(val, ed, eAll, eMin)) {
        cur.end = (eAll && ed > cur.start) ? (ed - 1) : ed;
        cur.endMin = eMin;
      }
    } else if (key == "RRULE") {
      if (val.find("FREQ=DAILY") != std::string::npos) cur.repeat = cal::Repeat::Daily;
      else if (val.find("FREQ=WEEKLY") != std::string::npos) cur.repeat = cal::Repeat::Weekly;
      else if (val.find("FREQ=MONTHLY") != std::string::npos) cur.repeat = cal::Repeat::Monthly;
      else if (val.find("FREQ=YEARLY") != std::string::npos) cur.repeat = cal::Repeat::Yearly;
    }
  }
  return added;
}

inline void runFeedSync() {
  loadFeeds();
  if (g_feeds.empty()) {
    g_feedStatus = "No feeds added yet.";
    return;
  }
  const cal::Day minDay = S.today - 60;
  const cal::Day maxDay = S.today + 365;
  int okFeeds = 0;
  int totalEv = 0;
  for (size_t i = 0; i < g_feeds.size(); ++i) {
    std::string url = g_feeds[i].url;
    if (url.rfind("webcal://", 0) == 0) {
      url = "https://" + url.substr(9);
    }
    const int32_t bytes = net_download_file(url.c_str(), "_feed.ics");
    if (bytes > 0 && bytes <= 196608) {
      std::string buf(static_cast<size_t>(bytes), '\0');
      const int32_t got = fs_read("_feed.ics", &buf[0], bytes);
      fs_delete("_feed.ics");
      if (got > 0) {
        buf.resize(static_cast<size_t>(got));
        const std::string tag = "ics:" + std::to_string(i + 1);
        totalEv += importIcsIntoEvents(buf, tag, minDay, maxDay);
        ++okFeeds;
      }
    } else {
      fs_delete("_feed.ics");
    }
  }
  saveEvents();
  pushSleepAgenda();
  if (okFeeds > 0) {
    g_feedStatus = "Synced " + std::to_string(okFeeds) + "/" + std::to_string(g_feeds.size()) +
                   " (" + std::to_string(totalEv) + " events)";
  } else {
    g_feedStatus = "Sync failed. Check feed URLs.";
  }
}

inline int beginFeedSync() {
  loadFeeds();
  if (g_feeds.empty()) {
    g_feedStatus = "No feeds added yet.";
    return 1;
  }
  if (g_feedSyncStep != 0) return 2;
  const int32_t r = net_connect();
  if (r == 1) {
    g_feedSyncStep = 2;
    g_feedStatus = "Syncing feeds...";
    return 1;
  }
  if (r == 0) {
    g_feedSyncStep = 1;
    g_feedStatus = "Connecting to Wi-Fi...";
    return 2;
  }
  g_feedStatus = "Wi-Fi not connected. Tap Sync Now to retry.";
  return 1;
}

inline bool pollFeedSync() {
  if (g_feedSyncStep == 1) {
    const int32_t r = net_poll();
    if (r == 1) {
      g_feedSyncStep = 2;
      g_feedStatus = "Syncing feeds...";
      return true;
    }
    if (r < 0) {
      g_feedSyncStep = 0;
      g_feedStatus = "Wi-Fi not connected. Tap Sync Now to retry.";
      return true;
    }
    return false;
  }
  if (g_feedSyncStep == 3) {
    g_feedSyncStep = 0;
    runFeedSync();
    return true;
  }
  return false;
}

}  // namespace app
