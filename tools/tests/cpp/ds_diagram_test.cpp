// Geometry unit tests for runtime/ui/ds_diagram.h (Nintendo DS controls diagram, roadmap 2.4).
// Verifies all 12 DS buttons, zero hotspot / badge / shell overlaps, strict stage containment,
// leader line endpoints and screen clearance, and narrow-window / Android auto-hide.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

#include "ds_diagram.h"

namespace {

int g_failed = 0;

void check(bool cond, const char* what) {
    if (cond) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    g_failed++;
}

bool segment_intersects_rect_interior(ntr::ui::ds_diagram::Pt a, ntr::ui::ds_diagram::Pt b,
                                      const ntr::ui::ds_diagram::Rect& r) {
    // All leader segments are axis-aligned; test strict interior intersection.
    const float eps = 0.05f;
    const float sx0 = std::min(a.x, b.x), sx1 = std::max(a.x, b.x);
    const float sy0 = std::min(a.y, b.y), sy1 = std::max(a.y, b.y);
    return sx1 > r.x0 + eps && sx0 < r.x1 - eps && sy1 > r.y0 + eps && sy0 < r.y1 - eps;
}

bool point_on_rect_boundary(ntr::ui::ds_diagram::Pt p, const ntr::ui::ds_diagram::Rect& r) {
    const float eps = 0.25f;
    const bool in_x = p.x >= r.x0 - eps && p.x <= r.x1 + eps;
    const bool in_y = p.y >= r.y0 - eps && p.y <= r.y1 + eps;
    if (!in_x || !in_y) return false;
    return std::fabs(p.x - r.x0) <= eps || std::fabs(p.x - r.x1) <= eps ||
           std::fabs(p.y - r.y0) <= eps || std::fabs(p.y - r.y1) <= eps;
}

void verify_layout(float avail_w, float u, float ox, float oy, const char* tag) {
    using namespace ntr::ui::ds_diagram;
    const Layout lay = compute_layout(avail_w, u, ox, oy, false);
    if (!lay.visible) {
        std::fprintf(stderr, "FAIL: expected visible layout for %s (avail=%.1f u=%.2f)\n", tag, avail_w, u);
        g_failed++;
        return;
    }

    // Stage must sit inside available width and preserve virtual aspect ratio.
    check(lay.stage.x0 >= ox - 0.01f && lay.stage.x1 <= ox + avail_w + 0.01f,
          "stage fits horizontally inside content region");
    check(std::fabs(lay.stage.height() / lay.stage.width() - kStageH / kStageW) < 1e-4f,
          "stage preserves virtual aspect ratio");

    // Console parts inside stage, screens inside bezels, bezels inside shells.
    check(lay.stage.contains(lay.lid), "lid inside stage");
    check(lay.stage.contains(lay.lower), "lower shell inside stage");
    check(lay.stage.contains(lay.hinge), "hinge inside stage");
    check(lay.lid.contains(lay.top_bezel), "top bezel inside lid");
    check(lay.top_bezel.contains(lay.top_screen), "top screen inside top bezel");
    check(lay.lower.contains(lay.bottom_bezel), "bottom bezel inside lower shell");
    check(lay.bottom_bezel.contains(lay.bottom_screen), "bottom screen inside bottom bezel");
    check(!lay.lid.overlaps(lay.lower), "lid and lower shell do not overlap");

    // All 12 DS buttons covered, unique, 5 left and 7 right, sorted top to bottom per column.
    static const char* const kExpected[kButtonCount] = {
        "L", "UP", "LEFT", "DOWN", "RIGHT", "R", "X", "A", "B", "Y", "START", "SELECT"};
    std::set<std::string> seen;
    int left_count = 0, right_count = 0;
    float prev_left_y = -1e9f, prev_right_y = -1e9f;

    for (int i = 0; i < kButtonCount; i++) {
        const ControlLayout& c = lay.controls[size_t(i)];
        seen.insert(c.key);
        check(c.hotspot.width() > 0.0f && c.hotspot.height() > 0.0f, "hotspot has positive size");
        check(c.badge.width() > 0.0f && c.badge.height() > 0.0f, "badge has positive size");
        check(lay.stage.contains(c.hotspot), "hotspot inside stage");
        check(lay.stage.contains(c.badge_slanted), "slanted badge inside stage");

        // Strict top-to-bottom order per column.
        if (c.side == Side::Left) {
            left_count++;
            check(c.badge.cy() > prev_left_y, "left badges sorted top-to-bottom");
            prev_left_y = c.badge.cy();
        } else {
            right_count++;
            check(c.badge.cy() > prev_right_y, "right badges sorted top-to-bottom");
            prev_right_y = c.badge.cy();
        }

        // Slanted callout badge must stay clear of console shell and hinge.
        check(!c.badge_slanted.overlaps(lay.lid), "badge clear of upper lid");
        check(!c.badge_slanted.overlaps(lay.lower), "badge clear of lower shell");
        check(!c.badge_slanted.overlaps(lay.hinge), "badge clear of hinge");

        // Hotspot must stay clear of screens, bezels, and hinge cylinder.
        check(!c.hotspot.overlaps(lay.top_bezel), "hotspot clear of top bezel");
        check(!c.hotspot.overlaps(lay.top_screen), "hotspot clear of top screen");
        check(!c.hotspot.overlaps(lay.bottom_bezel), "hotspot clear of bottom bezel");
        check(!c.hotspot.overlaps(lay.bottom_screen), "hotspot clear of bottom screen");
        check(!c.hotspot.overlaps(lay.hinge), "hotspot clear of hinge");

        // Leader line checks: starts at inner badge edge, ends on hotspot boundary, stays inside stage,
        // orthogonal segments, never crosses either DS screen.
        check(c.line_count >= 2 && c.line_count <= 4, "leader line has 2..4 points");
        const float want_x = c.side == Side::Left ? c.badge.x1 : c.badge.x0;
        check(std::fabs(c.line[0].x - want_x) < 0.25f && std::fabs(c.line[0].y - c.badge.cy()) < 0.25f,
              "leader line starts at inner edge of callout badge");
        check(point_on_rect_boundary(c.line[size_t(c.line_count - 1)], c.hotspot),
              "leader line terminates on hotspot boundary");
        for (int k = 0; k < c.line_count; k++) {
            check(lay.stage.contains_point(c.line[size_t(k)]), "leader point inside stage");
            if (k > 0) {
                const Pt a = c.line[size_t(k - 1)], b = c.line[size_t(k)];
                const bool orthogonal = std::fabs(a.x - b.x) < 0.05f || std::fabs(a.y - b.y) < 0.05f;
                check(orthogonal, "leader line segment is orthogonal");
                check(!segment_intersects_rect_interior(a, b, lay.top_screen), "leader line clears top screen");
                check(!segment_intersects_rect_interior(a, b, lay.bottom_screen), "leader line clears bottom screen");
            }
        }
    }

    check(int(seen.size()) == kButtonCount, "all 12 DS button keys are distinct");
    for (const char* key : kExpected) {
        check(seen.count(key) == 1, "expected DS button key present");
    }
    check(left_count == 5 && right_count == 7, "5 controls on left column and 7 on right column");

    // Zero pairwise overlaps across all 12 hotspots and all 12 slanted callout badges.
    for (int i = 0; i < kButtonCount; i++) {
        for (int j = i + 1; j < kButtonCount; j++) {
            const ControlLayout& a = lay.controls[size_t(i)];
            const ControlLayout& b = lay.controls[size_t(j)];
            check(!a.hotspot.overlaps(b.hotspot), "hotspots do not overlap pairwise");
            check(!a.badge_slanted.overlaps(b.badge_slanted), "slanted badges do not overlap pairwise");
            if (a.side == b.side) {
                const float dy = std::fabs(a.badge.cy() - b.badge.cy()) - (a.badge.height() + b.badge.height()) * 0.5f;
                check(dy >= 2.0f * lay.scale, "same-column badges maintain positive vertical gap");
            }
        }
    }
}

}  // namespace

int main() {
    using namespace ntr::ui::ds_diagram;

    // 1. Narrow windows and Android auto-hide cleanly.
    check(!should_show(539.0f, 1.0f, false), "hides when avail_w < U(540)");
    check(!should_show(378.0f, 0.65f, false), "hides on narrow stacked 512x768 window despite low g_u");
    check(!should_show(479.0f, 0.80f, false), "hides below minimum screen pixel width");
    check(!should_show(0.0f, 1.0f, false), "hides on zero width");
    check(!should_show(800.0f, 0.0f, false), "hides on invalid zero scale");
    check(!should_show(900.0f, 1.0f, true), "always hides on Android");
    check(!compute_layout(400.0f, 0.7f, 20.0f, 40.0f, false).visible, "compute_layout marks narrow window invisible");
    check(!compute_layout(900.0f, 1.0f, 20.0f, 40.0f, true).visible, "compute_layout marks Android invisible");

    // 2. Wide desktop / handheld pause menu viewports: all geometry invariants hold.
    verify_layout(540.0f, 1.00f, 40.0f, 100.0f, "exact-threshold-540");
    verify_layout(575.0f, 0.68f, 32.0f, 90.0f, "960x540");
    verify_layout(628.0f, 0.81f, 28.0f, 80.0f, "800x600");
    verify_layout(767.0f, 0.90f, 48.0f, 120.0f, "1280x720");
    verify_layout(803.0f, 1.03f, 24.0f, 110.0f, "1024x768-offscreen");
    verify_layout(1150.0f, 1.36f, 64.0f, 160.0f, "1920x1080");
    verify_layout(1530.0f, 1.81f, 80.0f, 200.0f, "2560x1440");

    if (g_failed) return 1;
    std::printf("ok\n");
    return 0;
}
