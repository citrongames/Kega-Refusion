/* Mega Drive Mini 2 cartridge compatibility. Included by loadrom.c after
 * the core's crc32 declaration. All offsets refer to linear big-endian data. */
#ifndef KR_MD_MINI2_H
#define KR_MD_MINI2_H

#include <stdint.h>
#include <stddef.h>

typedef struct
{
  uint32_t offset;
  uint16_t source, replacement;
} Mini2Word;

typedef struct
{
  uint32_t size, crc;
  uint16_t header, sum;
  const Mini2Word *words;
  size_t count;
} Mini2Profile;

#include "profiles.inc"

static uint16_t mini2_word(const uint8_t *p)
{
  return (uint16_t)((p[0] << 8) | p[1]);
}

static void mini2_store(uint8_t *p, uint16_t value)
{
  p[0] = (uint8_t)(value >> 8);
  p[1] = (uint8_t)value;
}

/* The frontend can repair the checksum before we see the image. Accept
 * only the original or that repair, and verify the full original CRC in
 * either case. Check every source word before touching the private buffer. */
static int mini2_apply(uint8_t *rom, size_t size, const Mini2Profile *p)
{
  size_t i;
  uint16_t header, sum;
  uint32_t crc;
  const uint8_t original[2] = {(uint8_t)(p->header >> 8), (uint8_t)p->header};

  if (size != p->size || size < 0x200 || !p->count) return 0;
  header = mini2_word(rom + 0x18e);
  if (header != p->header && header != p->sum) return 0;

  sum = p->sum;
  for (i = 0; i < p->count; ++i)
  {
    const Mini2Word *w = &p->words[i];
    if (w->offset < 0x200 || w->offset > size - 2 || (w->offset & 1) ||
        (i && w->offset <= p->words[i-1].offset) ||
        mini2_word(rom + w->offset) != w->source) return 0;
    sum = (uint16_t)(sum + w->replacement - w->source);
  }

  crc = crc32(0, rom, 0x18e);
  crc = crc32(crc, original, 2);
  crc = crc32(crc, rom + 0x190, size - 0x190);
  if (crc != p->crc) return 0;

  for (i = 0; i < p->count; ++i)
    mini2_store(rom + p->words[i].offset, p->words[i].replacement);
  if (header != p->header) mini2_store(rom + 0x18e, sum);
  return 1;
}

/* Do this once before cartridge identification and host byte swapping.
 * No global state, CPU callbacks, or additional ROM allocation. */
static const Mini2Profile *mini2_prepare(uint8_t *rom, size_t size)
{
  size_t i;
  for (i = 0; i < sizeof(mini2_profiles) / sizeof(mini2_profiles[0]); ++i)
    if (mini2_apply(rom, size, &mini2_profiles[i])) return &mini2_profiles[i];
  return NULL;
}
#endif
