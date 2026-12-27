/* The HD6309E sub CPU of the Ajax board (6809 emulation mode): its bus (ajax_machine.c), the shared 6809-family helpers
 * and the 6309 register file. Included by the generated interpreter (h63_interp.c) and native steps (h63_steps_*.c). */
#ifndef H63_CPU_H
#define H63_CPU_H
#include <stdint.h>
uint8_t ajax_sub_read(uint16_t address);
void ajax_sub_write(uint16_t address, uint8_t value);
#define RD(a) ajax_sub_read((uint16_t)(a))
#define WR(a, v) ajax_sub_write((uint16_t)(a), (uint8_t)(v))
#include "m6x09_ops.h"
#include "hd6309_ops.h"
typedef void (*AjaxStep)(M6x09 *);
void h63_interp_one(M6x09 *c);
void h63_illegal(M6x09 *c, uint16_t opcode);
/* Generated (h63_steps_index.c): the native step of each sub-CPU ROM offset (the 0x18000-byte "sub" region), or NULL. */
extern AjaxStep const h63_native[0x18000];
#endif
