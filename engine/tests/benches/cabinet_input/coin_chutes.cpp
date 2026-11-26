#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_credit_screen(const SymbolLookup &, std::string &);
bool register_cabinet_input(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
struct Chute {
  const char *name;
  uint32_t setting, flag;
};
constexpr Chute chutes[] = {{"LCOIN", eq::audit::ADJLMULT, 0},
                            {"RCOIN", eq::audit::ADJRMULT, 1},
                            {"CCOIN", eq::audit::ADJCMULT, 2},
                            {"XCOIN", eq::audit::ADJXMULT, 3},
                            {"DBV", eq::audit::ADJDBVMULT, 4}};
enum Scenario {
  accepted,
  diagnostic,
  disabled,
  bounce,
  slam_before,
  slam_after,
  attract,
  active_player,
  signed_release
};
using Tick = std::array<uint32_t, 7>;
} // namespace

int check_coin_chutes() {
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  auto &c = m.cpu;
  unsigned count = 0;
  for (const auto &chute : chutes)
    for (unsigned mode : {0u, 1u, 2u, 3u})
      for (bool custom : {false, true})
        for (auto scenario :
             {accepted, diagnostic, disabled, bounce, slam_before, slam_after,
              attract, active_player, signed_release}) {
          std::vector<Tick> want;
          std::vector<uint8_t> ram, cmos;
          std::vector<int> sounds, wanted_sounds;
          for (bool cpp : {false, true}) {
            gsp_native_clear();
            if (!m.load_state("ladder.state"))
              return 2;
            if (cpp && (!register_cabinet_input(sym, error) || !register_credit_screen(sym, error)))
              return 2;
            gsp_set_st(&c, 0x30);
            m.user = &sounds;
            m.sound_byte = [](void *p, int b) {
              static_cast<std::vector<int> *>(p)->push_back(b);
            };
            const auto current = sym("PRCSTR"),
                       other = current + eq::mproc::PRCSIZ;
            const auto stack = c.r[SP], timer = sym("C_FLAGS") + chute.flag * 8;
            auto put = [&](uint32_t adj, uint32_t value) {
              return call(&c, sym("PUT_ADJ"), {{A0, adj}, {A1, value}});
            };
            if (!put(chute.setting, scenario == disabled ? 0 : 2) ||
                !put(eq::audit::ADJTOTALIZER, custom) ||
                !put(eq::audit::ADJTOTALIZER + chute.setting -
                         eq::audit::ADJLMULT + 1,
                     7))
              return 2;
            wr_long(&c, sym("ACTIVE"), current);
            wr_long(&c, current, other);
            wr_long(&c, other, 0);
            wr_word(&c, other + eq::mproc::PROCID,
                    scenario == slam_before ? eq::game::SLAM_PID : 0);
            c.r[A13] = current;
            c.r[A12] = current + eq::mproc::PRCSIZ;
            wr_word(&c, sym("GAMSTATE"),
                    scenario == diagnostic ? 0xffff
                    : scenario == attract || scenario == active_player
                        ? eq::game::INAMODE
                        : eq::game::INGAMEOVER);
            wr_word(&c, sym("PSTATUS"), scenario == active_player);
            wr_word(&c, sym("SHOW_CRD_FLAG"), 0);
            wr_word(&c, sym("COUNTER_MODE"), mode);
            wr_long(&c, sym("COINCNTR"), 0xfefefefe);
            gsp_wr(&c, timer, 8, scenario == bounce ? 0xff : 0);
            const auto entry = sym(chute.name), sleep = sym("PRCSLP"),
                       die = sym("SUCIDE"), page = sym("dirqwlp");
            c.pc = entry;
            std::vector<Tick> ticks;
            sounds.clear();
            unsigned ops = 0;
            while (c.pc != die && c.pc != page && !c.stop && ++ops < 200000) {
              if (c.pc == sleep) {
                const auto next = gsp_pop(&c);
                ticks.push_back({next, c.r[A0], c.r[A8], c.r[A10], c.r[A11],
                                 gsp_rd(&c, timer, 8), c.r[SP]});
                if (ticks.size() > 3)
                  return 1;
                if (scenario == slam_after)
                  wr_word(&c, other + eq::mproc::PROCID, eq::game::SLAM_PID);
                gsp_wr(&c, timer, 8,
                       ticks.size() == 1            ? 127
                       : scenario == signed_release ? 128
                                                    : 0);
                c.pc = next;
              } else {
                auto mod =
                    std::find_if(gsp_modules, gsp_modules + gsp_nmodules,
                                 [&](const auto &x) {
                                   return x.start <= c.pc && c.pc < x.end;
                                 });
                if (mod == gsp_modules + gsp_nmodules)
                  return 2;
                c.budget = 100; // Let the beam reach EOSINT inside display_blank.
                mod->fn(&c);
              }
            }
            if (c.stop || (c.pc != die && c.pc != page) || c.r[SP] != stack - (c.pc == page ? 64 : 0)) {
              std::fprintf(stderr, "coin terminal %s cpp=%d scenario=%d ops=%u stop=%u pc=%x sp=%x initial=%x\n", chute.name, cpp, scenario, ops, c.stop, c.pc, c.r[SP], stack);
              return 1;
            }
            ticks.push_back({c.pc, rd_word(&c, sym("C_FRAC")),
                             rd_long(&c, sym("COINCNTR")),
                             rd_word(&c, current + eq::mproc::PROCID),
                             gsp_rd(&c, timer, 8)});
            if (!cpp) {
              want = ticks;
              ram = m.ram;
              cmos = m.cmos;
              wanted_sounds = sounds;
            } else {
              // Discarded machine CALL words belong to the audit and CMOS
              // routines' system stack.
              const auto sp = (stack - machine::kRamBase) / 8;
              if (!gsp_native_find(entry)->calls || ticks != want ||
                  m.cmos != cmos || sounds != wanted_sounds ||
                  !std::equal(m.ram.begin(), m.ram.begin() + sp - 256,
                              ram.begin()) ||
                  !std::equal(m.ram.begin() + sp, m.ram.end(),
                              ram.begin() + sp)) {
                std::fprintf(stderr,
                             "coin %s mode=%u custom=%d scenario=%d "
                             "ticks=%zu/%zu cmos=%d sound=%d\n",
                             chute.name, mode, custom, scenario, ticks.size(),
                             want.size(), m.cmos == cmos,
                             sounds == wanted_sounds);
                return 1;
              }
            }
          }
          ++count;
        }
  std::printf("%u coin processes agree on debounce, counters, CMOS, sounds and "
              "credit screen transfer\n",
              count);
  return 0;
}
