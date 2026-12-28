#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include "EspCalc.h"
#include "GlassUi.h"
#include "Keys.h"
#include "Theme.h"

namespace EspCalc {

using namespace GlassUi;

static Tool g_tool = C_RES;
static bool g_dirty = true;
static uint8_t g_idx = 0;

// ---- Shared resistor/inductor color tables (in Flash .rodata) ----
static const char* const CNAME[12] = { "Black","Brown","Red","Orange","Yellow","Green","Blue","Violet","Grey","White","Gold","Silver" };
static const uint16_t CRGB565[12] = {
    0x1082, rgb565(139,69,19), rgb565(225,32,32), rgb565(255,128,0),
    rgb565(255,225,0), rgb565(30,185,65), rgb565(30,115,245), rgb565(155,60,220),
    rgb565(140,150,160), rgb565(245,248,255), rgb565(218,175,45), rgb565(192,198,210),
};
static const char* const RMULT_TXT[12] = { "x1","x10","x100","x1k","x10k","x100k","x1M","x10M","x100M","x1G","x0.1","x0.01" };
// Inductor multiplier in nanohenries? Store as uH scaled x100 (so Silver=1 -> 0.01uH, Gold=10 -> 0.1uH, Black=100 -> 1uH)
static const uint64_t MULT_X100[12] = {
    100ull, 1000ull, 10000ull, 100000ull, 1000000ull, 10000000ull,
    100000000ull, 1000000000ull, 10000000000ull, 100000000000ull, 10ull, 1ull
};
static const uint8_t TOL_CID[8]  = { 1, 2, 5, 6, 7, 8, 10, 11 };
static const uint16_t TOL_X100[8] = { 100, 200, 50, 25, 10, 5, 500, 1000 }; // % * 100
static const char* const TOL_TXT[8] = { "+/-1%","+/-2%","+/-0.5%","+/-0.25%","+/-0.1%","+/-0.05%","+/-5%","+/-10%" };

// E24 standard values (x10)
static const uint16_t E24_X10[24] = { 100,110,120,130,150,160,180,200,220,240,270,300,330,360,390,430,470,510,560,620,680,750,820,910 };

// EIA-96 1% SMD resistor 2-digit codes (01..96)
static const uint16_t EIA96[96] = {
    100,102,105,107,110,113,115,118,121,124,127,130,133,137,140,143,
    147,150,154,158,162,165,169,174,178,182,187,191,196,200,205,210,
    215,221,226,232,237,243,249,255,261,267,274,280,287,294,301,309,
    316,324,332,340,348,357,365,374,383,392,402,412,422,432,442,453,
    464,475,487,499,511,523,536,549,562,576,590,604,619,634,649,665,
    681,698,715,732,750,768,787,806,825,845,866,887,909,931,953,976
};

// Pure-integer fixed-point formatter: prints val = scaled / 100 with unit prefix!
// (Zero newlib-nano %f — guaranteed to print on AT32F403A!)
static void fmtScaled(char* out, size_t sz, uint64_t valX100, const char* u0, const char* u3, const char* u6, const char* u9) {
    uint64_t w;
    uint32_t f2;
    const char* u;
    if (valX100 >= 100000000000ull) {       // >= 1e9
        w = valX100 / 100000000000ull;
        f2 = (uint32_t)((valX100 / 1000000000ull) % 100ull);
        u = u9;
    } else if (valX100 >= 100000000ull) {   // >= 1e6
        w = valX100 / 100000000ull;
        f2 = (uint32_t)((valX100 / 1000000ull) % 100ull);
        u = u6;
    } else if (valX100 >= 100000ull) {      // >= 1e3
        w = valX100 / 100000ull;
        f2 = (uint32_t)((valX100 / 1000ull) % 100ull);
        u = u3;
    } else {
        w = valX100 / 100ull;
        f2 = (uint32_t)(valX100 % 100ull);
        u = u0;
    }
    if (w >= 100) snprintf(out, sz, "%lu.%lu %s", (unsigned long)w, (unsigned long)(f2 / 10), u);
    else          snprintf(out, sz, "%lu.%02lu %s", (unsigned long)w, (unsigned long)f2, u);
}

static void fmtOhmsX100(char* out, size_t sz, uint64_t x100) { fmtScaled(out, sz, x100, "Ohm", "kOhm", "MOhm", "GOhm"); }
static void fmtUhX100(char* out, size_t sz, uint64_t uHx100) {
    if (uHx100 < 100ull) snprintf(out, sz, "%lu nH", (unsigned long)(uHx100 * 10ull));
    else fmtScaled(out, sz, uHx100, "uH", "mH", "H", "kH");
}

static void fmtIntDec(char* out, size_t sz, uint64_t val, uint8_t dec, const char* unit) {
    uint64_t div = 1;
    for (uint8_t i = 0; i < dec; i++) div *= 10;
    uint64_t w = val / div;
    uint32_t f = (uint32_t)(val % div);
    if (dec == 0)      snprintf(out, sz, "%lu%s", (unsigned long)w, unit);
    else if (dec == 1) snprintf(out, sz, "%lu.%lu%s", (unsigned long)w, (unsigned long)f, unit);
    else if (dec == 2) snprintf(out, sz, "%lu.%02lu%s", (unsigned long)w, (unsigned long)f, unit);
    else               snprintf(out, sz, "%lu.%03lu%s", (unsigned long)w, (unsigned long)f, unit);
}

static void txtCenter(Lcd& tft, int16_t cx, int16_t y, const char* s, uint16_t fg, uint16_t bg, uint8_t sz = 1) {
    (void)bg;
    int16_t w = (int16_t)strlen(s) * 6 * sz - sz;
    if (w < 0) w = 0;
    tft.setTextSize(sz); tft.setTextWrap(false);
    tft.setTextColor(fg);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
    tft.setTextWrap(true);
}

static void drawHeader(Lcd& tft, const char* tag, const char* pill, uint16_t col) {
    panel(tft, 4, 2, 312, 22, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    tft.fillRoundRect(10, 8, 7, 9, 2, col);
    tft.setTextSize(1); tft.setTextWrap(false);
    tft.setTextColor(col); tft.setCursor(21, 9); tft.print("REAMAX");
    tft.setTextColor(CARD_RIM); tft.setCursor(60, 9); tft.print("|");
    tft.setTextColor(TXT_WHITE); tft.setCursor(69, 9); tft.print(tag);
    if (pill && pill[0]) {
        int16_t pw = (int16_t)strlen(pill) * 6 + 10;
        int16_t px = 310 - pw;
        tft.fillRoundRect(px, 5, pw, 16, 4, BG_VOID);
        tft.drawRoundRect(px, 5, pw, 16, 4, col);
        txtCenter(tft, px + pw / 2, 9, pill, col, BG_VOID, 1);
    }
    tft.setTextWrap(true);
}

static void drawFoot(Lcd& tft, const char* s) {
    panel(tft, 4, 214, 312, 23, 5, BAR_TOP, BAR_BOT, CARD_RIM, CARD_SHEEN, false);
    txtCenter(tft, 160, 222, s, TXT_SOFT, lerp565(BAR_TOP, BAR_BOT, 1, 2), 1);
}

static void drawBand(Lcd& tft, int16_t bx, int16_t by, int16_t bw, int16_t bh, uint8_t cid, bool active) {
    uint16_t c = CRGB565[cid];
    tft.fillRect(bx, by, bw, bh, c);
    uint16_t hi = (cid == 10) ? rgb565(255,232,130) : (cid == 11) ? rgb565(240,244,250) : lerp565(c, 0xFFFF, 1, 3);
    tft.fillRect(bx, by + 10, bw, 8, hi);
    tft.fillRect(bx, by + bh - 10, bw, 10, lerp565(c, 0x0000, 1, 3));
    if (cid == 0 || cid == 9) tft.drawRect(bx, by, bw, bh, CARD_RIM);
    if (active) {
        int16_t cx = bx + bw / 2;
        tft.fillTriangle(cx - 7, by - 10, cx + 7, by - 10, cx, by - 2, ACC_CYAN);
        tft.fillTriangle(cx - 7, by + bh + 10, cx + 7, by + bh + 10, cx, by + bh + 2, ACC_CYAN);
        tft.drawRect(bx - 1, by - 1, bw + 2, bh + 2, TXT_WHITE);
    }
}

static void drawAxialBody(Lcd& tft, bool is5, bool isInd, const uint8_t* cids, int8_t actIdx) {
    const int16_t bx = 46, by = 98, bw = 228, bh = 54;
    tft.fillRect(10, by + 22, 38, 10, rgb565(165,175,190));
    tft.fillRect(10, by + 24, 38, 3, TXT_WHITE);
    tft.fillRect(10, by + 29, 38, 3, rgb565(90,100,115));
    tft.fillRect(bx + bw - 2, by + 22, 38, 10, rgb565(165,175,190));
    tft.fillRect(bx + bw - 2, by + 24, 38, 3, TXT_WHITE);
    tft.fillRect(bx + bw - 2, by + 29, 38, 3, rgb565(90,100,115));

    uint16_t bTop, bMid, bBot, rim;
    if (isInd) {
        bTop = is5 ? rgb565(30,155,115) : rgb565(45,190,130);
        bMid = is5 ? rgb565(65,215,165) : rgb565(95,235,175);
        bBot = is5 ? rgb565(12,72,56)   : rgb565(18,95,68);
        rim  = ACC_GREEN;
    } else {
        bTop = is5 ? rgb565(45,130,215) : rgb565(228,194,140);
        bMid = is5 ? rgb565(75,175,250) : rgb565(248,224,182);
        bBot = is5 ? rgb565(18,60,125)  : rgb565(150,118,72);
        rim  = is5 ? SEL_RIM : ACC_AMBER;
    }
    for (int16_t i = 0; i < bh; i++) {
        int16_t ins = cornerInset(i, bh, 12);
        uint16_t c = (i < 16) ? lerp565(bTop, bMid, (uint8_t)i, 15) : lerp565(bMid, bBot, (uint8_t)(i - 16), (uint8_t)(bh - 17));
        tft.drawFastHLine(bx + ins, by + i, bw - 2 * ins, c);
    }
    tft.drawRoundRect(bx, by, bw, bh, 12, rim);
    if (is5) {
        static const int16_t X5[5] = { 70, 102, 134, 166, 226 };
        for (uint8_t i = 0; i < 5; i++) drawBand(tft, X5[i], by + 1, 20, bh - 2, cids[i], actIdx == (int8_t)i);
    } else {
        static const int16_t X4[4] = { 74, 114, 154, 224 };
        for (uint8_t i = 0; i < 4; i++) drawBand(tft, X4[i], by + 1, 24, bh - 2, cids[i], actIdx == (int8_t)i);
    }
}

// ---- Tool state (compact, <100 B total static RAM!) ----
static bool    g_c5Band = false;
static uint8_t g_rDig[3] = { 4, 7, 0 };
static uint8_t g_rMult = 2, g_rTol = 6;       // 4.70 kOhm +/-5%
static uint8_t g_iDig[3] = { 4, 7, 0 };
static uint8_t g_iMult = 1, g_iTol = 6;       // 470 uH +/-5%
static uint8_t g_vDig[3] = { 4, 7, 0 };       // Value->Color
static uint8_t g_vDec = 2;                    // 0=x0.1,1=x1,2=x10,3=x100,4=x1k,5=x10k,6=x100k,7=x1M
static uint8_t g_vTol = 6;

// SMD Resistor state (0=3-digit, 1=4-digit, 2=R-dec, 3=EIA-96)
static uint8_t g_smdMode = 0, g_smdPkg = 2;   // 0805 default
static uint8_t g_smdA = 4, g_smdB = 7, g_smdC = 2, g_smdD = 0, g_smdEia = 0, g_smdMult = 2; // 01C=10k

// Cap Code state (e.g. 104K = 100 nF +/-10%)
static uint8_t g_capA = 1, g_capB = 0, g_capC = 4, g_capTol = 1; // 0:J5%,1:K10%,2:M20%,3:Z+80/-20%

// Inductor Code state (0=3-digit, 1=R-dec)
static uint8_t g_icMode = 0, g_icA = 1, g_icB = 0, g_icC = 1; // 101 = 100 uH

// Series/Parallel state
static bool     g_spPar = false, g_spUseR3 = false;
static uint16_t g_spR[3] = { 1000, 1000, 2200 };  // in unit steps (1..999)
static uint8_t  g_spU[3] = { 0, 0, 0 };           // 0=Ohm, 1=kOhm, 2=MOhm

// Ohm's Law state (0:I+R->V,P | 1:V+R->I,P | 2:V+I->R,P | 3:P+R->V,I)
static uint8_t  g_ohmMode = 1;
static uint32_t g_ohmV = 5000, g_ohmI = 100, g_ohmR = 100, g_ohmP = 1000; // mV, mA, Ohm, mW

// Voltage Drop state (wire or divider)
static bool     g_vdDiv = false;
static uint8_t  g_vdAwgIdx = 5;     // AWG 20 default
static uint16_t g_vdV = 120, g_vdI = 20, g_vdLen = 5; // V*10, A*10, meters
static uint16_t g_dvVin = 120, g_dvR1 = 100, g_dvR2 = 100; // V*10, R1*100(or k), R2

// Battery Discharge state
static uint16_t g_bMah = 2600, g_bMa = 500;
static uint8_t  g_bChem = 0, g_bVoltIdx = 3; // Li-Ion 85%, 3.7V
static bool     g_battCurveFull = false;

// Draw a string at sz=2 or sz=3 centered, with a glowing highlight pill behind the active character!
static void drawCodeHighlight(Lcd& tft, int16_t cx, int16_t y, const char* code, int8_t actChar, uint8_t sz, uint16_t fg, uint16_t hiBg, uint16_t hiRim) {
    int16_t len = (int16_t)strlen(code);
    int16_t step = 6 * sz;
    int16_t gw = 5 * sz;
    int16_t x0 = cx - (len * step - sz) / 2;
    tft.setTextSize(sz); tft.setTextWrap(false);
    for (int16_t i = 0; i < len; i++) {
        int16_t gx = x0 + i * step;
        if (i == actChar) {
            tft.fillRoundRect(gx - 3, y - 4, gw + 6, 7 * sz + 8, 4, hiBg);
            tft.drawRoundRect(gx - 3, y - 4, gw + 6, 7 * sz + 8, 4, hiRim);
            tft.setTextColor(TXT_WHITE);
        } else {
            tft.setTextColor(fg);
        }
        tft.setCursor(gx, y);
        tft.print(code[i]);
    }
    tft.setTextWrap(true);
}

// ==============================================================================
// 1 & 2. 4/5-BAND RESISTOR & INDUCTOR COLOR CODE CALCULATORS (PURE INTEGER!)
// ==============================================================================
static void drawColorCalc(Lcd& tft, bool isInd) {
    tft.fillScreen(BG_VOID);
    drawHeader(tft, isInd ? "INDUCTOR" : "RESISTOR", g_c5Band ? "5-BAND" : "4-BAND",
               isInd ? ACC_GREEN : (g_c5Band ? ACC_CYAN : ACC_AMBER));

    const uint8_t* dig = isInd ? g_iDig : g_rDig;
    uint8_t mIdx = isInd ? g_iMult : g_rMult;
    uint8_t tIdx = isInd ? g_iTol : g_rTol;

    uint64_t sig = g_c5Band ? (uint64_t)(dig[0] * 100 + dig[1] * 10 + dig[2])
                            : (uint64_t)(dig[0] * 10 + dig[1]);
    uint64_t valX100 = sig * MULT_X100[mIdx];
    uint16_t tolX100 = TOL_X100[tIdx];
    uint64_t delta = (valX100 * tolX100) / 10000ull;
    uint64_t lo = valX100 > delta ? (valX100 - delta) : 0;
    uint64_t hi = valX100 + delta;

    panel(tft, 8, 28, 304, 52, 7, CARD_TOP, CARD_BOT, isInd ? ACC_GREEN : SEL_RIM, CARD_SHEEN, false);
    char vStr[22], fullStr[38], rLo[18], rHi[18], rngStr[46];
    if (isInd) fmtUhX100(vStr, sizeof(vStr), valX100);
    else       fmtOhmsX100(vStr, sizeof(vStr), valX100);
    snprintf(fullStr, sizeof(fullStr), "%s %s", vStr, TOL_TXT[tIdx]);
    txtCenter(tft, 160, 37, fullStr, TXT_WHITE, CARD_TOP, 2);

    if (isInd) { fmtUhX100(rLo, sizeof(rLo), lo); fmtUhX100(rHi, sizeof(rHi), hi); }
    else       { fmtOhmsX100(rLo, sizeof(rLo), lo); fmtOhmsX100(rHi, sizeof(rHi), hi); }
    snprintf(rngStr, sizeof(rngStr), "Range: %s to %s", rLo, rHi);
    txtCenter(tft, 160, 62, rngStr, isInd ? ACC_GREEN : ACC_CYAN, CARD_BOT, 1);

    uint8_t cids[5];
    if (g_c5Band) { cids[0]=dig[0]; cids[1]=dig[1]; cids[2]=dig[2]; cids[3]=mIdx; cids[4]=TOL_CID[tIdx]; }
    else          { cids[0]=dig[0]; cids[1]=dig[1]; cids[2]=mIdx;   cids[3]=TOL_CID[tIdx]; cids[4]=0; }
    drawAxialBody(tft, g_c5Band, isInd, cids, (int8_t)g_idx);

    panel(tft, 8, 170, 304, 38, 6, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);
    uint8_t dc = g_c5Band ? 3 : 2;
    uint8_t curCid = g_idx < dc ? dig[g_idx] : (g_idx == dc ? mIdx : TOL_CID[tIdx]);
    char role[22], mean[20];
    if (g_idx < dc)       { snprintf(role, sizeof(role), "Band %u (Digit %u)", g_idx + 1, g_idx + 1); snprintf(mean, sizeof(mean), "Value: %u", dig[g_idx]); }
    else if (g_idx == dc) { snprintf(role, sizeof(role), "Band %u (Mult)", g_idx + 1); strcpy(mean, RMULT_TXT[mIdx]); if (isInd) strcat(mean, " uH"); }
    else                  { snprintf(role, sizeof(role), "Band %u (Tol)", g_idx + 1); strcpy(mean, TOL_TXT[tIdx]); }

    tft.fillRoundRect(18, 178, 22, 22, 4, CRGB565[curCid]);
    tft.drawRoundRect(18, 178, 22, 22, 4, TXT_WHITE);
    tft.setTextSize(1);
    tft.setTextColor(ACC_CYAN); tft.setCursor(48, 178); tft.print(role);
    tft.setTextColor(TXT_WHITE); tft.setCursor(48, 192); tft.print(CNAME[curCid]);
    tft.print("  |  "); tft.setTextColor(ACC_AMBER); tft.print(mean);
    drawFoot(tft, "L/R band | U/D color | AUTO 4/5B | Hold OK");
}

// ==============================================================================
// 3. VALUE -> COLOR CODE + NEAREST E24
// ==============================================================================
static void drawVal2Col(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "VAL -> COLOR", g_c5Band ? "5-BAND" : "4-BAND", ACC_CYAN);

    uint64_t sig = g_c5Band ? (uint64_t)(g_vDig[0]*100 + g_vDig[1]*10 + g_vDig[2])
                            : (uint64_t)(g_vDig[0]*10 + g_vDig[1]);
    static const uint64_t DEC_X100[8] = { 10ull, 100ull, 1000ull, 10000ull, 100000ull, 1000000ull, 10000000ull, 100000000ull };
    static const uint8_t DEC_CID[8]   = { 10, 0, 1, 2, 3, 4, 5, 6 }; // Gold..Blue
    uint64_t valX100 = sig * DEC_X100[g_vDec];

    // Nearest E24 match (integer comparison!)
    uint16_t norm = g_c5Band ? (uint16_t)(sig) : (uint16_t)(sig * 10);
    if (norm < 100) norm = 100;
    uint16_t bestE = E24_X10[0];
    int32_t bestDiff = 99999;
    for (uint8_t i = 0; i < 24; i++) {
        int32_t d = (int32_t)E24_X10[i] - (int32_t)norm;
        if (d < 0) d = -d;
        if (d < bestDiff) { bestDiff = d; bestE = E24_X10[i]; }
    }
    uint64_t e24X100 = (uint64_t)(g_c5Band ? bestE : bestE / 10) * DEC_X100[g_vDec];
    uint32_t errX10 = norm ? (uint32_t)((uint64_t)bestDiff * 1000ull / norm) : 0;

    panel(tft, 8, 28, 304, 52, 7, CARD_TOP, CARD_BOT, SEL_RIM, CARD_SHEEN, false);
    char vStr[24], eStr[24], sub[48];
    fmtOhmsX100(vStr, sizeof(vStr), valX100);
    txtCenter(tft, 160, 36, vStr, TXT_WHITE, CARD_TOP, 2);
    fmtOhmsX100(eStr, sizeof(eStr), e24X100);
    snprintf(sub, sizeof(sub), "Nearest E24: %s (%lu.%lu%% diff)", eStr, (unsigned long)(errX10 / 10), (unsigned long)(errX10 % 10));
    txtCenter(tft, 160, 62, sub, ACC_GREEN, CARD_BOT, 1);

    uint8_t cids[5];
    if (g_c5Band) { cids[0]=g_vDig[0]; cids[1]=g_vDig[1]; cids[2]=g_vDig[2]; cids[3]=DEC_CID[g_vDec]; cids[4]=TOL_CID[g_vTol]; }
    else          { cids[0]=g_vDig[0]; cids[1]=g_vDig[1]; cids[2]=DEC_CID[g_vDec]; cids[3]=TOL_CID[g_vTol]; cids[4]=0; }
    drawAxialBody(tft, g_c5Band, false, cids, (int8_t)g_idx);

    // Strip showing color names in order
    panel(tft, 8, 170, 304, 38, 6, CARD_TOP, CARD_BOT, CARD_RIM, CARD_SHEEN, false);
    uint8_t nb = g_c5Band ? 5 : 4;
    int16_t sx = 14, sw = (292 / nb) - 4;
    for (uint8_t i = 0; i < nb; i++) {
        bool act = (i == g_idx);
        tft.fillRoundRect(sx, 177, sw, 24, 4, act ? SEL_BOT : BG_VOID);
        tft.drawRoundRect(sx, 177, sw, 24, 4, act ? ACC_CYAN : DIV_LINE);
        tft.fillRect(sx + 4, 181, 8, 16, CRGB565[cids[i]]);
        tft.setTextSize(1); tft.setTextWrap(false);
        tft.setTextColor(act ? TXT_WHITE : TXT_SOFT);
        char s4[6]; strncpy(s4, CNAME[cids[i]], 4); s4[4] = 0;
        tft.setCursor(sx + 15, 185); tft.print(s4);
        sx += sw + 4;
    }
    tft.setTextWrap(true);
    drawFoot(tft, "L/R slot | U/D value | AUTO 4/5B | Hold OK");
}

// ==============================================================================
// 4. SMD RESISTOR CODE DECODER (3-dig, 4-dig, R-dec, full EIA-96)
// ==============================================================================
static void drawSmd(Lcd& tft) {
    static const char* const MODE_NM[4] = { "3-DIGIT", "4-DIGIT", "R-POINT", "EIA-96" };
    static const char* const PKG_NM[5]  = { "0402 1/16W", "0603 1/10W", "0805 1/8W", "1206 1/4W", "2512 1W" };
    static const char EIA_MUL_CH[8] = { 'Z', 'Y', 'X', 'A', 'B', 'C', 'D', 'E' };
    // Value in Ohms * 1000 = EIA96[idx] * scale / div
    // Z=0.001, Y=0.01, X=0.1, A=1, B=10, C=100, D=1000, E=10000
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "SMD CODE", MODE_NM[g_smdMode], ACC_AMBER);

    char code[8];
    uint64_t valX100 = 0;
    if (g_smdMode == 0) {
        snprintf(code, sizeof(code), "%u%u%u", g_smdA, g_smdB, g_smdC);
        uint64_t m = 100ull;
        for (uint8_t i = 0; i < g_smdC && i < 8; i++) m *= 10ull;
        valX100 = (uint64_t)(g_smdA * 10 + g_smdB) * m;
    } else if (g_smdMode == 1) {
        snprintf(code, sizeof(code), "%u%u%u%u", g_smdA, g_smdB, g_smdC, g_smdD);
        uint64_t m = 100ull;
        for (uint8_t i = 0; i < g_smdD && i < 6; i++) m *= 10ull;
        valX100 = (uint64_t)(g_smdA * 100 + g_smdB * 10 + g_smdC) * m;
    } else if (g_smdMode == 2) {
        snprintf(code, sizeof(code), "%uR%u", g_smdA, g_smdB);
        valX100 = (uint64_t)g_smdA * 100ull + (uint64_t)g_smdB * 10ull;
    } else {
        snprintf(code, sizeof(code), "%02u%c", g_smdEia + 1, EIA_MUL_CH[g_smdMult]);
        uint64_t base = EIA96[g_smdEia];
        if (g_smdMult == 0)      valX100 = base / 10ull;       // x0.001 -> *100 = /10
        else if (g_smdMult == 1) valX100 = base;               // x0.01  -> *100 = *1
        else if (g_smdMult == 2) valX100 = base * 10ull;
        else { uint64_t m = 100ull; for (uint8_t i = 3; i < g_smdMult; i++) m *= 10ull; valX100 = base * m; }
    }

    char vStr[24];
    fmtOhmsX100(vStr, sizeof(vStr), valX100);
    panel(tft, 8, 28, 304, 48, 7, CARD_TOP, CARD_BOT, ACC_AMBER, CARD_SHEEN, false);
    txtCenter(tft, 160, 36, vStr, TXT_WHITE, CARD_TOP, 2);
    char pkLine[36];
    snprintf(pkLine, sizeof(pkLine), "Pkg: %s  |  Tol: %s", PKG_NM[g_smdPkg], g_smdMode == 3 || g_smdMode == 1 ? "+/-1%" : "+/-5%");
    txtCenter(tft, 160, 60, pkLine, ACC_CYAN, CARD_BOT, 1);

    // Procedural BIG SMD ceramic resistor graphic with gleaming silver end caps
    int16_t sx = 54, sy = 92, sw = 212, sh = 74;
    // Left & right metallic solder pads
    tft.fillRoundRect(sx - 12, sy, 38, sh, 6, rgb565(180,192,208));
    tft.fillRect(sx - 6, sy + 10, 26, 12, TXT_WHITE);
    tft.fillRoundRect(sx + sw - 26, sy, 38, sh, 6, rgb565(180,192,208));
    tft.fillRect(sx + sw - 20, sy + 10, 26, 12, TXT_WHITE);
    // Matte obsidian ceramic body
    for (int16_t i = 0; i < sh; i++) {
        uint16_t c = lerp565(rgb565(46,50,58), rgb565(18,20,26), (uint8_t)i, (uint8_t)(sh - 1));
        tft.drawFastHLine(sx + 20, sy + i, sw - 40, c);
    }
    tft.drawRect(sx + 20, sy, sw - 40, sh, CARD_RIM);
    // Laser-printed BIG code centered on body WITH active digit highlight pill!
    int8_t actPos = (g_smdMode == 2 && g_idx == 1) ? 2
                  : (g_smdMode == 3 && g_idx == 1) ? 2
                  : ((g_idx < (g_smdMode == 1 ? 4 : g_smdMode == 0 ? 3 : 2)) ? (int8_t)g_idx : -1);
    drawCodeHighlight(tft, 160, sy + 25, code, actPos, 3, TXT_WHITE, SEL_BOT, ACC_CYAN);

    // Active field indicator row
    panel(tft, 8, 174, 304, 34, 6, CARD_TOP, CARD_BOT, DIV_LINE, 0, false);
    const char* fld = (g_smdMode == 3)
        ? (g_idx == 0 ? "Code (01..96)" : g_idx == 1 ? "Mult (Z..E)" : "Package Size")
        : (g_idx == 0 ? "Digit 1" : g_idx == 1 ? (g_smdMode==2?"Decimal":"Digit 2") : g_idx == 2 ? (g_smdMode==0?"Multiplier":"Digit 3") : g_idx == 3 ? "Multiplier" : "Package Size");
    char info[44];
    snprintf(info, sizeof(info), "Edit: %s   [AUTO = %s]", fld, MODE_NM[g_smdMode]);
    txtCenter(tft, 160, 187, info, ACC_SKY, lerp565(CARD_TOP, CARD_BOT, 1, 2), 1);

    drawFoot(tft, "L/R digit | U/D val | AUTO mode | Hold OK");
}

// ==============================================================================
// 5. CAPACITOR CODE -> pF / nF / uF (Procedural Ceramic Disc Graphic)
// ==============================================================================
static void drawCapCode(Lcd& tft) {
    static const char* const TCH[4] = { "J (+/-5%)", "K (+/-10%)", "M (+/-20%)", "Z (+80/-20%)" };
    static const char TLET[4] = { 'J', 'K', 'M', 'Z' };
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "CAP CODE", "pF / nF / uF", ACC_AMBER);

    uint64_t pF = (uint64_t)(g_capA * 10 + g_capB);
    for (uint8_t i = 0; i < g_capC && i < 9; i++) pF *= 10ull;

    // Right readout stack: simultaneous pF, nF, uF!
    panel(tft, 152, 30, 160, 174, 7, CARD_TOP, CARD_BOT, ACC_AMBER, CARD_SHEEN, false);
    char pfS[24], nfS[24], ufS[24];
    if (pF >= 1000000ull) snprintf(pfS, sizeof(pfS), "%lu.%luM pF", (unsigned long)(pF/1000000ull), (unsigned long)((pF/100000ull)%10));
    else                  snprintf(pfS, sizeof(pfS), "%lu pF", (unsigned long)pF);
    fmtIntDec(nfS, sizeof(nfS), pF / 10ull, 2, " nF");       // pF / 1000 = nF (x100)
    fmtIntDec(ufS, sizeof(ufS), pF / 1000ull, 3, " uF");     // pF / 1e6 = uF (x1000)

    tft.setTextSize(1);
    tft.setTextColor(ACC_SKY); tft.setCursor(164, 42); tft.print("PICOFARAD (pF)");
    tft.setTextSize(2); tft.setTextColor(TXT_WHITE); tft.setCursor(164, 54); tft.print(pfS);
    tft.drawFastHLine(162, 78, 140, DIV_LINE);

    tft.setTextSize(1); tft.setTextColor(ACC_GREEN); tft.setCursor(164, 86); tft.print("NANOFARAD (nF)");
    tft.setTextSize(2); tft.setTextColor(ACC_GREEN); tft.setCursor(164, 98); tft.print(nfS);
    tft.drawFastHLine(162, 122, 140, DIV_LINE);

    tft.setTextSize(1); tft.setTextColor(ACC_CYAN); tft.setCursor(164, 130); tft.print("MICROFARAD (uF)");
    tft.setTextSize(2); tft.setTextColor(ACC_CYAN); tft.setCursor(164, 142); tft.print(ufS);
    tft.drawFastHLine(162, 166, 140, DIV_LINE);

    tft.setTextSize(1); tft.setTextColor(ACC_AMBER); tft.setCursor(164, 178); tft.print(TCH[g_capTol]);

    // Left BIG procedural glossy orange ceramic disc capacitor (CONCENTRIC centered glow!)
    int16_t cx = 76, cy = 96;
    tft.fillRect(cx - 22, cy + 44, 6, 56, rgb565(180,190,206));
    tft.fillRect(cx + 16, cy + 44, 6, 56, rgb565(180,190,206));
    tft.fillCircle(cx, cy, 52, rgb565(186,88,16));
    tft.fillCircle(cx, cy, 48, rgb565(228,120,26));
    tft.fillCircle(cx, cy, 39, rgb565(246,154,54));
    tft.fillCircle(cx, cy, 29, rgb565(254,186,92));
    tft.drawCircle(cx, cy, 52, ACC_AMBER);
    char code[8];
    snprintf(code, sizeof(code), "%u%u%u%c", g_capA, g_capB, g_capC, TLET[g_capTol]);
    drawCodeHighlight(tft, cx, cy - 8, code, (int8_t)(g_idx & 3), 2, BG_VOID, SEL_BOT, ACC_CYAN);
    static const char* const SLOT[4] = { "Digit 1", "Digit 2", "Zeros", "Tol" };
    char slotTxt[18];
    snprintf(slotTxt, sizeof(slotTxt), "[%s]", SLOT[g_idx & 3]);
    txtCenter(tft, cx, cy + 16, slotTxt, BG_VOID, rgb565(235,126,28), 1);

    drawFoot(tft, "L/R digit | U/D change | Hold OK back");
}

// ==============================================================================
// 6. INDUCTOR CODE DECODER (3-digit & R-decimal, Ferrite Drum Graphic)
// ==============================================================================
static void drawIndCode(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "IND CODE", g_icMode ? "R-POINT" : "3-DIGIT", ACC_GREEN);

    char code[8];
    uint64_t uHx100 = 0;
    if (g_icMode == 0) {
        snprintf(code, sizeof(code), "%u%u%u", g_icA, g_icB, g_icC);
        uint64_t m = 100ull;
        for (uint8_t i = 0; i < g_icC && i < 6; i++) m *= 10ull;
        uHx100 = (uint64_t)(g_icA * 10 + g_icB) * m;
    } else {
        snprintf(code, sizeof(code), "%uR%u", g_icA, g_icB);
        uHx100 = (uint64_t)g_icA * 100ull + (uint64_t)g_icB * 10ull;
    }

    char uhStr[22], mhStr[22], nhStr[22];
    fmtUhX100(uhStr, sizeof(uhStr), uHx100);
    fmtIntDec(mhStr, sizeof(mhStr), uHx100 / 100ull, 3, " mH");
    snprintf(nhStr, sizeof(nhStr), "%lu nH", (unsigned long)(uHx100 * 10ull));

    panel(tft, 8, 28, 304, 48, 7, CARD_TOP, CARD_BOT, ACC_GREEN, CARD_SHEEN, false);
    txtCenter(tft, 160, 36, uhStr, TXT_WHITE, CARD_TOP, 2);
    char alt[44];
    snprintf(alt, sizeof(alt), "%s   |   %s", mhStr, nhStr);
    txtCenter(tft, 160, 60, alt, ACC_CYAN, CARD_BOT, 1);

    // Procedural ferrite drum SMD inductor graphic
    int16_t cx = 160, cy = 128;
    tft.fillRoundRect(cx - 86, cy - 36, 172, 72, 8, rgb565(36,42,54));
    tft.fillRect(cx - 94, cy - 22, 16, 44, rgb565(188,200,214));
    tft.fillRect(cx + 78, cy - 22, 16, 44, rgb565(188,200,214));
    // Copper winding edge hint lines
    for (int16_t x = cx - 72; x < cx + 72; x += 6) {
        tft.drawFastVLine(x, cy - 32, 4, rgb565(200,120,45));
        tft.drawFastVLine(x, cy + 28, 4, rgb565(200,120,45));
    }
    tft.drawRoundRect(cx - 86, cy - 36, 172, 72, 8, ACC_GREEN);
    drawCodeHighlight(tft, cx, cy - 11, code, (g_icMode && g_idx == 1) ? 2 : (int8_t)g_idx, 3, TXT_WHITE, SEL_BOT, ACC_GREEN);

    panel(tft, 8, 174, 304, 34, 6, CARD_TOP, CARD_BOT, DIV_LINE, 0, false);
    const char* sl = g_idx == 0 ? "Digit 1" : (g_icMode ? "Decimal (.uH)" : (g_idx == 1 ? "Digit 2" : "Zeros (uH)"));
    char inf[40]; snprintf(inf, sizeof(inf), "Edit: %s   [AUTO = %s]", sl, g_icMode ? "R-POINT" : "3-DIGIT");
    txtCenter(tft, 160, 187, inf, ACC_SKY, lerp565(CARD_TOP, CARD_BOT, 1, 2), 1);
    drawFoot(tft, "L/R digit | U/D val | AUTO mode | Hold OK");
}

// ==============================================================================
// 7. RESISTORS IN SERIES & PARALLEL (Procedural Schematic)
// ==============================================================================
static uint64_t spOhmsX100(uint8_t i) {
    uint64_t m = g_spU[i] == 2 ? 100000000ull : g_spU[i] == 1 ? 100000ull : 100ull;
    return (uint64_t)g_spR[i] * m;
}

static void drawSerPar(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "SER / PAR R", g_spPar ? "PARALLEL" : "SERIES", g_spPar ? ACC_GREEN : ACC_AMBER);

    uint64_t r1 = spOhmsX100(0), r2 = spOhmsX100(1), r3 = g_spUseR3 ? spOhmsX100(2) : 0;
    uint64_t eq = 0;
    if (!g_spPar) {
        eq = r1 + r2 + r3;
    } else {
        // Compute via double (safe for math, formatted via PURE INTEGER fmtOhmsX100!)
        double inv = (r1 ? 1.0 / (double)r1 : 0.0) + (r2 ? 1.0 / (double)r2 : 0.0) + (r3 ? 1.0 / (double)r3 : 0.0);
        eq = inv > 0.0 ? (uint64_t)(1.0 / inv) : 0;
    }

    panel(tft, 8, 28, 304, 42, 7, CARD_TOP, CARD_BOT, g_spPar ? ACC_GREEN : ACC_AMBER, CARD_SHEEN, false);
    char eqStr[26], hdr[34];
    fmtOhmsX100(eqStr, sizeof(eqStr), eq);
    snprintf(hdr, sizeof(hdr), "Req = %s", eqStr);
    txtCenter(tft, 160, 41, hdr, TXT_WHITE, CARD_TOP, 2);

    // Procedural schematic box
    panel(tft, 8, 76, 304, 78, 6, BG_VOID, BAR_BOT, DIV_LINE, 0, false);
    uint8_t n = g_spUseR3 ? 3 : 2;
    if (!g_spPar) {
        // Horizontal series wire with 2 or 3 IEC resistor boxes
        int16_t y = 114;
        tft.drawFastHLine(22, y, 276, TXT_SOFT);
        tft.fillCircle(22, y, 4, ACC_CYAN);
        tft.fillCircle(298, y, 4, ACC_CYAN);
        int16_t gap = (240 / n);
        for (uint8_t i = 0; i < n; i++) {
            int16_t rx = 40 + i * gap + (gap - 58) / 2;
            bool act = (g_idx == i);
            tft.fillRect(rx, y - 12, 58, 24, act ? SEL_BOT : CARD_TOP);
            tft.drawRect(rx, y - 12, 58, 24, act ? ACC_CYAN : ACC_AMBER);
            char lbl[12];
            snprintf(lbl, sizeof(lbl), "R%u", i + 1);
            txtCenter(tft, rx + 29, y - 4, lbl, act ? TXT_WHITE : ACC_AMBER, act ? SEL_BOT : CARD_TOP, 1);
        }
    } else {
        // Vertical parallel rails with 2 or 3 resistor branches
        tft.drawFastVLine(56, 88, 54, TXT_SOFT);
        tft.drawFastVLine(264, 88, 54, TXT_SOFT);
        tft.drawFastHLine(22, 115, 34, ACC_CYAN);
        tft.drawFastHLine(264, 115, 34, ACC_CYAN);
        tft.fillCircle(22, 115, 4, ACC_CYAN);
        tft.fillCircle(298, 115, 4, ACC_CYAN);
        int16_t sy = n == 3 ? 91 : 98;
        int16_t dy = n == 3 ? 22 : 34;
        for (uint8_t i = 0; i < n; i++) {
            int16_t ry = sy + i * dy;
            bool act = (g_idx == i);
            tft.drawFastHLine(56, ry, 208, TXT_SOFT);
            tft.fillRect(118, ry - 8, 84, 16, act ? SEL_BOT : CARD_TOP);
            tft.drawRect(118, ry - 8, 84, 16, act ? ACC_CYAN : ACC_GREEN);
            char lbl[14];
            static const char* const U[3] = { "R", "k", "M" };
            snprintf(lbl, sizeof(lbl), "R%u:%u%s", i + 1, g_spR[i], U[g_spU[i]]);
            txtCenter(tft, 160, ry - 4, lbl, act ? TXT_WHITE : ACC_GREEN, act ? SEL_BOT : CARD_TOP, 1);
        }
    }

    // Bottom editable resistor cards
    for (uint8_t i = 0; i < 3; i++) {
        int16_t cx = 8 + i * 104;
        bool off = (i == 2 && !g_spUseR3);
        bool act = (g_idx == i);
        panel(tft, cx, 160, 96, 48, 5, act ? SEL_TOP : CARD_TOP, act ? SEL_BOT : CARD_BOT,
              act ? SEL_RIM : (off ? DIV_LINE : CARD_RIM), act ? SEL_SHEEN : 0, act);
        char t[8], v[14];
        snprintf(t, sizeof(t), i == 2 ? (g_spUseR3 ? "R3 (ON)" : "R3 (OFF)") : "R%u", i + 1);
        txtCenter(tft, cx + 48, 168, t, act ? ACC_CYAN : TXT_SOFT, act ? SEL_TOP : CARD_TOP, 1);
        static const char* const U[3] = { "Ohm", "kOhm", "MOhm" };
        if (off) strcpy(v, "OK=Add");
        else snprintf(v, sizeof(v), "%u%s", g_spR[i], U[g_spU[i]]);
        txtCenter(tft, cx + 48, 186, v, off ? TH.muted : TXT_WHITE, act ? SEL_BOT : CARD_BOT, 1);
    }
    drawFoot(tft, "L/R R1-3 | U/D val | OK unit/3rd | AUTO S/P");
}

// ==============================================================================
// 8. OHM'S LAW CALCULATOR (V, I, R, P + Circuit Loop Schematic)
// ==============================================================================
static void drawOhm(Lcd& tft) {
    static const char* const MN[4] = { "FIND V & P", "FIND I & P", "FIND R & P", "FIND V & I" };
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "OHM LAW", MN[g_ohmMode], ACC_CYAN);

    uint32_t v = g_ohmV, i = g_ohmI, r = g_ohmR, p = g_ohmP; // mV, mA, Ohm, mW
    if (g_ohmMode == 0) { v = i * r; p = (uint32_t)((uint64_t)v * i / 1000ull); }
    else if (g_ohmMode == 1) { i = r ? (v / r) : 0; p = (uint32_t)((uint64_t)v * i / 1000ull); }
    else if (g_ohmMode == 2) { r = i ? (v / i) : 0; p = (uint32_t)((uint64_t)v * i / 1000ull); }
    else {
        // P (mW), R (Ohm) -> I = sqrt(P*1000/R) mA, V = I*R mV
        uint64_t isq = r ? ((uint64_t)p * 1000ull / r) : 0;
        uint32_t rt = 0;
        for (uint32_t bit = 1u << 15; bit; bit >>= 1) { uint32_t c = rt | bit; if ((uint64_t)c * c <= isq) rt = c; }
        i = rt; v = i * r;
    }

    // 4 glowing KPI cards (V, I, R, P)
    char vs[16], is[16], rs[16], ps[16];
    fmtIntDec(vs, sizeof(vs), v, 3, "V");
    if (i >= 1000) fmtIntDec(is, sizeof(is), i, 3, "A");
    else snprintf(is, sizeof(is), "%lumA", (unsigned long)i);
    if (r >= 1000) fmtIntDec(rs, sizeof(rs), r / 10, 2, "k");
    else snprintf(rs, sizeof(rs), "%luR", (unsigned long)r);
    if (p >= 1000) fmtIntDec(ps, sizeof(ps), p, 3, "W");
    else snprintf(ps, sizeof(ps), "%lumW", (unsigned long)p);

    // Input vs Output highlight
    bool in0 = (g_ohmMode == 0 || g_ohmMode == 1 || g_ohmMode == 2); // dummy overridden below
    bool isInV = (g_ohmMode == 1 || g_ohmMode == 2);
    bool isInI = (g_ohmMode == 0 || g_ohmMode == 2);
    bool isInR = (g_ohmMode == 0 || g_ohmMode == 1 || g_ohmMode == 3);
    bool isInP = (g_ohmMode == 3);
    (void)in0;

    const char* L[4] = { "VOLTAGE (V)", "CURRENT (I)", "RESIST (R)", "POWER (P)" };
    const char* V[4] = { vs, is, rs, ps };
    const bool  IN[4] = { isInV, isInI, isInR, isInP };
    const uint16_t C[4] = { ACC_PINK, ACC_AMBER, ACC_CYAN, ACC_GREEN };
    for (uint8_t k = 0; k < 4; k++) {
        int16_t cx = (k & 1) ? 164 : 8;
        int16_t cy = (k < 2) ? 30 : 86;
        bool act = (IN[k] && ((g_idx == 0 && (k == 0 || (k == 1 && !isInV) || (k == 3 && isInP))) ||
                              (g_idx == 1 && (k == 2 || (k == 1 && isInV)))));
        panel(tft, cx, cy, 148, 50, 6, act ? SEL_TOP : CARD_TOP, act ? SEL_BOT : CARD_BOT,
              act ? SEL_RIM : (IN[k] ? C[k] : DIV_LINE), act ? SEL_SHEEN : 0, act);
        txtCenter(tft, cx + 74, cy + 8, L[k], IN[k] ? C[k] : TXT_SOFT, act ? SEL_TOP : CARD_TOP, 1);
        txtCenter(tft, cx + 74, cy + 23, V[k], TXT_WHITE, act ? SEL_BOT : CARD_BOT, 2);
    }

    // Procedural circuit loop schematic at bottom
    panel(tft, 8, 142, 304, 66, 6, BG_VOID, BAR_BOT, DIV_LINE, 0, false);
    tft.drawRect(58, 156, 204, 38, TXT_SOFT);
    // Battery on left edge
    tft.fillRect(48, 166, 20, 18, BG_VOID);
    tft.drawFastHLine(48, 171, 20, ACC_PINK);
    tft.drawFastHLine(48, 172, 20, ACC_PINK);
    tft.drawFastHLine(52, 178, 12, TXT_SOFT);
    // Resistor on right edge
    tft.fillRect(252, 162, 20, 26, CARD_TOP);
    tft.drawRect(252, 162, 20, 26, ACC_CYAN);
    // Top current arrow
    tft.fillTriangle(168, 156, 156, 151, 156, 161, ACC_AMBER);
    txtCenter(tft, 160, 168, is, ACC_AMBER, BG_VOID, 1);
    txtCenter(tft, 160, 180, ps, ACC_GREEN, BG_VOID, 1);
    tft.setTextSize(1); tft.setTextColor(ACC_PINK); tft.setCursor(16, 171); tft.print(vs);
    tft.setTextColor(ACC_CYAN); tft.setCursor(278, 171); tft.print(rs);

    drawFoot(tft, "L/R in | U/D val | AUTO mode | OK x10 | Hold");
}

// ==============================================================================
// 9. VOLTAGE DROP CALCULATOR (Wire AWG 10..30 + Resistor Divider)
// ==============================================================================
// Copper resistance in mOhm per meter (one-way!) for AWG 10..30 (step 2)
static const uint8_t  AWG_NUM[11]  = { 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30 };
static const uint16_t AWG_MOHM[11] = { 3, 5, 8, 13, 21, 33, 53, 84, 134, 213, 339 };

static void drawVdrop(Lcd& tft) {
    tft.fillScreen(BG_VOID);
    drawHeader(tft, "VOLT DROP", g_vdDiv ? "DIVIDER" : "WIRE AWG", g_vdDiv ? ACC_PURPLE : ACC_AMBER);

    if (!g_vdDiv) {
        uint32_t vInMv = (uint32_t)g_vdV * 100u;
        uint32_t iMa   = (uint32_t)g_vdI * 100u;
        // Round-trip resistance (2 * one-way length) in mOhm
        uint32_t rLoopMo = 2u * (uint32_t)g_vdLen * AWG_MOHM[g_vdAwgIdx];
        uint32_t vDropMv = (uint32_t)((uint64_t)iMa * rLoopMo / 1000u);
        uint32_t vLoadMv = vInMv > vDropMv ? (vInMv - vDropMv) : 0;
        uint32_t pctX10  = vInMv ? (uint32_t)((uint64_t)vDropMv * 1000u / vInMv) : 0;
        uint32_t pLossMw = (uint32_t)((uint64_t)vDropMv * iMa / 1000u);
        uint16_t stCol   = pctX10 > 50 ? ACC_PINK : (pctX10 > 30 ? ACC_AMBER : ACC_GREEN);

        panel(tft, 8, 28, 304, 52, 7, CARD_TOP, CARD_BOT, stCol, CARD_SHEEN, false);
        char vdS[18], vlS[18], plS[18], hdr[38], sub[44];
        fmtIntDec(vdS, sizeof(vdS), vDropMv / 10, 2, "V");
        fmtIntDec(vlS, sizeof(vlS), vLoadMv / 10, 2, "V");
        fmtIntDec(plS, sizeof(plS), pLossMw / 10, 2, "W");
        snprintf(hdr, sizeof(hdr), "Drop %s (%lu.%lu%%)", vdS, (unsigned long)(pctX10 / 10), (unsigned long)(pctX10 % 10));
        txtCenter(tft, 160, 36, hdr, stCol, CARD_TOP, 2);
        snprintf(sub, sizeof(sub), "Load V: %s  |  Wire Loss: %s  |  %lumO", vlS, plS, (unsigned long)rLoopMo);
        txtCenter(tft, 160, 62, sub, TXT_WHITE, CARD_BOT, 1);

        // Procedural cable drop schematic
        panel(tft, 8, 86, 304, 62, 6, BG_VOID, BAR_BOT, DIV_LINE, 0, false);
        int16_t thick = (g_vdAwgIdx < 3) ? 5 : (g_vdAwgIdx < 7 ? 3 : 2);
        tft.fillRect(48, 102 - thick / 2, 210, thick, ACC_AMBER);
        tft.fillRect(48, 134 - thick / 2, 210, thick, ACC_SKY);
        tft.fillRoundRect(18, 96, 32, 44, 4, CARD_TOP);
        tft.drawRoundRect(18, 96, 32, 44, 4, ACC_PINK);
        txtCenter(tft, 34, 114, "SRC", ACC_PINK, CARD_TOP, 1);
        tft.fillRoundRect(256, 96, 46, 44, 4, CARD_TOP);
        tft.drawRoundRect(256, 96, 46, 44, 4, stCol);
        txtCenter(tft, 279, 108, "LOAD", stCol, CARD_TOP, 1);
        txtCenter(tft, 279, 122, vlS, TXT_WHITE, CARD_TOP, 1);
        char wl[24];
        snprintf(wl, sizeof(wl), "AWG %u  |  %um", AWG_NUM[g_vdAwgIdx], g_vdLen);
        txtCenter(tft, 152, 114, wl, TXT_WHITE, BG_VOID, 1);

        // 4 input cards
        static const char* const NM[4] = { "SUPPLY", "CURRENT", "LENGTH", "GAUGE" };
        char VS[4][12];
        fmtIntDec(VS[0], 12, g_vdV, 1, "V");
        fmtIntDec(VS[1], 12, g_vdI, 1, "A");
        snprintf(VS[2], 12, "%um", g_vdLen);
        snprintf(VS[3], 12, "AWG%u", AWG_NUM[g_vdAwgIdx]);
        for (uint8_t k = 0; k < 4; k++) {
            int16_t cx = 8 + k * 77;
            bool act = (g_idx == k);
            panel(tft, cx, 156, 73, 50, 5, act ? SEL_TOP : CARD_TOP, act ? SEL_BOT : CARD_BOT,
                  act ? SEL_RIM : CARD_RIM, act ? SEL_SHEEN : 0, act);
            txtCenter(tft, cx + 36, 166, NM[k], act ? ACC_CYAN : TXT_SOFT, act ? SEL_TOP : CARD_TOP, 1);
            txtCenter(tft, cx + 36, 184, VS[k], TXT_WHITE, act ? SEL_BOT : CARD_BOT, 1);
        }
    } else {
        // Resistor Divider mode: Vin (V*10), R1 (kOhm*10), R2 (kOhm*10)
        uint32_t vinMv = (uint32_t)g_dvVin * 100u;
        uint32_t rSum  = (uint32_t)g_dvR1 + (uint32_t)g_dvR2;
        uint32_t vOutMv = rSum ? (uint32_t)((uint64_t)vinMv * g_dvR2 / rSum) : 0;
        uint32_t iUa = rSum ? (uint32_t)((uint64_t)vinMv * 10u / rSum) : 0;

        panel(tft, 8, 28, 304, 52, 7, CARD_TOP, CARD_BOT, ACC_PURPLE, CARD_SHEEN, false);
        char voS[18], sub[40];
        fmtIntDec(voS, sizeof(voS), vOutMv / 10, 2, "V");
        snprintf(sub, sizeof(sub), "Vout = %s", voS);
        txtCenter(tft, 160, 36, sub, TXT_WHITE, CARD_TOP, 2);
        snprintf(sub, sizeof(sub), "Divider Current: %lu uA  |  Ratio: %lu%%",
                 (unsigned long)iUa, (unsigned long)(rSum ? (uint32_t)g_dvR2 * 100u / rSum : 0));
        txtCenter(tft, 160, 62, sub, ACC_CYAN, CARD_BOT, 1);

        // Vertical divider schematic
        panel(tft, 8, 86, 146, 120, 6, BG_VOID, BAR_BOT, DIV_LINE, 0, false);
        tft.drawFastVLine(60, 96, 100, TXT_SOFT);
        tft.fillRect(48, 110, 24, 28, CARD_TOP); tft.drawRect(48, 110, 24, 28, ACC_AMBER);
        tft.fillRect(48, 156, 24, 28, CARD_TOP); tft.drawRect(48, 156, 24, 28, ACC_GREEN);
        tft.drawFastHLine(60, 147, 46, ACC_CYAN); tft.fillCircle(106, 147, 4, ACC_CYAN);
        tft.setTextSize(1); tft.setTextColor(ACC_PINK); tft.setCursor(76, 94); tft.print("Vin");
        tft.setTextColor(ACC_AMBER); tft.setCursor(20, 120); tft.print("R1");
        tft.setTextColor(ACC_CYAN); tft.setCursor(112, 143); tft.print("Vout");
        tft.setTextColor(ACC_GREEN); tft.setCursor(20, 166); tft.print("R2");
        tft.setTextColor(TXT_SOFT); tft.setCursor(76, 192); tft.print("GND");

        const char* L[3] = { "Vin (V)", "R1 (kOhm)", "R2 (kOhm)" };
        char VS[3][12];
        fmtIntDec(VS[0], 12, g_dvVin, 1, "V");
        fmtIntDec(VS[1], 12, g_dvR1, 1, "k");
        fmtIntDec(VS[2], 12, g_dvR2, 1, "k");
        for (uint8_t k = 0; k < 3; k++) {
            int16_t cy = 86 + k * 41;
            bool act = (g_idx == k);
            panel(tft, 162, cy, 150, 36, 5, act ? SEL_TOP : CARD_TOP, act ? SEL_BOT : CARD_BOT,
                  act ? SEL_RIM : CARD_RIM, act ? SEL_SHEEN : 0, act);
            tft.setTextSize(1); tft.setTextColor(act ? ACC_CYAN : TXT_SOFT);
            tft.setCursor(174, cy + 13); tft.print(L[k]);
            tft.setTextSize(1); tft.setTextColor(TXT_WHITE);
            tft.setCursor(256, cy + 13); tft.print(VS[k]);
        }
    }
    drawFoot(tft, "L/R field | U/D val | AUTO Wire/Div | Hold OK");
}

// ==============================================================================
// 10. BATTERY DISCHARGE CALCULATOR (BIG 3D Graphic + Discharge Curve!)
// ==============================================================================
static const char* const CHEM_NM[6]    = { "Li-Ion 85%", "LiFePO4 88%", "NiMH 80%", "Alkaline 75%", "LeadAcid 70%", "Ideal 100%" };
static const char* const CHEM_SHORT[6] = { "Li-Ion", "LiFePO4", "NiMH", "Alkaline", "LeadAcid", "Ideal" };
static const uint8_t     CHEM_EFF[6]   = { 85, 88, 80, 75, 70, 100 };
static const uint16_t    BVOLT_X10[7]  = { 12, 15, 32, 37, 74, 111, 120 };

// Realistic discharge profile (returns 0..1000 permille of voltage range from full -> cutoff)
static uint16_t battCurvePct(uint8_t chem, uint8_t t10, uint32_t cRateX100) {
    // 11-point shapes per chemistry (0%..100% of runtime)
    static const uint16_t SHAPE[6][11] = {
        { 1000, 900, 820, 760, 710, 660, 610, 540, 420, 210, 0 }, // Li-Ion: classic slope + knee
        { 1000, 880, 860, 850, 845, 835, 820, 790, 660, 320, 0 }, // LiFePO4: razor-flat plateau!
        { 1000, 820, 760, 740, 725, 705, 670, 580, 390, 150, 0 }, // NiMH: quick drop then flat
        { 1000, 860, 750, 660, 580, 500, 420, 340, 250, 140, 0 }, // Alkaline: linear downward slope
        { 1000, 910, 840, 780, 720, 650, 570, 460, 320, 160, 0 }, // Lead-Acid: steady sag
        { 1000, 980, 960, 940, 920, 900, 880, 860, 840, 800, 0 }, // Ideal: flat until empty
    };
    uint16_t base = SHAPE[chem < 6 ? chem : 0][t10 <= 10 ? t10 : 10];
    // High C-rate causes extra voltage sag!
    uint16_t sag = cRateX100 > 50 ? (uint16_t)((cRateX100 - 50) * (10 + t10) / 18) : 0;
    if (sag > 320) sag = 320;
    return base > sag ? (uint16_t)(base - sag) : 0;
}

static void drawBattCurveFull(Lcd& tft, uint32_t effMin, uint32_t cRateX100, uint16_t vx10) {
    tft.fillScreen(BG_VOID);
    char rt[16];
    snprintf(rt, sizeof(rt), "%luh%02lum", (unsigned long)(effMin / 60), (unsigned long)(effMin % 60));
    drawHeader(tft, CHEM_SHORT[g_bChem], rt, ACC_GREEN);

    // Real full/cutoff scale from selected pack voltage
    uint32_t vNom = (uint32_t)vx10 * 100u; // mV
    uint32_t vFull = (g_bChem == 0 || g_bChem == 1) ? (vNom * 114u / 100u) : (vNom * 116u / 100u);
    uint32_t vCut  = (g_bChem == 3) ? (vNom * 60u / 100u) : (vNom * 81u / 100u);

    panel(tft, 8, 28, 304, 180, 7, BG_VOID, BAR_BOT, ACC_GREEN, CARD_SHEEN, false);
    const int16_t px = 52, py = 52, pw = 246, ph = 124;

    // Grid lines & labels
    tft.setTextSize(1); tft.setTextWrap(false);
    for (uint8_t g = 0; g <= 4; g++) {
        int16_t gy = py + g * ph / 4;
        tft.drawFastHLine(px, gy, pw, DIV_LINE);
        uint32_t vm = vFull - (vFull - vCut) * g / 4;
        char vl[10]; fmtIntDec(vl, sizeof(vl), vm / 100, 1, "V");
        tft.setTextColor(TXT_SOFT); tft.setCursor(14, gy - 3); tft.print(vl);
    }
    for (uint8_t g = 0; g <= 4; g++) {
        int16_t gx = px + g * pw / 4;
        tft.drawFastVLine(gx, py, ph, DIV_LINE);
        uint32_t tm = effMin * g / 4;
        char tl[12];
        if (tm >= 60) snprintf(tl, sizeof(tl), "%lu.%luh", (unsigned long)(tm / 60), (unsigned long)((tm % 60) / 6));
        else          snprintf(tl, sizeof(tl), "%lum", (unsigned long)tm);
        txtCenter(tft, gx, py + ph + 6, tl, TXT_SOFT, 1);
    }
    tft.drawFastHLine(px, py + ph, pw, CARD_RIM);
    tft.drawFastVLine(px, py, ph, CARD_RIM);

    // Reference nominal 0.2C curve (dashed) vs actual C-rate curve (thick glowing!)
    int16_t ox = px, oy = py;
    int16_t rx = px, ry = py;
    for (uint8_t t = 0; t <= 10; t++) {
        int16_t nx = px + t * pw / 10;
        uint16_t pNom = battCurvePct(g_bChem, t, 20);
        uint16_t pAct = battCurvePct(g_bChem, t, cRateX100);
        int16_t nyNom = py + ph - (int16_t)(pNom * (ph - 4) / 1000u) - 2;
        int16_t nyAct = py + ph - (int16_t)(pAct * (ph - 4) / 1000u) - 2;
        if (t > 0) {
            tft.drawLine(rx, ry, nx, nyNom, rgb565(90, 130, 175));
            uint16_t lc = t < 7 ? ACC_GREEN : (t < 9 ? ACC_AMBER : ACC_PINK);
            tft.drawLine(ox, oy, nx, nyAct, lc);
            tft.drawLine(ox, oy + 1, nx, nyAct + 1, lc);
            tft.drawLine(ox, oy - 1, nx, nyAct - 1, lc);
        }
        tft.fillCircle(nx, nyAct, 2, TXT_WHITE);
        rx = nx; ry = nyNom; ox = nx; oy = nyAct;
    }

    char top[48];
    snprintf(top, sizeof(top), "%umAh @ %umA (%lu.%02luC)  |  %s",
             g_bMah, g_bMa, (unsigned long)(cRateX100 / 100), (unsigned long)(cRateX100 % 100), CHEM_NM[g_bChem]);
    txtCenter(tft, 160, 36, top, ACC_CYAN, 1);
    txtCenter(tft, 175, 195, "Solid=Load curve  |  Thin=0.2C ref", TXT_SOFT, 1);
    tft.setTextWrap(true);
    drawFoot(tft, "RUN / OK / MODE back to calculator | Hold OK");
}

static void drawBattCalc(Lcd& tft) {
    uint8_t eff = CHEM_EFF[g_bChem];
    uint16_t vx10 = BVOLT_X10[g_bVoltIdx];
    uint32_t effMin = g_bMa ? (uint32_t)((uint64_t)g_bMah * eff * 60ull / ((uint64_t)g_bMa * 100ull)) : 0;
    uint32_t hrs = effMin / 60, mins = effMin % 60;
    uint32_t cRateX100 = g_bMah ? (uint32_t)((uint64_t)g_bMa * 100ull / g_bMah) : 0;
    uint32_t whX100 = (uint32_t)((uint64_t)g_bMah * vx10 * eff / 10000ull);
    uint32_t mw = (uint32_t)((uint64_t)g_bMa * vx10 / 10ull);

    if (g_battCurveFull) { drawBattCurveFull(tft, effMin, cRateX100, vx10); return; }

    tft.fillScreen(BG_VOID);
    drawHeader(tft, "BATT CALC", CHEM_NM[g_bChem], ACC_GREEN);

    // Top-left BIG distinct procedural battery symbol matching selected chemistry!
    int16_t bx = 14, by = 34, bw = 118, bh = 66;
    uint8_t segs = cRateX100 > 300 ? 2 : cRateX100 > 150 ? 3 : cRateX100 > 80 ? 4 : 5;
    if (g_bChem == 0) {
        // Li-Ion 18650: sleek metallic blue cylindrical cell with vent cap & emerald bars
        panel(tft, bx, by + 4, bw, bh - 8, 12, rgb565(20, 88, 185), rgb565(8, 34, 88), ACC_CYAN, CARD_SHEEN, false);
        tft.fillRoundRect(bx + bw, by + 20, 9, 26, 3, rgb565(195, 206, 220));
        tft.fillRect(bx + bw - 14, by + 8, 6, bh - 16, rgb565(210, 222, 236));
        for (uint8_t s = 0; s < segs && s < 4; s++) {
            tft.fillRoundRect(bx + 10 + s * 22, by + 18, 17, 30, 3, s == 0 ? ACC_AMBER : ACC_GREEN);
        }
        txtCenter(tft, bx + 54, by + 51, "18650 Li-Ion", TXT_WHITE, 1);
    } else if (g_bChem == 1) {
        // LiFePO4: rugged green prismatic block cell with heavy dual screw terminals!
        panel(tft, bx, by + 12, bw + 6, bh - 14, 5, rgb565(16, 128, 78), rgb565(6, 54, 34), ACC_GREEN, CARD_SHEEN, false);
        tft.fillRect(bx + 18, by + 2, 22, 12, rgb565(192, 204, 218));
        tft.fillRect(bx + 84, by + 2, 22, 12, rgb565(192, 204, 218));
        tft.drawCircle(bx + 29, by + 8, 3, ACC_PINK);
        tft.drawCircle(bx + 95, by + 8, 3, BG_VOID);
        tft.fillTriangle(bx + 66, by + 22, bx + 52, by + 39, bx + 64, by + 37, ACC_AMBER);
        tft.fillTriangle(bx + 60, by + 35, bx + 72, by + 35, bx + 56, by + 52, ACC_AMBER);
        txtCenter(tft, bx + 63, by + 54, "LiFePO4", TXT_WHITE, 1);
    } else if (g_bChem == 2) {
        // NiMH: teal/emerald rechargeable AA cell with recycle-charge ring
        panel(tft, bx, by + 8, bw, bh - 16, 8, rgb565(14, 145, 130), rgb565(6, 66, 64), ACC_CYAN, CARD_SHEEN, false);
        tft.fillRoundRect(bx + bw, by + 22, 9, 22, 3, rgb565(190, 202, 216));
        tft.drawCircle(bx + 36, by + 33, 14, ACC_GREEN);
        tft.drawCircle(bx + 36, by + 33, 13, ACC_GREEN);
        tft.fillTriangle(bx + 36, by + 16, bx + 44, by + 20, bx + 36, by + 24, TXT_WHITE);
        tft.setTextSize(1); tft.setTextColor(TXT_WHITE);
        tft.setCursor(bx + 58, by + 24); tft.print("NiMH");
        tft.setTextColor(ACC_AMBER); tft.setCursor(bx + 58, by + 36); tft.print("1.2V AA");
    } else if (g_bChem == 3) {
        // Alkaline: iconic black + copper-gold Duracell-style primary battery!
        tft.fillRoundRect(bx, by + 8, 74, bh - 16, 6, rgb565(24, 24, 28));
        tft.fillRoundRect(bx + 70, by + 8, 48, bh - 16, 6, rgb565(212, 138, 44));
        tft.fillRect(bx + 68, by + 8, 6, bh - 16, rgb565(240, 174, 72));
        tft.drawRoundRect(bx, by + 8, bw, bh - 16, 6, ACC_AMBER);
        tft.fillRoundRect(bx + bw, by + 22, 9, 22, 3, rgb565(235, 195, 72));
        txtCenter(tft, bx + 36, by + 29, "ALK", TXT_WHITE, 1);
        txtCenter(tft, bx + 96, by + 29, "+", BG_VOID, 2);
    } else if (g_bChem == 4) {
        // Lead-Acid SLA / Car Battery: dark charcoal block + red (+) & blue (-) lead posts!
        panel(tft, bx, by + 14, bw + 6, bh - 14, 4, rgb565(50, 56, 66), rgb565(18, 22, 28), rgb565(130, 142, 158), 0, false);
        tft.fillRect(bx + 14, by + 2, 20, 14, rgb565(225, 42, 48));
        tft.fillRect(bx + 92, by + 2, 20, 14, rgb565(36, 118, 225));
        txtCenter(tft, bx + 24, by + 22, "+", ACC_PINK, 2);
        txtCenter(tft, bx + 102, by + 22, "-", ACC_SKY, 2);
        txtCenter(tft, bx + 63, by + 44, "SLA / Pb", ACC_AMBER, 1);
    } else {
        // Ideal: glowing hollow cyan wireframe cell with 100% label!
        tft.drawRoundRect(bx, by + 6, bw, bh - 12, 8, ACC_CYAN);
        tft.drawRoundRect(bx + 2, by + 8, bw - 4, bh - 16, 6, SEL_SHEEN);
        tft.fillRoundRect(bx + bw, by + 22, 9, 22, 3, ACC_CYAN);
        txtCenter(tft, bx + bw / 2, by + 24, "100%", ACC_CYAN, 2);
    }

    // Top-right Runtime & Energy Readout
    panel(tft, 148, 30, 164, 74, 7, CARD_TOP, CARD_BOT, ACC_GREEN, CARD_SHEEN, false);
    char rtS[18], whS[16], cS[16], wS[16];
    snprintf(rtS, sizeof(rtS), "%luh %02lum", (unsigned long)hrs, (unsigned long)mins);
    txtCenter(tft, 230, 38, "EST. RUNTIME", ACC_CYAN, CARD_TOP, 1);
    txtCenter(tft, 230, 50, rtS, TXT_WHITE, CARD_TOP, 2);
    fmtIntDec(whS, sizeof(whS), whX100, 2, "Wh");
    snprintf(cS, sizeof(cS), "%lu.%02luC", (unsigned long)(cRateX100 / 100), (unsigned long)(cRateX100 % 100));
    fmtIntDec(wS, sizeof(wS), mw / 10, 2, "W");
    char sub[38];
    snprintf(sub, sizeof(sub), "%s | %s | %s", whS, cS, wS);
    txtCenter(tft, 230, 78, sub, cRateX100 > 200 ? ACC_PINK : ACC_GREEN, CARD_BOT, 1);

    // Dynamic chemistry + C-rate discharge curve plot
    panel(tft, 10, 110, 300, 40, 5, BG_VOID, BAR_BOT, DIV_LINE, 0, false);
    tft.setTextSize(1); tft.setTextColor(ACC_SKY); tft.setCursor(16, 116); tft.print("CURVE [RUN]");
    tft.setTextColor(TXT_SOFT); tft.setCursor(16, 132); tft.print(CHEM_SHORT[g_bChem]);
    int16_t px = 98, py = 116, pw = 200, ph = 28;
    tft.drawFastHLine(px, py + ph, pw, CARD_RIM);
    tft.drawFastVLine(px, py, ph, CARD_RIM);
    int16_t prevX = px, prevY = py + 2;
    for (uint8_t t = 0; t <= 10; t++) {
        uint16_t pct = battCurvePct(g_bChem, t, cRateX100);
        int16_t nx = px + t * pw / 10;
        int16_t ny = py + ph - (int16_t)(pct * (ph - 3) / 1000u) - 1;
        uint16_t lc = t < 7 ? ACC_GREEN : (t < 9 ? ACC_AMBER : ACC_PINK);
        if (t > 0) {
            tft.drawLine(prevX, prevY, nx, ny, lc);
            tft.drawLine(prevX, prevY + 1, nx, ny + 1, lc);
        }
        prevX = nx; prevY = ny;
    }

    // 4 Input cards (clean short chemistry name, zero clipping!)
    static const char* const L[4] = { "CAP (mAh)", "LOAD (mA)", "VOLTAGE", "CHEM" };
    char VS[4][12];
    snprintf(VS[0], 12, "%u", g_bMah);
    snprintf(VS[1], 12, "%u", g_bMa);
    fmtIntDec(VS[2], 12, vx10, 1, "V");
    strncpy(VS[3], CHEM_SHORT[g_bChem], 11); VS[3][11] = 0;
    for (uint8_t k = 0; k < 4; k++) {
        int16_t cx = 8 + k * 77;
        bool act = (g_idx == k);
        panel(tft, cx, 156, 73, 50, 5, act ? SEL_TOP : CARD_TOP, act ? SEL_BOT : CARD_BOT,
              act ? SEL_RIM : CARD_RIM, act ? SEL_SHEEN : 0, act);
        txtCenter(tft, cx + 36, 166, L[k], act ? ACC_CYAN : TXT_SOFT, act ? SEL_TOP : CARD_TOP, 1);
        txtCenter(tft, cx + 36, 184, VS[k], TXT_WHITE, act ? SEL_BOT : CARD_BOT, 1);
    }
    drawFoot(tft, "L/R fld | U/D val | RUN curve | Hold OK");
}

static void draw(Lcd& tft) {
    g_dirty = false;
    switch (g_tool) {
        case C_RES:     drawColorCalc(tft, false); break;
        case C_IND:     drawColorCalc(tft, true);  break;
        case C_VAL2COL: drawVal2Col(tft);          break;
        case C_SMD:     drawSmd(tft);              break;
        case C_CAP:     drawCapCode(tft);          break;
        case C_INDCODE: drawIndCode(tft);          break;
        case C_SERPAR:  drawSerPar(tft);           break;
        case C_OHM:     drawOhm(tft);              break;
        case C_VDROP:   drawVdrop(tft);            break;
        case C_BATT:    drawBattCalc(tft);         break;
        default: break;
    }
}

void enter(Lcd& tft, Tool tool) {
    g_tool = tool;
    g_idx = 0;
    g_battCurveFull = false;
    g_dirty = true;
    draw(tft);
}

bool poll(Lcd& tft, uint8_t ok, bool modeHit) {
    if (ok == Keys::LONG) return false;
    if (g_tool == C_BATT && g_battCurveFull) {
        if (modeHit || ok == Keys::SHORT || Keys::hit(Keys::RUN)) {
            g_battCurveFull = false; g_dirty = true; draw(tft);
        }
        return true;
    }
    if (modeHit) return false;
    int8_t d = Keys::repeat(Keys::UP) ? 1 : Keys::repeat(Keys::DOWN) ? -1 : 0;
    bool okS = (ok == Keys::SHORT);
    bool autoHit = Keys::hit(Keys::AUTO) != 0;
    bool runHit  = Keys::hit(Keys::RUN) != 0;

    if (g_tool == C_RES || g_tool == C_IND) {
        bool isInd = (g_tool == C_IND);
        uint8_t nb = g_c5Band ? 5 : 4;
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + nb - 1) % nb); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % nb); g_dirty = true; }
        if (autoHit || runHit)      { g_c5Band = !g_c5Band; if (g_idx >= (g_c5Band ? 5 : 4)) g_idx = 0; g_dirty = true; }
        if (d || okS) {
            int8_t s = d ? d : 1;
            uint8_t dc = g_c5Band ? 3 : 2;
            uint8_t* dig = isInd ? g_iDig : g_rDig;
            uint8_t& mult = isInd ? g_iMult : g_rMult;
            uint8_t& tol  = isInd ? g_iTol  : g_rTol;
            if (g_idx < dc)       dig[g_idx] = (uint8_t)((dig[g_idx] + 10 + s) % 10);
            else if (g_idx == dc) mult = (uint8_t)((mult + 12 + s) % 12);
            else                  tol  = (uint8_t)((tol + 8 + s) % 8);
            g_dirty = true;
        }
    } else if (g_tool == C_VAL2COL) {
        uint8_t nb = g_c5Band ? 5 : 4;
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + nb - 1) % nb); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % nb); g_dirty = true; }
        if (autoHit || runHit)      { g_c5Band = !g_c5Band; if (g_idx >= (g_c5Band ? 5 : 4)) g_idx = 0; g_dirty = true; }
        if (d || okS) {
            int8_t s = d ? d : 1;
            uint8_t dc = g_c5Band ? 3 : 2;
            if (g_idx < dc)       g_vDig[g_idx] = (uint8_t)((g_vDig[g_idx] + 10 + s) % 10);
            else if (g_idx == dc) g_vDec = (uint8_t)((g_vDec + 8 + s) % 8);
            else                  g_vTol = (uint8_t)((g_vTol + 8 + s) % 8);
            g_dirty = true;
        }
    } else if (g_tool == C_SMD) {
        uint8_t nf = g_smdMode == 1 ? 5 : (g_smdMode == 0 ? 4 : 3);
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + nf - 1) % nf); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % nf); g_dirty = true; }
        if (autoHit || runHit)      { g_smdMode = (uint8_t)((g_smdMode + 1) % 4); g_idx = 0; g_dirty = true; }
        if (d || okS) {
            int8_t s = d ? d : 1;
            if (g_idx == nf - 1) g_smdPkg = (uint8_t)((g_smdPkg + 5 + s) % 5);
            else if (g_smdMode == 3) {
                if (g_idx == 0) g_smdEia = (uint8_t)((g_smdEia + 96 + s) % 96);
                else            g_smdMult = (uint8_t)((g_smdMult + 8 + s) % 8);
            } else {
                if (g_idx == 0)      g_smdA = (uint8_t)((g_smdA + 10 + s) % 10);
                else if (g_idx == 1) g_smdB = (uint8_t)((g_smdB + 10 + s) % 10);
                else if (g_idx == 2) g_smdC = (uint8_t)((g_smdC + 10 + s) % 10);
                else                 g_smdD = (uint8_t)((g_smdD + 7 + s) % 7);
            }
            g_dirty = true;
        }
    } else if (g_tool == C_CAP) {
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + 3) % 4); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % 4); g_dirty = true; }
        if (d || okS) {
            int8_t s = d ? d : 1;
            if (g_idx == 0)      g_capA = (uint8_t)((g_capA + 10 + s) % 10);
            else if (g_idx == 1) g_capB = (uint8_t)((g_capB + 10 + s) % 10);
            else if (g_idx == 2) g_capC = (uint8_t)((g_capC + 8 + s) % 8);
            else                 g_capTol = (uint8_t)((g_capTol + 4 + s) % 4);
            g_dirty = true;
        }
    } else if (g_tool == C_INDCODE) {
        uint8_t nf = g_icMode ? 2 : 3;
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + nf - 1) % nf); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % nf); g_dirty = true; }
        if (autoHit || runHit)      { g_icMode = !g_icMode; g_idx = 0; g_dirty = true; }
        if (d || okS) {
            int8_t s = d ? d : 1;
            if (g_idx == 0)      g_icA = (uint8_t)((g_icA + 10 + s) % 10);
            else if (g_idx == 1) g_icB = (uint8_t)((g_icB + 10 + s) % 10);
            else                 g_icC = (uint8_t)((g_icC + 7 + s) % 7);
            g_dirty = true;
        }
    } else if (g_tool == C_SERPAR) {
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + 2) % 3); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % 3); g_dirty = true; }
        if (autoHit || runHit)      { g_spPar = !g_spPar; g_dirty = true; }
        if (okS) {
            if (g_idx == 2 && !g_spUseR3) g_spUseR3 = true;
            else { g_spU[g_idx] = (uint8_t)((g_spU[g_idx] + 1) % 3); if (g_idx == 2 && g_spU[2] == 0) g_spUseR3 = false; }
            g_dirty = true;
        }
        if (d) {
            int32_t v = (int32_t)g_spR[g_idx] + d * (g_spR[g_idx] >= 100 ? 50 : 10);
            if (v < 1) v = 1;
            if (v > 999) v = 999;
            g_spR[g_idx] = (uint16_t)v;
            if (g_idx == 2) g_spUseR3 = true;
            g_dirty = true;
        }
    } else if (g_tool == C_OHM) {
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + 1) % 2); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % 2); g_dirty = true; }
        if (autoHit || runHit)      { g_ohmMode = (uint8_t)((g_ohmMode + 1) % 4); g_idx = 0; g_dirty = true; }
        if (d || okS) {
            int32_t mul = okS ? 10 : 1;
            int32_t s = d ? d : 1;
            auto bump = [&](uint32_t& x, uint32_t step, uint32_t lo, uint32_t hi) {
                int64_t nx = (int64_t)x + (int64_t)s * step * mul;
                if (nx < (int64_t)lo) nx = lo;
                if (nx > (int64_t)hi) nx = hi;
                x = (uint32_t)nx;
            };
            if (g_ohmMode == 0) { if (g_idx == 0) bump(g_ohmI, 10, 1, 20000); else bump(g_ohmR, 10, 1, 100000); }
            else if (g_ohmMode == 1) { if (g_idx == 0) bump(g_ohmV, 500, 100, 100000); else bump(g_ohmR, 10, 1, 100000); }
            else if (g_ohmMode == 2) { if (g_idx == 0) bump(g_ohmV, 500, 100, 100000); else bump(g_ohmI, 10, 1, 20000); }
            else { if (g_idx == 0) bump(g_ohmP, 250, 10, 100000); else bump(g_ohmR, 10, 1, 100000); }
            g_dirty = true;
        }
    } else if (g_tool == C_VDROP) {
        uint8_t nf = g_vdDiv ? 3 : 4;
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + nf - 1) % nf); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % nf); g_dirty = true; }
        if (autoHit || runHit)      { g_vdDiv = !g_vdDiv; g_idx = 0; g_dirty = true; }
        if (d || okS) {
            int8_t s = d ? d : 1;
            if (!g_vdDiv) {
                if (g_idx == 0)      { int32_t v = g_vdV + s * 10; g_vdV = (uint16_t)(v < 10 ? 10 : v > 600 ? 600 : v); }
                else if (g_idx == 1) { int32_t v = g_vdI + s * 5;  g_vdI = (uint16_t)(v < 1 ? 1 : v > 500 ? 500 : v); }
                else if (g_idx == 2) { int32_t v = g_vdLen + s;    g_vdLen = (uint16_t)(v < 1 ? 1 : v > 200 ? 200 : v); }
                else                 g_vdAwgIdx = (uint8_t)((g_vdAwgIdx + 11 + s) % 11);
            } else {
                if (g_idx == 0)      { int32_t v = g_dvVin + s * 10; g_dvVin = (uint16_t)(v < 10 ? 10 : v > 600 ? 600 : v); }
                else if (g_idx == 1) { int32_t v = g_dvR1 + s * 10;  g_dvR1 = (uint16_t)(v < 1 ? 1 : v > 1000 ? 1000 : v); }
                else                 { int32_t v = g_dvR2 + s * 10;  g_dvR2 = (uint16_t)(v < 1 ? 1 : v > 1000 ? 1000 : v); }
            }
            g_dirty = true;
        }
    } else if (g_tool == C_BATT) {
        if (runHit)                 { g_battCurveFull = true; g_dirty = true; }
        if (Keys::hit(Keys::LEFT))  { g_idx = (uint8_t)((g_idx + 3) % 4); g_dirty = true; }
        if (Keys::hit(Keys::RIGHT)) { g_idx = (uint8_t)((g_idx + 1) % 4); g_dirty = true; }
        if (d || okS) {
            int8_t s = d ? d : 1;
            if (g_idx == 0)      { int32_t v = g_bMah + s * (okS ? 500 : 100); g_bMah = (uint16_t)(v < 100 ? 100 : v > 30000 ? 30000 : v); }
            else if (g_idx == 1) { int32_t v = g_bMa + s * (okS ? 200 : 50);   g_bMa  = (uint16_t)(v < 10 ? 10 : v > 15000 ? 15000 : v); }
            else if (g_idx == 2) g_bVoltIdx = (uint8_t)((g_bVoltIdx + 7 + s) % 7);
            else                 g_bChem    = (uint8_t)((g_bChem + 6 + s) % 6);
            g_dirty = true;
        }
    }

    if (g_dirty) draw(tft);
    return true;
}

}  // namespace EspCalc
