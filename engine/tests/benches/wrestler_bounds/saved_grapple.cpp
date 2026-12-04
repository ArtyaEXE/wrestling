#include "../screen_process.h"
#include <utility>

int check_saved_grapple()
{
    using screen_bench::Process;
    namespace W = wwf::eq::plyr;
    namespace M = wwf::eq::mproc;
    namespace R = wwf::eq::ring;
    for (bool right : {false, true}) {
        const auto snapshot = right ? "arena_grapple_right.state" : "arena_grapple_left.state";
        std::vector<uint64_t> expected;
        {
            Process original;
            if (!original.init(false, true) || !original.core.load_state("match_loop.state")) return 2;
            const auto roster = original.sym("process_ptrs");
            auto fighter = original.core.peek32(roster);
            uint32_t partner = 0;
            for (unsigned index = 1; index < wwf::eq::game::NUM_WRES && !partner; ++index)
                partner = original.core.peek32(roster + 32 * index);
            if (!fighter || !partner) return 2;
            if (right) std::swap(fighter, partner);

            // Keep both fighter tasks asleep while the game loop confines the pair.
            for (auto actor : {fighter, partner}) {
                original.word(actor + M::PTIME, 30);
                original.word(actor + W::ANIMODE, 0);
                original.word(actor + W::INRING, 0);
                original.word(actor + W::OBJ_ZPOSINT, R::RING_Z_CENTER);
            }
            const auto x = right ? R::RING_BOT_RIGHT + 64 : R::RING_BOT_LEFT - 64;
            original.word(fighter + W::OBJ_XPOSINT, x);
            original.word(partner + W::OBJ_XPOSINT, x);
            original.word(fighter + W::PLYRMODE, W::MODE_NORMAL);
            original.word(partner + W::PLYRMODE, W::MODE_ATTACHED);
            original.core.poke32(fighter + W::ATTACH_PROC, partner);
            original.core.poke32(partner + W::ATTACH_PROC, fighter);
            if (!original.core.save_state(snapshot)) return 2;
            bool moved = false;
            for (unsigned i = 0; i < 8; ++i) {
                if (!original.core.step({})) return 2;
                moved |= original.word(fighter + W::OBJ_XPOSINT) != uint16_t(x);
                expected.push_back(original.core.game_hash());
            }
            if (!moved) return 2;
        }

        Process player;
        if (!player.init(true, true) || !player.core.load_state(snapshot)) return 2;
        for (unsigned i = 0; i < expected.size(); ++i) {
            if (!player.core.step({})) return 2;
            if (player.core.game_hash() != expected[i] || player.core.used_virtual_cpu()) {
                std::fprintf(stderr, "resumed grapple side %u first difference at frame %u\n", right, i);
                return 1;
            }
        }
    }
    std::puts("Two original grapple saves matched through eight resumed frames on either side");
    return 0;
}
