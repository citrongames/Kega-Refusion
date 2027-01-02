#pragma once
#include <QByteArray>

// An original Z80 test program stores both ports at $C000 for each scan step.
inline QByteArray smsMultitapFixture(bool team){
 QByteArray b(32768,0);int pc=0;auto v=[&](unsigned n){b[pc++]=char(n);};
 auto out=[&](unsigned value){v(0x3e);v(value);v(0xd3);v(0x3f);};
 auto read=[&](unsigned port,unsigned addr){v(0xdb);v(port);v(0x32);v(addr);v(addr>>8);};
 v(0xf3);v(0x31);v(0xf0);v(0xdf);int loop=pc;
 if(team){
  // Drive TH and TR on both SMS ports. Drop TH, then alternate TR for each nibble.
  for(unsigned i=0;i<16;++i){
   out(!i?0xf0:i&1?0x50:0);
   read(0xdc,0xc000+i*2);read(0xdd,0xc001+i*2);
  }
 }else{
  out(0xa5);
  for(unsigned i=0;i<4;++i){read(0xdc,0xc000+i*2);read(0xdd,0xc001+i*2);out(0x05);out(0xa5);}
 }
 v(0xc3);v(loop);v(loop>>8);b.replace(0x7ff0,8,"TMR SEGA");b[0x7fff]=char(0x4c);return b;
}
