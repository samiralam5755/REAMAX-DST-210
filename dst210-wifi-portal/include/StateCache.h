#pragma once

#include <Arduino.h>
#include <functional>

namespace StateCache {
  void ingest(const char* line);
  void replay(const std::function<void(const String&)>& sendFn);
  bool dstOnline();
  bool dstWifiOn();
  bool hasDstTick();
  const String& dstFw();
  const String& lastApp();
  const String& lastMeterJson();
  double lastDmmValue();
  const String& lastDmmUnit();
  const String& lastDmmAc();
  int32_t lastScopeVppMv();
  int32_t lastScopeVrmsMv();
  uint16_t lastScopeDutyPm();
  bool hasDs18b20();
  int16_t ds18b20Raw();
  void setDs18b20(int16_t raw);
  uint32_t lastRxMs();
}
