# MAME: Ajax driver and Konami chip devices

The Ajax board model (`runtime/ajax_machine.c`, `runtime/ajax_machine.h`) adapts to C the board logic of MAME's Ajax
driver and of the Konami chips it uses: the three CPUs' memory maps, banking and latches, input ports and DIP switches,
the interrupt wiring, the K052109 tilemaps (scroll modes and ROM readback), the K051960/K051937 sprites (zoom, shadows,
priority masks), the K051316 rotate/zoom layer, the layer priorities and palette, and the K007232 PCM chips with the
board's volume and panning. The 6809-family instruction semantics and cycle counts in
`recompiler/ajaxrecomp/m6x09.py` and `runtime/m6x09_ops.h`, `konami_ops.h`, `hd6309_ops.h` follow MAME's m6809,
konami and hd6309 cores. The ROM, input and DIP tables in `recompiler/ajaxrecomp/romset.py` come from the driver.
All these MAME files are `license:BSD-3-Clause` (the mame-master tree):

- `src/mame/konami/ajax.cpp` — `copyright-holders:Manuel Abadia`
- `src/mame/konami/k052109.cpp`, `k051960.cpp`, `src/devices/video/k051316.cpp` — `copyright-holders:Fabio Priuli, Acho A. Tang, R. Belmont`
- `src/devices/sound/k007232.cpp` — `copyright-holders:Nicola Salmoria, Hiromitsu Shioya`
- `src/devices/cpu/m6809/` (m6809 and konami cores; hd6309 with Tim Lindner) — `copyright-holders:Nathan Woods`
- `src/emu/drawgfx.cpp` / `drawgfxt.ipp` (`copyright-holders:Nicola Salmoria, Aaron Giles`) and `src/emu/tilemap.cpp`
  (`copyright-holders:Aaron Giles`): the pixel, zoom and priority rules the renderer reproduces

The native code the recompiler writes is generated on the user's machine from the user's own ROMs and is never
distributed. The YM2151 is ymfm (see `licenses/ymfm.md`); the Z80 is the pinned Geolith copy of superzazu/z80 (see
`licenses/superzazu-z80.md`).

## BSD-3-Clause

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
   disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following
   disclaimer in the documentation and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products
   derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
