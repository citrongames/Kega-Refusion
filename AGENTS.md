# Kega Refusion

- Work in this WSL project. Windows test builds go to `D:\emulation\Sega Mega Drive\emu\KegaRefusion\testbuild`.
- Keep architecture/core synchronization with the lead agent. Independent UI/build tasks may be delegated to Sol at xhigh when requested by the user.
- Keep build outputs, downloaded dependencies and scratch files under ignored `build/` or external caches. Remove obsolete scratch artifacts after work; preserve source, useful incremental builds and user data.
- Never delete or overwrite user ROMs, BIOS files, settings or saves during packaging.
- Publish Windows test builds and Linux archives only at the end of the requested batch, not after each game. Internal incremental builds for focused verification are still allowed.
- Keep the UI compact. Do not present unimplemented features as available.
- One logical libretro session is owned by the emulation thread. Link Cable may own one additional isolated core module and cooperative context; ordinary sessions remain single-instance. Destroy the peer, contexts and paired history on disable/unload/leave. Qt GUI objects live on the GUI thread. Audio device discovery stays on the GUI thread; QAudioSink and its pump timer belong to the dedicated audio thread; bounded PCM ingress is thread-safe, and shutdown joins that thread after stopping the producer.
- Changes to states/input/timing require real-core integration checks. Use generated original ROM fixtures; never commit copyrighted game ROMs.
- For emulator-wide or hardware changes, compare against the preceding core on at least two distinct games from different developers and regions. Record the actual region or refresh rate and tested scenes.
- After context compression continue the last unfinished task from confirmed state, files and verification results. Status questions do not cancel the task.


## In-game OSD borders

- Use a thin gray border for messages that expire on a timer, including quick save/load confirmations, errors and the mouse-capture hint. The slot picker also uses a gray outer border, with turquoise highlighting the selected slot.
- Use a thin turquoise border while a status is active, such as pause, fast-forward, rewind, mute, recording, playback, loading or waiting for a peer. The FPS counters and game timer use this border while displayed.
- Use a thicker turquoise border for achievement cards, including game recognition, unlocks and mastery. An error fetching achievements uses the ordinary gray message.
- Keep controller diagrams and crosshairs free of an enclosing OSD panel.
- The global OSD switch controls emulator indicators, not Lua drawing or script windows. Running scripts own their output; stopping a script removes it. Give bundled script text a readable background.

## Resource discipline

- Loading must acknowledge user actions immediately and keep the UI responsive. Never delay game start, frames or controls for optional network services such as achievements; report readiness/failure asynchronously, once, without a modal interruption.
- Avoid unnecessary disk I/O: compare save data in memory, write only changes, coalesce bursts, and bound write frequency. Keep one previous battery-save backup beside the primary file.
- Keep adjacent backups for automatic quick-slot and battery saves. Explicitly selected output files (including input recordings and named save files) use atomic replacement without creating .bak files.
- Keep queues, caches, decoded media and rewind history bounded. Prefer streaming and reuse existing buffers; do not decode or retain entire media unnecessarily.
- Do not add heavy work, file reads/writes, or avoidable allocations to per-frame/input/audio paths. Poll or recompute only when needed; measure concrete regressions.
- Apply these requirements to existing features as well as new ones. Clean task scratch outputs while preserving useful incremental builds and user data.

## Git workflow

- The maintainer explicitly authorizes committing completed, verified project changes and pushing them directly to `origin/master` in the public GitHub repository `citrongames/Kega-Refusion` without further confirmation. This is the default workflow, including tasks that request a Windows build in `testbuild` without mentioning Git.
- After verification, commit only the task changes, push to `origin/master` and verify the remote commit. Follow any instructions to keep work local or exclude specific files. Keep test builds, ROMs, BIOS files and user data out of Git.
- Publishing a GitHub release still requires separate approval.

## Input recording compatibility
- Preserve the recording compatibility contract across compatible rebuilds/optimizations. Change it deliberately when native state layout or deterministic execution changes; retain old file readers where feasible.
- Core-version mismatch is advisory: show the recorded and current version/build and attempt playback/resume. Do not reject solely because a core binary or compatibility ID differs. Validate file bounds/checksums, game identity and the actual native-state decoder independently.
- Save the actual post-power-reset region frame rate in recording metadata. OSD time derives from recorded frames/rate, not wall-clock time or an assumed 60 Hz; legacy files use the restored core rate.

## Audit completion and evidence
- Keep a per-ROM ledger for collection audits. Inventory, database recognition and startup smoke are distinct from individual mapper/protection analysis.
- Never claim all ROMs or all groups are fully reviewed because representative samples passed. Report exact coverage and remaining entries.
- Continue authorized batch work until every requested unique ROM has evidence-backed disposition and confirmed core defects are resolved, or explain a concrete external blocker without claiming completion.

## Release compatibility

- Publish public releases only on Saturday or Sunday in Asia/Omsk, with separate explicit authorization. Weekday preparation stops at a verified draft.
- Obtain the user's approval of the exact English release notes before finalizing them. Prepare releases as drafts. Notes approval and successful builds do not authorize publication: publish only after a separate explicit user command, even when the draft is fully ready.
- Follow [release versions, assets and update notes](docs/releasing.md) for every release. The CMake project version is the single source; the tag is `vX.Y.Z` and packaged applications must report `X.Y.Z` on both platforms.
- Keep the updater's binary asset contract: `KegaRefusion-X.Y.Z-windows-x86_64.zip` and `KegaRefusion-X.Y.Z-linux-x86_64.tar.gz`, each with a matching `sha256:<64 hex digits>` GitHub asset digest. Include corresponding `KegaRefusion-X.Y.Z-source.tar.gz`, `SHA256SUMS.txt` and `update.json`. Generate the fifth asset with `tools/release-update-metadata.py` from the authenticated draft release ID after the first four uploads; regenerate after body/binary changes and publish only with all five assets. Runtime discovery uses the public latest-release redirect and tagged `update.json`, without REST quota or tokens.
- The updater displays the published release body directly. Write concise, readable Markdown bullets about this version's completed changes; avoid a repeated project overview, long boilerplate or large tables. Record required upgrade actions and material limitations clearly.

## Debugger roadmap

- Follow [the agreed debugger plan](docs/debugger-plan.md) for debugger work; update its phase checklist and evidence as work progresses.
- The plan distinguishes existing diagnostics from future tools. Recording the plan does not authorize implementation; begin a phase when the user requests it.

## Lua scripting roadmap

- Follow [the preserved Lua scripting plan](docs/lua-scripting-plan.md) for scripting work; update its phase checklist and verification evidence as implementation progresses.
- The plan describes future features. Saving it does not authorize implementation; start when requested by the user.

## Sega Pico roadmap

- Follow [the preserved Sega Pico integration plan](docs/sega-pico-plan.md) when Pico work is authorized; update the phase checklist and evidence as implementation progresses.
- Integrate devices into the existing core, not a second PicoDrive session. Keep one standalone zone file per game; never commit page images or ROMs.
- Reuse existing mouse capture and input/tool infrastructure. The keyboard interaction proposal is recorded in the plan and remains a UI design proposal.
- Preserving this plan does not authorize implementation; begin phases when requested by the user.

## TAS editor roadmap

- Follow [the agreed TAS input editor plan](docs/tas-editor-plan.md) when editor work is authorized; update the phase checklist and verification evidence as work progresses.
- Reuse the existing movie input, emulation-thread ownership, state restoration and rewind infrastructure. Bound caches and undo history; do not retain per-frame screenshots or duplicate full histories.
- Preserve future input after edits, invalidate affected state caches, and protect normal battery saves and external side effects during replay.
- Implementation was authorized on 2026-12-03. Continue in the documented phase order; do not advertise unfinished editor UI or seeking. The native soft-reset replay defect was fixed and checked in Phase 1; retain its serialized reset-phase state when extending replay or state formats.

## Gamepad interface roadmap

- Follow [the agreed gamepad interface plan](docs/gamepad-ui-plan.md) when this work is authorized; update the phase checklist and validation evidence.
- The approved design is a shelf for recent games, a list for the full library, and a DuckStation-style in-game menu. Keep the desktop interface and reuse the same session, commands, settings and input services.
- The plan was preserved on 2026-12-06 and implementation was authorized on 2026-12-07. Continue in phase order and record actual coverage. Do not treat the mockups or later library/settings phases as implemented features.


## Android port roadmap

- Follow [the agreed Android ARM64 port plan](docs/android-port-plan.md) when Android work is authorized.
- First target: ARM64 Android with a physical gamepad, landscape display and the existing gamepad interface.
- Keep one shared core and existing emulator services; isolate only platform integration. Do not fork console logic or recreate the gamepad UI.
- The plan was preserved on 2026-12-11. Implementation is not authorized by preserving this plan; wait for a separate user command.
