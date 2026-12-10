# 32X framebuffer to Mega Drive VDP DMA

Investigation: 2026-12-10. Baseline: `f32d87e`.

## Defect and scope

Both supplied Altered Beast ports rendered their 32X sprites while the Mega Drive
planes were missing. The upstream port sends tile patterns, name tables and palette
data from the CPU-side 32X framebuffer at `$840000-$85FFFF` directly to the MD VDP
using 68000-bus DMA. GPX classified this source as its internal address area and
unconditionally fetched MD work RAM instead.

The 32X bridge now exposes the existing selected framebuffer to VDP DMA while ADEN
is enabled, including the `$860000-$87FFFF` overwrite alias. The source retains its
128 KiB wrap. Other internal DMA addresses and detached/ADEN-disabled operation keep
the original MD decoding. This is hardware address decoding, with no game identity,
header, checksum, ROM patch or filename exception. It applies to cartridge and CD
32X attachments through their shared VDP/bridge path.

The bridge synchronizes at the transfer timestamp, rather than the future 68000
clock that GPX has already advanced to the DMA completion time. It returns a borrowed
pointer to existing memory. There are no new allocations, serialized fields, disk
writes, per-frame copies or per-word SH-2 synchronizations. Existing DMA timings and
VDP destination writes are reused.

## References and reproduction

- Port source: [mholzinger/sega16-2-32x](https://github.com/mholzinger/sega16-2-32x),
  `cba8b38a83669117c1a776e1b26170b2b836f8db`; see `md_src/md_slim.inc`,
  `md_src/md_consume.inc`, and `md_src/md_palette.inc`.
- ares local reference `30bb7007660d86b42e0f2122ca487a6c3363ec21`: the exact Bare
  ROM shows complete backgrounds at frames 600, 1200 and 1800. This is the locally
  available ares fork, not a claim about latest upstream.
- PicoDrive `1890c2932234c9d30f4cd3851d02228baae8f09e`: same ROM and snapshots
  show complete backgrounds. Its DMA source uses the mapped memory, including 32X
  framebuffer mappings (`pico/videoport.c`, `pico/32x/memory.c`).

ROMs were read in place and not modified or committed:

| Variant | Bytes | SHA-256 |
| --- | ---: | --- |
| Bare | 4194304 | `ee853ab1f3b30d7b8ec2d83398ef29b5b2f3f787130c57b0aef8413f74b89816` |
| Launcher | 5767168 | `d6dd6f1b5233b18600771920e0888326bf8ae11eb54e0cac0d5eeccb60e71b4e` |

## Focused validation

`tests/sega32x_vdp_framebuffer_dma_tests.py` generates an original 68000 ROM and
runs it through the real core. NTSC and PAL each cover attached and detached 32X,
first/second framebuffer halves, overwrite alias, 128 KiB source wrap, bank changes,
ADEN disable/re-enable, other high-address RAM mirrors and ordinary work RAM.
Save/restore replay repeats the guest transfers and compares the complete state.
The preceding core fails the framebuffer cases with work-RAM values instead; the
fixed core passes all four configurations. The fixture contains no commercial ROM
or BIOS data.

Both Altered Beast variants were run for 2400 frames with real 32X BIOS files.
Backgrounds are visible in captured gameplay/attract scenes. Audio matches the
preceding core byte for byte. State restoration and rewind produce identical future
video/audio; a corrupted 32X state extension is rejected without changing state.

Scratch evidence (ignored): `build/altered-beast/`, including reference screenshots,
before/after game captures, fixture results and regression logs.

## Regression and throughput

Before/after runs used the same frame counts, scripted input or initial state, and
BIOS directory. All eight games matched PCM, final video and every saved 600-frame
checkpoint byte for byte. Save/load and rewind future audio/video checks passed.
32X runs also rejected the intentionally damaged extension without state mutation.
The latter extension check is not applicable to plain MD.

| Scene | Before, emulated FPS | After, emulated FPS |
| --- | ---: | ---: |
| Starfrag — NTSC-U, gameplay | 168.6 | 166.7 |
| Doom — NTSC-U, gameplay | 381.5 | 381.5 |
| Darxide — PAL, gameplay | 136.4 | 133.7 |
| After Burner — NTSC-U, carrier/gameplay | 181.9 | 181.3 |
| Mortal Kombat II — NTSC-U, fight | 162.9 | 160.9 |
| WWF Raw — NTSC-U, fight | 395.6 | 401.6 |
| Night Trap — CD+32X NTSC-U, saved FMV scene | 842.3 | 899.9 |
| Sonic the Hedgehog — MD NTSC-U, first stage | 1534.3 | 1721.9 |

These are single unthrottled probe comparisons, not physical game FPS or UI pacing
measurements. Small host/timing variation is visible; no material slowdown was found
in these runs. Darxide ran at 49.70146 Hz; the NTSC cases at 59.92274 Hz. The change
does not retime the console. Altered Beast Bare remained around 194–196 emulated FPS
and Launcher around 210 on the Linux probe while gaining the missing backgrounds.

Existing original HINT/framebuffer-ownership and SH-2 cache/state fixtures also passed.

## Windows delivery

The native Windows core probe also completed 2400 frames for each supplied variant,
including save/load and rewind. Its final pixels, full PCM and state-replay future
hashes match the Linux run. The two Windows screenshots show the restored MD planes.
Windows throughput was approximately 200 FPS (Bare) and 204 FPS (Launcher).
The final application/core package is installed in the existing `testbuild`; no
release or version bump is part of this fix.
