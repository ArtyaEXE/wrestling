// LIFEBAR.ASM updates a meter's combo bar and name sprites when it follows another wrestler.
#include "game/fighter_motion.h"
#include "game/integer_math.h"
#include "game/lifebar.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "game/palette.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace L = eq::lifebar_asm;
namespace D = eq::display;
namespace I = eq::sys;
struct {
    uint32_t meters, life, roster, instant, flash_flags, flash_process, palette, sizes;
    uint32_t rumble, name_object, first, second, short_names, names, screen, match, rolling;
} display;
native::Probe grows("inc_life: grows"), shrinks("inc_life: shrinks"), overshoot("inc_life: overshot: set"),
    full_life("update_meter: full bar: shown"), alone("update_meter: outside alone: blinks"),
    hidden("update_meter: hidden (drone, not the match screen)"), visible("update_meter: shown");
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
    if (static_cast<int32_t>(r[A2]) >= static_cast<int32_t>(r[A14])) {
        native::hit(full);
        r[A0] = gsp_add(c, side * 16, display.flash_flags, 0);
        r[A1] = rd_word(c, flag_address);
        if (!r[A1]) {
            native::hit(start_flash);
            store_field(c, flag_address, 0, 1);
            r[A1] = restore_register(c);
            save_register(c, r[A1]);
            r[A1] = gsp_add(c, r[A1], eq::game::FLASH_COMBO_PID, 0);
            save_register(c, r[A7]);
            r[A7] = display.flash_process;
            r[A8] = load_field(c, r[A5] + L::MD_COMBO, 1);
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
        store_field(c, flag_address, 0, 0);
        r[A0] = gsp_add(c, side, eq::game::FLASH_COMBO_PID, 0);
        r[A1] = ~0u;
        set_result_flags(c, r[A1]);
        if (!call_cpp<remove_masked_processes>(c)) return false;
    }
    r[A0] = restore_register(c);
    r[A8] = load_field(c, r[A5] + L::MD_COMBO, 1);
    r[A14] = r[A0] ? D::M_FLIPH : 0;
    r[A0] = display.palette;
    set_result_flags(c, r[A0]);
    const auto color = load_palette_color(c, r[A0]);
    store_field(c, r[A8] + D::OPAL, 0, color);
    const auto index = rd_word(c, r[A6] + L::PLT_COMBO_SIZE);
    const auto image = load_field(c, gsp_add(c, index * 32, display.sizes, 0), 1);
    r[A0] = image;
    r[A1] = rd_word(c, image + I::ICTRL) | r[A14] | I::DMAWNZ;
    store_field(c, r[A8] + D::OCTRL, 0, r[A1]);
    store_field(c, r[A8] + D::ODOFF, 1, load_field(c, image + I::IANIOFF, 1));
    store_field(c, r[A8] + D::OSAG, 1, load_field(c, image + I::ISAG, 1));
    store_field(c, r[A8] + D::OSIZE, 1, load_field(c, image, 1));
    return true;
}

bool place_short_name(gsp_t *c, bool right)
{
    auto &r = c->r;
    r[A0] = display.name_object;
    set_result_flags(c, r[A0]);
    if (!call_cpp<begin_table_object>(c)) return false;
    const auto wrestler = rd_word(c, right ? display.second : display.first);
    r[A0] = load_field(c, gsp_add(c, wrestler * 32, display.short_names, 0), 1);
    set_result_flags(c, r[A0]);
    if (!call_cpp<replace_sprite_image>(c)) return false;
    const auto x = rd_word(c, r[A8] + D::OXPOS), width = rd_word(c, r[A0] + I::ISIZEX);
    r[A14] = rd_word(c, r[A0] + I::IANIOFFX);
    r[A1] = right ? gsp_sub(c, x + 8 + width, r[A14], 0) : gsp_add(c, x - 8 - width, r[A14], 0);
    store_field(c, r[A8] + D::OXPOS, 0, r[A1]);
    return true;
}
}

bool rewire_meter(gsp_t *c)
{
    auto &r = c->r;
    for (int reg = A2; reg <= A11; ++reg) push_word(c, r[reg]);
    r[A5] = L::MD_SIZE;
    r[A5] = low_product(c, r[A5], r[A0]);
    r[A5] += display.meters;
    r[A3] = r[A1] * L::PLT_SIZE;
    r[A6] = display.life + r[A3];
    store_field(c, r[A5] + L::MD_LINK, 0, r[A1]);
    r[A7] = load_wrestler_at_slot(c, display.roster + r[A1] * 32);
    if (!show_combo_bar(c)) return false;
    r[A8] = load_field(c, r[A5] + L::MD_NAME, 1);
    r[A1] = fighter_word(c, r[A7], FighterWord::character);
    r[A14] = rd_word(c, display.rumble);
    if (r[A14]) {
        r[A14] = fighter_word(c, r[A7], FighterWord::roster_slot);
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
    r[A0] = load_field(c, r[A1], 1);
    set_result_flags(c, r[A0]);
    if (!call_cpp<replace_sprite_image>(c)) return false;
    for (int reg = A11; reg >= A2; --reg) r[reg] = pop_word(c);
    return true;
}

bool advance_displayed_life(gsp_t *c)
{
    auto &r = c->r;
    constexpr uint32_t pixels = 2;
    r[A1] = gsp_add(c, r[A0] * L::PLT_SIZE, display.life, 0);
    r[A2] = rd_word(c, r[A1] + L::PLT_LIFE);
    r[A3] = rd_word(c, r[A1] + L::PLT_CLIFE);
    if (!gsp_sub(c, r[A3], r[A2], 0)) return true;
    bool past_actual;
    if (static_cast<int32_t>(r[A3]) < static_cast<int32_t>(r[A2])) {
        native::hit(grows);
        r[A3] += pixels;
        gsp_sub(c, r[A2], r[A3], 0);
        past_actual = static_cast<int32_t>(r[A2]) < static_cast<int32_t>(r[A3]);
    } else {
        native::hit(shrinks);
        r[A3] -= pixels;
        gsp_sub(c, r[A3], r[A2], 0);
        past_actual = static_cast<int32_t>(r[A3]) < static_cast<int32_t>(r[A2]);
    }
    if (past_actual) {
        native::hit(overshoot);
        r[A3] = r[A2]; set_result_flags(c, r[A3]);
    }
    store_field(c, r[A1] + L::PLT_CLIFE, 0, r[A3]);
    return true;
}

bool update_health_sprite(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = L::MD_SIZE;
    r[A1] = low_product(c, r[A1], r[A0]);
    r[A1] += display.meters;
    r[A2] = rd_word(c, r[A1] + L::MD_LINK);
    r[A3] = display.life + r[A2] * L::PLT_SIZE;
    r[A8] = load_field(c, r[A1] + L::MD_LIFE, 1);
    r[A14] = gsp_add(c, 0u - rd_word(c, r[A3] + L::PLT_CLIFE), L::LIFE_MAX, 0);
    store_field(c, r[A8] + D::OFSET, 0, r[A14]);
    bool hide = false;
    if (!r[A14]) native::hit(full_life);
    else {
        gsp_sub(c, r[A2], 2, 0);
        if (static_cast<int32_t>(r[A2]) < 2) {
            r[A6] = load_wrestler_at_slot(c, gsp_add(c, r[A2] * 32, display.roster, 0));
            r[A1] = rd_word(c, r[A6] + eq::plyr::OUTSIDE_ALONE);
            if (r[A1]) {
                native::hit(alone);
                r[A0] = rd_word(c, display.rolling);
                set_result_flags(c, r[A0]);
                r[A0] = gsp_sll(c, r[A0], 31);
                if (!r[A0]) {
                    const auto flags = rd_word(c, r[A8] + D::OFLAGS);
                    r[A1] = flags ^ D::M_NODISP;
                    set_result_flags(c, r[A1]);
                    c->n = static_cast<uint8_t>(flags >> 31);
                    store_field(c, r[A8] + D::OFLAGS, 0, r[A1]);
                }
                return true;
            }
        }
        r[A1] = load_field(c, display.screen, 1);
        hide = gsp_sub(c, r[A1], display.match, 0) != 0;
    }
    native::hit(hide ? hidden : visible);
    r[A1] = rd_word(c, r[A8] + D::OFLAGS);
    set_result_flags(c, r[A1]);
    if (hide) r[A1] |= D::M_NODISP;
    else r[A1] &= 0xffffu & ~D::M_NODISP;
    c->z = r[A1] == 0;
    store_field(c, r[A8] + D::OFLAGS, 0, r[A1]);
    return true;
}

void bind_meter_display(const Symbols &s)
{
    bind_object_lists(s);
    bind_process_lists(s);
    display = {s("meter_data"), s("life_data"), s("process_ptrs"), s("instant_combos_on"),
               s("COMBO_FLASH_FLAG"), s("FLASH_COMBO"), s("SUPER_P"), s("WHICH_SIZE_BAR"),
               s("royal_rumble"), s("lname"), s("index1"), s("index2"), s("shortname_tbl"),
               s("LIFEBAR::name_tbl"), s("WHICH_SCREEN"), s("DUMRETS"), s("ROLLING_COUNT")};
}

bool register_meter_display(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_meter_display(s);
    const auto entry = s("rewire_meter"), life = s("inc_life"), sprite = s("update_meter");
    if (!error.empty()) return false;
    if (!register_native(entry, 1, [](gsp_t *c){ return rewire_meter(c) ? returns(c) : 1; }, "rewire_meter") ||
        !register_native(life, 1, [](gsp_t *c){ advance_displayed_life(c); return returns(c); }, "inc_life") ||
        !register_native(sprite, 1, [](gsp_t *c){ update_health_sprite(c); return returns(c); }, "update_meter")) {
        error = "cannot register meter display";
        return false;
    }
    return true;
}
}
