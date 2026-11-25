#include "script.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace wwf {

bool InputScript::add(const std::string &spec, std::string &error)
{
    const size_t a = spec.find(',');
    const size_t b = a == std::string::npos ? a : spec.find(',', a + 1);
    if (b == std::string::npos) {
        error = "--input needs FRAME,LEN,ACTIONS: " + spec;
        return false;
    }
    Entry e;
    e.frame = std::strtol(spec.substr(0, a).c_str(), nullptr, 10);
    e.len = std::strtol(spec.substr(a + 1, b - a - 1).c_str(), nullptr, 10);
    std::string actions = spec.substr(b + 1);
    const size_t c = actions.find(',');
    if (c != std::string::npos) {
        e.period = std::strtol(actions.substr(c + 1).c_str(), nullptr, 10);
        actions.resize(c);
    }
    if (!apply_action_names(actions.c_str(), e.actions)) {
        error = "unknown action in --input " + spec + " (use up1, punch2, start1, coin1, ...)";
        return false;
    }
    entries_.push_back(e);
    return true;
}

namespace {

uint32_t mix32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

// One player's random input for a 6-frame slot: a stick direction (or none) and often one or two buttons.
uint16_t monkey_input(uint32_t seed, long slot, int player)
{
    static const uint16_t sticks[9] = {0, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_UP | BTN_LEFT, BTN_UP | BTN_RIGHT,
                                       BTN_DOWN | BTN_LEFT, BTN_DOWN | BTN_RIGHT};
    static const uint16_t buttons[5] = {BTN_PUNCH, BTN_BLOCK, BTN_SUPER_PUNCH, BTN_KICK, BTN_SUPER_KICK};
    const uint32_t r = mix32(seed ^ mix32(static_cast<uint32_t>(slot) * 2u + static_cast<uint32_t>(player)));
    uint16_t b = sticks[r % 9];
    if ((r >> 8) % 100 < 55) b |= buttons[(r >> 16) % 5];
    if ((r >> 12) % 100 < 15) b |= buttons[(r >> 24) % 5];
    return b;
}

}  // namespace

bool InputScript::set_combos(const std::string &file, const std::string &section, std::string &error)
{
    std::ifstream f(file);
    if (!f) {
        error = "cannot read " + file;
        return false;
    }
    bool in_section = false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            in_section = line == "[" + section + "]";
            continue;
        }
        if (!in_section) continue;
        std::vector<Step> combo;
        std::istringstream words(line);
        std::string w;
        while (words >> w) {
            Step s;
            std::string names = w;
            if (w.rfind("hold:", 0) == 0) {                         // hold:BUTTON:FRAMES
                const size_t c = w.find(':', 5);
                names = w.substr(5, c - 5);
                s.frames = std::atol(w.substr(c + 1).c_str());
            }
            std::istringstream parts(names);
            std::string n;
            while (std::getline(parts, n, '+')) {
                if (n == "U") s.stick_rel |= 1;
                else if (n == "D") s.stick_rel |= 2;
                else if (n == "A") s.stick_rel |= 4;
                else if (n == "T") s.stick_rel |= 8;
                else if (n == "P") s.buttons |= BTN_PUNCH;
                else if (n == "B") s.buttons |= BTN_BLOCK;
                else if (n == "SP") s.buttons |= BTN_SUPER_PUNCH;
                else if (n == "K") s.buttons |= BTN_KICK;
                else if (n == "SK") s.buttons |= BTN_SUPER_KICK;
                else {
                    error = "unknown step " + w + " in " + file;
                    return false;
                }
            }
            combo.push_back(s);
        }
        if (!combo.empty()) combos_.push_back(combo);
    }
    if (combos_.empty()) {
        error = "no combos for [" + section + "] in " + file;
        return false;
    }
    return true;
}

bool InputScript::combo_input(long frame, int p, uint16_t &out) const
{
    if (combos_.empty()) return false;
    const long rel = frame - monkey_from_, period = rel / kComboPeriod, at = rel % kComboPeriod - kComboLead;
    const uint32_t r = mix32(monkey_seed_ ^ 0x9E3779B9u ^ mix32(static_cast<uint32_t>(period) * 2u + static_cast<uint32_t>(p)));
    if (r % 100 >= 70) return false;                                // 70% of the periods play a combo
    const std::vector<Step> &combo = combos_[(r >> 8) % combos_.size()];
    const bool toward_right = (r >> 24) & 1;
    long t = 0, total = 0;
    for (const Step &s : combo) total += s.frames + kStepOff;
    if (at < 0 || at >= total + kComboLead) return false;
    out = 0;
    for (const Step &s : combo) {
        if (at < t + s.frames) {
            if (s.stick_rel & 1) out |= BTN_UP;
            if (s.stick_rel & 2) out |= BTN_DOWN;
            if (s.stick_rel & 4) out |= toward_right ? BTN_LEFT : BTN_RIGHT;
            if (s.stick_rel & 8) out |= toward_right ? BTN_RIGHT : BTN_LEFT;
            out |= s.buttons;
            return true;
        }
        t += s.frames + kStepOff;
        if (at < t) return true;                                    // released between steps
    }
    return true;                                                    // quiet after the combo
}

void InputScript::apply(long frame, ArcadeInput &in) const
{
    if (monkey_from_ >= 0 && frame >= monkey_from_)
        for (int p = 0; p < monkey_players_ && p < 2; p++) {
            uint16_t c = 0;
            if (combo_input(frame, p, c)) in.player[p] |= c;
            else in.player[p] |= monkey_input(monkey_seed_, frame / 6, p);
        }
    for (const Entry &e : entries_) {
        if (frame < e.frame || frame >= e.frame + e.len) continue;
        if (e.period > 1 && (frame - e.frame) % e.period >= (e.period + 1) / 2) continue;
        in.player[0] |= e.actions.player[0];
        in.player[1] |= e.actions.player[1];
        in.coin1 = in.coin1 || e.actions.coin1;
        in.coin2 = in.coin2 || e.actions.coin2;
        in.test = in.test || e.actions.test;
        in.service = in.service || e.actions.service;
    }
}

}  // namespace wwf
