// DISPLAY.ASM / UTIL.ASM: an object's image changes (ANI, obj_aniq and its anipt), placing a new object by its anipt
// (GANISAG), world coordinates (obj_addworldxy), the quick animation list process (FRANIMQ) and the object that
// deletes itself and dies (FRQDELDIE, DELOBJDIE).
#include "game/palette.h"
#include "game/game.h"
#include "game/objects.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace D = eq::display;
namespace S = eq::sys;

struct {
    uint32_t world_x, world_y, errorlog, prcslp, sucide, delobjdie, frq70_wake, after_retp;
} a;

native::Probe same_image("ANI: the same image and flags"), new_image("ANI: a new image"), bad_image("ANI: not a ROM image"),
    aniq("obj_aniq"), aniq_bad("obj_aniq: not a ROM image"), anipt_flipped("anipt_getxy: flipped H"),
    sag("GANISAG"), world("obj_addworldxy"), list_bad("FRANIMQ: not a ROM list"), list_flip("FRANIMQ: new flip bits"),
    list_palette("FRANIMQ: new palette"), list_no_palette("FRANIMQ: no palette free"), list_dy("FRANIMQ: delta y"),
    list_frame("FRANIMQ: a frame"), list_end("FRANIMQ: the end of the list"), delete_die("DELOBJDIE"),
    animate_delete("FRQDELDIE");

// The registers a routine keeps around its body (MMTM SP / MMFM SP, 32 bits each).
template <int... Regs>
struct Kept {
    gsp_t *c;
    explicit Kept(gsp_t *cpu) : c(cpu)
    {
        for (int reg : {Regs...}) {
            set_stack_pointer(c, stack_pointer(c) - 32);
            wr_long(c, stack_pointer(c), c->r[reg]);
        }
    }
    ~Kept()
    {
        constexpr int regs[] = {Regs...};
        for (int i = static_cast<int>(sizeof...(Regs)) - 1; i >= 0; --i) {
            c->r[regs[i]] = rd_long(c, stack_pointer(c));
            set_stack_pointer(c, stack_pointer(c) + 32);
        }
    }
    Kept(const Kept &) = delete;
    Kept &operator=(const Kept &) = delete;
};

// GANIOF (CALLR): a6 / a7 the anipt x / y * 64K of image a1 (size a2) with flags a4.
void offset_of(gsp_t *c)
{
    const Frame f(c);
    image_offset(c);
}

// anipt_getxy: a0 / a1 the anipt of a8's image * 64K, x mirrored when flipped (a2 kept through b0).
void anipt(gsp_t *c)
{
    auto &r = c->r;
    r[B0] = r[A2];
    r[A2] = rd_long(c, r[A8] + D::OIMG);
    r[A0] = gsp_sll(c, rd_word(c, r[A2] + S::IANIOFFX), 16);
    r[A1] = gsp_sll(c, rd_word(c, r[A2] + S::IANIOFFY), 16);
    r[A14] = rd_word(c, r[A8] + D::OCTRL);
    const bool flipped = ((r[A14] >> D::B_FLIPH) & 1) != 0;
    c->z = !flipped;
    if (flipped) {
        native::hit(anipt_flipped);
        r[A2] = rd_word(c, r[A2] + S::ISIZEX);
        r[A2] = gsp_sub(c, r[A2], 1, 0);
        r[A2] = gsp_sll(c, r[A2], 16);
        r[A0] = gsp_sub(c, 0, r[A0], 0);
        r[A0] = gsp_add(c, r[A0], r[A2], 0);
    }
    r[A2] = r[B0];
    set_result_flags(c, r[A2]);
}
} // namespace

// ANI: a8's image a1 with DMA flags a4, its position kept by the anipts (a0, a2-a7 kept; a1, a14 trashed).
bool animate_object(gsp_t *c)
{
    auto &r = c->r;
    const Kept<A0, A2, A3, A4, A5, A6, A7> keep(c);
    gsp_sub(c, r[A1], S::ROM, 0);
    if (r[A1] < S::ROM) {
        native::hit(bad_image);
        return report_error(c, a.errorlog, 2, 7);
    }
    r[A3] = r[A1];
    r[A5] = r[A4];
    r[A1] = rd_long(c, r[A8] + D::OIMG);
    r[A4] = rd_word(c, r[A8] + D::OCTRL);
    if (r[A1] == r[A3]) {
        r[A5] = gsp_sext(r[A5], 16);
        gsp_sub(c, r[A5], r[A4], 0);
        if (r[A5] == r[A4]) {
            native::hit(same_image);
            return true;
        }
    }
    native::hit(new_image);
    r[A2] = rd_long(c, r[A8] + D::OSIZE);
    offset_of(c);
    r[A1] = r[A3];
    r[A4] = gsp_srl(c, r[A4], 6);
    r[A4] = gsp_sll(c, r[A4], 6);
    r[A4] |= r[A5];
    r[A0] = r[A6];
    r[A5] = r[A7];
    r[A3] = rd_long(c, r[A1] + S::ISAG);
    r[A2] = rd_long(c, r[A1]);
    offset_of(c);
    wr_long(c, r[A8] + D::OIMG, r[A1]);
    r[A0] = gsp_sub(c, r[A0], r[A6], 0);
    r[A5] = gsp_sub(c, r[A5], r[A7], 0);
    r[A4] &= 0xFFFFu;
    c->z = r[A4] == 0;
    // MMTM a6 from OCTRL+0x60: OSIZE, OSAG, then OCTRL with a zero offset.
    wr_long(c, r[A8] + D::OCTRL + 0x40, r[A2]);
    wr_long(c, r[A8] + D::OCTRL + 0x20, r[A3]);
    wr_long(c, r[A8] + D::OCTRL, r[A4]);
    r[A6] = r[A8] + D::OXVAL;
    r[A7] = gsp_add(c, rd_long(c, r[A6]), r[A0], 0);
    wr_long(c, r[A6], r[A7]);
    r[A6] += 32;
    r[A7] = gsp_add(c, rd_long(c, r[A6]), r[A5], 0);
    wr_long(c, r[A6], r[A7]);
    return true;
}

// obj_aniq: a8's image a0 with the low flag bits a1, the position kept by the anipts (PUSH a2,a3).
bool quick_animate_object(gsp_t *c)
{
    auto &r = c->r;
    native::hit(aniq);
    save_register(c, r[A2]);
    save_register(c, r[A3]);
    gsp_sub(c, r[A0], S::ROM, 0);
    if (r[A0] < S::ROM) {
        native::hit(aniq_bad);
        if (!report_error(c, a.errorlog, 2, 2)) return false;
    } else {
        r[A2] = r[A0];
        r[A3] = r[A1];
        {
            const Frame f(c);
            anipt(c);
        }
        wr_long(c, r[A8] + D::OIMG, r[A2]);
        wr_long(c, r[A8] + D::OSIZE, rd_long(c, r[A2]));
        wr_long(c, r[A8] + D::OSAG, rd_long(c, r[A2] + S::ISAG));
        write_raw(c, r[A8] + D::OCTRL + 7, 5, read_raw(c, r[A2] + S::ICTRL + 7, 5));  // the 5 z compression bits
        write_raw(c, r[A8] + D::OCTRL, 6, r[A3]);                                   // the 6 low bits
        c->fs[0] = 16;
        c->fe[0] = 1;
        r[A2] = r[A0];
        r[A3] = r[A1];
        {
            const Frame f(c);
            anipt(c);
        }
        r[A2] = gsp_sub(c, r[A2], r[A0], 0);
        r[A3] = gsp_sub(c, r[A3], r[A1], 0);
        r[A0] = r[A8] + D::OXVAL;
        r[A14] = gsp_add(c, rd_long(c, r[A0]), r[A2], 0);
        wr_long(c, r[A0], r[A14]);
        r[A0] += 32;
        r[A14] = gsp_add(c, rd_long(c, r[A0]), r[A3], 0);
        wr_long(c, r[A0], r[A14]);
    }
    r[A3] = restore_register(c);
    r[A2] = restore_register(c);
    return true;
}

// GANISAG: object a0's size from its image and its top left from y a2 / x a3 less the anipt; DMA flags a4 with the
// image's (a4, a6, a7 kept; a2 / a3 the corner).
void place_by_anipt(gsp_t *c)
{
    auto &r = c->r;
    native::hit(sag);
    const Kept<A4, A6, A7> keep(c);
    save_register(c, r[A2]);
    r[A1] = rd_long(c, r[A0] + D::OIMG);
    r[A2] = rd_long(c, r[A1]);
    wr_long(c, r[A0] + D::OSIZE, r[A2]);
    offset_of(c);
    r[A2] = restore_register(c);
    r[A3] = gsp_sub(c, r[A3], r[A6], 0);
    r[A2] = gsp_sub(c, r[A2], r[A7], 0);
    wr_long(c, r[A0] + D::OXVAL, r[A3]);
    wr_long(c, r[A0] + D::OYVAL, r[A2]);
    r[A1] = rd_word(c, r[A1] + S::ICTRL);
    r[A4] &= 0x803Fu;
    r[A4] |= r[A1];
    c->z = r[A4] == 0;
    wr_long(c, r[A0] + D::OCTRL, r[A4]);
}

// obj_addworldxy: the world's top left added to object a0's position.
void add_world_position(gsp_t *c)
{
    auto &r = c->r;
    native::hit(world);
    r[A14] = rd_long(c, a.world_x);
    r[A1] = gsp_add(c, rd_long(c, r[A0] + D::OXVAL), r[A14], 0);
    wr_long(c, r[A0] + D::OXVAL, r[A1]);
    r[A14] = rd_long(c, a.world_y);
    r[A1] = gsp_add(c, rd_long(c, r[A0] + D::OYVAL), r[A14], 0);
    wr_long(c, r[A0] + D::OYVAL, r[A1]);
}

namespace {
// RETP (MMFM a12,a7 / EXGPC a7): back to the JSRP's caller; a7 the address after it (security_chk).
int process_return(gsp_t *c)
{
    const auto back = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = a.after_retp;
    set_program_counter(c, back);
    return 1;
}

// FRANIMQ from frq80: the frames of list a9 for object a8 (image, sleep, options: flip bits, palette, delta y), each
// sleeping its time, to the 0 at its end.
int animation_list(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = load_field(c, r[A9], 1);
    r[A9] += c->fs[1];
    set_result_flags(c, r[A1]);
    if (r[A1] == 0) {
        native::hit(list_end);
        return process_return(c);
    }
    native::hit(list_frame);
    r[A4] = rd_word(c, r[A8] + D::OCTRL);
    r[A0] = rd_word(c, r[A9]);
    r[A9] += 16;
    gsp_sub(c, r[A0], 0x100, 0);
    if (r[A0] >= 0x100) {
        if ((r[A0] >> S::BFLIPBIT) & 1) {
            native::hit(list_flip);
            r[A2] = rd_word(c, r[A9]);
            r[A9] += 16;
            r[A4] &= ~(D::M_FLIPV | D::M_FLIPH);
            r[A4] |= r[A2];
        }
        if ((r[A0] >> S::BNEWPAL) & 1) {
            native::hit(list_palette);
            r[A2] = r[A0];
            r[A3] = r[A1];
            r[A0] = rd_long(c, r[A9]);
            r[A9] += 32;
            const auto slot = load_game_palette(c, r[A0]);
            if (slot) wr_word(c, r[A8] + D::OPAL, slot->color_map());
            else native::hit(list_no_palette);
            r[A0] = r[A2];
            r[A1] = r[A3];
        }
        if ((r[A0] >> S::BDELTAY) & 1) {
            native::hit(list_dy);
            r[A2] = rd_word(c, r[A9]);
            r[A9] += 16;
            r[A3] = gsp_add(c, rd_word(c, r[A8] + D::OYPOS), r[A2], 0);
            wr_word(c, r[A8] + D::OYPOS, r[A3]);
        }
        r[A0] = gsp_srl(c, gsp_sll(c, r[A0], 24), 24);
    }
    {
        const Frame f(c);
        if (!animate_object(c)) return 1;
    }
    return sleep(c, a.prcslp, r[A0], a.frq70_wake);
}

// FRANIMQ (JSRP): a9 a ROM list, or CALLERR 8 and back.
int animate_by_list(gsp_t *c)
{
    gsp_sub(c, c->r[A9], S::ROM, 0);
    if (c->r[A9] < S::ROM) {
        native::hit(list_bad);
        if (!report_error(c, a.errorlog, 8)) return 1;
        return process_return(c);
    }
    return animation_list(c);
}

// DELOBJDIE: a8 off the object list, then SUCIDE.
int delete_and_die(gsp_t *c)
{
    native::hit(delete_die);
    if (!delete_object(c, c->r[A8])) return 1;
    return die(c, a.sucide);
}

// FRQDELDIE: FRANIMQ (JSRP), then DELOBJDIE.
int animate_delete_and_die(gsp_t *c)
{
    native::hit(animate_delete);
    push_process_return(c, a.delobjdie);
    return animate_by_list(c);
}

template <bool (*F)(gsp_t *)>
int entry(gsp_t *c)
{
    return F(c) && !c->stop ? returns(c) : 1;
}
template <void (*F)(gsp_t *)>
int leaf(gsp_t *c)
{
    F(c);
    return returns(c);
}
} // namespace

void bind_quick_object_animation(const Symbols &s)
{
    a.errorlog = s("ERRORLOG");
}

bool register_object_animation(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_palette_allocation(s);
    a = {s("WORLDTLX"), s("WORLDTLY"), s("ERRORLOG"), s("PRCSLP"), s("SUCIDE"), s("DELOBJDIE"),
         s("UTIL::frq70.wake"), s("security_chk")};
    const std::pair<const char *, gsp_native_fn> calls[] = {
        {"ANI", entry<animate_object>},
        {"obj_aniq", entry<quick_animate_object>},
        {"anipt_getxy", leaf<anipt>},
        {"GANISAG", leaf<place_by_anipt>},
        {"obj_addworldxy", leaf<add_world_position>},
    };
    const std::pair<const char *, gsp_native_fn> process_entries[] = {
        {"FRANIMQ", animate_by_list},
        {"UTIL::frq70.wake", animation_list},
        {"FRQDELDIE", animate_delete_and_die},
        {"DELOBJDIE", delete_and_die},
    };
    if (!error.empty()) return false;
    for (const auto &[name, fn] : calls) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native(address, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    // Quick animations can sleep and be resumed or return to another process entry in the same tick.
    for (const auto &[name, fn] : process_entries) {
        const auto address = s(name);
        if (!error.empty()) return false;
        if (!register_native_entry(address, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
