#include "../machine_compare.h"
#include "../sound_writes.h"
#include <array>
#include <map>
#include <string_view>
namespace wwf::game {
bool register_secret(const SymbolLookup &,std::string &);
bool register_strikes(const SymbolLookup &,std::string &);
bool register_anim(const SymbolLookup &,std::string &);
bool register_moves(const SymbolLookup &,std::string &);
}
namespace {
using namespace wwf;
using namespace game;
namespace P=eq::plyr;
struct Fighter { const char *table; unsigned slot; };
constexpr Fighter roster[]={{"bret_secret_moves",0},{"razor_secret_moves",1},{"und_secret_moves",2},
    {"yok_secret_moves",3},{"shn_secret_moves",4},{"bam_secret_moves",5},{"doink_secret_moves",6},{"lex_secret_moves",8}};

uint64_t explicit_leap_calls()
{
    const auto report = native::report();
    constexpr std::string_view probe = "table_sound: explicit leap height";
    const auto offset = report.find(probe);
    return offset == std::string::npos ? 0 : std::stoull(report.substr(offset + probe.size()));
}

int change_sound_diagnostic(gsp_t *c)
{
    if (c->r[A3] == 0x211) c->r[A3] = 0x212;
    return 0;
}

struct ScratchProjection {
    struct Command { uint32_t entry, scratch; };
    gsp_t &cpu;
    uint32_t next, next_in_place;
    std::array<Command, 3> commands;
    std::array<uint32_t, 16> saved{};
    uint32_t pending{}, restored{};
    bool ordered = true;

    explicit ScratchProjection(machine::Machine &m)
        : cpu(m.cpu), next(m.symbol("_next_command")), next_in_place(m.symbol("_next_command1")),
          commands{{{m.symbol("_ani_leapatopp"), (1u << A2) | (1u << A5) | (1u << A6) |
                         (1u << A7) | (1u << A8) | (1u << A9) | (1u << A11)},
                    {m.symbol("_ani_detach"), 1u << A2},
                    {m.symbol("_ani_ifoppmode"), (1u << A2) | (1u << A11)}}}
    {}

    static void observe(void *user, uint32_t address)
    {
        auto &s = *static_cast<ScratchProjection *>(user);
        if (s.pending && (address == s.next || address == s.next_in_place)) {
            // Restore only the outgoing scratch values after the original command
            // has consumed them. Leave flags and the projected height in A3 intact.
            for (unsigned i = 0; i < s.saved.size(); ++i)
                if (s.pending & (1u << i)) s.cpu.r[i] = s.saved[i];
            s.restored |= s.pending;
            s.pending = 0;
        }
        for (const auto &command : s.commands) {
            if (address != command.entry) continue;
            s.ordered = s.ordered && !s.pending;
            std::copy_n(s.cpu.r, s.saved.size(), s.saved.begin());
            s.pending = command.scratch;
        }
    }
};

std::map<uint32_t,uint32_t> actions(gsp_t *c,uint32_t table)
{
    std::map<uint32_t,uint32_t> entries{{rd_long(c,table),0}};
    for (unsigned row=1;row<=32;++row) {
        auto pattern=rd_long(c,table+row*32);
        if (!pattern) return entries;
        const auto first=pattern;
        unsigned step=0;
        for (;step<8;++step,pattern+=32) {
            if (rd_word(c,pattern)&0x8000) {
                entries.emplace(rd_long(c,pattern+16),first);
                break;
            }
        }
        if (step==8) return {};
    }
    return {};
}
}

int check_actions()
{
    machine::Machine orig,projected,port;
    std::string error;
    const std::array<machine::Machine *, 3> builds{&orig, &projected, &port};
    for (auto *m : builds) if (!m->init("../../xlat",error)) return 2;
    const auto initial=orig.ram;
    const auto supercut = orig.symbol("__blk185#scrt_cut");
    const auto supercut_anim = orig.symbol("hrt_4_super_punch_anim");
    if (!supercut || !supercut_anim) return 2;
    unsigned cases=0,decisions=0,scripts=0,bytes=0,accepted=0,matches=0,expired=0;
    unsigned scratch_cases = 0, sound_controls = 0, fighter_calls = 0, trap_hooks = 0;
    for (const auto &fighter : roster) {
        const auto table=orig.symbol(fighter.table);
        game_ram_bytes=orig.ram.data();
        const auto entries=actions(&orig.cpu,table);
        if (entries.empty()) return 2;
        decisions+=unsigned(entries.size());
        for (const auto &[entry,pattern] : entries) {
          const unsigned ordinary = pattern ? 68 : 64;
          const unsigned extra = fighter.slot == 0 && entry == supercut ? 8 : 0;
          for (unsigned scenario = 0; scenario < ordinary + extra; ++scenario) {
            const bool control = scenario >= ordinary;
            const bool trap_hook = control && scenario - ordinary >= 6;
            const bool through_fighter = control && !trap_hook && scenario - ordinary >= 4;
            const bool stale_diagnostic = control && !through_fighter && scenario - ordinary < 2;
            const bool projected_diagnostic = control && !through_fighter && !stale_diagnostic;
            const unsigned mode = control ? ((scenario & 1) | (through_fighter ? 64 : 0)) : scenario;
            std::array<sound_bench::Output, 3> out;
            std::array<uint64_t, 3> traps{};
            uint32_t scratch = 0;
            const auto leap_calls_before = control ? explicit_leap_calls() : 0;
            for (unsigned variant = 0; variant < builds.size(); ++variant) {
                auto *m = builds[variant];
                m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
                auto &c=m->cpu; auto sym=[&](const char *n){return m->symbol(n);};
                for (unsigned reg=0;reg<32;++reg) c.r[reg]=0x27450100+reg;
                gsp_set_st(&c,mode&1 ? 0xf0000030 : 0x30);
                const auto own=sym("SPRCSTR"), other=own+eq::mproc::SPRCSIZ;
                c.r[A13]=own; c.r[A8]=own; c.r[A12]=own+eq::mproc::SPRCSIZ-128; c.r[SP]=eq::sys::STCKST;
                wr_long(&c,sym("process_ptrs")+32,other);
                for (auto who : {own,other}) {
                    wr_word(&c,who+P::ANI_SPEED,256);
                    wr_word(&c,who+P::WRESTLERNUM,who==own ? fighter.slot : mode%9);
                    wr_word(&c,who+P::PLYRNUM,mode&1); wr_word(&c,who+P::CLOSEST_NUM,1);
                    wr_word(&c,who+P::INRING,1); wr_word(&c,who+P::FACING_DIR,mode&8 ? 6 : 9);
                    wr_word(&c,who+P::NEW_FACING_DIR,mode&8 ? 6 : 9);
                    wr_long(&c,who+P::ATTACH_PROC,who==own ? other : own);
                    wr_long(&c,who+P::WHOIHIT,who==own ? other : own);
                }
                const uint32_t modes[]={P::MODE_NORMAL,P::MODE_RUNNING,P::MODE_ONGROUND,P::MODE_HEADHELD,
                                       P::MODE_BLOCK,P::MODE_INAIR,P::MODE_DEAD,P::MODE_ATTACHED};
                wr_word(&c,other+P::PLYRMODE,modes[mode%8]);
                wr_word(&c,own+P::PLYRMODE,mode&16 ? P::MODE_NORMAL : modes[(mode/2)%8]);
                wr_word(&c,own+P::ANIMODE,mode&32 ? 1u<<eq::anim::MODE_UNINT_BIT : 0);
                wr_word(&c,own+P::BUT_VAL_UP,mode&4 ? 0 : 0x1f);
                wr_word(&c,own+P::BUT_VAL_CUR,mode&8 ? 0 : 0x1f);
                wr_word(&c,own+P::CLOSEST_DIST,mode&8 ? 130 : 62);
                wr_word(&c,own+P::CLOSEST_XDIST,mode&8 ? 105 : 24);
                wr_long(&c,own+P::LAST_HEADHOLD,mode&4 ? 379 : 70); wr_long(&c,sym("PCNT"),400);
                const unsigned pad_offset=16*(mode&1);
                wr_word(&c,sym("punch_dtime1")+pad_offset,mode&2 ? 200 : 30);
                wr_word(&c,sym("powerp_dtime1")+pad_offset,mode&8 ? 190 : 25);
                wr_word(&c,sym("powerk_dtime1")+pad_offset,mode&16 ? 180 : 20);
                wr_word(&c,own+P::MOVE_DIR,mode&16 ? eq::game::MOVE_LEFT : eq::game::MOVE_RIGHT);
                wr_word(&c,sym("round_tickcount"),400);
                if (stale_diagnostic) c.r[A3] = 0x211;
                if (projected_diagnostic) wr_long(&c, other + P::OBJ_YPOS, 0x211);
                if (trap_hook && !gsp_native_register(sym("ERRORLOG"), 1, change_sound_diagnostic, "alter trap 29 input")) return 2;
                out[variant].attach(*m); sound_bench::prepare(*m);
                auto start=entry;
                if (mode>=64) {
                    start=sym("check_secret_moves");
                    c.r[A11]=table;
                    wr_word(&c,own+P::BUT_VAL_UP,0);
                    wr_word(&c,own+P::PLYRMODE,P::MODE_NORMAL);
                    wr_word(&c,own+P::ANIMODE,0);
                    const auto history=sym("wrest_joystat")+512*(mode&1);
                    unsigned steps=0;
                    while (!(rd_word(&c,pattern+steps*32)&0x8000)) {
                        const auto input=rd_word(&c,pattern+steps*32)&0xffff;
                        wr_long(&c,history+steps*32,((400-steps)<<16)|input);
                        ++steps;
                    }
                    if (steps>1) {
                        const auto window=rd_word(&c,pattern+steps*32)&0x7fff;
                        wr_word(&c,history+(steps-1)*32+16,400-window-(mode>=66));
                    }
                }
                if (through_fighter) {
                    start = sym("move_bret");
                    if (m == &port && !register_moves(sym, error)) return 2;
                }
                if (m==&port && (!register_anim(sym,error) || !register_strikes(sym,error) || !register_secret(sym,error))) return 2;
                ScratchProjection projection(*m);
                gsp_block_profile profile{nullptr, 0, &projection, ScratchProjection::observe, nullptr};
                if (m == &projected) c.block_profile = &profile;
                const auto before = c.traps;
                const bool ok = call(&c,start);
                c.block_profile = nullptr;
                if (!ok) {
                    std::fprintf(stderr,"%s %08x mode %u fault %08x %s\n",fighter.table,entry,mode,c.fault_pc,c.fault);
                    return m==&orig ? 2 : 1;
                }
                if (!projection.ordered || projection.pending || c.pc != kGspBack || c.r[SP] != eq::sys::STCKST) return 1;
                const bool animated = rd_long(&c, own + P::ANIPC) != 0;
                if (control && (!animated || rd_long(&c, own + P::ANIBASE) != supercut_anim)) {
                    std::fprintf(stderr, "Bret control %u did not start the uppercut in build %u\n", scenario, variant);
                    return 1;
                }
                traps[variant] = c.traps - before;
                scratch |= projection.restored;
                if (m==&port && (!gsp_native_find(start) || !gsp_native_find(start)->calls)) return 1;
                if (m==&orig && !control) {
                    scripts+=animated;
                    matches+=mode>=64 && mode<66 && animated;
                    expired+=mode>=66 && !animated;
                    accepted+=entry==rd_long(&c,table) && c.c;
                }
            }
            if (control && (explicit_leap_calls() - leap_calls_before != (trap_hook ? 1u : 2u) ||
                            (trap_hook && port.cpu.r[A3] != 0x212))) {
                std::fprintf(stderr, "Bret control %u did not pass the leap height or preserve the trap's change\n", scenario);
                return 1;
            }
            if (!machine_comparison::same(orig,projected,256,scratch) || !machine_comparison::same(projected,port) ||
                out[0].writes != out[1].writes || out[1].writes != out[2].writes ||
                traps[0] != traps[1] || traps[1] != traps[2] ||
                (control && traps[0] != (trap_hook ? 1u : projected_diagnostic ? 2u : 0u))) {
                std::fprintf(stderr,"%s %08x scenario %u flags %08x/%08x sounds %zu/%zu traps %llu/%llu/%llu\n",fighter.table,entry,scenario,
                    gsp_get_st(&orig.cpu),gsp_get_st(&port.cpu),out[0].writes.size(),out[2].writes.size(),
                    static_cast<unsigned long long>(traps[0]), static_cast<unsigned long long>(traps[1]),
                    static_cast<unsigned long long>(traps[2]));
                return 1;
            }
            scratch_cases += scratch != 0;
            sound_controls += (stale_diagnostic || projected_diagnostic) && !trap_hook;
            fighter_calls += through_fighter;
            trap_hooks += trap_hook;
            if (!control) { ++cases; bytes+=unsigned(out[0].writes.size()); }
          }
        }
    }
    std::printf("%u secret action cases from %u table entries, %u scripts, %u held-button matches, %u sound bytes\n",
                cases,decisions,scripts,accepted,bytes);
    std::printf("%u animations at the input deadline, %u late inputs without an animation\n",matches,expired);
    std::printf("%u live continuations matched after replacing animation scratch values; %u sound diagnostics, %u fighter calls and %u trap hooks checked\n",
                scratch_cases, sound_controls, fighter_calls, trap_hooks);
    return scripts && accepted && bytes && matches && expired && scratch_cases && sound_controls == 4 && fighter_calls == 2 && trap_hooks == 2 ? 0 : 2;
}
