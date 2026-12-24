// The rules of the save's page (runtime/src/save_rules.h), without the game.
#include <cstdio>

#include "save_rules.h"

using namespace ntr;
using namespace ntr::save;
using enum ntr::team::Key;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

void straight() {
    Page p;
    CHECK(press(p, 0, false).sound == 0 && press(p, kUp, false).sound == 0 && p.step == SaveStep::Ready);
    CHECK(press(p, kA, false).sound == list::kSoundOk && p.step == SaveStep::Writing);
    CHECK(!press(p, kA, false).leave && !press(p, kB, false).leave && p.step == SaveStep::Writing);  // never cut
    answered(p, 0, true);
    CHECK(p.started && p.step == SaveStep::Writing);
    answered(p, 1, false);
    CHECK(p.step == SaveStep::Writing);
    answered(p, 0, false);
    CHECK(p.step == SaveStep::Writing && p.started == 2);  // the file is not there yet
    on_disk(p, false, false);
    CHECK(p.step == SaveStep::Writing && !press(p, kB, false).leave);
    on_disk(p, true, false);
    CHECK(p.step == SaveStep::Saved);
    CHECK(!click(p, kSaveDo, false).leave && p.step == SaveStep::Saved);  // a double click does not leave
    CHECK(press(p, kA, false).leave && press(p, kB, false).leave && click(p, kSaveBack, false).leave);
}

void replaced() {
    Page p;
    CHECK(press(p, kA, true).sound == list::kSoundOk && p.step == SaveStep::Asking);
    CHECK(!press(p, kB, true).leave && p.step == SaveStep::Ready);
    click(p, kSaveDo, true), click(p, kSaveBack, true);
    CHECK(p.step == SaveStep::Ready);
    click(p, kSaveDo, true), click(p, kSaveDo, true);
    CHECK(p.step == SaveStep::Asking);  // a double click is no answer
    p.waited = kReadFrames, click(p, kSaveDo, true);
    CHECK(p.step == SaveStep::Writing);
    CHECK(press(p, kA | kB, true).sound == 0);
}

void refused() {
    Page p;
    press(p, kA, false);
    answered(p, -125, true);
    CHECK(p.step == SaveStep::Failed && !p.started);
    press(p, kA, true);  // the yes was given
    CHECK(p.step == SaveStep::Writing);
    answered(p, 1, true);  // the save is being read: nothing was started
    CHECK(p.step == SaveStep::Failed);
    press(p, kA, false), answered(p, 0, true), answered(p, -124, false);
    CHECK(p.step == SaveStep::Failed);
    press(p, kA, false), answered(p, 0, true), answered(p, 0, false), on_disk(p, false, true);  // the disk is full
    CHECK(p.step == SaveStep::Failed);
    press(p, kA, false), answered(p, 0, true), answered(p, 0, false), p.waited = kFileFrames, on_disk(p, false, false);
    CHECK(p.step == SaveStep::Failed);
    CHECK(press(p, kB, false).leave);
}

}  // namespace

int main() {
    straight();
    replaced();
    refused();
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
