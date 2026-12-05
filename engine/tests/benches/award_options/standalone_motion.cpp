#include "../screen_process.h"
#include <fstream>
#include <string>

namespace {
using namespace screen_bench;
namespace D = eq::display;
namespace G = eq::game;

enum class Scene { options, round_end, bonus, hint, hint_timer, awards, perfect, title_glints, disqual };
struct Route {
    const char *name;
    Scene scene;
    unsigned selection, press, frames;
    const char *active_wake;
    unsigned save_after;
};

void seed_awards(Process &run, unsigned selection)
{
    const auto fighter = run.sym("SPRCSTR") + 6 * P::SPRCSIZ;
    run.word(fighter + eq::plyr::PLYR_SIDE, selection & 1);
    run.core.poke32(run.parent + P::PA10, fighter);
    run.word(run.sym("PSTATUS"), 3);
    run.word(run.sym("royal_rumble"), selection == 3);
    run.core.poke32(run.sym("award_ok_to_die"), 0);
    run.core.poke32(run.sym("p1icon_total"), 31);
    run.core.poke32(run.sym("p2icon_total"), 17);
    for (unsigned side : {0u, 1u}) {
        const auto awards = run.sym(side ? "p2mtch_award" : "p1mtch_award");
        for (unsigned i = 0; i < G::NUM_AWARDS; i += 4) run.core.poke32(awards + i * 8, 0);
        if (!side && selection == 2) continue;
        // Four icons fit as three. Other rows cover a five, five plus singles, and a ten.
        run.core.poke32(awards, 0x06040301);
        run.core.poke32(awards + 32, 0x000a0902);
        run.core.poke32(awards + G::PERFECT_AWD * 8, 4);
    }
}

bool seed(Process &run, const Route &route)
{
    const char *entry = nullptr;
    switch (route.scene) {
    case Scene::options: entry = "show_options"; break;
    case Scene::round_end: entry = "ZIP_HIM_ON"; break;
    case Scene::bonus: entry = "SPECIAL_MESSAGE"; break;
    case Scene::hint: entry = "display_dufus_message"; break;
    case Scene::hint_timer: entry = "dufus_msg_on"; break;
    case Scene::awards: entry = "create_end_rnd_awards"; break;
    case Scene::perfect: entry = "CREATE_PERFECT"; break;
    case Scene::title_glints: entry = "SPRINKLE_GLINTS"; break;
    case Scene::disqual: entry = "CREATE_DISQUAL"; break;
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
        run.core.poke32(run.core.peek32(run.parent + P::PSPTR), run.sym("LIFEBAR::WHICH_BAR_SET.after_zip_him_on"));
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
        const char *const images[]{"SECWND09", "HITCOMBO", "xDAMAGE", "HITCOMBO", "SUPER_1"};
        const unsigned sides[]{1, 2, 2, 1, 2}, counts[]{0, 19, 5, 20, 0};
        run.core.poke32(run.parent + P::PA8, run.sym(images[route.selection]));
        run.core.poke32(run.parent + P::PA9, sides[route.selection]);
        run.core.poke32(run.parent + P::PA10, counts[route.selection]);
        run.core.poke32(run.parent + P::PA11, 202);
    } else if (route.scene == Scene::awards) {
        seed_awards(run, route.selection);
    } else if (route.scene == Scene::perfect) {
        const auto winner = run.sym("SPRCSTR");
        run.word(winner + eq::plyr::PLYRNUM, 0);
        run.word(run.sym("PERFECT_WINS"), route.selection);
        run.core.poke32(run.parent + P::PA10, winner);
        run.core.poke32(run.sym("match_time"), 0);
    } else if (route.scene == Scene::title_glints) {
        run.core.poke32(run.parent + P::PA8, (102u << 16) | 7u);
        run.core.poke32(run.parent + P::PA9, 4);
        run.core.poke32(run.parent + P::PA10, run.sym("WHERE_WRESTLMANIA_SPARKLES"));
    } else if (route.scene == Scene::disqual) {
        run.core.poke32(run.sym("match_time"), 0);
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
    const auto awake = route.active_wake ? run.sym(route.active_wake) : 0;
    const auto award_done = run.sym("award_ok_to_die");
    const auto checkpoint_local = route.scene == Scene::awards && awake == run.sym("AWARD::__blk281.wait.wake")
        ? P::PA8 : P::PA9;
    const auto starting_frame = run.core.frame_count();
    const std::string name = std::string("standalone_motion_") + route.name;
    const std::string ref_state = name + "_reference.state", cpp_state = name + "_standalone.state";
    const bool record = reference && !reverse;
    std::fstream trace(name + ".trace", std::ios::binary | (record ? std::ios::out : std::ios::in));
    if (!trace || !active || (route.active_wake && !awake)) return false;

    uint32_t slot_at_checkpoint = 0;
    unsigned closed = 0;
    using Tick = std::array<uint64_t, 7>;
    auto advance = [&](unsigned frame) {
        ArcadeInput input{};
        if (route.press && frame >= route.press && frame < route.press + 5) input.player[0] = BTN_PUNCH;
        if (route.scene == Scene::options && frame == 12) run.word(run.sym("in_finish_move"), 0);
        if (route.scene == Scene::hint && frame == 28) run.core.poke32(award_done, 1);
        if (route.scene == Scene::awards && run.core.peek32(award_done) == 3) run.core.poke32(award_done, 4);
        if (!run.core.step(input) || (!reference && run.core.used_virtual_cpu())) {
            std::fprintf(stderr, "%s step %u: %s\n", route.name, frame, run.core.error().c_str());
            return false;
        }
        slot_at_checkpoint = 0;
        uint32_t parent_wake = 0;
        for (auto slot = run.core.peek32(active); slot; slot = run.core.peek32(slot)) {
            const auto wake = run.core.peek32(slot + P::PWAKE);
            if (slot == run.parent) parent_wake = wake;
            if (awake && wake == awake && !slot_at_checkpoint) slot_at_checkpoint = slot;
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
                        slot_at_checkpoint ? run.core.peek32(slot_at_checkpoint + checkpoint_local) : 0,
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

    if (!reverse || !route.active_wake) {
        unsigned saved = 0;
        for (unsigned frame = 1; frame <= route.frames; ++frame) {
            if (!advance(frame)) return false;
            if (!saved && slot_at_checkpoint && frame >= route.save_after) {
                if (!run.core.save_state(reference ? ref_state : cpp_state)) return false;
                saved = frame;
            }
        }
        if ((route.active_wake && !saved) || run.core.peek32(active)) return false;
        if (route.scene == Scene::options && (!closed || closed > (route.press ? route.press + 4 : route.frames))) return false;
        if (route.scene == Scene::awards) {
            const uint32_t left = route.selection >= 2 ? 31 : 70;
            const uint32_t right = route.selection == 3 ? 17 : route.selection == 2 ? 56 : 55;
            if (run.core.peek32(award_done) != (route.selection == 3 ? 0u : 4u) ||
                run.core.peek32(run.sym("p1icon_total")) != left || run.core.peek32(run.sym("p2icon_total")) != right) {
                std::fprintf(stderr, "%s unexpected final award status or icon totals\n", route.name);
                return false;
            }
        }
        if (reference || !route.active_wake) return true;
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
        {"damage_one_digit", Scene::bonus, 2, 0, 110, "LIFEBAR::MOVE_IT_ON.wake1", 5},
        {"combo_twenty", Scene::bonus, 3, 0, 110, "LIFEBAR::MOVE_IT_ON.wake1", 12},
        {"plain_bonus", Scene::bonus, 4, 0, 110, "LIFEBAR::MOVE_IT_ON.wake2", 25},
        {"left_hint", Scene::hint, 0, 0, 38, "AWARD::__blk325.dufus_wait.wake", 3},
        {"right_hint", Scene::hint, 1, 0, 38, "AWARD::__blk325.dufus_done.wake", 20},
        {"hint_press", Scene::hint_timer, 1, 60, 72, "AWARD::__blk325.wait_die_loop.wake", 57},
        {"left_round_awards", Scene::awards, 0, 0, 315, "AWARD::__blk239.zout_done.wake", 4},
        {"right_round_awards_fast", Scene::awards, 1, 36, 315, "AWARD::__blk281.quick_states.wake", 36},
        {"round_no_awards", Scene::awards, 2, 0, 45, "AWARD::__blk281.wait.wake", 6},
        {"rumble_no_awards", Scene::awards, 3, 0, 8, nullptr, 0},
        {"perfect_copies", Scene::perfect, 0, 0, 330, "LIFEBAR::COPY_OBJ_AND_MOVE_UP2.wake", 8},
        {"double_perfect_glints", Scene::perfect, 1, 0, 330, "NEXT_SPARKLE", 90},
        {"title_glints", Scene::title_glints, 0, 0, 235, "NEXT_SPARKLE", 45},
        {"disqualification_copies", Scene::disqual, 0, 0, 330, "LIFEBAR::COPY_OBJ_AND_MOVE_UP2.wake", 8},
    };
    for (const auto &route : routes) {
        if (check_route(route, reference, reverse)) continue;
        std::fprintf(stderr, "%s failed (%s%s)\n", route.name, reference ? "reference" : "standalone",
                     reverse ? " restoring" : "");
        return false;
    }
    if (reference && reverse)
        std::printf("%zu HUD and presentation routes matched frame by frame and resumed snapshots both ways\n",
                    std::size(routes));
    return true;
}
