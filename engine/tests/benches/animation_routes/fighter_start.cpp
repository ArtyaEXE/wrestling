#include "../machine_compare.h"
#include "../process_pool.h"
#include <string_view>
#include <vector>

namespace wwf::game { bool register_anim(const SymbolLookup &, std::string &); }

namespace {
using namespace wwf;
using namespace game;

int check_impact_tables(machine::Machine &reference, machine::Machine &native,
                        const std::vector<uint8_t> &initial_ram, uint32_t fighter, uint32_t held)
{
    namespace P = eq::plyr;
    const auto script = reference.symbol("OBJSTR");
    unsigned cases = 0;
    for (const auto *name : {"fall_back_tbl", "hitonground_tbl"}) {
        const auto table = reference.symbol(name);
        const auto offset = (table - machine::kRomBase) / 8;
        constexpr unsigned rows = eq::sound_h::W_LUGER + 1;
        if (!script || !table || offset + 4 * rows > native.rom.size()) return 2;
        std::fill_n(native.rom.begin() + offset, 4 * rows, 0);
        for (bool slave : {false, true}) for (unsigned number = 0; number < rows; ++number) {
            if (!slave && number == eq::sound_h::W_ADAM) continue;
            for (auto *m : {&reference, &native}) {
                gsp_native_clear();
                m->ram = initial_ram;
                m->restore_process_pool();
                m->restore_roster();
                m->restore_fighter_motion();
                game_ram_bytes = m->ram.data();
                auto &c = m->cpu;
                gsp_set_st(&c, 0x30);
                for (auto &reg : c.r) reg = 0;
                c.r[SP] = eq::sys::STCKST;
                c.r[A13] = fighter;
                c.r[A0] = script;
                const auto target = slave ? held : fighter;
                wr_word(&c, target + P::WRESTLERNUM, number);
                wr_long(&c, fighter + P::ATTACH_PROC, held);
                wr_long(&c, held + P::ATTACH_PROC, fighter);
                wr_word(&c, script, slave ? eq::anim::ANI_SLAVEANIM : eq::anim::ANI_CHANGEANIM_TBL);
                wr_long(&c, script + 16, table);
                wr_word(&c, script + 48, eq::anim::ANI_END);
                const auto expected = gsp_rd(&reference.cpu, table + 32 * number, 32);
                if (m == &reference) {
                    if (!call(&c, m->symbol("change_anim1a"))) return 2;
                } else {
                    std::string error;
                    if (!register_anim([&](const char *s) { return m->symbol(s); }, error)) return 2;
                    if (!start_fighter_animation(&c, fighter, script, AnimationStart::restart)) return 1;
                }
                if (rd_long(&c, target + P::ANIBASE) != expected) {
                    std::fprintf(stderr, "%s command %s chose the wrong animation for wrestler %u\n",
                                 name, slave ? "slave" : "change", number);
                    return m == &reference ? 2 : 1;
                }
            }
            if (!machine_comparison::same(reference, native)) return 1;
            ++cases;
        }
    }
    std::printf("%u animation commands selected the original impact scripts with the ROM tables erased\n", cases);
    return 0;
}
}

int check_fighter_start()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine reference, native;
    std::string error;
    if (!reference.init("../../xlat", error) || !native.init("../../xlat", error)) return 2;
    if (!native.bind_process_pool(error) || !native.bind_roster(error) || !native.bind_fighter_motion(error)) return 2;
    const auto initial_ram = reference.ram;
    const auto caller = reference.symbol("SPRCSTR"), fighter = caller + eq::mproc::SPRCSIZ;
    constexpr uint32_t old_frame = 0xbadc0de;
    enum class Trial { restart, same, ended, different };
    unsigned cases = 0;
    for (const auto *name : {"und_2_butt_anim", "und_4_butt_anim", "und_2_punch_anim", "und_4_punch_anim",
                             "shn_2_head_hit_anim", "shn_4_head_hit_anim", "shn_2_head_hit2_anim", "shn_4_head_hit2_anim",
                             "OBJSTR"}) {
        const bool random_repeat = std::string_view(name) == "OBJSTR";
        const auto script = reference.symbol(name);
        if (!script) return 2;
        for (auto trial : {Trial::restart, Trial::same, Trial::ended, Trial::different}) for (unsigned hyper : {0u, 1u}) {
            for (auto *m : {&reference, &native}) {
                m->ram = initial_ram;
                m->restore_process_pool();
                m->restore_roster();
                m->restore_fighter_motion();
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                auto &c = m->cpu;
                auto sym = [&](const char *label) { return m->symbol(label); };
                gsp_set_st(&c, 0x30);
                for (auto &reg : c.r) reg = 0;
                process_bench::reset(&c, sym("PRCSTR"), sym("FREE"), sym("ACTIVE"));
                wr_long(&c, sym("ACTIVE"), fighter);
                wr_word(&c, fighter + P::WRESTLERNUM, name[0] == 'u' ? 2 : 4);
                wr_word(&c, fighter + P::BUT_VAL_CUR, eq::game::PLAYER_PUNCH_VAL);
                wr_word(&c, fighter + P::NEW_FACING_DIR, eq::game::MOVE_RIGHT);
                wr_long(&c, fighter + P::WHOHITME, caller);
                wr_long(&c, fighter + P::ANIBASE, trial == Trial::different ? 0 : script);
                wr_long(&c, fighter + P::CUR_FRAME, old_frame);
                wr_word(&c, fighter + P::ANIMODE, trial == Trial::ended ? eq::anim::MODE_END : 0);
                wr_word(&c, sym("hyper_speed_on"), hyper);
                if (random_repeat) {
                    wr_word(&c, script, 0x8000u | 98u);
                    wr_word(&c, script + 16, 0xffecu);
                    wr_word(&c, script + 32, 5);
                    wr_long(&c, script + 48, script + 128);
                    wr_long(&c, script + 128, 0x12345678);
                    wr_long(&c, sym("RAND"), 0x45eace71);
                    wr_word(&c, fighter + P::RPT_COUNT, 0x7fff);
                }
                c.r[SP] = eq::sys::STCKST;
                for (unsigned i = 1; i <= 12; ++i) wr_long(&c, c.r[SP] - 32 * i, 0xcafe0000 + i);
                c.r[A9] = 0xabcdef01;
                c.r[A4] = c.r[A10] = caller;
                if (m == &reference) {
                    c.r[A13] = fighter;
                    c.r[A0] = script;
                    if (!call(&c, sym(trial == Trial::restart ? "change_anim1a" : "change_anim1"))) return 2;
                    if (c.r[A13] != fighter) return 2;
                    c.r[A13] = caller;  // compare at the C++ caller's boundary
                } else {
                    c.r[A13] = caller;
                    c.r[A0] = sym("ram_lst");
                    if (!register_anim(sym, error)) return 2;
                    const auto start = trial == Trial::restart ? AnimationStart::restart : AnimationStart::if_changed;
                    if (!start_fighter_animation(&c, fighter, script, start)) return 1;
                    for (unsigned i = 1; i <= 12; ++i) {
                        if (rd_long(&c, eq::sys::STCKST - 32 * i) != 0xcafe0000 + i) {
                            std::fprintf(stderr, "%s wrote guest stack word %u at startup\n", name, i);
                            return 1;
                        }
                    }
                }
                // Shawn's head-hit2 starts both emitters before its first frame. Each
                // new process is inserted immediately after its creator, in reverse start order.
                if (std::string(name).find("head_hit2") != std::string::npos && trial != Trial::same) {
                    const auto sweat = rd_long(&c, fighter);
                    const auto debris = rd_long(&c, sweat);
                    if (!sweat || !debris || rd_long(&c, debris) ||
                        rd_long(&c, sweat + eq::mproc::PWAKE) != sym("CREATE_SWEAT") ||
                        rd_long(&c, debris + eq::mproc::PWAKE) != sym("react_debris")) return 1;
                    for (auto effect : {sweat, debris}) {
                        if (rd_long(&c, effect + eq::mproc::PA9) != 0xabcdef01 ||
                            rd_long(&c, effect + eq::mproc::PA10) != fighter + P::ANIMODE ||
                            rd_long(&c, effect + eq::mproc::PA11) != fighter) return 1;
                    }
                }
                const auto frame = rd_long(&c, fighter + P::CUR_FRAME);
                if ((trial == Trial::same) != (frame == old_frame) || !frame) {
                    std::fprintf(stderr, "%s failed to keep or start first frame in trial %u\n", name, unsigned(trial));
                    return 1;
                }
                if (random_repeat && trial != Trial::same && rd_word(&c, fighter + P::RPT_COUNT) > 20)
                    return 1;
            }
            if (!machine_comparison::same(reference, native)) {
                std::fprintf(stderr, "animation start %s trial %u hyper %u differs, ST %08x/%08x\n",
                             name, unsigned(trial), hyper, gsp_get_st(&reference.cpu), gsp_get_st(&native.cpu));
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u fighter animation starts matched with independent target and script arguments\n", cases);
    return check_impact_tables(reference, native, initial_ram, fighter, caller);
}
