// The rules of a match, changed (an experiment, hidden and off; docs/modding/MATCH-AI.md "Rules that can be changed").
#pragma once

#include <string>

namespace ntr {

// Per cent of the game's own rule: 100 is the original, 0 takes it out.
struct MatchRules {
    int luck = 100;        // the dice added to the power of a duel
    int elements = 100;    // what the stronger element, and a technique of his own element, give
    int tired = 100;       // what a player under 20 % of his FP loses (30 % of his power)
    int levels = 100;      // the gap of levels that lets a stronger player win without comparing the powers
    int shot_range = 100;  // from how far a player may shoot
    bool operator==(const MatchRules&) const = default;
};

// "luck 0, elements 200": what is not named stays the original. A word not known or a number out of 0..300 goes in `error`.
MatchRules match_rules_parse(const std::string& text, std::string& error);

// The two levels of a duel as the changed rule sees them: the same one ahead, by `percent` of the gap (at most 30, all the
// game looks at is a gap up to 20).
struct DuelLevels {
    int first = 0, second = 0;
};
DuelLevels match_rules_levels(int first, int second, int percent);

int match_rules_luck();             // for who reads the dice of the power formulas by himself (match_ai_hooks.cpp)
void match_rules_set_for_test(const MatchRules& rules);
void match_rules_install_hooks();  // once, before the native mods; nothing at all when no rule is changed

}  // namespace ntr
