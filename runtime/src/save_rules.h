// The rules of the save's page (native_save.cpp): what a button does at each step. No memory of the game here.
#pragma once

#include <cstdint>

#include <ntr/native_save.h>

#include "list_rules.h"

namespace ntr::save {

constexpr int kSoundSaved = 0x13;     // the cartridge's
constexpr int kSummaryWords = 0x80 / 4;
constexpr int kReadFrames = 30;        // the second question cannot be answered sooner: a double click does not
constexpr int kFileFrames = 600;       // the save's file is waited for this long

struct Page {
    uint32_t mark = 0;
    int16_t frames = 0, leaving = 0;
    SaveStep step = SaveStep::Ready;
    int16_t started = 0;                // 1: the game's routine was called, its end is waited for; 2: then the file's
    int16_t waited = 0;                 // frames at this step
    int16_t any = 0, damaged = 0;       // there is a save; there is one that cannot be read
    int16_t level = 0, members = 0;
    int16_t unused[3] = {};
    uint16_t walking[kSaveFaces] = {};  // who is on the field with the hero
    uint32_t summary[kSummaryWords] = {};  // of what is in the save
};

inline void go(Page& p, SaveStep step) { p.step = step, p.started = p.waited = 0; }

// `further`: the save has more than this game, is another player's or cannot be read.
inline list::Result press(Page& p, uint16_t keys, bool further) {
    using enum team::Key;
    const bool yes = keys & kA, no = !yes && keys & kB;
    if (!yes && !no) return {};
    switch (p.step) {
        case SaveStep::Ready:
        case SaveStep::Failed:
            if (no) return {list::kSoundBack, true};
            go(p, further && p.step == SaveStep::Ready ? SaveStep::Asking : SaveStep::Writing);
            return {list::kSoundOk};
        case SaveStep::Asking:
            if (yes && p.waited < kReadFrames) return {};
            go(p, yes ? SaveStep::Writing : SaveStep::Ready);
            return {yes ? list::kSoundOk : list::kSoundBack};
        case SaveStep::Writing: return {};
        case SaveStep::Saved: return {list::kSoundBack, true};
    }
    p.step = SaveStep::Ready;  // another version's savestate
    return {};
}

inline list::Result click(Page& p, int area, bool further) {
    if (area == kSaveDo) return p.step == SaveStep::Saved ? list::Result{} : press(p, team::kA, further);
    if (area == kSaveBack) return press(p, team::kB, further);
    return {};
}

// What the game's routines answer: 0 done, and only for the second one 1 not yet.
inline void answered(Page& p, int32_t result, bool starting) {
    if (result == 0 && starting) p.started = 1;
    else if (result == 0) p.started = 2, p.waited = 0;
    else if (starting || result != 1) go(p, SaveStep::Failed);
}

// The file of the save, written by another thread: only then the game is saved.
inline void on_disk(Page& p, bool written, bool refused) {
    if (written) go(p, SaveStep::Saved);
    else if (refused || p.waited >= kFileFrames) go(p, SaveStep::Failed);
}

}  // namespace ntr::save
