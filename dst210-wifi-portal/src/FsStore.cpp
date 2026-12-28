#include "FsStore.h"
#include "StateCache.h"
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <time.h>

namespace FsStore {

static bool     s_ready = false;
static bool     s_logging = false;
static uint32_t s_intervalMs = 1000;
static uint32_t s_lastSampleMs = 0;
static uint32_t s_logRows = 0;
static uint32_t s_flushCnt = 0;
static String   s_activePath;
static File     s_logFile;
static uint32_t s_seq = 1;

static String sanitizeName(const char* raw, const char* ext) {
  String out;
  if (raw) {
    for (size_t i = 0; raw[i] && out.length() < 20; i++) {
      char c = raw[i];
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '-') {
        out += c;
      } else if (c == ' ') {
        out += '_';
      }
    }
  }
  if (out.isEmpty()) out = String("item_") + String(s_seq++);
  if (ext && !out.endsWith(ext)) out += ext;
  return out;
}

bool isSafePath(const String& path) {
  if (path.isEmpty() || path.length() > 64) return false;
  if (path.indexOf("..") >= 0 || path.indexOf('\\') >= 0) return false;
  bool okPrefix = path.startsWith("/logs/") || path.startsWith("/caps/") || path.startsWith("/reps/");
  if (!okPrefix) return false;
  for (size_t i = 0; i < path.length(); i++) {
    char c = path[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/';
    if (!ok) return false;
  }
  return true;
}

static void ensureDir(const char* d) {
  if (!LittleFS.exists(d)) LittleFS.mkdir(d);
}

static uint32_t nextSeq() {
  uint32_t maxN = s_seq;
  const char* dirs[] = { "/logs", "/caps", "/reps" };
  for (const char* dn : dirs) {
    File root = LittleFS.open(dn);
    if (!root || !root.isDirectory()) continue;
    File f = root.openNextFile();
    while (f) {
      String nm = String(f.name());
      int us = nm.lastIndexOf('_');
      if (us >= 0) {
        uint32_t v = (uint32_t)nm.substring(us + 1).toInt();
        if (v >= maxN) maxN = v + 1;
      }
      f = root.openNextFile();
    }
  }
  s_seq = maxN;
  return s_seq++;
}

static void pruneIfFull() {
  if (!s_ready) return;
  size_t tot = LittleFS.totalBytes();
  if (tot == 0) return;
  for (int guard = 0; guard < 10 && LittleFS.usedBytes() * 100 / tot > 85; guard++) {
    String oldest;
    File root = LittleFS.open("/logs");
    if (!root || !root.isDirectory()) break;
    File f = root.openNextFile();
    while (f) {
      String p = String(f.path());
      if (p != s_activePath && (oldest.isEmpty() || p < oldest)) oldest = p;
      f = root.openNextFile();
    }
    if (oldest.isEmpty()) break;
    LittleFS.remove(oldest);
  }
}

static void countFiles(uint16_t& nLogs, uint16_t& nCaps, uint16_t& nReps) {
  nLogs = nCaps = nReps = 0;
  if (!s_ready) return;
  auto cnt = [](const char* dn) -> uint16_t {
    uint16_t c = 0;
    File d = LittleFS.open(dn);
    if (!d || !d.isDirectory()) return 0;
    File f = d.openNextFile();
    while (f) { if (!f.isDirectory()) c++; f = d.openNextFile(); }
    return c;
  };
  nLogs = cnt("/logs");
  nCaps = cnt("/caps");
  nReps = cnt("/reps");
}

bool begin() {
  // Mount the unused 1.375 MB 'spiffs' partition as LittleFS (no partition change!)
  s_ready = LittleFS.begin(true, "/littlefs", 10, "spiffs");
  if (!s_ready) {
    Serial.println("[FS] LittleFS mount FAILED");
    return false;
  }
  ensureDir("/logs");
  ensureDir("/caps");
  ensureDir("/reps");
  nextSeq();
  Serial.printf("[FS] LittleFS ready: %u / %u B used (%.1f KB free)\n",
                (unsigned)LittleFS.usedBytes(), (unsigned)LittleFS.totalBytes(),
                (LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024.0f);
  return true;
}

bool ready() { return s_ready; }
size_t totalBytes() { return s_ready ? LittleFS.totalBytes() : 0; }
size_t usedBytes()  { return s_ready ? LittleFS.usedBytes()  : 0; }
bool isLogging()    { return s_logging; }
uint32_t logRows()  { return s_logRows; }
uint32_t intervalMs() { return s_intervalMs; }
const String& activeLogPath() { return s_activePath; }

bool startLog(uint32_t intervalMs) {
  if (!s_ready) return false;
  if (intervalMs < 500) intervalMs = 500;
  if (intervalMs > 60000) intervalMs = 60000;
  s_intervalMs = intervalMs;
  if (s_logging) stopLog();
  pruneIfFull();

  uint32_t id = nextSeq();
  char buf[32];
  snprintf(buf, sizeof(buf), "/logs/log_%04lu.csv", (unsigned long)id);
  s_activePath = buf;
  s_logFile = LittleFS.open(s_activePath, FILE_WRITE);
  if (!s_logFile) {
    s_activePath = "";
    return false;
  }
  s_logFile.println("# REAMAX DST-210 Offline Log");
  s_logFile.println("uptime_ms,value,unit,ac_dc");
  s_logFile.flush();
  s_logging = true;
  s_logRows = 0;
  s_flushCnt = 0;
  s_lastSampleMs = 0;
  return true;
}

void stopLog() {
  if (!s_logging) return;
  if (s_logFile) { s_logFile.flush(); s_logFile.close(); }
  s_logging = false;
}

void poll() {
  if (!s_ready || !s_logging || !s_logFile) return;
  uint32_t now = millis();
  if (s_lastSampleMs && (now - s_lastSampleMs) < s_intervalMs) return;
  if (!StateCache::dstOnline()) return;
  double v = StateCache::lastDmmValue();
  if (isnan(v) || !isfinite(v)) return;
  s_lastSampleMs = now ? now : 1;

  char row[96];
  snprintf(row, sizeof(row), "%lu,%.5f,%s,%s",
           (unsigned long)now, v,
           StateCache::lastDmmUnit().c_str(),
           StateCache::lastDmmAc().c_str());
  s_logFile.println(row);
  s_logRows++;
  if (++s_flushCnt >= 5) { s_logFile.flush(); s_flushCnt = 0; }
  if (LittleFS.usedBytes() * 100 / max((size_t)1, LittleFS.totalBytes()) > 92) {
    stopLog();
  }
}

String saveSnapshot() {
  if (!s_ready) return "";
  pruneIfFull();
  uint32_t id = nextSeq();
  char buf[32];
  snprintf(buf, sizeof(buf), "/reps/snap_%04lu.json", (unsigned long)id);
  JsonDocument doc;
  doc["kind"] = "snapshot";
  doc["uptimeMs"] = millis();
  doc["app"] = StateCache::lastApp();
  double v = StateCache::lastDmmValue();
  if (isfinite(v)) doc["dmmVal"] = v;
  doc["dmmUnit"] = StateCache::lastDmmUnit();
  doc["dmmAc"] = StateCache::lastDmmAc();
  doc["scopeVrmsMv"] = StateCache::lastScopeVrmsMv();
  doc["scopeDutyPm"] = StateCache::lastScopeDutyPm();
  if (StateCache::hasDs18b20()) doc["extTempC"] = StateCache::ds18b20Raw() / 16.0;
  File f = LittleFS.open(buf, FILE_WRITE);
  if (!f) return "";
  serializeJson(doc, f);
  f.close();
  return String(buf);
}

bool saveFile(const char* dir, const char* rawName, const String& content, String& outPath, String& outErr) {
  if (!s_ready) { outErr = "FS not ready"; return false; }
  if (strcmp(dir, "caps") != 0 && strcmp(dir, "reps") != 0) { outErr = "bad dir"; return false; }
  if (content.length() == 0 || content.length() > 16384) { outErr = "invalid size (max 16KB)"; return false; }
  pruneIfFull();
  if (LittleFS.totalBytes() - LittleFS.usedBytes() < content.length() + 4096) {
    outErr = "flash almost full";
    return false;
  }
  String fn = sanitizeName(rawName, ".json");
  outPath = String("/") + dir + "/" + fn;
  File f = LittleFS.open(outPath, FILE_WRITE);
  if (!f) { outErr = "open failed"; return false; }
  size_t w = f.print(content);
  f.close();
  if (w != content.length()) { outErr = "short write"; return false; }
  return true;
}

bool deleteFile(const String& path) {
  if (!s_ready || !isSafePath(path)) return false;
  if (path == s_activePath && s_logging) stopLog();
  return LittleFS.remove(path);
}

String infoJson() {
  uint16_t nl = 0, nc = 0, nr = 0;
  countFiles(nl, nc, nr);
  size_t tot = totalBytes(), used = usedBytes();
  JsonDocument doc;
  doc["ok"] = s_ready;
  doc["totalBytes"] = (uint32_t)tot;
  doc["usedBytes"] = (uint32_t)used;
  doc["freeBytes"] = (uint32_t)(tot > used ? tot - used : 0);
  doc["logging"] = s_logging;
  doc["logFile"] = s_activePath;
  doc["logRows"] = s_logRows;
  doc["intervalMs"] = s_intervalMs;
  JsonObject c = doc["counts"].to<JsonObject>();
  c["logs"] = nl; c["caps"] = nc; c["reps"] = nr;
  String out;
  serializeJson(doc, out);
  return out;
}

String listJson(const String& dirFilter) {
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  if (!s_ready) { String o; serializeJson(doc, o); return o; }
  const char* dirs[3] = { "/logs", "/caps", "/reps" };
  for (const char* dn : dirs) {
    String tag = String(dn + 1);
    if (dirFilter.length() && dirFilter != "all" && dirFilter != tag) continue;
    File d = LittleFS.open(dn);
    if (!d || !d.isDirectory()) continue;
    File f = d.openNextFile();
    while (f && arr.size() < 60) {
      if (!f.isDirectory()) {
        JsonObject o = arr.add<JsonObject>();
        o["path"] = String(f.path());
        o["name"] = String(f.name());
        o["dir"] = tag;
        o["size"] = (uint32_t)f.size();
      }
      f = d.openNextFile();
    }
  }
  String out;
  serializeJson(doc, out);
  return out;
}

String dstListJson(uint8_t offset) {
  JsonDocument doc;
  doc["t"] = "fslist";
  size_t tot = totalBytes(), used = usedBytes();
  doc["freeKb"] = (uint32_t)((tot > used ? tot - used : 0) / 1024);
  doc["rec"] = s_logging ? 1 : 0;
  doc["rows"] = s_logRows;
  String items;
  uint8_t seen = 0, added = 0;
  const char* dirs[3] = { "/logs", "/caps", "/reps" };
  if (s_ready) {
    for (const char* dn : dirs) {
      File d = LittleFS.open(dn);
      if (!d || !d.isDirectory()) continue;
      File f = d.openNextFile();
      while (f) {
        if (!f.isDirectory()) {
          if (seen >= offset && added < 8) {
            String p = String(f.path());
            if (!p.startsWith("/")) p = String(dn) + "/" + p;
            p.replace("//", "/");
            if (items.length() + p.length() + 1 < 244) {
              if (added) items += ',';
              items += p;
              added++;
            }
          }
          seen++;
        }
        f = d.openNextFile();
      }
    }
  }
  doc["off"] = offset;
  doc["total"] = seen;
  doc["n"] = added;
  doc["d"] = items;
  String out;
  serializeJson(doc, out);
  return out;
}

static void pushCleanLine(String lines[], uint16_t& n, uint16_t maxN, String s) {
  if (n >= maxN) return;
  s.replace("\"", "'");
  s.replace("\\", "/");
  s.replace("\r", "");
  s.replace("\n", " ");
  if (s.length() > 44) s = s.substring(0, 41) + "...";
  lines[n++] = s;
}

static void flattenJsonObj(JsonObject obj, const String& prefix, String lines[], uint16_t& n, uint16_t maxN) {
  for (JsonPair kv : obj) {
    if (n >= maxN) return;
    const char* key = kv.key().c_str();
    JsonVariant v = kv.value();
    // Skip giant raw waveform arrays so DST-210 shows clean readable metadata
    if (v.is<JsonArray>()) {
      JsonArray arr = v.as<JsonArray>();
      if (strcmp(key, "s") == 0 || strcmp(key, "wave") == 0 || strcmp(key, "samples") == 0 || arr.size() > 6) {
        pushCleanLine(lines, n, maxN, prefix + key + ": [" + String(arr.size()) + " pts]");
      } else {
        String s = prefix + key + ": [";
        bool first = true;
        for (JsonVariant e : arr) {
          if (!first) s += ",";
          first = false;
          s += e.as<String>();
        }
        s += "]";
        pushCleanLine(lines, n, maxN, s);
      }
      continue;
    }
    if (v.is<JsonObject>()) {
      String np = prefix.length() ? (prefix + key + ".") : (String(key) + ".");
      if (np.length() < 16) flattenJsonObj(v.as<JsonObject>(), np, lines, n, maxN);
      continue;
    }
    String val;
    if (v.isNull()) val = "null";
    else if (v.is<bool>()) val = v.as<bool>() ? "true" : "false";
    else if (v.is<const char*>()) val = v.as<const char*>();
    else if (v.is<float>() || v.is<double>()) {
      double dv = v.as<double>();
      if (dv == (long)dv && fabs(dv) < 1e9) val = String((long)dv);
      else val = String(dv, 3);
    } else {
      val = v.as<String>();
    }
    pushCleanLine(lines, n, maxN, prefix + key + ": " + val);
  }
}

String dstViewJson(const String& rawPath, uint16_t lineOff) {
  String path = rawPath;
  path.trim();
  path.replace("//", "/");
  JsonDocument doc;
  doc["t"] = "fsview";
  doc["name"] = path;
  if (!s_ready || !isSafePath(path) || !LittleFS.exists(path)) {
    // Fallback: match by basename across /logs, /caps, /reps if path was truncated or prefixed
    String found;
    int sl = path.lastIndexOf('/');
    String base = sl >= 0 ? path.substring(sl + 1) : path;
    if (s_ready && base.length() >= 3) {
      const char* dirs[3] = { "/logs", "/caps", "/reps" };
      for (const char* dn : dirs) {
        File d = LittleFS.open(dn);
        if (!d || !d.isDirectory()) continue;
        File f = d.openNextFile();
        while (f) {
          String nm = String(f.name());
          if (!f.isDirectory() && (nm == base || nm.startsWith(base))) {
            found = String(f.path());
            if (!found.startsWith("/")) found = String(dn) + "/" + found;
            found.replace("//", "/");
            break;
          }
          f = d.openNextFile();
        }
        if (found.length()) break;
      }
    }
    if (found.length() && LittleFS.exists(found)) {
      path = found;
      doc["name"] = path;
    } else {
      doc["ok"] = 0;
      doc["kind"] = "txt";
      doc["off"] = 0;
      doc["total"] = 1;
      doc["d"] = String("Not found: ") + path;
      String o; serializeJson(doc, o); return o;
    }
  }
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    doc["ok"] = 0;
    doc["kind"] = "txt";
    doc["off"] = 0;
    doc["total"] = 1;
    doc["d"] = "Open failed";
    String o; serializeJson(doc, o); return o;
  }
  size_t sz = f.size();
  doc["ok"] = 1;
  doc["sz"] = (uint32_t)sz;

  static const uint16_t MAX_LINES = 32;
  String lines[MAX_LINES];
  uint16_t nLines = 0;
  String kind = "json";

  if (path.endsWith(".csv")) {
    kind = "csv";
    // Count lines cleanly and capture last MAX_LINES non-comment rows
    String ring[MAX_LINES];
    uint16_t total = 0;
    while (f.available()) {
      String ln = f.readStringUntil('\n');
      ln.trim();
      if (ln.isEmpty() || ln.startsWith("#")) continue;
      ring[total % MAX_LINES] = ln;
      total++;
    }
    uint16_t keep = total > MAX_LINES ? MAX_LINES : total;
    uint16_t startIdx = total > MAX_LINES ? (total - MAX_LINES) : 0;
    for (uint16_t i = 0; i < keep; i++) {
      pushCleanLine(lines, nLines, MAX_LINES, ring[(startIdx + i) % MAX_LINES]);
    }
  } else {
    JsonDocument jd;
    DeserializationError err = deserializeJson(jd, f);
    if (err == DeserializationError::Ok && jd.is<JsonObject>()) {
      JsonObject obj = jd.as<JsonObject>();
      const char* kStr = obj["kind"] | "";
      if (strcmp(kStr, "snapshot") == 0) kind = "snap";
      else if (strcmp(kStr, "scope_cap") == 0 || path.startsWith("/caps/")) kind = "cap";
      else kind = "json";
      flattenJsonObj(obj, "", lines, nLines, MAX_LINES);
    } else {
      kind = "txt";
      f.seek(0);
      while (f.available() && nLines < MAX_LINES) {
        String ln = f.readStringUntil('\n');
        ln.trim();
        if (!ln.isEmpty()) pushCleanLine(lines, nLines, MAX_LINES, ln);
      }
    }
  }
  f.close();

  if (nLines == 0) pushCleanLine(lines, nLines, MAX_LINES, "(empty file)");
  uint16_t off = lineOff;
  if (off == 0xFFFF) off = (nLines > 7) ? (nLines - 7) : 0;
  if (off >= nLines) off = (nLines > 1) ? (nLines - 1) : 0;

  // Build escaped slice strictly <= 225 raw chars so DST-210 Link::field(240) never truncates!
  String body;
  uint16_t escLen = 0;
  uint16_t shown = 0;
  for (uint16_t i = off; i < nLines && shown < 8; i++) {
    uint16_t addLen = (uint16_t)lines[i].length() + (shown ? 2u : 0u);  // '\\n' costs 2 chars in JSON
    if (shown > 0 && escLen + addLen > 224) break;
    if (shown) { body += '\n'; escLen += 2; }
    if (escLen + lines[i].length() > 224) {
      uint16_t rem = 224 > escLen ? (uint16_t)(224 - escLen) : 0;
      body += lines[i].substring(0, rem);
      shown++;
      break;
    }
    body += lines[i];
    escLen += (uint16_t)lines[i].length();
    shown++;
  }

  doc["kind"] = kind;
  doc["off"] = off;
  doc["total"] = nLines;
  doc["d"] = body;
  String out;
  serializeJson(doc, out);
  return out;
}

}  // namespace FsStore
