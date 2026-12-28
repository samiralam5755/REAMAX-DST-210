#include "AuxTools.h"
#include "BridgeConfig.h"
#include "StateCache.h"
#include "UartBridge.h"
#include "config.h"

#include <ArduinoJson.h>
#include <Wire.h>

namespace AuxTools {

static AuxRxCallback s_rxCb = nullptr;
static bool s_i2cInit = false;
static uint32_t s_i2cFreq = 100000;
static uint32_t s_auxBaud = 115200;
static uint8_t s_auxBuf[128];
static uint8_t s_auxN = 0;
static uint32_t s_auxMs = 0;

static bool s_pwmOn = false;
static uint32_t s_pwmFreq = 1000;
static uint8_t s_pwmDuty = 50;

// ---- Common I2C address lookup table ----
static const char* i2cHint(uint8_t a) {
  switch (a) {
    case 0x20: case 0x21: case 0x22: case 0x24: case 0x25: case 0x26: case 0x27: return "PCF8574/LCD/MCP23017";
    case 0x23: return "BH1750 / PCF8574";
    case 0x38: case 0x39: return "AHT10/20/TSL2561";
    case 0x3C: case 0x3D: return "SSD1306/SH1106 OLED";
    case 0x40: return "INA219/HTU21D/PCA9685";
    case 0x44: case 0x45: return "SHT3x/SHT4x";
    case 0x48: case 0x49: case 0x4A: case 0x4B: return "ADS1115/LM75/TMP102";
    case 0x50: case 0x51: case 0x52: case 0x53: case 0x57: return "AT24Cxx EEPROM";
    case 0x5A: return "MLX90614/MPR121";
    case 0x68: return "DS3231/MPU6050/MPU9250";
    case 0x69: return "MPU6050/ICM-20948";
    case 0x76: case 0x77: return "BME280/BMP280/BMP180";
    default: return "";
  }
}

static void ensureI2c(uint32_t freqHz) {
  if (freqHz != 100000 && freqHz != 400000) freqHz = 100000;
  if (!s_i2cInit || s_i2cFreq != freqHz) {
    if (s_i2cInit) Wire.end();
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, freqHz);
    Wire.setTimeOut(30);
    s_i2cInit = true;
    s_i2cFreq = freqHz;
  }
}

String i2cScanJson(uint32_t freqHz) {
  ensureI2c(freqHz);
  JsonDocument doc;
  doc["sda"] = PIN_I2C_SDA;
  doc["scl"] = PIN_I2C_SCL;
  doc["freq"] = s_i2cFreq;
  JsonArray devs = doc["devices"].to<JsonArray>();
  for (uint8_t a = 0x03; a <= 0x77; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission(true) == 0) {
      JsonObject o = devs.add<JsonObject>();
      o["addr"] = a;
      char hx[6];
      snprintf(hx, sizeof(hx), "0x%02X", a);
      o["hex"] = hx;
      o["hint"] = i2cHint(a);
    }
  }
  String out;
  serializeJson(doc, out);
  return out;
}

String i2cReadWriteJson(uint8_t addr, bool hasReg, uint8_t reg, uint8_t readLen, const uint8_t* writeBuf, uint8_t writeLen) {
  ensureI2c(s_i2cFreq);
  JsonDocument doc;
  doc["addr"] = addr;
  uint8_t err = 0;
  if (hasReg || writeLen > 0) {
    Wire.beginTransmission(addr);
    if (hasReg) Wire.write(reg);
    for (uint8_t i = 0; i < writeLen; i++) Wire.write(writeBuf[i]);
    err = Wire.endTransmission(readLen == 0);
  }
  if (err != 0) {
    doc["ok"] = false;
    doc["err"] = err;
    String out;
    serializeJson(doc, out);
    return out;
  }
  if (readLen > 64) readLen = 64;
  String hx;
  if (readLen > 0) {
    size_t got = Wire.requestFrom((int)addr, (int)readLen);
    hx.reserve(got * 2);
    static const char H[] = "0123456789ABCDEF";
    while (Wire.available()) {
      uint8_t b = (uint8_t)Wire.read();
      hx += H[b >> 4];
      hx += H[b & 15];
    }
  }
  doc["ok"] = true;
  doc["data"] = hx;
  String out;
  serializeJson(doc, out);
  return out;
}

static bool i2cAck(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission(true) == 0;
}

static bool i2cReadU16BE(uint8_t addr, uint8_t reg, uint16_t& val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, 2) != 2) return false;
  uint8_t hi = (uint8_t)Wire.read();
  uint8_t lo = (uint8_t)Wire.read();
  val = (uint16_t)((hi << 8) | lo);
  return true;
}

String eepromReadJson(uint8_t baseAddr, uint32_t sizeBytes, uint32_t offset, uint16_t readLen, bool twoByteAddr) {
  ensureI2c(s_i2cFreq);
  JsonDocument doc;
  if (baseAddr < 0x50 || baseAddr > 0x57) baseAddr = 0x50;
  if (sizeBytes < 128) sizeBytes = 256;
  if (sizeBytes > 65536) sizeBytes = 65536;
  if (offset >= sizeBytes) offset = 0;
  if (readLen == 0) readLen = 64;
  if (readLen > 128) readLen = 128;
  if (offset + readLen > sizeBytes) readLen = (uint16_t)(sizeBytes - offset);

  String hx;
  hx.reserve(readLen * 2);
  static const char H[] = "0123456789ABCDEF";
  uint32_t pos = offset;
  uint16_t rem = readLen;
  bool ok = true;
  uint8_t err = 0;

  while (rem > 0) {
    uint8_t chunk = rem > 32 ? 32 : (uint8_t)rem;
    uint8_t devAddr = (!twoByteAddr && sizeBytes > 256)
      ? (uint8_t)((baseAddr & 0xF8) | ((pos >> 8) & 0x07))
      : baseAddr;
    Wire.beginTransmission(devAddr);
    if (twoByteAddr) {
      Wire.write((uint8_t)((pos >> 8) & 0xFF));
      Wire.write((uint8_t)(pos & 0xFF));
    } else {
      Wire.write((uint8_t)(pos & 0xFF));
    }
    err = Wire.endTransmission(false);
    if (err != 0) { ok = false; break; }
    size_t got = Wire.requestFrom((int)devAddr, (int)chunk);
    if (got == 0) { ok = false; err = 4; break; }
    while (Wire.available() && rem > 0) {
      uint8_t b = (uint8_t)Wire.read();
      hx += H[b >> 4];
      hx += H[b & 15];
      pos++;
      rem--;
    }
  }
  doc["ok"] = ok;
  doc["addr"] = baseAddr;
  doc["size"] = sizeBytes;
  doc["off"] = offset;
  doc["len"] = (uint16_t)(pos - offset);
  if (!ok) doc["err"] = err;
  doc["data"] = hx;
  String out;
  serializeJson(doc, out);
  return out;
}

String sensorsReadJson() {
  ensureI2c(s_i2cFreq);
  JsonDocument doc;
  doc["ok"] = true;
  if (StateCache::hasDs18b20()) {
    doc["ds18b20C"] = StateCache::ds18b20Raw() / 16.0;
  }
  JsonObject ina = doc["ina219"].to<JsonObject>();
  bool hasIna = false;
  static const uint8_t INA_ADDRS[] = { 0x40, 0x41, 0x44, 0x45 };
  for (uint8_t a : INA_ADDRS) {
    if (!i2cAck(a)) continue;
    uint16_t cfg = 0, shunt = 0, bus = 0;
    if (i2cReadU16BE(a, 0x00, cfg) && i2cReadU16BE(a, 0x01, shunt) && i2cReadU16BE(a, 0x02, bus)) {
      if (cfg == 0xFFFF || cfg == 0x0000) continue;
      // Only accept if plausible INA219 mode bits (1..7)
      float vBus = ((bus >> 3) * 4) * 0.001f;
      float vShuntMv = ((int16_t)shunt) * 0.01f;
      float currMa = vShuntMv / 0.1f;  // assumes standard 0.1 ohm shunt (R100)
      ina["addr"] = a;
      ina["vBus"] = vBus;
      ina["vShuntMv"] = vShuntMv;
      ina["currMa"] = currMa;
      ina["mw"] = vBus * currMa;
      hasIna = true;
      break;
    }
  }
  ina["found"] = hasIna;

  JsonObject ads = doc["ads1115"].to<JsonObject>();
  bool hasAds = false;
  static const float ADS_LSB_MV[8] = { 0.1875f, 0.125f, 0.0625f, 0.03125f, 0.015625f, 0.0078125f, 0.0078125f, 0.0078125f };
  for (uint8_t a = 0x48; a <= 0x4B; a++) {
    if (!i2cAck(a)) continue;
    uint16_t conv = 0, cfg = 0;
    if (i2cReadU16BE(a, 0x01, cfg) && i2cReadU16BE(a, 0x00, conv)) {
      if (cfg == 0xFFFF) continue;
      uint8_t pga = (uint8_t)((cfg >> 9) & 0x07);
      ads["addr"] = a;
      ads["raw"] = (int16_t)conv;
      ads["cfg"] = cfg;
      ads["mv"] = ((int16_t)conv) * ADS_LSB_MV[pga];
      hasAds = true;
      break;
    }
  }
  ads["found"] = hasAds;

  String out;
  serializeJson(doc, out);
  return out;
}

// ---- Aux UART0 (GPIO20 RX, GPIO21 TX) ----
void auxUartSetBaud(uint32_t baud) {
  if (baud < 1200) baud = 1200;
  if (baud > 921600) baud = 921600;
  s_auxBaud = baud;
  Serial0.end();
  Serial0.setRxBufferSize(1024);
  Serial0.begin(s_auxBaud, SERIAL_8N1, PIN_AUX_RX, PIN_AUX_TX);
}

uint32_t auxUartBaud() { return s_auxBaud; }

size_t auxUartWrite(const uint8_t* data, size_t len) {
  if (!data || len == 0) return 0;
  return Serial0.write(data, len);
}

static void flushAuxRx() {
  if (!s_auxN || !s_rxCb) { s_auxN = 0; return; }
  static const char H[] = "0123456789abcdef";
  char out[128 * 2 + 48];
  char* p = out + sprintf(out, "{\"t\":\"auxrx\",\"baud\":%lu,\"h\":\"", (unsigned long)s_auxBaud);
  for (uint8_t i = 0; i < s_auxN; i++) { *p++ = H[s_auxBuf[i] >> 4]; *p++ = H[s_auxBuf[i] & 15]; }
  strcpy(p, "\"}");
  s_rxCb(out);
  s_auxN = 0;
}

// ---- Aux PWM (GPIO10, LEDC ch0) ----
void pwmSet(bool on, uint32_t freqHz, uint8_t dutyPct) {
  if (freqHz < 1) freqHz = 1;
  if (freqHz > 40000) freqHz = 40000;
  if (dutyPct > 100) dutyPct = 100;
  s_pwmOn = on;
  s_pwmFreq = freqHz;
  s_pwmDuty = dutyPct;
  if (!on) {
    ledcDetachPin(PIN_AUX_PWM);
    pinMode(PIN_AUX_PWM, OUTPUT);
    digitalWrite(PIN_AUX_PWM, LOW);
    return;
  }
  uint8_t res = freqHz > 20000 ? 10 : 12;
  uint32_t maxDuty = (1u << res) - 1u;
  ledcSetup(0, freqHz, res);
  ledcAttachPin(PIN_AUX_PWM, 0);
  ledcWrite(0, (maxDuty * dutyPct) / 100u);
}

bool pwmOn() { return s_pwmOn; }
uint32_t pwmFreq() { return s_pwmFreq; }
uint8_t pwmDuty() { return s_pwmDuty; }

// ---- Lightweight bit-banged DS18B20 (GPIO3, non-blocking conversion) ----
static bool owReset() {
  pinMode(PIN_DS18B20, OUTPUT);
  digitalWrite(PIN_DS18B20, LOW);
  delayMicroseconds(480);
  pinMode(PIN_DS18B20, INPUT_PULLUP);
  delayMicroseconds(70);
  bool pres = (digitalRead(PIN_DS18B20) == LOW);
  delayMicroseconds(410);
  return pres;
}

static void owWriteBit(uint8_t b) {
  noInterrupts();
  pinMode(PIN_DS18B20, OUTPUT);
  digitalWrite(PIN_DS18B20, LOW);
  if (b) { delayMicroseconds(6); pinMode(PIN_DS18B20, INPUT_PULLUP); interrupts(); delayMicroseconds(64); }
  else   { delayMicroseconds(60); pinMode(PIN_DS18B20, INPUT_PULLUP); interrupts(); delayMicroseconds(10); }
}

static uint8_t owReadBit() {
  noInterrupts();
  pinMode(PIN_DS18B20, OUTPUT);
  digitalWrite(PIN_DS18B20, LOW);
  delayMicroseconds(6);
  pinMode(PIN_DS18B20, INPUT_PULLUP);
  delayMicroseconds(9);
  uint8_t r = digitalRead(PIN_DS18B20) ? 1 : 0;
  interrupts();
  delayMicroseconds(55);
  return r;
}

static void owWriteByte(uint8_t v) {
  for (uint8_t i = 0; i < 8; i++) owWriteBit((v >> i) & 1);
}

static uint8_t owReadByte() {
  uint8_t v = 0;
  for (uint8_t i = 0; i < 8; i++) v |= (owReadBit() << i);
  return v;
}

static uint8_t owCrc8(const uint8_t* data, uint8_t len) {
  uint8_t crc = 0;
  for (uint8_t i = 0; i < len; i++) {
    uint8_t b = data[i];
    for (uint8_t k = 0; k < 8; k++) {
      uint8_t mix = (crc ^ b) & 1;
      crc >>= 1;
      if (mix) crc ^= 0x8C;
      b >>= 1;
    }
  }
  return crc;
}

static uint8_t s_dsPhase = 0;
static uint32_t s_dsTimer = 0;

static void pollDs18b20() {
  if (!BridgeConfig::cfg.ds18b20On) return;
  uint32_t now = millis();
  if (s_dsPhase == 0 && now - s_dsTimer >= 2000UL) {
    s_dsTimer = now;
    if (owReset()) {
      owWriteByte(0xCC);  // Skip ROM
      owWriteByte(0x44);  // Convert T
      s_dsPhase = 1;
    }
  } else if (s_dsPhase == 1 && now - s_dsTimer >= 800UL) {
    s_dsPhase = 0;
    if (owReset()) {
      owWriteByte(0xCC);
      owWriteByte(0xBE);  // Read Scratchpad
      uint8_t sp[9];
      for (uint8_t i = 0; i < 9; i++) sp[i] = owReadByte();
      if (owCrc8(sp, 8) == sp[8]) {
        int16_t raw = (int16_t)((sp[1] << 8) | sp[0]);
        if (raw >= -55 * 16 && raw <= 125 * 16) {
          StateCache::setDs18b20(raw);
          UartBridge::sendTemp(raw);
        }
      }
    }
  }
}

void begin(AuxRxCallback onAuxRx) {
  s_rxCb = onAuxRx;
  Serial0.setRxBufferSize(1024);
  Serial0.begin(s_auxBaud, SERIAL_8N1, PIN_AUX_RX, PIN_AUX_TX);
  pinMode(PIN_AUX_PWM, OUTPUT);
  digitalWrite(PIN_AUX_PWM, LOW);
}

void loop() {
  while (Serial0.available() > 0) {
    int c = Serial0.read();
    if (c < 0) break;
    if (!s_auxN) s_auxMs = millis();
    s_auxBuf[s_auxN++] = (uint8_t)c;
    if (s_auxN >= sizeof(s_auxBuf)) flushAuxRx();
  }
  if (s_auxN && millis() - s_auxMs >= 60UL) flushAuxRx();
  pollDs18b20();
}

}  // namespace AuxTools
