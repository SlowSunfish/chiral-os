/* This clock counts seconds since 1970. The date takes a little arithmetic. */
#include "arm.h"

struct datetime clock_read(void) {
    u32 s = REG(RTC), days = s / 86400;
    int year = 1970, month = 0;
    static const u8 lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    #define LEAP(y) ((y) % 4 == 0 && ((y) % 100 != 0 || (y) % 400 == 0))
    while (days >= 365u + LEAP(year)) { days -= 365 + LEAP(year); year++; }
    for (;;) {
        u32 n = lengths[month] + (month == 1 && LEAP(year));
        if (days < n) break;
        days -= n;
        month++;
    }
    return (struct datetime){ year, month + 1, (int)days + 1, s / 3600 % 24, s / 60 % 60, s % 60 };
}
