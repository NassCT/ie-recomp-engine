// IE2's records ("Infos" of the field's menu) as one page of the window (native_page.h): the cartridge's two screens, the
// totals and the two rankings. The game's side is native_records.cpp, the drawing runtime/ui/records_page.h.
#pragma once

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kRecordsRanked = 10;

enum RecordsArea : int { kRecordsBack = 1 };

struct RecordsLine {
    TeamPlayer who;  // no uid: nobody at this rank
    int rank = 0, count = 0;
};

struct RecordsView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    int hours = 0, minutes = 0;
    int friendlies = 0, challenges = 0, recruited = 0, members = 0;
    int index = 0, shirts = 0;  // in hundredths
    RecordsLine scorers[kRecordsRanked], players[kRecordsRanked];
};

bool native_records_view(RecordsView& out);

}  // namespace ntr
