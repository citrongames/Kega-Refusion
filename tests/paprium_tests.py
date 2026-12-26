"""Exercise the cartridge ports using an original, in-memory 68000 program."""
import ctypes
from pathlib import Path
import struct
import sys
import tempfile

from sms_region_tests import Core


def add_audio_data(rom):
    # Two synthetic pulses of equal length at different source rates.
    struct.pack_into(">II", rom, 0x30008, 0x800, 0x52000020)
    struct.pack_into(">II", rom, 0x30010, 0x820, 0x11000020)
    rom[0x30800:0x30810] = b"\xff\x11" * 8
    rom[0x30820:0x30840] = b"\xff\x01" * 16

    # A single generated FM event and silent rows, in the cartridge's
    # literal-block format. The Z80 does not need to be running.
    module = bytearray(308)
    module[:4] = b"WMMM"
    module[7:11] = bytes([1, 1, 0, 8])
    module[94:120] = bytes([128]) * 26
    for voice in range(26):
        struct.pack_into(">H", module, 216 + voice * 2, 268 if not voice else 292)
    module[268] = 1
    module[284:292] = bytes([1, 4, 15, 2, 0, 0, 0, 0])
    stream = bytearray([0x80])
    for offset in range(0, len(module), 63):
        chunk = module[offset:offset + 63]
        stream.extend([len(chunk)])
        stream.extend(chunk)
    stream.append(0)
    struct.pack_into(">I", rom, 0x40004, 0x100)
    rom[0x40100:0x40100 + len(stream)] = stream


def audio_checks(core, ram):
    # $FF0100 is the test ROM's request word. All commands go through
    # the 68000, including the frame tick.
    base = core.base + core.syms["punchium_s"]

    def word(address):
        return ctypes.c_uint16.from_address(base + address).value

    def post(command, *args):
        struct.pack_into("<6H", (ctypes.c_ubyte * 12).from_address(ram + 0x100),
                         0, command, *args, *([0] * (5 - len(args))))
        core.frame()
        assert ctypes.c_uint16.from_address(ram + 0x100).value == 0

    post(0x8802)
    post(0xc9ff, 128, 0)
    post(0xcaff, 128, 0)
    post(0x8c81)
    for _ in range(3):
        post(0x9494)
    assert word(0x1800) == 0x160
    assert word(0x1b90) == 1 and word(0x1b96) > 0
    assert word(0x1b98) == word(0x1b9a) == word(0x1b92) > 0
    post(0x8d00)
    post(0x9494)
    assert word(0x1b90) == word(0x1b92) == 0

    # YM-DAC NTSC sends 133 complete words. PAL sends 160. A looping
    # voice sent through the cartridge must produce a non-constant packet.
    for config, count in [(3, 266), (1, 320)]:
        post(0x8800 | config)
        post(0xd101, 1, 255, 128, 0x8000)
        post(0x9494)
        post(0x9494)
        assert word(0x1800) == (0x1c0 if config == 3 else 0x180)
        assert len(set(ctypes.string_at(base + 0x1880, count))) > 1
        snapshot = core.save()
        post(0x9494)
        packet = ctypes.string_at(base + 0x1880, count)
        assert core.restore(snapshot)
        post(0x9494)
        assert ctypes.string_at(base + 0x1880, count) == packet
        post(0xd201, 128)
        for _ in range(12):
            post(0x9494)
        assert len(set(ctypes.string_at(base + 0x1880, count))) == 1
        post(0xd102, 1, 255, 128, 0)
        post(0xd301, 255, 128, 0)
        for _ in range(5):
            post(0x9494)
        assert len(set(ctypes.string_at(base + 0x1880, count))) == 1


def cartridge():
    rom = bytearray(0x800000)
    struct.pack_into(">II", rom, 0, 0xffff00, 0x10100)
    rom[0x100:0x110] = b"SEGA MEGA DRIVE "
    rom[0x180:0x18e] = b"GM T-574120-00"
    rom[0x1f0] = ord("U")
    rom[0x20000:0x20007] = bytes.fromhex("80 04 11 22 33 44 00")
    add_audio_data(rom)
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
    put(0x1e10, 4)  # WMMM table at $40000
    put(0x1e20, 3)  # SFX bank at $30000
    put(0x1fea, 0xc600)
    put(0x1e10, 0xbeef)
    put(0x1e12, 0x800)
    put(0x1fea, 0xe002)
    put(0x1e10, 0x1200)
    put(0x1fea, 0xdf02)
    put(0x1e10, 0)
    put(0xff0100, 0)
    top = len(program)

    def branch_back(opcode):
        displacement = top - len(program) - 2
        assert -128 <= displacement < 0
        program.extend(struct.pack(">Bb", opcode, displacement))

    observe(0x1fe6, 16)
    observe(0x1200, 18)
    program.extend(struct.pack(">HI", 0x4a79, 0xff0100))  # TST.W request
    branch_back(0x67)  # BEQ.S
    for offset in range(0, 10, 2):
        program.extend(struct.pack(">HII", 0x33f9, 0xff0102 + offset, 0x1e10 + offset))
    program.extend(struct.pack(">HII", 0x33f9, 0xff0100, 0x1fea))
    put(0xff0100, 0)
    branch_back(0x60)  # BRA.S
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
        audio_checks(core, ram)
    finally:
        core.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as root:
        run(Path(root) / "fixture.md")
