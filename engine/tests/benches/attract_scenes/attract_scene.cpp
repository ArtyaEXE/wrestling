#include "game/game.h"
#include "machine/machine.h"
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
using Tick = std::array<uint32_t, 10>;
using Draw = std::array<uint32_t, 4>;
std::vector<Draw> draws;
uint32_t x, y;
template <unsigned Kind> int record_draw(gsp_t *c) {
  draws.push_back({Kind, c->r[SP], rd_long(c, x), rd_long(c, y)});
  return returns(c);
}
} // namespace
int check_attract_scene() {
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  auto &c = m.cpu;
  const auto blank = c;
  const auto table = sym("butn_lst"), draw = sym("DO_SET_IMAGES"),
             slide = sym("MOVE_BACK_OFF_SCREEN"), code = sym("ck_octopus2");
  const auto wait = sym("PRCSLP"), loop = sym("PRCLSP"), die = sym("SUCIDE"),
             port = 0x01231000u;
  x = sym("WORLDTLX");
  y = sym("WORLDTLY");
  unsigned cases = 0;
  for (auto entry : {draw, slide, code})
    for (unsigned pattern : {0u, 1u, 2u, 3u, 4u})
      for (unsigned position : {0u, 0x10000u, 0xffff0000u, 0x7fff8000u}) {
        std::vector<Tick> wanted;
        std::vector<Draw> wanted_draws;
        for (bool cpp : {false, true}) {
          gsp_native_clear();
          if (cpp && !register_attract_scenes(sym, error))
            return 2;
          if (!gsp_native_register(sym("set_images"), 1, record_draw<0>,
                                   "test images") ||
              !gsp_native_register(sym("BGND_UD1"), 1, record_draw<1>,
                                   "test background"))
            return 2;
          draws.clear();
          c = blank;
          std::fill(m.ram.begin(), m.ram.end(), 0);
          gsp_set_st(&c, 0x30);
          c.r[SP] = 0x01278000;
          c.r[A12] = 0x01270000;
          c.r[A11] = pattern == 4;
          wr_long(&c, x, position);
          wr_long(&c, y, position + 0x10000);
          wr_long(&c, sym("_switch_addr"), port);
          std::vector<uint32_t> presses;
          if (pattern != 4)
            presses.push_back(0xffff);
          for (unsigned i = 0; i < 12; ++i) {
            const auto word = gsp_rd(&c, table + i * 16, 16);
            if (pattern == 2 && i == 4) {
              presses.push_back(0xff01);
              presses.push_back(0xffff);
            }
            presses.push_back(word);
            if (pattern == 1)
              presses.push_back(word);
            if (pattern != 3)
              presses.push_back(0xffff);
          }
          if (pattern == 2 || pattern == 4)
            for (unsigned i = 0; i < 12; ++i) {
              presses.push_back(gsp_rd(&c, table + i * 16, 16));
              presses.push_back(0xffff);
            }
          c.pc = entry;
          std::vector<Tick> ticks;
          size_t next_press = 0;
          for (unsigned ops = 0; ops < 2000 && !c.stop; ++ops) {
            if (c.pc == die || c.pc == wait || c.pc == loop) {
              const auto target = c.pc, next = target == die    ? 0
                                               : target == loop ? c.r[A7]
                                                                : gsp_pop(&c);
              ticks.push_back({target, next, target == die ? 0 : c.r[A0],
                               c.r[A9], c.r[A10], c.r[A11], c.r[SP],
                               rd_long(&c, x), rd_long(&c, y),
                               rd_word(&c, sym("octopus2"))});
              if (target == die || (target == loop && ticks.size() == 4) ||
                  next_press == presses.size())
                break;
              if (target == wait)
                wr_word(&c, port, presses[next_press++]);
              c.pc = next;
            } else {
              auto mod = std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                      [&](const auto &v) {
                                        return v.start <= c.pc && c.pc < v.end;
                                      });
              if (mod == gsp_modules + gsp_nmodules)
                return 2;
              c.budget = 10000;
              mod->fn(&c);
            }
          }
          if (c.stop || ticks.empty())
            return 1;
          if (!cpp) {
            wanted = std::move(ticks);
            wanted_draws = draws;
          } else if (!gsp_native_find(entry)->calls || wanted != ticks ||
                     draws != wanted_draws) {
            std::fprintf(stderr,
                         "attract entry=%x pattern=%u pos=%x ticks=%zu/%zu\n",
                         entry, pattern, position, ticks.size(), wanted.size());
            return 1;
          }
        }
        ++cases;
      }
  std::printf(
      "%u attract processes match on image calls, scroll and ending input\n",
      cases);
  return 0;
}
