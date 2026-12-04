#include "game/display.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_dcs_logo(const SymbolLookup &, std::string &);
}
using Blit = std::array<uint16_t, 12>;

int check_pixels() {
  using namespace wwf;
  using namespace game;
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  const auto table = sym("DCS_BIT_TABLE"), spin = sym("ADD_PIXEL_ROT"),
             fall = sym("ADD_PIXEL_VEL");
  auto &c = m.cpu;
  const auto blank = c;
  std::vector<Blit> draws;
  m.user = &draws;
  m.dma_draw = [](void *p, const uint16_t *regs) {
    Blit data;
    std::copy_n(regs, 12, data.begin());
    static_cast<std::vector<Blit> *>(p)->push_back(data);
  };
  unsigned cases = 0;
  for (auto entry : {spin, fall})
    for (unsigned color : {0u, 0x31u, 0xffa5u})
      for (unsigned mode : {0u, 1u, 2u, 3u})
        for (bool enabled : {false, true}) {
          std::vector<uint8_t> ram;
          std::vector<uint16_t> fb;
          std::array<uint16_t, 16> dma;
          std::vector<Blit> wanted;
          for (bool cpp : {false, true}) {
            gsp_native_clear();
            if (cpp && !register_dcs_logo(sym, error))
              return 2;
            c = blank;
            m.sysctrl = enabled ? 0 : eq::sys::PALENB;
            std::fill(m.ram.begin(), m.ram.end(), 0x55);
            std::fill(m.fb.begin(), m.fb.end(), 0x6677);
            std::fill_n(m.dma, 16, 0);
            m.dma[8] = 0x25;
            const unsigned stack = 0x01278000;
            c.r[SP] = stack;
            gsp_set_st(&c, 0x30 | (enabled ? GSP_ST_IE : 0));
            wr_word(&c, sym("DCS_PAL"), color);
            wr_word(&c, sym("page_addr"), mode);
            wr_word(&c, sym("page_addr") + 16, mode * 128);
            if (entry == spin) {
              for (unsigned i = 0; i < 1364; i++) {
                const uint32_t entry = table + i * 160;
                gsp_wr(&c, entry, 32, 0x01020304u + i);
                gsp_wr(&c, entry + 32, 32, 0xa0b0c0d0u - i);
                gsp_wr(&c, entry + 64, 32, (i & 1) ? 0x10300u : 0xffffc000u);
                gsp_wr(&c, entry + 96, 32, mode * (i & 7) * 0x1400);
                gsp_wr(&c, entry + 128, 32, (((i * 11) % 380) - 24u) << 16);
              }
            } else {
              for (unsigned i = 0; i < 966; i++) {
                const uint32_t entry = table + i * 224;
                gsp_wr(&c, entry, 32, 0x01020304u + i);
                gsp_wr(&c, entry + 32, 32, 0xa0b0c0d0u - i);
                gsp_wr(&c, entry + 64, 32, 0x7813509au + i);
                gsp_wr(&c, entry + 96, 32, (i & 1) ? 8 : -8);
                const auto type = (i + mode) % 4;
                gsp_wr(&c, entry + 128, 32, type == 0 ? -0x1f0 : 0x20);
                gsp_wr(&c, entry + 160, 32, ((i * 11) % 380) << 3);
                gsp_wr(&c, entry + 192, 32,
                       type == 1   ? 0xfa000
                       : type == 2 ? 0xfa000 - 0x210
                                   : 0x30000);
              }
            }
            draws.clear();
            const bool explicit_page = cpp && !enabled;
            if (explicit_page) {
              // The display path receives its page directly from the caller.
              wr_long(&c, sym("page_addr"), 0);
              draw_dcs_logo(&c, entry, {mode, mode * 128});
              wr_long(&c, sym("page_addr"), mode | (mode * 128 << 16));
            } else if (!call(&c, entry)) return 1;
            if (c.r[SP] != stack ||
                ((c.st_rest & GSP_ST_IE) != 0) != enabled)
              return 1;
            if (!cpp) {
              ram = m.ram;
              fb = m.fb;
              wanted = draws;
              std::copy_n(m.dma, 16, dma.begin());
            } else {
              const auto sp = (stack - machine::kRamBase) / 8;
              // Only the discarded palette-call return, register saves and
              // PUSHST are private.
              if ((!explicit_page && !gsp_native_find(entry)->calls) || m.fb != fb ||
                  draws != wanted ||
                  !std::equal(dma.begin(), dma.end(), m.dma) ||
                  !std::equal(m.ram.begin(), m.ram.begin() + sp - 36,
                              ram.begin()) ||
                  !std::equal(m.ram.begin() + sp, m.ram.end(),
                              ram.begin() + sp)) {
                std::fprintf(stderr,
                             "DCS pixels routine=%x page=%u palette=%u "
                             "RAM/FB/DMA differ\n",
                             entry, mode, color);
                return 1;
              }
            }
          }
          ++cases;
        }
  std::printf("%u complete DCS draws match pixel tables, framebuffers, DMA "
              "registers and palette blits\n",
              cases);
  return 0;
}
