#include "game/animation_motion.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <cstdio>

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
}

int check_leap_motion()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace N = eq::anim;
    machine::Machine ref, player;
    std::string error;
    if (!ref.init("../../xlat", error) || !player.init("../../xlat", error)) return 2;
    const auto initial_ram = ref.ram;
    const auto first = ref.symbol("SPRCSTR"), stride = eq::mproc::SPRCSIZ;
    const auto script = first + 2 * stride, opponents = ref.symbol("process_ptrs");
    const auto primary = ref.symbol("animate_wrestler1"), upper = ref.symbol("animate_wrestler2");
    const auto commands = ref.symbol("__blk185#ani_commands");
    const auto leap_handler = ref.symbol("_ani_leapatopp");
    if (!first || !opponents || !primary || !upper || !commands || !leap_handler) return 2;
    if (rd_long(&ref.cpu, commands + 8 * 32) != leap_handler) return 2;

    auto symbols = [&](const char *name) { return player.symbol(name); };
    gsp_native_clear();
    if (!register_anim(symbols, error)) return 2;
    gsp_native_clear();
    unsigned cases = 0;
    for (unsigned role : {0u, 1u}) for (bool secondary : {false, true})
    for (bool toward_opponent : {false, true}) for (bool flipped : {false, true})
    for (unsigned situation : {0u, 1u, 2u, 3u}) for (bool due : {false, true}) {
        const auto fighter = first + role * stride, opponent = first + (1 - role) * stride;
        const auto mode = secondary ? P::ANIMODE2 : P::ANIMODE;
        const auto pc = secondary ? P::ANIPC2 : P::ANIPC;
        const auto timer = secondary ? P::ANICNT2 : P::ANICNT;
        const auto frame = secondary ? P::CUR_FRAME2 : P::CUR_FRAME;
        const auto next = script + 16 * (toward_opponent ? 11 : 6);
        for (auto *machine : {&ref, &player}) {
            std::copy(initial_ram.begin(), initial_ram.end(), machine->ram.begin());
            game_ram_bytes = machine->ram.data();
            auto *c = &machine->cpu;
            gsp_set_st(c, 0x30);
            c->r[SP] = eq::sys::STCKST;
            c->r[A13] = fighter;
            c->r[A10] = fighter + mode;
            wr_word(c, fighter + P::CLOSEST_NUM, 1 - role);
            wr_long(c, opponents + (1 - role) * 32, opponent);
            wr_word(c, opponent + P::WRESTLERNUM, role ? 2 : 8);
            wr_word(c, opponent + P::PLYRMODE, situation == 0 ? P::MODE_RUNNING : P::MODE_NORMAL);
            wr_word(c, opponent + P::INRING, situation >= 2);
            wr_word(c, fighter + P::OBJ_CONTROL, flipped ? eq::display::M_FLIPH : 0);
            wr_word(c, opponent + P::OBJ_CONTROL, flipped ? 0 : eq::display::M_FLIPH);
            wr_word(c, fighter + P::TGT_XOFF, 72);
            wr_word(c, fighter + P::TGT_YOFF, static_cast<uint16_t>(-20));
            wr_word(c, fighter + P::TGT_ZOFF, static_cast<uint16_t>(-158));
            wr_word(c, fighter + P::ANI_SPEED, 0x100);
            wr_word(c, fighter + timer, due ? 1 : 2);
            if (situation == 3) wr_word(c, fighter + P::ANIMODE, N::MODE_NOGRAVITY);
            wr_long(c, fighter + pc, script);
            wr_long(c, fighter + P::OBJ_XPOS, 1000u << 16);
            wr_long(c, fighter + P::OBJ_YPOS, situation == 3 ? 100u << 16 : 2u << 16);
            wr_long(c, fighter + P::OBJ_ZPOS, 50u << 16);
            wr_long(c, fighter + P::OBJ_GRAVITY, 0x8000);
            wr_long(c, opponent + P::OBJ_XPOS, 1110u << 16);
            wr_long(c, opponent + P::OBJ_YPOS, 0u - (8u << 16));
            wr_long(c, opponent + P::OBJ_ZPOS, 34u << 16);
            wr_long(c, opponent + P::OBJ_XVEL, 0x20000);
            wr_long(c, opponent + P::OBJ_YVEL, situation == 0 ? 0 : 0x18000);
            wr_long(c, opponent + P::OBJ_ZVEL, 0xfffe0000);
            wr_word(c, script, toward_opponent ? N::ANI_LEAPATOPP : N::ANI_LEAPATPOS);
            wr_word(c, script + 16, 5);
            wr_word(c, script + 32, situation == 0 ? 0x7fff : 20);
            wr_word(c, script + 48, toward_opponent ? 100 : 2);
            wr_word(c, script + 64, toward_opponent ? 0xffffu : 3u);
            if (toward_opponent) {
                wr_long(c, script + 80, 0x90000);
                const auto area = P::TGT_CHEST | (situation >= 2 ? P::TGT_GROUND : 0u);
                wr_word(c, script + 112, situation == 0 ? 0xffffu : area);
                wr_word(c, script + 128, static_cast<uint16_t>(-8));
                wr_word(c, script + 144, 5);
                wr_word(c, script + 160, static_cast<uint16_t>(-9));
            }
            wr_word(c, next, 3);
            wr_long(c, next + 16, next + 48);
            wr_long(c, next + 48, 0x12345678);
            const bool ok = machine == &ref ? gsp_call(c, secondary ? upper : primary)
                                            : (secondary ? animate_wrestler2(c) : animate_wrestler1(c));
            const auto saved_pc = rd_long(c, fighter + pc);
            const auto saved_frame = rd_long(c, fighter + frame);
            if (!ok || c->r[SP] != eq::sys::STCKST || saved_pc != (due ? next + 48 : script)
                || saved_frame != (due ? 0x12345678u : 0u)) {
                std::fprintf(stderr, "leap cursor differs: reference=%d opponent=%d slot=%d situation=%u due=%d "
                             "returned=%d sp=%08X cursor=%08X expected=%08X frame=%08X\n",
                             machine == &ref, toward_opponent, secondary, situation, due,
                             ok, c->r[SP], saved_pc, due ? next + 48 : script, saved_frame);
                return 1;
            }
        }
        // Compare the next frame, offsets and velocities together with the rest of game RAM.
        const auto top = (eq::sys::STCKST - machine::kRamBase) / 8;
        for (size_t i = 0; i < ref.ram.size(); ++i) {
            if (i >= top - 256 && i < top) continue;  // temporary balanced stack slots
            if (ref.ram[i] != player.ram[i]) {
                std::fprintf(stderr, "leap RAM differs at %08X: %02X vs %02X, role=%u opponent=%d slot=%d flip=%d situation=%u due=%d\n",
                             machine::kRamBase + static_cast<unsigned>(i) * 8, ref.ram[i], player.ram[i],
                             role, toward_opponent, secondary, flipped, situation, due);
                return 1;
            }
        }
        ++cases;
    }
    std::printf("leap: %u animation streams matched game RAM, cursor and stack balance\n", cases);
    return 0;
}
