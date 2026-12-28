// REAMAX single modern customizable theme (editable live from Web Portal & saved in flash).
#ifndef THEME_H
#define THEME_H

#include <stdint.h>

struct ColorTheme {
    char     name[16];
    uint16_t bg;
    uint16_t text;
    uint16_t text2;
    uint16_t muted;
    uint16_t line;
    uint16_t bar;
    uint16_t barText;
    uint16_t barHi;
    uint16_t sel;
    uint16_t selText;
    uint16_t trace;
    uint16_t mark;
    uint16_t ok;
    uint16_t ok2;
    uint16_t err;
    uint16_t menuBg;
};

namespace Theme {

const int16_t BAR_H = 18;
const int16_t BAR_TEXT_Y = 5;

extern ColorTheme LIST[1];
extern uint8_t idx;
extern uint8_t rev;      // bumped whenever colors change so Link resends theme JSON

uint8_t count();
void resetDefault();
void packWords(uint16_t out[16]);
void loadWords(const uint16_t in[16]);

}

#define TH (Theme::LIST[0])

#endif
