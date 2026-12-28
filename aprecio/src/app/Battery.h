#pragma once
#include <stdint.h>

// Battery monitor on PC3 (ADC1 ch 13) through divider by two, compensated with
// AT32F403A internal 1.20 V reference. On DST-210 (BOARD_210), PE2 (CHRG#,
// active-LOW) and PE3 (STDBY#/FULL#, active-LOW) report charger state (proven
// from FNIRSI V0.1.0 at 0x080094CA and 0x0801FBB2).
namespace Battery {
void     poll();            // called from loop(); reads voltage once a second
uint16_t mv();              // cell voltage in mV; 0 until first reading
uint16_t vddaMv();          // supply voltage from internal reference
int8_t   percent();         // 0..100, -1 without a reading
bool     charging();        // true when charger is actively charging (PE2 LOW, debounced)
bool     chargeFull();      // true when USB connected & charge complete (PE3 LOW, PE2 HIGH)
bool     usbConnected();    // charging() || chargeFull()
bool     lowWarn();         // <= WARN_MV (3.55V) held 3s while on battery
bool     low();             // < LOW_MV (3.30V) held 15s while on battery -> auto shutdown
}
