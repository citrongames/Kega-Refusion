#pragma once
#include <stdint.h>
#include <string.h>

/* Fixed layout cartridges, not the banked Survivors multicarts.
 * Size/CRC metadata: MAME hash/sc3000_cart.xml (CC0-1.0).
 * Export BASIC III A/B use identical code. Default to the 32 KiB board. */
enum { KR_SC_OFF, KR_SC_LINEAR, KR_SC_BASIC2, KR_SC_BASIC3, KR_SC_MUSIC,
       KR_SC_BOARD_MASK = 15, KR_SC_EXPORT = 16 };

static inline unsigned kr_sc_identify(const uint8_t *data, unsigned size, uint32_t crc)
{
    static const struct { uint32_t crc; uint16_t size; uint8_t profile; } carts[] = {
        {0x55f47493, 32768, KR_SC_BASIC3}, /* basic sk iii (japan).sg */
        {0xa46e3c73, 32768, KR_SC_BASIC3}, /* basic3 */
        {0x5d9f11ca, 32768, KR_SC_BASIC3 | KR_SC_EXPORT}, /* basic3e */
        {0xf691f9c7, 32768, KR_SC_BASIC2}, /* basic2 */
        {0xb7ec1307, 32768, KR_SC_BASIC2 | KR_SC_EXPORT}, /* basic2pal */
        {0xcdf7bdf3, 32768, KR_SC_BASIC2}, /* basic2v10b */
        {0x622010e1, 32768, KR_SC_MUSIC | KR_SC_EXPORT}, /* music */
        {0x2ec28526, 32768, KR_SC_MUSIC}, /* music (jp) */
        {0x6ccb297a, 16384, KR_SC_LINEAR}, /* chuugaku hisshuu eitango (chuugaku 1-nen) (jp) */
        {0x9bafd9e9, 16384, KR_SC_LINEAR}, /* chuugaku hisshuu eisakubun (chuugaku 1-nen) (jp) */
        {0x975106b6, 40960, KR_SC_LINEAR}, /* chuugaku hisshuu eisakubun (chuugaku 1-nen) (jp) [40k map] */
        {0x345c8bc8, 8192, KR_SC_LINEAR}, /* chuugaku hisshuu eibunpou (chuugaku 1-nen) (jp) */
        {0x573e04dd, 16384, KR_SC_LINEAR}, /* tanoshii sansuu (shougaku 4-nen jou) (jp) */
        {0x7c400e3b, 40960, KR_SC_LINEAR}, /* tanoshii sansuu (shougaku 4-nen jou) [40k map] (jp) */
        {0xf9c81fe1, 8192, KR_SC_LINEAR}, /* kagaku (gensokigou master) (jp) */
        {0x129d6359, 16384, KR_SC_LINEAR}, /* nihonshi nenpyou (jp) */
        {0x3274ee48, 16384, KR_SC_LINEAR}, /* sekaishi nenpyou (jp) */
        {0x8507216b, 16384, KR_SC_LINEAR}, /* chuugaku hisshuu eitango (chuugaku 2-nen) (jp) */
        {0x4f599483, 40960, KR_SC_LINEAR}, /* chuugaku hisshuu eitango (chuugaku 2-nen) [40k map] (jp) */
        {0x581dce41, 16384, KR_SC_LINEAR}, /* chuugaku hisshuu eisakubun (chuugaku 2-nen) (jp) */
        {0x3657b285, 40960, KR_SC_LINEAR}, /* chuugaku hisshuu eisakubun (chuugaku 2-nen) [40k map] (jp) */
        {0xd4c473b2, 8192, KR_SC_LINEAR}, /* chuugaku hisshuu eibunpou (chuugaku 2-nen) (jp) */
        {0x5fde25bb, 16384, KR_SC_LINEAR}, /* tanoshii sansuu (shougaku 4-nen ge) (jp) */
        {0x6a96978d, 16384, KR_SC_LINEAR}, /* tanoshii sansuu (shougaku 5-nen ge) (jp) */
        {0xd0d18e70, 32768, KR_SC_LINEAR}, /* tanoshii sansuu (shougaku 6-nen ge) (jp) */
        {0x419d75d5, 32768, KR_SC_LINEAR}, /* tanoshii sansuu (shougaku 5-nen jou) (jp) */
        {0x8b5e6e1b, 32768, KR_SC_LINEAR}, /* tanoshii sansuu (shougaku 6-nen jou) (jp) */
        /* Homebrew distributed for BASIC III cartridges and SK-1100. */
        {0xe92b5a76, 16384, KR_SC_BASIC3}, /* Skazka */
        {0x5ddc68a2, 32768, KR_SC_BASIC3}, /* Battle Zone */
        {0x4a7d58f9, 8192, KR_SC_LINEAR}, /* Keyboard example */
    };
    for (unsigned i = 0; i < sizeof(carts)/sizeof(carts[0]); ++i)
        if (size == carts[i].size && crc == carts[i].crc) return carts[i].profile;
    /* Also accept revised BASIC images with their original entry point. */
    if (size == 32768 && data[0] == 0xc3 && data[1] == 0) {
        if (data[2] == 0x63 && !memcmp(data + 0x6543, "SC-3000 BASIC Level 2", 21)) return KR_SC_BASIC2;
        if (data[2] == 0x68 && !memcmp(data + 0x6a20, "SC-3000 BASIC Level 3", 21)) return KR_SC_BASIC3;
    }
    return KR_SC_OFF;
}
