#include "../machine_compare.h"
#include "../process_pool.h"
#include "game/getup_meter.h"
#include "game/wrestler_hit.h"

int check_timing()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    machine::Machine original, candidate;
    std::string error;
    if (!original.init("../../xlat", error) || !candidate.init("../../xlat", error)) return 2;
    const auto baseline = original.ram;
    auto sym = [&](const char *name) { return original.symbol(name); };
    const auto first_free = sym("PRCSTR"), victim = sym("SPRCSTR"), attacker = victim + eq::mproc::SPRCSIZ;
    const auto free = sym("FREE"), active = sym("ACTIVE"), start = sym("set_getup_time");
    const auto table = sym("__blk185#hit_table"), announce = sym("MAYBE_GIDDUP_PROC");
    if (!table || !announce || !start) return 2;
    constexpr auto rules = 48u, row_bytes = 8u;
    const auto offset = (table - machine::kRomBase) / 8;
    if (offset + rules * row_bytes > candidate.rom.size()) return 2;
    std::fill_n(candidate.rom.begin() + offset, rules * row_bytes, 0);
    unsigned cases = 0, callbacks = 0;
    for (bool direct : {false, true})
    for (unsigned attack = 0; attack < rules; ++attack) for (unsigned wrestler = 0; wrestler < 10; ++wrestler) {
        for (unsigned previous : {0u, 19u}) for (unsigned delay : {0u, 0x8000u}) {
            for (auto *m : {&original, &candidate}) {
                auto &c = m->cpu;
                m->ram = baseline;
                game_ram_bytes = m->ram.data();
                gsp_native_clear();
                gsp_set_st(&c, wrestler & 1 ? 0xf0000030u : 0x30u);
                for (unsigned i = 0; i < 32; ++i) c.r[i] = 0x88001000u + i;
                process_bench::reset(&c, first_free, free, active);
                c.r[SP] = eq::sys::STCKST;
                c.r[A10] = attacker;
                c.r[A13] = victim;
                wr_long(&c, active, victim);
                wr_word(&c, attacker + P::ATTACK_MODE, attack);
                wr_word(&c, victim + P::WRESTLERNUM, wrestler);
                wr_word(&c, victim + P::GETUP_TIME, previous);
                wr_word(&c, victim + P::DELAY_METER, delay);
                const bool port = m == &candidate;
                if (port && !register_getup_control(sym, error)) return 2;
                const auto sync_calls = c.sync_calls;
                const auto instructions = c.executed;
                if (port && direct) {
                    c.r[A10] = victim;
                    c.r[A13] = attacker;
                    if (!call_cpp<set_strike_recovery>(&c, {}, 1, StrikeActors{attacker, victim}) ||
                        c.r[A10] != victim || c.r[A13] != attacker || c.sync_calls != sync_calls) return 1;
                    c.r[A10] = attacker;
                    c.r[A13] = victim;
                } else {
                    if (!call(&c, start)) return port ? 1 : 2;
                    if (port && (!gsp_native_find(start)->calls || c.sync_calls != sync_calls + 1)) return 1;
                }
                if (port && c.executed != instructions) return 1;
                if (m == &original) {
                    const bool knockdown = attack == 3 || attack == 10 || attack == 11 || attack == 34;
                    const auto expected = previous ? previous : (knockdown ? eq::game::STAY_TIME : 0u);
                    const bool queued = !previous && !delay && rd_long(&c, table + 64 * attack + 32);
                    const auto child = rd_long(&c, victim);
                    if (rd_word(&c, victim + P::GETUP_TIME) != expected || bool(child) != queued ||
                        (queued && (child != first_free || rd_long(&c, child + eq::mproc::PWAKE) != announce ||
                                    rd_long(&c, child + eq::mproc::PA9) != wrestler))) return 2;
                    callbacks += queued;
                }
            }
            if (!machine_comparison::same(original, candidate)) {
                std::fprintf(stderr, "getup timing direct %d attack %u wrestler %u previous %u delay %u ST %08x/%08x\n",
                             direct, attack, wrestler, previous, delay, gsp_get_st(&original.cpu), gsp_get_st(&candidate.cpu));
                return 1;
            }
            ++cases;
        }
    }
    std::printf("%u recovery times and %u announcer processes matched with the candidate ROM recovery table erased\n",
                cases, callbacks);
    return callbacks ? 0 : 2;
}
