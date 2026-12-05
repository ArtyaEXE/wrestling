#include "../machine_compare.h"
#include "game/fighter_motion.h"
#include "xlat/eq.h"

namespace {
using namespace wwf;
using namespace wwf::game;
namespace P = eq::plyr;

bool geometry(machine::Machine &m, std::string &error)
{
    return m.bind_process_pool(error) && m.bind_roster(error) && m.bind_fighter_motion(error);
}

bool activity_fields(gsp_t *c, uint32_t fighter)
{
    constexpr std::pair<FighterWord, uint32_t> fields[] = {
        {FighterWord::roll_position, P::ROLL_POS}, {FighterWord::getup_time, P::GETUP_TIME},
        {FighterWord::allowed_directions, P::CAN_MOVE_DIR}, {FighterWord::temporary_directions, P::CAN_MOVE_TEMP},
        {FighterWord::x_bound, P::X_BOUND}, {FighterWord::z_bound, P::Z_BOUND},
        {FighterWord::move_direction, P::MOVE_DIR}, {FighterWord::facing, P::FACING_DIR},
        {FighterWord::next_facing, P::NEW_FACING_DIR}, {FighterWord::hit_blocker, P::HITBLOCKER},
        {FighterWord::hit_side, P::PLYR_HIT_SIDE}, {FighterWord::ring_level, P::INRING},
        {FighterWord::ground_height, P::GROUND_Y}, {FighterWord::roster_slot, P::PLYRNUM},
        {FighterWord::character, P::WRESTLERNUM}, {FighterWord::control_type, P::PLYR_TYPE},
        {FighterWord::team, P::PLYR_SIDE}, {FighterWord::mode, P::PLYRMODE},
        {FighterWord::attack_mode, P::ATTACK_MODE}, {FighterWord::attack_type, P::ATTACK_TYPE},
        {FighterWord::attack_time, P::ATTACK_TIME}, {FighterWord::dizzy, P::PLYR_DIZZY},
        {FighterWord::dizzy_count, P::PLYR_DIZZY_CNT},
    };
    for (const auto &[field, offset] : fields) {
        wr_word(c, fighter + offset, 0x8000u + offset);
        if (fighter_word(c, fighter, field) != 0xffff8000u + offset) {
            std::fprintf(stderr, "Fighter activity read differs at offset %03x\n", offset);
            return false;
        }
        set_fighter_word(c, fighter, field, offset);
        if (rd_word(c, fighter + offset) != offset) {
            std::fprintf(stderr, "Fighter activity write differs at offset %03x\n", offset);
            return false;
        }
    }
    set_fighter_word(c, fighter, FighterWord::mode, 0x8001);
    c->c = c->v = 1;
    if (observe_fighter_word(c, fighter, FighterWord::mode) != 0xffff8001u || !c->n || c->z || !c->c || c->v) {
        std::fputs("Fighter activity observation lost the signed value or flags\n", stderr);
        return false;
    }
    c->fs[0] = 32;
    if (fighter_word(c, fighter, FighterWord::mode) != rd_long(c, fighter + P::PLYRMODE)) {
        std::fputs("Fighter activity read ignored the compatibility field width\n", stderr);
        return false;
    }
    gsp_set_st(c, 0x30);
    return true;
}

bool animation_tracks(gsp_t *c, uint32_t fighter)
{
    const auto main = fighter_track(c, fighter, FighterTrack::main);
    const auto secondary = fighter_track(c, fighter, FighterTrack::secondary);
    set_fighter_animation_speed(c, fighter, 0x180);
    main.write(TrackWord::mode, 0x8001);
    main.write(TrackWord::ticks, 12);
    main.write(TrackLong::script, 0x87654321);
    main.write(TrackLong::cursor, 0x12345678);
    main.write(TrackLong::frame, 0xabcdef01);
    secondary.write(TrackWord::mode, 7);
    secondary.write(TrackWord::ticks, 5);
    secondary.write(TrackLong::script, 0x98765432);
    secondary.write(TrackLong::cursor, 0x23456789);
    secondary.write(TrackLong::frame, 0x01234567);
    if (fighter_animation_speed(c, fighter) != 0x180 ||
        main.read(TrackWord::mode) != 0xffff8001u || secondary.read(TrackWord::mode) != 7 ||
        main.read(TrackLong::script) != rd_long(c, fighter + P::ANIBASE) ||
        secondary.read(TrackLong::script) != rd_long(c, fighter + P::ANIBASE2) ||
        rd_long(c, fighter + P::CUR_FRAME) != 0xabcdef01 ||
        rd_long(c, fighter + P::CUR_FRAME2) != 0x01234567) {
        std::fputs("The animation tracks do not match their original fields\n", stderr);
        return false;
    }
    wr_long(c, fighter + P::ANIPC + 16, 0xabcd7654u);
    if (main.read(TrackLong::cursor) != 0x76545678 || main.read(TrackWord::ticks) != 0xffffabcdu ||
        secondary.read(TrackLong::cursor) != 0x23456789 || secondary.read(TrackWord::ticks) != 5) {
        std::fputs("A cross-field write changed the wrong animation track\n", stderr);
        return false;
    }
    c->fs[1] = 16;
    c->fe[1] = 0;
    secondary.store(TrackLong::frame, 0xfedc);
    if (secondary.load(TrackLong::frame) != 0xfedc || secondary.read(TrackLong::frame) != 0x0123fedc) {
        std::fputs("The animation frame ignored its compatibility field width\n", stderr);
        return false;
    }
    gsp_set_st(c, 0x30);
    return true;
}
} // namespace

int check_motion_storage()
{
    machine::Machine original, port;
    std::string error;
    if (!original.init("../../xlat", error) || !port.init("../../xlat", error) || !geometry(port, error)) return 2;
    const auto start = original.symbol("SPRCSTR");
    const auto held = start + ProcessPool::special_stride;
    const FixedPosition camera{original.symbol("wrestler_x"), original.symbol("wrestler_y"), original.symbol("wrestler_z")};
    unsigned cases = 0;
    const auto fields = [&](uint32_t addr) {
        for (int width : {1, 8, 13, 16, 25, 32}) {
            const auto data = (addr * 0x9a654287u) ^ static_cast<uint32_t>(width);
            game_ram_bytes = original.ram.data();
            gsp_wr(&original.cpu, addr, width, data);
            const auto expected = gsp_rd(&original.cpu, addr, width);
            game_ram_bytes = port.ram.data();
            gsp_wr(&port.cpu, addr, width, data);
            if (gsp_rd(&port.cpu, addr, width) != expected) {
                std::fprintf(stderr, "Motion projection differs at %08x, width %d\n", addr, width);
                return false;
            }
            ++cases;
        }
        return true;
    };
    const auto exercise = [&](uint32_t address, uint32_t bits) {
        auto *shadow = port.ram.data() + (address - machine::kRamBase) / 8;
        std::fill_n(shadow, bits / 8, 0x9b);
        for (int offset = -31; offset < static_cast<int>(bits) + 32; ++offset)
            if (!fields(address + offset)) return false;
        return std::all_of(shadow, shadow + bits / 8, [](uint8_t value) { return value == 0x9b; });
    };
    for (unsigned slot = 0; slot < ProcessPool::special_count; ++slot)
        if (!exercise(start + slot * ProcessPool::special_stride + P::OBJ_XPOS, GSP_FIGHTER_MOTION_BITS)) return 1;
    if (!exercise(camera.x - 32, GSP_CAMERA_POS_BITS)) return 1;
    for (auto *m : {&original, &port}) {
        auto *c = &m->cpu;
        c->r[SP] = eq::sys::STCKST;
        game_ram_bytes = m->ram.data();
        gsp_set_st(c, 0x30);
        if (!activity_fields(c, start) || !animation_tracks(c, start)) return 1;
        wr_long(c, start + P::OBJ_XPOS, 0x1450abcdu);
        store_fighter_axis(c, start, false, 0x9876);
        if (fighter_position(c, start).x != 0x9876abcdu) {
            std::fputs("The displacement did not retain the fractional position\n", stderr);
            return 1;
        }
        store_fighter_contact(c, start, {0xffff8001u, 18, 30, 40, 50, 60});
        if (fighter_contact(c, start).x1 != 0xffff8001u) {
            std::fputs("The collision bounds lost their signed coordinates\n", stderr);
            return 1;
        }
        wr_word(c, start + P::OBJ_ATTXOFF, 0xff63);
        if (fighter_attack_shape(c, start).x != 0xffffff63u) return 1;
        set_fighter_target(c, start, 109, {13, 17, 23}, 0xff81);
        if (fighter_target(c, start, TargetField::distance) != 109 ||
            fighter_target(c, start, TargetField::x) != 13 ||
            fighter_target(c, start, TargetField::y) != 17 ||
            fighter_target(c, start, TargetField::z) != 23 ||
            fighter_target(c, start, TargetField::slot) != 0xffffff81u ||
            fighter_target_slot_bits(c, start) != 0xff81) {
            std::fputs("The selected fighter or distance fields differ\n", stderr);
            return 1;
        }
        set_grapple_partner(c, start, held);
        set_grapple_partner(c, held, start);
        set_grapple_xy(c, start, false, 0x0009fffdu);
        set_fighter_grapple_offset(c, start, GrappleOffset::z, 0xfffb);
        set_grapple_xy(c, held, true, 0xfff60003u);
        set_fighter_grapple_offset(c, held, GrappleOffset::image_z, 7);
        if (grapple_partner(c, start) != held || grapple_partner(c, held) != start ||
            fighter_grapple_offset(c, start, GrappleOffset::x) != 0xfffffffdu ||
            fighter_grapple_offset(c, start, GrappleOffset::y) != 9 ||
            fighter_grapple_offset(c, start, GrappleOffset::z) != 0xfffffffbu ||
            fighter_grapple_offset(c, held, GrappleOffset::image_x) != 3 ||
            fighter_grapple_offset(c, held, GrappleOffset::image_y) != 0xfffffff6u ||
            fighter_grapple_offset(c, held, GrappleOffset::image_z) != 7) {
            std::fputs("The grapple handles or offsets differ\n", stderr);
            return 1;
        }
        c->fs[1] = 16;
        c->fe[1] = 0;
        if (load_grapple_partner(c, start) != uint16_t(held)) {
            std::fputs("The grapple handle ignored the compatibility field width\n", stderr);
            return 1;
        }
        gsp_set_st(c, 0x30);
        store_camera_position(c, camera, UINT32_MAX, {11, 22, 33});
        const auto mean = camera_position(c, camera, UINT32_MAX);
        if (mean.x != 11 || mean.y != 22 || mean.z != 33) {
            std::fputs("The camera mean slot did not retain all three coordinates\n", stderr);
            return 1;
        }
    }
    if (!machine_comparison::same(original, port)) return 1;
    constexpr auto snapshot = "fighter-motion-projection.fwm3";
    for (auto *source : {&original, &port}) {
        if (!source->save_state(snapshot)) return 2;
        for (bool use_cpp : {false, true}) {
            machine::Machine restored;
            if (!restored.init("../../xlat", error) || (use_cpp && !geometry(restored, error)) ||
                !restored.load_state(snapshot)) return 2;
            if (!machine_comparison::same(original, restored)) return 1;
            game_ram_bytes = restored.ram.data();
            if (grapple_partner(&restored.cpu, start) != held || grapple_partner(&restored.cpu, held) != start)
                return 1;
            set_grapple_partner(&restored.cpu, start, 0);
            if (grapple_partner(&restored.cpu, start) || grapple_partner(&restored.cpu, held) != start)
                return 1;
        }
    }
    std::remove(snapshot);
    std::printf("%u motion and camera fields matched, including seven fighter slots and four FWM3 round trips\n", cases);
    return 0;
}
