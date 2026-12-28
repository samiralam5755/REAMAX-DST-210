#include <Arduino.h>
#include <stdio.h>
#include "GenApp.h"
#include "Gen.h"
#include "Keys.h"
#include "Theme.h"

namespace GenApp {

enum Row : uint8_t { R_WAVE, R_FREQ, R_AMP, R_OFF, R_DUTY, NROW };
static const char* const LABELS[NROW] = { "Waveform", "Frequency", "Amplitude", "Offset", "Duty" };

static const uint32_t FREQS[] = {
    1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 30000, 40000, 50000
};
static const uint8_t NFREQ = sizeof(FREQS) / sizeof(FREQS[0]);

static uint8_t g_row = 0;

static void drawRow(Lcd& tft, uint8_t r) {
    const Gen::State& s = Gen::state();
    int16_t y = (int16_t)(32 + r * 30);
    bool on = (r == g_row);
    uint16_t bg = on ? TH.sel : TH.bg;
    tft.fillRect(10, y, 300, 26, bg);
    tft.drawRect(10, y, 300, 26, on ? TH.selText : TH.line);
    tft.setTextSize(2);
    tft.setTextColor(on ? TH.selText : TH.muted, bg);
    tft.setCursor(18, y + 5);
    tft.print(LABELS[r]);
    tft.setTextColor(on ? TH.selText : TH.text, bg);
    tft.setCursor(156, y + 5);
    char b[20];
    switch (r) {
        case R_WAVE: snprintf(b, sizeof(b), "%s", Gen::waveName(s.wave)); break;
        case R_FREQ:
            if (s.freqHz >= 1000) snprintf(b, sizeof(b), "%lu.%lu kHz", (unsigned long)(s.freqHz / 1000), (unsigned long)((s.freqHz % 1000) / 100));
            else snprintf(b, sizeof(b), "%lu Hz", (unsigned long)s.freqHz);
            break;
        case R_AMP:  snprintf(b, sizeof(b), "%u%%", s.ampPct); break;
        case R_OFF:  snprintf(b, sizeof(b), "%u%%", s.offPct); break;
        case R_DUTY: snprintf(b, sizeof(b), "%u%%", s.dutyPct); break;
    }
    tft.print(b);
}

static void drawAll(Lcd& tft) {
    tft.fillScreen(TH.bg);
    tft.fillRect(0, 0, 320, Theme::BAR_H, TH.bar);
    tft.setTextSize(1);
    tft.setTextColor(TH.barText, TH.bar);
    tft.setCursor(4, Theme::BAR_TEXT_Y);
    tft.print("GENERATOR  DAC1/PA4  (0.1..3.0 V)");
    for (uint8_t r = 0; r < NROW; r++) drawRow(tft, r);
    tft.drawFastHLine(0, 198, 320, TH.line);
    tft.setTextSize(1);
    tft.setTextColor(TH.muted, TH.bg);
    tft.setCursor(8, 206);
    tft.print("UP/DN row   LEFT/RIGHT value   RUN on/off");
    tft.setCursor(8, 222);
    tft.print("OK hold / MODE: menu   live on Wi-Fi portal");
}

static void stepFreq(int8_t d) {
    uint32_t cur = Gen::state().freqHz;
    int8_t idx = 0;
    for (uint8_t i = 0; i < NFREQ; i++) if (FREQS[i] <= cur) idx = (int8_t)i;
    idx = (int8_t)(idx + d);
    if (idx < 0) idx = 0;
    if (idx >= NFREQ) idx = NFREQ - 1;
    Gen::setFreq(FREQS[idx]);
}

void enter(Lcd& tft) {
    Keys::sync();
    drawAll(tft);
    Gen::sendStatus();
}

bool poll(Lcd& tft) {
    if (Keys::hit(Keys::MODE) || Keys::press(Keys::OK) == Keys::LONG) return false;
    uint8_t was = g_row;
    if (Keys::hit(Keys::UP))   g_row = (uint8_t)((g_row + NROW - 1) % NROW);
    if (Keys::hit(Keys::DOWN)) g_row = (uint8_t)((g_row + 1) % NROW);
    if (g_row != was) { drawRow(tft, was); drawRow(tft, g_row); }

    int8_t d = Keys::hit(Keys::RIGHT) ? 1 : Keys::hit(Keys::LEFT) ? -1 : 0;
    if (d) {
        const Gen::State& s = Gen::state();
        switch (g_row) {
            case R_WAVE: Gen::setWave((uint8_t)((s.wave + Gen::NWAVE + d) % Gen::NWAVE)); break;
            case R_FREQ: stepFreq(d); break;
            case R_AMP:  Gen::setAmp((uint8_t)constrain((int)s.ampPct + d * 5, 10, 100)); break;
            case R_OFF:  Gen::setOffset((uint8_t)constrain((int)s.offPct + d * 5, 0, 100)); break;
            case R_DUTY: Gen::setDuty((uint8_t)constrain((int)s.dutyPct + d * 5, 5, 95)); break;
        }
        drawRow(tft, g_row);
    }
    if (Keys::hit(Keys::RUN)) {
        Gen::setWave(Gen::state().wave == Gen::W_OFF ? Gen::W_SINE : Gen::W_OFF);
        drawRow(tft, R_WAVE);
    }
    return true;
}

}  // namespace GenApp
