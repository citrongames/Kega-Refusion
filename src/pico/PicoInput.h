#pragma once
#include <stdint.h>
#define KR_PICO_INPUT_BYTES 32
/* Fixed little-endian wire input, shared by live input, movies and netplay.
 * 0: enabled/version=1; 1: hardware page, or255 for no change; 2: contact/proximity/pad/red/mic;
 * 3: UDLR; 4..7: raw pen X/Y; 8..11: accessory buttons; 12..15: mouse dx/dy;
 * 16: mouse buttons; 17: PS/2 key; 18: shift; 19: voice word+1; 20: keyboard connected.
 * 21..31 reserved (zero). A word is an event for one input frame, not host audio.
 */

static inline int kr_pico_input_valid(const uint8_t* in) {
    if(!in[0]) { for(unsigned i=1;i<KR_PICO_INPUT_BYTES;++i)if(in[i])return 0;return 1; }
    if(in[0]!=1 || (in[1]>7 && in[1]!=255) || (in[2]&~31u) || (in[3]&~15u) ||
       in[5]>3 || in[7]>3 || in[10]>31 || in[11] || in[16]>7 || in[19]>10 || in[20]>1)return 0;
    for(unsigned i=21;i<KR_PICO_INPUT_BYTES;++i)if(in[i])return 0;
    return 1;
}
