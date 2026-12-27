/* Sub CPU (HD6309E, 6809 emulation mode) run loop; see ajax_cpu_run.inc. */
#include <stdio.h>
#include "h63_cpu.h"
#include "ajax_machine.h"
#define CPU h63
#define CODE_OFFSET ajax_sub_code_offset
#define REGION_SIZE 0x18000u
#define NATIVE_COUNT rr_ajax_native_sub
#define INTERP_COUNT rr_ajax_interpreted_sub
#include "ajax_cpu_run.inc"

/* HD6309 illegal-instruction trap: MD bit 6, the entire state, then the vector at 0xFFF0. The recompiler leaves the
 * 6309-only opcodes out on purpose (Ajax's sub program never uses them), so reaching one also lands here. */
void h63_illegal(M6x09 *c, uint16_t opcode)
{
    static int reported;
    if (reported < 8) { fprintf(stderr, "[sub] illegal/6309-native opcode %04x near %04x\n", opcode, c->pc); reported++; }
    c->md |= 0x40;
    c->cc |= CC_E;
    m_pshs(c, 0xff);
    c->cc |= CC_I | CC_F;
    c->pc = RD16(0xfff0);
    c->icount -= 4;
}
