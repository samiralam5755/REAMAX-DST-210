#include "StateCache.h"
#include "config.h"
#include <ArduinoJson.h>
#include <math.h>
#include <string.h>

namespace StateCache {

static String s_hello, s_state, s_theme, s_insp, s_capture, s_gen, s_meterJson;
static String s_dstFw, s_lastApp, s_dmmUnit, s_dmmAc;
static bool s_hasTick = false, s_dstWifi = true, s_hasDs = false;
static uint32_t s_lastRxMs = 0, s_dsMs = 0;
static double s_dmmVal = NAN;
static int32_t s_scopeVpp = 0, s_scopeVrms = 0;
static uint16_t s_scopeDuty = 0;
static int16_t s_dsRaw = 0;

static bool hasType(const char* line, const char* type) {
  char pat[28];
  snprintf(pat, sizeof(pat), "\"t\":\"%s\"", type);
  return strstr(line, pat) != nullptr;
}

void ingest(const char* line) {
  if (!line || line[0] != '{') return;
  s_lastRxMs = millis() ? millis() : 1;

  // Fast path: never parse screen/wave/bytes lines
  if (hasType(line, "screen") || hasType(line, "bytes")) return;
  if (hasType(line, "wave")) {
    // Capture optional scope summary if present
    return;
  }

  if (hasType(line, "meter")) {
    if (strstr(line, "\"num\":true") != nullptr) {
      s_meterJson = line;
      JsonDocument doc;
      if (deserializeJson(doc, line) == DeserializationError::Ok) {
        int32_t cnt = doc["count"] | 0;
        int dp = doc["dp"] | 0;
        s_dmmVal = (double)cnt / pow(10.0, dp);
        s_dmmUnit = doc["unit"] | "";
        s_dmmAc = doc["ac"] | "";
      }
    }
    return;
  }
  if (hasType(line, "hello")) {
    s_hello = line;
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      const char* fw = doc["fw"] | "";
      if (fw[0]) s_dstFw = fw;
    }
    return;
  }
  if (hasType(line, "state")) {
    s_state = line;
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      const char* v = doc["view"] | "";
      s_lastApp = (v && strcmp(v, "scope") == 0) ? "scope" : (doc["app"] | "");
    }
    return;
  }
  if (hasType(line, "theme")) { s_theme = line; return; }
  if (hasType(line, "insp"))  { s_insp = line; return; }
  if (hasType(line, "gen"))   { s_gen = line; return; }
  if (hasType(line, "capture")) {
    s_capture = line;
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      if (!doc["vrms"].isNull()) s_scopeVrms = doc["vrms"].as<int32_t>();
      if (!doc["dutyPm"].isNull()) s_scopeDuty = (uint16_t)doc["dutyPm"].as<int>();
    }
    return;
  }
  if (hasType(line, "tick")) {
    s_hasTick = true;
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      if (!doc["wifi"].isNull()) s_dstWifi = doc["wifi"].as<int>() != 0;
    }
  }
}

void replay(const std::function<void(const String&)>& sendFn) {
  if (s_hello.length())   sendFn(s_hello);
  if (s_state.length())   sendFn(s_state);
  if (s_theme.length())   sendFn(s_theme);
  if (s_insp.length())    sendFn(s_insp);
  if (s_gen.length())     sendFn(s_gen);
  if (s_capture.length()) sendFn(s_capture);
  if (s_meterJson.length()) sendFn(s_meterJson);
}

bool dstOnline() { return s_lastRxMs != 0 && (millis() - s_lastRxMs) < DST_TICK_TIMEOUT_MS; }
bool dstWifiOn() { return s_dstWifi; }
bool hasDstTick() { return s_hasTick; }
const String& dstFw() { return s_dstFw; }
const String& lastApp() { return s_lastApp; }
const String& lastMeterJson() { return s_meterJson; }
double lastDmmValue() { return s_dmmVal; }
const String& lastDmmUnit() { return s_dmmUnit; }
const String& lastDmmAc() { return s_dmmAc; }
int32_t lastScopeVppMv() { return s_scopeVpp; }
int32_t lastScopeVrmsMv() { return s_scopeVrms; }
uint16_t lastScopeDutyPm() { return s_scopeDuty; }
bool hasDs18b20() { return s_hasDs && (millis() - s_dsMs) < 15000UL; }
int16_t ds18b20Raw() { return s_dsRaw; }
void setDs18b20(int16_t raw) { s_dsRaw = raw; s_hasDs = true; s_dsMs = millis(); }
uint32_t lastRxMs() { return s_lastRxMs; }

}  // namespace StateCache
