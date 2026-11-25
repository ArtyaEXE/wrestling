// PROGRESS.ASM: the pre-match title and play-mode prompts.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
struct {
    uint32_t objects, palette, sleep, top_plate, white_plate, yellow_text, white_text;
} prompt;
constexpr uint32_t palette_returns[] = {0xff9b4990u, 0xff9b4a80u, 0xff9b4b70u, 0xff9b4c60u};
constexpr uint32_t kBright = 0xff9b4dd0u, kDim = 0xff9b4eb0u, kFlashed = 0xff9b4f90u, kAfterFlashReturn = 0xff9b4fe0u;
native::Probe highlighted("hilight: choice"), blink("flash_it: a flash");

uint32_t next_object(gsp_t *c)
{
    const auto object = native::mov_ld(c, c->r[A10], 1);
    c->r[A10] += c->fs[1];
    return object;
}

template<unsigned Index>
int choose_palette(gsp_t *c)
{
    const bool selected = (c->r[A9] == 0) == (Index < 2);
    const auto palette = (Index & 1) ? (selected ? prompt.yellow_text : prompt.white_text)
                                     : (selected ? prompt.top_plate : prompt.white_plate);
    c->r[A0] = native::mov(c, palette);
    return native::call_original(c, prompt.palette, palette_returns[Index]);
}

template<unsigned Index>
int apply_palette(gsp_t *c)
{
    c->r[A11] = next_object(c);
    gsp_st(c, c->r[A11] + eq::display::OPAL, 0, c->r[A0]);
    if constexpr (Index < 3) {
        return choose_palette<Index + 1>(c);
    } else {
        native::pop_regs(c, {A11, A10, A9, A0});
        return returns(c);
    }
}

int highlight(gsp_t *c)
{
    native::hit(highlighted);
    auto &r = c->r;
    native::push_regs(c, {A0, A9, A10, A11});
    r[A10] = prompt.objects;
    for (unsigned slot = 0; slot < 8; ++slot) {
        r[A11] = next_object(c);
        const auto control = rd_word(c, r[A11] + eq::display::OCTRL);
        const bool middle = slot >= 2 && slot < 6;
        r[A14] = middle == (r[A9] != 0) ? control | 2u : control & ~2u;
        gsp_st(c, r[A11] + eq::display::OCTRL, 0, r[A14]);
    }
    return choose_palette<0>(c);
}

template<bool Bright>
int flash_phase(gsp_t *c)
{
    if constexpr (Bright) native::hit(blink);
    const auto address = c->r[A8] + eq::display::OCTRL;
    const auto control = native::mov_ld(c, address, 0);
    c->r[A9] = Bright ? (control | 8u) & ~2u : (control & ~8u) | 2u;
    c->z = c->r[A9] == 0;
    gsp_st(c, address, 0, c->r[A9]);
    return sleep(c, prompt.sleep, 3, Bright ? kDim : kFlashed);
}

int start_flash(gsp_t *c)
{
    auto &r = c->r;
    r[A10] = gsp_add(c, prompt.objects, (r[A9] ? 10u : 8u) * 32, 0);
    r[A12] -= c->fs[1];
    gsp_st(c, r[A12], 1, r[A9]);
    r[A8] = gsp_ld(c, r[A10], 1);
    r[A9] = 0x1f1f;
    gsp_st(c, r[A8] + eq::display::OCONST, 0, r[A9]);
    r[A11] = 3;
    return flash_phase<true>(c);
}

int finish_flash(gsp_t *c)
{
    if (--c->r[A11]) return flash_phase<true>(c);
    c->r[A9] = native::mov_ld(c, c->r[A12], 1);
    c->r[A12] += c->fs[1];
    c->pc = rd_long(c, c->r[A12]);
    c->r[A12] += 32;
    c->r[A7] = kAfterFlashReturn;
    return 1;
}
} // namespace

bool register_match_prompt(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    prompt = {s("sel_objects"), s("pal_getf"), s("PRCSLP"), s("DPLT_P2P"), s("DPLT_W_P"), s("WSF_Y_P"), s("WSF_W_P")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("hilight"), highlight, "hilight"}, {palette_returns[0], apply_palette<0>, "hilight: top plate"},
        {palette_returns[1], apply_palette<1>, "hilight: top text"}, {palette_returns[2], apply_palette<2>, "hilight: bottom plate"},
        {palette_returns[3], apply_palette<3>, "hilight: bottom text"}, {s("flash_it"), start_flash, "flash_it"},
        {kBright, flash_phase<true>, "flash_it: brighten"}, {kDim, flash_phase<false>, "flash_it: dim"},
        {kFlashed, finish_flash, "flash_it: next blink"}
    };
    if (!error.empty()) return false;
    for (const auto &[addr, fn, name] : entries) {
        if (!gsp_native_register(addr, 1, fn, name)) {
            error = std::string("cannot register ") + name;
            return false;
        }
    }
    return true;
}
} // namespace wwf::game
