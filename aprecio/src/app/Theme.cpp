#include "Theme.h"
#include <string.h>

namespace Theme {

// Default REAMAX Cyber-Precision Palette (matches REAMAX logo: obsidian + electric cyan + crisp white + emerald)
static const uint16_t DEF[16] = {
    0x0842, // bg      #070B12
    0xF7BF, // text    #F2F7FF
    0xAE1B, // text2   #A9C0DA
    0x63D2, // muted   #637B96
    0x1968, // line    #1E2E44
    0x08C5, // bar     #0F1A2B
    0xEF9F, // barText #EAF4FF
    0x069F, // barHi   #00D2FF
    0x1147, // sel     #10293F
    0x069F, // selText #00D2FF
    0x069F, // trace   #00D2FF
    0xFD84, // mark    #FFB020
    0x2731, // ok      #22E58A
    0x15CE, // ok2     #17B872
    0xFAD7, // err     #FF5A6E
    0x0842, // menuBg  #070B12
};

ColorTheme LIST[1] = {
    { "REAMAX", 0x0842, 0xF7BF, 0xAE1B, 0x63D2, 0x1968, 0x08C5, 0xEF9F, 0x069F,
      0x1147, 0x069F, 0x069F, 0xFD84, 0x2731, 0x15CE, 0xFAD7, 0x0842 }
};

uint8_t idx = 0;
uint8_t rev = 1;

uint8_t count() { return 1; }

void resetDefault() {
    strncpy(LIST[0].name, "REAMAX", sizeof(LIST[0].name));
    loadWords(DEF);
}

void packWords(uint16_t out[16]) {
    const ColorTheme& t = LIST[0];
    out[0] = t.bg; out[1] = t.text; out[2] = t.text2; out[3] = t.muted;
    out[4] = t.line; out[5] = t.bar; out[6] = t.barText; out[7] = t.barHi;
    out[8] = t.sel; out[9] = t.selText; out[10] = t.trace; out[11] = t.mark;
    out[12] = t.ok; out[13] = t.ok2; out[14] = t.err; out[15] = t.menuBg;
}

void loadWords(const uint16_t in[16]) {
    ColorTheme& t = LIST[0];
    t.bg = in[0]; t.text = in[1]; t.text2 = in[2]; t.muted = in[3];
    t.line = in[4]; t.bar = in[5]; t.barText = in[6]; t.barHi = in[7];
    t.sel = in[8]; t.selText = in[9]; t.trace = in[10]; t.mark = in[11];
    t.ok = in[12]; t.ok2 = in[13]; t.err = in[14]; t.menuBg = in[15];
    rev++;
}

}  // namespace Theme
