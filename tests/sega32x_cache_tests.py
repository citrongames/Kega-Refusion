#!/usr/bin/env python3
"""Original SH-2 ROM fixture: private ROM cache, write-through aliases and states."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import tempfile
from sega32x_hint_vector_tests import HintCore


def images():
    rom = bytearray(0x10000)
    struct.pack_into(">II", rom, 0, 0xFFFFF0, 0x200)
    rom[0x100:0x110] = b"SEGA 32X        "
    rom[0x120:0x130] = b"KEGA CACHE TEST "
    struct.pack_into(">IIII", rom, 0x1A0, 0, len(rom)-1, 0xFF0000, 0xFFFFFF)
    rom[0x1F0] = ord("U")
    # Copy the short M68K controller to work RAM before enabling ADEN.
    boot = (0x46FC,0x2700,0x41FA,0x003A,0x43F9,0x00FF,0x4000,
            0x303C,30,0x32D8,0x51C8,0xFFFC,0x4EF9,0x00FF,0x4000)
    struct.pack_into(f">{len(boot)}H",rom,0x200,*boot)
    code = (0x33FC,3,0x00A1,0x5100, # Release both SH-2s.
            0x23F9,0x00A1,0x5120,0x00FF,0x1000,
            0x23F9,0x00A1,0x5124,0x00FF,0x1004,
            0x23F9,0x00A1,0x5128,0x00FF,0x1008,
            0x23F9,0x00A1,0x512C,0x00FF,0x100C,
            0x23F9,0x00A1,0x5120,0x00FF,0x1010,0x60CC,0x4E71)
    struct.pack_into(f">{len(code)}H",rom,0x240,*code)
    words=[];loads=[]
    def load(reg,value):
        loads.append((len(words),reg,value));words.append(0)
    load(1,0xFFFFFE92);words.extend((0xE011,0x2100)) # CE + purge.
    load(2,0x02001800);words.append(0x6322) # Allocate a ROM line.
    load(4,0xA1B2C3D4);words.extend((0x2242,0x6522))
    load(6,0x22001800);words.append(0x6762) # Uncached read sees original ROM.
    load(8,0x20004020);words.extend((0x2852,0x1871))
    words.extend((0xE000,0x2100,0x6922,0x1892)) # Disable cache: read original ROM.
    words.extend((0xE001,0x2100,0x6A22,0x28A2)) # Re-enable without purge: cached value.
    # Keep writing an incrementing counter; state replay must preserve its clock.
    words.extend((0xE000,0x7001,0x1803,0xAFFC,0x0009))
    if len(words)&1:words.append(9)
    for index,reg,value in loads:
        address=0x1000+len(words)*2;pc=0x1000+index*2
        disp=(address-((pc+4)&~3))//4
        assert 0<=disp<256
        words[index]=0xD000|(reg<<8)|disp
        words.extend((value>>16,value&0xFFFF))
    struct.pack_into(f">{len(words)}H",rom,0x1000,*words)
    struct.pack_into(">I",rom,0x1800,0x12345678)
    bios={}
    for name,size,pc in (("32X_G_BIOS.BIN",256,0x880200),
                         ("32X_M_BIOS.BIN",2048,0x02001000),
                         ("32X_S_BIOS.BIN",1024,0x200)):
        data=bytearray(size)
        struct.pack_into(">II",data,0,pc,0xFFFFF0 if size==256 else 0x0603FFF0)
        if size!=256:struct.pack_into(">HH",data,0x200,0xAFFE,9)
        bios[name]=data
    return bytes(rom),bios


def main():
    ap=argparse.ArgumentParser();ap.add_argument("core",type=Path);args=ap.parse_args()
    rom,bios=images();digest=hashlib.sha256(rom).hexdigest()
    with tempfile.TemporaryDirectory(prefix="kega-sh2-cache-") as temp:
        directory=Path(temp)
        for name,data in bios.items():(directory/name).write_bytes(data)
        core=HintCore(args.core.resolve(),rom,directory)
        try:
            for _ in range(8):core.frame()
            assert core.read_long(0xFF1000)==0xA1B2C3D4,hex(core.read_long(0xFF1000))
            assert core.read_long(0xFF1004)==0x12345678,hex(core.read_long(0xFF1004))
            assert core.read_long(0xFF1008)==0x12345678
            assert core.read_long(0xFF100C)>0
            state=core.save()
            for _ in range(3):core.frame()
            expected=core.save();counter=core.read_long(0xFF100C)
            assert core.restore(state)
            for _ in range(3):core.frame()
            assert core.save()==expected and core.read_long(0xFF100C)==counter
            assert hashlib.sha256((directory/"original.32x").read_bytes()).hexdigest()==digest
            print(json.dumps({"original_fixture":True,"cached_rom_write":True,
                              "uncached_rom_read":True,"native_state_replay":True,
                              "rom_unchanged":True,"state_bytes":len(state)}))
        finally:core.close()

if __name__=="__main__":main()
