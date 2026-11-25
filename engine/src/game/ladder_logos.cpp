// PROGRESS.ASM: player, opponent and challenge logos on the match ladder.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {
constexpr uint32_t kBlockStride = 192, kDestination = 64;
constexpr uint32_t kLeft = uint32_t(-200), kRight = 400, kChallenge = 9;
struct {
    uint32_t table, find, position, init, status, p1, p2, rumble, num_opps, current_ladder, is_final_eight;
} logo;

enum class Panel { Player, Rival, RumbleTop, RumbleBottom, Challenge, Opponent };
struct Calls { uint32_t after_image, after_position; };
constexpr Calls stages[] = {
    {0xff9ae900u, 0xff9ae990u}, {0xff9ae2f0u, 0xff9ae3a0u}, {0xff9ae440u, 0xff9ae4d0u},
    {0xff9ae560u, 0xff9ae610u}, {0xff9ae680u, 0xff9ae710u}, {0xff9aec00u, 0xff9aec30u}
};
constexpr uint32_t kAfterFinalCheck = 0xff9aeb40u, kMeasureHeight = 0xff9aed90u, kPlaceHeight = 0xff9aef80u;
native::Probe versus("SETUP_LOGOS: head to head"), rumble("SETUP_LOGOS: rumble pair"),
    ladder("SETUP_LOGOS: ladder opponents"), challenge("SETUP_LOGOS: final challenge");

void lookup(gsp_t *c, uint32_t index)
{
    const uint32_t entry = gsp_add(c, logo.table, index << 5, 0);
    c->r[A1] = native::mov_ld(c, entry, 1);
}

int find_image(gsp_t *c)
{
    lookup(c, c->r[A1]);
    return returns(c);
}

int position_logo(gsp_t *c)
{
    auto &r = c->r;
    r[A3] = rd_word(c, r[A1] + eq::sys::ISIZEX);
    const auto x = r[A6] + ((200u - r[A3]) >> 1);
    r[A4] = (r[A5] & 0xffff0000u) | (x & 0xffffu);
    gsp_st(c, r[A2] + kDestination, 1, r[A4]);
    r[A2] = gsp_add(c, r[A2], kBlockStride, 0);
    return returns(c);
}

int start_panel(gsp_t *c, Panel panel, uint32_t index)
{
    lookup(c, index);
    return native::call_original(c, logo.init, stages[unsigned(panel)].after_image);
}

template<Panel panel>
int image_ready(gsp_t *c)
{
    auto &r = c->r;
    if constexpr (panel == Panel::Opponent) {
        r[A5] = 0;
        c->z = 1;
    } else {
        constexpr bool half = panel == Panel::RumbleTop || panel == Panel::RumbleBottom;
        r[A3] = rd_word(c, r[A1] + eq::sys::ISIZEY);
        const auto y = ((half ? 128u : 255u) - r[A3]) >> 1;
        r[A5] = gsp_sll(c, y + (panel == Panel::RumbleBottom ? 128u : 0u), 16);
        if constexpr (panel == Panel::Rival) r[A6] = native::mov(c, kRight);
    }
    return native::call_original(c, logo.position, stages[unsigned(panel)].after_position);
}

int setup_logos(gsp_t *c)
{
    auto &r = c->r;
    const auto status = rd_word(c, logo.status);
    r[A6] = kLeft;
    if (rd_word(c, logo.rumble) && status == 3) {
        native::hit(rumble);
        return start_panel(c, Panel::RumbleTop, rd_word(c, logo.p1));
    }
    r[A0] = status >> 1;
    if (status && !(status & 1)) {
        r[A6] = kRight;
        return start_panel(c, Panel::Player, rd_word(c, logo.p2));
    }
    return start_panel(c, Panel::Player, rd_word(c, logo.p1));
}

int rumble_second(gsp_t *c)
{
    c->r[A6] = kLeft;
    return start_panel(c, Panel::RumbleBottom, rd_word(c, logo.p2));
}

int rumble_challenge(gsp_t *c)
{
    c->r[A6] = kRight;
    return start_panel(c, Panel::Challenge, kChallenge);
}

void read_opponents(gsp_t *c)
{
    c->r[A7] = rd_word(c, logo.num_opps);
    c->r[A10] = native::mov_ld(c, gsp_ld(c, logo.current_ladder, 1), 1);
}

int player_placed(gsp_t *c)
{
    auto &r = c->r;
    r[A1] = rd_word(c, logo.p2);
    r[A0] = rd_word(c, logo.status);
    if (r[A0] == 3) {
        native::hit(versus);
        return start_panel(c, Panel::Rival, r[A1]);
    }

    native::hit(ladder);
    const bool from_right = !gsp_sub(c, r[A6], kRight, 0);
    r[A6] = from_right ? kLeft : kRight;
    // The second pass needs the first opponent block again.
    r[A12] -= c->fs[1];
    gsp_st(c, r[A12], 1, r[A2]);
    read_opponents(c);
    return native::call_original(c, logo.is_final_eight, kAfterFinalCheck);
}

void use_challenge_if_final(gsp_t *c)
{
    if (c->c) {
        c->r[A7] = 1;
        c->r[A10] = native::mov(c, kChallenge);
    }
}

int start_opponents(gsp_t *c)
{
    if (c->c) native::hit(challenge);
    gsp_push(c, gsp_get_st(c));
    use_challenge_if_final(c);
    return start_panel(c, Panel::Opponent, c->r[A10] & 0xff);
}

template<bool Place>
int next_height(gsp_t *c)
{
    if constexpr (Place) gsp_st(c, c->r[A2] + kDestination + 16, 0, c->r[A11]);
    c->r[A1] = c->r[A10] & 0xff;
    return native::call_original(c, logo.find, Place ? kPlaceHeight : kMeasureHeight);
}

int opponent_placed(gsp_t *c)
{
    c->r[A10] >>= 8;
    if (--c->r[A7]) return start_panel(c, Panel::Opponent, c->r[A10] & 0xff);
    c->r[A5] = uint32_t(-15); // No spacing above the first logo.
    read_opponents(c);
    gsp_set_st(c, gsp_pop(c));
    gsp_push(c, gsp_get_st(c));
    use_challenge_if_final(c);
    return next_height<false>(c);
}

template<bool Place>
int height_ready(gsp_t *c)
{
    auto &r = c->r;
    r[A9] = rd_word(c, r[A1] + eq::sys::ISIZEY);
    r[Place ? A11 : A5] += r[A9] + 15;
    r[A10] = gsp_srl(c, r[A10], 8);
    if constexpr (Place) r[A2] = gsp_add(c, r[A2], kBlockStride, 0);
    if (--r[A7]) return next_height<Place>(c);
    if constexpr (Place) return returns(c);

    r[A2] = gsp_ld(c, r[A12], 1);
    r[A12] += c->fs[1];
    r[A11] = (255u - r[A5]) >> 1;
    read_opponents(c);
    gsp_set_st(c, gsp_pop(c));
    use_challenge_if_final(c);
    return next_height<true>(c);
}
} // namespace

bool register_ladder_logos(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    logo = {s("LOGO_IMAGE_TABLE"), s("FIND_LOGO_IMAGE"), s("SETUP_THIS_LOGO_DAG"), s("INIT_BLOC_STUFF"),
            s("PSTATUS"), s("index1"), s("index2"), s("royal_rumble"), s("NUM_OPPS"), s("CURRENT_LADDER"), s("is_8_on_1")};
    struct Entry { uint32_t addr; gsp_native_fn fn; const char *name; };
    const Entry entries[] = {
        {s("SETUP_LOGOS"), setup_logos, "SETUP_LOGOS"}, {logo.find, find_image, "FIND_LOGO_IMAGE"},
        {logo.position, position_logo, "SETUP_THIS_LOGO_DAG"},
        {kAfterFinalCheck, start_opponents, "SETUP_LOGOS: final check"},
        {kMeasureHeight, height_ready<false>, "SETUP_LOGOS: measure stack"}, {kPlaceHeight, height_ready<true>, "SETUP_LOGOS: place stack"}
    };
    if (!error.empty()) return false;
    auto add = [&](const Entry &e) {
        if (gsp_native_register(e.addr, 1, e.fn, e.name)) return true;
        error = std::string("cannot register ") + e.name;
        return false;
    };
    for (const auto &e : entries) if (!add(e)) return false;
    const gsp_native_fn images[] = {image_ready<Panel::Player>, image_ready<Panel::Rival>, image_ready<Panel::RumbleTop>,
                                    image_ready<Panel::RumbleBottom>, image_ready<Panel::Challenge>, image_ready<Panel::Opponent>};
    const gsp_native_fn placed[] = {player_placed, returns, rumble_second, rumble_challenge, returns, opponent_placed};
    for (unsigned i = 0; i < sizeof(stages)/sizeof(stages[0]); ++i) {
        if (!add({stages[i].after_image, images[i], "SETUP_LOGOS: image ready"}) ||
            !add({stages[i].after_position, placed[i], "SETUP_LOGOS: panel placed"})) return false;
    }
    return true;
}
} // namespace wwf::game
