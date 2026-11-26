// MPROC.ASM: a sleeping process keeps its resume PC, four locals and its own stack pointer in its slot.
#include "game/mproc.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
namespace P = eq::mproc;
struct { uint32_t active, free, special_free, special_start, error; } lists;
native::Probe asleep("PRCSLP: a process sleeps"), waiting("prcd1: a process still asleep"),
    awake("prcd1: a process wakes (jump a7)"), end_of_list("prcd1: end of the list"),
    dying("SUCIDE: a process dies"), special("SUCIDE: a special process"), missing("SUCIDE: not found");

int save_sleep(gsp_t *c)
{
    native::hit(asleep);
    const auto slot = c->r[A13];
    const auto end = gsp_add(c, slot, P::PDATA, 0);
    for (int reg = A7; reg <= A12; ++reg)
        wr_long(c, slot + P::PWAKE - 32 * (reg - A7), c->r[reg]);
    c->r[A1] = end - 6 * 32 - c->fs[0];
    gsp_st(c, c->r[A1], 0, c->r[A0]);
    dispatch_next(c);
    return 1;
}

int end_process(gsp_t *c)
{
    native::hit(dying);
    const auto current = c->r[A13];
    auto link = lists.active;
    for (;;) {
        c->r[A2] = link;
        const auto slot = rd_long(c, link);
        c->r[A1] = slot;
        if (!slot) {
            native::hit(missing);
            if (!report_error(c, lists.error, 5)) return 1;
            c->r[A13] = lists.active;
            break;
        }
        if (gsp_sub(c, current, slot, 0) == 0) {
            wr_long(c, link, rd_long(c, slot));
            const bool is_special = static_cast<int32_t>(slot) >= static_cast<int32_t>(lists.special_start);
            if (is_special) native::hit(special);
            const auto free_list = is_special ? lists.special_free : lists.free;
            wr_long(c, slot, rd_long(c, free_list));
            c->r[A1] = gsp_sub(c, slot + c->fs[1], 32, 0);
            wr_long(c, free_list, c->r[A1]);
            c->r[A13] = link;
            break;
        }
        link = slot;
    }
    dispatch_next(c);
    return 1;
}
} // namespace

bool dispatch_next(gsp_t *c)
{
    auto &slot = c->r[A13];
    while ((slot = rd_long(c, slot)) != 0) {
        c->r[A0] = gsp_sub(c, rd_word(c, slot + P::PTIME), 1, 0);
        wr_word(c, slot + P::PTIME, c->r[A0]);
        if (!c->z && !(c->n ^ c->v)) { native::hit(waiting); continue; }
        native::hit(awake);
        c->r[A1] = gsp_add(c, slot, P::PSPTR, 0);
        for (int reg = A12; reg >= A7; --reg) {
            c->r[reg] = rd_long(c, c->r[A1]);
            c->r[A1] += 32;
        }
        c->pc = c->r[A7];
        return false;
    }
    native::hit(end_of_list);
    GSP_NZ(c, slot);
    c->v = 0;
    returns(c);
    return true;
}

bool register_process_lifecycle(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    lists = {s("ACTIVE"), s("FREE"), s("SFREE"), s("SPRCSTR"), s("ERRORLOG")};
    const std::pair<uint32_t, gsp_native_fn> entries[] = {
        {s("PRCSLP"), [](gsp_t *c) { c->r[A7] = gsp_pop(c); return save_sleep(c); }},
        {s("PRCLSP"), save_sleep}, {s("prcd1"), [](gsp_t *c) { dispatch_next(c); return 1; }},
        {s("SUCIDE"), end_process}
    };
    if (!error.empty()) return false;
    for (const auto &[address, fn] : entries)
        if (!gsp_native_register(address, 1, fn, "process lifecycle")) { error = "cannot register process lifecycle"; return false; }
    return true;
}
} // namespace wwf::game
