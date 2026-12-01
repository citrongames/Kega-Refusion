#ifndef KR_PICO_DEVICE_H
#define KR_PICO_DEVICE_H
#include <stdint.h>
#include <stddef.h>
#include "PicoInput.h"
#define KR_PICO_COPERA (1u << 12)
#define KR_PICO_STATE_BYTES (2048 + ((kr_pico_profile & KR_PICO_COPERA) ? 8208 : 0))
extern unsigned kr_pico_profile;
extern uint8_t system_hw;
void kr_pico_map(void);
void kr_pico_configure(unsigned profile);
void kr_pico_reset(void);
void kr_pico_sync(unsigned cycles);
void kr_pico_end_frame(unsigned cycles);
void kr_pico_audio_end(unsigned cycles);
unsigned kr_pico_irq(unsigned vdp_level);
unsigned kr_pico_update_irq(unsigned mask);
int kr_pico_ack(unsigned level);
unsigned kr_pico_read8(unsigned address);
unsigned kr_pico_peek(unsigned address);
unsigned kr_pico_read16(unsigned address);
void kr_pico_write8(unsigned address,unsigned data);
void kr_pico_write16(unsigned address,unsigned data);
void kr_pico_save(unsigned char *dst);
int kr_pico_restore(const unsigned char *src);
void kr_pico_input(const uint8_t *input);
#endif
