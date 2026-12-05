#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game { bool register_wrestler(const SymbolLookup &, std::string &); }

// Exercise the callable entries outside wrestler_main, including a release to neutral,
// simultaneous buttons, dirty histories on reset, and the word counter wrapping at 65535.
int check_controls()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine original, candidate;
    std::string error;
    if (!original.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    const auto initial = original.ram;
    unsigned cases = 0;
    for (const char *routine : {"init_joystat", "init_joy_dtime", "update_joystat", "count_button_presses"})
        for (unsigned side : {0u, 1u}) for (unsigned drone : {0u, 1u}) for (unsigned i = 0; i < 32; ++i) {
            for (auto *m : {&original, &candidate}) {
                auto &c = m->cpu;
                m->ram = initial;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                auto sym = [&](const char *name) { return m->symbol(name); };
                gsp_set_st(&c, (i & 1) ? 0xf0000030u : 0x30u);
                for (auto &r : c.r) r = 0x543210u;
                c.r[SP] = eq::sys::STCKST;
                const auto w = c.r[A13] = sym("SPRCSTR") + side * eq::mproc::SPRCSIZ;
                wr_word(&c, w + P::PLYRNUM, side);
                wr_word(&c, w + P::PLYR_TYPE, drone);
                wr_word(&c, w + P::STICK_VAL_CUR, i & 15);
                wr_word(&c, w + P::FACING_DIR, (i & 2) ? eq::game::MOVE_LEFT : eq::game::MOVE_RIGHT);
                wr_word(&c, w + P::DRN_JOYUT, i == 0 || (i & 4));
                wr_word(&c, w + P::DRN_JOYDT, i & 8);
                wr_word(&c, w + P::DRN_BUTDT, i);
                for (unsigned b = 0; b < 5; ++b) wr_word(&c, w + P::PUNCHB_COUNT + b * 16, 0xffff);
                const auto down = sym("switches_down");
                wr_long(&c, down, 0x01010101u * (i * 7));
                wr_long(&c, sym("switches_up"), 0x08080808u);
                wr_word(&c, sym("round_tickcount"), 0x8021);
                wr_word(&c, sym("HALT"), i == 13);
                const auto history = sym("wrest_joystat"), durations = sym("up_dtime1");
                for (unsigned j = 0; j <= 16 * eq::game::NUM_WRES; ++j) wr_long(&c, history + j * 32, 0x12340000u + j);
                for (unsigned j = 0; j <= 9 * eq::game::NUM_WRES; ++j) wr_word(&c, durations + j * 16, j + 1);
                if (m == &candidate && !register_wrestler(sym, error)) return 2;
                const auto address = sym(routine);
                if (!address || !call(&c, address)) return 2;
                if (m == &candidate && (!gsp_native_find(address) || !gsp_native_find(address)->calls)) return 2;
            }
            if (!machine_comparison::same(original, candidate)) {
                std::fprintf(stderr, "%s P%u drone %u input %u ST %08x/%08x\n", routine, side + 1, drone, i,
                             gsp_get_st(&original.cpu), gsp_get_st(&candidate.cpu));
                return 1;
            }
            ++cases;
        }
    std::printf("%u wrestler control cases matched\n", cases);
    return 0;
}
