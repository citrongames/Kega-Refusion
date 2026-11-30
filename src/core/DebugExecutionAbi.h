#ifndef KEGA_DEBUG_EXECUTION_ABI_H
#define KEGA_DEBUG_EXECUTION_ABI_H

#include <stddef.h>
#include <stdint.h>

/* Runtime-only interface. Calls and callbacks share the owning emulation
 * thread. A paused instruction may hold the emulated frame's native stack. */
#define KR_DEBUG_VERSION 2u
#define KR_DEBUG_MAX_CPUS 6u
#define KR_DEBUG_MAX_REGS 32u
#define KR_DEBUG_MAX_PEEK 4096u

enum kr_debug_cpu_id {
    KR_DEBUG_M68K=1, KR_DEBUG_Z80=2, KR_DEBUG_SUB68K=4,
    KR_DEBUG_SH2_MASTER=8, KR_DEBUG_SH2_SLAVE=16, KR_DEBUG_SSP1601=32
};
/* Target IDs are native CPU bits. The frontend adds (instance << 8) for
 * linked consoles; this namespace never enters the emulation core. */
enum kr_debug_capability {
    KR_DEBUG_CAP_EXEC=1, KR_DEBUG_CAP_READ=2, KR_DEBUG_CAP_WRITE=4,
    KR_DEBUG_CAP_STEP=8, KR_DEBUG_CAP_OVER=16, KR_DEBUG_CAP_OUT=32,
    KR_DEBUG_CAP_STACK=64, KR_DEBUG_CAP_STACK_ASCENDING=128,
    KR_DEBUG_CAP_EXCEPTION=256
};
enum kr_debug_flags_kind { KR_DEBUG_FLAGS_M68K=1, KR_DEBUG_FLAGS_Z80=2,
                           KR_DEBUG_FLAGS_SH2=3, KR_DEBUG_FLAGS_SSP1601=4 };
typedef struct kr_debug_target {
    uint32_t cpu, address_bits, address_shift, capabilities, clock_hz, flags_kind;
    char name[32];
} kr_debug_target;

enum kr_debug_event {
    KR_DEBUG_EXEC = 1,     /* Before opcode fetch. size, value are zero. */
    KR_DEBUG_READ = 2,     /* After a CPU data read. */
    KR_DEBUG_WRITE = 4,   /* After a CPU data write has reached the bus. */
    KR_DEBUG_EXCEPTION = 8 /* After exception entry, before handler execution.
                           * address = fault instruction, value = handler, size = vector. */
};

/* SSP data addresses are byte offsets. The internal RAM bases are debugger
 * identifiers for the two banks. Other CPUs retain their usual bus map. */
enum kr_debug_ssp_data_base {
    KR_DEBUG_SSP_DRAM_BASE = 0x300000,
    KR_DEBUG_SSP_IRAM_BASE = 0x390000,
    KR_DEBUG_SSP_RAM0_BASE = 0x400000,
    KR_DEBUG_SSP_RAM1_BASE = 0x400200
};

/* A single SSP breakpoint cannot mix program-word and data-byte addresses. */
static inline uint32_t kr_debug_ssp_event_address_mask(unsigned events)
{
    if (events & KR_DEBUG_EXEC)
        return (events & (KR_DEBUG_READ | KR_DEBUG_WRITE)) ? 0 : UINT32_C(0xffff);
    return UINT32_C(0xffffff);
}

enum kr_debug_instruction_flag { KR_DEBUG_CALL=1, KR_DEBUG_RETURN=2, KR_DEBUG_DELAYED=4 };

typedef void (*kr_debug_callback)(void *opaque, unsigned cpu, unsigned event,
                                  uint32_t address, uint32_t value, unsigned size);

typedef struct kr_debug_reg {
    char name[12];
    uint32_t value, digits;
} kr_debug_reg;

typedef struct kr_debug_cpu {
    uint32_t cpu, pc, sp, count;
    uint64_t cycles;     /* Core-local master cycles within the current frame. */
    kr_debug_reg regs[KR_DEBUG_MAX_REGS];
} kr_debug_cpu;

typedef struct kr_debug_instruction {
    uint32_t address, length, flags, valid;
    uint8_t bytes[16];
    char text[160];
} kr_debug_instruction;

/* size_t retro_kegarefusion_debug_targets_v2(unsigned version,
 *                                           kr_debug_target*, size_t count);
 * bool retro_kegarefusion_debug_connect_v2(kr_debug_callback, void*,
 *                                         const unsigned *masks, size_t count);
 * Target masks are indexed by log2(cpu ID). At most KR_DEBUG_MAX_CPUS entries.
 * address_shift is zero for byte-addressed CPUs and one for SSP code words.
 * Instruction length and peek buffer capacities remain bytes.
 *
 * bool retro_kegarefusion_debug_connect(kr_debug_callback, void *opaque,
 *                                      unsigned m68k_mask, unsigned z80_mask);
 * A null callback detaches regardless of the masks. The masks combine event
 * bits. An execute event has size zero. Trap addresses are logical.
 * SSP execute addresses are 16-bit program words. SSP data events use byte
 * addresses and size 2. Peek and disassembly continue to use program words.
 *
 * bool retro_kegarefusion_debug_state(unsigned cpu, kr_debug_cpu *, size_t);
 * bool retro_kegarefusion_debug_disassemble(unsigned cpu, uint32_t address,
 *                                          kr_debug_instruction *, size_t);
 *
 * size_t retro_kegarefusion_debug_peek(unsigned cpu, uint32_t address,
 *                                     uint8_t *bytes, uint8_t *validity, size_t);
 * Peek reads logical data without calling bus handlers. Bytes/validity have
 * the same length. Zero validity denotes unavailable data and zeroes its byte.
 * Disassembly instead follows the core's actual opcode-fetch map.
 */
#endif
