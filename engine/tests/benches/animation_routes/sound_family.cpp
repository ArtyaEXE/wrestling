#include "../machine_compare.h"
#include "../sound_writes.h"
#include <array>

namespace {
using namespace wwf;
using namespace wwf::game;

constexpr const char *targets[] = {
    "HIT_THE_MAT", "WALK_SOUND", "SMALL_RUN", "SMALL_BOUNCE", "CALL_SPECIAL_MOVE", "CALL_THROWN_OUT",
    "CALL_OTHER_AVERAGE", "CALL_NASTY_MOVE", "CALL_SETUP", "CALL_MISSES", "CALL_ANI_AVERAGE_MOVE",
    "FIND_AND_KILL_ENDLESS", "DO_SCREAM", "MAKE_HIM_SCREAM", "DO_FLAME_HIT_SND", "DO_CROWD_CHEER",
    "DO_BLOCKED", "DO_FLAME_SND", "MAYBE_BOUNCE_ROPE", "DO_WAIL", "GOUGE_SOUND", "CALL_BONE_BREAK",
    "DO_RAZOR_RUG_SPEECH", "DO_DOINK_SLAM", "DO_CHOKE", "DO_OTHERNONO", "DO_NONO", "DO_BRET_PUSH",
    "DO_DOINK_PUSH", "DO_SHAWN_PUSH", "DO_RAZOR_PUSH", "DO_LEX_PUSH"
};
constexpr uint32_t unused_stack_word = 0x81234567;

bool run(machine::Machine &m, const char *target, bool native, unsigned variant, std::vector<int> &writes)
{
    if (!m.load_state("ladder.state")) return false;
    auto sym = [&](const char *name) { return m.symbol(name); };
    gsp_native_clear();
    game_ram_bytes = m.ram.data();
    std::string error;
    if (native && !wwf::native::register_all(sym, error)) {
        std::fprintf(stderr, "Sound fixture registration: %s\n", error.c_str());
        return false;
    }

    auto &c = m.cpu;
    gsp_set_st(&c, 0x30);
    c.trace = nullptr;
    sound_bench::prepare(m);
    m.user = &writes;
    m.sound_byte = [](void *user, int byte) { static_cast<std::vector<int> *>(user)->push_back(byte); };
    wr_long(&c, sym("RAND"), 0x55555555u * variant);
    wr_word(&c, sym("SOUNDSUP"), variant & 1u);
    wr_word(&c, sym("reduce_bog"), 0);
    wr_word(&c, sym("ENDLESS_SOUND"), variant & 1u);

    const auto fighter = sym("SPRCSTR") + (variant / 2u) * eq::mproc::SPRCSIZ;
    const auto partner = sym("SPRCSTR") + (1u - variant / 2u) * eq::mproc::SPRCSIZ;
    const auto script = c.r[SP] - 0x2000;
    const auto saved_track = c.r[SP] - 64;
    c.r[A3] = 0;
    c.r[A4] = script;
    c.r[A10] = fighter + ((variant & 1u) ? eq::plyr::ANIMODE2 : eq::plyr::ANIMODE);
    c.r[A13] = fighter;
    wr_word(&c, fighter + eq::plyr::RPT_COUNT, variant);
    wr_long(&c, fighter + eq::plyr::WHOIHIT, partner);
    wr_long(&c, fighter + eq::plyr::ATTACH_PROC, partner);
    wr_long(&c, saved_track, unused_stack_word);
    const auto destination = sym(target), decoder = sym("_next_command1");
    if (!destination || !decoder) return false;
    wr_word(&c, script, eq::anim::ANI_CODE);
    wr_long(&c, script + 16, destination);
    wr_word(&c, script + 48, eq::anim::ANI_END);

    if (!native) return call(&c, decoder);
    const auto *entry = gsp_native_find(decoder);
    if (!entry) return false;
    c.running_slice = GSP_DIRECT_TASK;
    gsp_push(&c, kGspBack);
    c.pc = decoder;
    entry->fn(&c);
    if (rd_long(&c, saved_track) != unused_stack_word) {
        std::fprintf(stderr, "Animation sound wrote the saved track slot: %s\n", target);
        return false;
    }
    return !c.stop && c.pc == kGspBack && !c.traps && !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls;
}
}

int check_sound_family()
{
    std::array<machine::Machine, 2> machines;
    for (auto &machine : machines) {
        std::string error;
        if (!machine.init("../../xlat", error)) return 2;
    }
    unsigned cases = 0, written = 0;
    for (const auto *target : targets) for (unsigned variant = 0; variant < 4; ++variant) {
        std::array<std::vector<int>, 2> writes;
        if (!run(machines[0], target, false, variant, writes[0]) || !run(machines[1], target, true, variant, writes[1]) ||
            writes[0] != writes[1] || !machine_comparison::same(machines[0], machines[1])) {
            std::fprintf(stderr, "Animation sound differs: %s, variant %u, writes %zu/%zu, flags %08x/%08x\n", target,
                         variant, writes[0].size(), writes[1].size(), gsp_get_st(&machines[0].cpu), gsp_get_st(&machines[1].cpu));
            return 1;
        }
        ++cases;
        written += static_cast<unsigned>(writes[0].size());
    }
    std::printf("%u cases across %zu animation sounds matched original game RAM and %u audio bytes\n",
                cases, std::size(targets), written);
    return written ? 0 : 1;
}
