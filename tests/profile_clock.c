#include "savestate.h"

/* Host profile tests use the common record writer without a console clock. */
bool save_clock(uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *hour, uint8_t *minute)
{
    (void)year;
    (void)month;
    (void)day;
    (void)hour;
    (void)minute;
    return false;
}
