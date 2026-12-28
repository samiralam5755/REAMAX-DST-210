// REAMAX ESP Lab: Sapphire Glass launcher hub with Aux UART0 Terminal,
// I2C Scanner, LittleFS Colorful Gallery, 4/5-Band Resistor Calc & Aux PWM.
#ifndef ESPLAB_H
#define ESPLAB_H

#include "Lcd.h"

namespace EspLab {
    void enter(Lcd& tft);
    bool poll(Lcd& tft);                // false: exit back to main menu
    void onI2cResult(const char* line); // {"t":"espi2c","n":2,"d":"0x3C OLED,0x68 DS3231"}
    void onAuxRx(const char* line);     // {"t":"auxrx","baud":115200,"h":"4869"}
    void onAuxBaud(const char* line);   // {"t":"espbaud","baud":9600}
    void onFsList(const char* line);    // {"t":"fslist","freeKb":...,"total":...,"d":"..."}
    void onFsView(const char* line);    // {"t":"fsview","name":"...","kind":"json","off":0,"total":12,"d":"..."}
}

#endif
