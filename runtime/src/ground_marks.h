// What the techniques leave on the pitch (docs/graphics/SKY.md, « The ground »): burnt grass, ice, torn turf. Strong for a
// few seconds, then a trace that fades. Which technique does what, and the marks of the match being played; sky.h draws them.
// Pure logic, tested alone by tools/tests/cpp/ground_marks_test.cpp.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ntr::ground {

enum class Kind : int { None = 0, Fire = 1, Ice = 2, Force = 3 };
struct Effect {
    Kind first = Kind::None, second = Kind::None;  // `second`: the other half of a technique of fire and ice
    float size = 1;
    explicit operator bool() const { return first != Kind::None; }
};

// By the number of its scene (command.dat, 0x18), which is the same on every cartridge of IE1 and IE2: 100xxx a shot,
// 101xxx a dribble, 102xxx a block, 103xxx a save. The other teams' copies of a technique end in 9.
inline Effect effect_of(uint32_t scene, int power) {
    static constexpr uint32_t kFire[] = {
        10002, 10006, 10010, 10016, 10025, 10034, 10036, 10040, 10044, 10050, 10055, 10059, 10081, 10083, 10094,  // shots
        10106, 10126, 10141, 10145,                      // dribbles
        10218, 10230, 10232, 10233, 10240, 10247,        // blocks
        10302, 10320, 10325, 10328, 10345};              // saves
    static constexpr uint32_t kIce[] = {
        10019, 10043, 10061, 10088, 10097,               // shots
        10128, 10223, 10251, 10346,
        19344};                                          // « Tornade de givre », our mod
    static constexpr uint32_t kBoth[] = {10075, 10089, 10098, 10099};
    static constexpr uint32_t kForce[] = {10203, 10219, 10220, 10229, 10235};  // blocks that shake or crush the ground
    const uint32_t row = scene / 10;
    const auto in = [&](const auto& list) { return std::find(std::begin(list), std::end(list), row) != std::end(list); };
    const float size = 0.85f + 0.4f * std::clamp(float(power) / 110.0f, 0.0f, 1.0f);
    if (in(kBoth)) return {Kind::Fire, Kind::Ice, size};
    if (in(kFire)) return {Kind::Fire, Kind::None, size};
    if (in(kIce)) return {Kind::Ice, Kind::None, size};
    // A strong shot, whatever it is made of.
    if (in(kForce) || (row / 100 == 100 && power >= 70)) return {Kind::Force, Kind::None, size};
    return {};
}
inline bool is_shot(uint32_t scene) { return scene / 1000 == 100 || scene / 10 == 19344; }
inline bool is_goal(uint32_t scene) { return scene / 10000 == 12; }
inline bool is_technique(uint32_t scene) { return (scene >= 100000 && scene < 104000) || (scene >= 190000 && scene < 200000); }

// In the units of sky.h (a player is some 14 high). Kept in this order by sky.comp.hlsl.
struct Mark {
    float x = 0, z = 0, dx = 1, dz = 0;  // where it begins, and which way it goes
    float length = 0, width = 1, kind = 0, seed = 0;
    float strong = 0, left = 0, grown = 1, none = 0;  // the flames or the frost, the trace, how much of its width is there
};
constexpr int kMost = 8;
struct Marks {
    std::array<Mark, kMost> of{};
    int count = 0;
};

constexpr int kStrong = 180, kFades = 60, kLasts = 1800;  // in the DS's frames, 60 a second

// The match's clock goes by leaps of some 300 at a technique, 30 for a second of the scoreboard: more is another moment.
constexpr int64_t kJump = 3 * 60 * 30;

// What of the match is read each frame.
struct Moment {
    uint32_t scene = 0;     // the number of the scene shown, a technique's or not, 0: none
    int power = 0;
    bool play = false;      // the match seen from above is shown
    float x = 0, y = 0;     // the ball, in pixels of the field
    bool held = false;      // somebody has it
    int64_t clock = 0;      // the scoreboard's time, 30 a second
};

class Ground {
public:
    void clear() { *this = {}; }

    void frame(const Moment& now) {
        // The match began again, or a savestate or the rewind put another moment back.
        if (now.clock < clock_ || now.clock > clock_ + kJump) kept_.clear(), rolls_ = 0, due_ = {}, goal_ = false;
        const bool runs = now.clock != clock_;
        clock_ = now.clock;
        // A goal, then the game may show the shot again with the clock stopped: what is on the pitch is enough.
        if (is_goal(now.scene)) goal_ = true, goal_clock_ = now.clock, due_ = {}, rolls_ = 0;
        if (goal_ && now.clock > goal_clock_) goal_ = false;
        if (is_technique(now.scene)) {
            if (now.scene != scene_) {
                scene_ = now.scene, shown_ = 0, effect_ = effect_of(now.scene, now.power);
                if (effect_ && !goal_) due_ = effect_, shot_ = is_shot(now.scene);  // a save shown right after does not undo it
            }
            shown_++;
            return;
        }
        scene_ = 0, effect_ = {};
        if (!now.play) return;
        if (due_) land(now);
        follow(now);
        for (Kept& k : kept_) k.age += runs || k.age < kStrong;  // the trace waits when the match does
        std::erase_if(kept_, [](const Kept& k) { return k.age >= kLasts; });
        last_x_ = now.x, last_y_ = now.y;
    }

    bool any() const { return effect_ || !kept_.empty(); }
    // For the match seen from above: places in pixels of the field, `dot` of them a unit.
    Marks field(float dot) const {
        Marks out;
        for (const Kept& k : kept_) {
            if (out.count == kMost) break;
            const float age = float(k.age);
            Mark m;
            m.x = k.x / dot, m.z = k.y / dot, m.dx = k.dx, m.dz = k.dy, m.length = k.length / dot, m.width = k.width;
            m.kind = float(int(k.kind)), m.seed = k.seed;
            m.strong = std::clamp((float(kStrong) - age) / float(kFades), 0.0f, 1.0f);
            m.left = std::clamp((float(kLasts) - age) / float(kLasts - kStrong), 0.0f, 1.0f);
            m.left = std::sqrt(m.left);  // seen for most of its time, then gone
            m.grown = 0.35f + 0.65f * std::min(1.0f, age / 14.0f);
            out.of[size_t(out.count++)] = m;
        }
        return out;
    }
    // In the scene of the technique itself, whose players are around the middle.
    Marks scene() const {
        Marks out;
        if (!effect_) return out;
        const float at = std::clamp((float(shown_) - 70) / 80, 0.0f, 1.0f);
        if (at <= 0) return out;
        for (const Kind kind : {effect_.first, effect_.second}) {
            if (kind == Kind::None) continue;
            Mark m;
            const float side = effect_.second == Kind::None ? 0.0f : out.count ? 9.0f : -9.0f;
            m.x = side, m.width = 17 * effect_.size, m.kind = float(int(kind)), m.seed = float(scene_ % 97) + float(out.count) * 31;
            m.strong = m.left = std::min(1.0f, at * 3), m.grown = 0.3f + 0.7f * at;
            out.of[size_t(out.count++)] = m;
        }
        return out;
    }

private:
    struct Kept {
        float x, y, dx, dy, length, width, seed;
        Kind kind;
        int age;
    };
    std::vector<Kept> kept_;
    Effect effect_, due_;
    uint32_t scene_ = 0;
    int shown_ = 0, rolls_ = 0, serial_ = 0;
    bool shot_ = false, goal_ = false;
    int64_t clock_ = 0, goal_clock_ = 0;
    float last_x_ = 0, last_y_ = 0, from_x_ = 0, from_y_ = 0;

    void add(const Kept& k) {
        if (kept_.size() == kMost) kept_.erase(std::max_element(kept_.begin(), kept_.end(), [](const Kept& a, const Kept& b) { return a.age < b.age; }));
        kept_.push_back(k);
    }
    // Back on the field: where the ball is.
    void land(const Moment& now) {
        for (const Kind kind : {due_.first, due_.second}) {
            if (kind == Kind::None) continue;
            const float side = due_.second == Kind::None ? 0.0f : kind == due_.first ? -9.0f : 9.0f;
            add({now.x + side, now.y, 1, 0, 0, 9.5f * due_.size, float(++serial_ * 37 % 101), kind, 0});
        }
        rolling_ = shot_ ? due_ : Effect{};
        rolls_ = shot_ ? 1 : 0;
        from_x_ = last_x_ = now.x, from_y_ = last_y_ = now.y;
        due_ = {};
    }
    // Behind a shot, a trail as far as it goes in a straight line with nobody on it.
    Effect rolling_;
    void follow(const Moment& now) {
        if (!rolls_) return;
        const float dx = now.x - from_x_, dy = now.y - from_y_, gone = std::hypot(dx, dy);
        const float step = std::hypot(now.x - last_x_, now.y - last_y_);
        if (now.held || rolls_ > 240 || step > 40) {
            rolls_ = gone < 12 && now.held && rolls_ < 40 ? rolls_ + 1 : 0;  // the shooter still has it for a moment
            return;
        }
        rolls_++;
        if (gone < 12) return;
        Kept* trail = trail_ == serial_ && !kept_.empty() ? &kept_.back() : nullptr;
        if (!trail) {
            const Kind kind = rolling_.second != Kind::None ? rolling_.second : rolling_.first;
            add({from_x_, from_y_, dx / gone, dy / gone, 0, 3.4f * rolling_.size, float(++serial_ * 37 % 101), kind, 0});
            trail_ = serial_, trail = &kept_.back();
        }
        const float along = dx * trail->dx + dy * trail->dy, off = std::fabs(dx * trail->dy - dy * trail->dx);
        if (along < trail->length - 2 || off > 6 + gone * 0.05f) return void(rolls_ = 0);  // stopped, or turned away
        trail->dx = dx / gone, trail->dy = dy / gone, trail->length = gone;
    }
    int trail_ = -1;
};

}  // namespace ntr::ground
