// The hour and the weather (runtime/src/sky.h, sky_look.h), on made-up pictures. Run by tools/tests/test_sky.py.
#include <bit>
#include <cstdio>
#include <cstdlib>

#include "sky_places.h"
#include "sky_place.h"

using namespace ntr;

namespace {

int g_failed = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), g_failed++;
}

constexpr int kWide = 64, kHigh = 48;

// A match seen from above: a pitch of flat tiles behind, one character's quad, one panel in front.
struct Field {
    smooth::Frame frame;
    std::vector<uint16_t> color = std::vector<uint16_t>(kWide * kHigh, uint16_t(6 | 20 << 5 | 6 << 10));
    std::vector<uint8_t> alpha = std::vector<uint8_t>(kWide * kHigh, uint8_t(31)), sprite = std::vector<uint8_t>(kWide * kHigh);
    std::vector<uint32_t> depth = std::vector<uint32_t>(kWide * kHigh);

    static uint32_t depth_of(int z) { return uint32_t((double(z) / 6144 * 0x4000 + 0x3FFF) * 0x200); }
    void quad(int x, int y, int w, int h, int z, uint32_t attr) {
        smooth::Poly p{};
        p.first = uint32_t(frame.corners.size()), p.count = 4, p.attr = attr;
        for (const auto& [cx, cy] : {std::pair{x, y}, {x, y - h}, {x + w, y - h}, {x + w, y}}) {
            smooth::Corner c{};
            c.clip[0] = cx, c.clip[1] = cy, c.clip[2] = z, c.clip[3] = 6144;
            frame.corners.push_back(c);
        }
        frame.polys.push_back(p);
    }
    explicit Field(int scroll) {
        frame.projs.push_back({48, 0, 0, 0, 0, 64, 0, 0, 0, 0, -3, 0, 0, 0, 0, 6144});
        for (int j = 0; j < 6; j++)
            for (int i = 0; i < 6; i++) quad(-8000 + scroll + i * 3000, 8000 - j * 3000, 3000, 3000, 5856, 31u << 16);
        quad(0, 0, 1536, 2048, 2000, 31u << 16);
        for (int k = 0; k < kWide * kHigh; k++) depth[size_t(k)] = depth_of(k < kWide ? -3500 : k < 2 * kWide ? 2000 : 5856);
    }
    sky::Picture picture() { return {color.data(), alpha.data(), sprite.data(), depth.data(), kWide, kHigh, 2, false, 0xFFFFFF}; }
};

void draw(sky::Sky& s, Field& f, const sky::Look& look) {
    check(s.field_of(f.frame), "the match seen from above is found");
    s.begin_field(f.picture(), look, 100);
    s.paint_field(0, kHigh);
}
int blue(uint16_t c) { return c >> 10 & 31; }
int green(uint16_t c) { return c >> 5 & 31; }

}  // namespace

int main() {
    // The choice.
    check(!sky_choice_of("game+game").on(), "as in the game is off");
    check(!sky_look_at(sky_choice_of("game+game"), 0).any(), "off draws nothing");
    check(sky_choice_of("night+snow").hour == SkyChoice::Hour::Night && sky_choice_of("night+snow").weather == SkyChoice::Weather::Snow, "night and snow");
    const SkyChoice clock = sky_choice_of("clock");
    check(sky_look_at(clock, 2 * 60).night == 1, "2:00 is the night");
    check(!sky_look_at(clock, 13 * 60).any(), "13:00 is the day");
    check(sky_look_at(clock, 18 * 60 + 45).dusk == 1 && sky_look_at(clock, 18 * 60 + 45).night == 0, "18:45 is the evening");
    check(sky_look_at(clock, 23 * 60 + 59).night == 1 && sky_look_at(clock, 0).night == 1, "midnight has no step");

    check(sky_choice_of("cycle+storm").hour == SkyChoice::Hour::Cycle && sky_choice_of("cycle+storm").weather == SkyChoice::Weather::Storm, "cycle and storm");
    check(sky_look_at(sky_choice_of("storm"), 0).rain == 1, "a storm has rain");
    check(!sky_look_at(sky_choice_of("sun"), 0).petals && sky_look_at(sky_choice_of("sun"), 0).any(), "the sun alone draws");
    check(sky_look_at(clock, 7 * 60).dawn == 0 && sky_look_at(sky_choice_of("clock+trials"), 7 * 60).dawn == 1 && sky_look_at(sky_choice_of("clock+trials"), 18 * 60 + 45).dawn == 0 && sky_look_at(clock, 18 * 60 + 45).dawn == 0, "the morning is not an evening");
    check(sky_look_at(sky_choice_of("blizzard"), 0).snow == 1 && sky_look_at(sky_choice_of("leaves"), 0).any() && sky_look_at(sky_choice_of("clouds"), 0).any(), "the weathers under trial");
    // The weather that changes: never a step, never more than one at full; by the season, the snow in winter only.
    {
        const SkyChoice changing = sky_choice_of("changing+season");
        bool steady = true, one = true;
        float snow[2] = {}, clear = 0;
        for (int summer = 0; summer < 2; summer++) {
            sky::Look last = sky_look_at(changing, 0, summer ? 7 : 1, 1'800'000'000);
            const auto at = [&](int64_t t) {
                sky::Look now = last;
                for (int frame = 0; frame < 60; frame++) {
                    sky::Look next = sky_look_at(changing, 0, summer ? 7 : 1, t);
                    ease_look(next, now);
                    now = next;
                }
                return now;
            };
            for (int64_t t = 1'800'000'001; t < 1'800'000'000 + 86400; t++) {
                const sky::Look now = at(t);
                steady &= std::abs(now.snow - last.snow) < 0.17f && std::abs(now.lying() - last.lying()) < 0.11f && std::abs(now.rain - last.rain) < 0.17f && std::abs(now.fog - last.fog) < 0.11f;
                one &= now.lying() + now.wetness() + now.fog + now.petals < 1.01f;
                snow[summer] += now.snow, clear += !now.any();
                last = now;
            }
        }
        check(steady, "the weather changes slowly");
        check(one, "one weather at a time");
        check(snow[0] > 3600 && snow[1] == 0, "snow in winter, not in summer");
        check(clear > 3600, "the sky is clear at times");
        // Without the season: all of them in an hour, whatever the month, and never the same twice in a row.
        bool all = true, twice = false;
        for (int64_t turn = 3'000'000; turn < 3'000'600; turn += 6) {
            unsigned seen = 0;
            for (int64_t k = turn; k < turn + 6; k++) {
                seen |= 1u << int(weather_of(k, 7, false));
                twice |= weather_of(k, 7, false) == weather_of(k - 1, 7, false);
            }
            all &= std::popcount(seen) == 6;
        }
        check(all && !twice, "every weather in turn, all year");
        unsigned seen = 0;
        for (int64_t k = 0; k < 9; k++) seen |= 1u << int(weather_of(k, 7, false, true));
        check(std::popcount(seen) == 9 && !(seen & 2), "those under trial too when asked for");
    }
    // Another weather chosen: it comes in ten seconds, the hour too.
    {
        sky::Look shown = sky_look_at(sky_choice_of("rain"), 0);
        for (int frame = 0; frame < 600; frame++) {
            sky::Look next = sky_look_at(sky_choice_of("snow"), 0);
            ease_look(next, shown);
            shown = next;
            if (frame == 299) check(std::abs(shown.lying() - 0.5f) < 0.01f && std::abs(shown.wetness() - 0.5f) < 0.01f, "the ground is half of each half way");
            if (frame == 299) check(shown.snow > 0.8f && shown.rain < 0.2f, "what falls is ahead of the ground");
            if (frame == 359) check(shown.rain < 0.001f && shown.wetness() > 0.3f, "the ground is still wet when the rain stops");
        }
        check(shown.lying() > 0.999f && shown.wetness() < 0.001f && shown.snow == 1, "the new weather alone at the end");
        // From the rain to the storm, from the night to the evening: no step.
        shown = sky_look_at(sky_choice_of("night+rain"), 0);
        for (int frame = 0; frame < 300; frame++) {
            sky::Look next = sky_look_at(sky_choice_of("evening+storm"), 0);
            ease_look(next, shown);
            shown = next;
        }
        check(shown.rain == 1 && std::abs(shown.storm - 0.5f) < 0.01f, "the rain stays while the storm comes");
        check(std::abs(shown.night - 0.5f) < 0.01f && std::abs(shown.dusk - 0.5f) < 0.01f, "half night, half evening");
    }

    // The places that have a weather or an hour of their own.
    {
        const sky::Look snow = sky_look_at(sky_choice_of("night+snow"), 0);
        check(!fit_look(snow, own_sky_of("mr10b05", true, 30400), false).any(), "nothing of ours over the game's blizzard");
        check(own_sky_of("mr10b08", true, 30400).snow < own_sky_of("mr10b05", true, 30400).snow, "its snow is lighter near the school");
        check(fit_look(snow, own_sky_of("mr10b05", true, 30800), false).snow == 1, "ours once the game's is over");
        const sky::Look street = fit_look(snow, own_sky_of("mr10b03", true, 30400), false);
        check(street.night == 0 && street.snow == 1, "a street painted at night keeps its light and takes the snow");
        check(fit_look(snow, own_sky_of("mr02b91", false, 0), false).night == 0 && fit_look(snow, own_sky_of("mr02b02", false, 0), false).night == 1, "the tower at dusk, and by day");
        check(fit_look(sky_look_at(sky_choice_of("night+sun"), 0), own_sky_of("mr10b03", true, 30400), false).sun == 0, "no sun in a street painted at night");
        check(fit_look(snow, own_sky_of("mr10b05", false, 0), false).snow == 1, "IE1 has no snow of its own");
        const sky::Look rain = sky_look_at(sky_choice_of("rain"), 0);
        check(fit_look(rain, own_sky_of("mr10b01", true, 40000), true).snow == 1 && fit_look(rain, own_sky_of("mr10b01", true, 40000), false).rain == 1, "the rain that comes by itself is snow in the north, not the one asked for");
        check(fit_look(snow, own_sky_of("mr15b01", true, 80000), true).snow == 0, "no snow by itself in the south");
    }

    // The match seen from above.
    sky::Sky s;
    {
        Field f(0);
        const uint16_t before = f.color[0];
        draw(s, f, {.snow = 1});
        check(f.color[0] == before, "a panel in front is left as it is");
        long total = 0;
        for (int k = 2 * kWide; k < kWide * kHigh; k++) total += blue(f.color[size_t(k)]);
        check(total / (kWide * (kHigh - 2)) > 20, "the snow makes the grass white");
    }
    {
        Field f(0);
        s.field_of(f.frame);
        sky::Picture picture;
        picture.width = kWide, picture.height = kHigh;
        s.begin_field(picture, {.night = 1, .snow = 1}, 0);
        struct {
            Gpu3dScene::Sky sky;
            float after = 123;
        } given;
        s.describe(given.sky);
        check(given.sky.params[Gpu3dScene::Sky::kParams - ground::kMost * 12 - sky::kMostLamps * 4 - 4 - 4 - 4 + 2] > 0.5f, "what falls is before the lamps and the marks");
        const float* last = given.sky.params + Gpu3dScene::Sky::kParams - 4;
        check(given.after == 123 && last[2] > 0.5f && last[3] == 0 && given.sky.falling > 0 && !given.sky.tracks.empty(), "what the graphics card is given fits");
    }
    for (const char* name : {"blizzard", "leaves", "clouds"}) {
        Field f(0);
        const std::vector<uint16_t> before = f.color;
        draw(s, f, sky_look_at(sky_choice_of(name), 0));
        check(f.color[0] == before[0], "a panel in front is left as it is");
        s.scatter_field();
        s.fall_field(0, kHigh);
        check(f.color != before, name);
    }
    {
        Field f(0);
        draw(s, f, {.night = 1});
        check(green(f.color[kWide * (kHigh - 1)]) < 14, "the night darkens the grass");
    }
    {
        Field f(0);
        draw(s, f, {.fog = 1});
        long total = 0;
        for (int k = 2 * kWide; k < kWide * kHigh; k++) total += blue(f.color[size_t(k)]);
        check(total / (kWide * (kHigh - 2)) > 8 && total / (kWide * (kHigh - 2)) < 24, "the fog veils the grass and leaves it seen");
    }
    // A mark keeps its place in the field while the view goes, even when the view is a frame ahead of the picture. The
    // side of this field is 8000 / 6144 of half a screen to the left, so its view is that far from 0.
    const auto burnt = [&](int scroll, float late) {
        Field f(scroll);
        const std::vector<uint16_t> before = f.color;
        sky::Look look;
        look.view_x = float(8000 - scroll) / 6144 * 128 / 1.75f + late, look.view_z = float(8000) / 6144 * 96 / 1.75f + late;
        look.marks.count = 1;
        ground::Mark& mark = look.marks.of[0];
        mark.x = float(8000) / 6144 * 128 / 1.75f, mark.z = look.view_z - late, mark.width = 3.5f, mark.kind = 1, mark.left = 1;
        draw(s, f, look);
        double x = 0, y = 0;
        int n = 0;
        for (int k = 0; k < kWide * kHigh; k++)
            if (green(f.color[size_t(k)]) < green(before[size_t(k)]) - 6) x += k % kWide, y += k / kWide, n++;
        check(n > 40 && n < 1500, "the burnt grass is as large as it should be");
        return std::pair{x / n - kWide / 2, y / n - kHigh / 2};
    };
    {
        const auto [x, y] = burnt(0, 0);
        check(std::abs(x) < 4 && std::abs(y) < 4, "the burnt grass is at its place");
        const auto [x2, y2] = burnt(240, 0);  // 5 dots of the DS
        check(std::abs(x2 - x - 10) < 2 && std::abs(y2 - y) < 2, "it goes with the field");
        const auto [x3, y3] = burnt(240, 3);
        check(std::abs(x3 - x2) < 0.01 && std::abs(y3 - y2) < 0.01, "a view a frame ahead does not move it");
    }
    {
        Field f(0);
        f.frame.projs.push_back({4096, 0, 0, 0, 0, 4096, 0, 0, 0, 0, -4096, -4096, 0, 0, 0, 0});
        f.frame.polys.back().proj = 1;
        check(!s.field_of(f.frame), "a scene with a viewer is not the match seen from above");
    }

    // The footprints: a character that walks leaves some, the snow fills them again.
    sky::Tracks t;
    for (int k = 0; k <= 40; k++) t.walk({{float(k) * 0.5f, 0, 0}}, 1);
    const auto trodden = [&] {
        int n = 0;
        for (int x = 0; x < 80; x++)
            for (int z = -8; z <= 8; z++) n += t.at(float(x) * 0.25f, float(z) * 0.25f) > 0.5f;
        return n;
    };
    check(trodden() > 20, "walking leaves footprints");
    for (int k = 0; k < sky::Tracks::kSize * 12; k++) t.walk({}, 1);
    check(trodden() == 0, "new snow fills them");

    // The mist on the ground: none in a wall, some around it, a gap behind who walks.
    {
        namespace low = sky::low;
        low::Relief relief;
        relief.begin(low::Plot::around(0, 0), 0);
        for (const float z : {4.0f, 8.0f}) {
            relief.triangle({-3, 0, z}, {3, 0, z}, {3, 4, z});
            relief.triangle({-3, 0, z}, {3, 4, z}, {-3, 4, z});
        }
        relief.triangle({-3, 4, 4}, {3, 4, 4}, {3, 4, 8});
        relief.triangle({-3, 4, 4}, {3, 4, 8}, {-3, 4, 8});
        const auto at = [&](const low::MistField& m, float x, float z) {
            return m.dense()[low::Plot::at(int(x / low::Plot::kCell) - m.plot().x, int(z / low::Plot::kCell) - m.plot().z)];
        };
        low::MistField still, crossed;
        double open = 0, all = 0, had = 0;
        for (int k = 0; k <= 60; k++) {
            still.step(relief, 0.25f, k / 60.0, {-6, -6});
            crossed.step(relief, 0.25f, k / 60.0, {-6 + float(k) * 0.1f, -6});
        }
        for (const float d : still.dense()) all += d;
        check(all / double(still.dense().size()) > 0.1 && all / double(still.dense().size()) < 0.9, "there are banks and clearings");
        check(at(still, 0, 4) == 0, "no mist in a wall");
        for (float x = -3; x <= 0; x += 0.5f) had += at(still, x, -6), open += at(crossed, x, -6);
        check(open < had * 0.8, "who walks through the mist opens it");
        crossed.step(relief, 0.25f, 100, {0, 0});
        crossed.forget();
        crossed.step(relief, 0.25f, 1, {0, 0});
        check(crossed.dense().size() == still.dense().size(), "the clock may start again");
    }
    {
        const auto named = [](const char* text) {
            sky::PlaceName n{};
            for (int c = 0; c < 7; c++) n[size_t(c)] = text[c];
            return n;
        };
        const sky::PlaceName street = named("mr01b04"), room = named("mr01i08");
        sky::ShownPlace place;
        place.frame(0, street, 1);
        for (const float light : {1.0f, 0.7f, 0.3f}) place.frame(0, room, light);
        check(place.name() == street, "the street keeps its night until the picture is black");
        place.frame(0, room, 0);
        check(place.name() == room, "then the room is there");
        for (int k = 0; k < 90; k++) place.frame(0, street, 1);
        check(place.name() == street, "a place may change without a fade");
        place.frame(1, room, 1);
        check(place.name() == room, "another screen: at once");
        sky::Look rain;
        rain.night = 1, rain.rain = 1, rain.fog = 1, rain.storm = 1;
        check(rain.hour().night == 1 && rain.hour().rain == 0 && rain.hour().fog == 0, "the hour without the weather");
    }
    for (const char* place : {"mr02b02", "mr02b07", "mr10b01", "mr13b03", "mr18b02"}) {
        const size_t count = sky::lamps_of(place, true).size();
        check(count > 0 && count <= sky::kMostLamps, "the lamps of a place fit");
    }
    std::printf(g_failed ? "%d failed\n" : "ok\n", g_failed);
    return g_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
