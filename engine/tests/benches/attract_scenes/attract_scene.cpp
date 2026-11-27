#include "game/game.h"
#include "xlat/eq.h"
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
using Tick = std::array<uint32_t, 14>;
uint32_t x, y;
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
        for (bool cpp : {false, true}) {
          gsp_native_clear();
          if (cpp && !register_attract_scenes(sym, error))
            return 2;
          c = blank;
          std::fill(m.ram.begin(), m.ram.end(), 0);
          gsp_set_st(&c, 0x30);
          c.r[SP] = 0x01278000;
          c.r[A12] = 0x01270000;
          c.r[A11] = pattern == 4;
          wr_long(&c, x, position);
          wr_long(&c, y, position + 0x10000);
          wr_long(&c, sym("_switch_addr"), port);
          const auto list = sym("BAKLST"), bits = sym("BAKBITS"), object = sym("OBJSTR");
          wr_long(&c, sym("BAKMODS"), sym("SPRCSTR")); // an empty module table
          auto place_offscreen = [&] {
            wr_long(&c, sym("OFREE"), 0);
            wr_long(&c, list, object);
            wr_long(&c, object, 0);
            wr_word(&c, object + eq::display::OXPOS, 1600);
            wr_long(&c, object + eq::display::OPLINK, bits);
            gsp_wr(&c, bits, 8, 0xa5);
          };
          if (entry == slide) place_offscreen();
          const auto shadow = sym("shadow");
          if (entry == draw) {
            const auto roster = sym("process_ptrs"), w = sym("SPRCSTR") + eq::mproc::SPRCSIZ;
            const auto pieces = sym("SPRCSTR") + 512;
            wr_long(&c, roster, w);
            wr_long(&c, w + eq::plyr::OBJ_BASE, pieces);
            wr_word(&c, w + eq::plyr::ANIMODE, 1u << eq::anim::MODE_INVISIBLE_BIT);
            for (unsigned i=0; i<eq::game::MAX_PIECES; ++i)
              wr_long(&c, pieces+32*i, object+i*eq::display::OBSIZ);
            wr_long(&c, w+eq::plyr::ATTIMG_IMG, object+eq::game::MAX_PIECES*eq::display::OBSIZ);
          }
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
                               rd_word(&c, sym("octopus2")), rd_long(&c, list),
                               gsp_rd(&c, bits, 8), rd_long(&c, sym("OFREE")), rd_long(&c,object+eq::display::OIMG)});
              if (entry == draw && target == loop) {
                if (!cpp && ticks.back().back() != shadow) return 2;
                wr_long(&c,object+eq::display::OIMG,0);
              }
              if (entry == slide && target == loop) {
                if (!cpp && (rd_long(&c, list) || rd_long(&c, sym("OFREE")) != object)) return 2;
                place_offscreen();
              }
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
          } else if (!gsp_native_find(entry)->calls || wanted != ticks) {
            std::fprintf(stderr,
                         "attract entry=%x pattern=%u pos=%x ticks=%zu/%zu\n",
                         entry, pattern, position, ticks.size(), wanted.size());
            return 1;
          }
        }
        ++cases;
      }
  std::printf(
      "%u attract processes match on displayed shadows, scrolling sprites and ending input\n",
      cases);
  return 0;
}
