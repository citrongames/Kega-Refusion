/*
 * Kega Refusion host-independent SH-2 reference bridge.
 * Adapted from PicoDrive cpu/sh2/sh2.c and mame/sh2pico.c:
 * (C) notaz, 2009,2010; (C) irixxxx, 2019-2024.
 * Licensed under the non-commercial terms in third_party/picodrive32x/COPYING.
 * Changed for Kega Refusion: per-instance callbacks, cycle accounting,
 * pointer-free snapshots, and no Pico/global CPU/frontend dependencies.
 * The included opcode implementation retains its notice; ORIGIN.txt records
 * the narrow well-defined sign-extension corrections.
 */
#include "sh2_interpreter.h"
#ifdef KEGA_SH2_DRC
#include "drc_internal.h"
#endif
#include <picodrive32x/cpu/sh2/sh2.h>
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

struct KegaSh2 {
    SH2 core; /* First member: same context/address can later execute the DRC. */
    KegaSh2Host host;
    void *allocation;
    uint64_t cycles;
    bool running, stop, idle_fastpath, cart_reserved, force_interpreter;
    KegaSh2InternalIrqAck internal_ack;
    void *internal_ack_user;
    KegaSh2DebugCallback debug;
    void *debug_user;
    unsigned debug_mask;
    KegaSh2TraceCallback trace;
    void *trace_user;
    unsigned trace_mask;
    KegaSh2CoverageCallback coverage;
    void *coverage_user;
    unsigned coverage_mask;
    uint32_t cache_tags[256];
    uint8_t cache_lru[64];
    uint8_t cache_code[256];
    uint32_t cache_fast_tag[64],cache_fast_offset[64];

};

static KegaSh2 *owner(SH2 *core) { return (KegaSh2 *)core; }
/* The machine's SDRAM and local data array store native 16-bit words.
 * SH-2 byte reads select the high or low byte of that numeric word. */
static void *plain_base(SH2 *s, uint32_t a, uint32_t *offset) {
    if (s->p_da && (a & 0xe0000000u)==0xc0000000u) {
        *offset=a & 0xfffu;
        return s->p_da;
    }
    if (s->p_sdram && (a & 0xc6000000u)==0x06000000u) {
        *offset=a & 0x3ffffu;
        return s->p_sdram;
    }
    return NULL;
}
static uint16_t plain_word(const void *base, uint32_t offset) {
    uint16_t word;
    memcpy(&word, (const uint8_t *)base + offset, sizeof(word));
    return word;
}
/* The SH-2 cartridge window repeats every 4 MiB. Only the first
 * word of a longword is aligned to two bytes on this bus. */
static inline const uint16_t *rom_page(SH2 *s, uint32_t a) {
    const uint16_t *const *pages = owner(s)->host.rom_pages;
    return pages && kega_sh2_cart_address(a) ? pages[(a >> 16) & 63] : NULL;
}
void kega_sh2_cover_storage(KegaSh2 *c, unsigned kind, uint32_t address,
                            const uint8_t *bytes, unsigned width)
{
    if (c->coverage && c->running)
        c->coverage(c->coverage_user, c, kind, address, bytes, width);
}

static void cover_access(KegaSh2 *c, SH2 *s, unsigned kind, uint32_t address, unsigned width)
{
    uint32_t offset;
    const bool fetch = kind == KEGA_SH2_COV_EXEC;
    const uint8_t *plain = fetch && (address & 1) ? NULL : plain_base(s, address, &offset);
    if (plain) {
        kega_sh2_cover_storage(c, kind, address, plain + (offset & ~(width - 1u)), width);
        return;
    }

    if (!fetch) {
        const uint16_t *page = rom_page(s, address);
        offset = address & 0xffff;
        if (page && (width != 4 || (offset & ~1u) < 0xfffe)) {
            if (width != 1) offset &= ~1u;
            kega_sh2_cover_storage(c, kind, address, (const uint8_t *)page + offset, width);
            return;
        }
    }

    if (c->host.coverage_origin)
        c->host.coverage_origin(c->host.user, c, kind, address, width);
    else
        kega_sh2_cover_storage(c, kind, address, NULL, width);
}

static uint8_t bus_read8(SH2 *s, uint32_t a) {
    uint32_t offset;
    const void *base=plain_base(s,a,&offset);
    if (base) {
        uint16_t word=plain_word(base,offset & ~1u);
        return (uint8_t)(word >> ((offset & 1u) ? 0 : 8));
    }
    const uint16_t *page = rom_page(s, a);
    unsigned index = (a & 0xffff) >> 1;
    if (page) return (uint8_t)(page[index] >> ((a & 1) ? 0 : 8));
    KegaSh2 *c = owner(s); return c->host.read8(c->host.user, c, a);
}
static uint16_t bus_read16(SH2 *s, uint32_t a) {
    uint32_t offset;
    const void *base=plain_base(s,a,&offset);
    if (base) return plain_word(base,offset & ~1u);
    const uint16_t *page = rom_page(s, a);
    unsigned index = (a & 0xffff) >> 1;
    if (page) return page[index];
    KegaSh2 *c = owner(s); return c->host.read16(c->host.user, c, a);
}
static uint16_t bus_fetch16(SH2 *s, uint32_t a) {
    uint32_t offset;
    const void *base=(a & 1u) ? NULL : plain_base(s,a,&offset);
    if (base) return plain_word(base,offset);
    KegaSh2 *c = owner(s);
    return c->host.fetch16 ? c->host.fetch16(c->host.user, c, a) : bus_read16(s, a);
}
static uint32_t bus_read32(SH2 *s, uint32_t a) {
    uint32_t offset;
    const void *base=plain_base(s,a,&offset);
    if (base) {
        offset &= ~3u;
        return ((uint32_t)plain_word(base,offset) << 16) |
            plain_word(base,offset+2u);
    }
    const uint16_t *page = rom_page(s, a);
    unsigned index = (a & 0xffff) >> 1;
    if (page && index < 0x7fff) return ((uint32_t)page[index] << 16) | page[index + 1];
    KegaSh2 *c = owner(s); return c->host.read32(c->host.user, c, a);
}
/* Plain machine RAM has no write side effects other than translated code
   invalidation. Check the affected native word(s), including unaligned
   guest addresses and physical mirrors, before changing their contents. */
static inline bool store_plain(SH2 *s, uint32_t a, uint32_t v, unsigned size) {
    uint32_t offset;
    uint8_t *base=plain_base(s,a,&offset);
    if (!base) return false;
    offset &= ~(size-1u);
#ifdef KEGA_SH2_DRC
    bool local=(a & 0xe0000000u)==0xc0000000u;
    const uint8_t *marked=local?s->p_drcblk_da:s->p_drcblk_ram;
    if (marked && (marked[offset>>1] || (size==4 && marked[(offset>>1)+1]))) {
        uint32_t physical=(local?0xc0000000u:0x06000000u) | offset;
        kega_sh2_drc_invalidate(owner(s),physical,size);
    }
#endif
    uint16_t word=(uint16_t)v;
    if (size==1) {
        unsigned shift=(offset & 1u)?0:8;
        offset &= ~1u;
        word=(uint16_t)((plain_word(base,offset) & ~(0xffu<<shift)) | ((v & 0xffu)<<shift));
    } else if (size==4) {
        uint16_t high=(uint16_t)(v>>16);
        memcpy(base+offset,&high,sizeof(high));
        offset+=2;
    }
    memcpy(base+offset,&word,sizeof(word));
    return true;
}
/* With both RAM windows mapped, store_plain has already handled every
 * address that can contain translated writable code. Callback-only hosts
 * still need the explicit invalidation before writing their backing store. */
static void bus_write8(SH2 *s, uint32_t a, uint8_t v) {
    if (store_plain(s,a,v,1)) return;
    KegaSh2 *c = owner(s);
#ifdef KEGA_SH2_DRC
    if (!s->p_da || !s->p_sdram) kega_sh2_drc_invalidate(c,a,1);
#endif
    c->host.write8(c->host.user, c, a, v);
}
static void bus_write16(SH2 *s, uint32_t a, uint16_t v) {
    if (store_plain(s,a,v,2)) return;
    KegaSh2 *c = owner(s);
#ifdef KEGA_SH2_DRC
    if (!s->p_da || !s->p_sdram) kega_sh2_drc_invalidate(c,a,2);
#endif
    c->host.write16(c->host.user, c, a, v);
}
static void bus_write32(SH2 *s, uint32_t a, uint32_t v) {
    if (store_plain(s,a,v,4)) return;
    KegaSh2 *c = owner(s);
#ifdef KEGA_SH2_DRC
    if (!s->p_da || !s->p_sdram) kega_sh2_drc_invalidate(c,a,4);
#endif
    c->host.write32(c->host.user, c, a, v);
}

/* SH7604 functional unified cache: 64 sets, four 16-byte ways,
 * write-through/no-write-allocate. Timing remains the existing bus model. */
static unsigned cache_ccr(SH2 *s) { return (s->peri_regs[0x90/4]>>8)&255; }
static inline __attribute__((always_inline)) int cache_lookup(KegaSh2 *c,uint32_t a) {
    unsigned set=(a>>4)&63,tag=a>>10;
    if((c->cache_fast_tag[set]&0xfffff)==tag)return (int)(c->cache_fast_offset[set]/16);
    if(c->cache_tags[192+set]==tag)return 192+set;
    if(c->cache_tags[128+set]==tag)return 128+set;
    if(c->cache_tags[64+set]==tag)return 64+set;
    if(c->cache_tags[set]==tag)return set;
    return -1;
}
static inline __attribute__((always_inline)) void cache_used(KegaSh2 *c,unsigned index) {
    static const uint8_t clear[4]={0x38,0x26,0x15,0x0b};
    static const uint8_t setbits[4]={0,0x20,0x14,0x0b};
    unsigned set=index&63,way=index>>6;
    if((c->cache_fast_tag[set]&0xfffff)==c->cache_tags[index])return;
    c->cache_fast_tag[set]=c->cache_tags[index]|((uint32_t)c->cache_code[index]<<20);
    c->cache_fast_offset[set]=index*16;
    c->cache_lru[set]=(c->cache_lru[set]&~clear[way])|setbits[way];
}
static void cache_mark_code(KegaSh2 *c,unsigned index,unsigned mask) {
    c->cache_code[index]|=(uint8_t)mask;
    if((c->cache_fast_tag[index&63]&0xfffff)==c->cache_tags[index])
        c->cache_fast_tag[index&63]=c->cache_tags[index]|((uint32_t)c->cache_code[index]<<20);
}
static unsigned cache_victim(KegaSh2 *c,unsigned set,unsigned ccr) {
    unsigned lru=c->cache_lru[set],way;
    if(ccr&8)way=(lru&1)?2:3;
    else if((lru&0x38)==0x38)way=0;
    else if((lru&0x26)==6)way=1;
    else if((lru&0x15)==1)way=2;
    else way=3;
    return way*64+set;
}
static inline __attribute__((always_inline)) uint32_t cache_value(SH2 *s,unsigned index,uint32_t a,unsigned size) {
    const uint16_t *words=(const uint16_t *)(const void *)s->data_array;
    unsigned off=index*8+((a&15)&~(size-1))/2;
    if(size==1)return (words[off]>>((a&1)?0:8))&255;
    if(size==2)return words[off];
    return ((uint32_t)words[off]<<16)|words[off+1];
}
static inline __attribute__((always_inline)) void cache_store(SH2 *s,unsigned index,uint32_t a,uint32_t v,unsigned size) {
    uint16_t *words=(uint16_t *)(void *)s->data_array;
    unsigned off=index*8+((a&15)&~(size-1))/2;
    if(size==1) { unsigned shift=(a&1)?0:8;words[off]=(words[off]&~(255u<<shift))|((v&255)<<shift); }
    else if(size==2)words[off]=(uint16_t)v;
    else {words[off]=(uint16_t)(v>>16);words[off+1]=(uint16_t)v;}
}
/* Translation metadata is not architectural state. Discard translated
 * code only when removing a line would actually change its instruction words. */
static void cache_discard_code_mask(KegaSh2 *c,unsigned index,unsigned mask) {
    c->cache_fast_tag[index&63]=UINT32_MAX;
#ifdef KEGA_SH2_DRC
    if(mask && !(c->cache_tags[index]&0x80000)) {
        uint32_t a=(c->cache_tags[index]<<10)|((index&63)<<4);
        if(c->host.can_idle_fetch && !c->host.can_idle_fetch(c->host.user,c,a,16)) {
            kega_sh2_drc_flush();c->cache_code[index]=0;return;
        }
        uint32_t offset;
        const uint8_t *plain=plain_base(&c->core,a,&offset);
        const uint16_t *page=plain?NULL:rom_page(&c->core,a);
        const uint8_t *mapped=plain?plain+offset:page?(const uint8_t *)(page+((a&0xffff)/2)):NULL;
        /* Purging an unchanged native line need not peek eight separate words. */
        if(!mapped || memcmp(c->core.data_array+index*16,mapped,16)) {
            for(unsigned n=0;n<8;n++)if((mask&(1u<<n)) &&
                cache_value(&c->core,index,a+n*2,2)!=bus_fetch16(&c->core,a+n*2)) {
                kega_sh2_drc_flush();break;
            }
        }
    }
#endif
    c->cache_code[index]=0;
}
static void cache_discard_code(KegaSh2 *c,unsigned index) {
    cache_discard_code_mask(c,index,c->cache_code[index]);
}
static unsigned cache_fill(KegaSh2 *c,SH2 *s,uint32_t a,unsigned ccr) {
    unsigned index=cache_victim(c,(a>>4)&63,ccr);
    cache_discard_code(c,index);
    uint32_t base=a&~15u,offset;
    const uint8_t *plain=plain_base(s,base,&offset);
    const uint16_t *page=plain?NULL:rom_page(s,base);
    /* Native-word mappings cannot cross a 4 KiB/64 KiB boundary here.
     * MMIO still performs its four bus transfers. */
    if(plain)memcpy(s->data_array+index*16,plain+offset,16);
    else if(page)memcpy(s->data_array+index*16,page+((base&0xffff)/2),16);
    else for(unsigned n=0;n<16;n+=4)cache_store(s,index,base+n,bus_read32(s,base+n),4);
    c->cache_tags[index]=a>>10;
    return index;
}
static inline __attribute__((always_inline)) uint32_t cache_read(SH2 *s,uint32_t a,unsigned size,bool code) {
    KegaSh2 *c=owner(s);unsigned ccr=cache_ccr(s);int index;
    if(a<0x20000000u && (ccr&1)) {
        index=cache_lookup(c,a);
        if(index<0 && !(ccr&(code?2:4))) {
            index=(int)cache_fill(c,s,a,ccr);
        }
        if(index>=0) {cache_used(c,(unsigned)index);if(code)cache_mark_code(c,(unsigned)index,1u<<((a&15)/2));return cache_value(s,(unsigned)index,a,size);}
    }
    if((a>>29)==3 && size==4) {
        unsigned set=(a>>4)&63;uint32_t tag=c->cache_tags[(ccr>>6)*64+set];
        return ((tag&0x7ffff)<<10)|((uint32_t)c->cache_lru[set]<<4)|((tag&0x80000)?0:2);
    }
    if(code)return bus_fetch16(s,a);
    return size==1?bus_read8(s,a):size==2?bus_read16(s,a):bus_read32(s,a);
}
void kega_sh2_cache_control(KegaSh2 *c,unsigned value) {
    if(!c)return;
    memset(c->cache_fast_tag,255,sizeof(c->cache_fast_tag));
    unsigned count=(value&0x10)?256:0;
    for(unsigned n=0;n<count;n++) {cache_discard_code(c,n);c->cache_tags[n]=0x80000;}
    if(count)memset(c->cache_lru,0,sizeof(c->cache_lru));
#ifdef KEGA_SH2_DRC
    if(!count && ((value^cache_ccr(&c->core))&1)) {
        /* CE changes the instruction source, not necessarily its bytes. On
         * disable, validate translated cached words against memory. On enable
         * without purge, uncached translations may exist for any resident word.
         * Keep both CPUs' translations when the new view is identical. Literal
         * loads and instruction allocation guards test the live cache state. */
        bool enabling=(value&1)!=0;
        for(unsigned n=0;n<256;n++)
            cache_discard_code_mask(c,n,enabling?255u:c->cache_code[n]);
    }
#endif
}
static inline __attribute__((always_inline)) void cache_write(SH2 *s,uint32_t a,uint32_t v,unsigned size) {
    KegaSh2 *c=owner(s);unsigned ccr=cache_ccr(s);
    if((a>>29)==2) {
        int index=cache_lookup(c,a&0x1fffffff);
        while(index>=0) {cache_discard_code(c,(unsigned)index);c->cache_tags[index]|=0x80000;index=cache_lookup(c,a&0x1fffffff);}
        return;
    }
    if((a>>29)==3) {
        if(size==4) {
            unsigned set=(a>>4)&63,index=(ccr>>6)*64+set;
            cache_discard_code(c,index);
#ifdef KEGA_SH2_DRC
            /* Changing the tag can make existing bytes executable elsewhere. */
            kega_sh2_drc_flush();
#endif
            c->cache_tags[index]=((a>>10)&0x7ffff)|((a&4)?0:0x80000);
            c->cache_lru[set]=(v>>6)&63;
        }
        return;
    }
#ifdef KEGA_SH2_DRC
    if((a&0xe0000000u)==0xc0000000u) {
        unsigned index=(a&0xfff)/16,mask=(size==4?3u:1u)<<(((a&15)&~(size-1))/2);
        if((c->cache_code[index]&mask) && cache_value(s,index,a,size)!=v)kega_sh2_drc_flush();
    }
#endif
    /* SH7604 8.4.3: cache-through writes also update resident lines. */
    if(a<0x40000000u && (ccr&1)) {
        int index=cache_lookup(c,a&0x1fffffffu);
        if(index>=0) {
#ifdef KEGA_SH2_DRC
            unsigned mask=(size==4?3u:1u)<<(((a&15)&~(size-1))/2);
            if((c->cache_code[index]&mask) && cache_value(s,(unsigned)index,a,size)!=v)kega_sh2_drc_flush();
#endif
            cache_store(s,(unsigned)index,a,v,size);cache_used(c,(unsigned)index);
        }
    }
    if(size==1)bus_write8(s,a,(uint8_t)v);else if(size==2)bus_write16(s,a,(uint16_t)v);else bus_write32(s,a,v);
}
static uint8_t raw_read8(SH2 *s,uint32_t a) {return (uint8_t)cache_read(s,a,1,false);}
static uint16_t raw_read16(SH2 *s,uint32_t a) {return (uint16_t)cache_read(s,a,2,false);}
static uint32_t raw_read32(SH2 *s,uint32_t a) {return cache_read(s,a,4,false);}
static uint16_t fetch16(SH2 *s,uint32_t a) {return (uint16_t)cache_read(s,a,2,true);}
static void raw_write8(SH2 *s,uint32_t a,uint8_t v) {cache_write(s,a,v,1);}
static void raw_write16(SH2 *s,uint32_t a,uint16_t v) {cache_write(s,a,v,2);}
static void raw_write32(SH2 *s,uint32_t a,uint32_t v) {cache_write(s,a,v,4);}

static uint8_t read8(SH2 *s, uint32_t a) {
    KegaSh2 *c=owner(s);
    if (c->coverage_mask & KEGA_SH2_COV_READ) cover_access(c,s,KEGA_SH2_COV_READ,a,1);
    uint8_t value=raw_read8(s,a);
    if(__builtin_expect((c->debug_mask & 2u)!=0,0))c->debug(c->debug_user,2,a,value,1);
    return value;
}
static uint16_t read16(SH2 *s, uint32_t a) {
    KegaSh2 *c=owner(s);
    if (c->coverage_mask & KEGA_SH2_COV_READ) cover_access(c,s,KEGA_SH2_COV_READ,a,2);
    uint16_t value=raw_read16(s,a);
    if(__builtin_expect((c->debug_mask & 2u)!=0,0))c->debug(c->debug_user,2,a,value,2);
    return value;
}
static uint32_t read32(SH2 *s, uint32_t a) {
    KegaSh2 *c=owner(s);
    if (c->coverage_mask & KEGA_SH2_COV_READ) cover_access(c,s,KEGA_SH2_COV_READ,a,4);
    uint32_t value=raw_read32(s,a);
    if(__builtin_expect((c->debug_mask & 2u)!=0,0))c->debug(c->debug_user,2,a,value,4);
    return value;
}

static void write8(SH2 *s, uint32_t a, uint8_t value) {
    raw_write8(s,a,value);
    KegaSh2 *c=owner(s);
    if(__builtin_expect((c->debug_mask & 4u)!=0,0))c->debug(c->debug_user,4,a,value,1);
}
static void write16(SH2 *s, uint32_t a, uint16_t value) {
    raw_write16(s,a,value);
    KegaSh2 *c=owner(s);
    if(__builtin_expect((c->debug_mask & 4u)!=0,0))c->debug(c->debug_user,4,a,value,2);
}
static void write32(SH2 *s, uint32_t a, uint32_t value) {
    raw_write32(s,a,value);
    KegaSh2 *c=owner(s);
    if(__builtin_expect((c->debug_mask & 4u)!=0,0))c->debug(c->debug_user,4,a,value,4);
}

/* Only the opcode implementation is included, not Pico's dispatcher. */
typedef int8_t INT8;
typedef int16_t INT16;
typedef int32_t INT32;
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
#define sh2_state SH2
#define RB(s,a) read8((s),(a))
/* TAS bypasses the cache only for its read (SH7604 8.4.4). */
#define RBT(s,a) read8((s), (a)<0x20000000u ? (a)|0x20000000u : (a))
#define RW(s,a) read16((s),(a))
#define RL(s,a) read32((s),(a))
#define WB(s,a,v) write8((s),(a),(uint8_t)(v))
#define WW(s,a,v) write16((s),(a),(uint16_t)(v))
#define WL(s,a,v) write32((s),(a),(v))
#define T 0x00000001u
#define S 0x00000002u
#define I 0x000000f0u
#define Q 0x00000100u
#define M 0x00000200u
#define AM 0xc7ffffffu
#define FLAGS (M|Q|I|S|T)
#define Rn ((opcode >> 8) & 15)
#define Rm ((opcode >> 4) & 15)
#define BUSY_LOOP_HACKS 0 /* Reference path; keep native idle/poll hints intact. */
#define rlog(x) ((void)0)
#define rlog1(...) ((void)0)
#define rlog2(...) ((void)0)
#define logerror(...) ((void)0)
#include <picodrive32x/cpu/sh2/mame/sh2.c>

static void refresh_irq(SH2 *s) {
    s->pending_level = s->pending_irl > s->pending_int_irq
        ? s->pending_irl : s->pending_int_irq;
    s->test_irq = 1;
}

static int REGPARM(2) acknowledge_irq(SH2 *s, int level) {
    KegaSh2 *c = owner(s);
    unsigned vector;
    /* SH7604 table5.4: external IRL wins ties against on-chip modules. */
    if (s->pending_irl >= s->pending_int_irq) {
        vector = c->host.irq_ack
            ? c->host.irq_ack(c->host.user, c, (unsigned)level)
            : 64u + (unsigned)level / 2;
    } else {
        vector = (unsigned)s->pending_int_vector;
        s->pending_int_irq = 0;
        refresh_irq(s);
        if (c->internal_ack)
            c->internal_ack(c->internal_ack_user, c, (unsigned)level, vector & 255u);
    }
    return (int)(vector & 255u);
}

/* SH7604 5.5: the 13-clock IRQ minimum assumes one clock for each
 * stacked longword. Unlike ordinary buffered stores (5.7), these two
 * exception-entry transfers are serial dependencies. 32X SDRAM needs
 * two clocks per 16-bit word (Sega 4.4); local data-array storage does not.
 * Called after the two pushes, with SP pointing at the saved PC. */
void kega_sh2_irq_stack_wait(SH2 *s) {
    if (!s->p_sdram) return;
    unsigned extra=0;
    for (unsigned i=0;i<2;i++) {
        uint32_t address=s->r[15]+i*4u;
        if ((address & 0xc6000000u)==0x06000000u) extra+=3;
    }
    if (extra) kega_sh2_add_wait_cycles(owner(s),extra);
}

/* Sega 32X hardware manual, ROM access competition. RV stops external
 * cartridge transfers, not the clock, SDRAM or resident SH7604 lines.
 * This bit lives in the existing CPU state word so a suspended delay slot
 * (including its branch destination) survives rewind and save/load. */
enum { CART_WAIT = 1u << 8 };

bool kega_sh2_cart_reserved(const KegaSh2 *c)
{
    return c->cart_reserved;
}

/* Mode changes are rare. Keep the normal DRC dispatch independent of
 * register reads and instrumentation callbacks. */
static void update_dispatch(KegaSh2 *cpu)
{
    cpu->force_interpreter = cpu->cart_reserved || cpu->debug ||
                             cpu->trace_mask || cpu->coverage_mask;
}

void kega_sh2_set_cart_reserved(KegaSh2 *cpu, bool reserved)
{
    cpu->cart_reserved = reserved;
    update_dispatch(cpu);
}

/* Keep the RV-only cache probes out of the hot opcode loop. */
static __attribute__((cold, noinline)) bool cart_miss(SH2 *s, uint32_t a)
{
    if (!kega_sh2_cart_address(a)) return false;
    return a >= 0x20000000u || !(cache_ccr(s) & 1) || cache_lookup(owner(s), a) < 0;
}

/* Probe operands only in an RV slice. Stop before any register, stack,
 * MMIO or cache-fill side effects. In particular MAC and RTE read twice.
 * pc is the value the interpreter will use after dispatching the opcode. */
static __attribute__((cold, noinline)) bool cart_operand_wait(SH2 *s, uint16_t op, uint32_t pc)
{
    unsigned n = (op >> 8) & 15, m = (op >> 4) & 15, sub = op & 15;
    uint32_t rn = s->r[n], rm = s->r[m], disp = op & 255;
    switch (op >> 12) {
    case 0:
        if (sub == 15) return cart_miss(s, rn) || cart_miss(s, rm + (n == m ? 4 : 0));
        if (sub >= 12) return cart_miss(s, rm + s->r[0]);
        if (sub >= 4 && sub <= 6) return kega_sh2_cart_address(rn + s->r[0]);
        if ((op & 63) == 0x2b) return cart_miss(s, s->r[15]) || cart_miss(s, s->r[15] + 4);
        break;
    case 1: return kega_sh2_cart_address(rn + sub * 4);
    case 2:
        if (sub <= 2) return kega_sh2_cart_address(rn);
        if (sub >= 4 && sub <= 6) return kega_sh2_cart_address(rn - (1u << (sub - 4)));
        break;
    case 4:
        if (sub == 15) return cart_miss(s, rn) || cart_miss(s, rm + (n == m ? 2 : 0));
        if ((op & 63) == 0x1b) return kega_sh2_cart_address(rn); /* TAS */
        if ((op & 0x30) == 0x30) break;
        if (sub == 6 || sub == 7) return cart_miss(s, rn);
        if (sub == 2 || sub == 3) return kega_sh2_cart_address(rn - 4);
        break;
    case 5: return cart_miss(s, rm + sub * 4);
    case 6: return sub < 7 && sub != 3 && cart_miss(s, rm);
    case 8:
        if (n <= 1) return kega_sh2_cart_address(rm + (sub << n));
        if (n == 4 || n == 5) return cart_miss(s, rm + (sub << (n - 4)));
        break;
    case 9: return cart_miss(s, pc + 2 + disp * 2);
    case 12:
        if (n <= 2) return kega_sh2_cart_address(s->gbr + (disp << n));
        if (n == 3) return cart_miss(s, s->vbr + disp * 4); /* TRAPA */
        if (n <= 6) return cart_miss(s, s->gbr + (disp << (n - 4)));
        if (n == 12) return cart_miss(s, s->gbr + s->r[0]);
        if (n >= 13) return kega_sh2_cart_address(s->gbr + s->r[0]);
        break;
    case 13: return cart_miss(s, ((pc + 2) & ~3u) + disp * 4);
    }
    return false;
}

static void take_irq(SH2 *s) {
    int level = s->pending_level;
    s->test_irq = 0;
    if (level > (int)((s->sr >> 4) & 15)) {
        /* An IRQ cannot commit stack/acknowledge before a blocked vector. */
        if (kega_sh2_cart_reserved(owner(s))) {
            unsigned v = s->pending_irl >= s->pending_int_irq
                       ? 64u + (unsigned)level / 2 : (unsigned)s->pending_int_vector;
            if (cart_miss(s, s->vbr + (v & 255) * 4)) {
                s->test_irq = 1;
                s->icount = 0;
                return;
            }
        }
        unsigned vector = (unsigned)s->irq_callback(s, level);
        KegaSh2 *c = owner(s);
        if (c->trace_mask & KEGA_SH2_TRACE_IRQ)
            c->trace(c->trace_user, c, KEGA_SH2_TRACE_IRQ, s->pc, vector, (uint32_t)level);
        s->sr &= FLAGS;
        s->r[15] -= 4; write32(s, s->r[15], s->sr);
        s->r[15] -= 4; write32(s, s->r[15], s->pc);
        kega_sh2_irq_stack_wait(s);
        s->sr = (s->sr & ~I) | ((uint32_t)level << 4);
        s->pc = read32(s, s->vbr + vector * 4);
        s->icount -= 13;
    }
}

/* Dispatch follows PicoDrive sh2pico.c, preserving atomic delay-slot execution. */
int sh2_execute_interpreter(SH2 *s, int cycles) {
    KegaSh2 *c = owner(s);
    const bool rv = __builtin_expect(c->cart_reserved, 0);
    bool retry = (s->state & CART_WAIT) != 0;
    if (rv && retry) return s->icount = 0;
    s->icount = cycles;
    if (!s->delay && !retry) take_irq(s);
    while ((s->icount > 0 && !c->stop) || s->delay) {
        uint16_t opcode;
        if (rv && cart_miss(s, s->delay ? s->delay : s->pc)) goto wait;
        if(__builtin_expect((c->debug_mask & 1u)!=0,0)) {
            c->debug(c->debug_user,1,s->delay?s->delay:s->pc,0,0);
            /* SR edits defer IRQ service until the suspended hook returns.
               The callback may have disabled its own event mask meanwhile. */
            if(s->test_irq && !s->delay && !retry) {
                bool accepted=s->pending_level>(int)((s->sr>>4)&15);
                take_irq(s);
                if(accepted)continue;
            }
        }
        if (s->delay) {
            s->ppc = s->delay;
            if (c->coverage_mask & KEGA_SH2_COV_EXEC)
                cover_access(c,s,KEGA_SH2_COV_EXEC,s->delay,2);
            opcode = fetch16(s, s->delay);
            if (rv && (cart_operand_wait(s, opcode, s->pc) ||
                       ((opcode >> 13) == 5 && cart_miss(s, s->vbr + 6 * 4)))) goto wait;
            if (c->trace_mask & KEGA_SH2_TRACE_EXEC)
                c->trace(c->trace_user, c, KEGA_SH2_TRACE_EXEC, s->ppc, opcode, 0);
            if ((opcode >> 13) == 5) { /* BRA/BSR in a delay slot. */
                s->r[15] -= 4; write32(s, s->r[15], s->sr);
                s->r[15] -= 4; write32(s, s->r[15], s->pc);
                s->pc = read32(s, s->vbr + 6 * 4);
                s->icount -= 5;
                opcode = 9;
            }
            s->pc -= 2;
        } else {
            s->ppc = s->pc;
            if (c->coverage_mask & KEGA_SH2_COV_EXEC)
                cover_access(c,s,KEGA_SH2_COV_EXEC,s->pc,2);
            opcode = fetch16(s, s->pc);
            if (rv && cart_operand_wait(s, opcode, s->pc + 2)) goto wait;
            if (c->trace_mask & KEGA_SH2_TRACE_EXEC)
                c->trace(c->trace_user, c, KEGA_SH2_TRACE_EXEC, s->ppc, opcode, 0);
        }
        if (retry) {
            s->state &= ~CART_WAIT;
            retry = false;
        }
        if(!rv && c->idle_fastpath && !c->debug && !(c->trace_mask & KEGA_SH2_TRACE_EXEC) && !c->coverage_mask && !s->delay && s->icount>0 && !c->stop &&
           opcode==0xaffe && s->pc<=UINT32_MAX-3u && c->host.can_idle_fetch &&
           c->host.can_idle_fetch(c->host.user,c,s->pc,4) &&
           s->pending_level<=(int)((s->sr>>4)&15) && fetch16(s,s->pc+2)==0x0009) {
            /* One complete BRA (2 cycles) + its NOP delay slot (1). The
             * reference always finishes the pair, including budget 1 or 2. */
            unsigned pairs=((unsigned)s->icount+2u)/3u;
            s->ppc=s->pc+2; s->ea=s->pc; s->delay=0;
            s->icount-=(int)(pairs*3u);
            continue;
        }
        s->delay = 0;
        s->pc += 2;
        switch (opcode >> 12) {
        case 0: op0000(s, opcode); break;
        case 1: op0001(s, opcode); break;
        case 2: op0010(s, opcode); break;
        case 3: op0011(s, opcode); break;
        case 4: op0100(s, opcode); break;
        case 5: op0101(s, opcode); break;
        case 6: op0110(s, opcode); break;
        case 7: op0111(s, opcode); break;
        case 8: op1000(s, opcode); break;
        case 9: op1001(s, opcode); break;
        case 10: op1010(s, opcode); break;
        case 11: op1011(s, opcode); break;
        case 12: op1100(s, opcode); break;
        case 13: op1101(s, opcode); break;
        case 14: op1110(s, opcode); break;
        default: op1111(s, opcode); break;
        }
        --s->icount;
        if (s->test_irq && !s->delay) take_irq(s);
    }
    return s->icount;
wait:
    s->state |= CART_WAIT;
    if (s->icount > 0) s->icount = 0;
    return s->icount;
}

KegaSh2 *kega_sh2_create(const KegaSh2Host *host, bool is_slave) {
    void *allocation;
    KegaSh2 *c;
    if (!host || !host->read8 || !host->read16 || !host->read32 ||
        !host->write8 || !host->write16 || !host->write32) return NULL;
    allocation = malloc(sizeof(*c) + 31);
    if (!allocation) return NULL;
    c = (KegaSh2 *)(((uintptr_t)allocation + 31) & ~(uintptr_t)31);
    memset(c, 0, sizeof(*c));
    c->allocation = allocation;
    c->host = *host;
    c->core.is_slave = is_slave ? 1 : 0;
    c->core.irq_callback = acknowledge_irq;
    c->core.run = sh2_execute_interpreter;
    return c;
}
void kega_sh2_destroy(KegaSh2 *cpu) {
    if (cpu && !cpu->running) {
#ifdef KEGA_SH2_DRC
        kega_drc_cpu_destroyed(cpu);
#endif
        free(cpu->allocation);
    }
}
void kega_sh2_set_peer(KegaSh2 *cpu, KegaSh2 *peer) {
    if (cpu) cpu->core.other_sh2 = peer ? &peer->core : NULL;
}
bool kega_sh2_set_idle_fastpath(KegaSh2 *cpu, bool enabled) {
    if(!cpu || cpu->running) return false;
    cpu->idle_fastpath=enabled; return true;
}
struct SH2_ *kega_sh2_native(KegaSh2 *cpu) { return cpu ? &cpu->core : NULL; }
bool kega_sh2_reset(KegaSh2 *cpu) {
    SH2 *s;
    if (!cpu || cpu->running) return false;
    s = &cpu->core;
#ifdef KEGA_SH2_DRC
    kega_sh2_drc_flush();
#endif
    memset(s->r, 0, offsetof(SH2, read8_map));
    s->state = s->poll_addr = s->poll_cycles = s->poll_cnt = s->no_polling = 0;
    s->ea = s->delay = s->test_irq = 0;
    s->icount = s->irq_cycles = 0;
    s->pending_level = s->pending_irl = s->pending_int_irq = s->pending_int_vector = 0;
    s->rts_cache_idx = 0;
    memset(s->rts_cache, -1, sizeof(s->rts_cache));
    memset(s->branch_cache, -1, sizeof(s->branch_cache));
    cpu->cycles = 0; cpu->stop = false;
    kega_sh2_cache_control(cpu,0x10);
    /* Reset vector reads are initialization, outside an executing CPU slice. */
    s->pc = bus_read32(s, 0); s->r[15] = bus_read32(s, 4); s->sr = I;
    return true;
}
uint32_t kega_sh2_run(KegaSh2 *cpu, uint32_t budget) {
    int remaining;
    uint32_t done;
    if (!cpu || cpu->running || !budget || budget > INT_MAX / 2) return 0;
    cpu->running = true; cpu->stop = false;
    cpu->core.state |= SH2_STATE_RUN;
    cpu->core.cycles_timeslice = budget;
    /* RV is changed only by the 68000 between slices. A translated block
     * may contain direct ROM loads or folded literals. Use the interpreter
     * while reserved, without modifying or discarding translated code. */
    if (__builtin_expect(cpu->force_interpreter || (cpu->core.state & CART_WAIT), 0)) {
        remaining = sh2_execute_interpreter(&cpu->core, (int)budget);
    } else {
        remaining = cpu->core.run(&cpu->core, (int)budget);
    }
    done = (uint32_t)((int64_t)cpu->core.cycles_timeslice - remaining);
    cpu->cycles += done;
    cpu->running = false;
    cpu->core.state &= ~SH2_STATE_RUN;
    if (cpu->host.cycles_elapsed)
        cpu->host.cycles_elapsed(cpu->host.user, cpu, done);
    return done;
}
uint64_t kega_sh2_cycles(const KegaSh2 *cpu) {
    if (!cpu) return 0;
    int left=cpu->core.icount;
#ifdef KEGA_SH2_DRC
    if(cpu->core.state & SH2_IN_DRC) left=((int32_t)cpu->core.sr >> 12)+1;
#endif
    return cpu->cycles + (cpu->running
        ? (uint64_t)((int64_t)cpu->core.cycles_timeslice - left) : 0);
}
bool kega_sh2_add_wait_cycles(KegaSh2 *cpu, uint32_t cycles) {
    int64_t remaining;
    if (!cpu || !cpu->running) return false;
#ifdef KEGA_SH2_DRC
    if(cpu->core.state & SH2_IN_DRC) {
        remaining=((int32_t)cpu->core.sr >> 12)-(int64_t)cycles;
        if(remaining < -524288) return false;
        cpu->core.sr=(cpu->core.sr & 0xfffu) | ((uint32_t)remaining << 12);
        return true;
    }
#endif
    remaining = (int64_t)cpu->core.icount - cycles;
    if (remaining < INT_MIN + 128) return false;
    cpu->core.icount = (int)remaining;
    return true;
}
void kega_sh2_end_run(KegaSh2 *cpu) {
    if(!cpu) return;
    cpu->stop=true;
#ifdef KEGA_SH2_DRC
    if(cpu->running && (cpu->core.state & SH2_IN_DRC)) {
        int left=((int32_t)cpu->core.sr >> 12)+1;
        if(left>0) {
            cpu->core.cycles_timeslice-=(unsigned)left;
            cpu->core.sr=(cpu->core.sr & 0xfffu) | 0xfffff000u;
        }
    }
#endif
}
bool kega_sh2_set_irq(KegaSh2 *cpu, unsigned level) {
    if (!cpu || level > 15) return false;
    cpu->core.pending_irl = (int)level; refresh_irq(&cpu->core); return true;
}
bool kega_sh2_set_internal_irq(KegaSh2 *cpu, unsigned level, unsigned vector) {
    if (!cpu || level > 15 || vector > 255) return false;
    cpu->core.pending_int_irq = (int)level;
    cpu->core.pending_int_vector = (int)vector;
    refresh_irq(&cpu->core); return true;
}

void kega_sh2_set_internal_irq_ack(KegaSh2 *cpu, KegaSh2InternalIrqAck callback, void *user) {
    if (cpu) { cpu->internal_ack = callback; cpu->internal_ack_user = user; }
}

#define COPY_FIELD(dst,src,field) memcpy(&(dst)->field, &(src)->field, sizeof((dst)->field))
#define STATE_FIELDS(X) \
    X(r) X(pc) X(ppc) X(pr) X(sr) X(gbr) X(vbr) X(mach) X(macl) \
    X(ea) X(delay) X(test_irq) X(pending_level) X(pending_irl) \
    X(pending_int_irq) X(pending_int_vector) X(state) X(poll_addr) X(poll_cycles) \
    X(poll_cnt) X(no_polling) X(m68krcycles_done) X(mult_m68k_to_sh2) \
    X(mult_sh2_to_m68k) X(data_array) X(peri_regs)
bool kega_sh2_get_state(const KegaSh2 *cpu, KegaSh2State *state) {
    if (!cpu || !state || cpu->running) return false;
    memset(state, 0, sizeof(*state));
    state->version = KEGA_SH2_STATE_VERSION;
#define EXPORT(field) COPY_FIELD(state, &cpu->core, field);
    STATE_FIELDS(EXPORT)
#undef EXPORT
    state->state &= ~(SH2_STATE_RUN | SH2_IN_DRC);
    state->cycles = cpu->cycles;
    memcpy(state->cache_tags,cpu->cache_tags,sizeof(state->cache_tags));
    memcpy(state->cache_lru,cpu->cache_lru,sizeof(state->cache_lru));
    return true;
}
bool kega_sh2_validate_state(const KegaSh2State *state) {
    unsigned pending;
    if (!state || state->version != KEGA_SH2_STATE_VERSION ||
        (state->sr & ~FLAGS) || state->pending_irl > 15 || state->pending_int_irq > 15 ||
        state->pending_int_vector > 255 || state->test_irq > 1 ||
        (state->state & (SH2_STATE_RUN | SH2_IN_DRC))) return false;
    pending = state->pending_irl > state->pending_int_irq
        ? state->pending_irl : state->pending_int_irq;
    for(unsigned n=0;n<256;n++)if(state->cache_tags[n]>0xfffff)return false;
    for(unsigned n=0;n<64;n++)if(state->cache_lru[n]>63)return false;
    if (state->pending_level != pending || state->poll_cnt > INT_MAX) return false;
    return true;
}
bool kega_sh2_set_state(KegaSh2 *cpu, const KegaSh2State *state) {
    if(!cpu || cpu->running || !kega_sh2_validate_state(state)) return false;
#ifdef KEGA_SH2_DRC
    kega_sh2_drc_flush();
#endif
#define IMPORT(field) COPY_FIELD(&cpu->core, state, field);
    STATE_FIELDS(IMPORT)
#undef IMPORT
    cpu->cycles = state->cycles;
    memcpy(cpu->cache_tags,state->cache_tags,sizeof(cpu->cache_tags));
    memcpy(cpu->cache_lru,state->cache_lru,sizeof(cpu->cache_lru));
    memset(cpu->cache_code,0,sizeof(cpu->cache_code));
    memset(cpu->cache_fast_tag,255,sizeof(cpu->cache_fast_tag));
    cpu->core.icount = 0; cpu->core.cycles_timeslice = 0;
    cpu->core.rts_cache_idx = 0;
    memset(cpu->core.rts_cache, -1, sizeof(cpu->core.rts_cache));
    memset(cpu->core.branch_cache, -1, sizeof(cpu->core.branch_cache));
    cpu->stop = false;
    return true;
}

#ifdef KEGA_SH2_DRC
bool kega_sh2_is_running(const KegaSh2 *cpu) { return cpu && cpu->running; }
u32 kega_sh2_host_read(SH2 *s,u32 a,unsigned width) {
    /* Translated execution is inactive whenever the debugger is armed.
       Keep its normal slow-memory adapters free of breakpoint checks. */
    /* Cache-through system/VDP reads have neither a cache lookup nor plain
       storage. Keep the host callback (including peer sync and wait states). */
    if (width==16 && (a & 0xe6000000u)==0x20000000u) {
        KegaSh2 *c=owner(s);
        return c->host.read16(c->host.user,c,a);
    }
    return width==8 ? raw_read8(s,a) : width==16 ? raw_read16(s,a) : raw_read32(s,a);
}
void kega_sh2_host_write(SH2 *s,u32 a,u32 v,unsigned width) {
    if(width==8) raw_write8(s,a,(uint8_t)v); else if(width==16) raw_write16(s,a,(uint16_t)v); else raw_write32(s,a,v);
}
u16 kega_sh2_host_fetch(SH2 *s,u32 a) {
    int index;
    if(a<0x20000000u && (cache_ccr(s)&1) && (index=cache_lookup(owner(s),a))>=0) {
        /* Compilation also peeks at literal pools for analysis/CRC. Only
         * runtime instruction fetches may mark bytes as translated code. */
        return (uint16_t)cache_value(s,(unsigned)index,a,2);
    }
    return bus_fetch16(s,a); /* Translation is a side-effect-free peek. */
}
/* Mark only decoded instruction words, never the literal pool scanned by
 * the compiler. Include resident future lines so self-modifying code cannot
 * change a compiled instruction before its runtime fetch guard is reached. */
void kega_sh2_cache_code_range(SH2 *s,u32 start,u32 end) {
    if(start>=0x20000000u || !(cache_ccr(s)&1))return;
    KegaSh2 *c=owner(s);
    for(u32 a=start;a<end;a+=2) {
        int index=cache_lookup(c,a);
        if(index>=0)cache_mark_code(c,(unsigned)index,1u<<((a&15)/2));
    }
}
size_t kega_sh2_cache_tag_offset(void) {return offsetof(KegaSh2,cache_fast_tag);}
size_t kega_sh2_cache_data_offset(void) {return offsetof(KegaSh2,cache_fast_offset);}
void kega_sh2_cache_fetch(SH2 *s,u32 a,unsigned mask) {
    unsigned ccr=cache_ccr(s);
    if(a>=0x20000000u || !(ccr&1))return;
    KegaSh2 *c=owner(s);
    int index=cache_lookup(c,a);
    if(index<0) {
        if(ccr&2) {(void)bus_fetch16(s,a);return;}
        index=(int)cache_fill(c,s,a,ccr);
    }
    /* The translated instruction already has its value. Perform only the
     * architectural line allocation/LRU access and mark the executed words. */
    cache_used(c,(unsigned)index);
    cache_mark_code(c,(unsigned)index,mask);
}

bool kega_sh2_host_fetch_is_pure(SH2 *s,u32 a,size_t bytes) {
    KegaSh2 *c=owner(s);
    /* Legacy DRC hosts already promise pure code fetches. A supplied predicate
     * narrows that contract for bank/handler pages before any compile peek. */
    return !c->host.can_idle_fetch || c->host.can_idle_fetch(c->host.user,c,a,bytes);
}
int kega_sh2_service_irq(SH2 *s,int remaining) {
    s->icount=remaining;
    if(!s->delay) take_irq(s);
    return s->icount;
}
#endif

void kega_sh2_set_debug(KegaSh2 *cpu,KegaSh2DebugCallback callback,void *user,unsigned mask) {
    if(!cpu)return;
    cpu->debug=callback;cpu->debug_user=user;cpu->debug_mask=callback ? mask & 7u : 0;
    update_dispatch(cpu);
}

void kega_sh2_set_trace(KegaSh2 *cpu, KegaSh2TraceCallback callback, void *user, unsigned mask)
{
    if (!cpu) return;
    cpu->trace = callback;
    cpu->trace_user = user;
    cpu->trace_mask = callback ? mask & (KEGA_SH2_TRACE_EXEC | KEGA_SH2_TRACE_IRQ) : 0;
    update_dispatch(cpu);
}

void kega_sh2_set_coverage(KegaSh2 *cpu, KegaSh2CoverageCallback callback, void *user,
                          unsigned mask)
{
    if (!cpu) return;
    cpu->coverage = callback;
    cpu->coverage_user = user;
    cpu->coverage_mask = callback ? (mask & (KEGA_SH2_COV_EXEC | KEGA_SH2_COV_READ)) : 0;
    update_dispatch(cpu);
}
