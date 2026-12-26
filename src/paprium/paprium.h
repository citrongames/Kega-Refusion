/* Paprium cartridge HLE, adapted from Project Little Man / pav13 PUNCHiUM.
 * Upstream commit and license: PROVENANCE.md and LICENSE in this directory.
 * Kega Refusion: ROM tracker playback, deterministic state, bounded tile
 * cache, cartridge byte-write behavior, scoped lifecycle. No game data here.
 */
// punchium.h
#pragma once
/*
Project Little Man
*/

// edit by pav13

#define TILE_CACHE_ENABLE 1

#define DEBUG_MODE 0
#define DEBUG_SPRITE 0

#if (DEBUG_MODE || DEBUG_SPRITE)
#define DEBUG_OUTPUT(d) log_cb(RETRO_LOG_ERROR, d)
extern retro_log_printf_t log_cb;
static char error_str[1024];
// #define DEBUG_OUTPUT(...) write_log_vita(__VA_ARGS__)
// #define DEBUG_OUTPUT(d) gUi->AppendLog(d)
#endif // DEBUG_MODE

#include "bridge.h"
#include <stdint.h>
#include <stdio.h>
#define FASTCALL
#define m68k_read_immediate_16(address) *(uint16 *)(m68k.memory_map[((address)>>16)&0xff].base + ((address)&0xffff))
#define m68k_read_immediate_32(address) ((m68k_read_immediate_16(address)<<16) | m68k_read_immediate_16((address)+2))
extern uint64_t kega_debug_audio_mask;
extern uint8_t kega_debug_audio_gain[38];
extern T_SRAM sram;

static uint8 punchium_obj_ram[0x80000];
// static uint8 punchium_wave_ram[0x180000];
static int skip_boot1 = 1;

static int punchium_cmd_count = 0;
static int punchium_tmss = 1;


static int punchium_music_ptr;
static int punchium_wave_ptr;
static int punchium_sfx_ptr;
static int punchium_tile_ptr;
static int punchium_sprite_ptr;

typedef struct punchium_voice_t {
	int volume, panning, flags, type; // Основные параметры
	int size, ptr, tick, loop; // Управление воспроизведением
	int echo, program, count, time; // Эффекты и обработка
	int start, num, decay, decay2, release, sustain; // Огибающая (envelope)
	int duration, velocity, keyon, key_type; // Параметры ноты
	int pitch, cents, modulation; // Тон и модуляции
} punchium_voice_t;
#include "device.h"
struct punchium_t
{
	uint8 ram[0x10000];		  // Основная RAM
	uint8 decoder_ram[0x10000];   // Буфер декомпрессии
	uint8 scaler_ram[0x1000];	 // Графический буфер
	uint8 music_ram[0x8000];	  // Музыкальные данные
	uint8 exps_ram[14*8];		 // Данные экспаншенов
	punchium_voice_t sfx[8];		 // SFX-каналы
    punchium_voice_t music[26];
	// Состояние аудио
	int music_section, audio_tick, music_segment;
	int out_l, out_r; // Выходной сигнал
	int audio_flags, sfx_volume, music_volume;
	// Декомпрессия/графика
	int decoder_mode, decoder_ptr, decoder_size;
	int draw_src, draw_dst; // Графические буферы
	int obj[0x31]; // Объекты
	// Эффекты
    int echo_l[8000];
    union { int reserved[4000]; PapDevice device; };
    int echo_r[12000];
	int echo_ptr, echo_pan; // Параметры эхо

	// Управление треками
	int8_t music_track;			 // Номер трека
	int music_tick;				 // Тик музыки
	int music_pos;				  // Позиция воспроизведения
	uint32 rng;
} punchium_s;

static int object_source = -1;
static uint32 paprium_random(void) {
    uint32 x = punchium_s.rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return punchium_s.rng = x;
}
int paprium_active(void) { return (cart.special & HW_PUNCHIUM) != 0; }
int paprium_cd_active(void) { return paprium_active() && system_hw==SYSTEM_MCD; }
size_t paprium_extra_state_size(void) {
    /* GPX's fixed buffer covers CD alone; Mode 1 also appends cartridge HLE. */
    return paprium_cd_active() ? sizeof(punchium_s)+9*sizeof(int) : 0;
}
/* DATENMEISTER amplitude steps, shared by C9/CA and instrument levels.
 * ceil(256 * exp((i - 255) / 64)), saturated to 8 bits, 0 and 1 mute.
 * Precomputed to keep the mixer integer-only and deterministic. */
static const uint8_t punchium_volume_table[256] = {
      0,   0,   5,   5,   6,   6,   6,   6,   6,   6,   6,   6,   6,   6,   6,   7,
      7,   7,   7,   7,   7,   7,   7,   7,   7,   8,   8,   8,   8,   8,   8,   8,
      8,   8,   9,   9,   9,   9,   9,   9,   9,  10,  10,  10,  10,  10,  10,  10,
     11,  11,  11,  11,  11,  11,  12,  12,  12,  12,  12,  12,  13,  13,  13,  13,
     13,  14,  14,  14,  14,  14,  15,  15,  15,  15,  16,  16,  16,  16,  17,  17,
     17,  17,  18,  18,  18,  18,  19,  19,  19,  20,  20,  20,  21,  21,  21,  22,
     22,  22,  23,  23,  23,  24,  24,  24,  25,  25,  25,  26,  26,  27,  27,  27,
     28,  28,  29,  29,  30,  30,  31,  31,  32,  32,  33,  33,  34,  34,  35,  35,
     36,  36,  37,  37,  38,  39,  39,  40,  40,  41,  42,  42,  43,  44,  44,  45,
     46,  46,  47,  48,  49,  49,  50,  51,  52,  53,  53,  54,  55,  56,  57,  58,
     59,  59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  72,  73,  74,
     75,  76,  77,  79,  80,  81,  82,  84,  85,  86,  88,  89,  90,  92,  93,  95,
     96,  98,  99, 101, 102, 104, 106, 107, 109, 111, 112, 114, 116, 118, 120, 121,
    123, 125, 127, 129, 131, 133, 135, 138, 140, 142, 144, 146, 149, 151, 153, 156,
    158, 161, 163, 166, 168, 171, 174, 176, 179, 182, 185, 188, 191, 194, 197, 200,
    203, 206, 209, 213, 216, 219, 223, 226, 230, 234, 237, 241, 245, 249, 253, 255,
};

static void punchium_decoder_type(int src, uint8 *dst, size_t capacity);

/* Direct-mapped, bounded cache of small immutable decoded ROM tiles.
 * Larger blocks use the caller's existing scratch buffer without caching. */
typedef struct { uint32 source; int size; uint8 data[512]; } PapriumTile;
static PapriumTile *tile_cache;
static void reset_tile_cache(void) {
    if (tile_cache) for (unsigned i=0;i<1024;++i) tile_cache[i].source = UINT32_MAX;
}
static void free_tile_cache(void) { free(tile_cache); tile_cache = NULL; }
static void init_tile_cache(void) {
    if (!tile_cache) tile_cache = calloc(1024,sizeof(*tile_cache));
    reset_tile_cache();
}
static void tile_cache_decoder(uint32 src,uint8 *dst) {
    PapriumTile *entry = tile_cache ? &tile_cache[(src ^ (src>>10)) & 1023] : NULL;
    if (entry && entry->source == src) {
        memcpy(dst,entry->data,entry->size); punchium_s.decoder_size=entry->size; return;
    }
    punchium_decoder_type(src,dst,512);
    if (entry && punchium_s.decoder_size > 0 && punchium_s.decoder_size <= 512) {
        memcpy(entry->data,dst,punchium_s.decoder_size);
        entry->size=punchium_s.decoder_size; entry->source=src;
    }
}

#include "tracker.h"
void paprium_shutdown(void) {
    pap_bank_clear();
    free_tile_cache(); object_source=-1;
    cart.special &= ~HW_PUNCHIUM;
    skip_boot1=1; punchium_tmss=1; punchium_cmd_count=0;
}


static void punchium_sfx_voice(int *out_l, int *out_r)
{
	int ch;
	int l = 0, r = 0;

	for( ch = 0; ch < 8; ch++ ) {
		punchium_voice_t *voice = punchium_s.sfx + ch;
		const int _rates[] = {1,2,4,5,8,9};  /* 48000, 24000, 12000, 9600, 6000, 5333 */

		int rate = _rates[((unsigned)voice->type >> 4) < 6 ? (voice->type >> 4) : 0] << 16;  /* 16.16 */
		int depth = voice->type & 0x03;
		/* voice->type & 0xC0; */

		int vol = voice->volume;
		int pan = voice->panning;

		int sample, sample_l, sample_r;


        if (voice->size <= 0) goto next;
        if ((unsigned)punchium_sfx_ptr>=cart.romsize ||
            (unsigned)voice->ptr>=cart.romsize-punchium_sfx_ptr) {
            voice->size=voice->loop=0;
            continue;
        }

		sample = *(uint8 *)(cart.rom + punchium_sfx_ptr + (voice->ptr^1));

		if( depth == 1 )
			sample = (((sample & 0xFF) * 65536) / 256) - 32768;

		else if( depth == 2 ) {
			if( voice->count == 0 )
				sample >>= 4;

			sample = (((sample & 0x0F) * 65536) / 16) - 32768;
		}


		sample = (sample * vol) / 0x400;

		sample_l = (sample * ((pan <= 0x80) ? 0x80 : 0x100 - pan)) / 0x80;
		sample_r = (sample * ((pan >= 0x80) ? 0x80 : pan)) / 0x80;

        if (voice->flags & 0x100) { sample_l=sample_l*5/4; sample_r=sample_r*5/4; }
        l += sample_l;
        r += sample_r;


		if( voice->flags & 0x4000 ) {  /* echo */
			if( voice->echo & 1 )
				punchium_s.echo_l[punchium_s.echo_ptr % (48000/6)] += (sample_l * 33) / 100;
			else
				punchium_s.echo_r[punchium_s.echo_ptr % (48000/6)] += (sample_r * 33) / 100;
		}



		voice->time++;

		voice->tick += 0x10000;
		voice->tick -= (voice->flags & 0x8000) ? 0x800 : 0;  /* tiny pitch */
		voice->tick -= (voice->flags & 0x2000) ? 0x8000 : 0;  /* huge pitch */


		if( voice->tick >= rate ) {
			voice->tick -= rate;

			voice->count++;
			voice->size--;

			if( voice->count >= depth ) {
				voice->ptr++;

				voice->count = 0;
			}
		}
next:
		if( voice->size == 0 ) {
			voice->count = 0;

			if( voice->loop ) {
				uint8 *sfx = punchium_sfx_ptr + cart.rom;

				voice->ptr = (*(uint16 *)(sfx + voice->num*8) << 16) | (*(uint16 *)(sfx + voice->num*8 + 2));
				voice->size = (*(uint8 *)(sfx + voice->num*8 + 4) << 16) | (*(uint16 *)(sfx + voice->num*8 + 6));
			}
		}
	}

	*out_l += l;
	*out_r += r;
}

static void pap_end_frame(void);
void punchium_audio(int cycles)
{
	int lcv;
    pap_end_frame();
    int samples = blip_clocks_needed(snd.blips[3], cycles);



	for( lcv = 0; lcv < samples; lcv++ ) {
		int l = 0, r = 0;
        int ml=0,mr=0;

		punchium_s.echo_l[punchium_s.echo_ptr] = 0;
		punchium_s.echo_r[punchium_s.echo_ptr] = 0;

        pap_pcm(&ml,&mr);

		punchium_sfx_voice(&l, &r);

		punchium_s.echo_ptr = (punchium_s.echo_ptr+1) % (48000/6);

		l += punchium_s.echo_l[punchium_s.echo_ptr];
		r += punchium_s.echo_r[punchium_s.echo_ptr];

		l = (l * punchium_s.sfx_volume) / 0x100;
		r = (r * punchium_s.sfx_volume) / 0x100;
        l = l*pap_limit(256-PAP.pan[1],128)/128;
        r = r*pap_limit(PAP.pan[1],128)/128;

        l += ml*pap_limit(256-PAP.pan[0],128)/128;
        r += mr*pap_limit(PAP.pan[0],128)/128;
        if (punchium_s.audio_flags&1) {
            if (!(lcv%3) && PAP.dac_count<320)
                PAP.dac[PAP.dac_count++]=pap_limit(128+(l+r)/512,255);
            l=r=0;
        }
		// Клиппинг
		l = (l > 32767) ? 32767 : (l < -32768) ? -32768 : l;
		r = (r > 32767) ? 32767 : (r < -32768) ? -32768 : r;

		blip_add_delta_fast(snd.blips[3], lcv, l-punchium_s.out_l, r-punchium_s.out_r);
		punchium_s.out_l = l;
		punchium_s.out_r = r;
	}


	blip_end_frame(snd.blips[3], samples);

}

// Декомпрессия LZ-RLE (используется для тайлов/анимаций).
#define PAPRIUM_READ_BYTE() ((src < cart.romsize) ? cart.rom[(src++)^1] : (bad_source=1, 0))
static void punchium_decoder_lz_rle(uint src, uint8 *dst, size_t capacity)
{
	int size = 0;
    int bad_source = 0;
	int len, lz, rle, code;


#if 0
	snprintf(error_str, sizeof(error_str), "LZ-RLE %X\n", src);
	DEBUG_OUTPUT(error_str);
#endif


	while(1) {
		int type = PAPRIUM_READ_BYTE();
        if (bad_source) goto malformed;

		code = type >> 6;
		len = type & 0x3F;


		if( (code == 0) && (len == 0))
			break;

		else if( code == 1 )
			rle = PAPRIUM_READ_BYTE();

		else if( code == 2 )
			lz = size - PAPRIUM_READ_BYTE();


        if (bad_source || len > (int)capacity-size ||
            (code==0 && (uint64_t)src+len > cart.romsize) ||
            (code==2 && (lz<0 || lz>=size))) goto malformed;
		while( len-- > 0 ) {
			switch(code) {
			case 0: dst[(size++)^1] = PAPRIUM_READ_BYTE(); break;
			case 1: dst[(size++)^1] = rle; break;
			case 2: dst[(size++)^1] = dst[(lz++)^1]; break;
			case 3: dst[(size++)^1] = 0; break;
			}
		}
	}

#if 0
	snprintf(error_str, sizeof(error_str), "STOP %X - %X\n", src, size);
	DEBUG_OUTPUT(error_str);
#endif


    punchium_s.decoder_size = size;
    return;
malformed:
    punchium_s.decoder_size = 0;
}

// Декомпрессия LZO (более сложный алгоритм).
static void punchium_decoder_lzo(uint src, uint8 *dst, size_t capacity)
{
	int size = 0;
    int bad_source = 0;
	int len = 0, lz = 0, raw = 0;
	int state = 0;


#if 0
	snprintf(error_str, sizeof(error_str), "LZO %X\n", src);
	DEBUG_OUTPUT(error_str);
#endif


	while(1) {
		int code = PAPRIUM_READ_BYTE();
        if (bad_source) goto malformed;

		if( code & 0x80 ) goto code_80;
		if( code & 0x40 ) goto code_40;
		if( code & 0x20 ) goto code_20;
		if( code & 0x10 ) goto code_10;


code_00:
		if( state == 0 ) {
			raw = code & 0x0F;

			if( raw == 0 ) {
				int extra = 0;

				while(1) {
					raw = PAPRIUM_READ_BYTE();
					if (bad_source) goto malformed;
                    if( raw ) break;

					extra += 255;
                if (extra > (int)capacity) goto malformed;
				}

				raw += extra;
				raw += 15;
			}
			raw += 3;

			len = 0;
			state = 4;
			goto copy_loop;
		}

		else if( state < 4 ) {
			raw = code & 0x03;
			lz = (code >> 2) & 0x03;

			lz += PAPRIUM_READ_BYTE() << 2;
			lz += 1;

			len = 2;
			goto copy_loop;
		}

		else {
			raw = code & 0x03;
			lz = (code >> 2) & 0x03;

			lz += PAPRIUM_READ_BYTE() << 2;
			lz += 2049;

			len = 3;
			goto copy_loop;
		}


code_10:
		len = code & 0x07;

		if( len == 0 ) {
			int extra = 0;

			while(1) {
				len = PAPRIUM_READ_BYTE();
				if (bad_source) goto malformed;
                if( len ) break;

				extra += 255;
                if (extra > (int)capacity) goto malformed;
			}

			len += extra;
			len += 7;
		}
		len += 2;


		lz = ((code >> 3) & 1) << 14;

		code = PAPRIUM_READ_BYTE();
		raw = code & 0x03;
		lz += code >> 2;

		lz += PAPRIUM_READ_BYTE() << 6;
		lz += 16384;

		if( lz == 16384 ) break;
		goto copy_loop;


code_20:
		len = code & 0x1F;

		if( len == 0 ) {
			int extra = 0;

			while(1) {
				len = PAPRIUM_READ_BYTE();
				if (bad_source) goto malformed;
                if( len ) break;

				extra += 255;
                if (extra > (int)capacity) goto malformed;
			}

			len += extra;
			len += 31;
		}
		len += 2;


		code = PAPRIUM_READ_BYTE();
		raw = code & 0x03;

		lz = code >> 2;
		lz += PAPRIUM_READ_BYTE() << 6;
		lz += 1;

		goto copy_loop;


code_40:
		raw = code & 0x03;
		len = ((code >> 5) & 1) + 3;
		lz = (code >> 2) & 0x07;

		lz += PAPRIUM_READ_BYTE() << 3;
		lz += 1;

		goto copy_loop;


code_80:
		raw = code & 0x03;
		len = ((code >> 5) & 0x03) + 5;
		lz = (code >> 2) & 0x07;

		lz += PAPRIUM_READ_BYTE() << 3;
		lz += 1;


copy_loop:
        if (bad_source || len < 0 || raw < 0 || len > (int)capacity-size ||
            raw > (int)capacity-size-len || (uint64_t)src+raw > cart.romsize ||
            (len && (lz<=0 || lz>size))) goto malformed;
		if( len > 0 )
			state = raw;
		else
			state = 4;


		lz = size - lz;

		while(1) {
			if( len > 0 ) {
				dst[(size++)^1] = dst[(lz++)^1];
				len--;
			}

			else if( raw > 0 ) {
				dst[(size++)^1] = PAPRIUM_READ_BYTE();
				raw--;
			}

			else
				break;
		}
	}


#if 0
	snprintf(error_str, sizeof(error_str), "END %X - %X\n", src, size);
	DEBUG_OUTPUT(error_str);
#endif


    punchium_s.decoder_size = size;
    return;
malformed:
    punchium_s.decoder_size = 0;
}

// Выбор декомпрессора на основе заголовка данных.
static void punchium_decoder_type(int src, uint8 *dst, size_t capacity)
{
	punchium_s.decoder_size=0;
    capacity &= ~(size_t)1;
    if (src<0 || (unsigned)src>=cart.romsize || !capacity) return;
    int type = cart.rom[(src++)^1];

	if( type == 0x80 )
		punchium_decoder_lz_rle(src, dst, capacity);

	else if( type == 0x81 )
		punchium_decoder_lzo(src, dst, capacity);

	else {
#if DEBUG_MODE
		snprintf(error_str, sizeof(error_str), "%X - Decoder_Type %X\n", src-1, type);
		DEBUG_OUTPUT(error_str);
#endif
	}
}

#undef PAPRIUM_READ_BYTE

static void punchium_decoder(int mode)
{
    unsigned offset=*(uint16_t *)(punchium_s.ram+0x1e10)&0xfffe;
    unsigned src=pap_long(punchium_s.ram,0x1e12)&~1u;
    if ((mode!=2 && mode!=7 && mode!=6) || src>=cart.romsize) {
        PAP.error|=0x200;
        return;
    }
    punchium_decoder_type(src,punchium_s.decoder_ram+offset,sizeof punchium_s.decoder_ram-offset);
    if (!punchium_s.decoder_size) PAP.error|=0x100;
    punchium_s.decoder_mode=mode;
    punchium_s.decoder_ptr=offset;
    punchium_s.decoder_size&=~1;
    PAP.stream_lane=0;
}

static void punchium_decoder_copy(int mode)
{
    unsigned dst=*(uint16_t *)(punchium_s.ram+0x1e10)&0xfffe;
    unsigned offset=*(uint16_t *)(punchium_s.ram+0x1e12)&0xfffe;
    unsigned length=*(uint16_t *)(punchium_s.ram+0x1e14)&0xfffe;
    if ((mode!=3 && mode!=6) || offset+length>0x10000 || (mode==3 && dst+length>0x2000)) {
        PAP.error|=0x200;
        return;
    }
    if (mode==3) memcpy(punchium_s.ram+dst,punchium_s.decoder_ram+offset,length);
    punchium_s.decoder_ptr=offset;
    punchium_s.decoder_mode=mode;
    punchium_s.decoder_size=mode==6 ? length : 0;
    PAP.stream_lane=0;
}

#include "sprites.h"
// Инициализация масштабирования графики (используется для эффектов).
static void punchium_scaler_init(int arg)
{
	int row, col, out;
	static uint8 temp[0x800];

#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Scaler_Init %02X - %04X %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		arg,
		*(uint16 *)(punchium_s.ram + 0x1E10), *(uint16 *)(punchium_s.ram + 0x1E12));
	DEBUG_OUTPUT(error_str);
#endif

	int ptr = (*(uint16 *)(punchium_s.ram + 0x1E10) << 16) + *(uint16 *)(punchium_s.ram + 0x1E12);
    int saved=punchium_s.decoder_size;
    punchium_decoder_type(ptr,temp,sizeof temp);
    if (punchium_s.decoder_size!=sizeof temp) memset(temp,0,sizeof temp);
    punchium_s.decoder_size=saved;


	out = 0;

	for( col = 0; col < 64; col++ ) {
		for( row = 0; row < 64; row++ ) {
			if( col & 1 )
				punchium_s.scaler_ram[out] = temp[row*32 + (col/2)^1] & 0x0F;
			else
				punchium_s.scaler_ram[out] = temp[row*32 + (col/2)^1] >> 4;

			out++;
		}
	}

#if DEBUG_MODE
	if( punchium_cmd_count != 2 ) {
		snprintf(error_str, sizeof(error_str), ">>  Scaler_Init %d count\n", punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

// Применение масштабирования к графике (построчная обработка).
static void punchium_scaler(int arg)
{
	int row, col;

	int left = *(uint16 *)(punchium_s.ram + 0x1E10);
	int right = *(uint16 *)(punchium_s.ram + 0x1E12);
	int scale = *(uint16 *)(punchium_s.ram + 0x1E14);
	int ptr = *(uint16 *)(punchium_s.ram + 0x1E16);
	if (!scale || ptr >= 64) return;
	int step = 64 * 0x10000 / scale;
	int ptr_frac = 0;

#if DEBUG_SPRITE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Scaler %02X --  %04X %04X %04X %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		arg, *(uint16 *)(punchium_s.ram + 0x1E10), *(uint16 *)(punchium_s.ram + 0x1E12), *(uint16 *)(punchium_s.ram + 0x1E14), *(uint16 *)(punchium_s.ram + 0x1E16));
	DEBUG_OUTPUT(error_str);
#endif

	for( col = 0; col < 128; col++ ) {
		int base = (col & 4) ? 0x600 : 0x200;
		int out = ((col / 8) * 64) + ((col & 2) / 2);

		for( row = 0; row < 64; row += 2 ) {
			if( (col >= left) && (col < right) && ptr < 64 ) {
				if(col & 1)
					punchium_s.ram[base + (out^1)] += punchium_s.scaler_ram[row*64 + ptr] & 0x0F;
				else
					punchium_s.ram[base + (out^1)] = punchium_s.scaler_ram[row*64 + ptr] << 4;
			}
			else if( (col & 1) == 0 )
				punchium_s.ram[base + (out^1)] = 0;

			out += 2;
		}

		if( (col >= left) && (col < right) && (ptr < 64) ) {
			ptr_frac += 0x10000;

			while( ptr_frac >= step ) {
				ptr++;
				ptr_frac -= step;
			}
		}
	}

#if DEBUG_MODE
	if( punchium_cmd_count != 4 ) {
		snprintf(error_str, sizeof(error_str), ">>  Scaler %d count\n", punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

// Чтение из SRAM (сохранения) в RAM.
static void punchium_sram_read(int bank)
{
#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Sram_Read %02X -- %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		bank, *(uint16 *)(punchium_s.ram + 0x1E10));
	DEBUG_OUTPUT(error_str);
#endif

	int offset = *(uint16 *)(punchium_s.ram + 0x1E10);

	if( (bank >= 1) && (bank <= 4) && offset <= 0x10000-0x780 )
		memcpy(punchium_s.ram + offset, sram.sram + ((bank-1) * 0x780), 0x780);

#if DEBUG_MODE
	if( punchium_cmd_count != 1 ) {
		snprintf(error_str, sizeof(error_str), ">>  Sram_Read %d count\n", punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

// Запись из RAM в SRAM.
static void punchium_sram_write(int bank)
{
#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Sram_Write %02X -- %04X %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		bank, *(uint16 *)(punchium_s.ram + 0x1E10), *(uint16 *)(punchium_s.ram + 0x1E12));
	DEBUG_OUTPUT(error_str);
#endif

	/* *(uint16 *)(punchium_s.ram + 0x1E10) */
	int offset = *(uint16 *)(punchium_s.ram + 0x1E12);

	if( (bank >= 1) && (bank <= 4) && offset <= 0x10000-0x780 )
		memcpy(sram.sram + ((bank-1) * 0x780), punchium_s.ram + offset, 0x780);

#if DEBUG_MODE
	if( *(uint16 *)(punchium_s.ram + 0x1E10) != 0xBEEF ) {
		snprintf(error_str, sizeof(error_str), ">>  SRAM write 1E10 %X\n", *(uint16 *)(punchium_s.ram + 0x1E10));
		DEBUG_OUTPUT(error_str);
	}

	if( punchium_cmd_count != 1 ) {
		snprintf(error_str, sizeof(error_str), ">>  Sram_Write %d count\n", punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

// Управление маппингом ROM (переключение банков памяти).
static void punchium_mapper(int arg)
{
#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Mapper %02X -- %04X %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		arg, *(uint16 *)(punchium_s.ram + 0x1E10), *(uint16 *)(punchium_s.ram + 0x1E12));
	DEBUG_OUTPUT(error_str);
#endif

	memcpy(punchium_s.ram + 0x2000, cart.rom + 0x2000, 0xe000);  /* troll */

#if DEBUG_MODE
	if( punchium_cmd_count != 2 ) {
		snprintf(error_str, sizeof(error_str), ">>  Mapper %d count\n", punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

 // Первичная загрузка: инициализирует указатели на ресурсы (музыка, SFX, тайлы).
static void punchium_boot(int arg)
{
#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Boot %02X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		arg);
	DEBUG_OUTPUT(error_str);
#endif

	punchium_music_ptr = (*(uint16*)(punchium_s.ram + 0x1E10) << 16) + *(uint16*)(punchium_s.ram + 0x1E12);
	/* (*(uint16*)(punchium_s.ram + 0x1E14) << 16) + *(uint16*)(punchium_s.ram + 0x1E16); */
	punchium_wave_ptr = (*(uint16*)(punchium_s.ram + 0x1E18) << 16) + *(uint16*)(punchium_s.ram + 0x1E1A);
	/* (*(uint16*)(punchium_s.ram + 0x1E1C) << 16) + *(uint16*)(punchium_s.ram + 0x1E1E); */
	punchium_sfx_ptr = (*(uint16*)(punchium_s.ram + 0x1E20) << 16) + *(uint16*)(punchium_s.ram + 0x1E22);
	punchium_sprite_ptr = (*(uint16*)(punchium_s.ram + 0x1E24) << 16) + *(uint16*)(punchium_s.ram + 0x1E26);
	punchium_tile_ptr = (*(uint16*)(punchium_s.ram + 0x1E28) << 16) + *(uint16*)(punchium_s.ram + 0x1E2A);

    PAP.programs=pap_long(punchium_s.ram,0x1e14);
    PAP.psg=pap_long(punchium_s.ram,0x1e1c);
	punchium_decoder_type(punchium_sprite_ptr, punchium_obj_ram, sizeof(punchium_obj_ram));
	object_source=punchium_sprite_ptr;
	punchium_s.decoder_size = 0;

#if DEBUG_MODE
	punchium_cmd_count = 0;
#endif
}



static unsigned pap_arg(unsigned i)
{
    return *(uint16_t *)(punchium_s.ram+0x1e10+2*i);
}

static void pap_volume(int sfx, int level, int args)
{
    PAP.target[sfx] = sfx ? (level+punchium_volume_table[level])/2 : punchium_volume_table[level];
    /* C8 selects unity or 75% gain at the C9/CA volume controls. */
    if (!(punchium_s.audio_flags & 8)) PAP.target[sfx] = PAP.target[sfx]*3/4;
    PAP.pan_target[sfx] = args ? pap_arg(0)&255 : 128;
    PAP.fade[sfx] = args ? pap_arg(1)&255 : 0;
    if (!PAP.fade[sfx]) {
        if (sfx) punchium_s.sfx_volume=PAP.target[1];
        else punchium_s.music_volume=PAP.target[0];
        PAP.pan[sfx]=PAP.pan_target[sfx];
    }
}

static void pap_special(int command, int args)
{
    int param = args ? pap_arg(0)&255 : 128;
    switch (command) {
    case 0: PAP.crisis=PAP.transpose=PAP.tempo=PAP.boost=0; PAP.sax=0; break;
    case 2: PAP.crisis=param&7; break;
    case 3: PAP.tempo=param-128; break;
    case 4: PAP.transpose=param-128; break;
    case 5: if ((param&127)<26) PAP.fx[param&127].mute=param>>7; break;
    case 6: PAP.sax=param&1; break;
    case 7: PAP.boost=param; break;
    }
    if (!command || command==6)
        for (int i=0;i<26;i++) if (PAP.fx[i].sax) PAP.fx[i].mute=!PAP.sax;
}

static void punchium_audio_setting(int flags)
{
#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Audio_Settings %02X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		flags);
	DEBUG_OUTPUT(error_str);
#endif

	punchium_s.audio_flags = flags;
	punchium_s.ram[0x1801] = flags & 0x01;  /* dac */
	punchium_s.ram[0x1800]  = (flags & 0x01) ? 0x80 : 0x00;  /* dac */
	punchium_s.ram[0x1800] += (flags & 0x02) ? 0x40 : 0x00;  /* ntsc */

#if DEBUG_MODE
	if( punchium_cmd_count != 0 ) {
		snprintf(error_str, sizeof(error_str), ">>  Audio_Settings %d count\n", punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

// Устанавливает громкость SFX.
static void punchium_sfx_volume(int level)
{
#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM Sfx_Volume %02X -- %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
		level, *(uint16 *)(punchium_s.ram + 0x1E10));
	DEBUG_OUTPUT(error_str);
#endif

	punchium_s.sfx_volume = level;
	/* *(uint16 *)(punchium_s.ram + 0x1E10); */
	/* *(uint16 *)(punchium_s.ram + 0x1E12); */


#if DEBUG_MODE
	if(*(uint16 *)(punchium_s.ram + 0x1E10) != 0x80) {
		snprintf(error_str, sizeof(error_str), ">>  Sfx_Volume-1 = %X\n", *(uint16 *)(punchium_s.ram + 0x1E10));
		DEBUG_OUTPUT(error_str);
	}

	if(*(uint16 *)(punchium_s.ram + 0x1E12) != 0x00 && punchium_cmd_count == 2) {
		snprintf(error_str, sizeof(error_str), ">>  Sfx_Volume-2 = %X\n", *(uint16 *)(punchium_s.ram + 0x1E12));
		DEBUG_OUTPUT(error_str);
	}
#endif


#if DEBUG_MODE
	if( punchium_cmd_count != 1 && punchium_cmd_count != 2 ) {
		snprintf(error_str, sizeof(error_str), ">>  Sfx_Volume %d count\n", punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

// Обработка отладочной печати
void punchium_cmd_print_debug(int cmd, int data, int argscnt, int v_counter, int punchium_cmd_count)
{
#if DEBUG_MODE
	switch (argscnt) {
		case 0:
			snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X\n",
				v_counter,
				(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
				cmd, data);
			break;
		case 1:
			snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X -- %04X\n",
				v_counter,
				(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
				cmd, data,
				*(uint16_t *)(punchium_s.ram + 0x1E10));
			break;
		case 2:
			snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X -- %04X %04X\n",
				v_counter,
				(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
				cmd, data,
				*(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12));
			break;
		case 4:
			snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X -- %04X %04X %04X %04X\n",
				v_counter,
				(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
				cmd, data,
				*(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12),
				*(uint16_t *)(punchium_s.ram + 0x1E14), *(uint16_t *)(punchium_s.ram + 0x1E16));
			break;
		case 5:
			snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X -- %04X %04X %04X %04X %04X\n",
				v_counter,
				(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
				cmd, data,
				*(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12),
				*(uint16_t *)(punchium_s.ram + 0x1E14), *(uint16_t *)(punchium_s.ram + 0x1E16),
				*(uint16_t *)(punchium_s.ram + 0x1E18));
			break;
		case 9:
			snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X -- %04X %04X %04X %04X %04X ..\n",
				v_counter,
				(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
				cmd, data,
				*(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12),
				*(uint16_t *)(punchium_s.ram + 0x1E14), *(uint16_t *)(punchium_s.ram + 0x1E16),
				*(uint16_t *)(punchium_s.ram + 0x1E18));
			break;
		default:
			if (argscnt == 4) {
				snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X -- %04X %04X %04X %04X\n",
					v_counter,
					(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
					cmd, data,
					*(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12),
					*(uint16_t *)(punchium_s.ram + 0x1E14), *(uint16_t *)(punchium_s.ram + 0x1E16));
			} else {
				snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] DM %02X %02X ## %04X %04X %04X %04X\n",
					v_counter,
					(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff,
					cmd, data,
					*(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12),
					*(uint16_t *)(punchium_s.ram + 0x1E14), *(uint16_t *)(punchium_s.ram + 0x1E16));
			}
			snprintf(error_str, sizeof(error_str), "DM %02X %02X\n", cmd, data);
			break;
	}

	DEBUG_OUTPUT(error_str);

	if (argscnt >= 0 && argscnt <= 9 && punchium_cmd_count != argscnt) {
		snprintf(error_str, sizeof(error_str), "%X %d count\n", cmd, punchium_cmd_count);
		DEBUG_OUTPUT(error_str);
	}
#endif
}

// Обработка воспроизведения звукового эффекта
void punchium_sfx_play(int data, int v_counter, int retaddr)
{
	int chan, vol, pan, flags;
	int ptr, size, type;
	int lcv;
	int newch = 0, maxtime = 0;
	const int rates[] = {1,2,4,5,8,9};
    if ((unsigned)punchium_sfx_ptr>=cart.romsize ||
        (unsigned)data*8+8>cart.romsize-punchium_sfx_ptr) return;
    uint8_t *sfx = punchium_sfx_ptr + cart.rom;

#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X <== %04X:%04X] DM Sfx_Play %02X -- %04X %04X %04X %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff, (retaddr>>16)&0xffff, retaddr&0xffff,
		data, *(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12),
		*(uint16_t *)(punchium_s.ram + 0x1E14), *(uint16_t *)(punchium_s.ram + 0x1E16));
	DEBUG_OUTPUT(error_str);
#endif

	chan = *(uint16_t *)(punchium_s.ram + 0x1E10);
	vol = *(uint16_t *)(punchium_s.ram + 0x1E12);
	pan = *(uint16_t *)(punchium_s.ram + 0x1E14);
	flags = *(uint16_t *)(punchium_s.ram + 0x1E16);

#if DEBUG_MODE
	if (flags & 0x100) {
		snprintf(error_str, sizeof(error_str), "Sfx flags %X\n", flags);
		DEBUG_OUTPUT(error_str);
	} else if (!(flags & 0x8000) && !(flags & 0x4000) && !(flags & 0x2000) &&
			   !(flags & 0x800) && !(flags & 0x400) && flags != 0) {
		snprintf(error_str, sizeof(error_str), "Sfx flags %X\n", flags);
		DEBUG_OUTPUT(error_str);
	}

	if (chan > 0x80) {
		// Сообщение о предупреждении для канала SFX
	}
#endif

	ptr = (*(uint16_t *)(sfx + data*8) << 16) | (*(uint16_t *)(sfx + data*8 + 2));
	size = (*(uint8_t *)(sfx + data*8 + 4) << 16) | (*(uint16_t *)(sfx + data*8 + 6));
	type = *(uint8_t *)(sfx + data*8 + 5);

#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "%X %X | %X %X %X | %X %X %X\n",
		punchium_sfx_ptr + data*8, punchium_sfx_ptr + ptr,
		ptr, size, type,
		rates[type >> 4], type & 0x03, type & 0x0C);
	DEBUG_OUTPUT(error_str);
#endif

	// Поиск свободного канала
	for (lcv = 0; lcv < 8; lcv++, chan >>= 1) {
		if ((chan & 1) == 0) continue;

		if (punchium_s.sfx[lcv].size) {
			if (maxtime < punchium_s.sfx[lcv].time) {
				maxtime = punchium_s.sfx[lcv].time;
				newch = lcv;
			}
			continue;
		}

		newch = lcv;
		break;
	}

	// Настройка параметров звукового эффекта
	punchium_s.sfx[newch].volume = vol;
	punchium_s.sfx[newch].panning = pan;
	punchium_s.sfx[newch].type = type;
	punchium_s.sfx[newch].num = data;
	punchium_s.sfx[newch].flags = flags;
	punchium_s.sfx[newch].loop = 0;
	punchium_s.sfx[newch].count = 0;
	punchium_s.sfx[newch].time = 0;
	punchium_s.sfx[newch].tick = 0;
	punchium_s.sfx[newch].decay = 0;

	if (flags & 0x4000) {
		punchium_s.sfx[newch].echo = (punchium_s.echo_pan++) & 1;
	}

	punchium_s.sfx[newch].ptr = ptr;
	punchium_s.sfx[newch].start = ptr;
	punchium_s.sfx[newch].size = size;
}

// Обработка зацикливания звукового эффекта
void punchium_sfx_loop(int data, int v_counter, int retaddr)
{
#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X <== %04X:%04X] DM Sfx_Loop %02X -- %04X %04X %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff, (retaddr>>16)&0xffff, retaddr&0xffff,
		data, *(uint16_t *)(punchium_s.ram + 0x1E10), *(uint16_t *)(punchium_s.ram + 0x1E12),
		*(uint16_t *)(punchium_s.ram + 0x1E14));
	DEBUG_OUTPUT(error_str);
#endif

	for (int lcv = 0; lcv < 8; lcv++, data >>= 1) {
		if ((data & 1) == 0) continue;

		punchium_s.sfx[lcv].volume = *(uint16_t *)(punchium_s.ram + 0x1E10);
		punchium_s.sfx[lcv].panning = *(uint16_t *)(punchium_s.ram + 0x1E12);
		punchium_s.sfx[lcv].decay = *(uint16_t *)(punchium_s.ram + 0x1E14);
		punchium_s.sfx[lcv].loop = 1;
		break;
	}
}

// Обработка остановки звукового эффекта
static void punchium_sfx_off(int data, int v_counter, int retaddr, int lcv)
{
	int flags;

#if DEBUG_MODE
	snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X <== %04X:%04X] DM Sfx_Off %02X -- %04X\n",
		v_counter,
		(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff, (retaddr>>16)&0xffff, retaddr&0xffff,
		data, *(uint16_t *)(punchium_s.ram + 0x1E10));
	DEBUG_OUTPUT(error_str);
#endif

	flags = *(uint16_t *)(punchium_s.ram + 0x1E10);

	if (flags != 0) {
		// Сообщение о предупреждении для флагов SFX_Off
	}

	for (lcv = 0; lcv < 8; lcv++) {
		if (!(data & (1 << lcv))) continue;

		if (flags == 0) {
			punchium_s.sfx[lcv].size = 0;
		}

		punchium_s.sfx[lcv].decay = flags;
		punchium_s.sfx[lcv].loop = 0;
		break;
	}
}

// Обработчик команд от игры (0x1FEA): вызывает нужную функцию по `cmd`.
void punchium_cmd(int data)
{
	int cmd = data >> 8;
    int retaddr=0, lcv=0;
    data &= 255;
    int args=cmd&64;
    switch (cmd & ~64) {
        case 0x88: punchium_audio_setting(data); break;
        case 0x89: pap_volume(0,data,args); break;
        case 0x8a: pap_volume(1,data,args); break;
        case 0x8c: punchium_music(data); break;
        case 0x8d: PAP.stop=1; PAP.fade[0]=data; PAP.target[0]=0;
            if (!data || !punchium_s.music_volume) pap_stop();
            break;
        case 0x8e: if (data&63) PAP.next=data; else PAP.repeat=data&128; break;
        case 0x94: pap_tick(); break;
        case 0x95: PAP.echo_enabled=data; PAP.echo_gain=pap_arg(0)&255;
            PAP.echo_delay=pap_arg(1)&255; break;
        case 0x96: pap_special(data,args); break;
        default: break;
    }
    switch (cmd) {
        case 0xec:
            if (pap_arg(0) || pap_arg(1)>128) PAP.error|=0x200;
            else pap_slots(pap_arg(1));
            break;
        case 0xb6:
            if (PAP.scale_open) memcpy(punchium_s.ram+0x200,PAP.scale_backup,0x800);
            PAP.scale_open=0;
            break;

		case 0xD1: punchium_sfx_play(data, v_counter, retaddr); break;
		case 0xD2: punchium_sfx_off(data, v_counter, retaddr, lcv); break;
		case 0xD3: punchium_sfx_loop(data, v_counter, retaddr); break;

		case 0xDA: punchium_decoder(data); break;
		case 0xDB: punchium_decoder_copy(data); break;
		case 0xDF: punchium_sram_read(data); break;
		case 0xE0: punchium_sram_write(data); break;
        case 0xf4:
            if (!PAP.scale_open) memcpy(PAP.scale_backup,punchium_s.ram+0x200,0x800);
            PAP.scale_open=1;
            punchium_scaler_init(data);
            break;
		case 0xF5: punchium_scaler(data); break;

        default: break;
	}


}

static int punchium_addr_test(uint32 address, int mode)
{
#if DEBUG_MODE
	return 0;
#endif


	if( address < 0x100 ) return 0;  /* exception table */

	if( skip_boot1 ) {
		if( address == 0x14CE ) {
			skip_boot1 = 0;
		}
		return 0;
	}


#if DEBUG_MODE
	if( mode == 0 ) {
		if( address >= 0x8000 ) return 0;
	}
#endif


#if DEBUG_MODE
	if( address >= 0x2000 && address < 0x8000 ) return 0;
#endif

#if DEBUG_MODE
	if( address >= 0x200 && address < 0xb00 ) return 0;
#endif

#if DEBUG_MODE
	if( address >= 0xb00 && address < 0xf00 ) return 0;
	if( address >= 0x1f20 && address < 0x1f90 ) return 0;  /* exp.s */
#endif

#if DEBUG_MODE
	if( address >= 0xF80 && address < 0x1290 ) return 0;  /* OBJ list */
#endif

#if 0
	if( address >= 0x1290 && address < 0x1400 ) {
		return 0;
	}
#endif

#if 0
	if( address >= 0x1B40 && address < 0x1b90 ) {
		return 1;
	}
#endif

#if 0
	if( address >= 0xd80 && address < 0xf80 ) {
		return 1;
	}
#endif

#if DEBUG_MODE
	if( address >= 0x1400 && address < 0x1800 ) return 0;  /* DMA list */
#endif

#if DEBUG_MODE
	if( address >= 0x1800 && address < 0x1A00 ) return 0;  /* DAC list ?? */
#endif

#if DEBUG_MODE
	if( address == 0x1F10 ) return 0;  /* DMA size = header [10h] + packet [x words] */
	if( address == 0x1F16 ) return 0;  /* DMA transfer count */
	if( address == 0x1F18 ) return 0;  /* OBJ count */
	if( address == 0x1F12 ) return 0;  /* sprite ram available ??? 0B00 or 1200 */
#endif

#if DEBUG_MODE
	if( address >= 0x1b98 && address < 0x1c00 ) return 0;  /* soundshock x26 */
#endif


	if( address == 0x1FEA ) return 0;  /* DM command */


	//if( address == 0x1FE4 ) return 0;  /* DM ?? */
	//if( address == 0x1FE6 ) return 0;  /* DM ?? */

	return 1;
}

// Обработчики чтения из RAM (с эмуляцией регистров).
#include "mailbox.h"
static inline unsigned int FASTCALL punchium_r8(uint32 address)
{
    if (address>=0x1fe4 && address<0x1fee)
        return (pap_status(address&~1u)>>((address&1) ? 0 : 8))&255;
    if (address>=0xc000) {
        unsigned lane=1+(address&1);
        if (PAP.stream_lane && PAP.stream_lane!=lane) PAP.stream_lane=0;
        else if (pap_streaming(address)) {
            PAP.stream_latch=pap_read_stream();
            PAP.stream_lane=lane;
        } else return punchium_s.ram[address^1];
        return (PAP.stream_latch>>((address&1) ? 0 : 8))&255;
    }
    int data = punchium_s.ram[address^1];

#if DEBUG_MODE
	if( punchium_addr_test(address, 0) ) {
		snprintf(error_str, sizeof(error_str), "[%04X:%04X] R8 %04X = %04X\n",
			(m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff, address, data);

		DEBUG_OUTPUT(error_str);
	}
#endif



	return data;
}

// Обработчики чтения из RAM (с эмуляцией регистров).
static inline unsigned int FASTCALL punchium_r16(uint32 address)
{
    if (address>=0x1fe4 && address<0x1fee) return pap_status(address);
    if (address>=0xc000) {
        PAP.stream_lane=0;
        if (pap_streaming(address)) return pap_read_stream();
    }
    int data=PAP_WORD(address);

#if DEBUG_MODE
	if( punchium_addr_test(address, 0) ) {
		snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] R16 %04X = %04X\n",
			v_counter, (m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff, address, data);

		DEBUG_OUTPUT(error_str);
	}
#endif

	return data;
}

// Обработчики записи в RAM (с триггерами команд).
static inline void FASTCALL punchium_w8(uint32 address, uint32 data)
{
#if DEBUG_MODE
	if( punchium_addr_test(address, 1) ) {
		snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] W8 %04X = %02X\n",
			v_counter, (m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff, address, data);

		DEBUG_OUTPUT(error_str);
	}
#endif

	/* The cartridge ignores console byte writes to its dual-port RAM. */
	(void)address; (void)data;
}

// Обработчики записи в RAM (с триггерами команд).
static inline void FASTCALL punchium_w16(uint32 address, uint32 data)
{
#if DEBUG_MODE
	if( punchium_addr_test(address, 1) ) {
		snprintf(error_str, sizeof(error_str), "[%d] [%04X:%04X] W16 %04X = %04X\n",
			v_counter, (m68k.prev_pc>>16)&0xffff, m68k.prev_pc&0xffff, address, data);

		DEBUG_OUTPUT(error_str);
	}

	if( address >= 0x1E10 && address <= 0x1E30 ) punchium_cmd_count++;
#endif

    if (PAP.deadline) pap_service(m68k.cycles);
    PAP_WORD(address)=data;
    if (address==0x1fea || address==0x1fec) {
        pap_post(address,data);
        punchium_cmd_count=0;
    }
}

// Работа с IO-портами (TMSS, управление банками).
static inline unsigned int FASTCALL punchium_io_r8(uint32 address)
{
	if( address == 0xA14101 )
		return punchium_tmss;

	return ctrl_io_read_byte(address);
}

// Работа с IO-портами (TMSS, управление банками).
static inline void FASTCALL punchium_io_w8(uint32 address, uint32 data)
{
	if( address >= 0xA130F3 && address <= 0xA130FF )  /* no bank mapper */
		return;

	if( address == 0xA14101 ) {
		punchium_tmss = data;
		return;
	}

	ctrl_io_write_byte(address, data);
}

// Настройка memory map для M68k: назначает обработчики чтения/записи для областей памяти (RAM, IO).
static void punchium_map()
{
	m68k.memory_map[0x00].base	= punchium_s.ram;
	m68k.memory_map[0x00].read8   = punchium_r8;
	m68k.memory_map[0x00].read16  = punchium_r16;
	m68k.memory_map[0x00].write8  = punchium_w8;
	m68k.memory_map[0x00].write16 = punchium_w16;

	m68k.memory_map[0xA1].read8  = punchium_io_r8;
	m68k.memory_map[0xA1].write8 = punchium_io_w8;

	zbank_memory_map[0x00].read  = punchium_r8;
	zbank_memory_map[0x00].write = punchium_w8;
}

// Первичная инициализация: настройка памяти, загрузка указателей на ресурсы (музыка, SFX, спрайты), патчинг ROM.
static void punchium_init()
{
    skip_boot1=1; punchium_tmss=1; punchium_cmd_count=0;

	punchium_map();


#if TILE_CACHE_ENABLE
	init_tile_cache();
#endif

	memset(&punchium_s, 0, sizeof(punchium_s));
	memcpy(punchium_s.ram, cart.rom, 0x10000);


    /* Initialize the resource view before loading a saved state. */
    uint32 ptr=pap_long(cart.rom,0xaf77c);
    if ((ptr&1) || ptr>cart.romsize-0x784) ptr=0;
    punchium_music_ptr=pap_long(cart.rom,0x10054);
    PAP.programs=pap_long(cart.rom,0x10058);
    PAP.psg=pap_long(cart.rom,0x1005c);
    PAP.pan[0]=PAP.pan[1]=PAP.pan_target[0]=PAP.pan_target[1]=128;
    PAP.slots=53;
    punchium_wave_ptr=pap_long(cart.rom,ptr+0x774);
    punchium_sfx_ptr=pap_long(cart.rom,ptr+0x778);
    punchium_sprite_ptr=pap_long(cart.rom,0x10014);
    punchium_tile_ptr=pap_long(cart.rom,ptr+0x780);

	punchium_decoder_type(punchium_sprite_ptr, punchium_obj_ram, sizeof(punchium_obj_ram));
	object_source=punchium_sprite_ptr;
	punchium_s.decoder_size = 0;

    /* The game and the mini-game see different instrument windows.
     * Command 84 switches back to the untouched mini-game ROM view. */
    for (unsigned pos=0x2000;pos<0x8000;pos+=2) PAP_WORD(pos)^=0xa8a2;
    PAP_WORD(0x192)=0x3634;
    PAP_WORD(0x1d1c)=4;
    PAP_WORD(0x1d2c)|=0x100;
    PAP_WORD(0x1562)=1;
    PAP_WORD(0x1564)=0x0100;
    PAP_WORD(0x1fea)=PAP_WORD(0x1fec)=0;
    PAP_WORD(0x1ff0)=PAP_WORD(0x1ff2)=0x8000;


	punchium_s.rng=0x6d2b79f5U;
	punchium_s.echo_pan=paprium_random();


	punchium_s.music_segment = -1;
}

// Полный сброс состояния игры: сбрасывает флаги загрузки, очищает состояние звука/графики.
static void punchium_reset()
{
	punchium_init();
    /* HLE boot bypasses the cartridge's sound initialization. A console-only
     * reset leaves the minigame's PSG tone running otherwise. Reset both the
     * sources and their resamplers so no old tone or delta baseline survives. */
    sound_reset();
    audio_reset();

	//extern int trace_start;
	//trace_start = 1;
	skip_boot1 = 1;
}

/* The object table and tile cache are derived from the ROM. Do not duplicate
 * them in every rewind snapshot; reconstruct only when its source changes. */
static int punchium_context_save(uint8 *state) {
    int extra[9]={skip_boot1,punchium_tmss,punchium_cmd_count,punchium_music_ptr,
        punchium_wave_ptr,punchium_sfx_ptr,punchium_tile_ptr,punchium_sprite_ptr,2};
    memcpy(state,&punchium_s,sizeof(punchium_s));
    memcpy(state+sizeof(punchium_s),extra,sizeof(extra));
    return sizeof(punchium_s)+sizeof(extra);
}
static int punchium_context_load(uint8 *state) {
    int extra[9];
    memcpy(&punchium_s,state,sizeof(punchium_s));
    memcpy(extra,state+sizeof(punchium_s),sizeof(extra));
    skip_boot1=extra[0];punchium_tmss=extra[1];punchium_cmd_count=extra[2];
    punchium_music_ptr=extra[3];punchium_wave_ptr=extra[4];punchium_sfx_ptr=extra[5];
    punchium_tile_ptr=extra[6];punchium_sprite_ptr=extra[7];
    if (object_source!=punchium_sprite_ptr) {
        const int size=punchium_s.decoder_size;
        punchium_decoder_type(punchium_sprite_ptr,punchium_obj_ram,sizeof(punchium_obj_ram));
        object_source=punchium_sprite_ptr;punchium_s.decoder_size=size;
    }
    punchium_map();
    if (extra[8]<2) {
        if (PAP_WORD(6)!=0x8200) {
            for (unsigned pos=0x2000;pos<0x8000;pos+=2)
                PAP_WORD(pos)=*(uint16_t *)(cart.rom+pos)^0xa8a2;
        }
        memset(&PAP,0,sizeof PAP);
        PAP.programs=pap_long(cart.rom,0x10058);
        PAP.psg=pap_long(cart.rom,0x1005c);
        PAP.slots=53;
        pap_volume(0,punchium_s.music_volume&255,0);
        pap_volume(1,punchium_s.sfx_volume&255,0);
        if (punchium_s.music_track) punchium_music(128|punchium_s.music_track);
        PAP.initialized=1;
    } else {
        if (PAP.count>15 || PAP.slots>53 || (unsigned)PAP.packet_len>sizeof PAP.packet ||
            (unsigned)PAP.dac_count>sizeof PAP.dac || (unsigned)PAP.length>sizeof punchium_s.music_ram ||
            (unsigned)punchium_s.echo_ptr>=8000) {
            memset(&PAP,0,sizeof PAP);
            punchium_s.echo_ptr=0;
            pap_stop();
        }
        if (PAP.length) pap_bank_load();
    }
    return sizeof(punchium_s)+sizeof(extra);
}
