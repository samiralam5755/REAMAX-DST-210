#include <Arduino.h>
#include <string.h>
#include "Menu.h"
#include "Battery.h"
#include "Theme.h"
#include "Keys.h"
#include "Version.h"
#include "Link.h"
#include "GlassUi.h"
#include "ReamaxLogo.h"

namespace Menu {

using namespace GlassUi;

int8_t image = 0;

static const char* const ITEM[] = {
    "Wire ID",
    "RS232",
    "9600 Lock",
#ifdef SCOPE_VIEW
    "Scope",
#endif
    "Logger",
#ifdef DMM_APP
    "DMM",
#endif
#ifdef GEN_APP
    "Generator",
#endif
    "Apps",
    "Settings"
};
static const char* const DESC[] = {
    "Auto wire & protocol ID",
    "UART / RS232 analyzer",
    "Locked 9600 8N1 tester",
#ifdef SCOPE_VIEW
    "10 MHz oscilloscope",
#endif
    "60s dual DMM/Scope log",
#ifdef DMM_APP
    "4.5-digit DMM | REL | Beep",
#endif
#ifdef GEN_APP
    "DAC1 11-wave generator",
#endif
    "UART, I2C, 302 Pinouts, Calcs",
    "Wi-Fi, beep, bright, cfg"
};
static const uint16_t BAR_COL[] = {
    ACC_CYAN, ACC_PURPLE, ACC_SKY,
#ifdef SCOPE_VIEW
    ACC_GREEN,
#endif
    ACC_AMBER,
#ifdef DMM_APP
    ACC_PINK,
#endif
#ifdef GEN_APP
    ACC_PURPLE,
#endif
    ACC_CYAN, ACC_GREEN
};
static const int8_t NITEM = sizeof(ITEM) / sizeof(ITEM[0]);

static int8_t g_sel = 0;
static bool   g_pic = false;
static char   g_lastIp[16] = "";
static int8_t g_lastBat = -99;

// 3x3 Glossy Sapphire Glass Launcher Grid (matches user reference exactly)
static const int16_t X0 = 5, TILE_W = 99, GX = 6;
static const int16_t Y0 = 29, TILE_H = 57, GY = 5;

static void printCentered(Lcd& tft, int16_t cx, int16_t y, const char* s, uint16_t fg, uint16_t bg) {
    (void)bg;
    int16_t w = (int16_t)strlen(s) * 6 - 1;
    if (w < 0) w = 0;
    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(fg);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
    tft.setTextWrap(true);
}

// ---- Seamless Pure-Black (#000000) REAMAX Boot Logo Blitter ----
static void drawReamaxLogo(Lcd& tft, int16_t x0, int16_t y0) {
    int16_t x = 0, y = 0;
    for (uint32_t i = 0; i < REAMAX_LOGO_RLE_LEN; i += 2) {
        uint8_t run = REAMAX_LOGO_RLE[i];
        uint8_t ci  = REAMAX_LOGO_RLE[i + 1] & 31;
        uint16_t col = REAMAX_LOGO_PAL[ci];
        while (run > 0) {
            int16_t take = REAMAX_LOGO_W - x;
            if (take > run) take = run;
            if (ci != 0 && col != 0x0000) tft.fillRect(x0 + x, y0 + y, take, 1, col);
            x += take;
            run -= (uint8_t)take;
            if (x >= REAMAX_LOGO_W) { x = 0; y++; if (y >= REAMAX_LOGO_H) return; }
        }
    }
}

void bootSplash(Lcd& tft) {
    tft.fillScreen(0x0000);
    int16_t lx = (320 - REAMAX_LOGO_W) / 2;
    drawReamaxLogo(tft, lx, 6);
    tft.fillRect(48, 214, 224, 2, 0x1968);
    printCentered(tft, 160, 224, "v" FW_VERSION "  |  Developed by " FW_AUTHOR, 0x63D2, 0x0000);
}

void bootProgress(Lcd& tft, uint8_t pct) {
    if (pct > 100) pct = 100;
    int16_t w = (int16_t)(224 * pct / 100);
    if (w > 0) tft.fillRect(48, 214, w, 2, 0x069F);
}

// ---- Rich Glowing High-Contrast Icons ----
static void drawIcon(Lcd& tft, int8_t idx, int16_t cx, int16_t cy, bool on) {
    uint16_t wCol = TXT_WHITE;
    if (idx == ITEM_INSP) {
        // Glowing cyan crosshair orb
        tft.drawCircle(cx, cy, 10, wCol);
        tft.drawCircle(cx, cy, 9, ACC_CYAN);
        tft.fillCircle(cx, cy, 5, ACC_CYAN);
        tft.fillCircle(cx, cy, 2, wCol);
        tft.drawFastHLine(cx - 14, cy, 4, wCol);
        tft.drawFastHLine(cx + 11, cy, 4, wCol);
        tft.drawFastVLine(cx, cy - 14, 4, wCol);
        tft.drawFastVLine(cx, cy + 11, 4, wCol);
    } else if (idx == ITEM_TESTER) {
        // Bold crisp white serial pulse wave
        tft.fillRect(cx - 15, cy - 7, 9, 2, wCol);
        tft.fillRect(cx - 7,  cy - 7, 2, 15, wCol);
        tft.fillRect(cx - 7,  cy + 6, 10, 2, wCol);
        tft.fillRect(cx + 1,  cy - 7, 2, 15, wCol);
        tft.fillRect(cx + 1,  cy - 7, 10, 2, wCol);
        tft.fillRect(cx + 9,  cy - 7, 2, 15, wCol);
        tft.fillRect(cx + 9,  cy + 6, 7, 2, wCol);
    } else if (idx == ITEM_LOCK) {
        // Filled cyan padlock with crisp amber keyhole
        tft.drawRoundRect(cx - 6, cy - 12, 13, 12, 5, wCol);
        tft.drawRoundRect(cx - 5, cy - 11, 11, 11, 4, ACC_SKY);
        tft.fillRoundRect(cx - 9, cy - 3, 19, 14, 3, on ? ACC_CYAN : ACC_SKY);
        tft.drawRoundRect(cx - 9, cy - 3, 19, 14, 3, wCol);
        tft.fillCircle(cx, cy + 3, 2, on ? ACC_AMBER : BG_VOID);
        tft.fillRect(cx - 1, cy + 4, 3, 4, on ? ACC_AMBER : BG_VOID);
    } else if (idx == ITEM_SCOPE) {
        // Glowing scope frame + green wave
        tft.fillRoundRect(cx - 16, cy - 11, 33, 22, 3, 0x0189);
        tft.drawRoundRect(cx - 16, cy - 11, 33, 22, 3, ACC_SKY);
        tft.drawLine(cx - 13, cy, cx - 8, cy - 7, ACC_CYAN);
        tft.drawLine(cx - 8, cy - 7, cx - 3, cy + 7, ACC_GREEN);
        tft.drawLine(cx - 3, cy + 7, cx + 3, cy - 7, ACC_CYAN);
        tft.drawLine(cx + 3, cy - 7, cx + 9, cy + 7, ACC_GREEN);
        tft.drawLine(cx + 9, cy + 7, cx + 13, cy, ACC_CYAN);
    } else if (idx == ITEM_LOG) {
        // Bold trend graph + bright yellow peak dot
        tft.fillRect(cx - 14, cy - 10, 2, 20, wCol);
        tft.fillRect(cx - 14, cy + 9, 29, 2, wCol);
        tft.drawLine(cx - 11, cy + 5, cx - 4, cy - 2, wCol);
        tft.drawLine(cx - 11, cy + 6, cx - 4, cy - 1, ACC_CYAN);
        tft.drawLine(cx - 4, cy - 2, cx + 3, cy + 2, wCol);
        tft.drawLine(cx + 3, cy + 2, cx + 11, cy - 7, wCol);
        tft.fillCircle(cx + 11, cy - 7, 3, ACC_AMBER);
    } else if (idx == ITEM_DMM) {
        // Bold DMM silhouette + cyan LCD + amber bolt dot
        tft.fillRoundRect(cx - 10, cy - 12, 21, 24, 3, 0x0107);
        tft.drawRoundRect(cx - 10, cy - 12, 21, 24, 3, wCol);
        tft.fillRect(cx - 7, cy - 9, 15, 7, ACC_SKY);
        tft.drawCircle(cx, cy + 5, 5, wCol);
        tft.drawLine(cx - 1, cy + 2, cx + 2, cy + 5, ACC_AMBER);
        tft.drawLine(cx + 2, cy + 5, cx - 1, cy + 8, ACC_AMBER);
    } else if (idx == ITEM_GEN) {
        // Bold glowing amber M/triangle wave
        for (int8_t o = 0; o < 2; o++) {
            tft.drawLine(cx - 15, cy + 6 + o, cx - 8, cy - 8 + o, ACC_AMBER);
            tft.drawLine(cx - 8, cy - 8 + o, cx, cy + 6 + o, ACC_AMBER);
            tft.drawLine(cx, cy + 6 + o, cx + 8, cy - 8 + o, ACC_AMBER);
            tft.drawLine(cx + 8, cy - 8 + o, cx + 15, cy + 6 + o, ACC_AMBER);
        }
    } else if (idx == ITEM_ESPLAB) {
        // Modern 2x2 glowing jewel-toned Apps launcher icon
        tft.fillRoundRect(cx - 12, cy - 11, 10, 10, 3, ACC_CYAN);
        tft.drawRoundRect(cx - 12, cy - 11, 10, 10, 3, wCol);
        tft.fillRoundRect(cx + 2,  cy - 11, 10, 10, 3, ACC_GREEN);
        tft.drawRoundRect(cx + 2,  cy - 11, 10, 10, 3, wCol);
        tft.fillRoundRect(cx - 12, cy + 2,  10, 10, 3, ACC_AMBER);
        tft.drawRoundRect(cx - 12, cy + 2,  10, 10, 3, wCol);
        tft.fillRoundRect(cx + 2,  cy + 2,  10, 10, 3, ACC_PINK);
        tft.drawRoundRect(cx + 2,  cy + 2,  10, 10, 3, wCol);
    } else {
        // Bold glowing mixer sliders (Settings)
        static const int8_t RY[3] = { -7, 0, 7 };
        static const int8_t KX[3] = { -6, 6, -1 };
        for (uint8_t k = 0; k < 3; k++) {
            tft.fillRect(cx - 14, cy + RY[k] - 1, 29, 2, ACC_SKY);
            tft.fillCircle(cx + KX[k], cy + RY[k], 3, wCol);
            tft.drawCircle(cx + KX[k], cy + RY[k], 3, ACC_CYAN);
        }
    }
}

static void drawTile(Lcd& tft, int8_t idx) {
    int16_t col = idx % 3, row = idx / 3;
    int16_t tx = X0 + col * (TILE_W + GX);
    int16_t ty = Y0 + row * (TILE_H + GY);
    bool on = (idx == g_sel);

    panel(tft, tx, ty, TILE_W, TILE_H, 6,
          on ? SEL_TOP : CARD_TOP,
          on ? SEL_BOT : CARD_BOT,
          on ? SEL_RIM : CARD_RIM,
          on ? SEL_SHEEN : CARD_SHEEN,
          on);

    // Top-right corner triangle on selected card (exact reference flair!)
    if (on) {
        tft.fillTriangle(tx + TILE_W - 15, ty + 4, tx + TILE_W - 4, ty + 4, tx + TILE_W - 4, ty + 15, SEL_SHEEN);
    }

    drawIcon(tft, idx, tx + TILE_W / 2, ty + 20, on);

    // Text label centered cleanly against lower card gradient
    uint16_t textBg = lerp565(on ? SEL_TOP : CARD_TOP, on ? SEL_BOT : CARD_BOT, 40, TILE_H - 1);
    printCentered(tft, tx + TILE_W / 2, ty + 39, ITEM[idx], TXT_WHITE, textBg);

    // Signature colored bottom pill accent bar
    tft.fillRect(tx + 20, ty + TILE_H - 6, TILE_W - 40, 3, BAR_COL[idx]);
}

static int8_t batKey() {
#ifdef BATTERY
    int8_t p = Battery::percent();
    if (Battery::charging())   return (int8_t)(p >= 0 ? (p | 0x40) : 0x7E);
    if (Battery::chargeFull()) return 0x7F;
    return p;
#else
    return -99;
#endif
}

static void drawTopBar(Lcd& tft) {
    const char* ip = image < 0 ? "" : Link::wifiIp();
    int8_t bat = batKey();
    strncpy(g_lastIp, ip, sizeof(g_lastIp) - 1);
    g_lastIp[sizeof(g_lastIp) - 1] = 0;
    g_lastBat = bat;

    panel(tft, 4, 3, 312, 22, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);

    uint16_t bgMid = lerp565(BAR_TOP, BAR_BOT, 1, 2);
    tft.fillRoundRect(11, 9, 8, 9, 2, ACC_CYAN);
    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(ACC_CYAN, bgMid);
    tft.setCursor(23, 10);
    tft.print("REAMAX");
    tft.setTextColor(CARD_RIM, bgMid);
    tft.setCursor(62, 10);
    tft.print("|");
    tft.setTextColor(TXT_WHITE, bgMid);
    tft.setCursor(69, 10);
    tft.print("DST-210");

    // Wi-Fi arc + label
    uint16_t wc = *ip ? ACC_GREEN : ACC_SKY;
    tft.drawFastHLine(124, 10, 9, wc);
    tft.drawFastHLine(126, 12, 5, wc);
    tft.fillRect(128, 14, 1, 2, wc);
    tft.setTextColor(wc, bgMid);
    tft.setCursor(136, 10);
    tft.print("WiFi");

    tft.setTextColor(CARD_RIM, bgMid);
    tft.setCursor(162, 10);
    tft.print("|");
    tft.setTextColor(TXT_WHITE, bgMid);
    tft.setCursor(169, 10);
    tft.print(SystemCoreClock / 1000000);
    tft.print("MHz");

    // Green OK badge pill right next to 240MHz
    uint16_t badgeCol = (image < 0) ? ACC_PINK : ACC_GREEN;
    tft.drawRoundRect(209, 6, 36, 15, 6, badgeCol);
    tft.setTextColor(badgeCol, bgMid);
    tft.setCursor(216, 10);
    tft.print(image < 0 ? "ERR" : "OK");
    if (image >= 0) {
        tft.drawLine(233, 13, 235, 15, badgeCol);
        tft.drawLine(235, 15, 240, 10, badgeCol);
    }

#ifdef BATTERY
    // Battery / Charging block placed right beside 240MHz OK badge (250..310)
    tft.setTextColor(CARD_RIM, bgMid);
    tft.setCursor(250, 10);
    tft.print("|");
    int8_t pct = Battery::percent();
    bool chg = Battery::charging();
    bool full = Battery::chargeFull();
    uint16_t bcol = (chg || full) ? ACC_GREEN : (pct >= 0 && pct <= 15) ? ACC_PINK : (pct >= 0 && pct <= 30) ? ACC_AMBER : ACC_GREEN;
    tft.drawRoundRect(258, 9, 17, 9, 2, bcol);
    tft.fillRect(275, 11, 2, 5, bcol);
    if (pct > 0 || full) {
        int16_t fw = full ? 13 : (int16_t)((int32_t)pct * 13 / 100);
        if (fw < 1) fw = 1;
        tft.fillRect(260, 11, fw, 5, bcol);
    }
    tft.setTextColor(bcol, bgMid);
    tft.setCursor(280, 10);
    if (chg)       tft.print("CHG");
    else if (full) tft.print("100%");
    else if (pct >= 0) { tft.print(pct); tft.print("%"); }
    else           tft.print("--");
#endif
    tft.setTextWrap(true);
}

static void drawBottomBar(Lcd& tft) {
    panel(tft, 4, 214, 312, 23, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    uint16_t bgMid = lerp565(BAR_TOP, BAR_BOT, 1, 2);

    // Small colored dot/icon matching active tile
    tft.fillRoundRect(11, 220, 10, 10, 3, BAR_COL[g_sel]);
    tft.fillRect(14, 223, 4, 4, TXT_WHITE);

    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(TXT_WHITE, bgMid);
    tft.setCursor(27, 222);
    tft.print(DESC[g_sel]);

    tft.setTextColor(CARD_RIM, bgMid);
    tft.setCursor(210, 222);
    tft.print("|");
    const char* ip = image < 0 ? "" : Link::wifiIp();
    if (*ip) {
        tft.setTextColor(ACC_GREEN, bgMid);
        tft.setCursor(218, 222);
        tft.print(ip);
    } else {
        tft.setTextColor(ACC_CYAN, bgMid);
        tft.setCursor(220, 222);
        tft.print("AUTO:");
        tft.setTextColor(TXT_WHITE, bgMid);
        tft.setCursor(254, 222);
        tft.print("About");
        tft.drawCircle(299, 225, 6, TXT_WHITE);
        tft.setCursor(297, 222);
        tft.print("i");
    }
    tft.setTextWrap(true);
}

void draw(Lcd& tft) {
    g_pic = false;
    tft.fillScreen(BG_VOID);
    drawTopBar(tft);
    for (int8_t i = 0; i < NITEM; i++) drawTile(tft, i);
    drawBottomBar(tft);
}

void about(Lcd& tft) {
    g_pic = true;
    tft.fillScreen(0x0000);
    drawReamaxLogo(tft, (320 - REAMAX_LOGO_W) / 2, 0);
    printCentered(tft, 160, 203, FW_NAME " v" FW_VERSION "  |  by " FW_AUTHOR, ACC_CYAN, 0x0000);
    printCentered(tft, 160, 215, "Wi-Fi AP: REAMAX-DST-210", ACC_GREEN, 0x0000);
    printCentered(tft, 160, 227, "Press any key for menu", 0x63D2, 0x0000);
}

int8_t poll(Lcd& tft) {
    uint8_t autoKey = Keys::press(Keys::AUTO);
    if (g_pic) {
        bool any = autoKey;
        for (uint8_t k : { Keys::UP, Keys::DOWN, Keys::LEFT, Keys::RIGHT, Keys::OK, Keys::RUN, Keys::MODE })
            if (Keys::hit(k)) any = true;
        if (any) draw(tft);
        return -1;
    }
    if (autoKey == Keys::LONG) { about(tft); return -1; }

    const char* ip = image < 0 ? "" : Link::wifiIp();
    int8_t bat = batKey();
    if (strcmp(g_lastIp, ip) || bat != g_lastBat) {
        drawTopBar(tft);
        drawBottomBar(tft);
    }

    int8_t was = g_sel;
    if (Keys::hit(Keys::LEFT))  g_sel = (int8_t)((g_sel + NITEM - 1) % NITEM);
    if (Keys::hit(Keys::RIGHT)) g_sel = (int8_t)((g_sel + 1) % NITEM);
    if (Keys::hit(Keys::UP))    g_sel = (int8_t)((g_sel + NITEM - 3) % NITEM);
    if (Keys::hit(Keys::DOWN))  g_sel = (int8_t)((g_sel + 3) % NITEM);
    if (g_sel != was) {
        drawTile(tft, was);
        drawTile(tft, g_sel);
        drawBottomBar(tft);
    }
    if (Keys::hit(Keys::OK) || Keys::hit(Keys::RUN)) return g_sel;
    return -1;
}

}  // namespace Menu
