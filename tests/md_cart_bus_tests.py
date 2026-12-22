#!/usr/bin/env python3
"""Original Mega Drive fixtures for the 32 KiB bank mapper and Z80 bus stalls."""
import argparse
import ctypes as C
from pathlib import Path
import struct
import tempfile

from sms_region_tests import Core


def cartridge(code, mapper=False):
    # Execute above the 1 MiB window so that bank writes cannot replace the code.
    rom = bytearray(0x200000)
    struct.pack_into(">II", rom, 0, 0xFFFFF0, 0x100200)
    rom[0x100:0x110] = b"SEGA MEGA DRIVE "
    struct.pack_into(">IIII", rom, 0x1A0, 0, len(rom)-1, 0xFF0000, 0xFFFFFF)
    rom[0x1F0] = ord("U")
    rom[0x100200:0x100200 + len(code)] = code
    if mapper:
        rom[0x400], rom[0x8400] = 0x51, 0xAC
        # Select the existing $0000/$843C cartridge database entry.
        total = sum(rom[0x200::2]) * 256 + sum(rom[0x201::2])
        struct.pack_into(">H", rom, len(rom)-2, (0x843C-total) & 0xFFFF)
    return bytes(rom)


def launch(path, folder, data):
    filename = folder / "test.md"
    filename.write_bytes(data)
    return Core(str(path), data, str(filename), {
        "genesis_plus_gx_add_on": "none",
        "genesis_plus_gx_32x_add_on": "disconnected"})


def result(core, size):
    data = C.create_string_buffer(size)
    valid = C.create_string_buffer(size)
    core.lib.retro_kegarefusion_debug_peek(1, 0xFF0000, data, valid, size)
    assert all(valid.raw)
    return data.raw


def check_mapper(path, folder):
    code = bytearray.fromhex("46FC 2700 207C 00FF0000")  # Mask IRQs, A0 = work RAM.

    def write(address, value):
        code.extend(struct.pack(">HHI", 0x13FC, value, address))

    def capture(address):
        code.extend(struct.pack(">HI", 0x10F9, address))  # MOVE.B address,(A0)+

    write(0x640001, 2)
    write(0x640003, 0)
    capture(0x640005)
    write(0x600001, 0x13)
    for mode in range(4):
        write(0x640003, mode)
        capture(0x6FFFFD)
    capture(0x400)
    write(0x7F0001, 1)
    capture(0x400)
    write(0x7F0001, 0)
    capture(0x400)
    code.extend(bytes.fromhex("60FE"))
    core = launch(path, folder, cartridge(code, mapper=True))
    try:
        core.frame()
        values = result(core, 8)
        assert values == bytes.fromhex("04 26 09 31 C8 51 AC 51"), values.hex()
        print("Register mirrors, four shift modes and bank switching passed")
    finally:
        core.close()


def iterations(path, folder, banked):
    code = bytearray.fromhex("46FC 2700 33FC 0100 00A11100 33FC 0100 00A11200")
    # DI; LD A,($8000 or $0000); JP $0001. Only the data read changes buses.
    program = bytes([0xF3, 0x3A, 0, 0x80 if banked else 0, 0xC3, 1, 0])
    for offset, value in enumerate(program):
        code.extend(struct.pack(">HHI", 0x13FC, value, 0xA00000 + offset))
    code.extend(bytes.fromhex("33FC 0000 00A11100 207C 00FF0000 7000"))
    # ADDQ.L #1,D0; MOVE.L D0,(A0); BRA.S loop (8+12+10 clocks).
    code.extend(bytes.fromhex("5280 2080 60FA"))
    core = launch(path, folder, cartridge(code))
    try:
        core.frame()
        initial = int.from_bytes(result(core, 4), "big")
        saved = core.save()
        core.frame()
        count = int.from_bytes(result(core, 4), "big")
        assert core.restore(saved)
        core.frame()
        assert int.from_bytes(result(core, 4), "big") == count
        return count - initial
    finally:
        core.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", type=Path, required=True)
    path = parser.parse_args().core.resolve()
    with tempfile.TemporaryDirectory(prefix="kega-md-bus-") as name:
        folder = Path(name)
        local = iterations(path, folder, False)
        shared = iterations(path, folder, True)
        # 13 + 10 Z80 clocks for LD/JP plus 3 wait states on a banked read.
        reads = (262 * 3420) / (15 * 26)
        stalls = (local - shared) * 30 / reads
        print(f"68000 clocks per Z80 ROM read: {stalls:.3f}")
        assert 9.5 < stalls < 10.5
        check_mapper(path, folder)


if __name__ == "__main__":
    main()
