"""Exercise the cartridge ports using an original, in-memory 68000 program."""
import ctypes
from pathlib import Path
import struct
import sys
import tempfile

from sms_region_tests import Core


def cartridge():
    rom = bytearray(0x800000)
    struct.pack_into(">II", rom, 0, 0xffff00, 0x10100)
    rom[0x100:0x110] = b"SEGA MEGA DRIVE "
    rom[0x180:0x18e] = b"GM T-574120-00"
    rom[0x1f0] = ord("U")
    rom[0x20000:0x20007] = bytes.fromhex("80 04 11 22 33 44 00")
    program = bytearray()

    def put(address, value):
        program.extend(struct.pack(">HHI", 0x33fc, value, address))

    def observe(address, offset):
        program.extend(struct.pack(">HII", 0x33f9, address, 0xff0000 + offset))

    # Invalid key, valid SRAM write, then read the same slot elsewhere.
    put(0x1fea, 0xe001)
    observe(0x1fe6, 0)
    put(0x800, 0x5678)
    put(0x1e10, 0xbeef)
    put(0x1e12, 0x800)
    put(0x1fea, 0xe001)
    observe(0x1fe6, 2)
    put(0x1e10, 0x1000)
    put(0x1fea, 0xdf01)
    observe(0x1fe6, 4)
    observe(0x1000, 6)

    # Decompress one literal block, then consume it via the streaming window.
    put(0x1e10, 0)
    put(0x1e12, 2)
    put(0x1e14, 0)
    put(0x1fea, 0xda02)
    observe(0x1fe4, 8)
    observe(0xc000, 10)
    observe(0xc002, 12)
    observe(0x1fe4, 14)

    # Queue a write during boot. Reusing the parameter page must be safe.
    for address in range(0x1e10, 0x1e2c, 2):
        put(address, 0)
    put(0x1fea, 0xc600)
    put(0x1e10, 0xbeef)
    put(0x1e12, 0x800)
    put(0x1fea, 0xe002)
    put(0x1e10, 0x1200)
    put(0x1fea, 0xdf02)
    put(0x1e10, 0)
    observe(0x1fe6, 16)
    observe(0x1200, 18)
    program.extend(struct.pack(">H", 0x60ea))  # Repeat both observations.
    rom[0x10100:0x10100 + len(program)] = program
    return bytes(rom)


def run(path):
    data = cartridge()
    path.write_bytes(data)
    core = Core(str(Path(sys.argv[1]).resolve()), data, str(path),
                options={"genesis_plus_gx_add_on": "disabled"})
    try:
        assert core.lib.retro_kegarefusion_paprium_active()
        ram = core.base + core.syms["work_ram"]

        def results():
            return struct.unpack("<10H", ctypes.string_at(ram, 20))

        for _ in range(30):
            core.frame()
        expected = (0x8200, 0x8000, 0x8000, 0x5678, 0, 0x1122, 0x3344, 4)
        assert results()[:9] == expected + (0xc000,), results()
        pending = core.save()
        for attempt in range(2):
            if attempt:
                assert core.restore(pending)
            for _ in range(55):
                core.frame()
            assert results() == expected + (0x8000, 0x5678), results()
    finally:
        core.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as root:
        run(Path(root) / "fixture.md")
