// Offscreen SDL3 + Dear ImGui test of ui::pause_menu() gamepad navigation (roadmap 2.5.b).
// Compiled and run by tools/tests/test_pause_menu.py when ntr-ui and SDL3 are available.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include <ntr/common.h>
#include <ntr/ui.h>
#include <imgui.h>
#include <imgui_internal.h>

// The dialogues' letters are read from the running game (runtime/src/text_hd.cpp): none here.
namespace ntr {
struct TracedLetter;
const TracedLetter* text_game_letter(char32_t) { return nullptr; }
namespace window_text {
struct Letter {
    SDL_Texture* picture = nullptr;
    float x = 0, y = 0, w = 0, h = 0;
};
Letter letter(SDL_Renderer*, const TracedLetter&, float, float) { return {}; }
}
}

namespace ntr {
void log_printf(const char*, ...) {}
// The game's side of its screens (native_game.cpp, field_menu.cpp), not in this test.
bool native_pages_exist() { return false; }
int field_menu_area(const std::vector<int>&) { return 0; }
namespace ui {
SDL_Joystick* attach_virtual_gamepad(const std::string& type_name);
}
}  // namespace ntr

namespace {

int g_failed = 0;

void check(bool cond, const char* what) {
    if (cond) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    g_failed++;
}

struct Harness {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Joystick* pad = nullptr;
    ntr::Config config;
    std::string cfg_path;
    ntr::ui::SettingsOptions opts;
    std::vector<ntr::ui::StateSlot> slots;

    void init(const std::string& path) {
        cfg_path = path;
        ntr::config_write_default(cfg_path);
        ntr::config_load(cfg_path, config);
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
        SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD);
        window = SDL_CreateWindow("test", 960, 540, 0);
        renderer = SDL_CreateRenderer(window, nullptr);
        pad = ntr::ui::attach_virtual_gamepad("xboxone");
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {}
        ntr::ui::init(window, renderer, 1.0f);
        slots.resize(6);
        opts.widescreen_shape = [&] {
            const std::string v = config.get("video", "widescreen");
            return v == "auto" ? std::string("16:10") : v;
        };
        // Empty extra page (Achievements) to test empty-page focus fallback.
        opts.extra_pages.push_back({"Achievements", "trophy", [] {}});
        // One enabled mod with options to test nested mod-options back navigation.
        ntr::ModSettings mod;
        mod.key.id = "TestMod";
        mod.name = "Test Mod";
        mod.enabled = true;
        ntr::ModSetting ms;
        ms.id = "mode";
        ms.label.en = "Mode";
        ms.fallback = "a";
        for (const char* id : {"a", "b"}) {  // named fields: a new language does not break this
            ntr::ModSetting::Choice choice;
            choice.id = id;
            choice.label.en = id[0] == 'a' ? "Alpha" : "Beta";
            ms.choices.push_back(choice);
        }
        mod.settings.push_back(ms);
        opts.mods.push_back(mod);
    }

    ntr::ui::PauseAction step(int button = -1) {
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) {
            SDL_SetJoystickVirtualButton(pad, b, b == button);
        }
        SDL_PumpEvents();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ntr::ui::track_input_device(ev);
            if (ntr::ui::capturing()) ntr::ui::capture_event(ev);  // as the host does
            else ntr::ui::process_event(ev);
        }
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        ntr::ui::begin_frame();
        int slot = 1;
        const ntr::ui::PauseAction act = ntr::ui::pause_menu(config, cfg_path, opts, slots, slot);
        ntr::ui::end_frame(renderer);
        SDL_RenderPresent(renderer);
        return act;
    }

    ntr::ui::PauseAction tap(SDL_GamepadButton button, int idle = 2) {
        ntr::ui::PauseAction res = step(button);
        for (int i = 0; i < idle; i++) {
            const ntr::ui::PauseAction a = step(-1);
            if (res == ntr::ui::PauseAction::None) res = a;
        }
        return res;
    }

    void settle(int frames = 4) {
        for (int i = 0; i < frames; i++) step(-1);
    }

    void shutdown() {
        ntr::ui::shutdown();
        if (pad) SDL_CloseJoystick(pad);
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }
};

}  // namespace

int main(int argc, char** argv) {
    const std::string ini = argc > 1 ? std::string(argv[1]) : (std::filesystem::temp_directory_path() / "pause_nav_test.ini").string();
    Harness h;
    h.init(ini);
    h.settle();

    // 1. Focus starts on Resume (left sidebar): B resumes immediately.
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "B on sidebar (Resume) resumes immediately");

    // 2. Navigate to Display tab, select it, enter Display page with Right; first B returns to
    //    Display tab (does not resume), second B resumes.
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // Savestates
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // Display
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);      // select Display
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT); // enter Display page
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "B inside Display page returns to sidebar tab instead of resuming");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "second B on Display sidebar tab resumes the game");

    // 3. RB -> Sound page (the mute button, then the volume slider beside it): Left/Right adjust Volume without
    //    leaving the page; B returns to the Sound tab; A on the button cuts the sound; Left from it returns to the tab.
    h.tap(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);  // Sound page, focus on the mute button
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);      // Volume (35)
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);      // 40
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);      // 45
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);       // 40
    check(h.config.get("audio", "volume") == "40", "Left/Right on Volume slider adjust value to 40");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "B from Volume slider returns to Sound sidebar tab");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // the mute button
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    check(h.config.get("audio", "mute") == "true" && h.config.get("audio", "volume") == "40", "A on the speaker mutes and keeps the volume");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);   // returns to Sound tab
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "Left from the mute button returned to sidebar tab, so B resumes");

    // 4. LB -> Display page: a list opens with A on its choice, Down + A take the next one, B closes it alone.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Display page (3D resolution)
    for (int i = 0; i < 7; i++) h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // textures (no edges without a card), pictures, FPS, font, zoom, display mode, Widescreen
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);          // the list, on Auto
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);      // 16:10
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    check(h.config.get("video", "widescreen") == "16:10", "Gamepad can pick Widescreen 16:10");
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None, "B closes the list alone");
    check(h.config.get("video", "widescreen") == "16:10", "and nothing was chosen");
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    check(ntr::ui::close_list(), "the key of the menu finds the list open");
    h.settle();
    check(!ntr::ui::close_list(), "and closes it");
    check(h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT) == ntr::ui::PauseAction::None, "Left from the row exits cleanly to sidebar tab");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "after Left from Widescreen, B resumes from sidebar tab");

    // 5. The merged lists write the settings they stand for.
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // 3D resolution
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Pictures per second
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);       // Smooth
    check(h.config.get("video", "interpolate_3d") == "true" && h.config.get("video", "fps_cap") == "60", "Smooth: pictures in between");
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);       // Unlimited
    check(h.config.get("video", "interpolate_3d") == "true" && h.config.get("video", "fps_cap") == "unlimited", "Unlimited: pictures in between, no cap");
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);       // 30 at most
    check(h.config.get("video", "interpolate_3d") == "false" && h.config.get("video", "fps_cap") == "30", "30 at most: the cap, nothing in between");
    check(h.config.get("video", "show_fps") == "false", "the FPS counter starts off");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Show the FPS
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
    check(h.config.get("video", "show_fps") == "true", "A turns the FPS counter on");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume, "Left from a list returns to sidebar tab");

    // 6. Empty page (Achievements): focus lands cleanly on Achievements sidebar tab.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Savestates
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Achievements (empty), the last one
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "empty Achievements page falls back to sidebar tab so B resumes");

    // 7. Mods page -> open Test Mod options (focuses its list), A opens it on Alpha, Down + A take Beta,
    //    first B returns to Mods list, second B returns to Mods tab, third B resumes.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Mods (focus on Options button)
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);          // open Test Mod options (focus on Alpha)
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);          // its list
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);      // Beta
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);          // select Beta
    check(h.config.get(ntr::kModSettingsSection, "TestMod / mode") == "b",
          "opening mod options focuses its first choice so gamepad can edit it");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "B inside mod options returns to Mods list");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "second B on Mods list returns to Mods sidebar tab");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "third B on Mods sidebar tab resumes the game");

    // 8. Confirmation popup (Restart): B closes only the modal (never leaks to resume);
    //    Right from Restart reaches Quit on the same row in the sidebar.
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Achievements
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Restart
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);       // opens ##restart_q confirmation modal
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "B closes Restart confirmation modal without resuming");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // Quit (same row in left sidebar)
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "Right from Restart moves to Quit in sidebar so B resumes");

    // 9. Controls page (with Nintendo DS visual diagram): LB x3 from Mods -> Controls;
    //    Down from Button icons -> Device -> Play with the buttons -> Match with the buttons -> DS diagram callout badge; A starts capture,
    //    Escape cancels, Left reaches Controls tab from left-column badge, B resumes.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Misc
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // General
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Controls (focus on Button icons -> Auto)
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);      // Device to set up
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);      // Play with the buttons
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);      // Match with the buttons
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);      // DS diagram callout badge (L or R)
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);          // start binding capture on focused DS button
    check(ntr::ui::capturing(), "A on DS diagram callout badge enters binding capture");
    {
        SDL_Event esc{};
        esc.type = SDL_EVENT_KEY_DOWN;
        esc.key.scancode = SDL_SCANCODE_ESCAPE;
        ntr::ui::capture_event(esc);
    }
    h.settle(2);
    check(!ntr::ui::capturing(), "Escape cancels binding capture started from DS diagram");
    // Step Left twice (in case focus was on right-column R -> L -> Controls sidebar tab).
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "Left from DS diagram left-column badge returns cleanly to Controls sidebar tab");

    // 10. A gamepad that comes back while the game runs: the menu never gets the events, the host says it.
    SDL_DetachVirtualJoystick(SDL_GetJoystickID(h.pad));
    SDL_CloseJoystick(h.pad);
    h.pad = ntr::ui::attach_virtual_gamepad("xboxone");
    SDL_Event unseen;
    while (SDL_PollEvent(&unseen)) {}
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None, "a new gamepad is unknown until the host says it");
    ntr::ui::gamepads_changed();
    h.settle();
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume, "a gamepad plugged in during the game moves the menu");

    // 11. X (ImGui's own window switch) leaves the cursor where it is: Down, X, then B goes back to the page's tab.
    h.tap(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Controls, on its first row
    const ImGuiID row = GImGui->NavId;
    h.tap(SDL_GAMEPAD_BUTTON_WEST);
    check(row && GImGui->NavId == row, "X leaves the cursor on its row");

    // 12. The button given to a binding does nothing else: A does not ask again, B does not go back, X keeps the cursor.
    for (int i = 0; i < 4; i++) h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // a badge of the DS diagram
    const ImGuiID badge = GImGui->NavId;
    for (SDL_GamepadButton given : {SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST}) {
        h.tap(SDL_GAMEPAD_BUTTON_SOUTH);
        check(ntr::ui::capturing(), "A on a badge waits for a button");
        h.tap(given);
        check(!ntr::ui::capturing(), "the button given is not taken as A by the menu");
        check(GImGui->NavId == badge, "the button given leaves the cursor on the badge");
    }
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None && GImGui->NavId != badge,
          "the next B goes back to the page's tab");

    h.shutdown();
    if (g_failed) return 1;
    std::printf("ok\n");
    return 0;
}
