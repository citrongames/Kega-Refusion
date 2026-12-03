#!/usr/bin/env python3
"""Check native media decoders prepared by tools/build-core.sh linux."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path, help="Prepared Genesis Plus GX source directory")
    parser.add_argument("--sanitize", action="store_true")
    args = parser.parse_args()
    source = args.source.resolve()
    tests = Path(__file__).resolve().parent
    tremor = source / "core/sound/tremor"
    fixtures = [
        ("chd_flac_tests", [source / "libretro/deps/libchdr/include",
                            source / "libretro/libretro-common/include"],
         [source / "libretro/deps/libchdr/src/libchdr_flac.c"]),
        ("minimp3_index_tests", [source / "core/sound/minimp3"], []),
        ("tremor_floor_tests", [tremor], sorted(p for p in tremor.glob("*.c")
         if p.name not in ("ivorbisfile_example.c", "iseeking_example.c"))),
    ]
    with tempfile.TemporaryDirectory(prefix="kega-media-tests-") as temporary:
        for name, includes, extra_sources in fixtures:
            output = Path(temporary) / name
            command = ["cc", "-O1" if args.sanitize else "-O2", "-g"]
            if args.sanitize:
                # Tremor's inherited fixed-point arithmetic contains shifts and
                # wrapping arithmetic outside UBSan's contract. This fixture
                # checks its memory accesses and unchanged ordinary-order output.
                sanitizer = "address" if name == "tremor_floor_tests" else "address,undefined"
                command += ["-fsanitize=" + sanitizer, "-fno-sanitize-recover=all",
                            "-fno-omit-frame-pointer"]
            command += ["-I" + str(p) for p in includes]
            command += [str(tests / (name + ".c")), *map(str, extra_sources), "-lm", "-o", str(output)]
            subprocess.run(command, check=True)
            subprocess.run([str(output)], check=True)


if __name__ == "__main__":
    main()
