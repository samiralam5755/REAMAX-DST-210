#include <Arduino.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "PinoutView.h"
#include "PinoutDb.h"
#include "GlassUi.h"
#include "Keys.h"
#include "Theme.h"

namespace PinoutView {

using namespace GlassUi;
using namespace PinoutDb;

enum Mode : uint8_t { M_LIST, M_DIAG, M_INFO, M_SEARCH };
static Mode     g_mode = M_LIST;
static uint8_t  g_cat = CAT_IC;
static uint16_t g_sel = 0;          // local idx in category (or filtered list)
static uint16_t g_listOff = 0;
static uint8_t  g_pinScroll = 0;
static uint8_t  g_infoScroll = 0;
static bool     g_dirty = true;

// Search state (0 extra array RAM — scans PinoutDb .rodata directly!)
static char     g_query[12] = "";
static bool     g_filterOn = false;
static uint8_t  g_kbRow = 0, g_kbCol = 0;

static void txtCenter(Lcd& tft, int16_t cx, int16_t y, const char* s, uint16_t fg, uint8_t sz = 1) {
    int16_t w = (int16_t)strlen(s) * 6 * sz - sz;
    if (w < 0) w = 0;
    tft.setTextSize(sz); tft.setTextWrap(false);
    tft.setTextColor(fg);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
    tft.setTextWrap(true);
}

static bool containsCI(const char* hay, const char* needle) {
    if (!needle || !*needle) return true;
    size_t nl = strlen(needle);
    for (const char* p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

static uint16_t activeCount() {
    if (!g_filterOn) return catCount(g_cat);
    uint16_t n = 0, tot = count();
    for (uint16_t i = 0; i < tot; i++) {
        const Entry& e = entry(i);
        if (containsCI(e.name, g_query) || containsCI(e.desc, g_query)) n++;
    }
    return n;
}

static uint16_t activeEntryIdx(uint16_t localIdx) {
    if (!g_filterOn) return catItemIndex(g_cat, localIdx);
    uint16_t seen = 0, tot = count();
    for (uint16_t i = 0; i < tot; i++) {
        const Entry& e = entry(i);
        if (containsCI(e.name, g_query) || containsCI(e.desc, g_query)) {
            if (seen == localIdx) return i;
            seen++;
        }
    }
    return 0;
}

static uint16_t realPinCount(const Entry& e) {
    uint16_t n = 0;
    for (uint8_t i = 0; i < e.pinCnt; i++)
        if (pinName(e, i)[0] != 0) n++;
    return n;
}

static uint16_t realPinNum(const Entry& e, uint8_t slotIdx) {
    uint16_t n = 0;
    for (uint8_t i = 0; i <= slotIdx && i < e.pinCnt; i++)
        if (pinName(e, i)[0] != 0) n++;
    return n;
}

static uint16_t pinColor(const char* p) {
    if (!p || !*p) return TH.muted;
    if (!strcmp(p, "NC")) return rgb565(120, 134, 154);
    if (strstr(p, "VCC") || strstr(p, "VDD") || strstr(p, "5V") || strstr(p, "3V3") ||
        strstr(p, "VIN") || strstr(p, "V+") || !strncmp(p, "VS", 2) || strstr(p, "RAW") ||
        strstr(p, "VMOT") || strstr(p, "VBUS") || strstr(p, "AVCC")) return ACC_PINK;
    if (strstr(p, "GND") || strstr(p, "VSS") || strstr(p, "V-") || strstr(p, "VEE") || strstr(p, "COM"))
        return rgb565(178, 194, 214);
    if (strstr(p, "CLK") || strstr(p, "SCK") || strstr(p, "XT") || strstr(p, "OSC") ||
        strstr(p, "~") || strstr(p, "PWM") || strstr(p, "RST") || !strcmp(p, "EN") ||
        !strcmp(p, "CH_PD") || strstr(p, "BOOT")) return ACC_AMBER;
    if (strstr(p, "OUT") || p[0] == 'Q' || p[0] == 'O' || p[0] == 'Y' ||
        strstr(p, "SEG") || strstr(p, "DIG") || !strcmp(p, "DO")) return ACC_GREEN;
    return ACC_CYAN;
}

// Accurate concise engineering description for every pin of every part!
static const char* pinFunc(const Entry& e, const char* pn, uint8_t idx) {
    // 1. Iconic IC exact per-pin overrides
    if (!strcmp(e.name, "NE555") || !strcmp(e.name, "LM555") || !strcmp(e.name, "TLC555")) {
        static const char* const F[8] = {
            "Ground reference (0V)", "Trigger in (<1/3 VCC sets OUT)", "Timer output (push-pull)",
            "Active-LOW Reset pin", "Control voltage (2/3 VCC tap)", "Threshold (>2/3 VCC resets)",
            "Discharge open-collector", "Supply voltage (+4.5..16V)"
        };
        if (idx < 8) return F[idx];
    }
    if (!strncmp(e.name, "CD4017", 6)) {
        if (pn[0] == 'Q') return "Decoded decade output (HIGH)";
        if (!strcmp(pn, "CO"))  return "Carry out (div-by-10 clock)";
        if (!strcmp(pn, "EN#")) return "Clock inhibit (LOW=count)";
        if (!strcmp(pn, "CLK")) return "Rising-edge clock input";
        if (!strcmp(pn, "RST")) return "HIGH resets counter to Q0";
    }
    if (!strncmp(e.name, "ESP32-C3 SuperM", 15)) {
        if (!strcmp(pn, "IO0"))  return "ADC1_CH0 / GPIO0 (3.3V)";
        if (!strcmp(pn, "IO1"))  return "ADC1_CH1 / GPIO1 (3.3V)";
        if (!strcmp(pn, "IO2"))  return "ADC1_CH2 / Strapping pin";
        if (!strcmp(pn, "IO3"))  return "ADC1_CH3 / DS18B20 DQ";
        if (!strcmp(pn, "IO4"))  return "ADC1_CH4 / I2C SDA / JTAG";
        if (!strcmp(pn, "IO5"))  return "ADC2_CH0 / I2C SCL / JTAG";
        if (!strcmp(pn, "IO6"))  return "SPI CLK / DST-210 RX link";
        if (!strcmp(pn, "IO7"))  return "SPI MOSI / DST-210 TX link";
        if (!strcmp(pn, "IO8"))  return "Boot strap / Onboard LED";
        if (!strcmp(pn, "IO9"))  return "BOOT button (LOW=flash)";
        if (!strcmp(pn, "IO10")) return "SPI CS / Aux PWM output";
        if (!strcmp(pn, "IO20")) return "UART0 RX (3.3V logic only)";
        if (!strcmp(pn, "IO21")) return "UART0 TX (3.3V logic only)";
    }
    if (!strncmp(e.name, "74HC595", 7) || !strncmp(e.name, "74LS595", 7)) {
        if (!strcmp(pn, "SER"))   return "Serial data input (DS)";
        if (!strcmp(pn, "SRCLK")) return "Shift register clock (SHCP)";
        if (!strcmp(pn, "RCLK"))  return "Output latch clock (STCP)";
        if (!strcmp(pn, "SRCLR")) return "Active-LOW master reset";
        if (!strcmp(pn, "OE#"))   return "Output enable (LOW=active)";
        if (!strcmp(pn, "QH'"))   return "Cascade serial out (pin 9)";
        if (pn[0] == 'Q')         return "Parallel latched output";
    }
    if (!strcmp(e.name, "LM317")) {
        if (!strcmp(pn, "ADJ")) return "Adjust ref pin (1.25V ref)";
        if (!strcmp(pn, "OUT")) return "Regulated output (+tab)";
        if (!strcmp(pn, "IN"))  return "Unregulated DC input";
    }
    if (!strcmp(e.name, "TL431")) {
        if (!strcmp(pn, "REF")) return "Feedback ref input (2.5V)";
        if (!strcmp(pn, "A"))   return "Anode (connect to GND)";
        if (!strcmp(pn, "K"))   return "Cathode (shunt output)";
    }
    if (!strcmp(e.name, "TP4056")) {
        if (!strcmp(pn, "TEMP"))  return "Battery NTC sense (or GND)";
        if (!strcmp(pn, "PROG"))  return "Charge current set resistor";
        if (!strcmp(pn, "BAT"))   return "Li-Ion cell positive (4.2V)";
        if (!strcmp(pn, "STDBY")) return "Full LED (active-LOW)";
        if (!strcmp(pn, "CHRG"))  return "Charging LED (active-LOW)";
        if (!strcmp(pn, "CE"))    return "Chip enable (HIGH=charge)";
    }
    if (!strcmp(e.name, "DS3231") || !strcmp(e.name, "DS1307")) {
        if (!strcmp(pn, "VBAT")) return "CR2032 backup battery (+)";
        if (!strcmp(pn, "32K"))  return "32.768 kHz clock output";
        if (!strcmp(pn, "SQW"))  return "Square-wave / IRQ output";
    }
    // 2. Discrete semiconductors (MOSFET / BJT / TRIAC / SCR)
    if (e.sym == SYM_NMOS || e.sym == SYM_PMOS) {
        if (!strcmp(pn, "G")) return "Gate control (high-Z in)";
        if (!strcmp(pn, "D")) return e.sym == SYM_NMOS ? "Drain (load / tab)" : "Drain (load / tab, -)";
        if (!strcmp(pn, "S")) return e.sym == SYM_NMOS ? "Source (GND reference)" : "Source (+ supply rail)";
    }
    if (e.sym == SYM_NPN || e.sym == SYM_PNP) {
        if (!strcmp(pn, "B")) return "Base current control input";
        if (!strcmp(pn, "C")) return e.sym == SYM_NPN ? "Collector (load / +)" : "Collector (load / -)";
        if (!strcmp(pn, "E")) return e.sym == SYM_NPN ? "Emitter (common/GND)" : "Emitter (+ supply)";
    }
    if (e.sym == SYM_TRIAC) {
        if (!strcmp(pn, "MT1")) return "Main Terminal 1 (AC ref)";
        if (!strcmp(pn, "MT2")) return "Main Terminal 2 (load/tab)";
        if (!strcmp(pn, "G"))   return "Gate trigger (AC pulse)";
    }
    if (e.sym == SYM_SCR) {
        if (!strcmp(pn, "K")) return "Cathode terminal";
        if (!strcmp(pn, "A")) return "Anode terminal (tab)";
        if (!strcmp(pn, "G")) return "Gate latch trigger input";
    }
    // 3. Universal pin-name rules (accurate across all 302 parts)
    if (!strcmp(pn, "NC"))    return "No internal connection";
    if (!strcmp(pn, "GND") || !strcmp(pn, "VSS") || !strcmp(pn, "AGND") || !strcmp(pn, "DGND") || !strcmp(pn, "PGND"))
                              return "Ground reference (0V)";
    if (!strcmp(pn, "VCC") || !strcmp(pn, "VDD") || !strcmp(pn, "V+") || !strcmp(pn, "AVCC") || !strcmp(pn, "PVDD"))
                              return "Positive supply rail";
    if (!strcmp(pn, "V-") || !strcmp(pn, "VEE")) return "Negative supply rail";
    if (!strcmp(pn, "3V3"))   return "3.3V regulated power rail";
    if (!strcmp(pn, "5V") || !strcmp(pn, "VBUS")) return "5V USB / board power rail";
    if (!strcmp(pn, "VIN") || !strcmp(pn, "RAW") || !strcmp(pn, "VMOT")) return "Unregulated input power";
    if (!strcmp(pn, "AREF"))  return "ADC voltage reference in";
    if (!strcmp(pn, "IOREF")) return "Logic I/O voltage ref";
    if (strstr(pn, "RST") || !strcmp(pn, "EN") || !strcmp(pn, "CH_PD")) return "Reset / Enable control";
    if (strstr(pn, "SDA") || strstr(pn, "/SD")) return "I2C serial data line";
    if (strstr(pn, "SCL") || strstr(pn, "/SC")) return "I2C serial clock line";
    if (strstr(pn, "TX") || strstr(pn, "/T"))   return "UART transmit output";
    if (strstr(pn, "RX") || strstr(pn, "/R"))   return "UART receive input";
    if (!strncmp(pn, "SD0", 3) || !strncmp(pn, "SD1", 3) || !strncmp(pn, "SD2", 3) ||
        !strncmp(pn, "SD3", 3) || !strcmp(pn, "CMD") || !strcmp(pn, "CLK"))
                              return "Internal SPI flash (avoid)";
    if (!strncmp(pn, "DAC", 3)) return "Analog DAC output pin";
    if (!strncmp(pn, "CAN", 3)) return "CAN bus transceiver pin";
    if (!strncmp(pn, "P0", 2) || !strncmp(pn, "P1", 2) || !strncmp(pn, "P2", 2) ||
        !strncmp(pn, "P3", 2) || !strncmp(pn, "P4", 2) || !strncmp(pn, "P5", 2))
                              return "ATtiny85 GPIO / alt func";
    if (strstr(pn, "MOSI") || !strcmp(pn, "DI") || !strcmp(pn, "DIN") || !strcmp(pn, "SI")) return "SPI master-out / data in";
    if (strstr(pn, "MISO") || !strcmp(pn, "DO") || !strcmp(pn, "DOUT") || !strcmp(pn, "SO")) return "SPI master-in / data out";
    if (strstr(pn, "SCK") || strstr(pn, "SCLK") || strstr(pn, "CLK")) return "Clock / timing signal";
    if (strstr(pn, "CS") || !strcmp(pn, "SS")) return "Chip select (active-LOW)";
    if (strstr(pn, "IN+"))    return "Non-inverting input (+)";
    if (strstr(pn, "IN-"))    return "Inverting input (-)";
    if (strstr(pn, "OUT") || !strcmp(pn, "VO") || !strcmp(pn, "VOUT")) return "Signal / power output";
    if (!strcmp(pn, "IN"))    return "Input terminal";
    if (!strcmp(pn, "FB"))    return "Feedback voltage sense";
    if (!strcmp(pn, "SW"))    return "Switch node (inductor)";
    if (!strcmp(pn, "ADJ"))   return "Adjustment pin";
    if (!strcmp(pn, "DQ"))    return "1-Wire data I/O (4.7k PU)";
    if (!strcmp(pn, "WP") || !strcmp(pn, "WP#")) return "Write protect control";
    if (strstr(pn, "INT"))    return "Interrupt signal output";
    if (strstr(pn, "OE"))     return "Output enable (3-state)";
    if (strstr(pn, "XT") || strstr(pn, "OSC")) return "Crystal / oscillator pin";
    if (strstr(pn, "SEG"))    return "7-segment LED drive out";
    if (strstr(pn, "DIG"))    return "Digit multiplex scan out";
    if (pn[0] == 'A' && isdigit((unsigned char)pn[1])) return "Analog ADC / address line";
    if (pn[0] == 'D' && isdigit((unsigned char)pn[1])) return strchr(pn, '~') ? "Digital I/O + PWM output" : "Digital I/O pin";
    if (!strncmp(pn, "IO", 2)) return "3.3V GPIO (digital/ADC)";
    if (!strncmp(pn, "PB", 2) || !strncmp(pn, "PC", 2) || !strncmp(pn, "PD", 2) || !strncmp(pn, "PA", 2))
                               return "MCU Port I/O / alt func";
    if (strstr(pn, "Q"))      return "Register / counter output";
    if (!strcmp(pn, "VP"))    return "GPIO36 (ADC1_CH0 in-only)";
    if (!strcmp(pn, "VN"))    return "GPIO39 (ADC1_CH3 in-only)";
    return "Logic / signal terminal";
}

static void drawHdr(Lcd& tft, const char* title, const char* pill, uint16_t col) {
    panel(tft, 4, 2, 312, 22, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    tft.fillRoundRect(10, 8, 7, 9, 2, col);
    tft.setTextSize(1); tft.setTextWrap(false);
    tft.setTextColor(col); tft.setCursor(21, 9); tft.print("PINOUT");
    tft.setTextColor(CARD_RIM); tft.setCursor(60, 9); tft.print("|");
    tft.setTextColor(TXT_WHITE); tft.setCursor(69, 9); tft.print(title);
    if (pill && pill[0]) {
        int16_t pw = (int16_t)strlen(pill) * 6 + 10;
        int16_t px = 310 - pw;
        tft.fillRoundRect(px, 5, pw, 16, 4, BG_VOID);
        tft.drawRoundRect(px, 5, pw, 16, 4, col);
        txtCenter(tft, px + pw / 2, 9, pill, col, 1);
    }
    tft.setTextWrap(true);
}

static void drawFoot(Lcd& tft, const char* s) {
    panel(tft, 4, 214, 312, 23, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    txtCenter(tft, 160, 222, s, TXT_SOFT, 1);
}

// Inline crisp schematic symbol inside a spacious headered Sapphire card (zero overlaps!)
static void drawSym(Lcd& tft, uint8_t sym, int16_t cx, int16_t cy) {
    if (sym == SYM_NONE) return;
    // Card: x = cx-57 .. cx+57 (114w), y = cy-60 .. cy+70 (130h)
    const int16_t x0 = cx - 57, y0 = cy - 60, cw = 114, ch = 130;
    panel(tft, x0, y0, cw, ch, 6, BG_VOID, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    tft.fillRect(x0 + 2, y0 + 2, cw - 4, 16, BAR_TOP);
    tft.drawFastHLine(x0 + 2, y0 + 18, cw - 4, DIV_LINE);

    const char* lbl = "VREG / IC";
    uint16_t hdrCol = ACC_SKY;
    switch (sym) {
        case SYM_NMOS:  lbl = "N-MOS";     hdrCol = ACC_GREEN; break;
        case SYM_PMOS:  lbl = "P-MOS";     hdrCol = ACC_PINK;  break;
        case SYM_NPN:   lbl = "NPN BJT";   hdrCol = ACC_CYAN;  break;
        case SYM_PNP:   lbl = "PNP BJT";   hdrCol = ACC_PINK;  break;
        case SYM_TRIAC: lbl = "TRIAC";     hdrCol = ACC_AMBER; break;
        case SYM_SCR:   lbl = "SCR";       hdrCol = ACC_AMBER; break;
        case SYM_TL431: lbl = "SHUNT REF"; hdrCol = ACC_CYAN;  break;
        default:        lbl = "VREG / IC"; hdrCol = ACC_SKY;   break;
    }
    txtCenter(tft, cx, y0 + 6, lbl, hdrCol, 1);

    // Spacious symbol center well below title bar (y = 92..176 for cy=122)
    const int16_t scy = cy + 12;
    tft.setTextSize(1); tft.setTextWrap(false);

    if (sym == SYM_NMOS || sym == SYM_PMOS) {
        tft.drawFastHLine(cx - 30, scy, 16, ACC_AMBER);
        tft.fillCircle(cx - 30, scy, 2, ACC_AMBER);
        tft.drawFastVLine(cx - 14, scy - 18, 36, ACC_AMBER);
        tft.drawFastVLine(cx - 8, scy - 20, 10, ACC_CYAN);
        tft.drawFastVLine(cx - 8, scy - 5, 10, ACC_CYAN);
        tft.drawFastVLine(cx - 8, scy + 10, 10, ACC_CYAN);
        tft.drawFastHLine(cx - 8, scy - 15, 20, ACC_GREEN);
        tft.drawFastVLine(cx + 12, scy - 34, 20, ACC_GREEN);
        tft.fillCircle(cx + 12, scy - 34, 2, ACC_GREEN);
        tft.drawFastHLine(cx - 8, scy + 15, 20, TXT_SOFT);
        tft.drawFastVLine(cx + 12, scy + 15, 20, TXT_SOFT);
        tft.fillCircle(cx + 12, scy + 34, 2, TXT_SOFT);
        tft.drawFastHLine(cx - 8, scy, 20, TXT_SOFT);
        tft.drawFastVLine(cx + 12, scy, 15, TXT_SOFT);
        if (sym == SYM_NMOS) tft.fillTriangle(cx - 7, scy, cx + 2, scy - 4, cx + 2, scy + 4, ACC_GREEN);
        else                 tft.fillTriangle(cx + 5, scy, cx - 4, scy - 4, cx - 4, scy + 4, ACC_PINK);
        tft.setTextColor(ACC_GREEN); tft.setCursor(cx + 19, scy - 36); tft.print("D");
        tft.setTextColor(ACC_AMBER); tft.setCursor(cx - 42, scy - 4);  tft.print("G");
        tft.setTextColor(TXT_SOFT);  tft.setCursor(cx + 19, scy + 28); tft.print("S");
    } else if (sym == SYM_NPN || sym == SYM_PNP) {
        tft.drawFastHLine(cx - 30, scy, 20, ACC_AMBER);
        tft.fillCircle(cx - 30, scy, 2, ACC_AMBER);
        tft.drawFastVLine(cx - 10, scy - 18, 36, TXT_WHITE);
        tft.drawFastVLine(cx - 9, scy - 18, 36, TXT_WHITE);
        tft.drawLine(cx - 9, scy - 8, cx + 12, scy - 24, ACC_GREEN);
        tft.drawFastVLine(cx + 12, scy - 35, 12, ACC_GREEN);
        tft.fillCircle(cx + 12, scy - 35, 2, ACC_GREEN);
        tft.drawLine(cx - 9, scy + 8, cx + 12, scy + 24, TXT_SOFT);
        tft.drawFastVLine(cx + 12, scy + 24, 12, TXT_SOFT);
        tft.fillCircle(cx + 12, scy + 35, 2, TXT_SOFT);
        if (sym == SYM_NPN) tft.fillTriangle(cx + 10, scy + 22, cx, scy + 20, cx + 5, scy + 13, ACC_CYAN);
        else                tft.fillTriangle(cx - 7, scy + 10, cx + 3, scy + 12, cx - 2, scy + 19, ACC_PINK);
        tft.setTextColor(ACC_GREEN); tft.setCursor(cx + 19, scy - 37); tft.print("C");
        tft.setTextColor(ACC_AMBER); tft.setCursor(cx - 42, scy - 4);  tft.print("B");
        tft.setTextColor(TXT_SOFT);  tft.setCursor(cx + 19, scy + 29); tft.print("E");
    } else if (sym == SYM_TRIAC) {
        // Proper IEEE antiparallel dual-thyristor TRIAC symbol with T2, T1 & G clearly marked
        tft.drawFastVLine(cx, scy - 34, 21, ACC_GREEN);
        tft.fillCircle(cx, scy - 34, 2, ACC_GREEN);
        tft.drawFastVLine(cx, scy + 13, 21, TXT_SOFT);
        tft.fillCircle(cx, scy + 34, 2, TXT_SOFT);
        // Top & bottom parallel rails joining the two opposed diodes
        tft.drawFastHLine(cx - 20, scy - 13, 41, TXT_WHITE);
        tft.drawFastHLine(cx - 20, scy - 12, 41, TXT_WHITE);
        tft.drawFastHLine(cx - 20, scy + 12, 41, TXT_WHITE);
        tft.drawFastHLine(cx - 20, scy + 13, 41, TXT_WHITE);
        // Left diode pointing DOWN (MT2 -> MT1)
        tft.drawTriangle(cx - 20, scy - 12, cx - 2, scy - 12, cx - 11, scy + 12, ACC_CYAN);
        tft.fillTriangle(cx - 17, scy - 10, cx - 5, scy - 10, cx - 11, scy + 8, lerp565(BG_VOID, ACC_CYAN, 1, 4));
        // Right diode pointing UP (MT1 -> MT2)
        tft.drawTriangle(cx + 2, scy + 12, cx + 20, scy + 12, cx + 11, scy - 12, ACC_CYAN);
        tft.fillTriangle(cx + 5, scy + 10, cx + 17, scy + 10, cx + 11, scy - 8, lerp565(BG_VOID, ACC_CYAN, 1, 4));
        // Angled Gate lead off right side of bottom rail
        tft.drawLine(cx + 12, scy + 13, cx + 24, scy + 25, ACC_AMBER);
        tft.drawFastHLine(cx + 24, scy + 25, 11, ACC_AMBER);
        tft.fillCircle(cx + 35, scy + 25, 2, ACC_AMBER);
        // Clear spaced terminal markings (zero overlap!)
        tft.setTextColor(ACC_GREEN); tft.setCursor(cx + 8, scy - 38);  tft.print("T2");
        tft.setTextColor(TXT_SOFT);  tft.setCursor(cx - 20, scy + 29); tft.print("T1");
        tft.setTextColor(ACC_AMBER); tft.setCursor(cx + 40, scy + 21); tft.print("G");
    } else if (sym == SYM_SCR) {
        tft.drawFastVLine(cx, scy - 34, 22, ACC_PINK);
        tft.fillCircle(cx, scy - 34, 2, ACC_PINK);
        tft.drawTriangle(cx - 14, scy - 12, cx + 14, scy - 12, cx, scy + 12, ACC_CYAN);
        tft.fillTriangle(cx - 11, scy - 10, cx + 11, scy - 10, cx, scy + 8, lerp565(BG_VOID, ACC_CYAN, 1, 4));
        tft.drawFastHLine(cx - 14, scy + 12, 29, TXT_WHITE);
        tft.drawFastHLine(cx - 14, scy + 13, 29, TXT_WHITE);
        tft.drawFastVLine(cx, scy + 13, 21, TXT_SOFT);
        tft.fillCircle(cx, scy + 34, 2, TXT_SOFT);
        tft.drawLine(cx + 7, scy + 13, cx + 22, scy + 25, ACC_AMBER);
        tft.drawFastHLine(cx + 22, scy + 25, 11, ACC_AMBER);
        tft.fillCircle(cx + 33, scy + 25, 2, ACC_AMBER);
        tft.setTextColor(ACC_PINK);  tft.setCursor(cx + 8, scy - 36);  tft.print("A");
        tft.setTextColor(TXT_SOFT);  tft.setCursor(cx + 8, scy + 28);  tft.print("K");
        tft.setTextColor(ACC_AMBER); tft.setCursor(cx + 38, scy + 21); tft.print("G");
    } else if (sym == SYM_TL431) {
        tft.drawFastVLine(cx, scy - 32, 21, ACC_PINK);
        tft.fillCircle(cx, scy - 32, 2, ACC_PINK);
        tft.drawTriangle(cx - 12, scy + 11, cx + 12, scy + 11, cx, scy - 11, ACC_CYAN);
        tft.drawFastHLine(cx - 14, scy - 11, 29, TXT_WHITE);
        tft.drawFastHLine(cx - 16, scy - 11, 4, TXT_WHITE);
        tft.drawFastVLine(cx, scy + 11, 21, TXT_SOFT);
        tft.fillCircle(cx, scy + 32, 2, TXT_SOFT);
        tft.drawFastHLine(cx - 28, scy - 4, 20, ACC_AMBER);
        tft.fillCircle(cx - 28, scy - 4, 2, ACC_AMBER);
        tft.setTextColor(ACC_PINK);  tft.setCursor(cx + 8, scy - 34);  tft.print("K");
        tft.setTextColor(TXT_SOFT);  tft.setCursor(cx + 8, scy + 26);  tft.print("A");
        tft.setTextColor(ACC_AMBER); tft.setCursor(cx - 48, scy - 8);  tft.print("REF");
    } else {
        tft.drawRoundRect(cx - 24, scy - 16, 48, 30, 4, ACC_CYAN);
        tft.drawFastHLine(cx - 42, scy - 2, 18, ACC_PINK);
        tft.drawFastHLine(cx + 24, scy - 2, 18, ACC_GREEN);
        tft.drawFastVLine(cx, scy + 14, 20, TXT_SOFT);
        txtCenter(tft, cx, scy - 5, "REG", TXT_WHITE, 1);
        tft.setTextColor(ACC_PINK);  tft.setCursor(cx - 46, scy - 14); tft.print("IN");
        tft.setTextColor(ACC_GREEN); tft.setCursor(cx + 28, scy - 14); tft.print("OUT");
        tft.setTextColor(TXT_SOFT);  tft.setCursor(cx + 6, scy + 26);  tft.print("COM");
    }
    tft.setTextWrap(true);
}

// ---- List View ----
static void drawList(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    uint16_t cnt = activeCount();
    char title[24], pill[16];
    if (g_filterOn) snprintf(title, sizeof(title), "FIND: %s", g_query);
    else            strncpy(title, CAT_NAME[g_cat], sizeof(title) - 1);
    title[sizeof(title) - 1] = 0;
    snprintf(pill, sizeof(pill), "%u/%u", (unsigned)(cnt ? g_sel + 1 : 0), (unsigned)cnt);
    drawHdr(tft, title, pill, g_filterOn ? ACC_AMBER : ACC_CYAN);

    // Category pill strip
    static const char* const SHORT_C[NCAT] = { "IC", "SEMI", "ESPC", "ESPB", "AVR", "ARD" };
    int16_t tx = 6;
    for (uint8_t c = 0; c < NCAT; c++) {
        bool on = (!g_filterOn && c == g_cat);
        if (on) panel(tft, tx, 28, 50, 16, 4, SEL_TOP, SEL_BOT, SEL_RIM, SEL_SHEEN, false);
        else    { tft.fillRoundRect(tx, 28, 50, 16, 4, BAR_BOT); tft.drawRoundRect(tx, 28, 50, 16, 4, DIV_LINE); }
        txtCenter(tft, tx + 25, 32, SHORT_C[c], on ? TXT_WHITE : TXT_SOFT, 1);
        tx += 52;
    }

    panel(tft, 6, 48, 308, 162, 6, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);
    const uint16_t VIS = 8;
    if (g_sel < g_listOff) g_listOff = g_sel;
    if (g_sel >= g_listOff + VIS) g_listOff = (uint16_t)(g_sel - VIS + 1);

    if (!cnt) {
        txtCenter(tft, 160, 118, "No matching part found", ACC_PINK, 1);
        txtCenter(tft, 160, 136, "Hold MODE to search again", TXT_SOFT, 1);
    } else {
        tft.setTextSize(1); tft.setTextWrap(false);
        for (uint16_t r = 0; r < VIS && (g_listOff + r) < cnt; r++) {
            uint16_t li = (uint16_t)(g_listOff + r);
            const Entry& e = entry(activeEntryIdx(li));
            int16_t ry = 54 + r * 19;
            bool sel = (li == g_sel);
            if (sel) panel(tft, 12, ry - 2, 296, 17, 4, SEL_TOP, SEL_BOT, SEL_RIM, SEL_SHEEN, false);
            tft.setTextColor(sel ? TXT_WHITE : ACC_CYAN); tft.setCursor(18, ry + 3); tft.print(e.name);
            tft.setTextColor(sel ? ACC_AMBER : TXT_SOFT); tft.setCursor(118, ry + 3); tft.print(e.desc);
            char pc[8]; snprintf(pc, sizeof(pc), "%up", (unsigned)realPinCount(e));
            tft.setTextColor(sel ? ACC_GREEN : TH.muted); tft.setCursor(280, ry + 3); tft.print(pc);
        }
        tft.setTextWrap(true);
    }
    drawFoot(tft, g_filterOn ? "MODE clr | U/D move | OK open | Hold MODE find"
                             : "L/R cat | U/D move | OK open | Hold MODE find");
}

// ---- DIP / QFN IC (Authentic Semicircular U-Shape Top Cut!) ----
static void drawDipOrQfn(Lcd& tft, const Entry& e) {
    uint8_t half = (uint8_t)((e.pinCnt + 1) / 2);
    const uint8_t VIS_ROWS = 8;
    if (half <= VIS_ROWS) g_pinScroll = 0;
    else if (g_pinScroll > half - VIS_ROWS) g_pinScroll = (uint8_t)(half - VIS_ROWS);
    uint8_t rows = half < VIS_ROWS ? half : VIS_ROWS;
    int16_t bodyX = 112, bodyW = 96;
    int16_t rowH = 18;
    int16_t bodyY = 58 + (int16_t)((VIS_ROWS - rows) * rowH / 2);
    int16_t bodyH = rows * rowH + 14;

    for (int16_t i = 0; i < bodyH; i++) {
        uint16_t c = lerp565(rgb565(46, 52, 66), rgb565(18, 22, 30), (uint8_t)i, (uint8_t)(bodyH - 1));
        tft.drawFastHLine(bodyX, bodyY + i, bodyW, c);
    }
    tft.drawRoundRect(bodyX, bodyY, bodyW, bodyH, 5, CARD_RIM);

    // REAL semicircular U-notch cut INSIDE top edge (never pokes above bodyY!)
    if (g_pinScroll == 0) {
        int16_t ncx = bodyX + bodyW / 2;
        const int16_t nr = 8;
        for (int16_t dy = 0; dy <= nr; dy++) {
            int16_t dx = 0;
            while ((dx + 1) * (dx + 1) + dy * dy <= nr * nr) dx++;
            tft.drawFastHLine(ncx - dx, bodyY + dy, dx * 2 + 1, BG_VOID);
            tft.drawPixel(ncx - dx, bodyY + dy, CARD_RIM);
            tft.drawPixel(ncx + dx, bodyY + dy, CARD_RIM);
        }
        tft.drawFastHLine(ncx - nr, bodyY, nr * 2 + 1, BG_VOID);
        // Pin-1 glowing amber dot
        tft.fillCircle(bodyX + 14, bodyY + 12, 3, ACC_AMBER);
    }
    txtCenter(tft, bodyX + bodyW / 2, bodyY + bodyH / 2 - 4, e.name, TXT_WHITE, 1);

    tft.setTextSize(1); tft.setTextWrap(false);
    for (uint8_t r = 0; r < rows; r++) {
        uint8_t pL = (uint8_t)(g_pinScroll + r);
        uint8_t pR = (uint8_t)(e.pinCnt - 1 - pL);
        int16_t py = bodyY + 10 + r * rowH;

        if (pL < half) {
            tft.fillRect(bodyX - 18, py + 2, 18, 7, rgb565(192, 204, 218));
            tft.drawFastHLine(bodyX - 18, py + 3, 18, TXT_WHITE);
            char nbuf[6]; snprintf(nbuf, sizeof(nbuf), "%u", (unsigned)(pL + 1));
            tft.setTextColor(ACC_AMBER); tft.setCursor(bodyX - 34, py + 2); tft.print(nbuf);
            const char* nm = pinName(e, pL);
            uint16_t pc = pinColor(nm);
            tft.fillCircle(bodyX - 39, py + 5, 2, pc);
            int16_t nx = bodyX - 44 - (int16_t)strlen(nm) * 6;
            if (nx < 8) nx = 8;
            tft.setTextColor(pc); tft.setCursor(nx, py + 2); tft.print(nm);
        }
        if (pR >= half && pR < e.pinCnt) {
            tft.fillRect(bodyX + bodyW, py + 2, 18, 7, rgb565(192, 204, 218));
            tft.drawFastHLine(bodyX + bodyW, py + 3, 18, TXT_WHITE);
            char nbuf[6]; snprintf(nbuf, sizeof(nbuf), "%u", (unsigned)(pR + 1));
            tft.setTextColor(ACC_AMBER); tft.setCursor(bodyX + bodyW + 22, py + 2); tft.print(nbuf);
            const char* nm = pinName(e, pR);
            uint16_t pc = pinColor(nm);
            tft.fillCircle(bodyX + bodyW + 39, py + 5, 2, pc);
            tft.setTextColor(pc); tft.setCursor(bodyX + bodyW + 44, py + 2); tft.print(nm);
        }
    }
    if (half > VIS_ROWS) {
        char sc[20];
        snprintf(sc, sizeof(sc), "Pins %u-%u/%u", (unsigned)(g_pinScroll + 1), (unsigned)(g_pinScroll + rows), (unsigned)half);
        txtCenter(tft, 160, 200, sc, ACC_SKY, 1);
    }
    tft.setTextWrap(true);
}

// Helper: draw 3 nicely fanned-out lead pills with generous gap (no touching even for MT1/MT2/G!)
static void drawThreePinPills(Lcd& tft, const Entry& e, int16_t cx, int16_t legTop, int16_t legGap, int16_t legW) {
    static const int16_t PX[3] = { -40, 0, 40 };
    const int16_t pillW = 32, pillH = 18, pillY = 169;
    for (uint8_t i = 0; i < e.pinCnt && i < 3; i++) {
        int16_t lx = cx + ((int16_t)i - 1) * legGap;
        int16_t px = cx + PX[i];
        tft.fillRect(lx - legW / 2, legTop, legW, 19, rgb565(185, 198, 212));
        tft.fillRect(lx - legW / 4, legTop, legW / 2, 19, TXT_WHITE);
        const char* nm = pinName(e, i);
        uint16_t pc = pinColor(nm);
        // Clean angled guide line from leg bottom to pill top center
        tft.drawLine(lx, legTop + 19, px, pillY - 1, pc);
        tft.fillRoundRect(px - pillW / 2, pillY, pillW, pillH, 4, BG_VOID);
        tft.drawRoundRect(px - pillW / 2, pillY, pillW, pillH, 4, pc);
        txtCenter(tft, px, pillY + 5, nm, pc, 1);
        char nbuf[4]; snprintf(nbuf, sizeof(nbuf), "%u", (unsigned)(i + 1));
        txtCenter(tft, px, pillY + pillH + 4, nbuf, ACC_AMBER, 1);
    }
}

// ---- Discrete Semis (TO-220, TO-126, TO-92, SOT-23, TO-3) ----
static void drawDiscrete(Lcd& tft, const Entry& e) {
    int16_t cx = 92;
    if (e.pkg == PKG_TO220 || e.pkg == PKG_TO126) {
        uint16_t tabCol = (e.pkg == PKG_TO220) ? rgb565(184, 196, 212) : rgb565(55, 62, 74);
        tft.fillRoundRect(cx - 38, 56, 76, 30, 4, tabCol);
        tft.drawRoundRect(cx - 38, 56, 76, 30, 4, TXT_WHITE);
        tft.fillCircle(cx, 70, 9, BG_VOID);
        tft.drawCircle(cx, 70, 9, CARD_RIM);
        for (int16_t i = 0; i < 48; i++) {
            uint16_t c = lerp565(rgb565(58, 64, 78), rgb565(18, 20, 26), (uint8_t)i, 47);
            tft.drawFastHLine(cx - 42, 84 + i, 84, c);
        }
        tft.drawRoundRect(cx - 42, 84, 84, 48, 3, CARD_RIM);
        txtCenter(tft, cx, 104, e.name, TXT_WHITE, 1);
        drawThreePinPills(tft, e, cx, 132, 26, 8);
    } else if (e.pkg == PKG_TO92) {
        tft.fillRoundRect(cx - 34, 70, 68, 62, 14, rgb565(34, 38, 50));
        tft.drawRoundRect(cx - 34, 70, 68, 62, 14, CARD_RIM);
        txtCenter(tft, cx, 94, e.name, TXT_WHITE, 1);
        txtCenter(tft, cx, 110, "FLAT FRONT", ACC_SKY, 1);
        drawThreePinPills(tft, e, cx, 132, 24, 6);
    } else if (e.pkg == PKG_SOT23) {
        tft.fillRect(cx - 8, 76, 16, 20, rgb565(200, 210, 224));
        tft.fillRect(cx - 36, 142, 16, 20, rgb565(200, 210, 224));
        tft.fillRect(cx + 20, 142, 16, 20, rgb565(200, 210, 224));
        tft.fillRoundRect(cx - 46, 96, 92, 46, 4, rgb565(28, 32, 42));
        tft.drawRoundRect(cx - 46, 96, 92, 46, 4, CARD_RIM);
        txtCenter(tft, cx, 115, e.name, TXT_WHITE, 1);
        const char* p3 = pinName(e, 2); uint16_t c3 = pinColor(p3);
        tft.fillRoundRect(cx - 18, 56, 36, 17, 4, BG_VOID); tft.drawRoundRect(cx - 18, 56, 36, 17, 4, c3);
        txtCenter(tft, cx, 61, p3, c3, 1);
        const char* p1 = pinName(e, 0); uint16_t c1 = pinColor(p1);
        tft.fillRoundRect(cx - 46, 166, 36, 17, 4, BG_VOID); tft.drawRoundRect(cx - 46, 166, 36, 17, 4, c1);
        txtCenter(tft, cx - 28, 171, p1, c1, 1);
        const char* p2 = pinName(e, 1); uint16_t c2 = pinColor(p2);
        tft.fillRoundRect(cx + 10, 166, 36, 17, 4, BG_VOID); tft.drawRoundRect(cx + 10, 166, 36, 17, 4, c2);
        txtCenter(tft, cx + 28, 171, p2, c2, 1);
    } else {
        tft.fillTriangle(cx - 56, 120, cx, 72, cx, 168, rgb565(170, 180, 195));
        tft.fillTriangle(cx + 56, 120, cx, 72, cx, 168, rgb565(150, 162, 178));
        tft.fillCircle(cx, 120, 32, rgb565(205, 215, 228));
        tft.drawCircle(cx, 120, 32, TXT_WHITE);
        tft.fillCircle(cx - 40, 120, 6, BG_VOID);
        tft.fillCircle(cx + 40, 120, 6, BG_VOID);
        txtCenter(tft, cx, 116, e.name, BG_VOID, 1);
        txtCenter(tft, cx - 28, 172, "1:B", ACC_AMBER, 1);
        txtCenter(tft, cx + 28, 172, "2:E", TXT_SOFT, 1);
        txtCenter(tft, cx, 188, "CASE = C", ACC_GREEN, 1);
    }
    drawSym(tft, e.sym, 248, 122);
}

// ---- VERTICAL AUTHENTIC REAL-WORLD DEV BOARDS & RF MODULES ----
static void drawVerticalBoard(Lcd& tft, const Entry& e) {
    bool isMod    = (e.pkg == PKG_MODULE);
    bool isEsp    = (e.cat == CAT_ESP_BOARD || e.cat == CAT_ESP_CHIP);
    bool isArd    = (e.cat == CAT_ARDUINO);
    bool isC3Mini = strstr(e.name, "SuperM") != nullptr;
    bool isXiao   = strstr(e.name, "XIAO") != nullptr;
    bool isD1     = strstr(e.name, "D1 Mini") != nullptr;
    bool isCam    = strstr(e.name, "CAM") != nullptr;
    bool isUno    = strstr(e.name, "Uno") != nullptr || strstr(e.name, "Leonardo") != nullptr;
    bool isMega   = strstr(e.name, "Mega") != nullptr;
    bool isDue    = strstr(e.name, "Due") != nullptr;
    bool isDigi   = strstr(e.name, "Digispark") != nullptr;
    bool isProM   = strstr(e.name, "Pro Mini") != nullptr;

    uint16_t pcbTop, pcbBot, rim;
    if (isD1)                        { pcbTop = rgb565(18, 92, 168); pcbBot = rgb565(10, 48, 96); rim = ACC_SKY; }
    else if (strstr(e.name, "S2"))   { pcbTop = rgb565(72, 24, 98);  pcbBot = rgb565(36, 12, 52); rim = ACC_PURPLE; }
    else if (isArd && !isDigi)       { pcbTop = rgb565(0, 132, 140); pcbBot = rgb565(0, 74, 82);  rim = ACC_CYAN; }
    else if (isCam)                  { pcbTop = rgb565(16, 40, 82);  pcbBot = rgb565(8, 22, 46);  rim = ACC_SKY; }
    else                             { pcbTop = rgb565(30, 34, 42);  pcbBot = rgb565(14, 16, 22); rim = isEsp ? ACC_GREEN : CARD_RIM; }

    const int16_t bx = 98, bw = 124, by = 54, bh = 148;
    const int16_t midX = bx + bw / 2;
    panel(tft, bx, by, bw, bh, 6, pcbTop, pcbBot, rim, 0, false);

    if (isMod) {
        // Top exposed gold meander PCB Wi-Fi antenna + brushed RF shield can
        tft.fillRect(bx + 18, by + 8, bw - 36, 30, rgb565(14, 16, 22));
        tft.drawFastHLine(bx + 24, by + 12, bw - 48, ACC_AMBER);
        for (int16_t x = bx + 26; x < bx + bw - 28; x += 14) {
            tft.drawFastVLine(x, by + 12, 18, ACC_AMBER);
            tft.drawFastHLine(x, by + 30, 7, ACC_AMBER);
            tft.drawFastVLine(x + 7, by + 12, 18, ACC_AMBER);
        }
        tft.fillRoundRect(bx + 18, by + 44, bw - 36, 86, 3, rgb565(172, 182, 198));
        tft.drawRoundRect(bx + 18, by + 44, bw - 36, 86, 3, TXT_WHITE);
        txtCenter(tft, midX, by + 84, e.name, BG_VOID, 1);
    } else if (isCam) {
        // Top inverted-F antenna, center OV2640 lens + white flash LED, bottom microSD slot
        tft.drawFastHLine(bx + 28, by + 10, 68, ACC_AMBER);
        tft.drawFastVLine(bx + 28, by + 10, 14, ACC_AMBER);
        tft.drawFastVLine(bx + 54, by + 10, 10, ACC_AMBER);
        tft.fillRoundRect(midX - 24, by + 26, 48, 48, 6, rgb565(20, 24, 32));
        tft.fillCircle(midX, by + 50, 17, rgb565(56, 66, 82));
        tft.fillCircle(midX, by + 50, 11, rgb565(18, 42, 92));
        tft.fillCircle(midX - 4, by + 46, 3, ACC_CYAN);
        tft.fillRect(bx + 20, by + 84, 14, 14, rgb565(250, 248, 220));
        tft.drawRect(bx + 20, by + 84, 14, 14, ACC_AMBER);
        tft.fillRoundRect(bx + 24, by + 104, bw - 48, 36, 3, rgb565(178, 190, 206));
        tft.drawRoundRect(bx + 24, by + 104, bw - 48, 36, 3, TXT_WHITE);
        txtCenter(tft, midX, by + 118, "microSD", BG_VOID, 1);
    } else if (isC3Mini) {
        // Flipped 180 deg: USB-C at TOP, BOOT/RST upper, C3 QFN center, blue IO8 LED lower, RED ANT at BOTTOM!
        tft.fillRoundRect(midX - 20, by - 4, 40, 22, 4, rgb565(192, 202, 218));
        tft.drawRoundRect(midX - 20, by - 4, 40, 22, 4, TXT_WHITE);
        tft.fillRect(bx + 22, by + 26, 16, 11, rgb565(200, 210, 224)); // BOOT
        tft.fillRect(bx + bw - 38, by + 26, 16, 11, rgb565(200, 210, 224)); // RST
        tft.fillRect(midX - 18, by + 48, 36, 36, rgb565(20, 24, 30));
        tft.drawRect(midX - 18, by + 48, 36, 36, CARD_RIM);
        txtCenter(tft, midX, by + 62, "C3", ACC_CYAN, 1);
        tft.fillCircle(midX, by + 98, 4, ACC_SKY);
        tft.fillRoundRect(midX - 20, by + bh - 28, 40, 22, 3, rgb565(195, 36, 46));
        tft.drawRoundRect(midX - 20, by + bh - 28, 40, 22, 3, TXT_WHITE);
        txtCenter(tft, midX, by + bh - 21, "ANT", TXT_WHITE, 1);
    } else if (strstr(e.name, "S2 Mini")) {
        // Wemos / LOLIN S2 Mini: USB-C at TOP, purple PCB, S2 QFN center, RST/0 buttons lower
        tft.fillRoundRect(midX - 20, by - 4, 40, 22, 4, rgb565(192, 202, 218));
        tft.drawRoundRect(midX - 20, by - 4, 40, 22, 4, TXT_WHITE);
        tft.fillRect(midX - 20, by + 44, 40, 40, rgb565(20, 24, 30));
        tft.drawRect(midX - 20, by + 44, 40, 40, CARD_RIM);
        txtCenter(tft, midX, by + 60, "S2", ACC_PURPLE, 1);
        tft.fillCircle(midX, by + 98, 3, ACC_SKY);
        tft.fillRect(bx + 22, by + 112, 16, 11, rgb565(200, 210, 224));
        tft.fillRect(bx + bw - 38, by + 112, 16, 11, rgb565(200, 210, 224));
    } else if (isXiao) {
        // Compact XIAO: top USB-C, center silver shield can
        tft.fillRoundRect(midX - 19, by - 4, 38, 22, 4, rgb565(192, 202, 218));
        tft.drawRoundRect(midX - 19, by - 4, 38, 22, 4, TXT_WHITE);
        tft.fillRoundRect(bx + 24, by + 34, bw - 48, 72, 3, rgb565(172, 182, 198));
        tft.drawRoundRect(bx + 24, by + 34, bw - 48, 72, 3, TXT_WHITE);
        txtCenter(tft, midX, by + 66, "XIAO C3", BG_VOID, 1);
        tft.fillCircle(midX, by + 122, 3, ACC_AMBER);
    } else if (isUno || isMega || isDue) {
        // Iconic Arduino Uno/Mega/Due vertical: USB-B + DC jack top, DIP-28/QFP center, RST + ICSP bottom
        tft.fillRoundRect(bx + 18, by - 4, 34, 28, 2, rgb565(192, 204, 218));
        tft.drawRoundRect(bx + 18, by - 4, 34, 28, 2, TXT_WHITE);
        tft.fillRoundRect(bx + bw - 48, by - 2, 28, 28, 2, rgb565(22, 24, 28));
        tft.drawRoundRect(bx + bw - 48, by - 2, 28, 28, 2, rgb565(90, 100, 115));
        if (isUno && strstr(e.name, "Uno")) {
            tft.fillRect(midX - 14, by + 40, 28, 74, rgb565(24, 28, 34));
            tft.drawRect(midX - 14, by + 40, 28, 74, CARD_RIM);
            txtCenter(tft, midX, by + 73, "328P", TXT_SOFT, 1);
        } else {
            tft.fillRect(midX - 22, by + 52, 44, 44, rgb565(24, 28, 34));
            tft.drawRect(midX - 22, by + 52, 44, 44, CARD_RIM);
            txtCenter(tft, midX, by + 70, isDue ? "SAM3" : "2560", TXT_SOFT, 1);
        }
        tft.fillRoundRect(bx + 20, by + 42, 16, 16, 3, rgb565(215, 42, 42));
        for (int8_t rx = 0; rx < 3; rx++)
            for (int8_t ry = 0; ry < 2; ry++)
                tft.fillCircle(midX - 10 + rx * 10, by + 126 + ry * 9, 2, ACC_AMBER);
        tft.fillCircle(bx + bw - 26, by + 44, 2, ACC_GREEN);
        tft.fillCircle(bx + bw - 26, by + 54, 2, ACC_AMBER);
    } else if (isDigi) {
        // Digispark USB-A gold fingers protruding at top!
        tft.fillRect(midX - 24, by - 10, 48, 16, rgb565(30, 34, 42));
        for (int8_t i = 0; i < 4; i++) tft.fillRect(midX - 20 + i * 11, by - 8, 7, 12, ACC_AMBER);
        tft.fillRect(midX - 20, by + 48, 40, 34, rgb565(24, 28, 34));
        tft.drawRect(midX - 20, by + 48, 40, 34, CARD_RIM);
        txtCenter(tft, midX, by + 61, "ATtiny", TXT_WHITE, 1);
    } else if (isEsp) {
        // ESP32 DevKit / NodeMCU / D1 Mini / S2 / S3 / C6: top antenna, WROOM/ESP-12 shield, bottom USB + EN/BOOT
        tft.fillRect(bx + 24, by + 8, bw - 48, 22, rgb565(14, 16, 22));
        for (int16_t x = bx + 28; x < bx + bw - 30; x += 12) {
            tft.drawFastVLine(x, by + 10, 16, ACC_AMBER);
            tft.drawFastHLine(x, by + 26, 6, ACC_AMBER);
            tft.drawFastVLine(x + 6, by + 10, 16, ACC_AMBER);
        }
        tft.fillRoundRect(bx + 22, by + 34, bw - 44, 62, 3, rgb565(172, 182, 198));
        tft.drawRoundRect(bx + 22, by + 34, bw - 44, 62, 3, TXT_WHITE);
        txtCenter(tft, midX, by + 61, isD1 ? "ESP-12" : "WROOM", BG_VOID, 1);
        tft.fillCircle(midX, by + 108, 3, ACC_PINK);
        tft.fillRect(bx + 20, by + 112, 16, 11, rgb565(200, 210, 224));
        tft.fillRect(bx + bw - 36, by + 112, 16, 11, rgb565(200, 210, 224));
        tft.fillRoundRect(midX - 18, by + bh - 19, 36, 23, 4, rgb565(192, 202, 218));
        tft.drawRoundRect(midX - 18, by + bh - 19, 36, 23, 4, TXT_WHITE);
    } else {
        // Nano / Micro / Pro Mini vertical: top USB (or 6-pin FTDI), center 45° diamond TQFP-32, RST btn
        if (!isProM) {
            tft.fillRoundRect(midX - 18, by - 4, 36, 22, 4, rgb565(192, 202, 218));
            tft.drawRoundRect(midX - 18, by - 4, 36, 22, 4, TXT_WHITE);
        } else {
            for (int8_t i = 0; i < 6; i++) tft.fillCircle(bx + 24 + i * 15, by + 10, 3, ACC_AMBER);
        }
        int16_t mcy = by + 70;
        tft.fillTriangle(midX, mcy - 22, midX + 22, mcy, midX, mcy + 22, rgb565(24, 28, 34));
        tft.fillTriangle(midX, mcy - 22, midX - 22, mcy, midX, mcy + 22, rgb565(24, 28, 34));
        tft.drawLine(midX, mcy - 22, midX + 22, mcy, CARD_RIM);
        tft.drawLine(midX + 22, mcy, midX, mcy + 22, CARD_RIM);
        tft.drawLine(midX, mcy + 22, midX - 22, mcy, CARD_RIM);
        tft.drawLine(midX - 22, mcy, midX, mcy - 22, CARD_RIM);
        tft.fillRoundRect(midX - 8, by + 112, 16, 16, 3, TXT_WHITE);
        tft.fillCircle(bx + 24, by + 120, 3, ACC_GREEN);
    }

    // Left & Right vertical gold pin header rails (scrollable with Hold U/D!)
    uint8_t half = (uint8_t)((e.pinCnt + 1) / 2);
    const uint8_t VIS_ROWS = 8;
    if (half <= VIS_ROWS) g_pinScroll = 0;
    else if (g_pinScroll > half - VIS_ROWS) g_pinScroll = (uint8_t)(half - VIS_ROWS);
    uint8_t rows = half < VIS_ROWS ? half : VIS_ROWS;
    int16_t stepY = 17;

    tft.setTextSize(1); tft.setTextWrap(false);
    for (uint8_t r = 0; r < rows; r++) {
        uint8_t pL = (uint8_t)(g_pinScroll + r);
        uint8_t pR = (uint8_t)(half + g_pinScroll + r);
        int16_t py = by + 10 + r * stepY;

        if (pL < half) {
            const char* nm = pinName(e, pL);
            if (nm[0] != 0) {
                uint16_t pnum = realPinNum(e, pL);
                uint16_t pc = pinColor(nm);
                tft.fillCircle(bx + 6, py + 5, 3, ACC_AMBER);
                tft.drawFastHLine(bx - 4, py + 5, 8, pc);
                char nbuf[6];
                snprintf(nbuf, sizeof(nbuf), "%u", (unsigned)pnum);
                int16_t numX = (pnum >= 10) ? (bx - 18) : (bx - 12);
                tft.setTextColor(ACC_AMBER); tft.setCursor(numX, py + 2); tft.print(nbuf);
                int16_t nx = bx - 22 - (int16_t)strlen(nm) * 6;
                if (nx < 4) nx = 4;
                tft.setTextColor(pc); tft.setCursor(nx, py + 2); tft.print(nm);
            }
        }
        if (pR < e.pinCnt) {
            const char* nm = pinName(e, pR);
            if (nm[0] != 0) {
                uint16_t pnum = realPinNum(e, pR);
                uint16_t pc = pinColor(nm);
                tft.fillCircle(bx + bw - 6, py + 5, 3, ACC_AMBER);
                tft.drawFastHLine(bx + bw - 4, py + 5, 8, pc);
                char nbuf[6];
                snprintf(nbuf, sizeof(nbuf), "%u", (unsigned)pnum);
                tft.setTextColor(ACC_AMBER); tft.setCursor(bx + bw + 7, py + 2); tft.print(nbuf);
                tft.setTextColor(pc); tft.setCursor(bx + bw + 23, py + 2); tft.print(nm);
            }
        }
    }
    if (half > VIS_ROWS) {
        if (g_pinScroll > 0) tft.fillTriangle(midX, by - 9, midX - 7, by - 2, midX + 7, by - 2, ACC_CYAN);
        if (g_pinScroll + rows < half) tft.fillTriangle(midX, by + bh + 9, midX - 7, by + bh + 2, midX + 7, by + bh + 2, ACC_CYAN);
    }
    tft.setTextWrap(true);
}

static void drawDiagram(Lcd& tft) {
    const Entry& e = entry(activeEntryIdx(g_sel));
    tft.fillScreen(BG_VOID);
    char pc[12]; snprintf(pc, sizeof(pc), "%u PIN", (unsigned)realPinCount(e));
    drawHdr(tft, e.name, pc, ACC_AMBER);
    panel(tft, 6, 27, 308, 20, 4, CARD_TOP, CARD_BOT, DIV_LINE, 0, false);
    char sub[52]; snprintf(sub, sizeof(sub), "%s   |   %s", e.desc, e.spec);
    txtCenter(tft, 160, 33, sub, ACC_SKY, 1);

    if (e.pkg == PKG_DIP || e.pkg == PKG_QFN) drawDipOrQfn(tft, e);
    else if (e.pkg == PKG_MODULE || e.pkg == PKG_BOARD) drawVerticalBoard(tft, e);
    else drawDiscrete(tft, e);

    drawFoot(tft, "RUN pin info | U/D scroll | L/R part | OK list");
}

// ---- Full Pin Function Reference Screen (Press RUN inside diagram!) ----
static void drawPinInfo(Lcd& tft) {
    const Entry& e = entry(activeEntryIdx(g_sel));
    tft.fillScreen(BG_VOID);
    char pg[16];
    const uint8_t VIS = 8;
    uint16_t rcnt = realPinCount(e);
    if (rcnt <= VIS) g_infoScroll = 0;
    else if (g_infoScroll > rcnt - VIS) g_infoScroll = (uint8_t)(rcnt - VIS);
    snprintf(pg, sizeof(pg), "%u-%u/%u", (unsigned)(g_infoScroll + 1),
             (unsigned)(g_infoScroll + (rcnt < VIS ? rcnt : VIS)), (unsigned)rcnt);
    drawHdr(tft, e.name, pg, ACC_GREEN);

    panel(tft, 6, 28, 308, 182, 6, BG_VOID, BAR_BOT, ACC_GREEN, CARD_SHEEN, false);
    tft.fillRect(8, 30, 304, 15, BAR_TOP);
    tft.drawFastHLine(8, 45, 304, ACC_GREEN);
    tft.setTextSize(1); tft.setTextWrap(false);
    tft.setTextColor(ACC_CYAN); tft.setCursor(14, 34); tft.print("#  PIN      FUNCTION / DESCRIPTION");

    uint8_t seen = 0, drawn = 0;
    for (uint8_t idx = 0; idx < e.pinCnt && drawn < VIS; idx++) {
        const char* pn = pinName(e, idx);
        if (pn[0] == 0) continue;
        seen++;
        if (seen <= g_infoScroll) continue;
        const char* fn = pinFunc(e, pn, idx);
        int16_t ry = 49 + drawn * 20;
        if (drawn & 1) tft.fillRect(10, ry - 2, 300, 18, lerp565(BG_VOID, BAR_TOP, 1, 2));
        char num[6]; snprintf(num, sizeof(num), "%2u", (unsigned)seen);
        tft.setTextColor(ACC_AMBER); tft.setCursor(14, ry + 3); tft.print(num);
        tft.setTextColor(pinColor(pn)); tft.setCursor(36, ry + 3); tft.print(pn);
        tft.setTextColor(TXT_WHITE); tft.setCursor(86, ry + 3);
        char clip[37]; strncpy(clip, fn, 36); clip[36] = 0;
        tft.print(clip);
        drawn++;
    }
    tft.setTextWrap(true);
    drawFoot(tft, "U/D scroll pins | RUN/OK diagram | Hold OK hub");
}

// ---- MODE-Hold On-Device Search Keyboard (non-letter sentinels: '<'=DEL, '!'=CLR, '#'=GO) ----
static const char KB[4][10] = {
    { 'A','B','C','D','E','F','G','H','I','J' },
    { 'K','L','M','N','O','P','Q','R','S','T' },
    { 'U','V','W','X','Y','Z','0','1','2','3' },
    { '4','5','6','7','8','9','-','<','!','#' }
};

static void drawSearch(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    bool wasFilt = g_filterOn;
    g_filterOn = true;
    uint16_t hits = activeCount();
    g_filterOn = wasFilt;

    char mStr[16]; snprintf(mStr, sizeof(mStr), "%u HITS", (unsigned)hits);
    drawHdr(tft, "SEARCH IC", mStr, ACC_AMBER);

    // Query display box
    panel(tft, 10, 30, 300, 32, 6, BG_VOID, BAR_BOT, SEL_RIM, CARD_SHEEN, false);
    tft.setTextSize(2); tft.setTextWrap(false);
    tft.setTextColor(ACC_CYAN); tft.setCursor(22, 39); tft.print("> ");
    tft.setTextColor(TXT_WHITE); tft.print(g_query[0] ? g_query : "_");
    tft.setTextWrap(true);

    // 10x4 crisp Sapphire Glass Keyboard
    for (uint8_t r = 0; r < 4; r++) {
        for (uint8_t c = 0; c < 10; c++) {
            int16_t kx = 10 + c * 30;
            int16_t ky = 72 + r * 33;
            bool act = (r == g_kbRow && c == g_kbCol);
            char ch = KB[r][c];
            uint16_t top = act ? SEL_TOP : (ch == '#' ? rgb565(12,110,68) : (ch == '<' || ch == '!') ? rgb565(110,32,52) : CARD_TOP);
            uint16_t bot = act ? SEL_BOT : BAR_BOT;
            panel(tft, kx, ky, 28, 29, 5, top, bot, act ? SEL_RIM : CARD_RIM, act ? SEL_SHEEN : 0, act);
            char lbl[4];
            if (ch == '<') strcpy(lbl, "DEL");
            else if (ch == '!') strcpy(lbl, "CLR");
            else if (ch == '#') strcpy(lbl, "GO");
            else { lbl[0] = ch; lbl[1] = 0; }
            txtCenter(tft, kx + 14, ky + 11, lbl, act ? TXT_WHITE : (ch == '#' ? ACC_GREEN : TXT_SOFT), 1);
        }
    }
    drawFoot(tft, "U/D/L/R key | OK type | AUTO del | RUN search");
}

static void draw(Lcd& tft) {
    g_dirty = false;
    switch (g_mode) {
        case M_LIST:   drawList(tft);    break;
        case M_DIAG:   drawDiagram(tft); break;
        case M_INFO:   drawPinInfo(tft); break;
        case M_SEARCH: drawSearch(tft);  break;
    }
}

void enter(Lcd& tft) {
    g_mode = M_LIST;
    g_filterOn = false;
    g_pinScroll = 0;
    g_infoScroll = 0;
    g_dirty = true;
    draw(tft);
}

bool poll(Lcd& tft, uint8_t ok, uint8_t modePress) {
    if (ok == Keys::LONG) return false;

    // MODE Hold opens Search from list/diagram/info!
    if (modePress == Keys::LONG && g_mode != M_SEARCH) {
        g_mode = M_SEARCH;
        g_dirty = true;
        draw(tft);
        return true;
    }

    if (g_mode == M_SEARCH) {
        if (modePress == Keys::SHORT) { g_mode = M_LIST; g_dirty = true; draw(tft); return true; }
        if (Keys::repeat(Keys::RIGHT)) { g_kbCol = (uint8_t)((g_kbCol + 1) % 10); g_dirty = true; }
        if (Keys::repeat(Keys::LEFT))  { g_kbCol = (uint8_t)((g_kbCol + 9) % 10); g_dirty = true; }
        if (Keys::repeat(Keys::DOWN))  { g_kbRow = (uint8_t)((g_kbRow + 1) % 4); g_dirty = true; }
        if (Keys::repeat(Keys::UP))    { g_kbRow = (uint8_t)((g_kbRow + 3) % 4); g_dirty = true; }
        if (Keys::repeat(Keys::AUTO))  { size_t l = strlen(g_query); if (l) g_query[l - 1] = 0; g_dirty = true; }
        if (Keys::hit(Keys::RUN)) {
            g_filterOn = (g_query[0] != 0);
            g_sel = 0; g_listOff = 0; g_mode = M_LIST; g_dirty = true;
        }
        if (ok == Keys::SHORT) {
            char ch = KB[g_kbRow][g_kbCol];
            size_t l = strlen(g_query);
            if (ch == '<') { if (l) g_query[l - 1] = 0; }
            else if (ch == '!') { g_query[0] = 0; }
            else if (ch == '#') { g_filterOn = (g_query[0] != 0); g_sel = 0; g_listOff = 0; g_mode = M_LIST; }
            else if (l + 1 < sizeof(g_query)) { g_query[l] = ch; g_query[l + 1] = 0; }
            g_dirty = true;
        }
        if (g_dirty) draw(tft);
        return true;
    }

    if (modePress == Keys::SHORT) {
        if (g_mode == M_INFO) { g_mode = M_DIAG; g_dirty = true; draw(tft); return true; }
        if (g_mode == M_DIAG) { g_mode = M_LIST; g_dirty = true; draw(tft); return true; }
        if (g_filterOn)       { g_filterOn = false; g_query[0] = 0; g_sel = 0; g_listOff = 0; g_dirty = true; draw(tft); return true; }
        return false;
    }

    uint16_t cnt = activeCount();
    if (g_mode == M_LIST) {
        if (!g_filterOn && Keys::repeat(Keys::RIGHT)) { g_cat = (uint8_t)((g_cat + 1) % NCAT); g_sel = 0; g_listOff = 0; g_dirty = true; }
        if (!g_filterOn && Keys::repeat(Keys::LEFT))  { g_cat = (uint8_t)((g_cat + NCAT - 1) % NCAT); g_sel = 0; g_listOff = 0; g_dirty = true; }
        if (Keys::repeat(Keys::DOWN) && cnt) { g_sel = (uint16_t)((g_sel + 1) % cnt); g_dirty = true; }
        if (Keys::repeat(Keys::UP) && cnt)   { g_sel = (uint16_t)((g_sel + cnt - 1) % cnt); g_dirty = true; }
        if (Keys::repeat(Keys::AUTO) && cnt) { g_sel = (uint16_t)((g_sel + 10) % cnt); g_dirty = true; }
        if (Keys::repeat(Keys::RUN) && cnt)  { g_sel = (uint16_t)((g_sel + cnt - (cnt >= 10 ? 10 : 1)) % cnt); g_dirty = true; }
        if (ok == Keys::SHORT && cnt)     { g_mode = M_DIAG; g_pinScroll = 0; g_dirty = true; }
    } else if (g_mode == M_DIAG) {
        if (Keys::hit(Keys::RUN))         { g_mode = M_INFO; g_infoScroll = 0; g_dirty = true; }
        else if (ok == Keys::SHORT)       { g_mode = M_LIST; g_dirty = true; }
        if (Keys::repeat(Keys::RIGHT) && cnt){ g_sel = (uint16_t)((g_sel + 1) % cnt); g_pinScroll = 0; g_dirty = true; }
        if (Keys::repeat(Keys::LEFT) && cnt) { g_sel = (uint16_t)((g_sel + cnt - 1) % cnt); g_pinScroll = 0; g_dirty = true; }
        if (Keys::repeat(Keys::DOWN))        { g_pinScroll++; g_dirty = true; }
        if (Keys::repeat(Keys::UP))          { if (g_pinScroll > 0) { g_pinScroll--; g_dirty = true; } }
    } else if (g_mode == M_INFO) {
        if (Keys::hit(Keys::RUN) || ok == Keys::SHORT) { g_mode = M_DIAG; g_dirty = true; }
        if (Keys::repeat(Keys::DOWN)) { g_infoScroll++; g_dirty = true; }
        if (Keys::repeat(Keys::UP))   { if (g_infoScroll > 0) { g_infoScroll--; g_dirty = true; } }
    }

    if (g_dirty) draw(tft);
    return true;
}

}  // namespace PinoutView
