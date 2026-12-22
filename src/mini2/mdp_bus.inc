/* Included in vdp_ctrl.c. Reuse its port latches, register side effects,
 * tile cache and state format. The M2 command/transfer rules are different
 * from the Mega Drive FIFO (see docs/mini2.md). */
MdpBanks *kr_mdp;

static void mdp_color(unsigned index, unsigned data)
{
  unsigned rgb = ((data & 0xe00) >> 3) | ((data & 0xe0) >> 2) | ((data & 14) >> 1);
  kr_mdp->colors[index] = data;
  if (index < 64) ((uint16 *)cram)[index] = rgb;
  mdp_palette_entry(index, rgb);
}

static void mdp_refresh_palette(void)
{
  unsigned i;
  for (i = 0; i < 128; ++i) mdp_color(i, kr_mdp->colors[i]);
}

static void mdp_scroll(unsigned index, unsigned data)
{
  ((uint16 *)vsram)[index] = data;
  if (index < 2) ((uint16 *)vsram)[index + 62] = data;
}

static void mdp_vram_w16(unsigned address, unsigned data)
{
  unsigned name, offset = address & 0xfffe;
  *(uint16 *)(vram + offset) = data;
  MARK_BG_DIRTY(offset);
}

static void mdp_vram_w8(unsigned address, unsigned data)
{
  if (address & 0x10000) kr_mdp->video[(address & 0xffff) >> 1] = data * 257;
  else mdp_vram_w16(address, data * 257);
}

static void mdp_port_data(unsigned command, unsigned dest, unsigned data)
{
  switch (command)
  {
    case 1:
      if (dest & 1) data = (data >> 8) | (data << 8);
      mdp_vram_w16(dest, data);
      break;
    case 3: mdp_color((dest >> 1) & 127, data); break;
    case 5: mdp_scroll((dest >> 1) & 63, data); break;
  }
}

/* M2 fill and copy use byte lanes internally. Unlike direct CPU byte
 * writes to $D0xxxx they must preserve the other byte of the word. */
static void mdp_transfer(unsigned data)
{
  unsigned length = reg[19] | (reg[20] << 8);
  unsigned source = reg[21] | (reg[22] << 8);
  unsigned step = reg[15];
  if (reg[23] & 128)
  {
    unsigned name;
    if (code == 0x21 && (reg[23] & 0xc0) == 0x80)
    {
      length = length ? ((length + 1) & ~1u) : 65536;
      WRITE_BYTE(vram, addr, data);
      MARK_BG_DIRTY(addr);
    }
    else if (code != 0x30) return;
    while (length--)
    {
      unsigned value = code == 0x30 ? READ_BYTE(vram, source & 0xffff) : data >> 8;
      WRITE_BYTE(vram, addr ^ (code == 0x30 ? 0 : 1), value);
      MARK_BG_DIRTY(addr);
      addr = (addr + step) & 0xffff;
      ++source;
    }
    code = 0xff;
  }
  else if (code == 0x21 || code == 0x23 || code == 0x25)
  {
    unsigned dest = addr;
    source = ((reg[23] << 16) | source) << 1;
    while (length--)
    {
      /* A transfer past $FFFFFF stays on the mirrored RAM bus. */
      unsigned bus = source >= 0xe00000 ? 0xfe0000 | (source & 0x1ffff) : source;
      unsigned page = bus >> 16;
      unsigned word = m68k.memory_map[page].read16 ? m68k.memory_map[page].read16(bus) :
                      *(uint16 *)(m68k.memory_map[page].base + (bus & 0xffff));
      if (dest & 1) return;
      mdp_port_data(code & 7, dest, word);
      dest = (dest + step) & 0xffff;
      source += 2;
    }
    addr = dest;
    reg[19] = reg[20] = 0;
  }
}

static unsigned mdp_read_word(unsigned address)
{
  unsigned offset = address & 0xfffe;
  if (offset < 4)
  {
    unsigned word = 0xffff;
    if (code == 0) word = ((uint16 *)vram)[addr >> 1];
    if (code == 4 || code == 8) word = kr_mdp->colors[(addr >> 1) & 127];
    addr = (addr + reg[15]) & 0xffff;
    return word;
  }
  if (offset < 8) return 0x200 | (status & 0x0c) | (vint_pending ? 128 : 0);
  if (offset < 12)
  {
    int y = v_counter;
    if (y >= bitmap.viewport.h) y -= lines_per_frame;
    if (y < -27) y += lines_per_frame;
    return (y & 255) << 8;
  }
  if (offset >= 0x400 && offset < 0x500)
    return kr_mdp->colors[(offset - 0x400) >> 1];
  return 0xffff;
}

static unsigned mdp_read_byte(unsigned address)
{
  unsigned word = mdp_read_word(address);
  return (address & 1) ? word & 255 : word >> 8;
}

static void mdp_write_word(unsigned address, unsigned data)
{
  unsigned offset = address & 0xfffe;
  if (offset < 4)
  {
    pending = 0;
    if (code == 0x21 && (reg[23] & 0xc0) == 0x80) mdp_transfer(data);
    else if (code == 1 || code == 3 || code == 5)
    {
      mdp_port_data(code, addr, data);
      addr = (addr + reg[15]) & 0xffff;
    }
  }
  else if (offset < 8)
  {
    if (pending)
    {
      pending = 0;
      addr = (addr & 0x3fff) | ((data & 3) << 14);
      code = (code & 3) | ((data >> 2) & 0x3c);
      if ((code & 32) && (code != 0x21 || !(reg[23] & 128))) mdp_transfer(0);
    }
    else if ((data & 0xc000) == 0x8000)
      vdp_reg_w((data >> 8) & 31, data & 255, m68k.cycles);
    else
    {
      addr = (addr & 0xc000) | (data & 0x3fff);
      code = (code & 0xfc) | (data >> 14);
      pending = 1;
    }
  }
  else if (offset >= 0x10 && offset < 0x18)
    vdp_write_word(address, data);
  else if (offset >= 0x100 && offset < 0x180)
  {
    unsigned r = (offset - 0x100) >> 1;
    if (r < 32)
      vdp_reg_w(r, data & 255, m68k.cycles);
    else
      kr_mdp->control[r - 32] = data;
  }
  else if (offset >= 0x200 && offset < 0x280)
    mdp_scroll((offset - 0x200) >> 1, data);
  else if (offset >= 0x400 && offset < 0x500)
    mdp_color((offset - 0x400) >> 1, data);
}

static void mdp_write_byte(unsigned address, unsigned data)
{
  mdp_write_word(address & ~1u, data * 257);
}

void mdp_map(void)
{
  unsigned i;
  mdp_map_rom();
  for (i = 0xe0; i < 0x100; i += 2)
    m68k.memory_map[i].base = (uint8 *)kr_mdp->ram;
  m68k.memory_map[0xc0].read8 = mdp_read_byte;
  m68k.memory_map[0xc0].read16 = mdp_read_word;
  m68k.memory_map[0xc0].write8 = mdp_write_byte;
  m68k.memory_map[0xc0].write16 = mdp_write_word;
  m68k.memory_map[0xd0].base = vram;
  m68k.memory_map[0xd1].base = (uint8 *)kr_mdp->video;
  for (i = 0xd0; i <= 0xd1; ++i)
  {
    m68k.memory_map[i].read8 = NULL;
    m68k.memory_map[i].read16 = NULL;
    m68k.memory_map[i].write8 = mdp_vram_w8;
    m68k.memory_map[i].write16 = i == 0xd0 ? mdp_vram_w16 : NULL;
  }
}
