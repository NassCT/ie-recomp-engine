// The page of IE2's friendly matches won (native_tally.h), in the place of the cartridge's scene 143 (overlay 38). Nothing to
// change there: the page counts as it does, and shows the teams besides. What it shares with the other pages is
// native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_tally.h>

#include <algorithm>
#include <array>

#include "list_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x8F;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when Kept changes

// The progress in the save, for each of the five: a word a match (rank in bits 2 to 4, the wins above), 1 once met, then
// which spots of the tree are known (64 bits).
constexpr uint32_t kProgress = moved(0x020CAD8Cu), kProgressSize = 0x54, kMet = 0x42, kKnown = 0x44;
constexpr uint32_t kSetting = moved(0x02033508u), kSettings = moved(0x020C461Cu), kVersion = moved(0x02168618u);  // (settings, "IZ_TYPE"): 0 Firestorm, 1 Blizzard
constexpr int kWho[kTallyHosts] = {1118, 1312, 1385, 1315, 1125};  // unitbase.dat, in the order of the files
constexpr size_t kSpotLine = 72;
constexpr uint32_t kSpots = 33;

struct Kept {
    uint32_t mark = 0;
    int16_t frames = 0, leaving = 0;
    int16_t chosen = 0, since = 0;  // `since`: frames on this one
    int16_t blizzard = 0, unused = 0;
};

bool wanted() { return !kIe1; }
void forget() {}
void off(const Game&) {}  // nothing waits

uint32_t progress(int host) { return kProgress + kProgressSize * uint32_t(host); }
bool met(int host) { return rd8(progress(host) + kMet) != 0; }

std::optional<Line> match_line(int host, bool blizzard, uint32_t spot) {
    std::array<char, 64> path;
    std::snprintf(path.data(), path.size(), "/data_iz/logic/" NTR_LANGUAGE "/PracticeGame%d%c.dat", host, blizzard ? 'B' : 'F');
    const std::optional<Line> l = cartridge_line(path.data(), kSpotLine, spot);
    return l && l->u8(0) == 1 ? l : std::nullopt;
}

void frame(const Game& game, const PageInput& in) {
    using enum team::Key;
    Kept p = load_kept<Kept>();
    if (p.mark != kMark) {
        p = {};
        p.mark = kMark;
        p.blizzard = game(kSetting, {kSettings, kVersion}) == 1;
        while (p.chosen < kTallyHosts - 1 && !met(p.chosen)) p.chosen++;
        if (!met(p.chosen)) p.chosen = 0;
    }
    p.chosen = int16_t(std::clamp<int>(p.chosen, 0, kTallyHosts - 1));
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    p.since = int16_t(std::clamp(p.since + 1, 0, 100));
    if (p.leaving) {
        p.leaving = int16_t(std::clamp<int>(p.leaving, 1, kFadeFrames) - 1);
        if (!p.leaving) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames) {
        const auto choose = [&](int to) {
            if (to == p.chosen || !met(to)) return;
            sound(game, list::kSoundMove);
            p.chosen = int16_t(to), p.since = 0;
        };
        if (in.area == kTallyBack || in.pressed & kB) {
            sound(game, list::kSoundBack);
            p.leaving = kFadeFrames;
            fade_out(game);
        } else if (in.area >= kTallyHost && in.area < kTallyHost + kTallyHosts) {
            choose(in.area - kTallyHost);
        } else if (in.repeated & (kUp | kDown)) {
            const int by = in.repeated & kDown ? 1 : kTallyHosts - 1;
            int to = (p.chosen + by) % kTallyHosts;
            while (to != p.chosen && !met(to)) to = (to + by) % kTallyHosts;
            choose(to);
        }
    }
    store_kept(p);
}

}  // namespace

const Page native::kTallyPage = {kScene, wanted, frame, forget, off, true};  // the map keeps the other screen

bool native_tally_view(TallyView& v) {
    if (kIe1 || !page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    const Kept p = load_kept<Kept>();
    if (p.mark != kMark) return true;
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    v.chosen = std::clamp<int>(p.chosen, 0, kTallyHosts - 1);
    const uint32_t shirt = state().shirt(0).line;
    for (int h = 0; h < kTallyHosts; h++) {
        TallyHost& host = v.hosts[h];
        host.known = met(h);
        if (const int unit = unit_of(kWho[h]); host.known && unit) {
            unit_player(*cartridge_unit(unit), shirt, host.who, h < p.frames);
            host.who.name = cartridge_unit(unit)->text(0, 32);  // the whole name
        }
        for (uint32_t i = 0; i < kSpots; i++) {
            const std::optional<Line> l = match_line(h, p.blizzard, i);
            if (!l) continue;
            const uint16_t word = rd16(progress(h) + 2 * i);
            host.matches++, host.won += word >> 5 != 0;
            if (h != v.chosen || !host.known) continue;
            TallyTeam& team = v.teams.emplace_back();
            team.known = word >> 5 || rd32(progress(h) + kKnown + i / 32 * 4) >> (i % 32) & 1;
            if (!team.known) continue;
            team.wins = word >> 5, team.rank = std::min(word >> 2 & 7, 3);
            const uint32_t number = uint32_t(l->u16(10));
            const std::vector<uint8_t> file = native_packed("/data_iz/logic/" NTR_LANGUAGE "/team", number);
            if (file.size() >= 32) team.name = Line{file.data()}.text(0, 32);
            if (int(v.teams.size()) <= p.since * 3) crest(number, team.crest);  // a few in each picture
        }
    }
    return true;
}

#else

bool native_tally_view(TallyView&) { return false; }

#endif

}  // namespace ntr
