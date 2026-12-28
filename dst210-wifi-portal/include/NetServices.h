#pragma once

#include <Arduino.h>

namespace NetServices {
  void begin();
  void loop();
  bool sendWebhook(const String& eventText);
}
