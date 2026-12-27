/* The Konami 052001 main CPU of the Ajax board: its bus (ajax_machine.c), the shared 6809-family helpers and the
 * Konami extensions. Included by the generated interpreter (kon_interp.c) and native steps (kon_steps_*.c). */
#ifndef KON_CPU_H
#define KON_CPU_H
#include <stdint.h>
uint8_t ajax_main_read(uint16_t address);
void ajax_main_write(uint16_t address, uint8_t value);
#define RD(a) ajax_main_read((uint16_t)(a))
#define WR(a, v) ajax_main_write((uint16_t)(a), (uint8_t)(v))
#include "m6x09_ops.h"
#include "konami_ops.h"
typedef void (*AjaxStep)(M6x09 *);
void kon_interp_one(M6x09 *c);
void kon_illegal(M6x09 *c, uint16_t opcode);
/* Generated (kon_steps_index.c): the native step of each main-CPU ROM offset (the 0x20000-byte "maincpu" region), or NULL. */
extern AjaxStep const kon_native[0x20000];
#endif
