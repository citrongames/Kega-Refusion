#ifndef KR_MINI2_MDP_H
#define KR_MINI2_MDP_H

#include <stdint.h>

/* Only the extra banks live here. The MD still owns $FFxxxx, the low
 * VRAM bank, registers 0..31, VSRAM, DMA and both sound devices. */
typedef struct
{
  uint16_t ram[0x8000];
  uint16_t video[0x8000];
  uint16_t colors[128];
  uint8_t control[32];
} MdpBanks;

extern MdpBanks *kr_mdp;
void mdp_map(void);
void mdp_map_rom(void);
void mdp_palette_entry(unsigned index, unsigned rgb);

#endif
