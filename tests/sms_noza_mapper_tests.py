"""Noza / Master System Evolution. Run against a built libretro core.

Only original generated Z80 code is used. The CRC selects the board.
"""
import argparse
import ctypes
import struct
import tempfile
from pathlib import Path

from sms_codemasters_mapper_tests import Asm, Core, forge_crc


def fixture():
    image = bytearray(0x1000000)
    for bank in range(1024):
        offset = bank << 14
        image[offset + 0x40] = bank >> 7
        image[offset + 0x100] = bank & 127
        image[offset + 0x800] = bank & 127
    image[0x510000] = 0x59
    image[0x7ff0:0x7ff8] = b"TMR SEGA"
    asm = Asm()

    def out(port, value):
        asm.emit(0x3e, value, 0xd3, port)

    # Work from RAM while the service window switches across all of flash.
    asm.write(0x3ff9, 0x80)
    for group, selector in enumerate((0, 4, 8, 12, 32, 36, 40, 44)):
        out(0xde, selector)
        asm.write(0xffff, 127)
        asm.read(0x8040, group, f"group {group}")
        asm.read(0x8800, 127, "last service bank")
        if group == 2:
            asm.write(0xffff, 0x44)
            asm.read(0x8000, 0x59, "flash under normal unused-memory page")
    asm.write(0x3ff9, 0)
    out(0xde, 0)
    asm.read(0x0040, 0, "menu restored")
    out(0x61, 0xc0)
    out(0x62, 0x21)
    # Group 7 + $1c000. Verify delayed switching in both directions.
    base = 0xe1c000
    asm.write(0x3ffe, 0x97)
    asm.emit(0xc3, 0x00, 0x06)
    game = bytes.fromhex("3e 04 32 ff ff 3e 85 32 fe 3f c3 20 06")
    menu = bytes.fromhex("3e c7 32 fe 3f c3 40 06")
    image[base+0x600:base+0x600+len(game)] = game
    image[0x620:0x628] = menu
    image[base+0x640:base+0x643] = b"\xc3" + struct.pack("<H", 0xc100 + len(asm.b))
    asm.read(0x0040, 7, "latched group")
    asm.read(0x0800, 7, "launch offset")
    asm.read(0x4800, 8, "initial middle window")
    asm.read(0x8800, 11, "game bank retained across service call")
    asm.write(0xfffd, 3)
    asm.write(0xffff, 0xc5)
    asm.read(0x0100, 7, "fixed first KiB")
    asm.read(0x0800, 10, "lower window")
    asm.read(0x8800, 12, "six-bit game bank")
    asm.read(0xdfff, 0xc5, "mirrored register")
    asm.write(0xd4ff, 0xa7)
    asm.label("wait")
    asm.emit(0x3a, 0x00, 0xd4, 0xfe, 1)
    asm.jump("change", 0xca)
    asm.emit(0xfe, 2)
    asm.jump("wait", 0xc2)
    asm.emit(0x3a, 0x00, 0x88, 0x32, 0x10, 0xd4)
    asm.write(0xd401, 2)
    asm.write(0xd400, 0)
    asm.jump("wait")
    asm.label("change")
    asm.write(0xffff, 4)
    asm.write(0xd401, 1)
    asm.write(0xd400, 0)
    asm.jump("wait")
    program = asm.finish()
    assert len(program) <= 0x400
    boot = bytes.fromhex("f3 31 f0 df 21 00 02 11 00 c1 01")
    boot += struct.pack("<H", len(program)) + bytes.fromhex("ed b0 c3 00 c1")
    image[:len(boot)] = boot
    image[0x200:0x200 + len(program)] = program
    return image, asm.results


def check(core_path, path, data, results):
    path.write_bytes(data)
    core = Core(core_path, path, data)
    try:
        for name in ("retro_kegarefusion_recording_abi", "retro_kegarefusion_network_state_abi"):
            get_abi = getattr(core.lib, name)
            get_abi.restype = ctypes.c_char_p
            assert (b"sms-noza-v1" in get_abi()) == bool(results)
        if not results:
            return
        core.frame(2)
        ram = core.ram()
        assert ram[0x14ff] == 0xa7, "Z80 did not return from menu bridge"
        for i, (name, expected) in enumerate(results):
            assert ram[0x1000+i] == expected, (name, ram[0x1000+i], expected)
        state = ctypes.create_string_buffer(core.lib.retro_serialize_size())
        core.lib.retro_serialize.restype = ctypes.c_bool
        core.lib.retro_unserialize.restype = ctypes.c_bool
        assert core.lib.retro_serialize(state, len(state))
        core.command(1)
        core.command(2)
        assert ram[0x1410] == 11
        assert core.lib.retro_unserialize(state, len(state))
        core.command(2)
        assert ram[0x1410] == 12
    finally:
        core.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("core")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "fixture.sms"
        data, results = fixture()
        for crc in (0xcbd7ff82, 0x0c90a6ca):
            check(args.core, path, forge_crc(data, crc), results)
            print(f"{crc:08X}: {len(results)} bus checks and state restore passed")
        check(args.core, path, bytes(data), None)
        check(args.core, path, forge_crc(data[:0x10000], 0xcbd7ff82), None)
        print("Unrelated 16 MiB image and small CRC collision kept ordinary SMS profiles")
