/* Konami GX770 board (Ajax, 1987): a 3 MHz Konami 052001 main CPU, a 3 MHz HD6309E sub CPU, a 3.58 MHz Z80 sound
 * CPU with a YM2151 and two K007232 PCM chips; video from a K052109 (three 64x32 8x8 tilemaps), a K051960/K051937
 * sprite pair and a K051316 rotate/zoom layer, composited at VBLANK into a 312x224 ROT90 picture.
 *
 * Adapted from MAME's Ajax driver and the Konami chip devices (src/mame/konami/ajax.cpp, k052109.cpp, k051960.cpp,
 * src/devices/video/k051316.cpp, src/devices/sound/k007232.cpp; BSD-3-Clause, copyright-holders: Manuel Abadia and
 * the MAME project authors) at the mame-master tree; see licenses/mame-ajax.md. Like MAME, the frame is drawn whole
 * at the start of VBLANK and the K052109 scroll registers are latched at the end of VBLANK.
 */
#ifndef AJAX_MACHINE_H
#define AJAX_MACHINE_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The visible area: screen x 8..319, y 16..239 (MAME's set_raw(6 MHz, 384, 8, 320, 264, 16, 240)). */
#define AJAX_SCREEN_W 312
#define AJAX_SCREEN_H 224
#define AJAX_PALETTE_ENTRIES 2048
#define AJAX_YM_CLOCK 3579545u
#define AJAX_AUDIO_RATE (AJAX_YM_CLOCK / 64u)      /* YM2151: one sample per 64 input clocks */

/* Raw port values as the board reads them (active low). */
enum { AJAX_P1, AJAX_P2, AJAX_SYSTEM, AJAX_DSW1, AJAX_DSW2, AJAX_DSW3, AJAX_PORTS };

typedef struct ajax_board {
    char set[32];
    uint32_t main_clock;       /* 052001: 3 MHz (24 MHz / 2, internal divider of 4) */
    uint32_t sub_clock;        /* HD6309E: 3 MHz (24 MHz / 8) */
    uint32_t z80_clock;        /* 3.579545 MHz */
    int rotation;              /* ROT90 */
} ajax_board;

typedef struct ajax_regions {
    const uint8_t *maincpu;  size_t maincpu_size;   /* 0x20000: 770_m01 + 770_l02 */
    const uint8_t *sub;      size_t sub_size;       /* 0x18000: 770_f04 + 770_l05 */
    const uint8_t *audiocpu; size_t audiocpu_size;  /* 0x8000: 770_h03 */
    const uint8_t *tiles;    size_t tiles_size;     /* 0x80000: K052109 char ROM, 32-bit interleaved */
    const uint8_t *sprites;  size_t sprites_size;   /* 0x100000: K051960 sprite ROM, 32-bit interleaved */
    const uint8_t *zoom;     size_t zoom_size;      /* 0x80000: K051316 ROM, one 7-bit pixel per byte */
    const uint8_t *pcm1;     size_t pcm1_size;      /* 0x40000: K007232 #1 samples */
    const uint8_t *pcm2;     size_t pcm2_size;      /* 0x80000: K007232 #2 samples */
} ajax_regions;

/* Parse the board.txt description written by ajaxrecomp/board.py. */
int ajax_board_parse(ajax_board *board, const char *text, char *error, size_t error_size);

int ajax_init(const ajax_board *board, const ajax_regions *regions);
void ajax_reset(void);
void ajax_shutdown(void);

void ajax_set_port(int port, uint8_t value);
uint8_t ajax_port_default(int port);

/* Run to the end of the next VBLANK start: the frame is drawn when VBLANK starts; its audio is queued. */
void ajax_run_frame(void);
const uint32_t *ajax_framebuffer(void);           /* 312x224 0x00RRGGBB, unrotated (the host turns it) */
/* The frame's sound: `samples` counts stereo frames (interleaved left/right 16-bit values). */
const int16_t *ajax_audio(size_t *samples);
unsigned ajax_audio_rate(void);
unsigned ajax_audio_channels(void);
uint64_t ajax_frame_number(void);

typedef struct ajax_cpu_state {
    uint16_t main_pc, main_s, main_u, main_x, main_y; uint8_t main_a, main_b, main_cc, main_dp;
    uint16_t sub_pc, sub_s, sub_u, sub_x, sub_y; uint8_t sub_a, sub_b, sub_cc, sub_dp;
    uint16_t z80_pc, z80_sp, z80_af, z80_bc, z80_de, z80_hl;
    uint8_t main_bank, sub_bank;
} ajax_cpu_state;
void ajax_cpu_state_get(ajax_cpu_state *state);
uint64_t ajax_ram_hash(void);                     /* every RAM of the board and the chip registers */
uint64_t ajax_cpu_hash(void);                     /* the three CPU contexts */
uint64_t ajax_image_hash(void);                   /* the current framebuffer */
uint64_t ajax_pcm_hash(void);                     /* every mixed sample rendered since reset */

/* Quick states between frames: same build only. NULL buffer returns the size needed. */
size_t ajax_state_save(uint8_t *buffer, size_t capacity);
int ajax_state_load(const uint8_t *buffer, size_t size);

/* Board buses, shared by the reference interpreters and the native code. */
uint8_t ajax_main_read(uint16_t address);
void ajax_main_write(uint16_t address, uint8_t value);
uint8_t ajax_sub_read(uint16_t address);
void ajax_sub_write(uint16_t address, uint8_t value);
/* Side-effect-free peek/poke of the main CPU's RAMs (cheats, hiscores): 0x2000-0x5fff, else ROM/0xff. */
uint8_t ajax_main_peek(uint16_t address);
void ajax_main_poke(uint16_t address, uint8_t value);
uint8_t ajax_z80_read(uint16_t address);
void ajax_z80_write(uint16_t address, uint8_t value);

/* Where a CPU's PC sits in its ROM region (with the current bank): 1 and the offset, or 0 outside ROM. */
int ajax_main_code_offset(uint16_t pc, uint32_t *offset);
int ajax_sub_code_offset(uint16_t pc, uint32_t *offset);

/* Native AOT counters, switches and the observation of interpreted ROM code, as JSON for the refine passes. */
extern uint64_t rr_ajax_native_main, rr_ajax_interpreted_main;
extern uint64_t rr_ajax_native_sub, rr_ajax_interpreted_sub;
extern uint64_t rr_ajax_native_z80, rr_ajax_interpreted_z80;
extern int rr_ajax_force_reference, rr_ajax_observe;
void ajax_fallback_report(FILE *file);

#ifdef __cplusplus
}
#endif
#endif
