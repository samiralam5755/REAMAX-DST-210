#include "UartBridge.h"
#include "config.h"
#include <ArduinoJson.h>
#include <string.h>

namespace UartBridge {

static LineCallback s_cb = nullptr;
static char s_buf[DST_LINE_MAX];
static uint16_t s_len = 0;
static bool s_overflow = false;
static uint32_t s_rxBytes = 0;
static uint32_t s_txBytes = 0;
static uint32_t s_linesRx = 0;
static uint32_t s_dropped = 0;

void begin(LineCallback onLine) {
  s_cb = onLine;
  s_len = 0;
  s_overflow = false;
  Serial1.setRxBufferSize(DST_UART_RX_BUF);
  Serial1.setTxBufferSize(DST_UART_TX_BUF);
  Serial1.begin(DST_UART_BAUD, SERIAL_8N1, PIN_DST_RX, PIN_DST_TX);
}

void poll() {
  while (Serial1.available() > 0) {
    int c = Serial1.read();
    if (c < 0) break;
    s_rxBytes++;
    if (c == '\n' || c == '\r') {
      if (s_overflow) {
        s_overflow = false;
        s_len = 0;
        s_dropped++;
        continue;
      }
      if (s_len > 0) {
        s_buf[s_len] = '\0';
        s_linesRx++;
        if (s_cb) s_cb(s_buf);
        s_len = 0;
      }
    } else if (!s_overflow) {
      if (s_len < DST_LINE_MAX - 1) {
        s_buf[s_len++] = (char)c;
      } else {
        s_overflow = true;
      }
    }
  }
}

bool sendLine(const char* line) {
  if (!line || !line[0]) return false;
  size_t n = strlen(line);
  size_t w = Serial1.write((const uint8_t*)line, n);
  w += Serial1.write((uint8_t)'\n');
  s_txBytes += w;
  return w == n + 1;
}

bool sendWifiHeartbeat(const char* apSsid, const char* staIp) {
  JsonDocument doc;
  doc["t"] = "wifi";
  doc["name"] = apSsid ? apSsid : DEFAULT_AP_SSID;
  doc["ip"] = staIp ? staIp : "";
  String out;
  serializeJson(doc, out);
  return sendLine(out.c_str());
}

bool sendTemp(int16_t raw16) {
  char buf[48];
  snprintf(buf, sizeof(buf), "{\"t\":\"temp\",\"raw\":%d}", (int)raw16);
  return sendLine(buf);
}

bool allowCommand(const char* line, int32_t& outId, bool& outBlockedPeek) {
  outId = 0;
  outBlockedPeek = false;
  if (!line || line[0] != '{') return false;
  JsonDocument doc;
  if (deserializeJson(doc, line) != DeserializationError::Ok) return false;
  const char* t = doc["t"] | "";
  if (strcmp(t, "cmd") != 0) return false;
  outId = doc["id"] | 0;
  const char* action = doc["do"] | "";
  if (!action[0]) return false;
  // Security: never allow arbitrary flash/RAM memory peeks over Wi-Fi
  if (strcmp(action, "peek") == 0) {
    outBlockedPeek = true;
    return false;
  }
  return true;
}

uint32_t rxBytes() { return s_rxBytes; }
uint32_t txBytes() { return s_txBytes; }
uint32_t linesRx() { return s_linesRx; }
uint32_t droppedLines() { return s_dropped; }

}  // namespace UartBridge
