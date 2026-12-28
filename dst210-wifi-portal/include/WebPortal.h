#pragma once

#include <Arduino.h>

namespace WebPortal {
  void begin();
  void loop();
  void broadcastLine(const char* line);
  bool radioActive();
  bool staConnected();
  String staIp();
  String apIp();
  uint8_t wsClients();
}
