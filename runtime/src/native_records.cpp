// The "Records" page of IE2 (native_records.h). The game counts, with the routine its own screen calls (overlay 21); the
// page only shows. What it shares with the other pages is native_game.h, docs/features/NATIVE-SCREENS.md.
#include <ntr/native_records.h>

#include <algorithm>
#include <iterator>

#include "list_rules.h"
#include "native_game.h"

namespace ntr {

#ifdef NTR_NATIVE_SCREENS

using namespace native;

namespace {

constexpr uint32_t kScene = 0x7A;
constexpr uint32_t kMark = kept_mark(kScene, 1);  // the version goes up when Kept changes

// What the routine writes: the best scorers and the most used, eight bytes each, then the totals.
constexpr uint32_t kCount = moved(0x02085438u);  // (tables, where, 1: of the game being played)
constexpr uint32_t kClosePlayers = moved(0x0208093Cu);  // (tables): the list of players it has read, given back
constexpr size_t kPlayers = 0x50 / 2, kTotals = 0xA0 / 2, kCounted = 0xB8 / 2;

struct Kept {
    uint32_t mark = 0;
    int16_t frames = 0, leaving = 0;
    uint16_t counted[kCounted] = {};
    uint8_t byte(size_t i) const { return uint8_t(counted[kTotals + i / 2] >> (i % 2 * 8)); }
};
static_assert(sizeof(Kept::counted) <= 0x120);  // the room at kScratch

// IE2 alone has this screen; on the title's menus it counts another game, and after the story asks for it a scene waits.
bool wanted() { return !kIe1 && !rd8(save_data() + 0x1Au) && scene_now() != 0x1C && scene_now() != 0x1E; }
void forget() {}

void frame(const Game& game, const PageInput& in) {
    using enum team::Key;
    Kept p = load_kept<Kept>();
    if (p.mark != kMark) {
        p = {};
        p.mark = kMark;
        for (uint32_t i = 0; i < kCounted; i++) wr16(kScratch + 2 * i, 0);
        game(kCount, {tables(), kScratch, 1});
        game(kClosePlayers, {tables()});
        for (uint32_t i = 0; i < kCounted; i++) p.counted[i] = rd16(kScratch + 2 * i);
    }
    p.frames = int16_t(std::clamp(p.frames + 1, 0, 100));
    if (p.leaving) {
        if (p.leaving < 0 || p.leaving > kFadeFrames) p.leaving = kFadeFrames;
        if (--p.leaving == 0) {
            p.mark = 0;
            store_kept(p);
            leave_page(game, kScene, 0);
            return;
        }
    } else if (p.frames >= kFadeFrames && (in.area == kRecordsBack || in.pressed & kB)) {
        sound(game, list::kSoundBack);
        p.leaving = kFadeFrames;
        fade_out(game);
    }
    store_kept(p);
}

void off(const Game&) {}  // nothing waits

}  // namespace

const Page native::kRecordsPage = {kScene, wanted, frame, forget, off};

bool native_records_view(RecordsView& v) {
    if (kIe1 || !page_shown(kScene)) return false;
    v = {};
    v.dark = 1;
    v.theme = theme_on();
    const Kept p = load_kept<Kept>();
    if (p.mark != kMark) return true;
    v.ready = true;
    v.dark = darkness(p.frames, p.leaving);
    const uint16_t* const totals = p.counted + kTotals;
    v.hours = totals[0], v.minutes = totals[1];
    v.challenges = totals[6], v.friendlies = totals[7], v.recruited = totals[8];
    v.members = p.byte(0x12), v.index = p.byte(0x14), v.shirts = p.byte(0x15);
    int unpacked = 0;  // faces drawn for the first time: a few in each picture
    const uint32_t shirt = state().shirt(0).line;
    auto ranking = [&](const uint16_t* from, RecordsLine (&out)[kRecordsRanked]) {
        for (int i = 0; i < kRecordsRanked; i++, from += 4) {
            const int unit = unit_of(from[0]);
            if (!unit || !from[2]) break;
            unpacked += unit_player(*cartridge_unit(unit), shirt, out[i].who, unpacked < 3);
            out[i].rank = from[1], out[i].count = from[2];
        }
    };
    ranking(p.counted, v.scorers);
    ranking(p.counted + kPlayers, v.players);
    return true;
}

#else

bool native_records_view(RecordsView&) { return false; }

#endif

}  // namespace ntr
