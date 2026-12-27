/* Main CPU (Konami 052001) run loop; see ajax_cpu_run.inc. */
#include <stdio.h>
#include "kon_cpu.h"
#include "ajax_machine.h"
#define CPU kon
#define CODE_OFFSET ajax_main_code_offset
#define REGION_SIZE 0x20000u
#define NATIVE_COUNT rr_ajax_native_main
#define INTERP_COUNT rr_ajax_interpreted_main
#include "ajax_cpu_run.inc"

/* Opcodes the 052001 does not decode: MAME's konami core logs them and goes on with the next byte. */
void kon_illegal(M6x09 *c, uint16_t opcode)
{
    static int reported;
    if (reported < 8) { fprintf(stderr, "[main] illegal opcode %02x at %04x\n", opcode, (unsigned)(c->pc - 1)); reported++; }
}
