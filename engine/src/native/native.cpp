#include "game/round_reset.h"
#include "game/cabinet_input.h"
#include "game/match_setup.h"
#include "game/match_flow.h"
#include "game/match_roster.h"
#include "game/reactions.h"
#include "game/award_icons.h"
#include "game/holds.h"
#include "game/hold_combos.h"
#include "game/headhold_moves.h"
#include "game/sliding_moves.h"
#include "game/spirit_moves.h"
#include "game/hold_specials.h"
#include "game/fast_walk.h"
#include "game/taunt.h"
#include "game/swirl_kick.h"
#include "game/flip_slam.h"
#include "game/choke_slide.h"
#include "game/coffin_finish.h"
#include "game/grab_toss.h"
#include "game/roll_uppercut.h"
#include "native/native.h"
#include "game/high_scores.h"
#include "game/decimal.h"
#include "game/cmos.h"
#include "game/palette.h"
#include "game/lifebar.h"
#include "game/getup_meter.h"
#include "game/ladder_match.h"
#include "game/mat_sounds.h"
#include "game/screen_shake.h"
#include "game/sound_port.h"
#include "game/sound_tick.h"
#include "game/crowd_tracks.h"
#include "game/charge_moves.h"
#include "game/powerup_codes.h"
#include "game/sound_effects.h"
#include "game/announcer_voice.h"
#include "game/mproc.h"
#include "game/particles.h"
#include "game/objects.h"
#include "game/display.h"
#include "game/background.h"
#include "game/wrestler_sprites.h"
#include "game/ropes.h"
#include "game/dirq.h"

#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

namespace wwf::game {
bool register_decimal(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    const auto pack = s("BINBCD"), unpack = s("BCDBIN");
    if (!error.empty()) return false;
    if (!gsp_native_register_entry(pack, [](gsp_t *c) {
            c->c = 0;
            set_result_flags(c, c->r[A0] = pack_decimal(c->r[A0]));
            return returns(c);
        }, "BINBCD") ||
        !gsp_native_register_entry(unpack, [](gsp_t *c) {
            const auto packed = c->r[A0];
            if (packed) c->c = 0;
            set_result_flags(c, c->r[A0] = unpack_decimal(packed, c->fs[1]));
            return returns(c);
        }, "BCDBIN")) {
        error = "cannot register decimal conversions";
        return false;
    }
    return true;
}

bool register_shadow_trail(const SymbolLookup &sym, std::string &error);
bool register_life_warning(const SymbolLookup &sym, std::string &error);
bool register_match_title(const SymbolLookup &sym, std::string &error);
bool register_pin_prompt(const SymbolLookup &sym, std::string &error);
bool register_award_options(const SymbolLookup &sym, std::string &error);
bool register_lifebar_depth(const SymbolLookup &sym, std::string &error);
bool register_announcer_queue(const SymbolLookup &sym, std::string &error);
bool register_match_timer(const native::SymbolLookup &sym, std::string &error);  // src/game
bool register_wrestler(const native::SymbolLookup &sym, std::string &error);
bool register_confine(const native::SymbolLookup &sym, std::string &error);
bool register_ring_out(const native::SymbolLookup &sym, std::string &error);
bool register_collision(const native::SymbolLookup &sym, std::string &error);
bool register_hits(const native::SymbolLookup &sym, std::string &error);
bool register_anim(const native::SymbolLookup &sym, std::string &error);
bool register_drone_ai(const native::SymbolLookup &sym, std::string &error);
bool register_moves(const native::SymbolLookup &sym, std::string &error);
bool register_strikes(const native::SymbolLookup &sym, std::string &error);
bool register_wrestle_leaves(const native::SymbolLookup &sym, std::string &error);
bool register_walk(const native::SymbolLookup &sym, std::string &error);
bool register_pins(const native::SymbolLookup &sym, std::string &error);
bool register_images(const native::SymbolLookup &sym, std::string &error);
bool register_climb(const native::SymbolLookup &sym, std::string &error);
bool register_camera(const native::SymbolLookup &sym, std::string &error);
bool register_screen_transition(const native::SymbolLookup &sym, std::string &error);
bool register_select_navigation(const native::SymbolLookup &sym, std::string &error);
bool register_initials_entry(const native::SymbolLookup &sym, std::string &error);
bool register_selection_wait(const native::SymbolLookup &sym, std::string &error);
bool register_select_cursor(const native::SymbolLookup &sym, std::string &error);
bool register_select_clock(const native::SymbolLookup &sym, std::string &error);
bool register_select_messages(const native::SymbolLookup &sym, std::string &error);
bool register_text_render(const native::SymbolLookup &sym, std::string &error);
bool register_object_animation(const native::SymbolLookup &sym, std::string &error);
bool register_object_strings(const native::SymbolLookup &sym, std::string &error);
bool register_screen_scale(const native::SymbolLookup &sym, std::string &error);
bool register_high_score_rows(const native::SymbolLookup &sym, std::string &error);
bool register_score_tables(const native::SymbolLookup &sym, std::string &error);
bool register_progress_ladder(const native::SymbolLookup &sym, std::string &error);
bool register_progress_effects(const native::SymbolLookup &sym, std::string &error);
bool register_progress_page(const native::SymbolLookup &sym, std::string &error);
bool register_select_misc(const native::SymbolLookup &sym, std::string &error);
bool register_fireworks(const native::SymbolLookup &sym, std::string &error);
bool register_coffin_rise(const native::SymbolLookup &sym, std::string &error);
bool register_attract_screens(const native::SymbolLookup &sym, std::string &error);
bool register_attract_bios(const native::SymbolLookup &sym, std::string &error);
bool register_screen_wipe(const native::SymbolLookup &sym, std::string &error);
bool register_dcs_logo(const native::SymbolLookup &sym, std::string &error);
bool register_channel_volume(const native::SymbolLookup &sym, std::string &error);
bool register_credit_screen(const native::SymbolLookup &sym, std::string &error);
bool register_attract_scenes(const native::SymbolLookup &sym, std::string &error);
bool register_match_choice(const native::SymbolLookup &sym, std::string &error);
bool register_match_prompt(const native::SymbolLookup &sym, std::string &error);
bool register_arena_flashes(const native::SymbolLookup &sym, std::string &error);
bool register_crowd_animation(const native::SymbolLookup &sym, std::string &error);
bool register_ladder_logos(const native::SymbolLookup &sym, std::string &error);
bool register_ladder_blocks(const native::SymbolLookup &sym, std::string &error);
bool register_ladder_scroll(const native::SymbolLookup &sym, std::string &error);
bool register_ladder(const native::SymbolLookup &sym, std::string &error);
bool register_secret(const native::SymbolLookup &sym, std::string &error);
}

namespace wwf::native {

namespace {
video::Screen *the_screen = nullptr;
}
void set_screen(video::Screen *s) { the_screen = s; }
video::Screen *screen() { return the_screen; }

namespace {
InputWordFn input_fn = nullptr;
void *input_user = nullptr;
}
void set_input_words(InputWordFn fn, void *user)
{
    input_fn = fn;
    input_user = user;
}
uint32_t in_word(gsp_t *c, int which, uint32_t board_addr)
{
    if (!input_fn || c->fs[0] != 16) return mov_ld(c, board_addr, 0);
    const uint32_t w = input_fn(input_user, which, board_addr);
    return mov(c, c->fe[0] ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w))) : (w & 0xFFFFu));
}


namespace {
Probe *probes = nullptr;
}

Probe::Probe(const char *n) : name(n), next(probes) { probes = this; }

uint64_t native_insns = 0;

Probe p_native_stopped("native/stopped at a block, original went on");

// WWF_BLK_CHECK=FILE (the translator's blocks.txt: "ADDR N" lines): native block charges checked against it; each
// wrong one is appended once to WWF_BLK_CHECK_OUT (default stderr).
namespace {
std::unordered_map<uint32_t, int32_t> load_blocks()
{
    std::unordered_map<uint32_t, int32_t> m;
    const char *path = std::getenv("WWF_BLK_CHECK");
    FILE *f = path ? std::fopen(path, "r") : nullptr;
    if (!f) return m;
    unsigned a = 0;
    int n = 0;
    while (std::fscanf(f, "%x %d", &a, &n) == 2) m[a] = n;
    std::fclose(f);
    return m;
}
const std::unordered_map<uint32_t, int32_t> &blocks_table()
{
    static const std::unordered_map<uint32_t, int32_t> m = load_blocks();
    return m;
}
}  // namespace
bool blk_checking = std::getenv("WWF_BLK_CHECK") != nullptr;
void blk_check(uint32_t block, int32_t n, uint32_t pc)
{
    static std::unordered_set<uint64_t> told;
    const auto &m = blocks_table();
    const auto it = m.find(block);
    const int32_t want = it == m.end() ? -1 : it->second;
    if (want == n || !told.insert((uint64_t)block << 32 | (uint32_t)n).second) return;
    const char *out = std::getenv("WWF_BLK_CHECK_OUT");
    FILE *f = out ? std::fopen(out, "a") : stderr;
    if (!f) return;
    std::fprintf(f, "block %08X charged %d (native entered at %08X), generated %d\n", block, n, pc, want);
    if (f != stderr) std::fclose(f);
}

bool register_all(const SymbolLookup &sym, std::string &error, bool free_play_entry)
{
    gsp_native_clear();
    return game::register_ladder_match(sym, error) && game::register_health_adjustment(sym, error) && game::register_anim(sym, error) && game::register_drone_ai(sym, error) && game::register_moves(sym, error) && game::register_strikes(sym, error) && game::register_wrestle_leaves(sym, error) && game::register_walk(sym, error) && game::register_pins(sym, error) && game::register_images(sym, error) && game::register_climb(sym, error) && game::register_match_roster(sym, error) && game::register_round_reset(sym, error) && game::register_match_setup(sym, error) && game::register_match_results(sym, error) && game::register_game_flow(sym,error) && game::register_celebration(sym,error) && game::register_champion_screen(sym,error) && game::register_secret(sym, error) &&
           game::register_camera(sym, error) && game::register_ladder(sym, error) && game::register_ladder_scroll(sym, error) && game::register_ladder_blocks(sym, error) &&
           game::register_ladder_logos(sym, error) && game::register_crowd_animation(sym, error) && game::register_arena_flashes(sym, error) &&
           game::register_dcs_logo(sym, error) && game::register_channel_volume(sym, error) && game::register_credit_screen(sym, error) && game::register_cabinet_input(sym, error, free_play_entry) &&
           game::register_attract_scenes(sym, error) && game::register_match_choice(sym, error) &&
           game::register_match_prompt(sym, error) && game::register_high_scores(sym, error) && game::register_screen_transition(sym, error) &&
game::register_rope_commands(sym, error) && game::register_rope_animation(sym, error) && game::register_rope_process(sym, error) && game::register_display_dma(sym, error) && game::register_crowd_tracks(sym, error) && game::register_process_lifecycle(sym, error) && game::register_background_blocks(sym, error) && game::register_background_scene(sym, error) && game::register_meter_process(sym, error) && game::register_match_timer(sym, error) && game::register_wrestler(sym, error) && game::register_confine(sym, error) && game::register_ring_out(sym, error) && game::register_collision(sym, error) && game::register_hits(sym, error) && game::register_getup_control(sym, error) && game::register_recovery_meter(sym, error) && game::register_game_loop(sym, error) && game::register_reactions(sym, error) && game::register_lifebar_messages(sym, error) && game::register_lifebar_sparkles(sym, error) && game::register_award_bars(sym, error) && game::register_award_dufus(sym, error) && game::register_lifebar_round_end(sym, error) && game::register_sequence_handlers(sym, error) && game::register_particle_motion(sym, error) &&
             game::register_particle_animation(sym, error) && game::register_particle_effects(sym, error) &&
             game::register_particle_eyes(sym, error) && game::register_particle_debris(sym, error) &&
             game::register_particle_sweat(sym, error) && game::register_palette_queue(sym, error) &&
             game::register_palette_lists(sym, error) && game::register_palette_cycles(sym, error) &&
             game::register_palette_fades(sym, error) && game::register_palette_allocation(sym, error) &&
             game::register_object_lists(sym, error) && game::register_screen_shake(sym, error) && register_waits(sym, error) && game::register_cmos_access(sym, error) && game::register_cabinet_credits(sym, error) && game::register_credit_panel(sym, error) && game::register_win_streaks(sym, error) && game::register_frame_interrupt(sym, error) && game::register_select_clock(sym, error) && game::register_charge_moves(sym, error) && game::register_powerup_codes(sym, error) && game::register_hold_combos(sym, error) && game::register_roll_uppercut(sym, error) &&
             game::register_sliding_moves(sym, error) && game::register_spirit_moves(sym, error) &&
             game::register_hold_specials(sym, error) && game::register_fast_walk(sym, error) &&
             game::register_taunt(sym, error) && game::register_swirl_kick(sym, error) &&
             game::register_flip_slam(sym, error) && game::register_choke_slide(sym, error) &&
             game::register_coffin_finish(sym, error) && game::register_grab_toss(sym, error) &&
             game::register_headhold_moves(sym, error) &&
             game::register_score_attract(sym, error) && game::register_announcer_voice(sym, error) && game::register_announcer_queue(sym, error) && game::register_mat_sounds(sym, error) && game::register_shadow_trail(sym, error) && game::register_decimal(sym, error) && game::register_message_motion(sym, error) && game::register_life_warning(sym, error) && game::register_match_title(sym, error) && game::register_pin_prompt(sym, error) && game::register_award_options(sym, error) && game::register_life_data(sym, error) && game::register_combo_counter(sym, error) && game::register_lifebar_depth(sym, error) && game::register_meter_display(sym, error) && game::register_meter_watch(sym, error) && game::register_bonus_message(sym, error) && game::register_sound_tick(sym, error) && game::register_select_navigation(sym, error) && game::register_initials_entry(sym, error) && game::register_selection_wait(sym, error) && game::register_select_cursor(sym, error) && game::register_select_messages(sym, error) && game::register_text_render(sym, error) && game::register_object_animation(sym, error) && game::register_object_strings(sym, error) && game::register_screen_scale(sym, error) && game::register_high_score_rows(sym, error) && game::register_score_tables(sym, error) && game::register_progress_ladder(sym, error) && game::register_progress_effects(sym, error) && game::register_progress_page(sym, error) && game::register_select_misc(sym, error) && game::register_fireworks(sym, error) && game::register_coffin_rise(sym, error) && game::register_attract_screens(sym, error) && game::register_attract_bios(sym, error) && game::register_screen_wipe(sym, error) &&
           game::register_wrestler_sprites(sym, error) &&
           game::register_award_icons(sym, error) && game::register_award_totals(sym, error) && game::register_award_display_data(sym, error) && game::register_hold_reversal(sym, error) && game::register_sound_port(sym, error) && game::register_sound_effects(sym, error);
}

std::string report(uint64_t executed)
{
    int n = 0;
    const gsp_native *list = gsp_native_list(&n);
    std::string out;
    char line[160];
    for (int i = 0; i < n; i++) {
        std::snprintf(line, sizeof line, "native %-24s ran %10llu, original ran %llu at %08X\n", list[i].name,
                      static_cast<unsigned long long>(list[i].calls), static_cast<unsigned long long>(list[i].declined),
                      static_cast<unsigned>(list[i].addr));
        out += line;
    }
    int uncovered = 0, total = 0;
    for (const Probe *p = probes; p; p = p->next) {
        total++;
        uncovered += p->hits == 0;
        std::snprintf(line, sizeof line, "  branch %-40s %10llu%s\n", p->name, static_cast<unsigned long long>(p->hits),
                      p->hits ? "" : "   <- not covered");
        out += line;
    }
    std::snprintf(line, sizeof line, "branches covered: %d of %d\n", total - uncovered, total);
    out += line;
    if (executed) {
        std::snprintf(line, sizeof line, "instructions run natively: %llu of %llu (%.1f%%)\n",
                      static_cast<unsigned long long>(native_insns), static_cast<unsigned long long>(executed),
                      100.0 * static_cast<double>(native_insns) / static_cast<double>(executed));
        out += line;
    }
    return out;
}

}  // namespace wwf::native
