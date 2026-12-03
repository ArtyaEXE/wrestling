#include "effect_bench.h"
#include "../sound_writes.h"
#include "game/mat_sounds.h"
#include "game/announcer_queue.h"

namespace wwf::game {
bool register_anim(const SymbolLookup &, std::string &);
bool register_progress_effects(const SymbolLookup &, std::string &);
}

int check_animation_callbacks()
{
    using namespace particle_bench;
    machine::Machine a, b;
    std::string error;
    if (!a.init("../../xlat", error) || !b.init("../../xlat", error)) return 2;
    for (const char *target : {"DO_EYES", "create_bucket_salt", "BROKEN_ARM_BLOOD", "HIT_THE_MAT", "WALK_SOUND", "SMALL_RUN", "SMALL_BOUNCE",
                               "__blk373#setup_run", "MAYBE_BOUNCE_ROPE", "free_toss_check", "fix_bnc_flip", "spunch_delay", "HRTSEQ4::choose_2or4", "RZRSEQ4::choose_2or4",
                               "SHNSEQ4::choose_2or4", "__blk517#choose_2or4", "BAM_RISE_SOUND", "PROGRESS::start_smoke", "CREATE_FUJI",
                               "FIND_AND_KILL_ENDLESS", "set_raisearm_bit", "DO_FUJI", "CREATE_URN", "CREATE_WATER", "DO_WAIL", "DO_CHOKE", "DO_NONO", "DO_OTHERNONO",
                               "DO_BRET_PUSH", "DO_DOINK_PUSH", "DO_SHAWN_PUSH", "DO_RAZOR_PUSH", "DO_LEX_PUSH"}) for (bool disabled : {false, true}) {
        sound_bench::Output sounds[2];
        for (auto *m : {&a, &b}) {
            auto sym = [&](const char *name) { return m->symbol(name); };
            if (!m->load_state("ladder.state") || !hooks(*m, m == &b) ||
                (m == &b && (!register_anim(sym, error) || !register_progress_effects(sym, error) || !register_announcer_queue(sym, error) || !register_particle_sweat(sym, error) || !register_mat_sounds(sym, error)))) return 2;
            sounds[m == &b].attach(*m);
            auto &c = m->cpu;
            if (std::string(target) == "CREATE_FUJI") wr_word(&c, sym("NUM_OPPS"), disabled ? 2 : 1);
            if (std::string(target) == "DO_FUJI") wr_long(&c, sym("FUJI_OBJ"), disabled ? 0 : sym("OBJSTR"));
            if (std::string(target) == "FIND_AND_KILL_ENDLESS") wr_word(&c, sym("ENDLESS_SOUND"), disabled ? 0 : 1);
            c.st_rest &= ~GSP_ST_IE;
            const auto script = c.r[SP] - 0x2000;
            c.r[A13] = sym("SPRCSTR");
            c.r[A10] = c.r[A13] + eq::plyr::ANIMODE;
            c.r[A4] = script;
            wr_word(&c, c.r[A10], disabled ? 0x8000 : 0);
            wr_long(&c, c.r[A13] + eq::plyr::WHOIHIT, c.r[A13] + eq::mproc::SPRCSIZ);
            if (std::string(target) == "DO_NONO")
                wr_long(&c, c.r[A13] + eq::plyr::ATTACH_PROC, c.r[A13] + eq::mproc::SPRCSIZ);
            wr_word(&c, sym("no_debris"), disabled);
            wr_word(&c, sym("reduce_bog"), 0);
            wr_word(&c, script, eq::anim::ANI_CODE);
            wr_long(&c, script + 16, sym(target));
            wr_word(&c, script + 48, eq::anim::ANI_END);
            if (!call(&c, sym("_next_command1"))) return 2;
            if (m == &b) {
                const auto *entry = gsp_native_find(sym("_next_command1"));
                const auto *callback = gsp_native_find(sym(target));
                if (!entry || !entry->calls || !callback || callback->calls) return 1;
            }
        }
        if (!same(a, b) || sounds[0].writes != sounds[1].writes) {
            std::fprintf(stderr, "ANI_CODE %s disabled %d status %08x/%08x\n", target, disabled,
                         gsp_get_st(&a.cpu), gsp_get_st(&b.cpu));
            return 1;
        }
    }
    return 0;
}
