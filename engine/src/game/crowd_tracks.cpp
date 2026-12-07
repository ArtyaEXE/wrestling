// CROWD.ASM shares its frame and repeat interpreter between the arena crowd and individual animated displays.
#include "game/animation_legacy.h"
#include "game/crowd_tracks.h"
#include "xlat/crowd_animation.inc"
#include "xlat/eq.h"
#include <iterator>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace I = eq::sys;
// BOBJANIM layout in bit addresses. Crowd table entries include two alternate cheer scripts.
constexpr uint32_t time_left = 32, current_frame = 48, first_cheer = 80, second_cheer = 112;
constexpr uint32_t repeat_start = 144, repeat_count = 176, track_size = 192, track_count = 30;
struct {
    uint32_t list, scripts, process, reduce_bog, ticks, objects, sleep, wake;
} crowd;
native::Probe tick("animate_back: tick"), frame("animate_back: next frame"), end("animate_back: end"),
    branch("animate_back: goto"), wait("animate_back: random wait"), repeat("animate_back: random repeat count"),
    again("animate_back: repeat"), finished("animate_back: repeats over"), code("animate_back: script callback"),
    indirect("animate_back: indirect target outside command table");
native::Probe initialized("crowd: initialized tracks"), advanced("crowd: an entry"), slow("crowd: reduce_bog: long sleep"),
    odd("crowd: odd tick: background frames"), changed("crowd: a background object takes its frame"),
    mirrored("crowd: flipped object");

uint32_t read_next(gsp_t *c, uint32_t &cursor, int field)
{
    const auto value = load_field(c, cursor, field);
    cursor += c->fs[field];
    return value;
}

int wait_for_tick(gsp_t *c)
{
    c->r[A14] = rd_word(c, crowd.reduce_bog);
    const auto delay = c->r[A14] ? 0x7fffu : 1u;
    if (c->r[A14]) native::hit(slow);
    set_result_flags(c, delay);
    return sleep(c, crowd.sleep, delay, crowd.wake);
}

int start_crowd(gsp_t *c)
{
    auto &r = c->r;
    native::hit(initialized);
    store_field(c, crowd.process, 1, r[A13]);
    r[A1] = crowd.scripts;
    r[A2] = crowd.list;
    for (r[A0] = track_count; r[A0]; --r[A0]) {
        r[A3] = read_next(c, r[A1], 1);
        store_field(c, r[A2] + time_left, 0, read_next(c, r[A3], 0));
        store_field(c, r[A2] + current_frame, 1, read_next(c, r[A3], 1));
        store_field(c, r[A2], 1, r[A3]);
        store_field(c, r[A2] + first_cheer, 1, read_next(c, r[A1], 1));
        store_field(c, r[A2] + second_cheer, 1, read_next(c, r[A1], 1));
        store_field(c, r[A2] + repeat_start, 1, 0);
        store_field(c, r[A2] + repeat_count, 0, 0);
        r[A2] = gsp_add(c, r[A2], track_size, 0);
    }
    store_field(c, r[A2], 1, 0);
    return wait_for_tick(c);
}

void update_sprite(gsp_t *c)
{
    auto &r = c->r;
    const auto object = r[A8];
    const auto depth = rd_word(c, object + D::OZPOS);
    r[A0] = gsp_srl(c, depth, 1);
    if (depth & 1) return;
    gsp_sub(c, r[A0], track_count - 1, 0);
    if (static_cast<int32_t>(r[A0]) > static_cast<int32_t>(track_count - 1)) return;
    r[A0] = load_field(c, crowd.list + track_size * r[A0] + current_frame, 1);
    r[A1] = load_field(c, object + D::OIMG, 1);
    if (!gsp_sub(c, r[A1], r[A0], 0)) return;
    native::hit(changed);
    const auto image = r[A0];
    r[A1] = rd_word(c, object + D::OCTRL);
    // The background system already owns ODXOFF/ODYOFF. Crowd objects keep their previous image origin in velocity.
    r[A4] = rd_word(c, image + I::IANIOFFX);
    r[A5] = 0;
    if (r[A1] & D::M_FLIPH) {
        native::hit(mirrored);
        r[A4] = 0u - r[A4];
        r[A14] = rd_word(c, image + I::ISIZEX);
        r[A5] = rd_word(c, object + D::OSIZEX) - r[A14];
    }
    r[A2] = rd_word(c, object + D::OXPOS) + rd_word(c, object + D::OXVEL) - r[A4] + r[A5];
    store_field(c, object + D::OXPOS, 0, r[A2]);
    store_field(c, object + D::OXVEL, 0, r[A4]);
    r[A4] = rd_word(c, image + I::IANIOFFY);
    r[A2] = rd_word(c, object + D::OYPOS) + rd_word(c, object + D::OYVEL);
    r[A2] = gsp_sub(c, r[A2], r[A4], 0);
    store_field(c, object + D::OYPOS, 0, r[A2]);
    store_field(c, object + D::OYVEL, 0, r[A4]);
    r[A2] = image; r[A3] = r[A1];
    store_field(c, object + D::OIMG, 1, image);
    store_field(c, object + D::OSIZE, 1, load_field(c, image, 1));
    store_field(c, object + D::OSAG, 1, load_field(c, image + I::ISAG, 1));
    write_raw(c, object + D::OCTRL + 7, 5, read_raw(c, image + I::ICTRL + 7, 5));
    c->fs[0] = 16; c->fe[0] = 1;
}

int update_crowd(gsp_t *c)
{
    auto &r = c->r;
    r[A4] = crowd.list - track_size;
    for (;;) {
        r[A4] = gsp_add(c, r[A4], track_size, 0);
        if (!load_field(c, r[A4], 1)) break;
        native::hit(advanced);
        if (!advance_crowd_track(c, r[A4])) return 1;
    }
    if (rd_word(c, crowd.ticks) & 1) {
        native::hit(odd);
        r[A8] = load_field(c, crowd.objects, 1);
        do {
            update_sprite(c);
            r[A8] = load_field(c, r[A8], 1);
        } while (r[A8]);
    }
    return wait_for_tick(c);
}
}

bool advance_crowd_track(gsp_t *c, uint32_t track, unsigned caller_slots, CrowdTrackFrame *result)
{
    using animation_abi::CrowdOpcode;
    using animation_abi::crowd_commands;
    auto &r = c->r;
    r[A4] = track;
    native::hit(tick);
    r[A14] = gsp_sub(c, rd_word(c, track + time_left), 1, 0);
    if (r[A14]) {
        const auto left = r[A14];
        store_field(c, track + time_left, 0, left);
        r[A14] = 1;
        // The machine's answer here is what gsp_sub left: positive means the countdown is still running,
        // negative (the track was at zero) is the N flag's "ended" the old step read.
        if (result) *result = static_cast<int32_t>(left) > 0 ? CrowdTrackFrame::waiting : CrowdTrackFrame::ended;
        return true;
    }
    auto next = load_field(c, track, 1);
    const auto operand = [&](int field) {
        const auto value = read_next(c, next, field);
        r[A5] = next;
        return value;
    };
    for (;;) {
        const auto pc = next;
        r[A14] = operand(0);
        if (static_cast<int32_t>(r[A14]) >= 0) {
            native::hit(frame);
            store_field(c, track + time_left, 0, r[A14]);
            store_field(c, track + current_frame, 1, operand(1));
            store_field(c, track, 1, next);
            r[A14] = gsp_sub(c, 1, 1, 0);
            if (result) *result = CrowdTrackFrame::image;
            return true;
        }
        const auto opcode = r[A14] & 0x7fffu;
        r[A14] = crowd_command_address(c, opcode);
        set_result_flags(c, r[A14]);
        if (opcode >= std::size(crowd_commands) || r[A14] != crowd_commands[opcode]) {
            native::hit(indirect);
            return defer_crowd_opcode(c, pc, caller_slots);
        }
        switch (static_cast<CrowdOpcode>(opcode)) {
        case CrowdOpcode::end:
            native::hit(end);
            r[A14] = ~0u;
            set_result_flags(c, r[A14]);
            if (result) *result = CrowdTrackFrame::ended;
            return true;
        case CrowdOpcode::go_to:
            native::hit(branch);
            next = load_field(c, next, 1);
            store_field(c, track, 1, next);
            r[A5] = next;
            break;
        case CrowdOpcode::random_wait: {
            native::hit(wait);
            const auto maximum = operand(0);
            const auto delay = draw_zero_to(c, maximum, (caller_slots + 1) * 32);
            store_field(c, track + time_left, 0, delay);
            store_field(c, track, 1, next);
            if (result) *result = CrowdTrackFrame::waiting;
            return true;
        }
        case CrowdOpcode::random_repeat: {
            native::hit(repeat);
            const auto maximum = operand(0);
            store_field(c, track + repeat_start, 1, next);
            const auto count = draw_zero_to(c, maximum, (caller_slots + 1) * 32);
            store_field(c, track + repeat_count, 0, count);
            break;
        }
        case CrowdOpcode::next_repeat:
            r[A0] = gsp_sub(c, rd_word(c, track + repeat_count), 1, 0);
            store_field(c, track + repeat_count, 0, r[A0]);
            if (static_cast<int32_t>(r[A0]) > 0) {
                native::hit(again);
                next = load_field(c, track + repeat_start, 1);
                store_field(c, track, 1, next);
                r[A5] = next;
            } else {
                native::hit(finished);
                r[A0] = 0; c->z = 1;
                store_field(c, track + repeat_count, 0, 0);
            }
            break;
        case CrowdOpcode::code:
            native::hit(code);
            r[A0] = operand(1);
            set_result_flags(c, r[A0]);
            if (!run_crowd_callback(c, r[A0], caller_slots)) return false;
            break;
        }
    }
}

namespace {
struct {
    uint32_t side1, side2, side3, dave;
} cheer;
native::Probe cheering("crowd_cheer"), random_people("crowd_cheer: random people"), left_out("crowd_cheer: not this one"),
    busy("crowd_cheer: already cheering"), overridden("crowd_cheer: override"), long_cheer("crowd_cheer: long"),
    side_crowd("crowd_cheer: the side crowd at once");

} // namespace

// crowd_cheer: the crowd's cheer scripts started (a3 bit 0 long, bit 1 over a cheer already going, bit 2 only a4
// percent of them); the side crowd's parts together; then START_FLASHES.
bool crowd_cheer(gsp_t *c)
{
    auto &r = c->r;
    native::hit(cheering);
    r[A7] = 0;
    c->z = 1;
    if ((r[A3] >> eq::game::B_RANDOM) & 1) {
        native::hit(random_people);
        r[A7] = r[A4];
        set_result_flags(c, r[A7]);
    }
    r[A4] = crowd.list;
    r[A5] = track_count;
    r[A6] = 1;
    const auto start = [&](uint32_t entry) {
        store_field(c, entry, 1, load_field(c, entry + first_cheer, 1));
        wr_word(c, entry + time_left, r[A6]);
    };
    do {
        r[A1] = load_field(c, r[A4] + first_cheer, 1);
        if (r[A1] == cheer.side2 || r[A1] == cheer.side3 || r[A1] == cheer.dave) {
            // the side crowd's other parts go with side 1; Dave never cheers
        } else {
            r[A0] = r[A7];
            set_result_flags(c, r[A0]);
            bool skip = false;
            if (r[A0] != 0) {
                skip = !roll_chance(c, r[A0]);
                if (skip) native::hit(left_out);
            }
            if (!skip && !((r[A3] >> eq::game::B_OVERRIDE) & 1)) {
                r[A8] = load_field(c, r[A4] + first_cheer, 1);
                r[A9] = load_field(c, r[A4], 1);
                gsp_sub(c, r[A9], r[A8], 0);
                skip = static_cast<int32_t>(r[A9]) >= static_cast<int32_t>(r[A8]);
                if (skip) native::hit(busy);
            } else if (!skip)
                native::hit(overridden);
            if (!skip) {
                store_field(c, r[A4], 1, load_field(c, r[A4] + first_cheer, 1));
                if ((r[A3] >> eq::game::B_L_OR_S) & 1) {
                    native::hit(long_cheer);
                    store_field(c, r[A4], 1, load_field(c, r[A4] + second_cheer, 1));
                }
                wr_word(c, r[A4] + time_left, r[A6]);
                r[A1] = load_field(c, r[A4] + first_cheer, 1);
                gsp_sub(c, r[A1], cheer.side1, 0);
                if (r[A1] == cheer.side1) {
                    native::hit(side_crowd);
                    for (uint32_t step : {1u, 1u, 2u}) {
                        r[A4] += step * track_size;
                        start(r[A4]);
                    }
                    r[A5] = gsp_sub(c, r[A5], 4, 0);
                }
            }
        }
        r[A4] = gsp_add(c, r[A4], track_size, 0);
    } while (--r[A5]);
    return call_cpp<start_arena_flashes>(c);
}

// DO_CROWD_CHEER: a long cheer of everyone, over what is going on.
bool cheer_everyone(gsp_t *c)
{
    c->r[A3] = eq::game::C_OVERIDE | eq::game::C_LONG;
    c->r[A4] = 0;
    c->z = 1;
    return crowd_cheer(c);
}

void bind_crowd_tracks(const Symbols &s)
{
    bind_random(s);
    crowd = {s("CROWDDATA"), s("CROWD_ANIMS"), s("crowd_process"), s("reduce_bog"), s("PCNT"), s("BAKLST"),
             s("PRCSLP"), s("CROWD::__blk5.slp.wake")};
    bind_crowd_animation_legacy(s);
}

void bind_crowd_cheer(const Symbols &s)
{
    bind_crowd_tracks(s);
    bind_arena_flashes(s);
    cheer = {s("__blk5#side1_cheer1"), s("__blk5#side2_cheer1"), s("__blk5#side3_cheer1"), s("__blk5#dave_cheer1")};
}

bool register_crowd_tracks(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_crowd_cheer(s);
    const auto start = s("crowd_anim"), advance = s("animate_back");
    const auto cheer_entry = s("crowd_cheer"), everyone = s("DO_CROWD_CHEER");
    if (!error.empty()) return false;
    if (!register_native_entry(cheer_entry, [](gsp_t *c) { return crowd_cheer(c) && !c->stop ? returns(c) : 1; },
                             "crowd_cheer") ||
        !register_native_entry(everyone, [](gsp_t *c) { return cheer_everyone(c) && !c->stop ? returns(c) : 1; },
                             "DO_CROWD_CHEER")) {
        error = "cannot register crowd_cheer";
        return false;
    }
    if (!register_native_entry(start, start_crowd, "crowd_anim") ||
        !register_native_entry(crowd.wake, update_crowd, "crowd_anim: tick") ||
        !register_native_entry(advance, [](gsp_t *c) { return advance_crowd_track(c, c->r[A4], 0) ? returns(c) : 1; },
                                  "animate_back")) {
        error = "cannot register crowd tracks";
        return false;
    }
    return true;
}
}
