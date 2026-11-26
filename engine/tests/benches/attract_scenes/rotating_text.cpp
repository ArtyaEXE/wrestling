#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_attract_scenes(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
std::vector<std::array<uint32_t, 2>> deletions;
int record_delete(gsp_t *c) {
  deletions.push_back({c->r[A0], c->r[SP]});
  return returns(c);
}
struct Tick {
  std::array<uint32_t, 8> state;
  std::vector<uint8_t> glyphs, list;
  bool operator==(const Tick &b) const {
    return state == b.state && glyphs == b.glyphs && list == b.list;
  }
};
} // namespace
int check_rotating_text() {
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  auto &c = m.cpu;
  const auto blank = c;
  const auto entry = sym("MAKE_TEXT_MOVE"), die = sym("SUCIDE"),
             wait = sym("PRCSLP");
  unsigned cases = 0;
  for (unsigned angle : {0u, 1u, 89u, 90u, 91u, 178u, 179u, 180u})
    for (unsigned n : {0u, 1u, 3u})
      for (unsigned side : {0u, 1u, 2u, 3u}) {
        std::vector<Tick> wanted;
        std::vector<std::array<uint32_t, 2>> wanted_deletions;
        for (bool cpp : {false, true}) {
          gsp_native_clear();
          if (cpp && !register_attract_scenes(sym, error))
            return 2;
          if (!gsp_native_register(sym("obj_del1c"), 1, record_delete,
                                   "test glyph deletion"))
            return 2;
          deletions.clear();
          c = blank;
          std::fill(m.ram.begin(), m.ram.end(), 0);
          c.r[SP] = 0x01278000;
          c.r[A13] = 0x01250000;
          c.r[A12] = 0x01250800;
          c.r[A9] = angle;
          c.r[A10] = 0x4d2;
          gsp_set_st(&c, 0x30);
          const unsigned base = 0x01241000,
                         list = c.r[A13] + eq::mproc::PDATA + 32;
          wr_long(&c, sym("OBJLST"), n ? base : 0);
          for (unsigned i = 0; i < n; ++i) {
            const auto obj = base + i * 0x800;
            wr_long(&c, obj, i + 1 < n ? obj + 0x800 : 0);
            wr_word(&c, obj + eq::display::OID,
                    side == 0 || side == i + 1 ? c.r[A10] : 0x991);
            wr_word(&c, obj + eq::display::OXPOS, side == i ? 150 : 220 + i);
          }
          auto bytes = [&](uint32_t start, unsigned length) {
            auto begin = m.ram.begin() + (start - machine::kRamBase) / 8;
            return std::vector<uint8_t>(begin, begin + length);
          };
          std::vector<Tick> ticks;
          c.pc = entry;
          for (unsigned operations = 0;
               c.pc != die && !c.stop && operations < 30000; ++operations) {
            if (c.pc == wait) {
              const auto target = c.pc, next = gsp_pop(&c);
              ticks.push_back({{target, target == wait ? next : 0, c.r[A0],
                                c.r[A8], c.r[A9], c.r[A10], c.r[A12], c.r[SP]},
                               bytes(base, 3 * 0x100),
                               bytes(list, 16)});
              c.pc = next;
            } else {
              auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                      [&](const auto &x) {
                                        return x.start <= c.pc && c.pc < x.end;
                                      });
              if (mod == gsp_modules + gsp_nmodules)
                return 2;
              c.budget = 10000;
              mod->fn(&c);
            }
          }
          if (c.stop || c.pc != die)
            return 1;
          if (!cpp) {
            wanted = std::move(ticks);
            wanted_deletions = deletions;
          } else if (!gsp_native_find(entry)->calls || ticks != wanted ||
                     deletions != wanted_deletions) {
            std::fprintf(stderr,
                         "rotating text angle=%u objects=%u selection=%u "
                         "ticks=%zu/%zu\n",
                         angle, n, side, ticks.size(), wanted.size());
            return 1;
          }
        }
        ++cases;
      }
  std::printf("%u complete text rotations match every glyph on every tick\n",
              cases);
  return 0;
}
