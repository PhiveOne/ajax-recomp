# FINDINGS — ajax-recomp

Lessons learned while recompiling Ajax. Newest last.

## Hardware / MAME facts that mattered

- Three CPUs, all 6809-family or Z80: main Konami 052001 at 24 MHz / 2 with an internal /4 (3 MHz), sub HD6309E at
  24 MHz / 8 (3 MHz, 6809 emulation mode), Z80 at 3.579545 MHz. Screen `set_raw(6 MHz, 384, 8, 320, 264, 16, 240)`:
  exactly 192 main and sub cycles per line, 50,688 per frame; 59.1856 Hz.
- Every ROM region offset belongs to exactly one CPU address: main fixed 0x8000-0xffff = region 0x8000-0xffff, window
  0x6000-0x7fff = banks 0-3 at region 0x0000-0x7fff and banks 4-11 at 0x10000-0x1ffff; sub fixed 0xa000-0xffff = region
  0x12000+, window 0x8000-0x9fff = banks 0-8. So native steps keyed by region offset need **no guards** (ROM only).
- `screen_device::vblank_begin` runs the frame update **before** the VBLANK callbacks, so the frame shows the sprite
  buffer copied at the *previous* VBLANK; the K051960 copies RAM to its buffer afterwards. The K052109 latches its
  scroll registers at the **end** of VBLANK (line 16).
- K051960 sprites are drawn front to back through the priority bitmap: a drawn (or masked) sprite pixel sets priority
  31 so later sprites are hidden; a shadow pixel only sets bit 7 (no double shadows) and lets later sprites draw.
- Tilemap priorities OR into the priority bitmap (B=1, A=2, zoom=4); the Ajax sprite callback's masks (0xf0f0 zoom,
  0xcccc A, 0xaaaa B) then hide sprites under the right layers.
- K052109 scroll modes are best drawn forward (tilemap pixel -> screen): standard, row, column and MAME's mixed
  `tile_blitter` mode all reduce to "x scroll per row block, y scroll looked up at (column - xscroll/8)". In rowscroll
  mode the row table is indexed by the *screen* line (`set_scrollx((offs + yscroll) & 0xff, x[offs])`), in mixed mode
  by the tilemap row.
- K051316 `draw_roz` with an identity matrix and wrap off takes MAME's plain-tilemap path, which wraps anyway.
- K007232 and the YM2151 share the Z80's clock: one YM sample per 64 clocks, one K007232 sample per 128, so mixing at
  the YM rate (55,930 Hz) needs no resampler (each PCM sample is held for two YM samples). MAME's `if (!play) break;`
  in the K007232 loop skips the second channel for that sample; kept.
- MAME's shadow palette is `(int)(c * 0.6f)` per component (group contrast 0.6, brightness 0).
- Konami8 inputs and DIPs are active low; unused DIP bits read 1 (factory DSW1 0xff, DSW2 0x5a, DSW3 0xff).

## Recompiler

- One Python opcode table per CPU that emits both the native step bodies and the interpreter switch keeps native and
  reference in step by construction; the first verify run was identical with no fixes.
- Static traversal from the vectors finds only ~30 % of the code (4,193 of ~12.5k main instructions): the game
  dispatches through jump tables. Feeding the interpreted ROM offsets back as roots converges in one or two passes.
- A jump from fixed ROM into a banked window is followed into every bank; junk decodes are harmless because a step only
  runs if the PC really lands on its offset with that bank selected.
- The traversal found no HD6309-only opcode in the sub program, so those are left to the illegal-instruction trap.
- ROL16 V flag: MAME computes it on the truncated value, so it is always clear (matched).
- CMake `file(GLOB)` must use `CONFIGURE_DEPENDS`: refine adds step chunk files after the first configure.
- Native is only ~10 % faster than the interpreters headless (1,385 vs 1,245 frames/s); the C renderer dominates.

## Tooling

- MAME's `-debug -debugger none -debugscript` produced no trace files here; plain runs with `-seconds_to_run N` give a
  snapshot (`snap/ajax/0000.png`) and `-wavwrite` the sound, which is enough to compare.
- State resume test: a headless run with `--save-state` at frame N, then `--load-state` with the *same* script (frames
  are absolute: the state restores the frame counter) matches an uninterrupted run's CPU and RAM hashes.
- The save-state key must not include the native-code analysis: a state holds only board state, identical whether
  the code ran native or interpreted, and keying on the analysis made every refine invalidate the player's states.
  The key is now romset + runtime sources + ymfm revision. A state from an older build that differs only in that key
  can be carried over by rewriting header bytes 8-39 (done once for the user's stage 2 state; the original was kept
  as `ajax_1.state.bak`).
- Save states are the practical way to reach code a random route never gets to (the 3D stages): script frames are
  absolute and a loaded state restores the frame counter, so a route for a state starts at its frame. Static traversal
  plus the power-on route had already found most stage 2 code; moving the ship from the state found ~60 more main
  and ~20 more sub instructions.
- "The controller save always goes to slot 1" was not the save button itself (it already used the menu's State slot)
  but the slot around it: the State slot was not kept between launches (each launch, PortBox's included, started at
  1), and the state browser (Back+RB / F7) always opened on slot 1 and saved to its own cursor. Now the slot is
  `[controller.states] slot` in settings.ini, the browser opens on it, and moving the browser's cursor selects it.
  Host files (`runtime/host`) are not part of the save-state key, so this kept the user's states loadable.

## Menu look (2026-12-20)

- recomp-common's non-tabbed `Menu::Draw` (the one this runner uses: `MenuConfig::tabs` is empty) ignored `SetFont` and
  hardcoded its colours; only the tabbed menu had looks (`menu_look.h`). Restyling it meant a local change to the vendored
  copy (`MenuColors`, `SetColors`, the font used there too). Keep it when taking a newer upstream copy.
- The browser's 8x8 font is 8 px per character against the dot font's 6, so the menu's panel width is now 75 characters
  of whichever font is in use, and wrapping goes by the font's widths (`menu_look::Type::Wrap`). The font is capitals
  only and lacks `[ ] _ \`, which descriptions use (`[rapid_fire]`): `BrowserFont` draws those itself.
- The menu's pixels are 0xAABBGGRR, the browser's panel 0xAARRGGBB: its colours are swapped when copied over.
- A headless render of the menu is easy: link `pause_menu.cpp`, `recomp-common/menu.cpp`, `overlay_draw.c`,
  `local_states.c` with stubs for `pause_menu_host_*`, `ajax_cheats_*`, `local_states_host_*` and
  `ajax_host_state_*`, then `pause_menu_open` / `pause_menu_buttons` / `pause_menu_draw` into a buffer.
