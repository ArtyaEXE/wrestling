#include "../watcher_sequence.h"
#include "game/charge_moves.h"
#include <array>

namespace {
using namespace wwf;
using namespace game;
namespace P = eq::plyr;
struct Move { const char *start, *wake, *normal, *run; unsigned button; };
const Move moves[] = {
    {"bam_charge_neckbreaker","BAM::__blk210.loop1.wake","bam_neckbreaker2_anim","bam_neckbreaker_run_anim",2},
    {"hrt_charge_flying_kick","BRET::__blk196.loop1.wake","hrt_flying_kick_anim",nullptr,4},
    {"hrt_charge_face_rake","BRET::__blk201.loop1.wake","hrt_rake_face_anim",nullptr,0},
    {"dnk_charge_flykick","DOINK::__blk329.loop1.wake","dnk_flying_kick_anim",nullptr,4},
    {"rzr_charge_slashes","RAZOR::__blk198.loop1.wake","rzr_repeat_slash_anim",nullptr,0},
    {"shn_charge_suplex","SHAWN::__blk296.loop1.wake","shn_gsuplex_anim","shn_gsuplex_run_anim",0}
};
using watcher_bench::wake;
}

int check_release()
{
    machine::Machine orig, port;
    std::string error;
    if (!orig.init("../../xlat", error) || !port.init("../../xlat", error)) return 2;
    const auto initial = orig.ram;
    unsigned cases[2] = {}, queued[2] = {}, cooldowns[2] = {}, sound_bytes[2] = {};
    const unsigned modes[] = {P::MODE_NORMAL, P::MODE_RUNNING, P::MODE_DEAD, P::MODE_ONGROUND,
                              P::MODE_HEADHELD, P::MODE_HEADHOLD};
    const unsigned counters[] = {0, 97, 98, 99, 100, 101, 32767, 65535};
    for (bool direct : {false, true}) for (unsigned id = 0; id < 6; ++id) for (unsigned phase = 0; phase < 16; ++phase)
    for (unsigned mix = 0; mix < 48; ++mix) {
        sound_bench::Output out[2];
        const auto &move = moves[id];
        uint32_t expected_wake = 0;
        for (auto *m : {&orig, &port}) {
            m->ram = initial; game_ram_bytes = m->ram.data(); gsp_native_clear();
            auto &c = m->cpu;
            auto sym = [&](const char *n) { return m->symbol(n); };
            gsp_set_st(&c, mix & 1 ? 0xf0000030 : 0x30);
            for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = 0x10230100u + reg;
            const auto watcher = sym("SPRCSTR"), fighter = watcher + 2*eq::mproc::SPRCSIZ;
            const auto opponent = fighter + eq::mproc::SPRCSIZ;
            c.r[SP] = eq::sys::STCKST; c.r[A13] = watcher; c.r[A8] = fighter;
            const auto mode = modes[mix % 6];
            wr_word(&c,watcher + P::SM_USRW1, counters[mix/6]);
            wr_word(&c,watcher + P::PLYRMODE, mix & 1 ? P::MODE_DEAD : P::MODE_NORMAL);
            wr_word(&c,fighter + P::PLYRMODE,mode);
            wr_word(&c,fighter + P::BUT_VAL_CUR, phase == 2 ? 1u << move.button : 1u << ((move.button+1)%5));
            wr_word(&c,fighter + P::GETUP_TIME, phase == 3);
            wr_word(&c,fighter + P::ANIMODE, phase == 4 ? 1u << eq::anim::MODE_UNINT_BIT : 0);
            wr_word(&c,fighter + P::CLOSEST_NUM,3); wr_long(&c,sym("process_ptrs")+3*32,opponent);
            wr_word(&c,opponent + P::PLYRMODE,phase == 5 ? P::MODE_ONGROUND : phase == 6 ? P::MODE_DEAD : P::MODE_NORMAL);
            wr_word(&c,fighter + P::NEW_FACING_DIR,5 + (phase % 2) + (phase % 3 == 0 ? 4 : 0));
            wr_word(&c,fighter + P::MOVE_DIR,phase == 7 ? 0xffff : 0);
            out[m==&port].attach(*m); sound_bench::prepare(*m);
            if (phase == 8) wr_word(&c,sym("SOUNDSUP"),1);
            const bool recovery = phase == 1 && id == 0;
            const auto entry = sym(phase == 0 ? move.start : recovery ? "BAM::DONE2?212.wake" : move.wake);
            const bool direct_candidate = direct && m == &port;
            if ((m == &port && !register_charge_moves(sym,error)) ||
                (direct_candidate ? !register_process_lifecycle(sym, error) :
                 !gsp_native_register(sym("PRCSLP"),1,watcher_bench::boundary,"charge sleep"))) {
                std::fprintf(stderr,"%s\n",error.c_str()); return 2;
            }
            wake = 0;
            const bool handled = direct_candidate ? watcher_bench::direct_task_exit(*m, entry) :
                gsp_run_until(&c,entry,kGspBack) != 0;
            if (!handled) {
                std::fprintf(stderr,"charge fault %08x id %u phase %u mix %u\n",c.fault_pc,id,phase,mix);
                return m == &orig ? 2 : 1;
            }
            if (m == &port && !direct_candidate && !gsp_native_find(entry)->calls) return 2;
            if (m == &orig) {
                const bool kick = id == 1 || id == 3;
                const bool allowed = phase != 0 && !recovery && phase != 2 && phase != 3 && phase != 4 &&
                        (mode == P::MODE_NORMAL || mode == P::MODE_RUNNING) &&
                        counters[mix/6] >= 99 && counters[mix/6] <= 101 &&
                        !(kick && phase >= 5 && phase <= 7);
                const auto anim = allowed ? sym(mode == P::MODE_RUNNING && move.run ? move.run : move.normal) : 0;
                const auto actual = rd_long(&c,fighter + P::SPECIAL_MOVE_ADDR);
                if (anim != actual || !wake || (c.r[A0] == 3 * eq::display::TSEC) != (allowed && id == 0)) {
                    std::fprintf(stderr,"charge reference %u/%u/%u queued %08x/%08x\n",id,phase,mix,actual,anim); return 2;
                }
                expected_wake = wake;
                queued[direct] += allowed;
                cooldowns[direct] += allowed && id == 0;
            } else if (expected_wake != wake) return 1;
        }
        if (!watcher_bench::same_boundary(orig, port, direct, false) || !watcher_bench::same_sound(out[0], out[1], direct)) {
            std::fprintf(stderr,"charge %s %u/%u/%u flags %08x/%08x sound %zu/%zu\n",direct ? "direct" : "legacy",
                id,phase,mix,gsp_get_st(&orig.cpu),gsp_get_st(&port.cpu),out[0].writes.size(),out[1].writes.size()); return 1;
        }
        ++cases[direct];
        sound_bytes[direct] += unsigned(out[0].writes.size());
    }
    for (bool direct : {false, true}) {
        if (!queued[direct] || !cooldowns[direct] || !sound_bytes[direct]) return 2;
        std::printf("%u %s charge boundaries matched, %u attacks queued, %u cooldowns and %u sound bytes\n",
                    cases[direct], direct ? "direct" : "legacy", queued[direct], cooldowns[direct], sound_bytes[direct]);
    }
    return 0;
}
