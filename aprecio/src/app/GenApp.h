// Dedicated Signal Generator UI app for DST-210 (DAC1 / PA4).
#ifndef GENAPP_H
#define GENAPP_H

#include "Lcd.h"

namespace GenApp {
    void enter(Lcd& tft);
    bool poll(Lcd& tft);   // false: back to menu
}

#endif
