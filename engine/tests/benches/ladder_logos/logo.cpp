#include "../palette_fixture.h"
#include "game/ladder_logos.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game {
bool register_ladder_blocks(const native::SymbolLookup &, std::string &);
} // namespace wwf::game
int check_logo() {
  using namespace wwf;
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  auto &c = m.cpu;
  const auto blank = c;
  const auto slots = sym("PAL_BLOC_START");
  auto run = [&] { return gsp_run_until(&c, c.pc, kGspBack) != 0; };
  unsigned count = 0;
  const auto addr = sym("SETUP_LOGOS");
  for (unsigned pos = 0; pos < 4; pos++)
    for (unsigned kind = 0; kind < 2; kind++)
      for (unsigned n : {1u, 2u, 3u})
        for (unsigned pic : {0u, 4u, 7u})
          for (unsigned belt : {0u, 1u})
            for (unsigned last : {0u, 1u})
              for (unsigned flag : {0x30u, 0xf0000030u}) {
                c = blank;
                std::fill(m.ram.begin(), m.ram.end(), 0x5a);
                palette_fixture::reset(m);
                for (int r = 0; r < 32; r++)
                  c.r[r] = 0x1234056u + r * 17u;
                const auto match = sym("LADDER") + (last ? 6 : 3) * 32;
                gsp_wr(&c, sym("CURRENT_LADDER"), 32, match);
                gsp_wr(&c, match, 32, (n << 24) | (6u << 16) | (3u << 8) | pic);
                gsp_wr(&c, sym("NUM_OPPS"), 16, n);
                gsp_wr(&c, sym("PSTATUS"), 16, pos);
                gsp_wr(&c, sym("royal_rumble"), 16, kind);
                gsp_wr(&c, sym("index1"), 16, pic);
                gsp_wr(&c, sym("index2"), 16, 7 - pic);
                gsp_wr(&c, sym("belt_type"), 16, belt);
                for (unsigned i = 0; i < 26; i++)
                  gsp_wr(&c, slots + i * 64, 32, 0);
                c.r[2] = sym("PROG_BLOC_START") + 10 * 192;
                c.r[12] = 0x01230000;
                c.r[15] = 0x01278000;
                gsp_set_st(&c, flag);
                gsp_wr(&c, c.r[15], 32, kGspBack);
                c.pc = addr;
                c.budget = 100000;
                auto initial = c;
                auto ram = m.ram;
                gsp_native_clear();
                if (!run())
                  return 2;
                auto wanted = c;
                const auto wanted_palettes = palette_fixture::state(m);
                auto expected = m.ram;
                std::copy(ram.begin(), ram.end(), m.ram.begin());
                c = initial;
                gsp_native_clear();
                if (!game::register_ladder_blocks(sym, error) ||
                    !game::register_ladder_logos(sym, error)) {
                  puts(error.c_str());
                  return 2;
                }
                if (!run())
                  return 2;
                const auto sp = (initial.r[15] - machine::kRamBase) / 8;
                if (!gsp_native_find(addr)->calls || c.r[2] != wanted.r[2] ||
                    c.r[12] != wanted.r[12] || palette_fixture::state(m) != wanted_palettes ||
                    c.r[15] != wanted.r[15] ||
                    !std::equal(m.ram.begin(), m.ram.begin() + sp - 64,
                                expected.begin()) ||
                    !std::equal(m.ram.begin() + sp, m.ram.end(),
                                expected.begin() + sp)) {
                  std::fprintf(stderr,
                               "ladder logos status=%u rumble=%u opponents=%u "
                               "belt=%u last=%u palette=%d\n",
                               pos, kind, n, belt, last,
                               palette_fixture::state(m) == wanted_palettes);
                  return 1;
                }
                std::copy(ram.begin(), ram.end(), m.ram.begin());
                c = initial;
                // The old entry leaves one discarded word on the process stack.
                const auto process_word = (initial.r[12] - machine::kRamBase - 32) / 8;
                std::copy_n(ram.begin() + process_word, 4, expected.begin() + process_word);
                if (!game::setup_ladder_logos(&c, initial.r[2]) ||
                    palette_fixture::state(m) != wanted_palettes || std::memcmp(c.r, initial.r, sizeof c.r) ||
                    gsp_get_st(&c) != gsp_get_st(&initial) ||
                    !std::equal(m.ram.begin() + sp - 64, m.ram.begin() + sp, ram.begin() + sp - 64) ||
                    !palette_fixture::same_live_ram(m.ram, expected, initial.r[15])) {
                  std::fprintf(stderr, "direct ladder logos status=%u rumble=%u opponents=%u belt=%u last=%u\n",
                               pos, kind, n, belt, last);
                  return 1;
                }
                ++count;
              }
  printf(
      "%u complete calls match both paths for RAM, blocks and palette queues\n",
      count);
  return 0;
}
