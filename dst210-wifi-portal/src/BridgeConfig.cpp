#include "BridgeConfig.h"
#include "config.h"
#include <Preferences.h>

namespace BridgeConfig {

BridgeSettings cfg;
static Preferences prefs;

void resetDefaults() {
  cfg.apSsid = DEFAULT_AP_SSID;
  cfg.apPass = DEFAULT_AP_PASS;
  cfg.staSsid = "";
  cfg.staPass = "";
  cfg.host = DEFAULT_MDNS_HOST;
  cfg.radioFollow = true;
  cfg.pin = "";
  cfg.mqttHost = "";
  cfg.mqttPort = 1883;
  cfg.mqttUser = "";
  cfg.mqttPass = "";
  cfg.mqttTopic = "dst210";
  cfg.webhookUrl = "";
  cfg.ds18b20On = false;
}

void load() {
  resetDefaults();
  if (!prefs.begin("dst210", true)) return;
  cfg.apSsid = prefs.getString("apSsid", DEFAULT_AP_SSID);
  cfg.apPass = prefs.getString("apPass", DEFAULT_AP_PASS);
  cfg.staSsid = prefs.getString("staSsid", "");
  cfg.staPass = prefs.getString("staPass", "");
  cfg.host = prefs.getString("host", DEFAULT_MDNS_HOST);
  cfg.radioFollow = prefs.getBool("rFollow", true);
  cfg.pin = prefs.getString("pin", "");
  cfg.mqttHost = prefs.getString("mqHost", "");
  cfg.mqttPort = prefs.getUShort("mqPort", 1883);
  cfg.mqttUser = prefs.getString("mqUser", "");
  cfg.mqttPass = prefs.getString("mqPass", "");
  cfg.mqttTopic = prefs.getString("mqTop", "dst210");
  cfg.webhookUrl = prefs.getString("whUrl", "");
  cfg.ds18b20On = prefs.getBool("ds18On", false);
  prefs.end();
  if (cfg.apSsid.isEmpty()) cfg.apSsid = DEFAULT_AP_SSID;
  if (cfg.host.isEmpty()) cfg.host = DEFAULT_MDNS_HOST;
  if (cfg.mqttTopic.isEmpty()) cfg.mqttTopic = "dst210";
  if (cfg.mqttPort == 0) cfg.mqttPort = 1883;
  if (cfg.apPass.length() > 0 && cfg.apPass.length() < 8) cfg.apPass = DEFAULT_AP_PASS;
}

void save() {
  if (!prefs.begin("dst210", false)) return;
  prefs.putString("apSsid", cfg.apSsid);
  prefs.putString("apPass", cfg.apPass);
  prefs.putString("staSsid", cfg.staSsid);
  prefs.putString("staPass", cfg.staPass);
  prefs.putString("host", cfg.host);
  prefs.putBool("rFollow", cfg.radioFollow);
  prefs.putString("pin", cfg.pin);
  prefs.putString("mqHost", cfg.mqttHost);
  prefs.putUShort("mqPort", cfg.mqttPort);
  prefs.putString("mqUser", cfg.mqttUser);
  prefs.putString("mqPass", cfg.mqttPass);
  prefs.putString("mqTop", cfg.mqttTopic);
  prefs.putString("whUrl", cfg.webhookUrl);
  prefs.putBool("ds18On", cfg.ds18b20On);
  prefs.end();
}

}  // namespace BridgeConfig
