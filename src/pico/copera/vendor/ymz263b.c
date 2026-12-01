/* SPDX-License-Identifier: GPL-3.0-or-later
 * Derived from libretro/blastem, revision
 * 2230addc4dd74dd094fd264987fd808abba32d0e, ymz263b.c/h.
 * Original pinned files and hashes: .research/desktop/deps/blastem-audio.
 * Explicit local changes documented in ../README.md. GPL v3 or later; COPYING.
 */
#include <string.h>
#include "ymz263b.h"

enum {
	YMZ_SELT,
	YMZ_LSI_TEST,
	YMZ_TIMER0_LOW,
	YMZ_TIMER0_HIGH,
	YMZ_TIMER_BASE,
	YMZ_TIMER1,
	YMZ_TIMER2_LOW,
	YMZ_TIMER2_HIGH,
	YMZ_TIMER_CTRL,
	YMZ_PCM_PLAY_CTRL,
	YMZ_PCM_VOL,
	YMZ_PCM_DATA,
	YMZ_PCM_CTRL,
	YMZ_MIDI_CTRL,
	YMZ_MIDI_DATA
};

//YMZ_SELT
#define BIT_SELT    0x01

//YMZ_TIMER_CTRL
#define BIT_ST0     0x01
#define BIT_ST1     0x02
#define BIT_ST2     0x04
#define BIT_STBC    0x08
#define BIT_T0_MSK  0x10
#define BIT_T1_MSK  0x20
#define BIT_T2_MSK  0x40

#define TIMER_RUN_MASK (BIT_ST0|BIT_ST1|BIT_ST2)
#define TIMER_INT_MASK (BIT_T0_MSK|BIT_T1_MSK|BIT_T2_MSK)

//YMZ_PCM_PLAY_CTRL
#define BIT_ADP_ST  0x01
#define BIT_PLY_REC 0x02
#define BIT_PCM     0x04
#define BIT_PAN_L   0x20
#define BIT_PAN_R   0x40
#define BIT_ADP_RST 0x80

//YMZ_PCM_FIFO_CTRL
#define BIT_DMA_ENB 0x01
#define BIT_MSK_FIF 0x02
#define BIT_DMA_MOD 0x80

//YMZ_MIDI_CTRL
#define BIT_MSK_RRQ 0x01
#define BIT_MRC_RST 0x02
#define BIT_MSK_TRQ 0x04
#define BIT_MTR_RST 0x08
#define BIT_MSK_MOV 0x10
#define BIT_MSK_POV 0x20

#define STATUS_FIF1 0x01
#define STATUS_FIF2 0x02
#define STATUS_RRQ  0x04
#define STATUS_TRQ  0x08
#define STATUS_T0   0x10
#define STATUS_T1   0x20
#define STATUS_T2   0x40
#define STATUS_OV   0x80

#define TIMER_DIVIDER 32
#define MIDI_BYTE_DIVIDER 170
#define PCM_BASE_DIVIDER 12

#define FIFO_EMPTY 255
void ymz263b_init(ymz263b *ymz, uint32_t master_clock, uint32_t clock_divider)
{
	memset(ymz, 0, sizeof(*ymz));
	ymz->clock_inc = clock_divider * TIMER_DIVIDER;
	(void)master_clock;
	ymz->base_regs[YMZ_SELT] = 1;
	ymz->pcm[0].regs[0] = BIT_ADP_RST;
	ymz->pcm[1].regs[0] = BIT_ADP_RST;
	ymz->pcm[0].counter = 1;
	ymz->pcm[0].fifo_read = FIFO_EMPTY;
    ymz->pcm[0].fifo_count = ymz->pcm[0].read_nibble = ymz->pcm[0].write_nibble = 0;
	ymz->pcm[1].counter = 1;
	ymz->pcm[1].fifo_read = FIFO_EMPTY;
    ymz->pcm[1].fifo_count = ymz->pcm[1].read_nibble = ymz->pcm[1].write_nibble = 0;
	ymz->midi_regs[0] = BIT_MTR_RST | BIT_MRC_RST;
	ymz->midi_trs.read = ymz->midi_rcv.read = FIFO_EMPTY;
	ymz->status = 0;
	ymz->pcm_counter = PCM_BASE_DIVIDER;
}

static uint8_t fifo_empty(ymz_midi_fifo *fifo)
{
	return fifo->read == FIFO_EMPTY;
}

static uint8_t fifo_read(ymz_midi_fifo *fifo)
{
	if (fifo->read == FIFO_EMPTY) return 0xFF;
	uint8_t ret = fifo->fifo[fifo->read++];
	fifo->read &= 15;
	if (fifo->read == fifo->write) {
		fifo->read = FIFO_EMPTY;
	}
	return ret;
}

static uint8_t fifo_write(ymz_midi_fifo *fifo, uint8_t value)
{
	uint8_t overflow = fifo->read == fifo->write;
	if (overflow) return 1;
	if (fifo->read == FIFO_EMPTY) {
		fifo->read = fifo->write;
	}
	fifo->fifo[fifo->write++] = value;
	fifo->write &= 15;
	return overflow;
}

/* Nibble-counted FIFOs distinguish completely full from completely empty and
 * preserve partially written ADPCM bytes when the CPU reads them. */
static uint16_t pcm_fifo_read(ymz263b_pcm *pcm, uint8_t nibbles)
{
    uint16_t ret = 0;
    while (nibbles--) {
        ret <<= 4;
        if (!pcm->fifo_count) {
            continue;
        }
        unsigned pos = pcm->read_nibble;
        ret |= (pcm->fifo[pos >> 1] >> ((pos & 1) ? 0 : 4)) & 15;
        pcm->read_nibble = (pos + 1) & 255;
        --pcm->fifo_count;
    }
    return ret;
}

static uint8_t pcm_fifo_write(ymz263b_pcm *pcm, uint8_t nibbles, uint16_t value)
{
    uint8_t overflow = 0;
    value = (uint16_t)(value << ((4 - nibbles) * 4));
    while (nibbles--) {
        if (pcm->fifo_count == 256) {
            overflow = 1;
        } else {
            unsigned pos = pcm->write_nibble;
            unsigned shift = (pos & 1) ? 0 : 4;
            pcm->fifo[pos >> 1] = (uint8_t)((pcm->fifo[pos >> 1] & ~(15u << shift))
                | ((value >> 12) << shift));
            pcm->write_nibble = (pos + 1) & 255;
            ++pcm->fifo_count;
        }
        value = (uint16_t)(value << 4);
    }
    return overflow;
}

static uint16_t pcm_fifo_free(ymz263b_pcm *pcm)
{
    return (256 - pcm->fifo_count) / 2;
}

/* Yamaha YMZ280B's documented compatibility is the same inference used in
 * upstream's decoder. Encoding chooses the closest of the 16 decoder results.
 * Exact YMZ263B silicon ADC/ADPCM rounding is not established. */
static int32_t adpcm_result(ymz263b_pcm *pcm, unsigned code)
{
    int32_t delta = (int32_t)((((code & 7) * 2 + 1) * pcm->adpcm_step) >> 3);
    int32_t value = ((int16_t)pcm->output * 254) >> 8;
    if (delta > 32767) delta = 32767;
    value += (code & 8) ? -delta : delta;
    if (value > 32767) value = 32767;
    if (value < -32768) value = -32768;
    return value;
}

static uint8_t adpcm_encode(ymz263b_pcm *pcm, int16_t input)
{
    unsigned best = 0;
    int32_t error = 0x7fffffff;
    static const uint16_t adjust[8] = {230,230,230,230,307,409,512,614};
    for (unsigned code = 0; code < 16; ++code) {
        int32_t distance = adpcm_result(pcm, code) - input;
        if (distance < 0) distance = -distance;
        if (distance < error) {
            error = distance;
            best = code;
        }
    }
    pcm->output = (uint16_t)adpcm_result(pcm, best);
    int32_t step = (pcm->adpcm_step * adjust[best & 7]) >> 8;
    if (step > 24576) step = 24576;
    if (step < 127) step = 127;
    pcm->adpcm_step = (uint16_t)step;
    return (uint8_t)best;
}

static uint8_t pcm_dividers[] = {1, 2, 4, 6, 8};
static void ymz263b_pcm_run(ymz263b *ymz, ymz263b_pcm *pcm, int16_t *output)
{
	if ((pcm->regs[0] & (BIT_ADP_RST|BIT_ADP_ST)) != BIT_ADP_ST) {
		//PCM channel is either in reset or not started
		return;
	}
	pcm->counter--;
	if (!pcm->counter) {
		uint8_t fs = pcm->regs[0] >> 3 & 3;
		if (!(pcm->regs[0] & BIT_PCM)) {
			//ADPCM can't use 44.1 kHz, but gains 5.5125 kHz
			fs++;
		}
		pcm->counter = pcm_dividers[fs];
        unsigned format = (pcm->regs[3] >> 5) & 3;
        uint8_t nibbles = 1;
        if (pcm->regs[0] & BIT_PCM) {
            /* Toolkit 7-44/45: both 12-bit formats consume TWO bytes.
             * Format3 is reserved; never invent a 4-bit PCM transfer. */
            if (format == 3) return;
            nibbles = format ? 4 : 2;
        }
		//adlib driver sets SELF to 5 for playback to trigger int "when less than 32 bytes in fifo" aka 96 bytes free
		//adlib driver sets SELF to 3 for recording to trigger int "when more than 64 bytes in fifo" aka 64 bytes free
		uint8_t fifo_threshold = ((pcm->regs[3] >> 2 & 7) + 1) << 4;
		if (pcm->regs[0] & BIT_PLY_REC) {
			//Playback mode
			if (pcm->fifo_count < nibbles) {
                ymz->status |= STATUS_OV;
                ymz->pcm_overflow = 1;
            }
            uint16_t sample = pcm_fifo_read(pcm, nibbles);
            if (pcm->regs[0] & BIT_PCM) {
                switch (format) {
                case 0:
                    sample <<= 4;
                    break;
                case 1:
                    /* First byte: low8; second byte: sign-extended high4. */
                    sample = (uint16_t)((sample >> 8) | ((sample & 15) << 8));
                    break;
                default:
                    /* First byte: low4 in upper nibble; second: high8. */
                    sample = (uint16_t)(((sample & 255) << 4) | (sample >> 12));
                    break;
                }
                if (!(ymz->base_regs[YMZ_SELT] & BIT_SELT)) sample ^= 0x800;
                pcm->output = (sample & 0x800) ? (sample | 0xF000) : (sample & 0xFFF);
			} else {
				//This uses superctr's YMZ280B decoder as a reference
				//That chip has 16-bit output, but supposedly is compatible
				//with ADPCM data from the YM263B
				//Currently I'm 'calculating as 16-bit internally and
				//truncating to 12-bit on output
				uint16_t mag = sample & 7;
				int32_t delta = (((mag << 1) + 1) * pcm->adpcm_step) >> 3;
				if (delta > 0x7FFF) {
					delta = 0x7FFF;
				}
				if (sample & 8) {
					delta = -delta;
				}
				int32_t value = ((int16_t)pcm->output);
				value = (value * 254) >> 8;
				value += delta;
				if (value > 0x7FFF) {
					value = 0x7FFF;
				} else if (value < -0x8000) {
					value = -0x8000;
				}
				pcm->output = value;

				static const uint16_t step_adjust[8] = {
					230, 230, 230, 230, 307, 409, 512, 614
				};
				int32_t step = (pcm->adpcm_step * step_adjust[mag]) >> 8;
				if (step > 24576) {
					step = 24576;
				} else if (step < 127) {
					step = 127;
				}
				pcm->adpcm_step = step;
			}
			if (pcm_fifo_free(pcm) > fifo_threshold) {
				ymz->status |= pcm == &ymz->pcm[0] ? STATUS_FIF1 : STATUS_FIF2;
			}
		} else {
            /* Deterministic ADC input, silence when the caller supplies none. */
            int16_t input = ymz->input ? ymz->input(ymz->opaque) : 0;
            uint16_t encoded;
            if (pcm->regs[0] & BIT_PCM) {
                uint16_t sample12 = (uint16_t)input >> 4;
                if (!(ymz->base_regs[YMZ_SELT] & BIT_SELT)) sample12 ^= 0x800;
                switch (format) {
                case 0:
                    encoded = sample12 >> 4;
                    break;
                case 1:
                    encoded = (uint16_t)(((sample12 & 255) << 8)
                        | (sample12 >> 8) | ((sample12 & 0x800) ? 0xF0 : 0));
                    break;
                default:
                    encoded = (uint16_t)(((sample12 & 15) << 12) | (sample12 >> 4));
                    break;
                }
            } else {
                encoded = adpcm_encode(pcm, input);
            }
            if (pcm_fifo_write(pcm, nibbles, encoded)) {
                ymz->status |= STATUS_OV;
                ymz->pcm_overflow = 1;
            }
			if (pcm_fifo_free(pcm) < fifo_threshold) {
				ymz->status |= pcm == &ymz->pcm[0] ? STATUS_FIF1 : STATUS_FIF2;
			}
		}

	}

	if (pcm->regs[0] & BIT_PLY_REC) {
		int16_t value = pcm->output;
		if (!(pcm->regs[0] & BIT_PCM)) {
			value >>= 4;
		}
        /* Toolkit 7-43 documents 00=min, FF=max. Linear interpolation
         * implements these endpoints; the silicon attenuation curve has
         * not been measured and is an explicit model assumption. */
        value = (int16_t)((int32_t)value * pcm->regs[1] / 255);
		if (pcm->regs[0] & BIT_PAN_L) {
			output[0] += value;
		}
		if (pcm->regs[0] & BIT_PAN_R) {
			output[1] += value;
		}
	}
}

void ymz263b_run(ymz263b *ymz, uint32_t target_cycle)
{
	uint8_t timer_ctrl = ymz->base_regs[YMZ_TIMER_CTRL];
	for (; ymz->cycle < target_cycle; ymz->cycle += ymz->clock_inc)
	{
		if (timer_ctrl & BIT_ST0) {
			ymz->timers[0]--;
			if (!ymz->timers[0]) {
				ymz->timers[0] = ymz->base_regs[YMZ_TIMER0_HIGH] << 8 | ymz->base_regs[YMZ_TIMER0_LOW];
				ymz->status |= STATUS_T0;
			}
		}
		if (timer_ctrl & BIT_STBC) {
			ymz->timers[3]--;
			ymz->timers[3] &= 0xFFF;
			if (!ymz->timers[3]) {
				ymz->timers[3] = ymz->base_regs[YMZ_TIMER1] << 8 & 0xF00;
				ymz->timers[3] |= ymz->base_regs[YMZ_TIMER_BASE];

				if (timer_ctrl & BIT_ST1) {
					ymz->timers[1] = (ymz->timers[1] - 1) & 15;
					if (!ymz->timers[1]) {
						ymz->timers[1] = ymz->base_regs[YMZ_TIMER1] >> 4;
						ymz->status |= STATUS_T1;
					}
				}

				if (timer_ctrl & BIT_ST2) {
					ymz->timers[2]--;
					if (!ymz->timers[2]) {
						ymz->timers[2] = ymz->base_regs[YMZ_TIMER2_HIGH] << 8 | ymz->base_regs[YMZ_TIMER2_LOW];
						ymz->status |= STATUS_T2;
					}
				}
			}
		}
		if (!(ymz->midi_regs[0] & BIT_MTR_RST) && !fifo_empty(&ymz->midi_trs)) {
			if (ymz->midi_transmit) {
				--ymz->midi_transmit;
			} else {
				ymz->midi_transmit = MIDI_BYTE_DIVIDER - 1;
				//TODO: send this byte to MIDI device
				(void)fifo_read(&ymz->midi_trs);
				if (fifo_empty(&ymz->midi_trs)) {
					ymz->status |= STATUS_TRQ;
				}
			}
		}
		ymz->pcm_counter--;
		if (!ymz->pcm_counter) {
			ymz->pcm_counter = PCM_BASE_DIVIDER;
			int16_t output[2] = {0, 0};
			ymz263b_pcm_run(ymz, &ymz->pcm[0], output);
			ymz263b_pcm_run(ymz, &ymz->pcm[1], output);
			if (ymz->sample) ymz->sample(ymz->opaque, output[0], output[1]);
		}
	}
}

void ymz263b_address_write(ymz263b *ymz, uint8_t value)
{
	ymz->address = value;
}

void ymz263b_data_write(ymz263b *ymz, uint32_t channel, uint8_t value)
{
    if (ymz->address > YMZ_MIDI_DATA) return;
	if (channel) {
		if (ymz->address >= YMZ_PCM_PLAY_CTRL && ymz->address < YMZ_MIDI_CTRL) {
			if (ymz->address == YMZ_PCM_PLAY_CTRL) {
				if (((value ^ ymz->pcm[1].regs[0]) & ymz->pcm[1].regs[0]) & BIT_ADP_RST) {
					//Perform reset on falling edge of reset bit
					ymz->pcm[1].counter = 1;
					ymz->pcm[1].fifo_read = FIFO_EMPTY;
    ymz->pcm[1].fifo_count = ymz->pcm[1].read_nibble = ymz->pcm[1].write_nibble = 0;
					ymz->pcm[1].nibble = ymz->pcm[1].nibble_write = 0;
					ymz->pcm[1].output = 0;
					ymz->pcm[1].adpcm_step = 127;
                ymz->status &= ~STATUS_FIF2;
				}
			}
			ymz->pcm[1].regs[ymz->address - YMZ_PCM_PLAY_CTRL] = value;
			if (ymz->address == YMZ_PCM_DATA) {
				if (pcm_fifo_write(&ymz->pcm[1], 2, value)) { ymz->status |= STATUS_OV; ymz->pcm_overflow = 1; }
			}
		}
	} else {
		if (ymz->address < YMZ_PCM_PLAY_CTRL) {
			if (ymz->address == YMZ_TIMER_CTRL) {
				uint8_t newly_set = (ymz->base_regs[ymz->address] ^ value) & value;
				if (newly_set & BIT_ST0) {
					ymz->timers[0] = ymz->base_regs[YMZ_TIMER0_HIGH] << 8 | ymz->base_regs[YMZ_TIMER0_LOW];
				}
				if (newly_set & BIT_ST1) {
					ymz->timers[1] = ymz->base_regs[YMZ_TIMER1] >> 4;
				}
				if (newly_set & BIT_ST2) {
					ymz->timers[2] = ymz->base_regs[YMZ_TIMER2_HIGH] << 8 | ymz->base_regs[YMZ_TIMER2_LOW];
				}
				if (newly_set & BIT_STBC) {
					ymz->timers[3] = (ymz->base_regs[YMZ_TIMER1] << 8 | ymz->base_regs[YMZ_TIMER_BASE]) & 0xFFF;
				}
			}
			ymz->base_regs[ymz->address] = value;
		} else if (ymz->address < YMZ_MIDI_CTRL) {
			if (ymz->address == YMZ_PCM_PLAY_CTRL && (((value ^ ymz->pcm[0].regs[0]) & ymz->pcm[0].regs[0]) & BIT_ADP_RST)) {
				//Perform reset on falling edge of reset bit
				ymz->pcm[0].counter = 1;
				ymz->pcm[0].fifo_read = FIFO_EMPTY;
    ymz->pcm[0].fifo_count = ymz->pcm[0].read_nibble = ymz->pcm[0].write_nibble = 0;
				ymz->pcm[0].nibble = ymz->pcm[0].nibble_write = 0;
				ymz->pcm[0].output = 0;
				ymz->pcm[0].adpcm_step = 127;
                ymz->status &= ~STATUS_FIF1;
			}
			ymz->pcm[0].regs[ymz->address - YMZ_PCM_PLAY_CTRL] = value;
			if (ymz->address == YMZ_PCM_DATA) {
				if (pcm_fifo_write(&ymz->pcm[0], 2, value)) { ymz->status |= STATUS_OV; ymz->pcm_overflow = 1; }
			}
		} else {
            ymz->midi_regs[ymz->address - YMZ_MIDI_CTRL] = value;
            if (ymz->address == YMZ_MIDI_CTRL) {
                if (value & BIT_MRC_RST) {
                    ymz->midi_rcv.read = FIFO_EMPTY;
                    ymz->midi_rcv.write = 0;
                    ymz->status &= ~STATUS_RRQ;
                }
                if (value & BIT_MTR_RST) {
                    ymz->midi_trs.read = FIFO_EMPTY;
                    ymz->midi_trs.write = 0;
                    ymz->midi_transmit = 0;
                    ymz->status &= ~STATUS_TRQ;
                }
            }
			if (ymz->address == YMZ_MIDI_DATA) {
				ymz->status &= ~STATUS_TRQ;
				if (fifo_empty(&ymz->midi_trs)) {
					ymz->midi_transmit = MIDI_BYTE_DIVIDER - 1;
				}
                if (!(ymz->midi_regs[0] & BIT_MTR_RST)
                    && fifo_write(&ymz->midi_trs, value)) {
                    ymz->status |= STATUS_OV;
                    ymz->midi_overflow = 1;
                }
			}
		}
	}
}

uint8_t ymz263b_data_read(ymz263b *ymz, uint32_t channel)
{
    if (ymz->address > YMZ_MIDI_DATA) return 0xFF;
    /* Write-only register readback retained from upstream for compatibility. */
	if (channel) {
		if (ymz->address >= YMZ_PCM_PLAY_CTRL && ymz->address < YMZ_MIDI_CTRL) {
			if (ymz->address == YMZ_PCM_DATA) {
				return pcm_fifo_read(&ymz->pcm[1], 2);
			}
			return ymz->pcm[1].regs[ymz->address - YMZ_PCM_PLAY_CTRL];
		}
	} else {
		if (ymz->address < YMZ_PCM_PLAY_CTRL) {
            if (ymz->address == YMZ_TIMER2_LOW) {
                ymz->timer2_latch = ymz->timers[2];
                return (uint8_t)ymz->timer2_latch;
            }
            if (ymz->address == YMZ_TIMER2_HIGH)
                return (uint8_t)(ymz->timer2_latch >> 8);
			return ymz->base_regs[ymz->address];
		} else if (ymz->address < YMZ_MIDI_CTRL) {
			if (ymz->address == YMZ_PCM_DATA) {
				return pcm_fifo_read(&ymz->pcm[0], 2);
			}
			return ymz->pcm[0].regs[ymz->address - YMZ_PCM_PLAY_CTRL];
        } else {
            if (ymz->address == YMZ_MIDI_DATA) {
                uint8_t value = fifo_read(&ymz->midi_rcv);
                if (fifo_empty(&ymz->midi_rcv)) ymz->status &= ~STATUS_RRQ;
                return value;
            }
            return ymz->midi_regs[ymz->address - YMZ_MIDI_CTRL];
        }
	}
	return 0XFF;
}

uint8_t ymz263b_status_read(ymz263b *ymz)
{
	uint8_t ret = ymz->status;
    /* Event latches are acknowledged by status read, including MIDI.
     * Toolkit7-46 describes a TX-empty event and a received-byte event,
     * not continuously reasserted FIFO levels. This preserves upstream's
     * acknowledge model; leaving TRQ asserted starves Copera IRQ handlers. */
    ymz->status = 0;
    ymz->pcm_overflow = ymz->midi_overflow = 0;
	return ret;
}


void ymz263b_midi_receive(ymz263b *ymz, uint8_t value)
{
    if (ymz->midi_regs[0] & BIT_MRC_RST) return;
    if (fifo_write(&ymz->midi_rcv, value)) {
        ymz->status |= STATUS_OV;
        ymz->midi_overflow = 1;
    } else {
        ymz->status |= STATUS_RRQ;
    }
}

int ymz263b_irq_pending(const ymz263b *ymz)
{
    uint8_t enabled = (~ymz->base_regs[YMZ_TIMER_CTRL]) & TIMER_INT_MASK;
    uint8_t midi = ymz->midi_regs[0];
    if (!(ymz->pcm[0].regs[3] & BIT_MSK_FIF)) enabled |= STATUS_FIF1;
    if (!(ymz->pcm[1].regs[3] & BIT_MSK_FIF)) enabled |= STATUS_FIF2;
    if (!(midi & (BIT_MRC_RST | BIT_MSK_RRQ))) enabled |= STATUS_RRQ;
    if (!(midi & (BIT_MTR_RST | BIT_MSK_TRQ))) enabled |= STATUS_TRQ;
    if ((ymz->pcm_overflow && !(midi & BIT_MSK_POV))
        || (ymz->midi_overflow && !(midi & BIT_MSK_MOV))) enabled |= STATUS_OV;
    return (ymz->status & enabled) != 0;
}
