/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copera chip adapter. The new adapter is GPL-3.0-or-later independently of
 * PicoDrive's restricted files. See COPYING and README.md for source notices.
 */
#include "chips.h"
#include "vendor/ymz263b.h"
#include "vendor/opl3.h"
#include <stdlib.h>
#include <string.h>

#define OUTPUT_RATE 44100u
#define YMZ_CLOCK 16934400u
#define OPL_CLOCK 14318180u
#define YMZ_QUANTUM 32u
#define OPL_SAMPLE_DIVIDER 288u
#define OPL_TIMER1_DIVIDER 1152u
#define OPL_TIMER2_DIVIDER 4608u

struct CoperaChips {
    ymz263b ymz;
    opl3_chip opl;
    uint32_t master_hz, ymz_hz, opl_hz;
    uint64_t elapsed;
    uint64_t ymz_phase, opl_phase, output_phase;
    uint32_t ymz_cycles, opl_cycles;
    uint8_t opl_address[2];
    uint8_t opl_timer_load[2];
    uint8_t opl_control, opl_status;
    uint32_t opl_timer_left[2];
    int16_t pcm_left, pcm_right, fm_left, fm_right;
    void (*output)(uint64_t, int16_t, int16_t, int16_t, int16_t);
    uint8_t noise_enabled;
    uint32_t noise_state;
    int16_t noise_sample;
    uint64_t adc_tick, noise_tick;

};

static int16_t saturate(int32_t value)
{
    if (value > 32767) return 32767;
    if (value < -32768) return -32768;
    return (int16_t)value;
}

static void pcm_sample(void *opaque, int16_t left, int16_t right)
{
    CoperaChips *c = opaque;
    /* YMZ's two DACs sum here at their native signed 12-bit resolution. */
    c->pcm_left = left;
    c->pcm_right = right;
}

static int16_t adc_sample(void *opaque)
{
    CoperaChips *c = opaque;
    if (!c->noise_enabled) return 0;
    /* At most one new analog sample per native time instant, shared by both
     * recording channels. Xorshift input is bounded to one third full-scale;
     * a single pole smooths it before quantization/ADPCM encoding. */
    if (c->noise_tick != c->adc_tick) {
        uint32_t x = c->noise_state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        c->noise_state = x;
        int32_t noise = ((int32_t)(x & 65535) - 32768) / 3;
        c->noise_sample = (int16_t)((c->noise_sample + noise) / 2);
        c->noise_tick = c->adc_tick;
    }
    return c->noise_sample;
}

CoperaChips *copera_chips_init(uint32_t master_hz)
{
    if (master_hz < OUTPUT_RATE) return NULL;
    CoperaChips *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->master_hz = master_hz;
    c->ymz_hz = YMZ_CLOCK;
    c->opl_hz = OPL_CLOCK;
    copera_chips_reset(c);
    return c;
}

void copera_chips_reset(CoperaChips *c)
{
    if (!c) return;
    uint32_t master = c->master_hz, ymz = c->ymz_hz, opl = c->opl_hz;
    void (*output)(uint64_t,int16_t,int16_t,int16_t,int16_t)=c->output;
    memset(c, 0, sizeof(*c));
    c->output=output;
    c->master_hz = master;
    c->ymz_hz = ymz;
    c->opl_hz = opl;
    c->noise_state = 0xC0FE4A7Du;
    c->noise_tick = UINT64_MAX;
    ymz263b_init(&c->ymz, ymz, 1);
    c->ymz.opaque = c;
    c->ymz.sample = pcm_sample;
    c->ymz.input = adc_sample;
    /* Native generation is scheduled at opl_hz / 288. Nuked's resampler is
     * unused; its nominal rate parameter does not set the native chip clock. */
    OPL3_Reset(&c->opl, 49716);
}

void copera_chips_free(CoperaChips *c)
{
    free(c);
}

int copera_chips_set_clocks(CoperaChips *c, uint32_t master_hz,
                            uint32_t ymz_hz, uint32_t opl_hz)
{
    if (!c || master_hz < OUTPUT_RATE || !ymz_hz || !opl_hz) return 0;
    c->master_hz = master_hz;
    c->ymz_hz = ymz_hz;
    c->opl_hz = opl_hz;
    copera_chips_reset(c);
    return 1;
}

static void input_advance(CoperaChips *c) { ++c->adc_tick; }

static void opl_timers_advance(CoperaChips *c, uint64_t cycles)
{
    static const uint32_t dividers[2] = {
        OPL_TIMER1_DIVIDER, OPL_TIMER2_DIVIDER
    };
    for (unsigned timer = 0; timer < 2; ++timer) {
        if (!(c->opl_control & (1u << timer))) continue;
        uint64_t remaining = cycles;
        while (remaining >= c->opl_timer_left[timer]) {
            remaining -= c->opl_timer_left[timer];
            c->opl_status |= timer ? 0x20 : 0x40;
            c->opl_timer_left[timer] =
                (256u - c->opl_timer_load[timer]) * dividers[timer];
        }
        c->opl_timer_left[timer] -= (uint32_t)remaining;
    }
}

static void advance_chips(CoperaChips *c, uint64_t ticks)
{
    c->ymz_phase += ticks * c->ymz_hz;
    uint64_t ymz_cycles = c->ymz_phase / c->master_hz;
    c->ymz_phase %= c->master_hz;
    ymz_cycles += c->ymz_cycles;
    while (ymz_cycles >= YMZ_QUANTUM) {
        input_advance(c);
        /* Each call executes exactly one native timer tick. Keeping this local
         * counter bounded also avoids the upstream uint32_t cycle wrap. */
        c->ymz.cycle = 0;
        ymz263b_run(&c->ymz, YMZ_QUANTUM);
        ymz_cycles -= YMZ_QUANTUM;
    }
    c->ymz_cycles = (uint32_t)ymz_cycles;

    c->opl_phase += ticks * c->opl_hz;
    uint64_t opl_cycles = c->opl_phase / c->master_hz;
    c->opl_phase %= c->master_hz;
    opl_timers_advance(c, opl_cycles);
    opl_cycles += c->opl_cycles;
    while (opl_cycles >= OPL_SAMPLE_DIVIDER) {
        int16_t out[4];
        OPL3_Generate4Ch(&c->opl, out);
        /* YMF262 has four DAC buses. Copera exposes stereo, so pair A+C/B+D. */
        c->fm_left = saturate((int32_t)out[0] + out[2]);
        c->fm_right = saturate((int32_t)out[1] + out[3]);
        opl_cycles -= OPL_SAMPLE_DIVIDER;
    }
    c->opl_cycles = (uint32_t)opl_cycles;
}

static void output_sample(CoperaChips *c) {
    if(c->output)c->output(c->elapsed,c->pcm_left,c->pcm_right,c->fm_left,c->fm_right);
}
void copera_chips_set_output(CoperaChips *c, void (*output)(uint64_t,int16_t,int16_t,int16_t,int16_t)) { if(c)c->output=output; }

void copera_chips_run(CoperaChips *c, uint64_t ticks)
{
    if (!c) return;
    /* Split at output sample boundaries so chip generation retains its time
     * relation to the 44100 Hz delivery queue for every caller chunk size. */
    while (ticks) {
        uint64_t until_output =
            (c->master_hz - c->output_phase + OUTPUT_RATE - 1) / OUTPUT_RATE;
        uint64_t step = ticks < until_output ? ticks : until_output;
        c->elapsed += step;
        advance_chips(c, step);
        c->output_phase += step * OUTPUT_RATE;
        ticks -= step;
        if (c->output_phase >= c->master_hz) {
            c->output_phase -= c->master_hz;
            output_sample(c);
        }
    }
}

uint64_t copera_chips_elapsed_ticks(const CoperaChips *c)
{
    return c ? c->elapsed : 0;
}

void copera_chips_ymz_address_write(CoperaChips *c, uint8_t value)
{
    if (c) ymz263b_address_write(&c->ymz, value);
}

void copera_chips_ymz_data_write(CoperaChips *c, unsigned channel, uint8_t value)
{
    if (c && channel < 2) ymz263b_data_write(&c->ymz, channel, value);
}

uint8_t copera_chips_ymz_data_read(CoperaChips *c, unsigned channel)
{
    return c && channel < 2 ? ymz263b_data_read(&c->ymz, channel) : 0xFF;
}

uint8_t copera_chips_ymz_status_read(CoperaChips *c)
{
    return c ? ymz263b_status_read(&c->ymz) : 0xFF;
}

static void opl_register_write(CoperaChips *c, unsigned bank, uint8_t value)
{
    unsigned address = c->opl_address[bank];
    if (!bank) {
        if (address == 2 || address == 3) {
            c->opl_timer_load[address - 2] = value;
        } else if (address == 4) {
            if (value & 0x80) {
                c->opl_status = 0;
            } else {
                uint8_t newly_started = (value ^ c->opl_control) & value;
                c->opl_status &= ~(value & 0x60);
                c->opl_control = value & 0x63;
                if (newly_started & 1)
                    c->opl_timer_left[0] =
                        (256u - c->opl_timer_load[0]) * OPL_TIMER1_DIVIDER;
                if (newly_started & 2)
                    c->opl_timer_left[1] =
                        (256u - c->opl_timer_load[1]) * OPL_TIMER2_DIVIDER;
            }
        }
    }
    OPL3_WriteReg(&c->opl, (uint16_t)(address | (bank << 8)), value);
}

void copera_chips_opl_write(CoperaChips *c, unsigned port, uint8_t value)
{
    if (!c || port > 3) return;
    if (port & 1) opl_register_write(c, port >> 1, value);
    else c->opl_address[port >> 1] = value;
}

uint8_t copera_chips_opl_read(CoperaChips *c, unsigned port)
{
    if (!c || port) return 0xFF;
    uint8_t status = c->opl_status;
    if ((status & ~c->opl_control) & 0x60) status |= 0x80;
    return status;
}

int copera_chips_irq_pending(const CoperaChips *c)
{
    /* YMZ263B is confirmed on console IRQ2. OPL's IRQ pin routing has not
     * been established, so its timer IRQ is exposed separately below. */
    return c && ymz263b_irq_pending(&c->ymz);
}

int copera_chips_opl_irq_pending(const CoperaChips *c)
{
    return c && ((c->opl_status & ~c->opl_control) & 0x60);
}

void copera_chips_input_noise(CoperaChips *c, int enabled) {
    if(!c || c->noise_enabled==!!enabled)return;
    c->noise_enabled=!!enabled;c->noise_sample=0;c->noise_tick=UINT64_MAX;
}
unsigned copera_chips_peek(const CoperaChips *c,unsigned port) {
    if(!c)return 255;
    if(port==1 || port==5)return c->ymz.status&255;
    if(port==0x24 || port==0x28)return c->opl_status | (((c->opl_status & ~c->opl_control)&0x60)?0x80:0);
    if(port==3 || port==7) {
        unsigned a=c->ymz.address;
        if(a<9)return c->ymz.base_regs[a];
        if(a>=9 && a<=12)return c->ymz.pcm[(port>>2)&1].regs[a-9];
    }
    return 255;
}
#include "state.inc"
