/* Original coefficient fixtures, independent of user audio. */
#include "ivorbiscodec.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
void vorbis_lsp_to_curve(ogg_int32_t*, int*, int, int, ogg_int32_t*, int,
                        ogg_int32_t, ogg_int32_t, ogg_int32_t*);
int main(int argc, char **argv)
{
    uint32_t hash = 2166136261u;
    int first = argc > 1 ? atoi(argv[1]) : 1;
    for (int order = first; order <= 16; ++order) {
        ogg_int32_t curve[16], lsp[16], icos[16];
        int map[17];
        map[16] = -1; /* Decoder linearmap has a sentinel after the last bin. */
        for (int i = 0; i < 16; ++i) {
            curve[i] = 1000 + i;
            lsp[i] = (i + 1) * (16777216 / (order + 1));
            icos[i] = -15000 + i * 2000;
            map[i] = i;
        }
        vorbis_lsp_to_curve(curve, map, 16, 16, lsp, order, 1, 10, icos);
        if (order >= 2) for (int i = 0; i < 16; ++i) {
            hash ^= (uint32_t)curve[i];
            hash *= 16777619u;
        }
    }
    printf("Tremor orders 2..16 PCM-curve fingerprint: %08x\n", hash);
    /* Recorded from the preceding decoder for ordinary floor orders. */
    return hash == 0xf2b34944u ? 0 : 1;
}
