// The scope view (Scope.h).
#include <Arduino.h>
#include <math.h>
#include "Scope.h"
#include "Build.h"
#include "Acquire.h"
#include "Frontend.h"
#include "Keys.h"
#include "Link.h"
#include "Pins.h"
#include "Theme.h"
#include "GlassUi.h"

#define REG(a) (*(volatile uint32_t *)(a))

#ifdef ZX
extern unsigned char zx_ram[];             // Zx.cpp: the Spectrum's 48 kB
#endif

namespace Scope {

// --- the capture ------------------------------------------------------------
// Above the build's 64 kB; the screen picture for the page (Link.cpp) uses the
// same place, so while the scope is on, Link reads the screen a row at a time.
// With the Spectrum the build's own variables reach past 0x20026000: there the
// capture goes in the Spectrum's 48 kB, idle while the tester runs (a first try
// at 0x20010000 wrote over the tester's variables, 2026-12-16). With EOPB0
// leaving 96 kB of RAM the stack starts at 0x20018000: 24 kB only.
#ifdef ZX
static volatile uint8_t* const BUF = (volatile uint8_t*)::zx_ram;
static const uint32_t N_MAX = 48000;
#else
static volatile uint8_t* const BUF = (volatile uint8_t*)0x20010000u;
static const uint32_t N_MAX = 64000;        // the DMA counts to 65 535
#endif
static uint32_t N_SINGLE = N_MAX;
static const uint32_t N_RUN    = 900;       // three screens: room to find the edge
static const uint32_t PRE_RUN  = 300;       // the trigger a screen in
// From 3 MS/s up the interrupt comes late by more samples than a screen (the
// core's EXTI dispatch, the moments USB or the screen keep interrupts off):
// at 2 us/div the edge was found nowhere near (2026-12-16). There the capture
// keeps more before the trigger, for the search back to reach the edge.
static const uint32_t FAST_HZ  = 3000000;
static const uint32_t N_FAST   = 1800, PRE_FAST = 900;

// The plot: 300 samples across at the closest, 10 divisions of 30; 200 rows
// for the converter's 256 levels, 8 divisions of 25. Centered symmetrically at
// PX = 10 so left/right margins hold crisp 0V and trigger-level pointers.
static const int16_t  PX = 10, PW = 300, PY = 21, PH = 200, DIVX = 30, DIVY = 25;
static const int16_t  TRIG_X = 75;          // where the trigger sits on a running screen

// time/div in ns and the rate for it (30 samples a division, every one a
// whole divisor of the 240 MHz the timer runs at).
static const uint32_t TDIV_NS[] = { 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000,
                                    1000000, 2000000, 5000000, 10000000, 20000000, 50000000, 100000000 };
static const uint8_t  NTB = sizeof(TDIV_NS) / sizeof(TDIV_NS[0]);

enum { RUNNING, SINGLE, STOPPED };
static uint8_t  g_state;
static uint8_t  g_tb = 6;                   // 100 us/div
static bool     g_falling;
static bool     g_dc = true;                // the coupling: DC, or AC (POWER, short)
static uint8_t  g_probe = 1;                // 1, 10, 100
static uint8_t  g_trigMode = 0;             // 0: Auto, 1: Norm, 2: Single
static uint8_t  g_persist = 0;              // 0: OFF, 1: 500ms, 2: 1s, 3: INF
static bool     g_hasPersRam = false;
static uint32_t g_persDecayMs = 0;
#ifndef ZX
static uint8_t* const PERS_MAP = (uint8_t*)0x20020000u; // 300x200 phosphor map in upper 224KB SRAM (below stack 0x20038000)
static float* const   FFT_RE   = (float*)0x20030000u;   // 256 floats = 1024 B (safely above PERS_MAP & below ROW_HASH)
static float* const   FFT_IM   = (float*)0x20030400u;   // 256 floats = 1024 B
static float* const   FFT_DB   = (float*)0x20030800u;   // 128 floats = 512 B
#endif
static bool     g_fftOn = false;
static float    g_fftPeakHz = 0.0f;
static float    g_fftPeakDb = -60.0f;
static uint16_t g_fftPeakBin = 0;
static float    g_fftNyqHz = 0.0f;
static bool     g_menuOn = false;
static uint8_t  g_mTab = 0;                 // 0: WAVE, 1: MEAS, 2: PERSIST, 3: FFT
static int8_t   g_mIdx = 0;                 // focus index within tab (-1 = tab bar)
enum { M_FREQ, M_PERI, M_DUTYP, M_WIDP, M_WIDN, M_VPP, M_VRMS, M_VMAX, M_VMIN, M_AVG, N_MEAS };
static uint16_t g_measMask = (1u << M_VPP) | (1u << M_VRMS) | (1u << M_FREQ) | (1u << M_DUTYP);
static uint8_t  g_level = 128;              // the trigger level, a converter byte
static uint32_t g_n, g_pre, g_post;         // the capture under way
static uint32_t g_armUs, g_armMs;
static bool     g_armed;                    // EXTI0 on
static bool     g_auto;                     // the last capture was taken without a trigger
// AUTO, a step per capture: the range on 10 ms/div, the edges counted there,
// the time base walked slower until whole periods show, the range once more.
enum { A_OFF, A_RANGE, A_COUNT, A_WALK, A_RANGE2 };
static uint8_t  g_ap;                       // which of them
static uint8_t  g_autoSteps;                // range steps still to go
static uint8_t  g_autoSpan;                 // the signal's height on 10 ms/div, levels
static bool     g_autoNone;                 // AUTO: no signal found
static const uint8_t RANGE_REST = 5;        // the range then: 625 mV/div
static uint8_t  g_autoOld;                  // AUTO: the time base before it, again if nothing is counted
static const uint8_t TB_AUTO = 12;          // 10 ms/div: five periods of 50 Hz

static volatile bool     g_trig, g_done;
static volatile uint32_t g_trigAt;          // the DMA's write index when the edge came

// What is on screen: the capture in time order, sample k at BUF[(g_old + k) % g_len].
static uint32_t g_len, g_old, g_t;          // its length, the oldest, the trigger (in order)
static uint32_t g_rate;                     // its sample rate
static uint32_t g_zoom = 1, g_pos;          // samples a column; the first one shown
static bool     g_have;
static uint8_t  g_lo = 255, g_hi = 0;       // of the last capture

static uint32_t g_freq, g_fMs;              // PA0 edges a second, from TMR2
static uint32_t g_perMhz;                   // from the last capture's periods, in mHz; 0: not to be had
static uint32_t g_rawMhz;                   // the same before it is held against the count
static uint32_t g_trust;                    // the last one known not to be an alias; 0: none
static bool     g_on;                       // the view is on
static bool     g_forceRedraw;              // remote scope command requested UI refresh
static bool     g_forceClear;               // remote scope command closed overlay -> clear screen
static bool     g_lineOn;                   // measurement strip active
static bool     g_fresh;                    // a capture taken and not yet sent as a live frame
static uint16_t g_capId;                    // counts the stopped captures offered to the page

static inline uint8_t at(uint32_t k) {
    uint32_t i = g_old + k;
    if (i >= g_len) i -= g_len;
    return BUF[i];
}

static uint32_t timerClock() {
    uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
    return ((RCC->CFGR >> 8) & 0x4u) ? pclk1 * 2u : pclk1;
}

static uint32_t rateOf(uint8_t tb) { return (uint32_t)(30000000000ull / TDIV_NS[tb]); }

// The comparator's threshold for a converter byte: DAC2 against the counts
// (byte x 16), from two points measured on range 6 (docs/hardware.md).
static void setLevel(uint8_t b) {
    g_level = b;
    int32_t dac = 2080 + ((int32_t)b * 16 - 2007) * 2914 / 10000;
    if (dac < 0) dac = 0;
    if (dac > 4095) dac = 4095;
    REG(0x40007414) = (uint32_t)dac;                    // DHR12R2
}

static void stopConverter() { TIM4->CR1 &= ~TIM_CR1_CEN; }

// The comparator's output is high while the signal is under the threshold
// (DAC2 swept, 2026-12-16): the signal rising is PA0 falling.
static void setEdge() {
    EXTI->RTSR = (EXTI->RTSR & ~1u) | (g_falling ? 1u : 0u);
    EXTI->FTSR = (EXTI->FTSR & ~1u) | (g_falling ? 0u : 1u);
}

// The converter running into BUF, n samples round, the trigger let in once
// `pre` of them are there.
static void arm(uint32_t n, uint32_t pre) {
    stopConverter();
    TIM7->CR1 = 0;
    EXTI->IMR &= ~1u;
    g_n = n; g_pre = pre; g_post = n - pre;

    uint32_t tclk = timerClock(), rate = Acq::sampleRate();
    uint64_t ticks = (uint64_t)tclk * g_post / rate;
    uint32_t psc = (uint32_t)(ticks >> 16);
    TIM7->PSC = psc;
    uint32_t arr = (uint32_t)(ticks / (psc + 1u));
    TIM7->ARR = arr > 1 ? arr - 1 : 1;
    TIM7->CR1 = TIM_CR1_URS | TIM_CR1_OPM;
    TIM7->EGR = TIM_EGR_UG;                             // the prescaler in, no interrupt (URS)
    TIM7->SR  = 0;
    TIM7->DIER = TIM_DIER_UIE;

    DMA1_Channel7->CCR &= ~(DMA_CCR_EN | DMA_CCR_HTIE | DMA_CCR_TCIE);
    DMA1_Channel7->CMAR  = (uint32_t)BUF;
    DMA1_Channel7->CNDTR = n;
    DMA1->IFCR = DMA_IFCR_CGIF7;
    DMA1_Channel7->CCR |= DMA_CCR_EN;

    g_trig = g_done = false;
    g_armed = false;
    g_armUs = micros() + (uint32_t)((uint64_t)pre * 1000000u / rate) + 20;
    g_armMs = millis();
    TIM4->CNT = 0;
    TIM4->CR1 |= TIM_CR1_CEN;
}

static void armRun() {
    if (Acq::sampleRate() >= FAST_HZ) arm(N_FAST, PRE_FAST);
    else arm(N_RUN, PRE_RUN);
    g_state = RUNNING;
}
static void armSingle() { arm(N_SINGLE, N_SINGLE / 10); g_state = SINGLE; }

// EXTI0 belongs to the core (attachInterrupt): this is its callback, the
// pending flag already cleared. Which edge, and whether at all, is set here
// in EXTI's registers.
static void onEdge() {
    EXTI->IMR &= ~1u;                                   // one edge: the comparator rings on
    uint32_t left = DMA1_Channel7->CNDTR;
    g_trigAt = (g_n - left) % g_n;
    TIM7->CNT = 0;
    TIM7->CR1 |= TIM_CR1_CEN;
    g_trig = true;
}

extern "C" void TIM7_IRQHandler(void) {
    TIM7->SR = 0;
    TIM4->CR1 &= ~TIM_CR1_CEN;                          // the samples after the trigger are in
    TIM7->CR1 &= ~TIM_CR1_CEN;
    g_done = true;
}

// The edge chosen between samples k - 1 and k, through the level. The signal
// has to come from an eighth of its height on the other side: on a gentle
// slope a step of noise at the level is a crossing the wrong way (a 1 kHz sine,
// falling: 37 captures of 192 drawn on the rising side, v0.79).
static bool crossAt(uint32_t k) {
    uint8_t a = at(k - 1), b = at(k);
    if (!(g_falling ? (a >= g_level && b < g_level) : (a < g_level && b >= g_level))) return false;
    int16_t h = (int16_t)((g_hi - g_lo) / 8);
    if (h < 2) h = 2;
    for (uint32_t j = k; j-- > 0; ) {
        int16_t v = (int16_t)at(j) - g_level;
        if (v >= h)  return g_falling;
        if (v <= -h) return !g_falling;
    }
    return true;
}

// The capture taken: where it starts, where its trigger is (the comparator's
// edge, moved onto the crossing in the samples: the interrupt comes some
// samples late at the fast rates).
// The frequency from the periods in the capture, the crossings of its middle
// placed between two samples. TMR2 counts for a quarter of a second, in steps
// of 4 Hz: 50 Hz was 48 or 52. Not where a period has few samples, nor where
// the count says something else (a fast signal seen slow in the samples).
static uint32_t g_perFrom, g_perTo;         // the samples of the whole periods found, for the mean; 0, 0: none
static void periods() {
    g_perMhz = g_rawMhz = 0;
    g_perFrom = g_perTo = 0;
    int16_t h = (int16_t)((g_hi - g_lo) / 4);
    if (h < 2) return;
    uint8_t mid = (uint8_t)((g_lo + g_hi) / 2);
    uint32_t first = 0, last = 0, n = 0;                // places in 1/64 of a sample
    bool low = false;
    for (uint32_t k = 9; k < g_len; k++) {
        uint8_t a = at(k - 1), b = at(k);
        if (b + h <= mid) low = true;
        else if (low && b >= mid) {
            low = false;
            last = (k - 1) * 64u + (b > a && mid > a ? (uint32_t)(mid - a) * 64u / (uint32_t)(b - a) : 0);
            if (!n++) first = last;
        }
    }
    if (n < 2 || (last - first) / 64u < 8u * (n - 1)) return;
    uint64_t f = (uint64_t)(n - 1) * g_rate * 64000u / (last - first);
    g_rawMhz = (uint32_t)f;                             // 3.75 MHz at most (8 samples at 30 MS/s)
    if (f >= 999900000u) return;                        // from 1 MHz on TMR2's count is fine enough (and fits the bar)
    if (g_freq) {
        // On a gentle slope noise crosses the comparator's level many times
        // (DSO-510: a 1 kHz sine counted as 13 kHz), so the count is the most
        // the frequency can be. Where even that is under half the sampling
        // rate there is no alias, and the periods are right.
        uint64_t c = (uint64_t)g_freq * 1000u, tol = c / 8 + 8000u;
        bool near  = f <= c + tol && f + tol >= c;
        bool fine  = f < c && g_freq < g_rate / 2;
        bool known = g_trust && f < g_trust + g_trust / 8 && f + g_trust / 8 > g_trust;
        if (!near && !fine && !known) return;
    }
    g_trust = (uint32_t)f;
    g_perMhz = (uint32_t)f;
    g_perFrom = first / 64u;
    g_perTo   = last / 64u;
}

// What the capture measures, in mV: taken with it, on its own range.
static struct {
    int32_t pp, max, min, avg, rms;
    uint32_t widPosUs, widNegUs, periodUs;
    uint16_t dutyPm;
    bool    over, under;                // off the converter's scale: more than is said
    uint8_t range;
} g_m;

static int32_t toMv(int32_t c16) {      // a converter level times 16
    return (c16 - (int32_t)Frontend::zeroCounts()) * 1000 / (int32_t)Frontend::countsPerVolt();
}

static void measure() {
    uint32_t a = 8, b = g_len, n = 0, step = g_len > 4000 ? 7 : 1;
    if (g_perTo > g_perFrom) { a = g_perFrom; b = g_perTo; }     // a part of a period would pull the mean
    uint64_t sum = 0;
    uint64_t sqSum = 0;
    uint32_t hiCnt = 0;
    int32_t zero8 = (int32_t)Frontend::zeroCounts() / 16;
    uint8_t mid = (uint8_t)((g_lo + g_hi) / 2);
    for (uint32_t k = a; k < b; k += step) {
        uint8_t v = at(k);
        sum += v;
        int32_t dv = (int32_t)v - zero8;
        sqSum += (uint64_t)(dv * dv);
        if (v > mid) hiCnt++;
        n++;
    }
    g_m.max = toMv((int32_t)g_hi * 16);
    g_m.min = toMv((int32_t)g_lo * 16);
    g_m.pp  = g_m.max - g_m.min;
    g_m.avg = n ? toMv((int32_t)(sum * 16 / n)) : 0;
    if (n) {
        uint64_t meanSq = sqSum / n;
        uint32_t root = 0;
        for (uint32_t bit = 1u << 15; bit; bit >>= 1) {
            uint32_t cand = root | bit;
            if ((uint64_t)cand * cand <= meanSq) root = cand;
        }
        g_m.rms = (int32_t)((int64_t)root * 16000 / (int32_t)Frontend::countsPerVolt());
        g_m.dutyPm = (uint16_t)(hiCnt * 1000u / n);
    } else {
        g_m.rms = 0;
        g_m.dutyPm = 0;
    }
    // Period and pulse widths (Wid+, Wid-) computed from real crossings / frequency
    uint64_t mhz = g_perMhz ? (uint64_t)g_perMhz : (uint64_t)g_freq * 1000ull;
    if (mhz > 0) {
        g_m.periodUs = (uint32_t)(1000000000ull / mhz);
        g_m.widPosUs = (uint32_t)((uint64_t)g_m.periodUs * g_m.dutyPm / 1000u);
        g_m.widNegUs = g_m.periodUs >= g_m.widPosUs ? (g_m.periodUs - g_m.widPosUs) : 0;
    } else {
        g_m.periodUs = g_m.widPosUs = g_m.widNegUs = 0;
    }
    g_m.over  = g_hi >= 253;
    g_m.under = g_lo <= 2;
    g_m.range = Frontend::range();
}

static void take(bool triggered) {
    uint32_t left = DMA1_Channel7->CNDTR;
    g_len  = g_n;
    g_old  = (g_n - left) % g_n;                        // the next write: the oldest
    g_rate = Acq::sampleRate();
    g_auto = !triggered;
    uint8_t lo = 255, hi = 0;
    // not the oldest few: the converter may stop short of them, and they are
    // the capture before, on another range
    for (uint32_t k = 8; k < g_len; k += (g_len > 4000 ? 7 : 1)) {
        uint8_t v = at(k);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    g_lo = lo; g_hi = hi;
    if (triggered) {
        uint32_t t = (g_trigAt + g_n - g_old) % g_n;
        uint32_t best = t;
        bool found = false;
        uint32_t back = g_pre > 1 ? g_pre - 1 : 1;
        for (uint32_t d = 0; d < back; d++) {           // the crossing at or before the interrupt
            if (t < d + 1) break;
            if (crossAt(t - d)) { best = t - d; found = true; break; }
        }
        // The comparator rings on the other edge too, and now and then the
        // interrupt came on it: the crossing found back was then the one before,
        // too near the start to sit where the trigger is drawn (at x 3, not 75,
        // 2026-12-16). Then the next crossing on.
        if (!found || best < (uint32_t)TRIG_X)
            for (uint32_t k = t + 1; k + (uint32_t)(PW - TRIG_X) < g_n; k++)
                if (crossAt(k)) { best = k; break; }
        g_t = best;
    } else {
        g_t = g_n > g_post ? g_n - g_post : 0;
    }
    periods();
    measure();
    g_have = true;
    g_fresh = true;
}

// --- to the page (apre-protocol.html: capture, capdata, wave src "scope") ---------

#define g_out (Link::msgBuffer())                 // 3 kB, Link's own: a message at a time

static char* b64At(char* p, uint32_t from, uint16_t n) {     // samples from..from+n-1, in time order
    static const char B[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (uint16_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)at(from + i) << 16;
        if (i + 1 < n) v |= (uint32_t)at(from + i + 1) << 8;
        if (i + 2 < n) v |= at(from + i + 2);
        *p++ = B[(v >> 18) & 63];
        *p++ = B[(v >> 12) & 63];
        *p++ = i + 1 < n ? B[(v >> 6) & 63] : '=';
        *p++ = i + 2 < n ? B[v & 63] : '=';
    }
    return p;
}

static uint32_t crcAt(uint32_t from, uint16_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint16_t i = 0; i < n; i++) {
        c ^= at(from + i);
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

// What every message about samples carries: the rate, zero and the volt in
// sample units (the counts / 16), the range, the trigger.
static char* meta(char* p) {
    uint32_t pv = (uint32_t)Frontend::countsPerVolt() * 1000u / 16u;
    return p + sprintf(p, "\"hz\":%lu,\"zero\":%u,\"perVolt\":%lu.%03lu,\"range\":%u,\"trig\":%lu,"
                          "\"level\":%u,\"th\":%u,\"edge\":\"%s\",\"auto\":%s,\"coupling\":\"%s\","
                          "\"vrms\":%ld,\"dutyPm\":%u",
                       (unsigned long)g_rate, (Frontend::zeroCounts() + 8) / 16,
                       (unsigned long)(pv / 1000), (unsigned long)(pv % 1000), Frontend::range(),
                       (unsigned long)g_t, g_level, g_level, g_falling ? "fall" : "rise", g_auto ? "true" : "false",
                       g_dc ? "dc" : "ac", (long)g_m.rms, (unsigned)g_m.dutyPm);
}

// A stopped capture is there to be fetched: {"t":"capture","cap","cnt",…}.
static void announce() {
    if (!g_have || !Link::room()) return;
    char* p = g_out + sprintf(g_out, "{\"t\":\"capture\",\"cap\":%u,\"cnt\":%lu,", g_capId, (unsigned long)g_len);
    p = meta(p);
    strcpy(p, "}");
    Link::send(g_out);
}

// A running capture as it is drawn, five a second at most, while the queue has room.
// Backs off while Screen Mirror is active so USART3 gives video priority.
static void sendLive() {
    static uint32_t lastMs;
    if (!g_fresh) return;
    g_fresh = false;
    uint16_t n = (uint16_t)(g_len > 1800 ? 1800 : g_len);
    uint32_t minGap = Link::screenBusy() ? 1000 : 200;
    uint16_t minRoom = (uint16_t)(n / 3 * 4 + (Link::screenBusy() ? 2500 : 600));
    if (millis() - lastMs < minGap || Link::room() < minRoom) return;
    lastMs = millis();
    char* p = g_out + sprintf(g_out, "{\"t\":\"wave\",\"src\":\"scope\",\"kind\":\"live\",\"cnt\":%u,", n);
    p = meta(p);
    p += sprintf(p, ",\"d\":\"");
    p = b64At(p, 0, n);
    strcpy(p, "\"}");
    Link::send(g_out);
}

static void offer() { g_capId++; g_fresh = false; announce(); }

bool menuOpen() { return g_menuOn; }
bool active() { return g_on; }
const char* runState() { return g_state == STOPPED ? "stop" : g_state == SINGLE ? "single" : "run"; }

static void resetChromeCache();
static void retime();
static void clearPersist();
static void showStopped();

bool command(const char* what, const char* line) {
    if (!g_on) return false;
    if (!strcmp(what, "scope")) {
        char cmd[16] = "";
        if (!Link::field(line, "cmd", cmd, sizeof(cmd))) return false;
        if (g_menuOn) {
            g_menuOn = false;
            resetChromeCache();
            g_lineOn = false;
            g_forceClear = true;
        }
        if (!strcmp(cmd, "auto")) {
            if (g_ap == A_OFF) g_autoOld = g_tb;
            g_ap = A_RANGE; g_autoSteps = 12; g_autoNone = false; g_trust = 0;
            g_tb = TB_AUTO;
            retime();
            g_state = RUNNING;
            armRun();
            g_forceRedraw = true;
            return true;
        }
        if (!strcmp(cmd, "run"))    { g_zoom = 1; g_state = RUNNING; armRun(); g_forceRedraw = true; return true; }
        if (!strcmp(cmd, "stop"))   { stopConverter(); EXTI->IMR &= ~1u; g_state = STOPPED; showStopped(); offer(); g_forceRedraw = true; return true; }
        if (!strcmp(cmd, "single")) { g_zoom = 1; armSingle(); g_forceRedraw = true; return true; }
        if (!strcmp(cmd, "acdc"))   { g_dc = !g_dc; stopConverter(); Frontend::setCouplingDC(g_dc); if (g_state == RUNNING) armRun(); g_forceRedraw = true; return true; }
        if (!strcmp(cmd, "edge"))   { g_falling = !g_falling; setEdge(); if (g_state == RUNNING) armRun(); g_forceRedraw = true; return true; }
        if (!strcmp(cmd, "left"))   { if (g_tb > 0) { g_tb--; clearPersist(); retime(); if (g_state == RUNNING) armRun(); g_forceRedraw = true; } return true; }
        if (!strcmp(cmd, "right"))  { if (g_tb + 1 < NTB) { g_tb++; clearPersist(); retime(); if (g_state == RUNNING) armRun(); g_forceRedraw = true; } return true; }
        if (!strcmp(cmd, "up"))     { uint8_t r = Frontend::range(); if (r > 0) { stopConverter(); Frontend::setRange(r - 1); clearPersist(); if (g_state == RUNNING) armRun(); g_forceRedraw = true; } return true; }
        if (!strcmp(cmd, "down"))   { uint8_t r = Frontend::range(); if (r < Frontend::RANGE_MAX) { stopConverter(); Frontend::setRange(r + 1); clearPersist(); if (g_state == RUNNING) armRun(); g_forceRedraw = true; } return true; }
        return false;
    }
    if (strcmp(what, "capture")) return false;
    if (g_state != STOPPED || !g_have) return false;            // nothing that stays put
    int32_t from = Link::fieldNum(line, "from", -1);
    if (from < 0) { announce(); return true; }                   // tell again what is there
    int32_t n = Link::fieldNum(line, "n", 1024);
    if (n > 1536) n = 1536;
    if (n <= 0 || (uint32_t)from >= g_len) return false;
    if ((uint32_t)(from + n) > g_len) n = (int32_t)(g_len - (uint32_t)from);
    Link::pauseScreen(1500);
    uint16_t need = (uint16_t)(n / 3 * 4 + 160);
    if (Link::room() < need) {
        char b[64];
        snprintf(b, sizeof(b), "{\"t\":\"capbusy\",\"cap\":%u,\"at\":%ld}", g_capId, (long)from);
        Link::send(b);
        return true;
    }
    char* p = g_out + sprintf(g_out, "{\"t\":\"capdata\",\"cap\":%u,\"at\":%ld,\"cnt\":%ld,\"crc\":%lu,\"d\":\"",
                              g_capId, (long)from, (long)n, (unsigned long)crcAt((uint32_t)from, (uint16_t)n));
    p = b64At(p, (uint32_t)from, (uint16_t)n);
    strcpy(p, "\"}");
    Link::send(g_out);
    return true;
}

// --- the screen (REAMAX Sapphire Glass instrument chrome) ---------------------

static int16_t yOf(uint8_t b) { return (int16_t)(PH - 1 - (int32_t)b * PH / 256); }

static void fmtTime(char* s, uint64_t ns) {
    if (ns >= 1000000000ull)  sprintf(s, "%lus", (unsigned long)(ns / 1000000000ull));
    else if (ns >= 1000000u)  sprintf(s, "%lums", (unsigned long)(ns / 1000000u));
    else if (ns >= 1000u)     sprintf(s, "%luus", (unsigned long)(ns / 1000u));
    else                      sprintf(s, "%luns", (unsigned long)ns);
}

static void fmtVdiv(char* s) {
    uint32_t mv = (512000u / Frontend::countsPerVolt()) * g_probe;  // scaled by 1x / 10x / 100x probe
    if (mv >= 100000) sprintf(s, "%luV", (unsigned long)((mv + 500) / 1000));
    else if (mv >= 10000) sprintf(s, "%lu.%luV", (unsigned long)((mv + 50) / 1000), (unsigned long)((mv + 50) / 100 % 10));
    else if (mv >= 1000) sprintf(s, "%lu.%02luV", (unsigned long)(mv / 1000), (unsigned long)(mv % 1000 / 10));
    else sprintf(s, "%lumV", (unsigned long)mv);
}

static void scopeTxtCenter(Lcd& tft, int16_t cx, int16_t y, const char* s, uint16_t fg, uint16_t bg, bool bold = false) {
    int16_t w = (int16_t)strlen(s) * 6 - 1;
    if (w < 0) w = 0;
    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(fg, bg);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
    if (bold) {
        tft.setTextColor(fg);
        tft.setCursor(cx - w / 2 + 1, y);
        tft.print(s);
    }
    tft.setTextWrap(true);
}

// Draw a sleek filled trapezoid (narrower at bottom if inset > 0)
static void drawTrapezoid(Lcd& tft, int16_t x, int16_t y, int16_t w, int16_t h,
                          int16_t insetBot, uint16_t topCol, uint16_t botCol, uint16_t rimCol) {
    for (int16_t i = 0; i < h; i++) {
        int16_t ins = (int16_t)((int32_t)insetBot * i / (h > 1 ? h - 1 : 1));
        uint16_t c = GlassUi::lerp565(topCol, botCol, (uint8_t)i, (uint8_t)(h > 1 ? h - 1 : 1));
        tft.drawFastHLine(x + ins, y + i, w - 2 * ins, c);
    }
    tft.drawFastHLine(x, y, w, rimCol);
    tft.drawFastHLine(x + insetBot, y + h - 1, w - 2 * insetBot, rimCol);
    tft.drawLine(x, y, x + insetBot, y + h - 1, rimCol);
    tft.drawLine(x + w - 1, y, x + w - 1 - insetBot, y + h - 1, rimCol);
}

// Cached top & bottom pill strings: redraw only changed pills (zero flicker!)
enum { B_STATE, B_TIME, B_LEVEL, B_FREQ, B_COLS };
enum { F_VOLT, F_TRIG, F_EDGE, F_PROBE, F_COUPL, F_PERS, F_COLS };
static char    g_barWas[B_COLS][10];
static char    g_footWas[F_COLS][10];
static bool    g_barOn;
static bool    g_footOn;
static bool    g_footStrip;
static int16_t  g_lyWas = -1;
static int16_t  g_zyWas = -1;
static uint16_t g_trigColWas = 0;
static bool     g_zeroOn;

static void resetChromeCache() {
    g_barOn = g_footOn = g_footStrip = g_zeroOn = false;
    g_lyWas = g_zyWas = -1;
    g_trigColWas = 0;
    memset(g_barWas, 0, sizeof(g_barWas));
    memset(g_footWas, 0, sizeof(g_footWas));
}

// The trigger's level in volts, short.
static void fmtLevel(char* s) {
    int32_t mv = ((int32_t)g_level * 16 - (int32_t)Frontend::zeroCounts()) * 1000 / (int32_t)Frontend::countsPerVolt();
    mv *= (int32_t)g_probe;
    uint32_t m = (uint32_t)(mv < 0 ? -mv : mv);
    const char* sg = mv < 0 ? "-" : "";
    if (m >= 9950)     sprintf(s, "%s%luV", sg, (unsigned long)((m + 500) / 1000));
    else if (m >= 950) sprintf(s, "%s%lu.%luV", sg, (unsigned long)((m + 50) / 1000), (unsigned long)((m + 50) / 100 % 10));
    else               sprintf(s, "%s%lumV", m < 5 ? "" : sg, (unsigned long)((m + 5) / 10 * 10));
}

static void drawTopPill(Lcd& tft, int16_t x, int16_t w, const char* s, uint16_t fg) {
    using namespace GlassUi;
    tft.fillRoundRect(x, 2, w, 15, 3, BG_VOID);
    tft.drawRoundRect(x, 2, w, 15, 3, DIV_LINE);
    tft.drawFastHLine(x + 3, 2, w - 6, CARD_RIM);
    scopeTxtCenter(tft, x + w / 2, 6, s, fg, BG_VOID);
}

static void bar(Lcd& tft) {
    using namespace GlassUi;
    char a[16], b[16];
    if (!g_barOn) {
        g_barOn = true;
        memset(g_barWas, 0, sizeof(g_barWas));
        // Glossy sapphire top chrome bar (y=0..19)
        for (int16_t y = 0; y < 20; y++) {
            uint16_t c = lerp565(BAR_TOP, BAR_BOT, (uint8_t)y, 19);
            tft.drawFastHLine(0, y, 320, c);
        }
        tft.drawFastHLine(0, 0, 320, CARD_SHEEN);
        // Left wave-icon badge (angled right wing)
        for (int16_t y = 1; y < 18; y++) {
            int16_t rx = 38 - (int16_t)((int32_t)(y - 1) * 6 / 16);
            uint16_t c = lerp565(SEL_TOP, SEL_BOT, (uint8_t)(y - 1), 16);
            tft.drawFastHLine(1, y, rx, c);
        }
        tft.drawFastHLine(1, 1, 38, SEL_SHEEN);
        tft.drawFastHLine(1, 17, 32, CARD_RIM);
        tft.drawLine(38, 1, 32, 17, SEL_RIM);
        tft.drawFastVLine(1, 1, 17, SEL_RIM);
        // Crisp cyan sine/triangle wave glyph
        tft.drawLine(6,  9, 11,  5, TXT_WHITE);
        tft.drawLine(11, 5, 16, 13, TXT_WHITE);
        tft.drawLine(16, 13, 21, 5, TXT_WHITE);
        tft.drawLine(21, 5, 26,  9, TXT_WHITE);
        tft.drawLine(6, 10, 11,  6, ACC_CYAN);
        tft.drawLine(11, 6, 16, 14, ACC_CYAN);
        tft.drawLine(16, 14, 21, 6, ACC_CYAN);
        tft.drawLine(21, 6, 26, 10, ACC_CYAN);
    }

    // Center glowing trapezoid: RUN / WAIT / STOP
    const char* stTxt = (g_state == STOPPED) ? "STOP" : (g_state == SINGLE) ? "WAIT" : "RUN";
    if (strcmp(stTxt, g_barWas[B_STATE])) {
        strncpy(g_barWas[B_STATE], stTxt, sizeof(g_barWas[B_STATE]) - 1);
        uint16_t tCol = (g_state == STOPPED) ? TH.err : (g_state == SINGLE) ? ACC_AMBER : ACC_GREEN;
        uint16_t bCol = lerp565(tCol, BG_VOID, 2, 5);
        drawTrapezoid(tft, 120, 0, 80, 19, 7, tCol, bCol, TXT_WHITE);
        scopeTxtCenter(tft, 160, 6, stTxt, BG_VOID, lerp565(tCol, bCol, 1, 2), true);
    }

    // Timebase pill: H=100us
    uint64_t ns = g_state == STOPPED ? (uint64_t)DIVX * g_zoom * 1000000000ull / (g_rate ? g_rate : 1)
                                     : TDIV_NS[g_tb];
    fmtTime(a, ns);
    snprintf(b, sizeof(b), "H=%s", a);
    if (strcmp(b, g_barWas[B_TIME])) {
        strncpy(g_barWas[B_TIME], b, sizeof(g_barWas[B_TIME]) - 1);
        drawTopPill(tft, 43, 72, b, TXT_WHITE);
    }

    // Trigger level pill: 0mV / 1.6V
    fmtLevel(a);
    snprintf(b, sizeof(b), "%s", a);
    if (strcmp(b, g_barWas[B_LEVEL])) {
        strncpy(g_barWas[B_LEVEL], b, sizeof(g_barWas[B_LEVEL]) - 1);
        drawTopPill(tft, 205, 51, b, ACC_AMBER);
    }

    // Live frequency pill: 1.06kHz / 50.0Hz / -- Hz
    if (g_perMhz && g_have) {
        uint32_t f = g_perMhz;
        if (f >= 9995000u)      sprintf(b, "%lu.%lukHz", (unsigned long)((f + 50000u) / 1000000u), (unsigned long)((f + 50000u) / 100000u % 10));
        else if (f >= 999950u)  sprintf(b, "%lu.%02lukHz", (unsigned long)((f + 5000u) / 1000000u), (unsigned long)((f + 5000u) / 10000u % 100));
        else                    sprintf(b, "%lu.%luHz", (unsigned long)((f + 50u) / 1000u), (unsigned long)((f + 50u) / 100u % 10));
    } else if (g_freq >= 1000000) sprintf(b, "%lu.%luMHz", (unsigned long)(g_freq / 1000000), (unsigned long)(g_freq / 100000 % 10));
    else if (g_freq >= 1000)      sprintf(b, "%lu.%lukHz", (unsigned long)(g_freq / 1000), (unsigned long)(g_freq / 100 % 10));
    else if (g_freq)              sprintf(b, "%luHz", (unsigned long)g_freq);
    else                          strcpy(b, "-- Hz");
    if (strcmp(b, g_barWas[B_FREQ])) {
        strncpy(g_barWas[B_FREQ], b, sizeof(g_barWas[B_FREQ]) - 1);
        drawTopPill(tft, 260, 58, b, g_freq || g_perMhz ? ACC_CYAN : TXT_SOFT);
    }
}

static void drawFootPill(Lcd& tft, int16_t x, int16_t w, uint16_t rim, uint16_t fill) {
    tft.fillRoundRect(x, 223, w, 15, 3, fill);
    tft.drawRoundRect(x, 223, w, 15, 3, rim);
}

static void footer(Lcd& tft) {
    using namespace GlassUi;
    bool strip = (g_state == STOPPED && g_have);
    if (!g_footOn || strip != g_footStrip) {
        g_footOn = true;
        g_footStrip = strip;
        memset(g_footWas, 0, sizeof(g_footWas));
        // Glossy sapphire bottom chrome bar (y=222..239)
        for (int16_t y = 222; y < 240; y++) {
            uint16_t c = lerp565(BAR_TOP, BAR_BOT, (uint8_t)(y - 222), 17);
            tft.drawFastHLine(0, y, 320, c);
        }
        tft.drawFastHLine(0, 239, 320, DIV_LINE);
    }

    if (strip) {
        // Redraw zoom/pan strip cleanly while stopped
        tft.fillRect(0, 222, 320, 17, BAR_BOT);
        tft.drawFastHLine(0, 222, 320, DIV_LINE);
        int16_t x0 = 6, w = 122;
        tft.fillRoundRect(x0, 225, w, 11, 2, BG_VOID);
        tft.drawRoundRect(x0, 225, w, 11, 2, CARD_RIM);
        int16_t a = (int16_t)((uint64_t)g_pos * (w - 2) / g_len);
        int16_t b = (int16_t)((uint64_t)(g_pos + (uint64_t)PW * g_zoom) * (w - 2) / g_len);
        if (b > w - 2) b = w - 2;
        tft.fillRect(x0 + 1 + a, 227, (b - a) < 3 ? 3 : b - a, 7, ACC_CYAN);
        int16_t tx = (int16_t)((uint64_t)g_t * (w - 2) / g_len);
        tft.drawFastVLine(x0 + 1 + tx, 224, 13, ACC_AMBER);
        char s[16], zbuf[28];
        int64_t dt = ((int64_t)g_pos - (int64_t)g_t) * 1000000000ll / (int64_t)(g_rate ? g_rate : 1);
        const char* sg = dt < 0 ? "-" : "+";
        if (dt < 0) dt = -dt;
        fmtTime(s, (uint64_t)dt);
        snprintf(zbuf, sizeof(zbuf), "x%lu %s%s", (unsigned long)g_zoom, sg, s);
        drawFootPill(tft, 134, 90, CARD_RIM, BG_VOID);
        scopeTxtCenter(tft, 179, 227, zbuf, TXT_WHITE, BG_VOID);
        drawFootPill(tft, 228, 42, ACC_GREEN, BG_VOID);
        scopeTxtCenter(tft, 249, 227, "RUN", ACC_GREEN, BG_VOID);
        drawFootPill(tft, 274, 42, ACC_AMBER, BG_VOID);
        scopeTxtCenter(tft, 295, 227, "SGL", ACC_AMBER, BG_VOID);
        return;
    }

    // 1. V/div pill (x=2..64)
    char vbuf[16];
    fmtVdiv(vbuf);
    if (strcmp(vbuf, g_footWas[F_VOLT])) {
        strncpy(g_footWas[F_VOLT], vbuf, sizeof(g_footWas[F_VOLT]) - 1);
        drawFootPill(tft, 2, 62, CARD_RIM, BG_VOID);
        tft.fillRect(4, 225, 3, 11, ACC_CYAN);
        scopeTxtCenter(tft, 36, 227, vbuf, TXT_WHITE, BG_VOID, false);
    }

    // 2. Trigger pill: glowing (T) + Auto/Norm/Sgl (x=68..144)
    const char* tName = (g_trigMode == 1) ? "Norm" : (g_trigMode == 2) ? "Sgl" : "Auto";
    char tkey[10];
    bool trigLocked = (!g_auto && g_state == RUNNING && g_have);
    snprintf(tkey, sizeof(tkey), "%d%s", trigLocked ? 1 : (g_state == SINGLE ? 2 : 0), tName);
    if (strcmp(tkey, g_footWas[F_TRIG])) {
        strncpy(g_footWas[F_TRIG], tkey, sizeof(g_footWas[F_TRIG]) - 1);
        uint16_t dotCol = trigLocked ? ACC_GREEN : ACC_AMBER;
        drawFootPill(tft, 68, 76, trigLocked ? ACC_GREEN : CARD_RIM, BG_VOID);
        tft.fillCircle(80, 230, 5, dotCol);
        tft.setTextSize(1); tft.setTextColor(BG_VOID, dotCol);
        tft.setCursor(78, 227); tft.print('T');
        scopeTxtCenter(tft, 114, 227, tName, TXT_WHITE, BG_VOID);
    }

    // 3. Edge icon pill (x=148..182)
    const char* ekey = g_falling ? "F" : "R";
    if (strcmp(ekey, g_footWas[F_EDGE])) {
        strncpy(g_footWas[F_EDGE], ekey, sizeof(g_footWas[F_EDGE]) - 1);
        drawFootPill(tft, 148, 34, CARD_RIM, BG_VOID);
        int16_t ex = 160, ey = 226;
        tft.drawFastVLine(ex + 5, ey, 9, ACC_CYAN);
        tft.drawFastVLine(ex + 6, ey, 9, ACC_CYAN);
        if (g_falling) {
            tft.drawFastHLine(ex, ey, 6, TXT_WHITE);
            tft.drawFastHLine(ex + 5, ey + 8, 6, TXT_WHITE);
            tft.fillTriangle(ex + 3, ey + 4, ex + 8, ey + 4, ex + 5, ey + 7, ACC_CYAN);
        } else {
            tft.drawFastHLine(ex, ey + 8, 6, TXT_WHITE);
            tft.drawFastHLine(ex + 5, ey, 6, TXT_WHITE);
            tft.fillTriangle(ex + 3, ey + 5, ex + 8, ey + 5, ex + 5, ey + 2, ACC_CYAN);
        }
    }

    // 4. Probe pill (x=186..230)
    char pbuf[10];
    snprintf(pbuf, sizeof(pbuf), "%uX", (unsigned)g_probe);
    if (strcmp(pbuf, g_footWas[F_PROBE])) {
        strncpy(g_footWas[F_PROBE], pbuf, sizeof(g_footWas[F_PROBE]) - 1);
        drawFootPill(tft, 186, 44, g_probe > 1 ? ACC_AMBER : CARD_RIM, BG_VOID);
        scopeTxtCenter(tft, 208, 227, pbuf, g_probe > 1 ? ACC_AMBER : TXT_WHITE, BG_VOID);
    }

    // 5. Coupling pill (x=234..272)
    const char* cbuf = g_dc ? "DC" : "AC";
    if (strcmp(cbuf, g_footWas[F_COUPL])) {
        strncpy(g_footWas[F_COUPL], cbuf, sizeof(g_footWas[F_COUPL]) - 1);
        uint16_t cc = g_dc ? ACC_SKY : ACC_AMBER;
        drawFootPill(tft, 234, 38, cc, BG_VOID);
        scopeTxtCenter(tft, 253, 227, cbuf, cc, BG_VOID);
    }

    // 6. Persist / MODE-menu hint pill (x=276..318)
    const char* prTxt = g_persist == 1 ? "500m" : g_persist == 2 ? "1s" : g_persist == 3 ? "INF" : "MENU";
    if (strcmp(prTxt, g_footWas[F_PERS])) {
        strncpy(g_footWas[F_PERS], prTxt, sizeof(g_footWas[F_PERS]) - 1);
        bool pOn = (g_persist > 0);
        drawFootPill(tft, 276, 42, pOn ? ACC_GREEN : CARD_RIM, pOn ? 0x01C8 : BG_VOID);
        scopeTxtCenter(tft, 297, 227, prTxt, pOn ? ACC_GREEN : TXT_SOFT, pOn ? 0x01C8 : BG_VOID);
    }
}

// The measurements, a crisp tinted HUD strip along the bottom inside the plot.
// Drawn into a byte-per-column bitmap with zero extra RAM for color coding:
// labels render in ACC_SKY and values in TXT_WHITE inside plot().
static const int16_t MY = PH - 13;          // 187..199 (13 px tall)
class Line : public Adafruit_GFX {
public:
    uint8_t px[PW];
    Line() : Adafruit_GFX(PW, 8) {}
    void drawPixel(int16_t x, int16_t y, uint16_t c) override {
        if (x >= 0 && x < PW && y >= 0 && y < 8 && c) px[x] |= (uint8_t)(1u << y);
    }
};
static Line     g_line;
static uint32_t g_lineMs;

// Three figures or so, no finer than the converter's steps on the range.
static void fmtMv(char* s, int32_t mv, bool off) {
    mv *= (int32_t)g_probe;
    uint32_t m = (uint32_t)(mv < 0 ? -mv : mv);
    const char* sg = mv < 0 ? "-" : "";
    const char* o = off ? ">" : "";                     // clipped: farther than this
    if (m >= 99950)    sprintf(s, "%s%s%luV", o, sg, (unsigned long)((m + 500) / 1000));
    else if (m >= 9995) sprintf(s, "%s%s%lu.%luV", o, sg, (unsigned long)((m + 50) / 1000), (unsigned long)((m + 50) / 100 % 10));
    else if (m >= 995) sprintf(s, "%s%s%lu.%02luV", o, sg, (unsigned long)((m + 5) / 1000), (unsigned long)((m + 5) / 10 % 100));
    else {
        if (g_m.range >= 4 && g_probe == 1) m = (m + 5) / 10 * 10;
        sprintf(s, "%s%s%lumV", o, m ? sg : "", (unsigned long)m);
    }
}

static void fmtUsShort(char* s, uint32_t us) {
    if (!us) strcpy(s, "--");
    else if (us >= 100000) sprintf(s, "%lums", (unsigned long)(us / 1000));
    else if (us >= 1000)   sprintf(s, "%lu.%lums", (unsigned long)(us / 1000), (unsigned long)((us % 1000) / 100));
    else                   sprintf(s, "%luus", (unsigned long)us);
}

static void fmtMeasItem(uint8_t idx, char* lbl, char* val) {
    static const char* const NAMES[N_MEAS] = { "Frq", "Per", "Dty", "W+", "W-", "Vpp", "Rms", "Max", "Min", "Avg" };
    strcpy(lbl, NAMES[idx]);
    switch (idx) {
        case M_FREQ: {
            uint64_t f = g_perMhz ? (uint64_t)g_perMhz / 1000u : (uint64_t)g_freq;
            if (!f) strcpy(val, "--");
            else if (f >= 1000000) sprintf(val, "%lu.%luM", (unsigned long)(f / 1000000), (unsigned long)(f / 100000 % 10));
            else if (f >= 1000)    sprintf(val, "%lu.%luk", (unsigned long)(f / 1000), (unsigned long)(f / 100 % 10));
            else                   sprintf(val, "%luHz", (unsigned long)f);
            break;
        }
        case M_PERI:  fmtUsShort(val, g_m.periodUs); break;
        case M_DUTYP: sprintf(val, "%u.%u%%", g_m.dutyPm / 10, g_m.dutyPm % 10); break;
        case M_WIDP:  fmtUsShort(val, g_m.widPosUs); break;
        case M_WIDN:  fmtUsShort(val, g_m.widNegUs); break;
        case M_VPP:   fmtMv(val, g_m.pp,  g_m.over || g_m.under); break;
        case M_VRMS:  fmtMv(val, g_m.rms, g_m.over || g_m.under); break;
        case M_VMAX:  fmtMv(val, g_m.max, g_m.over); break;
        case M_VMIN:  fmtMv(val, g_m.min, g_m.under); break;
        case M_AVG:   fmtMv(val, g_m.avg, g_m.over != g_m.under); break;
        default:      val[0] = 0; break;
    }
}

// Up to 4 user-selected live measurements across bottom plot strip
static void measureLine() {
    if (!g_have) return;
    if (g_lineOn && g_state == RUNNING && millis() - g_lineMs < 400) return;
    g_lineOn = true;
    g_lineMs = millis();
    memset(g_line.px, 0, sizeof(g_line.px));
    char lbl[8], val[16];
    g_line.setTextWrap(false);
    g_line.setTextColor(1);
    uint8_t slot = 0;
    for (uint8_t i = 0; i < N_MEAS && slot < 4; i++) {
        if (!(g_measMask & (1u << i))) continue;
        fmtMeasItem(i, lbl, val);
        int16_t x = (int16_t)(3 + slot * 74);
        g_line.setCursor(x, 0);
        g_line.print(lbl);
        g_line.setCursor((int16_t)(x + 21), 0);
        g_line.print(val);
        slot++;
    }
}

static void clearPersist() {
#ifndef ZX
    if (g_hasPersRam) memset((void*)PERS_MAP, 0, PW * PH);
#endif
}

static void decayPersist() {
#ifndef ZX
    if (!g_hasPersRam || g_persist == 0 || g_persist == 3) return;
    uint32_t now = millis();
    if (now - g_persDecayMs < 120) return;
    g_persDecayMs = now;
    uint8_t sub = (g_persist == 1) ? 64 : 32;  // 500ms (~4 steps) / 1s (~8 steps)
    for (uint32_t i = 0; i < PW * PH; i++) {
        uint8_t v = PERS_MAP[i];
        PERS_MAP[i] = v > sub ? (uint8_t)(v - sub) : 0;
    }
#endif
}

// --- Real 256-point Radix-2 Hanning FFT (uses upper 224KB SRAM, 0 static RAM) ---
static void computeScopeFft() {
#ifndef ZX
    if (!g_hasPersRam || !g_have || g_len < 64) { g_fftPeakHz = 0; g_fftPeakBin = 0; return; }
    const uint16_t N = 256;
    uint32_t avail = (g_len > g_pos) ? (g_len - g_pos) : g_len;
    uint32_t span = (uint32_t)PW * g_zoom;
    if (span > avail) span = avail;
    if (span < N) span = (avail >= N) ? N : avail;
    float step = (float)span / (float)N;
    float mean = 0.0f;
    for (uint16_t i = 0; i < N; i++) {
        uint32_t idx = g_pos + (uint32_t)(i * step);
        if (idx >= g_len) idx = g_len - 1;
        float v = (float)at(idx);
        FFT_RE[i] = v;
        mean += v;
    }
    mean /= (float)N;
    const float TWO_PI_N = 6.2831853f / (float)(N - 1);
    for (uint16_t i = 0; i < N; i++) {
        float w = 0.5f * (1.0f - cosf(TWO_PI_N * (float)i));
        FFT_RE[i] = (FFT_RE[i] - mean) * w;
        FFT_IM[i] = 0.0f;
    }
    for (uint16_t i = 1, j = 0; i < N; i++) {
        uint16_t bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = FFT_RE[i]; FFT_RE[i] = FFT_RE[j]; FFT_RE[j] = t; }
    }
    for (uint16_t len = 2; len <= N; len <<= 1) {
        float ang = -6.2831853f / (float)len;
        float wr0 = cosf(ang), wi0 = sinf(ang);
        uint16_t half = len >> 1;
        for (uint16_t i = 0; i < N; i += len) {
            float wr = 1.0f, wi = 0.0f;
            for (uint16_t j = 0; j < half; j++) {
                uint16_t u = i + j, v = u + half;
                float xr = FFT_RE[v] * wr - FFT_IM[v] * wi;
                float xi = FFT_RE[v] * wi + FFT_IM[v] * wr;
                FFT_RE[v] = FFT_RE[u] - xr;
                FFT_IM[v] = FFT_IM[u] - xi;
                FFT_RE[u] += xr;
                FFT_IM[u] += xi;
                float nwr = wr * wr0 - wi * wi0;
                wi = wr * wi0 + wi * wr0;
                wr = nwr;
            }
        }
    }
    float effRate = (step > 0.0f) ? ((float)g_rate / step) : (float)g_rate;
    g_fftNyqHz = effRate * 0.5f;
    float bestDb = -120.0f;
    uint16_t bestBin = 1;
    for (uint16_t i = 0; i < 128; i++) {
        float mag = sqrtf(FFT_RE[i] * FFT_RE[i] + FFT_IM[i] * FFT_IM[i]) / 64.0f;
        float db = 20.0f * log10f(mag > 0.001f ? mag : 0.001f);
        if (db < -60.0f) db = -60.0f;
        if (db > 0.0f) db = 0.0f;
        FFT_DB[i] = db;
        if (i >= 1 && db > bestDb) { bestDb = db; bestBin = i; }
    }
    g_fftPeakBin = bestBin;
    g_fftPeakDb = bestDb;
    g_fftPeakHz = (float)bestBin * (effRate / (float)N);
#endif
}

static void fmtHzShort(char* out, uint16_t sz, float hz) {
    uint32_t v = hz > 0.0f ? (uint32_t)(hz + 0.5f) : 0;
    if (v >= 1000000u)      snprintf(out, sz, "%lu.%02luMHz", (unsigned long)(v / 1000000u), (unsigned long)((v / 10000u) % 100u));
    else if (v >= 1000u)    snprintf(out, sz, "%lu.%lukHz", (unsigned long)(v / 1000u), (unsigned long)((v / 100u) % 10u));
    else                    snprintf(out, sz, "%luHz", (unsigned long)v);
}

static void fmtDbShort(char* out, uint16_t sz, float db) {
    int32_t t = (int32_t)(db >= 0.0f ? db * 10.0f + 0.5f : db * 10.0f - 0.5f);
    int32_t a = t < 0 ? -t : t;
    snprintf(out, sz, "%s%ld.%lddB", t < 0 ? "-" : "", (long)(a / 10), (long)(a % 10));
}

static void drawFftPlot(Lcd& tft) {
#ifndef ZX
    using namespace GlassUi;
    static uint16_t col[PH];
    computeScopeFft();
    if (!g_zeroOn) {
        g_zeroOn = true;
        tft.drawRect(PX - 1, PY - 1, PW + 2, PH + 2, CARD_RIM);
        tft.fillRect(0, PY, PX - 1, PH, BG_VOID);
        tft.fillRect(PX + PW + 1, PY, 320 - (PX + PW + 1), PH, BG_VOID);
    }
    const int16_t topY = 16, botY = PH - 16, spanY = botY - topY;
    for (int16_t x = 0; x < PW; x++) {
        bool vGrid = (x == 22 || x == 86 || x == 150 || x == 214 || x == 278);
        int16_t bin = (x >= 22 && x < 278) ? ((x - 22) >> 1) : -1;
        int16_t barTop = botY;
        bool isPk = false;
        if (bin >= 0 && bin < 128 && g_have && g_hasPersRam) {
            float norm = (FFT_DB[bin] + 60.0f) / 60.0f;
            if (norm < 0.0f) norm = 0.0f;
            if (norm > 1.0f) norm = 1.0f;
            barTop = (int16_t)(botY - (int16_t)(norm * (float)(spanY - 2)));
            isPk = (bin == (int16_t)g_fftPeakBin);
        }
        for (int16_t y = 0; y < PH; y++) {
            uint16_t c = BG_VOID;
            if (y < topY) c = 0x0045;
            else if (y == topY || y == botY) c = DIV_LINE;
            else if (y > botY) c = 0x0044;
            else if (vGrid && (y % 4 == 0)) c = TH.line;
            else if (((y - topY) % (spanY / 3)) == 0 && (x % 5 == 0)) c = TH.line;
            if (y >= barTop && y < botY && bin >= 0 && ((x - 22) & 1) == 0) {
                c = isPk ? ACC_AMBER : lerp565(ACC_GREEN, ACC_CYAN, (uint8_t)(botY - y), (uint8_t)spanY);
            }
            col[y] = c;
        }
        tft.pushColumn(PX + x, PY, PH, col);
    }
    tft.setTextSize(1); tft.setTextWrap(false);
    char pkHz[16], pkDb[16], nyq[16], mid[16], hdr[48];
    fmtHzShort(pkHz, sizeof(pkHz), g_fftPeakHz);
    fmtDbShort(pkDb, sizeof(pkDb), g_fftPeakDb);
    fmtHzShort(nyq, sizeof(nyq), g_fftNyqHz);
    fmtHzShort(mid, sizeof(mid), g_fftNyqHz * 0.5f);
    if (g_hasPersRam && g_have) snprintf(hdr, sizeof(hdr), "FFT 256pt Hanning   Peak: %s  %s", pkHz, pkDb);
    else if (!g_hasPersRam) strcpy(hdr, "FFT needs 224KB SRAM");
    else strcpy(hdr, "FFT waiting for capture...");
    tft.setTextColor(ACC_AMBER, 0x0045);
    tft.setCursor(PX + 8, PY + 4);
    tft.print(hdr);
    tft.setTextColor(TXT_SOFT, 0x0044);
    tft.setCursor(PX + 20, PY + botY + 4); tft.print("0Hz");
    tft.setCursor(PX + 132, PY + botY + 4); tft.print(mid);
    tft.setCursor(PX + 236, PY + botY + 4); tft.print(nyq);
    tft.setTextColor(TH.muted, BG_VOID);
    tft.setCursor(PX + 3, PY + topY + 2); tft.print("0");
    tft.setCursor(PX + 3, PY + botY - 8); tft.print("-60");
    tft.setTextWrap(true);
#endif
}

// The plot, framed symmetrically at PX = 10..309, PY = 21..220: crisp dotted
// graticule, ticked center axes, luminous 2-px waveform trace, top trigger-X
// triangle, bottom HUD measurement strip, left 0V & right trigger-level arrows.
static void plot(Lcd& tft) {
    if (g_fftOn) { drawFftPlot(tft); return; }
    using namespace GlassUi;
    static uint16_t col[PH];
    measureLine();
    decayPersist();
    bool usePers = false;
#ifndef ZX
    usePers = g_hasPersRam && g_persist > 0;
#endif
    int16_t ly = yOf(g_level);
    int16_t zy = yOf((uint8_t)(Frontend::zeroCounts() / 16));      // 0 V
    uint16_t axisCol = lerp565(TH.line, ACC_SKY, 1, 3);
    uint16_t trigCol = (!g_auto && g_state == RUNNING && g_have) ? ACC_GREEN : ACC_AMBER;
    int16_t tx = -1;
    if (g_have && g_t >= g_pos && g_t < g_pos + (uint64_t)PW * g_zoom) {
        tx = (int16_t)((g_t - g_pos) / g_zoom);
    }

    if (!g_zeroOn) {
        g_zeroOn = true;
        // Symmetrical sapphire glass plot border
        tft.drawRect(PX - 1, PY - 1, PW + 2, PH + 2, CARD_RIM);
        tft.fillRect(0, PY, PX - 1, PH, BG_VOID);
        tft.fillRect(PX + PW + 1, PY, 320 - (PX + PW + 1), PH, BG_VOID);
    }

    for (int16_t x = 0; x < PW; x++) {
        bool vdiv = (x % DIVX == 0);
        bool xTick = (x % 6 == 0);
        bool isCenterX = (x == PW / 2);
        int16_t slotX = x - 3;
        bool isLblCol = (slotX >= 0 && slotX < 4 * 74 && (slotX % 74) < 20);
        for (int16_t y = 0; y < PH; y++) {
            uint16_t c = BG_VOID;
            if (isCenterX || y == zy) c = axisCol;
            else if (x >= PW / 2 - 2 && x <= PW / 2 + 2 && (y % 5 == 0)) c = axisCol;
            else if (xTick && y >= zy - 2 && y <= zy + 2) c = axisCol;
            else if (vdiv && (y % 5 == 4)) c = TH.line;
            else if (y % DIVY == DIVY - 1 && (x % 5 == 0)) c = TH.line;
#ifndef ZX
            if (usePers) {
                uint8_t p = PERS_MAP[x * PH + y];
                if (p >= 180)      c = lerp565(BG_VOID, TH.trace, 3, 4);
                else if (p >= 100) c = lerp565(BG_VOID, TH.trace, 1, 2);
                else if (p > 0)    c = lerp565(BG_VOID, TH.trace, 1, 4);
            }
#endif
            col[y] = c;
        }
        // Subtle HUD strip at bottom of plot (never collides with grid dots)
        if (g_lineOn) {
            col[MY] = DIV_LINE;
            for (int16_t y = 1; y < 13; y++) {
                bool on = (y >= 3 && y < 11) && ((g_line.px[x] >> (y - 3)) & 1);
                col[MY + y] = on ? (isLblCol ? ACC_SKY : TXT_WHITE) : 0x0044;
            }
        }
        // Luminous waveform trace
        if (g_have) {
            uint64_t k0 = (uint64_t)g_pos + (uint64_t)x * g_zoom;
            if (k0 < g_len) {
                uint64_t k1 = k0 + g_zoom;
                if (k1 >= g_len) k1 = g_len - 1;
                uint8_t lo = 255, hi = 0;
                for (uint64_t k = k0; k <= k1; k++) {
                    uint8_t v = at((uint32_t)k);
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                }
                int16_t ya = yOf(hi), yb = yOf(lo);
                if (yb == ya && yb + 1 < MY) yb++;      // crisp 2-px beam core
                if (!usePers && ya > 0 && col[ya - 1] != DIV_LINE) col[ya - 1] = lerp565(col[ya - 1], TH.trace, 1, 3);
                if (!usePers && yb + 1 < MY) col[yb + 1] = lerp565(col[yb + 1], TH.trace, 1, 3);
                for (int16_t y = ya; y <= yb; y++) {
                    col[y] = TH.trace;
#ifndef ZX
                    if (usePers) PERS_MAP[x * PH + y] = 255;
#endif
                }
            }
        }
        // Top trigger-X inverted pointer triangle
        if (tx >= 0) {
            int16_t dx = x - tx;
            if (dx < 0) dx = -dx;
            if (dx <= 3)
                for (int16_t y = 0; y < 4 - dx; y++) col[y] = trigCol;
        }
        // Subtle right-edge tick at trigger level inside plot
        if (x >= PW - 3 && ly >= 0 && ly < PH) col[ly] = trigCol;
        tft.pushColumn(PX + x, PY, PH, col);
    }

    // Left margin: cyan 0V ground pointer triangle
    int16_t zyCl = zy < 4 ? 4 : (zy > PH - 5 ? PH - 5 : zy);
    if (zyCl != g_zyWas) {
        if (g_zyWas >= 0) tft.fillRect(1, PY + g_zyWas - 4, 8, 9, BG_VOID);
        g_zyWas = zyCl;
        tft.fillTriangle(1, PY + zyCl - 4, 1, PY + zyCl + 4, 8, PY + zyCl, ACC_CYAN);
    }
    // Right margin: emerald/amber trigger-level pointer triangle
    int16_t lyCl = ly < 4 ? 4 : (ly > PH - 5 ? PH - 5 : ly);
    if (lyCl != g_lyWas || trigCol != g_trigColWas) {
        if (g_lyWas >= 0) tft.fillRect(PX + PW + 1, PY + g_lyWas - 4, 8, 9, BG_VOID);
        g_lyWas = lyCl;
        g_trigColWas = trigCol;
        tft.fillTriangle(318, PY + lyCl - 4, 318, PY + lyCl + 4, PX + PW + 1, PY + lyCl, trigCol);
    }
}

static void showStopped() {
    // the trigger a quarter of the way in, at the closest zoom that holds a screen
    g_zoom = 1;
    g_pos = g_t > (uint32_t)TRIG_X ? g_t - TRIG_X : 0;
}

static void draw(Lcd& tft) { bar(tft); plot(tft); footer(tft); }

// --- frequency: TMR2 counting the comparator's edges ----------------------------

static void freqBegin() {
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    TIM2->CR1 = 0;
    TIM2->PSC = 0;
    TIM2->ARR = 0xFFFF;
    TIM2->CCMR1 = 0x01;                                 // CC1S = TI1
    TIM2->CCER  = 0x01;
    TIM2->SMCR  = (5u << 4) | 7u;                       // TI1FP1, external clock 1
    TIM2->EGR   = 1;
    TIM2->CNT   = 0;
    TIM2->CR1   = 1;
    g_fMs = millis();
}

// True when a count has just ended.
static bool freqPoll() {
    uint32_t now = millis();
    if (now - g_fMs < 250) return false;
    uint32_t c = TIM2->CNT;
    TIM2->CNT = 0;
    g_freq = c * 1000u / (now - g_fMs);
    g_fMs = now;
    return true;
}

// --- autoset --------------------------------------------------------------------
// A step per capture: the range until the trace fills the screen without
// clipping, the level to the middle; then, from poll(), the time base for two
// or three periods. The frequency is counted afresh for it: what was counted on
// another range was nothing (no edge reached the level) or a part of it, and
// the time base stayed or came out wrong (found in v0.74). All of it on
// 10 ms/div, which shows the whole of a slow signal: on a few us/div 50 Hz is a
// level that wanders, and the trigger wandered with it. Then the range once
// more on the new time base: at 10 ms/div (3 kS/s) 1 kHz has three samples a
// period, always the same three, and its peaks may be missed (v0.77, 2 of 14).
static void retime();

// Nothing but noise in the capture (or DC with noise on it). On R0, the input
// at rest: 28 levels from end to end with its spikes, 6 without the farthest 2 %
// either side (DST-210, 2026-12-20). The DSO-510 has up to 96 and 20 there, 35
// and 8 on R1, little above (2026-12-21). Narrow pulses reach farther.
static bool onlyNoise() {
    int16_t whole = 40, most = 12;
#if defined(BOARD_510)
    if (Frontend::range() == 0)      { whole = 120; most = 28; }
    else if (Frontend::range() == 1) { whole = 50;  most = 14; }
#else
    if (Frontend::range() == 0)      { whole = 80;  most = 20; }     // 57 from end to end once (2026-12-21)
#endif
    if (g_hi - g_lo >= whole) return false;
    uint16_t n[256] = { 0 };
    uint32_t all = 0, skip, c;
    for (uint32_t k = 8; k < g_len; k++) { n[at(k)]++; all++; }
    skip = all / 50;
    int16_t lo = 0, hi = 255;
    for (c = 0; lo < 255 && (c += n[lo]) <= skip; ) lo++;
    for (c = 0; hi > 0   && (c += n[hi]) <= skip; ) hi--;
    return hi - lo < most;
}

static bool autosetStep() {
    uint8_t r = Frontend::range();
    if ((g_lo <= 2 || g_hi >= 253) && r < Frontend::RANGE_MAX) { Frontend::setRange(r + 1); return true; }
    // The most sensitive range that holds the signal: its farthest point from
    // zero (the middle of the screen) under 110 of the 128 levels either side.
    // Counted from zero, it does for AC (round zero) as for DC (0 to 3.3 V on
    // AC went no finer than R6 with the old rule, a span under 60 levels).
    int32_t z = (Frontend::zeroCounts() + 8) / 16;
    int32_t far = (int32_t)g_hi - z > z - (int32_t)g_lo ? (int32_t)g_hi - z : z - (int32_t)g_lo;
    if (far < 1) far = 1;
    for (uint8_t k = 0; k < r; k++)
        if ((int64_t)far * Frontend::countsPerVoltAt(k) / Frontend::countsPerVolt() < 110) { Frontend::setRange(k); return true; }
    int32_t mid = (g_lo + g_hi) / 2;
    g_autoNone = onlyNoise();
    if (g_autoNone) {
        // No signal: a range to wait for one on, not the finest; the level off
        // the line, or the noise on it would pass for edges ("Trig", 959 Hz).
        if (r < RANGE_REST) {
            mid = z + (mid - z) * (int32_t)Frontend::countsPerVoltAt(RANGE_REST) / (int32_t)Frontend::countsPerVolt();
            Frontend::setRange(RANGE_REST);
        }
        mid = mid < 200 ? mid + 12 : mid - 12;
    }
    setLevel((uint8_t)mid);
    return false;
}

// The time base for 2.5 periods on the 10 divisions: time/div >= 0.25 / f,
// less a tenth (50 Hz may be counted as 48).
static uint8_t tbFor(uint64_t mhz) {
    uint64_t want = 225000000000ull / mhz;               // ns
    for (uint8_t i = 0; i < NTB; i++) if (TDIV_NS[i] >= want) return i;
    return NTB - 1;
}

static void autosetTo(uint8_t tb, uint8_t phase) {
    g_ap = phase;
    g_autoSteps = 6;
    if (tb != g_tb) { g_tb = tb; retime(); }
}

// After a capture. True: the count starts now, one that has just ended is not it.
static bool autosetCaptured() {
    switch (g_ap) {
        case A_RANGE: case A_RANGE2:
            g_autoSteps--;
            if (autosetStep() && g_autoSteps) return false;
            if (g_autoNone) {                           // the time base as it was
                g_freq = g_perMhz = 0;
                autosetTo(g_autoOld, A_OFF);
            } else if (g_ap == A_RANGE) {
                g_autoSpan = (uint8_t)(g_hi - g_lo);
                TIM2->CNT = 0;                          // counted afresh, on this range
                g_fMs = millis();
                g_ap = A_COUNT;
                return true;
            } else g_ap = A_OFF;
            break;
        case A_WALK:
            // from the most the frequency can be, slower, until periods as high
            // as the signal show (a slice of it holds only its noise)
            if (g_rawMhz && (g_hi - g_lo) * 4 >= g_autoSpan * 3) {
                g_trust = g_rawMhz;
                if (g_rawMhz < 999900000u) g_perMhz = g_rawMhz;
                autosetTo(tbFor(g_rawMhz), A_RANGE2);
            }
            else if (g_tb < TB_AUTO) { g_tb++; retime(); }
            else autosetTo(g_tb, A_RANGE2);
            break;
        default: break;
    }
    return false;
}

// The count is in. True: a new time base, to be captured on.
static bool autosetCounted() {
    if (g_ap != A_COUNT) return false;
    if (!g_freq) { autosetTo(g_autoOld, A_OFF); return true; }
    uint8_t tb = tbFor((uint64_t)g_freq * 1000u);
    // so fast that a period has too few samples to be told: the count it is
    autosetTo(tb, rateOf(tb) / 9 < g_freq ? A_RANGE2 : A_WALK);
    return true;
}

// --- the outside ------------------------------------------------------------------

void begin(Lcd& tft) {
#ifndef ZX
    N_SINGLE = (*(volatile uint8_t*)0x1FFFF810u & 1u) ? 24576u : N_MAX;    // EOPB0: 96 kB or 224 kB
#endif
    Acq::pause();
    Acq::onBlock(nullptr);
    NVIC_DisableIRQ(DMA1_Channel7_IRQn);
    Frontend::setCouplingDC(g_dc);

    RCC->APB2ENR |= RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPAEN;
    RCC->APB1ENR |= (1u << 29) | RCC_APB1ENR_TIM7EN;    // DAC, TMR7
    Pins::mode(PIN_A(5), 0x0);                          // DAC2 out, analogue
    REG(0x40007400) |= 1u << 16;                        // EN2, no trigger
    Pins::mode(PIN_A(0), 0x4);                          // the comparator, floating in
    AFIO->EXTICR[0] &= ~0xFu;                           // EXTI0 <- PA0
    EXTI->IMR &= ~1u; EXTI->EMR &= ~1u;
    setEdge();
    attachInterrupt(digitalPinToInterrupt(PA0), onEdge, RISING);
    EXTI->IMR &= ~1u;                                   // armed only once the samples before are in
    EXTI->PR = 1;
    NVIC_SetPriority(EXTI0_IRQn, 0);
    NVIC_SetPriority(TIM7_IRQn, 0);
    NVIC_EnableIRQ(EXTI0_IRQn);
    NVIC_EnableIRQ(TIM7_IRQn);
    freqBegin();
    Link::liveScreen(true);
    g_on = true;

    setLevel(g_level);
    Acq::setSampleRate(rateOf(g_tb));
    NVIC_DisableIRQ(DMA1_Channel7_IRQn);
    g_have = false;
    g_menuOn = false;
    g_mIdx = -1;
#ifndef ZX
    g_hasPersRam = !(*(volatile uint8_t*)0x1FFFF810u & 1u);
    clearPersist();
#endif
    g_trust = 0;
    g_ap = A_OFF;
    resetChromeCache();
    g_perMhz = 0;
    g_lineOn = false;
    g_zoom = 1; g_pos = 0;
    tft.fillScreen(GlassUi::BG_VOID);
    armRun();
    draw(tft);
    Keys::sync();
}

void end() {
    stopConverter();
    EXTI->IMR &= ~1u;
    detachInterrupt(digitalPinToInterrupt(PA0));
    TIM7->CR1 = 0;
    NVIC_DisableIRQ(TIM7_IRQn);
    TIM2->CR1 = 0;
    Link::liveScreen(false);
    g_on = false;
    Frontend::setCouplingDC(true);                      // the Logger and AprecID read DC
    Acq::begin(Acq::sampleRate());                      // its own buffer again
}

static void retime() {                                  // a new time base: the rate (the caller captures again)
    stopConverter();
    Acq::setSampleRate(rateOf(g_tb));
    NVIC_DisableIRQ(DMA1_Channel7_IRQn);
}

// --- Sleek Sapphire Glass Scope Settings Overlay (MODE hold to open/close) ---
static void mCentered(Lcd& tft, int16_t cx, int16_t y, const char* s, uint16_t fg, uint16_t bg) {
    int16_t w = (int16_t)strlen(s) * 6 - 1;
    if (w < 0) w = 0;
    tft.setTextSize(1);
    tft.setTextWrap(false);
    tft.setTextColor(fg, bg);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
    tft.setTextWrap(true);
}

static void drawScopeMenu(Lcd& tft) {
    using namespace GlassUi;
    // Main sapphire glass overlay modal (x=10, y=24, w=300, h=192)
    panel(tft, 10, 24, 300, 192, 7, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);

    // 4 clean single-word tabs (no awkward wraps!)
    static const char* const TABS[4] = { "WAVE", "MEAS", "PERSIST", "FFT" };
    for (uint8_t t = 0; t < 4; t++) {
        int16_t tx = 18 + t * 72;
        bool act = (g_mTab == t);
        bool foc = (g_mIdx == -1 && act);
        panel(tft, tx, 31, 68, 22, 5,
              act ? SEL_TOP : BAR_TOP, act ? SEL_BOT : BAR_BOT,
              foc ? SEL_RIM : (act ? ACC_CYAN : CARD_RIM),
              act ? SEL_SHEEN : CARD_SHEEN, false);
        uint16_t tbg = lerp565(act ? SEL_TOP : BAR_TOP, act ? SEL_BOT : BAR_BOT, 1, 2);
        mCentered(tft, tx + 34, 38, TABS[t], TXT_WHITE, tbg);
        if (act) tft.fillTriangle(tx + 30, 53, tx + 38, 53, tx + 34, 57, ACC_CYAN);
    }

    if (g_mTab == 0) {
        // WAVE tab: Coupling, Probe, Trigger Mode, Edge
        static const char* const RNAME[4] = { "Coupling", "Probe", "Trigger", "Edge" };
        for (uint8_t r = 0; r < 4; r++) {
            int16_t ry = 63 + r * 31;
            bool foc = (g_mIdx == (int8_t)r);
            panel(tft, 18, ry, 284, 25, 5,
                  foc ? SEL_TOP : BAR_TOP, foc ? SEL_BOT : BAR_BOT,
                  foc ? SEL_RIM : DIV_LINE, foc ? SEL_SHEEN : 0, false);
            uint16_t rbg = lerp565(foc ? SEL_TOP : BAR_TOP, foc ? SEL_BOT : BAR_BOT, 1, 2);
            tft.setTextSize(1); tft.setTextWrap(false);
            tft.setTextColor(foc ? TXT_WHITE : TXT_SOFT, rbg);
            tft.setCursor(28, ry + 9);
            tft.print(RNAME[r]);

            const char* opts[3]; uint8_t nopt = 0, cur = 0;
            if (r == 0)      { opts[0] = "AC";   opts[1] = "DC";   nopt = 2; cur = g_dc ? 1 : 0; }
            else if (r == 1) { opts[0] = "1X";   opts[1] = "10X";  opts[2] = "100X"; nopt = 3; cur = g_probe == 100 ? 2 : g_probe == 10 ? 1 : 0; }
            else if (r == 2) { opts[0] = "Auto"; opts[1] = "Norm"; opts[2] = "Sgl";  nopt = 3; cur = g_trigMode; }
            else             { opts[0] = "Rise"; opts[1] = "Fall"; nopt = 2; cur = g_falling ? 1 : 0; }
            int16_t pw = (nopt == 2) ? 74 : 50;
            int16_t sx = 122;
            for (uint8_t o = 0; o < nopt; o++) {
                int16_t px = sx + o * (pw + 8);
                bool sel = (o == cur);
                tft.fillRoundRect(px, ry + 4, pw, 17, 4, sel ? ACC_GREEN : BG_VOID);
                tft.drawRoundRect(px, ry + 4, pw, 17, 4, sel ? TXT_WHITE : CARD_RIM);
                mCentered(tft, px + pw / 2, ry + 9, opts[o], sel ? BG_VOID : TXT_SOFT, sel ? ACC_GREEN : BG_VOID);
            }
            tft.setTextWrap(true);
        }
    } else if (g_mTab == 1) {
        // MEAS tab: 2 x 5 clean toggle pills (up to 4 shown live on plot)
        static const char* const FULL[N_MEAS] = {
            "Freq", "Period", "Duty+", "Wid+", "Wid-",
            "Vpp",  "Vrms",   "Vmax",  "Vmin", "Avg"
        };
        uint8_t activeCnt = 0;
        for (uint8_t i = 0; i < N_MEAS; i++) if (g_measMask & (1u << i)) activeCnt++;
        for (uint8_t i = 0; i < N_MEAS; i++) {
            int16_t col = i / 5, row = i % 5;
            int16_t px = 22 + col * 140, py = 62 + row * 24;
            bool on  = (g_measMask & (1u << i)) != 0;
            bool foc = (g_mIdx == (int8_t)i);
            uint16_t bg = on ? (foc ? SEL_TOP : 0x026B) : (foc ? SEL_BOT : BAR_BOT);
            tft.fillRoundRect(px, py, 134, 20, 4, bg);
            tft.drawRoundRect(px, py, 134, 20, 4, foc ? SEL_RIM : (on ? ACC_GREEN : CARD_RIM));
            tft.fillCircle(px + 11, py + 10, 3, on ? ACC_GREEN : DIV_LINE);
            tft.setTextSize(1); tft.setTextWrap(false);
            tft.setTextColor(TXT_WHITE, bg);
            tft.setCursor(px + 21, py + 6);
            tft.print(FULL[i]);
            tft.setTextColor(on ? ACC_GREEN : TXT_SOFT, bg);
            tft.setCursor(px + 104, py + 6);
            tft.print(on ? "ON" : "off");
            tft.setTextWrap(true);
        }
        char buf[44];
        snprintf(buf, sizeof(buf), "Shown on plot: %u / 4  (OK toggles)", activeCnt);
        mCentered(tft, 160, 185, buf, ACC_SKY, lerp565(CARD_TOP, CARD_BOT, 5, 6));
    } else if (g_mTab == 2) {
        // PERSIST tab: 4 crisp clean pill cards
        static const char* const PLBL[4] = { "OFF  (real-time)", "500 ms  (short trail)", "1 s  (smooth fade)", "INF  (envelope hold)" };
        for (uint8_t p = 0; p < 4; p++) {
            int16_t py = 64 + p * 31;
            bool act = (g_persist == p);
            bool foc = (g_mIdx == (int8_t)p);
            uint16_t top = act ? SEL_TOP : (foc ? 0x022F : BAR_TOP);
            panel(tft, 36, py, 248, 25, 5,
                  top,
                  act ? SEL_BOT : BAR_BOT,
                  foc ? SEL_RIM : (act ? ACC_GREEN : CARD_RIM),
                  act ? SEL_SHEEN : 0, false);
            uint16_t pbg = lerp565(top, act ? SEL_BOT : BAR_BOT, 1, 2);
            mCentered(tft, 160, py + 9, PLBL[p], act ? TXT_WHITE : TXT_SOFT, pbg);
            if (act) tft.fillCircle(50, py + 12, 3, ACC_GREEN);
        }
#ifndef ZX
        if (!g_hasPersRam)
            mCentered(tft, 160, 186, "Needs 224KB SRAM (unavailable)", TH.err, CARD_BOT);
#endif
    } else {
        // FFT tab: toggle live 256-pt Hanning Spectrum Analyzer inside Scope
        static const char* const FLBL[2] = { "OFF  (Time Domain Plot)", "ON   (Live 256-pt FFT)" };
        for (uint8_t f = 0; f < 2; f++) {
            int16_t py = 68 + f * 34;
            bool act = ((g_fftOn ? 1 : 0) == f);
            bool foc = (g_mIdx == (int8_t)f);
            uint16_t top = act ? SEL_TOP : (foc ? 0x022F : BAR_TOP);
            panel(tft, 36, py, 248, 26, 5, top, act ? SEL_BOT : BAR_BOT,
                  foc ? SEL_RIM : (act ? ACC_GREEN : CARD_RIM), act ? SEL_SHEEN : 0, false);
            uint16_t fbg = lerp565(top, act ? SEL_BOT : BAR_BOT, 1, 2);
            mCentered(tft, 160, py + 9, FLBL[f], act ? TXT_WHITE : TXT_SOFT, fbg);
            if (act) tft.fillCircle(50, py + 13, 3, ACC_GREEN);
        }
        panel(tft, 36, 140, 248, 46, 5, BAR_TOP, BAR_BOT, DIV_LINE, 0, false);
        char pk[16], pdb[16], info[44];
        fmtHzShort(pk, sizeof(pk), g_fftPeakHz);
        fmtDbShort(pdb, sizeof(pdb), g_fftPeakDb);
        if (g_hasPersRam) snprintf(info, sizeof(info), "Peak: %s  (%s)", pk, pdb);
        else strcpy(info, "Needs 224KB SRAM");
        mCentered(tft, 160, 150, info, ACC_AMBER, BAR_TOP);
        mCentered(tft, 160, 168, "Window: Hanning  |  Upper SRAM", TXT_SOFT, BAR_BOT);
    }

    // Compact footer hint inside modal
    tft.drawFastHLine(20, 198, 280, DIV_LINE);
    mCentered(tft, 160, 204, "U/D nav | L/R edit | OK set | Hold MODE exit", TXT_SOFT, CARD_BOT);
}

static void toggleMeas(uint8_t idx) {
    uint16_t bit = (uint16_t)(1u << idx);
    if (g_measMask & bit) {
        g_measMask &= (uint16_t)~bit;
    } else {
        uint8_t cnt = 0;
        for (uint8_t i = 0; i < N_MEAS; i++) if (g_measMask & (1u << i)) cnt++;
        if (cnt >= 4) {
            // Drop oldest lowest-index bit so max 4 fit crisply
            for (uint8_t i = 0; i < N_MEAS; i++) if (g_measMask & (1u << i)) { g_measMask &= (uint16_t)~(1u << i); break; }
        }
        g_measMask |= bit;
    }
    g_lineOn = false;
}

static void handleScopeMenu(Lcd& tft, uint8_t ok, uint8_t mode) {
    bool chg = false;
    if (mode == Keys::LONG) {
        g_menuOn = false;
        resetChromeCache();
        g_lineOn = false;
        tft.fillScreen(GlassUi::BG_VOID);
        if (g_trigMode == 2 && g_state != STOPPED) armSingle();
        else if (g_state == RUNNING) armRun();
        draw(tft);
        return;
    }
    if (g_mIdx == -1) {
        if (Keys::hit(Keys::LEFT))  { g_mTab = (uint8_t)((g_mTab + 3) % 4); chg = true; }
        if (Keys::hit(Keys::RIGHT)) { g_mTab = (uint8_t)((g_mTab + 1) % 4); chg = true; }
        if (Keys::hit(Keys::DOWN) || ok == Keys::SHORT) { g_mIdx = 0; chg = true; }
    } else if (g_mTab == 0) {
        if (Keys::hit(Keys::UP))   { g_mIdx = g_mIdx > 0 ? (int8_t)(g_mIdx - 1) : -1; chg = true; }
        if (Keys::hit(Keys::DOWN)) { if (g_mIdx < 3) { g_mIdx++; chg = true; } }
        int8_t d = Keys::hit(Keys::RIGHT) ? 1 : Keys::hit(Keys::LEFT) ? -1 : (ok == Keys::SHORT ? 1 : 0);
        if (d) {
            if (g_mIdx == 0) { g_dc = !g_dc; Frontend::setCouplingDC(g_dc); clearPersist(); }
            else if (g_mIdx == 1) {
                uint8_t pi = (g_probe == 100 ? 2 : g_probe == 10 ? 1 : 0);
                pi = (uint8_t)((pi + 3 + d) % 3);
                g_probe = (pi == 0 ? 1 : pi == 1 ? 10 : 100);
                g_lineOn = false;
            } else if (g_mIdx == 2) {
                g_trigMode = (uint8_t)((g_trigMode + 3 + d) % 3);
            } else if (g_mIdx == 3) {
                g_falling = !g_falling; setEdge();
            }
            chg = true;
        }
    } else if (g_mTab == 1) {
        if (Keys::hit(Keys::UP)) {
            if (g_mIdx == 0 || g_mIdx == 5) g_mIdx = -1;
            else g_mIdx--;
            chg = true;
        }
        if (Keys::hit(Keys::DOWN))  { if ((g_mIdx % 5) < 4) { g_mIdx++; chg = true; } }
        if (Keys::hit(Keys::LEFT))  { if (g_mIdx >= 5) { g_mIdx -= 5; chg = true; } }
        if (Keys::hit(Keys::RIGHT)) { if (g_mIdx < 5)  { g_mIdx += 5; chg = true; } }
        if (ok == Keys::SHORT) { toggleMeas((uint8_t)g_mIdx); chg = true; }
    } else if (g_mTab == 2) {
        if (Keys::hit(Keys::UP))   { g_mIdx = g_mIdx > 0 ? (int8_t)(g_mIdx - 1) : -1; chg = true; }
        if (Keys::hit(Keys::DOWN)) { if (g_mIdx < 3) { g_mIdx++; chg = true; } }
        int8_t d = Keys::hit(Keys::RIGHT) ? 1 : Keys::hit(Keys::LEFT) ? -1 : 0;
        if (ok == Keys::SHORT || d) {
            uint8_t np = ok == Keys::SHORT ? (uint8_t)g_mIdx : (uint8_t)((g_persist + 4 + d) % 4);
            if (np != g_persist) { g_persist = np; clearPersist(); g_persDecayMs = millis(); }
            chg = true;
        }
    } else {
        if (Keys::hit(Keys::UP))   { g_mIdx = g_mIdx > 0 ? 0 : -1; chg = true; }
        if (Keys::hit(Keys::DOWN)) { if (g_mIdx < 1) { g_mIdx = 1; chg = true; } }
        int8_t d = Keys::hit(Keys::RIGHT) ? 1 : Keys::hit(Keys::LEFT) ? -1 : 0;
        if (ok == Keys::SHORT || d) {
            bool want = ok == Keys::SHORT ? (g_mIdx == 1) : !g_fftOn;
            g_fftOn = g_hasPersRam && want;
            g_zeroOn = false;
            chg = true;
        }
    }
    if (chg) drawScopeMenu(tft);
}

void poll(Lcd& tft, uint8_t ok, uint8_t mode) {
    if (g_menuOn) {
        handleScopeMenu(tft, ok, mode);
        return;
    }
    if (mode == Keys::LONG) {
        g_menuOn = true;
        g_mIdx = -1;
        stopConverter();
        EXTI->IMR &= ~1u;
        drawScopeMenu(tft);
        return;
    }
    bool counted = freqPoll();
    bool redraw = g_forceRedraw;
    if (g_forceClear) {
        g_forceClear = false;
        tft.fillScreen(GlassUi::BG_VOID);
        redraw = true;
    }
    g_forceRedraw = false;
    bool rearm = false;                 // after the drawing: the next capture writes over this one

    if (g_state != STOPPED) {
        if (!g_armed && (int32_t)(micros() - g_armUs) >= 0) {
            setEdge();
            EXTI->PR = 1;
            EXTI->IMR |= 1u;
            g_armed = true;
        }
        if (g_done) {
            take(true);
            if (g_state == SINGLE) { g_state = STOPPED; showStopped(); offer(); }
            else {
                g_pos = g_t > (uint32_t)TRIG_X ? g_t - TRIG_X : 0;
                if (g_hi > g_lo + 8) setLevel((uint8_t)((g_lo + g_hi) / 2));   // the level follows the signal
            }
            redraw = true;
            if (autosetCaptured()) counted = false;
            rearm = g_state == RUNNING;
        } else if (g_state == RUNNING && g_trigMode == 0 && g_armed && !g_trig) {
            // Auto mode: no edge -> free-run picture after timeout (Norm waits for real edge!)
            uint32_t wait = 150 + (uint32_t)((uint64_t)g_n * 1000u / Acq::sampleRate());
            if (millis() - g_armMs > wait) {
                EXTI->IMR &= ~1u;
                stopConverter();
                take(false);
                g_pos = g_t > (uint32_t)TRIG_X ? g_t - TRIG_X : 0;
                redraw = true;
                if (g_hi > g_lo + 8) setLevel((uint8_t)((g_lo + g_hi) / 2));   // the level follows the signal
                if (autosetCaptured()) counted = false;
                rearm = true;
            }
        }
    }

    // keys
    if (g_state == STOPPED) {
        int32_t step = (int32_t)DIVX * (int32_t)g_zoom;
        if (Keys::hit(Keys::LEFT))  { g_pos = g_pos > (uint32_t)step ? g_pos - step : 0; redraw = true; }
        if (Keys::hit(Keys::RIGHT)) {
            uint32_t last = g_len > (uint32_t)PW * g_zoom ? g_len - (uint32_t)PW * g_zoom : 0;
            g_pos = g_pos + step < last ? g_pos + step : last;
            redraw = true;
        }
        bool zin = Keys::hit(Keys::UP), zout = Keys::hit(Keys::DOWN);
        if (zin || zout) {
            static const uint16_t Z[] = { 1, 2, 5, 10, 20, 50, 100, 200, 500 };
            bool in = zin;
            uint8_t i = 0;
            while (i + 1 < sizeof(Z) / sizeof(Z[0]) && Z[i] < g_zoom) i++;
            uint32_t mid = g_pos + (uint32_t)PW * g_zoom / 2;
            if (in && i > 0) i--;
            else if (!in && i + 1 < sizeof(Z) / sizeof(Z[0]) && (uint32_t)PW * Z[i] < g_len) i++;
            g_zoom = Z[i];
            uint32_t half = (uint32_t)PW * g_zoom / 2;
            g_pos = mid > half ? mid - half : 0;
            uint32_t last = g_len > (uint32_t)PW * g_zoom ? g_len - (uint32_t)PW * g_zoom : 0;
            if (g_pos > last) g_pos = last;
            redraw = true;
        }
        if (Keys::hit(Keys::RUN)) { g_zoom = 1; g_state = RUNNING; rearm = true; redraw = true; }
        if (ok == Keys::SHORT) { g_zoom = 1; armSingle(); redraw = true; }
        Keys::press(Keys::AUTO);
    } else {
        if (counted && g_state == RUNNING && autosetCounted()) { rearm = true; redraw = true; }
        if (Keys::hit(Keys::LEFT)  && g_tb > 0)       { g_tb--; clearPersist(); retime(); rearm = true; redraw = true; }
        if (Keys::hit(Keys::RIGHT) && g_tb + 1 < NTB) { g_tb++; clearPersist(); retime(); rearm = true; redraw = true; }
        uint8_t r = Frontend::range();
        if (Keys::hit(Keys::UP)   && r > 0)                    { stopConverter(); Frontend::setRange(r - 1); clearPersist(); rearm = true; redraw = true; }
        if (Keys::hit(Keys::DOWN) && r < Frontend::RANGE_MAX)  { stopConverter(); Frontend::setRange(r + 1); clearPersist(); rearm = true; redraw = true; }
        if (Keys::hit(Keys::RUN)) {
            // the capture under way: with its trigger if that came (the samples
            // after it are a moment at most), else the latest samples as they are
            EXTI->IMR &= ~1u;
            uint32_t t0 = millis();
            while (g_trig && !g_done && millis() - t0 < 200) { }
            stopConverter();
            TIM7->CR1 &= ~TIM_CR1_CEN;
            take(g_done);
            g_state = STOPPED;
            showStopped();
            offer();
            rearm = false;
            redraw = true;
        }
        if (ok == Keys::SHORT) { armSingle(); redraw = true; }
        uint8_t a = Keys::press(Keys::AUTO);
        if (a == Keys::SHORT) {
            if (g_ap == A_OFF) g_autoOld = g_tb;
            g_ap = A_RANGE; g_autoSteps = 12; g_autoNone = false; g_trust = 0;
            g_tb = TB_AUTO;
            retime();
            g_state = RUNNING; rearm = true;
        }
        if (a == Keys::LONG)  { g_falling = !g_falling; stopConverter(); rearm = true; redraw = true; }
        // POWER, short: AC or DC. With AC a signal of 0..3.3 V sits round zero and
        // fits a range four times as fine (R5, +-2.5 V) as DC lets it (R7).
        if (Keys::hit(Keys::RELEARN)) {
            g_dc = !g_dc;
            stopConverter();
            Frontend::setCouplingDC(g_dc);
            rearm = true; redraw = true;
        }
    }

    static uint32_t barMs;
    if (redraw) { draw(tft); barMs = millis(); }
    else if (millis() - barMs > 500) { bar(tft); barMs = millis(); }   // the frequency, the state
    if (rearm && g_state == RUNNING) { sendLive(); armRun(); }
}

}  // namespace Scope
