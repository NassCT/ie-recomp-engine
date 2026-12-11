// Dear ImGui screens of the game (the ntr-ui library): the in-game pause menu, drawn like the
// launcher (IE Recomp), and the achievements.
// ImGui itself is not exposed by this header.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include <ntr/common.h>
#include <ntr/mod_settings.h>

struct ImFont;

namespace ntr {
class Achievements;
struct Achievement;
}  // namespace ntr

namespace ntr::ui {

// Colours taken from the game's save slot art (pic2d/menu/MMSlot.SPF_) and its logo, as
// ImU32 values (0xAABBGGRR): the slot's blue, the lightning yellow and the logo's magenta.
constexpr uint32_t kBackground = 0xFF1F0E0B;     // #0B0E1F
constexpr uint32_t kPrimary = 0xFFE67331;        // #3173E6, main body of the slot
constexpr uint32_t kPrimaryHover = 0xFFF0884A;   // #4A88F0
constexpr uint32_t kPrimaryActive = 0xFFAC4A10;  // #104AAC, the slot's dark blue
constexpr uint32_t kHighlight = 0xFF1FD2FF;      // #FFD21F
constexpr uint32_t kMagenta = 0xFFF03CD6;        // #D63CF0
constexpr uint32_t kSuccess = 0xFF7ADB5B;        // #5BDB7A
constexpr uint32_t kError = 0xFF3C5AFF;          // #FF5A3C

// Sets up the ImGui context, style and the embedded fonts (Kanit, Barlow) for a window, scaled by `scale`.
void init(SDL_Window* window, SDL_Renderer* renderer, float scale);
ImFont* bold_font();  // used for titles; the regular weight is the default font
void shutdown();
void process_event(const SDL_Event& ev);
void begin_frame();
void end_frame(SDL_Renderer* renderer);  // renders the UI on top of what was drawn already
// A frame drawn over the game picture while the renderer keeps its logical presentation:
// ImGui still renders at output resolution, so text stays sharp whatever the logical size.
void begin_overlay_frame(SDL_Renderer* renderer);
void end_overlay_frame(SDL_Renderer* renderer);

struct SettingsOptions {
    std::function<void()> on_change;  // called after each change has been saved
    // Under the menu's title: the game being played ("Tempête de Feu · FR").
    std::string subtitle;
    // Caller-provided pages, listed under GAME after the savestates (the achievements).
    struct Page {
        std::string name;
        std::string icon;  // a launcher icon name (icons_embedded.h), e.g. "trophy"
        std::function<void()> draw;
    };
    std::vector<Page> extra_pages;
    // Graphics API in use by the game window, displayed with video.api.
    std::string active_renderer;
    // The widescreen shape in use ("16:9", "21:9" or "off"): what video.widescreen = auto
    // picked for this display. Asked again after each change.
    std::function<std::string()> widescreen_shape;
    // The 3D resolution video.resolution_3d = auto has chosen (its scale), or 0 when not auto.
    std::function<int()> auto_3d_scale;
    // The active mods that have options (settings.json), for the Mods page.
    std::vector<ModSettings> mods;
    // The mods the savestate slots go with ("A v1.0, B"): those that change the game's files;
    // empty without any.
    std::string state_mods;
};

// True while waiting for a key or gamepad input to bind; such events must then be passed
// to capture_event instead of being handled normally.
bool capturing();
void capture_event(const SDL_Event& ev);

// Button icons = auto follows the device used last: every input event of the game and of the
// menu goes through here (a key press: the keyboard; a gamepad button, a trigger or a stick
// pushed well past its middle, or a gamepad plugged in: that gamepad).
void track_input_device(const SDL_Event& ev);

// A savestate slot as the pause menu shows it.
struct StateSlot {
    std::string text;       // "" when empty; otherwise when it was saved, or why it cannot be loaded
    bool loadable = false;
    std::string thumbnail;  // its picture (PNG), "" when none
    std::string place;      // where it was saved, "" when unknown
};

enum class PauseAction { None, Resume, Restart, Quit, SaveState, LoadState, DeleteState };
// One frame of the in-game pause menu, settings included, filling the window over the
// dimmed game. For SaveState, LoadState and DeleteState, `slot` receives the chosen slot (1 is the first).
PauseAction pause_menu(Config& config, const std::string& path, const SettingsOptions& options,
                       const std::vector<StateSlot>& slots, int& slot);

// --- achievements (ntr/achievements.h) ----------------------------------------------------

// Loads a PNG as a texture for `renderer`, cached after the first call; nullptr if unreadable.
SDL_Texture* png_texture(SDL_Renderer* renderer, const std::string& path);
// Lists every achievement with its icon, name, description and unlock time, unlocked ones
// first: the pause menu's Achievements page.
void achievements_list(const Achievements& achievements, SDL_Renderer* renderer);
// The "achievement unlocked" notice in the top corner of an overlay frame; `shown` runs
// from 0 (hidden) to 1 (fully visible).
void achievement_popup(const Achievement& achievement, SDL_Renderer* renderer, const std::string& icon_path, float shown);

// --- touch controls (phone layout) ---------------------------------------------------------

// One control of the virtual gamepad (runtime/src/touch_pad.h), in output pixels of an overlay
// frame: its centre and half sizes (the radius for the round ones).
// Hide: the button that hides them by hand; Show: the small handle left at its place then.
enum class TouchKind { Dpad, Face, Shoulder, Small, Menu, Layout, FastForward, Hide, Show };
struct TouchButton {
    TouchKind kind = TouchKind::Face;
    float cx = 0, cy = 0, rx = 0, ry = 0;
    const char* label = "";
    bool held = false;
    int face = 0;       // Face: 0 A, 1 B, 2 X, 3 Y (their colours)
    uint32_t ways = 0;  // Dpad: the directions held, kTouchRight | kTouchLeft | kTouchUp | kTouchDown
};
constexpr uint32_t kTouchRight = 1, kTouchLeft = 2, kTouchUp = 4, kTouchDown = 8;
// Draws the controls in the launcher's style over the game picture, between
// begin_overlay_frame and end_overlay_frame. `unit` is the controls' unit (a tenth of the short
// side times touch.size), `opacity` touch.opacity (0.1 to 1, times the fading of touch.autohide);
// `to_stacked` picks the layout button's icon (the arrangement it switches to).
void touch_controls(const std::vector<TouchButton>& buttons, float unit, float opacity, bool to_stacked);

// --- tests ---------------------------------------------------------------------------------

// Creates an SDL virtual gamepad (NTR_VIRTUAL_PAD) that reports itself as `type`: xbox360,
// xboxone, ps3, ps4, ps5, switchpro (as SDL_GetGamepadTypeFromString reads them), or a
// generic pad otherwise. Returns nullptr on failure, with SDL_GetError() set.
SDL_Joystick* attach_virtual_gamepad(const std::string& type);

}  // namespace ntr::ui
