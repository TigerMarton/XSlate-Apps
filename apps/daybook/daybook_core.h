#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"

namespace db {

constexpr int kMaxEvents = 256;
constexpr int kMaxSynced = 320;
constexpr int kMaxTasks = 200;
constexpr int kMaxFeeds = 8;
constexpr int kMaxLists = 4;

enum Repeat : uint8_t {
  kRepNone = 0,
  kRepDaily = 1,
  kRepWeekly = 2,
  kRepMonthly = 3,
  kRepYearly = 4,
};

struct Event {
  int32_t ymd = 0;       // YYYYMMDD
  int16_t hhmm = -1;     // -1 = all-day, else HH*100+MM
  uint8_t repeat = 0;    // Repeat enum (or feedIdx for synced)
  uint8_t isSynced = 0;
  char title[56] = {};
};

struct Task {
  uint8_t listIdx = 0;
  uint8_t done = 0;
  uint8_t star = 0;
  int32_t dueYmd = 0;  // 0 = no due date
  char title[56] = {};
};

struct Feed {
  char name[24] = {};
  char url[224] = {};
};

inline constexpr const char* kListNames[kMaxLists] = {"GENERAL", "WORK", "PERSONAL", "SHOPPING"};
inline constexpr const char* kMonthShort[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                                "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
inline constexpr const char* kMonthFull[12] = {"JANUARY", "FEBRUARY", "MARCH",     "APRIL",   "MAY",      "JUNE",
                                               "JULY",    "AUGUST",   "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};
inline constexpr const char* kWdayShort[7] = {"S", "M", "T", "W", "T", "F", "S"};

// ---------------------------------------------------------------------------
// Date Math
// ---------------------------------------------------------------------------

inline bool isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }

inline int daysInMonth(int y, int m) {
  static constexpr int kD[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1 || m > 12) return 30;
  return (m == 2 && isLeap(y)) ? 29 : kD[m - 1];
}

inline int32_t makeYmd(int y, int m, int d) { return y * 10000 + m * 100 + d; }
inline int ymdYear(int32_t ymd) { return ymd / 10000; }
inline int ymdMonth(int32_t ymd) { return (ymd / 100) % 100; }
inline int ymdDay(int32_t ymd) { return ymd % 100; }

// Sakamoto's algorithm: 0=Sun..6=Sat
inline int dayOfWeek(int y, int m, int d) {
  static constexpr int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) --y;
  return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

// Civil days since 1970-01-01 (Howard Hinnant algorithm)
inline int32_t ymdToSerial(int32_t ymd) {
  int y = ymdYear(ymd), m = ymdMonth(ymd), d = ymdDay(ymd);
  y -= (m <= 2);
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + static_cast<unsigned>(d) - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return era * 146097 + static_cast<int32_t>(doe) - 719468;
}

inline int32_t serialToYmd(int32_t z) {
  z += 719468;
  const int era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
  int y = static_cast<int>(yoe) + era * 400;
  const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
  const unsigned mp = (5u * doy + 2u) / 153u;
  const int d = static_cast<int>(doy - (153u * mp + 2u) / 5u + 1u);
  const int m = static_cast<int>(mp + (mp < 10u ? 3u : -9u));
  y += (m <= 2);
  return makeYmd(y, m, d);
}

inline int32_t addDays(int32_t ymd, int delta) { return serialToYmd(ymdToSerial(ymd) + delta); }

inline bool eventOccursOn(const Event& ev, int32_t ymd) {
  if (ev.ymd == ymd) return true;
  if (ev.isSynced || ev.repeat == kRepNone || ymd < ev.ymd) return false;
  switch (ev.repeat) {
    case kRepDaily: return true;
    case kRepWeekly: return ((ymdToSerial(ymd) - ymdToSerial(ev.ymd)) % 7) == 0;
    case kRepMonthly: return ymdDay(ymd) == ymdDay(ev.ymd);
    case kRepYearly: return ymdMonth(ymd) == ymdMonth(ev.ymd) && ymdDay(ymd) == ymdDay(ev.ymd);
  }
  return false;
}

// ---------------------------------------------------------------------------
// Store State
// ---------------------------------------------------------------------------

struct Store {
  Event events[kMaxEvents];
  int eventCount = 0;

  Event synced[kMaxSynced];
  int syncedCount = 0;

  Task tasks[kMaxTasks];
  int taskCount = 0;

  Feed feeds[kMaxFeeds];
  int feedCount = 0;

  // Undo buffer for last deleted event/task
  bool hasUndoEvent = false;
  Event undoEvent{};
  bool hasUndoTask = false;
  Task undoTask{};
};

inline bool dayHasActivity(const Store& st, int32_t ymd) {
  for (int i = 0; i < st.eventCount; ++i) {
    if (eventOccursOn(st.events[i], ymd)) return true;
  }
  for (int i = 0; i < st.syncedCount; ++i) {
    if (st.synced[i].ymd == ymd) return true;
  }
  for (int i = 0; i < st.taskCount; ++i) {
    if (!st.tasks[i].done && st.tasks[i].dueYmd == ymd) return true;
  }
  return false;
}

inline int collectDayEvents(const Store& st, int32_t ymd, Event* out, int maxOut) {
  int n = 0;
  for (int i = 0; i < st.eventCount && n < maxOut; ++i) {
    if (eventOccursOn(st.events[i], ymd)) out[n++] = st.events[i];
  }
  for (int i = 0; i < st.syncedCount && n < maxOut; ++i) {
    if (st.synced[i].ymd == ymd) out[n++] = st.synced[i];
  }
  // Simple sort by hhmm (all-day -1 first)
  for (int i = 0; i < n; ++i) {
    for (int j = i + 1; j < n; ++j) {
      if (out[j].hhmm < out[i].hhmm) {
        Event tmp = out[i];
        out[i] = out[j];
        out[j] = tmp;
      }
    }
  }
  return n;
}

// ---------------------------------------------------------------------------
// Plain-Text V1 Persistence (compatible with daybook-web browser plugin)
// ---------------------------------------------------------------------------

inline char gIoBuf[32768];

inline void trimCrLf(char* s) {
  size_t n = std::strlen(s);
  while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = '\0';
}

inline void saveEvents(const Store& st) {
  size_t pos = 0;
  for (int i = 0; i < st.eventCount && pos + 96 < sizeof(gIoBuf); ++i) {
    const Event& e = st.events[i];
    int w = std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos, "%d\t%d\t%u\t%s\n",
                          e.ymd, static_cast<int>(e.hhmm), static_cast<unsigned>(e.repeat), e.title);
    if (w > 0) pos += static_cast<size_t>(w);
  }
  fs_write("events.txt", gIoBuf, static_cast<int32_t>(pos));
}

inline void saveSynced(const Store& st) {
  size_t pos = 0;
  for (int i = 0; i < st.syncedCount && pos + 96 < sizeof(gIoBuf); ++i) {
    const Event& e = st.synced[i];
    int w = std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos, "%d\t%d\t%u\t%s\n",
                          e.ymd, static_cast<int>(e.hhmm), static_cast<unsigned>(e.repeat), e.title);
    if (w > 0) pos += static_cast<size_t>(w);
  }
  fs_write("synced_events.txt", gIoBuf, static_cast<int32_t>(pos));
}

inline void saveTasks(const Store& st) {
  size_t pos = 0;
  for (int i = 0; i < st.taskCount && pos + 96 < sizeof(gIoBuf); ++i) {
    const Task& t = st.tasks[i];
    int w = std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos, "%u\t%u\t%u\t%d\t%s\n",
                          static_cast<unsigned>(t.listIdx), static_cast<unsigned>(t.done),
                          static_cast<unsigned>(t.star), t.dueYmd, t.title);
    if (w > 0) pos += static_cast<size_t>(w);
  }
  fs_write("tasks.txt", gIoBuf, static_cast<int32_t>(pos));
}

inline void saveFeeds(const Store& st) {
  size_t pos = 0;
  for (int i = 0; i < st.feedCount && pos + 260 < sizeof(gIoBuf); ++i) {
    int w = std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos, "%s\t%s\n", st.feeds[i].name, st.feeds[i].url);
    if (w > 0) pos += static_cast<size_t>(w);
  }
  fs_write("feeds.txt", gIoBuf, static_cast<int32_t>(pos));
}

inline void loadEventFile(const char* fname, Event* arr, int& count, int maxCount, bool isSynced) {
  count = 0;
  int32_t n = fs_read(fname, gIoBuf, static_cast<int32_t>(sizeof(gIoBuf) - 1));
  if (n <= 0) return;
  gIoBuf[n] = '\0';
  char* p = gIoBuf;
  while (*p && count < maxCount) {
    char* nl = std::strchr(p, '\n');
    if (nl) *nl = '\0';
    trimCrLf(p);
    if (p[0] && p[0] != '#') {
      char* t1 = std::strchr(p, '\t');
      char* t2 = t1 ? std::strchr(t1 + 1, '\t') : nullptr;
      char* t3 = t2 ? std::strchr(t2 + 1, '\t') : nullptr;
      if (t1 && t2 && t3) {
        Event& e = arr[count++];
        e = Event{};
        e.ymd = std::atoi(p);
        e.hhmm = static_cast<int16_t>(std::atoi(t1 + 1));
        e.repeat = static_cast<uint8_t>(std::atoi(t2 + 1));
        e.isSynced = isSynced ? 1 : 0;
        std::snprintf(e.title, sizeof(e.title), "%s", t3 + 1);
      }
    }
    if (!nl) break;
    p = nl + 1;
  }
}

inline void loadAll(Store& st) {
  loadEventFile("events.txt", st.events, st.eventCount, kMaxEvents, false);
  loadEventFile("synced_events.txt", st.synced, st.syncedCount, kMaxSynced, true);

  st.taskCount = 0;
  int32_t tn = fs_read("tasks.txt", gIoBuf, static_cast<int32_t>(sizeof(gIoBuf) - 1));
  if (tn > 0) {
    gIoBuf[tn] = '\0';
    char* p = gIoBuf;
    while (*p && st.taskCount < kMaxTasks) {
      char* nl = std::strchr(p, '\n');
      if (nl) *nl = '\0';
      trimCrLf(p);
      if (p[0] && p[0] != '#') {
        char* t1 = std::strchr(p, '\t');
        char* t2 = t1 ? std::strchr(t1 + 1, '\t') : nullptr;
        char* t3 = t2 ? std::strchr(t2 + 1, '\t') : nullptr;
        char* t4 = t3 ? std::strchr(t3 + 1, '\t') : nullptr;
        if (t1 && t2 && t3 && t4) {
          Task& tk = st.tasks[st.taskCount++];
          tk = Task{};
          tk.listIdx = static_cast<uint8_t>(std::atoi(p) % kMaxLists);
          tk.done = static_cast<uint8_t>(std::atoi(t1 + 1) ? 1 : 0);
          tk.star = static_cast<uint8_t>(std::atoi(t2 + 1) ? 1 : 0);
          tk.dueYmd = std::atoi(t3 + 1);
          std::snprintf(tk.title, sizeof(tk.title), "%s", t4 + 1);
        }
      }
      if (!nl) break;
      p = nl + 1;
    }
  }

  st.feedCount = 0;
  int32_t fn = fs_read("feeds.txt", gIoBuf, static_cast<int32_t>(sizeof(gIoBuf) - 1));
  if (fn > 0) {
    gIoBuf[fn] = '\0';
    char* p = gIoBuf;
    while (*p && st.feedCount < kMaxFeeds) {
      char* nl = std::strchr(p, '\n');
      if (nl) *nl = '\0';
      trimCrLf(p);
      if (p[0] && p[0] != '#') {
        char* tab = std::strchr(p, '\t');
        Feed& fd = st.feeds[st.feedCount++];
        fd = Feed{};
        if (tab) {
          *tab = '\0';
          std::snprintf(fd.name, sizeof(fd.name), "%s", p);
          std::snprintf(fd.url, sizeof(fd.url), "%s", tab + 1);
        } else {
          std::snprintf(fd.name, sizeof(fd.name), "FEED %d", st.feedCount);
          std::snprintf(fd.url, sizeof(fd.url), "%s", p);
        }
      }
      if (!nl) break;
      p = nl + 1;
    }
  }
}

// ---------------------------------------------------------------------------
// RFC 5545 .ics Parser (Google Calendar & Apple iCloud private feeds)
// ---------------------------------------------------------------------------

inline int parseIcsIntoSynced(Store& st, const char* filename, uint8_t feedIdx, int32_t minYmd, int32_t maxYmd) {
  int32_t n = fs_read(filename, gIoBuf, static_cast<int32_t>(sizeof(gIoBuf) - 1));
  if (n <= 0) return 0;
  gIoBuf[n] = '\0';

  bool inEvent = false;
  int32_t curYmd = 0;
  int16_t curHhmm = -1;
  char curTitle[56] = {};
  int added = 0;

  char* p = gIoBuf;
  while (*p && st.syncedCount < kMaxSynced) {
    char* nl = std::strchr(p, '\n');
    if (nl) *nl = '\0';
    trimCrLf(p);

    if (std::strcmp(p, "BEGIN:VEVENT") == 0) {
      inEvent = true;
      curYmd = 0;
      curHhmm = -1;
      curTitle[0] = '\0';
    } else if (std::strcmp(p, "END:VEVENT") == 0) {
      if (inEvent && curYmd >= minYmd && curYmd <= maxYmd && curTitle[0] && st.syncedCount < kMaxSynced) {
        Event& e = st.synced[st.syncedCount++];
        e = Event{};
        e.ymd = curYmd;
        e.hhmm = curHhmm;
        e.repeat = feedIdx;
        e.isSynced = 1;
        std::snprintf(e.title, sizeof(e.title), "%s", curTitle);
        ++added;
      }
      inEvent = false;
    } else if (inEvent) {
      if (std::strncmp(p, "DTSTART", 7) == 0) {
        const char* col = std::strchr(p, ':');
        if (col && std::strlen(col + 1) >= 8) {
          const char* d = col + 1;
          int y = (d[0] - '0') * 1000 + (d[1] - '0') * 100 + (d[2] - '0') * 10 + (d[3] - '0');
          int m = (d[4] - '0') * 10 + (d[5] - '0');
          int dy = (d[6] - '0') * 10 + (d[7] - '0');
          if (y >= 1970 && y <= 2100 && m >= 1 && m <= 12 && dy >= 1 && dy <= 31) {
            curYmd = makeYmd(y, m, dy);
          }
          if (d[8] == 'T' && std::strlen(d) >= 13) {
            int hh = (d[9] - '0') * 10 + (d[10] - '0');
            int mm = (d[11] - '0') * 10 + (d[12] - '0');
            if (hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59) {
              curHhmm = static_cast<int16_t>(hh * 100 + mm);
            }
          }
        }
      } else if (std::strncmp(p, "SUMMARY", 7) == 0) {
        const char* col = std::strchr(p, ':');
        if (col) {
          // Unescape \, \; \n
          int oi = 0;
          for (const char* s = col + 1; *s && oi + 1 < static_cast<int>(sizeof(curTitle)); ++s) {
            if (*s == '\\' && s[1]) {
              ++s;
              curTitle[oi++] = (*s == 'n' || *s == 'N') ? ' ' : *s;
            } else {
              curTitle[oi++] = *s;
            }
          }
          curTitle[oi] = '\0';
        }
      }
    }

    if (!nl) break;
    p = nl + 1;
  }
  return added;
}

inline bool exportLocalIcs(const Store& st) {
  size_t pos = 0;
  pos += static_cast<size_t>(std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos,
                                           "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//XSlate//Daybook//EN\r\n"));
  for (int i = 0; i < st.eventCount && pos + 200 < sizeof(gIoBuf); ++i) {
    const Event& e = st.events[i];
    if (e.hhmm < 0) {
      pos += static_cast<size_t>(std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos,
                                               "BEGIN:VEVENT\r\nDTSTART;VALUE=DATE:%08d\r\nSUMMARY:%s\r\nEND:VEVENT\r\n",
                                               e.ymd, e.title));
    } else {
      pos += static_cast<size_t>(std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos,
                                               "BEGIN:VEVENT\r\nDTSTART:%08dT%04d00\r\nSUMMARY:%s\r\nEND:VEVENT\r\n",
                                               e.ymd, static_cast<int>(e.hhmm), e.title));
    }
  }
  pos += static_cast<size_t>(std::snprintf(gIoBuf + pos, sizeof(gIoBuf) - pos, "END:VCALENDAR\r\n"));
  return fs_write("daybook.ics", gIoBuf, static_cast<int32_t>(pos)) != 0;
}

}  // namespace db
