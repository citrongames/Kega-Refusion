# rcheevos

Upstream: https://github.com/RetroAchievements/rcheevos
Version: v12.5.0
Commit: 1433173220a7eaede6a9ed7a18e94117be1821e0
License: MIT (LICENSE).
Runtime/API/hash sources; development visualizers omitted.

Local changes (2026-12-03): `rc_client.c` stops touching load state after a
failed session-response allocation, and checks for an aborted/freed load before
reporting late HTTP errors in both game-set and session callbacks. Covered by
`tests/rcheevos_failure_tests.c`.
No achievement definitions, account information or game data are included.
