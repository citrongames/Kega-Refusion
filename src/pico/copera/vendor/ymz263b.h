/* SPDX-License-Identifier: GPL-3.0-or-later
 * Derived from libretro/blastem, revision
 * 2230addc4dd74dd094fd264987fd808abba32d0e, ymz263b.c/h.
 * Original pinned files and hashes: .research/desktop/deps/blastem-audio.
 * Explicit local changes documented in ../README.md. GPL v3 or later; COPYING.
 */
#ifndef YMZ263B_H_
#define YMZ263B_H_

#include <stdint.h>


typedef struct {
	uint16_t output;
	uint16_t adpcm_step;
	uint8_t  fifo[128];
	uint16_t fifo_count;
	uint16_t read_nibble;
	uint16_t write_nibble;
	uint8_t  fifo_read;
	uint8_t  fifo_write;

	uint8_t  regs[4];
	uint8_t  counter;
	uint8_t  nibble;
	uint8_t  nibble_write;
} ymz263b_pcm;

typedef struct {
	uint8_t fifo[16];
	uint8_t read;
	uint8_t write;
} ymz_midi_fifo;

typedef struct {
	void *opaque;
	void (*sample)(void *, int16_t, int16_t);
	int16_t (*input)(void *);
	uint8_t pcm_overflow;
	uint8_t midi_overflow;
	ymz263b_pcm   pcm[2];
	ymz_midi_fifo midi_rcv;
	ymz_midi_fifo midi_trs;

	uint32_t      clock_inc;
	uint32_t      cycle;

	uint16_t      timers[4];
	uint16_t      timer2_latch;

	uint16_t      status;

	uint8_t       base_regs[9];
	uint8_t       midi_regs[2];
	uint8_t       address;
	uint8_t       midi_transmit;
	uint8_t       pcm_counter;
} ymz263b;

void ymz263b_init(ymz263b *ymz, uint32_t master_clock, uint32_t clock_divider);
void ymz263b_run(ymz263b *ymz, uint32_t target_cycle);
void ymz263b_address_write(ymz263b *ymz, uint8_t value);
void ymz263b_data_write(ymz263b *ymz, uint32_t channel, uint8_t value);
uint8_t ymz263b_data_read(ymz263b *ymz, uint32_t channel);
uint8_t ymz263b_status_read(ymz263b *ymz);

int ymz263b_irq_pending(const ymz263b *ymz);
void ymz263b_midi_receive(ymz263b *ymz, uint8_t value);
#endif //YMZ263B_H_
