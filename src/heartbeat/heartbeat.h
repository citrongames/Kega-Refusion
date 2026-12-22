#ifndef KR_HEARTBEAT_H
#define KR_HEARTBEAT_H

/* The peripheral has 32 16-byte pages, plus battery-backed clock registers. */
enum { HB_PAGE_SIZE = 16, HB_PAGES = 32, HB_CLOCK = HB_PAGES * HB_PAGE_SIZE,
       HB_BATTERY_SIZE = HB_CLOCK + 5, HB_STATE_SIZE = 640 };
extern unsigned char hb_battery[HB_BATTERY_SIZE];
extern int hb_active, hb_detected;
void hb_identify(const unsigned char *rom, unsigned int size);
void hb_enable(int enabled);
void hb_end_frame(unsigned int clocks);
int hb_save(unsigned char *dst);
int hb_load(const unsigned char *src);
unsigned int hb_readout(void);
#endif
