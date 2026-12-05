#include "../machine_compare.h"
#include "game/cmos.h"
#include "game/match_clock.h"
#include "xlat/eq.h"
#include <vector>

namespace {
using namespace wwf;
using namespace game;
namespace M = eq::mproc;
namespace P = eq::plyr;

int pause(gsp_t *c)
{
    c->r[A7] = gsp_pop(c);
    c->pc = kGspBack;
    return 1;
}

struct ClockFrame { uint32_t digits, fraction, speed; bool halt; };
constexpr ClockFrame frames[] = {
    {0x00090009, 0, 1, false},   // First second also restores the normal palette.
    {0x00010001, 8, 8, false},   // No borrow at exactly zero.
    {0x00010001, 7, 8, false},   // 11 to 10 warns.
    {0x00000001, 7, 8, false},   // 10 to 09 changes palette.
    {0x00010000, 7, 8, false},   // Last second reaches zero.
    {0x00000000, 0, 8, false},   // It remains at zero.
    {0x00020001, 0, 8, true},    // HALT freezes the clock.
};
}

int check_timing()
{
    machine::Machine original, direct;
    std::string error;
    if (!original.init("../../xlat", error) || !direct.init("../../xlat", error)) return 2;
    unsigned comparisons = 0, warnings = 0;
    for (const auto phase : {MatchClockWake::start, MatchClockWake::set_speed, MatchClockWake::tick})
        for (bool final : {false,true}) for (bool rumble : {false,true})
            for (unsigned input = 0; input < 8; ++input) {
                if (phase == MatchClockWake::tick && input >= std::size(frames)) continue;
                std::vector<int> effects[2];
                for (auto *m : {&original,&direct}) {
                    if (!m->load_state("ladder.state")) return 2;
                    const auto sym = [&](const char *name) { return m->symbol(name); };
                    auto &c = m->cpu;
                    game_ram_bytes = m->ram.data();
                    gsp_native_clear();
                    gsp_set_st(&c, 0x30);
                    c.r[SP] = eq::sys::STCKST;
                    const auto slot = sym("PRCSTR") + 24 * M::PRCSIZ;
                    c.r[A13] = slot;
                    const auto first = sym("SPRCSTR");
                    for (unsigned index = 0; index < eq::game::NUM_WRES; ++index) {
                        const auto fighter = first + index * M::SPRCSIZ;
                        wr_long(&c, sym("process_ptrs") + 32 * index, index < 2 ? fighter : 0);
                        wr_word(&c, fighter + P::PLYR_SIDE, index);
                        wr_word(&c, fighter + P::PLYRMODE, P::MODE_NORMAL);
                    }
                    wr_word(&c, sym("belt_type"), 1);
                    wr_long(&c, sym("CURRENT_LADDER"), sym("LADDER") + (eq::progress_asm::FINAL_BATTLE - (final ? 1 : 2)) * 32);
                    wr_word(&c, sym("royal_rumble"), rumble);
                    wr_word(&c, sym("PSTATUS"), input & 1 ? 1 : 3);
                    wr_word(&c, sym("NUM_OPPS"), input & 2 ? 3 : 2);
                    const auto adjustment = eq::link::ADJUSTORG + eq::audit::ADJSPEED * eq::link::ADJ_SIZE;
                    write_cmos_value(&c, adjustment, input == 7 ? UINT32_MAX : input, CmosSize::long_word);
                    wr_word(&c, sym("SOUNDSUP"), 0);
                    m->user = &effects[m == &direct];
                    m->sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };

                    uint32_t wake = sym("WRESTLE2::__blk446.loop.wake");
                    uint32_t ticks = 1;
                    auto entry = wake;
                    if (phase == MatchClockWake::start) {
                        wake = sym("WRESTLE2::match_timer.wake");
                        ticks = 2 * eq::display::TSEC;
                        entry = sym("match_timer");
                    } else if (phase == MatchClockWake::set_speed) {
                        entry = sym("WRESTLE2::match_timer.wake");
                    } else {
                        const auto [digits, fraction, speed, halt] = frames[input];
                        const auto objects = sym("OBJSTR");
                        wr_long(&c, slot + M::PDATA, objects);
                        wr_long(&c, slot + M::PDATA + 32, objects + eq::display::OBSIZ);
                        wr_long(&c, sym("match_time"), digits);
                        wr_word(&c, sym("match_time") + 32, fraction);
                        wr_word(&c, sym("HALT"), halt);
                        c.r[A10] = speed;
                    }
                    if (m == &original) {
                        if (!gsp_native_register(sym("PRCSLP"), 1, pause, "end clock wake") ||
                            !gsp_run_until(&c, entry, kGspBack) || c.r[A7] != wake || c.r[A0] != ticks) return 2;
                    } else {
                        bind_match_timer({sym,error});
                        if (!error.empty()) return 2;
                        const auto next = advance_match_clock(&c, phase, slot, current_process_locals(&c));
                        if (!next || next->wake != wake || next->ticks != ticks ||
                            next->locals.a8 != original.cpu.r[A8] || next->locals.a9 != original.cpu.r[A9] ||
                            next->locals.a10 != original.cpu.r[A10] || next->locals.a11 != original.cpu.r[A11]) {
                            std::fprintf(stderr, "clock phase %u input %u final %d rumble %d returned a different wake or local\n",
                                         unsigned(phase), input, final, rumble);
                            return 1;
                        }
                    }
                }
                if (!machine_comparison::same(original,direct,256,UINT32_MAX,0) ||
                    original.cmos != direct.cmos || effects[0] != effects[1]) {
                    std::fprintf(stderr,"clock phase %u input %u final %d rumble %d produced a different frame\n",
                                 unsigned(phase), input, final, rumble);
                    return 1;
                }
                warnings += !effects[0].empty();
                ++comparisons;
            }
    std::printf("%u clock start, speed and tick comparisons matched, including %u warnings\n", comparisons, warnings);
    return warnings ? 0 : 2;
}
