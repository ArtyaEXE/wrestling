#include "../screen_process.h"
#include <fstream>
#include <string>

namespace {
using namespace screen_bench;
namespace D = eq::display;
namespace G = eq::game;

enum class Scene { options, round_end, bonus, hint, hint_timer };
struct Route {
    const char *name;
    Scene scene;
    unsigned selection, press, frames;
    const char *active_wake;
    unsigned save_after;
};

bool seed(Process &run, const Route &route)
{
    const char *entry = nullptr;
    switch (route.scene) {
    case Scene::options: entry = "show_options"; break;
    case Scene::round_end: entry = "ZIP_HIM_ON"; break;
    case Scene::bonus: entry = "SPECIAL_MESSAGE"; break;
    case Scene::hint: entry = "display_dufus_message"; break;
    case Scene::hint_timer: entry = "dufus_msg_on"; break;
    }
    if (!entry || !run.restore(entry)) return false;
    run.core.poke32(run.sym("ACTIVE"), run.parent);
    run.core.poke32(run.parent, 0);
    if (route.scene == Scene::options) {
        run.word(run.sym("PSTATUS"), route.selection);
        run.word(run.sym("do_show_options"), 1);
        run.word(run.sym("in_finish_move"), 1);
        run.core.poke32(run.sym("p1powerup_request"), 0x85u);
        run.core.poke32(run.sym("p2powerup_request"), 0x51u);
    } else if (route.scene == Scene::round_end) {
        auto sprite = run.core.peek32(run.sym("OBJLST"));
        for (auto field : {P::PA8, P::PA9, P::PA10}) {
            if (!sprite) return false;
            run.core.poke32(run.parent + field, sprite);
            sprite = run.core.peek32(sprite);
        }
        const auto data = run.parent + P::PDATA;
        run.core.poke32(data + 0x100, route.selection & 1 ? 0x150000u : 0);
        run.core.poke32(data + 0x120, 0x1200000u);
        run.core.poke32(data + 0x140, route.selection & 2 ? 0xf8000000u : 0);
    } else if (route.scene == Scene::bonus) {
        run.core.poke32(run.parent + P::PA8, run.sym(route.selection ? "HITCOMBO" : "SECWND09"));
        run.core.poke32(run.parent + P::PA9, route.selection ? 2 : 1);
        run.core.poke32(run.parent + P::PA10, route.selection ? 19 : 0);
        run.core.poke32(run.parent + P::PA11, 202);
    } else {
        run.word(run.sym("PSTATUS"), 3);
        run.word(run.sym("p1winstreak"), 3);
        run.word(run.sym("p2winstreak"), 2);
        run.core.poke32(run.sym("p1dufus_msg_flags"), 0xf);
        run.core.poke32(run.sym("p2dufus_msg_flags"), 0xf);
        run.core.poke32(run.sym("award_ok_to_die"), 0);
        if (route.scene == Scene::hint) {
            run.core.poke32(run.parent + P::PA9, route.selection);
            run.core.poke32(run.parent + P::PA10, 1);
        } else {
            const auto fighter = run.sym("SPRCSTR") + 6 * P::SPRCSIZ;
            run.word(fighter + eq::plyr::PLYRNUM, route.selection);
            run.core.poke32(run.parent + P::PA9, 2);
            run.core.poke32(run.parent + P::PA10, fighter);
        }
    }
    return true;
}

bool check_route(const Route &route, bool reference, bool reverse)
{
    Process run;
    if (!run.init(!reference, true) || !seed(run, route)) return false;
    const auto active = run.sym("ACTIVE"), object_list = run.sym("OBJLST");
    const auto awake = run.sym(route.active_wake);
    const auto starting_frame = run.core.frame_count();
    const std::string name = std::string("standalone_motion_") + route.name;
    const std::string ref_state = name + "_reference.state", cpp_state = name + "_standalone.state";
    const bool record = reference && !reverse;
    std::fstream trace(name + ".trace", std::ios::binary | (record ? std::ios::out : std::ios::in));
    if (!trace || !active || !awake) return false;

    uint32_t slot_at_checkpoint = 0;
    unsigned closed = 0;
    using Tick = std::array<uint64_t, 7>;
    auto advance = [&](unsigned frame) {
        ArcadeInput input{};
        if (route.press && frame >= route.press && frame < route.press + 5) input.player[0] = BTN_PUNCH;
        if (route.scene == Scene::options && frame == 12) run.word(run.sym("in_finish_move"), 0);
        if (route.scene == Scene::hint && frame == 28) run.core.poke32(run.sym("award_ok_to_die"), 1);
        if (!run.core.step(input) || (!reference && run.core.used_virtual_cpu())) {
            std::fprintf(stderr, "%s step %u: %s\n", route.name, frame, run.core.error().c_str());
            return false;
        }
        slot_at_checkpoint = 0;
        uint32_t parent_wake = 0;
        for (auto slot = run.core.peek32(active); slot; slot = run.core.peek32(slot)) {
            const auto wake = run.core.peek32(slot + P::PWAKE);
            if (slot == run.parent) parent_wake = wake;
            if (wake == awake && !slot_at_checkpoint) slot_at_checkpoint = slot;
        }
        unsigned bars = 0;
        if (route.scene == Scene::options) {
            for (auto sprite = run.core.peek32(object_list); sprite; sprite = run.core.peek32(sprite)) {
                const auto id = run.word(sprite + D::OID);
                bars += id == G::TYPVELALWAYS + 0x10 || id == G::TYPVELALWAYS + 0x11;
            }
            if (!closed && !run.word(run.sym("do_show_options"))) closed = frame;
        }
        const Tick tick{run.core.game_hash(), parent_wake, bars, slot_at_checkpoint,
                        slot_at_checkpoint ? run.word(slot_at_checkpoint + P::PTIME) : 0,
                        slot_at_checkpoint ? run.core.peek32(slot_at_checkpoint + P::PA9) : 0,
                        slot_at_checkpoint ? run.core.peek32(slot_at_checkpoint + P::PSPTR) : 0};
        if (record) return bool(trace.write(reinterpret_cast<const char *>(tick.data()), sizeof tick));
        Tick wanted{};
        if (!trace.read(reinterpret_cast<char *>(wanted.data()), sizeof wanted)) return false;
        if (wanted == tick) return true;
        std::fprintf(stderr, "%s diverged at frame %u\n", route.name, frame);
        for (size_t i = 0; i < tick.size(); ++i) if (wanted[i] != tick[i])
            std::fprintf(stderr, "  field %zu %llx != %llx\n", i, static_cast<unsigned long long>(tick[i]),
                         static_cast<unsigned long long>(wanted[i]));
        return false;
    };

    if (!reverse) {
        unsigned saved = 0;
        for (unsigned frame = 1; frame <= route.frames; ++frame) {
            if (!advance(frame)) return false;
            if (!saved && slot_at_checkpoint && frame >= route.save_after) {
                if (!run.core.save_state(reference ? ref_state : cpp_state)) return false;
                saved = frame;
            }
        }
        if (!saved || run.core.peek32(active)) return false;
        if (route.scene == Scene::options && (!closed || closed > (route.press ? route.press + 4 : route.frames))) return false;
        if (reference) return true;
    }
    const bool check_old_stack = !reference && awake == run.sym("AWARD::__blk325.dufus_wait.wake");
    for (unsigned format = 0; format <= unsigned(check_old_stack); ++format) {
        if (!run.core.load_state(reverse ? cpp_state : ref_state)) return false;
        const auto saved = static_cast<unsigned>(run.core.frame_count() - starting_frame);
        if (!saved || saved >= route.frames) return false;
        if (format == 1) {
            const auto stack = run.core.peek32(run.parent + P::PSPTR);
            const auto prior = run.core.peek32(stack);
            run.core.poke32(stack, run.core.peek32(stack + 64));
            run.core.poke32(stack + 64, prior);
        }
        trace.seekg(std::streamoff(saved) * sizeof(Tick));
        for (unsigned frame = saved + 1; frame <= route.frames; ++frame) if (!advance(frame)) return false;
    }
    return true;
}
} // namespace

bool check_standalone_message_motion(bool reference, bool reverse)
{
    const Route routes[] = {
        {"options_timeout", Scene::options, 3, 0, 170, "AWARD::__blk520.list_end.wake", 13},
        {"options_press", Scene::options, 1, 65, 78, "AWARD::__blk510.show_opt_wait.wake", 55},
        {"round_end_bar", Scene::round_end, 0, 0, 30, "LIFEBAR::NOTHING_IN_A9.wake", 8},
        {"round_end_group", Scene::round_end, 3, 0, 30, "LIFEBAR::NOTHING_IN_A9.wake", 19},
        {"second_wind", Scene::bonus, 0, 0, 130, "LIFEBAR::MOVE_IT_ON.wake1", 8},
        {"combo_digits", Scene::bonus, 1, 0, 110, "LIFEBAR::MOVE_IT_OFF.wake", 81},
        {"left_hint", Scene::hint, 0, 0, 38, "AWARD::__blk325.dufus_wait.wake", 3},
        {"right_hint", Scene::hint, 1, 0, 38, "AWARD::__blk325.dufus_done.wake", 20},
        {"hint_press", Scene::hint_timer, 1, 60, 72, "AWARD::__blk325.wait_die_loop.wake", 57},
    };
    for (const auto &route : routes) {
        if (check_route(route, reference, reverse)) continue;
        std::fprintf(stderr, "%s failed (%s%s)\n", route.name, reference ? "reference" : "standalone",
                     reverse ? " restoring" : "");
        return false;
    }
    if (reference && reverse) std::puts("Option bars, hints and messages matched frame by frame and resumed snapshots both ways");
    return true;
}
