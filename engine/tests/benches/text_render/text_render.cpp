#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>
namespace wwf::game {
bool register_text_render(const native::SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
using Glyph = std::array<uint32_t, 10>;
std::vector<Glyph> glyphs;
unsigned sample_mode;
int make_glyph(gsp_t *c) {
  glyphs.push_back({c->r[A0], c->r[A1], c->r[A2], c->r[A3], c->r[A4], c->r[A5],
                    c->r[A6], c->r[A7], c->r[B0], c->r[SP]});
  c->r[A8] = 0x01240000u + static_cast<uint32_t>(glyphs.size()) * 0x300;
  c->r[A4] = 0xabcd;
  wr_word(c, c->r[A8] + eq::display::OSIZEX,
          sample_mode & 2 ? 0xfffc : 3 + static_cast<uint32_t>(glyphs.size()));
  return returns(c);
}
} // namespace

int check_text_render() {
  using namespace wwf;
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  auto &c = m.cpu;
  const auto blank = c;
  const auto create = sym("BEGINOBJP"), other = sym("__blk24#right_justify"),
             left = sym("__blk28#left_justify");
  const std::vector<std::vector<unsigned>> samples = {
      {},
      {32, 32},
      {1, 1, 1},
      {65},
      {0x80, 0xff, 0xc1, 65, 66},
      {1, 65, 32, 0xff, 1, 1, 66, 32, 65}};
  unsigned count = 0;
  for (auto addr :
       {sym("print_string"), sym("print_string2"), sym("print_string2b"), left})
    for (unsigned idx = 0; idx < samples.size(); idx++)
      for (unsigned mode = 0; mode < 4; mode++)
        for (unsigned flags : {0x30u, 0xf0000030u}) {
          sample_mode = mode;
          c = blank;
          std::fill(m.ram.begin(), m.ram.end(), 0x55);
          for (int r = 0; r < 32; r++)
            c.r[r] = 0x98765u + r * 17u;
          gsp_set_st(&c, flags);
          c.r[15] = 0x01278000;
          gsp_push(&c, kGspBack);
          const uint32_t buf =
              addr == sym("print_string") ? sym("message_buffer") : 0x01217000;
          c.r[4] = addr == sym("print_string") ? 0x01260000 : buf;
          auto word = [&](const char *name, unsigned val) {
            gsp_wr(&c, sym(name), 16, val);
          };
          auto longs = [&](const char *name, unsigned val) {
            gsp_wr(&c, sym(name), 32, val);
          };
          word("mess_cursx", mode & 1 ? 0xffc0 : 0x7ffd);
          word("mess_cursx2", mode & 1 ? 0x8040 : 0x1a);
          word("mess_cursy", mode & 1 ? 0x8020 : 5);
          word("mess_spacing", mode & 2 ? 0xfffd : 6);
          word("mess_space_width", mode & 1 ? 0xfffe : 10);
          word("mess_line_spacing", mode & 1 ? 0xfff5 : 15);
          word("IGNORE_CHAR_WIDTH", mode & 1);
          word("mess_objid", mode & 2 ? 0xf987 : 0x0702);
          longs("mess_justify", mode & 2 ? other : left);
          longs("message_palette", 0x12345678);
          longs("message_ascii", 0x01220000);
          for (unsigned i = 0; i < 256; i++)
            gsp_wr(&c, 0x01220000 + i * 32, 32,
                   (i == 0xff || i == 66) ? 0 : 0x01230000 + i * 32);
          for (unsigned i = 0; i < samples[idx].size(); i++)
            gsp_wr(&c, buf + i * 8, 8, samples[idx][i]);
          gsp_wr(&c, buf + static_cast<unsigned>(samples[idx].size()) * 8, 8,
                 0);
          const auto initial = c;
          const auto initial_ram = m.ram;
          std::vector<Glyph> wanted;
          std::vector<uint8_t> expected;
          std::array<uint32_t, 5> registers{};
          for (bool cpp : {false, true}) {
            c = initial;
            std::copy(initial_ram.begin(), initial_ram.end(), m.ram.begin());
            gsp_native_clear();
            if (cpp && !game::register_text_render(sym, error))
              return 2;
            if (!gsp_native_register(create, 1, make_glyph,
                                     "test glyph allocation"))
              return 2;
            glyphs.clear();
            if (!gsp_run_until(&c, addr, kGspBack))
              return 1;
            const std::array<uint32_t, 5> result = {c.r[0], c.r[4], c.r[8],
                                                    c.r[15], gsp_get_st(&c)};
            if (!cpp) {
              registers = result;
              wanted = glyphs;
              expected = m.ram;
            } else {
              const auto sp = (c.r[15] - machine::kRamBase) / 8;
              if (!gsp_native_find(addr)->calls || glyphs != wanted ||
                  registers != result ||
                  !std::equal(m.ram.begin(), m.ram.begin() + sp - 48,
                              expected.begin()) ||
                  !std::equal(m.ram.begin() + sp, m.ram.end(),
                              expected.begin() + sp)) {
                std::fprintf(stderr,
                             "text entry=%x sample=%u mode=%u flags=%x "
                             "glyphs=%zu/%zu result=%d\n",
                             addr, idx, mode, flags, glyphs.size(),
                             wanted.size(), registers == result);
                return 1;
              }
            }
          }
          count++;
        }
  printf("%u complete string flows match call boundaries, RAM, registers and "
         "flags\n",
         count);
  return 0;
}
