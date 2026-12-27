/* HD6309 (6809 emulation mode) helpers on top of m6x09_ops.h: TFR/EXG with the 6309's register file, CWAI and the
 * software interrupts. After MAME's hd6309.cpp / hd6309.lst / base6x09.lst (BSD-3-Clause, Nathan Woods). Needs RD/WR. */
#ifndef HD6309_OPS_H
#define HD6309_OPS_H
#include "m6x09_ops.h"

/* 0 D, 1 X, 2 Y, 3 U, 4 S, 5 PC, 6 W, 7 V, 8 A, 9 B, A CC, B DP, C/D zero, E E, F F; an 8-bit register reads as its
 * value in both bytes (MAME hd6309 read_exgtfr_register). */
static inline uint16_t h_reg_read(M6x09 *c, uint8_t r)
{
    switch (r & 0x0f) {
    case 0: return M_D(c);
    case 1: return c->x;
    case 2: return c->y;
    case 3: return c->u;
    case 4: return c->s;
    case 5: return c->pc;
    case 6: return M_W(c);
    case 7: return c->v;
    case 8: return (uint16_t)(c->a << 8 | c->a);
    case 9: return (uint16_t)(c->b << 8 | c->b);
    case 10: return (uint16_t)(c->cc << 8 | c->cc);
    case 11: return (uint16_t)(c->dp << 8 | c->dp);
    case 14: return (uint16_t)(c->e << 8 | c->e);
    case 15: return (uint16_t)(c->f << 8 | c->f);
    default: return 0;
    }
}
static inline void h_reg_write(M6x09 *c, uint8_t r, uint16_t v)
{
    switch (r & 0x0f) {
    case 0: m_setd(c, v); break;
    case 1: c->x = v; break;
    case 2: c->y = v; break;
    case 3: c->u = v; break;
    case 4: c->s = v; break;
    case 5: c->pc = v; break;
    case 6: m_setw(c, v); break;
    case 7: c->v = v; break;
    case 8: c->a = (uint8_t)(v >> 8); break;
    case 9: c->b = (uint8_t)v; break;
    case 10: c->cc = (uint8_t)v; break;
    case 11: c->dp = (uint8_t)(v >> 8); break;
    case 14: c->e = (uint8_t)(v >> 8); break;
    case 15: c->f = (uint8_t)v; break;
    default: break;
    }
}
static inline void h_tfr(M6x09 *c, uint8_t p) { h_reg_write(c, p, h_reg_read(c, (uint8_t)(p >> 4))); }
static inline void h_exg(M6x09 *c, uint8_t p)
{
    uint16_t r1 = h_reg_read(c, (uint8_t)(p >> 4)), r2 = h_reg_read(c, p);
    h_reg_write(c, (uint8_t)(p >> 4), r2);
    h_reg_write(c, p, r1);
}
/* CWAI: mask, push the entire state, then wait (the run loop takes the next interrupt without pushing again). */
static inline void h_cwai(M6x09 *c, uint8_t mask)
{
    c->cc &= mask;
    c->cc |= CC_E;
    m_pshs(c, 0xff);
    c->cwai = 1;
}
/* SWI/SWI2/SWI3: entire state, then the vector (SWI also masks IRQ and FIRQ). */
static inline void h_swi(M6x09 *c, uint16_t vector, uint8_t mask)
{
    c->cc |= CC_E;
    c->icount -= 2;
    m_pshs(c, 0xff);
    c->cc |= mask;
    c->pc = RD16(vector);
    c->icount -= 4;
}
#endif
