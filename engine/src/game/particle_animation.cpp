// SPECIAL.ASM particle scripts. A frame consists of a duration and an image address.
// Commands can update the process and redirect the script before a frame or a wait is reached.
#include "game/palette.h"
#include "game/particles.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::special;
namespace D = eq::display;
struct {
    uint32_t commands, bat, flip, bat_y, bone, salt_x, salt_splash, bat_up, bone_left;
} script;
native::Probe frame("sp_animate: a frame"), dying("sp_animate: dying"), recolor("sp_animate: a new palette"),
              command("sp_animate: a command"), waiting("sp_animate: waits (y velocity / ground)"),
              landed("sp_animate: hit the ground");

uint32_t observed(gsp_t *c, uint32_t value)
{
    GSP_NZ(c, value);
    c->v = 0;
    return value;
}

bool show_frame(gsp_t *c, uint32_t duration)
{
    native::hit(frame);
    const auto process = c->r[A13], sprite = c->r[A8];
    wr_word(c, process + P::SP_ANICNT, duration);
    c->r[A2] = rd_long(c, c->r[A4]);
    c->r[A4] += 32;
    c->r[A1] = rd_long(c, rd_long(c, sprite + D::OIMG) + eq::sys::ICMAP);
    wr_long(c, sprite + D::OIMG, c->r[A2]);
    c->r[A0] = rd_long(c, c->r[A2] + eq::sys::ICMAP);
    if (gsp_sub(c, c->r[A1], c->r[A0], 0)) {
        native::hit(recolor);
        observed(c, c->r[A0]);
        const auto color = load_palette_color(c, c->r[A0]);
        wr_long(c, sprite + D::OPAL, color);
    }
    const auto image = c->r[A2];
    apply_particle_image(c, sprite, image);
    wr_long(c, process + P::SP_ANIPC, c->r[A4]);
    return true;
}

// These six callbacks are named in the shipped WL ASP_CODE rows. Their RNG sees the callback's call frame.
bool run_script_callback(gsp_t *c, uint32_t target)
{
    const auto process = c->r[A13];
    if (target == script.bat) {
        wr_long(c, process + P::SP_OBJ_YVEL, gsp_sra(c, rd_long(c, process + P::SP_OBJ_YVEL), 1));
        const auto vx = rd_long(c, process + P::SP_OBJ_XVEL);
        c->r[A0] = static_cast<int32_t>(vx) < 0 ? 0u - vx : vx;
        gsp_sub(c, c->r[A0], 0xc000, 0);
        if (static_cast<int32_t>(c->r[A0]) <= 0xc000) {
            c->r[A0] = observed(c, script.bat_up);
            wr_long(c, process + P::SP_ANIPC, c->r[A0]);
        }
    } else if (target == script.flip) {
        c->r[A0] = observed(c, rd_long(c, process + P::SP_OBJ_XVEL));
        if (static_cast<int32_t>(c->r[A0]) <= 0) {
            c->r[A0] = observed(c, rd_word(c, process + P::SP_OBJCONTROL)) ^ D::M_FLIPH;
            c->z = !c->r[A0];
            wr_word(c, process + P::SP_OBJCONTROL, c->r[A0]);
        }
    } else if (target == script.bat_y) {
        {
            Frame callback(c); // The original ASP_CODE call is still on the stack when RNDRNGS reads SP.
            draw_signed_random(c, 0x4000);
        }
        c->r[A0] = gsp_add(c, c->r[A0], 0x48000, 0);
        wr_long(c, process + P::SP_OBJ_YVEL, c->r[A0]);
    } else if (target == script.bone) {
        c->r[A0] = observed(c, rd_long(c, process + P::SP_OBJ_XVEL));
        if (static_cast<int32_t>(c->r[A0]) <= 0) {
            c->r[A0] = observed(c, script.bone_left);
            wr_long(c, process + P::SP_ANIPC, c->r[A0]);
        }
    } else if (target == script.salt_x) {
        c->r[A14] = observed(c, rd_word(c, process + P::SP_OBJCONTROL));
        const bool flipped = (c->r[A14] & D::M_FLIPH) != 0;
        c->z = !flipped;
        c->r[A0] = flipped ? gsp_sub(c, 0, 7u << 16, 0) : 7u << 16;
        wr_long(c, process + P::SP_OBJ_XVEL, c->r[A0]);
    } else if (target == script.salt_splash) {
        wr_long(c, process + P::SP_OBJ_XVEL, gsp_sra(c, rd_long(c, process + P::SP_OBJ_XVEL), 1));
        wr_long(c, process + P::SP_OBJ_YVEL, observed(c, 0xfffe0000u));
        c->r[A0] = 0;
        c->z = 1;
        wr_long(c, process + P::SP_OBJ_ZVEL, 0);
    } else {
        return call(c, target);
    }
    return true;
}

bool wait_one_tick(gsp_t *c)
{
    c->r[A0] = 1;
    wr_word(c, c->r[A13] + P::SP_ANICNT, 1);
    return true;
}
} // namespace

void apply_particle_image(gsp_t *c, uint32_t sprite, uint32_t image)
{
    wr_long(c, sprite + D::OSIZE, rd_long(c, image));
    wr_long(c, sprite + D::OSAG, rd_long(c, image + eq::sys::ISAG));
    wr_word(c, sprite + D::ODXOFF, rd_word(c, image + eq::sys::IANIOFFX));
    wr_word(c, sprite + D::ODYOFF, rd_word(c, image + eq::sys::IANIOFFY));
    gsp_wr(c, sprite + D::OCTRL + 7, 8, gsp_rd(c, image + eq::sys::ICTRL + 7, 8));
}

bool animate_particle(gsp_t *c)
{
    const auto process = c->r[A13], pc = process + P::SP_ANIPC;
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
        if (static_cast<int32_t>(word) >= 0) return show_frame(c, word);
        native::hit(command);
        const auto opcode = word & 0xffu;
        c->r[A0] = observed(c, rd_long(c, gsp_add(c, script.commands, opcode * 32, 0)));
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
            c->r[A4] += 32;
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
            c->r[A4] += 32;
            wr_long(c, pc, c->r[A4]);
            if (!run_script_callback(c, c->r[A0])) return false;
            continue;
        case P::ASP_WAITNEGYVEL:
        case P::ASP_WAITHITGND:
            native::hit(waiting);
            c->r[A0] = observed(c, rd_long(c, process + P::SP_OBJ_YVEL));
            if (static_cast<int32_t>(c->r[A0]) > 0) return wait_one_tick(c);
            if (opcode == (P::ASP_WAITNEGYVEL & 0xff)) {
                wr_long(c, process + P::SP_OBJ_YVEL, 0);
            } else {
                c->r[A0] = rd_word(c, process + P::SP_OBJ_YPOSINT);
                c->r[A1] = rd_word(c, process + P::SP_GROUND_Y + 16);
                gsp_sub(c, c->r[A0], c->r[A1], 0);
                if (static_cast<int32_t>(c->r[A0]) > static_cast<int32_t>(c->r[A1])) return wait_one_tick(c);
                native::hit(landed);
                c->r[A1] = gsp_sll(c, c->r[A1], 16);
                wr_long(c, process + P::SP_OBJ_YPOS, c->r[A1]);
            }
            break;
        case P::ASP_SET_GRAV:
            wr_long(c, process + P::SP_GRAVITY, rd_long(c, operand));
            c->r[A4] += 32;
            break;
        default:
            c->fault = "unknown SPECIAL particle animation command";
            c->fault_pc = cursor;
            c->stop = 1;
            return false;
        }
        wr_long(c, pc, c->r[A4]);
    }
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
    if (gsp_rd(c, particle + P::SP_DIE, 16)) {
        native::hit(dying);
        return true;
    }
    const auto count_field = particle + P::SP_ANICNT;
    const auto count = static_cast<int16_t>(gsp_rd(c, count_field, 16));
    wr_word(c, count_field, count - 1);
    if (count > 1) return true;

    const auto pointer = particle + P::SP_ANIPC;
    auto cursor = rd_long(c, pointer);
    const bool repeat = gsp_rd(c, cursor, 16) == P::ASP_REPEAT;
    if (repeat) cursor = rd_long(c, particle + P::SP_ANIBASE);
    const auto duration = gsp_rd(c, cursor, 16);
    const auto sprite = rd_long(c, particle + P::SP_OBJ);
    if (duration & 0x8000) {
        // Keep the shared decoder for particle scripts that use additional commands.
        wr_word(c, count_field, count);
        const ActorFrame actor(c, particle, caller_slots);
        return call_cpp<animate_particle>(c, {{A8, sprite}});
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
    script = {s("__blk574#ani_commands"), s("__blk703#choose_anim"),
              s("__blk703#fliponx"), s("__blk703#set_yvel"), s("__blk727#choose_anim"), s("__blk787#set_xv"),
              s("__blk787#adjust_vels"), s("batU_anim"), s("boneL_anim")};
    const auto animate = s("sp_animate"), change = s("sp_change_anim");
    if (!error.empty()) return false;
    if (!gsp_native_register(animate, 1, [](gsp_t *c) { return animate_particle(c) ? returns(c) : 1; }, "sp_animate") ||
        !gsp_native_register(change, 1, [](gsp_t *c) { return change_particle_animation(c) ? returns(c) : 1; }, "sp_change_anim")) {
        error = "cannot register particle animation";
        return false;
    }
    return true;
}
} // namespace wwf::game
