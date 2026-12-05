// WRESTLE2.ASM scroll_world. The match loop calls this once per tick.
#include "game/game.h"
#include "xlat/eq.h"

namespace wwf::game {
namespace {

namespace P = eq::plyr;
constexpr uint32_t kSlots = eq::game::NUM_WRES;
constexpr uint32_t kMean = 0xffffffffu;  // slot -1, allocated before each position table

struct Addresses {
    uint32_t finish, halt, rumble, players, opponents, processes;
    uint32_t x, y, z, left, top;
} A;

using native::Probe;
using native::hit;
Probe p_finish("camera: finishing move"), p_halt("camera: halted"), p_two("camera: two humans"),
    p_duel("camera: duel"), p_alone("camera: no opponents nearby"), p_one("camera: one opponent nearby"),
    p_pair("camera: two opponents nearby"), p_group("camera: three opponents nearby"),
    p_attract("camera: attract"), p_empty("camera: no live attract wrestler"),
    p_rr0("camera: rumble zero alive"), p_rr1("camera: rumble one alive"), p_rr2("camera: rumble two alive"),
    p_rr3("camera: rumble three alive"), p_rr4("camera: rumble four alive"),
    p_buffer("camera: horizontal dead zone"), p_x("camera: horizontal update"), p_edge("camera: arena limit"),
    p_ctrl("camera: wrestler requests height"), p_raise("camera: wrestler raises camera"),
    p_y("camera: vertical update"), p_fence("camera: front fence");

// The ASM adds coordinates as wrapping 32-bit 16.16 values, then shifts arithmetically.
uint32_t asr(uint32_t value, unsigned bits) { return static_cast<int32_t>(value) >> bits; }
constexpr uint32_t pixels(uint32_t n) { return n << 16; }

struct Position {
    uint32_t x, y, z;
    Position operator+(Position p) const { return {x + p.x, y + p.y, z + p.z}; }
};

Position position(gsp_t *c, uint32_t slot)
{
    const uint32_t offset = slot * 32;  // machine addresses are in bits
    return {rd_long(c, A.x + offset), rd_long(c, A.y + offset), rd_long(c, A.z + offset)};
}

void store_mean(gsp_t *c, Position sum, unsigned shift)
{
    wr_long(c, A.x - 32, asr(sum.x, shift));
    wr_long(c, A.y - 32, asr(sum.y, shift));
    wr_long(c, A.z - 32, asr(sum.z, shift));
}

struct Targets { uint32_t first, second; };

Targets rumble_targets(gsp_t *c)
{
    uint32_t live[4];
    unsigned count = 0;
    for (unsigned slot = 0; slot < 4; ++slot) {
        const uint32_t w = wrestler_at_slot(c, A.processes + slot * 32);
        if (rd_word(c, w + P::PLYRMODE) != P::MODE_DEAD && !rd_word(c, w + P::I_WILL_DIE))
            live[count++] = rd_word(c, w + P::PLYRNUM);
    }
    switch (count) {
    case 0: hit(p_rr0); return {0, 1};
    case 1: hit(p_rr1); return {live[0], live[0]};
    case 2: hit(p_rr2); return {live[1], live[0]};
    case 3:
        hit(p_rr3);
        store_mean(c, position(c, 0) + position(c, 1), 1);
        return {kMean, live[2]};
    default:
        hit(p_rr4);
        store_mean(c, position(c, 0) + position(c, 1) + position(c, 2) + position(c, 3), 2);
        return {kMean, kMean};
    }
}

Targets targets(gsp_t *c)
{
    if (rd_word(c, A.rumble)) return rumble_targets(c);
    const uint32_t players = rd_word(c, A.players);
    if (players == 3) {
        hit(p_two);
        return {0, 1};
    }
    if (!players) {
        hit(p_attract);
        for (uint32_t i = 0; i < kSlots; ++i) {
            const uint32_t w = wrestler_at_slot(c, A.processes + i * 32);
            if (w && rd_word(c, w + P::PLYRMODE) != P::MODE_DEAD)
                return {rd_word(c, w + P::PLYRNUM), rd_word(c, w + P::CLOSEST_NUM)};
        }
        hit(p_empty);
        return {2, 3};
    }
    const uint32_t human = wrestler_at_slot(c, A.processes + (players - 1) * 32);
    const uint32_t number = rd_word(c, human + P::PLYRNUM);
    if (rd_word(c, A.opponents) == 1) {
        hit(p_duel);
        return {number, 2};
    }

    const uint32_t team = rd_word(c, human + P::PLYR_SIDE), ring = rd_word(c, human + P::INRING);
    unsigned count = 0;
    Position sum{};
    for (uint32_t i = 2; i < kSlots; ++i) {
        const uint32_t w = wrestler_at_slot(c, A.processes + i * 32);
        if (!w) break;
        if (rd_word(c, w + P::PLYRMODE) == P::MODE_DEAD || rd_word(c, w + P::PLYR_SIDE) == team ||
            rd_word(c, w + P::INRING) != ring) continue;
        ++count;
        sum = sum + Position{rd_long(c, w + P::OBJ_XPOS), rd_long(c, w + P::OBJ_YPOS), rd_long(c, w + P::OBJ_ZPOS)};
    }
    switch (count) {
    case 0: hit(p_alone); return {number, number};
    case 1: hit(p_one); return {number, rd_word(c, human + P::CLOSEST_NUM)};
    case 2:
        hit(p_pair);
        store_mean(c, sum, 1);  // these coordinates come from the two processes
        break;
    default:
        hit(p_group);
        // #3ops reads the numbered tables and counts the nearest opponent twice.
        store_mean(c, position(c, rd_word(c, human + P::CLOSEST_NUM)) +
                      position(c, 2) + position(c, 3) + position(c, 4), 2);
    }
    return {number, kMean};
}

void follow_x(gsp_t *c, uint32_t middle)
{
    const uint32_t left = rd_long(c, A.left);
    uint32_t delta = middle - pixels(200) - left;
    if (static_cast<int32_t>(delta) > 0) {
        delta -= pixels(20);
        if (static_cast<int32_t>(delta) < 0) { hit(p_buffer); return; }
    } else {
        delta += pixels(20);
        if (static_cast<int32_t>(delta) > 0) { hit(p_buffer); return; }
    }
    const uint32_t next = left + asr(delta, 3);
    if (static_cast<int32_t>(next) < static_cast<int32_t>(pixels(0x12f)) ||
        static_cast<int32_t>(next) > static_cast<int32_t>(pixels(0x648))) {
        hit(p_edge);
        return;
    }
    hit(p_x);
    wr_long(c, A.left, next);
}

void follow_y(gsp_t *c, uint32_t target)
{
    const uint32_t left = rd_long(c, A.left);  // after the horizontal update
    for (uint32_t i = 0; i < kSlots; ++i) {
        const uint32_t w = wrestler_at_slot(c, A.processes + i * 32);
        if (!w || !(rd_word(c, w + P::STATUS_FLAGS) & P::M_SCROLL_CTRL)) continue;
        hit(p_ctrl);
        const int32_t x = static_cast<int32_t>(rd_long(c, w + P::OBJ_XPOS));
        if (x < static_cast<int32_t>(left - pixels(60)) || x > static_cast<int32_t>(left + pixels(460))) continue;
        const uint32_t high = rd_word(c, w + P::OBJ_ZPOSINT) * eq::ring::Y_SCALE_MULTIPLIER -
                              rd_long(c, w + P::OBJ_YPOS) - pixels(rd_word(c, w + P::SCROLL_Y));
        if (static_cast<int32_t>(high) < static_cast<int32_t>(target)) {
            hit(p_raise);
            target = high;
        }
    }
    const uint32_t top = rd_long(c, A.top);
    const uint32_t next = top + asr(target - top, 2);
    if (static_cast<int32_t>(next) > static_cast<int32_t>(pixels(0x97))) {
        hit(p_fence);
        return;
    }
    hit(p_y);
    wr_long(c, A.top, next);
}

}  // namespace

void scroll_world(gsp_t *c)
{
    if (rd_word(c, A.finish)) { hit(p_finish); return; }
    if (rd_word(c, A.halt)) { hit(p_halt); return; }
    const Targets pair = targets(c);
    const Position sum = position(c, pair.first) + position(c, pair.second);
    follow_x(c, asr(sum.x, 1));
    follow_y(c, asr(sum.z, 17) * eq::ring::Y_SCALE_MULTIPLIER - asr(sum.y, 1) - pixels(0xd8));
}

bool register_camera(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    A = {s("in_finish_move"), s("HALT"), s("royal_rumble"), s("PSTATUS"), s("NUM_OPPS"), s("process_ptrs"),
         s("wrestler_x"), s("wrestler_y"), s("wrestler_z"), s("WORLDTLX"), s("WORLDTLY")};
    const uint32_t entry = s("scroll_world");
    if (!error.empty()) return false;
    if (!gsp_native_register(entry, 1, [](gsp_t *c){ scroll_world(c); return returns(c); }, "scroll_world (C++)")) {
        error = "cannot register scroll_world";
        return false;
    }
    return true;
}
}  // namespace wwf::game
