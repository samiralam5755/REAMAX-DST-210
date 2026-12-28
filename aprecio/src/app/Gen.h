// Variable Signal Generator on DAC1 (PA4, DMA2 ch3, TIM5).
// Supports 11 modes: Off, Sine, Square, Triangle, Sawtooth, Rev-Saw, Pulse,
// Noise, Staircase, ECG, and TTL 9600 8N1 test line.

#ifndef GEN_H
#define GEN_H

#include <stdint.h>

namespace Gen {

enum Wave : uint8_t {
    W_OFF = 0,
    W_SINE,
    W_SQUARE,
    W_TRI,
    W_SAW,
    W_REVSAW,
    W_PULSE,
    W_NOISE,
    W_STAIR,
    W_ECG,
    W_TTL,
    NWAVE
};

struct State {
    uint8_t  wave;      // Wave enum
    uint32_t freqHz;    // 1 .. 50000 Hz (ignored for W_OFF / W_TTL)
    uint8_t  ampPct;    // 10 .. 100 %
    uint8_t  offPct;    // 0 .. 100 % DC center offset
    uint8_t  dutyPct;   // 5 .. 95 % (Square / Pulse)
};

void apply();                               // apply Config::genOut preset (at boot / Settings)
void set(const State& s);                   // apply custom live generator settings
void setWave(uint8_t w);
void setFreq(uint32_t hz);
void setAmp(uint8_t pct);
void setOffset(uint8_t pct);
void setDuty(uint8_t pct);
const State& state();
const char* waveName(uint8_t w);
void sendStatus();                          // emit {"t":"gen",...} over Link

}
#endif
