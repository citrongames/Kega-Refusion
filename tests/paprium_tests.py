"""Exercise the cartridge ports using an original, in-memory 68000 program."""
import ctypes
from pathlib import Path
import struct
import sys
import tempfile

from sms_region_tests import Core


def literal81(data):
    extra = len(data) - 18
    zeroes, tail = divmod(extra - 1, 255)
    return bytes([0x81, 0]) + bytes(zeroes) + bytes([tail + 1]) + data + bytes([0x11, 0, 0])


def add_save_directory(rom):
    # Synthetic firmware block. The core must obtain offsets from this ROM.
    table = bytearray(0x1e400)
    for i, (slot, offset, length) in enumerate([(1, 0x400, 256), (2, 0x600, 256),
                                                 (3, 0x800, 256), (4, 0, 512), (9, 0xa00, 96)]):
        for j in (0, 1):
            struct.pack_into("<3H", table, 0x1e2a4 + 16*i + 8*j, slot, offset + length*j, length)
    data = literal81(table)
    rom[0x101a18:0x101a18 + len(data)] = data


def eeprom_checks(core, base, word, post):
    lib = core.lib
    lib.retro_get_memory_data.restype = ctypes.c_void_p
    lib.retro_get_memory_size.restype = ctypes.c_size_t
    migrate = lib.retro_kegarefusion_paprium_import_legacy
    migrate.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    assert lib.retro_get_memory_size(0) == 8192
    save = lib.retro_get_memory_data(0)
    assert save

    def seal(slot, seq, payload):
        data = bytearray(b ^ (255 & (~i | (0x8c543fc4 >> (8 * (i % 4)))))
                         for i, b in enumerate(payload))
        data.extend(struct.pack("<IBBH", seq, slot, 0, 0x3fc2))
        check = 0
        for b in data:
            check ^= b
        data[-3] = check
        return bytes(data)

    old = bytearray([255] * 65536)
    expected = bytearray([255] * 8192)
    for slot, pos, size in [(1, 0x400, 256), (2, 0x600, 256), (3, 0x800, 256), (4, 0, 512)]:
        start = (slot - 1) * 0x780
        payload = bytes((i + slot) % 256 for i in range(size - 8))
        old[start:start + size - 8] = payload
        old[start + size] = 123  # captured RAM, not part of this save
        expected[pos:pos + size] = seal(slot, 2, payload)
    assert migrate(bytes(old), len(old))
    assert ctypes.string_at(save, 8192) == expected
    assert not migrate(bytes(expected), 8192)
    old[-1] = 0
    assert not migrate(bytes(old), len(old))
    assert ctypes.string_at(save, 8192) == expected

    for seq1, seq2, selected in [(4, 9, 2), (9, 4, 1), (9, 9, 1),
                                 (0, 1, 2), (0xffffffff, 2, 2), (0xfffffffe, 2, 1)]:
        a = seal(1, seq1, bytes([1])*248)
        b = seal(1, seq2, bytes([2])*248)
        ctypes.memmove(save + 0x400, a + b, 512)
        post(0xdf01, 0x801)  # odd arguments round down to a word
        assert ctypes.string_at(base + 0x800, 248) == bytes([selected])*248
        assert ctypes.string_at(base + 0x8f8, 8) == (a if selected == 1 else b)[-8:]
    a = bytearray(seal(1, 12, bytes([1])*248))
    b = seal(1, 4, bytes([2])*248)
    a[6] ^= 1
    ctypes.memmove(save + 0x400, bytes(a) + b, 512)
    post(0xdf01, 0x800)
    assert word(0x800) == 0x202
    ctypes.memset(base + 0x800, 3, 248)
    post(0xe001, 0xbeef, 0x801)
    assert ctypes.string_at(save + 0x400, 512) == bytes(a) + seal(1, 5, bytes([3])*248)
    for first, second, target, seq in [(10, 4, 1, 5), (4, 4, 0, 5),
                                       (0xfffffffe, 0xfffffffe, 0, 0xfffffffd)]:
        records = [seal(1, first, bytes(248)), seal(1, second, bytes(248))]
        ctypes.memmove(save + 0x400, b"".join(records), 512)
        post(0xe001, 0xbeef, 0x800)
        records[target] = seal(1, seq, bytes([3])*248)
        assert ctypes.string_at(save + 0x400, 512) == b"".join(records)
    ctypes.memset(save, 255, 8192)
    post(0xdf01, 0x800)
    assert ctypes.string_at(base + 0x800, 256) == bytes(256)
    post(0xe009, 0xbeef, 0x800)
    assert ctypes.string_at(save + 0xa00, 96) == seal(9, 2, bytes(88))
    post(0xe005, 0xbeef, 0x800)
    assert word_status(core) & 0x300 == 0x100
    post(0xdf05, 0x800)
    assert not word_status(core) & 0x300


def word_status(core):
    return ctypes.c_uint16.from_address(core.base + core.syms["work_ram"] + 16).value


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
    stream = literal81(module)
    struct.pack_into(">I", rom, 0x40000, 2)
    struct.pack_into(">I", rom, 0x40004, 0x100)
    rom[0x40100:0x40100 + len(stream)] = stream


def add_graphics_data(rom):
    def pack(offset, data):
        block = bytearray([0x80])
        for pos in range(0, len(data), 63):
            part = data[pos:pos + 63]
            block.extend([len(part)])
            block.extend(part)
        block.append(0)
        rom[offset:offset + len(block)] = block

    # Stored in the word order expected by the local 68000 core.
    objects = bytearray(256)
    struct.pack_into("<III", objects, 0, 2, 12, 16)
    struct.pack_into("<IIII", objects, 12, 0xffffffff, 32, 40, 0xffffffff)
    struct.pack_into("<IIII", objects, 32, 0x02000040, 32, 0x01000060, 40)
    objects[65] = 2
    objects[97] = 1
    for pos, tile in [(66, 1), (74, 2), (98, 3)]:
        struct.pack_into("<4BHH", objects, pos, 0, 8, 8, 0x9f, tile, 0)
    objects[101] = 0x8f  # Block 3 should replace the related block 2.
    objects[::2], objects[1::2] = objects[1::2], objects[::2]
    pack(0x50000, objects)
    for i in range(1, 4):
        struct.pack_into(">I", rom, 0x60000 + i * 4, i * 1024)
        pack(0x60000 + i * 1024, bytes([i]) * 512)
    pack(0x70000, bytes((row * 17 + x) & 255 for row in range(64) for x in range(32)))


def graphics_checks(core, base, word, post):
    def write(addr, val):
        ctypes.c_uint16.from_address(base + addr).value = val

    # Two distinct destinations and independent pixels from packed rows.
    write(0x200, 0xbeef)
    post(0xf500, 0, 128, 32, 0)
    assert word(0x200) == 0xbeef
    post(0xf400, 7, 0)
    post(0xf500, 0, 128, 32, 0)
    assert word(0x200) == 0x0011 and word(0x600) == 0x2233
    assert word(0x202) == 0x0112
    post(0xf500, 4, 12, 64, 1)
    assert word(0x200) == 0 and word(0x600) == 0x1234 and word(0x240) == 0x5678
    post(0xb600)
    assert word(0x200) == 0xbeef

    def begin(count, budget):
        for i, val in enumerate([0, budget, 0x110, 0, count, 1]):
            write(0x1f10 + i * 2, val)
        post(0xae00)

    def obj(anim):
        for i, val in enumerate([anim, 0, 0x8001, 0, 0, 1, 160, 168]):
            write(0xf80 + i * 2, val)

    post(0xb000)
    post(0xec00, 0, 2)
    obj(0)
    # A two-block pose needs two pre-loads. A miss cannot advance the
    # animation just because the only remaining slot is protected.
    begin(0, 0x110)
    post(0xad00)
    assert word(0x1f1a) == 0 and word(0x1f18) == 0
    assert word(0x1f10) == 0x110 and word(0x140a) == 0x9660
    post(0xaf00)
    assert word(0x1f16) == 3 and word(0x1f10) == 0x110 + 20 + 72
    begin(0, 0x110)
    post(0xad00)
    assert word(0x1f18) == 0 and word(0x1f10) == 0x110
    post(0xaf00)
    begin(0, 0x110)
    post(0xad00)
    assert word(0x1f18) == 2 and word(0x1f10) == 0
    assert word(0xb04) == 16 and word(0xb0c) == 32
    post(0xaf00)
    # No free slot and no DMA budget. A restart can repeat the previous
    # image, but the new one has not yet been drawn.
    obj(1)
    write(0xf84, 1)
    begin(0, 0)
    post(0xad00)
    assert word(0x1f18) == 2 and word(0x1f1a) == 0
    post(0xaf00)
    begin(0, 0x110)
    post(0xad00)
    assert word(0x1f18) == 1 and word(0x1f1a) == 1
    assert word(0xb04) == 32
    post(0xaf00)
    post(0xb000)
    post(0xec00, 0, 1)
    obj(0)
    for expected in [0x110, 0]:
        begin(0, 0x110)
        post(0xad00)
        assert word(0x1f18) == 0 and word(0x1f1a) == 0
        assert word(0x1f10) == expected
        post(0xaf00)

    # AF02 uses two lists. Each hardware link starts at zero after the
    # first 14 entries are removed. Check both alternations and the stash.
    ends = []
    for _ in range(2):
        begin(101, 0)
        for i in range(101):
            write(0xb00 + i * 8, i)
            write(0xb02 + i * 8, 0x500 + i + 1)
        post(0xaf02)
        assert word(0x1f1c) == 1 and word(0x1f16) == 2
        assert word(0x1f20) == 14 and word(0x1f22) == 0x501
        assert word(0x1402) == 0x9308 and word(0x1412) == 0x9338
        assert word(0xb02 + 93 * 8) == 0x500
        ends.append(word(0xb00 + 93 * 8))
    assert sorted(ends) == [93, 100]
    begin(88, 0)
    post(0xaf01)
    assert word(0x1f1c) == 0 and word(0x1f16) == 1
    assert not word(0xb02 + 79 * 8) & 127


def timer_checks(core, ram, post):
    def status(offset=16):
        return ctypes.c_uint16.from_address(ram + offset).value

    post(0x8300)
    post(0x8301)
    assert not status() & 0x200
    post(0x8303)  # Only two frames elapsed since the stamp.
    assert status() & 0x200
    post(0x8300)
    core.frame()
    post(0x8302)
    assert not status() & 0x200
    post(0x8300)
    for _ in range(10):
        core.frame()
    post(0x830b)  # Eleven NTSC frames wrap the 24-bit timer.
    assert status() & 0x200
    post(0x810e)
    post(0x9494)
    for _ in range(220):
        core.frame()
    assert status(24) != 0x4200
    pending = core.save()
    for _ in range(25):
        core.frame()
    assert status(24) == 0x4200
    assert core.restore(core.save())
    core.frame()
    assert status(24) == 0x4200
    assert core.restore(pending)
    post(0x9494)
    for _ in range(30):
        core.frame()
    assert status(24) != 0x4200
    post(0x8110)
    post(0x9494)
    for _ in range(244):
        core.frame()
    assert status(24) == 0
    for _ in range(20):
        core.frame()
    assert status(24) == 4
    post(0x8500)
    assert status(24) == 0x4000
    assert core.restore(core.save())
    core.frame()
    assert status(24) == 0x4000


def command_checks(core, ram):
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

    eeprom_checks(core, base, word, post)
    post(0x8802)
    post(0xc9ff, 128, 0)
    post(0xcaff, 128, 0)
    post(0x8c81)
    for _ in range(3):
        post(0x9494)
    assert word(0x1800) == 0x160
    assert word(0x1b90) == 1 and word(0x1b96) > 0
    assert word(0x1b98) == word(0x1b9a) == word(0x1b92) > 0
    # A tick during a new 8C job must see a stopped song and a pending
    # job. The next frame gets a completed song, with the old one gone.
    post(0x8c01)
    assert ctypes.c_uint16.from_address(ram + 26).value & 0x4008 == 0x4000
    assert ctypes.c_uint16.from_address(ram + 28).value & 0x20 == 0
    assert word_status(core) & 0x4008 == 8
    post(0x9494)
    assert word(0x1800) & 0x20
    post(0x8c02)  # empty module entry must not interrupt the song
    assert word_status(core) & 0x208 == 8
    post(0x8c04)  # out of range
    assert word_status(core) & 0x208 == 0x208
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


    graphics_checks(core, base, word, post)
    post(0xb100)
    assert ctypes.c_uint16.from_address(ram + 24).value & 0x100
    post(0xdb06, 0, 0, 4)
    assert not ctypes.c_uint16.from_address(ram + 24).value & 0x100
    timer_checks(core, ram, post)


def cartridge():
    rom = bytearray(0x800000)
    struct.pack_into(">II", rom, 0, 0xffff00, 0x10100)
    rom[0x100:0x110] = b"SEGA MEGA DRIVE "
    rom[0x180:0x18e] = b"GM T-574120-00"
    rom[0x1f0] = ord("U")
    rom[0x20000:0x20007] = bytes.fromhex("80 04 11 22 33 44 00")
    add_save_directory(rom)
    add_audio_data(rom)
    add_graphics_data(rom)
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
    observe(0x1fe6, 20)
    # BTST #6,$1FE6 / BNE.S until the decoder releases the busy bit.
    program.extend(struct.pack(">HHIH", 0x0839, 6, 0x1fe6, 0x66f6))
    observe(0x1fe4, 8)
    observe(0xc000, 10)
    observe(0xc002, 12)
    observe(0x1fe4, 14)

    # Queue a write during boot. Reusing the parameter page must be safe.
    for address in range(0x1e10, 0x1e2c, 2):
        put(address, 0)
    put(0x1e10, 4)  # WMMM table at $40000
    put(0x1e20, 3)  # SFX bank at $30000
    put(0x1e24, 5)
    put(0x1e28, 6)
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
        assert -32768 <= displacement < 0
        program.extend(struct.pack(">BBh", opcode, 0, displacement))

    observe(0x1fe6, 16)
    observe(0x1200, 18)
    observe(0x1fe4, 24)
    program.extend(struct.pack(">HI", 0x4a79, 0xff0100))  # TST.W request
    branch_back(0x67)  # BEQ.W
    for offset in range(0, 10, 2):
        program.extend(struct.pack(">HII", 0x33f9, 0xff0102 + offset, 0x1e10 + offset))
    # Post the frame tick through port A, as the game does.
    program.extend(struct.pack(">HHI", 0x0c79, 0x9494, 0xff0100))
    program.extend(struct.pack(">HHIIH", 0x660c, 0x33f9, 0xff0100, 0x1fec, 0x600a))
    program.extend(struct.pack(">HII", 0x33f9, 0xff0100, 0x1fea))
    # Capture the busy interval before returning to the polling loop.
    program.extend(struct.pack(">HHIH", 0x0c79, 0x8c01, 0xff0100, 0x661c))
    observe(0x1fe6, 26)
    put(0x1fec, 0x9494)
    observe(0x1800, 28)
    put(0xff0100, 0)
    branch_back(0x60)  # BRA.W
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
        assert ctypes.c_uint16.from_address(ram + 20).value == 0xc000
        command_checks(core, ram)
    finally:
        core.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as root:
        run(Path(root) / "fixture.md")
