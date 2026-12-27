/* The 6809-family run loop shared by the main (Konami 052001) and sub (HD6309E) CPUs, included by kon_run.c and
 * h63_run.c with CPU (kon/h63), CODE_OFFSET, REGION_SIZE, NATIVE_COUNT and INTERP_COUNT defined. At every instruction
 * boundary it takes a pending interrupt (FIRQ before IRQ, as MAME's m6809 dispatch does), then runs the ROM
 * instruction's translated step, or the reference interpreter for RAM code, uncovered ROM and --reference runs. */
#define CAT2(a, b) a##b
#define CAT(a, b) CAT2(a, b)
#define FN(name) CAT(CPU, name)

static uint8_t FN(_seen)[REGION_SIZE / 8];
static uint32_t FN(_seen_count);
static uint64_t FN(_ram_interpreted);

/* Take the FIRQ or IRQ that is pending and unmasked: 1 when one was taken. */
static int FN(_take_interrupt)(M6x09 *c)
{
    const int firq = (c->firq || c->firq_hold) && !(c->cc & CC_F);
    const int irq = (c->irq || c->irq_hold) && !(c->cc & CC_I);
    if (!firq && !irq) return 0;
    if (c->cwai) {
        /* CWAI already pushed the entire state (E set): mask and vector only. */
        c->cwai = 0;
        c->cc |= firq ? (CC_F | CC_I) : CC_I;
        c->pc = RD16(firq ? 0xfff6 : 0xfff8);
        c->icount -= 4;
    } else if (firq) {
        m_interrupt(c, 0xfff6, 0, CC_F | CC_I);
    } else {
        m_interrupt(c, 0xfff8, 1, CC_I);
    }
    if (firq) c->firq_hold = 0; else c->irq_hold = 0;
    return 1;
}

void FN(_run)(M6x09 *c, int cycles)
{
    c->icount += cycles;
    while (c->icount > 0) {
        const int before = c->icount;
        if (c->sync) {
            /* SYNC: wait for any interrupt line; a masked one just ends the wait. */
            if (c->firq || c->firq_hold || c->irq || c->irq_hold) c->sync = 0;
            else { c->cycles += (uint64_t)c->icount; c->icount = 0; break; }
        }
        if (FN(_take_interrupt)(c)) { c->cycles += (uint64_t)(before - c->icount); continue; }
        if (c->cwai) { c->cycles += (uint64_t)c->icount; c->icount = 0; break; }
        uint32_t offset;
        const int in_rom = CODE_OFFSET(c->pc, &offset);
        AjaxStep step = (in_rom && !rr_ajax_force_reference) ? FN(_native)[offset] : NULL;
        if (step) {
            ++NATIVE_COUNT;
            step(c);
        } else {
            ++INTERP_COUNT;
            if (!in_rom) ++FN(_ram_interpreted);
            else if (!(FN(_seen)[offset >> 3] & (1u << (offset & 7)))) {
                FN(_seen)[offset >> 3] |= (uint8_t)(1u << (offset & 7));
                ++FN(_seen_count);
            }
            FN(_interp_one)(c);
        }
        c->cycles += (uint64_t)(before - c->icount);
    }
}

/* The interpreted ROM offsets since start, as a JSON array (refine roots). */
void FN(_fallback_json)(FILE *file)
{
    int first = 1;
    fprintf(file, "{\"interpreted_rom_offsets\": %u, \"ram_instructions\": %llu, \"offsets\": [",
            FN(_seen_count), (unsigned long long)FN(_ram_interpreted));
    for (uint32_t o = 0; o < REGION_SIZE; o++)
        if (FN(_seen)[o >> 3] & (1u << (o & 7))) { fprintf(file, first ? "%u" : ",%u", o); first = 0; }
    fprintf(file, "]}");
}
