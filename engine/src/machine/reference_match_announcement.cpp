// LIFEBAR.ASM builds the match introduction, slides it across the screen and starts the round.
#include "game/button_wait.h"
#include "game/sound_effects.h"
#include "game/sound_port.h"
#include "game/match_title.h"
#include "game/decimal.h"
#include "game/ladder_match.h"
#include "game/mproc.h"
#include "game/objects.h"
#include "xlat/eq.h"
#include <algorithm>
#include "game/native_entries.h"

namespace wwf::game {
bool create_title_sprite(gsp_t *c);

namespace {
namespace D = eq::display;
namespace G = eq::game;
constexpr auto text_id = G::CLSNEUT | G::TYPTEXT | G::SUBTXT;
constexpr auto caption_id = G::CLSNEUT | G::TYPTEXT | G::SUBMES1;
// The title and digit pointers and layout measurements survive in the original process context.
enum { label = B0+3, ones, tens, hundreds, width, x };
struct {
    uint32_t entry, status, halt, count, objects, foreground, time, start_time;
    uint32_t plate, name_plate, plate_palette, match_word, font, digits, captions, caption_palette;
    uint32_t blink, rounds, bell, options, enter_wake, exit_wake, wait_return, sleep, die;
    uint32_t caption_return, kill_return;
} match;
native::Probe attract("announce_match: attract mode"), championship("announce_match: championship caption"),
              two_digits("announce_match: tens"), three_digits("announce_match: hundreds"),
              eight("announce_match: skip rounds"), sliding("announce_match: scroll group");

bool sprite(gsp_t *c, unsigned px, unsigned py, uint32_t image, uint32_t palette, uint32_t depth)
{
    auto &r = c->r;
    r[A0] = px << 16; r[A1] = py << 16;
    r[A2] = image; r[B0] = palette; r[A3] = depth;
    return call_cpp<create_title_sprite>(c);
}

bool make_number(gsp_t *c)
{
    auto &r = c->r;
    r[label] = r[A8];
    r[ones] = r[tens] = r[hundreds] = 0;
    const auto packed = pack_decimal(std::min(rd_word(c,match.count),999u));
    c->c = 0;
    set_result_flags(c, r[A0] = packed);
    r[A9] = r[A10] = packed;
    auto digit = [&](uint32_t index) {
        return sprite(c,0x252,0x43,rd_long(c,match.digits + 32*index),match.font,0x1802);
    };
    if (!digit(packed & 15)) return false;
    r[ones] = r[A8];
    // LIFEBAR stops at the first absent decimal place, even for match 100.
    r[A9] = ((packed >> 4) & 15) * 32;
    if (r[A9]) {
        native::hit(two_digits);
        r[A9] += match.digits;
        if (!digit((packed >> 4) & 15)) return false;
        r[tens] = r[A8];
        r[A10] = ((packed >> 8) & 15) * 32;
        if (r[A10]) {
            native::hit(three_digits);
            r[A10] += match.digits;
            if (!digit((packed >> 8) & 15)) return false;
            r[hundreds] = r[A8];
        }
    }
    auto size = [&](uint32_t obj) { return rd_word(c,obj + D::OSIZEX); };
    const auto total = size(r[label]) + 5 + size(r[ones]) +
                       (r[tens] ? size(r[tens]) : 3) + (r[hundreds] ? size(r[hundreds]) : 0);
    r[x] = 0x252 - (total >> 1);
    wr_word(c,r[label] + D::OXPOS,r[x]);
    r[x] += r[tens] ? 5 : 8;
    auto place = [&](int reg, int previous) {
        r[width] = size(r[previous]);
        r[x] += r[width];
        wr_word(c,r[reg] + D::OXPOS,r[x]);
    };
    if (r[hundreds]) place(hundreds,label); else r[hundreds] = r[label];
    if (r[tens]) place(tens,hundreds); else r[tens] = r[label];
    place(ones,tens);
    return true;
}

bool make_caption(gsp_t *c)
{
    auto &r = c->r;
    r[A0] = 0x253u << 16; r[A1] = 0x68u << 16;
    bool final;
    { Frame query(c); final = final_ladder_match(c); }
    if (final) native::hit(championship);
    r[A2] = rd_long(c,match.captions + (final ? 32 : 0));
    r[B0] = match.caption_palette; r[A3] = 0x1801; r[A4] = eq::sys::DMAWNZ | D::M_SCRNREL;
    r[A5] = caption_id;
    set_result_flags(c,r[A5]);
    r[A6] = r[A7] = 0; c->z = 1;
    gsp_push(c,match.caption_return);
    if (!begin_palette_object(c)) return false;
    gsp_pop(c);
    r[A14] = match.foreground;
    r[A0] = text_id;
    r[A2] = caption_id;
    while ((r[A14] = gsp_ld(c,r[A14],1)) != 0) {
        r[A1] = rd_word(c,r[A14] + D::OID);
        if (gsp_sub(c,r[A1],caption_id,0) && gsp_sub(c,r[A1],text_id,0)) continue;
        wr_long(c,r[A11],r[A14]); r[A11] += c->fs[1];
    }
    set_result_flags(c,r[A14]);
    return true;
}

int start_slide(gsp_t *c, bool entering)
{
    c->r[A0] = 0xb6;
    if (!call_cpp<play_sound_effect>(c)) return 1;
    c->r[A10] = entering ? 32 : 22;
    set_result_flags(c,c->r[A10]);
    return sleep(c,match.sleep,1,entering ? match.enter_wake : match.exit_wake);
}

int introduce(gsp_t *c)
{
    auto &r = c->r;
    if (!call_sound_word(c, eq::sound::CROWD_CHEER_0)) return 1;
    wr_long(c,r[A13]+eq::mproc::PDATA,0);
    r[A0] = rd_word(c,match.status);
    set_result_flags(c,r[A0]);
    if (!r[A0]) {
        native::hit(attract);
        wr_word(c,match.halt,0);
        return die(c,match.die);
    }
    for (unsigned i=0; i<39; ++i) wr_long(c,match.objects+i*c->fs[1],0);
    r[A11] = match.objects;
    if (!sprite(c,0x252,0x3e,match.plate,match.plate_palette,0x1800) ||
        !sprite(c,0x252,0x3e,match.name_plate,match.plate_palette,0x1800) ||
        !sprite(c,574,0x4f,match.match_word,match.font,0x1801) ||
        !make_number(c) || !make_caption(c)) return 1;
    if (!create(c,G::CYCPID,match.blink)) return 1;
    wr_long(c,r[A13]+eq::mproc::PDATA,r[A0]);
    return start_slide(c,true);
}

int scroll(gsp_t *c, bool entering)
{
    auto &r = c->r;
    native::hit(sliding);
    r[A11] = match.objects;
    const auto first = rd_long(c,r[A11]);
    r[A1] = rd_long(c,first + D::OXVAL);
    const auto target = (entering ? 200u : 0xfeb0u) << 16;
    r[A0] = gsp_sra(c,gsp_sub(c,target,r[A1],0),3);
    for (;;) {
        r[A8] = gsp_ld(c,r[A11],1);
        set_result_flags(c,r[A8]);
        r[A11] += c->fs[1];
        if (!r[A8]) break;
        const auto pos = r[A8] + D::OXVAL;
        r[A2] = gsp_add(c,rd_long(c,pos),r[A0],0);
        wr_long(c,pos,r[A2]);
    }
    if (--r[A10]) return sleep(c,match.sleep,1,entering ? match.enter_wake : match.exit_wake);
    if (entering) {
        bool skip;
        { Frame query(c); skip = eight_on_one(c); }
        if (skip) native::hit(eight);
        else if (!create(c,G::ANNC_PID,match.rounds)) return 1;
        if (!create(c,G::SOUND_PID,match.bell)) return 1;
        if (!call_cpp<remove_including_protected>(c,{{A0,G::PU_CHECK_PID}}) ||
            !create(c,0,match.options)) return 1;
        return start_attract_button_wait(c, match.wait_return, 80);
    }
    r[A0] = gsp_ld(c,r[A13]+eq::mproc::PDATA,1);
    gsp_push(c,match.kill_return);
    if (!remove_process(c)) return 1;
    gsp_pop(c);
    wr_word(c,match.halt,0);
    { Frame remove(c); delete_objects_by_id(c,text_id); }
    { Frame remove(c); delete_objects_by_id(c,caption_id); }
    r[A14] = gsp_ld(c,match.time,1);
    set_result_flags(c,r[A14]);
    wr_long(c,match.start_time,r[A14]);
    return die(c,match.die);
}
}

bool resume_match_button_wait(gsp_t *c, uint32_t parent)
{
    if (parent != match.wait_return || !find_native(match.entry)) return false;
    start_slide(c,false);
    return true;
}

bool register_match_announcement(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym,error};
    bind_sound_effects(s);
    bind_ladder_match(s);
    bind_process_lists(s);
    match = {s("announce_match"),s("PSTATUS"),s("HALT"),s("match_cnt"),s("ram_lst"),s("OBJLST"),s("PCNT"),s("round_start_time"),
             s("MTCHPLT"),s("MNMEPLT"),s("MPLTPRPP"),s("MATCH"),s("WGFS_W_P"),s("__blk375#f_t"),s("WHICH_MATCH"),s("WSF_W_P"),
             s("blink_font"),s("DO_ROUNDS"),s("ring_bell"),s("show_options"),
             s("LIFEBAR::__blk375.onscr_loop.wake"),s("LIFEBAR::__blk375.offscr_loop.wake"),s("LIFEBAR::__blk375#skip_do_rounds.after_wait_on_butn"),
             s("PRCSLP"),s("SUCIDE"),s("LIFEBAR::__blk375#a3set.after_beginobjp"),s("LIFEBAR::__blk375#offscr_loop.after_kill")};
    if (!error.empty()) return false;
    if (!register_native_entry(match.entry, introduce,"announce_match") ||
        !register_native_entry(match.enter_wake, [](gsp_t *c){return scroll(c,true);},"announce_match: slide in") ||
        !register_native_entry(match.exit_wake, [](gsp_t *c){return scroll(c,false);},"announce_match: slide out")) {
        error = "cannot register match announcement";
        return false;
    }
    return true;
}
}
