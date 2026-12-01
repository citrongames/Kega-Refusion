#pragma once
#include "PicoFixture.h"
inline QByteArray coperaFixture(){
 auto rom=picoFixture();QByteArray code=QByteArray::fromHex("46fc270033fc801400c0000433fc814400c00004");
 auto byte=[&](quint32 a,unsigned v){code+=QByteArray::fromHex("13fc");code.append(char(0));code.append(char(v));for(int i=3;i>=0;--i)code.append(char(a>>(8*i)));};
 auto ymz=[&](unsigned reg,unsigned val){byte(0xbff805,reg);byte(0xbff803,val);};
 auto opl=[&](unsigned bank,unsigned reg,unsigned val){byte(bank?0xbff834:0xbff824,reg);byte(0xbff828,val);};
 opl(1,5,1);
 for(unsigned bank:{0u,1u}){opl(bank,0x20,0x21);opl(bank,0x23,0x21);opl(bank,0x40,0x3f);opl(bank,0x43,0);opl(bank,0x60,0xf0);opl(bank,0x63,0xf0);opl(bank,0x80,0x0f);opl(bank,0x83,0x0f);opl(bank,0xc0,bank?0x21:0x11);opl(bank,0xa0,bank?0x70:0x98);opl(bank,0xb0,0x31);}
 ymz(2,0xff);ymz(3,0x0f);ymz(8,0x61);code+=QByteArray::fromHex("46fc2000");
 int loop=code.size();code+=QByteArray::fromHex("13f90080000f00ff000013f90080000d00ff000113f90080000700ff00026000");qint16 delta=loop-code.size();code.append(char(quint16(delta)>>8));code.append(char(delta));
 rom.replace(0x200,code.size(),code);
 for(int i=2;i<64;++i)qToBigEndian<quint32>(0x1000,rom.data()+4*i);
 rom.replace(0x1000,2,QByteArray::fromHex("4e73"));
 qToBigEndian<quint32>(0x1010,rom.data()+26*4);
 rom.replace(0x1010,18,QByteArray::fromHex("52b900ff002013f900bff80100ff00244e73"));
 return rom;
}
