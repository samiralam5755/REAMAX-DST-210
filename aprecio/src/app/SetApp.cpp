#include <Arduino.h>
#include <string.h>
#include "SetApp.h"
#include "Theme.h"
#include "Keys.h"
#include "Config.h"
#include "Gen.h"
#include "Link.h"
#include "GlassUi.h"
#include "Version.h"

namespace Settings {

using namespace GlassUi;

enum {
    ROW_WIFI,
    ROW_BEEP,
    ROW_BRIGHT,
    ROW_AUTOOFF,
    ROW_HANDS,
    ROW_START,
    ROW_GEN,
    ROW_BUFFER,
    NROW
};

static const char* const LABEL[NROW] = {
    "Wi-Fi", "Beeper", "Bright.", "Auto off", "Hands-off", "Startup", "Gen out", "Buffer"
};

static uint8_t g_row = 0;
static int     g_len = 0;
static bool    g_erased = false;

static const int16_t CARD_X = 4, CARD_Y = 29, CARD_W = 312, CARD_H = 144;
static const int16_t ROW_X = 8, ROW_Y = 33, ROW_H = 17, ROW_W = 304, COLON_X = 112, VALUE_X = 128;

static void drawRow(Lcd& tft, uint8_t r) {
    int16_t y  = (int16_t)(ROW_Y + r * ROW_H);
    bool    on = (r == g_row);
    uint16_t bgBase = lerp565(CARD_TOP, CARD_BOT, (uint8_t)(y + 6 - CARD_Y), (uint8_t)(CARD_H - 1));

    if (on) {
        panel(tft, ROW_X, y, ROW_W, ROW_H - 1, 4, SEL_TOP, SEL_BOT, SEL_RIM, SEL_SHEEN, false);
        bgBase = lerp565(SEL_TOP, SEL_BOT, 1, 2);
    } else {
        // Restore vertical sapphire slice cleanly behind unselected row
        for (int16_t i = 0; i < ROW_H; i++) {
            uint16_t sc = lerp565(CARD_TOP, CARD_BOT, (uint8_t)(y + i - CARD_Y), (uint8_t)(CARD_H - 1));
            tft.drawFastHLine(ROW_X, y + i, ROW_W, sc);
        }
        if (r + 1 < NROW) tft.drawFastHLine(ROW_X + 8, y + ROW_H - 1, ROW_W - 16, DIV_LINE);
    }

    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(on ? TXT_WHITE : TXT_SOFT, bgBase);
    tft.setCursor(ROW_X + 10, y + 4);
    tft.print(LABEL[r]);
    tft.setCursor(COLON_X, y + 4);
    tft.print(":");

    tft.setTextColor(TXT_WHITE, bgBase);
    tft.setCursor(VALUE_X, y + 4);
    switch (r) {
        case ROW_WIFI:    tft.print(!Config::wifi ? "off" : *Link::wifiIp() ? Link::wifiIp() : "on (AP ready)"); break;
        case ROW_BEEP:    tft.print(Config::beepOn ? "ON (continuity)" : "OFF (muted)"); break;
        case ROW_BRIGHT:  tft.print(Config::brightness); tft.print("%"); break;
        case ROW_AUTOOFF: tft.print(Config::autoOffName(Config::autoOff)); break;
        case ROW_HANDS:   tft.print(Config::handsOff ? "on" : "off"); break;
        case ROW_START:   tft.print(Config::startupName(Config::startup)); break;
        case ROW_GEN:     tft.print(Config::genOutName(Config::genOut)); break;
        case ROW_BUFFER:  tft.print(g_len); tft.print(" bytes"); break;
    }
    if (on) {
        tft.setTextColor(TXT_WHITE, bgBase);
        tft.setCursor(ROW_X + ROW_W - 12, y + 4);
        tft.print(">");
    }
    tft.setTextWrap(true);
}

static void drawNote(Lcd& tft) {
    panel(tft, 4, 177, 312, 33, 6, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);
    uint16_t bg1 = lerp565(CARD_TOP, CARD_BOT, 1, 3);
    uint16_t bg2 = lerp565(CARD_TOP, CARD_BOT, 2, 3);
    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(TXT_WHITE, bg1);
    tft.setCursor(16, 184);
    switch (g_row) {
        case ROW_WIFI:
            tft.print("AP: "); tft.print(Link::wifiName());
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("Portal: 192.168.4.1 | Theme editable on web");
            break;
        case ROW_BEEP:
            tft.print("Continuity buzzer (<50 Ohm) on PB9");
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("Solid tone in DMM buzzer mode (pos 4)");
            break;
        case ROW_BRIGHT:
            tft.print("LCD backlight PWM (20% - 100%)");
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("Saved persistently in flash (RMX2)");
            break;
        case ROW_AUTOOFF:
            tft.print("Auto power-off after idle timeout");
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("off / 5 min / 10 min / 30 min  (L/R)");
            break;
        case ROW_HANDS:
            tft.print("Wire ID auto-rescan + alert beep");
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("Hands-free probing mode");
            break;
        case ROW_START:
            tft.print("Default app opened at power-on");
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("Menu / Wire ID / Logger / DMM");
            break;
        case ROW_GEN:
            tft.print("Boot preset on DAC1 / PA4");
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("Full 11-wave control inside Gen app");
            break;
        case ROW_BUFFER:
            if (g_erased) { tft.setTextColor(ACC_PINK, bg1); tft.print("BUFFER ERASED"); }
            else tft.print("Hold AUTO to erase serial capture buffer");
            tft.setTextColor(TXT_SOFT, bg2);
            tft.setCursor(16, 196);
            tft.print("Current capture buffer shown above");
            break;
    }
    tft.setTextWrap(true);
}

static void draw(Lcd& tft) {
    tft.fillScreen(BG_VOID);

    // Top glossy sapphire header bar
    panel(tft, 4, 3, 312, 22, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    uint16_t topBg = lerp565(BAR_TOP, BAR_BOT, 1, 2);
    tft.fillRoundRect(11, 9, 8, 9, 2, ACC_CYAN);
    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(ACC_CYAN, topBg);
    tft.setCursor(24, 10);
    tft.print("REAMAX");
    tft.setTextColor(CARD_RIM, topBg);
    tft.setCursor(64, 10);
    tft.print("|");
    tft.setTextColor(TXT_WHITE, topBg);
    tft.setCursor(74, 10);
    tft.print("SETTINGS");
    tft.setTextColor(ACC_SKY, topBg);
    tft.setCursor(226, 10);
    tft.print("by " FW_AUTHOR);

    // Main settings glass container + 8 rows
    panel(tft, CARD_X, CARD_Y, CARD_W, CARD_H, 6, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);
    for (uint8_t r = 0; r < NROW; r++) drawRow(tft, r);

    // Middle info glass card
    drawNote(tft);

    // Bottom key-hints glass bar with pill badges
    panel(tft, 4, 214, 312, 23, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    uint16_t botBg = lerp565(BAR_TOP, BAR_BOT, 1, 2);
    tft.setTextColor(TXT_WHITE, botBg);
    tft.setCursor(12, 222);
    tft.print("UP/DN row");

    tft.drawRoundRect(74, 218, 30, 15, 6, ACC_CYAN);
    tft.setTextColor(ACC_CYAN, botBg);
    tft.setCursor(80, 222);
    tft.print("L/R");
    tft.setTextColor(TXT_WHITE, botBg);
    tft.setCursor(109, 222);
    tft.print("change");

    tft.drawRoundRect(156, 218, 26, 15, 6, ACC_GREEN);
    tft.setTextColor(ACC_GREEN, botBg);
    tft.setCursor(163, 222);
    tft.print("OK");
    tft.setTextColor(TXT_WHITE, botBg);
    tft.setCursor(187, 222);
    tft.print("OK/MODE save & exit");
    tft.setTextWrap(true);
}

void enter(Lcd& tft, int bufLen) {
    Keys::sync();
    g_len = bufLen;
    g_erased = false;
    draw(tft);
}

void erased(Lcd& tft) {
    g_len = 0;
    g_erased = true;
    drawRow(tft, ROW_BUFFER);
    drawNote(tft);
}

static void step(Lcd& tft, int8_t d) {
    switch (g_row) {
        case ROW_WIFI:    Config::wifi = !Config::wifi; Link::sendTick(); break;
        case ROW_BEEP:    Config::beepOn = !Config::beepOn; break;
        case ROW_BRIGHT: {
            int b = (int)Config::brightness + d * 10;
            if (b < 20) b = 20;
            if (b > 100) b = 100;
            Config::brightness = (uint8_t)b;
            tft.backlight(Config::brightness);
            break;
        }
        case ROW_AUTOOFF: Config::autoOff = (uint8_t)((Config::autoOff + Config::NAUTOOFF + d) % Config::NAUTOOFF); break;
        case ROW_HANDS:   Config::handsOff = !Config::handsOff; break;
        case ROW_START:   Config::startup = (uint8_t)((Config::startup + Config::NSTART + d) % Config::NSTART);
                          Config::demo = (Config::startup == Config::START_DEMO); break;
        case ROW_GEN:     Config::genOut = (uint8_t)((Config::genOut + Config::NGEN + d) % Config::NGEN); Gen::apply(); break;
        default: break;
    }
}

uint8_t poll(Lcd& tft) {
    uint8_t was = g_row;
    static char ip[16];
    if (strcmp(ip, Link::wifiIp())) {
        strcpy(ip, Link::wifiIp());
        drawRow(tft, ROW_WIFI);
        if (g_row == ROW_WIFI) drawNote(tft);
    }
    if (Keys::hit(Keys::UP))   g_row = (uint8_t)((g_row + NROW - 1) % NROW);
    if (Keys::hit(Keys::DOWN)) g_row = (uint8_t)((g_row + 1) % NROW);
    if (g_row != was) { g_erased = false; drawRow(tft, was); drawRow(tft, g_row); drawNote(tft); }

    int8_t d = Keys::hit(Keys::RIGHT) ? 1 : Keys::hit(Keys::LEFT) ? -1 : 0;
    if (d && g_row != ROW_BUFFER) {
        step(tft, d);
        drawRow(tft, g_row);
        drawNote(tft);
    }
    if (Keys::press(Keys::AUTO) == Keys::LONG && g_row == ROW_BUFFER) return ERASE;
    if (Keys::hit(Keys::OK) || Keys::hit(Keys::RUN) || Keys::hit(Keys::MODE)) {
        Config::save();
        return LEAVE;
    }
    return STAY;
}

}  // namespace Settings
