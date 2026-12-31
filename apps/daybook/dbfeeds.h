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

// Minutes to add to a UTC time ("...Z") to get the reader's local time; set at the start of each sync.
inline int g_tzOffMin = 0;

// Local-minus-UTC from the device clock, in whole quarter hours. The offset is the one in force now, so an
// event across a daylight-saving change can sit an hour off.
inline int deviceTzOffsetMin() {
  int32_t d[6] = {};
  if (sys_local_date(d) == 0 || d[0] < 2020) return 0;
  const int32_t u = sys_unix_time();
  if (u < 1600000000) return 0;
  const int64_t local = static_cast<int64_t>(cal::daysFromCivil(d[0], d[1], d[2])) * 86400 + (d[3] * 60 + d[4]) * 60;
  const int64_t diff = local - u;
  int q = static_cast<int>((diff + (diff >= 0 ? 450 : -450)) / 900);
  if (q > 56 || q < -56) q = 0;  // beyond +-14 h: clock not trustworthy
  return q * 15;
}

inline bool parseIcsDateTime(const std::string& val, cal::Day& outDay, bool& allDay, int16_t& outMin) {
  if (val.size() < 8) return false;
  auto dig = [&](size_t i) -> int { return (val[i] >= '0' && val[i] <= '9') ? (val[i] - '0') : -1; };
  int d[8];
  for (size_t i = 0; i < 8; ++i) {
    d[i] = dig(i);
    if (d[i] < 0) return false;
  }
  const int y = d[0] * 1000 + d[1] * 100 + d[2] * 10 + d[3];
  const int m = d[4] * 10 + d[5];
  const int day = d[6] * 10 + d[7];
  if (y < 1970 || y > 2100 || m < 1 || m > 12 || day < 1 || day > 31) return false;
  outDay = cal::daysFromCivil(y, m, day);
  if (val.size() >= 13 && val[8] == 'T') {
    const int hh = dig(9) * 10 + dig(10);
    const int mm = dig(11) * 10 + dig(12);
    if (hh >= 0 && hh < 24 && mm >= 0 && mm < 60) {
      int mins = hh * 60 + mm;
      if (val.find('Z') != std::string::npos && g_tzOffMin != 0) {  // UTC -> local, may cross midnight
        mins += g_tzOffMin;
        while (mins < 0) {
          mins += 1440;
          --outDay;
        }
        while (mins >= 1440) {
          mins -= 1440;
          ++outDay;
        }
      }
      allDay = false;
      outMin = static_cast<int16_t>(mins);
      return true;
    }
  }
  allDay = true;
  outMin = 0;
  return true;
}

// One RRULE, reduced to what Daybook can repeat: FREQ, INTERVAL, COUNT, UNTIL, and BYDAY for weekly rules.
struct IcsRule {
  cal::Repeat rep = cal::Repeat::None;
  int every = 1;
  int count = 0;  // 0 = no COUNT
  bool hasUntil = false;
  cal::Day until = 0;
  int byDay = 0;  // weekly: bit per weekday, Monday = bit 0
};

inline std::string ruleParam(const std::string& v, const char* key) {
  const std::string k = std::string(key) + "=";
  size_t p = 0;
  while (p < v.size()) {
    size_t e = v.find(';', p);
    if (e == std::string::npos) e = v.size();
    if (e - p >= k.size() && v.compare(p, k.size(), k) == 0) return v.substr(p + k.size(), e - p - k.size());
    p = e + 1;
  }
  return std::string();
}

inline bool parseIcsRule(const std::string& v, IcsRule& r) {
  const std::string f = ruleParam(v, "FREQ");
  if (f == "DAILY") r.rep = cal::Repeat::Daily;
  else if (f == "WEEKLY") r.rep = cal::Repeat::Weekly;
  else if (f == "MONTHLY") r.rep = cal::Repeat::Monthly;
  else if (f == "YEARLY") r.rep = cal::Repeat::Yearly;
  else return false;
  const int iv = std::atoi(ruleParam(v, "INTERVAL").c_str());
  r.every = iv < 1 ? 1 : (iv > 999 ? 999 : iv);
  const int c = std::atoi(ruleParam(v, "COUNT").c_str());
  r.count = (c >= 1 && c <= 2000) ? c : 0;
  const std::string u = ruleParam(v, "UNTIL");
  if (!u.empty()) {
    cal::Day d = 0;
    bool a = true;
    int16_t m = 0;
    if (parseIcsDateTime(u, d, a, m)) {
      r.hasUntil = true;
      r.until = d;
    }
  }
  if (r.rep == cal::Repeat::Weekly) {
    const std::string b = ruleParam(v, "BYDAY");
    static const char* const kDays[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
    int mask = 0;
    size_t p = 0;
    while (p < b.size()) {
      size_t e = b.find(',', p);
      if (e == std::string::npos) e = b.size();
      const std::string tok = b.substr(p, e - p);
      p = e + 1;
      bool hit = false;
      for (int i = 0; i < 7; ++i) {
        if (tok == kDays[i]) {
          mask |= 1 << i;
          hit = true;
        }
      }
      if (!hit) {  // something Daybook cannot do: keep the plain weekly rule
        mask = 0;
        break;
      }
    }
    r.byDay = mask;
  }
  return true;
}

inline int weekdayMon0(const cal::Day d) { return (d + 3) % 7; }  // 1970-01-01 was a Thursday

inline cal::Day addMonthsClamped(const cal::Day start, const int months) {
  const cal::Date p = cal::civilFromDays(start);
  const int total = p.y * 12 + (p.m - 1) + months;
  const int y = total / 12;
  const int m = total % 12 + 1;
  return cal::daysFromCivil(y, m, std::min(p.d, cal::daysInMonth(y, m)));
}

// The start of the n-th step (n = 0 is the start itself) of a plain series.
inline cal::Day seriesStep(const cal::Event& e, const int n) {
  if (e.repeat == cal::Repeat::Daily) return e.start + n * e.every;
  if (e.repeat == cal::Repeat::Weekly) return e.start + n * 7 * e.every;
  if (e.repeat == cal::Repeat::Monthly) return addMonthsClamped(e.start, n * e.every);
  return addMonthsClamped(e.start, n * 12 * e.every);
}

inline void pushImported(cal::Event ev, int& added) {
  if (S.events.size() >= cal::kMaxEvents) return;
  ev.id = cal::nextId(S.events);
  S.events.push_back(std::move(ev));
  ++added;
}

// Adds one series. EXDATE days are cut out by splitting it into runs, since an event has no skip list.
inline void addSeries(const cal::Event& e, const std::vector<cal::Day>& ex, const cal::Day minDay,
                      const cal::Day maxDay, int& added) {
  if (e.repeat == cal::Repeat::None) {
    if (e.end >= minDay && e.start <= maxDay) pushImported(e, added);
    return;
  }
  if (e.hasUntil && e.until < minDay) return;  // finished before the window
  if (ex.empty()) {
    pushImported(e, added);
    return;
  }
  const cal::Day limit = e.hasUntil ? std::min(e.until, maxDay) : maxDay;
  std::vector<cal::Event> one(1, e);
  std::vector<cal::Occurrence> occ;
  cal::occurrencesIn(one, std::max(e.start, minDay), limit, occ);
  std::sort(occ.begin(), occ.end(),
            [](const cal::Occurrence& a, const cal::Occurrence& b) { return a.start < b.start; });
  size_t i = 0;
  while (i < occ.size()) {
    const auto skipped = [&](const cal::Occurrence& o) { return std::find(ex.begin(), ex.end(), o.start) != ex.end(); };
    if (skipped(occ[i])) {
      ++i;
      continue;
    }
    size_t j = i;
    while (j + 1 < occ.size() && !skipped(occ[j + 1])) ++j;
    cal::Event run = e;
    run.start = occ[i].start;
    run.end = occ[i].end;
    const bool open = !e.hasUntil && j + 1 == occ.size();
    if (j == i && !open) {
      run.repeat = cal::Repeat::None;
      run.hasUntil = false;
    } else if (!open) {
      run.hasUntil = true;
      run.until = occ[j].start;
    }
    pushImported(std::move(run), added);
    i = j + 1;
  }
}

// One finished VEVENT: its repeat rule, if any, is expanded into plain Daybook events.
inline void emitIcsEvent(const cal::Event& base, const IcsRule& rule, const std::vector<cal::Day>& ex,
                         const cal::Day minDay, const cal::Day maxDay, int& added) {
  if (rule.rep == cal::Repeat::None) {
    addSeries(base, ex, minDay, maxDay, added);
    return;
  }
  const cal::Day dur = base.end - base.start;
  std::vector<cal::Day> starts;
  if (rule.rep == cal::Repeat::Weekly && rule.byDay != 0) {
    const cal::Day weekStart = base.start - weekdayMon0(base.start);
    for (int wd = 0; wd < 7; ++wd) {
      if (!(rule.byDay & (1 << wd))) continue;
      cal::Day s = weekStart + wd;
      if (s < base.start) s += 7 * rule.every;
      starts.push_back(s);
    }
  } else {
    starts.push_back(base.start);
  }
  cal::Event e = base;
  e.repeat = rule.rep;
  e.every = static_cast<uint16_t>(rule.every);
  e.hasUntil = rule.hasUntil;
  e.until = rule.until;
  if (rule.count > 0) {  // COUNT = the last start day, then the same as UNTIL
    cal::Day last = 0;
    if (starts.size() == 1) {
      e.start = starts[0];
      last = seriesStep(e, rule.count - 1);
    } else {
      std::vector<cal::Day> all;
      for (int w = 0; w < rule.count && all.size() < 4096; ++w)
        for (const cal::Day s : starts) all.push_back(s + w * 7 * rule.every);
      std::sort(all.begin(), all.end());
      last = all[rule.count - 1];
    }
    e.until = e.hasUntil ? std::min(e.until, last) : last;
    e.hasUntil = true;
  }
  for (const cal::Day s : starts) {
    e.start = s;
    e.end = s + dur;
    addSeries(e, ex, minDay, maxDay, added);
  }
}

inline std::string icsUnescape(const std::string& v) {
  std::string out;
  out.reserve(v.size());
  for (size_t i = 0; i < v.size(); ++i) {
    if (v[i] == '\\' && i + 1 < v.size()) {
      const char c = v[i + 1];
      if (c == 'n' || c == 'N') {
        out.push_back(' ');
        ++i;
        continue;
      }
      if (c == ',' || c == ';' || c == '\\') {
        out.push_back(c);
        ++i;
        continue;
      }
    }
    out.push_back(v[i]);
  }
  return out;
}

inline uint32_t hashStr(const std::string& s) {
  uint32_t h = 2166136261u;
  for (const char ch : s) h = (h ^ static_cast<uint8_t>(ch)) * 16777619u;
  return h;
}

// A line of an unfolded calendar: "KEY;params:value" -> key (no params) and value.
inline bool splitIcsLine(const std::string& line, std::string& key, std::string& val) {
  const size_t colon = line.find(':');
  if (colon == std::string::npos) return false;
  key = line.substr(0, colon);
  val = line.substr(colon + 1);
  const size_t semi = key.find(';');
  if (semi != std::string::npos) key = key.substr(0, semi);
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

  // Pass 1: days that a changed single occurrence (RECURRENCE-ID) replaces, keyed by the series UID.
  std::vector<std::pair<uint32_t, cal::Day>> replaced;
  {
    uint32_t uid = 0;
    bool hasUid = false;
    cal::Day rid = 0;
    bool hasRid = false;
    size_t pos = 0;
    while (pos < unfolded.size()) {
      size_t nl = unfolded.find('\n', pos);
      if (nl == std::string::npos) nl = unfolded.size();
      const std::string line = unfolded.substr(pos, nl - pos);
      pos = nl + 1;
      if (line == "BEGIN:VEVENT") {
        hasUid = false;
        hasRid = false;
        continue;
      }
      if (line == "END:VEVENT") {
        if (hasUid && hasRid && replaced.size() < 400) replaced.emplace_back(uid, rid);
        continue;
      }
      std::string key, val;
      if (!splitIcsLine(line, key, val)) continue;
      if (key == "UID") {
        uid = hashStr(val);
        hasUid = true;
      } else if (key == "RECURRENCE-ID") {
        bool a = true;
        int16_t m = 0;
        hasRid = parseIcsDateTime(val, rid, a, m);
      }
    }
  }

  // Pass 2: the events.
  int added = 0;
  bool inEv = false;
  cal::Event cur{};
  IcsRule rule;
  std::vector<cal::Day> ex;
  uint32_t uid = 0;
  bool hasUid = false;
  bool hasStart = false;
  bool cancelled = false;
  size_t pos = 0;
  while (pos < unfolded.size()) {
    size_t nl = unfolded.find('\n', pos);
    if (nl == std::string::npos) nl = unfolded.size();
    const std::string line = unfolded.substr(pos, nl - pos);
    pos = nl + 1;

    if (line == "BEGIN:VEVENT") {
      inEv = true;
      hasStart = false;
      cancelled = false;
      hasUid = false;
      cur = cal::Event{};
      cur.from = tag;
      cur.allDay = true;
      rule = IcsRule{};
      ex.clear();
      continue;
    }
    if (line == "END:VEVENT") {
      if (inEv && hasStart && !cancelled && !cur.title.empty()) {
        if (cur.end < cur.start) cur.end = cur.start;
        if (hasUid) {
          for (const auto& r : replaced)
            if (r.first == uid) ex.push_back(r.second);
        }
        emitIcsEvent(cur, rule, ex, minDay, maxDay, added);
      }
      inEv = false;
      continue;
    }
    if (!inEv) continue;

    std::string key, val;
    if (!splitIcsLine(line, key, val)) continue;

    if (key == "SUMMARY") {
      cur.title = icsUnescape(val).substr(0, cal::kMaxTitle);
    } else if (key == "LOCATION") {
      cur.location = icsUnescape(val).substr(0, 60);
    } else if (key == "UID") {
      uid = hashStr(val);
      hasUid = true;
    } else if (key == "STATUS") {
      cancelled = (val == "CANCELLED");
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
      parseIcsRule(val, rule);
    } else if (key == "EXDATE") {
      size_t p = 0;
      while (p < val.size() && ex.size() < 96) {  // "20261228T090000Z,20270104T090000Z"
        size_t e = val.find(',', p);
        if (e == std::string::npos) e = val.size();
        cal::Day d = 0;
        bool a = true;
        int16_t m = 0;
        if (parseIcsDateTime(val.substr(p, e - p), d, a, m)) ex.push_back(d);
        p = e + 1;
      }
    }
  }
  return added;
}

// Drops one feed and the events it synced; later feeds move up one number (ics:3 -> ics:2).
inline void removeFeed(const size_t idx) {
  if (idx >= g_feeds.size()) return;
  const std::string gone = "ics:" + std::to_string(idx + 1);
  S.events.erase(std::remove_if(S.events.begin(), S.events.end(), [&](const cal::Event& e) { return e.from == gone; }),
                 S.events.end());
  for (auto& e : S.events) {
    if (e.from.rfind("ics:", 0) != 0) continue;
    const int n = std::atoi(e.from.c_str() + 4);
    if (n > static_cast<int>(idx) + 1) e.from = "ics:" + std::to_string(n - 1);
  }
  g_feeds.erase(g_feeds.begin() + static_cast<std::ptrdiff_t>(idx));
  saveFeeds();
  saveEvents();
  pushSleepAgenda();
}

inline void syncAllFeeds() {
  loadFeeds();
  if (g_feeds.empty()) {
    g_feedStatus = "No feeds added yet.";
    return;
  }
  if (!net_is_connected()) {
    g_feedStatus = "Wi-Fi offline. Check Settings.";
    return;
  }
  g_tzOffMin = deviceTzOffsetMin();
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

}  // namespace app
