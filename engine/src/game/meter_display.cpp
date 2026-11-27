// LIFEBAR.ASM updates a meter's combo bar and name sprites when it follows another wrestler.
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace L = eq::lifebar_asm;
namespace D = eq::display;
namespace I = eq::sys;
struct {
    uint32_t meters, life, roster, instant, flash_flags, flash_process, palette, sizes;
    uint32_t rumble, name_object, first, second, short_names, names, change_image;
} display;
native::Probe regular("rewire_meter: resize combo bar"), cancel("rewire_meter: remove combo flash"),
    full("rewire_meter: full combo bar"), start_flash("rewire_meter: create combo flash"),
    pair_names("rewire_meter: paired rumble names"), name("rewire_meter: wrestler name");

bool show_combo_bar(gsp_t *c)
{
    auto &r = c->r;
    const auto side = r[A0];
    const auto flag_address = display.flash_flags + side * 16;
    save_register(c, side);
    r[A2] = rd_word(c, r[A6] + L::PLT_COMBO_SIZE);
    r[A14] = rd_word(c, display.instant) ? 0 : 16;
    gsp_sub(c, r[A2], r[A14], 0);
    if (!(c->n ^ c->v)) {
        native::hit(full);
        r[A0] = gsp_add(c, side * 16, display.flash_flags, 0);
        r[A1] = rd_word(c, flag_address);
        if (!r[A1]) {
            native::hit(start_flash);
            gsp_st(c, flag_address, 0, 1);
            r[A1] = restore_register(c);
            save_register(c, r[A1]);
            r[A1] = gsp_add(c, r[A1], eq::game::FLASH_COMBO_PID, 0);
            save_register(c, r[A7]);
            r[A7] = display.flash_process;
            r[A8] = gsp_ld(c, r[A5] + L::MD_COMBO, 1);
            set_result_flags(c, r[A8]);
            if (!call_cpp<create_process>(c)) return false;
            r[A7] = restore_register(c);
        }
        r[A0] = restore_register(c);
        return true;
    }

    native::hit(regular);
    r[A1] = gsp_add(c, side * 16, display.flash_flags, 0);
    r[A8] = rd_word(c, flag_address);
    if (r[A8]) {
        native::hit(cancel);
        r[A8] = 0;
        gsp_st(c, flag_address, 0, 0);
        r[A0] = gsp_add(c, side, eq::game::FLASH_COMBO_PID, 0);
        r[A1] = ~0u;
        set_result_flags(c, r[A1]);
        if (!call_cpp<remove_masked_processes>(c)) return false;
    }
    r[A0] = restore_register(c);
    r[A8] = gsp_ld(c, r[A5] + L::MD_COMBO, 1);
    r[A14] = r[A0] ? D::M_FLIPH : 0;
    r[A0] = display.palette;
    set_result_flags(c, r[A0]);
    if (!call_cpp<get_foreground_palette>(c)) return false;
    gsp_st(c, r[A8] + D::OPAL, 0, r[A0]);
    const auto index = rd_word(c, r[A6] + L::PLT_COMBO_SIZE);
    const auto image = gsp_ld(c, gsp_add(c, index * 32, display.sizes, 0), 1);
    r[A0] = image;
    r[A1] = rd_word(c, image + I::ICTRL) | r[A14] | I::DMAWNZ;
    gsp_st(c, r[A8] + D::OCTRL, 0, r[A1]);
    gsp_st(c, r[A8] + D::ODOFF, 1, gsp_ld(c, image + I::IANIOFF, 1));
    gsp_st(c, r[A8] + D::OSAG, 1, gsp_ld(c, image + I::ISAG, 1));
    gsp_st(c, r[A8] + D::OSIZE, 1, gsp_ld(c, image, 1));
    return true;
}

bool place_short_name(gsp_t *c, bool right)
{
    auto &r = c->r;
    r[A0] = display.name_object;
    set_result_flags(c, r[A0]);
    if (!call_cpp<begin_table_object>(c)) return false;
    const auto wrestler = rd_word(c, right ? display.second : display.first);
    r[A0] = gsp_ld(c, gsp_add(c, wrestler * 32, display.short_names, 0), 1);
    set_result_flags(c, r[A0]);
    if (!call(c, display.change_image)) return false;
    const auto x = rd_word(c, r[A8] + D::OXPOS), width = rd_word(c, r[A0] + I::ISIZEX);
    r[A14] = rd_word(c, r[A0] + I::IANIOFFX);
    r[A1] = right ? gsp_sub(c, x + 8 + width, r[A14], 0) : gsp_add(c, x - 8 - width, r[A14], 0);
    gsp_st(c, r[A8] + D::OXPOS, 0, r[A1]);
    return true;
}
}

bool rewire_meter(gsp_t *c)
{
    auto &r = c->r;
    for (int reg = A2; reg <= A11; ++reg) gsp_push(c, r[reg]);
    r[A5] = L::MD_SIZE;
    gsp_mpyu(c, A0, A5);
    r[A5] += display.meters;
    r[A3] = r[A1] * L::PLT_SIZE;
    r[A6] = display.life + r[A3];
    gsp_st(c, r[A5] + L::MD_LINK, 0, r[A1]);
    r[A7] = gsp_ld(c, display.roster + r[A1] * 32, 1);
    if (!show_combo_bar(c)) return false;
    r[A8] = gsp_ld(c, r[A5] + L::MD_NAME, 1);
    r[A1] = rd_word(c, r[A7] + eq::plyr::WRESTLERNUM);
    r[A14] = rd_word(c, display.rumble);
    if (r[A14]) {
        r[A14] = rd_word(c, r[A7] + eq::plyr::PLYRNUM);
        if (static_cast<int32_t>(r[A14]) <= 1) {
            native::hit(pair_names);
            save_register(c, r[A8]);
            if (!place_short_name(c, false) || !place_short_name(c, true)) return false;
            r[A1] = 10; // Slash image between the names of the rumble teammates.
            r[A8] = restore_register(c);
        }
    }
    native::hit(name);
    r[A1] = gsp_add(c, r[A1] * 32, display.names, 0);
    r[A0] = gsp_ld(c, r[A1], 1);
    set_result_flags(c, r[A0]);
    if (!call(c, display.change_image)) return false;
    for (int reg = A11; reg >= A2; --reg) r[reg] = gsp_pop(c);
    return true;
}

void bind_meter_display(const Symbols &s)
{
    bind_object_lists(s);
    bind_process_lists(s);
    display = {s("meter_data"), s("life_data"), s("process_ptrs"), s("instant_combos_on"),
               s("COMBO_FLASH_FLAG"), s("FLASH_COMBO"), s("SUPER_P"), s("WHICH_SIZE_BAR"),
               s("royal_rumble"), s("lname"), s("index1"), s("index2"), s("shortname_tbl"),
               s("LIFEBAR::name_tbl"), s("civanic")};
}

bool register_meter_display(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_meter_display(s);
    const auto entry = s("rewire_meter");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry, 1, [](gsp_t *c){ return rewire_meter(c) ? returns(c) : 1; }, "rewire_meter")) {
        error = "cannot register meter display";
        return false;
    }
    return true;
}
}
