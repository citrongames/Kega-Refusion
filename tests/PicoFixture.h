#pragma once
#include <QByteArray>
#include <QtEndian>
inline QByteArray picoFixture(bool ports=false){
    QByteArray rom(65536,0);qToBigEndian<quint32>(0xfffe00,rom.data());
    for(int i=1;i<64;++i)qToBigEndian<quint32>(i==1?0x200:0x300,rom.data()+4*i);
    rom.replace(0x100,16,"SEGA PICO       ");rom[0x1f0]='U';
    qToBigEndian<quint32>(65535,rom.data()+0x1a4);
    // Set supervisor mask, enable Mode 5 display, start a variable-length ADPCM block.
    QByteArray code=QByteArray::fromHex("46fc270033fc801400c0000433fc8a0000c0000433fc814400c0000433fc80000080001233fc807f00800010");
    for(int i=0;i<24;++i)code+=QByteArray::fromHex("33fc777700800010");
    code+=QByteArray::fromHex("33fc40000080001246fc2000");
    int loop=code.size();
    code+=QByteArray::fromHex("13f90080000300ff000013f90080000d00ff000113f90080000500ff000213f90080000700ff000313f90080000900ff000413f90080000b00ff0005");
    if(ports) {
        // Exercise mapped peripheral reads and handshake phases in original code.
        for(unsigned v:{0x60u,0x20u,0u,2u,3u}) {
            code+=QByteArray::fromHex("13fc");code.append(char(0));code.append(char(v));code+=QByteArray::fromHex("00200001");
            code+=QByteArray::fromHex("13f90020000100ff0010");
        }
    }
    code+=QByteArray::fromHex("6000");qint16 displacement=loop-code.size();code.append(char(quint16(displacement)>>8));code.append(char(displacement));
    // Program is longer than $300; handler lives outside its range.
    for(int i=2;i<64;++i)qToBigEndian<quint32>(0x800,rom.data()+4*i);
    rom.replace(0x200,code.size(),code);rom.replace(0x800,8,QByteArray::fromHex("52b900ff00204e73"));
    qToBigEndian<quint32>(0x810,rom.data()+29*4);rom.replace(0x810,8,QByteArray::fromHex("52b900ff00244e73"));
    qToBigEndian<quint32>(0x820,rom.data()+28*4);rom.replace(0x820,8,QByteArray::fromHex("52b900ff00284e73"));return rom;
}

// IRQ-driven startup: no data is written until the empty FIFO requests a refill.
inline QByteArray picoEmptyFifoFixture() {
    auto rom=picoFixture();
    const auto code=QByteArray::fromHex("46fc270042b900ff002033fc80000080001233fc40000080001246fc200060fe");
    rom.replace(0x200,code.size(),code);
    // Refill once, then mask. A restart of the decoder repeats the same protocol.
    auto handler=QByteArray::fromHex("52b900ff002033fc00000080001233fc807f00800010");
    for(int i=0;i<24;++i)handler+=QByteArray::fromHex("33fc171700800010");
    handler+=QByteArray::fromHex("4e73");rom.replace(0x800,handler.size(),handler);
    return rom;
}

// Prefill while RESET is asserted; release only when the red button is pressed.
// A valid short ADPCM stream must remain queued, silent and intact until then.
inline QByteArray picoHeldResetFixture() {
    auto rom=picoFixture();
    auto code=QByteArray::fromHex("46fc270033fc80000080001233fcbf3f00800010");
    for(int i=0;i<16;++i)code+=QByteArray::fromHex("33fc171700800010");
    code+=QByteArray::fromHex("083900040080000366f633fc00000080001260fe");
    rom.replace(0x200,code.size(),code);
    return rom;
}
