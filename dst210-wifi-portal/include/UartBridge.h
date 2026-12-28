#pragma once

#include <Arduino.h>

typedef void (*LineCallback)(const char* line);

namespace UartBridge {
  void begin(LineCallback onLine);
  void poll();
  bool sendLine(const char* line);
  bool sendWifiHeartbeat(const char* apSsid, const char* staIp);
  bool sendTemp(int16_t raw16);
  bool allowCommand(const char* line, int32_t& outId, bool& outBlockedPeek);
  uint32_t rxBytes();
  uint32_t txBytes();
  uint32_t linesRx();
  uint32_t droppedLines();
}
