// runtime/src/native3d_watch.h: when the graphics card stops drawing the 3D by itself.
#include <cstdio>

#include "native3d_watch.h"

using namespace ntr::native3d;

namespace {
int g_failed = 0;
#define CHECK(expr) \
    do { \
        if (!(expr)) std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr), g_failed++; \
    } while (0)

constexpr uint64_t kSlow = 20'000'000, kFine = 8'000'000;

SlowWatch::Advice probes(SlowWatch& w, int n, uint64_t ns, int samples, uint64_t size) {
    SlowWatch::Advice last = SlowWatch::Advice::Nothing;
    for (int i = 0; i < n; i++) last = w.probe(ns, samples, size);
    return last;
}
}  // namespace

int main() {
    using Advice = SlowWatch::Advice;
    SlowWatch w;
    CHECK(probes(w, 4, kSlow, 1, 4) == Advice::Nothing);
    CHECK(w.probe(kFine, 1, 4) == Advice::Nothing);  // one good frame: the count starts over
    CHECK(probes(w, 4, kSlow, 1, 4) == Advice::Nothing);
    CHECK(w.probe(kSlow, 1, 4) == Advice::Compare);
    // Supersampling goes down one step at a time, the renderer comes after.
    w.reset();
    CHECK(probes(w, 5, kSlow, 3, 4) == Advice::LessSmoothing);
    CHECK(probes(w, 4, kSlow, 2, 4) == Advice::Nothing);
    CHECK(w.probe(kSlow, 2, 4) == Advice::LessSmoothing);
    CHECK(probes(w, 5, kSlow, 1, 4) == Advice::Compare);
    // A slower processor does not get the 3D back; it is asked again at another size.
    CHECK(w.card_stays(35.0, kSlow, 4));
    CHECK(probes(w, 50, kSlow, 1, 4) == Advice::Nothing);
    CHECK(probes(w, 5, kSlow, 1, 6) == Advice::Compare);
    CHECK(!w.card_stays(12.0, kSlow, 6));
    CHECK(w.card_stays(17.0, kSlow, 6));  // as good as equal

    CHECK(StartRecord::failed("", "0.1.68") == 0);
    CHECK(StartRecord::failed(StartRecord::write("0.1.68", 2), "0.1.68") == 2);
    CHECK(StartRecord::failed(StartRecord::write("0.1.67", 2), "0.1.68") == 0);
    CHECK(StartRecord::failed("0.1.68", "0.1.68") == 0);
    CHECK(StartRecord::failed("0.1.68 -3", "0.1.68") == 0);
    CHECK(StartRecord::failed("\x01\x02 garbage", "0.1.68") == 0);
    if (!g_failed) std::puts("native3d_watch: OK");
    return g_failed != 0;
}
