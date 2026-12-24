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
            ntr::ui::process_event(ev);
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
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // Achievements
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // Display
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);      // select Display
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT); // enter Display page
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "B inside Display page returns to sidebar tab instead of resuming");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "second B on Display sidebar tab resumes the game");

    // 3. RB -> Sound page (Volume slider): Left/Right adjust Volume without leaving page;
    //    B from slider returns to Sound tab; Right re-enters Volume; Down -> Mute; A toggles;
    //    Left from Mute returns reliably to Sound tab (not Volume), so B resumes.
    h.tap(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);  // Sound page, focus on Volume (35)
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);      // 40
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);      // 45
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);       // 40
    check(h.config.get("audio", "volume") == "40", "Left/Right on Volume slider adjust value to 40");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "B from Volume slider returns to Sound sidebar tab");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // Volume
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Mute toggle
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);       // Mute = true
    check(h.config.get("audio", "mute") == "true", "Down + A on Sound page toggles Mute");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);   // returns to Sound tab
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "Left from Mute returned to sidebar tab, so B resumes");

    // 4. LB -> Display page: pick Widescreen 16:10 via gamepad; Left steps across same-row
    //    choices (16:10 -> Auto) and then exits to the Display sidebar tab.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Display page (3D resolution)
    for (int i = 0; i < 6; i++) h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // past the picture's settings, to Widescreen -> Auto
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);     // 16:10
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);          // select 16:10
    check(h.config.get("video", "widescreen") == "16:10", "Gamepad can pick Widescreen 16:10");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);      // Auto (same row)
    check(h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT) == ntr::ui::PauseAction::None,
          "Left from Auto exits cleanly to sidebar tab");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "after Left from Auto, B resumes from sidebar tab");

    // 5. Left from Swap the screens toggle (below the wider Widescreen row) returns to tab.
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // 3D resolution
    for (int i = 0; i < 8; i++) h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // Second window, Swap the screens
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);   // returns to Display tab
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "Left from Swap the screens toggle returns to sidebar tab");

    // 6. Empty page (Achievements): focus lands cleanly on Achievements sidebar tab.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Achievements (empty)
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "empty Achievements page falls back to sidebar tab so B resumes");

    // 7. Mods page -> open Test Mod options (focuses Alpha), Right + A selects Beta,
    //    first B returns to Mods list, second B returns to Mods tab, third B resumes.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Savestates
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Mods (focus on Options button)
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);          // open Test Mod options (focus on Alpha)
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);     // Beta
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
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Restart
    h.tap(SDL_GAMEPAD_BUTTON_SOUTH);       // opens ##restart_q confirmation modal
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::None,
          "B closes Restart confirmation modal without resuming");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // Quit (same row in left sidebar)
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == ntr::ui::PauseAction::Resume,
          "Right from Restart moves to Quit in sidebar so B resumes");

    // 9. Controls page (with Nintendo DS visual diagram): LB x2 from Mods -> Controls;
    //    Down from Button icons -> Device -> DS diagram callout badge; A starts capture,
    //    Escape cancels, Left reaches Controls tab from left-column badge, B resumes.
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // General
    h.tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);  // Controls (focus on Button icons -> Auto)
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);      // Device to set up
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

    // 10. In tabs (docs/features/PAUSE-TABS.md): the menu opens on the game's tab and Resume; the page follows the cursor;
    //     L and R change the tab, over the team's while the game cannot open its menu.
    using ntr::ui::PauseAction;
    h.opts.tabs = h.opts.tabs_exist = true;
    ntr::ui::begin_frame();  // the menu closed for a frame: it opens again
    ntr::ui::end_frame(h.renderer);
    h.settle();
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == PauseAction::Resume, "in tabs, B on Resume resumes");
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Quick saves, its page at once
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // slot 1, Save
    check(h.tap(SDL_GAMEPAD_BUTTON_SOUTH) == PauseAction::SaveState, "in tabs, the page of a line shows under the cursor");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == PauseAction::None, "in tabs, B in a page goes back to its line");
    h.config.set("audio", "mute", "false");
    ntr::ui::pause_turn_tab(1);  // the settings
    h.settle();
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_UP);     // Display
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);   // Sound
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);  // its volume, 40
    h.tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    check(h.config.get("audio", "volume") == "45", "in tabs, the settings' lines lead to their pages");
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == PauseAction::None, "in tabs, B in a setting goes back to its line");
    ntr::ui::pause_turn_tab(1);
    check(h.step() == PauseAction::None, "the team's tab is passed over while the game cannot open its menu");
    h.settle();
    check(h.tap(SDL_GAMEPAD_BUTTON_EAST) == PauseAction::Resume, "and the next one is the game's, on Resume");
    h.opts.team_exists = h.opts.team_ready = true;
    ntr::ui::pause_turn_tab(-1);
    check(h.step() == PauseAction::Team, "L from the game's tab asks for the game's own menu");

    h.shutdown();
    if (g_failed) return 1;
    std::printf("ok\n");
    return 0;
}
