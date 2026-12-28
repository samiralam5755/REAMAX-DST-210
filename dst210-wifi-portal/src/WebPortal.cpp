#include "WebPortal.h"
#include "AuxTools.h"
#include "FsStore.h"
#include "BridgeConfig.h"
#include <LittleFS.h>
#include "NetServices.h"
#include "StateCache.h"
#include "UartBridge.h"
#include "config.h"
#include "portal_html.h"
#include "reamax_logo.h"
#include "sw_js.h"
#include "update_html.h"
#include "wifi_html.h"

#include <ArduinoJson.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Update.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <WiFi.h>

namespace WebPortal {

static WebServer s_http(HTTP_PORT);
static WebSocketsServer s_ws(WS_PORT);
static DNSServer s_dns;

static bool s_radioOn = false;
static bool s_servicesUp = false;
static bool s_dnsUp = false;
static bool s_mdnsUp = false;
static bool s_pendingReconfig = false;
static bool s_pendingReboot = false;
static uint32_t s_actionAtMs = 0;
static uint32_t s_staStartMs = 0;
static bool s_staTrying = false;

// ---- Batched real-time screen row relay (eliminates 240-frame WS stalls!) ----
static String s_scrBatch;
static uint32_t s_scrBatchMs = 0;

static void flushScreenBatch() {
  if (s_scrBatch.length() == 0) return;
  if (s_radioOn && s_ws.connectedClients() > 0) {
    s_ws.broadcastTXT(s_scrBatch.c_str(), s_scrBatch.length());
  }
  s_scrBatch = "";
}

// ---- Optional PIN Auth ----
static bool isAuthedHttp() {
  if (BridgeConfig::cfg.pin.isEmpty()) return true;
  String got = s_http.header("X-Portal-Pin");
  if (got.isEmpty() && s_http.hasArg("pin")) got = s_http.arg("pin");
  return got == BridgeConfig::cfg.pin;
}

static bool requireAuth() {
  if (isAuthedHttp()) return true;
  s_http.send(401, "application/json", "{\"ok\":false,\"err\":\"PIN required\",\"authRequired\":true}");
  return false;
}

static void sendGz(const uint8_t* data, uint32_t len, const char* mime) {
  s_http.sendHeader("Content-Encoding", "gzip");
  s_http.sendHeader("Cache-Control", "no-cache");
  s_http.send_P(200, mime, (const char*)data, len);
}

static void handleApiInfo() {
  bool authOk = isAuthedHttp();
  JsonDocument doc;
  doc["fw"] = PORTAL_FW_NAME " " PORTAL_FW_VERSION;
  doc["authRequired"] = !BridgeConfig::cfg.pin.isEmpty();
  doc["authed"] = authOk;
  doc["apSsid"] = BridgeConfig::cfg.apSsid;
  doc["apIp"] = s_radioOn ? WiFi.softAPIP().toString() : "";
  bool staOk = s_radioOn && WiFi.status() == WL_CONNECTED;
  doc["staSsid"] = BridgeConfig::cfg.staSsid;
  doc["staIp"] = staOk ? WiFi.localIP().toString() : "";
  doc["rssi"] = staOk ? WiFi.RSSI() : 0;
  doc["host"] = BridgeConfig::cfg.host;
  doc["radioMode"] = BridgeConfig::cfg.radioFollow ? "follow" : "always";
  doc["radioOn"] = s_radioOn;
  doc["dstOnline"] = StateCache::dstOnline();
  doc["dstWifi"] = StateCache::dstWifiOn();
  doc["dstFw"] = StateCache::dstFw();
  doc["wsClients"] = s_radioOn ? s_ws.connectedClients() : 0;
  doc["uartRx"] = UartBridge::rxBytes();
  doc["uartTx"] = UartBridge::txBytes();
  doc["linesRx"] = UartBridge::linesRx();
  doc["dropped"] = UartBridge::droppedLines();
  doc["freeHeap"] = ESP.getFreeHeap();
  doc["freeSketch"] = ESP.getFreeSketchSpace();
  doc["sketchSize"] = ESP.getSketchSize();
  doc["uptimeSec"] = millis() / 1000UL;
  doc["scpiPort"] = SCPI_PORT;
  doc["i2cSda"] = PIN_I2C_SDA;
  doc["i2cScl"] = PIN_I2C_SCL;
  doc["auxRx"] = PIN_AUX_RX;
  doc["auxTx"] = PIN_AUX_TX;
  doc["auxBaud"] = AuxTools::auxUartBaud();
  doc["pwmPin"] = PIN_AUX_PWM;
  doc["pwmOn"] = AuxTools::pwmOn();
  doc["pwmFreq"] = AuxTools::pwmFreq();
  doc["pwmDuty"] = AuxTools::pwmDuty();
  doc["ds18b20On"] = BridgeConfig::cfg.ds18b20On;
  if (StateCache::hasDs18b20()) doc["ds18TempC"] = StateCache::ds18b20Raw() / 16.0;
  if (authOk) {
    doc["mqttHost"] = BridgeConfig::cfg.mqttHost;
    doc["mqttPort"] = BridgeConfig::cfg.mqttPort;
    doc["mqttUser"] = BridgeConfig::cfg.mqttUser;
    doc["mqttTopic"] = BridgeConfig::cfg.mqttTopic;
    doc["webhookUrl"] = BridgeConfig::cfg.webhookUrl;
  }
  String out;
  serializeJson(doc, out);
  s_http.send(200, "application/json", out);
}

static void handleApiScan() {
  if (!requireAuth()) return;
  int n = WiFi.scanNetworks(false, false);
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (int i = 0; i < n && i < 20; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    bool dup = false;
    for (JsonObject e : arr) {
      if (e["ssid"] == ssid) { dup = true; break; }
    }
    if (dup) continue;
    JsonObject obj = arr.add<JsonObject>();
    obj["ssid"] = ssid;
    obj["rssi"] = WiFi.RSSI(i);
    obj["open"] = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
  }
  WiFi.scanDelete();
  String out;
  serializeJson(doc, out);
  s_http.send(200, "application/json", out);
}

static void handleApiWifiPost() {
  if (!requireAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid JSON\"}");
    return;
  }
  if (doc["reset"] | false) {
    BridgeConfig::resetDefaults();
    BridgeConfig::save();
    s_pendingReconfig = true;
    s_actionAtMs = millis() + 400;
    s_http.send(200, "application/json", "{\"ok\":true,\"msg\":\"Factory defaults saved. Restarting Wi-Fi...\"}");
    return;
  }
  String apSsid = doc["apSsid"] | BridgeConfig::cfg.apSsid;
  apSsid.trim();
  if (apSsid.isEmpty() || apSsid.length() > 32) {
    s_http.send(400, "application/json", "{\"ok\":false,\"msg\":\"AP SSID must be 1-32 chars\"}");
    return;
  }
  if (!doc["apPass"].isNull()) {
    String apPass = doc["apPass"].as<String>();
    if (apPass.length() > 0 && apPass.length() < 8) {
      s_http.send(400, "application/json", "{\"ok\":false,\"msg\":\"AP password must be empty or 8+ chars\"}");
      return;
    }
    if (apPass.length() <= 63) BridgeConfig::cfg.apPass = apPass;
  }
  BridgeConfig::cfg.apSsid = apSsid;

  String staSsid = doc["staSsid"] | BridgeConfig::cfg.staSsid;
  staSsid.trim();
  BridgeConfig::cfg.staSsid = staSsid;
  if (!doc["staPass"].isNull()) {
    String staPass = doc["staPass"].as<String>();
    if (staPass.length() > 0 || staSsid.isEmpty()) BridgeConfig::cfg.staPass = staPass;
  }

  String host = doc["host"] | BridgeConfig::cfg.host;
  host.trim();
  host.toLowerCase();
  String cleanHost;
  for (size_t i = 0; i < host.length() && cleanHost.length() < 24; i++) {
    char ch = host[i];
    if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-') cleanHost += ch;
  }
  if (!cleanHost.isEmpty()) BridgeConfig::cfg.host = cleanHost;

  const char* rMode = doc["radioMode"] | "";
  if (strcmp(rMode, "follow") == 0) BridgeConfig::cfg.radioFollow = true;
  else if (strcmp(rMode, "always") == 0) BridgeConfig::cfg.radioFollow = false;

  if (!doc["pin"].isNull()) {
    String p = doc["pin"].as<String>();
    p.trim();
    BridgeConfig::cfg.pin = p;
  }
  if (!doc["mqttHost"].isNull()) {
    BridgeConfig::cfg.mqttHost = doc["mqttHost"].as<String>();
    BridgeConfig::cfg.mqttHost.trim();
  }
  if (!doc["mqttPort"].isNull()) BridgeConfig::cfg.mqttPort = (uint16_t)(doc["mqttPort"].as<int>() ?: 1883);
  if (!doc["mqttUser"].isNull()) BridgeConfig::cfg.mqttUser = doc["mqttUser"].as<String>();
  if (!doc["mqttPass"].isNull()) {
    String mp = doc["mqttPass"].as<String>();
    if (mp.length() > 0 || BridgeConfig::cfg.mqttUser.isEmpty()) BridgeConfig::cfg.mqttPass = mp;
  }
  if (!doc["mqttTopic"].isNull()) {
    String mt = doc["mqttTopic"].as<String>();
    mt.trim();
    if (!mt.isEmpty()) BridgeConfig::cfg.mqttTopic = mt;
  }
  if (!doc["webhookUrl"].isNull()) {
    BridgeConfig::cfg.webhookUrl = doc["webhookUrl"].as<String>();
    BridgeConfig::cfg.webhookUrl.trim();
  }
  if (!doc["ds18b20On"].isNull()) BridgeConfig::cfg.ds18b20On = doc["ds18b20On"].as<bool>();

  bool wifiChanged = (doc["applyWifi"] | true);
  BridgeConfig::save();
  if (wifiChanged) {
    s_pendingReconfig = true;
    s_actionAtMs = millis() + 400;
  }
  s_http.send(200, "application/json", "{\"ok\":true,\"msg\":\"Settings saved!\"}");
}

static void handleApiI2cScan() {
  if (!requireAuth()) return;
  uint32_t hz = s_http.hasArg("freq") ? (uint32_t)s_http.arg("freq").toInt() : 100000;
  s_http.send(200, "application/json", AuxTools::i2cScanJson(hz));
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static void handleApiI2cRw() {
  if (!requireAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false,\"err\":\"bad json\"}");
    return;
  }
  uint8_t addr = (uint8_t)(doc["addr"] | 0);
  bool hasReg = !doc["reg"].isNull();
  uint8_t reg = (uint8_t)(doc["reg"] | 0);
  uint8_t readLen = (uint8_t)(doc["readLen"] | 0);
  const char* whx = doc["writeHex"] | "";
  uint8_t wbuf[32];
  uint8_t wlen = 0;
  for (size_t i = 0; whx[i] && whx[i + 1] && wlen < sizeof(wbuf); i += 2) {
    int hi = hexVal(whx[i]), lo = hexVal(whx[i + 1]);
    if (hi >= 0 && lo >= 0) wbuf[wlen++] = (uint8_t)((hi << 4) | lo);
  }
  s_http.send(200, "application/json", AuxTools::i2cReadWriteJson(addr, hasReg, reg, readLen, wbuf, wlen));
}

static void handleApiEepromRead() {
  if (!requireAuth()) return;
  uint8_t addr = (uint8_t)(s_http.hasArg("addr") ? strtol(s_http.arg("addr").c_str(), nullptr, 0) : 0x50);
  uint32_t sizeB = (uint32_t)(s_http.hasArg("size") ? s_http.arg("size").toInt() : 256);
  uint32_t off = (uint32_t)(s_http.hasArg("off") ? s_http.arg("off").toInt() : 0);
  uint16_t len = (uint16_t)(s_http.hasArg("len") ? s_http.arg("len").toInt() : 64);
  bool twoByte = sizeB > 2048;
  s_http.send(200, "application/json", AuxTools::eepromReadJson(addr, sizeB, off, len, twoByte));
}

static void handleApiSensors() {
  if (!requireAuth()) return;
  s_http.send(200, "application/json", AuxTools::sensorsReadJson());
}

static void handleApiAuxUart() {
  if (!requireAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  if (!doc["baud"].isNull()) AuxTools::auxUartSetBaud((uint32_t)doc["baud"].as<uint32_t>());
  size_t sent = 0;
  if (!doc["hex"].isNull()) {
    const char* hx = doc["hex"] | "";
    uint8_t buf[128];
    size_t n = 0;
    for (size_t i = 0; hx[i] && hx[i + 1] && n < sizeof(buf); i += 2) {
      int hi = hexVal(hx[i]), lo = hexVal(hx[i + 1]);
      if (hi >= 0 && lo >= 0) buf[n++] = (uint8_t)((hi << 4) | lo);
    }
    sent = AuxTools::auxUartWrite(buf, n);
  } else if (!doc["text"].isNull()) {
    String txt = doc["text"].as<String>();
    sent = AuxTools::auxUartWrite((const uint8_t*)txt.c_str(), txt.length());
  }
  char out[64];
  snprintf(out, sizeof(out), "{\"ok\":true,\"baud\":%lu,\"sent\":%u}",
           (unsigned long)AuxTools::auxUartBaud(), (unsigned)sent);
  s_http.send(200, "application/json", out);
}

static void handleApiAuxPwm() {
  if (!requireAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  bool on = doc["on"] | false;
  uint32_t hz = doc["hz"] | 1000;
  uint8_t duty = (uint8_t)(doc["duty"] | 50);
  AuxTools::pwmSet(on, hz, duty);
  char out[64];
  snprintf(out, sizeof(out), "{\"ok\":true,\"on\":%s,\"hz\":%lu,\"duty\":%u}",
           AuxTools::pwmOn() ? "true" : "false", (unsigned long)AuxTools::pwmFreq(), AuxTools::pwmDuty());
  s_http.send(200, "application/json", out);
}

static void handleApiAlert() {
  if (!requireAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false}");
    return;
  }
  String msg = doc["msg"] | "DST-210 alert";
  bool ok = NetServices::sendWebhook(msg);
  s_http.send(ok ? 200 : 502, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"webhook failed\"}");
}

static void handleApiReboot() {
  if (!requireAuth()) return;
  s_http.send(200, "application/json", "{\"ok\":true}");
  s_pendingReboot = true;
  s_actionAtMs = millis() + 300;
}

// ---- OTA Firmware Upload (POST /api/ota) ----
static bool s_otaOk = false;
static String s_otaErr;

static void handleOtaUpload() {
  if (!isAuthedHttp()) return;
  HTTPUpload& u = s_http.upload();
  if (u.status == UPLOAD_FILE_START) {
    s_otaOk = false;
    s_otaErr = "";
    Serial.printf("[OTA] Start: %s\n", u.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      s_otaErr = Update.errorString();
    }
  } else if (u.status == UPLOAD_FILE_WRITE && s_otaErr.isEmpty()) {
    if (u.totalSize == 0 && u.currentSize > 0 && u.buf[0] != 0xE9) {
      s_otaErr = "Invalid ESP32 firmware binary (bad magic byte)";
      Update.abort();
      return;
    }
    if (Update.write(u.buf, u.currentSize) != u.currentSize) {
      s_otaErr = Update.errorString();
    }
  } else if (u.status == UPLOAD_FILE_END && s_otaErr.isEmpty()) {
    if (Update.end(true)) {
      s_otaOk = true;
      Serial.printf("[OTA] Success: %u bytes\n", u.totalSize);
    } else {
      s_otaErr = Update.errorString();
    }
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    s_otaErr = "Upload aborted";
  }
}

static void handleOtaDone() {
  if (!requireAuth()) return;
  if (s_otaOk) {
    s_http.send(200, "application/json", "{\"ok\":true,\"msg\":\"OTA complete! Rebooting ESP32-C3...\"}");
    s_pendingReboot = true;
    s_actionAtMs = millis() + 600;
  } else {
    String err = s_otaErr.length() ? s_otaErr : "OTA failed";
    err.replace("\"", "'");
    s_http.send(500, "application/json", "{\"ok\":false,\"msg\":\"" + err + "\"}");
  }
}

static void handleManifest() {
  static const char MANIFEST[] PROGMEM =
    "{\"id\":\"/\",\"name\":\"REAMAX DST-210 Studio\",\"short_name\":\"REAMAX Studio\","
    "\"description\":\"Offline standalone oscilloscope, DMM, FFT waterfall, and protocol decoder suite for REAMAX DST-210\","
    "\"start_url\":\"/\",\"scope\":\"/\",\"display\":\"standalone\","
    "\"background_color\":\"#070b12\",\"theme_color\":\"#070b12\","
    "\"icons\":[{\"src\":\"/logo.jpg\",\"sizes\":\"240x180\",\"type\":\"image/jpeg\"},"
    "{\"src\":\"/icon.svg\",\"sizes\":\"any\",\"type\":\"image/svg+xml\",\"purpose\":\"any\"}]}";
  s_http.send_P(200, "application/manifest+json", MANIFEST);
}

static void handleLogoJpg() {
  s_http.sendHeader("Cache-Control", "public, max-age=86400");
  s_http.send_P(200, "image/jpeg", (const char*)REAMAX_LOGO_JPG, REAMAX_LOGO_JPG_LEN);
}

static void handleIconSvg() {
  static const char ICON[] PROGMEM =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 64 64'>"
    "<rect width='64' height='64' rx='14' fill='#0f1115' stroke='#d4a359' stroke-width='3'/>"
    "<path d='M6 34h12l6-18 8 32 7-20 5 6h14' fill='none' stroke='#34d399' stroke-width='4' stroke-linecap='round' stroke-linejoin='round'/>"
    "</svg>";
  s_http.send_P(200, "image/svg+xml", ICON);
}

static void handleApiFsInfo() {
  if (!requireAuth()) return;
  s_http.send(200, "application/json", FsStore::infoJson());
}

static void handleApiFsList() {
  if (!requireAuth()) return;
  String dir = s_http.hasArg("dir") ? s_http.arg("dir") : "all";
  s_http.send(200, "application/json", FsStore::listJson(dir));
}

static void handleApiFsFile() {
  if (!requireAuth()) return;
  String path = s_http.arg("path");
  if (!FsStore::ready() || !FsStore::isSafePath(path) || !LittleFS.exists(path)) {
    s_http.send(404, "application/json", "{\"ok\":false,\"err\":\"not found\"}");
    return;
  }
  File f = LittleFS.open(path, FILE_READ);
  if (!f) { s_http.send(500, "text/plain", "open error"); return; }
  String mime = path.endsWith(".csv") ? "text/csv" : "application/json";
  if (s_http.hasArg("dl") && s_http.arg("dl") == "1") {
    int sl = path.lastIndexOf('/');
    String fn = sl >= 0 ? path.substring(sl + 1) : path;
    s_http.sendHeader("Content-Disposition", "attachment; filename=\"REAMAX-" + fn + "\"");
  }
  s_http.streamFile(f, mime);
  f.close();
}

static void handleApiFsDelete() {
  if (!requireAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false,\"err\":\"bad json\"}");
    return;
  }
  bool ok = FsStore::deleteFile(doc["path"] | "");
  s_http.send(ok ? 200 : 400, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"delete failed\"}");
}

static void handleApiFsLog() {
  if (!requireAuth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, s_http.arg("plain")) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false,\"err\":\"bad json\"}");
    return;
  }
  const char* cmd = doc["cmd"] | "";
  if (strcmp(cmd, "start") == 0) {
    uint32_t iv = (uint32_t)(doc["intervalMs"] | 1000);
    bool ok = FsStore::startLog(iv);
    s_http.send(ok ? 200 : 500, "application/json", FsStore::infoJson());
    return;
  }
  if (strcmp(cmd, "stop") == 0) {
    FsStore::stopLog();
    s_http.send(200, "application/json", FsStore::infoJson());
    return;
  }
  if (strcmp(cmd, "snap") == 0) {
    String p = FsStore::saveSnapshot();
    JsonDocument r;
    r["ok"] = !p.isEmpty();
    r["path"] = p;
    String o; serializeJson(r, o);
    s_http.send(p.isEmpty() ? 500 : 200, "application/json", o);
    return;
  }
  s_http.send(400, "application/json", "{\"ok\":false,\"err\":\"unknown cmd\"}");
}

static void handleApiFsSave() {
  if (!requireAuth()) return;
  String plain = s_http.arg("plain");
  JsonDocument doc;
  if (deserializeJson(doc, plain) != DeserializationError::Ok) {
    s_http.send(400, "application/json", "{\"ok\":false,\"err\":\"bad json\"}");
    return;
  }
  const char* dir = doc["dir"] | "caps";
  const char* name = doc["name"] | "";
  String outPath, outErr;
  bool ok = FsStore::saveFile(dir, name, plain, outPath, outErr);
  JsonDocument r;
  r["ok"] = ok;
  if (ok) r["path"] = outPath;
  else r["err"] = outErr;
  String o; serializeJson(r, o);
  s_http.send(ok ? 200 : 400, "application/json", o);
}

static void handleCaptiveOr404() {
  if (s_radioOn) {
    String h = s_http.hostHeader();
    bool onSta = WiFi.status() == WL_CONNECTED && (h == WiFi.localIP().toString() || h.endsWith(".local"));
    if (!onSta) {
      s_http.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
      s_http.send(302, "text/plain", "");
      return;
    }
  }
  s_http.send(404, "text/plain", "Not Found");
}

static void onWsEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
  if (type == WStype_CONNECTED) {
    // Check optional PIN passed as /?pin=xxxx
    if (!BridgeConfig::cfg.pin.isEmpty()) {
      String req = (payload && length) ? String((const char*)payload) : "";
      String need = "pin=" + BridgeConfig::cfg.pin;
      if (req.indexOf(need) < 0) {
        s_ws.sendTXT(num, "{\"t\":\"ack\",\"id\":0,\"ok\":false,\"err\":\"PIN required\"}\n");
        s_ws.disconnect(num);
        return;
      }
    }
    StateCache::replay([num](const String& cached) {
      String msg = cached + "\n";
      s_ws.sendTXT(num, msg);
    });
    return;
  }
  if (type != WStype_TEXT || !payload || length == 0) return;

  String text;
  text.reserve(length + 1);
  for (size_t i = 0; i < length; i++) text += (char)payload[i];

  int start = 0;
  while (start < (int)text.length()) {
    int nl = text.indexOf('\n', start);
    String line = nl >= 0 ? text.substring(start, nl) : text.substring(start);
    line.trim();
    if (line.length() > 0) {
      int32_t id = 0;
      bool blockedPeek = false;
      if (UartBridge::allowCommand(line.c_str(), id, blockedPeek)) {
        UartBridge::sendLine(line.c_str());
      } else if (blockedPeek) {
        char ack[80];
        snprintf(ack, sizeof(ack), "{\"t\":\"ack\",\"id\":%ld,\"ok\":false,\"err\":\"peek disabled over Wi-Fi\"}\n", (long)id);
        s_ws.sendTXT(num, ack);
      }
    }
    if (nl < 0) break;
    start = nl + 1;
  }
}

static void startServices() {
  if (s_servicesUp) return;
  const char* hdrs[] = { "X-Portal-Pin" };
  s_http.collectHeaders(hdrs, 1);

  s_http.on("/", HTTP_GET, []() { sendGz(PORTAL_HTML_GZ, PORTAL_HTML_GZ_LEN, "text/html"); });
  s_http.on("/wifi", HTTP_GET, []() { sendGz(WIFI_HTML_GZ, WIFI_HTML_GZ_LEN, "text/html"); });
  s_http.on("/update", HTTP_GET, []() { sendGz(UPDATE_HTML_GZ, UPDATE_HTML_GZ_LEN, "text/html"); });
  s_http.on("/manifest.webmanifest", HTTP_GET, handleManifest);
  s_http.on("/sw.js", HTTP_GET, []() {
    s_http.sendHeader("Service-Worker-Allowed", "/");
    s_http.sendHeader("Cache-Control", "no-cache");
    sendGz(SW_JS_GZ, SW_JS_GZ_LEN, "application/javascript");
  });
  s_http.on("/logo.jpg", HTTP_GET, handleLogoJpg);
  s_http.on("/icon.svg", HTTP_GET, handleIconSvg);
  s_http.on("/favicon.ico", HTTP_GET, []() { s_http.send(204); });

  s_http.on("/api/info", HTTP_GET, handleApiInfo);
  s_http.on("/api/scan", HTTP_GET, handleApiScan);
  s_http.on("/api/wifi", HTTP_POST, handleApiWifiPost);
  s_http.on("/api/reboot", HTTP_POST, handleApiReboot);
  s_http.on("/api/i2c/scan", HTTP_GET, handleApiI2cScan);
  s_http.on("/api/i2c/rw", HTTP_POST, handleApiI2cRw);
  s_http.on("/api/aux/eeprom", HTTP_GET, handleApiEepromRead);
  s_http.on("/api/aux/sensors", HTTP_GET, handleApiSensors);
  s_http.on("/api/aux/uart", HTTP_POST, handleApiAuxUart);
  s_http.on("/api/aux/pwm", HTTP_POST, handleApiAuxPwm);
  s_http.on("/api/alert", HTTP_POST, handleApiAlert);
  s_http.on("/api/fs/info", HTTP_GET, handleApiFsInfo);
  s_http.on("/api/fs/list", HTTP_GET, handleApiFsList);
  s_http.on("/api/fs/file", HTTP_GET, handleApiFsFile);
  s_http.on("/api/fs/delete", HTTP_POST, handleApiFsDelete);
  s_http.on("/api/fs/log", HTTP_POST, handleApiFsLog);
  s_http.on("/api/fs/save", HTTP_POST, handleApiFsSave);
  s_http.on("/api/ota", HTTP_POST, handleOtaDone, handleOtaUpload);

  s_http.on("/generate_204", HTTP_GET, handleCaptiveOr404);
  s_http.on("/hotspot-detect.html", HTTP_GET, handleCaptiveOr404);
  s_http.on("/ncsi.txt", HTTP_GET, handleCaptiveOr404);
  s_http.onNotFound(handleCaptiveOr404);
  s_http.begin();

  s_ws.begin();
  s_ws.onEvent(onWsEvent);
  s_servicesUp = true;
}

static void startRadio() {
  WiFi.persistent(false);
  WiFi.setSleep(false);
  bool wantSta = !BridgeConfig::cfg.staSsid.isEmpty();
  WiFi.mode(wantSta ? WIFI_AP_STA : WIFI_AP);

  const char* pass = BridgeConfig::cfg.apPass.length() >= 8 ? BridgeConfig::cfg.apPass.c_str() : nullptr;
  WiFi.softAP(BridgeConfig::cfg.apSsid.c_str(), pass);
  delay(80);

  if (s_dnsUp) { s_dns.stop(); s_dnsUp = false; }
  s_dns.start(DNS_PORT, "*", WiFi.softAPIP());
  s_dnsUp = true;

  if (wantSta) {
    WiFi.begin(BridgeConfig::cfg.staSsid.c_str(), BridgeConfig::cfg.staPass.c_str());
    s_staStartMs = millis();
    s_staTrying = true;
  } else {
    s_staTrying = false;
  }

  if (s_mdnsUp) { MDNS.end(); s_mdnsUp = false; }
  if (MDNS.begin(BridgeConfig::cfg.host.c_str())) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    MDNS.addService("ws", "tcp", WS_PORT);
    MDNS.addService("scpi-raw", "tcp", SCPI_PORT);
    s_mdnsUp = true;
  }

  startServices();
  s_radioOn = true;
  Serial.printf("[WiFi] AP '%s' @ %s | STA='%s' | SCPI :%d\n",
                BridgeConfig::cfg.apSsid.c_str(),
                WiFi.softAPIP().toString().c_str(),
                BridgeConfig::cfg.staSsid.c_str(), SCPI_PORT);
}

static void stopRadio() {
  if (!s_radioOn) return;
  flushScreenBatch();
  if (s_dnsUp) { s_dns.stop(); s_dnsUp = false; }
  if (s_mdnsUp) { MDNS.end(); s_mdnsUp = false; }
  WiFi.disconnect(true);
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  s_staTrying = false;
  s_radioOn = false;
  Serial.println("[WiFi] Radio OFF (following DST-210)");
}

void begin() {
  s_scrBatch.reserve(SCR_BATCH_MAX_BYTES + 256);
  if (!BridgeConfig::cfg.radioFollow || !StateCache::hasDstTick() || StateCache::dstWifiOn()) {
    startRadio();
  }
}

void loop() {
  if (s_pendingReboot && (int32_t)(millis() - s_actionAtMs) >= 0) {
    s_pendingReboot = false;
    ESP.restart();
  }
  if (s_pendingReconfig && (int32_t)(millis() - s_actionAtMs) >= 0) {
    s_pendingReconfig = false;
    stopRadio();
    delay(120);
    if (!BridgeConfig::cfg.radioFollow || !StateCache::hasDstTick() || StateCache::dstWifiOn()) {
      startRadio();
    }
  }

  if (BridgeConfig::cfg.radioFollow && StateCache::dstOnline() && StateCache::hasDstTick()) {
    bool want = StateCache::dstWifiOn();
    if (want && !s_radioOn) startRadio();
    else if (!want && s_radioOn) stopRadio();
  } else if (!BridgeConfig::cfg.radioFollow && !s_radioOn) {
    startRadio();
  }

  if (!s_radioOn) return;

  if (s_staTrying) {
    if (WiFi.status() == WL_CONNECTED) {
      s_staTrying = false;
      Serial.printf("[WiFi] STA connected: %s\n", WiFi.localIP().toString().c_str());
    } else if (millis() - s_staStartMs > STA_CONNECT_TIMEOUT) {
      s_staTrying = false;
      Serial.println("[WiFi] STA join timeout; AP remains active.");
    }
  }

  if (s_scrBatch.length() > 0 && millis() - s_scrBatchMs >= SCR_BATCH_FLUSH_MS) {
    flushScreenBatch();
  }

  if (s_dnsUp) s_dns.processNextRequest();
  s_http.handleClient();
  s_ws.loop();
}

void broadcastLine(const char* line) {
  if (!s_radioOn || s_ws.connectedClients() == 0) return;
  size_t n = strlen(line);
  if (n >= DST_LINE_MAX) return;

  // Batch screen scanlines together to eliminate 240-frame WS stalls!
  if (strstr(line, "\"t\":\"screen\"") != nullptr) {
    if (s_scrBatch.length() == 0) s_scrBatchMs = millis();
    if (s_scrBatch.length() + n + 2 > SCR_BATCH_MAX_BYTES) flushScreenBatch();
    s_scrBatch += line;
    s_scrBatch += '\n';
    if (strstr(line, "\"done\":true") != nullptr || strstr(line, "\"y\":239") != nullptr) {
      flushScreenBatch();
    }
    return;
  }

  static char frame[DST_LINE_MAX + 2];
  memcpy(frame, line, n);
  frame[n] = '\n';
  frame[n + 1] = '\0';
  s_ws.broadcastTXT(frame, n + 1);
}

bool radioActive() { return s_radioOn; }
bool staConnected() { return s_radioOn && WiFi.status() == WL_CONNECTED; }
String staIp() { return staConnected() ? WiFi.localIP().toString() : ""; }
String apIp() { return s_radioOn ? WiFi.softAPIP().toString() : ""; }
uint8_t wsClients() { return s_radioOn ? s_ws.connectedClients() : 0; }

}  // namespace WebPortal
