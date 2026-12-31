#ifdef KEGA_SH2_DRC
/* Kega Refusion x86-64 and ARM64 SH2 DRC lifecycle. The upstream compiler and emitter
 * retain their notices and non-commercial license in third_party/picodrive32x.
 * No Pico MD/CD execution, frontend or global emulated machine is imported. */
#include "drc_internal.h"
#include <picodrive32x/cpu/drc/cmn.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#ifdef __aarch64__
#ifdef __ANDROID__
#include <android/sharedmem.h>
#else
#include <sys/syscall.h>
#include <linux/memfd.h>
#endif
#endif
#include <unistd.h>
#endif
KegaDrcMemory kega_drc_memory;
KegaSh2DrcStats kega_drc_stats;
static KegaSh2DrcBudgetStats budget_stats;
SH2 *kega_drc_cpus[2];
int kega_drc_failed, kega_drc_guarded;
/* Union of 64 KiB cartridge pages read by the translator for both SH-2s.
 * Retain bits on eviction (conservative), clear only on a full flush. */
static uint64_t translated_rom_pages;
jmp_buf kega_drc_guard;
u8 *kega_drc_emit_end;
#ifdef __aarch64__
// One anonymous, page-aligned backing store. Neither mapping is RWX.
// All branch targets refer to the RX view, including links between blocks.
static u8 *code_cache, *write_cache;
#else
/* A dedicated aligned DSO allocation keeps all helper rel32 calls near code.
 * We explicitly check every emitted relative call/jump as well. */
static u8 ALIGNED(4096) code_cache[DRC_TCACHE_SIZE];
#endif
u8 *tcache;
static SH2 *executing;
static bool ready, flush_pending, translation_fallback;
static unsigned depth;
bool kega_drc_can_translate(void) { return depth <= 1 && !flush_pending; }
#ifdef _WIN32
static DWORD old_protection;
#endif
static bool protect_cache(bool executable) {
#ifdef __aarch64__
    if (!executable) {
        munmap(write_cache, DRC_TCACHE_SIZE);
        munmap(code_cache, DRC_TCACHE_SIZE);
        code_cache = write_cache = NULL;
        return true;
    }
#ifdef __ANDROID__
    int fd = ASharedMemory_create("kega-sh2", DRC_TCACHE_SIZE);
#else
    int fd = syscall(SYS_memfd_create, "kega-sh2", MFD_CLOEXEC);
    if (fd >= 0 && ftruncate(fd, DRC_TCACHE_SIZE)) { close(fd); return false; }
#endif
    if (fd < 0) return false;
    void *rw = mmap(NULL, DRC_TCACHE_SIZE, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
    void *rx = mmap(NULL, DRC_TCACHE_SIZE, PROT_READ|PROT_EXEC, MAP_SHARED, fd, 0);
    close(fd);
    if (rw == MAP_FAILED || rx == MAP_FAILED) {
        if (rw != MAP_FAILED) munmap(rw, DRC_TCACHE_SIZE);
        if (rx != MAP_FAILED) munmap(rx, DRC_TCACHE_SIZE);
        return false;
    }
    write_cache = rw;
    code_cache = rx;
    return true;
#elif defined(_WIN32)
    DWORD ignored;
    return VirtualProtect(code_cache, sizeof(code_cache),
        executable ? PAGE_EXECUTE_READWRITE : old_protection,
        executable ? &old_protection : &ignored) != 0;
#else
    return mprotect(code_cache, sizeof(code_cache),
        PROT_READ | PROT_WRITE | (executable ? PROT_EXEC : 0)) == 0;
#endif
}
void drc_cmn_init(void) { tcache = code_cache; }
void drc_cmn_cleanup(void) { tcache = NULL; }
void kega_drc_fail(void) {
    kega_drc_failed = 1;
    /* Called solely from guarded translator/initial utility generation. */
    if (kega_drc_guarded) longjmp(kega_drc_guard, 1);
}
void kega_drc_emit_write(void *dst, const void *src, size_t n) {
    uintptr_t a=(uintptr_t)dst, b=(uintptr_t)code_cache;
    if (a < b || n > DRC_TCACHE_SIZE || a-b > DRC_TCACHE_SIZE-n) {
        kega_drc_fail(); return;
    }
#ifdef __aarch64__
    dst = write_cache + (a-b);
#endif
    memcpy(dst,src,n);
}
static void cancel_translation(void) {
    if(executing && kega_drc_guarded) {
        /* The unfinished block may have reserved entries and links. Discard
         * them once the generated dispatcher has returned to C. */
        flush_pending=true;
        longjmp(kega_drc_guard,1);
    }
    kega_drc_fail();
}
void kega_drc_emit_reserve(void *dst,size_t n) {
    if((uintptr_t)dst > (uintptr_t)kega_drc_emit_end ||
       n > (uintptr_t)kega_drc_emit_end-(uintptr_t)dst) cancel_translation();
}
u32 kega_drc_rel32(const void *target, const void *after) {
    intptr_t delta = (intptr_t)target - (intptr_t)after;
    if (delta < INT32_MIN || delta > INT32_MAX) { kega_drc_fail(); return 0; }
    return (u32)(int32_t)delta;
}
void kega_drc_publish(const void *start, const void *end) {
#ifdef _WIN32
    if (!FlushInstructionCache(GetCurrentProcess(), start,
        (const u8 *)end-(const u8 *)start)) {
        kega_drc_fail();
        if(executing) kega_sh2_end_run((KegaSh2 *)executing);
    }
#else
#ifdef __aarch64__
    char *rw = (char *)write_cache + ((const u8 *)start-code_cache);
    __builtin___clear_cache(rw, rw+((const u8 *)end-(const u8 *)start));
#endif
    __builtin___clear_cache((char *)start,(char *)end);
#endif
}
/* Constant folding stays disabled: the mapper and writable code can change.
 * Runtime read maps below bypass callbacks for plain SDRAM/data array. */
void *p32x_sh2_get_mem_ptr(u32 a, u32 *mask, SH2 *s) {
    (void)a; (void)s; *mask=0; return NULL;
}
int p32x_sh2_mem_is_rom(u32 a, SH2 *s) { (void)a; (void)s; return 0; }
static u32 code_region(u32 a, SH2 *s) {
    if ((a & 0xfffff000u)==0xc0000000u) return 4;
    a &= 0xc7ffffffu;
    if (a < (s->is_slave ? 0x400u : 0x800u)) return 1;
    if ((a & 0xffc00000u)==0x02000000u) return 2;
    if ((a & 0xfffc0000u)==0x06000000u) return 3;
    return 0;
}
bool kega_drc_code_valid(u32 a, SH2 *s) {
    return !(a&1) && code_region(a,s)!=0 && kega_sh2_host_fetch_is_pure(s,a,2);
}
bool kega_drc_code_same_span(u32 a, u32 b, SH2 *s) {
    return kega_drc_code_valid(b,s) && code_region(a,s)==code_region(b,s);
}
u16 kega_drc_fetch16(SH2 *s, u32 a) {
    if (!kega_drc_code_valid(a,s)) { cancel_translation(); return 0; }
    return kega_sh2_host_fetch(s,a);
}
/* Record the entire decoded span, including delay slots across page
 * boundaries and cache-through aliases. Data loads resolve at runtime. */
static void track_rom_span(u32 start, u32 end) {
    if ((start & 0xc7c00000u) != 0x02000000u || start>=end) return;
    for (u32 p=start>>16;p<=((end-1)>>16);++p)
        translated_rom_pages |= UINT64_C(1) << (p & 63);
}
/* Recoverable source/emitter assertions must never abort the emulator. */
#undef assert
#define assert(condition) do { if (!(condition)) kega_drc_fail(); } while (0)
#include <picodrive32x/cpu/sh2/compiler.c>

void kega_drc_bind_ack(SH2 *, bool);
static sh2_memmap read_maps[2][3][128];
static const void *write_maps[2][3][128];
static void setup_maps(SH2 *s) {
    static const void *readers[3] = {p32x_sh2_read8,p32x_sh2_read16,p32x_sh2_read32};
    static const void *writers[3] = {p32x_sh2_write8,p32x_sh2_write16,p32x_sh2_write32};
    unsigned i=!!s->is_slave, w, b;
    for(w=0;w<3;++w) for(b=0;b<128;++b) {
        read_maps[i][w][b].addr=((uptr)readers[w]>>1)|((uptr)1<<(sizeof(uptr)*8-1));
        read_maps[i][w][b].mask=0;
        /* Each entry covers 32 MiB. The SDRAM chip select mirrors the
           same 256 KiB in every window, including cache-through aliases. */
        if (s->p_sdram && b>=16 && (((u32)b << SH2_READ_SHIFT) & 0xc6000000u)==0x06000000u) {
            read_maps[i][w][b].addr=(uptr)s->p_sdram >> 1;
            read_maps[i][w][b].mask=0x3ffffu & ~((1u << w)-1);
        }
        /* The local data array mirrors through C/D space. Its native words
           have the same byte and longword layout as SDRAM. */
        if (s->p_da && (((u32)b << SH2_READ_SHIFT) & 0xe0000000u)==0xc0000000u) {
            read_maps[i][w][b].addr=(uptr)s->p_da >> 1;
            read_maps[i][w][b].mask=0xfffu & ~((1u << w)-1);
        }
        write_maps[i][w][b]=writers[w];
    }
    s->read8_map=read_maps[i][0]; s->read16_map=read_maps[i][1]; s->read32_map=read_maps[i][2];
    s->write8_tab=write_maps[i][0]; s->write16_tab=write_maps[i][1]; s->write32_tab=write_maps[i][2];
    sh2_drc_mem_setup(s);
}
bool kega_sh2_drc_enable(KegaSh2 *master, KegaSh2 *slave) {
    if (ready) return kega_drc_cpus[0]==(SH2 *)master && kega_drc_cpus[1]==(SH2 *)slave && !kega_drc_failed;
    if (!master || !slave || master==slave || kega_sh2_is_running(master) || kega_sh2_is_running(slave)) return false;
    SH2 *m=kega_sh2_native(master), *s=kega_sh2_native(slave);
    if(m->is_slave || !s->is_slave || m->delay || s->delay) return false;
    kega_drc_cpus[0]=m; kega_drc_cpus[1]=s; kega_drc_failed=0;
    memset(&kega_drc_memory,0,sizeof(kega_drc_memory));
    translated_rom_pages=0;
    kega_sh2_drc_reset_stats();
    if (!protect_cache(true)) goto fail;
    ready=true;
    if(sh2_drc_init(m) || sh2_drc_init(s) || kega_drc_failed) goto fail;
    setup_maps(m); setup_maps(s);
    kega_drc_bind_ack(m,true); kega_drc_bind_ack(s,true);
    m->run=s->run=kega_drc_execute;
    return true;
fail:
    if(ready) { kega_drc_failed=1; sh2_drc_finish(m); protect_cache(false); }
    ready=false; kega_drc_cpus[0]=kega_drc_cpus[1]=NULL;
    return false;
}
void kega_sh2_drc_disable(void) {
    if(!ready || depth) return;
    for(unsigned i=0;i<2;++i) {
        SH2 *s=kega_drc_cpus[i]; s->run=sh2_execute_interpreter;
        kega_drc_bind_ack(s,false);
        s->read8_map=s->read16_map=s->read32_map=NULL;
        s->write8_tab=s->write16_tab=s->write32_tab=NULL;
        s->p_drcblk_ram=s->p_drcblk_da=NULL;
    }
    sh2_drc_finish(kega_drc_cpus[0]);
    protect_cache(false); ready=false; flush_pending=false;
    kega_drc_cpus[0]=kega_drc_cpus[1]=NULL;
}
bool kega_sh2_drc_active(const KegaSh2 *cpu) {
    return ready && !kega_drc_failed && (kega_drc_cpus[0]==(const SH2 *)cpu || kega_drc_cpus[1]==(const SH2 *)cpu);
}
size_t kega_sh2_drc_cache_capacity(void) { return DRC_TCACHE_SIZE; }
void kega_sh2_drc_get_stats(KegaSh2DrcStats *stats) { if(stats) *stats=kega_drc_stats; }
void kega_sh2_drc_reset_stats(void) {
    memset(&kega_drc_stats,0,sizeof(kega_drc_stats));
    memset(&budget_stats,0,sizeof(budget_stats));
}
void kega_sh2_drc_get_budget_stats(KegaSh2DrcBudgetStats *stats) { if(stats) *stats=budget_stats; }
void kega_sh2_drc_rom_remapped(uint64_t changed_pages) {
    if (translated_rom_pages & changed_pages) kega_sh2_drc_flush();
}
void kega_sh2_drc_flush(void) {
    if(!ready) return;
    if(depth) {
        flush_pending=true;
        for(unsigned i=0;i<2;i++)if(kega_drc_cpus[i]->state&SH2_IN_DRC)
            kega_sh2_end_run((KegaSh2 *)kega_drc_cpus[i]);
    }
    else if(!kega_drc_failed) sh2_drc_flush_all();
}
void kega_sh2_drc_invalidate(KegaSh2 *cpu, u32 a, size_t length) {
    if(!ready || kega_drc_failed || !length) return;
    SH2 *s=kega_sh2_native(cpu); if(s!=kega_drc_cpus[0] && s!=kega_drc_cpus[1]) return;
    a = a >= 0xc0000000u ? a : a & 0xc7ffffffu;
    if ((a&0xc6000000u)==0x06000000u) {
        a=0x06000000u | (a&0x3ffffu);
        if(length>0x40000u || (a&0x3ffffu)+length>0x40000u) { kega_sh2_drc_flush(); return; }
        bool marked=false;
        for(size_t i=(a&0x3ffffu)/2;i<=((a&0x3ffffu)+length-1)/2;++i)
            if(kega_drc_memory.drcblk_ram[i]) { marked=true; break; }
        if(!marked) return;
        sh2_drc_wcheck_ram(a,(unsigned)length,s);
    } else if ((a&0xe0000000u)==0xc0000000u) {
        if(length>0x1000u || (a&0xfffu)+length>0x1000u) { kega_sh2_drc_flush(); return; }
        bool marked=false;
        for(size_t i=(a&0xfffu)/2;i<=((a&0xfffu)+length-1)/2;++i)
            if(kega_drc_memory.drcblk_da[!!s->is_slave][i]) { marked=true; break; }
        if(!marked) return;
        sh2_drc_wcheck_da(0xc0000000u+(a&0xfffu),(unsigned)length,s);
    } else return;
    /* Current translated block remains allocated, but its following instruction
     * must not execute from a stale translation after a self/peer code write. */
    if(depth)for(unsigned i=0;i<2;i++)if(kega_drc_cpus[i]->state&SH2_IN_DRC)
        kega_sh2_end_run((KegaSh2 *)kega_drc_cpus[i]);
}
int kega_drc_execute(SH2 *s, int budget) {
    unsigned i=!!s->is_slave;
    /* Positive budgets. Bit length of 2*n-1 gives ceil(log2(n)) + 1,
     * including single-cycle slices, without a zero input to clz. */
    const unsigned bin=31u-(unsigned)__builtin_clz(2u*(unsigned)budget-1u);
    if(__builtin_expect(!budget_stats.calls[i] || (unsigned)budget<budget_stats.min_budget[i],0))
        budget_stats.min_budget[i]=(unsigned)budget;
    if(__builtin_expect((unsigned)budget>budget_stats.max_budget[i],0))
        budget_stats.max_budget[i]=(unsigned)budget;
    ++budget_stats.calls[i]; budget_stats.requested_cycles[i]+=(unsigned)budget;
    ++budget_stats.histogram[i][bin<9 ? bin : 9];
    /* Nested execution may reuse hot blocks, but must never translate/recycle
     * code underneath its suspended caller. Hot blocks also handle short slices. */
    if(__builtin_expect((depth && flush_pending) || kega_drc_failed || !ready || s->delay || budget>262144,0)) {
        bool nested=depth!=0;
        int left=sh2_execute_interpreter(s,budget);
        uint64_t done=(uint64_t)((int64_t)s->cycles_timeslice-left);
        if(nested) {
            ++kega_drc_stats.nested_interpreter_calls[i];
            kega_drc_stats.nested_interpreter_cycles[i]+=done;
        } else {
            ++kega_drc_stats.fallback_interpreter_calls[i];
            kega_drc_stats.fallback_interpreter_cycles[i]+=done;
        }
        return left;
    }
    /* A translated BRA-self/NOP does not change architectural registers.
       The normal JIT handles IRQ entry, delay slots and cold/stale tags. */
    unsigned slot=(s->pc >> 1) & (ARRAY_SIZE(s->branch_cache)-1);
    void *target=sh2_drc_cached_target(s,slot);
    if(target && s->branch_cache[slot].idle_loop==1) {
        /* A hot idle loop still fetches through the architectural cache. */
        kega_sh2_cache_fetch(s,s->pc,1u<<((s->pc&15)/2));
        kega_sh2_cache_fetch(s,s->pc+2,1u<<(((s->pc+2)&15)/2));
        unsigned used=3u*((unsigned)(budget+2)/3u);
        ++kega_drc_stats.jit_calls[i];
        kega_drc_stats.jit_cycles[i]+=used;
        s->icount=budget-(int)used;
        return s->icount;
    }
    SH2 *parent=executing;
    bool parent_fallback=translation_fallback;
    translation_fallback=false;
    executing=s; ++depth;
    int left=sh2_execute_drc_from(s,budget,target);
    bool fallback=translation_fallback;
    --depth; executing=parent;translation_fallback=parent_fallback;
    if(__builtin_expect(!depth && flush_pending,0)) { flush_pending=false; if(!kega_drc_failed) sh2_drc_flush_all(); }
    /* Translation failures return through the normal generated register flush.
     * Spend the remaining budget, rather than claiming unexecuted cycles. */
    ++kega_drc_stats.jit_calls[i];
    if(__builtin_expect((fallback || kega_drc_failed) && left>0,0)) {
        kega_drc_stats.jit_cycles[i]+=(uint64_t)((int64_t)s->cycles_timeslice-left);
        int remaining=sh2_execute_interpreter(s,left);
        if(depth) {
            ++kega_drc_stats.nested_interpreter_calls[i];
            kega_drc_stats.nested_interpreter_cycles[i]+=(uint64_t)((int64_t)left-remaining);
        } else {
            ++kega_drc_stats.fallback_interpreter_calls[i];
            kega_drc_stats.fallback_interpreter_cycles[i]+=(uint64_t)((int64_t)left-remaining);
        }
        return remaining;
    }
    /* A callback IRQ is accepted after its instruction, as in the interpreter. */
    s->icount=left;
    if(s->test_irq) left=kega_sh2_service_irq(s,left);
    kega_drc_stats.jit_cycles[i]+=(uint64_t)((int64_t)s->cycles_timeslice-left);
    return left;
}
void kega_drc_cpu_destroyed(KegaSh2 *cpu) {
    if(ready && ((SH2 *)cpu==kega_drc_cpus[0] || (SH2 *)cpu==kega_drc_cpus[1])) kega_sh2_drc_disable();
}

#endif /* KEGA_SH2_DRC */
