# REAMAX™ DST-210 Lab Suite — v1.0.0

**Open Source (MIT License) · Credit: [zeromem0 / aprecio](https://github.com/zeromem0/aprecio) · Handheld Firmware · ESP32-C3 Wi-Fi Bridge · Windows 10/11 Desktop App**

## Release Assets (Download & Flash)
- **`DST-210/APP_DST-210_V0.1.0_251030.bin`** — Dual-boot REAMAX™ update for FNIRSI DST-210 (V0.1.0 hardware, 1 MB Flash). Normal `POWER` boots untouched stock FNIRSI V0.1.0; **`RUN + POWER`** boots REAMAX™.
- **`ESP32-C3/bootloader.bin` + `partitions.bin` + `firmware.bin`** — First-time USB flash (`0x00000` / `0x08000` / `0x10000`) or OTA update (`firmware.bin` via `http://192.168.4.1/update`).
- **`Windows_App/REAMAX_Studio.exe`** — Standalone Windows 10/11 (x64) desktop app supporting **both Wi-Fi & USB COM**, persistent profile, and **302-part SVG Pinout Reference** (no Python/Node needed).
- **`SHA256SUMS.txt`** — Verify integrity of every binary before flashing.

## Highlights in v1.0.0
- **Scope Pro:** `Phosphor` & `Phosphor Soft` CRT persistence, hover crosshair (`#idx`, `t`, `V`, `dV/dt`), Peak/Valley/Glitch Analyzer (clickable zoom table, Overshoot/Undershoot, Slew, Crest), A/B Waveform Compare (`Live − Ref`), Auto Glitch Trap (`Watch & Save`), Voltage Histogram & Jitter, Pin Markers/Annotations, 1-Click `Full Diag Macro`.
- **FFT & Bode Plot:** Dual draggable `F1`/`F2` cursors (`Δf`, `ΔdB`), Waterfall spectrogram, DAC1 Bode Plot (Magnitude `dB` + auto `−3 dB` `fc`) with **Recorded Sweep Replay** (`1×/2×/4×` + scrub slider).
- **Protocol Decoder & Split View:** Auto-Baud Detector + Confidence %, `UART`, `Modbus RTU`, `CAN / CAN-FD` (1-line bit-unstuffing, CRC-15), `IR NEC`, `WS2812`, `1-Wire`, `PWM`, plus 2–4 CH CSV/VCD import for `I2C/SMBus` (PEC CRC-8) & `SPI`.
- **Generator:** Auto Frequency Sweep (Log/Linear), Servo Sweep (`1–2 ms`), Duty Sweep (`5–95%`), Automotive Injector/Ignition & Audio `1 kHz` presets.
- **Hardware Repair Extras (ESP32-C3 `GPIO4/5/3`):** `24Cxx` I2C EEPROM Reader (hex dump, `.bin` backup & compare), `DS18B20` / `INA219` / `ADS1115` Auto-Detect, 1.375 MB LittleFS offline logger & capture archive.
- **Screen & Controls:** Tear-free delta mirror, **Fullscreen (`F`/`Esc`/double-click)**, **`.webm` Video Recorder**, remote keypad, Quick Apps, brightness & buzzer.
- **Handheld `Apps` Hub:** 15 offline tools + **302 offline IC / MOSFET / BJT / TRIAC / ESP / AVR / Arduino pinouts**.

## Safety Note
- **CRITICAL:** Wi-Fi mode removes the PC from the circuit, **but it does NOT isolate the BNC oscilloscope input.** BNC ground is tied directly to MCU and USB-C ground — **NEVER** connect the scope probe to AC mains even in Wi-Fi mode, or the USB connector may become live. Only the **multimeter (SD7501)** side is isolated.

## Credits
Released under the **MIT License** — Copyright © 2026 REAMAX™.  
Special thanks to **[zeromem0](https://github.com/zeromem0)** for the foundational **[aprecio](https://github.com/zeromem0/aprecio)** and **[dst210-tester232u](https://github.com/zeromem0/dst210-tester232u)** research (MIT License).
