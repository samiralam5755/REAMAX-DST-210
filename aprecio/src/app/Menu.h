// REAMAX-210 Modern Start Menu, Boot Splash & About Screen.
#ifndef MENU_H
#define MENU_H

#include "Lcd.h"
#include <stdint.h>
#include "Build.h"

namespace Menu {

#ifdef NO_USB_SENDER
enum : int8_t {
    ITEM_INSP,
    ITEM_TESTER,
    ITEM_LOCK,
#ifdef SCOPE_VIEW
    ITEM_SCOPE,
#endif
    ITEM_LOG,
#ifdef DMM_APP
    ITEM_DMM,
#endif
#ifdef GEN_APP
    ITEM_GEN,
#endif
    ITEM_ESPLAB,
    ITEM_SET,
    ITEM_GAME = -1,
#ifndef SCOPE_VIEW
    ITEM_SCOPE = -1,
#endif
#ifndef DMM_APP
    ITEM_DMM = -1,
#endif
#ifndef GEN_APP
    ITEM_GEN = -1,
#endif
};
#else
const int8_t ITEM_TESTER = 0;
const int8_t ITEM_INSP   = 1;
const int8_t ITEM_TTL    = 2;
const int8_t ITEM_SET    = 3;
const int8_t ITEM_LOG    = -1;
const int8_t ITEM_SCOPE  = -1;
const int8_t ITEM_DMM    = -1;
const int8_t ITEM_GEN    = -1;
const int8_t ITEM_ESPLAB = -1;
const int8_t ITEM_GAME   = -1;
const int8_t ITEM_LOCK   = -1;
#endif

extern int8_t image;

void   draw(Lcd& tft);
int8_t poll(Lcd& tft);
void   about(Lcd& tft);
void   bootSplash(Lcd& tft);
void   bootProgress(Lcd& tft, uint8_t pct);

}
#endif
