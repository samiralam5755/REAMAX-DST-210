<div align="center">

<img src="assets/logo.jpg" alt="REAMAX™ DST-210 Logo" width="210" />

# REAMAX™ DST-210 Lab Suite

### Dual-Domain Handheld Instrument Firmware · ESP32-C3 Wireless Bridge · Windows 10/11 Desktop Studio

![License](https://img.shields.io/badge/License-MIT%20Open%20Source-22C55E?style=for-the-badge)
![Hardware](https://img.shields.io/badge/DST--210-AT32F403A%20%40%20240%20MHz-0077A8?style=for-the-badge)
![Bridge](https://img.shields.io/badge/Wi--Fi%20Bridge-ESP32--C3%20SuperMini-22C55E?style=for-the-badge)
![Desktop](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-0078D4?style=for-the-badge)
![Mode](https://img.shields.io/badge/Connectivity-Wi--Fi%20%2B%20USB%20COM-F59E0B?style=for-the-badge)

**© REAMAX™ — Open Source under the [MIT License](LICENSE).**  
**Upstream Credit:** Special thanks to **[zeromem0](https://github.com/zeromem0)** (**[aprecio](https://github.com/zeromem0/aprecio)**, MIT License) for the foundational DST-210 firmware components and hardware research.  
*Contributions, forks, custom hardware mods, and bug reports are welcome!*

</div>

---

## What Is Included (Pre-Built Release + Full Source)

| Deliverable | Path | Purpose |
|---|---|---|
| **DST-210 Handheld Firmware** | `DST-210/APP_DST-210_V0.1.0_251030.bin` | Dual-boot REAMAX™ firmware update for FNIRSI DST-210 (V0.1.0 hardware, 1 MB Flash) |
| **ESP32-C3 Bridge Firmware** | `ESP32-C3/firmware.bin` *(+ `bootloader.bin`, `partitions.bin`)* | Wireless AP/STA bridge, standalone Web Portal (`192.168.4.1`), 1.375 MB LittleFS logger, I2C/EEPROM/Aux UART/PWM engine, OTA |
| **Windows 10/11 Desktop App** | `Windows_App/REAMAX_Studio.exe` | Single-file standalone PC suite (Wi-Fi + USB COM, 302-part SVG Pinout Reference, persistent profile) |
| **Integrity Checksums** | `SHA256SUMS.txt` | SHA-256 hashes for verifying downloaded binaries |
| **License** | `LICENSE` | MIT Open-Source License (with upstream attribution) |

> **Pre-Built Binaries & Full Source:** End users can flash the pre-built release binaries directly (no Python, Node.js, or PlatformIO needed). Developers can inspect, modify, and build everything from source below.

---

## System Architecture

```mermaid
flowchart LR
    subgraph HANDHELD["FNIRSI DST-210 (AT32F403A @ 240 MHz)"]
        FW["REAMAX™ Firmware\n(RUN + POWER)"]
        STK["Stock FNIRSI V0.1.0\n(Normal POWER)"]
        DAC["DAC1 Signal Gen\n(PA4)"]
        SC["1-CH Oscilloscope\n+ 256-pt FFT"]
        DMM["SD7501 DMM\n+ Instant Buzzer"]
        APPS["15 Offline Apps\n+ 302 IC Pinouts"]
    end

    subgraph BRIDGE["Internal ESP32-C3 SuperMini"]
        UART["UART1 @ 460800\n(GPIO6/7)"]
        LFS["1.375 MB LittleFS\nLogs & Captures"]
        AUX["Aux Hardware\nI2C 4/5 · UART 20/21\nPWM 10 · DS18B20 3"]
        PORTAL["Standalone Web Portal\n192.168.4.1 · OTA"]
    end

    subgraph CLIENTS["PC & Mobile Clients"]
        PHONE["Phone / Tablet Browser\n(Wi-Fi Direct, No App)"]
        WIN["REAMAX_Studio.exe\n(Windows 10/11 x64)"]
    end

    FW <-->|"USART3 PB10/PB11"| UART
    FW -->|"USB-C COM (CDC)"| WIN
    UART <--> PORTAL
    UART <--> LFS
    UART <--> AUX
    PORTAL <-->|"Wi-Fi AP / STA\nWS :81 + HTTP"| PHONE
    PORTAL <-->|"Wi-Fi Proxy\n/api/* + WS :81"| WIN
```

---

## Dual-Boot Safety Flow

```mermaid
flowchart TD
    PWR["Press DST-210 Power"] --> CHK{"Holding RUN button?"}
    CHK -->|"No (Normal POWER)"| STOCK["Stock FNIRSI V0.1.0\n100% Untouched Default"]
    CHK -->|"Yes (RUN + POWER)"| RMX["REAMAX™ DST-210\n240 MHz · Wi-Fi + Glass UI"]
    RMX --> MODE["Menu / DMM / Scope / Gen\nWire ID / RS232 / Apps / Settings"]
```

---

## Hardware Wiring Guide (A to Z)

<div align="center">
  <img src="assets/REAMAX%20DST-210%20Wiring%20With%20ESP32-C3.png" alt="REAMAX™ DST-210 Wiring Diagram with ESP32-C3 SuperMini" width="100%" />
  <br/>
  <sub><b>Connection Diagram:</b> FNIRSI DST-210 (AT32F403A LQFP-100) ↔ ESP32-C3 SuperMini</sub>
</div>

> **CRITICAL SAFETY & ISOLATION WARNING**
> - Connect the ESP32-C3 **ONLY** to the **MCU / USB-C ground domain** of the DST-210 (`AT32F403A LQFP-100`).
> - **NEVER** wire ESP32-C3 pins to the isolated `SD7501` multimeter domain.
> - **NEVER** power ESP32-C3 from **`VDDA` (Pin 22)** — analog rail noise/dropout degrades ADC accuracy and resets the MCU.
> - **CRITICAL OSCILLOSCOPE / MAINS SAFETY WARNING:** Wi-Fi mode removes the PC from the circuit, **but it does NOT isolate the BNC oscilloscope input.** The BNC ground is tied directly to the MCU ground and USB-C connector shell — **NEVER connect the scope probe to AC mains**, even in Wi-Fi mode, or the USB connector and internal electronics can become **LIVE**. **Only the SD7501 multimeter side is isolated.** Use only the isolated multimeter inputs for mains voltage measurements (within device ratings).
> - All ESP32-C3 Aux GPIOs are **3.3 V logic ONLY**.

### Core Internal Link (AT32F403A LQFP-100 ↔ ESP32-C3 SuperMini)

| Signal | DST-210 MCU Pin | ESP32-C3 Pin | Notes |
|---|---|---|---|
| **UART TX → RX** | **`PB10`** (`USART3_TX`) | **`GPIO7`** (`UART1_RX`) | `460800` baud 8N1 |
| **UART RX ← TX** | **`PB11`** (`USART3_RX`) | **`GPIO6`** (`UART1_TX`) | Clean boot pin (no ROM spam) |
| **3.3 V Power** | **`VDD` (Pin 50)** *(or dedicated ≥ 500 mA 3.3 V LDO)* | **`3V3`** | Add **100–470 µF** low-ESR cap across `3V3`/`GND` near ESP32-C3 |
| **Ground** | **`VSS` (Pin 49)** | **`GND`** | Short solid MCU-side return (NOT multimeter COM) |

### Optional Auxiliary Engineer I/O Header (3.3 V Only)

| ESP32-C3 Pin | External Target | Unlocked Feature |
|---|---|---|
| **`GPIO4`** | Target **`SDA`** *(4.7 kΩ pull-up to 3.3 V)* | I2C Scanner, Reg R/W, **24Cxx EEPROM Reader**, INA219/ADS1115 |
| **`GPIO5`** | Target **`SCL`** *(4.7 kΩ pull-up to 3.3 V)* | I2C Scanner, Reg R/W, **24Cxx EEPROM Reader**, INA219/ADS1115 |
| **`GPIO20`** | Target **`TX`** | Aux UART0 Terminal RX (live on DST-210 LCD & Portal) |
| **`GPIO21`** | Target **`RX`** | Aux UART0 Terminal TX (ASCII / HEX send) |
| **`GPIO10`** | Target PWM Input | Aux PWM Generator (`1 Hz–40 kHz`), Servo & Duty Sweeps |
| **`GPIO3`** | `DS18B20` `DQ` *(4.7 kΩ pull-up to 3.3 V)* | External Temperature Probe (DMM Temp + Sensors tab) |
| **`GPIO8`** | Onboard Blue LED | Live Bridge Status |

### Pre-Power Checklist
1. Check continuity: ESP32-C3 `GND` ↔ AT32F403A `VSS` (Pin 49) — **open** to multimeter COM.
2. Confirm crossed UART: **`PB10 → GPIO7`** and **`PB11 ← GPIO6`**.
3. Verify `3V3 ≤ 3.6 V` and bulk decoupling capacitor (`100–470 µF`) soldered close to ESP32-C3.
4. Keep UART wires short (`< 8 cm`), away from the BNC front-end and switching inductor.
5. Hold **`RUN` + `POWER`** → confirm **`240 MHz [OK ✓]`** on the menu bar and Wi-Fi SSID **`REAMAX-DST-210`**. *(Normal `POWER` boots stock FNIRSI V0.1.0.)*

---

## Complete Feature Suite (A to Z)

### 1. Handheld Firmware (`REAMAX™ DST-210`)
- **Sapphire Glass UI & Boot:** Custom **REAMAX™** `2 s` splash, vector-icon cards, battery gauge next to `240 MHz [OK ✓]`, live flash-saved theme editable from Portal/Studio.
- **Oscilloscope Pro + Live FFT:** Luminous trace, `RUN`/`WAIT`/`STOP` badge, **Hold `MODE`** overlay (`Waveform` · `Parameter` · `Persistence` · live **256-pt Radix-2 Hanning FFT**).
- **DMM Pro + Instant Continuity:** Vertically centered digits (`V`, `Ω`, `Buzzer`, `Diode`, `Cap`, `Temp`, `Hz`, `mA`, `A`), hardware-interrupt **`PA8/EXTI8`** instant continuity buzzer mirrored to web audio.
- **Signal Generator (`DAC1 / PA4`):** Sine, Square, Triangle, Sawtooth, Rev-Saw, Pulse, White Noise, Staircase, ECG, TTL 9600 8N1.
- **Wire ID & RS232 Tester:** Rail/GND/polarity, auto baud, frame format, HEX/ASCII/Large views.
- **Battery & Charging Protection:** Full-screen animated charging view (`OK` dismisses to keep working), Low-Battery warning (`≤ 3.55 V`), cancellable `5 s` Critical Auto-Shutdown (`< 3.30 V`).
- **Settings (8 Rows, Flash-Saved):** `Wi-Fi`, `Beeper`, `Bright.` (`20–100%`), `Auto off` (`off / 5 / 10 / 30 min`), `Hands-off`, `Startup`, `Gen out`, `Buffer`.
- **`Apps` Hub (3 Pages · 15 Offline Tools):**
  - *Page 1 (Lab):* `UART Term`, `I2C Scan`, `Gallery` (LittleFS JSON/CSV viewer), **`IC Pinout` (`302` offline parts — `Hold MODE` search, `RUN` pin-function table)**, `PWM Out`.
  - *Page 2 (Color/Code):* `Resistor` (`4/5B`), `Inductor` (`4/5B`), `Val → Color` (`E24`), `SMD Code` (`3/4-digit`, `EIA-96`), `Cap Code`.
  - *Page 3 (Circuits):* `Ind Code`, `Ser/Par`, `Ohm Law`, `Volt Drop` (`AWG 10–30`), `Batt Calc` (`3D` glass battery + dynamic curve).

### 2. Web Portal (`http://192.168.4.1`) & `REAMAX_Studio.exe`
| Module | Features |
|---|---|
| **Overview** | Live connection metrics, quick instrument launcher, Wire ID summary, live mini waveform |
| **DMM Pro** | Live hero digits, bargraph, E24 resistor matcher, REL/Zero, Hold/Auto-Hold, dBm/dBV, custom `y=mx+b`, threshold alarms, **voice readout (jitter-gated)**, **DMM Drift & Stability Histogram (`Drift/min`, `σ`, Spread)**, multi-mode session PDF/CSV |
| **Scope Pro** | `Phosphor` & **`Phosphor Soft`** CRT persistence, `sin(x)/x`, Math (`LPF/HPF/MA5/dVdt/Env`), Overview Scrub Strip, Golden Mask, Cursors, **Interactive Hover Crosshair (`#idx`, `t`, `V`, `dV/dt`)**, **Peak/Valley/Glitch Analyzer** (clickable zoom table, Overshoot/Undershoot, Slew, Crest Factor), **A/B Waveform Compare (`Live − Ref`)**, **Voltage Histogram & Jitter (`σ`)**, **Auto Glitch Trap (`Watch & Save`)**, **Pin Markers/Annotations**, **1-Click `Full Diag Macro`**, `Open File` (`.csv`/`.json`), `1024`-pt chunked Capture Fetch |
| **FFT & Bode Plot** | Real-time FFT (`THD/SNR/SINAD/SFDR`, Top-5 peaks), Waterfall Spectrogram, **Dual Draggable `F1`/`F2` Cursors (`Δf`, `ΔdB`)**, Hover tooltip, **Bode Plot (Magnitude `dB` vs log-Freq, `Cal Ref`, auto `−3 dB` `fc`) + Recorded Sweep Replay (`1×/2×/4×` + scrub slider + CSV/JSON)** |
| **Protocol Decoder** | **Split View** (zoomed packet waveform + clickable table), **Auto-Baud Detector + Confidence %**, **`UART 8N1`**, **`Modbus RTU` (CRC-16)**, **`CAN / CAN-FD` (1-line bit-unstuffing, 11/29-bit ID, CRC-15)**, `IR NEC`, `WS2812`, `1-Wire`, `PWM`, plus **2–4 CH CSV/VCD Logic Import** for **`I2C/SMBus` (PEC CRC-8)** & **`SPI` (MOSI/MISO)** |
| **Generator** | DST-210 DAC1 live control + **Auto Frequency Sweep** (Log/Linear, Loop), ESP32-C3 `GPIO10` PWM, **Servo Sweep (`1–2 ms`)**, **Duty Sweep (`5–95%`)**, Automotive Injector/Ignition & Audio `1 kHz` presets |
| **Logger & Power** | IndexedDB persistent logger, live Wattmeter (`V×I`), `Wh`/`mAh`, Battery `R_int`, **1.375 MB LittleFS Offline Archive**, Black-Box Event Recorder |
| **Serial & ESP Lab** | Wire ID Inspector, Packet Diff, I2C Scanner & Reg R/W, Aux UART0 Terminal, **24Cxx I2C EEPROM Reader (`24C02–24C512`, Hex dump, `.bin` backup & compare)**, **Sensor Auto-Detect (`DS18B20`, `INA219`, `ADS1115`)** |
| **Screen & Controls** | Tear-free `320×240` double-buffered delta LCD mirror, **Fullscreen mode (`F` / `Esc` / double-click)**, **`.webm` Video Recorder**, **`Device Controls`** (remote keypad, 8 Quick Apps, Quick Actions, Brightness `25/60/100%`, Buzzer) |
| **IC & Board Pinouts** *(Studio `.exe` only)* | Instant search across **302 real components**, zoomable procedural SVG diagrams, pin-number tables, **`Export SVG`** |
| **System & Theme** | Live theme customizer (syncs to DST-210 flash), Wi-Fi AP/STA setup, **PIN lock**, MQTT/Webhook alerts, SCPI TCP `:5025`, **OTA `/update`** |

> **Honest Hardware Physics Notes**
> - **Bode Plot:** DST-210 has **1 analog scope channel**, so Bode plots display genuine **Magnitude (`dB`) + `−3 dB` cutoff (`fc`)** via DAC1 sweep (no fabricated phase without a 2nd reference channel).
> - **Protocol Decoders:** Live 1-CH Scope probe natively decodes `UART`, `Modbus RTU`, `CAN/CAN-FD` (1-line), `IR NEC`, `WS2812`, `1-Wire`, and `PWM`. True simultaneous **`I2C/SMBus` (`SDA+SCL`)** and **`SPI` (`SCK+MOSI+MISO+CS`)** require importing a **2–4 CH `.csv`/`.vcd` logic file** (or using the live ESP32-C3 I2C/EEPROM tab on `GPIO4/5`).
> - **INA219 Readout:** Assumes standard `R100` (`0.1 Ω`) shunt resistor; verify I2C addresses aren't shared with `HTU21D`/`LM75`.

---

## Screenshots & Gallery

### Web Portal & `REAMAX_Studio.exe` (Windows 10/11 Desktop)

<table>
  <tr>
    <td align="center" width="50%"><img src="assets/Device%20gallery/full%20overview.png" width="100%" /><br/><sub><b>Overview Dashboard</b> &amp; Quick Instrument Launcher</sub></td>
    <td align="center" width="50%"><img src="assets/Device%20gallery/DMM%20pro.jpeg" width="100%" /><br/><sub><b>DMM Pro</b> — Live Reading, Rolling Trend &amp; Drift Histogram</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/scope%20.jpeg" width="100%" /><br/><sub><b>FFT Spectrum, Waterfall, Bode Plot</b> &amp; Protocol Decoder</sub></td>
    <td align="center"><img src="assets/Device%20gallery/generator.jpeg" width="100%" /><br/><sub><b>Signal Generator</b> — DAC1, Aux PWM, Sweeps &amp; Presets</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/logger.jpeg" width="100%" /><br/><sub><b>Logger &amp; Power</b> — IndexedDB + 1.375 MB LittleFS Archive</sub></td>
    <td align="center"><img src="assets/Device%20gallery/pinouts.jpeg" width="100%" /><br/><sub><b>IC &amp; Board Pinouts</b> — 302 Parts SVG Viewer (Studio .exe)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/image.png" width="100%" /><br/><sub><b>LCD Mirror (Main Menu)</b> &amp; Device Controls</sub></td>
    <td align="center"><img src="assets/Device%20gallery/screen%20mirror.jpeg" width="100%" /><br/><sub><b>LCD Mirror (Sine Scope)</b> &amp; Remote Keypad</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/screen.png" width="100%" /><br/><sub><b>LCD Mirror (Square Scope)</b> &amp; Quick App Switch</sub></td>
    <td align="center"><img src="assets/Device%20gallery/screen%20mirror%202.jpeg" width="100%" /><br/><sub><b>LCD Mirror (DMM Pro)</b> — Live Readings &amp; Brightness</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/screen%20mirror%20full%20screen.jpeg" width="100%" /><br/><sub><b>Fullscreen Crisp LCD Mirror</b> (F / Esc / double-click)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/systems.jpeg" width="100%" /><br/><sub><b>System &amp; Theme</b> — Bridge Status &amp; Live Flash Theme Sync</sub></td>
  </tr>
</table>

### DST-210 Handheld Screens (`REAMAX™` Sapphire Glass UI)

<table>
  <tr>
    <td align="center" width="33%"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%286%29.png" width="100%" /><br/><sub><b>Main Menu</b> (240 MHz OK + Battery)</sub></td>
    <td align="center" width="33%"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%285%29.png" width="100%" /><br/><sub><b>DMM Pro</b> (Max / Avg / Min)</sub></td>
    <td align="center" width="33%"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2813%29.png" width="100%" /><br/><sub><b>Oscilloscope Pro</b> (2.61 kHz)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2814%29.png" width="100%" /><br/><sub><b>Scope Overlay</b> (Hold MODE)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2815%29.png" width="100%" /><br/><sub><b>Live 256-pt Hanning FFT</b></sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2818%29.png" width="100%" /><br/><sub><b>Apps Hub — Page 1/3</b> (Lab Tools)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2825%29.png" width="100%" /><br/><sub><b>NE555 Pinout</b> (DIP-8 U-Notch)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2826%29.png" width="100%" /><br/><sub><b>IRF540N</b> (TO-220 + N-MOS)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2828%29.png" width="100%" /><br/><sub><b>ESP-01 / 01S</b> RF Module</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2830%29.png" width="100%" /><br/><sub><b>Resistor Color Code</b> (4/5-Band)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2837%29.png" width="100%" /><br/><sub><b>Ohm's Law Calculator</b></sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2839%29.png" width="100%" /><br/><sub><b>3D Battery Discharge Calc</b></sub></td>
  </tr>
</table>

<details>
<summary><b>Click to view all remaining 24 DST-210 Handheld Screenshots</b></summary>
<br/>
<table>
  <tr>
    <td align="center" width="33%"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%287%29.png" width="100%" /><br/><sub>Settings (8 Rows, Flash-Saved)</sub></td>
    <td align="center" width="33%"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%288%29.png" width="100%" /><br/><sub>Wire ID (sine 1.0 kHz)</sub></td>
    <td align="center" width="33%"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%289%29.png" width="100%" /><br/><sub>RS232 Tester (Protocol View — ~1 kHz test wave*)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2810%29.png" width="100%" /><br/><sub>RS232 Tester (Stream — 0x55/"p" ambiguity*)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2811%29.png" width="100%" /><br/><sub>RS232 Tester (Large View — ~1 kHz wave*)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2812%29.png" width="100%" /><br/><sub>RS232 9600 8N1 View (~1 kHz test wave*)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2816%29.png" width="100%" /><br/><sub>Logger Ready/Idle (press RUN to record, AUTO live)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2817%29.png" width="100%" /><br/><sub>DAC1 Signal Generator (PA4)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2819%29.png" width="100%" /><br/><sub>Apps Hub — Page 2/3 (Color &amp; Code)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2820%29.png" width="100%" /><br/><sub>Apps Hub — Page 3/3 (Circuits)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2821%29.png" width="100%" /><br/><sub>Aux UART0 Terminal (GPIO20/21)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2822%29.png" width="100%" /><br/><sub>I2C Bus Scanner (GPIO4/5)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2823%29.png" width="100%" /><br/><sub>LittleFS Offline Gallery</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2824%29.png" width="100%" /><br/><sub>IC Pinout Browser (IC 200)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2827%29.png" width="100%" /><br/><sub>SI2302 SOT-23 + N-MOS</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2829%29.png" width="100%" /><br/><sub>Aux PWM Output (GPIO10)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2831%29.png" width="100%" /><br/><sub>Inductor Color Code (4/5-Band)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2832%29.png" width="100%" /><br/><sub>Value → Color Band (E24 Match)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2833%29.png" width="100%" /><br/><sub>SMD Resistor Code (472 / EIA-96)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2834%29.png" width="100%" /><br/><sub>Capacitor Code (104K → 100 nF)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2835%29.png" width="100%" /><br/><sub>Inductor Code (101 → 100 µH)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2836%29.png" width="100%" /><br/><sub>Series / Parallel Resistors</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2838%29.png" width="100%" /><br/><sub>Voltage Drop (AWG 20)</sub></td>
    <td align="center"><img src="assets/Device%20gallery/REAMAX-dst210-screen%20%2840%29.png" width="100%" /><br/><sub>Battery Discharge Curve (Li-Ion)</sub></td>
  </tr>
</table>
</details>

> **\*Notes on Screenshots & Proper Tool Usage**
> - **Wire ID vs RS232 Tester:** Always run **Wire ID** (*AprecID*) **first** to identify what kind of signal is on the line, then pick the matching tool. The **RS232 Tester** assumes the line carries serial data — a periodic ~1 kHz square wave mathematically mimics repeated `"p"` (`9600 7E1`) or `"U"`/`0x55` in any serial decoder (not real serial data). True RS232 Bus Health also requires at least **±3 V** swings (TTL/low-voltage signals show `BAD` / no RS232 activity).
> - **Real Serial Test:** Connect a real UART target, or set the DST-210 **Generator** to **`TTL 9600 8N1`** and probe its output to see genuine readable text.
> - **Logger Screenshot `(16)`:** Shows the **Ready / Idle** screen — press **`RUN`** to start recording, or **`AUTO`** for live view.

---

## Installation & Flashing Guide

### Step 1 — Flash DST-210 Update Binary
1. Hold **`MODE`** on the DST-210 and plug a USB data cable into your PC.
2. When the FNIRSI bootloader drive appears, copy **`DST-210/APP_DST-210_V0.1.0_251030.bin`** onto the drive.
3. Wait for the device to finish updating and reboot.
4. Hold **`RUN` + `POWER`** to boot **`REAMAX™`** and confirm **`240 MHz [OK ✓]`** in the Menu bar. *(Normal **`POWER`** boots untouched stock **FNIRSI V0.1.0**.)*

### Step 2 — Flash ESP32-C3 SuperMini
**First-Time USB Flash** *(using `esptool` or Espressif Flash Download Tool @ `460800` baud, 4 MB Flash, `DIO`)*:
```text
0x00000  ->  ESP32-C3/bootloader.bin
0x08000  ->  ESP32-C3/partitions.bin
0x10000  ->  ESP32-C3/firmware.bin
```
**Wireless OTA Updates (No Case Opening!):**
1. Connect to Wi-Fi **`REAMAX-DST-210`** *(default password: **`reamax210`**)*.
2. Open **`http://192.168.4.1/update`** → select **`ESP32-C3/firmware.bin`** → upload & wait for auto-reboot.

### Step 3 — Run `REAMAX_Studio.exe` (Windows 10 / 11 x64)
1. Double-click **`Windows_App/REAMAX_Studio.exe`** — no installation, Python, or Node required.
2. First launch on Windows may display SmartScreen (*unsigned binary*): click **`More info → Run anyway`**.
3. **Wi-Fi Mode:** Connect PC to `REAMAX-DST-210` (or home STA IP) → enter IP in top **`Wi-Fi Host`** bar → **`Connect Wi-Fi`**.
4. **USB Mode:** Plug DST-210 via USB → check **`USB Ports:`** in top bar → click header **`USB COM`** → select port. *(⚠️ Never connect the scope BNC probe to AC mains in either USB or Wi-Fi mode — BNC GND is tied to MCU & USB-C GND!)*
5. Settings, Themes, Wi-Fi Host IP, PIN, Bode Sweeps, and Logs persist automatically in **`%LOCALAPPDATA%\REAMAX_Studio\profile`**.

### Step 4 — Standalone Web Portal (Without Windows App)
- Connect any phone, tablet, or laptop to Wi-Fi **`REAMAX-DST-210`** (`reamax210`) → browse to **`http://192.168.4.1/`** (or **`http://reamax-dst210.local/`**).
- Configure Home Wi-Fi STA, Web PIN Lock, MQTT/Webhook alerts, or Radio Follow-DST-210 mode at **`http://192.168.4.1/wifi`**.

---

## Build From Source (Developers)

```text
.
├── aprecio/               # DST-210 handheld firmware (AT32F403A, PlatformIO)
├── dst210-wifi-portal/    # ESP32-C3 bridge firmware & embedded web portal (PlatformIO)
├── REAMAX_Studio/         # Windows 10/11 desktop app (Python, PyInstaller, SVG Pinout DB)
├── REAMAX_Release_v1.0/   # Pre-built release binaries + SHA256SUMS.txt
├── assets/logo.jpg        # Project logo
├── LICENSE                # MIT License
└── README.md
```

### 1. Build DST-210 Firmware (`PlatformIO`)
```powershell
cd aprecio
pio run -e flash_210
python tools\210\make_update.py DST-210_Firmware_V0.1.0.zip
```
Output: `aprecio\update\APP_DST-210_V0.1.0_251030.bin`

### 2. Build ESP32-C3 Wi-Fi Bridge & Web Portal (`PlatformIO`)
```powershell
cd dst210-wifi-portal
python tools\embed_web.py
pio run -e esp32c3
```
Output: `dst210-wifi-portal\.pio\build\esp32c3\{bootloader,partitions,firmware}.bin`

### 3. Build Windows 10/11 `REAMAX_Studio.exe` (`Python 3.12+` + `PyInstaller`)
```powershell
cd REAMAX_Studio
python make_ico.py
python gen_studio.py
python pack_assets.py
python -m PyInstaller --noconfirm --clean --onefile --windowed --optimize 2 --name REAMAX_Studio --icon reamax.ico --hidden-import serial.tools.list_ports --hidden-import studio_assets reamax_studio_app.py
```

---

## Security & Safety Defaults

- **Memory `peek` Disabled:** Raw memory-dump commands are blocked over Wi-Fi and UART3.
- **No Raw Command Console:** Prevents accidental destructive commands from the browser UI.
- **Optional Web PIN Lock:** Protect HTTP `/api/*` and WebSocket sessions on shared networks via `/wifi`.
- **Integrity Verification:** Verify downloaded binaries against `SHA256SUMS.txt`:
  ```powershell
  Get-FileHash .\Windows_App\REAMAX_Studio.exe -Algorithm SHA256
  Get-FileHash .\ESP32-C3\firmware.bin -Algorithm SHA256
  Get-FileHash .\DST-210\APP_DST-210_V0.1.0_251030.bin -Algorithm SHA256
  ```

---

## Contributing

1. Fork this repository and create a feature branch (`git checkout -b feat/my-feature`).
2. Keep hardware safety rules intact (isolated domains, honest measurements — no fake data).
3. Run `node --check` on portal JS, `python tools\embed_web.py`, and PlatformIO builds before opening a PR.

---

## Troubleshooting

| Symptom | Cause / Fix |
|---|---|
| SmartScreen `"Windows protected your PC"` | Unsigned standalone `.exe` → **`More info → Run anyway`** |
| USB `COM` port not listed | Check USB **data** cable (not charge-only). DST-210 uses native Win10/11 USB CDC driver. |
| Wi-Fi `/wifi`, `/update`, Bridge Status greyed out | Locked intentionally while using USB COM or when DST-210 **`Settings → Wi-Fi: off`**. Switch to Wi-Fi mode to unlock. |
| DST-210 `Wi-Fi: off` doesn't kill AP on older flash | Open `http://192.168.4.1/wifi` once and enable **`Follow DST-210 Wi-Fi setting`**, then Save. |
| `127.0.0.1` refused to connect | Close any old Studio window and relaunch the latest `REAMAX_Studio.exe` (includes startup wait, proxy bypass, heartbeat watchdog & fixed port `18123`). |
| EEPROM / Sensor shows `Not detected` | Verify `SDA→GPIO4`, `SCL→GPIO5`, `VCC→3.3V`, `GND→GND`, `4.7 kΩ` pull-ups. |

---

<div align="center">

## License & Attribution

Released under the **[MIT License](LICENSE)** — open source, free to use, study, modify, and distribute with copyright notice preserved.

- **Copyright © 2026 REAMAX™**

### Special Thanks & Upstream Credit
Huge thanks to **[zeromem0](https://github.com/zeromem0)** for the open-source research and foundational FNIRSI DST-210 firmware that made this project possible:
- **[aprecio](https://github.com/zeromem0/aprecio)** — Upstream DST-210 firmware base, boot architecture, and hardware reverse-engineering (MIT License, Copyright © 2026 zeromem0)
- **[dst210-tester232u](https://github.com/zeromem0/dst210-tester232u)** — Earlier DST-210 RS232 tester and flashing research

</div>
