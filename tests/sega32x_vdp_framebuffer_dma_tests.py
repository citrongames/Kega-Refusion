#!/usr/bin/env python3
"""Original 68000 fixture: MD VDP DMA from both 32X framebuffer banks and aliases."""
import argparse
import ctypes as C
import hashlib
import json
from pathlib import Path
import struct
import tempfile
from sms_region_tests import Core


def fixture(attached):
    rom = bytearray(0x10000)
    struct.pack_into(">II", rom, 0, 0xFFFFF0, 0x200)
    rom[0x100:0x110] = b"SEGA 32X        " if attached else b"SEGA MEGA DRIVE "
    rom[0x120:0x130] = b"KEGA DMA TEST   "
    struct.pack_into(">IIII", rom, 0x1A0, 0, len(rom)-1, 0xFF0000, 0xFFFFFF)
    rom[0x1F0] = ord("U")
    words = []
    expected = {}
    def word(*values): words.extend(values)
    def long(value): word(value >> 16, value & 0xFFFF)
    def write(value, address, size="W"):
        word(0x23FC if size == "L" else 0x33FC)
        if size == "L": long(value)
        else: word(value)
        long(address)
    def reg(index, value): write(0x8000 | index << 8 | value, 0xC00004)
    def dma(label, source, values):
        target = 0x100 + 2 * len(expected)
        reg(19, len(values)); reg(20, 0)
        reg(21, (source >> 1) & 255); reg(22, (source >> 9) & 255)
        reg(23, (source >> 17) & 127)
        command = 0x40000080 | ((target & 0x3FFF) << 16) | (target >> 14)
        write(command, 0xC00004, "L")
        for i, value in enumerate(values): expected[target + i*2] = (label, value)
    reg(0, 4); reg(1, 0x14); reg(15, 2)  # Mode 5, DMA on, display blanked.
    write(0xABCD, 0xFF2000); write(0x789A, 0xFF0000); write(0x5678, 0xFFFFFE)
    if attached:
        write(1, 0xA15100)  # ADEN, SH2s held in reset.
        write(0, 0xA15180); write(0, 0xA1518A)
        write(0x1357, 0x842000); write(0x2468, 0x852000)
        write(0xDEAD, 0x85FFFE); write(0xBEEF, 0x840000)
    dma("first_half", 0x842000, [0x1357 if attached else 0xABCD])
    dma("second_half", 0x852000, [0x2468 if attached else 0xABCD])
    dma("overwrite_alias", 0x872000, [0x2468 if attached else 0xABCD])
    dma("128KiB_wrap", 0x85FFFE, [0xDEAD, 0xBEEF] if attached else [0x5678, 0x789A])
    if attached:
        write(1, 0xA1518A)
        write(0x4321, 0x842000)
        dma("other_bank", 0x842000, [0x4321])
        write(0, 0xA1518A)
        dma("original_bank", 0x842000, [0x1357])
        write(0, 0xA15100)
        dma("ADEN_disabled", 0x842000, [0xABCD])
        write(1, 0xA15100)
        dma("ADEN_reenabled", 0x842000, [0x1357])
    dma("unmapped_high_address", 0x802000, [0xABCD])
    dma("work_ram", 0xFF2000, [0xABCD])
    write(0x51A7, 0xFF1000)
    # Wait for the host command, then repeat the exact sequence for state replay.
    word(0x4A79); long(0xFF1002); word(0x67F8)
    write(0, 0xFF1002)
    word(0x4EF9); long(0xFF4000)
    boot = (0x46FC,0x2700,0x41FA,0x003A,0x43F9,0x00FF,0x4000,
            0x303C,len(words)-1,0x32D8,0x51C8,0xFFFC,0x4EF9,0x00FF,0x4000)
    struct.pack_into(f">{len(boot)}H", rom, 0x200, *boot)
    struct.pack_into(f">{len(words)}H", rom, 0x240, *words)
    return bytes(rom), expected


def run(core_path, attached, region):
    rom, expected = fixture(attached)
    with tempfile.TemporaryDirectory(prefix="kega-vdp-fb-dma-") as temp:
        path = Path(temp)/("fixture.32x" if attached else "fixture.md")
        path.write_bytes(rom)
        core = Core(str(core_path), rom, str(path), {
            "genesis_plus_gx_32x_add_on": "connected" if attached else "disconnected",
            "genesis_plus_gx_add_on": "none", "genesis_plus_gx_region_detect": region})
        try:
            assert bool(C.c_int.from_address(core.base + core.syms["kegarefusion_32x_attached"]).value) == attached
            ram = core.base + core.syms["work_ram"]
            vram = C.c_void_p.from_address(core.base + core.syms["vram"]).value
            for _ in range(4): core.frame()
            assert C.c_uint16.from_address(ram+0x1000).value == 0x51A7, "Guest did not finish"
            def mismatch():
                return {hex(a): {"case": name, "actual": hex(C.c_uint16.from_address(vram+a).value),
                                 "expected": hex(value)} for a,(name,value) in expected.items()
                        if C.c_uint16.from_address(vram+a).value != value}
            errors = mismatch()
            assert not errors, errors
            state = core.save()
            def repeat():
                C.c_uint16.from_address(ram+0x1002).value = 1
                core.frame()
                return core.save()
            future = repeat()
            assert core.restore(state)
            assert repeat() == future and not mismatch(), "DMA/state replay mismatch"
            return {"attached": attached, "region": region, "cases": len(expected),
                    "state_replay": True, "pass": True, "fixture_sha256": hashlib.sha256(rom).hexdigest()}
        finally: core.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    results = [run(args.core.resolve(), attached, region)
               for attached in (False, True) for region in ("ntsc-u", "pal")]
    result = {"pass": True, "cases": results}
    if args.output: args.output.write_text(json.dumps(result, indent=2)+"\n")
    print(json.dumps(result))

if __name__ == "__main__": main()
