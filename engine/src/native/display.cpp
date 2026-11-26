// DISPLAY and its remaining frame operations. The DMA queue and interrupt live in game/display.cpp.
#include "native/native.h"
#include "game/display.h"

#include <string>
#include <utility>

namespace wwf::native {

namespace {

enum Reg { A0 = 0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11, A12, A13, A14 };
constexpr int B0 = 16, B2 = 18, B4 = 20, B5 = 21, B11 = 27, B12 = 28, B13 = 29, B14 = 30;

constexpr uint32_t INTENB1 = 0xC0000111u;
constexpr uint32_t OFLAGS = 0xE0;

inline uint32_t movx(uint32_t d, uint32_t s) { return (d & 0xFFFF0000u) | (s & 0xFFFFu); }

}  // namespace

namespace {
video::Screen *the_screen = nullptr;
}
void set_screen(video::Screen *s) { the_screen = s; }
video::Screen *screen() { return the_screen; }

namespace {
InputWordFn input_fn = nullptr;
void *input_user = nullptr;
}
void set_input_words(InputWordFn fn, void *user)
{
    input_fn = fn;
    input_user = user;
}
uint32_t in_word(gsp_t *c, int which, uint32_t board_addr)
{
    if (!input_fn || c->fs[0] != 16) return mov_ld(c, board_addr, 0);
    const uint32_t w = input_fn(input_user, which, board_addr);
    return mov(c, c->fe[0] ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w))) : (w & 0xFFFFu));
}

namespace {

// DISPLAY still calls these two whole C++ routines at the original call depth.
bool dma_objlst2d(gsp_t *c, Blocks &) {
    if (!game::queue_display_list(c, false)) return false;
    leaf_rets(c);
    return true;
}
bool dma_background(gsp_t *c, Blocks &) {
    if (!game::queue_display_list(c, true)) return false;
    leaf_rets(c);
    return true;
}

// DISPLAY: the page and DMA window, the world's top-left, the screen window (+ TOP_LEFT / BOT_RIGHT), the background
// and object lists onto the DMA queue, WHICH_SCREEN's routine (`call a0`: the original's or native), the manual DMA
// queue (QDMAN) copied to the end of the queue, and - not halted - vel_add (every object's velocities into its
// position). Native continuations at the returns of its calls.
namespace disp {
constexpr uint32_t DISPLAY = 0xFF801210u, AFTER_BG = 0xFF801750u, AFTER_OBJ = 0xFF8017D0u, DOFF = 0xFF801810u,
                   NOMAN = 0xFF801A30u, NOVEL = 0xFF801AC0u, VEL_ADD = 0xFF801CA0u, VEL_LP = 0xFF801C00u;
constexpr uint32_t DISPLAYON = 0x0105C140u, SPECIAL_SCREEN = 0x01164380u, DPAGE = 0x010001D0u,
                   PAGE_ADDR = 0x010000D0u, DMAQ_TOP = 0x0104AF70u, DMACTRL = 0x01A00010u, DMAREGS = 0x01A000C0u,
                   WORLDTLX = 0x01000130u, SCRNLR = 0x010001B0u, SCRNTL = 0x01000190u, TOP_LEFT = 0x01164110u,
                   BOT_RIGHT = 0x01164130u, BAKLST = 0x010000A0u, OBJLST = 0x01000060u, PRESENT_POS = 0x010000C0u,
                   WHICH_SCREEN = 0x011640F0u, DMAQCUR = 0x01000210u, DMAQ_END = 0x0105B5F0u, HALT = 0x010F27F0u;
constexpr uint32_t PAGE1 = 0x01000038u, WIN1 = 0x01FD0100u, PAGE0 = 0x00000038u, WIN0 = 0x00FD0000u, OXVEL = 0x20;
constexpr int B3 = 19, B6 = 22;
Probe p_d("DISPLAY"), p_d_off("DISPLAY: display off"), p_d_special("DISPLAY: special screen (page 1)"),
    p_d_page1("DISPLAY: page 1"), p_d_man("DISPLAY: manual DMA queue copied"), p_d_man_start("DISPLAY: manual DMA: trap 1"),
    p_d_halt("DISPLAY: halted: no velocities");
Probe p_va("vel_add: an object");
enum class At { Start, AfterBg, AfterObj, Doff, Noman };
}  // namespace disp

// vel_add: a0 = object list: X/Y/Z += their velocities. Also from #lp (the time slice ended inside the loop).
bool vel_add_at(gsp_t *c, Blocks &blk, bool at_lp)
{
    using namespace disp;
    if (at_lp) goto lp;
    for (;;) {
        LEAF_BLK(VEL_ADD, 2);
        c->r[A0] = mov_ld(c, c->r[A0], 1);
        if (c->z) break;
    lp:
        hit(p_va);
        LEAF_BLK(VEL_LP, 9);                                        // #lp
        c->r[A1] = mov(c, c->r[A0]);
        c->r[A1] = gsp_add(c, c->r[A1], OXVEL, 0);
        for (int r : {A7, A6, A5, A4, A3, A2}) {                    // mmfm a1,a2,a3,a4,a5,a6,a7
            c->r[r] = gsp_rd(c, c->r[A1], 32);
            c->r[A1] += 32;
        }
        c->r[A2] = gsp_add(c, c->r[A2], c->r[A5], 0);
        c->r[A1] -= c->fs[1];
        gsp_st(c, c->r[A1], 1, c->r[A2]);
        c->r[A3] = gsp_add(c, c->r[A3], c->r[A6], 0);
        c->r[A1] -= c->fs[1];
        gsp_st(c, c->r[A1], 1, c->r[A3]);
        c->r[A4] = gsp_add(c, c->r[A4], c->r[A7], 0);
        c->r[A1] -= c->fs[1];
        gsp_st(c, c->r[A1], 1, c->r[A4]);
    }
    LEAF_BLK(0xFF801CC0u, 1);
    leaf_rets(c);
    return true;
}
bool vel_add(gsp_t *c, Blocks &blk) { return vel_add_at(c, blk, false); }
bool vel_add_lp(gsp_t *c, Blocks &blk) { return vel_add_at(c, blk, true); }

bool display_at(gsp_t *c, Blocks &blk, disp::At at)
{
    using namespace disp;
    switch (at) {
    case At::Start: break;
    case At::AfterBg: goto after_bg;
    case At::AfterObj: goto after_obj;
    case At::Doff: goto doff;
    case At::Noman: goto noman;
    }
    hit(p_d);
    LEAF_BLK(DISPLAY, 2);
    c->r[A0] = mov_ld(c, DISPLAYON, 0);
    if (c->z) {
        hit(p_d_off);
        goto novel;
    }
    LEAF_BLK(0xFF801260u, 5);
    c->r[B11] = mov(c, DMACTRL);
    c->r[B2] = mov(c, PAGE1);
    c->r[B3] = mov(c, WIN1);
    c->r[A1] = mov_ld(c, SPECIAL_SCREEN, 0);
    if (!c->z) {
        hit(p_d_special);
    } else {
        LEAF_BLK(0xFF801330u, 4);
        c->r[B2] = mov(c, PAGE0);
        c->r[B3] = mov(c, WIN0);
        c->r[A1] = mov_ld(c, DPAGE, 0);
        if (c->z) {
            hit(p_d_page1);
            LEAF_BLK(0xFF8013C0u, 2);
            c->r[B2] = mov(c, PAGE1);
            c->r[B3] = mov(c, WIN1);
        }
    }
    LEAF_BLK(0xFF801420u, 29);                                      // #p1
    gsp_st(c, PAGE_ADDR, 1, c->r[B2]);
    c->r[A4] = mov(c, DMAQ_TOP);
    c->r[B13] = 0;
    c->z = 1;
    gsp_st(c, c->r[B11], 0, c->r[B13]);                             // kill DMA
    gsp_st(c, c->r[B11], 0, c->r[B13]);
    c->r[B12] = mov(c, DMAREGS);
    c->r[B13] = gsp_sub(c, c->r[B13], 1, 0);
    c->r[B14] = mov(c, c->r[A4]);
    c->r[B0] = 0x20;                                                // movk BIT5 (DMAWIN bottom:top)
    gsp_st(c, c->r[B12] + 0x30, 0, c->r[B0]);
    gsp_st(c, c->r[B12], 1, c->r[B3]);
    c->r[B0] = mov(c, WORLDTLX);
    c->r[B3] = mov_ld(c, c->r[B0], 1);
    c->r[B0] += c->fs[1];
    c->r[B4] = mov_ld(c, c->r[B0], 1);
    c->r[B0] += c->fs[1];
    c->r[B3] = gsp_srl(c, c->r[B3], 16);
    c->r[B4] = movx(c->r[B4], c->r[B3]);
    gsp_st(c, c->r[B0], 1, c->r[B4]);
    c->r[B5] = mov(c, OFLAGS);
    c->r[B6] = mov(c, c->r[B4]);
    c->r[B6] = gsp_add(c, c->r[B6], 200, 0);
    c->r[B6] = gsp_sll(c, c->r[B6], 16);
    c->r[A13] = mov_ld(c, SCRNLR, 1);
    c->r[A14] = mov_ld(c, SCRNTL, 1);
    c->r[A0] = mov_ld(c, TOP_LEFT, 1);
    c->r[A14] = gsp_addxy(c, c->r[A14], c->r[A0]);
    c->r[A0] = mov_ld(c, BOT_RIGHT, 1);
    c->r[A13] = gsp_addxy(c, c->r[A13], c->r[A0]);
    c->r[A0] = mov(c, BAKLST);
    if (!call_leaf(c, AFTER_BG, dma_background)) return false;
after_bg:
    LEAF_BLK(AFTER_BG, 3);
    gsp_st(c, PRESENT_POS, 0, c->r[B13]);
    c->r[A0] = mov(c, OBJLST);
    if (!call_leaf(c, AFTER_OBJ, dma_objlst2d)) return false;
after_obj:
    LEAF_BLK(AFTER_OBJ, 2);
    c->r[A0] = mov_ld(c, WHICH_SCREEN, 1);
    call_original(c, c->r[A0], DOFF);                               // call a0 -> #doff
    return false;
doff:
    LEAF_BLK(DOFF, 4);                                              // #doff: the manual DMA queue
    c->r[A2] = mov_ld(c, DMAQCUR, 1);
    c->r[A1] = mov(c, DMAQ_END);
    gsp_sub(c, c->r[A2], c->r[A1], 0);
    if (c->c) {                                                     // jrhs #noman: not empty
        hit(p_d_man);
        LEAF_BLK(0xFF801890u, 2);
        gsp_st(c, DMAQCUR, 1, c->r[A1]);
        c->r[A5] = mov(c, c->r[B2]);
        do {
            LEAF_BLK(0xFF8018D0u, 11);                              // #lp: copy to the end of the queue
            for (int k = 0; k < 6; k++) {
                c->r[A1] -= c->fs[1];
                uint32_t t = gsp_ld(c, c->r[A1], 1);
                if (k == 3) {                                       // move -*a1,a0,L / addxy a5,a0 (+page y)
                    c->r[A0] = mov(c, t);
                    c->r[A0] = gsp_addxy(c, c->r[A0], c->r[A5]);
                    t = c->r[A0];
                }
                c->r[A4] -= c->fs[1];
                gsp_st(c, c->r[A4], 1, t);
            }
            c->r[B13] = gsp_add(c, c->r[B13], 1, 0);
            gsp_sub(c, c->r[A1], c->r[A2], 0);
        } while (!c->c && !c->z);                                   // jrhi #lp
        LEAF_BLK(0xFF801980u, 2);
        c->r[B0] = mov_ld(c, c->r[B11], 0);
        if (!c->n) {
            LEAF_BLK(0xFF8019A0u, 2);
            c->r[B13] = mov(c, c->r[B13]);
            if (!c->n) {
                hit(p_d_man_start);
                LEAF_BLK(0xFF8019C0u, 5);
                c->fs[0] = 1;                                       // setf 1,0,0
                c->fe[0] = 0;
                c->r[A1] = 1;                                       // movk
                gsp_st(c, INTENB1, 0, c->r[A1]);
                c->fs[0] = 16;                                      // setf 16,1,0
                c->fe[0] = 1;
                if (!game::start_dma_interrupt(c, NOMAN)) return false;
            }
        }
    }
noman:
    LEAF_BLK(NOMAN, 2);                                             // #noman
    c->r[A0] = mov_ld(c, HALT, 0);
    if (!c->z) {
        hit(p_d_halt);
        goto novel;
    }
    LEAF_BLK(0xFF801A70u, 2);
    c->r[A0] = mov(c, OBJLST);
    if (!call_leaf(c, NOVEL, vel_add)) return false;
novel:
    LEAF_BLK(NOVEL, 1);                                             // #novel / #x
    leaf_rets(c);
    return true;
}

template <disp::At A>
bool display_entry(gsp_t *c, Blocks &blk)
{
    return display_at(c, blk, A);
}

}  // namespace

// UTIL.ASM dpageflip_off: page flipping and erasing off (dpageflip 0, dpage -1) and page 0 shown - on the engine's
// screen, and in the display start register the game's code still reads back.
Probe p_dpf_off("dpageflip_off: page 0 shown");
bool dpageflip_off(gsp_t *c, Blocks &blk)
{
    LEAF_BLK(0xFF810290u, 7);
    hit(p_dpf_off);
    c->r[A0] = 0;                                                   // clr
    c->z = 1;
    gsp_st(c, 0x0105C240u, 0, c->r[A0]);                            // dpageflip
    c->r[A0] = ~c->r[A0];                                           // not
    c->z = c->r[A0] == 0;
    gsp_st(c, 0x010001D0u, 0, c->r[A0]);                            // dpage
    c->r[A0] = mov(c, 0xFFFFFFFCu);                                 // movi -4: page 0
    gsp_st(c, 0xC0000090u, 0, c->r[A0]);                            // DPYSTRT
    if (video::Screen *scr = screen()) scr->show(static_cast<uint16_t>(c->r[A0]));
    leaf_rets(c);
    return true;
}

bool register_display(const SymbolLookup &sym, std::string &error)
{
    const std::pair<const char *, uint32_t> vars[] = {
        {"DISPLAYON", disp::DISPLAYON}, {"special_screen", disp::SPECIAL_SCREEN}, {"dpage", disp::DPAGE},
        {"page_addr", disp::PAGE_ADDR}, {"WORLDTLX", disp::WORLDTLX}, {"SCRNLR", disp::SCRNLR},
        {"SCRNTL", disp::SCRNTL}, {"TOP_LEFT", disp::TOP_LEFT}, {"BOT_RIGHT", disp::BOT_RIGHT},
        {"BAKLST", disp::BAKLST}, {"OBJLST", disp::OBJLST}, {"present_pos", disp::PRESENT_POS},
        {"WHICH_SCREEN", disp::WHICH_SCREEN}, {"DMAQCUR", disp::DMAQCUR}, {"HALT", disp::HALT},
        {"DISPLAY", disp::DISPLAY}, {"vel_add", disp::VEL_ADD}};
    for (const auto &[name, addr] : vars)
        if (sym(name) != addr) {
            error = std::string("DISPLAY: ") + name + " is not where display.cpp expects it";
            return false;
        }
    if (!game::register_display_dma(sym, error)) return false;
    if (!register_leaves(sym, error, {{"dpageflip_off", 0xFF810290u, leaf_entry<dpageflip_off>}}))
        return false;
    if (!register_leaves(sym, error, {{"DISPLAY", disp::DISPLAY, leaf_entry<display_entry<disp::At::Start>>},
                                      {"vel_add", disp::VEL_ADD, leaf_entry<vel_add>}}))
        return false;
    if (!gsp_native_register(disp::AFTER_BG, 1, leaf_entry<display_entry<disp::At::AfterBg>>, "DISPLAY@after dma_background") ||
        !gsp_native_register(disp::AFTER_OBJ, 1, leaf_entry<display_entry<disp::At::AfterObj>>, "DISPLAY@after dma_objlst2d") ||
        !gsp_native_register(disp::DOFF, 1, leaf_entry<display_entry<disp::At::Doff>>, "DISPLAY@#doff (after WHICH_SCREEN)") ||
        !gsp_native_register(disp::NOMAN, 1, leaf_entry<display_entry<disp::At::Noman>>, "DISPLAY@#noman (after trap 1)") ||
        !gsp_native_register(disp::VEL_LP, 1, leaf_entry<vel_add_lp>, "vel_add@#lp")) {
        error = "cannot register DISPLAY or velocity entry";
        return false;
    }
    return true;
}

}  // namespace wwf::native
