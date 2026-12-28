#ifndef VERSION_H
#define VERSION_H

#if defined(BOARD_210)
#define FW_NAME     "REAMAX-210"
#define DEV_NAME    "REAMAX-DST-210"
#elif defined(BOARD_510)
#define FW_NAME     "REAMAX-510"
#define DEV_NAME    "REAMAX-DSO-510"
#else
#error "BOARD_210 or BOARD_510 (platformio.ini)"
#endif

#define FW_VERSION  "2.0"
#define FW_AUTHOR   "Samir Alam"
#define FW_CREDIT   ""
#define FW_DATE     __DATE__

#endif
