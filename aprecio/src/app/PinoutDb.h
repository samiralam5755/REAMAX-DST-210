// Auto-generated offline component pinout database (stored in Flash .rodata, 0 B RAM).
#ifndef PINOUT_DB_H
#define PINOUT_DB_H

#include <stdint.h>

namespace PinoutDb {

enum Category : uint8_t {
    CAT_IC = 0,
    CAT_SEMI,
    CAT_ESP_CHIP,
    CAT_ESP_BOARD,
    CAT_AVR,
    CAT_ARDUINO,
    NCAT
};

enum Package : uint8_t {
    PKG_DIP = 0,
    PKG_TO220,
    PKG_TO92,
    PKG_SOT23,
    PKG_TO3,
    PKG_TO126,
    PKG_MODULE,
    PKG_BOARD,
    PKG_QFN,
    PKG_SIP
};

enum Symbol : uint8_t {
    SYM_NONE = 0,
    SYM_NMOS,
    SYM_PMOS,
    SYM_NPN,
    SYM_PNP,
    SYM_TRIAC,
    SYM_SCR,
    SYM_REG,
    SYM_TL431
};

struct Entry {
    uint8_t  cat;
    uint8_t  pkg;
    uint8_t  sym;
    uint8_t  pinCnt;
    uint16_t pinStart;
    const char* name;
    const char* desc;
    const char* spec;
};

extern const char* const CAT_NAME[NCAT];
uint16_t count();
uint16_t catCount(uint8_t cat);
uint16_t catItemIndex(uint8_t cat, uint16_t localIdx);
const Entry& entry(uint16_t idx);
const char* pinName(const Entry& e, uint8_t pinIdx);

}  // namespace PinoutDb

#endif
