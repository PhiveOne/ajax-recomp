/* Native step plumbing shared by the board and the generated code: the Z80 step descriptor the patched Z80 core
 * looks up (structure from toaplanrecomp's tp011_native.h), the code views of the three CPUs and the switches. */
#ifndef AJAX_NATIVE_H
#define AJAX_NATIVE_H
#include <stdint.h>
#include "z80.h"

extern int rr_ajax_force_reference;
extern uint64_t rr_ajax_native_z80, rr_ajax_interpreted_z80;

/* Z80: structural steps keyed by sound ROM offsets; the opcode bytes are checked before a step runs. */
typedef struct { unsigned mask; uint8_t bytes[4]; unsigned (*execute)(z80 *); } RrAjaxZ80Step;
int rr_ajax_z80_code_location(uint16_t pc, uint32_t *offset);
int rr_ajax_z80_code_byte(uint16_t pc, uint8_t *byte);
void rr_ajax_z80_note_fallback(uint16_t pc);
void rr_ajax_z80_fallback_json(FILE *file);
#endif
