#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game {
bool register_ladder_logos(const native::SymbolLookup &, std::string &);
bool register_ladder_blocks(const native::SymbolLookup &, std::string &);
} // namespace wwf::game
namespace {
std::vector<std::array<uint32_t, 2>> palettes;
int palette(gsp_t *c) {
  palettes.push_back({c->r[0], c->r[15]});
  c->r[0] = 0x700u + ((c->r[0] >> 5) & 0x7ffu);
  return wwf::game::returns(c);
}
} // namespace
int check_logo() {
  using namespace wwf;
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  auto &c = m.cpu;
  const auto blank = c;
  const auto slots = sym("PAL_BLOC_START"), alloc = sym("pal_getf");
  auto run = [&] {
    palettes.clear();
    return gsp_native_register(alloc, 1, palette, "test logo palette") &&
           gsp_run_until(&c, c.pc, kGspBack);
  };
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
                const auto wanted_palettes = palettes;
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
                    c.r[12] != wanted.r[12] || palettes != wanted_palettes ||
                    c.r[15] != wanted.r[15] ||
                    !std::equal(m.ram.begin(), m.ram.begin() + sp - 64,
                                expected.begin()) ||
                    !std::equal(m.ram.begin() + sp, m.ram.end(),
                                expected.begin() + sp)) {
                  std::fprintf(stderr,
                               "ladder logos status=%u rumble=%u opponents=%u "
                               "belt=%u last=%u palette=%d\n",
                               pos, kind, n, belt, last,
                               palettes == wanted_palettes);
                  return 1;
                }
                ++count;
              }
  printf(
      "%u complete calls match RAM, all blocks, palette calls and return PC\n",
      count);
  return 0;
}
