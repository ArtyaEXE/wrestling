// More small routines of the wrestler code, rewritten in C++: multi-part images (WRESTLE2.ASM get_mpart_offsets,
// get_mpart_xsize), an object's image (change_image), rolling on the mat (do_roll), target offsets (TABLES.ASM
// set_target_offsets, tgt_ground), the square root (SQUARE.ASM) and the UTIL.ASM range generators. Registers and flags are the
// original's. Each random draw stirs SP into RAND at the original call depth.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include <string>
#include <tuple>

#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {

namespace {

namespace P = eq::plyr;
namespace G = eq::game;

constexpr uint32_t kIpcount = 0xFFFFFFF0u, kIsizex = 0x00, kIanioffx = 0x20, kIanioffy = 0x30, kIcbz = 0xF0,
                   kIcpbz = 0x70;  // a multi-part image: its header, then its parts
constexpr uint32_t kOctrl = 0xF0, kOsag = 0x110, kOsize = 0x130, kOimg = 0x170, kOdxoff = 0x220, kOdyoff = 0x230,
                   kIsize = 0x00, kIsag = 0x40, kIctrl = 0x60;
constexpr uint32_t kHcount = eq::gsp::HCOUNT;
constexpr unsigned kTargetAreasPerFighter = 5, kTargetOffsetBits = 3 * 16;

struct Addr {
    uint32_t roll_table, target_mode_table, sqroot_tab, rand, image_error;
} A;

using native::Probe;
using native::hit;
Probe p_roll("images (C++): do_roll: rolls"), p_noroll("images (C++): do_roll: no roll"),
    p_parts("images (C++): a multi-part image: more parts"), p_sqrt_big("images (C++): square_root: large"),
    p_image_error("images (C++): change_image: invalid image header");

uint32_t load(gsp_t *c, uint32_t addr, int field = 0)
{
    const uint32_t v = load_field(c, addr, field);
    GSP_NZ(c, v);
    c->v = 0;
    return v;
}

unsigned significant_bits(uint32_t value)
{
    // LMO returns zero for a zero input, which the legacy caller subtracts from 32.
    unsigned bits = 32;
    while (value && !(value >> (bits - 1))) --bits;
    return bits;
}

}  // namespace

// a0 = a multi-part image -> a0 = the largest y offset (high half) : the largest x offset (low half). a1, a2, a9 kept.
void get_mpart_offsets(gsp_t *c)
{
    uint32_t *r = c->r;
    const uint32_t a1 = r[A1], a2 = r[A2], a9 = r[A9];
    r[A9] = load(c, r[A0] + kIpcount);
    r[A1] = load(c, r[A0] + kIanioffx);
    r[A2] = load(c, r[A0] + kIanioffy);
    r[A0] = gsp_add(c, r[A0], kIcbz, 0);
    const auto count = r[A9];
    r[A9] = gsp_sub(c, r[A9], 1, 0);
    if (static_cast<int32_t>(count) > 1) {
        hit(p_parts);
        do {
            r[A14] = load(c, r[A0] + kIanioffx);
            if (gsp_sub(c, r[A14], r[A1], 0), static_cast<int32_t>(r[A14]) > static_cast<int32_t>(r[A1]))
                r[A1] = r[A14];
            r[A14] = load(c, r[A0] + kIanioffy);
            if (gsp_sub(c, r[A14], r[A2], 0), static_cast<int32_t>(r[A14]) > static_cast<int32_t>(r[A2]))
                r[A2] = r[A14];
            r[A0] = gsp_add(c, r[A0], kIcpbz, 0);
        } while (--r[A9] != 0);
    }
    r[A2] = gsp_sla(c, r[A2], 16);
    r[A0] = r[A2];
    r[A1] = gsp_zext(r[A1], c->fs[0]);
    c->z = (r[A0] |= r[A1]) == 0;
    r[A1] = a1, r[A2] = a2, r[A9] = a9;
}

// a0 = a multi-part image -> a0 = its width over all parts. a1-a3, a9 kept.
void get_mpart_xsize(gsp_t *c)
{
    uint32_t *r = c->r;
    const uint32_t a1 = r[A1], a2 = r[A2], a3 = r[A3], a9 = r[A9];
    r[A9] = load(c, r[A0] + kIpcount);
    r[A1] = load(c, r[A0] + kIanioffx);
    r[A2] = gsp_sub(c, load(c, r[A0] + kIsizex), r[A1], 0);
    r[A0] = gsp_add(c, r[A0], kIcbz, 0);
    r[A9] = gsp_sub(c, r[A9], 1, 0);
    if (r[A9] != 0) {
        hit(p_parts);
        do {
            r[A14] = load(c, r[A0] + kIanioffx);
            if (gsp_sub(c, r[A14], r[A1], 0), static_cast<int32_t>(r[A14]) > static_cast<int32_t>(r[A1]))
                r[A1] = r[A14];
            r[A14] = load(c, r[A0] + kIsizex);
            r[A3] = load(c, r[A0] + kIanioffx);
            r[A14] = gsp_sub(c, r[A14], r[A3], 0);
            if (gsp_sub(c, r[A14], r[A2], 0), static_cast<int32_t>(r[A14]) > static_cast<int32_t>(r[A2]))
                r[A2] = r[A14];
            r[A0] = gsp_add(c, r[A0], kIcpbz, 0);
        } while (--r[A9] != 0);
    }
    r[A0] = gsp_add(c, r[A2], r[A1], 0);
    r[A1] = a1, r[A2] = a2, r[A3] = a3, r[A9] = a9;
}

// Lying on the mat, a13 rolls up or down with the stick (not when held within 6 of Z_BOUND): z velocity and the
// rolling image from his roll table. Also returns the original Z flag.
void bind_roll(const Symbols &s) { A.roll_table = s("__blk256#roll_table"); }

bool do_roll(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A0] = load(c, r[A13] + P::OBJ_ZPOSINT);
    bool roll = true;
    if ((r[A14] = observe_fighter_word(c, r[A13], FighterWord::z_bound)) != 0) {
        const auto distance = r[A14] - r[A0];
        r[A14] = (distance >> 31) ? 0u-distance : distance;
        if (gsp_sub(c, r[A14], 6, 0), static_cast<int32_t>(r[A14]) <= 6) roll = false;
    }
    if (roll) {
        r[A0] = load(c, r[A13] + P::STICK_VAL_CUR) & (G::MOVE_UP | G::MOVE_DOWN);
        c->z = r[A0] == 0;
        roll = r[A0] != 0;
    }
    if (!roll) {
        hit(p_noroll);
        r[A0] = 0;
        c->z = 1;
        store_field(c, r[A13] + P::OBJ_ZVEL, 1, 0);
        return true;
    }
    hit(p_roll);
    r[A14] = load(c, gsp_add(c, gsp_sll(c, observe_fighter_word(c, r[A13], FighterWord::character), 5), A.roll_table, 0), 1);
    r[A1] = load(c, r[A14]);  // the roll speed
    r[A14] += 16;
    r[A2] = load(c, r[A14], 1);  // the z velocity
    r[A14] += 32;
    const bool down = ((r[A0] >> G::MOVE_DOWN_BIT) & 1) != 0;
    c->z = !down;
    if (!down) {
        r[A1] = gsp_sub(c, 0, r[A1], 0);
        r[A2] = gsp_sub(c, 0, r[A2], 0);
    }
    store_field(c, r[A13] + P::OBJ_ZVEL, 1, r[A2]);
    r[A0] = observe_fighter_word(c, r[A13], FighterWord::roll_position);
    r[A1] = gsp_add(c, r[A1], r[A0], 0) & 0xFF;
    c->z = r[A1] == 0;
    store_field(c, r[A13] + P::ROLL_POS, 0, r[A1]);
    r[A0] = load(c, r[A14], 1);  // the frames
    r[A14] += 32;
    r[A1] = low_product(c, r[A1], r[A0]);
    r[A1] = gsp_sll(c, gsp_srl(c, r[A1], 16), 5);
    r[A14] = gsp_add(c, r[A14], r[A1], 0);
    r[A0] = load(c, load(c, r[A14], 1), 1);
    fighter_track(c, r[A13], FighterTrack::main).store(TrackLong::frame, r[A0]);
    return r[A0] == 0;
}

void tgt_ground(gsp_t *c)
{
    c->r[A14] = 0;
    c->z = 1;
    store_field(c, c->r[A13] + P::TGT_YOFF, 0, 0);
}

// Target offsets for target area a0 of the wrestler a11 in his mode (a table per mode: 5 areas per wrestler, 3
// words each).
bool set_target_offsets(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A14] = observe_fighter_word(c, r[A11], FighterWord::character);
    r[A1] = kTargetAreasPerFighter;
    r[A1] = low_product(c, r[A1], r[A14]);
    r[A1] = gsp_add(c, r[A1], r[A0], 0);
    r[A0] = kTargetOffsetBits;
    r[A1] = low_product(c, r[A1], r[A0]);
    r[A0] = load(c, gsp_add(c, gsp_sll(c, observe_fighter_word(c, r[A11], FighterWord::mode), 5), A.target_mode_table, 0), 1);
    const auto lhs = r[A1];
    r[A1] = gsp_add(c, r[A1], r[A0], 0);
    const bool answer = r[A1] < lhs;  // the last address addition's carry; loads and stores keep it
    store_field(c, r[A13] + P::TGT_XOFF, 0, r[A0] = load(c, r[A1]));
    r[A1] += 16;
    store_field(c, r[A13] + P::TGT_YOFF, 0, r[A0] = load(c, r[A1]));
    r[A1] += 16;
    store_field(c, r[A13] + P::TGT_ZOFF, 0, r[A0] = load(c, r[A1]));
    return answer;
}

void apply_target_area(gsp_t *c, uint32_t wrestler, uint32_t opponent, unsigned area)
{
    const auto mode = read_raw(c, opponent + P::PLYRMODE, 16);
    const auto fighter = read_raw(c, opponent + P::WRESTLERNUM, 16);
    const auto mode_table = rd_long(c, A.target_mode_table + mode * 32);
    auto source = mode_table + (fighter * kTargetAreasPerFighter + area) * kTargetOffsetBits;
    for (const auto field : {P::TGT_XOFF, P::TGT_YOFF, P::TGT_ZOFF}) {
        wr_word(c, wrestler + field, read_raw(c, source, 16));
        source += 16;
    }
}

uint32_t table_square_root(gsp_t *c, uint32_t value)
{
    const auto index = value >> 5;
    const auto bits = significant_bits(index);
    unsigned scale = 0;
    if (bits > 10) {
        hit(p_sqrt_big);
        scale = (bits - 9) / 2;
    }
    return read_raw(c, A.sqroot_tab + ((index >> (2 * scale)) << 3), 8) << scale;
}

// a0 -> its square root, by table: a0 / 32 brought into the table's 10 bits, looked up, scaled back.
void square_root(gsp_t *c)
{
    uint32_t *r = c->r;
    r[A0] = gsp_srl(c, r[A0], 5);
    r[A1] = 32 - significant_bits(r[A0]);  // lmo a0,a1
    r[A1] = gsp_add(c, gsp_sub(c, 0, r[A1], 0), 32, 0);
    r[A14] = 0;
    c->z = 1;
    const auto exponent = r[A1];
    r[A1] = gsp_sub(c, r[A1], 10, 0);
    if (static_cast<int32_t>(exponent) > 10) {
        hit(p_sqrt_big);
        r[A1] = gsp_srl(c, gsp_add(c, r[A1], 1, 0), 1);
        r[A14] = r[A1];
        r[A1] = gsp_sub(c, 0, gsp_sll(c, r[A1], 1), 0);
        r[A0] = gsp_srl(c, r[A0], (0u - r[A1]) & 31);  // srl a1,a0
    }
    r[A0] = gsp_add(c, gsp_sll(c, r[A0], 3), A.sqroot_tab, 0);
    r[A0] = gsp_sext(read_raw(c, r[A0], 8), 8);  // movb
    GSP_NZ(c, r[A0]);
    r[A0] = gsp_srl(c, gsp_sll(c, r[A0], 24), 24);
    r[A0] = gsp_sll(c, r[A0], r[A14] & 31);
}

// a0 = range -> a0 = 0..range (the high half of RAND * (range+1)). RAND is stirred with itself, the video beam
// position (HCOUNT) and SP.
void bind_animation_geometry(const Symbols &s)
{
    A.target_mode_table = s("__blk185#mode_table");
    A.sqroot_tab = s("__blk1#sqroot_tab");
}
void bind_image_change(const Symbols &s) { A.image_error = s("ERRORLOG"); }
void bind_random(const Symbols &s) { A.rand = s("RAND"); }

namespace {
native::Probe rolled("RNDPER: random threshold"), bounded("random range: inclusive"), symmetric("random range: symmetric");

void stir_random(gsp_t *c, int reg, uint32_t stack_address)
{
    auto &value = c->r[reg];
    value = load(c, A.rand, 1);
    value = gsp_rl(c, value, value & 31);
    c->r[A14] = load(c, kHcount);
    value = gsp_rl(c, value, c->r[A14] & 31);
    value = gsp_add(c, value, stack_address, 0);
    store_field(c, A.rand, 1, value);
}

void roll_threshold(gsp_t *c, uint32_t threshold, uint32_t stack_address)
{
    native::hit(rolled);
    stir_random(c, A1, stack_address);
    c->r[A14] = threshold;
    c->r[A0] = 1000;
    store_random_product(c, c->r[A0], c->r[A1]);
    gsp_sub(c, threshold, c->r[A0], 0);
}

void rndper(gsp_t *c) { roll_threshold(c, c->r[A0], stack_pointer(c)); }

void draw_range(gsp_t *c, uint32_t stack_address)
{
    hit(bounded);
    c->r[B0] = c->r[A0]; // RNDRNG leaves its lower bound in B0.
    c->r[A1] = c->r[A1] - c->r[A0] + 1;
    stir_random(c, A0, stack_address);
    store_random_product(c, c->r[A0], c->r[A1]);
    c->r[A1] = c->r[B0];
    c->r[A0] = gsp_add(c, c->r[A0], c->r[A1], 0);
}

void rndrng(gsp_t *c) { draw_range(c, stack_pointer(c)); }

void draw_symmetric_range(gsp_t *c, uint32_t magnitude, uint32_t stack_address)
{
    hit(symmetric);
    c->r[A1] = magnitude;
    c->r[A0] = 0u - magnitude;
    draw_range(c, stack_address);
}

void rndrngs(gsp_t *c) { draw_symmetric_range(c, c->r[A0], stack_pointer(c)); }

void draw_bounded_range(gsp_t *c, uint32_t maximum, uint32_t stack_address)
{
    stir_random(c, A1, stack_address);
    c->r[A0] = gsp_add(c, maximum, 1, 0);
    store_random_product(c, c->r[A0], c->r[A1]);
}

void rndrng0(gsp_t *c) { draw_bounded_range(c, c->r[A0], stack_pointer(c)); }
} // namespace

bool roll_chance(gsp_t *c, uint32_t per_thousand)
{
    c->r[A0] = per_thousand;
    roll_threshold(c, per_thousand, stack_pointer(c) - 32);
    return per_thousand > c->r[A0];
}

uint32_t draw_signed_random(gsp_t *c, uint32_t magnitude, uint32_t stack_offset_bits)
{
    draw_symmetric_range(c, magnitude, stack_pointer(c) - stack_offset_bits);
    return c->r[A0];
}

uint32_t draw_zero_to(gsp_t *c, uint32_t maximum, uint32_t stack_offset_bits)
{
    c->r[A0] = maximum;
    draw_bounded_range(c, maximum, stack_pointer(c) - stack_offset_bits);
    return c->r[A0];
}

uint32_t draw_random_mask(gsp_t *c, uint32_t mask, uint32_t stack_offset_bits)
{
    stir_random(c, A1, stack_pointer(c) - stack_offset_bits);
    c->r[A0] = mask & c->r[A1];
    GSP_NZ(c, c->r[A0]);
    c->v = 0;
    return c->r[A0];
}

// a8 = an object, a0 = an image header, a1 = a control word: the object shows that image. An image below ROM is a
// bad pointer, reported with the address of the caller.
bool change_image(gsp_t *c)
{
    uint32_t *r = c->r;
    save_register(c,r[A2]);
    save_register(c,r[A3]);
    gsp_sub(c, r[A0], eq::sys::ROM, 0);
    if (r[A0] < eq::sys::ROM) {
        hit(p_image_error);
        if (!report_error(c, A.image_error, 2, 2)) return false;
    } else {
        r[A2] = r[A0];
        r[A3] = r[A1];
        store_field(c, r[A8] + kOimg, 1, r[A2]);
        store_field(c, r[A8] + kOsize, 1, load_field(c, r[A2] + kIsize, 1));
        store_field(c, r[A8] + kOsag, 1, load_field(c, r[A2] + kIsag, 1));
        store_field(c, r[A8] + kOdxoff, 0, load_field(c, r[A2] + kIanioffx, 0));
        store_field(c, r[A8] + kOdyoff, 0, load_field(c, r[A2] + kIanioffy, 0));
        c->fs[0] = 5;  // setf 5,0,0: the image's pixel size bits
        c->fe[0] = 0;
        store_field(c, r[A8] + kOctrl + 7, 0, load_field(c, r[A2] + kIctrl + 7, 0));
        c->fs[0] = 6;  // setf 6,0,0: the control word's flip bits
        c->fe[0] = 0;
        store_field(c, r[A8] + kOctrl, 0, r[A3]);
        c->fs[0] = 16;  // setf 16,1,0
        c->fe[0] = 1;
    }
    r[A3] = restore_register(c);
    r[A2] = restore_register(c);
    return true;
}

bool change_object_image(gsp_t *c, uint32_t object, uint32_t image, uint32_t caller, unsigned caller_slots)
{
    if (image < eq::sys::ROM) {
        // A diagnostic observes the return address of the specific image update.
        c->r[A0] = image;
        c->r[A8] = object;
        c->r[A1] = rd_word(c, object + kOctrl);
        const auto sp = stack_pointer(c);
        set_stack_pointer(c, stack_pointer(c) - 32 * caller_slots);
        push_word(c, caller);
        if (!change_image(c)) return false;
        set_stack_pointer(c, sp);
        return true;
    }

    wr_long(c, object + kOimg, image);
    wr_long(c, object + kOsize, rd_long(c, image + kIsize));
    wr_long(c, object + kOsag, rd_long(c, image + kIsag));
    wr_word(c, object + kOdxoff, read_raw(c, image + kIanioffx, 16));
    wr_word(c, object + kOdyoff, read_raw(c, image + kIanioffy, 16));
    write_raw(c, object + kOctrl + 7, 5, read_raw(c, image + kIctrl + 7, 5));
    return true;
}

namespace {

template <void (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    F(c);
    return c->stop ? 1 : returns(c);
}
int entry_image(gsp_t *c)
{
    change_image(c);
    return c->stop ? 1 : returns(c);
}

}  // namespace

bool register_images(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_roll(s);
    bind_animation_geometry(s);
    bind_random(s);
    bind_image_change(s);
    if (!error.empty()) return false;
    const std::tuple<const char *, gsp_native_fn> regs[] = {
        {"get_mpart_offsets", entry<get_mpart_offsets>}, {"get_mpart_xsize", entry<get_mpart_xsize>},
        {"do_roll", [](gsp_t *c) { do_roll(c); return c->stop ? 1 : returns(c); }},
        {"tgt_ground", entry<tgt_ground>},
        {"set_target_offsets", entry<set_target_offsets>}, {"square_root", entry<square_root>},
        {"RNDPER", entry<rndper>}, {"RNDRNG", entry<rndrng>}, {"RNDRNGS", entry<rndrngs>},
        {"RNDRNG0", entry<rndrng0>},                     {"change_image", entry_image},
    };
    for (const auto &[name, fn] : regs) {
        const uint32_t addr = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(addr, fn, name)) {
            error = std::string("cannot register ") + name + " (C++)";
            return false;
        }
    }
    return true;
}

}  // namespace wwf::game
