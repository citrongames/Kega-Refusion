/* SC-3000 and SG-1000 with SK-1100: 8255 mode 0, including BSR.
 * https://www.smspower.org/Development/Keyboard
 * External cassette/printer pins are held at their disconnected levels. */
unsigned kr_sc_profile;
kr_sc_ppi_t kr_sc_ppi;

void kr_sc_reset(void)
{
  memset(&kr_sc_ppi, 0, sizeof(kr_sc_ppi));
  kr_sc_ppi.control = 0x9b;
}

static unsigned kr_sc_columns(unsigned row)
{
  extern unsigned int kegarefusion_input_polled;
  kegarefusion_input_polled = 1;
  if (row == 7) return io_z80_read(0) | ((io_z80_read(1) & 15) << 8);

  /* Keys are stored as seven packed rows of twelve closed switches.
   * Follow connected rows for key ghosting on the diode-less matrix. */
  unsigned rows[7], columns, previous;
  for (unsigned r = 0; r < 7; ++r) {
    unsigned at = r * 12 / 8;
    rows[r] = ((kr_sc_ppi.keys[at] | (kr_sc_ppi.keys[at+1] << 8)) >> ((r & 1)*4)) & 4095;
  }
  columns = rows[row];
  if (columns) do {
    previous = columns;
    for (unsigned r = 0; r < 7; ++r)
      if (rows[r] & columns) columns |= rows[r];
  } while (columns != previous);
  return ~columns & 4095;
}

unsigned char kr_sc_read(unsigned port)
{
  if ((port & 0xc0) != 0xc0) return z80_sg_port_r(port);
  const unsigned mode = kr_sc_ppi.control;
  const unsigned row = (mode & 1) ? 7 : kr_sc_ppi.latch[2] & 7;
  switch (port & 3) {
    case 0: return (mode & 16) ? kr_sc_columns(row) : kr_sc_ppi.latch[0];
    case 1:
      if (!(mode & 2)) return kr_sc_ppi.latch[1];
      return (kr_sc_columns(row) >> 8) | (KR_SC_BOARD == KR_SC_BASIC3 ? 0x60 : 0x70);
    case 2: return kr_sc_ppi.latch[2] | ((mode & 1) ? 15 : 0) | ((mode & 8) ? 240 : 0);
    default: return 0xff;
  }
}

void kr_sc_write(unsigned port, unsigned char data)
{
  if ((port & 0xc0) != 0xc0) {
    z80_sg_port_w(port, data);
    return;
  }
  if ((port & 3) != 3) {
    kr_sc_ppi.latch[port & 3] = data;
  } else if (data & 128) {
    kr_sc_ppi.control = data;
    memset(kr_sc_ppi.latch, 0, sizeof(kr_sc_ppi.latch));
  } else {
    unsigned mask = 1u << ((data >> 1) & 7);
    if (data & 1) kr_sc_ppi.latch[2] |= mask;
    else kr_sc_ppi.latch[2] &= ~mask;
  }
}
