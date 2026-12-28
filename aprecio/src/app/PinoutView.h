// Sapphire Glass offline pinout browser + procedural 2D package/board renderer
// with MODE-hold part search and RUN pin-function reference table.
#ifndef PINOUT_VIEW_H
#define PINOUT_VIEW_H

#include <stdint.h>
#include "Lcd.h"

namespace PinoutView {
    void enter(Lcd& tft);
    // modePress: Keys::NONE, Keys::SHORT, or Keys::LONG (opens search!)
    // Returns false when user presses OK-hold or MODE-short at root to return to Apps Hub.
    bool poll(Lcd& tft, uint8_t ok, uint8_t modePress);
}

#endif
