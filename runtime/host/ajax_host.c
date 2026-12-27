/* Ajax board glue for the SDL runner. Adapted from toaplanrecomp's tp011_host.c (from capcomcps1recomp's cps1_host.c and
 * RetroRecomp's native/cps1_host.c and cps1_persistence.c, MIT): the input table, DIP switches, rotation, resampling
 * and quick-state format are theirs, on the Ajax board's active-low ports, three DIP banks and 312x224 picture. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ajax_machine.h"
#include "ajax_game.h"
#include "ajax_host.h"

static SDL_AudioStream *resampler;
static uint32_t pixels[AJAX_SCREEN_W * AJAX_SCREEN_H];
static const AjaxInput inputs[] = {AJAX_INPUT_TABLE};
static const AjaxDip dips[] = {AJAX_DIP_TABLE};   /* {0} when the board has none (AJAX_DIP_COUNT 0) */
static const uint16_t dip_factory[3] = {AJAX_DSW1_DEFAULT, AJAX_DSW2_DEFAULT, AJAX_DSW3_DEFAULT};
static uint16_t dip_values[3];

static int user_turn;   /* the menu's Rotate, quarter turns clockwise on top of the game's own (ajax_host_set_rotate) */

int ajax_host_rotated(void) { return AJAX_ROTATION == 90 || AJAX_ROTATION == 270; }
/* Quarter turns clockwise from the board's raster to the screen: the game's own, plus the menu's. */
static int turns(void) { return ((AJAX_ROTATION / 90) + user_turn) & 3; }
int ajax_host_visible_width(void) { return turns() & 1 ? AJAX_SCREEN_H : AJAX_SCREEN_W; }
int ajax_host_visible_height(void) { return turns() & 1 ? AJAX_SCREEN_W : AJAX_SCREEN_H; }
/* The board's 312x224 raster fills a 4:3 monitor (3:4 turned). */
int ajax_host_display_width(void) { return turns() & 1 ? AJAX_SCREEN_W * 3 / 4 : (AJAX_SCREEN_H * 4 + 1) / 3; }
void ajax_host_set_rotate(int quarter_turns) { user_turn = quarter_turns & 3; }
int ajax_host_rotate(void) { return user_turn; }

/* ------------------------------------------------------------ DIP switches */

/* The board reads its three DIP banks as raw values (ajax_machine.c): the host always sets them, from settings.ini or
 * the catalogue's factory settings. */
int ajax_host_dip_count(void) { return AJAX_DIP_COUNT; }
const AjaxDip *ajax_host_dip(int index) { return index >= 0 && index < AJAX_DIP_COUNT ? &dips[index] : NULL; }
void ajax_host_dip_defaults(uint16_t values[3]) { values[0] = dip_factory[0]; values[1] = dip_factory[1]; values[2] = dip_factory[2]; }
static bool dip_override;
void ajax_host_dip_values(uint16_t values[3])
{
    if (dip_override) memcpy(values, dip_values, sizeof dip_values);
    else ajax_host_dip_defaults(values);
}
bool ajax_host_dip_overridden(void) { return dip_override; }
static void apply_dips(void)
{
    uint16_t values[3];
    ajax_host_dip_values(values);
    ajax_set_port(AJAX_DSW1, (uint8_t)values[0]);
    ajax_set_port(AJAX_DSW2, (uint8_t)values[1]);
    ajax_set_port(AJAX_DSW3, (uint8_t)values[2]);
}
void ajax_host_set_dip_values(const uint16_t values[3])
{
    memcpy(dip_values, values, sizeof dip_values);
    dip_override = true;
    apply_dips();
}
bool ajax_host_dip_visible(int index)
{
    const AjaxDip *dip = ajax_host_dip(index);
    if (!dip) return false;
    if (dip->condition_port < 0) return true;
    uint16_t values[3];
    ajax_host_dip_values(values);
    return ((values[dip->condition_port] & dip->condition_mask) == dip->condition_value) == (dip->condition_equals != 0);
}
int ajax_host_dip_setting(int index)
{
    const AjaxDip *dip = ajax_host_dip(index);
    uint16_t values[3];
    ajax_host_dip_values(values);
    for (int k = 0; dip && k < dip->count; k++)
        if ((values[dip->port] & dip->mask) == dip->values[k]) return k;
    return -1;
}
void ajax_host_dip_select(int index, int setting)
{
    const AjaxDip *dip = ajax_host_dip(index);
    if (!dip || setting < 0 || setting >= dip->count) return;
    uint16_t values[3];
    ajax_host_dip_values(values);
    values[dip->port] = (uint16_t)((values[dip->port] & ~dip->mask) | dip->values[setting]);
    ajax_host_set_dip_values(values);
}

/* ------------------------------------------------------------ pads */

void ajax_host_apply_pads(const uint16_t pads[4])
{
    uint16_t ports[3] = {ajax_port_default(AJAX_P1), ajax_port_default(AJAX_P2), ajax_port_default(AJAX_SYSTEM)};
    static const int port_ids[3] = {AJAX_P1, AJAX_P2, AJAX_SYSTEM};
    for (size_t i = 0; i < sizeof inputs / sizeof *inputs; i++) {
        if (!inputs[i].mask) continue;   /* the {0} of an empty table */
        uint16_t pad = inputs[i].player >= 1 && inputs[i].player <= 4 ? pads[inputs[i].player - 1] : 0;
        for (int k = 0; k < 3; k++)
            if (inputs[i].port == port_ids[k] && (pad & (1u << inputs[i].action))) ports[k] &= (uint16_t)~inputs[i].mask;
    }
    for (int k = 0; k < 3; k++) ajax_set_port(port_ids[k], (uint8_t)ports[k]);
    apply_dips();
}

void ajax_host_reset_machine(void)
{
    ajax_reset();
    apply_dips();
    ajax_host_restore_frame(0);
    ajax_host_audio_clear();
}

/* ------------------------------------------------------------ picture */

/* The board's framebuffer holds 0x00RRGGBB; the window's texture is ARGB8888. ROT270 boards drive a monitor turned a
 * quarter counter-clockwise, ROT90 ones a quarter clockwise; the menu's Rotate turns the picture further, as MAME's does. */
static uint32_t argb(uint32_t p) { return 0xff000000u | p; }
const uint32_t *ajax_host_pixels(void)
{
    const uint32_t *src = ajax_framebuffer();
    const int w = AJAX_SCREEN_W, h = AJAX_SCREEN_H;
    const int t = turns();
    if (t == 3) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) pixels[(w - 1 - x) * h + y] = argb(src[y * w + x]);
    } else if (t == 1) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) pixels[x * h + (h - 1 - y)] = argb(src[y * w + x]);
    } else if (t == 2) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) pixels[(h - 1 - y) * w + (w - 1 - x)] = argb(src[y * w + x]);
    } else {
        for (int n = 0; n < w * h; n++) pixels[n] = argb(src[n]);
    }
    return pixels;
}

/* ------------------------------------------------------------ sound */

/* The board's output: stereo at 3.579545 MHz / 64 (55,930 Hz; the YM2151 and both K007232s mixed in ajax_machine.c),
 * resampled to 48 kHz by SDL. */
size_t ajax_host_audio(int16_t *out, size_t capacity)
{
    size_t count = 0;
    const int16_t *board = ajax_audio(&count);
    if (!resampler) {
        const SDL_AudioSpec src = {SDL_AUDIO_S16, 2, (int)ajax_audio_rate()}, dst = {SDL_AUDIO_S16, 2, 48000};
        resampler = SDL_CreateAudioStream(&src, &dst);
    }
    if (!resampler) return 0;
    if (count && !SDL_PutAudioStreamData(resampler, board, (int)(count * 4))) return 0;
    int bytes = SDL_GetAudioStreamData(resampler, out, (int)(capacity * 2));
    return bytes > 0 ? (size_t)bytes / 2 : 0;
}
void ajax_host_audio_clear(void)
{
    if (resampler) SDL_ClearAudioStream(resampler);
}
void ajax_host_audio_shutdown(void) { if (resampler) SDL_DestroyAudioStream(resampler); resampler = NULL; }

/* ------------------------------------------------------------ quick states */

enum { STATE_HEADER = 48 };
static void put32(uint8_t *p, uint32_t v) { for (unsigned n = 0; n < 4; n++) p[n] = (uint8_t)(v >> (8 * n)); }
static uint32_t get32(const uint8_t *p) { uint32_t v = 0; for (unsigned n = 0; n < 4; n++) v |= (uint32_t)p[n] << (8 * n); return v; }

/* A state loads only into a build of the same romset, board model and YM2151 engine (AJAX_STATE_KEY; the native code is
 * left out: it does not change what a state holds). */
bool ajax_host_state_save_file(const char *path)
{
    size_t machine = ajax_state_save(NULL, 0);
    if (!machine || machine > (16u << 20)) return false;
    uint8_t *data = malloc(STATE_HEADER + machine);
    if (!data) return false;
    memset(data, 0, STATE_HEADER);
    memcpy(data, "AJAXST01", 8);
    memcpy(data + 8, AJAX_STATE_KEY, 32);
    put32(data + 40, ajax_host_frame_index());
    put32(data + 44, (uint32_t)machine);
    bool ok = ajax_state_save(data + STATE_HEADER, machine) == machine;
    char temp[1024];
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *f = ok ? fopen(temp, "wb") : NULL;
    ok = f && fwrite(data, 1, STATE_HEADER + machine, f) == STATE_HEADER + machine;
    if (f && fclose(f)) ok = false;
    free(data);
    if (ok) { remove(path); ok = rename(temp, path) == 0; }
    if (!ok) remove(temp);
    return ok;
}

bool ajax_host_state_load_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t *data = NULL;
    long size = 0;
    if (!fseek(f, 0, SEEK_END)) size = ftell(f);
    if (size > STATE_HEADER && size < (long)(17u << 20) && !fseek(f, 0, SEEK_SET) && (data = malloc((size_t)size)) &&
        fread(data, 1, (size_t)size, f) != (size_t)size) { free(data); data = NULL; }
    fclose(f);
    bool ok = data && !memcmp(data, "AJAXST01", 8) && !memcmp(data + 8, AJAX_STATE_KEY, 32) &&
              get32(data + 44) == (uint32_t)size - STATE_HEADER &&
              ajax_state_load(data + STATE_HEADER, (size_t)size - STATE_HEADER);
    if (ok) {
        apply_dips();
        ajax_host_restore_frame(get32(data + 40));
        ajax_host_audio_clear();
    }
    free(data);
    return ok;
}

void *ajax_host_state_capture(size_t *size)
{
    size_t machine = ajax_state_save(NULL, 0);
    if (!machine || machine > (16u << 20)) return NULL;
    uint8_t *data = malloc(4 + machine);
    if (!data) return NULL;
    put32(data, ajax_host_frame_index());
    if (ajax_state_save(data + 4, machine) != machine) { free(data); return NULL; }
    *size = 4 + machine;
    return data;
}

bool ajax_host_state_restore(const void *blob, size_t size)
{
    const uint8_t *data = blob;
    if (!data || size <= 4 || !ajax_state_load(data + 4, size - 4)) return false;
    apply_dips();
    ajax_host_restore_frame(get32(data));
    ajax_host_audio_clear();
    return true;
}
