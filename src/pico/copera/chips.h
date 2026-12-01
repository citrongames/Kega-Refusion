/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SPE_COPERA_CHIPS_H
#define SPE_COPERA_CHIPS_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CoperaChips CoperaChips;

/* All scheduling uses console master ticks, independent of audio delivery.
 * Initial chip clocks are provisional typical values: YMZ263B 16934400 Hz,
 * YMF262 14318180 Hz. No measured Copera board clocks are currently available. */
CoperaChips *copera_chips_init(uint32_t master_hz);
void copera_chips_reset(CoperaChips *chips);
void copera_chips_free(CoperaChips *chips);
/* Reset required when changing clocks; zero arguments are rejected. */
int copera_chips_set_clocks(CoperaChips *chips, uint32_t master_hz,
                            uint32_t ymz_hz, uint32_t opl_hz);
void copera_chips_run(CoperaChips *chips, uint64_t delta_master_ticks);
uint64_t copera_chips_elapsed_ticks(const CoperaChips *chips);

void copera_chips_ymz_address_write(CoperaChips *chips, uint8_t value);
void copera_chips_ymz_data_write(CoperaChips *chips, unsigned channel, uint8_t value);
uint8_t copera_chips_ymz_data_read(CoperaChips *chips, unsigned channel);
/* Reading acknowledges all YMZ latched events, including MIDI requests. */
uint8_t copera_chips_ymz_status_read(CoperaChips *chips);
/* OPL ports 0/2 are address banks, 1/3 data. Invalid status ports return FF. */
void copera_chips_opl_write(CoperaChips *chips, unsigned port, uint8_t value);
uint8_t copera_chips_opl_read(CoperaChips *chips, unsigned port);
/* Confirmed console IRQ2 source: YMZ only. OPL IRQ wiring is not established. */
int copera_chips_irq_pending(const CoperaChips *chips);
int copera_chips_opl_irq_pending(const CoperaChips *chips);

/* Direct bounded output into the shared core resampler; no host queues. */
void copera_chips_set_output(CoperaChips *, void (*)(uint64_t,int16_t,int16_t,int16_t,int16_t));
void copera_chips_input_noise(CoperaChips *, int enabled);
unsigned copera_chips_peek(const CoperaChips *, unsigned port);
#define COPERA_STATE_BYTES 8192
int copera_chips_save(CoperaChips *, uint8_t *);
int copera_chips_load(CoperaChips *, const uint8_t *);
#ifdef __cplusplus
}
#endif
#endif
