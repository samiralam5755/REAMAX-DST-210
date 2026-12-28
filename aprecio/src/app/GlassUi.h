// Shared glossy glass UI primitives driven LIVE by Theme::LIST[0] (0 B RAM overhead)
#pragma once
#include <stdint.h>
#include "Lcd.h"
#include "Theme.h"

namespace GlassUi {

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t lerp565(uint16_t a, uint16_t b, uint8_t num, uint8_t den) {
    if (!den) return a;
    int32_t ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
    int32_t br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    uint16_t r = (uint16_t)(ar + (br - ar) * (int32_t)num / den);
    uint16_t g = (uint16_t)(ag + (bg - ag) * (int32_t)num / den);
    uint16_t bl = (uint16_t)(ab + (bb - ab) * (int32_t)num / den);
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

// Corner inset for smooth rounded box (radius 4..6)
static inline int16_t cornerInset(int16_t y, int16_t h, int16_t r) {
    int16_t d = y < r ? (r - 1 - y) : (y >= h - r ? (y - (h - r)) : -1);
    if (d < 0) return 0;
    if (r >= 6) return (d >= 5) ? 4 : (d >= 3) ? 2 : 1;
    if (r >= 4) return (d >= 3) ? 2 : 1;
    return 1;
}

static inline void panel(Lcd& tft, int16_t x, int16_t y, int16_t w, int16_t h,
                         int16_t r, uint16_t topCol, uint16_t botCol,
                         uint16_t borderCol, uint16_t sheenCol, bool glow) {
    for (int16_t i = 0; i < h; i++) {
        int16_t ins = cornerInset(i, h, r);
        uint16_t c = lerp565(topCol, botCol, (uint8_t)i, (uint8_t)(h > 1 ? h - 1 : 1));
        int16_t lx = x + ins, lw = w - 2 * ins;
        if (lw > 0) tft.drawFastHLine(lx, y + i, lw, c);
    }
    if (sheenCol) tft.drawFastHLine(x + r + 1, y + 1, w - 2 * r - 2, sheenCol);
    tft.drawRoundRect(x, y, w, h, r, borderCol);
    if (glow) tft.drawRoundRect(x + 1, y + 1, w - 2, h - 2, r > 1 ? r - 1 : 1, lerp565(borderCol, TH.text, 1, 3));
}

// Zero-RAM live-reactive color proxies (work both as GlassUi::X and bare X!)
#define RMX_DCOL(NAME, EXPR) \
    struct _Col_##NAME { inline operator uint16_t() const { return (EXPR); } }; \
    static constexpr _Col_##NAME NAME{}

RMX_DCOL(BG_VOID,    TH.bg);
RMX_DCOL(BAR_TOP,    lerp565(TH.bar, TH.trace, 1, 5));
RMX_DCOL(BAR_BOT,    lerp565(TH.bar, TH.bg, 1, 2));
RMX_DCOL(CARD_TOP,   lerp565(TH.bar, TH.sel, 1, 2));
RMX_DCOL(CARD_BOT,   lerp565(TH.bar, TH.bg, 2, 3));
RMX_DCOL(CARD_RIM,   lerp565(TH.line, TH.trace, 1, 2));
RMX_DCOL(CARD_SHEEN, lerp565(TH.trace, TH.text, 1, 3));
RMX_DCOL(SEL_TOP,    lerp565(TH.sel, TH.trace, 1, 4));
RMX_DCOL(SEL_BOT,    lerp565(TH.sel, TH.bar, 1, 3));
RMX_DCOL(SEL_RIM,    TH.trace);
RMX_DCOL(SEL_SHEEN,  lerp565(TH.trace, TH.text, 1, 2));
RMX_DCOL(DIV_LINE,   TH.line);
RMX_DCOL(TXT_WHITE,  TH.text);
RMX_DCOL(TXT_SOFT,   TH.text2);
RMX_DCOL(ACC_CYAN,   TH.trace);
RMX_DCOL(ACC_GREEN,  TH.ok);
RMX_DCOL(ACC_AMBER,  TH.mark);
RMX_DCOL(ACC_PURPLE, lerp565(TH.err, TH.trace, 1, 2));
RMX_DCOL(ACC_PINK,   TH.err);
RMX_DCOL(ACC_SKY,    lerp565(TH.trace, TH.text, 1, 4));
#undef RMX_DCOL

}  // namespace GlassUi
