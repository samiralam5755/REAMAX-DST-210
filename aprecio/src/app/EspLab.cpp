#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include "EspLab.h"
#include "EspCalc.h"
#include "PinoutView.h"
#include "GlassUi.h"
#include "Keys.h"
#include "Link.h"
#include "Theme.h"

namespace EspLab {

using namespace GlassUi;

enum View : uint8_t { V_HOME, V_UART, V_I2C, V_GALLERY, V_PWM, V_PINOUT, V_CALC };
static View     g_view = V_HOME;
static uint8_t  g_hubPage = 0;      // 0:LAB  1:CODES  2:CIRCUITS
static uint8_t  g_hubSel = 0;       // 0..4 within page
static bool     g_dirty = true;

// ---- Aux I2C Scanner ----
static char     g_i2cList[192] = "Press RUN to scan I2C\n(SDA=GPIO4, SCL=GPIO5)";
static uint8_t  g_i2cCnt = 0;

// ---- Aux PWM (GPIO10) ----
static const uint32_t PWM_FREQS[] = { 100, 500, 1000, 2000, 5000, 10000, 20000, 40000 };
static const uint8_t  NPWM_FREQ = sizeof(PWM_FREQS) / sizeof(PWM_FREQS[0]);
static bool     g_pwmOn = false;
static uint8_t  g_pwmFreqIdx = 2;
static uint8_t  g_pwmDuty = 50;

// ---- Aux UART0 Terminal (GPIO20 RX / GPIO21 TX) ----
static const uint32_t BAUDS[] = { 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600 };
static const uint8_t  NBAUDS = sizeof(BAUDS) / sizeof(BAUDS[0]);
static char     g_uartLog[1024];
static uint16_t g_uartLen = 0;
static uint32_t g_uartBaud = 115200;
static bool     g_uartHold = false;
static int16_t  g_uartScroll = 0;

// ---- LittleFS Offline Gallery ----
static char     g_fsItems[8][40];
static uint8_t  g_fsCnt = 0;
static uint8_t  g_fsListOff = 0;
static uint8_t  g_fsTotalFiles = 0;
static int8_t   g_fsSel = 0;
static uint32_t g_fsFreeKb = 0, g_fsRows = 0;
static bool     g_fsRec = false;
static bool     g_fsViewing = false;
static char     g_fsViewTitle[40];
static char     g_fsViewKind[8] = "json";
static uint16_t g_fsViewOff = 0;
static uint16_t g_fsViewTotal = 0;
static char     g_fsViewBody[240];

static int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void txtCenter(Lcd& tft, int16_t cx, int16_t y, const char* s, uint16_t fg, uint16_t bg, uint8_t sz = 1) {
    (void)bg;
    int16_t w = (int16_t)strlen(s) * 6 * sz - sz;
    if (w < 0) w = 0;
    tft.setTextSize(sz); tft.setTextWrap(false);
    tft.setTextColor(fg);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
    tft.setTextWrap(true);
}

static void drawHeader(Lcd& tft, const char* tag, const char* pill, uint16_t pillCol) {
    panel(tft, 4, 2, 312, 22, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    tft.fillRoundRect(10, 8, 7, 9, 2, ACC_CYAN);
    tft.setTextSize(1); tft.setTextWrap(false);
    tft.setTextColor(ACC_CYAN); tft.setCursor(21, 9); tft.print("REAMAX");
    tft.setTextColor(CARD_RIM); tft.setCursor(60, 9); tft.print("|");
    tft.setTextColor(TXT_WHITE); tft.setCursor(69, 9); tft.print(tag);
    if (pill && pill[0]) {
        int16_t pw = (int16_t)strlen(pill) * 6 + 12;
        int16_t px = 310 - pw;
        tft.fillRoundRect(px, 5, pw, 16, 4, BG_VOID);
        tft.drawRoundRect(px, 5, pw, 16, 4, pillCol);
        txtCenter(tft, px + pw / 2, 9, pill, pillCol, BG_VOID, 1);
    }
    tft.setTextWrap(true);
}

static void drawFooter(Lcd& tft, const char* hint) {
    panel(tft, 4, 214, 312, 23, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    txtCenter(tft, 160, 222, hint, TXT_SOFT, lerp565(BAR_TOP, BAR_BOT, 1, 2), 1);
}

// ---- Callbacks from Link.cpp ----
void onI2cResult(const char* line) {
    g_i2cCnt = (uint8_t)Link::fieldNum(line, "n", 0);
    if (!Link::field(line, "d", g_i2cList, sizeof(g_i2cList)) || !g_i2cList[0])
        strcpy(g_i2cList, "No I2C devices found");
    if (g_view == V_I2C) g_dirty = true;
}

void onAuxBaud(const char* line) {
    int32_t b = Link::fieldNum(line, "baud", 0);
    if (b >= 1200 && b <= 921600) { g_uartBaud = (uint32_t)b; if (g_view == V_UART) g_dirty = true; }
}

void onAuxRx(const char* line) {
    int32_t b = Link::fieldNum(line, "baud", 0);
    if (b >= 1200 && b <= 921600) g_uartBaud = (uint32_t)b;
    char hx[128];
    if (!Link::field(line, "h", hx, sizeof(hx))) return;
    bool added = false;
    for (uint16_t i = 0; hx[i] && hx[i + 1]; i += 2) {
        int hi = hexVal(hx[i]), lo = hexVal(hx[i + 1]);
        if (hi < 0 || lo < 0) continue;
        uint8_t c = (uint8_t)((hi << 4) | lo);
        if (c == '\r') continue;
        if (g_uartLen >= sizeof(g_uartLog) - 2) {
            memmove(g_uartLog, g_uartLog + 128, g_uartLen - 128);
            g_uartLen -= 128;
        }
        g_uartLog[g_uartLen++] = ((c >= 32 && c < 127) || c == '\n') ? (char)c : '.';
        added = true;
    }
    g_uartLog[g_uartLen] = 0;
    if (added && g_view == V_UART && !g_uartHold) g_dirty = true;
}

void onFsList(const char* line) {
    g_fsFreeKb = (uint32_t)Link::fieldNum(line, "freeKb", 0);
    g_fsRec    = Link::fieldNum(line, "rec", 0) != 0;
    g_fsRows   = (uint32_t)Link::fieldNum(line, "rows", 0);
    g_fsListOff = (uint8_t)Link::fieldNum(line, "off", 0);
    g_fsTotalFiles = (uint8_t)Link::fieldNum(line, "total", 0);
    char csv[250] = "";
    Link::field(line, "d", csv, sizeof(csv));
    g_fsCnt = 0;
    const char* p = csv;
    while (*p && g_fsCnt < 8) {
        uint8_t k = 0;
        while (*p && *p != ',' && k < sizeof(g_fsItems[0]) - 1) g_fsItems[g_fsCnt][k++] = *p++;
        g_fsItems[g_fsCnt][k] = 0;
        if (k) g_fsCnt++;
        if (*p == ',') p++;
    }
    if (g_fsSel >= (int8_t)g_fsCnt) g_fsSel = g_fsCnt ? (int8_t)(g_fsCnt - 1) : 0;
    if (g_view == V_GALLERY) g_dirty = true;
}

void onFsView(const char* line) {
    Link::field(line, "name", g_fsViewTitle, sizeof(g_fsViewTitle));
    if (!Link::field(line, "kind", g_fsViewKind, sizeof(g_fsViewKind))) strcpy(g_fsViewKind, "json");
    g_fsViewOff   = (uint16_t)Link::fieldNum(line, "off", 0);
    g_fsViewTotal = (uint16_t)Link::fieldNum(line, "total", 0);
    char raw[240] = "";
    if (!Link::field(line, "d", raw, sizeof(raw))) strcpy(raw, "(empty)");
    uint16_t j = 0;
    for (uint16_t i = 0; raw[i] && j + 1 < sizeof(g_fsViewBody); i++) {
        if (raw[i] == '\\' && raw[i + 1] == 'n') { g_fsViewBody[j++] = '\n'; i++; }
        else g_fsViewBody[j++] = raw[i];
    }
    g_fsViewBody[j] = 0;
    g_fsViewing = true;
    if (g_view == V_GALLERY) g_dirty = true;
}

static void sendPwm() {
    char b[80];
    snprintf(b, sizeof(b), "{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_pwm\",\"on\":%d,\"hz\":%lu,\"duty\":%u}",
             g_pwmOn ? 1 : 0, (unsigned long)PWM_FREQS[g_pwmFreqIdx], (unsigned)g_pwmDuty);
    Link::send(b);
}
static void sendBaud(uint32_t baud) {
    char b[72];
    snprintf(b, sizeof(b), "{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_uart_baud\",\"baud\":%lu}", (unsigned long)baud);
    Link::send(b);
}
static void requestFsList(uint8_t off) {
    char b[72];
    snprintf(b, sizeof(b), "{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_fs_list\",\"off\":%u}", (unsigned)off);
    Link::send(b);
}
static void requestFsView(const char* path, uint16_t off, bool tail) {
    char b[128];
    if (tail) snprintf(b, sizeof(b), "{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_fs_view\",\"path\":\"%s\",\"tail\":1}", path);
    else      snprintf(b, sizeof(b), "{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_fs_view\",\"path\":\"%s\",\"off\":%u}", path, (unsigned)off);
    Link::send(b);
}

// ---- Crisp Vector Icons for All 15 Hub Tools ----
static void drawHubIcon(Lcd& tft, uint8_t gid, int16_t cx, int16_t cy, bool sel) {
    uint16_t mc = sel ? TXT_WHITE : ACC_CYAN;
    switch (gid) {
        case 0: // UART Term
            tft.drawRoundRect(cx - 16, cy - 11, 32, 22, 3, mc);
            tft.drawLine(cx - 10, cy - 2, cx - 5, cy + 2, ACC_GREEN);
            tft.drawLine(cx - 5, cy + 2, cx - 10, cy + 6, ACC_GREEN);
            tft.drawFastHLine(cx - 2, cy + 6, 9, ACC_AMBER);
            tft.fillCircle(cx - 11, cy - 7, 1, ACC_PINK);
            tft.fillCircle(cx - 7, cy - 7, 1, ACC_GREEN);
            break;
        case 1: // I2C Scan
            tft.drawFastHLine(cx - 16, cy - 5, 32, mc);
            tft.drawFastHLine(cx - 16, cy + 5, 32, ACC_CYAN);
            tft.drawFastVLine(cx - 9, cy - 5, 10, DIV_LINE);
            tft.drawFastVLine(cx + 2, cy - 5, 10, DIV_LINE);
            tft.drawFastVLine(cx + 12, cy - 5, 10, DIV_LINE);
            tft.fillCircle(cx - 9, cy - 5, 3, ACC_GREEN);
            tft.fillCircle(cx + 2, cy + 5, 3, ACC_AMBER);
            tft.fillCircle(cx + 12, cy - 5, 3, ACC_CYAN);
            break;
        case 2: // Gallery
            tft.drawRoundRect(cx - 11, cy - 12, 24, 20, 2, ACC_AMBER);
            tft.fillRoundRect(cx - 15, cy - 8, 26, 20, 2, BG_VOID);
            tft.drawRoundRect(cx - 15, cy - 8, 26, 20, 2, sel ? TXT_WHITE : ACC_AMBER);
            tft.drawFastHLine(cx - 11, cy - 2, 18, ACC_CYAN);
            tft.drawFastHLine(cx - 11, cy + 3, 12, ACC_GREEN);
            tft.drawFastHLine(cx - 11, cy + 8, 15, ACC_PURPLE);
            break;
        case 3: // IC Pinout (302 Parts!)
            tft.fillRoundRect(cx - 11, cy - 12, 22, 24, 3, rgb565(32,38,52));
            tft.drawRoundRect(cx - 11, cy - 12, 22, 24, 3, mc);
            tft.fillCircle(cx - 6, cy - 7, 2, ACC_AMBER);
            for (int16_t y = -8; y <= 8; y += 5) {
                tft.fillRect(cx - 17, cy + y - 1, 6, 3, TXT_SOFT);
                tft.fillRect(cx + 11, cy + y - 1, 6, 3, TXT_SOFT);
            }
            break;
        case 4: // PWM Out
            tft.drawLine(cx - 20, cy + 7, cx - 12, cy + 7, ACC_GREEN);
            tft.drawFastVLine(cx - 12, cy - 7, 15, ACC_GREEN);
            tft.drawFastHLine(cx - 12, cy - 7, 12, ACC_GREEN);
            tft.drawFastVLine(cx, cy - 7, 15, ACC_GREEN);
            tft.drawFastHLine(cx, cy + 7, 12, ACC_GREEN);
            tft.drawFastVLine(cx + 12, cy - 7, 15, ACC_GREEN);
            tft.drawFastHLine(cx + 12, cy - 7, 8, ACC_GREEN);
            break;
        case 5: case 7: // Resistor & Val->Color
            tft.drawFastHLine(cx - 22, cy, 8, TXT_SOFT);
            tft.drawFastHLine(cx + 14, cy, 8, TXT_SOFT);
            tft.fillRoundRect(cx - 14, cy - 7, 28, 15, 5, gid == 7 ? rgb565(45,130,215) : rgb565(220,185,130));
            tft.drawRoundRect(cx - 14, cy - 7, 28, 15, 5, sel ? TXT_WHITE : ACC_AMBER);
            tft.fillRect(cx - 9, cy - 6, 3, 13, rgb565(250,220,0));
            tft.fillRect(cx - 4, cy - 6, 3, 13, rgb565(150,55,215));
            tft.fillRect(cx + 1, cy - 6, 3, 13, rgb565(225,35,35));
            tft.fillRect(cx + 7, cy - 6, 3, 13, rgb565(218,175,45));
            break;
        case 6: // Inductor 4/5B
            tft.drawFastHLine(cx - 22, cy, 8, TXT_SOFT);
            tft.drawFastHLine(cx + 14, cy, 8, TXT_SOFT);
            tft.fillRoundRect(cx - 14, cy - 7, 28, 15, 5, rgb565(40,180,125));
            tft.drawRoundRect(cx - 14, cy - 7, 28, 15, 5, ACC_GREEN);
            tft.fillRect(cx - 9, cy - 6, 3, 13, rgb565(250,220,0));
            tft.fillRect(cx - 3, cy - 6, 3, 13, rgb565(150,55,215));
            tft.fillRect(cx + 4, cy - 6, 3, 13, rgb565(139,69,19));
            break;
        case 8: // SMD Code
            tft.fillRect(cx - 16, cy - 8, 7, 16, TXT_SOFT);
            tft.fillRect(cx + 9, cy - 8, 7, 16, TXT_SOFT);
            tft.fillRect(cx - 9, cy - 8, 18, 16, rgb565(28,32,40));
            tft.drawRect(cx - 16, cy - 8, 32, 16, ACC_AMBER);
            txtCenter(tft, cx, cy - 3, "472", TXT_WHITE, rgb565(28,32,40), 1);
            break;
        case 9: // Cap Code
            tft.drawFastVLine(cx - 5, cy + 5, 9, TXT_SOFT);
            tft.drawFastVLine(cx + 5, cy + 5, 9, TXT_SOFT);
            tft.fillCircle(cx, cy - 2, 11, rgb565(235,126,28));
            tft.drawCircle(cx, cy - 2, 11, ACC_AMBER);
            txtCenter(tft, cx, cy - 5, "104", BG_VOID, rgb565(235,126,28), 1);
            break;
        case 10: // Ind Code
            tft.fillRoundRect(cx - 14, cy - 8, 28, 16, 4, rgb565(36,42,54));
            tft.drawRoundRect(cx - 14, cy - 8, 28, 16, 4, ACC_GREEN);
            txtCenter(tft, cx, cy - 3, "4R7", ACC_GREEN, rgb565(36,42,54), 1);
            break;
        case 11: // Ser / Par
            tft.drawFastHLine(cx - 18, cy - 5, 36, TXT_SOFT);
            tft.drawFastHLine(cx - 18, cy + 5, 36, TXT_SOFT);
            tft.fillRect(cx - 11, cy - 8, 10, 6, ACC_AMBER);
            tft.fillRect(cx + 1, cy - 8, 10, 6, ACC_AMBER);
            tft.fillRect(cx - 5, cy + 2, 10, 6, ACC_GREEN);
            break;
        case 12: // Ohm's Law
            tft.drawTriangle(cx, cy - 11, cx - 15, cy + 11, cx + 15, cy + 11, ACC_CYAN);
            txtCenter(tft, cx, cy - 2, "V", ACC_PINK, BG_VOID, 1);
            txtCenter(tft, cx - 6, cy + 4, "I", ACC_AMBER, BG_VOID, 1);
            txtCenter(tft, cx + 6, cy + 4, "R", ACC_GREEN, BG_VOID, 1);
            break;
        case 13: // Voltage Drop
            tft.drawFastHLine(cx - 18, cy - 6, 36, ACC_AMBER);
            tft.drawFastHLine(cx - 18, cy + 6, 36, ACC_SKY);
            tft.fillCircle(cx - 16, cy - 6, 3, ACC_PINK);
            tft.fillRect(cx + 10, cy - 8, 8, 16, ACC_GREEN);
            tft.fillTriangle(cx + 4, cy - 6, cx - 3, cy - 9, cx - 3, cy - 3, ACC_AMBER);
            break;
        default: // Battery Calc
            tft.drawRoundRect(cx - 16, cy - 8, 28, 16, 3, ACC_GREEN);
            tft.fillRect(cx + 12, cy - 4, 4, 8, TXT_WHITE);
            tft.fillRect(cx - 13, cy - 5, 6, 10, ACC_PINK);
            tft.fillRect(cx - 5, cy - 5, 6, 10, ACC_AMBER);
            tft.fillRect(cx + 3, cy - 5, 6, 10, ACC_GREEN);
            break;
    }
}

static void drawHome(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    static const char* const PNAME[3] = { "1. LAB TOOLS", "2. COLOR & CODE", "3. CIRCUITS" };
    char pgPill[12];
    snprintf(pgPill, sizeof(pgPill), "PAGE %u/3", (unsigned)(g_hubPage + 1));
    drawHeader(tft, "APPS", pgPill, ACC_CYAN);

    // 3 clickable-look page tabs
    int16_t tx = 6;
    for (uint8_t p = 0; p < 3; p++) {
        bool on = (p == g_hubPage);
        int16_t tw = 100;
        if (on) panel(tft, tx, 27, tw, 15, 4, SEL_TOP, SEL_BOT, SEL_RIM, SEL_SHEEN, false);
        else    { tft.fillRoundRect(tx, 27, tw, 15, 4, BAR_BOT); tft.drawRoundRect(tx, 27, tw, 15, 4, DIV_LINE); }
        txtCenter(tft, tx + tw / 2, 31, PNAME[p], on ? TXT_WHITE : TXT_SOFT, on ? SEL_BOT : BAR_BOT, 1);
        tx += 104;
    }

    static const char* const TITLE[15] = {
        "UART Term", "I2C Scan", "Gallery", "IC Pinout", "PWM Out",
        "Resistor",  "Inductor", "Val->Col", "SMD Code", "Cap Code",
        "Ind Code",  "Ser / Par", "Ohm Law", "Volt Drop", "Batt Calc"
    };
    static const char* const SUB[15] = {
        "RX20/TX21", "SDA4/SCL5", "LittleFS", "302 Parts", "GPIO10",
        "4/5 Band",  "4/5 Band",  "+ E24 Match", "+ EIA-96", "pF/nF/uF",
        "nH/uH/mH",  "R1 R2 R3",  "V / I / R / P", "AWG/Divider", "3D Runtime"
    };
    static const uint16_t ACC[15] = {
        ACC_GREEN, ACC_CYAN, ACC_AMBER, ACC_PINK, ACC_PURPLE,
        ACC_AMBER, ACC_GREEN, ACC_CYAN, ACC_AMBER, ACC_PINK,
        ACC_GREEN, ACC_CYAN, ACC_PINK, ACC_AMBER, ACC_GREEN
    };

    struct Rect { int16_t x, y, w, h; };
    static const Rect CARD[5] = {
        {   8,  46,  96, 76 },
        { 112,  46,  96, 76 },
        { 216,  46,  96, 76 },
        {   8, 128, 146, 68 },
        { 166, 128, 146, 68 },
    };

    for (uint8_t i = 0; i < 5; i++) {
        uint8_t gid = (uint8_t)(g_hubPage * 5 + i);
        bool sel = (i == g_hubSel);
        uint16_t top = sel ? SEL_TOP : CARD_TOP;
        uint16_t bot = sel ? SEL_BOT : CARD_BOT;
        panel(tft, CARD[i].x, CARD[i].y, CARD[i].w, CARD[i].h, 7,
              top, bot, sel ? SEL_RIM : CARD_RIM, sel ? SEL_SHEEN : CARD_SHEEN, sel);
        drawHubIcon(tft, gid, CARD[i].x + CARD[i].w / 2, CARD[i].y + 23, sel);
        txtCenter(tft, CARD[i].x + CARD[i].w / 2, CARD[i].y + 41, TITLE[gid], sel ? TXT_WHITE : TXT_SOFT, lerp565(top, bot, 2, 3), 1);
        txtCenter(tft, CARD[i].x + CARD[i].w / 2, CARD[i].y + 52, SUB[gid], sel ? ACC_CYAN : TH.muted, bot, 1);
        tft.fillRoundRect(CARD[i].x + 14, CARD[i].y + CARD[i].h - 6, CARD[i].w - 28, 3, 1, ACC[gid]);
    }

    // Page indicator dots
    for (uint8_t p = 0; p < 3; p++) {
        tft.fillCircle(148 + p * 12, 205, p == g_hubPage ? 3 : 2, p == g_hubPage ? ACC_CYAN : DIV_LINE);
    }

    drawFooter(tft, "L/R/U/D move | AUTO page | OK open | Hold exit");
}

// ---- Classic BIG Aux UART0 Terminal (sz=2, 24 chars x 8 lines) ----
static uint16_t countUartLines() {
    uint16_t lines = 1, col = 0;
    for (uint16_t i = 0; i < g_uartLen; i++) {
        char c = g_uartLog[i];
        if (c == '\n') { lines++; col = 0; }
        else { if (col >= 24) { lines++; col = 0; } col++; }
    }
    return lines;
}

static void drawUart(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    char bp[20];
    snprintf(bp, sizeof(bp), "%lu%s", (unsigned long)g_uartBaud, g_uartHold ? " HOLD" : " LIVE");
    drawHeader(tft, "UART TERM", bp, g_uartHold ? ACC_AMBER : ACC_GREEN);
    tft.fillRoundRect(6, 28, 308, 182, 6, 0x0021);
    tft.drawRoundRect(6, 28, 308, 182, 6, g_uartHold ? ACC_AMBER : CARD_RIM);
    tft.fillRect(8, 30, 304, 15, BAR_BOT);
    tft.drawFastHLine(8, 45, 304, DIV_LINE);
    tft.setTextSize(1); tft.setTextWrap(false);
    tft.setTextColor(ACC_CYAN, BAR_BOT); tft.setCursor(14, 34); tft.print("GPIO20 RX / 21 TX  8N1");

    uint16_t totLines = countUartLines();
    const int16_t VIS = 8;
    int16_t maxScr = totLines > VIS ? (int16_t)(totLines - VIS) : 0;
    if (g_uartScroll > maxScr) g_uartScroll = maxScr;
    int16_t startLine = (int16_t)totLines - VIS - g_uartScroll;
    if (startLine < 0) startLine = 0;
    char scBuf[22];
    if (g_uartHold) snprintf(scBuf, sizeof(scBuf), "HOLD %uB", (unsigned)g_uartLen);
    else if (g_uartScroll > 0) snprintf(scBuf, sizeof(scBuf), "UP %d/%d", (int)g_uartScroll, (int)maxScr);
    else snprintf(scBuf, sizeof(scBuf), "%uB END", (unsigned)g_uartLen);
    tft.setTextColor(g_uartHold ? ACC_AMBER : TXT_SOFT, BAR_BOT);
    tft.setCursor(240, 34); tft.print(scBuf);

    if (!g_uartLen) {
        txtCenter(tft, 160, 102, "Waiting for UART...", ACC_SKY, 0x0021, 2);
        txtCenter(tft, 160, 130, "Press AUTO to change baud rate", TXT_SOFT, 0x0021, 1);
    } else {
        tft.setTextSize(2); tft.setTextColor(ACC_GREEN, 0x0021);
        int16_t curLine = 0, col = 0, drawRow = 0;
        for (uint16_t i = 0; i < g_uartLen && drawRow < VIS; i++) {
            char c = g_uartLog[i];
            if (c == '\n') { curLine++; col = 0; if (curLine > startLine) drawRow++; continue; }
            if (col >= 24) { curLine++; col = 0; if (curLine > startLine && ++drawRow >= VIS) break; }
            if (curLine >= startLine) { tft.setCursor(12 + col * 12, 51 + drawRow * 19); tft.print(c); }
            col++;
        }
    }
    tft.setTextWrap(true);
    drawFooter(tft, "U/D scroll | AUTO baud | RUN hold | Hold OK");
}

// ---- I2C Scanner ----
static void drawI2c(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    char pill[16];
    snprintf(pill, sizeof(pill), "%u FOUND", (unsigned)g_i2cCnt);
    drawHeader(tft, "I2C SCAN", pill, g_i2cCnt ? ACC_GREEN : ACC_SKY);
    panel(tft, 6, 28, 308, 182, 6, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);
    tft.setTextSize(1); tft.setTextColor(TXT_SOFT, CARD_TOP);
    tft.setCursor(16, 36); tft.print("Bus: 3.3V ONLY  |  SDA=GPIO4  SCL=GPIO5  100kHz");
    tft.drawFastHLine(14, 48, 292, DIV_LINE);
    int16_t y = 58;
    const char* p = g_i2cList;
    tft.setTextWrap(false);
    while (*p && y < 194) {
        char row[26]; uint8_t k = 0;
        while (*p && *p != ',' && *p != '\n' && k < sizeof(row) - 1) row[k++] = *p++;
        row[k] = 0; if (*p == ',' || *p == '\n') p++;
        uint16_t rbg = lerp565(CARD_TOP, CARD_BOT, (uint8_t)(y - 28), 182);
        bool isAddr = (row[0] == '0' && row[1] == 'x');
        if (isAddr) tft.fillCircle(20, y + 6, 3, ACC_GREEN);
        tft.setTextSize(2); tft.setTextColor(isAddr ? ACC_CYAN : TXT_SOFT, rbg);
        tft.setCursor(isAddr ? 30 : 18, y); tft.print(row);
        y += 22;
    }
    tft.setTextWrap(true);
    drawFooter(tft, "RUN / OK scan  |  Hold OK back");
}

// ---- Colorful LittleFS Gallery ----
static bool isNumToken(const char* s) {
    if (!s || !*s) return false;
    uint8_t i = (*s == '-' || *s == '+') ? 1 : 0;
    if (!s[i]) return false;
    bool hasDig = false;
    for (; s[i]; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') hasDig = true;
        else if (c != '.' && c != 'e' && c != 'E' && c != '+' && c != '-') return false;
    }
    return hasDig;
}

static void drawGallery(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    if (g_fsViewing) {
        const char* fn = strrchr(g_fsViewTitle, '/');
        fn = fn ? fn + 1 : g_fsViewTitle;
        bool isCsv = !strcmp(g_fsViewKind, "csv");
        bool isCap = !strcmp(g_fsViewKind, "cap");
        bool isSnp = !strcmp(g_fsViewKind, "snap");
        uint16_t kCol = isCsv ? ACC_GREEN : isCap ? ACC_CYAN : isSnp ? ACC_AMBER : ACC_PURPLE;
        char pg[16];
        snprintf(pg, sizeof(pg), "L%u/%u", (unsigned)(g_fsViewOff + 1), (unsigned)(g_fsViewTotal ? g_fsViewTotal : 1));
        drawHeader(tft, isCsv ? "CSV LOG" : isCap ? "CAPTURE" : isSnp ? "SNAPSHOT" : "JSON VIEW", pg, kCol);
        panel(tft, 6, 28, 308, 182, 6, BG_VOID, BAR_BOT, kCol, CARD_SHEEN, false);
        tft.fillRect(8, 30, 304, 16, BAR_TOP);
        tft.drawFastHLine(8, 46, 304, kCol);
        tft.setTextSize(1); tft.setTextWrap(false);
        tft.setTextColor(TXT_WHITE, BAR_TOP); tft.setCursor(14, 34); tft.print(fn);
        if (isCsv) { tft.setTextColor(ACC_CYAN, BAR_TOP); tft.setCursor(164, 34); tft.print("MS | VAL | UNIT | AC"); }

        int16_t y = 52; uint8_t rowIdx = 0; const char* p = g_fsViewBody;
        while (*p && y < 198 && rowIdx < 8) {
            char ln[48]; uint8_t k = 0;
            while (*p && *p != '\n' && k < sizeof(ln) - 1) ln[k++] = *p++;
            ln[k] = 0; if (*p == '\n') p++;
            uint16_t rbg = (rowIdx & 1) ? lerp565(BG_VOID, BAR_TOP, 1, 2) : BG_VOID;
            tft.fillRect(10, y - 2, 300, 17, rbg);
            tft.drawFastVLine(10, y - 2, 17, kCol);
            if (isCsv) {
                if (g_fsViewOff == 0 && rowIdx == 0) {
                    tft.fillRect(10, y - 2, 300, 17, SEL_BOT);
                    tft.setTextColor(ACC_CYAN, SEL_BOT); tft.setCursor(16, y + 3); tft.print(ln);
                } else {
                    static const uint16_t CCOL[4] = { TXT_SOFT, ACC_AMBER, ACC_GREEN, ACC_SKY };
                    int16_t cx = 16; uint8_t ci = 0; const char* q = ln;
                    while (*q && cx < 298) {
                        char tok[20]; uint8_t tk = 0;
                        while (*q && *q != ',' && tk < sizeof(tok) - 1) tok[tk++] = *q++;
                        tok[tk] = 0; if (*q == ',') q++;
                        tft.setTextColor(CCOL[ci < 4 ? ci : 3], rbg);
                        tft.setCursor(cx, y + 3); tft.print(tok);
                        cx += (ci == 0) ? 72 : (ci == 1) ? 88 : 58; ci++;
                    }
                }
            } else {
                const char* colon = strchr(ln, ':');
                if (colon) {
                    uint8_t kl = (uint8_t)(colon - ln); if (kl > 22) kl = 22;
                    char key[24]; memcpy(key, ln, kl); key[kl] = 0;
                    const char* val = colon + 1; while (*val == ' ') val++;
                    tft.setTextColor(ACC_CYAN, rbg); tft.setCursor(16, y + 3); tft.print(key);
                    tft.setTextColor(CARD_RIM, rbg); tft.print(": ");
                    uint16_t vc = val[0] == '[' ? ACC_PURPLE
                                : (!strcasecmp(val, "true") || !strcasecmp(val, "PASS") || !strcasecmp(val, "OK")) ? ACC_GREEN
                                : (!strcasecmp(val, "false") || !strcasecmp(val, "FAIL") || !strcasecmp(val, "ERR")) ? ACC_PINK
                                : isNumToken(val) ? ACC_AMBER : TXT_WHITE;
                    tft.setTextColor(vc, rbg); tft.print(val);
                } else {
                    tft.setTextColor(ACC_PURPLE, rbg); tft.setCursor(16, y + 3); tft.print(ln);
                }
            }
            y += 18; rowIdx++;
        }
        tft.setTextWrap(true);
        drawFooter(tft, "U/D scroll | OK list | Hold AUTO del | Hold OK");
        return;
    }

    char hp[18];
    snprintf(hp, sizeof(hp), g_fsRec ? "REC %lu" : "%u FILES", (unsigned long)(g_fsRec ? g_fsRows : g_fsTotalFiles));
    drawHeader(tft, "GALLERY", hp, g_fsRec ? ACC_GREEN : ACC_AMBER);
    panel(tft, 6, 28, 308, 182, 6, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);
    tft.setTextSize(1); tft.setTextWrap(false);
    tft.setTextColor(TXT_SOFT, CARD_TOP); tft.setCursor(16, 36); tft.print("LittleFS Free: ");
    tft.setTextColor(ACC_GREEN, CARD_TOP); tft.print(g_fsFreeKb); tft.print(" KB");
    if (g_fsTotalFiles > 8) {
        char pg[16];
        snprintf(pg, sizeof(pg), "%u-%u/%u", (unsigned)(g_fsListOff + 1), (unsigned)(g_fsListOff + g_fsCnt), (unsigned)g_fsTotalFiles);
        tft.setTextColor(ACC_SKY, CARD_TOP); tft.setCursor(250, 36); tft.print(pg);
    }
    tft.drawFastHLine(14, 48, 292, DIV_LINE);
    if (!g_fsCnt) {
        txtCenter(tft, 160, 92, "No saved logs or captures", TXT_SOFT, CARD_BOT, 1);
        txtCenter(tft, 160, 114, "RUN = Start/Stop offline DMM log", ACC_GREEN, CARD_BOT, 1);
        txtCenter(tft, 160, 130, "AUTO = Save instant snapshot", ACC_AMBER, CARD_BOT, 1);
    } else {
        for (uint8_t i = 0; i < g_fsCnt; i++) {
            int16_t ry = 53 + i * 19;
            bool sel = (i == g_fsSel);
            uint16_t bg = sel ? SEL_BOT : lerp565(CARD_TOP, CARD_BOT, (uint8_t)(ry - 28), 182);
            if (sel) panel(tft, 12, ry - 2, 296, 17, 4, SEL_TOP, SEL_BOT, SEL_RIM, SEL_SHEEN, false);
            const char* p = g_fsItems[i];
            const char* bTag = "REP"; uint16_t bCol = ACC_PURPLE;
            if (!strncmp(p, "/logs/", 6))      { bTag = "LOG";  bCol = ACC_GREEN; }
            else if (!strncmp(p, "/caps/", 6)) { bTag = "CAP";  bCol = ACC_CYAN; }
            else if (strstr(p, "snap_"))       { bTag = "SNAP"; bCol = ACC_AMBER; }
            tft.fillRoundRect(18, ry, 34, 13, 3, BG_VOID);
            tft.drawRoundRect(18, ry, 34, 13, 3, bCol);
            txtCenter(tft, 35, ry + 3, bTag, bCol, BG_VOID, 1);
            tft.setTextColor(sel ? TXT_WHITE : TXT_SOFT, sel ? lerp565(SEL_TOP, SEL_BOT, 1, 2) : bg);
            tft.setCursor(58, ry + 3); tft.print(p + 6);
        }
    }
    tft.setTextWrap(true);
    drawFooter(tft, "U/D file | OK open | RUN rec | AUTO snap");
}

// ---- Aux PWM Control ----
static void drawPwm(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "AUX PWM", g_pwmOn ? "ACTIVE" : "OFF", g_pwmOn ? ACC_GREEN : TH.muted);
    panel(tft, 8, 30, 304, 178, 7, CARD_TOP, CARD_BOT, g_pwmOn ? ACC_GREEN : CARD_RIM, CARD_SHEEN, g_pwmOn);
    char fbuf[20]; uint32_t hz = PWM_FREQS[g_pwmFreqIdx];
    if (hz >= 1000) snprintf(fbuf, sizeof(fbuf), "%lu kHz", (unsigned long)(hz / 1000));
    else            snprintf(fbuf, sizeof(fbuf), "%lu Hz", (unsigned long)hz);
    txtCenter(tft, 160, 48, g_pwmOn ? "GPIO10 OUTPUT ON" : "GPIO10 OUTPUT OFF", g_pwmOn ? ACC_GREEN : TXT_SOFT, CARD_TOP, 2);
    char dbuf[28];
    snprintf(dbuf, sizeof(dbuf), "Freq: %s   |   Duty: %u%%", fbuf, (unsigned)g_pwmDuty);
    txtCenter(tft, 160, 78, dbuf, TXT_WHITE, lerp565(CARD_TOP, CARD_BOT, 1, 3), 1);

    int16_t wx = 30, wy = 104, ww = 260, wh = 44;
    tft.fillRoundRect(wx - 4, wy - 4, ww + 8, wh + 8, 5, BG_VOID);
    tft.drawRoundRect(wx - 4, wy - 4, ww + 8, wh + 8, 5, DIV_LINE);
    uint16_t wc = g_pwmOn ? ACC_GREEN : ACC_SKY;
    int16_t cyc = ww / 3, hiW = (int16_t)(cyc * g_pwmDuty / 100);
    for (uint8_t c = 0; c < 3; c++) {
        int16_t sx = wx + c * cyc;
        tft.drawFastVLine(sx, wy, wh, wc);
        tft.drawFastHLine(sx, wy, hiW, wc);
        tft.drawFastHLine(sx, wy + 1, hiW, wc);
        tft.drawFastVLine(sx + hiW, wy, wh, wc);
        tft.drawFastHLine(sx + hiW, wy + wh - 1, cyc - hiW, wc);
    }
    tft.fillRoundRect(30, 168, 260, 16, 4, BG_VOID);
    int16_t fillW = (int16_t)(256 * g_pwmDuty / 100);
    if (fillW > 2) tft.fillRoundRect(32, 170, fillW, 12, 3, g_pwmOn ? ACC_GREEN : ACC_CYAN);
    tft.drawRoundRect(30, 168, 260, 16, 4, CARD_RIM);
    drawFooter(tft, "OK on/off | U/D freq | L/R duty | Hold OK");
}

static void draw(Lcd& tft) {
    g_dirty = false;
    switch (g_view) {
        case V_HOME:    drawHome(tft);    break;
        case V_UART:    drawUart(tft);    break;
        case V_I2C:     drawI2c(tft);     break;
        case V_GALLERY: drawGallery(tft); break;
        case V_PWM:     drawPwm(tft);     break;
        default: break;
    }
}

void enter(Lcd& tft) {
    Keys::sync();
    g_view = V_HOME;
    g_fsViewing = false;
    g_dirty = true;
    draw(tft);
    requestFsList(0);
}

static void openTool(Lcd& tft, uint8_t gid) {
    g_fsViewing = false;
    if (gid == 0)      { g_view = V_UART; g_dirty = true; }
    else if (gid == 1) { g_view = V_I2C; Link::send("{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_i2c\"}"); g_dirty = true; }
    else if (gid == 2) { g_view = V_GALLERY; requestFsList(0); g_dirty = true; }
    else if (gid == 3) { g_view = V_PINOUT; PinoutView::enter(tft); }
    else if (gid == 4) { g_view = V_PWM; g_dirty = true; }
    else {
        g_view = V_CALC;
        EspCalc::enter(tft, (EspCalc::Tool)(gid - 5));
    }
}

bool poll(Lcd& tft) {
    uint8_t ok = Keys::press(Keys::OK);
    if (g_view == V_PINOUT) {
        uint8_t mp = Keys::press(Keys::MODE);
        if (!PinoutView::poll(tft, ok, mp)) { g_view = V_HOME; g_dirty = true; draw(tft); }
        return true;
    }
    bool modeHit = Keys::hit(Keys::MODE) != 0;
    if (g_view == V_CALC) {
        if (!EspCalc::poll(tft, ok, modeHit)) { g_view = V_HOME; g_dirty = true; draw(tft); }
        return true;
    }

    if (ok == Keys::LONG || modeHit) {
        if (g_view == V_HOME) return false;
        g_view = V_HOME; g_fsViewing = false; g_dirty = true; draw(tft);
        return true;
    }

    if (g_view == V_HOME) {
        if (Keys::hit(Keys::AUTO)) { g_hubPage = (uint8_t)((g_hubPage + 1) % 3); g_dirty = true; }
        if (Keys::hit(Keys::RUN))  { g_hubPage = (uint8_t)((g_hubPage + 2) % 3); g_dirty = true; }
        if (Keys::repeat(Keys::RIGHT)) {
            if (g_hubSel < 4) g_hubSel++;
            else { g_hubSel = 0; g_hubPage = (uint8_t)((g_hubPage + 1) % 3); }
            g_dirty = true;
        }
        if (Keys::repeat(Keys::LEFT)) {
            if (g_hubSel > 0) g_hubSel--;
            else { g_hubSel = 4; g_hubPage = (uint8_t)((g_hubPage + 2) % 3); }
            g_dirty = true;
        }
        if (Keys::hit(Keys::DOWN)) { if (g_hubSel < 3) { g_hubSel = (uint8_t)(g_hubSel < 2 ? 3 : 4); g_dirty = true; } }
        if (Keys::hit(Keys::UP))   { if (g_hubSel >= 3) { g_hubSel = (uint8_t)(g_hubSel == 3 ? 0 : 2); g_dirty = true; } }
        if (ok == Keys::SHORT) openTool(tft, (uint8_t)(g_hubPage * 5 + g_hubSel));
    } else if (g_view == V_UART) {
        if (Keys::hit(Keys::UP))   { g_uartScroll++; g_dirty = true; }
        if (Keys::hit(Keys::DOWN)) { if (g_uartScroll > 0) g_uartScroll--; g_dirty = true; }
        if (Keys::hit(Keys::RUN))  { g_uartHold = !g_uartHold; g_dirty = true; }
        if (Keys::hit(Keys::AUTO)) {
            uint8_t idx = 7;
            for (uint8_t i = 0; i < NBAUDS; i++) if (BAUDS[i] == g_uartBaud) { idx = i; break; }
            idx = (uint8_t)((idx + 1) % NBAUDS);
            g_uartBaud = BAUDS[idx];
            sendBaud(g_uartBaud);
            g_dirty = true;
        }
        if (ok == Keys::SHORT) { g_uartLen = 0; g_uartLog[0] = 0; g_uartScroll = 0; g_dirty = true; }
    } else if (g_view == V_I2C) {
        if (Keys::hit(Keys::RUN) || ok == Keys::SHORT) {
            strcpy(g_i2cList, "Scanning bus...");
            Link::send("{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_i2c\"}");
            g_dirty = true;
        }
    } else if (g_view == V_GALLERY) {
        uint8_t autoK = Keys::press(Keys::AUTO);
        if (!g_fsViewing) {
            if (Keys::hit(Keys::UP) && g_fsCnt) {
                if (g_fsSel > 0) g_fsSel--;
                else if (g_fsListOff >= 8) { requestFsList((uint8_t)(g_fsListOff - 8)); g_fsSel = 7; }
                g_dirty = true;
            }
            if (Keys::hit(Keys::DOWN) && g_fsCnt) {
                if (g_fsSel + 1 < (int8_t)g_fsCnt) g_fsSel++;
                else if (g_fsListOff + 8 < g_fsTotalFiles) { requestFsList((uint8_t)(g_fsListOff + 8)); g_fsSel = 0; }
                g_dirty = true;
            }
            if (Keys::hit(Keys::LEFT) && g_fsListOff >= 8) requestFsList((uint8_t)(g_fsListOff - 8));
            if (Keys::hit(Keys::RIGHT) && g_fsListOff + 8 < g_fsTotalFiles) requestFsList((uint8_t)(g_fsListOff + 8));
            if (Keys::hit(Keys::RUN)) Link::send("{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_fs_log\",\"cmd\":\"toggle\"}");
            if (autoK == Keys::SHORT) Link::send("{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_fs_log\",\"cmd\":\"snap\"}");
            if (autoK == Keys::LONG && g_fsCnt) {
                char b[104];
                snprintf(b, sizeof(b), "{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_fs_log\",\"cmd\":\"del\",\"path\":\"%s\"}", g_fsItems[g_fsSel]);
                Link::send(b);
            }
            if (ok == Keys::SHORT && g_fsCnt) {
                const char* p = g_fsItems[g_fsSel];
                requestFsView(p, 0, strstr(p, ".csv") != nullptr);
            }
        } else {
            if (Keys::hit(Keys::UP)) { requestFsView(g_fsViewTitle, g_fsViewOff > 4 ? (uint16_t)(g_fsViewOff - 4) : 0, false); }
            if (Keys::hit(Keys::DOWN) && g_fsViewOff + 4 < g_fsViewTotal) { requestFsView(g_fsViewTitle, (uint16_t)(g_fsViewOff + 4), false); }
            if (autoK == Keys::LONG && g_fsViewTitle[0]) {
                char b[104];
                snprintf(b, sizeof(b), "{\"t\":\"cmd\",\"id\":0,\"do\":\"esp_fs_log\",\"cmd\":\"del\",\"path\":\"%s\"}", g_fsViewTitle);
                g_fsViewing = false; Link::send(b);
            }
            if (ok == Keys::SHORT || Keys::hit(Keys::LEFT)) { g_fsViewing = false; g_dirty = true; }
        }
    } else if (g_view == V_PWM) {
        if (ok == Keys::SHORT)     { g_pwmOn = !g_pwmOn; sendPwm(); g_dirty = true; }
        if (Keys::hit(Keys::UP))   { if (g_pwmFreqIdx + 1 < NPWM_FREQ) { g_pwmFreqIdx++; sendPwm(); g_dirty = true; } }
        if (Keys::hit(Keys::DOWN)) { if (g_pwmFreqIdx > 0) { g_pwmFreqIdx--; sendPwm(); g_dirty = true; } }
        if (Keys::hit(Keys::RIGHT)){ if (g_pwmDuty <= 90) { g_pwmDuty += 10; sendPwm(); g_dirty = true; } }
        if (Keys::hit(Keys::LEFT)) { if (g_pwmDuty >= 20) { g_pwmDuty -= 10; sendPwm(); g_dirty = true; } }
    }

    if (g_dirty) draw(tft);
    return true;
}

}  // namespace EspLab
