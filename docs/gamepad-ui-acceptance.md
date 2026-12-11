# Gamepad interface acceptance

Completed on 2026-12-11 against the current Release build, without changing the
emulation core, network protocol or state/movie formats. This closes phase 5 of
[the gamepad interface plan](gamepad-ui-plan.md) within the environments below.

## Fixes found during acceptance

- **Pico / Windows native surfaces:** constructing couch panels under the main
  window and then reparenting them through the native video child promoted the
  menu and sibling widgets to separate HWNDs. Those surfaces survived returning
  to an ordinary game. Create couch panels under their video host from birth and
  let QScrollArea perform the single required reparent. Desktop Pico dialogs
  remain independent windows. The acceptance test now rejects a native menu
  surface after every system change and fullscreen/monitor transition.
- Added missing English translations for the Settings action with an ellipsis
  and the Zoom accessibility label; retained Russian counterparts.
- Corrected test assumptions, not product behavior: screenshot assertions now
  use logical coordinates at high DPI; explicit-size fixtures restore their size
  after the window manager constrains initial placement. Controller capture uses
  the test-owned virtual device even if a physical Xbox controller is connected.
  Windows QFile::link fixtures use actual .lnk shortcuts instead of mislabeled
  shortcut payloads. Network implementation was not changed.

## Coverage and results

| Area | Checked | Result |
| --- | --- | --- |
| First launch and navigation | Empty library, launch with real SDL polling, menu ownership, held/released inputs, keyboard/controller/mouse switching, settings and binding capture, Back/cancel, exit confirmation | Passed |
| Controllers | Multiple virtual SDL devices, owner disconnect/reconnect, drift and capture, alternate bindings, command conflicts, background-input preference, modal gates and queued navigation cancellation | Passed; physical controller ergonomics not claimed |
| Layout and presentation | 640×480, 1280×720, 1280×800, 1920×1080, 3840×2160 logical layouts; light/dark palettes, cascades, clipping, scroll indicators, backdrop and native hit testing | Passed |
| Windows | Native Qt Windows at 100%, 150%, 200% scale; fullscreen and transfers between two 1920×1080 monitors; Pico desktop/couch transitions; no separate native menu surface | Passed |
| Linux | Qt X11 at 100%, 150%, 200%; offscreen regressions; WSLg Wayland system/fullscreen/resource run | Passed with Wayland qualification below |
| System changes | MD, SMS, GG, SG-1000, 32X, CD, CD+32X, Firecore, Pico, Copera, MegaLD; generated MD → Pico → MD sequence | Passed; correct input profile, available device actions, picture, pause, save/load and resume |
| Network | Separate host/client processes, couch create/join/lobby, roles, permissions, transfers and rejection/cancel cases, bans, teardown, Game Gear Link Cable | Passed |
| Existing game features | State loading, rewind/audio/frame step/reset, input recordings/replay, video recording, achievements loading/failure/rollback and Lua panel/session/timeline/automation integrations | Passed |
| Library and unavailable data | Large lists, scans/cancel, duplicate/missing files and artwork, local hash-based metadata, reusable forms, offline/error flows | Passed |
| Lifetime and hidden UI | Repeated submenu/page transitions, Pico device/tab/desktop changes, widget/object counts, process memory, hidden-menu paint events | Passed; measurements below |

The first broad Linux pass completed **38 tests**. After the changes, all six
changed-path checks passed again: `gamepad_ui_tests`, `pico_workspace`,
`couch_pad_routing`, `couch_acceptance`, `net_file_tests`, `localization_tests`.
Lua session, timeline and automation integration executables also passed.
Native Windows runs covered input, bindings, library/workflows, translations,
file transfer, network/Link/moderation, Pico workspace, routing and acceptance.

### Retail media ledger

Both Windows and Linux checked the following media in place. These are startup,
UI transition and state/resume checks, **not full-game compatibility audits**.
No ROM, disc, page artwork, BIOS or save from the user was modified or copied.
Writable state and configuration fixtures used temporary test directories.

| Media | Actual rate | System |
| --- | ---: | --- |
| Sonic The Hedgehog (USA, Europe) | 59.923 Hz | Mega Drive |
| Sonic & Tails (Japan) demo | 59.923 Hz | Game Gear |
| Sonic The Hedgehog (USA, Europe) | 59.923 Hz | Master System |
| Bank Panic (Japan) | 59.923 Hz | SG-1000 |
| Mortal Kombat II (Japan, USA) | 59.923 Hz | 32X |
| Sonic CD (Europe) | 49.701 Hz | Sega CD |
| Corpse Killer (USA) | 59.923 Hz | Sega CD + 32X |
| Wall Breaking | 59.923 Hz | Firecore |
| Ashita no Nadja (Japan) | 59.923 Hz | Pico |
| Do Re Mi Fa Densetsu (Japan) | 59.923 Hz | Copera |
| Beautiful Illusion Collection — Minayo Watanabe (Japan) | 59.923 Hz | MegaLD |
| Mega Bomberman (Europe) | 49.701 Hz | Mega Drive |

### Performance and memory

Measurements use an original generated MD fixture, three alternating samples per
mode, a warm-up and 1-second sampling windows. Fast-forward is configured to 32×,
so these figures compare interface overhead, not maximum core throughput.

| Median emulated frames/second | Desktop | Couch, menu hidden |
| --- | ---: | ---: |
| Windows, normal speed | 59.94 | 60.00 |
| Windows, 32× | 1925.00 | 1904.00 |
| Linux X11, normal speed | 60.52 | 60.58 |
| Linux X11, 32× | 1905.09 | 1907.19 |

The approximately 1.1% Windows fast-forward difference is small relative to the
sample spread (1892–1940 fps in couch mode); these short runs do not establish
zero overhead. Hidden menu/library paint counts were **zero in every sample**.
No new per-frame work, polling timer, thread or disk logging was added.

600 submenu open/paint/navigate/back cycles kept widget/object counts fixed:
284/638 on Windows and 286/640 on Linux. Between cycles 200 and 600, Windows private
bytes decreased by about 14.2 MiB; Linux X11 and WSLg RSS grew by 16 KiB. These
are whole-process deltas after warm-up, not the memory footprint of the menu.
Pico's separate 300-tab test and desktop/couch transitions also retained a fixed
number of widgets. Windows 200% menu root/page rendering measured 7.23/8.15 ms;
64 aspect-menu openings caused no focus or native-surface changes.

Existing library checks: 50,000 cached entries loaded in 1.75 s on Windows;
1,200-file scanning continued processing GUI heartbeats. Rendering the library
navigation measured 5.81 ms/step. Workflows exercised 4,096 cheat rows and repeated
form teardown. These measurements describe this test machine, not minimum specs.

## Environment limits

- 1280×800 was tested as a layout. No physical Steam Deck, Steam Input session or
  physical 4K monitor was tested. High-DPI runs use Qt's scale override; transfers
  between monitors of different actual DPI still need hardware observation.
- Controller events came from SDL virtual devices through the normal poll timer.
  A physical Xbox controller was present during the final Windows checks, but
  automatic tests did not press its buttons or validate Bluetooth behavior.
- WSLg does not reliably maintain activation for synthetic test input. Its
  Wayland run passed with the existing **background gamepad** option explicitly
  enabled. Foreground-only routing passed on Windows and X11. This is not a
  complete native Wayland desktop/Steam Deck focus certification.
- Surface/focus events, rendered images and native Windows hit tests were checked.
  They cannot prove the absence of every physical-display flash; retain the
  user's visual acceptance on their hardware.
- No live achievement account, public matchmaking service or real internet outage
  was required; failures and unavailable services were exercised by fixtures.

## Reproduction

`tests/GamepadAcceptance.h` adds `debug_menu_tests ROOT CORE --couch-acceptance`
and CTest registers both `couch_acceptance` and `couch_pad_routing`.

Optional acceptance environment variables:

- `KEGA_ACCEPTANCE_MEDIA`: local JSON with `bios` and `games`; each game has `path`,
  numeric `profile` and optional boolean `disc` / `ld`. Media are opened in place.
- `KEGA_ACCEPTANCE_PERFORMANCE=1`: alternating desktop/couch frame and CPU samples.
- `KEGA_ACCEPTANCE_SCREENSHOT`: final screenshot output path.
- `KEGA_ACCEPTANCE_BACKGROUND=1`: explicitly enable the ordinary background-input
  setting for a compositor run; the default test keeps it off.

Detailed local logs and media manifests are retained under ignored
`build/gamepad-acceptance-20261211/`. Retail assets and test outputs are not in Git.

## Installed build

Windows Release installed in the usual `testbuild` directory; existing user data
retained. Packaged/installed executable, core and both language catalogs matched
by SHA-256. Installed executable:
`bc264fb3b866322fb8d0b5b365d8f62708798fbd3afdc015ac9d214d767a37ed`.
The installed application passed a couch fullscreen smoke run and, separately,
the desktop Esc/Alt+Enter smoke run using temporary configuration. The latter
CLI check expects the desktop menubar and is not applicable to couch mode.
No version bump or GitHub release was requested or made.
