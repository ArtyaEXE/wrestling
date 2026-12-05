#include "game/animation_legacy.h"
#include "game/climb.h"
#include "game/fighter_motion.h"
#include "game/move_dispatch.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include "xlat/fighter_animation.inc"

#include <cstdio>

namespace wwf::game { bool register_anim(const SymbolLookup &, std::string &); }
int check_standalone_particle_animation();
int check_standalone_crowd_animation();
int check_standalone_crowd_continuations();
int check_command_table();

namespace {
using namespace wwf;
using namespace wwf::game;
namespace N = eq::anim;
constexpr unsigned command_count = std::size(animation_abi::fighter_commands);

bool no_cpu(const gsp_t &c)
{
    return !c.frame_dispatches && !c.sync_dispatches && !c.sync_calls && !c.traps;
}

bool expected_addresses(gsp_t *c, const std::array<uint32_t, command_count> &original)
{
    for (unsigned number = 0; number < original.size(); ++number) {
        c->c = 1;
        if (animation_command_address(c, number) != original[number] || c->c) {
            std::fprintf(stderr, "Animation command %u did not retain its original address and carry\n", number);
            return false;
        }
    }
    return true;
}

bool run_supported(gsp_t *c, uint32_t fighter, uint32_t script, uint32_t image)
{
    constexpr uint32_t frame = 0xffab1230;
    wr_word(c, script, 0);
    wr_word(c, script + 16, 0x802b); // The original alternate alias for ZIP.
    wr_word(c, script + 32, N::ANI_SETSPEED);
    wr_word(c, script + 48, 0x180);
    wr_word(c, script + 64, 5);
    wr_long(c, script + 80, image);
    wr_word(c, script + 112, N::ANI_END);
    wr_long(c, image, frame);
    if (!start_fighter_animation(c, fighter, script, AnimationStart::restart)) return false;

    const auto track = fighter_track(c, fighter, FighterTrack::main);
    if (track.read(TrackWord::ticks) != 7 || track.read(TrackLong::cursor) != script + 112 ||
        track.read(TrackLong::frame) != frame || !no_cpu(*c)) return false;
    for (unsigned tick = 0; tick < 7; ++tick)
        if (!animate_wrestler1(c)) return false;
    return (track.read(TrackWord::mode) & N::MODE_END) && no_cpu(*c);
}

bool rejects(gsp_t *c, uint32_t fighter, uint32_t script, uint16_t opcode, uint32_t operand,
             uint32_t fault_pc, std::string_view reason)
{
    c->fault = nullptr;
    c->stop = 0;
    wr_word(c, script, opcode);
    wr_long(c, script + 16, operand);
    const auto sp = c->r[SP];
    return !start_fighter_animation(c, fighter, script, AnimationStart::restart) &&
        c->stop && c->fault && reason == c->fault && c->fault_pc == fault_pc && c->r[SP] == sp && no_cpu(*c);
}

int check_fighter_waits()
{
    machine::Machine player, legacy;
    std::string error;
    if (gsp_nmodules || !player.init("../../xlat", error) || !legacy.init("../../xlat", error)) return 2;
    // Use the legacy RAM layout to read and write the same FWM3 image as the reference.
    legacy.cpu.camera_ram_base = 0;
    const auto fighter_slots = player.symbol("SPRCSTR");
    if (!fighter_slots) return 2;
    auto sym = [&](const char *name) { return player.symbol(name); };
    if (!native::register_all(sym, error)) return 2;
    namespace P = eq::plyr;
    constexpr std::array results{P::MODE_NORMAL, P::MODE_CLIMBTURNBKL, P::MODE_RUNNING, P::MODE_NORMAL};
    constexpr char snapshot[] = "fighter_wait.state";
    const auto generated_wait = sym("BAM::mode_waitanim");
    if (!generated_wait) return 2;
    unsigned cases = 0;
    for (unsigned index = 0; index < results.size(); ++index) for (unsigned side : {0u, 1u}) {
        const auto exit = static_cast<FighterAnimationExit>(index);
        const auto address = sym(fighter_animation_exit_symbols[index]);
        const auto fighter = fighter_slots + side * eq::mproc::SPRCSIZ;
        if (!legacy.load_state("ladder.state") || !address) return 2;
        auto *original = &legacy.cpu;
        game_ram_bytes = legacy.ram.data();
        original->r[A13] = fighter;
        original->r[SP] = eq::sys::STCKST;
        gsp_set_st(original, 0x30);
        wr_word(original, fighter + P::WRESTLERNUM, side ? eq::sound_h::W_RAZOR : eq::sound_h::W_BRET);
        wr_word(original, fighter + P::PLYRMODE, P::MODE_WAITANIM);
        wr_word(original, fighter + P::ANIMODE, 1u << eq::anim::MODE_END_BIT);
        wr_long(original, fighter + P::CODE_ADDR, address);
        if (!legacy.save_state(snapshot) || !player.load_state(snapshot)) return 2;
        if (player.fighter_animation_exits[side] != exit) return 1;

        auto *c = &player.cpu;
        game_ram_bytes = player.ram.data();
        // Replace the imported state through the C++ producer, then check its exported address.
        wr_long(c, fighter + P::CODE_ADDR, 0);
        if (player.fighter_animation_exits[side]) return 1;
        schedule_fighter_animation_exit(c, fighter, exit);
        if (!player.save_state(snapshot) || !legacy.load_state(snapshot)) return 2;
        game_ram_bytes = legacy.ram.data();
        if (rd_long(original, fighter + P::CODE_ADDR) != address) return 1;

        game_ram_bytes = player.ram.data();
        // Overwrite only the projection. Neither caller should read it during the dispatch.
        player.fighter_motion(fighter)->activity.continuation.write(0);
        const auto character = side ? eq::sound_h::W_RAZOR : eq::sound_h::W_BRET;
        const Frame frame(c);
        const bool resumed = side ? run_move(c, generated_wait) : execute_fighter_move(c, character);
        if (!resumed ||
            rd_word(c, fighter + P::PLYRMODE) != results[index] || !no_cpu(*c)) {
            std::fprintf(stderr, "fighter continuation %u on side %u did not finish in mode %u\n",
                         index, side, results[index]);
            return 1;
        }
        ++cases;
    }
    auto *c = &player.cpu;
    const auto fighter = c->r[A13], field = fighter + P::CODE_ADDR;
    schedule_fighter_animation_exit(c, fighter, FighterAnimationExit::leave_ring);
    wr_word(c, field, 0); // Overwrite only the low half of the saved address.
    if (player.fighter_animation_exits[1] || !player.save_state(snapshot) || !player.load_state(snapshot)) return 1;
    if (resume_wait_animation(c, fighter, WaitAnimationCaller::fighter_mode) != std::optional<bool>{false} ||
        !c->stop || c->fault_pc != field || !no_cpu(*c)) return 1;
    std::printf("%u fighter continuations matched through FWM3 on both sides; invalid address rejected\n", cases);
    return 0;
}
} // namespace

int main(int argc, char **argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "particles") return check_standalone_particle_animation();
    if (argc == 2 && std::string_view(argv[1]) == "crowd") return check_standalone_crowd_animation();
    if (argc == 2 && std::string_view(argv[1]) == "crowd-continuations") return check_standalone_crowd_continuations();
    if (argc == 2 && std::string_view(argv[1]) == "fighter-waits") return check_fighter_waits();
    if (argc == 2 && std::string_view(argv[1]) == "drone") return check_command_table();
    machine::Machine m;
    std::string error;
    if (gsp_nmodules || !m.init("../../xlat", error)) {
        std::fprintf(stderr, "Standalone animation fixture: %s\n", error.c_str());
        return 2;
    }
    auto *c = &m.cpu;
    gsp_set_st(c, 0x30);
    c->trace = nullptr;
    c->r[A13] = m.symbol("SPRCSTR");
    c->r[SP] = eq::sys::STCKST;
    const auto table = m.symbol("__blk185#ani_commands"), zip = m.symbol("_ani_zip");
    const auto table_end = m.symbol("__blk185#ani_commands_end");
    if (!table || !zip || table_end - table != command_count * 32 || table < machine::kRomBase) return 2;
    std::array<uint32_t, command_count> original;
    for (unsigned n = 0; n < original.size(); ++n) original[n] = rd_long(c, table + n * 32);

    const auto first = (table - machine::kRomBase) / 8;
    if (first + sizeof(original) > m.rom.size()) return 2;
    std::fill_n(m.rom.begin() + first, sizeof(original), 0);
    m.symbols.erase("__blk185#ani_commands");
    m.symbols.erase("_ani_zip");
    if (!register_anim([&](const char *name) { return m.symbol(name); }, error)) {
        std::fprintf(stderr, "Standalone animation registration: %s\n", error.c_str());
        return 1;
    }
    if (!expected_addresses(c, original)) return 1;
    const auto fighter = c->r[A13], script = fighter + 0x1000, image = script + 128;
    if (!run_supported(c, fighter, script, image)) {
        std::fputs("A supported animation did not finish with the ROM command table erased\n", stderr);
        return 1;
    }
    if (!rejects(c, fighter, script, 0x8083, zip, script, "unsupported fighter animation opcode") ||
        !rejects(c, fighter, script, N::ANI_CODE, zip, zip, "unknown ANI_CODE callback")) {
        std::fputs("The player tried to dispatch an unsupported animation opcode or callback\n", stderr);
        return 1;
    }
    std::printf("%u animation commands retain their addresses without a ROM table; unsupported opcode and ANI_CODE stop without CPU\n",
                command_count);
    return 0;
}
