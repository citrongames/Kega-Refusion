#ifndef KEGA_CD32X_LOADER_H
#define KEGA_CD32X_LOADER_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Shared by disc inspection and the native decoded-sector path (including CHD).
 * All offsets are logical Mode 1 bytes, never host filenames or image hashes. */
static inline uint16_t kega_cd_be16(const uint8_t *p)
{ return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t kega_cd_be32(const uint8_t *p)
{ return ((uint32_t)kega_cd_be16(p) << 16) | kega_cd_be16(p + 2); }

static inline uint32_t kega_cd_sub_boot_offset(const uint8_t *header, size_t size)
{
    if (size < 0x48 || memcmp(header, "SEGADISCSYSTEM", 14)) return 0;
    const uint32_t offset = kega_cd_be32(header + 0x40);
    if (offset < 2048 || (offset & 2047) || kega_cd_be32(header + 0x44) < 2048) return 0;
    return offset;
}

static inline int kega_cd_boot_name(const uint8_t *p, size_t size, int offset,
                                    const char *name, size_t length)
{
    return offset >= 0 && (size_t)offset <= size && length <= size - (size_t)offset &&
           !memcmp(p + offset, name, length);
}

static inline int kega_cd32x_loader(const uint8_t *p, size_t size)
{
    /* Digital Pictures' CD+32X loader: two PC-relative file lookups, followed
     * by reads into $0C0000/$0C0800. Both pairs must call the same routines and
     * use the same file-result pointer. Checking the referenced names alone
     * would mistake arbitrary text or optional 32X data for this boot code. */
    if (size != 2048) return 0;
    for (size_t i = 0; i + 48 <= size; i += 2) {
        const uint8_t *q = p + i;
        if (kega_cd_be16(q) != 0x41fa || kega_cd_be16(q + 4) != 0x6100 ||
            kega_cd_be16(q + 8) != 0x41f9 || kega_cd_be32(q + 10) != 0x000c0000 ||
            kega_cd_be16(q + 14) != 0x43f9 || kega_cd_be16(q + 20) != 0x6100 ||
            kega_cd_be16(q + 24) != 0x41fa || kega_cd_be16(q + 28) != 0x6100 ||
            kega_cd_be16(q + 32) != 0x41f9 || kega_cd_be32(q + 34) != 0x000c0800 ||
            kega_cd_be16(q + 38) != 0x43f9 || kega_cd_be16(q + 44) != 0x6100 ||
            kega_cd_be32(q + 16) != kega_cd_be32(q + 40)) continue;
        if (6 + (int16_t)kega_cd_be16(q + 6) != 30 + (int16_t)kega_cd_be16(q + 30) ||
            22 + (int16_t)kega_cd_be16(q + 22) != 46 + (int16_t)kega_cd_be16(q + 46)) continue;
        if (kega_cd_boot_name(p, size, (int)i + 2 + (int16_t)kega_cd_be16(q + 2),
                             "MARSCODE.BIN", sizeof("MARSCODE.BIN")) &&
            kega_cd_boot_name(p, size, (int)i + 26 + (int16_t)kega_cd_be16(q + 26),
                             "SUBTL32X.BIN", sizeof("SUBTL32X.BIN"))) return 1;
    }
    return 0;
}
#endif
