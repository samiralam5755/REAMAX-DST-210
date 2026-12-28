#include <Arduino.h>
#include <LittleFS.h>
#include "config.h"
#include "BridgeConfig.h"
#include "StateCache.h"
#include "UartBridge.h"
#include "AuxTools.h"
#include "FsStore.h"
#include "NetServices.h"
#include "WebPortal.h"
#include <ArduinoJson.h>

static uint32_t s_heartbeatMs = 0;
static uint32_t s_ledMs = 0;
static bool s_ledState = false;

// Chunked UART3 file-save state (for saving Scope captures from PC USB with Wi-Fi OFF!)
static String s_saveDir, s_saveName, s_saveBuf;

static void setLed(bool on) {
  s_ledState = on;
  digitalWrite(PIN_STATUS_LED, STATUS_LED_ACTIVE_LOW ? !on : on);
}

static String b64Enc(const uint8_t* s, size_t n) {
  static const char B[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  String out;
  out.reserve(((n + 2) / 3) * 4 + 4);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = ((uint32_t)s[i]) << 16;
    if (i + 1 < n) v |= ((uint32_t)s[i + 1]) << 8;
    if (i + 2 < n) v |= s[i + 2];
    out += B[(v >> 18) & 63];
    out += B[(v >> 12) & 63];
    out += (i + 1 < n) ? B[(v >> 6) & 63] : '=';
    out += (i + 2 < n) ? B[v & 63] : '=';
  }
  return out;
}

static bool b64Dec(const char* in, String& out) {
  static int8_t T[128];
  static bool init = false;
  if (!init) {
    memset(T, -1, sizeof(T));
    for (int i = 0; i < 26; i++) { T['A' + i] = i; T['a' + i] = i + 26; }
    for (int i = 0; i < 10; i++) T['0' + i] = i + 52;
    T['+'] = 62; T['/'] = 63;
    init = true;
  }
  uint32_t acc = 0;
  int bits = 0;
  for (const char* p = in; *p && *p != '='; p++) {
    uint8_t ch = (uint8_t)*p;
    if (ch >= 128 || T[ch] < 0) continue;
    acc = (acc << 6) | (uint8_t)T[ch];
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out += (char)((acc >> bits) & 0xFF);
    }
  }
  return true;
}

static void replyDual(const char* js) {
  UartBridge::sendLine(js);
  WebPortal::broadcastLine(js);
}

static void sendFsInfoDual() {
  String fsi = String("{\"t\":\"fsinfo\",") + FsStore::infoJson().substring(1);
  replyDual(fsi.c_str());
}

static void onDstLine(const char* line) {
  // Handle ESP32-C3 coprocessor requests over UART3 (works BOTH when Wi-Fi is ON and when Wi-Fi is OFF via USB!)
  if (strstr(line, "\"do\":\"esp_i2c_rw\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      uint8_t addr = (uint8_t)(doc["addr"] | 0);
      bool hasReg = !doc["reg"].isNull();
      uint8_t reg = (uint8_t)(doc["reg"] | 0);
      uint8_t readLen = (uint8_t)min((int)(doc["readLen"] | 0), 32);
      const char* wh = doc["writeHex"] | "";
      uint8_t wb[32]; uint8_t wl = 0;
      for (size_t i = 0; wh[i] && wh[i + 1] && wl < 32; i += 2) {
        char hb[3] = { wh[i], wh[i + 1], 0 };
        wb[wl++] = (uint8_t)strtol(hb, nullptr, 16);
      }
      String raw = AuxTools::i2cReadWriteJson(addr, hasReg, reg, readLen, wb, wl);
      String out = String("{\"t\":\"espi2crw\",") + raw.substring(1);
      replyDual(out.c_str());
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_eeprom\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      uint8_t addr = (uint8_t)(doc["addr"] | 0x50);
      uint32_t sizeB = (uint32_t)(doc["size"] | 256);
      uint32_t off = (uint32_t)(doc["off"] | 0);
      uint16_t len = (uint16_t)min((int)(doc["len"] | 64), 64);
      String raw = AuxTools::eepromReadJson(addr, sizeB, off, len, sizeB > 2048);
      String out = String("{\"t\":\"espi2crw\",\"sub\":\"eeprom\",") + raw.substring(1);
      replyDual(out.c_str());
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_sensors\"") != nullptr) {
    String raw = AuxTools::sensorsReadJson();
    String out = String("{\"t\":\"espi2crw\",\"sub\":\"sensors\",") + raw.substring(1);
    replyDual(out.c_str());
    return;
  }
  if (strstr(line, "\"do\":\"esp_i2c\"") != nullptr) {
    uint32_t freq = 100000;
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) freq = (uint32_t)(doc["freq"] | 100000);
    String raw = AuxTools::i2cScanJson(freq);
    JsonDocument rdoc;
    if (deserializeJson(rdoc, raw) == DeserializationError::Ok) {
      JsonArray devs = rdoc["devices"].as<JsonArray>();
      String list;
      int cnt = 0;
      for (JsonObject d : devs) {
        if (cnt > 0) list += ",";
        list += (d["hex"] | "");
        const char* h = d["hint"] | "";
        if (h[0]) { list += " "; list += h; }
        cnt++;
        if (list.length() > 165) break;
      }
      JsonDocument out;
      out["t"] = "espi2c";
      out["n"] = cnt;
      out["d"] = list;
      String js;
      serializeJson(out, js);
      replyDual(js.c_str());
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_pwm\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      AuxTools::pwmSet((doc["on"] | 0) != 0, (uint32_t)(doc["hz"] | 1000), (uint8_t)(doc["duty"] | 50));
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_uart_baud\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      uint32_t baud = (uint32_t)(doc["baud"] | 115200);
      AuxTools::auxUartSetBaud(baud);
      char out[48];
      snprintf(out, sizeof(out), "{\"t\":\"espbaud\",\"baud\":%lu}", (unsigned long)AuxTools::auxUartBaud());
      replyDual(out);
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_aux_tx\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      if (!doc["baud"].isNull()) AuxTools::auxUartSetBaud((uint32_t)(doc["baud"] | 115200));
      const char* hx = doc["hex"] | "";
      const char* tx = doc["text"] | "";
      if (hx[0]) {
        uint8_t buf[128]; size_t n = 0;
        for (size_t i = 0; hx[i] && hx[i + 1] && n < sizeof(buf); i += 2) {
          char hb[3] = { hx[i], hx[i + 1], 0 };
          buf[n++] = (uint8_t)strtol(hb, nullptr, 16);
        }
        if (n) AuxTools::auxUartWrite(buf, n);
      } else if (tx[0]) {
        AuxTools::auxUartWrite((const uint8_t*)tx, strlen(tx));
      }
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_info\"") != nullptr) {
    sendFsInfoDual();
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_list_full\"") != nullptr) {
    uint8_t off = 0;
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) off = (uint8_t)(doc["off"] | 0);
    String raw = FsStore::listJson("all");
    JsonDocument arrDoc;
    if (deserializeJson(arrDoc, raw) == DeserializationError::Ok) {
      JsonArray arr = arrDoc.as<JsonArray>();
      JsonDocument out;
      out["t"] = "fslistfull";
      out["off"] = off;
      out["tot"] = arr.size();
      JsonArray items = out["items"].to<JsonArray>();
      size_t idx = 0, added = 0;
      for (JsonObject f : arr) {
        if (idx++ < off) continue;
        JsonObject o = items.add<JsonObject>();
        o["dir"] = f["dir"];
        o["name"] = f["name"];
        o["path"] = f["path"];
        o["size"] = f["size"];
        added++;
        String tmp; serializeJson(out, tmp);
        if (tmp.length() > 410 || added >= 4) break;
      }
      out["more"] = (off + added) < arr.size();
      String js; serializeJson(out, js);
      UartBridge::sendLine(js.c_str());
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_get\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      String path = doc["path"] | "";
      if (path.length() && path[0] != '/') path = "/" + path;
      uint32_t off = (uint32_t)(doc["off"] | 0);
      if (!FsStore::ready() || !FsStore::isSafePath(path) || !LittleFS.exists(path)) {
        UartBridge::sendLine("{\"t\":\"fsraw\",\"err\":\"not_found\",\"eof\":true}");
        return;
      }
      File f = LittleFS.open(path, FILE_READ);
      if (!f) { UartBridge::sendLine("{\"t\":\"fsraw\",\"err\":\"open_fail\",\"eof\":true}"); return; }
      size_t sz = f.size();
      if (off > sz) off = sz;
      f.seek(off);
      uint8_t buf[180];
      size_t got = f.read(buf, sizeof(buf));
      bool eof = (off + got >= sz) || got == 0;
      f.close();
      JsonDocument out;
      out["t"] = "fsraw";
      out["path"] = path;
      out["off"] = off;
      out["sz"] = sz;
      out["eof"] = eof;
      out["d"] = b64Enc(buf, got);
      String js; serializeJson(out, js);
      UartBridge::sendLine(js.c_str());
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_save_b\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      s_saveDir = doc["dir"] | "caps";
      s_saveName = doc["name"] | "cap";
      s_saveBuf = "";
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_save_c\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      const char* d = doc["d"] | "";
      if (s_saveBuf.length() < 16384) b64Dec(d, s_saveBuf);
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_save_e\"") != nullptr) {
    String outPath, outErr;
    bool ok = FsStore::saveFile(s_saveDir.c_str(), s_saveName.c_str(), s_saveBuf, outPath, outErr);
    s_saveBuf = "";
    JsonDocument out;
    out["t"] = "fsack";
    out["op"] = "save";
    out["ok"] = ok;
    if (ok) out["path"] = outPath;
    else out["err"] = outErr;
    String js; serializeJson(out, js);
    UartBridge::sendLine(js.c_str());
    sendFsInfoDual();
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_list\"") != nullptr) {
    uint8_t off = 0;
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) off = (uint8_t)(doc["off"] | 0);
    String js = FsStore::dstListJson(off);
    UartBridge::sendLine(js.c_str());
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_view\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      uint16_t off = (doc["tail"] | 0) ? 0xFFFF : (uint16_t)(doc["off"] | 0);
      String js = FsStore::dstViewJson(doc["path"] | "", off);
      UartBridge::sendLine(js.c_str());
    }
    return;
  }
  if (strstr(line, "\"do\":\"esp_fs_log\"") != nullptr) {
    JsonDocument doc;
    if (deserializeJson(doc, line) == DeserializationError::Ok) {
      const char* cmd = doc["cmd"] | "";
      if (strcmp(cmd, "toggle") == 0) {
        if (FsStore::isLogging()) FsStore::stopLog();
        else FsStore::startLog(1000);
      } else if (strcmp(cmd, "start") == 0) {
        FsStore::startLog((uint32_t)(doc["intervalMs"] | 1000));
      } else if (strcmp(cmd, "stop") == 0) {
        FsStore::stopLog();
      } else if (strcmp(cmd, "snap") == 0) {
        String p = FsStore::saveSnapshot();
        char ack[96];
        snprintf(ack, sizeof(ack), "{\"t\":\"fsack\",\"op\":\"snap\",\"ok\":%s,\"path\":\"%s\"}",
                 p.length() ? "true" : "false", p.c_str());
        UartBridge::sendLine(ack);
      } else if (strcmp(cmd, "del") == 0) {
        String p = doc["path"] | "";
        if (p.length() && p[0] != '/') p = "/" + p;
        bool ok = FsStore::deleteFile(p);
        char ack[96];
        snprintf(ack, sizeof(ack), "{\"t\":\"fsack\",\"op\":\"del\",\"ok\":%s,\"path\":\"%s\"}",
                 ok ? "true" : "false", p.c_str());
        UartBridge::sendLine(ack);
      }
      String js = FsStore::dstListJson(0);
      UartBridge::sendLine(js.c_str());
      sendFsInfoDual();
    }
    return;
  }
  StateCache::ingest(line);
  WebPortal::broadcastLine(line);
}

static void onAuxRx(const char* jsonLine) {
  // Stream ESP32 Aux UART0 RX to BOTH the Web Portal AND DST-210's ESP Lab / USB PC Studio!
  WebPortal::broadcastLine(jsonLine);
  UartBridge::sendLine(jsonLine);
}

static void updateLed() {
  uint32_t now = millis();
  if (!WebPortal::radioActive()) {
    setLed(false);
    return;
  }
  uint32_t period = WebPortal::wsClients() > 0 ? 180UL
                  : StateCache::dstOnline()    ? 500UL
                  : WebPortal::staConnected()  ? 1000UL
                                               : 1500UL;
  if (now - s_ledMs >= period) {
    s_ledMs = now;
    setLed(!s_ledState);
  }
}

void setup() {
  pinMode(PIN_STATUS_LED, OUTPUT);
  setLed(false);

  Serial.begin(115200);
  delay(200);
  Serial.printf("\n[%s v%s] Booting ESP32-C3 bridge...\n", PORTAL_FW_NAME, PORTAL_FW_VERSION);
  Serial.printf("UART1->DST-210: RX=GPIO%d TX=GPIO%d @ %d baud (rxBuf=%d)\n",
                PIN_DST_RX, PIN_DST_TX, DST_UART_BAUD, DST_UART_RX_BUF);
  Serial.printf("Aux I2C: SDA=GPIO%d SCL=GPIO%d | Aux UART0: RX=GPIO%d TX=GPIO%d | PWM: GPIO%d | DS18B20: GPIO%d\n",
                PIN_I2C_SDA, PIN_I2C_SCL, PIN_AUX_RX, PIN_AUX_TX, PIN_AUX_PWM, PIN_DS18B20);

  BridgeConfig::load();
  FsStore::begin();
  UartBridge::begin(onDstLine);
  AuxTools::begin(onAuxRx);
  WebPortal::begin();
  NetServices::begin();

  UartBridge::sendWifiHeartbeat(BridgeConfig::cfg.apSsid.c_str(), WebPortal::staIp().c_str());
  s_heartbeatMs = millis();
}

void loop() {
  UartBridge::poll();
  FsStore::poll();
  AuxTools::loop();
  WebPortal::loop();
  NetServices::loop();

  uint32_t now = millis();
  if (now - s_heartbeatMs >= WIFI_HEARTBEAT_MS) {
    s_heartbeatMs = now;
    UartBridge::sendWifiHeartbeat(BridgeConfig::cfg.apSsid.c_str(), WebPortal::staIp().c_str());
  }

  updateLed();
}
