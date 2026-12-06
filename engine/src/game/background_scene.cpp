// BAKGND.ASM selects the visible modules and inserts their map blocks as the camera scrolls.
#include "game/background.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace B = eq::bakgnd_asm;
struct { uint32_t world, top, bottom, list, modules, bits; } arena;
native::Probe update("BGND_UD1"), in_view("bgnd_scanmod: a module in the window"),
    outside("bgnd_scanmod: a module out of the window"), left("bgnd_addmod: a block left of the window's left (slow check)"),
    quick("bgnd_addmod: a block (quick scan)"), present("bgnd_addmod: already on the list"),
    append("bgnd_addmod: a block in the window: add"), full("bgnd_addmod: no free object"),
    end("bgnd_addmod: right of the window: done");

uint32_t image_header(gsp_t *c)
{
    return c->r[A5] + (rd_word(c,c->r[A7]+B::MAP_HDR) & 0xfffu)*80;
}

bool add_module(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A0,A6,A7}) push_word(c,r[reg]);
    r[A0] = gsp_sub(c,gsp_sext((r[A0]&0xffff0000u)|(r[A3]&0xffffu),c->fs[0]),B::WIDEST_BLOCK,0);
    if (!call_cpp<first_background_block>(c)) return false;
    if (r[A0] != 0) {
        r[A6] = B::BLOCK_SIZE;
        // MOVB reads the visibility bit at bit 7 of its addressed byte. Adjacent blocks advance one bit.
        r[A8] = r[A7] + (r[A0]-r[A1])/B::BLOCK_SIZE - 8;
        r[A0] -= r[A6];
        r[A7] = r[A0];
        bool quick_scan = false;
        for (;;) {
            ++r[A8];
            r[A7] += r[A6];
            gsp_sub(c,r[A7],r[A2],0);
            if (static_cast<int32_t>(r[A7]) >= static_cast<int32_t>(r[A2])) break;
            r[A0] = gsp_sext(read_raw(c,r[A8],8),8);
            if (int32_t(r[A0])<0) { native::hit(present); continue; }
            if (!quick_scan) {
                r[A1] = rd_word(c,r[A7]+B::MAP_X);
                const auto first = gsp_subxy(c,r[A1],r[A3]);
                quick_scan = !(first & 0x8000u);
                if (!quick_scan) {
                    native::hit(left);
                    r[A14] = image_header(c);
                    r[A0] = rd_word(c,r[A14]+B::MAP_W);
                    r[A1] += r[A0];
                    const auto leftmost = gsp_subxy(c,r[A1],r[A3]);
                    if (leftmost & 0x8000u) continue;
                }
            }
            if (quick_scan) native::hit(quick);
            r[A1] = rd_word(c,r[A7]+B::MAP_Y)<<16;
            const auto top = gsp_subxy(c,r[A1],r[A4]);
            if (!(top & 0x80000000u)) continue;
            if (quick_scan) r[A14] = image_header(c);
            r[A0] = rd_word(c,r[A14]+B::MAP_H)<<16;
            r[A1] += r[A0];
            const auto bottom = gsp_subxy(c,r[A1],r[A3]);
            if (bottom & 0x80000000u) continue;
            if (quick_scan) {
                r[A1] = rd_word(c,r[A7]+B::MAP_X);
                const auto edge = gsp_subxy(c,r[A1],r[A4]);
                if (!(edge & 0x8000u)) { native::hit(end); break; }
            }
            native::hit(append);
            bool no_slot = false;
            if (!call_cpp<add_background_block_full>(c, {}, 1, &no_slot)) return false;
            if (no_slot) { native::hit(full); break; }
        }
    }
    for (int reg : {A7,A6,A0}) r[reg] = pop_word(c);
    return true;
}

bool scan_modules(gsp_t *c)
{
    auto &r = c->r;
    r[A6] = r[A7];
    for (;;) {
        r[A7] = r[A6];
        r[A8] = load_field(c,r[A0],1);
        r[A0] += c->fs[1];
        set_result_flags(c,r[A8]);
        if (!r[A8]) return true;
        r[A9] = load_field(c,r[A0],1);
        r[A0] += c->fs[1];
        r[A11] = gsp_addxy(c,load_field(c,r[A8],1),r[A9]);
        r[A8] += c->fs[1];
        r[A2] = rd_word(c,r[A8]);
        r[A8] += c->fs[0];
        r[A6] += r[A2];
        const auto view = gsp_subxy(c,r[A11],r[A3]);
        if ((view & 0x8000u) || (view & 0x80000000u)) { native::hit(outside); continue; }
        const auto window = gsp_subxy(c,r[A4],r[A9]);
        if ((window & 0x8000u) || (window & 0x80000000u)) { native::hit(outside); continue; }
        native::hit(in_view);
        r[A1] = load_field(c,r[A8],1);
        r[A2] = r[A1]+r[A2]*B::BLOCK_SIZE;
        r[A8] += c->fs[1];
        r[A5] = load_field(c,r[A8],1); r[A8] += c->fs[1];
        r[A10] = load_field(c,r[A8],1); r[A8] += c->fs[1];
        r[A3] = gsp_subxy(c,r[A3],r[A9]);
        r[A4] = gsp_subxy(c,r[A4],r[A9]);
        if (!call_cpp<add_module>(c)) return false;
        r[A3] = gsp_addxy(c,r[A3],r[A9]);
        r[A4] = gsp_addxy(c,r[A4],r[A9]);
    }
}

template<bool (*Routine)(gsp_t *)> int scene_entry(gsp_t *c) { return Routine(c) ? returns(c) : 1; }
}

bool update_main_background(gsp_t *c)
{
    native::hit(update);
    auto &r = c->r;
    for (int reg=A2;reg<=A11;++reg) push_word(c,r[reg]);
    const auto world = load_field(c,arena.world,1);
    r[A0] = B::DISP_PAD;
    r[A3] = gsp_subxy(c,gsp_addxy(c,world,load_field(c,arena.top,1)),r[A0]);
    r[A4] = gsp_addxy(c,gsp_addxy(c,world,load_field(c,arena.bottom,1)),r[A0]);
    r[A8] = arena.list;
    if (!call_cpp<discard_background_blocks>(c)) return false;
    r[A0] = load_field(c,arena.modules,1); r[A7] = arena.bits;
    if (!call_cpp<scan_modules>(c)) return false;
    for (int reg=A11;reg>=A2;--reg) r[reg] = pop_word(c);
    return true;
}

void bind_background_scene(const Symbols &s)
{
    bind_background_blocks(s);
    arena = {s("WORLDTL"),s("SCRNTL"),s("SCRNLR"),s("BAKLST"),s("BAKMODS"),s("BAKBITS")};
}

bool register_background_scene(const SymbolLookup &sym,std::string &error)
{
    const Symbols s{sym,error};
    bind_background_scene(s);
    const auto main=s("BGND_UD1"), scan=s("bgnd_scanmod"), add=s("bgnd_addmod");
    if (!error.empty()) return false;
    if (!register_native_entry(main,scene_entry<update_main_background>,"BGND_UD1") ||
        !register_native_entry(scan,scene_entry<scan_modules>,"bgnd_scanmod") ||
        !register_native_entry(add,scene_entry<add_module>,"bgnd_addmod")) {
        error="cannot register background module scan";
        return false;
    }
    return true;
}
}
