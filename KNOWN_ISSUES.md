# Known issues

A working log of bugs under investigation, kept so another model or session can pick one up where the last left off.
Each entry has the symptom, how to reproduce it, what has been found or ruled out, the current state, and what to do
next. When an issue is fixed and the user has confirmed it in the running game, mark it resolved and point to its
`LOCAL_CHANGES.md` entry.

No ROMs, saves, states or logs go in here; refer to them by where they live on this machine.

## Open

_None._

## Resolved

### R1. The new runner (rh_*, 2026-12-22) playtested on Windows — RESOLVED, confirmed by the owner (2026-12-26)

- **State:** the older PolyForm runner (ESC menu, settings, states, cheats, input) is replaced by the recomp family's
  GPL runner (`runtime/host/*_runner.c` on `rh_runner.c` and the `rh_*` modules), as nesrecomp and taitox2-recomp-fork
  have it. Checked on Linux: Ajax over its refine route gives the older runner's report field for field, and native equals the reference; the window (the vertical game upright), the menu, the browser and rewind drawn under Xvfb; the MinGW compile is clean.
- **Owner's playtest: "good"** (2026-12-26, Windows). How far it went (the 3D stages, saving and loading, the display
  shader) is not recorded.
