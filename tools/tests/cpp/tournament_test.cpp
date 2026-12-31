// The draw of the offline tournament (runtime/src/tournament_draw.cpp), on a made-up games.dat.
#include <ntr/tournament.h>

#include <cstdio>
#include <vector>

using ntr::tournament::draw;

namespace {

int g_failed = 0;

void check(bool ok, const char* what) {
    if (!ok) std::printf("failed: %s\n", what), g_failed++;
}

struct Record {
    int opponent, level, rule = 1, half = 1, friendly = 1, flags = 0;
};

std::vector<uint8_t> file(const std::vector<Record>& records) {
    std::vector<uint8_t> out(records.size() * 48);
    for (size_t i = 0; i < records.size(); i++) {
        uint8_t* m = &out[i * 48];
        m[0] = uint8_t(records[i].opponent), m[1] = uint8_t(records[i].opponent >> 8);
        m[3] = uint8_t(records[i].level), m[0x0A] = uint8_t(records[i].rule), m[0x0C] = uint8_t(records[i].half);
        m[0x0D] = uint8_t(records[i].friendly), m[0x10] = uint8_t(records[i].flags);
    }
    return out;
}

}  // namespace

int main() {
    std::vector<Record> all = {{0, 0}, {900, 30, 2}, {901, 30, 1, 2}, {902, 30, 1, 1, 0}, {903, 30, 1, 1, 1, 1}, {904, 0}};
    const size_t odd = all.size();
    for (int level = 5; level <= 90; level += 5) all.push_back({300 + level, level});
    all.push_back({330, 33});  // a second match of a team
    const std::vector<uint8_t> games = file(all);
    std::vector<int> level_of;
    for (const Record& r : all) level_of.push_back(r.level);

    for (int team = 1; team <= 99; team++) {
        const auto rounds = draw(games, team);
        check(rounds.size() == size_t(ntr::tournament::kRounds), "three rounds at every level");
        int before = 0;
        for (const auto& r : rounds) {
            check(r.match >= odd && r.match < all.size() - 1, "only whole friendlies, one per team");
            check(level_of[r.match] > before, "each team stronger than the one before");
            check(all[r.match].opponent == r.opponent, "the opponent of the record");
            before = level_of[r.match];
        }
        for (size_t i = 1; i < rounds.size(); i++) check(rounds[i].delta > rounds[i - 1].delta, "each level above the one before");
    }
    const auto middle = draw(games, 41);
    check(middle.size() == 3 && level_of[middle[0].match] == 40 && level_of[middle[1].match] == 45 && level_of[middle[2].match] == 50, "around the team's level");
    const auto top = draw(games, 99);
    check(top.size() == 3 && level_of[top[2].match] == 90, "the strongest at the end");

    check(draw({}, 30).empty(), "no file");
    check(draw(file({{1, 10}, {2, 20}}), 30).empty(), "too few teams");
    check(draw(file({{1, 10}, {2, 20}, {3, 20}, {4, 20}}), 30).empty(), "too few levels");
    check(draw(file({{1, 10}, {2, 20}, {3, 20}, {4, 30}}), 30).size() == 3, "just enough levels");
    std::vector<uint8_t> cut = games;
    cut.resize(cut.size() - 20);
    check(draw(cut, 30).size() == 3, "a file cut in a record");
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
