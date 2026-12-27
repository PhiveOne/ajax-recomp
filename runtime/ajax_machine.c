/* Konami GX770 (Ajax) board model. See ajax_machine.h for what it is adapted from.
 *
 * Scheduling: 264 lines of 384 pixel clocks (6 MHz) per frame. Each line runs the main CPU and the sub CPU for 192
 * cycles each (both 3 MHz), then the Z80 to the line's share of 3.579545 MHz. Events happen at line starts: line 16
 * ends VBLANK (the K052109 latches its scroll registers), line 240 starts it (the frame is drawn, then the K051960
 * buffers its sprite RAM and raises the main IRQ, and the K052109 raises the sub IRQ), as MAME's screen does.
 * Sound is rendered as the Z80 runs: every write to a sound chip first renders the samples up to the Z80's clock. */
#include "ajax_machine.h"
#include "ajax_native.h"
#include "ajax_ym.h"
#include "m6x09_ops.h"
#include <stdlib.h>
#include <string.h>

#define LINES 264
#define VBLANK_START 240
#define VBLANK_END 16
#define VIS_X0 8
#define VIS_Y0 16
#define W AJAX_SCREEN_W
#define H AJAX_SCREEN_H
#define AUDIO_MAX 4096

void kon_run(M6x09 *c, int cycles);
void h63_run(M6x09 *c, int cycles);
void kon_fallback_json(FILE *file);
void h63_fallback_json(FILE *file);

uint64_t rr_ajax_native_main, rr_ajax_interpreted_main;
uint64_t rr_ajax_native_sub, rr_ajax_interpreted_sub;
uint64_t rr_ajax_native_z80, rr_ajax_interpreted_z80;
int rr_ajax_force_reference, rr_ajax_observe;

typedef struct K007232Channel {
    uint32_t addr, start, counter, step, bank;
    int32_t vol[2];
    uint8_t play, pad[3];
} K007232Channel;

typedef struct K007232 {
    K007232Channel ch[2];
    uint8_t wreg[16];
    int32_t out[2];              /* the last sample, held for two YM samples */
} K007232;

/* A K052109 scroll layer as MAME's update_scroll leaves it at the end of VBLANK. */
typedef struct ScrollLatch {
    uint16_t rows, cols;         /* rows 1/32/256 of x scroll, cols 1/64 of y scroll */
    uint16_t x[256];             /* raw x scroll per row block (index = tilemap row / (256 / rows)) */
    uint8_t y[64];               /* raw y scroll: [0] alone when cols == 1, else the column table */
    uint8_t mixed, pad;
} ScrollLatch;

/* Everything that changes while the board runs (plain data: quick states copy it whole). */
typedef struct State {
    M6x09 kon, h63;
    uint8_t main_ram[0x2000], shared[0x2000], palette[0x1000];
    uint8_t spr_ram[0x400], spr_buf[0x400];
    uint8_t k052109[0x6000];
    uint8_t zoom_ram[0x800], zoom_ctrl[16];
    uint8_t z80_ram[0x800];
    /* K051960/K051937 */
    uint8_t spr_control, shadow_config, spriterombank[3], romoffset;
    uint64_t sprite_busy_until;              /* main CPU cycle */
    /* K052109 */
    uint8_t rmrd, irq_control, romsubbank, scrollctrl, addrmap, tileflip_enable;
    uint8_t charrombank[4], charrombank_2[4];
    ScrollLatch scroll[2];                   /* layers A and B */
    /* K051316 */
    uint8_t zoom_readout, zoom_flipx, zoom_flipy, zoom_wrap;
    /* board latches */
    uint8_t main_bank, priority, firq_enable, sub_bank, soundlatch, lamps;
    uint32_t rng;
    /* sound */
    K007232 pcm[2];
    /* scheduling */
    int line;
    uint64_t lines_total, z80_cycles, z80_target;
    uint64_t audio_pos, ym_samples, frame_number, pcm_hash;
    uint32_t audio_frames, audio_frame_count;
} State;

static State S;
static z80 Z;
static struct {
    ajax_board board;
    ajax_regions rom;
    uint8_t *tiles;              /* decoded K052109 chars: 64 pens per 8x8 tile */
    uint8_t *sprites;            /* decoded K051960 sprites: 256 pens per 16x16 sprite */
    uint32_t tile_count, sprite_count;
    int16_t audio[AUDIO_MAX * 2];
    int16_t audio_frame[AUDIO_MAX * 2];
    uint16_t pens[H][W];         /* palette index; 0x800 = shadowed, 0x8000 = the black pen */
    uint8_t pri[H][W];
    uint32_t framebuffer[W * H];
    int inited;
    uint8_t z80_seen[0x8000 / 8];
    uint32_t z80_seen_count;
} M;

static void audio_catch_up(void);

/* ------------------------------------------------------------------------------------------------ banking */

static const uint8_t *main_bank_base(void)
{
    const unsigned e = S.main_bank;
    return M.rom.maincpu + (e < 4 ? e * 0x2000u : 0x10000u + (e - 4) * 0x2000u);
}

int ajax_main_code_offset(uint16_t pc, uint32_t *offset)
{
    if (pc >= 0x8000) { *offset = pc; return 1; }
    if (pc >= 0x6000) {
        const unsigned e = S.main_bank;
        *offset = (e < 4 ? e * 0x2000u : 0x10000u + (e - 4) * 0x2000u) + (pc - 0x6000u);
        return 1;
    }
    return 0;
}

int ajax_sub_code_offset(uint16_t pc, uint32_t *offset)
{
    if (pc >= 0xa000) { *offset = 0x12000u + (pc - 0xa000u); return 1; }
    if (pc >= 0x8000) { *offset = S.sub_bank * 0x2000u + (pc - 0x8000u); return 1; }
    return 0;
}

/* ------------------------------------------------------------------------------------------------ K051960 */

static uint8_t k051960_fetchromdata(unsigned offset)
{
    const uint32_t addr0 = S.romoffset + (S.spriterombank[0] << 8) + ((S.spriterombank[1] & 0x03) << 16);
    const uint32_t code = (addr0 & 0x3ffe0) >> 5, off1 = addr0 & 0x1f;
    const uint32_t addr = ((code << 7) | (off1 << 2) | offset) & (uint32_t)(M.rom.sprites_size - 1);
    return M.rom.sprites[addr];
}

static uint8_t k051937_r(unsigned offset)
{
    offset &= 7;
    if ((S.spr_control & 0x20) && (offset & 4)) return k051960_fetchromdata(offset & 3);
    if (offset == 0) return S.kon.cycles < S.sprite_busy_until ? 1 : 0;
    return 0;
}

static void k051937_w(unsigned offset, uint8_t data)
{
    offset &= 7;
    if (offset == 0) {
        if (~data & S.spr_control & 1) S.kon.irq = 0;     /* the IRQ line drops when its enable bit is cleared */
        S.spr_control = data;
    } else if (offset == 1) {
        S.shadow_config = data & 7;
    } else if (offset >= 2 && offset < 5) {
        S.spriterombank[offset - 2] = data;
    }
}

static uint8_t k051960_r(unsigned offset)
{
    if (S.spr_control & 0x20) {
        S.romoffset = (uint8_t)((offset & 0x3fc) >> 2);
        return k051960_fetchromdata(offset & 3);
    }
    return S.spr_ram[offset];
}

/* ------------------------------------------------------------------------------------------------ K052109 */

static uint8_t k052109_r(unsigned offset)
{
    if (!S.rmrd) return S.k052109[offset];
    {
        int code = (offset & 0x1fff) >> 5;
        const int color = S.romsubbank;
        int bank = S.charrombank[(color & 0x0c) >> 2] >> 2;
        bank |= S.charrombank_2[(color & 0x0c) >> 2] >> 2;
        code |= ((color & 0x0f) << 8) | (bank << 12);           /* ajax tile callback */
        return M.rom.tiles[((uint32_t)(code << 5) + (offset & 0x1f)) & (uint32_t)(M.rom.tiles_size - 1)];
    }
}

static void k052109_w(unsigned offset, uint8_t data)
{
    S.k052109[offset] = data;
    if ((offset & 0x1fff) < 0x1800) return;
    switch (offset) {
    case 0x1c00: S.addrmap = data; break;
    case 0x1c80: S.scrollctrl = data; break;
    case 0x1d00:
        if (~data & S.irq_control & 4) S.h63.irq = 0;
        S.irq_control = data;
        break;
    case 0x1d80: S.charrombank[0] = data & 0x0f; S.charrombank[1] = (data >> 4) & 0x0f; break;
    case 0x1e00: case 0x3e00: S.romsubbank = data; break;
    case 0x1e80: S.tileflip_enable = data & 7; break;
    case 0x1f00: S.charrombank[2] = data & 0x0f; S.charrombank[3] = (data >> 4) & 0x0f; break;
    case 0x3d80: S.charrombank_2[0] = data & 0x0f; S.charrombank_2[1] = (data >> 4) & 0x0f; break;
    case 0x3f00: S.charrombank_2[2] = data & 0x0f; S.charrombank_2[3] = (data >> 4) & 0x0f; break;
    default: break;
    }
}

/* MAME's k052109_device::update_scroll, kept as raw tables for the renderer. */
static void k052109_update_scroll(void)
{
    static const int rows_table[4] = {1, 1, 32, 256};
    for (int tmap = 0; tmap < 2; tmap++) {
        const uint8_t ctrl = (uint8_t)(S.scrollctrl >> (tmap * 3) & 7);
        const int rows = rows_table[ctrl & 3], cols = (ctrl & 4) ? 64 : 1;
        const uint8_t *sy = &S.k052109[0x1800 | (tmap ? 0x2000 : 0)];
        const uint8_t *sx = &S.k052109[0x1a00 | (tmap ? 0x2000 : 0)];
        ScrollLatch *l = &S.scroll[tmap];
        memset(l, 0, sizeof *l);
        if (rows == 1 && cols == 1) {
            l->rows = 1; l->cols = 1;
            l->x[0] = (uint16_t)(sx[0] + 256 * sx[1]);
            l->y[0] = sy[12];
        } else if (cols == 1) {
            const int yscroll = sy[12], mask = rows == 256 ? 0xff : 0xf8;
            l->rows = 256; l->cols = 1;
            l->y[0] = (uint8_t)yscroll;
            for (int offs = 0; offs < 256; offs++)
                l->x[(offs + yscroll) & 0xff] = (uint16_t)(sx[2 * (offs & mask)] + 256 * sx[2 * (offs & mask) + 1]);
        } else {
            /* colscroll (one x scroll) and mixed: the y table is looked up at column - x scroll / 8. */
            const int step = rows == 256 ? 2 : 16;
            l->rows = (uint16_t)rows; l->cols = 64; l->mixed = rows != 1;
            for (int offs = 0; offs < rows; offs++)
                l->x[offs] = (uint16_t)(sx[step * offs] + 256 * sx[step * offs + 1]);
            if (rows == 1) l->x[0] = (uint16_t)(sx[0] + 256 * sx[1]);
            for (int offs = 0; offs < 64; offs++) l->y[offs] = sy[offs];
        }
    }
}

/* ------------------------------------------------------------------------------------------------ K051316 */

static uint8_t k051316_rom_r(unsigned offset)
{
    if (!S.zoom_readout) return 0;
    {
        uint32_t addr = offset + (S.zoom_ctrl[0x0c] << 11) + (S.zoom_ctrl[0x0d] << 19);
        return M.rom.zoom[addr & (uint32_t)(M.rom.zoom_size - 1)];
    }
}

static void k051316_ctrl_w(unsigned offset, uint8_t data)
{
    if (offset == 0x0e) {
        S.zoom_readout = !(data & 1);
        S.zoom_flipx = (data >> 1) & 1;
        S.zoom_flipy = (data >> 2) & 1;
    } else if (offset < 0x0e) {
        S.zoom_ctrl[offset] = data;
    }
}

/* ------------------------------------------------------------------------------------------------ main CPU bus */

static uint8_t g_ports[AJAX_PORTS];

uint8_t ajax_main_read(uint16_t a)
{
    if (a < 0x0800) {
        if (a > 0x01c0) return 0;
        switch ((a & 0x1c0) >> 6) {
        case 0: S.rng = S.rng * 1103515245u + 12345u; return (uint8_t)(S.rng >> 16);   /* MAME: machine().rand() */
        case 4: return g_ports[AJAX_P2];
        case 6: return (a & 2) ? g_ports[AJAX_DSW1 + (a & 1)] : ((a & 1) ? g_ports[AJAX_P1] : g_ports[AJAX_SYSTEM]);
        case 7: return g_ports[AJAX_DSW3];
        default: return 0;
        }
    }
    if (a < 0x0c00) return a < 0x0808 ? k051937_r(a - 0x0800) : 0;
    if (a < 0x1000) return k051960_r(a - 0x0c00);
    if (a < 0x2000) return S.palette[a - 0x1000];
    if (a < 0x4000) return S.shared[a - 0x2000];
    if (a < 0x6000) return S.main_ram[a - 0x4000];
    if (a < 0x8000) return main_bank_base()[a - 0x6000];
    return M.rom.maincpu[a];
}

static void main_bankswitch_w(uint8_t data)
{
    int bank = (data & 0x80) ? 0 : 4;
    S.priority = data & 0x08;
    bank += data & 0x07;
    S.main_bank = (uint8_t)bank;
}

void ajax_main_write(uint16_t a, uint8_t d)
{
    if (a < 0x0800) {
        if (a > 0x01c0) return;
        switch ((a & 0x1c0) >> 6) {
        case 0:
            if (a == 0 && S.firq_enable) S.h63.firq_hold = 1;        /* sub FIRQ, HOLD_LINE (else: watchdog) */
            break;
        case 1: z80_pulse_irq(&Z, 0xff); break;                      /* Z80 IRQ, HOLD_LINE */
        case 2: S.soundlatch = d; break;
        case 3: main_bankswitch_w(d); break;
        case 5: S.lamps = d; break;
        default: break;
        }
        return;
    }
    if (a < 0x0c00) { if (a < 0x0808) k051937_w(a - 0x0800, d); return; }
    if (a < 0x1000) { S.spr_ram[a - 0x0c00] = d; return; }
    if (a < 0x2000) { S.palette[a - 0x1000] = d; return; }
    if (a < 0x4000) { S.shared[a - 0x2000] = d; return; }
    if (a < 0x6000) { S.main_ram[a - 0x4000] = d; return; }
}

uint8_t ajax_main_peek(uint16_t a)
{
    if (a >= 0x1000 && a < 0x6000) return ajax_main_read(a);
    if (a >= 0x8000) return M.rom.maincpu[a];
    return 0xff;
}

void ajax_main_poke(uint16_t a, uint8_t v)
{
    if (a >= 0x1000 && a < 0x6000) ajax_main_write(a, v);
}

/* ------------------------------------------------------------------------------------------------ sub CPU bus */

uint8_t ajax_sub_read(uint16_t a)
{
    if (a < 0x0800) return S.zoom_ram[a];
    if (a < 0x1000) return 0;
    if (a < 0x1800) return k051316_rom_r(a - 0x1000);
    if (a < 0x2000) return 0;
    if (a < 0x4000) return S.shared[a - 0x2000];
    if (a < 0x8000) return k052109_r(a - 0x4000);
    if (a < 0xa000) return M.rom.sub[S.sub_bank * 0x2000u + (a - 0x8000u)];
    return M.rom.sub[0x12000u + (a - 0xa000u)];
}

void ajax_sub_write(uint16_t a, uint8_t d)
{
    if (a < 0x0800) { S.zoom_ram[a] = d; return; }
    if (a < 0x0810) { k051316_ctrl_w(a - 0x0800, d); return; }
    if (a == 0x1800) {
        S.rmrd = (d >> 6) & 1;
        S.zoom_wrap = (d >> 5) & 1;
        S.firq_enable = (d >> 4) & 1;
        S.sub_bank = (uint8_t)((d & 0x0f) < 9 ? (d & 0x0f) : 0);      /* MAME configures entries 0-8 only */
        return;
    }
    if (a >= 0x2000 && a < 0x4000) { S.shared[a - 0x2000] = d; return; }
    if (a >= 0x4000 && a < 0x8000) { k052109_w(a - 0x4000, d); return; }
}

/* ------------------------------------------------------------------------------------------------ K007232 */

static uint8_t pcm_sample(int chip, int ch, uint32_t addr)
{
    const uint8_t *rom = chip ? M.rom.pcm2 : M.rom.pcm1;
    const size_t size = chip ? M.rom.pcm2_size : M.rom.pcm1_size;
    return rom[(S.pcm[chip].ch[ch].bank + (addr & 0x1ffff)) & (uint32_t)(size - 1)];
}

static void k007232_start(int chip, int ch)
{
    K007232Channel *c = &S.pcm[chip].ch[ch];
    if (c->start < (1u << 17)) { c->play = 1; c->addr = c->start; c->counter = 0x1000; }
}

static void k007232_w(int chip, unsigned offset, uint8_t data)
{
    K007232 *k = &S.pcm[chip];
    audio_catch_up();
    k->wreg[offset] = data;
    if (offset == 12) {
        if (chip == 0) {
            k->ch[0].vol[0] = (data >> 4) * 0x11; k->ch[0].vol[1] = 0;
            k->ch[1].vol[0] = 0; k->ch[1].vol[1] = (data & 0x0f) * 0x11;
        } else {
            k->ch[1].vol[0] = (data & 0x0f) * 0x11 / 2; k->ch[1].vol[1] = (data >> 4) * 0x11 / 2;
        }
    } else if (offset < 12) {
        const int ch = offset >= 6, r = ch ? 6 : 0;
        K007232Channel *c = &k->ch[ch];
        switch (offset - r) {
        case 0: case 1: c->step = ((k->wreg[r + 1] & 0x0f) << 8) | k->wreg[r]; break;
        case 2: case 3: case 4: c->start = ((k->wreg[r + 4] & 1) << 16) | (k->wreg[r + 3] << 8) | k->wreg[r + 2]; break;
        case 5: k007232_start(chip, ch); break;
        }
    }
}

static uint8_t k007232_r(int chip, unsigned offset)
{
    if (offset == 5 || offset == 11) { audio_catch_up(); k007232_start(chip, offset == 11); }
    return 0;
}

/* One sample at clock / 128, MAME's sound_stream_update loop (its early break on a stopped channel included). */
static void k007232_tick(int chip)
{
    K007232 *k = &S.pcm[chip];
    int32_t lsum = 0, rsum = 0;
    for (int i = 0; i < 2; i++) {
        K007232Channel *c = &k->ch[i];
        if (!c->play) continue;
        {
            const int vol_a = c->vol[0] * 2, vol_b = c->vol[1] * 2;
            uint32_t addr = c->addr & 0x1ffff;
            while (c->counter <= c->step) {
                if (addr >= (1u << 17) || (pcm_sample(chip, i, addr++) & 0x80)) {
                    if (k->wreg[13] & (1 << i)) addr = c->start;
                    else { c->play = 0; break; }
                }
                c->counter += 0x1000 - c->step;
            }
            c->addr = addr;
            if (!c->play) break;
            c->counter -= 32;
            {
                const int out = (pcm_sample(chip, i, addr) & 0x7f) - 0x40;
                lsum += out * vol_a;
                rsum += out * vol_b;
            }
        }
    }
    k->out[0] = lsum; k->out[1] = rsum;
}

/* ------------------------------------------------------------------------------------------------ Z80 bus */

static uint8_t z80_bus_read(void *ud, uint16_t a)
{
    (void)ud;
    if (a < 0x8000) return M.rom.audiocpu[a];
    if (a < 0x8800) return S.z80_ram[a - 0x8000];
    if (a >= 0xa000 && a <= 0xa00d) return k007232_r(0, a - 0xa000);
    if (a >= 0xb000 && a <= 0xb00d) return k007232_r(1, a - 0xb000);
    if (a == 0xc000 || a == 0xc001) { audio_catch_up(); return ajax_ym_read(a & 1); }
    if (a == 0xe000) return S.soundlatch;
    return 0;
}

static void z80_bus_write(void *ud, uint16_t a, uint8_t d)
{
    (void)ud;
    if (a >= 0x8000 && a < 0x8800) { S.z80_ram[a - 0x8000] = d; return; }
    if (a == 0x9000) {
        audio_catch_up();
        S.pcm[0].ch[0].bank = (uint32_t)((d >> 1) & 1) << 17; S.pcm[0].ch[1].bank = (uint32_t)(d & 1) << 17;
        S.pcm[1].ch[0].bank = (uint32_t)((d >> 4) & 3) << 17; S.pcm[1].ch[1].bank = (uint32_t)((d >> 2) & 3) << 17;
        return;
    }
    if (a >= 0xa000 && a <= 0xa00d) { k007232_w(0, a - 0xa000, d); return; }
    if (a >= 0xb000 && a <= 0xb00d) { k007232_w(1, a - 0xb000, d); return; }
    if (a == 0xb80c) {
        audio_catch_up();
        S.pcm[1].ch[0].vol[0] = S.pcm[1].ch[0].vol[1] = (d & 0x0f) * 0x11 / 2;
        return;
    }
    if (a == 0xc000 || a == 0xc001) { audio_catch_up(); ajax_ym_write(a & 1, d); return; }
}

static uint8_t z80_port_in(z80 *z, uint16_t port) { (void)z; (void)port; return 0xff; }
static void z80_port_out(z80 *z, uint16_t port, uint8_t d) { (void)z; (void)port; (void)d; }

uint8_t ajax_z80_read(uint16_t a) { return z80_bus_read(NULL, a); }
void ajax_z80_write(uint16_t a, uint8_t v) { z80_bus_write(NULL, a, v); }

int rr_ajax_z80_code_location(uint16_t pc, uint32_t *offset)
{
    if (pc < 0x8000) { *offset = pc; return 1; }
    return 0;
}

int rr_ajax_z80_code_byte(uint16_t pc, uint8_t *byte)
{
    if (pc < 0x8000) { *byte = M.rom.audiocpu[pc]; return 1; }
    if (pc < 0x8800) { *byte = S.z80_ram[pc - 0x8000]; return 1; }
    return 0;
}

void rr_ajax_z80_note_fallback(uint16_t pc)
{
    ++rr_ajax_interpreted_z80;
    if (pc < 0x8000 && !(M.z80_seen[pc >> 3] & (1u << (pc & 7)))) {
        M.z80_seen[pc >> 3] |= (uint8_t)(1u << (pc & 7));
        ++M.z80_seen_count;
    }
}

void rr_ajax_z80_fallback_json(FILE *file)
{
    int first = 1;
    fprintf(file, "{\"interpreted_rom_offsets\": %u, \"offsets\": [", M.z80_seen_count);
    for (uint32_t o = 0; o < 0x8000; o++)
        if (M.z80_seen[o >> 3] & (1u << (o & 7))) { fprintf(file, first ? "%u" : ",%u", o); first = 0; }
    fprintf(file, "]}");
}

/* ------------------------------------------------------------------------------------------------ audio */

/* Render the YM2151 and both K007232s up to the Z80's clock. The YM2151 and the K007232s share the Z80's
 * 3.579545 MHz clock: one YM sample per 64 clocks, one K007232 sample per 128 (held for two YM samples). The mix is
 * MAME's speaker routing: K007232 #1 both outputs x0.20 to both sides, K007232 #2 output A x0.5 left and B x0.5 right,
 * the YM2151 x1.0. */
static void audio_render_to(uint64_t clock)
{
    while (S.audio_pos + 64 <= clock) {
        int16_t yl, yr;
        int32_t l, r, both;
        S.audio_pos += 64;
        if (!(S.ym_samples & 1)) { k007232_tick(0); k007232_tick(1); }
        S.ym_samples++;
        ajax_ym_sample(&yl, &yr);
        both = S.pcm[0].out[0] + S.pcm[0].out[1];
        l = yl + both / 5 + S.pcm[1].out[0] / 2;
        r = yr + both / 5 + S.pcm[1].out[1] / 2;
        if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
        if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
        S.pcm_hash = (S.pcm_hash ^ (uint16_t)l) * 1099511628211ull;
        S.pcm_hash = (S.pcm_hash ^ (uint16_t)r) * 1099511628211ull;
        if (S.audio_frames < AUDIO_MAX) {
            M.audio[S.audio_frames * 2] = (int16_t)l;
            M.audio[S.audio_frames * 2 + 1] = (int16_t)r;
            S.audio_frames++;
        }
    }
}

static void audio_catch_up(void) { audio_render_to(S.z80_cycles); }

const int16_t *ajax_audio(size_t *samples)
{
    if (samples) *samples = S.audio_frame_count;
    return M.audio_frame;
}

unsigned ajax_audio_rate(void) { return AJAX_AUDIO_RATE; }
unsigned ajax_audio_channels(void) { return 2; }

/* ------------------------------------------------------------------------------------------------ graphics */

static void decode_gfx(void)
{
    const uint8_t *t = M.rom.tiles, *s = M.rom.sprites;
    M.tile_count = (uint32_t)(M.rom.tiles_size / 32);
    M.sprite_count = (uint32_t)(M.rom.sprites_size / 128);
    M.tiles = (uint8_t *)malloc((size_t)M.tile_count * 64);
    M.sprites = (uint8_t *)malloc((size_t)M.sprite_count * 256);
    /* K052109 chars: planes {24,16,8,0} -- pen bit 3 from byte 3 of each 4-byte row; x is the bit from the MSB. */
    for (uint32_t n = 0; n < M.tile_count; n++)
        for (int y = 0; y < 8; y++) {
            const uint8_t *row = t + n * 32 + y * 4;
            for (int x = 0; x < 8; x++) {
                const int b = 7 - x;
                M.tiles[n * 64 + y * 8 + x] = (uint8_t)((((row[3] >> b) & 1) << 3) | (((row[2] >> b) & 1) << 2) |
                                                        (((row[1] >> b) & 1) << 1) | ((row[0] >> b) & 1));
            }
        }
    /* K051960 sprites: planes {0,8,16,24} -- pen bit 3 from byte 0; x 8-15 are 32 bytes on, y 8-15 64 bytes on. */
    for (uint32_t n = 0; n < M.sprite_count; n++)
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                const uint8_t *row = s + n * 128 + (y & 7) * 4 + (y >> 3) * 64 + (x >> 3) * 32;
                const int b = 7 - (x & 7);
                M.sprites[n * 256 + y * 16 + x] = (uint8_t)((((row[0] >> b) & 1) << 3) | (((row[1] >> b) & 1) << 2) |
                                                            (((row[2] >> b) & 1) << 1) | ((row[3] >> b) & 1));
            }
}

/* One K052109 layer (0 F, 1 A, 2 B) with MAME's tilemap rules: 64x32 tiles of 8x8, scrolldx -96 (F) / -90 (A, B),
 * pen 0 transparent, every drawn pixel ORs `prio` into the priority buffer. Drawn forward, tilemap pixel to screen,
 * which covers the standard, row, column and mixed scroll modes the same way (the mixed mode is MAME's tile_blitter). */
static void draw_k052109_layer(int layer, uint8_t prio)
{
    static const int colorbase[3] = {1024 / 16, 0, 512 / 16};
    static const int vram_off[3] = {0x2000, 0x2800, 0x3000}, cram_off[3] = {0x0000, 0x0800, 0x1000};
    const int dx = layer == 0 ? -96 : -90;
    const int flip = S.tileflip_enable & 1;
    ScrollLatch none;
    const ScrollLatch *l = layer ? &S.scroll[layer - 1] : &none;
    if (!layer) { memset(&none, 0, sizeof none); none.rows = 1; none.cols = 1; }
    const int rowshift = l->rows == 256 ? 0 : (l->rows == 32 ? 3 : 8);
    for (int tr = 0; tr < 32; tr++)
        for (int tc = 0; tc < 64; tc++) {
            const int idx = tr * 64 + tc;
            int code = S.k052109[vram_off[layer] + idx] + 256 * S.k052109[vram_off[layer] + 0x2000 + idx];
            int color = S.k052109[cram_off[layer] + idx];
            int bank = S.charrombank[(color & 0x0c) >> 2];
            if (!(S.addrmap & 0x40)) color = (color & 0xf3) | ((bank & 3) << 2);
            bank >>= 2;
            const int flipy = (color & 2) && (S.tileflip_enable & 4);
            code |= ((color & 0x0f) << 8) | (bank << 12);
            const int pal = (colorbase[layer] + ((color & 0xf0) >> 4)) * 16;
            const uint8_t *gfx = M.tiles + (size_t)((uint32_t)code % M.tile_count) * 64;
            for (int py = 0; py < 8; py++) {
                const int ty = tr * 8 + py;
                const int rowi = ty >> rowshift;
                const int sx_raw = l->x[l->rows == 1 ? 0 : rowi];
                const uint8_t *src = gfx + (flipy ? 7 - py : py) * 8;
                int effx = flip ? 384 - 512 - (dx - sx_raw) : dx - sx_raw;
                for (int px = 0; px < 8; px++) {
                    const int pen = src[px];
                    if (!pen) continue;
                    const int tx = tc * 8 + px;
                    int sy_raw = l->cols == 1 ? l->y[0] : l->y[(tc - (sx_raw >> 3)) & 63];
                    int effy = flip ? 264 - 256 + sy_raw : -sy_raw;
                    const int mx = flip ? 511 - tx : tx, my = flip ? 255 - ty : ty;
                    const int x = (mx + effx) & 511, y = (my + effy) & 255;
                    if (x < VIS_X0 || x >= VIS_X0 + W || y < VIS_Y0 || y >= VIS_Y0 + H) continue;
                    M.pens[y - VIS_Y0][x - VIS_X0] = (uint16_t)(pal + pen);
                    M.pri[y - VIS_Y0][x - VIS_X0] |= prio;
                }
            }
        }
}

/* The K051316 layer: MAME's zoom_draw and draw_roz (7 bpp, 32x32 tiles of 16x16, pen 0 transparent). */
static int zoom_pixel(uint32_t tx, uint32_t ty, int *pen)
{
    const int idx = (int)((ty >> 4) * 32 + (tx >> 4));
    int code = S.zoom_ram[idx];
    const int color = S.zoom_ram[idx + 0x400];
    int px = (int)(tx & 15), py = (int)(ty & 15);
    if (S.zoom_flipx && (color & 0x40)) px = 15 - px;
    if (S.zoom_flipy && (color & 0x80)) py = 15 - py;
    code |= (color & 7) << 8;
    const int p = M.rom.zoom[((uint32_t)code * 256 + py * 16 + px) & (uint32_t)(M.rom.zoom_size - 1)] & 0x7f;
    if (!p) return 0;
    *pen = (6 + ((color & 8) >> 3)) * 128 + p;
    return 1;
}

static void draw_k051316(uint8_t prio)
{
    uint32_t startx = 256u * (uint32_t)(int32_t)(int16_t)(256 * S.zoom_ctrl[0] + S.zoom_ctrl[1]);
    const int32_t incxx = (int16_t)(256 * S.zoom_ctrl[2] + S.zoom_ctrl[3]);
    const int32_t incyx = (int16_t)(256 * S.zoom_ctrl[4] + S.zoom_ctrl[5]);
    uint32_t starty = 256u * (uint32_t)(int32_t)(int16_t)(256 * S.zoom_ctrl[6] + S.zoom_ctrl[7]);
    const int32_t incxy = (int16_t)(256 * S.zoom_ctrl[8] + S.zoom_ctrl[9]);
    const int32_t incyy = (int16_t)(256 * S.zoom_ctrl[10] + S.zoom_ctrl[11]);
    startx -= (uint32_t)(16 * incyx);
    starty -= (uint32_t)(16 * incyy);
    startx -= (uint32_t)(-7 * incxx);
    starty -= (uint32_t)(-7 * incxy);
    startx <<= 5; starty <<= 5;
    const uint32_t ixx = (uint32_t)incxx << 5, ixy = (uint32_t)incxy << 5, iyx = (uint32_t)incyx << 5, iyy = (uint32_t)incyy << 5;
    if (ixx == 0x10000 && ixy == 0 && iyx == 0 && iyy == 0x10000 && !S.zoom_wrap) {
        /* MAME draws this case as a plain scrolled (and so wrapping) tilemap. */
        const int scx = (int)((int32_t)startx >> 16), scy = (int)((int32_t)starty >> 16);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                int pen;
                if (zoom_pixel((uint32_t)(x + VIS_X0 + scx) & 511, (uint32_t)(y + VIS_Y0 + scy) & 511, &pen)) {
                    M.pens[y][x] = (uint16_t)pen; M.pri[y][x] |= prio;
                }
            }
        return;
    }
    startx += VIS_X0 * ixx + VIS_Y0 * iyx;
    starty += VIS_X0 * ixy + VIS_Y0 * iyy;
    for (int y = 0; y < H; y++) {
        uint32_t cx = startx, cy = starty;
        for (int x = 0; x < W; x++, cx += ixx, cy += ixy) {
            int pen;
            if (S.zoom_wrap) {
                if (!zoom_pixel((cx >> 16) & 511, (cy >> 16) & 511, &pen)) continue;
            } else {
                if (cx >= (512u << 16) || cy >= (512u << 16)) continue;
                if (!zoom_pixel(cx >> 16, cy >> 16, &pen)) continue;
            }
            M.pens[y][x] = (uint16_t)pen; M.pri[y][x] |= prio;
        }
        startx += iyx; starty += iyy;
    }
}

/* MAME's PIXEL_OP_REBASE_TRANSTABLE16_PRIORITY with DRAWMODE_SHADOW for pen 15 when the sprite casts a shadow. */
static inline void sprite_pixel(int x, int y, int pen, int pal, uint32_t pmask, int shadow)
{
    uint8_t *pri = &M.pri[y][x];
    if (!pen) return;
    if (pen == 15 && shadow) {
        if (!(*pri & 0x80) && !((1u << (*pri & 0x1f)) & pmask)) {
            if (!(M.pens[y][x] & 0x8000)) M.pens[y][x] |= 0x800;
            *pri |= 0x80;
        }
        return;
    }
    if (!((1u << (*pri & 0x1f)) & pmask)) M.pens[y][x] = (uint16_t)(pal + pen);
    *pri = 31;
}

static void draw_sprite_tile(int code, int pal, int flipx, int flipy, int sx, int sy, uint32_t scalex, uint32_t scaley,
                             uint32_t pmask, int shadow)
{
    const uint8_t *gfx = M.sprites + (size_t)((uint32_t)code % M.sprite_count) * 256;
    const int minx = VIS_X0, maxx = VIS_X0 + W - 1, miny = VIS_Y0, maxy = VIS_Y0 + H - 1;
    pmask |= 1u << 31;
    if (scalex == 0x10000 && scaley == 0x10000) {
        for (int y = 0; y < 16; y++) {
            const int dy = sy + y;
            if (dy < miny || dy > maxy) continue;
            const uint8_t *src = gfx + (flipy ? 15 - y : y) * 16;
            for (int x = 0; x < 16; x++) {
                const int dx = sx + x;
                if (dx < minx || dx > maxx) continue;
                sprite_pixel(dx - VIS_X0, dy - VIS_Y0, src[flipx ? 15 - x : x], pal, pmask, shadow);
            }
        }
        return;
    }
    /* drawgfxzoom_core */
    const uint32_t dstwidth = (scalex * 16 + 0x8000) >> 16, dstheight = (scaley * 16 + 0x8000) >> 16;
    if (dstwidth < 1 || dstheight < 1) return;
    int32_t ddx = (int32_t)((16u << 16) / dstwidth), ddy = (int32_t)((16u << 16) / dstheight);
    int destx = sx, desty = sy;
    int destendx = destx + (int)dstwidth - 1, destendy = desty + (int)dstheight - 1;
    int32_t srcx = 0, srcy = 0;
    if (destx > maxx || destendx < minx || desty > maxy || destendy < miny) return;
    if (destx < minx) { srcx = (minx - destx) * ddx; destx = minx; }
    if (destendx > maxx) destendx = maxx;
    if (desty < miny) { srcy = (miny - desty) * ddy; desty = miny; }
    if (destendy > maxy) destendy = maxy;
    if (flipx) { srcx = (int32_t)(dstwidth - 1) * ddx - srcx; ddx = -ddx; }
    if (flipy) { srcy = (int32_t)(dstheight - 1) * ddy - srcy; ddy = -ddy; }
    for (int y = desty; y <= destendy; y++, srcy += ddy) {
        const uint8_t *src = gfx + (srcy >> 16) * 16;
        int32_t cx = srcx;
        for (int x = destx; x <= destendx; x++, cx += ddx)
            sprite_pixel(x - VIS_X0, y - VIS_Y0, src[cx >> 16], pal, pmask, shadow);
    }
}

/* K051960 sprites, front to back through the priority buffer (MAME's k051960_sprites_draw with max_priority -1). */
static void draw_k051960(void)
{
    static const int xoffset[8] = {0, 1, 4, 5, 16, 17, 20, 21};
    static const int yoffset[8] = {0, 2, 8, 10, 32, 34, 40, 42};
    static const int width[8] = {1, 2, 1, 2, 4, 2, 4, 8};
    static const int height[8] = {1, 1, 2, 2, 2, 4, 4, 8};
    static const uint8_t zoomy_table[0x40] = {
        0x00, 0x01, 0x03, 0x05, 0x07, 0x09, 0x0a, 0x0c, 0x0e, 0x0f, 0x11, 0x12, 0x14, 0x15, 0x16, 0x18,
        0x19, 0x1a, 0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29,
        0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2e, 0x2f, 0x30, 0x31, 0x31, 0x32, 0x33, 0x34, 0x34, 0x35, 0x36,
        0x36, 0x37, 0x38, 0x38, 0x39, 0x39, 0x3a, 0x3b, 0x3b, 0x3c, 0x3c, 0x3d, 0x3d, 0x3e, 0x3e, 0x3f};
    int sorted[128];
    const uint8_t *buf = S.spr_buf;
    for (int i = 0; i < 128; i++) sorted[i] = -1;
    for (int offs = 0; offs < 0x400; offs += 8)
        if (buf[offs] & 0x80) sorted[(buf[offs] & 0x7f) ^ 0x7f] = offs;
    for (int pc = 0; pc < 128; pc++) {
        const int offs = sorted[pc];
        if (offs < 0) continue;
        int code = buf[offs + 2] + ((buf[offs + 1] & 0x1f) << 8);
        int color = buf[offs + 3];
        const int shadow = !(S.shadow_config & 4) && ((S.shadow_config & 2) || (color & 0x80));
        uint32_t pmask = 0;
        if (color & 0x10) pmask |= 0xf0f0;      /* GFX_PMASK_4: under the zoom layer */
        if (~color & 0x40) pmask |= 0xcccc;     /* GFX_PMASK_2: under A */
        if (color & 0x20) pmask |= 0xaaaa;      /* GFX_PMASK_1: under B */
        color = 16 + (color & 0x0f);
        const int size = (buf[offs + 1] & 0xe0) >> 5, w = width[size], h = height[size];
        if (w >= 2) code &= ~0x01;
        if (h >= 2) code &= ~0x02;
        if (w >= 4) code &= ~0x04;
        if (h >= 4) code &= ~0x08;
        if (w >= 8) code &= ~0x10;
        if (h >= 8) code &= ~0x20;
        int ox = (256 * buf[offs + 6] + buf[offs + 7]) & 0x1ff;
        int oy = 256 - ((256 * buf[offs + 4] + buf[offs + 5]) & 0x1ff);
        int flipx = buf[offs + 6] & 2, flipy = buf[offs + 4] & 2;
        int zoomx = (buf[offs + 6] & 0xfc) >> 2;
        zoomx = 0x10000 / 128 * (128 - zoomx);
        int zoomy = (buf[offs + 4] & 0xfc) >> 2;
        zoomy = 128 - zoomy_table[zoomy];
        for (int i = 0; i < 3; i++)
            if (h <= (1 << i)) zoomy = (zoomy + 1) / 2;
        zoomy *= 8 / h;
        zoomy = 0x10000 / 128 * zoomy;
        if (S.spr_control & 8) {
            ox = 512 - (zoomx * w >> 12) - ox;
            oy = 256 - (zoomy * h >> 12) - oy;
            flipx = !flipx;
            flipy = !flipy;
        }
        const int pal = color * 16;
        if (zoomx == 0x10000 && zoomy == 0x10000) {
            for (int y = 0; y < h; y++) {
                const int sy = oy + 16 * y;
                for (int x = 0; x < w; x++) {
                    int c = code + (flipx ? xoffset[w - 1 - x] : xoffset[x]) + (flipy ? yoffset[h - 1 - y] : yoffset[y]);
                    const int sx = ox + 16 * x;
                    draw_sprite_tile(c, pal, flipx, flipy, (sx & 0x1ff) - 96, sy, 0x10000, 0x10000, pmask, shadow);
                }
            }
        } else {
            for (int y = 0; y < h; y++) {
                const int sy = oy + ((zoomy * y + (1 << 11)) >> 12);
                const int zh = (oy + ((zoomy * (y + 1) + (1 << 11)) >> 12)) - sy;
                for (int x = 0; x < w; x++) {
                    int c = code + (flipx ? xoffset[w - 1 - x] : xoffset[x]) + (flipy ? yoffset[h - 1 - y] : yoffset[y]);
                    const int sx = ox + ((zoomx * x + (1 << 11)) >> 12);
                    const int zw = (ox + ((zoomx * (x + 1) + (1 << 11)) >> 12)) - sx;
                    draw_sprite_tile(c, pal, flipx, flipy, (sx & 0x1ff) - 96, sy,
                                     (uint32_t)(zw << 16) / 16, (uint32_t)(zh << 16) / 16, pmask, shadow);
                }
            }
        }
    }
}

static inline uint32_t pal5(int v) { return (uint32_t)((v << 3) | (v >> 2)); }

/* ajax_state::screen_update, then the palette (xBGR_555 big-endian words; shadows x0.6 as MAME's default). */
static void render_frame(void)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) { M.pens[y][x] = 0x8000; M.pri[y][x] = 0; }
    draw_k052109_layer(2, 1);
    if (S.priority) { draw_k051316(4); draw_k052109_layer(1, 2); }
    else { draw_k052109_layer(1, 2); draw_k051316(4); }
    draw_k051960();
    draw_k052109_layer(0, 0);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const uint16_t p = M.pens[y][x];
            uint32_t rgb = 0;
            if (!(p & 0x8000)) {
                const int n = p & 0x7ff;
                const int v = (S.palette[n * 2] << 8) | S.palette[n * 2 + 1];
                int r = (int)pal5(v & 31), g = (int)pal5((v >> 5) & 31), b = (int)pal5((v >> 10) & 31);
                if (p & 0x800) { r = (int)((float)r * 0.6f); g = (int)((float)g * 0.6f); b = (int)((float)b * 0.6f); }
                rgb = (uint32_t)((r << 16) | (g << 8) | b);
            }
            M.framebuffer[y * W + x] = rgb;
        }
}

const uint32_t *ajax_framebuffer(void) { return M.framebuffer; }

/* ------------------------------------------------------------------------------------------------ frame */

static void vblank_start(void)
{
    render_frame();
    /* K051960 */
    if (S.spr_control & 1) S.kon.irq = 1;
    if (!(S.spr_control & 0x10)) {
        int active = 0;
        memcpy(S.spr_buf, S.spr_ram, sizeof S.spr_buf);
        for (int i = 0; i < 0x400; i += 8) active += (S.spr_buf[i] >> 7) & 1;
        /* (active * 32 + (128 - active) * 18) * 4 ticks of 24 MHz, in 3 MHz main CPU cycles */
        S.sprite_busy_until = S.kon.cycles + (uint64_t)((active * 32 + (128 - active) * 18) * 4) / 8;
    }
    /* K052109 */
    if (S.irq_control & 4) S.h63.irq = 1;
}

static void run_line(void)
{
    S.lines_total++;
    kon_run(&S.kon, 192);
    h63_run(&S.h63, 192);
    S.z80_target = S.lines_total * (uint64_t)M.board.z80_clock * 384u / 6000000u;
    while (S.z80_cycles < S.z80_target) {
        const unsigned used = z80_step(&Z);
        if (!used) break;
        S.z80_cycles += used;
    }
}

void ajax_run_frame(void)
{
    int drawn = 0;
    do {
        if (S.line == VBLANK_END) k052109_update_scroll();
        if (S.line == VBLANK_START) { vblank_start(); drawn = 1; }
        run_line();
        S.line = (S.line + 1) % LINES;
    } while (!drawn || S.line != VBLANK_START);
    audio_render_to(S.z80_target);
    memcpy(M.audio_frame, M.audio, (size_t)S.audio_frames * 2 * sizeof(int16_t));
    S.audio_frame_count = S.audio_frames;
    S.audio_frames = 0;
    S.frame_number++;
}

uint64_t ajax_frame_number(void) { return S.frame_number; }

/* ------------------------------------------------------------------------------------------------ ports */

void ajax_set_port(int port, uint8_t value) { if (port >= 0 && port < AJAX_PORTS) g_ports[port] = value; }

uint8_t ajax_port_default(int port)
{
    switch (port) {
    case AJAX_DSW1: return 0xff;
    case AJAX_DSW2: return 0x5a;           /* 3 lives, upright, 30000 150000, normal, demo sounds on */
    case AJAX_DSW3: return 0xff;
    default: return 0xff;
    }
}

/* ------------------------------------------------------------------------------------------------ hashes */

static uint64_t fnv(uint64_t hash, const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0; i < size; i++) { hash ^= bytes[i]; hash *= 0x100000001b3ull; }
    return hash;
}

void ajax_cpu_state_get(ajax_cpu_state *s)
{
    memset(s, 0, sizeof *s);
    s->main_pc = S.kon.pc; s->main_s = S.kon.s; s->main_u = S.kon.u; s->main_x = S.kon.x; s->main_y = S.kon.y;
    s->main_a = S.kon.a; s->main_b = S.kon.b; s->main_cc = S.kon.cc; s->main_dp = S.kon.dp;
    s->sub_pc = S.h63.pc; s->sub_s = S.h63.s; s->sub_u = S.h63.u; s->sub_x = S.h63.x; s->sub_y = S.h63.y;
    s->sub_a = S.h63.a; s->sub_b = S.h63.b; s->sub_cc = S.h63.cc; s->sub_dp = S.h63.dp;
    s->z80_pc = Z.pc; s->z80_sp = Z.sp; s->z80_af = Z.af; s->z80_bc = Z.bc; s->z80_de = Z.de; s->z80_hl = Z.hl;
    s->main_bank = S.main_bank; s->sub_bank = S.sub_bank;
}

static uint64_t cpu_regs_hash(uint64_t h, const M6x09 *c)
{
    const uint16_t w[] = {c->a, c->b, c->e, c->f, c->x, c->y, c->u, c->s, c->pc, c->v, c->dp, c->cc, c->md,
                          (uint16_t)c->irq, (uint16_t)c->firq, (uint16_t)c->firq_hold, (uint16_t)c->cwai, (uint16_t)c->sync};
    h = fnv(h, w, sizeof w);
    return fnv(h, &c->cycles, sizeof c->cycles);
}

uint64_t ajax_cpu_hash(void)
{
    uint64_t h = 0xcbf29ce484222325ull;
    const uint16_t z[] = {Z.pc, Z.sp, Z.ix, Z.iy, Z.af, Z.bc, Z.de, Z.hl, Z.a_f_, Z.b_c_, Z.d_e_, Z.h_l_,
                          (uint16_t)((Z.i << 8) | Z.interrupt_mode), (uint16_t)(Z.iff1 | (Z.iff2 << 1) | (Z.halted << 2))};
    h = cpu_regs_hash(h, &S.kon);
    h = cpu_regs_hash(h, &S.h63);
    h = fnv(h, z, sizeof z);
    return fnv(h, &S.z80_cycles, sizeof S.z80_cycles);
}

uint64_t ajax_ram_hash(void)
{
    uint64_t h = 0xcbf29ce484222325ull;
    h = fnv(h, S.main_ram, sizeof S.main_ram);
    h = fnv(h, S.shared, sizeof S.shared);
    h = fnv(h, S.palette, sizeof S.palette);
    h = fnv(h, S.spr_ram, sizeof S.spr_ram);
    h = fnv(h, S.k052109, sizeof S.k052109);
    h = fnv(h, S.zoom_ram, sizeof S.zoom_ram);
    h = fnv(h, S.z80_ram, sizeof S.z80_ram);
    return h;
}

uint64_t ajax_image_hash(void) { return fnv(0xcbf29ce484222325ull, M.framebuffer, sizeof M.framebuffer); }
uint64_t ajax_pcm_hash(void) { return S.pcm_hash; }

void ajax_fallback_report(FILE *file)
{
    fprintf(file, "\"fallbacks\": {\"main\": ");
    kon_fallback_json(file);
    fprintf(file, ", \"sub\": ");
    h63_fallback_json(file);
    fprintf(file, ", \"z80\": ");
    rr_ajax_z80_fallback_json(file);
    fprintf(file, "}");
}

/* ------------------------------------------------------------------------------------------------ states */

#define STATE_MAGIC 0x4a41584155ull          /* "UAXAJ" */
typedef struct StateHeader { uint64_t magic; uint32_t state_size, z80_size, ym_size, pad; } StateHeader;

size_t ajax_state_save(uint8_t *buffer, size_t capacity)
{
    const size_t ym = ajax_ym_save(NULL, 0);
    const size_t need = sizeof(StateHeader) + sizeof S + sizeof Z + ym;
    if (!buffer) return need;
    if (capacity < need) return 0;
    StateHeader h = {STATE_MAGIC, (uint32_t)sizeof S, (uint32_t)sizeof Z, (uint32_t)ym, 0};
    memcpy(buffer, &h, sizeof h);
    memcpy(buffer + sizeof h, &S, sizeof S);
    memcpy(buffer + sizeof h + sizeof S, &Z, sizeof Z);
    if (ajax_ym_save(buffer + sizeof h + sizeof S + sizeof Z, ym) != ym) return 0;
    return need;
}

int ajax_state_load(const uint8_t *buffer, size_t size)
{
    StateHeader h;
    z80 saved = Z;
    if (!buffer || size < sizeof h) return 0;
    memcpy(&h, buffer, sizeof h);
    if (h.magic != STATE_MAGIC || h.state_size != sizeof S || h.z80_size != sizeof Z
        || size != sizeof h + sizeof S + sizeof Z + h.ym_size)
        return 0;
    if (!ajax_ym_load(buffer + sizeof h + sizeof S + sizeof Z, h.ym_size)) return 0;
    memcpy(&S, buffer + sizeof h, sizeof S);
    memcpy(&Z, buffer + sizeof h + sizeof S, sizeof Z);
    Z.read_byte = saved.read_byte; Z.write_byte = saved.write_byte;
    Z.port_in = saved.port_in; Z.port_out = saved.port_out; Z.userdata = saved.userdata;
    return 1;
}

/* ------------------------------------------------------------------------------------------------ board text */

int ajax_board_parse(ajax_board *board, const char *text, char *error, size_t error_size)
{
    const char *p = text;
    int have_set = 0;
    if (!board || !text) { if (error && error_size) snprintf(error, error_size, "no board text"); return -1; }
    memset(board, 0, sizeof *board);
    board->main_clock = 3000000; board->sub_clock = 3000000; board->z80_clock = 3579545; board->rotation = 90;
    while (*p) {
        char key[32], val[64];
        int n = 0;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (*p == '#') { while (*p && *p != '\n') p++; continue; }
        if (!*p) break;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && n < (int)sizeof key - 1) key[n++] = *p++;
        key[n] = 0;
        while (*p == ' ' || *p == '\t') p++;
        n = 0;
        while (*p && *p != '\r' && *p != '\n' && n < (int)sizeof val - 1) val[n++] = *p++;
        val[n] = 0;
        while (*p && *p != '\n') p++;
        if (!strcmp(key, "set")) { snprintf(board->set, sizeof board->set, "%s", val); have_set = 1; }
        else if (!strcmp(key, "main_clock")) board->main_clock = (uint32_t)strtoul(val, NULL, 10);
        else if (!strcmp(key, "sub_clock")) board->sub_clock = (uint32_t)strtoul(val, NULL, 10);
        else if (!strcmp(key, "z80_clock")) board->z80_clock = (uint32_t)strtoul(val, NULL, 10);
        else if (!strcmp(key, "rotation")) board->rotation = atoi(val);
    }
    if (!have_set) { if (error && error_size) snprintf(error, error_size, "board.txt has no set"); return -1; }
    return 0;
}

/* ------------------------------------------------------------------------------------------------ init */

static void cpu_reset(M6x09 *c, uint8_t (*rd)(uint16_t))
{
    memset(c, 0, sizeof *c);
    c->cc = CC_I | CC_F;
    c->pc = (uint16_t)((rd(0xfffe) << 8) | rd(0xffff));
}

void ajax_reset(void)
{
    memset(&S, 0, sizeof S);
    S.rng = 0x1234567u;
    for (int chip = 0; chip < 2; chip++) {
        S.pcm[chip].ch[0].counter = S.pcm[chip].ch[1].counter = 0x1000;
        S.pcm[chip].ch[0].vol[0] = 255; S.pcm[chip].ch[1].vol[1] = 255;
    }
    cpu_reset(&S.kon, ajax_main_read);
    cpu_reset(&S.h63, ajax_sub_read);
    z80_reset(&Z);
    ajax_ym_reset();
    memset(M.framebuffer, 0, sizeof M.framebuffer);
}

int ajax_init(const ajax_board *board, const ajax_regions *regions)
{
    if (!board || !regions) return -1;
    if (regions->maincpu_size < 0x20000 || regions->sub_size < 0x18000 || regions->audiocpu_size < 0x8000
        || regions->tiles_size < 0x20 || regions->sprites_size < 0x80 || regions->zoom_size < 0x100
        || regions->pcm1_size < 0x20000 || regions->pcm2_size < 0x20000)
        return -1;
    M.board = *board;
    M.rom = *regions;
    decode_gfx();
    if (!M.tiles || !M.sprites) return -1;
    z80_init(&Z);
    Z.read_byte = z80_bus_read;
    Z.write_byte = z80_bus_write;
    Z.port_in = z80_port_in;
    Z.port_out = z80_port_out;
    Z.userdata = NULL;
    for (int p = 0; p < AJAX_PORTS; p++) g_ports[p] = ajax_port_default(p);
    M.inited = 1;
    ajax_reset();
    return 0;
}

void ajax_shutdown(void)
{
    free(M.tiles); free(M.sprites);
    M.tiles = M.sprites = NULL;
    M.inited = 0;
}
