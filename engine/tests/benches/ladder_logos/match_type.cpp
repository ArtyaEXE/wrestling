#include "../machine_compare.h"
#include "game/ladder_match.h"
#include "xlat/eq.h"

int check_match_type()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto last = original.symbol("LADDER") + (eq::progress_asm::FINAL_BATTLE - 1) * 32;
    unsigned cases = 0;
    for (const char *routine : {"is_final_match", "is_8_on_1"})
        for (unsigned belt : {0u, 1u, 2u, 0xffffu})
            for (unsigned match : {last - 32, last - 1, last, last + 1, last + 32, last ^ 0x80000000u})
                for (unsigned flags : {0x30u, 0xf0000030u})
                    for (unsigned width : {16u, 32u}) {
                        for (auto *m : {&original, &port}) {
                            auto &c = m->cpu;
                            auto sym = [&](const char *name) { return m->symbol(name); };
                            gsp_native_clear();
                            game_ram_bytes = m->ram.data();
                            gsp_set_st(&c, flags);
                            c.fs[1] = width;
                            for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x1234abcd + i;
                            c.r[SP] = eq::sys::STCKST;
                            wr_word(&c, sym("belt_type"), belt);
                            wr_long(&c, sym("CURRENT_LADDER"), match);
                            const auto entry = sym(routine);
                            if (m == &port && !register_ladder_match(sym, error)) return 2;
                            if (m == &port && width == 32) {
                                const auto position = read_ladder_position(&c);
                                const bool final = final_ladder_match(position);
                                const bool handicap = eight_on_one(position);
                                if (final != (match == last) || handicap != (belt != 0 && match == last) ||
                                    gsp_get_st(&c) != flags || c.r[A14] != 0x1234abcd + A14) return 1;
                            }
                            if (!gsp_call(&c, entry)) return m == &port ? 1 : 2;
                            if (m == &port && !gsp_native_find(entry)->calls) return 2;
                        }
                        if (!machine_comparison::same(original, port)) {
                            std::fprintf(stderr, "%s belt %x match %08x width %u ST %08x/%08x\n",
                                         routine, belt, match, width, gsp_get_st(&original.cpu), gsp_get_st(&port.cpu));
                            return 1;
                        }
                        ++cases;
                    }
    std::printf("%u final match and eight-on-one queries matched\n", cases);
    return 0;
}
