#include <Arduino.h>
#include "Battery.h"
#include "Pins.h"

// PC3 = ADC1 channel 13, through a divider by two (proven on both DSO-510 and
// DST-210 V0.1.0 at 0x08009554). ADC1 is free: the probe uses PB0..PB7.
// FNIRSI V0.1.0 thresholds (0x080097F0..0x08009830):
//   4.06, 3.98, 3.92, 3.87, 3.82, 3.79, 3.77, 3.74, 3.68, 3.50, 3.30 V.
// DST-210 charger pins (0x0801F85A, 0x080094CA, 0x0801FBB2):
//   PE2 = CHRG# (INPUT_PULLUP, active-LOW while charging)
//   PE3 = STDBY# (INPUT_PULLUP, active-LOW when charge full on USB)

namespace Battery {

static const uint16_t WARN_MV      = 3550;   // low battery warning (~10%)
static const uint32_t WARN_HOLD_MS = 3000;
static const uint16_t LOW_MV       = 3300;   // auto shutdown cutoff
static const uint32_t LOW_HOLD_MS  = 15000;
static const uint16_t SANE_MV      = 2800;   // ignore bogus readings below this
static const uint32_t CHG_DEB_MS   = 250;    // debounce charger plug/unplug

static bool     g_up = false;
static uint16_t g_mv = 0, g_vdda = 0;
static const uint32_t VREF_MV = 1200;        // AT32F403A internal reference
static uint32_t g_lastMs = 0, g_warnSince = 0, g_lowSince = 0;
#ifdef BOARD_210
static bool     g_chgRaw = false, g_chg = false;
static bool     g_fullRaw = false, g_full = false;
static uint32_t g_chgSince = 0, g_fullSince = 0;
#endif

static bool waitBit(volatile uint32_t& reg, uint32_t bit, bool set) {
    for (uint32_t n = 0; n < 200000; n++) if (((reg & bit) != 0) == set) return true;
    return false;
}

static void setup() {
    RCC->APB2ENR |= RCC_APB2ENR_IOPCEN | RCC_APB2ENR_IOPEEN | RCC_APB2ENR_ADC1EN;
    GPIOC->CRL &= ~(0xFu << 12);                    // PC3: analog in
#ifdef BOARD_210
    Pins::inputPullUp(PIN_E(2));                    // PE2: CHRG# (active-LOW)
    Pins::inputPullUp(PIN_E(3));                    // PE3: STDBY#/FULL# (active-LOW)
#endif
    ADC1->CR1 = 0;
    ADC1->CR2 = ADC_CR2_ADON;
    delayMicroseconds(10);
    ADC1->CR2 |= ADC_CR2_RSTCAL;
    waitBit(ADC1->CR2, ADC_CR2_RSTCAL, false);
    ADC1->CR2 |= ADC_CR2_CAL;
    waitBit(ADC1->CR2, ADC_CR2_CAL, false);
    // channels 13 and 17 (internal reference): longest sample time
    ADC1->SMPR1 = (ADC1->SMPR1 & ~(7u << 9 | 7u << 21)) | (7u << 9) | (7u << 21);
    ADC1->SQR1 = 0;
    ADC1->CR2 |= ADC_CR2_EXTTRIG | ADC_CR2_EXTSEL | ADC_CR2_TSVREFE;
    delayMicroseconds(20);
    g_up = true;
}

static int32_t readRaw(uint8_t ch) {
    // ADC clock = APB2 / 8 (15 MHz at 240 MHz, 9 MHz at 72 MHz; max 28 MHz)
    RCC->CFGR = (RCC->CFGR & ~(0x3u << 14 | 1u << 28)) | (0x3u << 14);
    ADC1->SQR3 = ch;
    uint32_t sum = 0;
    for (uint8_t i = 0; i < 16; i++) {
        ADC1->CR2 |= ADC_CR2_SWSTART;
        if (!waitBit(ADC1->SR, ADC_SR_EOC, true)) return -1;
        sum += ADC1->DR & 0xFFF;
    }
    return (int32_t)(sum / 16);
}

static void pollCharger(uint32_t now) {
#ifdef BOARD_210
    bool cNow = !Pins::read(PIN_E(2));
    bool fNow = !cNow && !Pins::read(PIN_E(3));
    if (cNow != g_chgRaw) { g_chgRaw = cNow; g_chgSince = now | 1u; }
    else if (g_chg != cNow && (now - g_chgSince) >= CHG_DEB_MS) g_chg = cNow;
    if (fNow != g_fullRaw) { g_fullRaw = fNow; g_fullSince = now | 1u; }
    else if (g_full != fNow && (now - g_fullSince) >= CHG_DEB_MS) g_full = fNow;
#else
    (void)now;
#endif
}

void poll() {
    if (!g_up) setup();
    uint32_t now = millis();
    pollCharger(now);
    if (now - g_lastMs < 1000 && g_mv) return;
    g_lastMs = now;
    int32_t raw = readRaw(13), ref = readRaw(17);
    if (raw < 0 || ref < 100) return;
    g_vdda = (uint16_t)(VREF_MV * 4095 / ref);
    uint16_t samp = (uint16_t)(raw * 2 * VREF_MV / ref);
    g_mv = g_mv ? (uint16_t)((g_mv * 3u + samp) / 4u) : samp;

    if (usbConnected()) {
        g_warnSince = 0;
        g_lowSince = 0;
        return;
    }
    if (g_mv >= SANE_MV && g_mv <= WARN_MV) { if (!g_warnSince) g_warnSince = (now - 1) | 1u; }
    else g_warnSince = 0;
    if (g_mv >= SANE_MV && g_mv < LOW_MV) { if (!g_lowSince) g_lowSince = (now - 1) | 1u; }
    else g_lowSince = 0;
}

uint16_t mv()     { return g_mv; }
uint16_t vddaMv() { return g_vdda; }

int8_t percent() {
    static const uint16_t LV[] = { 4060, 3980, 3920, 3870, 3820, 3790, 3770, 3740, 3680, 3500, 3300 };
    if (!g_mv) return -1;
    if (g_mv >= LV[0]) return 100;
    for (uint8_t i = 1; i < sizeof(LV) / sizeof(LV[0]); i++)
        if (g_mv >= LV[i])
            return (int8_t)(100 - 10 * i + 10 * (g_mv - LV[i]) / (LV[i - 1] - LV[i]));
    return 0;
}

bool charging() {
#ifdef BOARD_210
    return g_chg;
#else
    return false;
#endif
}

bool chargeFull() {
#ifdef BOARD_210
    return g_full;
#else
    return false;
#endif
}

bool usbConnected() { return charging() || chargeFull(); }
bool lowWarn()      { return !usbConnected() && g_warnSince && (millis() - g_warnSince) >= WARN_HOLD_MS; }
bool low()          { return !usbConnected() && g_lowSince  && (millis() - g_lowSince)  >= LOW_HOLD_MS; }

}
