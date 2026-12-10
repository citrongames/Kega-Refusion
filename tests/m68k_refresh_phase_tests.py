#!/usr/bin/env python3
"""Original 68000 ROM: periodic external-bus refresh, frame boundaries and state replay."""
import argparse
import ctypes as C
import json
from pathlib import Path
import struct
import tempfile
from sms_region_tests import Core

class Record(C.Structure):
    _fields_ = [("mclk", C.c_int64), ("ticks", C.c_int64)] + [
        (key, C.c_uint32) for key in ("cpu", "kind", "device", "address", "value", "aux", "flags")
    ] + [("bytes", C.c_ubyte * 16), ("valid", C.c_ubyte), ("width", C.c_ubyte), ("reserved", C.c_uint16)]


def fixture():
    rom = bytearray(0x10000)
    struct.pack_into(">II", rom, 0, 0xFFFFF0, 0x200)
    rom[0x100:0x110] = b"SEGA MEGA DRIVE "
    struct.pack_into(">IIII", rom, 0x1A0, 0, len(rom)-1, 0xFF0000, 0xFFFFFF)
    rom[0x1F0] = ord("U")
    # Mask interrupts. Vary instruction lengths without any VDP/sound traffic.
    words = [0x46FC, 0x2700] + [0x4E71] * 255 + [0x6000, (-512) & 0xFFFF]
    struct.pack_into(">" + "H" * len(words), rom, 0x200, *words)
    return bytes(rom)


def run(path, region):
    temporary = tempfile.TemporaryDirectory(prefix="kega-refresh-")
    rom = Path(temporary.name) / "refresh-fixture.md"
    rom.write_bytes(fixture())
    core = Core(str(path), rom.read_bytes(), str(rom), {
        "genesis_plus_gx_region_detect": region, "genesis_plus_gx_add_on": "none",
        "genesis_plus_gx_32x_add_on": "disconnected"})
    clocks_per_frame = (313 if region == "pal" else 262) * 3420
    rows = []
    frame = 0
    @C.CFUNCTYPE(None, C.c_void_p, C.POINTER(Record))
    def capture(_, pointer):
        event = pointer.contents
        if event.kind == 1:
            rows.append((frame * clocks_per_frame + event.mclk, event.address, event.value))
    bind = core.lib.retro_kegarefusion_trace_bind_v1
    bind.argtypes = [C.c_uint, C.c_uint32, C.c_uint32, type(capture), C.c_void_p]
    bind.restype = C.c_bool
    assert bind(1, 1, 1, capture, None)
    try:
        for frame in range(3): core.frame()
        # The refresh oscillator is aligned by reset and is not restarted at
        # the first instruction which observes an expired period.
        deadline = (rows[0][0] // 896 + 1) * 896
        stalls = 0
        errors = []
        durations = {0x46FC: 112, 0x4E71: 28, 0x6000: 70}
        for previous, current in zip(rows, rows[1:]):
            clock, pc, opcode = previous
            delay = 0
            if clock >= deadline:
                delay = 14
                stalls += 1
                while deadline <= clock: deadline += 896
            expected = durations[opcode] + delay
            if current[0] - clock != expected and len(errors) < 8:
                errors.append({"pc": hex(pc), "clock": clock,
                               "actual": current[0]-clock, "expected": expected})
        assert not errors, errors
        assert stalls > 2000
        # Stop collecting before comparing serialized execution. Trace storage
        # is host-owned and does not become part of the native state.
        assert bind(1, 0, 0, type(capture)(), None)
        state = core.save()
        for _ in range(2): core.frame()
        future = core.save()
        assert core.restore(state)
        for _ in range(2): core.frame()
        assert core.save() == future, "Refresh phase was not restored"
        return {"region": region, "instructions": len(rows), "stalls": stalls,
                "frame_boundaries": 2, "state_replay": True, "pass": True}
    finally:
        core.close()
        temporary.cleanup()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    result = {"pass": True, "cases": [run(args.core.resolve(), region) for region in ("ntsc-u", "pal")]}
    if args.output: args.output.write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result))

if __name__ == "__main__": main()
