# ajax-recomp — Konami Ajax static recompiler

Turns the MAME romset of **Ajax** (Konami GX770, 1987; set `ajax`) into a native Windows program: the game programs of
its three CPUs are translated ahead of time into C, compiled with MinGW, and run on a C model of the board. It has
drag-and-drop recompiling, an Esc menu, `settings.ini`, DIP switches, cheats, save states and rewind, and builds with
CMake, Ninja, MinGW-w64 GCC and SDL3.

## Screenshots

The title screen, as the port shows it.

<table>
  <tr>
    <td align="center"><a href="docs/Game-Ajax.md"><img src="docs/images/ajax.jpg" width="224" alt="Ajax"></a><br><sub>Ajax</sub></td>
  </tr>
</table>

## Games

| Game | Windows | |
|---|---|---|
| Ajax | ✅ | [page](docs/Game-Ajax.md) |

✅ played on Windows.

## The board

The board: a 3 MHz **Konami 052001** main CPU (6809 derivative), a 3 MHz **HD6309E** sub CPU (6809 mode), a 3.58 MHz
**Z80** sound CPU with a **YM2151** and two **K007232** PCM chips; video from a **K052109** (three scrolling tilemaps), a
**K051960/K051937** sprite pair (zoom, shadows) and a **K051316** rotate/zoom layer; 312x224, ROT90, 59.19 Hz. The model
is adapted from MAME's Ajax driver (`licenses/mame-ajax.md`).

- **How it runs:** the main and sub programs are found by recursive traversal from their vectors and translated one C
  function per instruction from one opcode table (`recompiler/ajaxrecomp/m6x09.py`) that also writes the reference
  interpreters, so the two agree by construction on semantics and cycles. ROM code reached only through computed jumps
  runs on the interpreter until a refine pass reports it; its offsets become traversal roots of the next build. The Z80
  ROM is translated at every byte position. A verify pass checks that the native port and the interpreters give
  identical CPU, RAM, picture and sound over the same scripted route.

## Requirements (Windows)

- **Python 3.12+** on PATH.
- **MinGW-w64 GCC** (e.g. WinLibs UCRT), **Ninja** and **CMake 3.20+**, all on PATH.
- **SDL3 3.4.20 for MinGW** at `.local/sdl3` (a shared build: `bin/SDL3.dll`, `lib/libSDL3.dll.a`,
  `lib/cmake/SDL3`), or set `AJAX_SDL3_ROOT`. Build it from the `SDL3-3.4.20.tar.gz` source with
  `cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF`, then
  `cmake --install <build> --prefix .local/sdl3`.
- **git** — the first run fetches the pinned geolith-libretro (Z80 core, miniz) and ymfm into `external/`;
  `python -m ajaxrecomp deps` does it on its own.

## Recompiling

**Drag and drop:** drag `ajax.zip` onto `dragdrop/Recompile Ajax ROM.bat`. The port appears in `.local/ports/Ajax/`;
double-click its `Play.bat`.

**Command line** (from `recompiler/`):

```powershell
python -m ajaxrecomp recompile ..\ajax.zip
python -m ajaxrecomp identify ..\ajax.zip
python ..\dragdrop\boot_test.py ..\.local\ports\Ajax
```

**After editing `runtime\`** (board model, CPU run loops or the host), `UPDATE_RUNNERS.bat` recompiles every built port in
`.local\ports` incrementally, without regenerating its code (close the game first: a running port cannot be replaced;
`UPDATE_RUNNERS.bat nopause` for scripts). A change to `recompiler\` needs a recompile instead.

Options: `--title`, `--out`, `--passes N` (refine passes, default 3), `--frames N` (frames per refine run, default
7200), `--no-verify`, `--state FILE` (a save state such as `states/ajax_1.state` to refine and verify from as well, e.g.
in a 3D stage the power-on route never reaches; kept with the port for later recompiles, repeatable). Recompiling again reuses the build folder and what earlier passes learned (`observations.json`).

## Playing

| | Player 1 | Player 2 | Controller |
|---|---|---|---|
| Move | Arrow keys | Keypad 8/2/4/6 | D-pad, left stick |
| Buttons 1-3 (shot, missile, super weapon) | S, D, F | Keypad 7, 9, 1 | A, B, X |
| Start | Enter | Keypad Enter | Start |
| Coin | 5 | 6 | Back |

**State slot:** *System > State slot* (1-9) is the slot that *Save state* / *Load state*, their bindable keys and the
controller's save and load buttons (LB, hold RB) use. The state browser (F7, Back+RB) opens on it, and moving its
cursor selects that slot. It is kept in `settings.ini` (`[controller.states] slot`). Shift+F1..F9 / hold F1..F9 still
save and load their own numbered slot.

### Hotkeys

| Key | What it does |
|---|---|
| Esc | Opens the menu |
| Shift+F1..F9 | Saves a state to that slot |
| Hold F1..F9 | Loads the state from that slot (slots 7 and 8: hold Ctrl+F7 / Ctrl+F8) |
| F7 | State browser |
| F8 | Rewind (off until it is switched on in the States page) |
| F10 | Performance overlay ([what it shows](docs/OVERLAY.md)); Ctrl+arrows move it to another corner |
| F11 | Fullscreen |
| F12 | Saves the picture as the port's title screen |

### The Esc menu

- **Display:** includes *Rotate*, which turns the picture, the menus and the messages together for a monitor on its side.
- **Graphics:** the shader and its settings (see below).
- **Audio**, **States**, **Cheats** and **Controls**.
- **Game options:** the DIP switches: three banks: coinage, lives, cabinet, bonus life, difficulty, demo sounds, flip screen, upright controls, service mode
  and 3D-stage controls, with MAME's names. Most are read at power-on, so use *Reset game* after changing them.

### Shaders

The shader is off by default (`[video] shader = 0`).

- **Shader:** Off, Sharp, CRT, Smooth, LCD, Monochrome, CRT with mask.
- **Shader settings:** scanlines, mask, grid, vignette, brightness, saturation, softness, persistence.
- It is pcenginerecomp's display shader, `runtime/host/shaders/display.hlsl`.

### Graphics driver

- **Shader off:** the picture goes through SDL3's renderer: Vulkan first, Direct3D 12 next, SDL's own pick last.
- **Shader on:** it goes through SDL's GPU renderer, on a Vulkan or else a Direct3D 12 device. Without either, the picture
  is plain and a notice says so.
- The performance overlay's GPU row shows which one is in use.
- **To try another renderer**, start the port with a switch: `Play.bat --vulkan`, `--d3d` (Direct3D 12), `--d3d11` or
  `--opengl`. It holds for that run only. If that one cannot start, the usual order follows. The shader stays off with
  `--d3d11` and `--opengl`.

### Good to know

- The hotkeys, the menu and the frame pacing are in the runner: `runtime/host/ajax_runner.c` on the `rh_*` modules beside it.

### Files beside the game

In `.local/ports/Ajax/b/Release/`: `AjaxPort.exe`, `board.pack` (your romset's regions),
`SDL3.dll`; once played, `settings.ini` (`[dips]` holds DSW1-DSW3), `cheats/ajax.cht` and `ajax.custom.cht` (RAM codes on
the main CPU's bus, `AAAA:VV` for $2000-$5FFF; ROM patches are refused because the ROM runs as native code), `states/`.

## Layout

```text
recompiler/ajaxrecomp/   romset reader, 6809-family opcode tables + interpreter writer (m6x09.py), traversal and
                         step generator (codegen.py), Z80 AOT, build and refine/verify pipeline
runtime/                 the board model (ajax_machine.c), CPU run loops (kon_run.c, h63_run.c), 6809/Konami/6309
                         helpers, YM2151 bridge (ajax_ym.cpp)
runtime/host/            SDL3 runner, ESC menu, settings.ini, cheats, input map, states and rewind
dragdrop/                Recompile Ajax ROM.bat, ajax_dragdrop.py, frontend.py, boot_test.py
tools/update_runners.py  UPDATE_RUNNERS.bat: the port built again on the current runner
docs/                    a page for each game, OVERLAY.md (the performance overlay)
licenses/, THIRD-PARTY-LICENSES.md
PROGRESS.md              current state and next steps
FINDINGS.md              lessons learned
```

## License

GPL-3.0 as a whole (`LICENSE`). See `THIRD-PARTY-LICENSES.md` for its parts: MIT, BSD-3-Clause (MAME, ymfm), GPL-3.0 (the runner, the shared menu and
the drag-and-drop front end). No ROMs are included or downloaded; a built port contains
your romset, is for your own use and must not be handed on.
