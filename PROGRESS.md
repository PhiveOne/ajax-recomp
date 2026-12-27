# PROGRESS — ajax-recomp

Static recompilation of `ajax.zip` (MAME set `ajax`, Konami GX770), structured after `C:\agent\toaplanrecomp`.
Last updated 2026-12-20 (ESC menu in the state browser's look).

## Current state

| Area | State |
|---|---|
| Romset reader (`romset.py`) | Done. 44 ROMs matched by CRC + SHA-1, regions assembled (ROM_LOAD / ROM_LOAD32_BYTE). |
| CPU semantics (`m6x09.py`, `runtime/*_ops.h`) | Done for every opcode the game uses: full Konami 052001 map; 6809 set of the HD6309E. 6309-only opcodes are left to the illegal trap (the sub program never reaches one). |
| Native code (`codegen.py`) | Done. Main 12,581+ and sub 2,260+ instructions translated after refine (traversal 4,193 / 965 plus refine roots from the power-on route and a stage 2 save state); Z80 32,765 byte positions. |
| Board model (`ajax_machine.c`) | Done: maps, banks, latches, interrupts (K051960 IRQ, K052109 IRQ, sub FIRQ hold, Z80 IRQ hold), 264-line scheduling, K052109 (all four scroll modes, ROM readback), K051960 (zoom, shadows, priority masks, ROM readback, busy flag), K051316 (roz, wrap, flips), palette + shadows, 2x K007232, YM2151, MAME's speaker mix. |
| Host (`runtime/host`) | Adapted: 312x224 ROT90, 59.186 Hz, active-low ports, three DIP banks, stereo audio, main-CPU RAM cheats, states, rewind. The State slot is kept in settings.ini and the state browser opens on it and selects it (tested in a window with a bound save key; the controller button uses the same slot but was not pressed in the test). |
| Pipeline | Builds, refines (converges in 2 passes on a 20,000-frame route) and verifies. `--state FILE` adds refine and verify runs from save states (kept in `refine/states/` for later recompiles). |
| Verification | Native vs `--reference`: identical CPU/RAM/picture/sound hashes over 3,600 frames, 0 interpreted instructions. Frame 1184 (20 s attract) is pixel-identical to MAME's snapshot. Attract audio RMS per second within a few % of MAME's `-wavwrite`. Save-state resume is bit-exact. From the user's stage 2 (3D) save state: native and interpreted identical over 3,600 frames, 0 interpreted instructions; frames look right (zoomed sprites, K051316 clouds) but have not been compared with MAME. |
| Speed | ~1,385 frames/s headless native (23x real time); the renderer dominates. |

## Display shader and its menu entries (23 Dec 2026, owner: "Ajax is missing the shader entries in the menus")

pcenginerecomp's display shader, as nmk-recomp and twincobra-recomp have it: `rh_runner.c`, `rh_menu.*`, `rh_config.*`
are now byte-identical to theirs (ajax's were identical to their pre-shader copies), with `rh_display_shader.h` (the
shader's SPIR-V + DXIL), `runtime/host/shaders/display.hlsl`, `tools/build_display_shader.py` and
`licenses/pcenginerecomp-MIT.md`. Graphics > *Shader* (Off, Sharp, CRT, Smooth, LCD, Mono, CRT mask) and the *Shader
settings* page (Scanlines, Mask, Grid, Vignette, Brightness, Saturation, Softness, Persistence), pcengine's keys and
defaults, shader off. With a shader on: an SDL_GPU device (Vulkan, then Direct3D 12) under SDL_CreateGPURenderer, the
shader bound around the game frame; switching makes the renderer and every runner texture again. No build change (the
data is a header). Checked on Linux (SDL 3.4.20, lavapipe Vulkan): the shader comes up on Vulkan, switching from the menu
keeps menu and game, the Shader settings page draws, scanlines at 100 % show on the game; the port cross-builds with
MinGW. Owner playtested the port: "good" (26 Dec 2026; the shader itself was not mentioned).

## The family's GPL runner replaces the PolyForm one (22 Dec 2026)

`runtime/host/ajax_runner.c` on the recomp family's `rh_*` modules (copied from taitox2-recomp-fork, shared with the other
C:\agent ports) replaces `ajax_main.c`, `pause_menu.*`, `app_config.*`, `cheats.*`, `input_map.*`, `overlay_draw.*`,
`load_hold.*`, `local_states.*` and `browser_look.h`. The command line (with `--dump-ram`, `--wav`, `--wav-chip`) and the
JSON report are unchanged: the refine route gives the older runner's report field for field. settings.ini, states and
cheat files are read as they were. `UPDATE_RUNNERS.bat` (rewrites CMakeLists.txt and rebuilds), then
`REMOVE_POLYFORM_FILES.bat`. Owner playtested the port: "good" (26 Dec 2026, KNOWN_ISSUES R1).

## Mouse in the save state browser and rewind (19 Dec 2026)

The F7 save state browser and F8 rewind take the mouse, as stv-recomp's do (`local_states.c`/`.h`, the runner's state modal, `overlay_draw.c`):
- Browser: hovering a slot selects it (as rows in the ESC menu); each slot has LOAD (dim when empty) and SAVE buttons, a
  click on the picture loads too; the wheel steps through the slots; BACK (top right) or a right click closes.
- Rewind: the wheel steps older (up) / newer (down); a click picks a picture, a click on the picked one restores it; a
  right click cancels.
- The window point is mapped to the panel through the renderer's output size (high DPI).
- The overlay font draws '|' (it drew '?').

Checked in a window on a scratch copy of the port: hover, SAVE, wheel, right click, load, BACK, rewind. Port rebuilt.

## ESC menu in the state browser's look (20 Dec 2026)

The pause menu (`pause_menu.cpp`, non-tabbed `recomp::Menu`) now draws like the F7 save state browser
(`local_states.c`): the browser's 8x8 capitals font from `overlay_draw.c` (in a `recomp::MenuFont`, `BrowserFont`, in
`runtime/host/browser_look.h`, with
`[ ] _ \` and Latin-1 accented letters added as their plain capitals) and its colours: navy panel 0x101A31, orange top
strip 0xB66937, gold 0xF6C66B heading, values that are on and the chosen row's title, white 0xF2F1EA text, the chosen row
filled 0x3E5A88 with a gold outline, outlines and dividers 0x556481, dim 0x6F7C96. This needed a local change to the
vendored `runtime/host/recomp-common` (see its README): `Menu::SetColors` / `MenuColors`, and the non-tabbed `Menu::Draw`
honouring `SetFont`. Defaults are upstream's, so the change is inert without the two calls.

Then carried to every sibling runner (CPS-1/2/3, Neo Geo, NES, SNES, ST-V, Twin Cobra the same way; PC Engine colours only,
as its browser draws in the menu's dot font; Genesis's own C menu recoloured). Boot test passes; the port's last link
waited for a running AjaxPort.exe. Checked as an offline render of the real menu code (a scratch harness with stubbed host
settings, beside the browser's own panel), not yet in a window of the running game.

## New drag-and-drop front end, GPL (26 Dec 2026)

`dragdrop/` was written new (GPL-3.0-or-later) in place of the older PolyForm one: `frontend.py`, the same file in every
sibling project, a short `ajax_dragdrop.py` and `boot_test.py` on it, and the `.bat`. It is used as before. `RECOMP_NOPAUSE=1`
skips the key press at the end. Checked with a real romset, bad files and a folder.
The licence notes say so. No PolyForm code is left in the current files, so the project is GPL-3.0 as a whole.

## Next steps

1. ~~**User play-test**~~ done 26 Dec 2026, "good" (which stages is not recorded): the port (`.local/ports/Ajax/Play.bat`): controls, DIPs, sound balance, the 3D stages.
2. **Later stages:** random play from the stage 2 state dies within stage 2. A save state from each later stage,
   passed with `--state`, would let refine translate their code too (uncovered code still runs correctly, on the
   interpreter).
3. Compare gameplay and a 3D stage against MAME beyond the attract mode (needs the same inputs in both: a `--record`
   option in the port and a conversion to MAME's `.inp` playback).
4. Flip-screen (DSW3) rendering is implemented from MAME's rules but untested.
5. Optional: a host low-pass like toaplanrecomp's, fitted to MAME's output for this board.
6. Optional: `tools/synthetic_build.py`, PortBox entry, like the sibling projects. (`rebuild.bat` is done.)
