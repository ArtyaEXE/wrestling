// UTIL.ASM: strings as objects or straight DMA (STRINGER and its STRxNRMx entries, JSRP) and their width (STRNGLEN).
#include "game/game.h"
#include "game/display.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace S = eq::sys;

struct {
    uint32_t lowz, world, prcslp, wake, after_retp;
} a;

native::Probe width_space("STRNGLEN: a space"), width_char("STRNGLEN: a character"), left("STRINGER: left justified"),
    centered("STRINGER: centred"), right("STRINGER: right justified"), space("STRINGER: a space"),
    as_object("STRINGER: a character object"), no_object("STRINGER: out of objects"),
    in_world("STRINGER: put in the world"), as_dma("STRINGER: a character by DMA"), paused("STRINGER: sleeps"),
    done("STRINGER: the end");

// MMTM / MMFM on the process stack a12 (32 bits each, the first register highest).
template <int... Regs>
void push_process(gsp_t *c)
{
    for (int reg : {Regs...}) {
        c->r[A12] -= 32;
        wr_long(c, c->r[A12], c->r[reg]);
    }
}
template <int... Regs>
void pull_process(gsp_t *c)
{
    constexpr int regs[] = {Regs...};
    for (int i = static_cast<int>(sizeof...(Regs)) - 1; i >= 0; --i) {
        c->r[regs[i]] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
}

// STRNGLEN: a7 the [y,x] length of string a8 (font a11, spacing a10), a space 5; x only, Z if 0 (a8, a14 kept).
void string_width(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A8]);
    save_register(c, r[A14]);
    r[A7] = 0;
    for (;;) {
        r[A14] = gsp_sext(read_raw(c, r[A8], 8), 8);
        set_result_flags(c, r[A14]);
        if (static_cast<int32_t>(r[A14]) <= 0) break;
        r[A8] = gsp_add(c, r[A8], 8, 0);
        const auto ch = r[A14];
        r[A14] = gsp_sub(c, r[A14], 32, 0);
        if (static_cast<int32_t>(ch) > 32) {
            native::hit(width_char);
            r[A14] = gsp_sub(c, r[A14], 1, 0);
            r[A14] = gsp_sll(c, r[A14], 5);
            r[A14] = gsp_add(c, r[A14], r[A11], 0);
            r[A14] = load_field(c, r[A14], 1);
            r[A14] = rd_word(c, r[A14] + S::ISIZEX);
            r[A7] = gsp_addxy(c, r[A7], r[A14]);
        } else {
            native::hit(width_space);
            r[A7] = gsp_add(c, r[A7], 5, 0);
        }
        r[A7] = gsp_addxy(c, r[A7], r[A10]);
    }
    r[A14] = restore_register(c);
    r[A8] = restore_register(c);
    r[A7] = gsp_zext(r[A7], c->fs[0]);
    c->z = r[A7] == 0;
}

// strr20 for a character a1 (> space): its object at [y,x] a9 (a14 bit 16) or a DMA of it; a9 on by its width.
// Sleeps a0 ticks after it if a0 is not 0 (then false: the process is asleep, `slept` its return).
bool draw_character(gsp_t *c, int &slept)
{
    auto &r = c->r;
    save_register(c, r[A0]);
    r[A1] = gsp_sub(c, r[A1], 1, 0);
    r[A1] = gsp_sll(c, r[A1], 5);
    r[A1] = gsp_add(c, r[A1], r[A11], 0);
    r[A1] = load_field(c, r[A1], 1);
    r[A3] = rd_word(c, r[A1] + S::ICTRL);
    save_register(c, r[A1]);
    save_register(c, r[A14]);
    const bool bit16 = ((r[A14] >> 16) & 1) != 0;
    c->z = !bit16;
    if (bit16) {
        r[A2] = r[A1];
        if (!call_cpp<allocate_sprite_slot>(c)) return false;
        if (r[A0] == 0) native::hit(no_object);
        else {
            native::hit(as_object);
            const auto object = r[A0];
            wr_long(c, object + D::OIMG, r[A2]);
            wr_long(c, object + D::OSAG, rd_long(c, r[A2] + S::ISAG));
            wr_word(c, object + D::OFLAGS, r[A4]);
            wr_long(c, object + D::OPAL, r[A5]);
            r[A1] = 0x01000100u;
            wr_long(c, object + D::OSCALE, r[A1]);
            r[A1] = r[A4] & 0x803Fu;
            r[A3] |= r[A1];
            wr_long(c, object + D::OCTRL, r[A3]);
            r[A14] = eq::game::CLSNEUT | eq::game::TYPTEXT | eq::game::SUBTXT;
            wr_word(c, object + D::OID, r[A14]);
            r[A14] = gsp_add(c, rd_word(c, a.lowz), 20000, 0);
            wr_word(c, object + D::OZPOS, r[A14]);
            r[A2] = 0;
            for (auto field : {D::OXVEL, D::OYVEL, D::OZVEL, D::ODOFF}) wr_long(c, object + field, 0);
            r[A2] = r[A9] & 0xFFFF0000u;
            r[A3] = gsp_sll(c, r[A9], 16);
            {
                const Frame f(c);
                place_by_anipt(c);
            }
            r[A2] = rd_word(c, a.world);
            set_result_flags(c, r[A2]);
            if (r[A2] == 0) {
                native::hit(in_world);
                const Frame f(c);
                add_world_position(c);
            }
            const Frame f(c);
            insert_object(c, ObjectList::foreground);
        }
    } else {
        native::hit(as_dma);
        save_register(c, r[A3]);
        r[A2] = load_field(c, r[A1], 1);
        r[A3] = rd_long(c, r[A1] + S::ISAG);
        {
            const Frame f(c);
            image_offset(c);
        }
        r[A1] = r[A5];
        r[A5] = restore_register(c);
        save_register(c, r[A4]);
        r[A4] &= 0x803Fu;
        r[A5] |= r[A4];
        r[A4] = r[A3];
        r[A3] = r[A9];
        r[A6] = gsp_srl(c, r[A6], 16);
        r[A7] = (r[A7] & 0xFFFF0000u) | (r[A6] & 0xFFFFu);
        r[A3] = gsp_subxy(c, r[A3], r[A7]);
        queue_unscaled_draw(c);
        r[A4] = restore_register(c);
        r[A5] = r[A1];
    }
    r[A14] = restore_register(c);
    r[A1] = restore_register(c);
    r[A1] = rd_word(c, r[A1] + S::ISIZEX);
    r[A9] = gsp_addxy(c, r[A9], r[A1]);
    r[A0] = restore_register(c);
    if (r[A0] == 0) return true;
    native::hit(paused);
    push_process<A0, A4, A5, A14>(c);
    slept = sleep(c, a.prcslp, r[A0], a.wake);
    return false;
}

// strr5 on: the spacing, then the characters to the string's end (a8 after it); RETP.
int string_loop(gsp_t *c, bool spacing)
{
    auto &r = c->r;
    for (;; spacing = true) {
        if (spacing) r[A9] = gsp_addxy(c, r[A9], r[A10]);
        r[A1] = gsp_sext(read_raw(c, r[A8], 8), 8);
        set_result_flags(c, r[A1]);
        if (static_cast<int32_t>(r[A1]) <= 0) break;
        r[A8] = gsp_add(c, r[A8], 8, 0);
        r[A1] = gsp_sub(c, r[A1], 32, 0);
        if (static_cast<int32_t>(r[A1]) <= 0) {
            native::hit(space);
            r[A9] = gsp_add(c, r[A9], 5, 0);
            continue;
        }
        int slept = 1;
        if (!draw_character(c, slept)) return c->stop ? 1 : slept;
    }
    native::hit(done);
    r[A1] = 0;
    wr_word(c, a.lowz, 0);
    r[A8] = gsp_add(c, r[A8], 8, 0);
    pull_process<A1, A2, A3, A4, A6, A14>(c);
    const auto back = rd_long(c, r[A12]);
    r[A12] += 32;
    r[A7] = a.after_retp;
    set_program_counter(c, back);
    return 1;
}

// The strr10 process wake (MMFM a12,a0,a4,a5,a14).
int string_wake(gsp_t *c)
{
    pull_process<A0, A4, A5, A14>(c);
    return string_loop(c, true);
}

// stringr1_1: string a8 at [y,x] a9 (font a11, spacing a10, flags a4, palette / constant a5, a0 ticks between
// characters), justified by a14's low word (0 left, 1 centre, 2 right), an object list when its bit 16 is set.
int print_string_objects(gsp_t *c)
{
    auto &r = c->r;
    r[A7] = (r[A14] & 0xFFFFu);
    r[A7] = gsp_sub(c, r[A7], 1, 0);
    if ((r[A7] >> 31) != 0) native::hit(left);
    else {
        const bool center = r[A7] == 0;
        {
            const Frame f(c);
            string_width(c);
        }
        if (center) {
            native::hit(centered);
            r[A7] = gsp_srl(c, r[A7], 1);
        } else
            native::hit(right);
        r[A9] = gsp_subxy(c, r[A9], r[A7]);
    }
    return string_loop(c, false);
}

// The entries: MMTM a12,a1,a2,a3,a4,a6,a14; DMA flags, justification; a5 the palette (a6) or a constant (a6 << 16).
template <uint32_t Flags, uint32_t Justify, bool Palette>
int string_entry(gsp_t *c)
{
    auto &r = c->r;
    push_process<A1, A2, A3, A4, A6, A14>(c);
    r[A4] = Flags | D::M_NOCOLL;
    r[A14] = Justify;
    r[A5] = r[A6];
    if (!Palette) r[A5] = gsp_sll(c, r[A5], 16);
    return print_string_objects(c);
}
int stringer(gsp_t *c)
{
    push_process<A1, A2, A3, A4, A6, A14>(c);
    c->r[A5] = gsp_sll(c, c->r[A6], 16);
    return print_string_objects(c);
}
} // namespace

// JSRP STRCNRMO_2 (or _1, Multi) run through its RETP at once: a0 = 0, so it never sleeps between characters. a12
// back where it was, a7 the address after its RETP, as after the JSRP.
bool centred_string_now(gsp_t *c, bool multi)
{
    push_process_return(c, a.after_retp);
    (multi ? string_entry<S::DMAWNZ, 0x10001, true> : string_entry<S::DMACNZ, 0x10001, true>)(c);
    return !c->stop && program_counter(c) == a.after_retp;
}

bool register_object_strings(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_manual_draw_queue(s);
    a = {s("LOWZ"), s("WRLD"), s("PRCSLP"), s("UTIL::strrdun.wake"), s("STRNGLEN")};
    constexpr uint32_t object = 0x10000;
    const std::pair<const char *, gsp_native_fn> entries[] = {
        {"STRNGLEN", [](gsp_t *c) { string_width(c); return returns(c); }},
        {"UTIL::strrdun.wake", string_wake},
        {"STRINGER", stringer},
        {"STRLNRM", string_entry<S::DMACNZ, 0, false>},
        {"STRCNRM", string_entry<S::DMACNZ, 1, false>},
        {"STRCNRM_1", string_entry<S::DMAWNZ, 1, true>},
        {"STRRNRM", string_entry<S::DMACNZ, 2, false>},
        {"STRLNRMO", string_entry<S::DMACNZ, object, false>},
        {"STRCNRMO", string_entry<S::DMACNZ, object | 1, false>},
        {"STRCNRMO_1", string_entry<S::DMAWNZ, object | 1, true>},
        {"STRCNRMO_2", string_entry<S::DMACNZ, object | 1, true>},
        {"STRLNRMO_1", string_entry<S::DMAWNZ, object, true>},
    };
    if (!error.empty()) return false;
    for (const auto &[name, fn] : entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native(address, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
