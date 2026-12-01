#ifndef SPE_MOUSE_PORT_H
#define SPE_MOUSE_PORT_H
#include <stdint.h>
typedef struct {
  uint8_t kind,phase,reply,packet[28],length;
  uint8_t buttons,key,shift,queue[64],read,count;
  int32_t dx,dy;
  uint64_t repeat_at;
} SPEMousePort;
void spe_mouse_port_init(SPEMousePort *p,unsigned kind);
void spe_mouse_port_input(SPEMousePort *p,int dx,int dy,unsigned buttons,unsigned key,unsigned shift,uint64_t ms);
void spe_mouse_port_write(SPEMousePort *p,uint8_t value);
uint8_t spe_mouse_port_read(const SPEMousePort *p);
#endif
