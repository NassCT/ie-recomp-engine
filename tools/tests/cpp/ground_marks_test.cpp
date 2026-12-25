// What the techniques leave on the pitch (runtime/src/ground_marks.h), without the game.
#include <cstdio>

#include "ground_marks.h"

using namespace ntr::ground;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

struct Match {
    Ground ground;
    Moment now;
    Match() { now.play = true, now.x = 280, now.y = 620; }
    void play(int frames, float dx = 0, float dy = 0) {
        for (int k = 0; k < frames; k++) {
            now.x += dx, now.y += dy, now.clock++;
            ground.frame(now);
        }
    }
    void technique(uint32_t scene, int power, int frames = 300) {  // the clock stands still meanwhile
        now.scene = scene, now.power = power, now.play = false;
        for (int k = 0; k < frames; k++) ground.frame(now);
        now.scene = 0, now.play = true;
    }
};

void which() {
    CHECK(effect_of(100020, 57).first == Kind::Fire);    // Fire Tornado
    CHECK(effect_of(100029, 57).first == Kind::Fire);    // another team's copy
    CHECK(effect_of(100430, 79).first == Kind::Ice);     // Eternal Blizzard
    CHECK(effect_of(193440, 90).first == Kind::Ice);     // our mod
    CHECK(effect_of(100990, 120).first == Kind::Fire && effect_of(100990, 120).second == Kind::Ice);
    CHECK(effect_of(100450, 84).first == Kind::Force);   // a strong shot
    CHECK(!effect_of(100180, 21));                       // a weak one
    CHECK(!effect_of(103000, 90));                       // a save, however strong
    CHECK(effect_of(100020, 110).size > effect_of(100020, 20).size);
    CHECK(!is_technique(0) && !is_technique(10001) && !is_technique(20000) && !is_technique(120000));  // plain ones, a goal
}

void a_shot() {
    Match m;
    m.play(10);
    CHECK(!m.ground.any());
    m.technique(100020, 57);
    m.play(1);
    CHECK(!m.ground.scene().count);  // over
    Marks marks = m.ground.field(1.75f);
    CHECK(marks.count == 1 && marks.of[0].kind == 1 && marks.of[0].x == 160 && marks.of[0].strong == 1);
    for (int k = 0; k < 40; k++) m.play(1), m.play(1, 0, 8);  // the ball moves every other frame
    marks = m.ground.field(1.75f);
    CHECK(marks.count == 2 && marks.of[1].dz > 0.99f && marks.of[1].length > 170 && marks.of[1].length < 190);
    const float length = marks.of[1].length;
    m.now.held = true, m.play(100, 1, 0);  // caught: the trail stays as it is
    CHECK(m.ground.field(1.75f).of[1].length == length);
    CHECK(m.ground.field(1.75f).of[0].strong == 0 && m.ground.field(1.75f).of[0].left > 0.9f);  // three seconds: no more flames
    float before = 2;
    for (int k = 0; k < 15; k++) {  // it fades, and only fades
        m.play(100);
        const Marks now = m.ground.field(1.75f);
        if (now.count) CHECK(now.of[0].left < before), before = now.of[0].left;
    }
    m.play(200);
    CHECK(!m.ground.any());  // gone after half a minute
}

void others() {
    Match m;
    m.technique(101060, 37), m.now.held = true, m.play(60, 2, 0);  // a dribble: no trail
    CHECK(m.ground.field(1.75f).count == 1);
    m.technique(100180, 21), m.now.held = false, m.play(60, 0, 5);  // nothing for this one
    CHECK(m.ground.field(1.75f).count == 1);
    m.technique(100990, 120), m.play(1);
    CHECK(m.ground.field(1.75f).count == 3);  // one of fire, one of ice
    for (int k = 0; k < 12; k++) m.technique(102180, 70), m.play(1);
    CHECK(m.ground.field(1.75f).count == kMost);
    m.now.clock += 300, m.play(1);  // what a technique takes
    CHECK(m.ground.field(1.75f).count == kMost);
    m.now.clock -= 500, m.play(1);  // a savestate, or another match
    CHECK(!m.ground.any());
}

void a_goal() {
    Match m;
    m.technique(100020, 57), m.play(60, 0, 5);
    CHECK(m.ground.field(1.75f).count == 2);
    m.technique(120000, 0, 1);                    // it goes in; the clock stands still until the kick-off
    const auto still = [&](int frames) { m.now.scene = 0, m.now.play = true; for (int k = 0; k < frames; k++) m.ground.frame(m.now); };
    m.technique(100020, 57), still(600);       // the game shows it again
    m.now.x = 307, m.now.y = 384, still(600);  // the kick-off
    CHECK(m.ground.field(1.75f).count == 2 && m.ground.field(1.75f).of[0].left > 0.95f);  // no new one, and the trace waited
    m.play(10), m.technique(100430, 79), m.play(1);
    CHECK(m.ground.field(1.75f).count == 3);   // the match goes on
    m.technique(100020, 57), m.technique(103000, 36), m.play(1);
    CHECK(m.ground.field(1.75f).count == 4);   // a save with nothing of its own, right after the shot
}

void the_scene() {
    Match m;
    m.technique(100020, 57, 20), m.now.scene = 100020;
    CHECK(!m.ground.scene().count);  // not at once
    m.technique(100020, 57, 200), m.now.scene = 100020, m.now.play = false, m.ground.frame(m.now);
    CHECK(m.ground.scene().count == 1 && m.ground.scene().of[0].strong == 1);
}

}  // namespace

int main() {
    which(), a_shot(), others(), a_goal(), the_scene();
    if (!g_failed) std::puts("ok");
    return g_failed != 0;
}
