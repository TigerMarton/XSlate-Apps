#include "lichess_json.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace cs {
namespace {

const char* skipWs(const char* p) {
  while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
  return p;
}

const char* skipString(const char* p) {
  if (!p || *p != '"') return p;
  ++p;
  while (*p && *p != '"') {
    if (*p == '\\' && p[1]) ++p;
    ++p;
  }
  return *p == '"' ? p + 1 : p;
}

const char* readString(const char* p, char* out, size_t cap) {
  if (!p || *p != '"') return nullptr;
  ++p;
  size_t n = 0;
  while (*p && *p != '"') {
    char c = *p++;
    if (c == '\\' && *p) {
      char e = *p++;
      if (e == 'n') c = '\n';
      else if (e == 'r') c = '\r';
      else if (e == 't') c = '\t';
      else c = e;
    }
    if (out && n + 1 < cap) out[n++] = c;
  }
  if (out && cap > 0) out[n] = '\0';
  return *p == '"' ? p + 1 : p;
}

const char* skipValue(const char* p) {
  p = skipWs(p);
  if (!p || !*p) return p;
  if (*p == '"') return skipString(p);
  if (*p == '{' || *p == '[') {
    char open = *p;
    char close = (open == '{') ? '}' : ']';
    int depth = 1;
    ++p;
    while (*p && depth > 0) {
      if (*p == '"') {
        p = skipString(p);
        continue;
      }
      if (*p == open) ++depth;
      else if (*p == close) --depth;
      ++p;
    }
    return p;
  }
  while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') ++p;
  return p;
}

// Find a key inside the JSON object starting at `obj` (which must point to '{').
// Returns pointer right after ':' (whitespace skipped), or nullptr if absent.
const char* findObjectKey(const char* obj, const char* key) {
  obj = skipWs(obj);
  if (!obj || *obj != '{') return nullptr;
  const char* p = obj + 1;
  while (*p) {
    p = skipWs(p);
    if (!*p || *p == '}') return nullptr;
    if (*p != '"') return nullptr;
    char k[48] = {};
    p = readString(p, k, sizeof(k));
    p = skipWs(p);
    if (!p || *p != ':') return nullptr;
    p = skipWs(p + 1);
    if (std::strcmp(k, key) == 0) return p;
    p = skipValue(p);
    p = skipWs(p);
    if (*p == ',') ++p;
  }
  return nullptr;
}

bool readStrField(const char* obj, const char* key, char* out, size_t cap) {
  const char* v = findObjectKey(obj, key);
  if (!v || *v != '"') return false;
  readString(v, out, cap);
  return true;
}

bool readIntField(const char* obj, const char* key, int64_t& outVal) {
  const char* v = findObjectKey(obj, key);
  if (!v) return false;
  if (*v == '-' || std::isdigit(static_cast<unsigned char>(*v))) {
    outVal = std::strtoll(v, nullptr, 10);
    return true;
  }
  return false;
}

bool readBoolField(const char* obj, const char* key, bool& outVal) {
  const char* v = findObjectKey(obj, key);
  if (!v) return false;
  if (std::strncmp(v, "true", 4) == 0) {
    outVal = true;
    return true;
  }
  if (std::strncmp(v, "false", 5) == 0) {
    outVal = false;
    return true;
  }
  return false;
}

}  // namespace

bool parseLichessAccount(const char* json, char outUser[32]) {
  if (!json || !outUser) return false;
  outUser[0] = '\0';
  return readStrField(json, "username", outUser, 32) && outUser[0] != '\0';
}

int parseLichessPlaying(const char* json, LichessGame* out, int maxOut) {
  if (!json || !out || maxOut <= 0) return 0;
  const char* arr = findObjectKey(json, "nowPlaying");
  if (!arr || *arr != '[') return 0;
  const char* p = arr + 1;
  int count = 0;
  while (*p && count < maxOut) {
    p = skipWs(p);
    if (!*p || *p == ']') break;
    if (*p != '{') {
      p = skipValue(p);
    } else {
      LichessGame g{};
      readStrField(p, "gameId", g.gameId, sizeof(g.gameId));
      if (!g.gameId[0]) readStrField(p, "id", g.gameId, sizeof(g.gameId));
      readStrField(p, "fen", g.fen, sizeof(g.fen));
      readStrField(p, "lastMove", g.lastMove, sizeof(g.lastMove));
      readBoolField(p, "isMyTurn", g.myTurn);
      char color[16] = {};
      if (readStrField(p, "color", color, sizeof(color))) {
        g.playWhite = (std::strcmp(color, "black") != 0);
      }
      int64_t secs = 0;
      if (readIntField(p, "secondsLeft", secs)) g.secondsLeft = static_cast<int32_t>(secs);
      const char* opp = findObjectKey(p, "opponent");
      if (opp && *opp == '{') {
        readStrField(opp, "username", g.opponent, sizeof(g.opponent));
        int64_t r = 0;
        if (readIntField(opp, "rating", r) && r > 0) g.opponentRating = static_cast<uint16_t>(r);
      }
      if (g.gameId[0] && g.fen[0]) out[count++] = g;
      p = skipValue(p);
    }
    p = skipWs(p);
    if (*p == ',') ++p;
  }
  return count;
}

int parseLichessChallenges(const char* json, LichessChallenge* out, int maxOut) {
  if (!json || !out || maxOut <= 0) return 0;
  const char* arr = findObjectKey(json, "in");
  if (!arr || *arr != '[') return 0;
  const char* p = arr + 1;
  int count = 0;
  while (*p && count < maxOut) {
    p = skipWs(p);
    if (!*p || *p == ']') break;
    if (*p != '{') {
      p = skipValue(p);
    } else {
      LichessChallenge c{};
      readStrField(p, "id", c.id, sizeof(c.id));
      const char* ch = findObjectKey(p, "challenger");
      if (ch && *ch == '{') {
        readStrField(ch, "name", c.challenger, sizeof(c.challenger));
        int64_t r = 0;
        if (readIntField(ch, "rating", r) && r > 0) c.rating = static_cast<uint16_t>(r);
      }
      const char* tc = findObjectKey(p, "timeControl");
      if (tc && *tc == '{') {
        int64_t d = 0;
        if (readIntField(tc, "daysPerTurn", d) && d > 0) c.days = static_cast<uint8_t>(d);
      }
      if (c.id[0]) out[count++] = c;
      p = skipValue(p);
    }
    p = skipWs(p);
    if (*p == ',') ++p;
  }
  return count;
}

int parsePacksManifest(const char* json, PackManifestEntry* out, int maxOut) {
  if (!json || !out || maxOut <= 0) return 0;
  const char* arr = findObjectKey(json, "packs");
  if (!arr || *arr != '[') return 0;
  const char* p = arr + 1;
  int count = 0;
  while (*p && count < maxOut) {
    p = skipWs(p);
    if (!*p || *p == ']') break;
    if (*p != '{') {
      p = skipValue(p);
    } else {
      PackManifestEntry e{};
      readStrField(p, "id", e.id, sizeof(e.id));
      readStrField(p, "name", e.name, sizeof(e.name));
      readStrField(p, "filename", e.filename, sizeof(e.filename));
      readStrField(p, "sha256", e.sha256, sizeof(e.sha256));
      readStrField(p, "url", e.url, sizeof(e.url));
      readStrField(p, "version", e.version, sizeof(e.version));
      char kind[16] = {};
      if (readStrField(p, "kind", kind, sizeof(kind))) {
        e.isEngine = (std::strcmp(kind, "engine") == 0);
      }
      int64_t v = 0;
      if (readIntField(p, "size_bytes", v) && v > 0) e.sizeBytes = static_cast<uint32_t>(v);
      if (readIntField(p, "arena_kb", v) && v > 0) e.arenaKb = static_cast<uint16_t>(v);
      if (e.id[0] && e.filename[0] && e.url[0]) out[count++] = e;
      p = skipValue(p);
    }
    p = skipWs(p);
    if (*p == ',') ++p;
  }
  return count;
}

}  // namespace cs
