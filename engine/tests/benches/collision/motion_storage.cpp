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
            gsp_ram = original.ram.data();
            gsp_wr(&original.cpu, addr, width, data);
            const auto expected = gsp_rd(&original.cpu, addr, width);
            gsp_ram = port.ram.data();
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
        gsp_ram = m->ram.data();
        gsp_set_st(c, 0x30);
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
            gsp_ram = restored.ram.data();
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
