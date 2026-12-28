#include <Arduino.h>
#include "Config.h"
#include "Theme.h"
#include "Export.h"
#include "Acquire.h"

namespace Config {

static const uint16_t BLOCK[NBLOCK] = { 0, 64, 256, 1024 };
static const uint8_t     AUTOOFF_MIN[NAUTOOFF]  = { 0, 5, 10, 30 };
static const char* const AUTOOFF_NAME[NAUTOOFF] = { "off", "5 min", "10 min", "30 min" };
static const char* const START_NAME[]           = { "Wire ID", "Menu", "Demo", "Logger", "DMM" };
static const char* const CAL_NAME[NCAL]         = { "1 kHz", "TTL 9600", "off" };
static const char* const GEN_NAME[NGEN]         = { "off", "sine 1 kHz", "square 1 kHz", "triangle 1 kHz", "sine 50 Hz", "TTL 9600 8N1" };

uint8_t format     = Export::DUMP;
uint8_t block      = 0;
uint8_t autoOff    = 2;
uint8_t startup    = START_MENU;
#ifdef DEMO_SIGNAL
bool    demo       = true;
#else
bool    demo       = false;
#endif
bool    handsOff   = true;
uint8_t calOut     = CAL_1K;
uint8_t genOut     = GEN_OFF;
bool    wifi       = true;     // default ON for REAMAX-DST-210 Wi-Fi portal!
bool    beepOn     = true;     // continuity buzzer ON by default
uint8_t brightness = 80;       // 20..100 %

uint16_t blockSizeAt(uint8_t i) { return i < NBLOCK ? BLOCK[i] : 0; }
uint16_t blockSize() { return blockSizeAt(block); }

uint32_t autoOffMs() { return autoOff < NAUTOOFF ? AUTOOFF_MIN[autoOff] * 60000ul : 0; }
const char* autoOffName(uint8_t i) { return i < NAUTOOFF ? AUTOOFF_NAME[i] : "?"; }
const char* startupName(uint8_t i) { return i < NSTART ? START_NAME[i] : "?"; }
const char* calOutName(uint8_t i) { return i < NCAL ? CAL_NAME[i] : "?"; }
const char* genOutName(uint8_t i) { return i < NGEN ? GEN_NAME[i] : "?"; }

static const uint32_t PAGE  = 0x080FF800u;
static const uint32_t MAGIC = 0x32584D52u;     // "RMX2" (12 words: magic, a, b, c, 8x theme words, sum)

// Record layout (12 x uint32_t = 48 bytes at 0x080FF800):
//   [0] MAGIC ("RMX2")
//   [1] a: idx | format<<8 | block<<16 | autoOff<<24
//   [2] b: handsOff | startup<<8 | calOut<<16 | ((wifi?1:0) | (genOut<<1))<<24
//   [3] c: (beepOn?1:0) | brightness<<8
//   [4..11] 16 x uint16_t custom REAMAX theme RGB565 colors
//   [12] ~(sum)
static void pack(uint32_t rec[13]) {
    uint16_t th[16];
    Theme::packWords(th);
    rec[0] = MAGIC;
    rec[1] = (uint32_t)Theme::idx | (uint32_t)format << 8 | (uint32_t)block << 16 | (uint32_t)autoOff << 24;
    rec[2] = (uint32_t)(handsOff ? 1 : 0) | (uint32_t)startup << 8 | (uint32_t)calOut << 16
           | (uint32_t)((wifi ? 1 : 0) | (genOut << 1)) << 24;
    rec[3] = (uint32_t)(beepOn ? 1 : 0) | (uint32_t)brightness << 8;
    for (uint8_t i = 0; i < 8; i++) rec[4 + i] = (uint32_t)th[2 * i] | ((uint32_t)th[2 * i + 1] << 16);
    uint32_t s = 0;
    for (uint8_t i = 0; i < 12; i++) s = s * 3u + rec[i];
    rec[12] = ~s;
}

#ifndef RAM_RUN
#define F_UNLOCK2 (*(volatile uint32_t*)0x40022044u)
#define F_STS2    (*(volatile uint32_t*)0x4002204Cu)
#define F_CTRL2   (*(volatile uint32_t*)0x40022050u)
#define F_ADDR2   (*(volatile uint32_t*)0x40022054u)
#define STS_OBF   0x01u
#define STS_ERR   0x14u
#define STS_ODF   0x20u
#define CTRL_FPRGM  0x01u
#define CTRL_SECERS 0x02u
#define CTRL_ERSTR  0x40u
#define CTRL_OPLK   0x80u

T232_RAM __attribute__((noinline)) static bool waitDone() {
    uint32_t n = 0;
    while (F_STS2 & STS_OBF) {
        IWDG->KR = 0xAAAA;
        if (++n > 50000000u) return false;
    }
    uint32_t s = F_STS2;
    F_STS2 = STS_ERR | STS_ODF;
    return !(s & STS_ERR);
}

T232_RAM __attribute__((noinline)) static bool writePage(const uint32_t rec[13]) {
    bool ok = true;
    if (F_CTRL2 & CTRL_OPLK) { F_UNLOCK2 = 0x45670123u; F_UNLOCK2 = 0xCDEF89ABu; }
    if (F_CTRL2 & CTRL_OPLK) return false;
    F_STS2 = STS_ERR | STS_ODF;
    F_CTRL2 = CTRL_SECERS;
    F_ADDR2 = PAGE;
    F_CTRL2 = CTRL_SECERS | CTRL_ERSTR;
    ok = waitDone();
    F_CTRL2 = 0;
    for (uint8_t i = 0; ok && i < 13; i++) {
        F_CTRL2 = CTRL_FPRGM;
        ((volatile uint32_t*)PAGE)[i] = rec[i];
        ok = waitDone();
        F_CTRL2 = 0;
    }
    F_CTRL2 = CTRL_OPLK;
    return ok;
}
#endif

void load() {
#ifndef RAM_RUN
    const volatile uint32_t* p = (const volatile uint32_t*)PAGE;
    if (p[0] == MAGIC) {
        uint32_t s = 0;
        for (uint8_t i = 0; i < 12; i++) s = s * 3u + p[i];
        if (p[12] == ~s) {
            uint32_t a = p[1], b = p[2], c = p[3];
            uint8_t fm = (a >> 8) & 0xFF, bl = (a >> 16) & 0xFF, ao = a >> 24;
            uint8_t ho = b & 0xFF, st = (b >> 8) & 0xFF, co = (b >> 16) & 0xFF;
            if (fm < Export::NFMT) format = fm;
            if (bl < NBLOCK)       block = bl;
            if (ao < NAUTOOFF)     autoOff = ao;
            handsOff = ho != 0;
            if (st < NSTART)       startup = st;
            if (co < NCAL)         calOut = co;
            wifi = (b & (1u << 24)) != 0;
            uint8_t go = (uint8_t)(b >> 25);
            if (go < NGEN)         genOut = go;
            beepOn = (c & 1u) != 0;
            uint8_t br = (uint8_t)((c >> 8) & 0xFF);
            if (br >= 20 && br <= 100) brightness = br;
            uint16_t th[16];
            for (uint8_t i = 0; i < 8; i++) {
                th[2 * i]     = (uint16_t)(p[4 + i] & 0xFFFFu);
                th[2 * i + 1] = (uint16_t)(p[4 + i] >> 16);
            }
            Theme::loadWords(th);
        }
    }
#endif
#ifndef DEMO_SIGNAL
    demo = startup == START_DEMO;
#endif
}

bool save() {
#ifdef RAM_RUN
    return true;
#else
    uint32_t rec[13];
    pack(rec);
    const volatile uint32_t* p = (const volatile uint32_t*)PAGE;
    bool same = true;
    for (uint8_t i = 0; i < 13; i++) if (p[i] != rec[i]) { same = false; break; }
    if (same) return true;
    __disable_irq();
    bool ok = writePage(rec);
    __enable_irq();
    for (uint8_t i = 0; i < 13; i++) if (p[i] != rec[i]) ok = false;
    return ok;
#endif
}

}  // namespace Config
