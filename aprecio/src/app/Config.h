// REAMAX-210 persistent settings stored in last 2 kB flash page (0x080FF800).
#ifndef CONFIG_H
#define CONFIG_H

#include "Build.h"
#include <stdint.h>

namespace Config {

extern uint8_t format;          // Export::RAW or DUMP
extern uint8_t block;
extern uint8_t autoOff;         // 0=off, 1=5min, 2=10min, 3=30min

// Startup screen (Game removed cleanly!)
enum { START_INSP, START_MENU, START_DEMO, START_LOG, START_DMM };
#ifdef DMM_APP
const uint8_t NSTART = START_DMM + 1;
#else
const uint8_t NSTART = START_DMM;
#endif
extern uint8_t startup;
const char* startupName(uint8_t i);

extern bool demo;
extern bool handsOff;

enum { CAL_1K, CAL_TTL, CAL_OFF, NCAL };
extern uint8_t calOut;
const char* calOutName(uint8_t i);

enum { GEN_OFF, GEN_SINE, GEN_SQUARE, GEN_TRI, GEN_SINE50, GEN_TTL, NGEN };
extern uint8_t genOut;
const char* genOutName(uint8_t i);

const uint8_t NBLOCK = 4;
const uint8_t NAUTOOFF = 4;
uint32_t autoOffMs();
const char* autoOffName(uint8_t i);
uint16_t blockSize();
uint16_t blockSizeAt(uint8_t i);

void load();
bool save();

extern bool    wifi;            // ESP32-C3 radio on/off (persisted!)
extern bool    beepOn;          // continuity buzzer enabled (default true)
extern uint8_t brightness;      // LCD backlight 20..100 % (default 80)

}
#endif
