// Vector geometry for the Nintendo DS console diagram on the pause menu's Controls page.
// Pure coordinate layout (no ImGui / SDL dependency) so unit tests can verify proportions,
// button coverage, non-overlapping hitboxes / callout badges, and narrow-window auto-hide.
// Matches the launcher's Binder.tsx + assets/console/ds.svg in virtual coordinates.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace ntr::ui::ds_diagram {

constexpr float kStageW = 1060.0f;
constexpr float kStageH = 660.0f;
constexpr float kConsoleDx = 230.0f;  // 600 x 660 console centred inside 1060 x 660 stage
constexpr float kSkew = 0.3249f;      // tan 18 deg, matches ui.cpp / app.css --skew

constexpr float kMinContentWidthCss = 540.0f;
constexpr float kMinContentWidthPx = 480.0f;
constexpr float kMaxStageWidthCss = 780.0f;

constexpr float kBadgeW = 204.0f;
constexpr float kBadgeH = 44.0f;
constexpr float kLeftBadgeX0 = 10.0f;
constexpr float kLeftBadgeX1 = kLeftBadgeX0 + kBadgeW;  // 214
constexpr float kRightBadgeX0 = kStageW - 10.0f - kBadgeW;  // 846
constexpr float kRightBadgeX1 = kStageW - 10.0f;            // 1050

constexpr int kButtonCount = 12;

enum class Side { Left, Right };

struct Pt {
    float x = 0.0f;
    float y = 0.0f;
};

struct Rect {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;

    constexpr float width() const { return x1 - x0; }
    constexpr float height() const { return y1 - y0; }
    constexpr float cx() const { return (x0 + x1) * 0.5f; }
    constexpr float cy() const { return (y0 + y1) * 0.5f; }

    // Strict interior overlap check (touching edges do not count as overlap when margin == 0).
    constexpr bool overlaps(const Rect& other, float margin = 0.0f) const {
        return (x0 - margin) < other.x1 && (x1 + margin) > other.x0 &&
               (y0 - margin) < other.y1 && (y1 + margin) > other.y0;
    }

    constexpr bool contains(const Rect& inner, float eps = 0.01f) const {
        return inner.x0 >= x0 - eps && inner.y0 >= y0 - eps &&
               inner.x1 <= x1 + eps && inner.y1 <= y1 + eps;
    }

    constexpr bool contains_point(Pt p, float eps = 0.01f) const {
        return p.x >= x0 - eps && p.x <= x1 + eps && p.y >= y0 - eps && p.y <= y1 + eps;
    }
};

struct SpotSpec {
    const char* key = "";
    Side side = Side::Left;
    Rect hotspot{};
    float hotspot_radius = 6.0f;
    bool circular = false;
    float row = 0.0f;
    int line_count = 0;
    std::array<Pt, 4> line{};
};

// Console hardware shapes in virtual stage coordinates (kStageW x kStageH).
inline constexpr Rect kLidVirt = {kConsoleDx + 30.0f, 8.0f, kConsoleDx + 570.0f, 308.0f};
inline constexpr Rect kTopBezelVirt = {kConsoleDx + 150.0f, 44.0f, kConsoleDx + 450.0f, 272.0f};
inline constexpr Rect kTopScreenVirt = {kConsoleDx + 174.0f, 62.0f, kConsoleDx + 426.0f, 251.0f};
inline constexpr Rect kLowerVirt = {kConsoleDx + 30.0f, 330.0f, kConsoleDx + 570.0f, 630.0f};
inline constexpr Rect kBottomBezelVirt = {kConsoleDx + 150.0f, 364.0f, kConsoleDx + 450.0f, 592.0f};
inline constexpr Rect kBottomScreenVirt = {kConsoleDx + 174.0f, 384.0f, kConsoleDx + 426.0f, 573.0f};
inline constexpr Rect kHingeVirt = {kConsoleDx + 140.0f, 300.0f, kConsoleDx + 460.0f, 340.0f};

// All 12 Nintendo DS controls in tab order: left column top-to-bottom, then right column top-to-bottom.
inline constexpr std::array<SpotSpec, kButtonCount> kSpots = {{
    // Left column (L, UP, LEFT, DOWN, RIGHT)
    {"L", Side::Left, {268.0f, 313.0f, 368.0f, 335.0f}, 9.0f, false, 284.0f, 3,
     {{{kLeftBadgeX1, 284.0f}, {318.0f, 284.0f}, {318.0f, 313.0f}, {}}}},
    {"UP", Side::Left, {312.0f, 388.0f, 340.0f, 416.0f}, 5.0f, false, 356.0f, 3,
     {{{kLeftBadgeX1, 356.0f}, {326.0f, 356.0f}, {326.0f, 388.0f}, {}}}},
    {"LEFT", Side::Left, {284.0f, 416.0f, 312.0f, 444.0f}, 5.0f, false, 430.0f, 2,
     {{{kLeftBadgeX1, 430.0f}, {284.0f, 430.0f}, {}, {}}}},
    {"DOWN", Side::Left, {312.0f, 444.0f, 340.0f, 472.0f}, 5.0f, false, 504.0f, 3,
     {{{kLeftBadgeX1, 504.0f}, {326.0f, 504.0f}, {326.0f, 472.0f}, {}}}},
    {"RIGHT", Side::Left, {340.0f, 416.0f, 368.0f, 444.0f}, 5.0f, false, 578.0f, 3,
     {{{kLeftBadgeX1, 578.0f}, {354.0f, 578.0f}, {354.0f, 444.0f}, {}}}},

    // Right column (R, X, A, B, Y, START, SELECT)
    {"R", Side::Right, {692.0f, 313.0f, 792.0f, 335.0f}, 9.0f, false, 284.0f, 3,
     {{{kRightBadgeX0, 284.0f}, {742.0f, 284.0f}, {742.0f, 313.0f}, {}}}},
    {"X", Side::Right, {717.0f, 379.0f, 751.0f, 413.0f}, 17.0f, true, 342.0f, 3,
     {{{kRightBadgeX0, 342.0f}, {734.0f, 342.0f}, {734.0f, 379.0f}, {}}}},
    {"A", Side::Right, {751.0f, 413.0f, 785.0f, 447.0f}, 17.0f, true, 398.0f, 4,
     {{{kRightBadgeX0, 398.0f}, {808.0f, 398.0f}, {808.0f, 430.0f}, {785.0f, 430.0f}}}},
    {"B", Side::Right, {717.0f, 447.0f, 751.0f, 481.0f}, 17.0f, true, 452.0f, 4,
     {{{kRightBadgeX0, 452.0f}, {794.0f, 452.0f}, {794.0f, 464.0f}, {751.0f, 464.0f}}}},
    {"Y", Side::Right, {683.0f, 413.0f, 717.0f, 447.0f}, 17.0f, true, 504.0f, 3,
     {{{kRightBadgeX0, 504.0f}, {700.0f, 504.0f}, {700.0f, 447.0f}, {}}}},
    {"START", Side::Right, {732.0f, 511.0f, 766.0f, 529.0f}, 9.0f, false, 560.0f, 4,
     {{{kRightBadgeX0, 560.0f}, {806.0f, 560.0f}, {806.0f, 520.0f}, {766.0f, 520.0f}}}},
    {"SELECT", Side::Right, {732.0f, 543.0f, 766.0f, 561.0f}, 9.0f, false, 616.0f, 4,
     {{{kRightBadgeX0, 616.0f}, {788.0f, 616.0f}, {788.0f, 552.0f}, {766.0f, 552.0f}}}},
}};

struct ControlLayout {
    const char* key = "";
    Side side = Side::Left;
    Rect hotspot{};
    float hotspot_radius = 0.0f;
    bool circular = false;
    Rect badge{};
    Rect badge_slanted{};  // horizontal bounding box including kSkew slant overhang
    int line_count = 0;
    std::array<Pt, 4> line{};
};

struct Layout {
    bool visible = false;
    float scale = 0.0f;
    Rect stage{};
    Rect lid{};
    Rect top_bezel{};
    Rect top_screen{};
    Rect lower{};
    Rect bottom_bezel{};
    Rect bottom_screen{};
    Rect hinge{};
    std::array<ControlLayout, kButtonCount> controls{};

    Pt map(float vx, float vy) const { return {stage.x0 + vx * scale, stage.y0 + vy * scale}; }
    Rect map_rect(const Rect& r) const {
        return {stage.x0 + r.x0 * scale, stage.y0 + r.y0 * scale, stage.x0 + r.x1 * scale, stage.y0 + r.y1 * scale};
    }
};

inline bool should_show(float avail_w, float u, bool is_android = false) {
    if (is_android) return false;
    if (u <= 0.0f) return false;
    return avail_w >= kMinContentWidthCss * u && avail_w >= kMinContentWidthPx;
}

inline Layout compute_layout(float avail_w, float u, float origin_x, float origin_y, bool is_android = false) {
    Layout out;
    if (!should_show(avail_w, u, is_android)) return out;
    out.visible = true;
    const float stage_w = std::min(avail_w, kMaxStageWidthCss * u);
    const float scale = stage_w / kStageW;
    const float stage_h = kStageH * scale;
    const float sx = origin_x + std::floor((avail_w - stage_w) * 0.5f);
    const float sy = origin_y;

    out.scale = scale;
    out.stage = {sx, sy, sx + stage_w, sy + stage_h};
    out.lid = out.map_rect(kLidVirt);
    out.top_bezel = out.map_rect(kTopBezelVirt);
    out.top_screen = out.map_rect(kTopScreenVirt);
    out.lower = out.map_rect(kLowerVirt);
    out.bottom_bezel = out.map_rect(kBottomBezelVirt);
    out.bottom_screen = out.map_rect(kBottomScreenVirt);
    out.hinge = out.map_rect(kHingeVirt);

    for (size_t i = 0; i < kSpots.size(); i++) {
        const SpotSpec& sp = kSpots[i];
        ControlLayout& c = out.controls[i];
        c.key = sp.key;
        c.side = sp.side;
        c.hotspot = out.map_rect(sp.hotspot);
        c.hotspot_radius = sp.hotspot_radius * scale;
        c.circular = sp.circular;

        const float bx0 = sp.side == Side::Left ? kLeftBadgeX0 : kRightBadgeX0;
        const float bx1 = sp.side == Side::Left ? kLeftBadgeX1 : kRightBadgeX1;
        const Rect bvirt = {bx0, sp.row - kBadgeH * 0.5f, bx1, sp.row + kBadgeH * 0.5f};
        c.badge = out.map_rect(bvirt);
        const float overhang = (c.badge.height() * 0.5f) * kSkew;
        c.badge_slanted = {c.badge.x0 - overhang, c.badge.y0, c.badge.x1 + overhang, c.badge.y1};

        c.line_count = sp.line_count;
        for (int k = 0; k < sp.line_count; k++) {
            c.line[size_t(k)] = out.map(sp.line[size_t(k)].x, sp.line[size_t(k)].y);
        }
    }
    return out;
}

}  // namespace ntr::ui::ds_diagram
