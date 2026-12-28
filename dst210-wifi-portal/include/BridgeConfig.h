#pragma once

#include <Arduino.h>

struct BridgeSettings {
  String apSsid;
  String apPass;
  String staSsid;
  String staPass;
  String host;
  bool radioFollow;
  String pin;           // optional portal PIN (empty = disabled)
  String mqttHost;
  uint16_t mqttPort;
  String mqttUser;
  String mqttPass;
  String mqttTopic;
  String webhookUrl;
  bool ds18b20On;
};

namespace BridgeConfig {
  extern BridgeSettings cfg;
  void load();
  void save();
  void resetDefaults();
}
