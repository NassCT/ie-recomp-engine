// The pause menu's preview of the picture (runtime/include/ntr/display_preview.h) and the display settings
// taken away (runtime/src/config.cpp, migrate_display). Compiled and run by tools/tests/test_display_page.py.
// Prints one line per failed check and exits with 1 if any failed.
#include <ntr/common.h>
#include <ntr/display_preview.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace {
std::vector<std::string> g_logs;
}
namespace ntr {
void log_printf(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    g_logs.emplace_back(buf);
}
const GameVersion& game_version() {
    static const GameVersion kStubVersion{"TEST", "test", "Test", "Test", "", "", "en"};
    return kStubVersion;
}
}  // namespace ntr

using namespace ntr;

namespace {

int g_failures = 0;
void expect(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    g_failures++;
}

void test_part() {
    using namespace preview;
    const Box middle = part(1920, 1080, 600, 500, {});
    expect(middle.x == 660 && middle.y == 290 && middle.w == 600 && middle.h == 500, "the middle of the picture, pixel for pixel");
    const Box corner = part(1920, 1080, 600, 500, {0, 1});
    expect(corner.x == 0 && corner.y == 580, "never past an edge");
    const Box small = part(512, 384, 600, 500, {0.9f, 0.1f});
    expect(small.x == 0 && small.y == 0 && small.w == 512 && small.h == 384, "a picture smaller than the view is whole");
    const Box none = part(0, 0, 600, 500, {});
    expect(none.w == 0 && none.h == 0, "no picture, no part");

    // Dragged far past the edge, the picture follows again at once.
    Point at = moved(1920, 1080, 600, 500, {}, 100000, -100000);
    expect(part(1920, 1080, 600, 500, at).x == 1320 && part(1920, 1080, 600, 500, at).y == 0, "dragged to the edge");
    at = moved(1920, 1080, 600, 500, at, -10, 10);
    const Box back = part(1920, 1080, 600, 500, at);
    expect(std::abs(back.x - 1310) <= 1 && std::abs(back.y - 10) <= 1, "and back from it");
    at = moved(512, 384, 600, 500, {0.9f, 0.1f}, 5, 5);
    expect(at.x == 0.5f && at.y == 0.5f, "a picture shown whole does not move");
}

void test_middle_of_3d() {
    using namespace preview;
    constexpr int kW = 256, kH = 192;
    std::vector<uint32_t> pixels(kW * kH, 0x00102030);
    bool found = true;
    Point at = middle_of_3d(pixels.data(), kW, kH, 2, &found);
    expect(!found && at.x == 0.5f && at.y == 0.5f, "a menu without 3D");
    for (int y = 0; y < 96; y++)
        for (int x = 128; x < 256; x++) pixels[size_t(y * kW + x)] |= 0xFF000000u;
    at = middle_of_3d(pixels.data(), kW, kH, 2, &found);
    expect(found && std::fabs(at.x - 0.75f) < 0.02f && std::fabs(at.y - 0.25f) < 0.02f, "a player in the top right quarter");
    expect(middle_of_3d(nullptr, kW, kH, 2, &found).x == 0.5f && !found, "no picture");
}

void test_cost() {
    using namespace preview;
    constexpr uint64_t kFrame = 16715000;  // a DS frame
    expect(!too_heavy(6000000, kFrame) && !too_heavy(11000000, kFrame), "fits");
    expect(too_heavy(12500000, kFrame) && too_heavy(150000000, kFrame), "too heavy");
    expect(!too_heavy(1, 0), "no frame time, no warning");
}

// The settings file `text`, read as the game does.
Config read(const char* folder, const std::string& text) {
    const std::string path = std::string(folder) + "/old.ini";
    std::ofstream(path, std::ios::binary) << text;
    Config config;
    expect(config_load(path, config), "the file is read");
    return config;
}

void test_old_settings(const char* folder) {
    auto value = [&](const std::string& text, const char* key) { return read(folder, "[video]\n" + text).get("video", key); };
    g_logs.clear();
    // Taken out of the menus: an older file cannot bring them back.
    for (const char* gone : {"interface = native\n", "interface = new\n"}) expect(value(gone, "interface").empty(), gone);
    expect(value("filter = lcd\n", "filter") == "lcd" && value("hd_textures = true\n", "hd_textures") == "true", "the picture's choices stay");
    expect(value("post_aa = FXAA\n", "post_aa") == "smaa", "FXAA becomes SMAA");
    expect(value("post_aa = smaa\n", "post_aa") == "smaa", "SMAA stays");
    expect(value("supersampling = 4\n", "supersampling") == "4", "a supersampling set by hand stays");
    expect(value("upscaler = fsr1\n", "upscaler").empty(), "FSR 1 is gone");
    // Written in every file while they were the start: nobody can tell a choice from it, they follow the start.
    expect(value("interface = original\ntext_font = game_hd\n", "text_font") == "ds", "the traced font was the start");
    expect(value("", "theme") == "inazuma" && value("", "game_menus") == "original", "the start: our dark theme, the DS's menus");
    expect(value("theme = original\n", "theme") == "inazuma" && value("theme = original\n", "game_menus") == "original", "the DS's menus stay");
    expect(value("theme = orange\n", "theme") == "arcade" && value("theme = orange\n", "game_menus") == "modern", "orange was our menus too");
    expect(value("theme = white\n", "theme") == "victory_light" && value("theme = white\n", "game_menus") == "modern", "white was our menus too");
    expect(value("theme = white\ngame_menus = original\n", "game_menus") == "original", "a choice of menus stays");
    expect(value("theme = night\n", "theme") == "inazuma" && value("theme = flame\n", "theme") == "arcade" && value("theme = snow\n", "theme") == "victory_light", "the names of one evening");
    expect(value("theme = victory_dark\n", "theme") == "victory_dark" && value("theme = arcade\n", "theme") == "arcade", "today's names");
    expect(value("theme = snow\n", "game_menus") == "original", "a theme alone does not change the menus");
    expect(value("interface = original\ntext_font = sharp\n", "text_font") == "ds", "so was the simpler one");
    expect(value("interface = original\ntext_font = traced\n", "text_font") == "ds", "and the traced one when it was a choice");
    expect(value("text_font = modern\n", "text_font") == "modern", "a chosen font stays");
    expect(value("interface = new\nresolution_3d = 2\n", "resolution_3d") == "2", "an older file: Auto, then today's default");
    expect(value("interface = new\nresolution_3d = 6\n", "resolution_3d") == "6", "a chosen size stays");
    expect(value("resolution_3d = 2\n", "resolution_3d") == "2", "so does the smallest one, without the old setting");
    expect(value("interface = original\nresolution_3d = 2\n", "resolution_3d") == "2", "and beside another");
    expect(value("resolution_3d = 10\n", "resolution_3d") == "8", "no game goes past x8");
    expect(value("layout = phone\ninterface = new\nresolution_3d = 2\n", "resolution_3d") == "2", "the phone keeps its size");
    expect(value("native_screens = false\n", "native_screens").empty(), "the first switch is gone");
    // An empty file: the defaults.
    const Config fresh = read(folder, "");
    expect(fresh.get("video", "post_aa") == "off" &&
               fresh.get("video", "resolution_3d") == "2" && fresh.get_bool("video", "show_fps") &&
               fresh.get("video", "text_font") == "ds" && fresh.get("video", "renderer") == "software" &&
               fresh.get("video", "supersampling") == "off" && fresh.get("video", "smooth_textures") == "false",
           "the defaults");
    for (const std::string& line : g_logs) {
        if (line.rfind("[config] settings from ", 0) == 0) continue;
        std::printf("%s", line.c_str());
        expect(false, "an old value says nothing in the log");
    }
}

}  // namespace

int main(int argc, char** argv) {
    test_part();
    test_middle_of_3d();
    test_cost();
    if (argc > 1) test_old_settings(argv[1]);
    if (g_failures) return 1;
    std::puts("ok");
    return 0;
}
