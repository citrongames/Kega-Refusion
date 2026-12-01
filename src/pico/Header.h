#pragma once
#include <string.h>

/* The 16-byte console field may identify a manufacturer (SEGA, SEGATOYS,
 * SAMSUNG...) before PICO. Never search titles or arbitrary program bytes. */
static inline int kr_pico_header(const char* header)
{
    for (unsigned i = 0; i <= 12; ++i) {
        if ((!i || header[i - 1] == ' ') && !memcmp(header + i, "PICO", 4) &&
            (i == 12 || header[i + 4] == ' ' || header[i + 4] == 0))
            return 1;
    }
    return !memcmp(header, "IMA IKUNOUJYUKU ", 16) ||
           !memcmp(header, "IMA IKUNOJYUKU  ", 16);
}
