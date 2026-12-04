#include "game/reaction_animations.h"
#include "game/game.h"
#include "game/reactions.h"
#include "xlat/eq.h"
#include <algorithm>
#include <array>

namespace wwf::game {
namespace {
namespace S = eq::sound_h;
constexpr unsigned kRosterSlots = S::W_REF + 1;

template<class Kind, unsigned Columns>
struct AnimationNames {
    Kind kind;
    std::array<const char *, kRosterSlots * Columns> scripts;
};

// The roster follows WRESTLERNUM, including the spare and referee slots.
constexpr AnimationNames<ReactionAnimation, 1> kSingleAnimations[] = {
    {ReactionAnimation::knockdown, {
        "hrt_knockdwn_anim", "rzr_knockdwn_anim", "und_knockdwn_anim",
        "yok_knockdwn_anim", "shn_knockdwn_anim", "bam_knockdwn_anim",
        "dnk_knockdwn_anim", nullptr, "lex_knockdwn_anim",
        nullptr,
    }},
    {ReactionAnimation::lose_balance, {
        "hrt_4_losebal_anim", "rzr_4_losebal_anim", "und_4_losebal_anim",
        "yok_4_losebal_anim", "shn_4_losebal_anim", "bam_4_losebal_anim",
        "dnk_4_losebal_anim", "dnk_4_losebal_anim", "lex_4_losebal_anim",
        "dnk_4_losebal_anim",
    }},
    {ReactionAnimation::quick_knee, {
        "hrt_quick_knee_hit_anim", "rzr_quick_knee_hit_anim", "und_quick_knee_hit_anim",
        "yok_quick_knee_hit_anim", "shn_quick_knee_hit_anim", "bam_quick_knee_hit_anim",
        "dnk_quick_knee_hit_anim", nullptr, "lex_quick_knee_hit_anim",
        nullptr,
    }},
    {ReactionAnimation::clothesline_fall, {
        "hrt_fall_back2_anim", "rzr_fall_back2_anim", "und_fall_back2_anim",
        "yok_fall_back2_anim", "shn_fall_back2_anim", "bam_fall_back2_anim",
        "dnk_fall_back2_anim", nullptr, "lex_fall_back2_anim",
    }},
    {ReactionAnimation::dizzy_bounce, {
        "hrt_4_bncoff_dizzy_anim", "rzr_4_bncoff_dizzy_anim", "und_4_bncoff_dizzy_anim",
        "yok_4_bncoff_dizzy_anim", "shn_4_bncoff_dizzy_anim", "bam_4_bncoff_dizzy_anim",
        "dnk_4_bncoff_dizzy_anim", "dnk_4_bncoff_dizzy_anim", "lex_4_bncoff_dizzy_anim",
        "dnk_4_bncoff_dizzy_anim",
    }},
    {ReactionAnimation::earslap_head, {
        "hrt_4_head_hit4_anim", "rzr_4_head_hit4_anim", "und_4_head_hit4_anim",
        "yok_4_head_hit4_anim", "shn_4_head_hit4_anim", "bam_4_head_hit4_anim",
        "dnk_4_head_hit4_anim", nullptr, "lex_4_head_hit4_anim",
        nullptr,
    }},
    {ReactionAnimation::buzz, {
        "hrt_get_buzz_anim", "rzr_get_buzz_anim", "und_get_buzz_anim",
        "yok_get_buzz_anim", "shn_get_buzz_anim", "bam_get_buzz_anim",
        "dnk_get_buzz_anim", nullptr, "lex_get_buzz_anim",
        nullptr,
    }},
    {ReactionAnimation::block, {
        "hrt_4_hitblock_anim", "rzr_4_hitblock_anim", "und_4_hitblock_anim",
        "yok_4_hitblock_anim", "shn_4_hitblock_anim", "bam_4_hitblock_anim",
        "dnk_4_hitblock_anim", nullptr, "lex_4_hitblock_anim",
    }},
    {ReactionAnimation::block_flail, {
        "hrt_4_hitblock2_anim", "rzr_4_hitblock2_anim", "und_4_hitblock2_anim",
        "yok_4_hitblock2_anim", "shn_4_hitblock2_anim", "bam_4_hitblock2_anim",
        "dnk_4_hitblock2_anim", nullptr, "lex_4_hitblock2_anim",
    }},
    {ReactionAnimation::turnbuckle_fall, {
        "hrt_fall_back_tbukl_anim", "rzr_fall_back_tbukl_anim", "und_fall_back_tbukl_anim",
        "yok_fall_back_anim", "shn_fall_back_tbukl_anim", "bam_fall_back_tbukl_anim",
        "dnk_fall_back_tbukl_anim", nullptr, "lex_fall_back_tbukl_anim",
    }},
    {ReactionAnimation::sanded_head, {
        "hrt_4_head_hit2s_anim", "rzr_4_head_hit2s_anim", "und_head_hit2s_anim",
        "yok_4_head_hit2s_anim", "shn_4_head_hit2s_anim", "bam_head_hit2s_anim",
        "dnk_head_hit2s_anim", nullptr, "lex_4_head_hit2s_anim",
    }},
};

// For each wrestler the first script faces up, the second covers every other direction.
constexpr AnimationNames<FacingReactionAnimation, 2> kFacingAnimations[] = {
    {FacingReactionAnimation::head_hit, {
        "hrt_2_head_hit_anim", "hrt_4_head_hit_anim",
        "rzr_2_head_hit_anim", "rzr_4_head_hit_anim",
        "und_2_head_hit_anim", "und_4_head_hit_anim",
        "yok_2_head_hit_anim", "yok_4_head_hit_anim",
        "shn_2_head_hit_anim", "shn_4_head_hit_anim",
        "bam_2_head_hit_anim", "bam_4_head_hit_anim",
        "dnk_2_head_hit_anim", "dnk_4_head_hit_anim",
        nullptr, nullptr,
        "lex_2_head_hit_anim", "lex_4_head_hit_anim",
    }},
    {FacingReactionAnimation::head_hit2, {
        "hrt_2_head_hit2_anim", "hrt_4_head_hit2_anim",
        "rzr_2_head_hit2_anim", "rzr_4_head_hit2_anim",
        "und_head_hit2_anim", "und_head_hit2_anim",
        "yok_2_head_hit2_anim", "yok_2_head_hit2_anim",
        "shn_2_head_hit2_anim", "shn_4_head_hit2_anim",
        "bam_head_hit2_anim", "bam_head_hit2_anim",
        "dnk_head_hit2_anim", "dnk_head_hit2_anim",
        nullptr, nullptr,
        "lex_2_head_hit2_anim", "lex_4_head_hit2_anim",
    }},
    {FacingReactionAnimation::head_hit3, {
        "hrt_2_head_hit3_anim", "hrt_4_head_hit3_anim",
        "rzr_2_head_hit3_anim", "rzr_4_head_hit3_anim",
        "und_2_head_hit2_anim", "und_4_head_hit2_anim",
        "yok_2_head_hit3_anim", "yok_4_head_hit3_anim",
        "shn_2_head_hit3_anim", "shn_4_head_hit3_anim",
        "bam_2_head_hit2_anim", "bam_4_head_hit2_anim",
        "dnk_2_head_hit2_anim", "dnk_4_head_hit2_anim",
        nullptr, nullptr,
        "lex_2_head_hit3_anim", "lex_4_head_hit3_anim",
        nullptr, nullptr,
    }},
    {FacingReactionAnimation::jump_kick_head, {
        "hrt_2_head_hit2_anim", "hrt_4_head_hit2_anim",
        "rzr_2_head_hit2_anim", "rzr_4_head_hit2_anim",
        "und_2_head_hit2_anim", "und_4_head_hit2_anim",
        "yok_2_head_hit2_anim", "yok_2_head_hit2_anim",
        "shn_2_head_hit3_anim", "shn_4_head_hit3_anim",
        "bam_2_head_hit2_anim", "bam_4_head_hit2_anim",
        "dnk_2_head_hit2_anim", "dnk_4_head_hit2_anim",
        "dnk_2_head_hit2_anim", "dnk_4_head_hit2_anim",
        "lex_2_head_hit2_anim", "lex_4_head_hit2_anim",
        "dnk_2_head_hit2_anim", "dnk_4_head_hit2_anim",
    }},
    {FacingReactionAnimation::knee_hit, {
        "hrt_2_knee_hit_anim", "hrt_4_knee_hit_anim",
        "rzr_2_knee_hit_anim", "rzr_4_knee_hit_anim",
        "und_2_knee_hit_anim", "und_4_knee_hit_anim",
        "yok_2_knee_hit_anim", "yok_4_knee_hit_anim",
        "shn_2_knee_hit_anim", "shn_4_knee_hit_anim",
        "bam_2_knee_hit_anim", "bam_4_knee_hit_anim",
        "dnk_2_knee_hit_anim", "dnk_2_knee_hit_anim",
        nullptr, nullptr,
        "lex_2_knee_hit_anim", "lex_4_knee_hit_anim",
        nullptr, nullptr,
    }},
    {FacingReactionAnimation::body_hit, {
        "hrt_2_body_hit_anim", "hrt_4_body_hit_anim",
        "rzr_2_body_hit_anim", "rzr_4_body_hit_anim",
        "und_2_body_hit_anim", "und_4_body_hit_anim",
        "yok_2_body_hit_anim", "yok_4_body_hit_anim",
        "shn_2_body_hit_anim", "shn_4_body_hit_anim",
        "bam_2_body_hit_anim", "bam_4_body_hit_anim",
        "dnk_4_body_hit_anim", "dnk_4_body_hit_anim",
        nullptr, nullptr,
        "lex_2_body_hit_anim", "lex_4_body_hit_anim",
    }},
};

constexpr std::array<const char *, 2 * kRosterSlots> kRunBounce = {
    "hrt_2_bncoff_anim", "hrt_4_bncoff_anim",
    "rzr_2_bncoff_anim", "rzr_4_bncoff_anim",
    "und_2_bncoff_anim", "und_4_bncoff_anim",
    "yok_2_bncoff_anim", "yok_4_bncoff_anim",
    "shn_2_bncoff_anim", "shn_4_bncoff_anim",
    "bam_2_bncoff_anim", "bam_4_bncoff_anim",
    "dnk_2_bncoff_anim", "dnk_4_bncoff_anim",
    "dnk_2_bncoff_anim", "dnk_4_bncoff_anim",
    "lex_2_bncoff_anim", "lex_4_bncoff_anim",
    "dnk_2_bncoff_anim", "dnk_4_bncoff_anim",
};

std::array<std::array<uint32_t, kRosterSlots>, static_cast<unsigned>(ReactionAnimation::count)> single_animations;
std::array<std::array<uint32_t, 2 * kRosterSlots>, static_cast<unsigned>(FacingReactionAnimation::count)> facing_animations;
std::array<uint32_t, kProjectileSplatCount> splat_animations;

template<class Table, class Kind>
auto &scripts_for(Table &tables, Kind kind)
{
    return tables[static_cast<unsigned>(kind)];
}

template<size_t Slots>
void bind_scripts(const Symbols &s, const std::array<const char *, Slots> &names,
                  std::array<uint32_t, Slots> &scripts)
{
    std::transform(names.begin(), names.end(), scripts.begin(), [&](const char *name) { return name ? s(name) : 0u; });
}
} // namespace

void bind_gate_reaction(const Symbols &s)
{
    auto &gate = scripts_for(facing_animations, FacingReactionAnimation::gate_bounce);
    bind_scripts(s, kRunBounce, gate);
    gate[2 * S::W_YOKO] = s("yok_2_bncoff_gate_anim");
    gate[2 * S::W_YOKO + 1] = s("yok_4_bncoff_gate_anim");
}

void bind_reaction_animations(const Symbols &s)
{
    for (const auto &row : kSingleAnimations) bind_scripts(s, row.scripts, scripts_for(single_animations, row.kind));
    for (const auto &row : kFacingAnimations) bind_scripts(s, row.scripts, scripts_for(facing_animations, row.kind));
    bind_scripts(s, kRunBounce, scripts_for(facing_animations, FacingReactionAnimation::run_bounce));
    bind_gate_reaction(s);

    auto &speed_head = scripts_for(facing_animations, FacingReactionAnimation::speed_kick_head);
    speed_head = scripts_for(facing_animations, FacingReactionAnimation::head_hit);
    auto &falls = scripts_for(single_animations, ReactionAnimation::fall_back);
    auto &projectile_body = scripts_for(single_animations, ReactionAnimation::projectile_body);
    const auto &body_hits = scripts_for(facing_animations, FacingReactionAnimation::body_hit);
    for (unsigned wrestler = 0; wrestler < kRosterSlots; ++wrestler) {
        falls[wrestler] = impact_animation(wrestler, ImpactAnimation::fall_back);
        projectile_body[wrestler] = body_hits[2 * wrestler + 1];
    }
    auto &speed_fall = scripts_for(single_animations, ReactionAnimation::speed_kick_fall);
    speed_fall = falls;
    for (const auto wrestler : {S::W_ADAM, S::W_REF}) {
        speed_head[2 * wrestler] = speed_head[2 * S::W_DOINK];
        speed_head[2 * wrestler + 1] = speed_head[2 * S::W_DOINK + 1];
        speed_fall[wrestler] = falls[S::W_DOINK];
    }
    auto &burn = scripts_for(single_animations, ReactionAnimation::burn);
    burn.fill(s("xxx_burn_anim"));
    burn[S::W_REF] = 0;
    splat_animations = {s("spiritsplat_anim"), s("reapersplat_anim"), s("saltsplat_anim")};
}

uint32_t reaction_animation(ReactionAnimation reaction, uint32_t wrestler)
{
    if (wrestler >= kRosterSlots) return 0;
    return scripts_for(single_animations, reaction)[wrestler];
}

uint32_t facing_reaction_animation(FacingReactionAnimation reaction, uint32_t wrestler, bool facing_up)
{
    if (wrestler >= kRosterSlots) return 0;
    return scripts_for(facing_animations, reaction)[2 * wrestler + (facing_up ? 0 : 1)];
}

uint32_t projectile_splat_animation(uint32_t slot)
{
    return splat_animations[slot];
}
} // namespace wwf::game
