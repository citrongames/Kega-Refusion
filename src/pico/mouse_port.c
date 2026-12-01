/* Software-evidenced three-bit peripheral packets:
 * Anpanman Mouse $a1a4/$a110, Pasokon $1fa82/$1f926/$1fd50.
 * Host Y is down; the PS/2-style wire Y is up. Original readers remain intact. */
#include "mouse_port.h"
#include <string.h>
static int clamp(int x,int lo,int hi){return x<lo?lo:x>hi?hi:x;}
void spe_mouse_port_init(SPEMousePort *p,unsigned kind) {
  memset(p,0,sizeof(*p));p->kind=kind;p->reply=kind==1?0x80:0x08;
}
static void enqueue(SPEMousePort *p,uint8_t byte) {
  if(p->count<64){p->queue[(p->read+p->count)&63]=byte;++p->count;}
}
static void release_key(SPEMousePort *p,uint8_t key) {
  if(key){enqueue(p,0xf0);enqueue(p,key);}
}
void spe_mouse_port_input(SPEMousePort *p,int dx,int dy,unsigned buttons,unsigned key,unsigned shift,uint64_t ms) {
  p->dx=clamp(p->dx+clamp(dx,-32768,32767),-32768,32767);
  p->dy=clamp(p->dy-clamp(dy,-32768,32767),-32768,32767);
  p->buttons=buttons&7;
  if(p->kind!=2)return;
  if(p->shift!=shift) {
    release_key(p,p->shift);p->shift=shift;
    if(shift)enqueue(p,shift);
  }
  if(p->key!=key) {
    release_key(p,p->key);p->key=key;
    if(key)enqueue(p,key);
    p->repeat_at=ms+350;
  } else if(key && ms>=p->repeat_at) {
    if(key!=0x58 && key!=0x12 && p->count<56)enqueue(p,key);
    p->repeat_at=ms+50;
  }
}
static void latch(SPEMousePort *p) {
  int dx=clamp(p->dx,-128,127),dy=clamp(p->dy,-128,127);
  p->dx-=dx;p->dy-=dy;
  uint8_t data[9]={ (uint8_t)(8|p->buttons|(dx<0?16:0)|(dy<0?32:0)),(uint8_t)dx,(uint8_t)dy,
                    0xff,0xff,0xff,0xff,0xff,0xff };
  if(p->kind==2) {
    /* Six byte slots; leave a complete F0/key pair in the next packet when
       only one slot remains. FF terminates the original scan-code decoder. */
    unsigned n=3,events=0;
    while(n<9 && p->count && events<3) {
      unsigned bytes=p->queue[p->read]==0xf0?2:1;
      if(n+bytes>9 || bytes>p->count)break;
      while(bytes--) {
        data[n++]=p->queue[p->read];p->read=(p->read+1)&63;--p->count;
      }
      ++events;
    }
  }
  p->packet[0]=0; /* Reserved packet header; neither reader consumes its bits. */
  unsigned bytes=p->kind==1?3:9;
  for(unsigned n=0;n<bytes;++n)
    for(unsigned k=0;k<3;++k)p->packet[1+n*3+k]=(data[n]>>(k*3))&7;
  p->length=1+bytes*3;
}
void spe_mouse_port_write(SPEMousePort *p,uint8_t value) {
  const uint8_t idle=p->kind==1?0x60:0;
  const uint8_t start=p->kind==1?0x20:2;
  const uint8_t low=p->kind==1?0:3;
  const uint8_t ack=p->kind==1?0x80:8;
  if(value==idle){p->phase=0;p->reply=ack;return;}
  if(!p->phase) {
    if(value==start){latch(p);p->phase=1;p->reply=ack|p->kind;}
    return;
  }
  unsigned index=p->phase-1;
  uint8_t expected=(index&1)?start:low;
  if(index>=p->length || value!=expected)return;
  p->reply=p->packet[index]|((index&1)?ack:0);
  ++p->phase;
}
uint8_t spe_mouse_port_read(const SPEMousePort *p){return p->reply;}
