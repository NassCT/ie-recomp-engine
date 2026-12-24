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

void test_cost_and_sizes() {
    using namespace preview;
    constexpr uint64_t kFrame = 16715000;  // a DS frame
    expect(!too_heavy(6000000, kFrame) && !too_heavy(11000000, kFrame), "fits");
    expect(too_heavy(12500000, kFrame) && too_heavy(150000000, kFrame), "too heavy");
    expect(!too_heavy(1, 0), "no frame time, no warning");
    // 1080p: up to x6 (1152 rows), 720p: up to x4, 1440p: x8, 4K: all.
    expect(size_useful(6, 1080, 2) && !size_useful(8, 1080, 2) && !size_useful(10, 1080, 2), "1080p");
    expect(size_useful(4, 720, 2) && !size_useful(6, 720, 2), "720p");
    expect(size_useful(8, 1440, 2) && !size_useful(10, 1440, 2), "1440p");
    expect(size_useful(10, 2160, 2), "4K");
    expect(size_useful(10, 1080, 10), "the one in use stays in the list");
    expect(size_useful(10, 0, 2), "an unknown display hides nothing");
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
    expect(value("filter = linear\n", "filter") == "nearest", "Soft becomes Pixels");
    expect(value("filter = Sharp\n", "filter") == "nearest", "Sharp becomes Pixels");
    expect(value("filter = lcd\n", "filter") == "lcd", "the DS grid stays");
    expect(value("filter = redrawn\n", "filter") == "nearest", "Redrawn is not a filter any more");
    expect(value("filter = redrawn\n", "hd_textures") == "true", "but its own switch");
    expect(value("filter = redrawn\nhd_textures = false\n", "hd_textures") == "false", "which wins");
    expect(value("interface = original\nfilter = redrawn\n", "hd_textures") == "false", "and was not used with the DS's screens");
    expect(value("post_aa = FXAA\n", "post_aa") == "smaa", "FXAA becomes SMAA");
    expect(value("post_aa = smaa\n", "post_aa") == "smaa", "SMAA stays");
    expect(value("supersampling = 4\n", "supersampling") == "4", "a supersampling set by hand stays");
    expect(value("upscaler = fsr1\n", "upscaler").empty(), "FSR 1 is gone");
    // The game's screens: what was written while our own were the start, or before the setting, follows the start.
    expect(value("interface = new\nresolution_3d = 2\n", "interface") == "original", "the old start becomes the DS's screens");
    expect(value("interface = new\n", "text_font") == "ds", "in its letters");
    expect(value("interface = original_hd\n", "interface") == "original", "Original HD is the DS's screens");
    expect(value("interface = original_hd\n", "text_font") == "ds", "in its letters");
    expect(value("interface = original_hd\n", "hd_textures") == "false", "and the game's own pictures");
    expect(value("interface = original\n", "text_font") == "ds", "Original keeps the DS's letters");
    // Written in every file while they were the start: nobody can tell a choice from it, they follow the start.
    expect(value("interface = original\ntext_font = game_hd\n", "text_font") == "ds", "the traced font was the start");
    expect(value("interface = original\ntext_font = sharp\n", "text_font") == "ds", "so was the simpler one");
    expect(value("interface = original\ntext_font = traced\n", "text_font") == "ds", "and the traced one when it was a choice");
    expect(value("text_font = modern\n", "text_font") == "modern", "a chosen font stays");
    expect(value("interface = new\nresolution_3d = 2\n", "resolution_3d") == "auto", "with the 3D's size its outlines need");
    expect(value("interface = new\nresolution_3d = 6\n", "resolution_3d") == "6", "a chosen size stays");
    expect(value("resolution_3d = 2\n", "resolution_3d") == "auto", "the same without the setting");
    expect(value("interface = native\nresolution_3d = 2\n", "interface") == "native", "a choice stays");
    expect(value("interface = native\nresolution_3d = 2\n", "resolution_3d") == "2", "and its size too");
    expect(value("interface = original\nresolution_3d = 2\n", "resolution_3d") == "2", "so does the DS's");
    expect(value("filter = lcd\n", "text_font") == "ds", "the DS grid keeps the DS's letters");
    expect(value("resolution_3d = 1\n", "text_font") == "ds", "so does the DS's size");
    expect(value("layout = phone\ninterface = new\n", "text_font") == "ds", "and the phone");
    expect(value("native_screens = false\n", "native_screens").empty(), "the first switch is gone");
    // An empty file: the defaults.
    const Config fresh = read(folder, "");
    expect(fresh.get("video", "filter") == "nearest" && fresh.get("video", "post_aa") == "off" &&
               fresh.get("video", "resolution_3d") == "auto" && fresh.get("video", "interface") == "original" &&
               fresh.get("video", "text_font") == "ds" && fresh.get("video", "hd_textures") == "false" && fresh.get("video", "renderer") == "software" &&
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
    test_cost_and_sizes();
    if (argc > 1) test_old_settings(argv[1]);
    if (g_failures) return 1;
    std::puts("ok");
    return 0;
}
