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

/* The Code Monkeys' shared boot loader also exists in ordinary CD games.
 * Its MARS presence query is NOT a hardware requirement. Follow its encrypted
 * Sub-CPU payload and require the non-dismissible missing-32X path instead. */
#define KEGA_CD32X_TCM_SECTORS 9u
static inline int kega_cd32x_tcm_payload(const uint8_t *p, size_t size,
                                        uint32_t *lba, uint32_t *seed)
{
    if (size != 2048) return 0;
    for (size_t i = 0; i + 24 <= size; i += 2) {
        const uint8_t *q = p + i;
        if (q[0] != 0x70 || !q[1] || q[1] >= 128 || q[2] != 0x72 ||
            q[3] < KEGA_CD32X_TCM_SECTORS || q[3] >= 128 ||
            kega_cd_be16(q + 4) != 0x41f8 || q[8] != 0x61 || !q[9] ||
            kega_cd_be16(q + 10) != 0x203c ||
            kega_cd_be32(q + 12) + 1u != (uint32_t)q[3] * 2048u ||
            kega_cd_be16(q + 16) != 0x41f8 ||
            kega_cd_be16(q + 6) != kega_cd_be16(q + 18) ||
            kega_cd_be16(q + 20) != 0x6100) continue;
        const int at = (int)i + 22 + (int16_t)kega_cd_be16(q + 22);
        if (at < 0 || (size_t)at + 58 > size) continue;
        const uint8_t *d = p + at;
        /* Seed init, byte-XOR loop, ROR.B, SWAP, ADD.W and byte selection.
         * Relocatable state addresses/displacements are not identity data. */
        if (kega_cd_be16(d) != 0x23fc ||
            memcmp(d + 10, "\x22\x00\x61\x08\xb1\x18\x53\x81\x6a\xf8\x4e\x75\x10\x3a",14) ||
            kega_cd_be16(d + 26) != 0xe218 || kega_cd_be16(d + 28) != 0x13c0 ||
            kega_cd_be16(d + 34) != 0x203a || kega_cd_be16(d + 38) != 0x4840 ||
            kega_cd_be16(d + 40) != 0xd07a || kega_cd_be16(d + 44) != 0x23c0 ||
            kega_cd_be16(d + 50) != 0x7000 || kega_cd_be16(d + 52) != 0x103a ||
            kega_cd_be16(d + 56) != 0x4e75) continue;
        *lba = q[1]; *seed = kega_cd_be32(d + 2);
        return 1;
    }
    return 0;
}

static inline int kega_cd32x_tcm_required(const uint8_t *p, size_t size)
{
    for (size_t i = 0; i + 134 <= size; i += 2) {
        const uint8_t *q = p + i;
        /* Check the IP's hardware result, skip the error only for '32'. */
        if (kega_cd_be16(q) != 0x3239 || kega_cd_be32(q + 2) != 0x00ff801a ||
            kega_cd_be16(q + 6) != 0x0c41 || kega_cd_be16(q + 8) != 0x3332 ||
            kega_cd_be16(q + 10) != 0x677e || kega_cd_be16(q + 12) != 0x4a79 ||
            kega_cd_be32(q + 14) != kega_cd_be32(q + 24) ||
            kega_cd_be16(q + 18) != 0x6600 || kega_cd_be16(q + 20) != 0x0076 ||
            kega_cd_be16(q + 22) != 0x50f9 || kega_cd_be16(q + 28) != 0x3ebc ||
            kega_cd_be16(q + 30) != 0x002c || kega_cd_be16(q + 32) != 0x2f7c ||
            kega_cd_be16(q + 38) != 0x0004 || kega_cd_be16(q + 40) != 0x50ef ||
            kega_cd_be16(q + 42) != 0x0008) continue;
        /* The error modal sets stack flag +8 and, even on Start, loops back
         * while it is set. Ordinary CD's optional-32X prompt is dismissible. */
        if (kega_cd_be16(q + 112) == 0x4e40 &&
            kega_cd_be16(q + 114) == 0x6100 && kega_cd_be16(q + 118) == 0x6100 &&
            !memcmp(q + 122, "\x08\x01\x00\x07\x67\xf0\x4a\x2f\x00\x08\x66\xea",12)) return 1;
    }
    return 0;
}

typedef int (*kega_cd_read_sector)(void *context, uint32_t lba, uint8_t *sector);
static inline int kega_cd32x_detect(const uint8_t *header, size_t header_size,
                                   kega_cd_read_sector read_sector, void *context)
{
    const uint32_t offset = kega_cd_sub_boot_offset(header, header_size);
    uint8_t boot[2048];
    if (!offset || !read_sector(context, offset / 2048, boot)) return 0;
    if (kega_cd32x_loader(boot, sizeof(boot))) return 1;
    uint32_t lba, seed;
    if (!kega_cd32x_tcm_payload(boot, sizeof(boot), &lba, &seed)) return 0;
    /* Fixed 18 KiB startup window, not a whole executable or disc scan. */
    uint8_t program[KEGA_CD32X_TCM_SECTORS * 2048u];
    for (uint32_t n = 0; n < KEGA_CD32X_TCM_SECTORS; ++n) {
        if (!read_sector(context, lba + n, program + n * 2048u)) return 0;
        for (size_t j = n * 2048u; j < (n + 1u) * 2048u; ++j) {
            uint32_t high = seed >> 24;
            high = (high >> 1) | ((high & 1u) << 7);
            seed = (seed & 0x00ffffffu) | (high << 24);
            seed = (seed << 16) | (((seed >> 16) + (seed & 0xffffu)) & 0xffffu);
            program[j] ^= (uint8_t)(seed >> 8);
        }
    }
    return kega_cd32x_tcm_required(program, sizeof(program));
}
#endif
