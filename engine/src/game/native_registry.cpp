#include "game/round_reset.h"
#include "game/cabinet_input.h"
#include "game/match_setup.h"
#include "game/match_flow.h"
#include "game/match_roster.h"
#include "game/reactions.h"
#include "game/award_icons.h"
#include "xlat/eq.h"
#include "game/announcer_queue.h"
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
#include "game/life_data_state.h"
#include "game/getup_meter.h"
#include "game/ladder_match.h"
#include "game/mat_sounds.h"
#include "game/match_sound_data.h"
#include "game/walk.h"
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
#include "game/native_entries.h"
#include "game/ram_access.h"

namespace wwf::game {
namespace L = eq::lifebar_asm;

uint32_t read_player_health_answer(gsp_t *c, uint32_t player, bool &answer)
{
    const auto lhs = player * L::PLT_SIZE;
    const auto address = gsp_add(c, lhs, life_data_state::life.table, 0);
    answer = address < lhs;  // the address addition sets the carry
    const auto value = rd_word(c, address + L::PLT_LIFE);
    c->r[A0] = value;
    c->r[A1] = c->fe[1] ? gsp_sext(player, c->fs[1]) : gsp_zext(player, c->fs[1]);
    set_result_flags(c, value);
    return value;
}

// The health answer pair: the Z the callers test and the address addition carry.
bool get_health_both(gsp_t *c, bool &has_health, bool &carry)
{
    has_health = read_player_health_answer(c, c->r[A1], carry) != 0;
    return true;
}

uint32_t read_player_health(gsp_t *c, uint32_t player)
{
    const auto address = gsp_add(c, player * L::PLT_SIZE, life_data_state::life.table, 0);
    const auto value = rd_word(c, address + L::PLT_LIFE);
    c->r[A0] = value;
    c->r[A1] = c->fe[1] ? gsp_sext(player, c->fs[1]) : gsp_zext(player, c->fs[1]);
    set_result_flags(c, value);
    return value;
}

// The health value stays in a0 with its flags; the answer is whether it is not zero, the Z the callers test.
bool get_health(gsp_t *c) { return read_player_health(c, c->r[A1]) != 0; }

bool check_legacy_combo_meter(gsp_t *c, uint32_t fighter)
{
    auto player = rd_word(c, fighter + eq::plyr::PLYRNUM);
    if (rd_word(c, life_data_state::life.rumble) && player == 1) {
        native::hit(life_data_state::shared);
        player = 0;
    }
    const auto meter = c->r[A14] = rd_word(c, life_data_state::life.table + player * L::PLT_SIZE + L::PLT_COMBO_SIZE);
    const auto threshold = c->r[A1] = rd_word(c, life_data_state::life.instant) ? 0u : 16u;
    if (!threshold) native::hit(life_data_state::instant);
    gsp_sub(c, meter, threshold, 0);
    return static_cast<int32_t>(meter) >= static_cast<int32_t>(threshold);
}

// The answer is the signed GE of the meter against the threshold (the callers test it the other way round for
// "below the threshold").
bool check_combo_meter(gsp_t *c) { return check_legacy_combo_meter(c, c->r[A8]); }

namespace {
void publish_ladder_comparison(gsp_t *c, LadderPosition &position)
{
    position.current = saved_register_value(c, position.current);
    c->r[A14] = position.current;
    const bool equal = position.current == position.last;
    gsp_sub(c, position.current, position.last, 0);
    c->c = equal;
}
}

bool final_ladder_match(gsp_t *c)
{
    auto position = read_ladder_position(c);
    publish_ladder_comparison(c, position);
    return final_ladder_match(position);
}

bool eight_on_one(gsp_t *c)
{
    auto position = read_ladder_position(c);
    if (position.belt) publish_ladder_comparison(c, position);
    else {
        set_result_flags(c, c->r[A14] = 0);
        c->c = 0;
    }
    return eight_on_one(position);
}

bool register_ladder_match(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_ladder_match(s);
    const auto final = s("is_final_match"), eight = s("is_8_on_1");
    if (!error.empty()) return false;
    if (!game::register_native_entry(final, [](gsp_t *c) { final_ladder_match(c); return returns(c); }, "is_final_match") ||
        !game::register_native_entry(eight, [](gsp_t *c) { eight_on_one(c); return returns(c); }, "is_8_on_1")) {
        error = "cannot register ladder match queries";
        return false;
    }
    return true;
}

namespace {
void publish_award(gsp_t *c, uint32_t wrestler, uint32_t award, AwardScope scope)
{
    auto &r = c->r;
    const auto a8 = saved_register_value(c, r[A8]);
    const auto a9 = saved_register_value(c, r[A9]);
    const auto number = rd_word(c, wrestler + eq::plyr::PLYRNUM);
    gsp_sub(c, number, 2, 0);
    if (const auto counter = read_award_counter(c, number, wrestler, award, scope)) {
        r[A10] = counter->address;
        const auto total = gsp_add(c, counter->previous, counter->increment, 0);
        write_raw(c, counter->address, 8, total);
    }
    r[A8] = a8;
    set_result_flags(c, r[A9] = a9);
}

template <AwardScope Scope>
int award_entry(gsp_t *c)
{
    publish_award(c, c->r[A0], c->r[A10], Scope);
    return returns(c);
}
}

bool add_round_icons(gsp_t *c)
{
    publish_award(c, c->r[A0], c->r[A10], AwardScope::round);
    return true;
}

bool credit_wrestler(gsp_t *c, uint32_t wrestler, uint32_t award, AwardScope scope)
{
    const auto a0 = saved_register_value(c, c->r[A0]);
    const auto a10 = saved_register_value(c, c->r[A10]);
    publish_award(c, wrestler, award, scope);
    c->r[A10] = a10;
    set_result_flags(c, c->r[A0] = a0);
    return true;
}

bool register_award_icons(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_award_icons(s);
    const auto round = s("round_award"), match = s("match_award");
    if (!error.empty()) return false;
    if (!game::register_native(round, 1, award_entry<AwardScope::round>, "round_award") ||
        !game::register_native(match, 1, award_entry<AwardScope::match>, "match_award")) {
        error = "cannot register award icons";
        return false;
    }
    return true;
}

namespace {
native::Probe direct_hold_reversal("hold reversal: checked without the caller stack word");

bool publish_hold_reversal(gsp_t *c, bool direct, bool &reversed)
{
    auto &r = c->r;
    const auto wrestler = r[A13];
    const auto input = read_hold_reversal(c, wrestler);
    r[A0] = input.punch;
    r[A1] = input.punch_and_kick;
    r[A2] = input.total;
    gsp_sub(c, input.total, 18, 0);
    if (input.enough_presses()) set_result_flags(c, r[A14] = input.immobilize);
    if (!input.can_reverse()) {
        c->c = 0;
        reversed = false;
        return true;
    }

    set_result_flags(c, r[A0] = reverse_hold(c, wrestler));
    r[A14] = 32;
    if (!(direct ? stop_generated_endless_sound(c) : call_cpp<stop_endless_sound>(c))) return false;
    c->c = 1;
    reversed = true;
    return true;
}
}

// The answer as a value; the carry stays published for the original caller.
bool check_hold_reversal_answer(gsp_t *c, bool &reversed) { return publish_hold_reversal(c, false, reversed); }

bool check_hold_reversal(gsp_t *c)
{
    bool reversed;
    return check_hold_reversal_answer(c, reversed);
}

// The caller reads the carry: true when the reversal happened. `reversed` is that answer, and the
// return value stays "the flow continues".
bool check_move_hold_reversal(gsp_t *c, bool &reversed)
{
    if (c->running_slice != GSP_DIRECT_TASK || c->trace || c->block_profile)
        return call_cpp<check_hold_reversal_answer>(c, {}, 1, reversed);
    native::hit(direct_hold_reversal);
    return publish_hold_reversal(c, true, reversed);
}

// The address-based entry only needs the continuation: the carry stays set for the original caller.
bool check_move_hold_reversal(gsp_t *c)
{
    bool reversed;
    return check_move_hold_reversal(c, reversed);
}

namespace {
int hold_reversal_entry(gsp_t *c) { return check_hold_reversal(c) ? returns(c) : 1; }
}

bool register_hold_reversal(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_endless_sound(s);
    const auto entry = s("bozo_check");
    if (!error.empty()) return false;
    if (!game::register_native(entry, 1, hold_reversal_entry, "bozo_check")) {
        error = "cannot register hold reversal";
        return false;
    }
    return true;
}

namespace {
native::Probe direct_mat_sound("mat sound: sent directly from game task");

bool play_mat_sound(gsp_t *c, MatSound sound, bool direct)
{
    const auto cue = mat_sound_cue(sound);
    const auto play_command = [c, direct](uint32_t command) {
        if (direct) return play_sound_from_input_task(c, command);
        set_result_flags(c, c->r[A0] = command);
        return call_cpp<play_sound_effect>(c);
    };
    if (sound == MatSound::walk) {
        if (!direct) c->r[A0] = walking_sound(0);
        const auto beam = rd_word(c, eq::gsp::HCOUNT);
        set_result_flags(c, beam);
        c->r[A1] = gsp_srl(c, beam, 1);
        const auto command = walking_sound(beam);
        if (!direct && !(beam & 1)) {
            c->r[A0] = command;
            return call_cpp<play_sound_effect>(c);
        }
        return play_command(command);
    }
    if (cue.leading_command && !play_command(cue.leading_command)) return false;
    // With a direct entry the cue's return word is absent, so include it in the draw's offset.
    const auto offset = draw_zero_to(c, 2, direct ? 64 : 32) * 16;
    const auto address = direct ? cue.variant_table + offset : gsp_add(c, cue.variant_table, offset, 0);
    return play_command(sound_data::read_clip(c, cue.clips, cue.variant_table, address));
}

template <MatSound Sound>
int mat_sound_entry(gsp_t *c) { return play_mat_sound(c, Sound, false) ? returns(c) : 1; }
}

bool call_mat_sound(gsp_t *c, MatSound sound)
{
    if (c->running_slice != GSP_DIRECT_TASK || c->trace || c->block_profile || c->r[A3] == 0x211)
        return call_cpp<play_mat_sound>(c, {}, 1, sound, false);
    native::hit(direct_mat_sound);
    return play_mat_sound(c, sound, true);
}

bool play_walk_step(gsp_t *c, WalkDirections &directions)
{
    const Frame caller(c);
    c->r[A3] = directions.movement;
    c->r[A4] = directions.facing;
    const bool ok = call_mat_sound(c, MatSound::walk);
    directions = {c->r[A3], c->r[A4]};
    return ok;
}

bool register_mat_sounds(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    bind_mat_sounds(s);
    const auto landing = s("SMALL_BOUNCE"), step = s("SMALL_RUN");
    const auto impact = s("HIT_THE_MAT"), walk = s("WALK_SOUND");
    if (!error.empty()) return false;
    if (!game::register_native_entry(impact, mat_sound_entry<MatSound::heavy_landing>, "HIT_THE_MAT") ||
        !game::register_native_entry(walk, mat_sound_entry<MatSound::walk>, "WALK_SOUND") ||
        !game::register_native_entry(landing, mat_sound_entry<MatSound::bounce>, "SMALL_BOUNCE") ||
        !game::register_native_entry(step, mat_sound_entry<MatSound::run>, "SMALL_RUN")) {
        error = "cannot register mat sounds";
        return false;
    }
    return true;
}

bool register_decimal(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    const auto pack = s("BINBCD"), unpack = s("BCDBIN");
    if (!error.empty()) return false;
    if (!game::register_native_entry(pack, [](gsp_t *c) {
            c->c = 0;
            set_result_flags(c, c->r[A0] = pack_decimal(c->r[A0]));
            return returns(c);
        }, "BINBCD") ||
        !game::register_native_entry(unpack, [](gsp_t *c) {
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
    game::clear_natives();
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
    const gsp_native *list = game::native_list(&n);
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
