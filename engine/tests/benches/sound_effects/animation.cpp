#include "../machine_compare.h"
#include "../sound_writes.h"
#include "game/move_sound_data.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
bool register_sequence_handlers(const SymbolLookup &, std::string &);
bool register_strikes(const SymbolLookup &, std::string &);
}

namespace {
using namespace wwf;
using namespace game;

int check_sequence_sounds(machine::Machine &original, machine::Machine &candidate)
{
    namespace P = eq::plyr;
    std::string error;
    unsigned cases = 0, writes = 0;
    for (const char *entry : {"HRTSEQ4::impact_sound", "RZRSEQ3::impact_sound", "YOKSEQ3::impact_sound", "SHNSEQ2::DO_GRUNT"}) {
        for (unsigned fighter = 0; fighter < sound_data::kWrestlerRows; ++fighter) for (bool attached : {false, true}) {
            sound_bench::Output outputs[2];
            for (auto *m : {&original, &candidate}) {
                if (!m->load_state("ladder.state")) return 2;
                auto sym = [&](const char *s) { return m->symbol(s); };
                auto &c = m->cpu;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                gsp_set_st(&c, 0x30);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x40533700u + i;
                c.r[A3] = 0;
                c.r[SP] = eq::sys::STCKST;
                const auto actor = sym("SPRCSTR"), held = actor + eq::mproc::SPRCSIZ;
                c.r[A13] = actor;
                wr_word(&c, actor + P::WRESTLERNUM, fighter);
                wr_word(&c, held + P::WRESTLERNUM, (fighter + 3) % sound_data::kWrestlerRows);
                wr_long(&c, actor + P::ATTACH_PROC, attached ? held : 0);
                wr_long(&c, c.r[SP] - 64, 0xcab00501u);
                wr_long(&c, c.r[SP] - 96, 0xcab00502u);
                wr_long(&c, sym("RAND"), 0x34567291u);
                sound_bench::prepare(*m);
                outputs[m == &candidate].attach(*m);
                const auto address = sym(entry);
                if (!address || (m == &candidate && !register_sequence_handlers(sym, error))) return 2;
                if (!call(&c, address)) return m == &original ? 2 : 1;
                if (m == &candidate && (!gsp_native_find(address) || !gsp_native_find(address)->calls ||
                    rd_long(&c, c.r[SP] - 64) != 0xcab00501u || rd_long(&c, c.r[SP] - 96) != 0xcab00502u)) {
                    std::fprintf(stderr, "%s wrestler %u did not preserve the saved register slots\n", entry, fighter);
                    return 1;
                }
            }
            if (outputs[0].writes != outputs[1].writes || !machine_comparison::same(original, candidate)) {
                std::fprintf(stderr, "sequence sound %s wrestler %u attached %d\n", entry, fighter, attached);
                return 1;
            }
            writes += static_cast<unsigned>(outputs[0].writes.size());
            ++cases;
        }
    }
    std::printf("%u sequence sound callbacks and %u board writes matched without saving the sound registers to the stack\n",
                cases, writes);
    return writes ? 0 : 2;
}

int check_generated_move_sounds(machine::Machine &original, machine::Machine &candidate)
{
    namespace P = eq::plyr;
    namespace S = eq::sound_h;
    const struct { const char *entry; uint32_t wrestler; } moves[] = {
        {"BRET::std_knee", S::W_BRET}, {"RAZOR::std_kick", S::W_RAZOR},
        {"TAKER::attack_bellyflop", S::W_TAKER}, {"std_4_knee", S::W_YOKO},
        {"std_knee_4", S::W_SHAWN}, {"BAM::std_kick", S::W_BAMBAM},
        {"DOINK::std_kick", S::W_DOINK}, {"LEX::attack_bellyflop", S::W_LUGER},
        {"LEXSEQ3::DO_GRUNT", S::W_LUGER},
    };
    unsigned cases = 0, writes = 0;
    for (const auto &[entry, wrestler] : moves) for (auto direction : {eq::game::MOVE_UP, eq::game::MOVE_DOWN}) {
        sound_bench::Output outputs[2];
        for (auto *m : {&original, &candidate}) {
            if (!m->load_state("ladder.state")) return 2;
            auto sym = [&](const char *s) { return m->symbol(s); };
            auto &c = m->cpu;
            game_ram_bytes = m->ram.data();
            gsp_native_clear();
            gsp_set_st(&c, 0x30);
            for (auto &reg : c.r) reg = 0;
            c.r[SP] = eq::sys::STCKST;
            c.r[A13] = sym("SPRCSTR");
            c.r[A12] = c.r[A13] + eq::mproc::SPRCSIZ - 64;
            wr_word(&c, c.r[A13] + P::WRESTLERNUM, wrestler);
            wr_word(&c, c.r[A13] + P::FACING_DIR, direction);
            wr_word(&c, c.r[A13] + P::ANI_SPEED, 256);
            wr_long(&c, sym("RAND"), 0x4381e66fu);
            sound_bench::prepare(*m);
            outputs[m == &candidate].attach(*m);
            std::string error;
            if (m == &candidate && (!register_anim(sym, error) || !register_strikes(sym, error))) return 2;
            const auto address = sym(entry);
            if (!address || !call(&c, address)) return m == &original ? 2 : 1;
            if (m == &candidate && (!gsp_native_find(address) || !gsp_native_find(address)->calls)) return 2;
        }
        if (outputs[0].writes != outputs[1].writes || !machine_comparison::same(original, candidate)) {
            std::fprintf(stderr, "generated move sound %s facing %u\n", entry, direction);
            return 1;
        }
        writes += static_cast<unsigned>(outputs[0].writes.size());
        ++cases;
    }
    std::printf("%u generated move starts and %u sound-board writes matched with ROM sound tables erased\n", cases, writes);
    return writes ? 0 : 2;
}
}

int check_animation()
{
    using namespace wwf;
    using namespace game;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    if (!sound_bench::erase_move_sound_tables(b) || !sound_bench::erase_sound_catalog(b)) return 2;
    unsigned cases = 0, writes = 0, wrestler_writes = 0;
    for (uint32_t id : {1u, 0xc0u, 0x8000u, 0x8001u, 0x8002u, 0x8003u, 0x8007u, 0x8012u, 0x801du}) {
        for (unsigned fighter = 0; fighter < 8; ++fighter) for (unsigned elapsed : {0u, 11u, 12u, 13u}) {
            sound_bench::Output outputs[2];
            for (auto *m : {&a, &b}) {
                if (!m->load_state("ladder.state")) return 2;
                auto &c = m->cpu; game_ram_bytes = m->ram.data(); gsp_native_clear();
                auto sym = [&](const char *s) { return m->symbol(s); };
                gsp_set_st(&c, 0x30); c.r[SP] = eq::sys::STCKST;
                c.r[A13] = sym("SPRCSTR"); c.r[A12] = c.r[A13] + eq::mproc::SPRCSIZ - 64;
                wr_word(&c, c.r[A13] + eq::plyr::WRESTLERNUM, fighter);
                wr_word(&c, c.r[A13] + eq::plyr::FOOT_PCNT, 19);
                wr_word(&c, sym("PCNT"), 19 + elapsed);
                const auto script = sym("ram_lst");
                wr_word(&c, script, 0x801a); wr_word(&c, script + 16, id); wr_word(&c, script + 32, 0x8049);
                sound_bench::prepare(*m); outputs[m == &b].attach(*m);
                if (m == &b && !register_anim(sym, error)) return 2;
                c.r[A0] = script;
                if (!call(&c, sym("change_anim1a"))) return m == &b ? 1 : 2;
                if (m == &b && !gsp_native_find(sym("change_anim1a"))->calls) return 2;
            }
            if (outputs[0].writes != outputs[1].writes || !machine_comparison::same(a, b)) {
                std::fprintf(stderr, "animation sound %04x wrestler %u elapsed %u flags %08x/%08x bytes %zu/%zu\n",
                             id, fighter, elapsed, gsp_get_st(&a.cpu), gsp_get_st(&b.cpu),
                             outputs[0].writes.size(), outputs[1].writes.size());
                return 1;
            }
            if (id == 0xc0 && (outputs[0].writes.empty() != (elapsed < 12))) return 2;
            if (id & 0x8000) wrestler_writes += unsigned(outputs[0].writes.size());
            writes += unsigned(outputs[0].writes.size()); ++cases;
        }
    }
    std::printf("%u animation sound commands matched with %u board writes (%u wrestler-specific)\n",
                cases, writes, wrestler_writes);
    if (!wrestler_writes) return 2;
    if (const int result = check_sequence_sounds(a, b)) return result;
    return check_generated_move_sounds(a, b);
}
