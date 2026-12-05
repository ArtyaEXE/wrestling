#include "game/match_setup.h"
#include "game/palette_tasks.h"
#include "machine/reference_palette.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
int apply_skirts(gsp_t *c, bool retry)
{
    do {
        if (!retry) {
            c->r[A0] = rd_long(c, c->r[A9]);
            c->r[A9] += 32;
            { Frame frame(c); find_palette(c); }
            c->r[A1] = (c->r[A0] & ~127u) | rd_word(c, c->r[A11]);
            c->r[A0] = gsp_add(c, rd_long(c, c->r[A8]), 16, 0);
            c->r[A8] += 32;
            c->r[A2] = rd_word(c, c->r[A11] + 16);
            c->r[A11] += 32;
        }
        { Frame frame(c); queue_palette(c); }
        if (c->z) {
            observe_skirt_retry();
            for (auto r : {A0, A1, A2}) {
                c->r[A12] -= 32;
                wr_long(c, c->r[A12], c->r[r]);
            }
            return sleep(c, skirts.sleep, 1, skirts.retry);
        }
        observe_skirt_upload();
        retry = false;
    } while (--c->r[A10]);
    return die(c, skirts.die);
}

template<bool Reapply>
int change_skirts(gsp_t *c)
{
    auto index = rd_word(c, skirts.choice);
    if (!Reapply) {
        if (index) --index;
        else {
            wr_word(c, skirts.choice, 1);
            if (!roll_chance(c, 50)) return die(c, skirts.die);
            index = draw_zero_to(c, 8);
        }
        wr_word(c, skirts.choice, index);
    }
    c->r[A8] = skirts.sources + index * 128;
    c->r[A9] = skirts.destinations;
    c->r[A11] = skirts.ranges;
    c->r[A10] = 4;
    return apply_skirts(c, false);
}
int retry_skirts(gsp_t *c)
{
    for (auto r : {A2, A1, A0}) {
        c->r[r] = rd_long(c, c->r[A12]);
        c->r[A12] += 32;
    }
    return apply_skirts(c, true);
}
} // namespace

bool register_skirt_tasks(const Symbols &s)
{
    const auto init = s("INIT_SKIRTS"), change = s("CHANGE_SKIRTS"), reapply = s("CHANGE_SKIRTS2");
    if (!s.error.empty()) return false;
    if (register_native_entry(init, [](gsp_t *c) { return init_skirts(c) ? returns(c) : 1; }, "INIT_SKIRTS") &&
        register_native_entry(change, change_skirts<false>, "CHANGE_SKIRTS") &&
        register_native_entry(reapply, change_skirts<true>, "CHANGE_SKIRTS2") &&
        register_native_entry(skirts.retry, retry_skirts, "CHANGE_SKIRTS: retry")) return true;
    s.error = "cannot register original ring skirts";
    return false;
}
} // namespace wwf::game
