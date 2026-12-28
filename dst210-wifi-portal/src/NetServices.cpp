#include "NetServices.h"
#include "AuxTools.h"
#include "BridgeConfig.h"
#include "StateCache.h"
#include "UartBridge.h"
#include "WebPortal.h"
#include "config.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiServer.h>
#include <math.h>

namespace NetServices {

// ---- SCPI-like TCP Server (port 5025) ----
static WiFiServer s_scpiSrv(SCPI_PORT);
static WiFiClient s_scpiCli;
static String s_scpiLine;
static String s_lastErr = "0,\"No error\"";
static bool s_scpiUp = false;

static void scpiReply(const String& s) {
  if (s_scpiCli && s_scpiCli.connected()) {
    s_scpiCli.print(s);
    s_scpiCli.print("\n");
  }
}

static void handleScpi(String cmd) {
  cmd.trim();
  if (cmd.isEmpty()) return;
  String up = cmd;
  up.toUpperCase();

  if (up == "*IDN?") {
    scpiReply(String("REAMAX,DST-210,SamirAlam,") + (StateCache::dstFw().length() ? StateCache::dstFw() : "v2.5"));
  } else if (up == "MEAS:VOLT:DC?" || up == "MEAS:DMM?") {
    double v = StateCache::lastDmmValue();
    if (isnan(v)) scpiReply("NAN");
    else if (up == "MEAS:VOLT:DC?") scpiReply(String(v, 4));
    else scpiReply(String(v, 4) + "," + StateCache::lastDmmUnit() + "," + StateCache::lastDmmAc());
  } else if (up == "MEAS:SCOP:VRMS?") {
    scpiReply(String(StateCache::lastScopeVrmsMv() / 1000.0, 4));
  } else if (up == "MEAS:SCOP:DUTY?") {
    scpiReply(String(StateCache::lastScopeDutyPm() / 10.0, 1));
  } else if (up == "SYST:TEMP?") {
    if (StateCache::hasDs18b20()) scpiReply(String(StateCache::ds18b20Raw() / 16.0, 2));
    else scpiReply("NAN");
  } else if (up == "SYST:ERR?") {
    scpiReply(s_lastErr);
    s_lastErr = "0,\"No error\"";
  } else if (up.startsWith("SYST:APP ")) {
    String a = cmd.substring(9); a.trim(); a.toLowerCase();
    String js = "{\"t\":\"cmd\",\"id\":900,\"do\":\"app\",\"to\":\"" + a + "\"}";
    UartBridge::sendLine(js.c_str());
    scpiReply("OK");
  } else if (up.startsWith("GEN:SET ")) {
    // GEN:SET wave,hz,amp,off,duty
    String args = cmd.substring(8); args.trim();
    int p1 = args.indexOf(','), p2 = args.indexOf(',', p1 + 1), p3 = args.indexOf(',', p2 + 1), p4 = args.indexOf(',', p3 + 1);
    int w = p1 > 0 ? args.substring(0, p1).toInt() : args.toInt();
    long hz = p1 > 0 ? args.substring(p1 + 1, p2 > 0 ? p2 : args.length()).toInt() : 1000;
    int amp = p2 > 0 ? args.substring(p2 + 1, p3 > 0 ? p3 : args.length()).toInt() : 100;
    int off = p3 > 0 ? args.substring(p3 + 1, p4 > 0 ? p4 : args.length()).toInt() : 50;
    int duty = p4 > 0 ? args.substring(p4 + 1).toInt() : 50;
    char js[120];
    snprintf(js, sizeof(js), "{\"t\":\"cmd\",\"id\":901,\"do\":\"gen\",\"wave\":%d,\"hz\":%ld,\"amp\":%d,\"off\":%d,\"duty\":%d}",
             w, hz, amp, off, duty);
    UartBridge::sendLine(js);
    scpiReply("OK");
  } else if (up == "I2C:SCAN?") {
    scpiReply(AuxTools::i2cScanJson(100000));
  } else if (up.startsWith("PWM:SET ")) {
    String args = cmd.substring(8); args.trim();
    int p = args.indexOf(',');
    uint32_t hz = (uint32_t)(p > 0 ? args.substring(0, p).toInt() : args.toInt());
    uint8_t duty = (uint8_t)(p > 0 ? args.substring(p + 1).toInt() : 50);
    AuxTools::pwmSet(hz > 0, hz ? hz : 1000, duty);
    scpiReply("OK");
  } else {
    s_lastErr = "-100,\"Unknown command\"";
    scpiReply("ERR");
  }
}

// ---- Minimal zero-dependency MQTT 3.1.1 Publisher ----
static WiFiClient s_mqCli;
static uint32_t s_mqLastPub = 0, s_mqLastTry = 0;

static void mqWriteStr(WiFiClient& c, const String& s) {
  uint16_t n = (uint16_t)s.length();
  c.write((uint8_t)(n >> 8));
  c.write((uint8_t)(n & 0xFF));
  c.write((const uint8_t*)s.c_str(), n);
}

static bool mqEncodeLen(WiFiClient& c, size_t len) {
  do {
    uint8_t b = len % 128;
    len /= 128;
    if (len > 0) b |= 0x80;
    c.write(b);
  } while (len > 0);
  return true;
}

static bool mqConnect() {
  if (BridgeConfig::cfg.mqttHost.isEmpty() || !WebPortal::staConnected()) return false;
  if (!s_mqCli.connect(BridgeConfig::cfg.mqttHost.c_str(), BridgeConfig::cfg.mqttPort, 1500)) return false;
  String cid = "dst210-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  bool hasUser = !BridgeConfig::cfg.mqttUser.isEmpty();
  bool hasPass = hasUser && !BridgeConfig::cfg.mqttPass.isEmpty();
  uint8_t flags = 0x02 | (hasUser ? 0x80 : 0) | (hasPass ? 0x40 : 0);
  size_t rem = 10 + (2 + cid.length())
             + (hasUser ? 2 + BridgeConfig::cfg.mqttUser.length() : 0)
             + (hasPass ? 2 + BridgeConfig::cfg.mqttPass.length() : 0);
  s_mqCli.write((uint8_t)0x10);
  mqEncodeLen(s_mqCli, rem);
  mqWriteStr(s_mqCli, "MQTT");
  s_mqCli.write((uint8_t)0x04);
  s_mqCli.write(flags);
  s_mqCli.write((uint8_t)0x00);
  s_mqCli.write((uint8_t)0x3C);  // 60 s keepalive
  mqWriteStr(s_mqCli, cid);
  if (hasUser) mqWriteStr(s_mqCli, BridgeConfig::cfg.mqttUser);
  if (hasPass) mqWriteStr(s_mqCli, BridgeConfig::cfg.mqttPass);

  uint32_t t0 = millis();
  while (s_mqCli.available() < 4 && millis() - t0 < 800) delay(5);
  if (s_mqCli.available() >= 4) {
    uint8_t resp[4];
    s_mqCli.read(resp, 4);
    if (resp[0] == 0x20 && resp[3] == 0x00) return true;
  }
  s_mqCli.stop();
  return false;
}

static void mqPublish(const String& topic, const String& payload) {
  if (!s_mqCli.connected()) return;
  size_t rem = 2 + topic.length() + payload.length();
  s_mqCli.write((uint8_t)0x30);
  mqEncodeLen(s_mqCli, rem);
  mqWriteStr(s_mqCli, topic);
  s_mqCli.write((const uint8_t*)payload.c_str(), payload.length());
}

bool sendWebhook(const String& eventText) {
  if (BridgeConfig::cfg.webhookUrl.isEmpty() || !WebPortal::staConnected()) return false;
  HTTPClient http;
  http.setTimeout(2500);
  if (!http.begin(BridgeConfig::cfg.webhookUrl)) return false;
  http.addHeader("Content-Type", "application/json");
  String esc = eventText;
  esc.replace("\"", "'");
  String body = "{\"device\":\"DST-210\",\"event\":\"" + esc + "\"}";
  int code = http.POST(body);
  http.end();
  return code >= 200 && code < 300;
}

void begin() {}

void loop() {
  if (!WebPortal::radioActive()) {
    if (s_scpiUp) { s_scpiSrv.stop(); s_scpiUp = false; }
    if (s_mqCli.connected()) s_mqCli.stop();
    return;
  }
  if (!s_scpiUp) {
    s_scpiSrv.begin();
    s_scpiSrv.setNoDelay(true);
    s_scpiUp = true;
  }
  if (s_scpiSrv.hasClient()) {
    if (s_scpiCli) s_scpiCli.stop();
    s_scpiCli = s_scpiSrv.available();
    s_scpiLine = "";
  }
  while (s_scpiCli && s_scpiCli.connected() && s_scpiCli.available()) {
    char c = (char)s_scpiCli.read();
    if (c == '\n' || c == '\r') {
      if (s_scpiLine.length()) { handleScpi(s_scpiLine); s_scpiLine = ""; }
    } else if (s_scpiLine.length() < 160) {
      s_scpiLine += c;
    }
  }

  // MQTT publish every 3 s when configured and on STA Wi-Fi
  if (!BridgeConfig::cfg.mqttHost.isEmpty() && WebPortal::staConnected()) {
    uint32_t now = millis();
    if (!s_mqCli.connected() && now - s_mqLastTry > 10000UL) {
      s_mqLastTry = now;
      mqConnect();
    }
    if (s_mqCli.connected() && now - s_mqLastPub > 3000UL) {
      s_mqLastPub = now;
      String base = BridgeConfig::cfg.mqttTopic;
      if (StateCache::lastMeterJson().length()) mqPublish(base + "/dmm", StateCache::lastMeterJson());
      if (StateCache::hasDs18b20()) mqPublish(base + "/temp", String(StateCache::ds18b20Raw() / 16.0, 2));
      if (StateCache::lastApp().length()) mqPublish(base + "/app", StateCache::lastApp());
    }
  }
}

}  // namespace NetServices
