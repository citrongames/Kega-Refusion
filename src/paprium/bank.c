/* Read an embedded mono WavPack stream without files or a second ROM copy. */
#include "../../third_party/wavpack/wavpack.h"
#include <stdlib.h>
#include <string.h>
#include "bank.h"

typedef struct {
    const uint8_t *rom;
    uint32_t pos, size;
} BankInput;

static int32_t take(void *opaque, void *out, int32_t count)
{
    BankInput *in = opaque;
    if (count < 1) return 0;
    if ((unsigned)count > in->size - in->pos) count = in->size - in->pos;
    for (int i = 0; i < count; ++i)
        ((uint8_t *)out)[i] = in->rom[(in->pos++) ^ 1];
    return count;
}
static int64_t tell_bank(void *p) { return ((BankInput *)p)->pos; }
static int64_t bank_size(void *p) { return ((BankInput *)p)->size; }
static int no_seek(void *p) { (void)p; return 0; }
static int unget_bank(void *p, int c)
{
    BankInput *in = p;
    if (!in->pos) return -1;
    --in->pos;
    return c;
}

uint8_t *paprium_read_bank(const uint8_t *rom, uint32_t size, uint32_t *length)
{
    static WavpackStreamReader64 reader = {
        .read_bytes = take, .get_pos = tell_bank, .push_back_byte = unget_bank,
        .get_length = bank_size, .can_seek = no_seek
    };
    BankInput input = {rom, 0, size & ~1u};
    *length = 0;
    if (size < 32 || memcmp(rom, "vwkp", 4)) return NULL;
    char error[128];
    WavpackContext *ctx = WavpackOpenFileInputEx64(&reader, &input, NULL, error, 0, 0);
    if (!ctx) return NULL;
    uint32_t n = WavpackGetNumSamples(ctx);
    uint8_t *result = NULL;
    if (n > 4096 && n <= 0x152000 && WavpackGetNumChannels(ctx) == 1 &&
        WavpackGetBitsPerSample(ctx) == 8 && (WavpackGetMode(ctx) & MODE_LOSSLESS)) {
        result = malloc(n);
        int32_t buf[1024];
        uint32_t off = 0;
        while (result && off < n) {
            uint32_t want = n - off < 1024 ? n - off : 1024;
            if (WavpackUnpackSamples(ctx, buf, want) != want || WavpackGetNumErrors(ctx)) {
                free(result);
                result = NULL;
                break;
            }
            /* Directory is unsigned. The mixer consumes signed 8-bit PCM. */
            for (unsigned i = 0; i < want; ++i, ++off)
                result[off] = (uint8_t)(buf[i] + (off < 4096 ? 128 : 0));
        }
        if (result) *length = n;
    }
    WavpackCloseFile(ctx);
    return result;
}
