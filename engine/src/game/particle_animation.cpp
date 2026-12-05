// SPECIAL.ASM particle scripts. A frame consists of a duration and an image address.
// Commands can update the process and redirect the script before a frame or a wait is reached.
#include "game/animation_legacy.h"
#include "game/palette.h"
#include "game/particles.h"
#include "xlat/eq.h"
#include "xlat/particle_animation.inc"
#include <array>
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace D = eq::display;
using namespace animation_abi;
constexpr std::pair<uint32_t, std::string_view> commands[] = {
    {P::ASP_ZIP, "_asp_zip"}, {P::ASP_END, "_asp_end"}, {P::ASP_DIE, "_asp_die"}, {P::ASP_REPEAT, "_asp_repeat"},
    {P::ASP_GOTO, "_asp_goto"}, {P::ASP_COLLBOX, "_asp_collbox"}, {P::ASP_ZEROVELS, "_asp_zerovels"},
    {P::ASP_ADD_YVEL, "_asp_add_yvel"}, {P::ASP_SETWORD, "_asp_setword"}, {P::ASP_SETLONG, "_asp_setlong"},
    {P::ASP_CODE, "_asp_code"}, {P::ASP_WAITNEGYVEL, "_asp_waitnegyvel"}, {P::ASP_ZEROYVEL, "_asp_zeroyvel"},
    {P::ASP_WAITHITGND, "_asp_waithitgnd"}, {P::ASP_SET_GRAV, "_asp_set_grav"},
};
static_assert(std::size(commands) == std::size(particle_commands));
static_assert([] {
    for (unsigned i = 0; i < std::size(commands); ++i) {
        const auto &[number, label] = commands[i];
        if (number != (P::ASP_ZIP | i) || label != particle_commands[i].label) return false;
    }
    return true;
}());
static_assert(std::size(particle_callbacks) == 6);
native::Probe frame("sp_animate: a frame"), dying("sp_animate: dying"), recolor("sp_animate: a new palette"),
              command("sp_animate: a command"), waiting("sp_animate: waits (y velocity / ground)"),
              landed("sp_animate: hit the ground");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

bool show_frame(gsp_t *c, uint32_t process, uint32_t sprite, uint32_t operand, uint32_t duration,
                unsigned caller_slots)
{
    native::hit(frame);
    wr_word(c, process + P::SP_ANICNT, duration);
    const auto image = rd_long(c, operand);
    const auto next = operand + 32;
    c->r[A2] = image;
    c->r[A4] = next;
    c->r[A1] = rd_long(c, rd_long(c, sprite + D::OIMG) + eq::sys::ICMAP);
    wr_long(c, sprite + D::OIMG, image);
    c->r[A0] = rd_long(c, image + eq::sys::ICMAP);
    if (gsp_sub(c, c->r[A1], c->r[A0], 0)) {
        native::hit(recolor);
        observed(c, c->r[A0]);
        const auto color = load_palette_color(c, c->r[A0], caller_slots + 1);
        wr_long(c, sprite + D::OPAL, color);
    }
    apply_particle_image(c, sprite, image);
    wr_long(c, process + P::SP_ANIPC, next);
    return true;
}

bool run_script_callback(gsp_t *c, uint32_t target, uint32_t process, uint32_t sprite, unsigned caller_slots)
{
    switch (target) {
    case particle_callback_address("__blk703#choose_anim"): {
        wr_long(c, process + P::SP_OBJ_YVEL, gsp_sra(c, rd_long(c, process + P::SP_OBJ_YVEL), 1));
        const auto vx = rd_long(c, process + P::SP_OBJ_XVEL);
        c->r[A0] = static_cast<int32_t>(vx) < 0 ? 0u - vx : vx;
        gsp_sub(c, c->r[A0], 0xc000, 0);
        if (static_cast<int32_t>(c->r[A0]) <= 0xc000) {
            c->r[A0] = observed(c, batU_anim);
            wr_long(c, process + P::SP_ANIPC, c->r[A0]);
        }
        break;
    }
    case particle_callback_address("__blk703#fliponx"):
        c->r[A0] = observed(c, rd_long(c, process + P::SP_OBJ_XVEL));
        if (static_cast<int32_t>(c->r[A0]) <= 0) {
            c->r[A0] = observed(c, rd_word(c, process + P::SP_OBJCONTROL)) ^ D::M_FLIPH;
            c->z = !c->r[A0];
            wr_word(c, process + P::SP_OBJCONTROL, c->r[A0]);
        }
        break;
    case particle_callback_address("__blk703#set_yvel"):
        // Include the ASP_CODE callback and the random routine's own return.
        draw_signed_random(c, 0x4000, (caller_slots + 2) * 32);
        c->r[A0] = gsp_add(c, c->r[A0], 0x48000, 0);
        wr_long(c, process + P::SP_OBJ_YVEL, c->r[A0]);
        break;
    case particle_callback_address("__blk727#choose_anim"):
        c->r[A0] = observed(c, rd_long(c, process + P::SP_OBJ_XVEL));
        if (static_cast<int32_t>(c->r[A0]) <= 0) {
            c->r[A0] = observed(c, boneL_anim);
            wr_long(c, process + P::SP_ANIPC, c->r[A0]);
        }
        break;
    case particle_callback_address("__blk787#set_xv"): {
        c->r[A14] = observed(c, rd_word(c, process + P::SP_OBJCONTROL));
        const bool flipped = (c->r[A14] & D::M_FLIPH) != 0;
        c->z = !flipped;
        c->r[A0] = flipped ? gsp_sub(c, 0, 7u << 16, 0) : 7u << 16;
        wr_long(c, process + P::SP_OBJ_XVEL, c->r[A0]);
        break;
    }
    case particle_callback_address("__blk787#adjust_vels"):
        wr_long(c, process + P::SP_OBJ_XVEL, gsp_sra(c, rd_long(c, process + P::SP_OBJ_XVEL), 1));
        wr_long(c, process + P::SP_OBJ_YVEL, observed(c, 0xfffe0000u));
        c->r[A0] = 0;
        c->z = 1;
        wr_long(c, process + P::SP_OBJ_ZVEL, 0);
        break;
    default:
        return call_unknown_particle_callback(c, target, process, sprite, caller_slots);
    }
    return true;
}

bool wait_one_tick(gsp_t *c, uint32_t process)
{
    c->r[A0] = 1;
    wr_word(c, process + P::SP_ANICNT, 1);
    return true;
}
} // namespace

void apply_particle_image(gsp_t *c, uint32_t sprite, uint32_t image)
{
    wr_long(c, sprite + D::OSIZE, rd_long(c, image));
    wr_long(c, sprite + D::OSAG, rd_long(c, image + eq::sys::ISAG));
    wr_word(c, sprite + D::ODXOFF, rd_word(c, image + eq::sys::IANIOFFX));
    wr_word(c, sprite + D::ODYOFF, rd_word(c, image + eq::sys::IANIOFFY));
    write_raw(c, sprite + D::OCTRL + 7, 8, read_raw(c, image + eq::sys::ICTRL + 7, 8));
}

namespace {
bool unsupported_particle_opcode(gsp_t *c, uint32_t cursor)
{
    c->fault = "unknown SPECIAL particle animation command";
    c->fault_pc = cursor;
    c->stop = 1;
    return false;
}

bool decode_particle_tick(gsp_t *c, uint32_t process, uint32_t sprite, unsigned caller_slots)
{
    const auto pc = process + P::SP_ANIPC;
    c->r[A0] = observed(c, rd_word(c, process + P::SP_DIE));
    if (c->r[A0]) {
        native::hit(dying);
        return true;
    }
    c->r[A0] = gsp_sub(c, rd_word(c, process + P::SP_ANICNT), 1, 0);
    wr_word(c, process + P::SP_ANICNT, c->r[A0]);
    if (static_cast<int32_t>(c->r[A0]) > 0) return true;
    for (;;) {
        const auto cursor = rd_long(c, pc);
        const auto word = rd_word(c, cursor);
        const auto operand = cursor + 16;
        c->r[A4] = operand;
        if (static_cast<int32_t>(word) >= 0) return show_frame(c, process, sprite, operand, word, caller_slots);
        native::hit(command);
        const auto opcode = word & 0xffu;
        if (opcode >= std::size(particle_commands)) return unsupported_particle_opcode(c, cursor);
        c->r[A0] = observed(c, particle_command_address(c, opcode));
        auto next = operand;
        switch (P::ASP_ZIP | opcode) {
        case P::ASP_ZIP:
        case P::ASP_END:
            break;
        case P::ASP_DIE:
            c->r[A0] = 2;
            wr_word(c, process + P::SP_DIE, 2);
            return true;
        case P::ASP_REPEAT:
            wr_long(c, pc, rd_long(c, process + P::SP_ANIBASE));
            continue;
        case P::ASP_GOTO:
            wr_long(c, pc, rd_long(c, operand));
            continue;
        case P::ASP_COLLBOX:
            c->r[A14] = operand + 6 * 16;
            wr_long(c, pc, c->r[A14]);
            for (unsigned i = 0; i < 6; ++i)
                wr_word(c, process + P::SP_XOFF + i * 16, rd_word(c, operand + i * 16));
            continue;
        case P::ASP_ZEROVELS:
            wr_long(c, process + P::SP_OBJ_XVEL, 0);
            wr_long(c, process + P::SP_OBJ_ZVEL, 0);
            [[fallthrough]];
        case P::ASP_ZEROYVEL:
            wr_long(c, process + P::SP_OBJ_YVEL, 0);
            break;
        case P::ASP_ADD_YVEL:
            c->r[A1] = gsp_add(c, rd_long(c, process + P::SP_OBJ_YVEL), rd_long(c, operand), 0);
            wr_long(c, process + P::SP_OBJ_YVEL, c->r[A1]);
            next += 32;
            break;
        case P::ASP_SETWORD:
        case P::ASP_SETLONG: {
            const bool wide = opcode == (P::ASP_SETLONG & 0xff);
            c->r[A14] = operand + (wide ? 48 : 32);
            wr_long(c, pc, c->r[A14]);
            const auto dest = process + rd_word(c, operand);
            c->r[A1] = wide ? rd_long(c, operand + 16) : rd_word(c, operand + 16);
            if (wide) wr_long(c, dest, c->r[A1]); else wr_word(c, dest, c->r[A1]);
            continue;
        }
        case P::ASP_CODE:
            c->r[A0] = observed(c, rd_long(c, operand));
            c->r[A4] = operand + 32;
            wr_long(c, pc, operand + 32);
            if (!run_script_callback(c, c->r[A0], process, sprite, caller_slots)) return false;
            continue;
        case P::ASP_WAITNEGYVEL:
        case P::ASP_WAITHITGND:
            native::hit(waiting);
            c->r[A0] = observed(c, rd_long(c, process + P::SP_OBJ_YVEL));
            if (static_cast<int32_t>(c->r[A0]) > 0) return wait_one_tick(c, process);
            if (opcode == (P::ASP_WAITNEGYVEL & 0xff)) {
                wr_long(c, process + P::SP_OBJ_YVEL, 0);
            } else {
                c->r[A0] = rd_word(c, process + P::SP_OBJ_YPOSINT);
                c->r[A1] = rd_word(c, process + P::SP_GROUND_Y + 16);
                gsp_sub(c, c->r[A0], c->r[A1], 0);
                if (static_cast<int32_t>(c->r[A0]) > static_cast<int32_t>(c->r[A1])) return wait_one_tick(c, process);
                native::hit(landed);
                c->r[A1] = gsp_sll(c, c->r[A1], 16);
                wr_long(c, process + P::SP_OBJ_YPOS, c->r[A1]);
            }
            break;
        case P::ASP_SET_GRAV:
            wr_long(c, process + P::SP_GRAVITY, rd_long(c, operand));
            next += 32;
            break;
        default:
            return unsupported_particle_opcode(c, cursor);
        }
        c->r[A4] = next;
        wr_long(c, pc, next);
    }
}
} // namespace

bool animate_particle(gsp_t *c)
{
    return decode_particle_tick(c, c->r[A13], c->r[A8], 0);
}

bool change_particle_animation(gsp_t *c)
{
    const auto process = c->r[A13];
    wr_long(c, process + P::SP_ANIBASE, c->r[A0]);
    wr_long(c, process + P::SP_ANIPC, c->r[A0]);
    wr_word(c, process + P::SP_ANICNT, 1);
    c->r[A8] = rd_long(c, process + P::SP_OBJ);
    return call_cpp<animate_particle>(c);
}

bool advance_particle_frames(gsp_t *c, uint32_t particle, unsigned caller_slots)
{
    if (read_raw(c, particle + P::SP_DIE, 16)) {
        native::hit(dying);
        return true;
    }
    const auto count_field = particle + P::SP_ANICNT;
    const auto count = static_cast<int16_t>(read_raw(c, count_field, 16));
    wr_word(c, count_field, count - 1);
    if (count > 1) return true;

    const auto pointer = particle + P::SP_ANIPC;
    auto cursor = rd_long(c, pointer);
    const bool repeat = read_raw(c, cursor, 16) == P::ASP_REPEAT;
    if (repeat) cursor = rd_long(c, particle + P::SP_ANIBASE);
    const auto duration = read_raw(c, cursor, 16);
    const auto sprite = rd_long(c, particle + P::SP_OBJ);
    if (duration & 0x8000) {
        // Keep the shared decoder for particle scripts that use additional commands.
        wr_word(c, count_field, count);
        return decode_particle_tick(c, particle, sprite, caller_slots + 1);
    }
    if (repeat) native::hit(command);
    native::hit(frame);
    const auto image = rd_long(c, cursor + 16);
    const auto last_palette = rd_long(c, rd_long(c, sprite + D::OIMG) + eq::sys::ICMAP);
    const auto next_palette = rd_long(c, image + eq::sys::ICMAP);
    wr_word(c, count_field, duration);
    wr_long(c, sprite + D::OIMG, image);
    if (last_palette != next_palette) {
        native::hit(recolor);
        wr_long(c, sprite + D::OPAL, allocate_foreground_palette(c, next_palette));
    }
    apply_particle_image(c, sprite, image);
    wr_long(c, pointer, cursor + 48);
    return true;
}

bool start_particle_frames(gsp_t *c, uint32_t particle, uint32_t animation)
{
    wr_long(c, particle + P::SP_ANIBASE, animation);
    wr_long(c, particle + P::SP_ANIPC, animation);
    wr_word(c, particle + P::SP_ANICNT, 1);
    return advance_particle_frames(c, particle, 1);
}

bool register_particle_animation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_allocation(s);
    bind_random(s);
    bind_particle_animation_legacy(s);
    const auto animate = s("sp_animate"), change = s("sp_change_anim");
    if (!error.empty()) return false;
    if (!register_native(animate, 1, [](gsp_t *c) { return animate_particle(c) ? returns(c) : 1; }, "sp_animate") ||
        !register_native(change, 1, [](gsp_t *c) { return change_particle_animation(c) ? returns(c) : 1; }, "sp_change_anim")) {
        error = "cannot register particle animation";
        return false;
    }
    return true;
}
} // namespace wwf::game
