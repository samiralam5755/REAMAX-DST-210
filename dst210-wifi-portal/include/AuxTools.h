#pragma once

#include <Arduino.h>

typedef void (*AuxRxCallback)(const char* jsonLine);

namespace AuxTools {
  void begin(AuxRxCallback onAuxRx);
  void loop();

  // Hardware I2C Scanner & Register R/W (GPIO4 SDA, GPIO5 SCL)
  String i2cScanJson(uint32_t freqHz = 100000);
  String i2cReadWriteJson(uint8_t addr, bool hasReg, uint8_t reg, uint8_t readLen, const uint8_t* writeBuf, uint8_t writeLen);

  // 24Cxx I2C EEPROM Reader (24C02..24C512) & I2C/1-Wire Sensor Auto-Detect
  String eepromReadJson(uint8_t baseAddr, uint32_t sizeBytes, uint32_t offset, uint16_t readLen, bool twoByteAddr);
  String sensorsReadJson();

  // Auxiliary External UART0 Terminal / Packet Injector (GPIO20 RX, GPIO21 TX)
  void auxUartSetBaud(uint32_t baud);
  uint32_t auxUartBaud();
  size_t auxUartWrite(const uint8_t* data, size_t len);

  // Auxiliary PWM Output (GPIO10 LEDC)
  void pwmSet(bool on, uint32_t freqHz, uint8_t dutyPct);
  bool pwmOn();
  uint32_t pwmFreq();
  uint8_t pwmDuty();
}
