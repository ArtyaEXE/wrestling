#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace wwf::game {
bool register_cabinet_input(const SymbolLookup &, std::string &);
}
namespace {
using namespace wwf;
using namespace game;
using ErrorFrame = std::array<uint32_t, 5>;
std::vector<ErrorFrame> errors;
int record_error(gsp_t *c) {
  const auto sp = c->r[SP];
  errors.push_back(
      {c->r[A1], c->r[A2], sp, rd_long(c, sp + 96), rd_long(c, sp + 128)});
  return 0; // Execute the original ERRORLOG and RETI.
}
enum Scenario {
  normal,
  continuing,
  already_playing,
  no_credits,
  one_credit,
  entering_initials,
  other_player,
  bad_volume
};
} // namespace
int check_cabinet_input() {
  machine::Machine m;
  std::string error;
  if (!m.init("../../xlat", error))
    return 2;
  auto sym = [&](const char *s) { return m.symbol(s); };
  auto &c = m.cpu;
  unsigned count = 0;
  for (unsigned player : {0u, 1u})
    for (unsigned state :
         {0u, eq::game::INAMODE, eq::game::INSELECT, eq::game::INPREGAME,
          eq::game::INGAME, eq::game::INPREGAME2, eq::game::INGAMEOVER,
          eq::game::INPARTY, 0xffffu})
      for (auto scenario :
           {normal, continuing, already_playing, no_credits, one_credit,
            entering_initials, other_player, bad_volume}) {
        std::vector<int> sound, wanted_sound;
        std::vector<uint8_t> ram, cmos;
        std::vector<ErrorFrame> wanted_errors;
        const auto mask = 1u << player;
        for (bool cpp : {false, true}) {
          gsp_native_clear();
          if (!m.load_state("ladder.state"))
            return 2;
          if (cpp && !register_cabinet_input(sym, error))
            return 2;
          if (!gsp_native_register(sym("ERRORLOG"), 1, record_error,
                                   "test trap frame"))
            return 2;
          gsp_set_st(&c, 0x30);
          c.io[0x12] = 0;
          m.user = &sound;
          m.sound_byte = [](void *p, int b) {
            static_cast<std::vector<int> *>(p)->push_back(b);
          };
          auto adj = [&](uint32_t which, uint32_t value) {
            return call(&c, sym("PUT_ADJ"), {{A0, which}, {A1, value}});
          };
          if (!adj(eq::audit::ADJFREPL, 0) || !adj(eq::audit::ADJCSTRT, 2) ||
              !adj(eq::audit::ADJCCONT, 1) ||
              !adj(eq::audit::ADJVOLUME, scenario == bad_volume ? 300 : 27) ||
              !call(&c, sym("COIN_PAG")) ||
              !call(&c, sym("PUT_CREDITS"),
                    {{A0, scenario == no_credits   ? 0u
                          : scenario == one_credit ? 1u
                                                   : 5u}}) ||
              !call(&c, sym("FORM_COIN_CKSUM_AND_STORE")))
            return 2;
          const auto current = rd_long(&c, sym("FREE"));
          if (!current)
            return 2;
          // Enter as an actual queued input process, leaving the match's native
          // process and object lists intact.
          c.r[A13] = sym("ACTIVE");
          if (!call(&c, sym("GETPRC"), {{A1, eq::game::PSWPID},
                                       {A7, sym(player ? "plyr_strtb2" : "plyr_strtb1")}}))
            return 2;
          c.r[A13] = current;
          c.r[A12] = rd_long(&c, current + eq::mproc::PSPTR);
          if (scenario == entering_initials &&
              !call(&c, sym("GETPRC"), {{A1, eq::game::HI_INPUT_PID + player},
                                       {A7, sym("enter_initials_streak")}}))
            return 2;
          wr_word(&c, sym("GAMSTATE"), state);
          wr_word(&c, sym("PSTATUS"),
                  scenario == already_playing ? mask
                  : scenario == other_player  ? mask ^ 3u
                                              : 0u);
          wr_word(&c, sym("OLD_PSTATUS"),
                  scenario == continuing || scenario == one_credit ? mask : 0u);
          wr_word(&c, sym("PSTARTS"), mask ^ 3u);
          wr_word(&c, sym(player ? "p2winstreakd" : "p1winstreakd"),
                  scenario == normal ? 0xfffe : 7);
          wr_word(&c, sym("SHOW_CRD_FLAG"), 0);
          const auto sp = c.r[SP], end = sym("SUCIDE"),
                     entry = sym(player ? "plyr_strtb2" : "plyr_strtb1");
          sound.clear();
          errors.clear();
          if (!gsp_run_until(&c, entry, end) || c.r[SP] != sp) {
            std::fprintf(stderr,
                         "start execution cpp=%d player=%u state=%u "
                         "scenario=%d pc=%x fault=%s\n",
                         cpp, player, state, scenario, c.pc,
                         c.fault ? c.fault : "none");
            return 1;
          }
          if (!cpp) {
            ram = m.ram;
            cmos = m.cmos;
            wanted_sound = sound;
            wanted_errors = errors;
          } else {
            const auto top = (sp - machine::kRamBase) / 8;
            if (!gsp_native_find(entry)->calls || errors != wanted_errors ||
                sound != wanted_sound || cmos != m.cmos ||
                !std::equal(m.ram.begin(), m.ram.begin() + top - 384,
                            ram.begin()) ||
                !std::equal(m.ram.begin() + top, m.ram.end(),
                            ram.begin() + top)) {
              std::fprintf(stderr,
                           "start player=%u state=%u scenario=%d sound=%d "
                           "cmos=%d trap=%d\n",
                           player, state, scenario, sound == wanted_sound,
                           cmos == m.cmos, errors == wanted_errors);
              return 1;
            }
          }
        }
        ++count;
      }
  std::printf("%u start-button processes match on CMOS, sound, player state, "
              "children and diagnostic traps\n",
              count);
  return 0;
}
