/* Loaded by loadrom.c. Immediate fetches use the cartridge base as
 * usual. Data accesses on pages containing M2 instructions see original
 * words, without allocating a second multi-megabyte cartridge image. */
static const Mini2Profile *mdp_source;

static unsigned mdp_rom_read16(unsigned address)
{
  unsigned offset = address & 0xfffffe;
  const Mini2Word *words = mdp_source->words;
  size_t lo = 0, hi = mdp_source->count;
  while (lo < hi)
  {
    size_t index = lo + ((hi - lo) >> 1);
    if (offset == words[index].offset) return words[index].source;
    if (offset < words[index].offset) hi = index;
    else lo = index + 1;
  }
  return *(uint16 *)(cart.rom + offset);
}

static unsigned mdp_rom_read8(unsigned address)
{
  unsigned word = mdp_rom_read16(address);
  return (address & 1) ? word & 255 : word >> 8;
}

void mdp_map_rom(void)
{
  size_t i;
  for (i = 0; i < mdp_source->count; ++i)
  {
    unsigned page = mdp_source->words[i].offset >> 16;
    m68k.memory_map[page].read8 = mdp_rom_read8;
    m68k.memory_map[page].read16 = mdp_rom_read16;
  }
}
