#pragma once
#include <QByteArray>
#include <QtEndian>
// Original 68000 program: silence PSG and key on one YM2612 FM channel.
inline QByteArray mdFmRom(unsigned channel) {
    const auto longAt=[](QByteArray& b,int at,quint32 v){qToBigEndian(v,b.data()+at);};
    QByteArray b(65536, char(0));
    longAt(b, 0, 0xfffff0); longAt(b, 4, 0x200);
    b.replace(0x100, 16, "SEGA GENESIS    ");
    b.replace(0x120, 16, "DEBUG FM CHANNEL");
    longAt(b, 0x1a4, b.size() - 1); longAt(b, 0x1a8, 0xff0000);
    longAt(b, 0x1ac, 0xffffff); b[0x1f0] = 'U';
    int pc = 0x200;
    const auto word = [&](quint16 v) { b[pc++] = char(v >> 8); b[pc++] = char(v); };
    const auto address = [&](quint32 a) { word(a >> 16); word(a); };
    const auto byteWrite = [&](unsigned v, quint32 a) {
        word(0x13fc); word(v); address(a);
    };
    const auto wordWrite = [&](unsigned v, quint32 a) {
        word(0x33fc); word(v); address(a);
    };
    word(0x46fc); word(0x2700); // supervisor, interrupt mask
    wordWrite(0x0100, 0xa11100); // request Z80 bus
    wordWrite(0x0100, 0xa11200); // release YM2612 reset while bus is held
    for (unsigned v : {0x9fu, 0xbfu, 0xdfu, 0xffu}) byteWrite(v, 0xc00011);
    const unsigned port = channel < 3 ? 0 : 2;
    const unsigned local = channel % 3;
    const auto fm = [&](unsigned reg, unsigned value) {
        byteWrite(reg, 0xa04000 + port);
        byteWrite(value, 0xa04001 + port);
        word(0x303c); word(180); // MOVE.W #180,D0
        word(0x51c8); word(0xfffe); // DBRA D0,self: respect YM busy time
    };
    fm(0xb0 + local, 7);    // all four operators are carriers
    fm(0xb4 + local, 0xc0); // both stereo outputs
    for (unsigned slot : {0u, 4u, 8u, 12u}) {
        fm(0x30 + slot + local, 1);    // frequency multiplier
        fm(0x40 + slot + local, 0);    // maximum level
        fm(0x50 + slot + local, 0x1f); // immediate attack
        fm(0x60 + slot + local, 0);    // sustain
        fm(0x70 + slot + local, 0);
        fm(0x80 + slot + local, 0x00);
    }
    fm(0xa4 + local, 0x22);
    fm(0xa0 + local, 0x69);
    byteWrite(0x28, 0xa04000); // key-on register is always on port zero
    byteWrite(0xf0 | (channel < 3 ? channel : channel + 1), 0xa04001);
    wordWrite(0x5a5a, 0xff0000); // execution marker after all FM writes
    word(0x60fe); // hold the note
    return b;
}
