/* Ajax YM2151 bridge -- ymfm::ym2151 behind a C interface (adapted from toaplanrecomp's tp011_ym.cpp). The chip's two
 * timers are counted in input clocks and advanced one output sample (64 clocks) at a time, so a run and its quick-state
 * reload render the same samples. Its IRQ and CT outputs are unconnected on the Ajax board. */
#include "ajax_ym.h"
#include "ymfm.h"
#include "ymfm_opm.h"
#include <cstring>
#include <vector>

namespace {
class ajax_ym_host : public ymfm::ymfm_interface
{
public:
    ajax_ym_host() : m_chip(*this) { clear(); }
    void ymfm_set_timer(uint32_t tnum, int32_t duration) override
    {
        if (tnum < 2) {
            m_active[tnum] = duration >= 0;
            if (duration >= 0) m_end[tnum] = m_clock + (uint64_t)duration;
        }
    }
    void ymfm_set_busy_end(uint32_t clocks) override { m_busy_end = m_clock + clocks; }
    bool ymfm_is_busy() override { return m_clock < m_busy_end; }
    void clear()
    {
        m_clock = m_busy_end = 0;
        m_active[0] = m_active[1] = 0;
        m_end[0] = m_end[1] = 0;
    }
    void reset() { m_chip.reset(); clear(); }
    void write(uint32_t offset, uint8_t data) { m_chip.write(offset, data); }
    uint8_t read(uint32_t offset) { return m_chip.read(offset); }
    void sample(int16_t *l, int16_t *r)
    {
        ymfm::ym2151::output_data o;
        m_chip.generate(&o, 1);
        o.clamp16();
        *l = (int16_t)o.data[0];
        *r = (int16_t)o.data[1];
        m_clock += 64;
        for (int t = 0; t < 2; t++)
            if (m_active[t] && m_clock >= m_end[t]) { m_active[t] = 0; m_engine->engine_timer_expired((uint32_t)t); }
    }
    size_t save(uint8_t *buffer, size_t capacity)
    {
        std::vector<uint8_t> &data = scratch();
        data.clear();
        ymfm::ymfm_saved_state state(data, true);
        m_chip.save_restore(state);
        const size_t need = data.size() + sizeof(Tail);
        if (!buffer) return need;
        if (capacity < need) return 0;
        Tail tail = {m_clock, m_busy_end, {m_end[0], m_end[1]}, {m_active[0], m_active[1]}};
        std::memcpy(buffer, data.data(), data.size());
        std::memcpy(buffer + data.size(), &tail, sizeof tail);
        return need;
    }
    int load(const uint8_t *buffer, size_t size)
    {
        if (size < sizeof(Tail)) return 0;
        std::vector<uint8_t> &data = scratch();
        data.assign(buffer, buffer + size - sizeof(Tail));
        ymfm::ymfm_saved_state state(data, false);
        m_chip.save_restore(state);
        Tail tail;
        std::memcpy(&tail, buffer + size - sizeof(Tail), sizeof tail);
        m_clock = tail.clock; m_busy_end = tail.busy_end;
        for (int t = 0; t < 2; t++) { m_end[t] = tail.end[t]; m_active[t] = tail.active[t]; }
        return 1;
    }
private:
    struct Tail { uint64_t clock, busy_end, end[2]; int32_t active[2]; };
    static std::vector<uint8_t> &scratch() { static std::vector<uint8_t> data; return data; }
    ymfm::ym2151 m_chip;
    uint64_t m_clock, m_busy_end, m_end[2];
    int32_t m_active[2];
};
ajax_ym_host g_ym;
}

extern "C" void ajax_ym_reset(void) { g_ym.reset(); }
extern "C" void ajax_ym_write(uint32_t offset, uint8_t data) { g_ym.write(offset, data); }
extern "C" uint8_t ajax_ym_read(uint32_t offset) { return g_ym.read(offset); }
extern "C" void ajax_ym_sample(int16_t *left, int16_t *right) { g_ym.sample(left, right); }
extern "C" size_t ajax_ym_save(uint8_t *buffer, size_t capacity) { return g_ym.save(buffer, capacity); }
extern "C" int ajax_ym_load(const uint8_t *buffer, size_t size) { return g_ym.load(buffer, size); }
