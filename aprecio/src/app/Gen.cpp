#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <utility>
#include "Gen.h"
#include "Config.h"
#include "Pins.h"
#include "Link.h"
#include "Version.h"

namespace Gen {

static const uint8_t  N  = 100;         // values per period, as FNIRSI
static const uint16_t LO = 124;         // about 0.1 V of 3.3 V
static const uint16_t HI = 3723;        // about 3.0 V of 3.3 V
static uint16_t g_tab[N];

static const char* const WAVE_NAMES[NWAVE] = {
    "Off", "Sine", "Square", "Triangle", "Sawtooth",
    "Rev-Saw", "Pulse", "Noise", "Staircase", "ECG", "TTL 9600"
};

static State g_st = { W_OFF, 1000, 100, 50, 50 };

// TTL test line (GEN_TTL): 9600 8N1 message sent straight from flash
static constexpr char     MSG[]     = FW_NAME " 9600 8N1\r\n";
static constexpr uint16_t MSG_BITS  = (sizeof(MSG) - 1) * 10;
static constexpr uint16_t LINE_BITS = MSG_BITS + 288;
static constexpr uint32_t LINE_BAUD = 9600;
struct Line { uint8_t v[LINE_BITS]; };
static constexpr uint8_t lineAt(uint16_t i) {
    return (i >= MSG_BITS || i % 10 == 9 || (i % 10 && ((uint8_t)MSG[i / 10] >> (i % 10 - 1) & 1))) ? 232 : 0;
}
template <size_t... I> static constexpr Line lineOf(std::index_sequence<I...>) { return {{ lineAt(I)... }}; }
static constexpr Line LINE = lineOf(std::make_index_sequence<LINE_BITS>{});

// Compact synthetic ECG cycle (20 key points linearly interpolated to N=100)
static const uint8_t ECG_KP[20] = {
    120, 120, 128, 138, 124, 120, 100, 245, 70, 120,
    122, 135, 162, 152, 128, 120, 120, 120, 120, 120
};

static uint32_t timer5Clock() {
    uint32_t ppre1 = (RCC->CFGR >> 8) & 0x7u;
    uint32_t pclk1 = (ppre1 & 0x4u) ? SystemCoreClock >> ((ppre1 & 0x3u) + 1u) : SystemCoreClock;
    return (ppre1 & 0x4u) ? pclk1 * 2u : pclk1;
}

static uint16_t clampDac(int32_t v) {
    if (v < (int32_t)LO) return LO;
    if (v > (int32_t)HI) return HI;
    return (uint16_t)v;
}

static void fillTable(const State& s) {
    uint32_t rng = 0x13579BDFu;
    float amp = (float)s.ampPct / 100.0f;
    float off = (float)s.offPct / 100.0f;
    float duty = (float)s.dutyPct / 100.0f;
    for (uint8_t i = 0; i < N; i++) {
        float x = (float)i / N;
        float y = 0.5f;                 // normalized 0.0 .. 1.0
        switch (s.wave) {
            case W_SINE:   y = 0.5f + 0.5f * sinf(6.2831853f * x); break;
            case W_SQUARE: y = x < duty ? 1.0f : 0.0f; break;
            case W_TRI:    y = x < 0.5f ? (2.0f * x) : (2.0f - 2.0f * x); break;
            case W_SAW:    y = x; break;
            case W_REVSAW: y = 1.0f - x; break;
            case W_PULSE:  y = x < (duty < 0.25f ? duty : 0.15f) ? 1.0f : 0.0f; break;
            case W_NOISE:
                rng = rng * 1664525u + 1013904223u;
                y = (float)((rng >> 20) & 0xFFF) / 4095.0f;
                break;
            case W_STAIR:  y = (float)(i * 8 / N) / 7.0f; break;
            case W_ECG: {
                float p = x * 20.0f;
                uint8_t idx = (uint8_t)p;
                float frac = p - idx;
                uint8_t a = ECG_KP[idx % 20], b = ECG_KP[(idx + 1) % 20];
                y = ((float)a + ((float)b - (float)a) * frac) / 255.0f;
                break;
            }
            default: y = 0.5f; break;
        }
        float centered = (y - 0.5f) * amp + off;
        if (centered < 0.0f) centered = 0.0f;
        if (centered > 1.0f) centered = 1.0f;
        g_tab[i] = clampDac((int32_t)(LO + centered * (HI - LO) + 0.5f));
    }
}

static void stopHw() {
    RCC->APB1ENR |= RCC_APB1ENR_DACEN | RCC_APB1ENR_TIM5EN;
    RCC->AHBENR  |= RCC_AHBENR_DMA2EN;
    TIM5->CR1 = 0;
    DMA2_Channel3->CCR = 0;
    DAC->CR &= 0xFFFF0000u;             // DAC1 off; DAC2 (scope trigger threshold) untouched
}

static void programHw(const State& s) {
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;
    stopHw();
    if (s.wave == W_OFF || s.wave >= NWAVE) {
        Pins::output(PIN_A(4), false);  // hold low so output doesn't float up to ~3 V
        return;
    }
    bool line = (s.wave == W_TTL);
    if (!line) fillTable(s);
    Pins::mode(PIN_A(4), 0x0);          // analog: DAC1 output

    DMA2_Channel3->CPAR  = line ? (uint32_t)&DAC->DHR8R1 : (uint32_t)&DAC->DHR12R1;
    DMA2_Channel3->CMAR  = line ? (uint32_t)LINE.v : (uint32_t)g_tab;
    DMA2_Channel3->CNDTR = line ? LINE_BITS : N;
    DMA2_Channel3->CCR   = (line ? 0 : DMA_CCR_MSIZE_0) | DMA_CCR_PSIZE_0 | DMA_CCR_MINC | DMA_CCR_CIRC
                         | DMA_CCR_DIR | DMA_CCR_EN;

    if (line) DAC->DHR8R1 = 232;
    else      DAC->DHR12R1 = g_tab[0];
    DAC->CR = (DAC->CR & 0xFFFF0000u) | DAC_CR_DMAEN1 | (3u << 3) | DAC_CR_TEN1 | DAC_CR_EN1;

    uint32_t tclk = timer5Clock();
    uint32_t rate = line ? LINE_BAUD : (s.freqHz * N);
    if (rate < 100u) rate = 100u;
    uint32_t psc = 0;
    uint32_t div = (tclk + rate / 2u) / rate;
    while (div > 65536u && psc < 65535u) { psc++; div = (tclk / (psc + 1u) + rate / 2u) / rate; }
    if (div < 2u) div = 2u;
    TIM5->PSC = (uint16_t)psc;
    TIM5->ARR = (uint16_t)(div - 1u);
    TIM5->CR2 = TIM_CR2_MMS_1;
    TIM5->EGR = TIM_EGR_UG;
    TIM5->SR  = 0;
    TIM5->CR1 = TIM_CR1_CEN;
}

static void sanitize(State& s) {
    if (s.wave >= NWAVE) s.wave = W_OFF;
    if (s.freqHz < 1u) s.freqHz = 1u;
    if (s.freqHz > 50000u) s.freqHz = 50000u;
    if (s.ampPct < 10u) s.ampPct = 10u;
    if (s.ampPct > 100u) s.ampPct = 100u;
    if (s.offPct > 100u) s.offPct = 100u;
    if (s.dutyPct < 5u) s.dutyPct = 5u;
    if (s.dutyPct > 95u) s.dutyPct = 95u;
}

void apply() {
    uint8_t w = Config::genOut;
    g_st.ampPct = 100; g_st.offPct = 50; g_st.dutyPct = 50;
    switch (w) {
        case Config::GEN_SINE:   g_st.wave = W_SINE;   g_st.freqHz = 1000; break;
        case Config::GEN_SQUARE: g_st.wave = W_SQUARE; g_st.freqHz = 1000; break;
        case Config::GEN_TRI:    g_st.wave = W_TRI;    g_st.freqHz = 1000; break;
        case Config::GEN_SINE50: g_st.wave = W_SINE;   g_st.freqHz = 50;   break;
        case Config::GEN_TTL:    g_st.wave = W_TTL;    g_st.freqHz = 9600; break;
        default:                 g_st.wave = W_OFF;    g_st.freqHz = 1000; break;
    }
    programHw(g_st);
    sendStatus();
}

void set(const State& s) {
    g_st = s;
    sanitize(g_st);
    programHw(g_st);
    sendStatus();
}

void setWave(uint8_t w)    { State s = g_st; s.wave = w; set(s); }
void setFreq(uint32_t hz)  { State s = g_st; s.freqHz = hz; set(s); }
void setAmp(uint8_t pct)   { State s = g_st; s.ampPct = pct; set(s); }
void setOffset(uint8_t p)  { State s = g_st; s.offPct = p; set(s); }
void setDuty(uint8_t pct)  { State s = g_st; s.dutyPct = pct; set(s); }
const State& state()       { return g_st; }
const char* waveName(uint8_t w) { return w < NWAVE ? WAVE_NAMES[w] : "?"; }

void sendStatus() {
    char b[128];
    snprintf(b, sizeof(b),
             "{\"t\":\"gen\",\"wave\":%u,\"name\":\"%s\",\"hz\":%lu,\"amp\":%u,\"off\":%u,\"duty\":%u}",
             g_st.wave, waveName(g_st.wave), (unsigned long)g_st.freqHz,
             g_st.ampPct, g_st.offPct, g_st.dutyPct);
    Link::send(b);
}

}  // namespace Gen
