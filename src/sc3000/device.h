#pragma once
#include "Cartridge.h"

extern unsigned kr_sc_profile;
#define KR_SC_BOARD (kr_sc_profile & KR_SC_BOARD_MASK)
typedef struct {
    uint8_t control, latch[3], keys[11];
} kr_sc_ppi_t;
extern kr_sc_ppi_t kr_sc_ppi;
void kr_sc_reset(void);
unsigned char kr_sc_read(unsigned port);
void kr_sc_write(unsigned port, unsigned char data);
