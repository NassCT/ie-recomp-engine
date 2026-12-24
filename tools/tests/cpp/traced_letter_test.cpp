// The letters of the game's font as lines (traced_letter.h), on made-up letters.
#include <cassert>
#include <cmath>
#include <string>

#include "traced_letter.h"

using namespace ntr;

static TracedLetter trace(const std::vector<std::string>& rows) {
    return trace_letter(int(rows[0].size()), int(rows.size()), [&](int x, int y) { return rows[size_t(y)][size_t(x)] == '#'; });
}

int main() {
    // A straight stroke stays one, cut square at the edges of its pixels.
    const TracedLetter bar = trace({"..#.", "..#.", "..#.", "..#."});
    assert(bar.lines.size() == 1 && bar.lines[0].square[0] && bar.lines[0].square[1]);
    for (const auto& p : bar.lines[0].at) assert(std::fabs(p.x - 2.5f) < 1e-4f);
    std::vector<uint8_t> cover(80 * 80, 0);
    draw_letter(cover, 80, 80, bar, 10, 10, 10, 0.5f);
    const auto at = [&](int x, int y) { return cover[size_t(y) * 80 + size_t(x)]; };
    assert(at(35, 11) > 200 && at(31, 11) > 200 && at(38, 48) > 200);  // to the corners of the stroke
    assert(at(28, 30) == 0 && at(42, 30) == 0 && at(35, 7) == 0 && at(35, 53) == 0);

    // A square corner is kept, and both strokes end square.
    const TracedLetter corner = trace({"#...", "#...", "#...", "####"});
    assert(corner.lines.size() == 2);
    bool there = false;
    for (const auto& line : corner.lines)
        for (const auto& p : line.at) there |= std::fabs(p.x - 0.5f) < 1e-4f && std::fabs(p.y - 3.5f) < 1e-4f;
    assert(there);

    // A ring is one closed line that stays within its pixels.
    const TracedLetter ring = trace({".##.", "#..#", "#..#", ".##."});
    assert(ring.lines.size() == 1);
    const auto& round = ring.lines[0].at;
    assert(std::hypot(round.front().x - round.back().x, round.front().y - round.back().y) < 1e-3f);
    for (const auto& p : round) assert(p.x > 0 && p.x < 4 && p.y > 0 && p.y < 4);

    // A slope has no steps: every point is close to one straight line.
    const TracedLetter slope = trace({"#.....", "#.....", ".#....", ".#....", "..#...", "..#..."});
    for (const auto& p : slope.lines[0].at) assert(std::fabs((p.x - 0.5f) * 5 - (p.y - 0.5f) * 2) < 2.2f);

    // Nothing, a dot, and a letter taken to a smaller place.
    assert(trace({"..", ".."}).lines.empty());
    assert(trace({"...", ".#.", "..."}).lines.size() == 1);
    const TracedLetter small = fit_letter(ring, 2, 1, 4, 3);
    for (const auto& p : small.lines[0].at) assert(p.x > 2 && p.x < 5 && p.y > 1 && p.y < 4);
}
