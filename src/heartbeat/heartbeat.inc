/* Included by io_ctrl.c. The trainer occupies port A. Its UART and the
 * port B link use the same event deadline and external interrupt arbiter.
 * No pointer, host clock or allocation is part of the device state. */
#include "heartbeat.h"
enum { HB_POLL = 2, HB_READ = 5, HB_WRITE, HB_GET_TIME, HB_SET_TIME,
       HB_STATUS, HB_ERASE, HB_GEOMETRY, HB_INIT };
enum { HB_TX_FULL = 1, HB_RX_READY = 2, HB_OVERRUN = 4,
       HB_IRQ = 8, HB_TX = 16, HB_RX = 32 };
static const unsigned char hb_id[] = "(C) HEARTBEAT CORP.";
unsigned char hb_battery[HB_BATTERY_SIZE];
int hb_active, hb_detected;

typedef struct {
  unsigned int tx_end, rx_end, minute, latch;
  unsigned char tx, command, need, count, pos, length, bpm, rpm;
  unsigned char request[19], response[18];
} hb_state;
static hb_state hb;

void hb_identify(const unsigned char *rom, unsigned int size)
{
  unsigned int i;
  hb_detected = 0;
  if (size < 0x200 || memcmp(rom + 0x100, "SEGA", 4)) return;
  /* R alone only means serial. Some licensed conversions retain the
   * original game's header, so check the driver's identification packet. */
  if (!memchr(rom + 0x190, 'R', 16) && memcmp(rom + 0x180, "GM T-122", 8) &&
      memcmp(rom + 0x180, "GM T-50086", 10)) return;
  for (i = 0x200; i + sizeof(hb_id)-1 <= size; ++i)
    if (rom[i] == '(' && !memcmp(rom+i, hb_id, sizeof(hb_id)-1)) {
      hb_detected = 1;
      break;
    }
}

static int hb_valid_date(const unsigned char *d)
{
  return d[0] <= 99 && d[1] && d[1] <= 12 && d[2] && d[2] <= 31 &&
         d[3] < 24 && d[4] < 60;
}

static void hb_tick(void)
{
  static const unsigned char days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  unsigned char *d = hb_battery + HB_CLOCK;
  if (!hb_valid_date(d)) return;
  if (++d[4] < 60) return;
  d[4] = 0;
  if (++d[3] < 24) return;
  d[3] = 0;
  if (++d[2] <= days[d[1]-1] + (d[1] == 2 && !(d[0] & 3))) return;
  d[2] = 1;
  if (++d[1] <= 12) return;
  d[1] = 1;
  d[0] = (d[0] + 1) % 100;
}

static unsigned char hb_adjust(unsigned int value, unsigned int up, unsigned int down)
{
  int next = (int)value + !!(input.pad[0] & up) - !!(input.pad[0] & down);
  return next < 0 ? 0 : next > 255 ? 255 : next;
}

unsigned int hb_readout(void)
{
  return hb_active ? 0x10000u | (hb.bpm << 8) | hb.rpm : 0;
}

static void hb_dispatch(void)
{
  unsigned char *reply = hb.response;
  unsigned char *p = hb.request;
  unsigned char *clock = hb_battery + HB_CLOCK;
  unsigned int page = p[0];
  hb.pos = 0;
  hb.length = 1;
  reply[0] = 0;
  switch (hb.command) {
    case HB_INIT:
      if (!memcmp(p, hb_id, sizeof(hb_id)-1)) {
        hb.length = sizeof(hb_id)-2; /* trainer omits the final period */
        memcpy(reply, hb_id, hb.length);
      }
      break;
    case HB_POLL:
      hb.bpm = hb_adjust(hb.bpm, INPUT_Y, INPUT_X);
      hb.rpm = hb_adjust(hb.rpm, INPUT_Z, INPUT_C);
      reply[0] = hb.bpm;
      reply[1] = hb.rpm;
      reply[2] = input.pad[0] & (INPUT_UP|INPUT_DOWN|INPUT_LEFT|INPUT_RIGHT|INPUT_A|INPUT_B|INPUT_START);
      hb.length = 3;
      break;
    case HB_READ:
      hb.length = HB_PAGE_SIZE;
      if (page < HB_PAGES) memcpy(reply, hb_battery + HB_PAGE_SIZE*page, HB_PAGE_SIZE);
      else memset(reply, 0xff, HB_PAGE_SIZE);
      break;
    case HB_WRITE:
      if (page < HB_PAGES) {
        memcpy(hb_battery + HB_PAGE_SIZE*page, p+1, HB_PAGE_SIZE);
        reply[0] = 1;
      }
      break;
    case HB_GET_TIME:
      memcpy(reply, clock, 5);
      hb.length = 5;
      break;
    case HB_SET_TIME:
      if (hb_valid_date(p)) {
        memcpy(clock, p, 5);
        hb.minute = 0;
        reply[0] = 1;
      }
      break;
    case HB_STATUS: reply[0] = !hb_valid_date(clock); break;
    case HB_ERASE: memset(hb_battery, p[0], HB_CLOCK); reply[0] = 1; break;
    case HB_GEOMETRY: reply[0] = HB_PAGE_SIZE; reply[1] = HB_PAGES; hb.length = 2; break;
    default: break;
  }
}

static unsigned int hb_byte_clocks(void)
{
  static const unsigned int divider[] = {11186,22372,44744,178976};
  return 10 * divider[io_reg[9] >> 6];
}

static void hb_transmit(unsigned int now)
{
  if (!hb.need) {
    hb.command = hb.tx;
    hb.count = 0;
    switch (hb.tx) {
      case HB_INIT: hb.need = sizeof(hb_id)-1; break;
      case HB_WRITE: hb.need = HB_PAGE_SIZE+1; break;
      case HB_READ: case HB_ERASE: hb.need = 1; break;
      case HB_SET_TIME: hb.need = 5; break;
      default: break;
    }
  } else {
    hb.request[hb.count++] = hb.tx;
    --hb.need;
  }
  if (!hb.need) {
    hb_dispatch();
    hb.rx_end = now + hb_byte_clocks();
  }
}

static void hb_schedule(void)
{
  io_link_deadline = hb.tx_end ? hb.tx_end : 0xffffffffu;
  if (hb.rx_end && hb.rx_end < io_link_deadline) io_link_deadline = hb.rx_end;
}

static void hb_sync(void *user, unsigned int cycles)
{
  (void)user;
  while (io_link_deadline <= cycles) {
    unsigned int at = io_link_deadline;
    if (hb.rx_end == at) {
      if (io_reg[9] & HB_RX) {
        if (io_reg[9] & HB_RX_READY) io_reg[9] |= HB_OVERRUN;
        io_reg[8] = hb.response[hb.pos];
        io_reg[9] |= HB_RX_READY;
        /* Serial RX and the TH edge have independent interrupt enables. */
        if ((io_reg[9] & HB_IRQ) && (reg[11] & 8))
          m68k_update_irq(2);
      }
      hb.rx_end = ++hb.pos < hb.length ? at + hb_byte_clocks() : 0;
    }
    if (hb.tx_end == at) {
      hb_transmit(at);
      hb.tx_end = 0;
      if (io_reg[9] & HB_TX_FULL) {
        hb.tx = io_reg[7];
        io_reg[9] &= ~HB_TX_FULL;
        hb.tx_end = at + hb_byte_clocks();
      }
    }
    hb_schedule();
  }
}

static void hb_reset(void)
{
  unsigned int minute = hb.minute;
  memset(&hb, 0, sizeof(hb));
  hb.bpm = 60;
  hb.minute = minute;
  io_link_irq_pending = io_link_vdp_irq = 0;
  hb_schedule();
}

void hb_enable(int enabled)
{
  if (!!enabled == hb_active || io_link_peer) return;
  hb_active = !!enabled;
  io_link_yield = hb_active ? hb_sync : NULL;
  io_link_user = NULL;
  hb.minute = 0;
  hb_reset();
}

static void hb_send(unsigned int data)
{
  io_reg[7] = data;
  if (io_reg[9] & HB_TX) {
    if (hb.tx_end) io_reg[9] |= HB_TX_FULL;
    else {
      hb.tx = data;
      hb.tx_end = m68k.cycles + hb_byte_clocks();
      hb_schedule();
    }
  }
}

void hb_end_frame(unsigned int clocks)
{
  if (io_link_deadline <= clocks) hb_sync(NULL, clocks);
  if (hb.tx_end) hb.tx_end -= clocks;
  if (hb.rx_end) hb.rx_end -= clocks;
  hb_schedule();
  hb.minute += clocks;
  if (hb.minute >= system_clock * 60u) {
    hb.minute -= system_clock * 60u;
    hb_tick();
  }
}

int hb_save(unsigned char *dst)
{
  typedef char fits[(sizeof(hb) + HB_BATTERY_SIZE + 4 <= HB_STATE_SIZE) ? 1 : -1];
  (void)sizeof(fits);
  hb.latch = io_link_latch();
  memset(dst, 0, HB_STATE_SIZE);
  memcpy(dst, "HBT1", 4);
  memcpy(dst+4, &hb, sizeof(hb));
  memcpy(dst+4+sizeof(hb), hb_battery, HB_BATTERY_SIZE);
  return HB_STATE_SIZE;
}

int hb_load(const unsigned char *src)
{
  hb_state s;
  if (memcmp(src, "HBT1", 4)) return 0;
  memcpy(&s, src+4, sizeof(s));
  if (s.count+s.need > sizeof(s.request) || s.length > sizeof(s.response) ||
      s.pos > s.length || (s.rx_end && s.pos == s.length) ||
      s.tx_end > 2000000u || s.rx_end > 2000000u || s.minute >= system_clock*60u)
    return 0;
  hb = s;
  memcpy(hb_battery, src+4+sizeof(s), HB_BATTERY_SIZE);
  io_link_restore_latch(s.latch);
  hb_schedule();
  return HB_STATE_SIZE;
}
