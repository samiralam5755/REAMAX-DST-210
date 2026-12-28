REAMAX™ DST-210 Studio (Standalone Offline Desktop Suite)
==========================================================

1) Direct USB COM Port Mode (NO Wi-Fi, NO ESP32-C3 needed!):
   - Plug DST-210 USB-C straight into your Windows PC.
   - Double-click Launch_REAMAX_Studio.bat
     (auto-starts local http://127.0.0.1:8123 server for full Web Serial
      security context in Edge/Chrome — zero flags needed!).
   - Click "USB COM" in the top bar -> pick the DST-210 COM port -> live!
   - Works for DMM Pro, Scope Pro, FFT Waterfall, 6 Protocol Decoders,
     Fetch Capture, Signal Generator, Screen Mirror, Theme Sync, PDF/CSV.
   - SAFETY WARNING: DST-210 USB GND shares probe GND.
     Do NOT connect USB to a grounded PC while probing mains/AC power!

2) Offline File Viewer Mode (no device plugged in):
   - Double-click Launch_REAMAX_Studio.bat -> Scope Pro -> Open File
     to inspect saved .CSV or .JSON captures offline.

3) Wi-Fi Mode (ESP32-C3 bridge):
   - Join Wi-Fi "REAMAX-DST-210" -> open http://192.168.4.1
   - To install as a desktop/mobile app: click "Install App" for steps.

4) Python SCPI Automation (TCP port 5025, Wi-Fi):
   python REAMAX_Studio_SCPI.py 192.168.4.1 5025 "*IDN?"
   python REAMAX_Studio_SCPI.py 192.168.4.1 5025

Proprietary software — REAMAX™. Not open source.
