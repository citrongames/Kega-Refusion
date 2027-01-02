#!/usr/bin/env python3
"""Check CUE transitions and seek units on an unstripped Linux core, without a BIOS.
Run python3 tests/cd_shared_tracks_tests.py build/linux/core/genesis_plus_gx_libretro.so
Requires nm and ffmpeg with libvorbis.
"""
import ctypes as C
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave

from sms_region_tests import Core

# CDD save format. The saved position is a byte offset for PCM or a sample
# number for Vorbis. Access it through the drive instead of assuming C offsets.
STATE = struct.Struct('<IIiiiHHBIhh')


def check(core, folder, kind):
    def func(name, *args):
        return C.CFUNCTYPE(C.c_int, *args)(core.base + core.syms[name])

    mount = func('cdd_load', C.c_char_p, C.c_void_p)
    restore = func('cdd_context_load', C.c_void_p, C.c_char_p)
    save = func('cdd_context_save', C.c_void_p)
    tick = C.CFUNCTYPE(None)(core.base + core.syms['cdd_update'])
    cue = folder / 'disc.cue'
    cue.write_text(f'''FILE "disc.bin" BINARY
 TRACK 01 MODE1/2352
  INDEX 01 00:00:00
FILE "audio.{kind}" {"WAVE" if kind == "wav" else "OGG"}
 TRACK 02 AUDIO
  PREGAP 00:02:00
  INDEX 01 00:00:00
 TRACK 03 AUDIO
  INDEX 00 00:01:00
  INDEX 01 00:02:00
 TRACK 04 AUDIO
  PREGAP 00:01:00
  INDEX 01 00:04:00
''')
    assert mount(os.fsencode(cue), C.create_string_buffer(4096))
    buf = C.create_string_buffer(256)

    def state():
        assert save(buf) == STATE.size
        return STATE.unpack_from(buf)

    def seek(index, lba):
        # The legacy format restores by sector, like an explicit drive seek.
        raw = STATE.pack(0, 0, index, lba, 0, 1024, 1024, 1, 0, 0, 0)
        restore(raw, b'GENPLUS-GX 1.7.5')

    def position(sector):
        return sector * 588 if kind == 'ogg' else 44 + sector * 2352

    for index, start, end, sector in [(1, 900, 975, 0), (2, 1050, 1200, 150), (3, 1275, 1425, 300)]:
        seek(index, start - 1)
        assert state()[8] == position(sector), (kind, index, state())
        seek(index, start + 7)
        expected = state()
        assert expected[8] == position(sector + 7), (kind, index, expected)
        seek(1, 900)
        restore(STATE.pack(*expected), b'GENPLUS-GX 1.7.6')
        assert state() == expected
        seek(index, end - 2)
        tick()
        assert state()[2] == index
        tick()
        assert state()[2] == index + 1
        if index < 3:
            assert state()[8] == position(150 * index)
    print(kind, 'shared tracks, INDEX 00/01, PREGAP, seeks and state restore passed')


def main():
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        (folder / 'disc.bin').write_bytes(bytes(16) + b'SEGADISCSYSTEM  ' + bytes(2352 * 750 - 32))
        with wave.open(str(folder / 'audio.wav'), 'wb') as audio:
            audio.setparams((2, 2, 44100, 0, 'NONE', ''))
            audio.writeframes(bytes(44100 * 4 * 6))
        subprocess.run(['ffmpeg', '-v', 'error', '-i', str(folder / 'audio.wav'),
                        '-c:a', 'libvorbis', str(folder / 'audio.ogg')], check=True)
        rom = bytearray(32768)
        struct.pack_into('>II', rom, 0, 0xffff00, 0x200)
        rom[0x100:0x110] = b'SEGA MEGA DRIVE '
        rom[0x200:0x202] = b'\x60\xfe'
        (folder / 'probe.md').write_bytes(rom)
        core = Core(str(Path(sys.argv[1]).resolve()), bytes(rom), str(folder / 'probe.md'))
        try:
            for kind in ('wav', 'ogg'):
                check(core, folder, kind)
        finally:
            C.CFUNCTYPE(None)(core.base + core.syms['cdd_unload'])()
            core.close()


if __name__ == '__main__':
    main()
