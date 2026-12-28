# REAMAX™ DST-210 Wi-Fi Bridge & Lab Portal (`ESP32-C3`)

> **Proprietary Software — All Rights Reserved (NOT Open Source)**  
> Companion ESP32-C3 SuperMini bridge and offline Web Portal for **REAMAX™ DST-210**. Redistribution, sublicensing, or derivative works are not permitted without written authorization.

For the complete **A-to-Z hardware wiring guide, pinout diagram, safety warnings, and full handheld + portal feature reference**, see the main repository **[README.md](../README.md)**.

---

## Quick Pinout (`ESP32-C3 SuperMini` ↔ `DST-210` & 3.3 V Aux Header)

> Connect **ONLY** to MCU-side pads (`AT32F403A LQFP-100`). Never connect to the isolated SD7501 multimeter side or `VDDA` Pin 22.

| ESP32-C3 Pin | Connects To | Function |
|---|---|---|
| `GPIO7` | DST-210 **`PB10`** (`USART3_TX`) | Bridge RX (`460800` 8N1, `16 KB` buffer) |
| `GPIO6` | DST-210 **`PB11`** (`USART3_RX`) | Bridge TX (clean boot pin) |
| `3V3` / `GND` | **`VDD` Pin 50** / **`VSS` Pin 49** | Add **100–470 µF** cap near ESP32-C3 |
| `GPIO4` / `GPIO5` | Target `SDA` / `SCL` (3.3 V) | I2C Scanner & Register R/W |
| `GPIO20` / `GPIO21` | Target `TX` / `RX` (3.3 V) | Aux UART0 Terminal (`1200–921600`, baud selectable from DST-210 & Web) |
| `GPIO10` | Target PWM In (3.3 V) | Aux PWM Output (`1 Hz – 40 kHz`, `0–100%` duty) |
| `GPIO3` | DS18B20 `DQ` (4.7 kΩ PU) | Optional external temp probe → DMM Pos 7 |
| `GPIO8` | Onboard Blue LED | Status indicator (active LOW) |

---

## Portal Highlights

- **Default Wi-Fi AP:** **`REAMAX-DST-210`** · Password: **`reamax210`**
- **URLs:** `http://192.168.4.1/` · `http://reamax-dst210.local/` · `/wifi` · **`/update`** (OTA)
- **Tear-Free Delta Screen Mirror:** Double-buffered `320×240` RGB565 RLE mirror with FNV-1a dirty-row skip, `Fast skip` delta mode, and automatic resync watchdog.
- **1.375 MB LittleFS Storage:** Offline DMM CSV logging (`/logs/`), named Scope captures (`/caps/`), snapshots (`/reps/`), synced directly to the **on-device DST-210 ESP Lab Gallery** with syntax-colored JSON/CSV paging.
- **Live ESP Lab Bridge:** Handles on-device I2C scans, live Aux UART0 baud switching (`esp_uart_baud`), PWM updates, and paged LittleFS list/view replies.
- **Reliable Scope Capture Fetch:** `1024`-pt CRC-32 chunk downloads with `capbusy` pacing, screen-mirror yield, and retry logic.
- **Branded Exports & Automation:** Multi-page colorful **PDF 1.4**, **CSV**, **PNG**, **SCPI `:5025`**, **MQTT / Webhook**, optional **Web PIN lock**, and **PWA** install.
- **Clean & Locked-Down:** Zero Demo/fake mode, no raw command sender/protocol console, `peek` disabled over Wi-Fi/UART3.

---

## Build, Embed & Flash

```powershell
python tools\embed_web.py
pio run -e esp32c3 -t upload
```

For wireless updates after initial flash, upload `.pio\build\esp32c3\firmware.bin` via **`http://192.168.4.1/update`**.
