/* Ajax board glue for the SDL runner: pads, DIP switches, picture rotation, audio resampling and quick states.
 * Adapted from toaplanrecomp's tp011_host.h (from capcomcps1recomp's cps1_host.h and RetroRecomp's native/cps1_host.c and
 * cps1_persistence.c, MIT). The board has no EEPROM: its settings are DIP switches, kept in settings.ini. */
#ifndef AJAX_HOST_H
#define AJAX_HOST_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Host pad bits: buttons 1-6, Start, Coin, Up, Down, Left, Right (input_map.h AjaxButton order). ajax_game.h maps
 * them to this game's ports. */
enum { AJAX_B1, AJAX_B2, AJAX_B3, AJAX_B4, AJAX_B5, AJAX_B6,
       AJAX_START, AJAX_COIN, AJAX_UP, AJAX_DOWN, AJAX_LEFT, AJAX_RIGHT };
/* `port` is a ajax_machine.h port (AJAX_P1, AJAX_P2, AJAX_SYSTEM). */
typedef struct { uint8_t port; uint16_t mask; uint8_t action, player; } AjaxInput;

/* Players 1-4 (the board has two). The board's ports are active low: a pressed control clears its bit. */
void ajax_host_apply_pads(const uint16_t pads[4]);

/* DIP switches with MAME's names and settings (ajax_game.h). Port 0-2 is DSW1-DSW3; a switch with a condition shows only while the other port's masked value equals
 * (or differs from) condition_value. */
#define AJAX_DIP_SETTINGS 24
typedef struct {
    uint8_t port; uint16_t mask, fallback; const char *name; uint8_t count;
    uint16_t values[AJAX_DIP_SETTINGS]; const char *labels[AJAX_DIP_SETTINGS];
    int8_t condition_port; uint8_t condition_equals; uint16_t condition_mask, condition_value;
} AjaxDip;
int ajax_host_dip_count(void);
const AjaxDip *ajax_host_dip(int index);
bool ajax_host_dip_visible(int index);
int ajax_host_dip_setting(int index);             /* -1 when no setting matches */
void ajax_host_dip_values(uint16_t values[3]);
void ajax_host_dip_defaults(uint16_t values[3]);  /* the catalogue's (factory) settings */
void ajax_host_set_dip_values(const uint16_t values[3]);
void ajax_host_dip_select(int index, int setting);
bool ajax_host_dip_overridden(void);

/* Machine control. */
void ajax_host_reset_machine(void);
int ajax_host_rotated(void);
int ajax_host_visible_width(void);                /* 312x224, or 224x312 turned (Ajax is ROT90) */
int ajax_host_visible_height(void);
/* The 4:3 (3:4) monitor's width for the visible height, in pixels of that height. */
int ajax_host_display_width(void);
/* DISPLAY > Rotate: 0 none, 1 clockwise 90, 2 180, 3 counter-clockwise 90, on top of a vertical game's own turn. */
void ajax_host_set_rotate(int quarter_turns);
int ajax_host_rotate(void);
/* ARGB8888 of the visible picture, rotated when the game is vertical; stride ajax_host_visible_width(). */
const uint32_t *ajax_host_pixels(void);

/* The last frame's sound, resampled to 48 kHz stereo. Returns samples (not frames). */
size_t ajax_host_audio(int16_t *out, size_t capacity);
void ajax_host_audio_clear(void);
void ajax_host_audio_shutdown(void);

/* Quick states: "AJAXST01", the build's state key, the frame index, the machine's state. */
bool ajax_host_state_save_file(const char *path);
bool ajax_host_state_load_file(const char *path);
/* The same machine state in memory, for rewind (local_states.c): a malloc'd blob (the frame index, then the machine's
 * state; free() it) and its size, or NULL. Restoring one does what loading a state file does. */
void *ajax_host_state_capture(size_t *size);
bool ajax_host_state_restore(const void *blob, size_t size);

/* The runner's frame counter (ajax_main.c). */
uint32_t ajax_host_frame_index(void);
void ajax_host_restore_frame(uint32_t frame);
#endif
