# CLAUDE.md — ajax-recomp

Static recompiler for Konami's Ajax (MAME set `ajax`), structured after `C:\agent\toaplanrecomp`.

## What this repo is

- `recompiler/ajaxrecomp/` — Python. `romset.py` reads `ajax.zip` (CRC + SHA-1), assembles MAME's regions and holds the
  input/DIP tables; `m6x09.py` is the single opcode table of the Konami 052001 and HD6309E (6809 mode): it decodes
  instructions for traversal, emits each native step's C body, and writes the reference interpreters, all sharing
  `runtime/m6x09_ops.h` / `konami_ops.h` / `hd6309_ops.h`; `codegen.py` traverses from the vectors (plus refine roots) and
  writes the steps keyed by ROM region offset, and the Z80 steps (`z80_aot.py`, every byte position); `build.py` writes
  `ajax_game.h`, `board.pack`, CMake; `pipeline.py` builds, refines and verifies.
- `runtime/` — the board in C: `ajax_machine.c` (maps, banks, interrupts, scanline scheduling, K052109/K051960/K051316
  renderer, K007232, mixing, hashes, states), `kon_run.c`/`h63_run.c` (+ `ajax_cpu_run.inc`: interrupt checks, native
  lookup, interpreter fallback and its observation), `ajax_ym.cpp` (ymfm YM2151).
- `runtime/host/` — the SDL3 runner (GPL-3.0-or-later, 2026-12-22): `ajax_runner.c` (the board's side of the window
  and the headless/report options), `ajax_host.c` (the board host: pads, DIP switches, rotation, sound, states), and the recomp family's modules: `rh_runner.c`
  (window, loop, pacing, hotkeys, Display > Rotate), `rh_menu.cpp` (Esc menu on `recomp-common/`), `rh_config.c`
  (settings.ini), `rh_states.c` (slots, F7 browser, F8 rewind), `rh_cheats.c`, `rh_input_sdl2.c`, `rh_vulkan.c` (no frame queue on Vulkan with vsync), `rh_ui.cpp`,
  `rh_headless.c`, plus `perf_overlay.cpp` and `audio_out.c`. The `rh_*` files are copies of taitox2-recomp-fork's
  `runtime/src/host/` (the master): change them there and copy them here. No PolyForm code in the runner (the owner's
  rule, 2026-12-22): never copy from segagenesisrecomp-fork's or another port's old runner modules.
- `.local/` — ignored: `sdl3` (the SDL3 MinGW prefix) and `ports/Ajax/`. `external/` — pinned geolith-libretro and ymfm, never edited.

## Loop

```sh
cd recompiler && python -m ajaxrecomp recompile ../ajax.zip     # build + refine + verify
python dragdrop/boot_test.py .local/ports/Ajax                   # headless boot check
rebuild.bat                                                      # incremental rebuild of every port after a runtime/ edit
```

Reference pictures/sound come from MAME: `C:\agent\mame\mame.exe ajax -rompath C:\agent\ajax-recomp -video none
-seconds_to_run N [-wavwrite F]` writes `snap/ajax/0000.png` at N s; compare with the port's
`--headless --frames N*59.1856 --capture DIR --capture-every K` / `--wav F`. Keep such scratch output outside the repo.

## Hard rules

- **Never edit generated C** (`.local/ports/Ajax/src`); fix `recompiler/ajaxrecomp/` or `runtime/` and regenerate.
- **Never edit `external/`.**
- Native output must equal the interpreters' (`--reference`, the verify step) before a change is called correct.
- Keep PROGRESS.md (current state, next steps) and FINDINGS.md (lessons learned) up to date.
- **User verifies end-to-end.** Don't claim "fixed" without their confirmation of the running game.
- **Never commit without explicit user instruction.**
- **No ROMs, dumps, saves, states or logs in the repository.** `ajax.zip` and `board.pack` are personal. So is a
  built port: never hand one on. The project is GPL-3.0 as a whole; no PolyForm code comes in. Keep `LICENSE`, `licenses/` and `THIRD-PARTY-LICENSES.md`.
