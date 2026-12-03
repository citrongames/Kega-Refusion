/* Original constant stereo FLAC fixture; no game data or external encoder. */
#include <libchdr/flac.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static unsigned crc(const unsigned char *data, unsigned size, unsigned bits, unsigned polynomial)
{
    unsigned value = 0;
    for (unsigned i = 0; i < size; ++i) {
        value ^= (unsigned)data[i] << (bits - 8);
        for (unsigned bit = 0; bit < 8; ++bit)
            value = (value << 1) ^ ((value & (1u << (bits - 1))) ? polynomial : 0);
        value &= (1u << bits) - 1;
    }
    return value;
}

int main(void)
{
    /* 16 frames, 16-bit stereo, constant L=0x1234 / R=0x4321 subframes. */
    unsigned char frame[15] = {
        0xff, 0xf8, 0x69, 0x18, 0, 15, 0, 0, 0x12, 0x34, 0, 0x43, 0x21, 0, 0
    };
    frame[6] = (unsigned char)crc(frame, 6, 8, 7);
    unsigned checksum = crc(frame, 13, 16, 0x8005);
    frame[13] = (unsigned char)(checksum >> 8);
    frame[14] = (unsigned char)checksum;

    for (int swap = 0; swap <= 1; ++swap) {
        for (int requested = 16; requested <= 17; ++requested) {
            flac_decoder decoder;
            int16_t output[34];
            flac_decoder_init(&decoder);
            memset(output, 0x5a, sizeof(output));
            if (!flac_decoder_reset(&decoder, 44100, 2, 16, frame, sizeof(frame))) {
                flac_decoder_free(&decoder);
                fputs("Could not open generated FLAC fixture\n", stderr);
                return 1;
            }
            int ok = flac_decoder_decode_interleaved(&decoder, output, requested, swap);
            flac_decoder_free(&decoder);
            if (ok != (requested == 16)) {
                fprintf(stderr, "Requested %d frames, decoder returned %d (swap=%d)\n",
                        requested, ok, swap);
                return 1;
            }
            if (requested == 16) {
                for (int i = 0; i < 16; ++i) {
                    if ((uint16_t)output[i * 2] != (swap ? 0x3412 : 0x1234) ||
                        (uint16_t)output[i * 2 + 1] != (swap ? 0x2143 : 0x4321)) {
                        fputs("Incorrect decoded PCM\n", stderr);
                        return 1;
                    }
                }
                if (output[32] != 0x5a5a || output[33] != 0x5a5a) return 1;
            }
        }
    }
    puts("CHD FLAC: exact PCM and rejection of positive short reads passed");
    return 0;
}
