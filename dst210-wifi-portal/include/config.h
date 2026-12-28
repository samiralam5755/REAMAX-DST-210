#pragma once

#include <Arduino.h>

// Firmware identity
#define PORTAL_FW_NAME      "REAMAX-DST-210"
#define PORTAL_FW_VERSION   "2.5.0"

// ---- UART1 link to FNIRSI DST-210 (USART3 pads: PB10 TX, PB11 RX) ----
//   DST-210 PB10 (TX)  --->  ESP32-C3 PIN_DST_RX (GPIO7)
//   DST-210 PB11 (RX)  <---  ESP32-C3 PIN_DST_TX (GPIO6)
//   DST-210 MCU GND    <-->  ESP32-C3 GND
#ifndef PIN_DST_RX
#define PIN_DST_RX          7
#endif
#ifndef PIN_DST_TX
#define PIN_DST_TX          6
#endif
#define DST_UART_BAUD       460800
#define DST_UART_RX_BUF     16384           // 16 KB so fast RLE screen frames never overflow
#define DST_UART_TX_BUF     1024
#define DST_LINE_MAX        4096

// ---- Free ESP32-C3 SuperMini Auxiliary Engineer I/O (3.3V LOGIC ONLY!) ----
#ifndef PIN_I2C_SDA
#define PIN_I2C_SDA         4
#endif
#ifndef PIN_I2C_SCL
#define PIN_I2C_SCL         5
#endif
// UART0 is completely free because native USB-C handles CDC (ARDUINO_USB_CDC_ON_BOOT=1)
#ifndef PIN_AUX_RX
#define PIN_AUX_RX          20
#endif
#ifndef PIN_AUX_TX
#define PIN_AUX_TX          21
#endif
#ifndef PIN_AUX_PWM
#define PIN_AUX_PWM         10
#endif
#ifndef PIN_DS18B20
#define PIN_DS18B20         3
#endif

// ---- Status LED (ESP32-C3 SuperMini onboard blue LED is GPIO8, active LOW) ----
#ifndef PIN_STATUS_LED
#define PIN_STATUS_LED      8
#endif
#ifndef STATUS_LED_ACTIVE_LOW
#define STATUS_LED_ACTIVE_LOW 1
#endif

// ---- Network defaults ----
#define DEFAULT_AP_SSID     "REAMAX-DST-210"
#define DEFAULT_AP_PASS     "reamax210"     // >= 8 chars for WPA2 (empty = open)
#define DEFAULT_MDNS_HOST   "reamax-dst210" // http://reamax-dst210.local/
#define HTTP_PORT           80
#define WS_PORT             81
#define DNS_PORT            53
#define SCPI_PORT           5025

// ---- Timing ----
#define WIFI_HEARTBEAT_MS   10000UL
#define STA_CONNECT_TIMEOUT 15000UL
#define DST_TICK_TIMEOUT_MS 12000UL
#define SCR_BATCH_MAX_BYTES 2048
#define SCR_BATCH_FLUSH_MS  15UL
