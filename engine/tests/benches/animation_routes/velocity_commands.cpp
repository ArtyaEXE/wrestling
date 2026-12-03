#include "../machine_compare.h"
#include "xlat/eq.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

int check_velocity_commands()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace N = eq::anim;
    namespace G = eq::game;
    machine::Machine original, candidate;
    std::string error;
    if (!original.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    const auto initial_ram = original.ram;
    const auto first = original.symbol("SPRCSTR"), stride = eq::mproc::SPRCSIZ;
    const auto script = original.symbol("OBJSTR");
    const auto lower = original.symbol("animate_wrestler1"), upper = original.symbol("animate_wrestler2");
    if (!first || !script || !lower || !upper) return 2;

    auto symbols = [&](const char *name) { return candidate.symbol(name); };
    gsp_native_clear();
    if (!register_anim(symbols, error)) return 2;
    gsp_native_clear();
    unsigned cases = 0;
    for (auto command : {N::ANI_BOUNCE, N::ANI_MIN_YVEL, N::ANI_ZERO_XZVELS, N::ANI_SET_ZVEL})
    for (unsigned role : {0u, 1u}) for (bool secondary : {false, true})
    for (bool due : {false, true}) for (bool negative : {false, true})
    for (unsigned relative : {0u, 1u, 2u, 3u, 0xffffu}) {
        const auto fighter = first + role * stride;
        const auto base = secondary ? P::ANIMODE2 : P::ANIMODE;
        const auto pc = secondary ? P::ANIPC2 : P::ANIPC;
        const auto timer = secondary ? P::ANICNT2 : P::ANICNT;
        constexpr uint32_t initial_x = 0x12000u, initial_z = 0xfff90000u;
        const auto initial_y = negative ? 0xfffe8000u : 0x06000u;
        const auto speed = negative ? 0xfffc8000u : 0x038000u;
        auto expected_x = initial_x, expected_y = initial_y, expected_z = initial_z;
        uint32_t next = script + 16;
        if (command == N::ANI_BOUNCE) {
            next += 16;
            if (due) expected_y = (negative ? 0xfffdu : 3u) << 16;
        } else if (command == N::ANI_MIN_YVEL) {
            next += 32;
            if (due && static_cast<int32_t>(speed) > static_cast<int32_t>(initial_y)) expected_y = speed;
        } else if (command == N::ANI_ZERO_XZVELS) {
            if (due) expected_x = expected_z = 0;
        } else {
            next += 48;
            if (due) {
                const bool preserve_sign = relative == 0 || (relative == 1 ? role == 0 : role == 1);
                expected_z = preserve_sign ? speed : 0u - speed;
            }
        }
        for (auto *machine : {&original, &candidate}) {
            std::copy(initial_ram.begin(), initial_ram.end(), machine->ram.begin());
            gsp_ram = machine->ram.data();
            auto *c = &machine->cpu;
            for (unsigned i = 0; i < 32; ++i) c->r[i] = 0x12345000u + i;
            gsp_set_st(c, 0x30);
            c->r[A10] = fighter + base;
            c->r[A13] = fighter;
            c->r[SP] = eq::sys::STCKST;
            wr_word(c, fighter + P::ANI_SPEED, 0x100);
            wr_word(c, fighter + P::FACING_DIR, role ? G::MOVE_UP : G::MOVE_DOWN);
            wr_word(c, fighter + P::PLYR_HIT_SIDE, role ? G::MOVE_UP : G::MOVE_DOWN);
            wr_long(c, fighter + P::OBJ_XVEL, initial_x);
            wr_long(c, fighter + P::OBJ_YVEL, initial_y);
            wr_long(c, fighter + P::OBJ_ZVEL, initial_z);
            wr_word(c, fighter + timer, due ? 1 : 2);
            wr_long(c, fighter + pc, script);
            wr_word(c, script, command);
            if (command == N::ANI_BOUNCE) {
                wr_word(c, script + 16, negative ? 0xfffdu : 3u);
            } else if (command != N::ANI_ZERO_XZVELS) {
                wr_long(c, script + 16, speed);
                if (command == N::ANI_SET_ZVEL) wr_word(c, script + 48, relative);
            }
            wr_word(c, next, 3);
            wr_long(c, next + 16, next + 48);
            wr_long(c, next + 48, 0x12345678);
            const bool ok = machine == &original ? gsp_call(c, secondary ? upper : lower)
                                                : (secondary ? animate_wrestler2(c) : animate_wrestler1(c));
            if (!ok || c->r[SP] != eq::sys::STCKST || rd_long(c, fighter + pc) != (due ? next + 48 : script)
                || rd_long(c, fighter + P::OBJ_XVEL) != expected_x || rd_long(c, fighter + P::OBJ_YVEL) != expected_y
                || rd_long(c, fighter + P::OBJ_ZVEL) != expected_z) {
                std::fprintf(stderr, "velocity command %u differs: original=%d role=%u slot=%d due=%d negative=%d relative=%u\n",
                             command & 0xff, machine == &original, role, secondary, due, negative, relative);
                return 1;
            }
        }
        if (!machine_comparison::same(original, candidate)) {
            std::fprintf(stderr, "velocity command %u frame return differs: role=%u slot=%d due=%d negative=%d relative=%u\n",
                         command & 0xff, role, secondary, due, negative, relative);
            return 1;
        }
        ++cases;
    }
    std::printf("velocity: %u animation streams matched the expected speeds and full frame return\n", cases);
    return 0;
}
