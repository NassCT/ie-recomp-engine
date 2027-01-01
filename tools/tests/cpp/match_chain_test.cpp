// The parts of match_chain.cpp that need no game: the techniques that may follow a shot, and where a shot passes a player.
#include "../../../runtime/src/match_chain.cpp"

#include <cstdio>

namespace ntr {  // what the installer asks for, never reached here
const Config& host_config() { std::abort(); }
bool modhooks::locked() { return true; }
}  // namespace ntr

int main() {
    int bad = 0;
    const auto check = [&](bool good, const char* what) {
        if (!good) std::fprintf(stderr, "%s\n", what), bad++;
    };
    int count = 0;
    for (uint32_t id = 0; id < 1024; id++) count += ntr::match_chain_allowed(id);
    check(count == 23, "23 techniques");
    check(ntr::match_chain_allowed(143) && !ntr::match_chain_allowed(140) && !ntr::match_chain_allowed(0), "the list");

    constexpr int32_t px = 4096;
    auto pass = ntr::match_chain_pass(300 * px, 140 * px, 300 * px, 30 * px, 318 * px, 110 * px);
    check(pass.along == 30 * px && pass.aside == 18 * px && pass.x == 300 * px && pass.y == 110 * px, "aside of the line");
    pass = ntr::match_chain_pass(300 * px, 140 * px, 300 * px, 30 * px, 300 * px, 150 * px);
    check(pass.along < 0, "behind the shooter");
    pass = ntr::match_chain_pass(0, 0, 300 * px, 400 * px, 300 * px, 400 * px);
    check(pass.along == 500 * px && pass.aside == 0, "a slanted line, its far end");
    pass = ntr::match_chain_pass(5, 5, 5, 5, 9, 9);
    check(pass.along < 0, "no line");
    if (!bad) std::puts("ok");
    return bad;
}
