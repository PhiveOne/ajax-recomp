/* Konami 052001 extensions on top of m6x09_ops.h: EXG/TFR with Konami's register numbering, LMUL, DIVX, the block
 * move/set instructions and the 16-bit shifts by a count. After MAME's konami.cpp / konami.lst (BSD-3-Clause,
 * Nathan Woods). Needs RD/WR. */
#ifndef KONAMI_OPS_H
#define KONAMI_OPS_H
#include "m6x09_ops.h"

/* Konami EXG/TFR registers: 0 A (read as 0x10xx), 1 D (written as B), 2 X, 3 Y, 4 DP (not modelled), 5 U, 6 S, 7 PC. */
static inline uint16_t k_reg_read(M6x09 *c, uint8_t r)
{
    switch (r & 7) {
    case 0: return (uint16_t)(c->a | 0x1000);
    case 1: return M_D(c);
    case 2: return c->x;
    case 3: return c->y;
    case 4: return 0;
    case 5: return c->u;
    case 6: return c->s;
    default: return c->pc;
    }
}
static inline void k_reg_write(M6x09 *c, uint8_t r, uint16_t v)
{
    switch (r & 7) {
    case 0: c->a = (uint8_t)v; break;
    case 1: c->b = (uint8_t)v; break;
    case 2: c->x = v; break;
    case 3: c->y = v; break;
    case 4: break;
    case 5: c->u = v; break;
    case 6: c->s = v; break;
    default: c->pc = v; break;
    }
}
/* Bit 7 of the postbyte tells TFR (set: low register into high register) from EXG. */
static inline void k_exgtfr(M6x09 *c, uint8_t p)
{
    uint16_t reg = k_reg_read(c, p);
    if (!(p & 0x80)) {
        uint16_t reg2 = k_reg_read(c, (uint8_t)(p >> 4));
        k_reg_write(c, p, reg2);
        c->icount -= 1;
    }
    k_reg_write(c, (uint8_t)(p >> 4), reg);
}
static inline void k_lmul(M6x09 *c)
{
    uint32_t r = (uint32_t)c->x * c->y;
    c->x = (uint16_t)(r >> 16);
    c->y = (uint16_t)r;
    c->cc = (uint8_t)((c->cc & ~(CC_Z | CC_C)) | (r == 0 ? CC_Z : 0) | ((r & 0x8000) ? CC_C : 0));
}
static inline void k_divx(M6x09 *c)
{
    uint16_t result = 0;
    uint8_t remainder = 0;
    if (c->b) { result = (uint16_t)(c->x / c->b); remainder = (uint8_t)(c->x % c->b); }
    c->x = m_f16(c, CC_Z, 0, result, result);
    c->b = remainder;
    c->cc = (uint8_t)((c->cc & ~CC_C) | ((result & 0x80) ? CC_C : 0));
}
static inline void k_move(M6x09 *c) { uint8_t t = RD(c->y); c->y++; WR(c->x, t); c->x++; c->u--; }
static inline void k_bmove(M6x09 *c)
{
    while (c->u) { uint8_t t = RD(c->y); c->y++; WR(c->x, t); c->x++; c->u--; c->icount -= 2; }
}
static inline void k_bset(M6x09 *c) { while (c->u) { WR(c->x, c->a); c->x++; c->u--; c->icount -= 2; } }
static inline void k_bsetw(M6x09 *c)
{
    while (c->u) { WR(c->x, c->a); c->x++; WR(c->x, c->b); c->x++; c->u--; c->icount -= 3; }
}
/* LSRD/RORD/ASRD/ASLD/ROLD by a count: (count & 15) single shifts, one cycle each (MAME's `while (m_bcount-- & 0xf)`). */
#define K_SHIFTN(name, one) \
    static inline uint16_t name(M6x09 *c, uint16_t v, uint8_t n) \
    { for (n &= 0x0f; n; n--) { v = one(c, v); c->icount -= 1; } return v; }
K_SHIFTN(k_lsrn, m_lsr16)
K_SHIFTN(k_rorn, m_ror16)
K_SHIFTN(k_asrn, m_asr16)
K_SHIFTN(k_asln, m_asl16)
K_SHIFTN(k_roln, m_rol16)
#endif
