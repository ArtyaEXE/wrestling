// Scripted input: "--input FRAME,LEN,ACTIONS[,PERIOD]" holds ACTIONS (e.g. punch1+up1, coin1) for frames
// [FRAME, FRAME+LEN); with PERIOD > 1 they are pressed for the first half of every PERIOD frames.
#pragma once
#include <string>
#include <vector>

#include "input.h"

namespace wwf {

class InputScript {
public:
    // Parses one "FRAME,LEN,ACTIONS" spec. Returns false (with a message) if it is malformed.
    bool add(const std::string &spec, std::string &error);
    // Merges the scripted actions for this frame into `in`.
    void apply(long frame, ArcadeInput &in) const;
    bool empty() const { return entries_.empty(); }
    // "--monkey SEED FROM PLAYERS": from frame FROM on, players 1..PLAYERS (1 or 2) get pseudo-random sticks and
    // buttons, a new choice every 6 frames. A pure function of (seed, frame, player): the same in every run, so
    // runs with and without native code stay comparable while the game wanders through many moves.
    void set_monkey(uint32_t seed, long from, int players)
    {
        monkey_seed_ = seed;
        monkey_from_ = from;
        monkey_players_ = players;
    }

    // "--combos FILE SECTION": the monkey also plays real move inputs - the combos of SECTION (a wrestler module) in
    // FILE (tools/combos.py: engine/scenarios/combos.txt). Every kComboPeriod frames, most of the time, one combo
    // replaces the random input of each monkey player: each step pressed kStepOn frames then released kStepOff
    // ("hold:BUTTON:N" holds it N frames); "toward" / "away" are a coin toss between right and left. Still a pure
    // function of (seed, frame, player).
    bool set_combos(const std::string &file, const std::string &section, std::string &error);

    static constexpr long kComboPeriod = 160, kStepOn = 2, kStepOff = 2, kComboLead = 8;

private:
    // One step of a combo: stick (relative: up, down, away, toward bits 1, 2, 4, 8) and buttons (BTN_* values),
    // pressed `frames` frames.
    struct Step {
        uint16_t stick_rel = 0, buttons = 0;
        long frames = kStepOn;
    };
    // The combo input of player p at this frame, if a combo plays then (true; `out` = its buttons).
    bool combo_input(long frame, int p, uint16_t &out) const;
    std::vector<std::vector<Step>> combos_;
    uint32_t monkey_seed_ = 0;
    long monkey_from_ = -1;
    int monkey_players_ = 0;
    struct Entry {
        long frame, len, period = 0;
        ArcadeInput actions;
    };
    std::vector<Entry> entries_;
};

}  // namespace wwf
