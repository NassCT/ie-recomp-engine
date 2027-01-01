// runtime/src/sky_effort.h on its own: compiled and run by tools/tests/test_sky_effort.py. Prints one line per failed check.
#include <cstdio>
#include <functional>

#include "sky_effort.h"

using ntr::SkyEffort;

namespace {
constexpr uint64_t kFrame = 16715000;
int g_failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) std::printf("FAIL: %s\n", what), g_failures++;
}
struct Result {
    int step = 0, changes = 0;
    float fastest = 0;  // the most the ease moved in a frame
    bool first = false;
};
// A machine whose frames take work(seconds, ease) ms.
Result run(double seconds, const std::function<double(double, float)>& work, bool may = true) {
    SkyEffort effort(2);
    Result r;
    uint64_t now = 1000000000ull;
    const uint64_t end = now + uint64_t(seconds * 1e9);
    while (now < end) {
        const uint64_t took = uint64_t(work(double(now) / 1e9 - 1, effort.ease()) * 1e6);
        now += took > kFrame ? took : kFrame;
        const float was = effort.ease();
        r.changes += effort.frame(now, took, kFrame, may);
        r.fastest = std::max(r.fastest, std::max(was - effort.ease(), effort.ease() - was));
    }
    r.step = effort.step(), r.first = effort.first();
    return r;
}
}  // namespace

int main() {
    Result r = run(60, [](double, float) { return 9.0; });
    expect(r.changes == 0 && !r.first, "a good machine: nothing changes");
    r = run(60, [](double t, float) { return t > 10 && t < 10.7 ? 60.0 : 9.0; });
    expect(r.changes == 0, "a load: nothing changes");
    r = run(60, [](double, float ease) { return 17.0 - ease * 3; });
    expect(r.step == 1 && r.changes == 1 && r.first, "one step is enough");
    r = run(60, [](double, float ease) { return 15.2 - ease * 2; });
    expect(r.step == 1 && r.first, "91 % of a frame: before the resolution, which goes down above 90");
    expect(r.fastest < 0.02f, "little by little");
    r = run(60, [](double, float ease) { return 24.0 - ease * 2; });
    expect(r.step == 2 && r.changes == 2 && !r.first, "everything is not enough: the resolution goes down then");
    r = run(60, [](double, float) { return 24.0; }, false);
    expect(r.changes == 0, "something else goes first");
    r = run(120, [](double t, float ease) { return t < 30 ? 20.0 - ease * 3 : 8.0; });
    expect(r.step == 0 && r.changes == 4, "back once the place is light");
    r = run(600, [](double, float ease) { return 18.0 - ease * 7; });
    expect(r.changes <= 13, "it does not come and go");
    if (!g_failures) std::printf("ok\n");
    return g_failures ? 1 : 0;
}
