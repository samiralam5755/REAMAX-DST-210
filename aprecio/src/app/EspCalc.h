// Pure-integer (zero newlib-nano %f!) procedural electronics calculators for REAMAX ESP Lab.
#ifndef ESP_CALC_H
#define ESP_CALC_H

#include "Lcd.h"

namespace EspCalc {

enum Tool : uint8_t {
    C_RES = 0,      // 4/5-Band Resistor Color -> Value
    C_IND,          // 4/5-Band Inductor Color -> Value
    C_VAL2COL,      // Resistance Value -> Color Bands + E24
    C_SMD,          // SMD Resistor Code (3-dig, 4-dig, R, full EIA-96)
    C_CAP,          // Capacitor Code -> pF / nF / uF
    C_INDCODE,      // Inductor Code -> nH / uH / mH
    C_SERPAR,       // Resistors in Series & Parallel
    C_OHM,          // Ohm's Law (V, I, R, P)
    C_VDROP,        // Voltage Drop (Wire AWG 10..30 + Divider)
    C_BATT,         // Battery Discharge Calculator + 3D Battery Graphic
    NTOOL
};

void enter(Lcd& tft, Tool tool);
// Returns false when user presses OK-hold or MODE to return to ESP Lab Hub.
bool poll(Lcd& tft, uint8_t ok, bool modeHit);

}  // namespace EspCalc

#endif
