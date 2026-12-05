#include "game/animation_motion.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

int check_slide_motion()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine ref, player;
    std::string error;
    if (!ref.init("../../xlat", error) || !player.init("../../xlat", error)) return 2;
    const auto ram = ref.ram;
    const auto first = ref.symbol("SPRCSTR"), size = eq::mproc::SPRCSIZ;
    const auto script = first + 2 * size, opponents = ref.symbol("process_ptrs");
    const auto primary = ref.symbol("animate_wrestler1"), upper = ref.symbol("animate_wrestler2");
    if (!first || !opponents || !primary || !upper) return 2;
    auto sym = [&](const char *name) { return player.symbol(name); };
    gsp_native_clear();
    if (!register_anim(sym, error)) return 2;
    // The reference must execute the original animation command and its target lookup.
    gsp_native_clear();
    unsigned cases = 0;
    for (unsigned role : {0u, 1u}) for (bool right : {false, true})
    for (int dy : {0, -0x8000, 0x18000}) for (bool custom : {false, true})
    for (bool same_ring : {false, true}) for (bool secondary : {false, true}) {
        const auto fighter = first + role * size, opponent = first + (1 - role) * size;
        const auto pc_field = secondary ? P::ANIPC2 : P::ANIPC;
        for (auto *m : {&ref, &player}) {
            std::copy(ram.begin(), ram.end(), m->ram.begin());
            game_ram_bytes = m->ram.data();
            auto *c = &m->cpu;
            gsp_set_st(c, 0x30);
            c->r[SP] = eq::sys::STCKST;
            c->r[A13] = fighter;
            c->r[A10] = fighter + (secondary ? P::ANIMODE2 : P::ANIMODE);
            wr_word(c, fighter + P::CLOSEST_NUM, 1-role);
            wr_long(c, opponents + (1-role)*32, opponent);
            wr_word(c, opponent + P::WRESTLERNUM, role ? 2 : 8);
            wr_word(c, opponent + P::PLYRMODE, P::MODE_NORMAL);
            wr_word(c, opponent + P::INRING, same_ring ? 0 : 1);
            wr_word(c, fighter + P::FACING_DIR, right ? eq::game::MOVE_RIGHT : 0);
            wr_word(c, fighter + P::TGT_XOFF, 37);
            wr_word(c, fighter + (secondary ? P::ANICNT2 : P::ANICNT), 1);
            wr_word(c, fighter + P::ANI_SPEED, 0x100);
            wr_long(c, fighter + pc_field, script);
            wr_long(c, opponent + P::OBJ_XPOS, 0x7fffffffu);
            wr_long(c, opponent + P::OBJ_ZVEL, 0xfffe0000u);
            wr_long(c, opponent + P::OBJ_XVEL, 0x20000);
            wr_long(c, opponent + P::OBJ_YPOS, 0xfffe0000u);
            wr_long(c, opponent + P::OBJ_YVEL, dy);
            wr_word(c, script, eq::anim::ANI_SLIDEATOPP);
            wr_word(c, script+16, 4);
            wr_long(c, script+32, 0x90000);
            wr_word(c, script+80, custom ? 0xffff : P::TGT_CHEST);
            wr_word(c, script+144, 3);
            wr_long(c, script+160, 0x12345678);
            const bool ok = m == &ref ? gsp_call(c, secondary ? upper : primary)
                                      : (secondary ? animate_wrestler2(c) : animate_wrestler1(c));
            if (!ok || c->r[SP] != eq::sys::STCKST || rd_long(c, fighter + pc_field) != script+192) return 1;
        }
        // Compare all game RAM, excluding temporary stack slots below the balanced SP.
        const auto top = (eq::sys::STCKST-machine::kRamBase)/8;
        if (!std::equal(ref.ram.begin(), ref.ram.begin()+top-256, player.ram.begin()) ||
            !std::equal(ref.ram.begin()+top, ref.ram.end(), player.ram.begin()+top)) {
            std::fprintf(stderr, "slide differs: role=%u right=%d dy=%d custom=%d same_ring=%d\n",
                         role, right, dy, custom, same_ring);
            return 1;
        }
        ++cases;
    }
    std::printf("slide: %u animation streams matched original game RAM, cursor and stack balance\n", cases);
    return 0;
}
