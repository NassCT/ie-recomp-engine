// SDL3 front end of the runtime: the game window (both DS screens), keyboard, gamepad and
// mouse input, sound output, frame pacing at the DS refresh rate (59.8261 Hz), the pause and
// the pause menu, screenshots, and the hooks the automated tests drive.
//
// Screen layouts (video.layout, or video.widescreen):
//   - hybrid (default): a 16:9 window sized from the monitor height. A column on one side
//     (left unless video.wide_side = right) holds both screens stacked; the rest of the
//     window shows the bottom screen enlarged.
//   - stacked: the two screens one above the other, as on the DS, centered, with black bars.
//   - side-by-side: the two screens next to each other.
//   - single: only one screen (the bottom one; the top one with swap_screens), as large as
//     the window allows.
//   - phone (the default on Android): for touch screens, both screens stacked at the top in
//     portrait or side by side in landscape (video.phone_screens), with the touch controls
//     (touch_pad.h) below them or over them; drawn in window pixels like the overlay layouts.
//   - widescreen = 16:10, 16:9 or 21:9 (overlay layouts): one screen as large as the
//     window allows (16:10, 16:9 and 21:9 windows), its 3D widened to that shape
//     (gpu3d_set_widescreen), and the other one small over it (picture in picture), in a
//     corner or wherever the player dragged it; on an ultrawide window it can sit in the
//     black band beside the large one. The right mouse button drags it (the left one too when it shows the top screen),
//     the mouse wheel over it resizes it; let go near a corner or the middle of an edge, it
//     snaps there; a double click (with a button that drags it) puts it back at its default
//     place and size. Saved in [video] pip_*. It keeps out of the way by itself: hidden while
//     it shows nothing, up while a dialogue is under it, the large picture beside it when that
//     one has no wide 3D (small_screen.h). widescreen = auto picks 16:10, 16:9, 21:9 or
//     off from the display's shape (auto_widescreen).
// The old video.wide_layout (true: hybrid, false: stacked) is read as layout, and the old
// layout = wide / ultrawide (with widescreen = true or false) as widescreen = 16:9 / 21:9
// (config.cpp). video.swap_screens (or the swap_screens shortcut) swaps the two screens'
// places in every layout. video.second_window opens the top screen (or the bottom one with
// swap_screens) in a second independent resizable window (for a second monitor) while the
// main window shows the other screen full size (and widescreen when widescreen is on, with
// no small overlay over it). In widescreen the whole picture of the bottom screen is the
// touch screen: a touch in its widened columns reaches the game at the nearest point of the
// 4:3 edge (touch_reach, host_touch), as the game only takes x from 0 to 255.
//
// Bindings and settings live in the .ini file (config.cpp lists every default). Default
// keys (by_position = true, US QWERTY places): W A S D or arrows = D-pad, V = A, C = B,
// X = X, Z = Y, Q = L, E = R, Enter = Start, Left Shift / Right Shift / Backspace = Select.
// Shortcuts: Escape opens the pause menu, F4 swaps the screens, F12 saves a PNG of the
// screens into screenshots/ (shown by the launcher's gallery), F8 writes a state dump to
// the log and a BMP of the next frame, F11 toggles fullscreen, P pauses (the picture dims
// until P again; a quick double P freezes the picture untouched until another double P).
// The left mouse button is the stylus on the bottom screen.
//
// Gamepad stylus, for players without a mouse (Steam Deck, Big Picture): the right stick
// ([gamepad] cursor_stick) moves a cursor drawn over the bottom screen in every layout; the
// "touch" action (default: left stick click) holds the stylus down at the cursor, so moving
// the cursor meanwhile drags it, and "touch_tap" (default: right stick click) taps there. The
// cursor's speed and acceleration are [gamepad] cursor_speed and cursor_acceleration. It
// shows while used and fades after a few seconds.
//
// Speed and repeat shortcuts: fast forward while Tab is held (F2 toggles it), auto A while
// F is held (F3 toggles it; A is pressed and released every few frames to skip text). On a
// gamepad the right trigger is fast forward and the left trigger is rewind (auto A is
// unbound by default). The window title lists the ones active.
//
// Savestates (savestate.cpp): F5 saves into the current slot, F9 loads it, F6/F7 pick the
// slot (1-6); the pause menu also has a page for them. Holding R rewinds: one state is kept
// every kRewindEvery frames, up to game.rewind_seconds (game.rewind = false disables it).
//
// Without a window, the settings file is only read when NTR_CONFIG names one, so the tests
// never depend on the player's own settings.
//
// Environment variables:
//   NTR_HEADLESS          no window, no throttling
//   NTR_FAST              no throttling
//   NTR_MUTE              no audio device
//   NTR_WAV               also write the sound output to this WAV file
//   NTR_CONFIG            settings file to use instead of <data dir>/<game>.ini
//   NTR_SCALE             initial window scale
//   NTR_3D_SCALE          3D internal resolution, 1-10 (1 without a window by default)
//   NTR_SCREENSHOT_FRAMES comma-separated frames saved as BMPs of the screens, to the path
//   (or _FRAME)           in NTR_SCREENSHOT ("%d" = frame number), with a state dump
//   NTR_RAM_DUMP          "path with %d": main RAM written at each of those frames too
//   NTR_EXIT_FRAME        exit after this many frames
//   NTR_INPUT             scripted input: "first-last:KEY[+KEY...];..." with keys
//                         A B X Y L R START SELECT UP DOWN LEFT RIGHT or TOUCH@x,y
//   NTR_PEEK              "hexaddr:size": guest memory logged every frame
//   NTR_POKE              "first-last:hexaddr=hexbyte;...": a byte written every frame of
//                         the range (to test a hypothesis)
//   NTR_BOT_TO/_FROM      named pipes to a program that reads memory and plays, every
//   NTR_BOT_EVERY         NTR_BOT_EVERY frames (protocol: see bot_exchange)
//   NTR_REPLAY            play back a session recording (diag.cpp)
//   NTR_RECORD            record the session even when headless or scripted
//   NTR_STATE_SAVE/_LOAD  save to / load from savestate slot 1 at that frame
//   NTR_STATE_VERIFY      after a slot load, compare a new capture with the file (savestate.cpp)
//   NTR_REWIND            "first-last": rewind held over those frames (rewind is enabled
//                         even without a window)
//   NTR_AS_ON_DS          "frame,frame,...": the picture goes to the DS's and back at those frames, as with F10 (as_on_ds)
//   NTR_FAST_FORWARD      "first-last": fast forward held over those frames
//   NTR_LIGHT_FRAMES      "first-last": those frames are light, as when the window catches up
//   NTR_WINDOW_SHOT       "frame:path": the whole window (overlays included) as a BMP
//   NTR_TOUCH_HOLD        touch controls held by fingers that never lift, for pictures of
//                         the pressed look: "a,r,start,ff,up-right" (place_touch_controls);
//                         "hide" hides them by hand (only the handle stays); "ff-tap" taps
//                         (lifted ten frames later)
//   NTR_TOUCH_CLOCK       "frames": touch.autohide counts frames (60 a second), not time
//   NTR_MENU_SHOT         "frame:path": opens the pause menu at that frame, saves it as a
//                         PNG a few frames later and quits (NTR_UI_PAGE picks the page)
//   NTR_MENU_SHOT_AFTER   with NTR_MENU_SHOT: that many frames of the menu later (8)
//   NTR_UI_SCROLL         with NTR_MENU_SHOT: the page scrolled that far down (percent)
//   NTR_VIRTUAL_PAD       a virtual gamepad for tests (see plug_virtual_pad)
//   NTR_RUMBLE_LOG        logs the vibrations of a match (rumble.h), with what the gamepad is given
//   NTR_RESTART_EXIT_CODE given by the launcher: Restart (pause menu) exits with this code
//                         and the launcher starts the game again (otherwise: a new process)
//   NTR_STATION_GUEST     1: with the train, one player may come along (station_guest.h); behind this switch only
//   NTR_STATION           1: the train between IE1 and IE2 (station.h), as [game] station = true. NTR_STATION_CHILD,
//                         NTR_STATION_FROM and NTR_STATION_ARRIVES are what the train gives the game it starts
//   NTR_TOURNAMENT        1: L + R held a second in the world starts three matches in a row (tournament.h); behind this
//                         switch only
//   NTR_GPU_API           overrides video.api
//   NTR_PRESENT_DUMP=dir  each picture the window shows during the frames NTR_PRESENT_FRAMES=a-b, on an ideal
//                         display (tools/smooth_check.py)
//   NTR_DISPLAY_HZ        the display's refresh rate, for video.vsync (SDL's offscreen driver has none)
//   NTR_DISPLAY_SIZE      the display's size (e.g. 2560x1080), for video.widescreen = auto
//   NTR_PACING_LOG        logs the frame pacing and the audio queue every second
//   NTR_LOG_DETAIL /      also record raw SDL details for non-fatal fallback paths in the
//   NTR_DIAGNOSTIC        session log file (enabled automatically with NTR_PACING_LOG)
//   NTR_BENCHMARK         run the built-in performance benchmark (also --benchmark CLI flag)
//   NTR_BENCHMARK_SCALES  comma-separated 3D scales to test, clamped 1..8 (default 1,2,3,4)
//   NTR_BENCHMARK_WARMUP  warmup frames per scale (default 30)
//   NTR_BENCHMARK_FRAMES  measured frames per scale (default 900)
//   NTR_BENCHMARK_OUT     optional path to write the JSON benchmark report
//   NTR_CRASH             N: the game crashes at that frame (tests of the crash report)
//   NTR_AWAY              "frame:ms": the phone puts the app away at that frame and brings it back after ms (never: no ms)
//   NTR_STALL             "first-last/every:ms": a frame of the range in `every` takes `ms`
//                         longer (a hiccup, to test the audio queue)
//   NTR_DATA_DIR / NTR_SHOTS_DIR   data and screenshot folders (set by the launcher)
//   NTR_WINDOW_SIZE       the window's first size, e.g. 405x900 (tests of the phone layout)
//   NTR_SECOND_WINDOW_SIZE  initial size of the second window, e.g. 512x384 (tests)
//   NTR_SECOND_WINDOW_SHOT  "frame:path": the second window as rendered, as a BMP
//   NTR_ONLINE_GHOST_TEST "1": a fake online player walks in a circle around the leader on the
//                         IE1 overworld; "npc": a marker on every NPC (checks the projection).
//                         Development only, also without a server (docs/online/IE1-REMOTE-PLAYERS.md)
//   NTR_ONLINE_GHOST_LOOK  with NTR_ONLINE_GHOST_TEST=1: the fake player's look (the game's character ID,
//                         e.g. 10 Axel), drawn from the cartridge's sprites (section 7 of that page)
#define SDL_MAIN_HANDLED  // we own main(); SDL_SetMainReady() is called in host_init
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <mutex>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <imgui.h>
#include <ntr/benchmark.h>
#include <ntr/control_words.h>
#include <ntr/dialogue_box.h>
#include <ntr/field_map.h>
#include <ntr/field_menu.h>
#include <ntr/game_settings.h>
#include <ntr/display_preview.h>
#include <ntr/ie1_online_hooks.h>
#include <ntr/ie1_sprite_sheet.h>
#include <ntr/ie2_online_hooks.h>
#include <ntr/station.h>
#include <ntr/tournament.h>
#include <ntr/native_page.h>
#include <ntr/nitro.h>
#include <ntr/online_social.h>
#include <ntr/online_start.h>
#include <ntr/runtime.h>
#include <ntr/ui.h>

#include "fiber.h"
#include "accessibility.h"
#include "art2d.h"
#include "button_play.h"
#include "card_loss.h"
#include "audio_pacer.h"
#include "audio_telemetry.h"
#include "field_figures.h"
#include "frame_dump.h"
#include "frame_pacer.h"
#include "host_helpers.h"
#include "gpu3d_backend.h"
#include "host_native3d.h"
#include "map_sides.h"
#include "page_surround.h"
#include "perf_warning.h"
#include "photo_camera.h"
#include "phone_lifecycle.h"
#include "replay_lifecycle.h"
#include "res_auto.h"
#include "known_dumps.h"
#include "mods_native.h"
#include "online_session.h"
#include "online_start.h"
#include "pxi.h"
#include "game_digest.h"
#include "game_files.h"
#include "runtime.h"
#include "../game/state.h"
#include "second_window.h"
#include "sky_effort.h"
#include "sky_look.h"
#include "station.h"
#include "shaders_embedded.h"
#include "shader_select.h"
#include "small_screen.h"
#include "smooth_clock.h"
#include "tournament.h"
#include "touch_pad.h"
#include "touch_words.h"
#include <ntr/match_marker_geometry.h>
#include "android_speed.h"
#include "android_haptic.h"
#include "versus.h"
#include "versus_online.h"
#include "wm_link.h"
#include "widescreen.h"
#include "pad_holds.h"
#include "rumble.h"
#include "quick_press.h"
#include "safe_file.h"
#include "sound_stretch.h"
#include "window_text.h"

namespace ntr {

namespace {

// ===========================================================================================
// Constants
// ===========================================================================================

// Title of the window and of message boxes: the version played (config/<game>/dumps.json).
bool online_rules();  // below, with g_online: an online session is on (fair play)

// The game's window title; "— Online" (translated) while an online session is on.
std::string window_title() {
    return std::string(game_version().title) + " (recomp)" + (online_rules() ? L(" — Online") : "");
}

constexpr uint64_t kSecondNs = 1000000000ull;

// A rewind state is taken every kRewindEvery frames. A step back loads the previous state
// and runs one frame from it, so rewinding moves roughly three times faster than play.
constexpr int kRewindEvery = 4;


// The overlay layout's snap spots for the small screen (video.overlay_spot), as fractions of
// the free room along each axis: 0 = left / top, 0.5 = middle, 1 = right / bottom.
struct OverlaySpot {
    const char* name;
    float fx, fy;
};
constexpr OverlaySpot kOverlaySpots[] = {
    {"top-left", 0, 0},       {"top-center", 0.5f, 0}, {"top-right", 1, 0},       {"middle-left", 0, 0.5f},
    {"middle-right", 1, 0.5f}, {"bottom-left", 0, 1},   {"bottom-center", 0.5f, 1}, {"bottom-right", 1, 1},
};
constexpr int kCustomSpot = -1;  // video.pip_spot = custom: video.pip_x / _y
// The field's menu: the money, the friendship and the motivation, at the bottom right of the lower screen.
constexpr game::State::Box kFieldMenuTotals = {116, 156, 256, 192};

enum class Layout { Hybrid, Stacked, SideBySide, Single, Wide, Ultrawide, Phone, Wide1610 };
// video.layout values, in Layout's order (Wide1610 comes only from video.widescreen = 16:10).
constexpr const char* kLayoutNames[] = {"hybrid", "stacked", "side-by-side", "single", "wide", "ultrawide", "phone"};

// The savestate slot written when the app goes to the background (Android) and loaded on the
// next launch if the system closed the app meanwhile; the player's slots are 1..kStateSlots.
constexpr int kSuspendSlot = 0;

// The wide layout, in logical units: 16:9. The column with both screens takes a third of
// the width; the enlarged bottom screen fills the remaining two thirds at full height (no
// bars, so its pixels are 12.5% taller than on hardware, like melonDS's hybrid layout).
constexpr int kWideW = 2304;
constexpr int kWideH = 1296;
constexpr float kColumnW = 768;

// Inputs a key or gamepad control can be bound to. Values 0-11 are DS buttons laid out like
// KEYINPUT (bits 0-9) with X at bit 10 and Y at bit 11; the rest are front-end shortcuts.
enum Bind : int {
    kBindFastForward = 12,
    kBindFastForwardToggle,
    kBindTurbo,
    kBindTurboToggle,
    kBindScreenshot,
    kBindDebugDump,
    kBindFullscreen,
    kBindSaveState,
    kBindLoadState,
    kBindSlotPrev,
    kBindSlotNext,
    kBindMenu,
    kBindRewind,
    kBindPause,
    kBindSwapScreens,
    kBindTouch,     // the gamepad stylus touches the bottom screen at its cursor while held
    kBindTouchTap,  // a short touch at the cursor
    // Online only (IE1): the players here while held, the chat line, the friends.
    kBindOnlinePlayers,
    kBindOnlineChat,
    kBindOnlineFriends,
    // Solo only: photo mode (free camera on the frozen 3D) and the last goal's replay.
    kBindPhoto,
    kBindGoalReplay,
    kBindCount
};
static_assert(kBindCount <= 64, "Bind bits are kept in 64-bit words");
constexpr uint32_t kDsButtonBits = 0xFFF;

// Names used in the [keyboard] / [gamepad] sections and, for the DS buttons, in NTR_INPUT.
const char* const kBindNames[kBindCount] = {
    "A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y",
    "fast_forward", "fast_forward_toggle", "turbo", "turbo_toggle", "screenshot", "debug_dump", "fullscreen",
    "save_state", "load_state", "state_slot_prev", "state_slot_next", "menu", "rewind", "pause", "swap_screens",
    "touch", "touch_tap", "online_players", "online_chat", "online_friends", "photo_mode", "goal_replay"};

constexpr uint64_t bit(int b) { return uint64_t(1) << b; }

// ===========================================================================================
// State
// ===========================================================================================

// A key, by its place on the keyboard (the layout does not change it).
struct KeyBind {
    SDL_Scancode key;
    int bind;
};

// A gamepad button, or an axis pushed past half its travel in direction `dir` (+1 / -1).
struct PadBind {
    int button = SDL_GAMEPAD_BUTTON_INVALID;
    int axis = SDL_GAMEPAD_AXIS_INVALID;
    int dir = 0;
    int bind;
};

// One NTR_INPUT / NTR_REPLAY entry: buttons (and maybe a touch) held from `from` to `to`.
struct InputSpan {
    uint64_t from, to;
    uint16_t buttons;
    bool touch;
    int x, y;
    int area = -1;  // a click on a page (ntr/native_page.h)
};

// One NTR_VIRTUAL_PAD entry: an SDL gamepad button held from `from` to `to`, or an axis
// pushed to `value` (-32768..32767) then.
struct VirtualPress {
    uint64_t from, to;
    int button;
    int axis = SDL_GAMEPAD_AXIS_INVALID;
    int value = 0;
    bool menu = false;  // counted in frames of the pause menu ("m" before the range)
};

// One NTR_POKE entry.
struct Poke {
    uint64_t from, to;
    uint32_t addr;
    uint8_t value;
};

// A fragment shader (runtime/shaders/) run through SDL's GPU renderer. The shader and its
// render state are built on first use.
struct ShaderPass {
    const EmbeddedShader* code;
    const char* setting;  // the .ini key, for log messages
    const char* label;
    int samplers = 1;  // t0 = the texture drawn; t1.. = textures bound to the render state
    SDL_GPUShader* shader = nullptr;
    SDL_GPURenderState* state = nullptr;
    SDL_GPUTextureSamplerBinding extra[2] = {};  // what t1.. are bound to right now
    int extra_size[2] = {};                      // width and height of the first of them
    bool broken = false;                         // logged once; the pass stays off
};

// Redrawn: the outlines of the 2D are drawn again at a higher resolution (gpu2d.cpp, art2d.h), and the picture is
// then enlarged by whole pixels, as for the LCD one (draw_integer_scaled).
enum class Filter { Nearest, Lcd, Redrawn };
bool whole_pixels(Filter f) { return f == Filter::Lcd || f == Filter::Redrawn; }
enum class PostAa { Off, Smaa };

// Overall run mode and settings.
struct App {
    bool headless = true;  // until host_init opens a window
    bool throttle = true;
    Config config;
    std::string config_path;
    ConfigFile config_found = ConfigFile::Whole;  // damaged: said once the game runs
    std::vector<std::string> command_line;  // for restarting from the menu
    bool env_scale = false;                 // NTR_SCALE overrides video.window_scale
    bool env_scale_3d = false;              // NTR_3D_SCALE overrides video.resolution_3d
    bool pacing_log = false;                // NTR_PACING_LOG: frame pacing and audio queue, every second
    // video.resolution_3d = auto: the 3D resolution follows what the processor keeps at full
    // speed (res_auto.h), measured on the frames shown in the window.
    bool res_auto = false;
    AutoResolution res;
    SkyEffort sky_effort{sky::Sky::kEases};  // the weather, lighter when the processor does not keep up
    // Built-in performance benchmark (benchmark.h, roadmap 1.8.b).
    BenchmarkRunner benchmark;
    bool bench_from_menu = false;     // started from the pause menu, which opens again at its end
    int bench_orig_config_scale = 2;  // configured_3d_scale() at start (0 = auto)
    int bench_skip_frames = 0;        // frames skipped after the pacing restarts
    // The PC does not keep up with the 3D resolution chosen by hand (perf_warning.h): the player
    // is told once (a notice over the game, then a question in the pause menu) and offered a
    // lower one. Nothing changes without their answer.
    SlowWarning slow;
    bool slow_started = false;
    bool slow_skip = false;         // fast forward or rewinding during this second: not judged
    int slow_from = 0, slow_to = 0; // the offer, while it can be answered (0: none)
    bool slow_notice = false;       // the notice is waiting to be shown, or shown
    uint64_t slow_notice_since = 0; // when it appeared (0: not yet)
    uint64_t slow_offer_until = 0;  // the menu asks until then (0: until the notice appears)
    // Android: the app is in the background (nothing is drawn); the suspend state is being
    // saved (events are not read meanwhile: SDL would stop the game there until it comes back).
    bool background = false;
    bool suspend_saving = false;
    replay_lifecycle::Hold replay_hold;  // never save the historical state of a goal replay
    int suspend_frames = 0;
    // The phone took the graphics context away while the app was behind: every picture of the window is gone and the
    // screen would stay black. The game is kept and the app closes; it opens again where it was.
    enum class Context : uint8_t { Ours, Lost, Keeping, Closing } context = Context::Ours;
    uint64_t resume_frame = 0;  // the suspend state is loaded at this frame (0: none)
    IniSaveDebounce overlay_save_debounce;  // coalesces PiP wheel resize .ini writes (DS-M02)
};

// Frame counter and pacing.
struct Clock {
    uint64_t frame = 0;
    uint64_t fps_since = 0, fps_count = 0;
    // Windowed: frames whose work took longer than one DS frame, over the last second.
    uint64_t work_since = 0, late_worst_ns = 0, late_worst_frame = 0;
    uint32_t late_count = 0;
    uint64_t picture = 0;       // pictures shown: the frames, and the ones in between
    FramePacer pacer;           // kDsFrameNs, or the display's pace with vsync (frame_pacer.h)
    SmoothClock smooth;         // a picture at every refresh of a faster display, or no limit (smooth_clock.h)
    bool smooth_on = false;     // it paces the game instead of `pacer`
    uint64_t smooth_waited = 0, smooth_extra = 0;  // this frame: spent waiting, and on the pictures in between
    uint32_t between = 0;       // pictures in between shown, this second
    bool skip_present = false;  // locked to the display, catching up: this frame is not shown
    double shown_fps = -1;      // the pictures shown in the last second, for ui::fps_counter (< 0: not known yet)
    bool cap_present = false;   // video.fps_cap = 30: this frame is not shown (simulation keeps 60 Hz)
    uint64_t last_cap_work = 0; // CPU work (ns) of the last capped frame, for AutoResolution
    uint64_t present_wait = 0;  // how long this frame's present took (0: not shown)
    uint32_t shown = 0, skipped = 0;  // frames presented and caught up without it, this second
    // Headless: frame times over the whole run, reported at exit (benchmarks).
    uint64_t bench_prev = 0, bench_ns = 0, bench_frames = 0, bench_worst_ns = 0, bench_worst_frame = 0,
             bench_slow = 0;
};

constexpr int kFpsUnlimited = 0;  // Video::fps_cap

// The window, the renderer and everything drawn with them.
struct Video {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    std::string renderer_name;  // shown in the log and in the pause menu
    SDL_Texture* screen[2] = {};  // top, bottom
    int screen_scale[2] = {};
    int screen_tex_w[2] = {}, screen_tex_h[2] = {};
    bool screen_on_card[2] = {};  // screen[i] is a picture of the native 3D renderer (host_native3d.h)
    int logical[3] = {0, 0, -1};  // width, height, mode last passed to SDL
    bool wide = true;             // video.wide_layout
    bool column_right = false;    // video.wide_side = right
    Layout layout = Layout::Hybrid;  // video.layout
    bool overlay = false;         // wide or ultrawide: picture in picture (off with second_window)
    bool second_window = false;   // video.second_window: bottom screen in a second window
    bool integer_scale = false;   // video.integer_scale
    bool phone = false;           // the phone layout (touch_pad.h)
    bool distinct_match_markers = false; // trial, solo, visual only
    touch::Arrangement phone_screens = touch::Arrangement::Auto;  // video.phone_screens
    bool free_shape = false;      // overlay, single, phone or second_window: drawn in window pixels
    bool swap = false;            // video.swap_screens
    int widescreen = 0;           // video.widescreen: the 3D margin asked for (wide/ultrawide)
    int overlay_spot = 7;         // index in kOverlaySpots, or kCustomSpot
    float overlay_x = 0.7f, overlay_y = 0.65f;  // custom spot: top-left corner, fraction of the window
    float overlay_size = 0.3f;    // small screen height, fraction of the window height
    int margin[2] = {};           // widescreen columns of each screen texture (native pixels)
    bool fullscreen_applied = false;
    int window_scale_applied = 0;
    bool ui_started = false;
    bool has_cartridge_icon = false;  // set once host_set_cartridge_icon() ran
    // video.vsync / video.fps_cap (apply_vsync): the interval given to SDL_SetRenderVSync
    // (0 = off), the presentation cap (60, 30 or kFpsUnlimited), the display's refresh rate, and whether the
    // game runs locked to it.
    int vsync = 0;
    int fps_cap = 60;
    int menu_depth = 0;  // > 0 inside pause / pause menu: keeps hardware vsync at 1 for 60 fps UI
    double refresh_hz = 0;
    bool locked = false;
    bool cadence_sync = false;
    int sync_interval = 0;

    // video.filter. LCD and Redrawn first enlarge each screen by an integer factor into a
    // texture of their own, one per place a screen is drawn, then draw that linearly.
    Filter filter = Filter::Nearest;
    SDL_Texture* integer_up[3] = {};  // top, bottom, enlarged bottom (wide layout)
    uint64_t integer_up_frame[3] = {};
    SDL_Texture* lcd_mask = nullptr;

    // Shader passes (SDL GPU renderer only). post_aa runs on each screen at its own size
    // before any enlargement; its output (post[i]) then stands in for screen[i]. SMAA 1x is
    // three passes: edges, blend weights (reading SMAA's two lookup tables), and the final blend
    // (reading that screen's weights).
    PostAa post_aa = PostAa::Off;
    ShaderPass smaa_edge = {&kSmaaEdgesShader, "post_aa", "smaa (edges)"};
    ShaderPass smaa_weight = {&kSmaaWeightsShader, "post_aa", "smaa (weights)", 3};
    ShaderPass smaa_mix[2] = {{&kSmaaBlendShader, "post_aa", "smaa (blend)", 2},
                              {&kSmaaBlendShader, "post_aa", "smaa (blend)", 2}};
    SDL_Texture* smaa_area_tex = nullptr;
    SDL_Texture* smaa_search_tex = nullptr;
    SDL_GPUSampler* sampler_linear = nullptr;
    SDL_GPUSampler* sampler_point = nullptr;
    bool smaa_tables_broken = false;
    SDL_Texture* smaa_edges[2] = {};
    SDL_Texture* smaa_weights[2] = {};
    uint64_t smaa_edges_frame[2] = {}, smaa_weights_frame[2] = {};
    SDL_Texture* post[2] = {};
    SDL_Texture* page_edges = nullptr;    // the colours beside a 4:3 page, a column for each side (page_surround.h)
    SDL_Texture* map_sides = nullptr;     // the map to travel by with what goes on beside it (map_sides.h)
    int page_edges_h = 0;                 // its rows; 0 without the picture's pixels: the picture's own columns then
    SDL_Texture* small_fading = nullptr;  // the small screen while it fades (draw_small_fading)
    uint64_t post_frame[2] = {};

    // On-screen messages.
    std::string toast;  // translated
    uint64_t toast_since = 0, toast_end = 0;
    const Achievement* banner = nullptr;  // achievement currently announced
    int banner_others = 0;                // those announced with it
    uint64_t banner_since = 0;
    std::vector<const Achievement*> unlocked;  // to announce after it
    uint64_t stats_card_since = 0;  // when the match statistics card came up, 0: not shown
    uint64_t online_world_seen = 0;  // the last frame on the overworld, online (the badge)
};

// The optional second independent window ([video] second_window, roadmap 2.5.c), displaying
// the top screen (or the bottom one with video.swap_screens) so it can sit on another monitor.
struct SecondWindow {
    SDL_Window* window = nullptr;
    SDL_WindowID id = 0;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* tex = nullptr;
    int tex_w = 0, tex_h = 0;
    int tex_scale = 0;
    int tex_margin = -1;
    int tex_screen = -1;
    SDL_Texture* integer_up = nullptr;
    uint64_t integer_up_frame = 0;
    SDL_Texture* lcd_mask = nullptr;
};

// Player input and the front-end modes it drives.
struct Controls {
    std::vector<KeyBind> keys;
    std::vector<PadBind> pad;
    std::set<SDL_Scancode> down;
    std::vector<SDL_Gamepad*> gamepads;
    uint64_t from_keys = 0, from_pads = 0, held = 0;  // bits by Bind
    uint16_t buttons = 0;                              // DS buttons held (12 bits)
    QuickPress quick;                                  // a press shorter than a frame still counts
    QuickTouch quick_touch;                            // ... and a click
    bool touching = false;
    SDL_WindowID touch_window = 0;  // window where the current mouse touch started
    bool touch_answer = false;      // the press is on an answer of our dialogue box: it stays there until it is released
    bool touch_twice = false;       // hybrid layout: active drag started on the enlarged bottom screen
    int touch_x = 0, touch_y = 0;   // also set by scripted input
    bool dragging_small = false;    // overlay layout: the small screen follows the mouse
    bool moved_small = false;       // ... and it has moved since the button went down
    float grab_x = 0, grab_y = 0;   // where it was grabbed, from its top-left corner
    bool ff_held = false, ff_latched = false;
    bool turbo_held = false, turbo_latched = false;
    bool hold_toggles = false;  // [accessibility] hold_toggles: fast forward and auto A switch on a press
    int ff_speed = 3;  // game.fast_forward_speed
    bool rewind_held = false;
    bool rewinding = false;      // stepped back this frame
    bool rewind_at_end = false;  // nothing left: told once until the key is released
    bool want_menu = false;
    int back = 0;  // the phone's Back over a page: frames B is still held
    int next_line = 0;  // a click on what someone says over a page: frames A is still held
    bool want_pause = false;
    bool want_screenshot = false;
    bool want_3d_test = false;
    bool in_menu = false;  // pause menu is open: keep focus on the main window
    int slot = 1;          // savestate slot the shortcuts use
    second_win::FocusState focus;  // primary and second window focus ([audio] mute_unfocused)
};

// The gamepad stylus: a cursor on the bottom screen moved by a stick.
struct PadStylus {
    float x = kScreenWidth / 2.0f, y = kScreenHeight / 2.0f;  // bottom-screen pixels
    int stick = 1;               // [gamepad] cursor_stick: 0 off, 1 right, 2 left
    float speed = 4;             // [gamepad] cursor_speed, 1-10: pixels per frame at full tilt
    bool accelerate = true;      // [gamepad] cursor_acceleration
    int held_frames = 0;         // frames the stick has been pushed far, for the acceleration
    int tap_left = 0;            // frames left of a touch_tap
    bool pen = false;            // the stylus is down this frame
    uint64_t seen_until = 0;     // the cursor shows until this time (SDL ticks, ns)
};

// Everything the tests drive through the environment.
struct Automation {
    bool present_dump = false;  // NTR_PRESENT_DUMP: every picture shown, on an ideal display
    std::string present_folder;
    uint64_t present_from = 0, present_to = 0;
    std::vector<InputSpan> spans;
    std::vector<std::pair<uint64_t, int>> zooms;  // a recording's camera zoom, from each frame on
    uint16_t buttons = 0;  // this frame, scripts and bot together
    bool touch = false;
    std::set<uint64_t> bmp_frames;
    std::string bmp_pattern = NTR_FILE_STEM "-%d.bmp";
    uint64_t dump_bmp_frame = 0;  // F8: the BMP of the next frame
    uint64_t exit_frame = 0;
    uint64_t crash_at = 0;  // NTR_CRASH
    uint64_t away_frame = 0;  // NTR_AWAY
    uint32_t away_ms = 0;
    uint64_t stall_from = 0, stall_to = 0, stall_every = 1, stall_ms = 0;  // NTR_STALL
    uint64_t window_bmp_frame = 0;
    std::string window_bmp_path;
    uint64_t second_window_bmp_frame = 0;
    std::string second_window_bmp_path;
    uint64_t menu_shot_frame = 0;
    std::string menu_shot_path;
    uint64_t slow_notice_frame = 0;  // NTR_SLOW_NOTICE: the slowdown notice at this frame (tests)
    uint64_t save_frame = 0, load_frame = 0;
    uint64_t rewind_from = 0, rewind_to = 0;
    uint64_t ff_from = 0, ff_to = 0;
    uint64_t light_from = 0, light_to = 0;  // NTR_LIGHT_FRAMES
    uint32_t peek_addr = 0, peek_len = 0;
    std::vector<Poke> pokes;
    SDL_Joystick* virtual_pad = nullptr;
    uint64_t menu_frame = 0;  // frames drawn since the pause menu opened (0: closed)
    std::vector<VirtualPress> virtual_presses;
    // Bot pipes.
    FILE* bot_out = nullptr;
    FILE* bot_in = nullptr;
    uint64_t bot_every = 1;
    uint16_t bot_buttons = 0;
    bool bot_touch = false;
    int bot_x = 0, bot_y = 0;
    std::string bot_bmp;  // requested by the bot, written at the end of this frame
};

// The last picture handed to host_present. The game is stopped inside host_present while
// paused, so the buffers stay valid for screenshots taken then.
struct LastFrame {
    const uint32_t* pixels[2] = {};
    int scale[2] = {};
    int margin[2] = {};  // widescreen columns on each side (native pixels)
    float dark[2] = {};  // gpu2d_fade_veil
};

// Goal replays (docs/features/PHOTO-REPLAY.md): the frames of the game counted apart from the
// replayed ones (the tags of the rewind states), the inputs of the last two minutes, the last
// goal, and the replay in progress (host_present: replay_frame_start).
struct ReplayInput {
    uint16_t keys = 0;
    bool pen = false;
    int16_t x = 0, y = 0;
    bool mod_point = false;  // x, y: a native mod's touch point (already on the 256x192 screen)
    ButtonAct act;           // what the buttons asked the match for (button_play.h)
};
struct GoalReplayHost {
    uint64_t game_frame = 0;
    std::deque<std::pair<uint64_t, ReplayInput>> inputs;  // game frame -> input for the frame after it
    int goals = -1;               // both teams' goals as the game shows them, -1 outside a match
    int decided = -1;             // the same, as the game has decided them: some seconds ahead
    uint64_t shot_frame = 0;      // game frame a goal not shown yet was decided at (its shot), 0 for none
    uint64_t goal_frame = 0;      // game frame the last goal was shown at, 0 for none
    uint64_t goal_shot = 0;       // game frame of its shot
    uint64_t offer_until = 0;     // SDL ticks (ns): the notice and the shortcut offer it until then
    bool want = false;            // the shortcut or the menu asked for it
    bool active = false;          // replaying (the game runs the past again)
    bool begun = false;           // the replay's first state was loaded (checked once)
    bool ending = false;          // the state from before the replay is being loaded back
    bool paused = false;
    bool free_cam = false;
    float speed = 0.5f;
    uint64_t frame = 0, end = 0, back_frame = 0;
    std::vector<uint64_t> syncs;  // checkpoints to come back in step at
    ReplayInput now;              // the input the game gets in the replayed frame
};
GoalReplayHost g_replay;

// Photo mode (run_photo): the free camera, the look and the picture on screen.
struct PhotoHost {
    PhotoView view;
    PhotoLook look;
    bool want = false;        // asked for: waits for a frame of polygons
    uint64_t asked_generation = 0;
    int waited = 0;           // frames waited for it
    bool open = false;        // run_photo is on screen
    bool show_bottom = false;
    bool hide_panel = false;
    bool dirty = true;        // the preview must be drawn again
    std::vector<uint32_t> pixels;
    int width = 0, height = 0;
    SDL_Texture* texture = nullptr;
    int tex_w = 0, tex_h = 0;
    bool orbiting = false, panning = false;
    uint64_t last_tick = 0;
    // Tests (NTR_PHOTO_FRAME, NTR_PHOTO_OUT, NTR_PHOTO_YAW): a photo without a window.
    uint64_t auto_frame = 0;
    std::string auto_path;
};
PhotoHost g_photo;

struct Sound {
    SDL_AudioStream* stream = nullptr;
    bool wanted = false;  // the game has sound, whether or not a device is there
    // About 67 ms of queue (4 frames); the device is opened at kSoundRate, a whole number of Hz.
    AudioPacer pacer{int(kSoundHz / 15), kSoundHz / kSoundRate};
    sound_stretch::Stretch stretch;  // under the stream's lock
    audio_telemetry::Window diagnostic{kSoundHz}; // opt-in source queue and producer cadence
    // Stereo samples the device asked for and the stream did not have, since the last frame
    // (added up by the audio thread in the stream's get callback).
    std::atomic<int> missing{0};
    // What was pushed last (under the stream's lock), for the fade where the sound stops.
    AudioHistory history;
    bool tail_played = true;      // since the last push: the sound already ends in a fade
    bool silenced = true;         // stream already faded out and cleared (pause / savestate / cold start)
    bool device_resumed = false;  // SDL audio device stays paused until the first pre-filled push
    // Over the last second, for the log: times the device ran short, smallest queue (samples).
    uint32_t starves = 0;
    uint32_t longer = 0;  // frames of sound made longer in this second
    int queue_min = 1 << 30;
    bool gap = false;  // emptied on purpose (restart_audio_queue) until the next frame's sound
    uint32_t device_events = 0;  // audio devices added, removed or changed since the start
    std::set<SDL_AudioDeviceID> known;  // playback devices there when the game opened its own
    FILE* wav = nullptr;
    uint32_t wav_frames = 0;
    // Pre-sized reusable buffers so SDL_LockAudioStream paths never heap-allocate.
    std::vector<int16_t> silence_buf;
    std::vector<int16_t> fade_buf;
};

// The touch controls of the phone layout ([touch] in the settings).
struct TouchControls {
    touch::Pad pad;
    std::string mode = "auto";  // touch.controls: auto (a touch screen and no gamepad), on, off
    float opacity = 0.6f;       // touch.opacity
    float size = 1;             // touch.size
    bool touchscreen = false;   // a finger was seen, or the system has a touch screen
    bool haptic = false;         // experimental, opt-in virtual button feedback
    bool left_handed = false;    // experimental placement, never changes stylus/directions
    touch::AutoHide autohide;   // touch.autohide (seconds, 0 = never)
    touch::ShownWords words;    // what the buttons do on this screen (a trial)
    bool page = false;  // one of our pages is over the game: it names its own buttons
};

App g_app;
TouchControls g_touch;
Clock g_clock;
Video g_video;

// --- A graphics card that stops answering (card_loss.h) ---
// Nothing can be shown any more by this process. The game is kept at its next safe point, without being shown, and the
// program starts again (card_loss_tick). An Android app cannot start itself again: nothing changes there.
struct Card {
    std::atomic<bool> lost{false};
    bool stopped = false;  // the game was, by the menu, the pause or photo mode
    bool keeping = false;
    uint64_t since = 0;
    card_loss::CardLoss before;  // what the last start left for this one
    card_loss::Draw draw = card_loss::Draw::AsSet;
    int scale_at_start = -1;  // the 3D resolution of the settings then
    bool told = true;
};
Card g_card;
bool card_lost() { return g_card.lost; }

bool SDLCALL watch_card(void*, SDL_Event* ev) {  // Direct3D 11: SDL has another card, but our pictures are gone
    if (ev->type == SDL_EVENT_RENDER_DEVICE_LOST || ev->type == SDL_EVENT_RENDER_DEVICE_RESET) g_card.lost = true;
    return true;
}

void present(SDL_Renderer* r) {
#ifdef __ANDROID__
    SDL_RenderPresent(r);
#else
    if (card_lost()) return;
    SDL_ClearError();
    SDL_RenderPresent(r);  // true even when the card is gone
    if (!card_loss::says_lost(SDL_GetError())) return;
    NTR_LOG("[host] the graphics card stopped answering: %s\n", SDL_GetError());
    g_card.lost = true;
#endif
}

// SDL_RenderReadPixels of the whole window, but not once the card is lost: SDL (3.4.18) then waits for a fence it never
// got, and crashes.
SDL_Surface* read_window(SDL_Renderer* r) { return card_lost() ? nullptr : SDL_RenderReadPixels(r, nullptr); }

std::string card_loss_file() { return host_data_path() + file_stem() + "-card-lost.txt"; }

// Reads it and uses it up.
void take_card_loss() {
    std::string text;
    {
        std::ifstream in(fs_path(card_loss_file()), std::ios::binary);
        if (!in) return;
        std::getline(in, text);
    }
    std::error_code ignored;
    std::filesystem::remove(fs_path(card_loss_file()), ignored);
    g_card.before = card_loss::read(text, std::time(nullptr));
    g_card.draw = card_loss::draw_after(g_card.before.times);
    if (!g_card.before.times) return;
    g_card.told = false;
    NTR_LOG("[host] started again after the graphics card was lost (%d in a row)\n", g_card.before.times);
}
SecondWindow g_sub;
Controls g_in;
PadStylus g_stylus;
Automation g_auto;
LastFrame g_last;

// The picture handed to host_present, for the pause menu and screenshots (g_last).
void remember_last(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                   int bottom_margin) {
    g_last.pixels[0] = top;
    g_last.pixels[1] = bottom;
    g_last.scale[0] = top_scale;
    g_last.scale[1] = bottom_scale;
    g_last.margin[0] = top_margin;
    g_last.margin[1] = bottom_margin;
    for (int i = 0; i < 2; i++) g_last.dark[i] = gpu2d_fade_veil(i);
}

// The Display page's preview (display_preview.h): the frame the menu opened on, drawn again with
// the settings chosen.
struct DisplayPreview {
    bool armed = false;    // the frames keep what it takes (gpu2d_keep_frame)
    int waited = 0;        // frames the menu waited for a whole one
    bool asked = false;    // the page is on screen: set by the menu, cleared once a picture
    std::string look;      // the settings and the size of `now`; empty: not drawn yet
    int which = 0;         // the screen shown
    bool has_3d = false;
    preview::Point middle;
    int w = 0, h = 0;                // of the pictures: the screen's size in the window
    SDL_Texture* now = nullptr;      // with the settings of the moment
    SDL_Texture* before = nullptr;   // with those of when the menu was opened
    std::string first_look;
    uint64_t draw_ns = 0;            // what one frame's picture took the processor, or the graphics card
    bool heavy = false;
};
DisplayPreview g_preview;
Sound g_sound;

static audio_telemetry::Counters audio_diagnostic_counters() {
    const auto& s = g_sound.pacer.stats();
    return {s.underruns, s.missing, s.refills, s.dropped};
}
online::OnlineSessionController g_online;  // Strictly dormant in Solo mode
online::FairPlayNotices g_fair_play;       // Online: the card that tells a blocked action

// « Your session is still open », on the loading card.
struct OnlineAsk {
    bool shown = false;
    bool yes = true;       // the choice under the cursor
    int clicked = -1;      // the mouse: 1 yes, 0 no
    uint16_t held = 0xFFFF;
} g_ask;

// Online (IE1, launched with a ticket): the server has the last word, so fast forward, rewind,
// savestates, auto A, NTR_POKE and the menu's Restart are off for everyone. Solo: false.
bool online_rules() { return g_online.is_active(); }

// The online start (docs/online/IE1-ONLINE-BOOT.md): the world is opened from our save state by
// online_start.cpp, with none of the game's title or file screens; here, the loading card, and
// START on the overworld does not open the game's « Quit? » box. On for an online session of a
// cartridge it knows, and with NTR_ONLINE_BOOT_TEST=1 without a server (development only). Solo:
// off, the game is untouched.
struct OnlineBoot {
    bool on = false;
    online::OnlineStart start;
    online::HeldBehindCard card_inputs;  // a press behind the card is not one for the game
    online::Ie1BootAddresses addrs;
    online::Ie1OverworldAddresses world;
    online::Ie1AppState app;
    online::Ie1OverworldSnapshot overworld;
    online::OnlineStart::Phase logged = online::OnlineStart::Phase::Off;
} g_boot;

bool online_boot_test() {
    static const bool on = [] {
        const char* v = std::getenv("NTR_ONLINE_BOOT_TEST");
        return v && v[0] && v[0] != '0';
    }();
    return on;
}

// The automatic save (docs/online/IE1-ONLINE-SAVE.md): online, the game saves by itself every
// few minutes on the free overworld, on Quit and when the connection drops, through its own save
// routine called from the Task_RunAll hook (autosave_guest_hook), silently; a small « Saved »
// notice shows it. On with the online start (g_boot.on); Solo: never.
struct AutoSave {
    bool on = false;
    online::Ie1SaveAddresses addrs;
    online::Ie1AutoSave policy;
    bool start_now = false;        // the hook calls the game's save at the next Task_RunAll
    int32_t started_result = 0;    // what the routine answered (log)
    bool claim_write = false;      // the next write of the save file is the automatic save's
    bool claimed_early = false;    // its write was seen while the card write was still running
    bool logged_place = false;     // the first calm frame in the world is logged (map, position)
    bool save_screen = false;      // the game's own save screen is open (a notice says it saves by itself)
    uint64_t told_until_ns = 0;    // the same notice, after a press on the field menu's « Save »
    uint64_t interval_secs = 0;
    uint64_t game_writes_seen = 0;
    uint64_t shown_until_ns = 0;   // the « Saved » notice
    uint64_t shown_since_ns = 0;
    bool quit_full = false;        // the online session: Quit waits for a full state
    std::string quit_reason;       // Quit waits for the save (at most kIe1AutoSaveQuitWaitFrames)
    uint64_t quit_deadline = 0;
    online::OnlineState last_state = online::OnlineState::Dormant;
} g_autosave;

// The station (station.h, docs/features/STATION.md): the player said yes to the agent of the train. The game saves by
// its own routine at the first calm moment, behind the card, then the other game is started. Solo only.
struct Ride {
    enum class Phase : uint8_t { None, Arriving, InWorld, Travelling, Choosing, Saving, Leaving } phase = Phase::None;
    online::OnlineStart start;       // the arrival's card
    online::HeldBehindCard inputs;   // a press behind the card is not one for the game
    online::Ie1BootAddresses boot;
    online::Ie1OverworldAddresses world;
    online::Ie1SaveAddresses save;
    online::Ie1AutoSave policy;
    bool start_now = false;
    uint64_t saves_before = 0, since = 0;
    bool written = false;  // the game's routine finished this save
    std::vector<StationTraveller> travellers;  // who may come along, then nobody
    int chosen = 0, clicked = -1;
    uint16_t held = 0;
    uint16_t guest = 0;
    int lit = 0;
    bool moved = false;  // the journey to the square has begun
    static constexpr int kLitFrames = 20;
    static constexpr uint64_t kPatience = 60 * 20;  // frames for the whole save, or the way to the station
    static constexpr uint64_t kSceneWait = 60 * 2;  // for the first calm moment of an arrival
    bool card() const { return phase != Phase::None; }
} g_ride;

// A blocked attempt while online: nothing happens and nothing is shown (the owner's choice,
// 2026-12-21: the keys of what is off online simply do nothing); a line goes to the log, once
// per lock and at most every kFairPlayRepeatMs.
void fair_play_blocked(online::FairPlayLock lock) {
    static const char* const kNames[] = {"fast forward", "rewind", "savestates", "auto A", "restart"};
    if (g_fair_play.blocked(lock, online::steady_clock_ms())) {
        NTR_LOG("[online] fair play: %s is off while online\n", kNames[size_t(lock)]);
    }
}

// The online interface (draw_online_ui and around it, below): the menu and the chat line take
// the inputs while open; the players key; the automatic online save.
bool online_ui_captures();
bool online_ui_event(const SDL_Event& ev);
void online_open_panel(ui::OnlineTab tab);
void online_open_chat();
bool online_open_duel();
void online_duel_tick();
void online_set_players_held(bool held);
bool online_world_click(const SDL_Event& ev);
void online_save_write_signal(online::OnlineSaveReason reason);

// ===========================================================================================
// Small helpers
// ===========================================================================================

uint64_t env_number(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::strtoull(v, nullptr, 10) : 0;
}

// True when verbose/diagnostic host logging is requested (launcher Diagnostic Mode sets
// NTR_PACING_LOG; NTR_LOG_DETAIL and NTR_DIAGNOSTIC also enable it).
bool host_verbose_logs() {
    static const bool enabled = [] {
        auto is_on = [](const char* name) {
            const char* v = std::getenv(name);
            return v && *v && std::strcmp(v, "0") != 0;
        };
        return is_on("NTR_LOG_DETAIL") || is_on("NTR_DIAGNOSTIC") || is_on("NTR_PACING_LOG");
    }();
    return enabled;
}

// Records raw SDL_GetError() for non-fatal fallback paths only in diagnostic/verbose mode
// (via log_detail so it stays in the session log), keeping normal logs free of SDL wording
// ("failed", "not found", "error") that RecompLauncher's Troubleshoot scanner flags.
void log_sdl_fallback_detail(const char* tag) {
    if (!host_verbose_logs()) return;
    const char* detail = SDL_GetError();
    if (detail && *detail) log_detail("[host] %s detail: %s\n", tag, detail);
}

// Calls fn on each `sep`-separated piece of text. Empty pieces in the middle count, a
// trailing separator does not add one.
template <class Fn>
void for_each_piece(const std::string& text, char sep, Fn fn) {
    size_t at = 0;
    while (at < text.size()) {
        size_t stop = text.find(sep, at);
        if (stop == std::string::npos) stop = text.size();
        fn(text.substr(at, stop - at));
        at = stop + 1;
    }
}

// "Right Shift, Backspace" -> {"Right Shift", "Backspace"}: trimmed, empty items dropped.
std::vector<std::string> setting_list(const std::string& value) {
    std::vector<std::string> out;
    for (size_t at = 0;;) {
        size_t comma = value.find(',', at);
        std::string piece = value.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        size_t first = piece.find_first_not_of(" \t");
        if (first != std::string::npos) out.push_back(piece.substr(first, piece.find_last_not_of(" \t") - first + 1));
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
    return out;
}

// "first-last" with first <= last and last != 0.
bool parse_span(const char* text, uint64_t& from, uint64_t& to) {
    unsigned long long a = 0, b = 0;
    if (!text || std::sscanf(text, "%llu-%llu", &a, &b) != 2 || a > b || !b) return false;
    from = a;
    to = b;
    return true;
}

bool in_span(uint64_t frame, uint64_t from, uint64_t to) { return frame >= from && frame <= to; }

// The first "%d" of a path pattern replaced with the frame number.
std::string with_frame(std::string pattern) {
    if (size_t at = pattern.find("%d"); at != std::string::npos) pattern.replace(at, 2, std::to_string(g_clock.frame));
    return pattern;
}

bool same_text(const std::string& a, const char* b) { return SDL_strcasecmp(a.c_str(), b) == 0; }

// A DS button by name (A, B, ..., Y) as a bit mask; 0 (and a log line) when unknown.
uint16_t ds_button(const std::string& name) {
    for (int b = 0; b < kBindFastForward; b++) {
        if (name == kBindNames[b]) return uint16_t(bit(b));
    }
    NTR_LOG("[host] NTR_INPUT: unknown key %s\n", name.c_str());
    return 0;
}

// A gamepad button: the face buttons by position first (so "east" is the same physical
// button on every pad), then SDL's mapping names ("a" = south, "back", "dpup", ...).
int gamepad_button(const std::string& name) {
    static const std::pair<const char*, int> kFace[] = {{"south", SDL_GAMEPAD_BUTTON_SOUTH},
                                                        {"east", SDL_GAMEPAD_BUTTON_EAST},
                                                        {"west", SDL_GAMEPAD_BUTTON_WEST},
                                                        {"north", SDL_GAMEPAD_BUTTON_NORTH}};
    for (const auto& [face, button] : kFace) {
        if (same_text(name, face)) return button;
    }
    return SDL_GetGamepadButtonFromString(name.c_str());
}

// ===========================================================================================
// Files: BMP captures and the WAV output
// ===========================================================================================

// Both screens stacked, `scale` times the native size, as a 24-bit BMP. A screen supplied at
// a lower scale is enlarged by repeating pixels. A widescreen picture makes the BMP wider; the
// other screen is then centered on black.
void save_bmp(const std::string& path, const uint32_t* top, int top_scale, const uint32_t* bottom, int bottom_scale,
              int scale, const int* margins) {
    top = native3d::pixels(top);
    bottom = native3d::pixels(bottom);
    if (!top || !bottom) return;
    FILE* out = open_file(fs_path(path), "wb");
    if (!out) {
        NTR_LOG("[host] cannot write %s\n", path.c_str());
        return;
    }
    const int wide = std::max(margins[0], margins[1]);
    const uint32_t width = (kScreenWidth + 2 * wide) * scale;
    const uint32_t one_h = kScreenHeight * scale;
    const uint32_t height = one_h * 2;
    const uint32_t stride = width * 3;
    uint8_t header[54] = {'B', 'M'};
    store32(header + 2, 54 + stride * height);  // file size
    store32(header + 10, 54);                   // pixel data offset
    store32(header + 14, 40);                   // BITMAPINFOHEADER
    store32(header + 18, width);
    store32(header + 22, height);
    header[26] = 1;   // planes
    header[28] = 24;  // bits per pixel
    store32(header + 34, stride * height);
    std::fwrite(header, 1, sizeof header, out);
    std::vector<uint8_t> line(stride);
    for (uint32_t y = height; y-- > 0;) {  // BMP rows go bottom to top
        const bool is_top = y < one_h;
        const int src_scale = is_top ? top_scale : bottom_scale;
        const uint32_t src_y = (is_top ? y : y - one_h) * src_scale / scale;
        const int margin = margins[is_top ? 0 : 1];
        const uint32_t src_w = (kScreenWidth + 2 * margin) * src_scale;
        const uint32_t* src = (is_top ? top : bottom) + src_y * src_w;
        const int shift = (wide - margin) * scale;  // black columns before this screen
        for (uint32_t x = 0; x < width; x++) {
            const int sx = int(x) - shift;
            const uint32_t c = sx >= 0 && uint32_t(sx) * src_scale / scale < src_w ? src[uint32_t(sx) * src_scale / scale] : 0;
            line[x * 3 + 0] = uint8_t(c);
            line[x * 3 + 1] = uint8_t(c >> 8);
            line[x * 3 + 2] = uint8_t(c >> 16);
        }
        std::fwrite(line.data(), 1, line.size(), out);
    }
    std::fclose(out);
    NTR_LOG("[host] frame %llu saved to %s\n", (unsigned long long)g_clock.frame, path.c_str());
}

// (Re)writes the 44-byte header of a 16-bit stereo PCM WAV holding `frames` frames.
void wav_header(FILE* f, uint32_t frames) {
    const uint32_t bytes = frames * 4;
    uint8_t h[44] = {};
    std::memcpy(h, "RIFF", 4);
    store32(h + 4, 36 + bytes);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    store32(h + 16, 16);  // fmt chunk size
    h[20] = 1;            // PCM
    h[22] = 2;            // channels
    store32(h + 24, kSoundRate);
    store32(h + 28, kSoundRate * 4);
    h[32] = 4;   // block align
    h[34] = 16;  // bits per sample
    std::memcpy(h + 36, "data", 4);
    store32(h + 40, bytes);
    std::fseek(f, 0, SEEK_SET);
    std::fwrite(h, 1, sizeof h, f);
}

// ===========================================================================================
// Scripted input, the virtual gamepad and the bot
// ===========================================================================================

void add_input_spans(const std::string& text) {
    for_each_piece(text, ';', [](const std::string& piece) {
        unsigned long long from = 0, to = 0;
        char list[128] = {};
        if (std::sscanf(piece.c_str(), "%llu-%llu:%127s", &from, &to, list) != 3) {
            NTR_LOG("[host] NTR_INPUT: cannot parse \"%s\"\n", piece.c_str());
            return;
        }
        InputSpan span{};
        span.from = from;
        span.to = to;
        for_each_piece(list, '+', [&](const std::string& name) {
            if (std::sscanf(name.c_str(), "TOUCH@%d,%d", &span.x, &span.y) == 2) span.touch = true;
            else if (std::sscanf(name.c_str(), "PAGE@%d", &span.area) == 1) return;
            else span.buttons |= ds_button(name);
        });
        g_auto.spans.push_back(span);
    });
}

// A session recording: one NTR_INPUT entry per line, "# rtc <start>" giving the clock and
// "# zoom <frame> <percent>" each change of video.camera_zoom (the stylus and the culling use that camera).
void read_recording(const char* path) {
    FILE* f = open_file(fs_path(path), "r");
    if (!f) {
        NTR_LOG("[host] cannot read the recording %s\n", path);
        return;
    }
    std::string joined;
    char buf[256];
    while (std::fgets(buf, sizeof buf, f)) {
        std::string line = buf;
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        if (line.compare(0, 6, "# rtc ") == 0) rtc_request_start(line.substr(6));
        unsigned long long from = 0;
        int zoom = 0;
        if (std::sscanf(line.c_str(), "# zoom %llu %d", &from, &zoom) == 2) g_auto.zooms.push_back({from, zoom});
        if (!line.empty() && line[0] != '#') joined += line + ";";
    }
    std::fclose(f);
    add_input_spans(joined);
    NTR_LOG("[host] replaying %s (%zu input ranges)\n", path, g_auto.spans.size());
}

// NTR_VIRTUAL_PAD = "[type,]first-last:button;...". SDL creates a virtual gamepad when the
// window opens; its buttons (SDL names or south/east/west/north) are held on those frames. An
// axis is pushed with its name, a sign and an optional percentage of its travel: "rightx+"
// (all the way right), "righty-50" (half way up), "righttrigger+".
// It goes through the same path as a real pad (hot-plug event, [gamepad] bindings), so
// tests can cover gamepads without one. type: xbox360, xboxone, ps3, ps4, ps5, switchpro...
// (as SDL_GetGamepadTypeFromString reads them); standard when absent. A range written
// "m5-6" counts frames of the pause menu (from 1 when it opens) instead of the game's.
void plug_virtual_pad(const char* spec) {
    std::string list = spec, type;
    const size_t comma = list.find(',');
    if (comma != std::string::npos && list.find(':') > comma) {
        type = list.substr(0, comma);
        list.erase(0, comma + 1);
    }
    for_each_piece(list, ';', [](const std::string& piece) {
        unsigned long long from = 0, to = 0;
        char name[64] = {};
        int button = SDL_GAMEPAD_BUTTON_INVALID;
        const bool menu = !piece.empty() && piece[0] == 'm';
        if (std::sscanf(piece.c_str() + (menu ? 1 : 0), "%llu-%llu:%63s", &from, &to, name) == 3) button = gamepad_button(name);
        if (button == SDL_GAMEPAD_BUTTON_INVALID && name[0]) {
            std::string axis = name;
            const size_t sign = axis.find_first_of("+-");
            int percent = 100;
            if (sign != std::string::npos && sign + 1 < axis.size()) percent = std::clamp(std::atoi(axis.c_str() + sign + 1), 0, 100);
            const bool minus = sign != std::string::npos && axis[sign] == '-';
            if (sign != std::string::npos) axis.erase(sign);
            const int which = SDL_GetGamepadAxisFromString(axis.c_str());
            if (which != SDL_GAMEPAD_AXIS_INVALID && sign != std::string::npos) {
                const bool trigger = which == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || which == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
                // A virtual trigger's raw axis goes from -32768 (released) to 32767.
                const int value = trigger ? -32768 + 65535 * percent / 100
                                  : minus ? -32768 * percent / 100
                                          : 32767 * percent / 100;
                g_auto.virtual_presses.push_back({from, to, SDL_GAMEPAD_BUTTON_INVALID, which, value, menu});
                return;
            }
        }
        if (button == SDL_GAMEPAD_BUTTON_INVALID) {
            NTR_LOG("[host] NTR_VIRTUAL_PAD: cannot parse \"%s\"\n", piece.c_str());
            return;
        }
        g_auto.virtual_presses.push_back({from, to, button, SDL_GAMEPAD_AXIS_INVALID, 0, menu});
    });
    g_auto.virtual_pad = ui::attach_virtual_gamepad(type);
    if (!g_auto.virtual_pad) {
        NTR_LOG("[host] NTR_VIRTUAL_PAD unavailable\n");
        log_sdl_fallback_detail("NTR_VIRTUAL_PAD");
    }
}

void drive_virtual_pad() {
    if (!g_auto.virtual_pad) return;
    bool down[SDL_GAMEPAD_BUTTON_COUNT] = {};
    int axes[SDL_GAMEPAD_AXIS_COUNT] = {};
    axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] = axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = -32768;  // released
    for (const VirtualPress& p : g_auto.virtual_presses) {
        if (p.menu != (g_auto.menu_frame > 0)) continue;
        if (!in_span(p.menu ? g_auto.menu_frame : g_clock.frame, p.from, p.to)) continue;
        if (p.axis != SDL_GAMEPAD_AXIS_INVALID) axes[p.axis] = p.value;
        else down[p.button] = true;
    }
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) SDL_SetJoystickVirtualButton(g_auto.virtual_pad, b, down[b]);
    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; a++) SDL_SetJoystickVirtualAxis(g_auto.virtual_pad, a, Sint16(axes[a]));
}

void press_page(int area);  // below, with the native pages

// The scripted buttons and touch of the current frame (the last touching span wins).
void play_spans() {
    g_auto.buttons = 0;
    g_auto.touch = false;
    for (const InputSpan& s : g_auto.spans) {
        if (!in_span(g_clock.frame, s.from, s.to)) continue;
        g_auto.buttons |= s.buttons;
        if (s.touch) {
            g_auto.touch = true;
            g_in.touch_x = s.x;
            g_in.touch_y = s.y;
        }
        if (s.area >= 0) press_page(s.area);
    }
}

void quit(const char* reason);  // below, with the exit
void quit_after_online_save(const char* reason);  // below: online, the game saves first

// The bot conversation (NTR_BOT_TO / NTR_BOT_FROM), every NTR_BOT_EVERY frames:
//   host -> bot  "frame N"
//   bot -> host  any number of:
//                  "read ADDR LEN"  (hex address, decimal length) -> host: "data <hex bytes>"
//                  "poke ADDR HEX"  write those bytes (hex, two digits each) from ADDR on
//                  "shot PATH"      a BMP of both screens, written at the end of this frame (with a window: of the
//                                   page that replaces them, when one is open)
//                  "state save N"   save to / load from savestate slot N (1..kStateSlots) at the end
//                  "state load N"   of this frame, like the hotkeys
//                  "rewind N"       rewind held for the next N frames (NTR_REWIND turns rewind on)
//                  "close"          the window's cross: online, what is played is sent or kept first
//                  "quit"           exit now (as NTR_EXIT_FRAME does)
//                then "input KEYS X Y": keys joined with '+' ('-' = none), touch point
//                (-1 -1 = none), held until the next exchange.
// When the bot closes its pipe, its input is released and the exchange stops.
void bot_exchange() {
    if (!g_auto.bot_out || !g_auto.bot_in) return;
    if (g_clock.frame % g_auto.bot_every == 0) {
        std::fprintf(g_auto.bot_out, "frame %llu\n", (unsigned long long)g_clock.frame);
        std::fflush(g_auto.bot_out);
        char msg[512];
        while (std::fgets(msg, sizeof msg, g_auto.bot_in)) {
            unsigned addr = 0, len = 0;
            char keys[256] = {};
            int x = -1, y = -1;
            if (std::sscanf(msg, "read %x %u", &addr, &len) == 2) {
                static const char kHex[] = "0123456789abcdef";
                std::string reply = "data ";
                reply.reserve(5 + size_t(len) * 2 + 1);
                for (uint32_t i = 0; i < len; i++) {
                    const uint8_t b = rd8(addr + i);
                    reply += kHex[b >> 4];
                    reply += kHex[b & 15];
                }
                reply += '\n';
                std::fputs(reply.c_str(), g_auto.bot_out);
                std::fflush(g_auto.bot_out);
                continue;
            }
            char bytes[256] = {};
            if (std::sscanf(msg, "poke %x %255s", &addr, bytes) == 2) {
                for (size_t i = 0; bytes[i] && bytes[i + 1]; i += 2) {
                    const char pair[3] = {bytes[i], bytes[i + 1], 0};
                    wr8(addr + uint32_t(i / 2), uint8_t(std::strtoul(pair, nullptr, 16)));
                }
                continue;
            }
            if (std::sscanf(msg, "input %255s %d %d", keys, &x, &y) >= 1) {
                g_auto.bot_buttons = 0;
                const std::string names = keys;
                if (names != "-") {
                    for_each_piece(names, '+', [](const std::string& n) {
                        int area = 0;
                        if (std::sscanf(n.c_str(), "PAGE@%d", &area) == 1) press_page(area);  // as in NTR_INPUT
                        else g_auto.bot_buttons |= ds_button(n);
                    });
                }
                // x may be below 0 or past 255 in the widescreen columns (touch_reach); the
                // game gets the nearest point of the 4:3 edge (host_touch).
                g_auto.bot_touch = y >= 0;
                g_auto.bot_x = x;
                g_auto.bot_y = y;
                break;
            }
            int slot = 0;
            if (std::sscanf(msg, "state save %d", &slot) == 1 && slot >= 1 && slot <= kStateSlots) {
                if (online_rules()) fair_play_blocked(online::FairPlayLock::Savestates);
                else savestate_request_save(slot);
                continue;
            }
            if (std::sscanf(msg, "state load %d", &slot) == 1 && slot >= 1 && slot <= kStateSlots) {
                if (online_rules()) fair_play_blocked(online::FairPlayLock::Savestates);
                else savestate_request_load(slot);
                continue;
            }
            if (std::sscanf(msg, "rewind %u", &len) == 1) {  // held for that many frames (NTR_REWIND turns it on)
                g_auto.rewind_from = g_clock.frame;
                g_auto.rewind_to = g_clock.frame + len;
                continue;
            }
            if (std::strncmp(msg, "window ", 7) == 0) {  // the whole window, with what is drawn over the screens
                g_auto.window_bmp_path = msg + 7;
                while (!g_auto.window_bmp_path.empty() && std::isspace((unsigned char)g_auto.window_bmp_path.back())) g_auto.window_bmp_path.pop_back();
                g_auto.window_bmp_frame = 1;
            } else if (std::strncmp(msg, "shot ", 5) == 0) {
                std::string path = msg + 5;
                while (!path.empty() && std::isspace((unsigned char)path.back())) path.pop_back();
                g_auto.bot_bmp = path;
            } else if (std::strncmp(msg, "close", 5) == 0) {
                quit_after_online_save("bot close");  // as the window's cross
            } else if (std::strncmp(msg, "quit", 4) == 0) {
                quit("bot quit");  // through the normal exit: the NTR_WAV header gets its length
            }
        }
        if (std::feof(g_auto.bot_in)) {
            std::fclose(g_auto.bot_in);
            g_auto.bot_in = nullptr;
            g_auto.bot_buttons = 0;
            g_auto.bot_touch = false;
        }
    }
    g_auto.buttons |= g_auto.bot_buttons;
    if (g_auto.bot_touch) {
        g_auto.touch = true;
        g_in.touch_x = g_auto.bot_x;
        g_in.touch_y = g_auto.bot_y;
    }
}

// ===========================================================================================
// What the game sees
// ===========================================================================================

bool fast_forward() {
    if (online_rules()) return false;  // online: everyone plays at the same speed
    if (g_app.benchmark.running()) return false;  // it measures the game at its own speed
    return g_in.ff_held || g_in.ff_latched || (g_auto.ff_to && in_span(g_clock.frame, g_auto.ff_from, g_auto.ff_to));
}

// Not held to the DS rate: the player's fast forward (never online), or the loading of a match behind its card. That one
// is not a choice of the player's: both games do it, and nothing is played until the pitch.
bool runs_free() { return fast_forward() || (g_boot.on && versus_opens()); }
uint64_t ff_step() { return std::max<uint64_t>(1, uint64_t(g_in.ff_speed) * uint64_t(g_clock.pacer.present_div())); }

bool auto_a() { return !online_rules() && (g_in.turbo_held || g_in.turbo_latched); }

// DS buttons held this frame: player, scripts/bot, and auto A (3 frames down, 3 up, so the
// game sees a fresh press each cycle).
// What the native mods' input callbacks made of this frame's inputs (mod_input_tick).
struct ModInput {
    bool on = false;
    uint16_t buttons = 0;
    bool touching = false;
    bool moved = false;  // the touch point is the mod's, not the player's
    int x = 0, y = 0;
} g_mod_in;

// The page of the window that takes the place of one of the game's screens (ntr/native_page.h): whether one was in the
// last picture, and the mouse for it, in output pixels.
struct {
    bool shown = false;
    bool menu = false;  // it is the field's menu (ntr/field_menu.h): the game's picture stays behind it
    bool panel = false;  // that menu has just closed, and the top screen still has the DS menu's panel (menu_panel_tick)
    bool panel_out = false;
    bool talking = false;  // someone has a last word over it: a click goes on, like A
    bool typing = false;  // the keyboard writes in the page's search
    bool naming = false;  // the same for a name: its Enter and its Escape are the page's too
    std::set<SDL_Scancode> kept;  // the keys pressed for it, still down
    bool held_over = false;  // a key was down as the typing began: its letter is not typed
    ui::PageMouse mouse;
    touch::PageFinger finger;  // the phone layout's, and whose it is
    std::optional<SDL_FingerID> finger_id;
    SDL_Texture* behind = nullptr;  // the page while the game is stopped
} g_page;

// A click on it, for the game's next frame.
void press_page(int area) {
    if (area >= kFieldMenuArea && area < kFieldMenuArea + kFieldMenuAreas) field_menu_press(area);
    else native_page_press(area);
}
int page_clicked() {
    const int menu = field_menu_clicked(), page = native_page_clicked();
    return menu >= 0 ? menu : page;
}

// The match's own display (ntr/native_match.h), over the large screen: what it shows now, and the mouse for it. While
// it is there the small screen is not, and the DS's own command boxes are left out of the picture (gpu2d.cpp).
struct {
    bool shown = false;
    MatchView view;
    ui::PageMouse mouse;
    SDL_Texture* behind = nullptr;  // the display while the game is stopped, transparent around it
} g_match;

// Our button, in place of the field's bag (field_menu.h).
struct {
    bool shown = false;
    int touch_x = 0, touch_y = 0;   // the bag's place, for the game
    std::vector<SDL_FRect> places;  // on each copy of the bottom screen
    SDL_Texture* picture = nullptr;
    SDL_FRect part{};               // of the picture
    float wide = 0;                 // the window pixels of the screen it was made for
} g_button;

// Our dialogue box (ntr/dialogue_box.h), as in the last picture.
struct {
    bool shown = false;
    std::vector<SDL_FRect> answers;  // where they are, in the renderer's logical pixels: all of them on each copy of the screen
    int answer_count = 0;            // on one copy
    SDL_FRect area{};                // the largest it was drawn in
    SDL_Texture* behind = nullptr;   // the box alone, while the game is stopped
} g_dialogue;
// The place and the objective beside the field's map (field_map.h).
struct {
    float shown = 0;                 // in the last picture, 0: not there
    SDL_FRect at{};                  // the map's place then
    SDL_Texture* behind = nullptr;   // while the game is stopped
} g_map;

// The loading card: from the start to the world, then from the world to the pitch of a match.
bool card_over_game() { return g_ride.card() || (g_boot.on && (g_boot.start.loading() || versus_opens())); }

uint16_t player_buttons() {
    const uint16_t turbo = auto_a() && (g_clock.frame / 3) % 2 == 0 ? uint16_t(bit(0)) : uint16_t(0);
    const uint16_t held = g_in.buttons | g_auto.buttons | turbo | (g_in.next_line > 0 ? uint16_t(bit(0)) : uint16_t(0)) | (g_in.back > 0 ? uint16_t(bit(1)) : uint16_t(0));
    if (station_on() || station_arrives()) return g_ride.inputs.buttons(g_ride.card(), held);
    if (!g_boot.on) return held;
    // Behind the loading card the game sees no button; then START on the free overworld does
    // nothing (the game's « Quit? » box).
    const uint16_t fresh = g_boot.card_inputs.buttons(card_over_game(), held);
    return online::ie1_online_filter_buttons(fresh, g_boot.app, g_boot.overworld) | versus_keys();
}

bool pad_holds_waiting();  // below, with the gamepads
void refresh_input();

// The end of a press made elsewhere (a menu, a wait with no frame of the game) does not reach the game: what is still
// held counts again at the next refresh_input().
void forget_quick_presses() {
    g_in.quick.clear();
    if (!g_in.quick_touch.letting_go()) return;
    g_in.quick_touch.clear();
    g_in.touching = false;
    g_in.touch_window = 0;
}

// Once a frame, before its inputs are recorded: what was let go too soon is let go now (quick_press.h).
void quick_press_tick() {
    if (pad_holds_waiting()) refresh_input();
    if (!online_ui_captures()) g_in.buttons = g_in.quick.tick(g_clock.frame);
    if (!g_in.quick_touch.tick(g_clock.frame)) return;
    g_in.touching = false;
    g_in.touch_window = 0;
}

// The line of the settings in the game's own menu, drawn by us, opens the pause menu there. Once a frame, before its
// inputs are recorded.
void field_menu_tick() {
    if (g_in.next_line > 0) g_in.next_line--;
    if (g_in.back > 0) g_in.back--;
    if (!field_menu_settings_asked()) return;
    ui::pause_open_game();
    g_in.want_menu = true;
}

// The player's stylus. It does not reach the game behind the online start's loading card either.
bool player_pen() {
    if (g_page.shown) return false;  // the page has the mouse, the DS screen under it cannot be touched
    const bool down = g_in.touching || g_auto.touch || g_stylus.pen;
    if (station_on() || station_arrives()) return g_ride.inputs.pen(g_ride.card(), down);
    return g_boot.on ? g_boot.card_inputs.pen(card_over_game(), down) : down;
}

uint16_t held_buttons() {
    if (g_replay.active) return g_replay.now.keys;  // a goal replay: the inputs of then
    return g_mod_in.on ? g_mod_in.buttons : player_buttons();
}

bool pen_down() {
    if (g_replay.active) return g_replay.now.pen;
    return g_mod_in.on ? g_mod_in.touching : player_pen();
}

// Playing with the buttons (button_play.h): on for the player's own inputs; recorded inputs
// (NTR_INPUT, the bot's pipe, a session replay) are DS inputs as recorded, so it leaves them alone
// unless NTR_BUTTON_PLAY=1 (=0 turns it off). [game] button_play = false: the DS's own way, with the stylus.
bool button_play_on() {
    static const char* env = std::getenv("NTR_BUTTON_PLAY");
    if (env && *env) return env[0] == '1';
    return g_auto.spans.empty() && !g_auto.bot_in && !g_auto.bot_out && !SDL_getenv("NTR_REPLAY") && g_app.config.get_bool("game", "button_play");
}

// The left stick of the gamepad pushed the furthest (-1..1, y down), 0 when the gamepad stylus
// uses it or none is pushed.
void left_stick(float& sx, float& sy) {
    sx = sy = 0;
    if (g_stylus.stick == 2) return;
    for (SDL_Gamepad* pad : g_in.gamepads) {
        const float px = std::clamp(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.0f, -1.0f, 1.0f);
        const float py = std::clamp(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.0f, -1.0f, 1.0f);
        if (px * px + py * py > sx * sx + sy * sy) sx = px, sy = py;
    }
    if (sx * sx + sy * sy < 0.2f * 0.2f) sx = sy = 0;
}

// Once a frame: playing with the buttons, then the native mods, see the player's inputs and may
// change what the game gets (a button that taps the touch screen, a button that does something else...).
void mod_input_tick() {
    g_mod_in.on = false;
    const bool buttons_on = button_play_on(), mods_on = mods_native_active();
    static bool were_on = false;
    if (were_on && !buttons_on) button_play_stop();
    were_on = buttons_on;
    if (!buttons_on && !mods_on) return;
    uint16_t buttons = player_buttons();
    bool touching = player_pen();
    int x = 0, y = 0;
    widescreen_clamp_touch_4_3(g_in.touch_x, g_in.touch_y, x, y);
    const int x0 = x, y0 = y;
    bool changed = false;
    if (buttons_on) {
        float sx, sy;
        left_stick(sx, sy);
        static const char* style = std::getenv("NTR_BUTTON_STYLE");
        button_play_second_way((style && *style ? std::string(style) : g_app.config.get("game", "button_style")) != "first");
        changed = button_play_input(buttons, touching, sx, sy);
    }
    if (mods_on) changed = mods_native_input(buttons, touching, x, y) || changed;
    if (!changed) return;
    g_mod_in = {true, buttons, touching, x != x0 || y != y0, x, y};
}

// How far past the 4:3 edges of the bottom screen a touch can land: the widescreen columns of
// its last picture (gpu3d_margin() while it shows widened 3D, 0 for a 4:3 picture). The
// mouse and the gamepad stylus reach that far. The game only takes x from 0 to 255 (the SDK's
// TP_GetCalibratedPoint clamps it, and IE2's own code reads it unsigned and checks it against
// 255: the field, the bag icon), so host_touch gives it the nearest point of the 4:3 edge:
// a touch beside the 4:3 part acts like one on its border, on the same row.
int touch_reach() { return g_last.margin[1]; }

// The gamepad stylus, once a frame: the stick moves the cursor, "touch" (held) or "touch_tap"
// puts the stylus down at it. The cursor moves `speed` bottom-screen pixels a frame with the
// stick all the way; with the acceleration, slower near the middle (finer aiming) and up to
// 2.5 times faster after being held all the way for a while.
bool stylus_off_answers(float x, float y, int& tx, int& ty);  // below, with the mouse
void stylus_tick() {
    PadStylus& st = g_stylus;
    float ax = 0, ay = 0;
    if (st.stick != 0) {
        const SDL_GamepadAxis gx = st.stick == 2 ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX;
        const SDL_GamepadAxis gy = st.stick == 2 ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY;
        for (SDL_Gamepad* pad : g_in.gamepads) {  // the pad pushed the furthest
            const float px = std::clamp(SDL_GetGamepadAxis(pad, gx) / 32767.0f, -1.0f, 1.0f);
            const float py = std::clamp(SDL_GetGamepadAxis(pad, gy) / 32767.0f, -1.0f, 1.0f);
            if (px * px + py * py > ax * ax + ay * ay) {
                ax = px;
                ay = py;
            }
        }
    }
    constexpr float kDeadZone = 0.2f;
    const float tilt = std::sqrt(ax * ax + ay * ay);
    const uint64_t now = SDL_GetTicksNS();
    bool moved = false;
    if (tilt > kDeadZone) {
        const float d = std::min(1.0f, (tilt - kDeadZone) / (1 - kDeadZone));
        float step = st.speed * (st.accelerate ? d * d : d);
        if (st.accelerate) {
            st.held_frames = d > 0.9f ? st.held_frames + 1 : 0;
            step *= 1 + std::min(1.5f, st.held_frames / 40.0f);
        }
        st.x += ax / tilt * step;
        st.y = std::clamp(st.y + ay / tilt * step, 0.0f, kScreenHeight - 0.01f);
        moved = true;
    } else {
        st.held_frames = 0;
    }
    // Into the widescreen columns while the bottom screen has them; back inside when it is 4:3.
    const float reach = float(touch_reach());
    st.x = std::clamp(st.x, -reach, kScreenWidth + reach - 0.01f);
    const bool was = st.pen;
    st.pen = (g_in.held & bit(kBindTouch)) || st.tap_left > 0;
    if (st.tap_left > 0) st.tap_left--;
    if (moved || st.pen) st.seen_until = now + 3 * kSecondNs;
    if (st.pen && !g_in.touching && !g_auto.touch) {
        const int max_reach = touch_reach();
        g_in.touch_x = widescreen_stylus_pixel(st.x, -max_reach, kScreenWidth - 1 + max_reach);
        g_in.touch_y = widescreen_stylus_pixel(st.y, 0, kScreenHeight - 1);
        if (stylus_off_answers(st.x, st.y, g_in.touch_x, g_in.touch_y)) st.pen = false;
        if (!was && st.pen) NTR_LOG("[host] gamepad touch at %d,%d (frame %llu)\n", g_in.touch_x, g_in.touch_y,
                          (unsigned long long)g_clock.frame);
    }
}

// The game as on the DS and back, while it goes on (a trial: NTR_TRIALS=1, F10): the 3D at the DS's size, which also leaves
// out all that is only drawn above it (weather, soft shadows, rounder models, cleaner textures), the DS's letters and no
// filter. Only the picture changes, no setting. The last picture fades over the new ones.
struct AsOnDs {
    bool on = false;
    bool asked = false;            // a press, for the next picture
    std::set<uint64_t> at;         // NTR_AS_ON_DS
    SDL_Texture* before = nullptr; // the window before the change
    uint64_t hold_until = 0;       // the frame until which it hides everything: the 3D comes a frame or two after
    uint64_t since = 0;            // when it began to fade
};
AsOnDs g_as_on_ds;

bool as_on_ds_offered() {
    static const bool on = [] {
        const char* env = std::getenv("NTR_TRIALS");
        return env && *env == '1';
    }();
    return on;
}

// Photo mode and the goal replays are off in every game (the owner's choice, 2026-12-24): no page, no shortcut, nothing kept
// for them. Their code stays (docs/features/PHOTO-REPLAY.md); NTR_PHOTO_REPLAY=1 turns them on, for their tests.
bool photo_and_replays_on() {
    static const bool on = [] {
        const char* env = std::getenv("NTR_PHOTO_REPLAY");
        return env && *env == '1';
    }();
    return on;
}

// The field's camera (video.camera_zoom); a recording is played back with the one it had. NTR_ZOOM for tests.
void camera_zoom_frame() {
    static const char* test = std::getenv("NTR_ZOOM");
    static const bool replaying = SDL_getenv("NTR_REPLAY") != nullptr;
    int percent = 100;
    if (replaying) {
        for (const auto& [from, zoom] : g_auto.zooms)
            if (from <= g_clock.frame) percent = zoom;
    } else {
        // Read again only when it changes: a wrong value in the file is logged once, not at each frame.
        static std::string text;
        static int read = 100;
        if (std::string now = g_app.config.get("video", "camera_zoom"); now != text) {
            text = std::move(now);
            read = g_app.config.get_int("video", "camera_zoom", 60, 120);
        }
        percent = test ? std::atoi(test) : read;
    }
    percent = std::clamp(percent, 60, 120);
    field_zoom_set(percent);
    replay_zoom(g_clock.frame, percent);
}

// The input the game gets until the next frame, for the session recording.
void record_frame_input() {
    replay_record(g_clock.frame, held_buttons(), pen_down(), g_in.touch_x, g_in.touch_y, page_clicked());
    // Goal replays: the inputs of the game's frames (not of replayed ones), kept two minutes.
    if (g_replay.active || !photo_and_replays_on()) return;
    constexpr size_t kReplayInputFrames = 121 * 60;
    while (!g_replay.inputs.empty() && g_replay.inputs.back().first >= g_replay.game_frame) g_replay.inputs.pop_back();
    const bool mod_point = g_mod_in.on && g_mod_in.moved;
    const int x = mod_point ? g_mod_in.x : g_in.touch_x, y = mod_point ? g_mod_in.y : g_in.touch_y;
    g_replay.inputs.push_back({g_replay.game_frame, {held_buttons(), pen_down(), int16_t(x), int16_t(y), mod_point, button_play_act()}});
    while (g_replay.inputs.size() > kReplayInputFrames) g_replay.inputs.pop_front();
}

// ===========================================================================================
// Exit, audio
// ===========================================================================================

void close_second_window();  // below, with the second window
void second_window_title_update();
void dismiss_second_window();
void flush_overlay_save();  // below, flushes pending debounced PiP .ini write
void shutdown_sdl();  // below, tears down audio, UI, GPU passes, textures, renderers and windows

// Joins all runtime background workers in reverse dependency order before SDL teardown or exit:
// music_loader reads from mods, and all workers may write through diag logging.
void shutdown_runtime_workers() {
    music_loader_shutdown();
    game_digest_shutdown();
    mods_shutdown();
    discord_shutdown();
    diag_shutdown();
}

constexpr const char* kCardLostReason = "the graphics card was lost";
[[noreturn]] void start_again_without_loss();  // below, with card_loss_tick

void quit(const char* reason) {
    flush_overlay_save();
    if (g_app.benchmark.running()) {
        const int orig_scale = g_app.benchmark.cancel();
        NTR_LOG("[bench] performance benchmark stopped early; original 3D resolution restored (x%d)\n", orig_scale);
    }
    if (g_app.headless && g_clock.bench_frames) {
        NTR_LOG("[perf] %llu frames: %.2f ms on average, worst %.1f ms (frame %llu), %llu longer than 16.7 ms\n",
                (unsigned long long)g_clock.bench_frames, g_clock.bench_ns / 1e6 / g_clock.bench_frames,
                g_clock.bench_worst_ns / 1e6, (unsigned long long)g_clock.bench_worst_frame,
                (unsigned long long)g_clock.bench_slow);
    }
    if (g_sound.wav) {
        wav_header(g_sound.wav, g_sound.wav_frames);
        std::fclose(g_sound.wav);
    }
    if (g_sound.stream) {
        const AudioPacer::Stats& a = g_sound.pacer.stats();
        NTR_LOG("[audio] %u underruns (%.0f ms of silence), %u frames dropped, %u device events; queue target %.0f ms, %u frames made longer\n",
                a.underruns, a.missing * 1e3 / kSoundHz, a.dropped, g_sound.device_events,
                g_sound.pacer.target() * 1e3 / kSoundHz, a.longer);
    }
    replay_finish(g_clock.frame);
    const bool was_online = online_rules();
    versus_online_quit(g_online);
    g_online.stop();
    achievements_shutdown();
    card_flush();
    if (!online_session_on() && (was_online || (g_autosave.on && online_boot_test()))) {
        online_save_write_signal(online::OnlineSaveReason::Exit);  // the save file is written
    }
    if (std::string_view(reason) == kCardLostReason) start_again_without_loss();
    memory_log_summary();
    NTR_LOG("[host] exit at frame %llu\n", (unsigned long long)g_clock.frame);
    session_end(reason);
    shutdown_runtime_workers();
    if (!g_app.headless) shutdown_sdl();
    std::exit(0);
}

// The sound's gain: [audio] volume, 0 while muted ([audio] mute), or while neither game window
// has focus with [audio] mute_unfocused.
float volume_gain() {
    const Config& cfg = g_app.config;
    if (cfg.get_bool("audio", "mute") || (!g_in.focus.any() && cfg.get_bool("audio", "mute_unfocused"))) return 0;
    return cfg.get_int("audio", "volume", 0, 100) / 100.0f;
}

void update_focus_audio() {
    if (g_sound.stream) SDL_SetAudioStreamGain(g_sound.stream, volume_gain());
}

// Either game window gained or lost the focus: [audio] mute_unfocused follows both windows.
void track_focus(const SDL_Event& ev) {
    if (ev.type != SDL_EVENT_WINDOW_FOCUS_LOST && ev.type != SDL_EVENT_WINDOW_FOCUS_GAINED) return;
    const bool gained = ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
    if (g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) {
        g_in.focus.set_primary(gained);
    } else if (g_sub.window && ev.window.windowID == g_sub.id) {
        g_in.focus.set_secondary(gained);
    } else {
        return;
    }
    update_focus_audio();
}

// [audio] interpolation: off (the DS), linear or cubic; NTR_SOUND_INTERPOLATION overrides it
// (tests run headless, on the default settings).
void apply_sound_settings() {
    const char* env = std::getenv("NTR_SOUND_INTERPOLATION");
    const std::string mode = env ? env : g_app.config.get("audio", "interpolation");
    sound_set_interpolation(same_text(mode, "linear")  ? kInterpolationLinear
                            : same_text(mode, "cubic") ? kInterpolationCubic
                                                       : kInterpolationOff);
    // [audio] native_sound / native_reverb: the music and the sound effects played by the native
    // sequencer (NTR_NATIVE_SOUND=1/0 overrides the first; =mute plays them silent, =music and
    // =sfx keep the other part on the channels, =sfxmute plays the sound effects silent, for the
    // comparisons of tools/tests/compare_native_sound.py).
    const char* native_env = std::getenv("NTR_NATIVE_SOUND");
    const bool native = native_env ? std::string(native_env) != "0" : g_app.config.get_bool("audio", "native_sound");
    sound_set_native(native, g_app.config.get_bool("audio", "native_reverb"));
    sound_set_levels(g_app.config.get_int("audio", "music_volume", 0, 100), g_app.config.get_int("audio", "effects_volume", 0, 100));
}

// [video] interface (Display page): the DS's own screens or the port's. The online game and the phone (its on-screen
// buttons) keep the game's.
enum class Interface { Original, New };

Interface interface_setting() {
    return native_pages_exist() && same_text(g_app.config.get("video", "interface"), "native") ? Interface::New : Interface::Original;
}

touch::Rect phone_safe_area(float w, float h);  // below, with the layouts

// Whether the themes' pages are read on this phone as it is held: lying on its side, or a tablet (ui::page_fits). Android
// counts a window in the screen's own dots, several to a point. NTR_PHONE_SCALE says how many, for the tests.
bool phone_shows_pages() {
    int w = 0, h = 0;
    if (!g_video.window || !SDL_GetWindowSize(g_video.window, &w, &h)) return false;
    static const char* const asked = std::getenv("NTR_PHONE_SCALE");
    const float scale = asked ? float(std::atof(asked)) : SDL_GetWindowDisplayScale(g_video.window) / std::max(0.1f, SDL_GetWindowPixelDensity(g_video.window));
    const touch::Rect safe = phone_safe_area(float(w), float(h));
    return ui::page_fits(safe.w / std::max(1.0f, scale), safe.h / std::max(1.0f, scale));
}

// [video] theme and game_menus (Display page): the look of our menus, and whether the game shows them or the DS's own. An
// upright phone, a second window, the online game and a replay keep the game's screens. The pause menu has the theme either way.
// One switch for the themes. false: only Inazuma and "DS original" are listed, the DS's own menus and the pause menu's own look, whatever the settings
// file says (it is kept). The launcher has the same switch (`themesOffered` in source.ts). NTR_THEME asks for one in a test.
constexpr bool kThemesOffered = false;
bool themes_offered() {
    static const bool asked = std::getenv("NTR_THEME") != nullptr;
    return (kThemesOffered || asked) && native_pages_exist();
}

PageTheme theme_setting() {
    if (!themes_offered() || interface_setting() == Interface::New || (g_video.phone && !phone_shows_pages()) || g_video.second_window || online_rules()) return PageTheme::None;
    if (!same_text(g_app.config.get("video", "game_menus"), "modern")) return PageTheme::None;
    const std::string v = g_app.config.get("video", "theme");
    return same_text(v, "arcade") ? PageTheme::Arcade : same_text(v, "victory_light") ? PageTheme::VictoryLight : same_text(v, "victory_dark") ? PageTheme::VictoryDark : PageTheme::Inazuma;
}

// [video] text_font: what the letters of the DS's screens are written in. Our own screens have their fonts.
// GameHd: the game's font, traced from the cartridge; not in the menu any more, NTR_INTERFACE=original_hd shows it.
enum class TextFont { Ds, GameHd, Sharp };

TextFont text_font_setting() {
    if (g_as_on_ds.on) return TextFont::Ds;
    const std::string v = g_app.config.get("video", "text_font");
    if (interface_setting() == Interface::New) return TextFont::Ds;
    return same_text(v, "modern") ? TextFont::Sharp : same_text(v, "traced") ? TextFont::GameHd : TextFont::Ds;
}

void apply_native_screens() {
    const bool asked = interface_setting() == Interface::New;
    text_hd_own_strokes(text_font_setting() != TextFont::Ds && !online_rules());
    text_hd_names_own(asked && !online_rules());  // redrawn, the DS's keep their shape
    native_pages_enable(asked && !g_video.phone && !online_rules());
    native_pages_theme(theme_setting());
    ui::use_game_fonts(game_font);
    // The match's display takes the place of the small screen of widescreen; everywhere else the DS's two screens stay.
    native_match_enable(asked && button_play_on() && !g_video.phone && !online_rules() && !g_replay.active && g_video.overlay &&
                        g_video.widescreen > 0 && !g_video.swap);
}

int overlay_main();  // below

// The PC's language when it is one of the project's six, else nothing (English stays).
std::string pc_language() {
    std::string found;
    int count = 0;
    if (SDL_Locale** list = SDL_GetPreferredLocales(&count)) {
        const std::string first = count > 0 && list[0]->language ? list[0]->language : "";
        for (const char* ours : {"en", "fr", "it", "ja", "es", "de"})
            if (same_text(first, ours)) found = ours;
        SDL_free(list);
    }
    return found;
}

// The phone, the online game, a second window and a replay keep the game's own dialogue box and field menu, and without
// a window there is nothing to draw ours on.
bool sharp_text() {
    return !g_video.phone && !g_video.second_window && !online_rules() && text_font_setting() != TextFont::Ds && !g_app.headless &&
           g_video.renderer && !g_replay.active;
}

void take_window_text() {
    for (int i = 0; i < 2; i++) window_text::take(i, gpu2d_window_letters(i));
}

// The story's box in the look of the pages: not during a match, whose display stays the game's, nor on a phone.
bool themed_talk() { return theme_setting() != PageTheme::None && !g_video.phone && !native_in_match(); }

void apply_dialogue_box(bool jumped) {
    const bool whole = (!g_video.phone || phone_shows_pages()) && !g_video.second_window && !online_rules();
    const bool ours = whole && !g_video.phone && interface_setting() == Interface::New && !g_app.headless && g_video.renderer && !g_replay.active;
    const bool sharp = sharp_text();
    text_hd_window(sharp);
    text_hd_window_font(text_font_setting() == TextFont::Sharp);
    const bool themed = whole && theme_setting() != PageTheme::None && !g_app.headless && g_video.renderer && !g_replay.active;
    dialogue_view_frame(ours || (themed && themed_talk()) ? DialogueStyle::Ours : sharp ? DialogueStyle::Sharp : DialogueStyle::None, jumped, g_video.filter == Filter::Redrawn);
    field_menu_frame(ours || themed, whole, jumped, !themed);
    field_map_frame(ours && g_video.overlay && overlay_main() == 1);
}

void restart_audio_queue();  // below
void start_audio();          // below

// The game's frame is late and the device has nothing left to play: what it played goes on and fades out.
// Called with the stream's lock held, from SDL's get callback.
void play_on(SDL_AudioStream* stream, int count) {
    if (g_sound.tail_played) return;
    int made = 0;
    const int16_t* more = g_sound.stretch.conceal(std::min(count, 4096), made);
    if (made <= 0) {
        g_sound.tail_played = true;
        return;
    }
    SDL_PutAudioStreamData(stream, more, made * 4);
    g_sound.history.push(more, made);
}

// Called with the stream's lock held (in host_audio_push(), on a queue-overflow frame drop): appends a short mirrored fade-to-zero tail
// so the stream never hard-cuts to zero, and pushes it to AudioHistory to stay sample-aligned.
void play_audio_tail(SDL_AudioStream* stream) {
    if (g_sound.tail_played) return;
    g_sound.tail_played = true;
    const int n = std::min(g_sound.history.filled(), kTailSamples);
    if (n <= 0) return;
    int16_t last[kTailSamples * 2];
    int16_t tail[kTailSamples * 2];
    g_sound.history.copy(n, n, last);
    audio_tail(last, n, tail, kTailSamples);
    SDL_PutAudioStreamData(stream, tail, int(sizeof tail));
    g_sound.history.push(tail, kTailSamples);
}

// The sound queued and not played yet goes, ending in a 5 ms fade instead of a cut (a savestate
// loaded, the pause). The queue's samples are the newest of the history: the fade takes the
// next ones the device would have played. Checked against `silenced` (not `tail_played`) so a
// pause right after an overflow drop still clears the queue and fades smoothly from the head.
void fade_out_audio_queue() {
    if (!g_sound.stream) return;
    SDL_LockAudioStream(g_sound.stream);
    if (!g_sound.silenced) {
        const int queued = std::min(SDL_GetAudioStreamQueued(g_sound.stream) / 4, AudioHistory::kSize);
        SDL_ClearAudioStream(g_sound.stream);
        int16_t fade[kPauseFadeSamples * 2];
        const int len = prepare_pause_fade(g_sound.history, queued, g_sound.tail_played, fade, kPauseFadeSamples);
        if (len > 0) {
            SDL_PutAudioStreamData(g_sound.stream, fade, len * 4);
            g_sound.history.push(fade, len);
        }
        g_sound.tail_played = true;
        g_sound.silenced = true;
    }
    SDL_UnlockAudioStream(g_sound.stream);
}

// The device's own format and block size, for the log and the smallest queue: the device
// takes a whole block at a time, so the queue must hold two of them and a frame.
struct AudioFit { SDL_AudioDeviceID device = 0; int freq = 0, frames = 0; } g_audio_fit;

void fit_audio_device() {
    SDL_AudioSpec spec{};
    int frames = 0;
    const SDL_AudioDeviceID dev = SDL_GetAudioStreamDevice(g_sound.stream);
    if (!dev || !SDL_GetAudioDeviceFormat(dev, &spec, &frames) || spec.freq <= 0) return;
    g_audio_fit = {dev, spec.freq, frames};
    const char* name = SDL_GetAudioDeviceName(dev);
    NTR_LOG("[host] audio: %s, %s, %d Hz, %d channels, blocks of %d samples (%.1f ms)\n", SDL_GetCurrentAudioDriver(),
            name ? name : "?", spec.freq, spec.channels, frames, frames * 1e3 / spec.freq);
    const double block = frames * kSoundHz / spec.freq;
    g_sound.pacer.set_min_target(int(2 * block + kSoundHz / kDsFrameHz));
}

// Another default device of the same format (speakers to headphones) sends no event, whatever its
// block size: looked at about once a second.
void refit_audio_device() {
    static int pushes = 0;
    if (++pushes % 64) return;
    SDL_AudioSpec spec{};
    int frames = 0;
    const SDL_AudioDeviceID dev = SDL_GetAudioStreamDevice(g_sound.stream);
    if (!dev || !SDL_GetAudioDeviceFormat(dev, &spec, &frames) || spec.freq <= 0) return;
    if (dev != g_audio_fit.device || spec.freq != g_audio_fit.freq || frames != g_audio_fit.frames) fit_audio_device();
}

// SDL's audio device events: a device plugged in or out, or the default one changing format
// (on Windows, another default device: SDL moves the sound to it by itself, with a gap the
// game cannot avoid). Logged, so a cut in a player's log can be told from one of ours.
void track_audio_device(const SDL_Event& ev) {
    if (ev.type != SDL_EVENT_AUDIO_DEVICE_ADDED && ev.type != SDL_EVENT_AUDIO_DEVICE_REMOVED &&
        ev.type != SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED)
        return;
    if (ev.adevice.recording) return;
    const bool ours = g_sound.stream && ev.adevice.which == SDL_GetAudioStreamDevice(g_sound.stream);
    // The devices there at the start are announced as added too: those are no change.
    if (ev.type == SDL_EVENT_AUDIO_DEVICE_ADDED && !g_sound.known.insert(ev.adevice.which).second) return;
    if (ev.type == SDL_EVENT_AUDIO_DEVICE_ADDED && g_sound.wanted && !g_sound.stream) start_audio();  // there was none at the start
    g_sound.device_events++;
    if (g_app.pacing_log) g_sound.diagnostic.break_interval();
    const char* name = SDL_GetAudioDeviceName(ev.adevice.which);
    NTR_LOG("[audio] device %s: %s%s at frame %llu\n",
            ev.type == SDL_EVENT_AUDIO_DEVICE_ADDED     ? "added"
            : ev.type == SDL_EVENT_AUDIO_DEVICE_REMOVED ? "removed"
                                                        : "format changed",
            name ? name : "?", ours ? " (the game's)" : "", (unsigned long long)g_clock.frame);
    if (ours && ev.type == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED) fit_audio_device();
}

void start_audio() {
    if (g_app.pacing_log) g_sound.diagnostic.begin(SDL_GetTicksNS(), audio_diagnostic_counters());
    g_sound.wanted = true;
    if (std::getenv("NTR_MUTE")) return;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, kSoundRate};
        g_sound.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    }
    if (!g_sound.stream) {
        NTR_LOG("[host] audio output unavailable; continuing silently\n");
        log_sdl_fallback_detail("audio");
        return;
    }
    constexpr size_t kPreallocFrames = 4096;
    g_sound.silence_buf.assign(kPreallocFrames * 2, 0);
    g_sound.fade_buf.resize(kPreallocFrames * 2);
    SDL_SetAudioStreamGain(g_sound.stream, volume_gain());
    SDL_LockAudioStream(g_sound.stream);
    g_sound.history.clear();
    g_sound.tail_played = true;
    g_sound.silenced = true;
    SDL_UnlockAudioStream(g_sound.stream);
    g_sound.device_resumed = false;
    // The device asked for more than the stream had (SDL may ask a few bytes ahead: not that).
    // The audio thread holds the stream's lock here.
    SDL_SetAudioStreamGetCallback(
        g_sound.stream,
        [](void*, SDL_AudioStream* stream, int additional, int) {
            if (additional < 256) return;
            if (g_sound.missing < (1 << 28)) g_sound.missing += additional / 4;  // the pause: no overflow
            play_on(stream, additional / 4);
        },
        nullptr);
    fit_audio_device();
    restart_audio_queue();  // the device starts before the first frame's sound: no hiccup
    // Leave the audio device paused until the first host_audio_push() pre-fills the stream,
    // avoiding pre-boot underruns while ROM and setup initialization finish.
    int count = 0;
    if (SDL_AudioDeviceID* devices = SDL_GetAudioPlaybackDevices(&count)) {
        g_sound.known.insert(devices, devices + count);
        SDL_free(devices);
    }
}

// The queue was emptied on purpose (a savestate loaded, a rewind): the device running out of
// it is no hiccup (AudioPacer::restart).
void restart_audio_queue() {
    if (g_app.pacing_log) g_sound.diagnostic.break_interval();
    g_sound.pacer.restart();
    g_sound.missing = 0;
    g_sound.gap = true;
}

// The gamepad's vibrations (rumble.h): one short pulse at a time, on the gamepad in the player's hands.
struct {
    RumbleMotors motors;
    SDL_JoystickID pad = 0;
} g_rumble;

void rumble_stop() {
    if (!g_rumble.motors.stop(SDL_GetTicks())) return;
    if (SDL_Gamepad* pad = SDL_GetGamepadFromID(g_rumble.pad)) SDL_RumbleGamepad(pad, 0, 0, 0);
}

void rumble_frame() {
    const RumblePulse pulse = match_rumble();
    static const bool logged = std::getenv("NTR_RUMBLE_LOG") != nullptr;
    if (logged && pulse) NTR_LOG("[rumble] frame %llu: a pulse of %.1f %.1f for %d ms\n", (unsigned long long)g_clock.frame, pulse.low, pulse.high, pulse.ms);
    if (!g_in.focus.any() || fast_forward() || g_in.rewinding) return rumble_stop();
    if (!pulse) return;
    const SDL_JoystickID id = ui::held_gamepad();
    SDL_Gamepad* pad = id ? SDL_GetGamepadFromID(id) : nullptr;
    RumbleMotors::Order order;
    if (!pad || !g_rumble.motors.play(pulse, rumble_strength(g_app.config.get("gamepad", "rumble")), SDL_GetTicks(), order)) return;
    g_rumble.pad = id;
    const bool done = SDL_RumbleGamepad(pad, order.low, order.high, order.ms);
    if (logged) NTR_LOG("[rumble] the gamepad: %d %d%s\n", order.low, order.high, done ? "" : ", it cannot");
}

// The pause and the menu: the sound fades out in 5 ms (pausing the device cut it at once, with
// a click) and the device plays silence until the game goes on, where it fades in.
void audio_pause() {
    fade_out_audio_queue();
    rumble_stop();
}

void audio_resume() { restart_audio_queue(); }

// ===========================================================================================
// Bindings and shortcuts
// ===========================================================================================

// The place on the keyboard of a key of the [keyboard] section: by its name there with
// keyboard.by_position, else (older files) by the name the current layout prints on it.
SDL_Scancode key_place(const std::string& name, bool by_position) {
    if (by_position) return SDL_GetScancodeFromName(name.c_str());
    const SDL_Keycode key = SDL_GetKeyFromName(name.c_str());
    if (key == SDLK_UNKNOWN) return SDL_SCANCODE_UNKNOWN;
    const SDL_Scancode place = SDL_GetScancodeFromKey(key, nullptr);
    return place != SDL_SCANCODE_UNKNOWN ? place : SDL_GetScancodeFromName(name.c_str());
}

// The [keyboard] defaults before keyboard.by_position (engine 0.1.60 and older), as SDL key
// names. A file without by_position was written then.
const std::pair<const char*, const char*> kOldKeyDefaults[] = {
    {"A", "X"}, {"B", "Z"}, {"X", "S"}, {"Y", "A"}, {"L", "Q"}, {"R", "W"}, {"START", "Return"},
    {"SELECT", "Right Shift, Backspace"}, {"UP", "Up"}, {"DOWN", "Down"}, {"LEFT", "Left"}, {"RIGHT", "Right"},
    {"menu", "Escape"}, {"fast_forward", "Tab"}, {"fast_forward_toggle", "F2"}, {"turbo", "C"}, {"turbo_toggle", "F3"},
    {"screenshot", "F12"}, {"debug_dump", "F8"}, {"fullscreen", "F11"}, {"save_state", "F5"}, {"load_state", "F9"},
    {"state_slot_prev", "F6"}, {"state_slot_next", "F7"}, {"rewind", "R"}, {"pause", "P"}, {"swap_screens", "F4"}};

bool same_keys(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (SDL_strcasecmp(a[i].c_str(), b[i].c_str()) != 0) return false;
    }
    return true;
}

// A settings file from before keyboard.by_position (its keys are the names the layout prints)
// gets the keys by place: a key still at its old default takes the new default, a key the
// player chose is kept, at the same place on the keyboard (read with the layout in use now).
// Where a new default uses a key the player chose for something else, the player's choice
// wins and the new default loses that key. Then saved, with by_position = true.
void migrate_keyboard() {
    Config& cfg = g_app.config;
    const Config::Entry* marker = cfg.find("keyboard", "by_position");
    if (marker && marker->line != 0) return;
    bool from_file = false;
    for (const auto& [key, old] : kOldKeyDefaults) {
        const Config::Entry* entry = cfg.find("keyboard", key);
        from_file |= entry && entry->line != 0;
    }
    if (!from_file) return;  // only the built-in defaults: already by place
    std::map<std::string, std::vector<std::string>> chosen, fresh;  // the player's keys, the new defaults
    std::set<SDL_Scancode> taken;
    for (const auto& [key, old] : kOldKeyDefaults) {
        const Config::Entry* entry = cfg.find("keyboard", key);
        const std::vector<std::string> items = entry && entry->line != 0 ? setting_list(entry->value) : setting_list(old);
        if (same_keys(items, setting_list(old))) {
            fresh[key] = setting_list(config_default("keyboard", key));
            continue;
        }
        std::vector<std::string>& out = chosen[key];
        for (const std::string& name : items) {
            const SDL_Scancode place = key_place(name, false);
            if (place == SDL_SCANCODE_UNKNOWN) {
                cfg.warn(*entry, "unknown key \"" + name + "\"");
                continue;
            }
            out.push_back(SDL_GetScancodeName(place));
            taken.insert(place);
        }
    }
    auto join = [](const std::vector<std::string>& items) {
        std::string text;
        for (const std::string& item : items) text += (text.empty() ? "" : ", ") + item;
        return text;
    };
    for (const auto& [key, items] : chosen) cfg.set("keyboard", key, join(items));
    for (const auto& [key, items] : fresh) {
        std::vector<std::string> kept;
        for (const std::string& name : items) {
            if (!taken.count(SDL_GetScancodeFromName(name.c_str()))) kept.push_back(name);
        }
        cfg.set("keyboard", key, join(kept));
    }
    cfg.set("keyboard", "by_position", "true");
    NTR_LOG("[config] keys moved to by_position (%zu chosen by the player kept)\n", chosen.size());
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, cfg))
        NTR_LOG("[host] cannot write %s\n", g_app.config_path.c_str());
}

// Engine 0.1.61: the controller's left trigger (L2) moved from turbo (A held) to rewind. A file
// that still has the old pair (turbo = lefttrigger, no rewind button) gets the new one; any other
// choice of the player is kept.
void migrate_gamepad() {
    Config& cfg = g_app.config;
    const Config::Entry* turbo = cfg.find("gamepad", "turbo");
    const Config::Entry* rewind = cfg.find("gamepad", "rewind");
    if (!turbo || turbo->line == 0 || SDL_strcasecmp(turbo->value.c_str(), "lefttrigger") != 0) return;
    if (rewind && rewind->line != 0 && !rewind->value.empty()) return;
    cfg.set("gamepad", "turbo", "");
    cfg.set("gamepad", "rewind", "lefttrigger");
    NTR_LOG("[config] controller: left trigger moved from turbo to rewind\n");
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, cfg))
        NTR_LOG("[host] cannot write %s\n", g_app.config_path.c_str());
}

// 4.8.d: every button also has a key for the right hand (J, K, I, U, O; Space for L), beside WASD. A file whose six
// buttons still have the keys of before gets them, unless one of these does something else.
void migrate_right_hand() {
    Config& cfg = g_app.config;
    // Once: a file with by_label (which came with these keys) has had its turn.
    const Config::Entry* label = cfg.find("gamepad", "by_label");
    if (!label || label->line != 0) return;
    static constexpr const char* kKeys[][3] = {{"A", "V", "J"}, {"B", "C", "K"}, {"X", "X", "I"},
                                               {"Y", "Z", "U"}, {"L", "Q", "Space"}, {"R", "E", "O"}};
    for (const auto& [button, key, fresh] : kKeys) {
        const Config::Entry* entry = cfg.find("keyboard", button);
        if (!entry || entry->line == 0 || !same_text(entry->value, key)) return;
        for (int b = 0; b < kBindCount; b++)
            if (const Config::Entry* other = cfg.find("keyboard", kBindNames[b]))
                for (const std::string& name : setting_list(other->value))
                    if (same_text(name, fresh)) return;
    }
    for (const auto& [button, key, fresh] : kKeys) cfg.set("keyboard", button, std::string(key) + ", " + fresh);
    cfg.set("gamepad", "by_label", label->value);
    NTR_LOG("[config] keyboard: a second key for each button, for the right hand\n");
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, cfg))
        NTR_LOG("[host] cannot write %s\n", g_app.config_path.c_str());
}

// [gamepad] by_label: A, B, X and Y as printed on the gamepad just plugged in, as long as the player has not moved them
// (they are then the Nintendo places, or the Xbox ones). The places are written in the settings, so that the menu, the
// hints and the launcher show the same.
// What the gamepads hold (pad_holds.h), kept from SDL's events as they come in. The press that makes View + Menu becomes
// kMenuTogether, one more button of the pause menu's: the lists of events (the game, the menu, photo mode) all read it.
constexpr Uint8 kMenuTogether = 0xF0;  // no button of SDL's
std::mutex g_pad_holds_lock;  // SDL may read the gamepads on a thread of its own
PadHolds g_pad_holds;

void read_bindings();  // below
void follow_pad_letters(SDL_Gamepad* pad) {
    Config& cfg = g_app.config;
    if (!cfg.get_bool("gamepad", "by_label") || SDL_IsJoystickVirtual(SDL_GetGamepadID(pad))) return;
    static constexpr const char* kButtons[4] = {"A", "B", "X", "Y"};
    static constexpr const char* kPlaces[2][4] = {{"south", "east", "west", "north"}, {"east", "south", "north", "west"}};
    int now = -1;
    for (int p = 0; p < 2; p++) {
        bool same = true;
        for (int i = 0; i < 4; i++) same = same && same_text(cfg.get("gamepad", kButtons[i]), kPlaces[p][i]);
        if (same) now = p;
    }
    if (now < 0) return;
    const bool nintendo = SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_A;
    if (now == int(nintendo)) return;
    for (int i = 0; i < 4; i++) cfg.set("gamepad", kButtons[i], kPlaces[nintendo][i]);
    NTR_LOG("[config] gamepad: A, B, X and Y follow its letters (A = %s)\n", kPlaces[nintendo][0]);
    read_bindings();
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, cfg))
        NTR_LOG("[host] cannot write %s\n", g_app.config_path.c_str());
}

void read_bindings() {
    const Config& cfg = g_app.config;
    g_in.keys.clear();
    g_in.pad.clear();
    const std::string stick = cfg.get("gamepad", "cursor_stick");
    g_stylus.stick = same_text(stick, "off") ? 0 : same_text(stick, "left") ? 2 : 1;
    g_stylus.speed = float(cfg.get_int("gamepad", "cursor_speed", 1, 10));
    g_stylus.accelerate = cfg.get_bool("gamepad", "cursor_acceleration");
    const bool by_position = cfg.get_bool("keyboard", "by_position");
    for (int b = 0; b < kBindCount; b++) {
        if ((b == kBindPhoto || b == kBindGoalReplay) && !photo_and_replays_on()) continue;
        if (const Config::Entry* entry = cfg.find("keyboard", kBindNames[b])) {
            for (const std::string& name : setting_list(entry->value)) {
                const SDL_Scancode key = key_place(name, by_position);
                if (key == SDL_SCANCODE_UNKNOWN) cfg.warn(*entry, "unknown key \"" + name + "\"");
                else g_in.keys.push_back({key, b});
            }
        }
        if (const Config::Entry* entry = cfg.find("gamepad", kBindNames[b])) {
            for (std::string name : setting_list(entry->value)) {
                const char sign = name.back();
                if (sign == '+' || sign == '-') name.pop_back();
                PadBind pb;
                pb.bind = b;
                pb.button = gamepad_button(name);
                if (pb.button == SDL_GAMEPAD_BUTTON_INVALID) {
                    pb.axis = SDL_GetGamepadAxisFromString(name.c_str());
                    pb.dir = sign == '-' ? -1 : 1;
                    if (pb.axis == SDL_GAMEPAD_AXIS_INVALID) {
                        cfg.warn(*entry, "unknown gamepad button or axis \"" + name + "\"");
                        continue;
                    }
                }
                g_in.pad.push_back(pb);
            }
        }
    }
    const bool alone = std::any_of(g_in.pad.begin(), g_in.pad.end(), [](const PadBind& p) {
        return p.bind == kBindMenu && (p.button == SDL_GAMEPAD_BUTTON_BACK || p.button == SDL_GAMEPAD_BUTTON_START);
    });
    const std::lock_guard lock(g_pad_holds_lock);
    g_pad_holds.together = !alone;
}

void flip_fullscreen() {
    SDL_Window* target = (g_sub.window && g_in.focus.secondary && !g_in.focus.primary) ? g_sub.window : g_video.window;
    const bool on = SDL_GetWindowFlags(target) & SDL_WINDOW_FULLSCREEN;
    SDL_SetWindowFullscreen(target, !on);
    if (target != g_video.window) return;
    // The menu's "Display mode" is the same choice.
    g_video.fullscreen_applied = !on;
    g_app.config.set("video", "fullscreen", on ? "false" : "true");
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, g_app.config))
        NTR_LOG("[host] %s cannot be written\n", g_app.config_path.c_str());
}

void toast(const std::string& text, uint64_t ns = 2500000000ull) {
    g_video.toast = text;
    g_video.toast_since = SDL_GetTicksNS();
    g_video.toast_end = g_video.toast_since + ns;
}

// "A, B, C +4": some mods' names, in a message.
std::string first_names(const std::vector<std::string>& mods) {
    constexpr size_t kNamed = 3;
    std::string names;
    for (size_t i = 0; i < mods.size() && i < kNamed; i++) names += (i ? ", " : "") + online::sanitize_chat_text(mods[i], 40);
    if (mods.size() > kNamed) names += " +" + std::to_string(mods.size() - kNamed);
    return names;
}

// The game said "saved" but the disk refused the file (full, unplugged...): the player is told, again
// every 30 seconds while it lasts, and once when the save is written at last (arm7_card.cpp).
void refused_save_tick() {
    static std::deque<std::pair<std::string, uint64_t>> found_at_start;  // one after the other
    if (const ConfigFile found = std::exchange(g_app.config_found, ConfigFile::Whole); found != ConfigFile::Whole) {
        found_at_start.emplace_back(found == ConfigFile::Repaired
                                        ? L("Your settings file was damaged: the last good copy was taken back.")
                                        : L("Your settings file was damaged: the default settings are back."),
                                    8000000000ull);
    }
    if (static bool looked = g_app.headless; !std::exchange(looked, true) && !safe_file::room_in(fs_path(host_data_path()))) {
        NTR_LOG("[save] nothing can be written in the game's folder\n");
        found_at_start.emplace_back(L("The game cannot save: its folder is read-only, or the disk is full."), 12000000000ull);
    }
    if (static bool told = g_app.headless; !told && !mods_refused().empty()) {  // filled once the mods are loaded
        told = true;
        char text[900];  // three names of 40 letters, in any alphabet
        std::snprintf(text, sizeof text, L("Mods not used, or only in part: %s. Each one is damaged, missing or made for another version of the game."),
                      first_names(mods_refused()).c_str());
        found_at_start.emplace_back(text, 12000000000ull);
    }
    if (!found_at_start.empty() && SDL_GetTicksNS() >= g_video.toast_end) {
        toast(found_at_start.front().first, found_at_start.front().second);
        found_at_start.pop_front();
    }
    static uint64_t next = 0;  // 0: nothing refused
    const uint64_t now = SDL_GetTicksNS();
    if (!card_save_unwritten()) {
        if (next) toast(L("Your save is written now."), 4000000000ull);
        next = 0;
    } else if (now >= next) {
        toast(card_save_guest_refused()
                  ? L("Your game was not saved: your guest could not be taken out of it. Your last good save is kept.")
                  : L("Your save could not be written: the disk may be full. Make room and keep the game open, it tries again by itself."),
              10000000000ull);
        next = now + 30000000000ull;
    }
}

void finish_overlay_drag();       // below, commits an in-flight PiP drag without saving yet
void invalidate_screen_caches();  // below, with filters and shader passes

// The swap_screens shortcut: the two screens trade places (video.swap_screens, saved),
// preserving the PiP geometry (committing any in-flight drag before toggling).
void swap_screens() {
    finish_overlay_drag();
    g_video.swap = !g_video.swap;
    g_app.config.set("video", "swap_screens", g_video.swap ? "true" : "false");
    g_app.overlay_save_debounce.clear();
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, g_app.config))
        NTR_LOG("[host] cannot write %s\n", g_app.config_path.c_str());
    invalidate_screen_caches();
    second_window_title_update();
    if (g_in.touching) {  // bottom screen moved to another place or window
        g_in.touching = false;
        g_in.touch_window = 0;
        g_in.touch_twice = false;
    }
}

// One screen of the last picture scaled (nearest neighbour, any aspect) into `area`; with
// `crop`, only its 4:3 part (without the widescreen columns).
void paint_screen(SDL_Surface* dst, int which, const SDL_Rect& area, bool crop = false) {
    const uint32_t* pixels = native3d::pixels(g_last.pixels[which]);
    if (!pixels) return;
    const int s = g_last.scale[which];
    const int stride = (kScreenWidth + 2 * g_last.margin[which]) * s, src_h = kScreenHeight * s;
    const int skip = crop ? g_last.margin[which] * s : 0;
    const int src_w = stride - 2 * skip;
    for (int y = 0; y < area.h; y++) {
        const uint32_t* src = pixels + size_t(y * src_h / area.h) * stride + skip;
        auto* out = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(dst->pixels) + size_t(area.y + y) * dst->pitch) +
                    area.x;
        for (int x = 0; x < area.w; x++) out[x] = src[x * src_w / area.w];
    }
}

// Width of a screen of the last picture in native pixels (256, or 308/340/448 when widescreen).
int last_width(int which) { return kScreenWidth + 2 * g_last.margin[which]; }

// The screen a savestate is known by: the bottom one, where the game is played (the top one has the
// map), or the top one while the bottom one is of a single colour (films, loading).
int telling_screen() {
    const uint32_t* bottom = native3d::pixels(g_last.pixels[1]);
    if (!bottom) return 0;
    const size_t count = size_t(last_width(1)) * kScreenHeight * g_last.scale[1] * g_last.scale[1];
    return small_screen::one_colour(bottom, count) ? 0 : 1;
}

void write_main_screen(const std::string& path, int width, int height) {
    const int which = telling_screen();
    if (!g_last.pixels[which]) return;
    SDL_Surface* s = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_XRGB8888);
    if (!s) return;
    paint_screen(s, which, {0, 0, width, height}, true);
    if (!SDL_SavePNG(s, path.c_str())) {
        NTR_LOG("[host] cannot write %s\n", path.c_str());
        log_sdl_fallback_detail("write_main_screen");
    }
    SDL_DestroySurface(s);
}

SDL_Surface* window_surface();  // the window as it is shown, below; nullptr when it could not be made
SDL_Surface* page_surface(int w, int h);  // the open page, below; nullptr when there is none
SDL_Surface* match_surface();  // the field with the match's display, below; nullptr when it is not there

// The screenshot shortcut: the window as the player sees it (window_surface), as
// <shots dir>/<game>-<date>-<time>.png ("-2", "-3", ... when the second is taken).
void take_screenshot() {
    if (!g_last.pixels[0] || !g_last.pixels[1]) return;
    int page_w = 0, page_h = 0;
    if (g_page.shown) SDL_GetRenderOutputSize(g_video.renderer, &page_w, &page_h);
    SDL_Surface* picture = page_surface(page_w, page_h);
    if (!picture) picture = match_surface();
    if (!picture) picture = window_surface();
    std::error_code ec;
    const std::filesystem::path dir = fs_path(host_shots_path());
    std::filesystem::create_directories(dir, ec);
    const std::time_t now = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "-%Y%m%d-%H%M%S", std::localtime(&now));
    // A name that no file already has: <stem>-<date>, the stem of the version played
    // (ie2firestorm-..., ie2blizzard-...).
    const std::string named = file_stem() + std::string(stamp);
    std::string name = named;
    for (int n = 2; std::filesystem::exists(dir / (name + ".png"), ec); n++) name = named + "-" + std::to_string(n);
    const std::string path = utf8_string(dir / (name + ".png"));
    const bool written = picture && SDL_SavePNG(picture, path.c_str());
    SDL_DestroySurface(picture);
    if (written) {
        NTR_LOG("[host] screenshot saved to %s\n", path.c_str());
        toast(L("Screenshot: ") + name + ".png");
    } else {
        NTR_LOG("[host] cannot save the screenshot %s\n", path.c_str());
        log_sdl_fallback_detail("screenshot");
        toast(L("Could not save the screenshot"));
    }
}

// F6/F7: moves to another slot and tells which one, with its date when it holds a state.
void step_slot(int delta) {
    g_in.slot = (g_in.slot - 1 + delta + kStateSlots) % kStateSlots + 1;
    const std::string what = savestate_describe(g_in.slot);
    char slot[200];
    std::snprintf(slot, sizeof slot, what.empty() ? L("Slot %d is empty") : L("Slot %d"), g_in.slot);
    std::string text = slot;
    if (!what.empty() && std::isdigit(uint8_t(what[0]))) text += ": " + what;
    toast(text);
}

bool SDLCALL pad_holds_filter(void*, SDL_Event* ev) {
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        const std::lock_guard lock(g_pad_holds_lock);
        if (g_pad_holds.button(ev->gbutton.which, ev->gbutton.button, ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_GetTicks()))
            ev->gbutton.button = kMenuTogether;
    } else if (ev->type == SDL_EVENT_GAMEPAD_REMOVED) {
        const std::lock_guard lock(g_pad_holds_lock);
        g_pad_holds.unplugged(ev->gdevice.which);
    }
    return true;
}
void pad_opened(SDL_Gamepad* pad) {
    const SDL_JoystickID id = SDL_GetGamepadID(pad);
    {
        const std::lock_guard lock(g_pad_holds_lock);
        g_pad_holds.opened(id, SDL_GetTicks());
    }
    SDL_UpdateGamepads();  // what it holds already
    // SDL sends no press for a button it already knew to be down. Its lock: no release comes in between.
    SDL_LockJoysticks();
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(pad, SDL_GamepadButton(b))) {
            const std::lock_guard lock(g_pad_holds_lock);
            g_pad_holds.button(id, b, true, SDL_GetTicks());
        }
    SDL_UnlockJoysticks();
}
bool pad_button_shown(SDL_Gamepad* pad, int button) {
    // SDL first: it takes its own lock on the gamepads, and may call the filter above with it.
    const bool down = SDL_GetGamepadButton(pad, SDL_GamepadButton(button));
    const SDL_JoystickID id = SDL_GetGamepadID(pad);
    const std::lock_guard lock(g_pad_holds_lock);
    return g_pad_holds.shown(id, button, down, SDL_GetTicks());
}
bool pad_holds_waiting() {
    const std::lock_guard lock(g_pad_holds_lock);
    return g_pad_holds.waiting(SDL_GetTicks());
}

bool pad_bind_active(SDL_Gamepad* pad, const PadBind& b) {
    if (b.button != SDL_GAMEPAD_BUTTON_INVALID) return pad_button_shown(pad, b.button);
    return SDL_GetGamepadAxis(pad, SDL_GamepadAxis(b.axis)) * b.dir > 16000;
}

void photo_request();       // below, with photo mode
bool replay_event(const SDL_Event& ev);  // below, with goal replays
void replay_end();                        // below
std::string replay_unavailable();        // below
std::string replay_notice_text();        // below
uint64_t touch_held();      // the touch controls' buttons, as Bind bits (below, with the layout)
void touch_buttons_pressed();  // their menu and layout buttons

// Rebuilds the held state from the keys down, the gamepads and the touch controls, then runs
// the shortcuts whose input has just been pressed.
void refresh_input() {
    if (online_ui_captures()) {  // the online menu or the chat line has the inputs
        g_in.from_keys = g_in.from_pads = g_in.held = 0;
        g_in.buttons = 0;
        g_in.quick.clear();
        return;
    }
    g_in.from_keys = 0;
    for (const KeyBind& b : g_in.keys) {
        if (g_in.down.count(b.key)) g_in.from_keys |= bit(b.bind);
    }
    g_in.from_pads = 0;
    for (SDL_Gamepad* pad : g_in.gamepads) {
        for (const PadBind& b : g_in.pad) {
            if (pad_bind_active(pad, b)) g_in.from_pads |= bit(b.bind);
        }
    }
    const uint64_t held = g_in.from_keys | g_in.from_pads | touch_held();
    const uint64_t pressed = held & ~g_in.held;
    g_in.held = held;
    g_in.buttons = g_in.quick.held(uint16_t(held & kDsButtonBits), g_clock.frame);
    g_in.ff_held = held & bit(kBindFastForward);
    g_in.turbo_held = held & bit(kBindTurbo);
    g_in.rewind_held = held & bit(kBindRewind);
    auto just = [pressed](int b) { return (pressed & bit(b)) != 0; };
    // Online: fast forward, auto A, rewind and savestates stay off; a press says why.
    const bool online = online_rules();
    if (online) {
        // The online shortcuts may share their input with these (Tab: fast forward in Solo).
        const bool online_key = just(kBindOnlinePlayers) || just(kBindOnlineChat) || just(kBindOnlineFriends);
        if (!online_key) {
            if (just(kBindFastForward) || just(kBindFastForwardToggle)) fair_play_blocked(online::FairPlayLock::FastForward);
            if (just(kBindTurbo) || just(kBindTurboToggle)) fair_play_blocked(online::FairPlayLock::AutoA);
            if (just(kBindRewind)) fair_play_blocked(online::FairPlayLock::Rewind);
            if (just(kBindSaveState) || just(kBindLoadState)) fair_play_blocked(online::FairPlayLock::Savestates);
        }
        g_in.ff_held = g_in.turbo_held = g_in.rewind_held = false;
        g_in.ff_latched = g_in.turbo_latched = false;
        online_set_players_held((held & bit(kBindOnlinePlayers)) != 0);
        if (just(kBindOnlineChat)) online_open_chat();
        if (just(kBindOnlineFriends) && !online_open_duel()) online_open_panel(ui::OnlineTab::Friends);
    } else {
        if (just(kBindFastForwardToggle)) g_in.ff_latched = !g_in.ff_latched;
        if (just(kBindTurboToggle)) g_in.turbo_latched = !g_in.turbo_latched;
        if (g_in.hold_toggles) {  // no key to keep held: a press switches, like the _toggle keys
            if (just(kBindFastForward)) g_in.ff_latched = !g_in.ff_latched;
            if (just(kBindTurbo)) g_in.turbo_latched = !g_in.turbo_latched;
            g_in.ff_held = g_in.turbo_held = false;
        }
    }
    if (just(kBindScreenshot)) g_in.want_screenshot = true;
    if (just(kBindDebugDump)) {
        debug_dump("F8");
        g_auto.dump_bmp_frame = g_clock.frame + 1;
    }
    if (just(kBindFullscreen)) flip_fullscreen();
    if (just(kBindSaveState) && !online) savestate_request_save(g_in.slot);
    if (just(kBindLoadState) && !online) savestate_request_load(g_in.slot);
    if (just(kBindSlotPrev)) step_slot(-1);
    if (just(kBindSlotNext)) step_slot(1);
    if (just(kBindMenu)) g_in.want_menu = true;  // online: the online menu (end_windowed_frame)
    if (just(kBindPause) && !online) g_in.want_pause = true;  // online: the game never stops
    if (just(kBindPhoto) && !online) photo_request();
    if (just(kBindGoalReplay) && !online) g_replay.want = true;
    if (just(kBindSwapScreens)) swap_screens();
    if (just(kBindTouchTap)) g_stylus.tap_left = 6;  // long enough for every touch the game reads
    touch_buttons_pressed();
}

// A non-repeat key press or a gamepad button press bound to `b` (used while paused and in
// the menu, where held state is not tracked).
bool event_is(const SDL_Event& ev, int b) {
    if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
        for (const KeyBind& k : g_in.keys) {
            if (k.bind == b && k.key == ev.key.scancode) return true;
        }
    }
    if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        if (ev.gbutton.button == kMenuTogether) return b == kBindMenu;
        for (const PadBind& p : g_in.pad) {
            if (p.bind == b && p.button == ev.gbutton.button) return true;
        }
    }
    return false;
}

// Opens a gamepad that was plugged in, or closes one that was removed.
void gamepad_hotplug(const SDL_Event& ev) {
    ui::gamepads_changed();
    if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
        if (SDL_Gamepad* pad = SDL_OpenGamepad(ev.gdevice.which)) {
            g_in.gamepads.push_back(pad);
            pad_opened(pad);
            NTR_LOG("[host] gamepad: %s (%s)\n", SDL_GetGamepadName(pad) ? SDL_GetGamepadName(pad) : "?",
                    SDL_GetGamepadStringForType(SDL_GetGamepadType(pad)));
            follow_pad_letters(pad);
        }
        return;
    }
    auto it = std::find_if(g_in.gamepads.begin(), g_in.gamepads.end(),
                           [&](SDL_Gamepad* pad) { return SDL_GetGamepadID(pad) == ev.gdevice.which; });
    if (it != g_in.gamepads.end()) {
        NTR_LOG("[host] gamepad unplugged%s\n", ui::gamepad_gone() ? ", the one in use" : "");
        SDL_CloseGamepad(*it);
        g_in.gamepads.erase(it);
    }
}

// ===========================================================================================
// Layout
// ===========================================================================================

// The size drawing works in: the layout's logical units, or the window's pixels in the
// overlay layout (no logical presentation: it fills any window shape).
void logical_size(int& w, int& h) {
    if (g_video.free_shape) {
        w = h = 0;
        SDL_GetCurrentRenderOutputSize(g_video.renderer, &w, &h);
        w = std::max(w, 1);
        h = std::max(h, 1);
        return;
    }
    w = g_video.wide ? kWideW : g_video.layout == Layout::SideBySide ? kScreenWidth * 2 : kScreenWidth;
    h = g_video.wide ? kWideH : g_video.layout == Layout::SideBySide ? kScreenHeight : kScreenHeight * 2;
}

// Wide layout: the column with both screens, and the enlarged bottom screen next to it.
SDL_FRect column_rect() { return {g_video.column_right ? kWideW - kColumnW : 0, 0, kColumnW, kWideH}; }
SDL_FRect big_screen_rect() { return {g_video.column_right ? 0 : kColumnW, 0, kWideW - kColumnW, kWideH}; }

bool inside(const SDL_FRect& r, float x, float y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

// Width over height of a screen texture: 4:3, or about 16:10 / 16:9 / 21:9 with the widescreen columns.
float screen_aspect(int which) { return float(kScreenWidth + 2 * g_video.margin[which]) / kScreenHeight; }

// The largest rectangle of that aspect in `box`, centered (the whole box when it is that shape within half a percent).
SDL_FRect fit_rect(const SDL_FRect& box, float aspect) {
    const second_win::Rect r = second_win::fit_aspect({box.x, box.y, box.w, box.h}, aspect);
    return {r.x, r.y, r.w, r.h};
}

// Wide (16:10, 16:9), ultrawide and single layouts: which screen is large (0 top, 1 bottom). The bottom one
// unless swapped: it has the 3D while walking around (the top one has the map).
int overlay_main() { return g_video.swap ? 0 : 1; }

// Overlay layout, in window pixels: the large screen's area (16:10, 16:9 or 21:9 while widescreen is on, so
// it does not jump when a picture comes without 3D; that one is drawn centered in it).
SDL_FRect overlay_main_area(float w, float h) {
    return fit_rect({0, 0, w, h}, float(kScreenWidth + 2 * g_video.widescreen) / kScreenHeight);
}

// The margin between the small screen and the window edges at the snap spots.
float overlay_pad(float w, float h) { return std::round(std::min(w, h) * 0.015f); }

// A 2D page drawn with the 3D engine on the small screen (IE1's help and settings): widened, it would have black bands
// and take room from the large screen. Its 4:3 middle is shown. (Only the top screen: the other one takes touches.)
bool small_middle_only(int which) {
    return g_video.overlay && which == 0 && overlay_main() == 1 && g_video.margin[0] > 0 && gpu3d_sides_empty();
}

// The widescreen columns of a screen as drawn in its place (screen_rect).
int margin_in_view(int which) { return small_middle_only(which) ? 0 : std::max(0, g_video.margin[which]); }

// The small screen at a snap spot (or the custom place when spot is kCustomSpot).
SDL_FRect overlay_small_at(int spot, float w, float h) {
    const float sh = std::round(h * g_video.overlay_size);
    const float sw = std::round(sh * float(kScreenWidth + 2 * margin_in_view(1 - overlay_main())) / kScreenHeight);
    const float pad = overlay_pad(w, h);
    float x, y;
    if (spot == kCustomSpot) {
        x = g_video.overlay_x * w;
        y = g_video.overlay_y * h;
    } else {
        const OverlaySpot& at = kOverlaySpots[spot];
        x = pad + (w - sw - 2 * pad) * at.fx;
        y = pad + (h - sh - 2 * pad) * at.fy;
    }
    x = std::clamp(x, 0.0f, std::max(0.0f, w - sw));
    y = std::clamp(y, 0.0f, std::max(0.0f, h - sh));
    return {std::round(x), std::round(y), sw, sh};
}

// How the small screen keeps out of the way (small_screen.h), and how far the large picture has
// moved beside it: that one stays still while the stylus is down.
small_screen::Motion g_small;
float g_beside = 0;

small_screen::Rect plain(const SDL_FRect& r) { return {r.x, r.y, r.w, r.h}; }
SDL_FRect drawn(const small_screen::Rect& r) { return {r.x, r.y, r.w, r.h}; }

// Where the small screen is drawn now. When it is the one played on (swap_screens), always its place.
SDL_FRect overlay_small_rect(float w, float h) {
    const SDL_FRect home = overlay_small_at(g_video.overlay_spot, w, h);
    if (overlay_main() != 1 || g_small.up() <= 0) return home;
    const small_screen::Rect top = small_screen::raised(plain(home), overlay_pad(w, h), g_small.limit());
    return drawn(small_screen::between(plain(home), top, g_small.up()));
}

// Whether that point of the window is on the small screen, as the player sees it.
bool on_small_screen(float w, float h, float x, float y) {
    return g_video.overlay && !g_match.shown && (overlay_main() != 1 || g_small.visible()) && inside(overlay_small_rect(w, h), x, y);
}

// The large screen's place in the middle, moved beside `small` when nothing is on its sides (a menu,
// the name's keyboard, the teams: a 4:3 picture between two bands, its own or the window's).
small_screen::Rect beside_small(const SDL_FRect& middle, const SDL_FRect& small, float w, float h) {
    const int margin = g_video.margin[1];
    if (margin > 0 && !gpu3d_sides_empty()) return plain(middle);
    const float columns = float(kScreenWidth + 2 * margin), part = float(kScreenWidth) / columns;
    const small_screen::Rect full = {middle.x + middle.w * float(margin) / columns, middle.y, middle.w * part, middle.h};
    const small_screen::Rect at = small_screen::beside(full, plain(small), w, overlay_pad(w, h));
    return {at.x - at.w / part * float(margin) / columns, at.y, at.w / part, at.h};
}

// The large screen now.
SDL_FRect overlay_main_rect(float w, float h) {
    const int which = overlay_main();
    const SDL_FRect middle = fit_rect(overlay_main_area(w, h), screen_aspect(which));
    if (!g_video.overlay || which != 1 || g_beside <= 0) return middle;
    return drawn(small_screen::between(plain(middle), beside_small(middle, overlay_small_rect(w, h), w, h), g_beside));
}

// The touch controls show in the phone layout with touch.controls = on, or auto while there is
// a touch screen and no gamepad.
bool touch_controls_shown() {
    if (!g_video.phone || same_text(g_touch.mode, "off")) return false;
    if (same_text(g_touch.mode, "on")) return true;
    return g_touch.touchscreen && g_in.gamepads.empty();
}

// What the phone leaves of a drawing w by h: nothing of ours under its notch. NTR_PHONE_CUT=left,top,right,bottom is one, for the tests.
touch::Rect phone_safe_area(float w, float h) {
    touch::Rect area{0, 0, w, h};
    static const char* const cut = std::getenv("NTR_PHONE_CUT");
    int l = 0, t = 0, r = 0, b = 0;
    if (cut && std::sscanf(cut, "%d,%d,%d,%d", &l, &t, &r, &b) == 4 && l >= 0 && t >= 0 && r >= 0 && b >= 0 && float(l + r) < w / 2 && float(t + b) < h / 2)
        return {float(l), float(t), w - float(l + r), h - float(t + b)};
#ifdef __ANDROID__
    int ww = 0, wh = 0;
    SDL_Rect safe{};
    if (g_video.window && SDL_GetWindowSize(g_video.window, &ww, &wh) && ww > 0 && wh > 0 &&
        SDL_GetWindowSafeArea(g_video.window, &safe) && safe.w > 0 && safe.h > 0) {
        const float sx = w / float(ww), sy = h / float(wh);
        const float x0 = std::clamp(float(safe.x) * sx, 0.0f, w);
        const float y0 = std::clamp(float(safe.y) * sy, 0.0f, h);
        const float x1 = std::clamp(float(safe.x + safe.w) * sx, x0, w);
        const float y1 = std::clamp(float(safe.y + safe.h) * sy, y0, h);
        if (x1 > x0 && y1 > y0) area = {x0, y0, x1 - x0, y1 - y0};
    }
#endif
    return area;
}

// The phone layout for the window's size now (it turns with the device).
touch::PhoneLayout phone_layout_now() {
    int w, h;
    logical_size(w, h);
    const touch::Rect area = phone_safe_area(float(w), float(h));
#ifdef __ANDROID__
    return touch::phone_layout_in_area(area, g_video.phone_screens, touch_controls_shown(), true,
                                       g_touch.pad.hidden() && !g_replay.active);
#else
    return touch::phone_layout_in_area(area, g_video.phone_screens, touch_controls_shown());
#endif
}

// The rectangle (in the drawing's units) where each screen is drawn, for touch mapping;
// `twice` is the second copy of the bottom screen in the wide layout. False when it is not.
bool screen_rect(int which, SDL_FRect& r, bool twice = false) {
    if (g_video.phone) {
        if (twice) return false;
        const touch::PhoneLayout l = phone_layout_now();
        const touch::Rect& t = ((which == 0) != g_video.swap) ? l.first : l.second;
        r = {t.x, t.y, t.w, t.h};
        return true;
    }
    if (g_video.second_window) {
        if (twice || which != second_win::primary_screen(g_video.swap)) return false;
        int w, h;
        logical_size(w, h);
        const second_win::Rect fit =
            second_win::fit_screen(float(w), float(h), g_video.margin[which], g_video.integer_scale, g_video.widescreen);
        r = {fit.x, fit.y, fit.w, fit.h};
        return true;
    }
    if (g_video.free_shape) {
        int w, h;
        logical_size(w, h);
        if (which == overlay_main()) r = overlay_main_rect(float(w), float(h));
        else if (g_video.overlay) r = overlay_small_rect(float(w), float(h));
        else return false;  // single: not shown
        return !twice;
    }
    // In the column (or stacked), which one is on top (on the left side by side).
    const bool upper = (which == 0) != g_video.swap;
    if (g_video.layout == Layout::SideBySide) {
        if (twice) return false;
        r = {upper ? 0.0f : float(kScreenWidth), 0, float(kScreenWidth), float(kScreenHeight)};
        return true;
    }
    if (g_video.wide) {
        const int enlarged = g_video.swap ? 0 : 1;
        if (twice) {
            if (which != enlarged) return false;
            r = big_screen_rect();
            return true;
        }
        const SDL_FRect col = column_rect();
        r = {col.x, upper ? col.y : col.y + col.h / 2, col.w, col.h / 2};
        return true;
    }
    if (twice) return false;
    r = {0, upper ? 0.0f : float(kScreenHeight), float(kScreenWidth), float(kScreenHeight)};
    return true;
}

// Where the second window draws its screen (in output pixels of g_sub.renderer).
SDL_FRect second_window_screen_rect(int which) {
    int ow = 0, oh = 0;
    SDL_GetCurrentRenderOutputSize(g_sub.renderer, &ow, &oh);
    const second_win::Rect fit =
        second_win::fit_screen(float(ow), float(oh), g_video.margin[which], g_video.integer_scale);
    return {fit.x, fit.y, fit.w, fit.h};
}

// A point of the drawing over a screen drawn in `r` as a pixel of that screen, counted from
// the left edge of its 4:3 part: below 0 or past 255 over its widescreen columns, which take
// touches too (the whole picture shown is the touch screen; see touch_reach).
bool point_in_screen(const SDL_FRect& r, int which, float x, float y, int& tx, int& ty, bool clamp_outside = false) {
    return widescreen_map_touch(r.x, r.y, r.w, r.h, margin_in_view(which), x, y, clamp_outside, tx, ty);
}

// Our dialogue box has its answers elsewhere than the DS, and our menu button is not at the bag's place: a press on one of ours is given to the game where it has it,
// one where the game has its own, which are not seen, is refused.
enum class AnswerPress { None, Ours, Hidden };
AnswerPress press_answer(float x, float y, int& tx, int& ty) {
    if (g_button.shown) {
        for (const SDL_FRect& place : g_button.places) {
            if (!inside(place, x, y)) continue;
            tx = g_button.touch_x, ty = g_button.touch_y;
            return AnswerPress::Ours;
        }
        if (std::abs(tx - g_button.touch_x) <= 16 && std::abs(ty - g_button.touch_y) <= 16) return AnswerPress::Hidden;
    }
    game::Shown shown;
    if (g_dialogue.answers.empty() || !g_dialogue.answer_count || !game_shown(shown) || !shown.talk.choosing) return AnswerPress::None;
    const game::State::Box& box = shown.talk.answers;
    for (size_t i = 0; i < g_dialogue.answers.size(); i++) {
        if (!inside(g_dialogue.answers[i], x, y)) continue;
        const int answer = int(i) % g_dialogue.answer_count;
        tx = (box.x0 + box.x1) / 2;
        ty = box.y0 + (box.y1 - box.y0) * (2 * answer + 1) / (2 * g_dialogue.answer_count);
        return AnswerPress::Ours;
    }
    return tx >= box.x0 && tx < box.x1 && ty >= box.y0 && ty < box.y1 ? AnswerPress::Hidden : AnswerPress::None;
}

// The gamepad stylus at (x, y) of the bottom screen, on each copy of it; true when it may not touch there.
bool stylus_off_answers(float x, float y, int& tx, int& ty) {
    AnswerPress press = AnswerPress::None;
    for (const bool twice : {true, false}) {
        SDL_FRect r;
        if (press == AnswerPress::Ours || !screen_rect(1, r, twice)) continue;
        const float margin = float(g_video.margin[1]);
        press = press_answer(r.x + (x + 0.5f + margin) * r.w / (kScreenWidth + 2 * margin), r.y + (y + 0.5f) * r.h / kScreenHeight, tx, ty);
    }
    return press == AnswerPress::Hidden;
}

// A main-window position as a bottom-screen pixel; false when it is not over the bottom screen
// (either copy of it in the wide layout). The small screen of the overlay layout comes
// first: it is drawn over the large one. When `started_twice` is given, records whether the
// enlarged second copy (hybrid layout) received the press.
bool point_to_touch(float x, float y, int& tx, int& ty, bool* started_twice) {
    SDL_FRect r;
    if (g_video.overlay) {
        int w, h;
        logical_size(w, h);
        if (on_small_screen(float(w), float(h), x, y)) {
            const SDL_FRect small = overlay_small_rect(float(w), float(h));
            if (started_twice) *started_twice = false;
            return overlay_main() == 0 && point_in_screen(small, 1, x, y, tx, ty);
        }
    }
    if (screen_rect(1, r, true) && point_in_screen(r, 1, x, y, tx, ty)) {
        if (started_twice) *started_twice = true;
        return true;
    }
    if (started_twice) *started_twice = false;
    return screen_rect(1, r) && point_in_screen(r, 1, x, y, tx, ty);
}

bool window_to_touch(float wx, float wy, int& tx, int& ty, bool* started_twice = nullptr) {
    float x, y;
    if (!SDL_RenderCoordinatesFromWindow(g_video.renderer, wx, wy, &x, &y)) return false;
    int px = -1000, py = -1000;
    const bool on = point_to_touch(x, y, px, py, started_twice);
    const AnswerPress press = press_answer(x, y, px, py);
    g_in.touch_answer = press == AnswerPress::Ours;
    if ((!on && !g_in.touch_answer) || press == AnswerPress::Hidden) return false;
    tx = px, ty = py;
    return true;
}

// A second-window position as a bottom-screen pixel (false unless swapped: it shows the top screen).
bool second_window_to_touch(float wx, float wy, int& tx, int& ty, bool clamp_outside = false) {
    if (!g_sub.renderer || second_win::secondary_screen(g_video.swap) != 1) return false;
    float x = 0, y = 0;
    if (!SDL_RenderCoordinatesFromWindow(g_sub.renderer, wx, wy, &x, &y)) return false;
    return point_in_screen(second_window_screen_rect(1), 1, x, y, tx, ty, clamp_outside);
}

bool window_to_touch_for(SDL_WindowID wid, float wx, float wy, int& tx, int& ty, bool* started_twice = nullptr) {
    if (g_sub.window && wid == g_sub.id) {
        if (started_twice) *started_twice = false;
        return second_window_to_touch(wx, wy, tx, ty);
    }
    if (g_video.window && wid == SDL_GetWindowID(g_video.window)) return window_to_touch(wx, wy, tx, ty, started_twice);
    return false;
}

// Updates an active drag that started on the bottom screen: clamps cleanly to the nearest
// edge of the originating bottom-screen rectangle if the cursor leaves it (letterbox bars,
// window border, or the top-screen picture-in-picture overlay) instead of stalling inside.
bool window_to_touch_drag(float wx, float wy, bool twice, int& tx, int& ty) {
    float x, y;
    if (!SDL_RenderCoordinatesFromWindow(g_video.renderer, wx, wy, &x, &y)) return false;
    SDL_FRect r;
    if (!screen_rect(1, r, twice) && !screen_rect(1, r, false)) return false;
    return point_in_screen(r, 1, x, y, tx, ty, true);
}

bool window_to_touch_drag_for(SDL_WindowID wid, float wx, float wy, bool twice, int& tx, int& ty) {
    if (g_sub.window && wid == g_sub.id) return second_window_to_touch(wx, wy, tx, ty, true);
    if (g_video.window && wid == SDL_GetWindowID(g_video.window)) return window_to_touch_drag(wx, wy, twice, tx, ty);
    return false;
}

// Copies the current PiP geometry into g_app.config without writing disk yet.
void store_overlay_settings() {
    Config& cfg = g_app.config;
    char text[32];
    cfg.set("video", "pip_spot",
            g_video.overlay_spot == kCustomSpot ? "custom" : kOverlaySpots[g_video.overlay_spot].name);
    std::snprintf(text, sizeof text, "%.1f", g_video.overlay_x * 100);
    cfg.set("video", "pip_x", text);
    std::snprintf(text, sizeof text, "%.1f", g_video.overlay_y * 100);
    cfg.set("video", "pip_y", text);
    cfg.set("video", "pip_size", std::to_string(int(std::lround(g_video.overlay_size * 100))));
}

// Finishes an in-flight PiP drag cleanly (e.g. before swap_screens) so the dragged position
// stays clamped and mirrored in g_app.config instead of snapping back on later layout reloads.
void finish_overlay_drag() {
    if (!g_in.dragging_small) return;
    g_in.dragging_small = false;
    if (!g_video.overlay || !g_video.renderer) return;
    int iw = 0, ih = 0;
    logical_size(iw, ih);
    const float w = float(iw), h = float(ih);
    if (g_video.overlay_spot == kCustomSpot && w > 0.0f && h > 0.0f) {
        const SDL_FRect small = overlay_small_rect(w, h);
        g_video.overlay_x = std::clamp(small.x / w, 0.0f, 1.0f);
        g_video.overlay_y = std::clamp(small.y / h, 0.0f, 1.0f);
    }
    store_overlay_settings();
}

// Stores the overlay settings the mouse changed and writes the settings file immediately
// (when there is one: not in the tests without NTR_CONFIG).
void save_overlay_settings() {
    g_app.overlay_save_debounce.clear();
    store_overlay_settings();
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, g_app.config))
        NTR_LOG("[host] cannot write %s\n", g_app.config_path.c_str());
}

// Updates PiP geometry in memory immediately and schedules a deferred atomic .ini write
// after ~400 ms of inactivity so scroll-wheel resizing does not rewrite disk on every notch.
void schedule_overlay_save() {
    store_overlay_settings();
    g_app.overlay_save_debounce.mark_dirty(SDL_GetTicksNS());
}

void flush_overlay_save() {
    if (g_app.overlay_save_debounce.consume_pending()) save_overlay_settings();
}

void flush_overlay_save_if_due() {
    if (g_app.overlay_save_debounce.consume_if_due(SDL_GetTicksNS())) save_overlay_settings();
}

// The small screen back at its default place and size (the built-in pip_* settings), saved.
void reset_overlay() {
    const std::string spot = config_default("video", "pip_spot");
    g_video.overlay_spot = kCustomSpot;
    for (int i = 0; i < int(std::size(kOverlaySpots)); i++) {
        if (same_text(spot, kOverlaySpots[i].name)) g_video.overlay_spot = i;
    }
    g_video.overlay_x = std::clamp(std::strtof(config_default("video", "pip_x").c_str(), nullptr), 0.0f, 100.0f) / 100;
    g_video.overlay_y = std::clamp(std::strtof(config_default("video", "pip_y").c_str(), nullptr), 0.0f, 100.0f) / 100;
    g_video.overlay_size = std::clamp(std::strtof(config_default("video", "pip_size").c_str(), nullptr), 10.0f, 60.0f) / 100;
    g_small.let_go();
    save_overlay_settings();
    NTR_LOG("[host] small screen back at its default place and size\n");
}

// Overlay layout: the mouse moving and resizing the small screen. Returns true when the event
// was used for that (it is then not a touch).
bool overlay_mouse(const SDL_Event& ev) {
    if (!g_video.overlay) return false;
    int iw, ih;
    logical_size(iw, ih);
    const float w = float(iw), h = float(ih);
    float x = 0, y = 0;
    const SDL_FRect small = overlay_small_rect(w, h);
    switch (ev.type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            SDL_RenderCoordinatesFromWindow(g_video.renderer, ev.button.x, ev.button.y, &x, &y);
            if (!on_small_screen(w, h, x, y)) return false;
            // The left button touches the small screen when it is the bottom one.
            const bool grab = ev.button.button == SDL_BUTTON_RIGHT ||
                              (ev.button.button == SDL_BUTTON_LEFT && overlay_main() == 1);
            if (!grab) return false;
            // A double click puts it back at its default place and size.
            if (ev.button.clicks >= 2) {
                reset_overlay();
                g_in.dragging_small = false;
                return true;
            }
            g_in.dragging_small = true;
            g_in.moved_small = false;
            g_in.grab_x = x - small.x;
            g_in.grab_y = y - small.y;
            return true;
        }
        case SDL_EVENT_MOUSE_MOTION:
            if (!g_in.dragging_small) return false;
            SDL_RenderCoordinatesFromWindow(g_video.renderer, ev.motion.x, ev.motion.y, &x, &y);
            // From here on it is where the player holds it, even if a dialogue had moved it.
            g_small.keep_here();
            g_in.moved_small = true;
            g_video.overlay_spot = kCustomSpot;
            g_video.overlay_x = std::clamp((x - g_in.grab_x) / w, 0.0f, 1.0f);
            g_video.overlay_y = std::clamp((y - g_in.grab_y) / h, 0.0f, 1.0f);
            return true;
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (!g_in.dragging_small) return false;
            if (ev.button.button != SDL_BUTTON_LEFT && ev.button.button != SDL_BUTTON_RIGHT) return true;
            g_in.dragging_small = false;
            if (!g_in.moved_small) return true;  // a click: its place does not change
            // Let go near a snap spot: it goes there.
            const float reach = std::min(w, h) * 0.06f;
            for (int i = 0; i < int(std::size(kOverlaySpots)); i++) {
                const SDL_FRect at = overlay_small_at(i, w, h);
                if (std::fabs(at.x - small.x) < reach && std::fabs(at.y - small.y) < reach) {
                    g_video.overlay_spot = i;
                    break;
                }
            }
            if (g_video.overlay_spot == kCustomSpot) {  // kept where it is now (clamped)
                g_video.overlay_x = small.x / w;
                g_video.overlay_y = small.y / h;
            }
            save_overlay_settings();
            return true;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            SDL_RenderCoordinatesFromWindow(g_video.renderer, ev.wheel.mouse_x, ev.wheel.mouse_y, &x, &y);
            if (!on_small_screen(w, h, x, y) || ev.wheel.y == 0) return false;
            g_video.overlay_size = std::clamp(g_video.overlay_size + (ev.wheel.y > 0 ? 0.02f : -0.02f), 0.1f, 0.6f);
            schedule_overlay_save();
            return true;
        }
        default:
            return false;
    }
}

// ===========================================================================================
// Touch controls (phone layout)
// ===========================================================================================

// Places the controls for the window as it is now (it may have turned).
void place_touch_controls() {
    int w, h;
    logical_size(w, h);
    g_touch.pad.place(phone_layout_now(), float(w), float(h), g_touch.size, !online_rules(), rewind_enabled(), g_touch.left_handed);
    // NTR_TOUCH_HOLD: a finger on each named control (a D-pad direction for the D-pad).
    static const char* hold = std::getenv("NTR_TOUCH_HOLD");
    if (!hold || !*hold) return;
    static const struct {
        const char* name;
        touch::Control control;
        float dx, dy;  // where on the D-pad, in its radius
    } kNames[] = {{"a", touch::kA, 0, 0},           {"b", touch::kB, 0, 0},           {"x", touch::kX, 0, 0},
                  {"y", touch::kY, 0, 0},           {"l", touch::kL, 0, 0},           {"r", touch::kR, 0, 0},
                  {"start", touch::kStart, 0, 0},   {"select", touch::kSelect, 0, 0},
                  {"ff", touch::kFastForward, 0, 0}, {"up", touch::kDpad, 0, -0.6f},
                  {"down", touch::kDpad, 0, 0.6f},  {"left", touch::kDpad, -0.6f, 0},  {"right", touch::kDpad, 0.6f, 0},
                  {"up-right", touch::kDpad, 0.45f, -0.45f}};
    std::string list = hold;
    uint64_t id = 0xF1F0000;
    static bool hid = false;
    static std::map<uint64_t, uint64_t> taps;  // "-tap" fingers: the frame they were put down
    bool changed = false;
    for (size_t at = 0; at <= list.size();) {
        const size_t end = std::min(list.find(',', at), list.size());
        std::string name = list.substr(at, end - at);
        at = end + 1;
        id++;
        if (name == "hide" && !hid) {
            hid = true;
            g_touch.pad.set_hidden(true);
        }
        // "ff-tap": a tap, lifted ten frames later (fast forward stays on: a switch).
        const bool tap = name.size() > 4 && name.compare(name.size() - 4, 4, "-tap") == 0;
        if (tap) {
            name.resize(name.size() - 4);
            auto t = taps.find(id);
            if (t != taps.end()) {
                if (g_touch.pad.has(id) && g_clock.frame >= t->second + 10) {
                    g_touch.pad.up(id);
                    changed = true;
                }
                continue;
            }
            taps[id] = g_clock.frame;
        }
        for (const auto& n : kNames) {
            if (name != n.name) continue;
            if (const touch::Button* b = g_touch.pad.find(n.control)) {
                // Pressed once (fast forward is a switch), then moved with the controls.
                if (g_touch.pad.has(id)) {
                    g_touch.pad.move(id, b->cx + n.dx * b->rx, b->cy + n.dy * b->rx);
                } else {
                    g_touch.pad.down(id, b->cx + n.dx * b->rx, b->cy + n.dy * b->rx);
                    changed = true;
                }
            }
        }
    }
    if (changed) refresh_input();
}

// Fast forward is a switch, like its toggle key (F2): the same latch, on at one tap and off at
// the next.
uint64_t touch_held() {
    if (!touch_controls_shown()) return 0;
    uint64_t bits = g_touch.pad.ds_bits();  // the DS buttons have the same bits as Bind
    if (!online_rules()) {
        if (g_touch.pad.held(touch::kFastForward)) bits |= bit(kBindFastForwardToggle);
        if (g_touch.pad.held(touch::kRewind) && rewind_enabled()) bits |= bit(kBindRewind);
        if (g_touch.pad.held(touch::kTurbo)) bits |= bit(kBindTurboToggle);
    }
    return bits;
}

// The clock of touch.autohide, in seconds (NTR_TOUCH_CLOCK=frames: the frames, for tests).
double touch_now() {
    static const bool frames = same_text(std::getenv("NTR_TOUCH_CLOCK") ? std::getenv("NTR_TOUCH_CLOCK") : "", "frames");
    return frames ? double(g_clock.frame) / 60.0 : double(SDL_GetTicks()) / 1000.0;
}

void read_layout_settings();  // below, with the settings
void restart_pacing();  // below
uint64_t present_now();
void smooth_stop();
void smooth_update();

// The menu button opens the pause menu; the layout button switches between stacked and side
// by side (saved as video.phone_screens).
void touch_buttons_pressed() {
    if (g_touch.pad.take_menu_presses()) g_in.want_menu = true;
    if (g_touch.pad.take_layout_presses()) {
        const bool stacked = phone_layout_now().stacked;
        g_app.config.set("video", "phone_screens", stacked ? "side-by-side" : "stacked");
        g_app.overlay_save_debounce.clear();
        if (!g_app.config_path.empty()) config_save(g_app.config_path, g_app.config);
        read_layout_settings();
        g_touch.pad.clear();  // the controls move: what the fingers held goes
        g_in.touching = false;
        NTR_LOG("[host] phone layout: %s\n", stacked ? "side by side" : "stacked");
    }
}

bool page_touch(const SDL_Event& ev, float x, float y);  // below, with the pages

// A finger on the window. In the phone layout fingers are read directly (several at once: the
// controls and the stylus); elsewhere SDL turns the first one into the mouse, the stylus.
void touch_event(const SDL_Event& ev) {
    g_touch.touchscreen = true;
    if (!g_video.phone) return;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g_video.window, &ww, &wh);
    int w, h;
    logical_size(w, h);
    const float x = ev.tfinger.x * float(w), y = ev.tfinger.y * float(h);  // drawing pixels
    const float wx = ev.tfinger.x * float(ww), wy = ev.tfinger.y * float(wh);  // window coordinates
    if (ev.type == SDL_EVENT_FINGER_DOWN && !g_replay.active && !online_rules() &&
        SDL_GetTicksNS() < g_replay.offer_until && ui::replay_notice_hit(x,y)) {
        // The visible goal notice is the replay shortcut on a phone. Do not
        // also send this tap to the game's stylus or a virtual button.
        g_replay.want = true;
        return;
    }
    const uint64_t id = ev.tfinger.fingerID;
    if (page_touch(ev, x, y)) {
        if (ev.type != SDL_EVENT_FINGER_DOWN) g_touch.pad.up(id);  // the button that opened the page
        if (ev.type != SDL_EVENT_FINGER_DOWN) refresh_input();
        return;
    }
    const bool shown = touch_controls_shown();
    if (shown) place_touch_controls();
    int tx, ty;
    switch (ev.type) {
        case SDL_EVENT_FINGER_DOWN: {
            // Faded out (touch.autohide): this touch only brings them back (or is the stylus);
            // hidden by hand, the handle is still a control.
            const double now = touch_now();
            const bool gone = shown && !g_touch.pad.hidden() && g_touch.autohide.gone(now);
            g_touch.autohide.touched(now);
            const bool new_finger = !g_touch.pad.has(id);
#ifdef __ANDROID__
            const bool was_hidden = g_touch.pad.hidden();
            const uint16_t touch_only = uint16_t(g_touch.pad.ds_bits() & ~(g_in.from_keys | g_in.from_pads));
#endif
            if (shown && !gone && g_touch.pad.down(id, x, y)) {
#ifdef __ANDROID__
                if (was_hidden != g_touch.pad.hidden()) {
                    // The eye switches geometry, not game state. Drop the
                    // old touch pointers and their short-press tail before
                    // sampling the new layout; physical inputs keep working.
                    g_in.quick.cancel(touch_only);
                    g_in.quick_touch.clear();
                    g_in.touching = false;
                    g_in.touch_window = 0;
                    place_touch_controls();
                }
#endif
                if (new_finger) android_haptic::press(g_touch.haptic, SDL_GetTicks());
                break;
            }
            // One stylus: a second finger on the screen does nothing.
            if (!g_touch.pad.has_stylus() && window_to_touch(wx, wy, tx, ty)) {
                g_touch.pad.stylus(id, x, y);
                g_in.quick_touch.press(g_clock.frame);
                g_in.touching = true;
                g_in.touch_x = tx;
                g_in.touch_y = ty;
            }
            break;
        }
        case SDL_EVENT_FINGER_MOTION:
            g_touch.pad.move(id, x, y);
            if (g_touch.pad.is_stylus(id) && window_to_touch_drag(wx, wy, false, tx, ty)) {
                g_in.touch_x = tx;
                g_in.touch_y = ty;
            }
            break;
        default:  // up, cancelled
            if (g_touch.pad.is_stylus(id)) {
                if (ev.type == SDL_EVENT_FINGER_CANCELED) {
                    g_in.quick_touch.clear();
                    g_in.touching = false;
                    g_in.touch_window = 0;
                } else if (g_in.quick_touch.release(g_clock.frame)) g_in.touching = false;
            }
            g_touch.pad.up(id);
            break;
    }
    refresh_input();
}

void ensure_ui();  // below, with the overlays
void lose_page_mouse();  // below, with the pages
bool page_event(const SDL_Event& ev);  // the same: a page in the place of one of the game's screens
bool match_event(const SDL_Event& ev);  // the same: the commands of the match's display

// What the buttons do on the screen shown now, under their letters (a trial: NTR_TRIALS=1).
void update_touch_words() {
    static const bool offered = [] {
        const char* env = std::getenv("NTR_TRIALS");
        return env && *env == '1';
    }();
    if (!offered || g_in.touching) return;  // under the stylus the buttons do nothing: the words wait
    touch::Words wanted{};
    if (const game::State* state = g_touch.page ? nullptr : game_state()) {
        const game::State::Dialogue talk = state->dialogue();
        touch::TouchScene scene;
        scene.talking = talk.open, scene.choosing = talk.choosing;
        scene.menu = field_menu_open();  // its lists: the pages they open name their own buttons
        scene.field = state->on_field() && !state->event_running();
        scene.b_walks = game_settings().b_walks;
        touch::Words match{};
        ButtonHint list[8];
        for (int i = 0, n = button_play_on() ? button_play_hints(list, 8) : 0; i < n; i++)
            if (const int c = touch::control_named(list[i].button); c >= 0) match[size_t(c)] = list[i].text;
        wanted = touch::words_of(scene, match);
    }
    g_touch.words.update(touch_now(), wanted, g_touch.pad);
}

// Collects the touch controls to draw into `out`; returns false when hidden/faded out.
bool gather_touch_controls(std::vector<ui::TouchButton>& buttons, float& opacity_out, bool& to_stacked_out) {
    if (g_video.phone && g_replay.active) {
        // The gamepad would be misleading while recorded input drives the
        // game. The replay has its own touch actions, independent of autohide.
        buttons.clear();
        for (const auto &b : touch::replay_buttons(phone_layout_now())) {
            ui::TouchButton t;
            t.kind = ui::TouchKind::Small;
            t.cx = b.rect.x + b.rect.w/2; t.cy = b.rect.y + b.rect.h/2;
            t.rx = b.rect.w/2; t.ry = b.rect.h/2;
            t.label = b.label;
            t.held = (b.action == touch::ReplayAction::Pause && g_replay.paused) ||
                     (b.action == touch::ReplayAction::Camera && g_replay.free_cam);
            buttons.push_back(t);
        }
        opacity_out = 1.0f;
        to_stacked_out = false;
        return true;
    }
    if (!touch_controls_shown() || (g_video.phone && g_page.shown)) return false;  // nothing of the pad over a page
    place_touch_controls();
    const double now = touch_now();
    if (g_touch.pad.holding()) g_touch.autohide.touched(now);
    const bool hidden = g_touch.pad.hidden();
    const float alpha = hidden ? 1.0f : g_touch.autohide.alpha(now);
    if (alpha <= 0) return false;
    const uint32_t ds = g_touch.pad.ds_bits();
    update_touch_words();
    buttons.clear();
    for (const touch::Button& b : g_touch.pad.buttons()) {
        if (hidden && b.control != touch::kHide) continue;
        if ((b.control == touch::kFastForward || b.control == touch::kRewind || b.control == touch::kTurbo) && online_rules()) continue;  // online: not shown (fair play)
        ui::TouchButton t;
        t.cx = b.cx;
        t.cy = b.cy;
        t.rx = b.rx;
        t.ry = b.ry;
        t.label = b.label;
        t.held = g_touch.pad.held(b.control);
        t.word = g_touch.words[b.control].text;
        t.word_shown = g_touch.words[b.control].alpha;
        switch (b.control) {
            case touch::kDpad:
                t.kind = ui::TouchKind::Dpad;
                if (t.held) {
                    t.ways = (ds & touch::kBitRight ? ui::kTouchRight : 0) | (ds & touch::kBitLeft ? ui::kTouchLeft : 0) |
                             (ds & touch::kBitUp ? ui::kTouchUp : 0) | (ds & touch::kBitDown ? ui::kTouchDown : 0);
                }
                break;
            case touch::kA: t.kind = ui::TouchKind::Face; t.face = 0; break;
            case touch::kB: t.kind = ui::TouchKind::Face; t.face = 1; break;
            case touch::kX: t.kind = ui::TouchKind::Face; t.face = 2; break;
            case touch::kY: t.kind = ui::TouchKind::Face; t.face = 3; break;
            case touch::kL:
            case touch::kR: t.kind = ui::TouchKind::Shoulder; break;
            case touch::kStart:
            case touch::kSelect: t.kind = ui::TouchKind::Small; break;
            case touch::kMenu: t.kind = ui::TouchKind::Menu; break;
            case touch::kLayout: t.kind = ui::TouchKind::Layout; break;
            case touch::kHide: t.kind = hidden ? ui::TouchKind::Show : ui::TouchKind::Hide; break;
            case touch::kRewind: t.kind = ui::TouchKind::Rewind; break;
            case touch::kTurbo:
                t.kind = ui::TouchKind::Turbo;
                t.held = t.held || g_in.turbo_latched;
                break;
            default:  // fast forward: lit while on (a switch)
                t.kind = ui::TouchKind::FastForward;
                t.held = t.held || g_in.ff_latched;
                break;
        }
        buttons.push_back(t);
    }
#ifdef __ANDROID__
    // Keep the only way back prominent even when touch opacity is very low.
    opacity_out = hidden ? 1.0f : g_touch.opacity * alpha;
#else
    opacity_out = g_touch.opacity * alpha;
#endif
    to_stacked_out = !phone_layout_now().stacked;
    return true;
}

// ===========================================================================================
// Android: the app goes to the background and comes back
// ===========================================================================================

void wait_interrupted_replay();
void enter_foreground();
void display_changed();

void cancel_photo_input() {
    g_photo.orbiting = g_photo.panning = false;
    g_photo.last_tick = 0;
    if (g_video.phone && g_photo.open && ImGui::GetCurrentContext()) {
        // Clear rather than queue a mouse-up over a button: a photo slider or
        // pending touch must not fire when Android brings the activity back.
        auto& io = ImGui::GetIO();
        io.ClearEventsQueue();
        io.ClearInputMouse();
        io.ClearInputKeys();
    }
}

// The app leaves the screen: in a live game the save and the achievements are
// written, followed by its suspend slot. A replay, however, displays historical
// state and owns the pending savestate request, so hold it without saving.
void enter_background() {
    if (g_app.background) return;
    g_app.background = true;
    g_app.replay_hold.begin(g_replay.active);
    NTR_LOG("[host] in the background at frame %llu\n", (unsigned long long)g_clock.frame);
    session_event("app in the background");
    flush_overlay_save();
    if (!g_app.replay_hold.waiting()) {
        achievements_flush();
        card_flush();
    }
    audio_pause();
    cancel_photo_input();
    g_in.down.clear();
    g_touch.pad.clear();
    g_in.quick_touch.clear();
    forget_quick_presses();
    g_in.touching = false;
    g_in.touch_window = 0;
    refresh_input();
    if (g_app.replay_hold.waiting()) {
        // Do not call savestate_request_save: it would replace an outstanding
        // replay Begin/End and could store a past goal as the current match.
        NTR_LOG("[replay] background: holding replay without a suspend state\n");
        wait_interrupted_replay();
        return;
    }
    // Online, a state would undo the server's progress: none is kept.
    if (!online_rules() && g_app.replay_hold.capture_suspend(g_app.config.get_bool("game", "suspend_state"))) {
        savestate_request_save(kSuspendSlot);
        g_app.suspend_saving = true;
        g_app.suspend_frames = 0;
    }
}

// Back on the screen without having been closed: the suspend state is not needed any more.
void enter_foreground() {
    if (!g_app.background) return;
    g_app.background = false;
    const bool replay_held = g_app.replay_hold.resume();
    NTR_LOG("[host] back in the foreground at frame %llu\n", (unsigned long long)g_clock.frame);
    session_event("app in the foreground");
    if (g_sound.stream) SDL_ResumeAudioStreamDevice(g_sound.stream);
    if (!replay_held && g_app.context == App::Context::Ours) savestate_delete(kSuspendSlot);  // (lost: the next start needs it)
    if (!g_photo.open) audio_resume();
    if (replay_held) {
        g_photo.last_tick = 0;
        NTR_LOG("[replay] foreground: resuming held replay at same game frame\n");
    }
    restart_pacing();
    g_touch.autohide.touched(touch_now());  // the touch controls show again
}

void context_lost() {
    if (!g_video.phone || g_app.context != App::Context::Ours) return;
    NTR_LOG("[host] the graphics context was lost at frame %llu\n", (unsigned long long)g_clock.frame);
    g_app.context = App::Context::Lost;
    if (g_replay.active && !g_app.replay_hold.waiting()) replay_end();
}

// Remain on the current host stack: no guest frame, rendering, replay action,
// or savestate poll can run here. In particular a pending Begin/End is left
// untouched. SDL can block its Android event pump until the activity resumes.
void wait_interrupted_replay() {
    using namespace replay_lifecycle;
    bool display_moved = false;
    while (g_app.replay_hold.waiting()) {
        if (diag_termination_requested()) quit("terminated by signal");
        diag_frame(g_clock.frame);
        SDL_Event ev;
        if (!SDL_WaitEventTimeout(&ev, 50)) {
            SDL_Delay(10); // also avoid a spin if the event pump reports an error
            continue;
        }
        Event event = Event::Input;
        switch (ev.type) {
            case SDL_EVENT_DID_ENTER_FOREGROUND: event = Event::Foreground; break;
            case SDL_EVENT_RENDER_DEVICE_RESET: context_lost(); break;  // (comes just before)
            case SDL_EVENT_QUIT: case SDL_EVENT_TERMINATING: event = Event::Close; break;
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            case SDL_EVENT_WINDOW_FOCUS_LOST: case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_GAMEPAD_ADDED: case SDL_EVENT_GAMEPAD_REMOVED:
            case SDL_EVENT_AUDIO_DEVICE_ADDED: case SDL_EVENT_AUDIO_DEVICE_REMOVED:
            case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED: case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
            case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
                event = Event::System; break;
            default: break; // duplicate background, input and rendering events are discarded
        }
        switch (Hold::route(event)) {
            case Action::Resume: enter_foreground(); break;
            case Action::Quit: quit(ev.type == SDL_EVENT_TERMINATING ? "Android activity terminated" : "closed the window"); break;
            case Action::Ignore: break;
            case Action::ProcessSystem:
                if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                    if (g_sub.window && ev.window.windowID == g_sub.id) dismiss_second_window();
                    else if (g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) quit("closed the window");
                }
                if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED) gamepad_hotplug(ev);
                track_focus(ev);
                track_audio_device(ev);
                if (g_photo.open && ImGui::GetCurrentContext() &&
                    (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST || ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED)) ui::process_event(ev);
                if (ev.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || ev.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED ||
                    ev.type == SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED) display_moved = true;
                break;
        }
    }
    if (display_moved) display_changed();
    if (g_app.context == App::Context::Lost && g_replay.active) replay_end();
}

bool page_kept_key(const SDL_Event& ev);  // below, with the pages

// The Android back button: the pause menu (it closes it too).
bool is_back_button(const SDL_Event& ev) {
    return ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode == SDL_SCANCODE_AC_BACK;
}

// ===========================================================================================
// Event loop and pacing
// ===========================================================================================

void apply_vsync();      // below, with the settings
void display_changed();  // the same

// The next event. Away from the screen, with everything kept, it waits for one: the game stays there until the
// app comes back or is closed.
bool next_event(SDL_Event& ev) {
    while (!SDL_PollEvent(&ev)) {
        if (!g_app.background || g_app.suspend_saving || !g_autosave.quit_reason.empty()) return false;
        if (g_sound.stream) SDL_PauseAudioStreamDevice(g_sound.stream);  // not even silence: the battery (enter_foreground)
        if (diag_termination_requested()) quit("terminated by signal");
        diag_frame(g_clock.frame);  // waiting is not hung
        SDL_Delay(20);
    }
    return true;
}

void handle_events() {
    if (g_app.context == App::Context::Keeping) {
        if (g_savestate_pending && ++g_app.suspend_frames < 120) return;
        quit("the graphics context was lost");
    }
    if (g_app.context == App::Context::Lost && !g_replay.active) {  // (a goal replay ends first: its states are of the past)
        if (online_rules()) {  // no state is kept: the game saves first
            g_app.context = App::Context::Closing;
            return quit_after_online_save("the graphics context was lost");
        }
        g_app.context = App::Context::Keeping;
        g_app.suspend_frames = 0;
        if (g_app.config.get_bool("game", "suspend_state")) savestate_request_save(kSuspendSlot);
        return;
    }
    // Going to the background: no event is read until the suspend state is saved (the next
    // read stops the game there until the app comes back), at most half a second.
    if (g_app.suspend_saving) {
        if (g_savestate_pending && ++g_app.suspend_frames < 30) return;
        g_app.suspend_saving = false;
    }
    if (diag_termination_requested()) quit("terminated by signal");
    bool focus_lost = false;
    SDL_Event ev;
    while (next_event(ev)) {
        // The OS may deliver a queued input after the app has lost focus or
        // entered the background. Do not start a game/menu gesture then. A
        // gamepad shortcut must not reopen the menu during suspend, either.
        if (g_video.phone && g_app.background &&
            (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP ||
             ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || ev.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
             ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION || ev.type == SDL_EVENT_MOUSE_MOTION ||
             ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP ||
             ev.type == SDL_EVENT_MOUSE_WHEEL)) continue;
        if (g_video.phone && (g_app.background || !g_in.focus.primary) &&
            (ev.type == SDL_EVENT_FINGER_DOWN || ev.type == SDL_EVENT_FINGER_MOTION ||
             ev.type == SDL_EVENT_FINGER_UP || ev.type == SDL_EVENT_FINGER_CANCELED ||
             (ev.type == SDL_EVENT_MOUSE_MOTION && ev.motion.which == SDL_TOUCH_MOUSEID) ||
             ((ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
              ev.button.which == SDL_TOUCH_MOUSEID))) continue;
        ui::track_input_device(ev);  // button icons = auto: the device used last
        if (g_replay.active && replay_event(ev)) continue;  // a goal replay: its own controls
        if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED || ev.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
            ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
            // handled below as always
        } else if (online_ui_captures() && online_ui_event(ev)) {
            continue;  // online: the menu or the chat line has it, the game goes on without it
        }
        if (page_kept_key(ev)) continue;
        if (g_page.shown && g_video.phone && is_back_button(ev)) {
            g_in.back = 4;  // one step back in the page; the menu from the field
            continue;
        }
        if (g_page.shown && page_event(ev)) continue;
        if (g_match.shown && match_event(ev)) continue;
        if ((g_ask.shown || g_ride.phase == Ride::Phase::Choosing) && ev.type >= SDL_EVENT_MOUSE_MOTION && ev.type <= SDL_EVENT_MOUSE_BUTTON_UP) ui::process_event(ev);
        switch (ev.type) {
            case SDL_EVENT_QUIT:
                quit_after_online_save("closed the window");
                break;
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                if (g_sub.window && ev.window.windowID == g_sub.id) {
                    dismiss_second_window();
                } else if (g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) {
                    quit_after_online_save("closed the window");
                }
                break;
            case SDL_EVENT_WILL_ENTER_BACKGROUND:
                enter_background();
                break;
            case SDL_EVENT_DID_ENTER_BACKGROUND:
                if (g_replay.active && !g_app.background) enter_background();
                if (g_app.suspend_saving) return;  // read no further for now (see above)
                break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                enter_foreground();
                break;
            case SDL_EVENT_RENDER_DEVICE_RESET:
                context_lost();
                break;
            case SDL_EVENT_TERMINATING:
                g_online.stop();
                achievements_shutdown();
                card_flush();
                shutdown_runtime_workers();
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
                if (g_video.phone && g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) {
                    g_touch.pad.clear();
                    g_in.quick.clear();
                    g_in.quick_touch.clear();
                    g_in.touching = false;
                    g_in.touch_window = 0;
                    refresh_input();
                }
                break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                ui::stylus_used(true);  // the stylus, or the on-screen buttons: named as on a DS
                touch_event(ev);
                break;
            case SDL_EVENT_KEY_DOWN:
                if (is_back_button(ev)) g_in.want_menu = true;
                if (ev.key.scancode == SDL_SCANCODE_F10 && !ev.key.repeat && as_on_ds_offered() && !photo_and_replays_on())
                    g_as_on_ds.asked = true;
                g_in.down.insert(ev.key.scancode);
                refresh_input();
                break;
            case SDL_EVENT_KEY_UP:
                g_in.down.erase(ev.key.scancode);
                refresh_input();
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                track_focus(ev);
                if (g_in.touch_window == ev.window.windowID) {
                    g_in.touching = false;
                    g_in.touch_window = 0;
                }
                if (g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) {
                    g_in.dragging_small = false;
                    if (g_in.touch_window == 0) g_in.touching = false;
                    if (g_video.phone) {
                        // Release now, not only after SDL has drained its queue:
                        // Android can lose and regain focus in that same batch.
                        g_touch.pad.clear();
                        cancel_photo_input();
                        g_in.down.clear();
                        g_in.quick_touch.clear();
                        forget_quick_presses();
                        g_in.touching = false;
                        g_in.touch_window = 0;
                        refresh_input();
                    }
                }
                focus_lost = true;
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                track_focus(ev);
                break;
            case SDL_EVENT_AUDIO_DEVICE_ADDED:
            case SDL_EVENT_AUDIO_DEVICE_REMOVED:
            case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED:
                track_audio_device(ev);
                break;
            case SDL_EVENT_WINDOW_DISPLAY_CHANGED:  // another refresh rate, perhaps (main window only)
                if (!g_video.window || ev.window.windowID == SDL_GetWindowID(g_video.window)) display_changed();
                break;
            case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
            case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
                display_changed();
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
            case SDL_EVENT_GAMEPAD_REMOVED:
                gamepad_hotplug(ev);
                refresh_input();
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (ev.gbutton.button == kMenuTogether) g_in.want_menu = true;
                refresh_input();
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                refresh_input();
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (g_video.phone && ev.button.which == SDL_TOUCH_MOUSEID) break;  // read as fingers
                if (online_world_click(ev)) break;  // online: another player, or a request to answer
                if (g_video.window && ev.button.windowID == SDL_GetWindowID(g_video.window) && overlay_mouse(ev)) break;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    g_in.touch_answer = false;
                    g_in.touching = window_to_touch_for(ev.button.windowID, ev.button.x, ev.button.y, g_in.touch_x,
                                                        g_in.touch_y, &g_in.touch_twice);
                    g_in.touch_window = g_in.touching ? ev.button.windowID : 0;
                    g_in.quick_touch.press(g_clock.frame);
                    if (g_in.touching) ui::stylus_used(true);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (g_video.phone && ev.button.which == SDL_TOUCH_MOUSEID) break;
                if (g_in.dragging_small && overlay_mouse(ev)) break;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (!g_in.quick_touch.release(g_clock.frame)) break;  // too short: quick_press_tick lets go
                    g_in.touching = false;
                    g_in.touch_window = 0;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (g_video.window && ev.wheel.windowID == SDL_GetWindowID(g_video.window)) overlay_mouse(ev);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (g_video.phone && ev.motion.which == SDL_TOUCH_MOUSEID) break;
                if (g_in.dragging_small && overlay_mouse(ev)) break;
                if (g_in.touching && !g_in.touch_answer && !g_in.quick_touch.letting_go() && ev.motion.windowID == g_in.touch_window) {
                    int tx, ty;
                    if (window_to_touch_drag_for(ev.motion.windowID, ev.motion.x, ev.motion.y, g_in.touch_twice, tx,
                                                 ty)) {
                        g_in.touch_x = tx;
                        g_in.touch_y = ty;
                    }
                }
                break;
            default:
                break;
        }
    }
    if (focus_lost && !g_in.focus.any()) {  // key releases would go to another application
        g_in.down.clear();
        g_touch.pad.clear();
        forget_quick_presses();
        g_in.touching = false;
        g_in.touch_window = 0;
        g_in.dragging_small = false;
        refresh_input();
    }
}

// video.resolution_3d: a scale (1 to kMax3dScale) or "auto" (0); config.cpp, unit-tested by
// tools/tests/cpp/mem_bundle_config_test.cpp.
int configured_3d_scale(const Config& cfg) { return config_3d_scale(cfg, kMax3dScale); }

// Applies video.resolution_3d (unless NTR_3D_SCALE is set). Auto starts from the scale in use
// when it is chosen (×2 at startup), on the menu's steps.
void apply_3d_scale(const Config& cfg, int startup_scale = 0) {
    if (g_as_on_ds.on) return gpu3d_set_scale(1);
    int configured = configured_3d_scale(cfg);
    // Drawn by the processor for once: a start at a size it keeps up with (the setting stays, the menu still changes it)
    if (g_card.draw != card_loss::Draw::AsSet) {
        if (g_card.scale_at_start < 0) g_card.scale_at_start = configured;
        if (configured == g_card.scale_at_start) configured = std::clamp(configured, 1, 2);
    }
    const bool was_auto = g_app.res_auto;
    g_app.res_auto = configured == 0;
    if (!g_app.res_auto) {
        gpu3d_set_scale(configured);
        return;
    }
    if (!was_auto) {
        g_app.res.configure(SDL_GetTicksNS(), startup_scale ? startup_scale : std::max(1, gpu3d_scale()));
        NTR_LOG("[video] 3D resolution: auto, from x%d\n", g_app.res.scale());
    }
    gpu3d_set_scale(g_app.res.scale());
}

// The automatic 3D resolution: each frame shown in the window, at full speed (not fast forward
// nor rewinding), gives its work and the part of it drawn at the 3D resolution. With fps_cap = 30
// it judges the whole presentation cycle (one shown frame plus the capped light frame). Without a limit
// on the pictures it leaves them time, from x3 up.
void auto_resolution_frame(uint64_t now, uint64_t took, uint64_t scaled, bool drew_3d, bool ff) {
    if (g_clock.cap_present && g_clock.work_since) g_clock.last_cap_work = took;
    if (!g_app.res_auto || g_as_on_ds.on || !g_app.throttle || ff || g_in.rewinding || g_clock.skip_present || g_clock.cap_present ||
        g_app.background || !g_clock.work_since)
        return;
    const int div = g_clock.pacer.present_div();
    const uint64_t cycle_work = took + (div > 1 ? g_clock.last_cap_work * uint64_t(div - 1) : 0);
    const uint64_t cycle = g_clock.pacer.cycle_period();
    const uint64_t budget = g_video.fps_cap == kFpsUnlimited ? cycle * 6 / 10 : cycle;
    const int was = g_app.res.scale();
    if (!g_app.res.frame(now, cycle_work, scaled, drew_3d, gpu3d_scale(), cycle, budget)) return;
    NTR_LOG("[video] 3D resolution (auto): x%d -> x%d (a frame's work %.1f ms, %.1f ms of it at the 3D "
            "resolution, frame %.1f ms)\n",
            was, g_app.res.scale(), g_app.res.work_ns() / 1e6, g_app.res.scaled_ns() / 1e6,
            cycle / 1e6);
    gpu3d_set_scale(g_app.res.scale());
}

// The same work, for the weather the processor paints. With the automatic resolution, from x2 down: above, it goes first.
void sky_effort_frame(uint64_t now, uint64_t took, bool ff) {
    if (!g_app.throttle || ff || g_in.rewinding || g_clock.skip_present || g_clock.cap_present || g_app.background || !g_clock.work_since ||
        !gpu3d_sky_by_processor())
        return;
    const int div = g_clock.pacer.present_div();
    const uint64_t cycle = g_clock.pacer.cycle_period();
    const bool low = !g_app.res_auto || g_app.res.scale() <= 2;
    if (g_app.sky_effort.frame(now, took + (div > 1 ? g_clock.last_cap_work * uint64_t(div - 1) : 0), cycle, low))
        NTR_LOG("[sky] weather lighter by %d of %d (a frame's work %.1f ms, frame %.1f ms)\n", g_app.sky_effort.step(), sky::Sky::kEases,
                g_app.sky_effort.work_ns() / 1e6, cycle / 1e6);
    gpu3d_set_sky_ease(g_app.sky_effort.ease());
    if (g_app.res_auto && low && g_app.sky_effort.first()) g_app.res.restart(now);
}

// The warning when the PC does not keep up with the 3D resolution chosen by hand
// (perf_warning.h): each frame shown at full speed gives its work over the presentation cycle and
// the part drawn at the 3D resolution, as for Auto. A second with fast forward or rewinding is
// not judged.
void perf_warning_frame(uint64_t took, uint64_t scaled, bool ff) {
    if (ff || g_in.rewinding) g_app.slow_skip = true;
    if (!g_app.throttle || ff || g_in.rewinding || g_clock.skip_present || g_clock.cap_present || g_app.background ||
        !g_clock.work_since)
        return;
    const int div = g_clock.pacer.present_div();
    g_app.slow.frame(took + (div > 1 ? g_clock.last_cap_work * uint64_t(div - 1) : 0), scaled);
}

// The offer ends: answered, withdrawn or left unanswered. Never asked again this session.
void end_slow_offer() {
    g_app.slow.stop();
    g_app.slow_from = g_app.slow_to = 0;
    g_app.slow_notice = false;
    g_app.slow_offer_until = 0;
}

// The pause menu's answer: true when the player switched to the offered resolution (the menu
// stored it like the Display page's choice), false when they kept theirs.
void slow_offer_answered(bool lowered) {
    if (!g_app.slow_from) return;
    if (lowered) {
        NTR_LOG("[perf] the player switched the 3D resolution from x%d to x%d\n", g_app.slow_from, g_app.slow_to);
    } else {
        NTR_LOG("[perf] the player kept the 3D resolution at x%d; not asked again this session\n", g_app.slow_from);
    }
    end_slow_offer();
}

// Once a second, before the second's counters start over: judges it, ends an offer that can no
// longer be answered, and tells the player when the PC does not keep up.
void perf_warning_second(uint64_t now, double fps) {
    if (!g_app.slow_started) {
        g_app.slow.configure(now);
        g_app.slow_started = true;
    }
    const int configured = configured_3d_scale(g_app.config);
    if (g_app.slow_from) {
        if (configured != g_app.slow_from) {
            NTR_LOG("[perf] the 3D resolution was changed by hand (now %s): the offer of x%d is withdrawn\n",
                    configured ? ("x" + std::to_string(configured)).c_str() : "auto", g_app.slow_to);
            end_slow_offer();
        } else if (g_app.slow_offer_until && now > g_app.slow_offer_until) {
            NTR_LOG("[perf] no answer to the offer of x%d: x%d kept; not asked again this session\n", g_app.slow_to,
                    g_app.slow_from);
            end_slow_offer();
        }
    }
    const bool judged = !g_app.slow_skip && !g_as_on_ds.on && !g_app.res_auto && !g_app.env_scale_3d && !g_app.benchmark.running() &&
                        !g_app.background && g_app.throttle;
    g_app.slow_skip = false;
    int from = 0, to = 0;
    if (g_auto.slow_notice_frame && g_clock.frame >= g_auto.slow_notice_frame && !g_app.slow.done()) {
        g_auto.slow_notice_frame = 0;
        from = configured;
        for (int n : SlowWarning::kSteps) {
            if (n >= SlowWarning::kLowestOffer && n < from) to = n;
        }
        g_app.slow.stop();
        if (to) NTR_LOG("[perf] NTR_SLOW_NOTICE: the notice is shown for the tests\n");
    } else if (g_app.slow.second(now, judged ? configured : 0, int(g_clock.late_count), int(g_sound.starves + g_sound.longer / 3),
                                 g_clock.pacer.cycle_period(),
                                 int(fps * double(g_clock.pacer.cycle_period()) / g_clock.pacer.present_div() / 1e6))) {
        from = g_app.slow.from();
        to = g_app.slow.to();
        NTR_LOG("[perf] the PC is not keeping up with the 3D resolution x%d (%d of the last %d seconds with late "
                "frames or sound gaps; a frame's work %.1f ms, %.1f ms of it at the 3D resolution, frame %.1f ms): "
                "the player is offered x%d\n",
                from, g_app.slow.slow_seconds(), SlowWarning::kWindow, g_app.slow.work_ns() / 1e6,
                g_app.slow.scaled_ns() / 1e6, g_clock.pacer.cycle_period() / 1e6, to);
    }
    if (!to) return;
    g_app.slow_from = from;
    g_app.slow_to = to;
    g_app.slow_notice = true;
    g_app.slow_notice_since = 0;
    g_app.slow_offer_until = 0;
}

void log_benchmark_lines(const std::string& summary) {
    size_t pos = 0;
    while (pos < summary.size()) {
        size_t nl = summary.find('\n', pos);
        if (nl == std::string::npos) nl = summary.size();
        if (nl > pos) {
            const std::string line = summary.substr(pos, nl - pos);
            NTR_LOG("%s\n", line.c_str());
        }
        pos = nl + 1;
    }
}

void restore_benchmark_scale(int scale, bool was_auto) {
    const int safe = std::clamp(scale, 1, kMax3dScale);
    if (g_app.env_scale_3d) {
        gpu3d_set_scale(safe);
        return;
    }
    if (was_auto) {
        g_app.res_auto = true;
        g_app.res.configure(SDL_GetTicksNS(), safe);
        gpu3d_set_scale(g_app.res.scale());
    } else {
        g_app.res_auto = false;
        gpu3d_set_scale(safe);
    }
}

void start_benchmark(const BenchmarkConfig& cfg, bool from_menu) {
    const bool was_auto = g_app.res_auto;
    const int orig_scale = std::max(1, gpu3d_scale());
    g_app.bench_orig_config_scale = configured_3d_scale(g_app.config);
    g_app.bench_from_menu = from_menu;
    g_app.bench_skip_frames = from_menu ? 1 : 0;
    const int first_scale = g_app.benchmark.start(cfg, orig_scale, was_auto);
    g_app.benchmark.set_metadata(g_app.headless ? std::string("headless") : g_video.renderer_name, screen_now());
    gpu3d_set_scale(first_scale);
    NTR_LOG("[bench] performance benchmark started (%zu scales, %u warmup + %u measured frames per scale)\n",
            g_app.benchmark.config().scales.size(), g_app.benchmark.config().warmup_frames,
            g_app.benchmark.config().measure_frames);
}

void stop_benchmark() {
    if (!g_app.benchmark.running()) return;
    const bool was_auto = g_app.benchmark.original_was_auto();
    const int orig_scale = g_app.benchmark.cancel();
    restore_benchmark_scale(orig_scale, was_auto);
    NTR_LOG("[bench] performance benchmark stopped early; original 3D resolution restored (x%d)\n", orig_scale);
}

void finish_benchmark(const BenchmarkStep& step) {
    restore_benchmark_scale(step.next_scale, g_app.benchmark.original_was_auto());
    g_app.benchmark.set_metadata(g_app.headless ? std::string("headless") : g_video.renderer_name, screen_now());
    const BenchmarkReport& report = g_app.benchmark.report();
    log_benchmark_lines(report.format_log_summary());
    const std::string& out_path = g_app.benchmark.config().output_json_path;
    if (!out_path.empty()) {
        if (write_benchmark_report_json(out_path, report)) {
            NTR_LOG("[bench] report written to %s\n", out_path.c_str());
        } else {
            NTR_LOG("[bench] skipped report output for path '%s'\n", out_path.c_str());
        }
    }
    if (g_app.bench_from_menu) ui::pause_open_benchmark(), g_in.want_menu = true;
    else quit("benchmark complete");
}

void benchmark_frame(uint64_t took_ns, uint64_t scaled_ns, bool drew_3d, bool skip_sample) {
    if (!g_app.benchmark.running()) return;
    if (g_app.bench_skip_frames > 0) {
        g_app.bench_skip_frames--;
        return;
    }
    if (skip_sample) return;
    const BenchmarkStep step =
        g_app.benchmark.record_frame(took_ns / 1e6, scaled_ns / 1e6, drew_3d, gpu3d_scale());
    if (step.phase_finished && !step.completed) {
        NTR_LOG("[bench] phase x%d finished: mean %.2f ms, p95 %.2f ms, over budget %.1f%% -> %s; switching to x%d\n",
                step.finished_phase.scale, step.finished_phase.mean_ms, step.finished_phase.p95_ms,
                step.finished_phase.over_budget_pct,
                step.finished_phase.sustainable ? "sustainable" : "over budget",
                step.next_scale);
    }
    if (step.completed) {
        finish_benchmark(step);
    } else if (step.scale_changed) {
        gpu3d_set_scale(step.next_scale);
    }
}

// Whether the pictures between two 3D frames are shown at every refresh of a display faster than the
// game (smooth_clock.h): [video] interpolate_3d, with vsync, on a display from 70 Hz up. Elsewhere, and
// when the PC does not follow, the option shows its one picture halfway, as at 60 Hz. With fps_cap =
// unlimited, as many pictures as the PC makes, on any display and without vsync, while the window is seen.
bool smooth_wanted() {
    const bool unlimited = g_video.fps_cap == kFpsUnlimited && g_video.renderer &&
                           !(SDL_GetWindowFlags(g_video.window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED));
    const bool display = g_video.refresh_hz >= SmoothClock::kFromHz && g_video.fps_cap != 30 &&
                         !same_text(g_app.config.get("video", "vsync"), "off");
    return g_video.renderer && (g_app.throttle || g_auto.present_dump) && gpu3d_between_on() &&
           (g_video.fps_cap == kFpsUnlimited ? unlimited : display) && !g_sub.renderer && !g_app.benchmark.running() &&
           !runs_free() && !g_in.rewinding && !g_replay.active && !g_app.background && !g_auto.light_to;
}

// The time presents are planned with: the display's own when they are dumped (NTR_PRESENT_DUMP).
uint64_t present_now() { return g_auto.present_dump ? g_clock.smooth.due() : SDL_GetTicksNS(); }

// Without a limit the pictures must not wait for the display. SDL's "no vsync" is a mailbox on Direct3D 12 and Vulkan, which Windows
// may still empty once per refresh (360 pictures at most on a 360 Hz screen): immediate goes past it, the picture may tear.
void present_at_once(bool on) {
    static SDL_Renderer* now = nullptr;  // the one that does not wait: a new renderer starts over
    if (on == (now == g_video.renderer) || !g_video.renderer) return;
    SDL_GPUDevice* device = SDL_GetGPURendererDevice(g_video.renderer);
    if (!device || !SDL_WindowSupportsGPUPresentMode(device, g_video.window, SDL_GPU_PRESENTMODE_IMMEDIATE)) return;
    // The renderer keeps thinking of its own mode, so what it had is put back by hand.
    const SDL_GPUPresentMode mode = on ? SDL_GPU_PRESENTMODE_IMMEDIATE
                                    : SDL_WindowSupportsGPUPresentMode(device, g_video.window, SDL_GPU_PRESENTMODE_MAILBOX) ? SDL_GPU_PRESENTMODE_MAILBOX
                                                                                                                            : SDL_GPU_PRESENTMODE_IMMEDIATE;
    if (SDL_SetGPUSwapchainParameters(device, g_video.window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) now = on ? g_video.renderer : nullptr;
    else log_sdl_fallback_detail("present_at_once");
}

void smooth_off() {
    if (!g_clock.smooth_on) return;
    g_clock.smooth_on = false;
    gpu3d_set_between_step(1, 0, 0);
    present_at_once(false);
    g_clock.pacer.reset_work();
    apply_vsync();
}

// The PC does not follow: one picture per frame again, for a while.
void smooth_stop() {
    const uint64_t rest = g_clock.smooth.rest_ns();
    const bool pause_tween = g_clock.smooth.unlimited() || g_clock.smooth.load() > 0.9;
    NTR_LOG("[3d] more pictures than the game's: paused for %llu s (all the work takes %.0f %% of a frame)\n",
            (unsigned long long)(rest / 1000000000), g_clock.smooth.load() * 100);
    smooth_off();
    if (pause_tween) gpu3d_pause_between(rest);
}

// Once a frame, before it is paced: goes to one picture per refresh, or back.
void smooth_update() {
    const bool wanted = smooth_wanted();
    if (!wanted) return smooth_off();
    if (g_clock.smooth_on || g_clock.smooth.resting(SDL_GetTicksNS())) return;
    if (!g_auto.present_dump && host_frame_load() > 0.6) return;  // no room for more pictures
    const bool unlimited = g_video.fps_cap == kFpsUnlimited;
    if (!g_auto.present_dump) SDL_SetRenderVSync(g_video.renderer, unlimited ? 0 : 1);
    if (!g_auto.present_dump && unlimited) present_at_once(true);
    g_video.vsync = unlimited ? 0 : 1;
    g_clock.smooth_on = true;
    g_clock.smooth.configure(SDL_GetTicksNS(), g_clock.pacer.period(), unlimited ? 0 : g_video.refresh_hz);
    restart_pacing();
    if (unlimited) {
        NTR_LOG("[3d] as many pictures as the PC makes (fps_cap = unlimited)\n");
        return;
    }
    NTR_LOG("[3d] a picture at every refresh (%.3f Hz, %.2f per game frame)\n", g_video.refresh_hz, 1 / g_clock.smooth.step());
}

// Waits for the next frame's slot (FramePacer: the DS rate, or the display's with vsync),
// updates the title once a second and reports late frames and sound that ran out.
void wait_frame() {
    smooth_update();
    const uint64_t now = SDL_GetTicksNS();
    const bool ff = runs_free();
    // The frame's own work: subtract present duration only when vsync actually blocked presentation.
    const uint64_t raw_waited = std::exchange(g_clock.present_wait, 0);
    const uint64_t waited = g_video.vsync ? raw_waited : 0;
    uint64_t took = now - g_clock.work_since - std::min(waited, now - g_clock.work_since);
    uint64_t busy = took;  // with the pictures in between
    if (g_clock.smooth_on) {
        took -= std::min(took, std::exchange(g_clock.smooth_waited, 0));
        // Without a limit they take all the time left, never more: only the frame itself says whether the PC follows.
        if (g_clock.smooth.unlimited()) took -= std::min(took, std::exchange(g_clock.smooth_extra, 0));
        if (!g_auto.present_dump && !g_clock.smooth.keep(now, took)) smooth_stop();
        busy = took;
        // The 3D resolution and the late frames are judged by the frame itself: the pictures in between go first.
        took -= std::min(took, std::exchange(g_clock.smooth_extra, 0));
    }
    if (g_clock.work_since && g_app.throttle && !ff) {
        static uint64_t sum = 0;
        static int frames = 0;  // of the game, for one shown (fps_cap)
        sum += busy;
        if (++frames >= g_clock.pacer.present_div()) {
            android_speed::frame(sum, g_clock.pacer.cycle_period());
            sum = 0, frames = 0;
        }
    }
    if (g_clock.work_since && g_app.throttle && !ff && took > g_clock.pacer.cycle_period()) {
        g_clock.late_count++;
        if (took > g_clock.late_worst_ns) {
            g_clock.late_worst_ns = took;
            g_clock.late_worst_frame = g_clock.frame;
        }
    }
    bool drew_3d = false;
    uint64_t scaled = gpu_take_scaled_work(drew_3d);
    // The graphics card works beside the processor: when it is the slower of the two, it is what
    // the 3D resolution has to be judged by.
    if (const uint64_t card = native3d::frame_ns(); card > took && g_clock.work_since) took = scaled = card;
    if (g_app.benchmark.running()) {
        const bool skip = ff || g_in.rewinding || g_clock.skip_present || g_clock.cap_present ||
                          g_app.background || !g_clock.work_since;
        benchmark_frame(took, scaled, drew_3d, skip);
    } else {
        sky_effort_frame(now, took, ff);
        auto_resolution_frame(now, took, scaled, drew_3d, ff);
        perf_warning_frame(took, scaled, ff);
    }
    g_clock.skip_present = false;
    g_clock.cap_present = false;
    if (g_clock.smooth_on) {
        const SmoothClock::Next& next = g_clock.smooth.next();
        g_clock.skip_present = next.what == SmoothClock::Next::RunUnseen;
        gpu3d_set_between_step(g_clock.smooth.step(), next.offset, next.next_offset);
        if (const uint64_t wait = g_auto.present_dump ? 0 : g_clock.smooth.wait_ns(SDL_GetTicksNS())) SDL_DelayPrecise(wait);
        g_clock.smooth.started(present_now());
    } else if (g_app.throttle) {
        const FramePacer::Step step = g_clock.pacer.next(now, ff, g_in.ff_speed, waited);
        // Keep full frames during benchmark so every tested scale measures real full-resolution cost.
        g_clock.skip_present = step.skip_present && !g_app.benchmark.running();
        g_clock.cap_present = step.cap_present;
        if (step.sleep_ns) SDL_DelayPrecise(step.sleep_ns);
    } else {
        g_clock.pacer.restart(now);
    }
    g_clock.fps_count++;
    if (now - g_clock.fps_since >= kSecondNs) {
        const double fps = g_clock.fps_count * 1e9 / double(now - g_clock.fps_since);
        const double title_fps = g_clock.pacer.present_div() > 1 && !ff
                                     ? g_clock.shown * 1e9 / double(now - g_clock.fps_since)
                                 : g_clock.smooth_on ? (g_clock.shown + g_clock.between) * 1e9 / double(now - g_clock.fps_since)
                                     : fps;
        g_clock.shown_fps = (g_clock.shown + g_clock.between) * 1e9 / double(now - g_clock.fps_since);
        char title[224];
        std::snprintf(title, sizeof title, "%s - %.1f fps%s%s%s%s", window_title().c_str(), title_fps,
                      g_in.rewinding ? L(" [<< rewinding]") : "",
                      fast_forward() ? L(" [>> fast forward]") : "",
                      auto_a() ? L(" [A turbo]") : "",
                      g_app.benchmark.running() ? L(" [benchmark]") : "");
        SDL_SetWindowTitle(g_video.window, title);
        g_clock.fps_since = now;
        g_clock.fps_count = 0;
        if (g_app.benchmark.running()) g_app.slow_skip = true;
        perf_warning_second(now, fps);
        // A late frame starves the audio queue (a click); the log tells where it happened.
        if (g_clock.late_count) {
            NTR_LOG("[perf] %u frames took longer than %.1f ms in the last second (worst %.1f ms, frame %llu)\n",
                    g_clock.late_count, g_clock.pacer.cycle_period() / 1e6, g_clock.late_worst_ns / 1e6,
                    (unsigned long long)g_clock.late_worst_frame);
            session_slow_second();
            g_clock.late_count = 0;
            g_clock.late_worst_ns = 0;
        }
        if (g_sound.starves) {
            NTR_LOG("[audio] the sound ran out %u times in the last second (queue target %.0f ms)\n", g_sound.starves,
                    g_sound.pacer.target() * 1e3 / kSoundHz);
        }
        if (g_app.pacing_log) {
            const AudioPacer::Stats& a = g_sound.pacer.stats();
            if (g_clock.smooth_on)
                NTR_LOG("[pacing] more pictures than the game's: %u in between, all the work %.0f %% of a frame\n", g_clock.between,
                        g_clock.smooth.load() * 100);
            NTR_LOG("[pacing] %.2f fps, %u shown, %u caught up, shown frame work %.1f ms, audio queue min %.1f ms, "
                    "target %.1f ms, underruns %u (total %u, %.0f ms of silence), refills %u, dropped %u, device events %u\n",
                    fps, g_clock.shown, g_clock.skipped, std::max(0.0, g_clock.pacer.shown_work_ns()) / 1e6,
                    g_sound.queue_min == 1 << 30 ? 0.0 : g_sound.queue_min * 1e3 / kSoundHz,
                    g_sound.pacer.target() * 1e3 / kSoundHz, g_sound.starves, a.underruns, a.missing * 1e3 / kSoundHz,
                    a.refills, a.dropped, g_sound.device_events);
            const auto summary = g_sound.diagnostic.take(now, audio_diagnostic_counters());
            const auto detail = audio_telemetry::format(summary, g_sound.pacer.target());
            NTR_LOG("[pacing] audio detail: %s\n", detail.data());
        }
        g_sound.starves = g_sound.longer = 0;
        g_sound.queue_min = 1 << 30;
        g_clock.shown = g_clock.skipped = g_clock.between = 0;
    }
    g_clock.work_since = SDL_GetTicksNS();
}

// After each picture of the pause, the menu and the setup screen: about 60 a second. With
// vsync the present already waited for the display (a further 16 ms would halve the rate);
// the floor only holds when it did not (a hidden window).
void idle_wait() {
    static uint64_t last = 0;
    if (!g_video.vsync) {
        SDL_Delay(16);
    } else {
        const uint64_t floor = 12000000, since = SDL_GetTicksNS() - last;
        if (since < floor) SDL_DelayPrecise(floor - since);
    }
    last = SDL_GetTicksNS();
}

// Counts the pictures of the second from now (after the menu or a pause: the time stopped is not the game's).
void restart_fps() {
    g_clock.fps_since = SDL_GetTicksNS();
    g_clock.fps_count = g_clock.shown = g_clock.skipped = g_clock.between = 0;
}

// Restarts pacing from now (after a pause, the menu or a savestate load).
void restart_pacing() {
    g_clock.work_since = SDL_GetTicksNS();
    g_clock.pacer.restart(g_clock.work_since);
    g_clock.smooth.restart(present_now());
    g_clock.smooth_waited = g_clock.smooth_extra = 0;
    g_clock.present_wait = 0;
    g_clock.skip_present = false;
    g_clock.cap_present = false;
    g_clock.last_cap_work = 0;
    if (g_app.res_auto) g_app.res.restart(g_clock.work_since);
    g_app.slow.restart(g_clock.work_since);
    if (g_app.benchmark.running()) g_app.bench_skip_frames = std::max(g_app.bench_skip_frames, 1);
}

// ===========================================================================================
// Drawing: filters and shader passes
// ===========================================================================================

// Window pixels per logical unit (1 when no logical presentation is set).
float output_scale() {
    int lw = 0, lh = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    SDL_FRect area;
    if (!SDL_GetRenderLogicalPresentation(g_video.renderer, &lw, &lh, &mode) ||
        mode == SDL_LOGICAL_PRESENTATION_DISABLED || lw <= 0 ||
        !SDL_GetRenderLogicalPresentationRect(g_video.renderer, &area)) {
        return 1;
    }
    return area.w / lw;
}

// The LCD filter's mask, multiplied over a screen: a 4x4 tile per native DS pixel, darker on
// its right and bottom edges. Uses independent X/Y wrap coordinates (lcd_grid_spec, R-10) so
// non-square layouts (hybrid's 768x648 and 1536x1296 screens) and widescreen margins stay locked
// to exact DS texel boundaries without moire. Parameterized by renderer for the second window.
void overlay_lcd_mask_in(SDL_Renderer* r, SDL_Texture*& mask, const SDL_FRect& dst, int margin) {
    constexpr int kCell = 4;
    const LcdGridSpec grid = lcd_grid_spec(dst.w, dst.h, margin);
    if (!grid.valid) return;
    if (!mask) {
        uint32_t texels[kCell * kCell];
        for (int i = 0; i < kCell * kCell; i++) {
            const bool edge = i % kCell == kCell - 1 || i / kCell == kCell - 1;
            const uint32_t v = edge ? 0xB0 : 0xFF;
            texels[i] = 0xFF000000u | v << 16 | v << 8 | v;
        }
        mask = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kCell, kCell);
        if (!mask) return;
        SDL_UpdateTexture(mask, nullptr, texels, kCell * 4);
        SDL_SetTextureBlendMode(mask, SDL_BLENDMODE_MOD);
        SDL_SetTextureScaleMode(mask, SDL_SCALEMODE_LINEAR);
    }
    const SDL_FColor white = {1.0f, 1.0f, 1.0f, 1.0f};
    const SDL_Vertex verts[4] = {
        {{dst.x, dst.y}, white, {0.0f, 0.0f}},
        {{dst.x + dst.w, dst.y}, white, {grid.u_max, 0.0f}},
        {{dst.x + dst.w, dst.y + dst.h}, white, {grid.u_max, grid.v_max}},
        {{dst.x, dst.y + dst.h}, white, {0.0f, grid.v_max}},
    };
    static constexpr int kIndices[6] = {0, 1, 2, 0, 2, 3};
    SDL_TextureAddressMode prev_u = SDL_TEXTURE_ADDRESS_AUTO, prev_v = SDL_TEXTURE_ADDRESS_AUTO;
    SDL_GetRenderTextureAddressMode(r, &prev_u, &prev_v);
    SDL_SetRenderTextureAddressMode(r, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_WRAP);
    const bool drawn = SDL_RenderGeometry(r, mask, verts, 4, kIndices, 6);
    SDL_SetRenderTextureAddressMode(r, prev_u, prev_v);
    if (!drawn) SDL_RenderTextureTiled(r, mask, nullptr, grid.pitch_y / kCell, &dst);
}

void overlay_lcd_mask(const SDL_FRect& dst, int which) {
    overlay_lcd_mask_in(g_video.renderer, g_video.lcd_mask, dst, g_video.margin[which]);
}

// The screen textures themselves are never blended: LCD and Redrawn enlarge them by whole pixels first.
constexpr SDL_ScaleMode kScreenSampling = SDL_SCALEMODE_NEAREST;

void remember_extra(ShaderPass& pass, const SDL_GPUTextureSamplerBinding* extra, int w, int h) {
    std::copy(extra, extra + (pass.samplers - 1), pass.extra);
    pass.extra_size[0] = w;
    pass.extra_size[1] = h;
}

// Picks the shader bytecode and entrypoint the GPU device accepts; false when this build has none.
bool shader_code(SDL_GPUDevice* device, const EmbeddedShader& code, SDL_GPUShaderCreateInfo& info) {
    const SDL_GPUShaderFormat accepted = SDL_GetGPUShaderFormats(device);
    SelectedShader picked;
    if (!select_embedded_shader((accepted & SDL_GPU_SHADERFORMAT_SPIRV) != 0,
                                (accepted & SDL_GPU_SHADERFORMAT_DXIL) != 0,
                                (accepted & SDL_GPU_SHADERFORMAT_MSL) != 0, code, picked)) {
        return false;
    }
    info.code = picked.code;
    info.code_size = picked.code_size;
    info.entrypoint = picked.entrypoint;
    switch (picked.format) {
        case ShaderBackendFormat::Spirv: info.format = SDL_GPU_SHADERFORMAT_SPIRV; break;
        case ShaderBackendFormat::Dxil: info.format = SDL_GPU_SHADERFORMAT_DXIL; break;
        case ShaderBackendFormat::Msl: info.format = SDL_GPU_SHADERFORMAT_MSL; break;
        case ShaderBackendFormat::None: return false;
    }
    return true;
}

// The render state of a pass, ready to draw with. `extra` are the textures it samples besides
// the one drawn (t1 and up); w x h is the size of the first, so that a texture recreated at
// the same address still rebuilds the state. Shaders need SDL's GPU renderer (api = auto,
// vulkan or d3d12; on macOS, auto runs on Metal with embedded MSL 2.3 shaders); otherwise, or
// when the shader fails to build, the pass stays off and the log says why once. Null when the
// pass cannot run.
SDL_GPURenderState* ready_pass(ShaderPass& pass, const SDL_GPUTextureSamplerBinding* extra = nullptr, int w = 0,
                               int h = 0) {
    const int extras = pass.samplers - 1;
    if (pass.state) {
        bool unchanged = pass.extra_size[0] == w && pass.extra_size[1] == h;
        for (int i = 0; unchanged && i < extras; i++) {
            unchanged = pass.extra[i].texture == extra[i].texture && pass.extra[i].sampler == extra[i].sampler;
        }
        if (unchanged) return pass.state;
        SDL_DestroyGPURenderState(pass.state);
        pass.state = nullptr;
    }
    SDL_GPURenderStateCreateInfo create = {};
    create.num_sampler_bindings = extras;
    create.sampler_bindings = extra;
    if (pass.shader) {  // shader already built: only the state is new
        create.fragment_shader = pass.shader;
        pass.state = SDL_CreateGPURenderState(g_video.renderer, &create);
        if (pass.state) remember_extra(pass, extra, w, h);
        return pass.state;
    }
    if (pass.broken) return nullptr;
    pass.broken = true;  // until it works
    SDL_GPUDevice* device = SDL_GetGPURendererDevice(g_video.renderer);
    if (!device) {
        NTR_LOG("[host] %s needs api = auto, vulkan or d3d12 (now %s); off\n", pass.setting, g_video.renderer_name.c_str());
        return nullptr;
    }
    SDL_GPUShaderCreateInfo info = {};
    if (!shader_code(device, *pass.code, info)) {
        NTR_LOG("[host] %s: no %s shader for %s in this build; off\n", pass.setting, pass.label,
                g_video.renderer_name.c_str());
        return nullptr;
    }
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = Uint32(pass.samplers);
    info.num_uniform_buffers = 1;
    SDL_GPUShader* shader = SDL_CreateGPUShader(device, &info);
    if (shader) {
        create.fragment_shader = shader;
        pass.state = SDL_CreateGPURenderState(g_video.renderer, &create);
    }
    if (!pass.state) {
        NTR_LOG("[host] %s: the %s shader did not start; off\n", pass.setting, pass.label);
        log_sdl_fallback_detail(pass.label);
        if (shader) SDL_ReleaseGPUShader(device, shader);
        return nullptr;
    }
    pass.shader = shader;
    pass.broken = false;
    remember_extra(pass, extra, w, h);
    NTR_LOG("[host] %s: %s\n", pass.setting, pass.label);
    return pass.state;
}

int renderer_max_texture_size(SDL_Renderer* r) {
    if (!r) return 4096;
    const int max_tex =
        int(SDL_GetNumberProperty(SDL_GetRendererProperties(r), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 8192));
    return std::max(max_tex, 256);
}

void invalidate_screen_caches() {
    std::fill(std::begin(g_video.integer_up_frame), std::end(g_video.integer_up_frame), 0);
    std::fill(std::begin(g_video.post_frame), std::end(g_video.post_frame), 0);
    std::fill(std::begin(g_video.smaa_edges_frame), std::end(g_video.smaa_edges_frame), 0);
    std::fill(std::begin(g_video.smaa_weights_frame), std::end(g_video.smaa_weights_frame), 0);
    g_sub.integer_up_frame = 0;
}

void destroy_shader_pass(SDL_GPUDevice* device, ShaderPass& pass) {
    if (pass.state) {
        SDL_DestroyGPURenderState(pass.state);
        pass.state = nullptr;
    }
    if (pass.shader && device) {
        SDL_ReleaseGPUShader(device, pass.shader);
        pass.shader = nullptr;
    }
    std::fill(std::begin(pass.extra), std::end(pass.extra), SDL_GPUTextureSamplerBinding{});
    pass.extra_size[0] = pass.extra_size[1] = 0;
}

// Makes sure `tex` is a w x h render target; true when it had to be (re)created or cleared.
bool ensure_target(SDL_Texture*& tex, int w, int h, SDL_BlendMode blend) {
    const int max_tex = renderer_max_texture_size(g_video.renderer);
    if (!g_video.renderer || w <= 0 || h <= 0 || w > max_tex || h > max_tex) {
        if (tex) {
            SDL_DestroyTexture(tex);
            tex = nullptr;
        }
        return true;
    }
    float cur_w = 0, cur_h = 0;
    if (tex) SDL_GetTextureSize(tex, &cur_w, &cur_h);
    if (tex && int(cur_w) == w && int(cur_h) == h) return false;
    if (tex) SDL_DestroyTexture(tex);
    tex = SDL_CreateTexture(g_video.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (tex) SDL_SetTextureBlendMode(tex, blend);
    return true;
}

// Draws `src` through a pass into `dst` (a w x h target, recreated when the size changes).
// Runs at most once per picture: the paused screen redraws the same one. `src`
// is sampled linearly during the pass. `clear_first` for shaders that discard pixels.
// False when the target cannot be created.
bool apply_pass(ShaderPass& pass, SDL_Texture* src, SDL_Texture*& dst, int w, int h, uint64_t& done_frame,
                const float* uniforms, size_t uniform_bytes, bool clear_first = false) {
    if (!src || !pass.state || w <= 0 || h <= 0) return false;
    if (ensure_target(dst, w, h, SDL_BLENDMODE_NONE)) {
        if (!dst) return false;
        done_frame = 0;
    }
    if (!dst) return false;
    if (done_frame != 0 && done_frame == g_clock.picture) return true;
    SDL_Renderer* r = g_video.renderer;
    SDL_SetGPURenderStateFragmentUniforms(pass.state, 0, uniforms, Uint32(uniform_bytes));
    SDL_Texture* old_target = SDL_GetRenderTarget(r);
    SDL_ScaleMode old_mode = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureScaleMode(src, &old_mode);
    SDL_SetRenderTarget(r, dst);
    if (clear_first) {
        SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
        SDL_RenderClear(r);
    }
    SDL_SetTextureScaleMode(src, SDL_SCALEMODE_LINEAR);
    SDL_SetGPURenderState(r, pass.state);
    SDL_RenderTexture(r, src, nullptr, nullptr);
    SDL_SetGPURenderState(r, nullptr);
    SDL_SetTextureScaleMode(src, old_mode);
    SDL_SetRenderTarget(r, old_target);
    done_frame = g_clock.picture;
    return true;
}

SDL_GPUTexture* gpu_handle(SDL_Texture* tex) {
    return static_cast<SDL_GPUTexture*>(
        SDL_GetPointerProperty(SDL_GetTextureProperties(tex), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
}

// An RGBA texture from a table with 1 or 2 bytes per texel.
SDL_Texture* table_texture(const unsigned char* data, int w, int h, int channels) {
    if (!g_video.renderer || !data || w <= 0 || h <= 0 || channels <= 0 || channels > 4) return nullptr;
    std::vector<uint8_t> rgba(size_t(w) * h * 4, 0);
    for (size_t i = 0; i < size_t(w) * h; i++) std::memcpy(&rgba[i * 4], data + i * channels, size_t(channels));
    SDL_Texture* t = SDL_CreateTexture(g_video.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) SDL_UpdateTexture(t, nullptr, rgba.data(), w * 4);
    return t;
}

// SMAA's precomputed tables (smaa/AreaTex.h, two channels; smaa/SearchTex.h, one channel)
// as renderer textures, and the two samplers the weights pass reads them through (area:
// linear, search: point). Built once; false (logged) when they cannot be.
bool smaa_tables() {
    if (g_video.smaa_area_tex) return true;
    if (g_video.smaa_tables_broken) return false;
    g_video.smaa_tables_broken = true;
    SDL_GPUDevice* device = SDL_GetGPURendererDevice(g_video.renderer);
    if (!device) return false;
    g_video.smaa_area_tex = table_texture(kSmaaAreaTex, kSmaaAreaTexWidth, kSmaaAreaTexHeight, 2);
    g_video.smaa_search_tex = table_texture(kSmaaSearchTex, kSmaaSearchTexWidth, kSmaaSearchTexHeight, 1);
    SDL_GPUSamplerCreateInfo sampler = {};
    sampler.address_mode_u = sampler.address_mode_v = sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    g_video.sampler_linear = SDL_CreateGPUSampler(device, &sampler);
    sampler.min_filter = sampler.mag_filter = SDL_GPU_FILTER_NEAREST;
    g_video.sampler_point = SDL_CreateGPUSampler(device, &sampler);
    const bool ok = g_video.smaa_area_tex && g_video.smaa_search_tex && g_video.sampler_linear &&
                    g_video.sampler_point && gpu_handle(g_video.smaa_area_tex) && gpu_handle(g_video.smaa_search_tex);
    if (!ok) {
        NTR_LOG("[host] post_aa: smaa's lookup textures did not start; off\n");
        log_sdl_fallback_detail("smaa tables");
        if (g_video.smaa_area_tex) SDL_DestroyTexture(g_video.smaa_area_tex);
        if (g_video.smaa_search_tex) SDL_DestroyTexture(g_video.smaa_search_tex);
        if (g_video.sampler_linear) SDL_ReleaseGPUSampler(device, g_video.sampler_linear);
        if (g_video.sampler_point) SDL_ReleaseGPUSampler(device, g_video.sampler_point);
        g_video.smaa_area_tex = nullptr;
        g_video.smaa_search_tex = nullptr;
        g_video.sampler_linear = nullptr;
        g_video.sampler_point = nullptr;
        return false;
    }
    g_video.smaa_tables_broken = false;
    return true;
}

// SMAA 1x of one screen into post[which].
bool smaa(int which, SDL_Texture* src, int w, int h, const float* metrics, size_t bytes) {
    if (!ready_pass(g_video.smaa_edge) || !smaa_tables()) return false;
    const SDL_GPUTextureSamplerBinding tables[2] = {{gpu_handle(g_video.smaa_area_tex), g_video.sampler_linear},
                                                    {gpu_handle(g_video.smaa_search_tex), g_video.sampler_point}};
    if (!ready_pass(g_video.smaa_weight, tables)) return false;
    SDL_Texture*& edges = g_video.smaa_edges[which];
    SDL_Texture*& weights = g_video.smaa_weights[which];
    if (!apply_pass(g_video.smaa_edge, src, edges, w, h, g_video.smaa_edges_frame[which], metrics, bytes, true)) return false;
    if (!apply_pass(g_video.smaa_weight, edges, weights, w, h, g_video.smaa_weights_frame[which], metrics, bytes))
        return false;
    const SDL_GPUTextureSamplerBinding weight_binding = {gpu_handle(weights), g_video.sampler_linear};
    if (!weight_binding.texture) return false;
    ShaderPass& mix = g_video.smaa_mix[which];
    return ready_pass(mix, &weight_binding, w, h) &&
           apply_pass(mix, src, g_video.post[which], w, h, g_video.post_frame[which], metrics, bytes);
}

// A screen as it should be drawn: the raw screen texture, or its post_aa output (SMAA keeps
// the 3D mask in alpha). Falls back to the raw texture when the pass fails.
SDL_Texture* screen_source(int which) {
    SDL_Texture* raw = g_video.screen[which];
    if (!raw || g_video.post_aa == PostAa::Off) return raw;
    float w = 0, h = 0;
    SDL_GetTextureSize(raw, &w, &h);
    if (w <= 0.0f || h <= 0.0f) return raw;
    const float metrics[4] = {1 / w, 1 / h, w, h};
    if (!smaa(which, raw, int(w), int(h), metrics, sizeof metrics) || !g_video.post[which]) return raw;
    SDL_SetTextureScaleMode(g_video.post[which], kScreenSampling);
    return g_video.post[which];
}

// LCD and Redrawn: enlarge by the smallest whole factor reaching the drawn size
// (nearest), then shrink to it linearly. All pixels end up the same size; only their
// borders get blended.
void draw_integer_scaled(int place, int which, const SDL_FRect& dst) {
    SDL_Renderer* r = g_video.renderer;
    SDL_Texture* src = screen_source(which);
    if (!src || dst.w <= 0.0f || dst.h <= 0.0f) return;
    float sw = 0, sh = 0;
    SDL_GetTextureSize(src, &sw, &sh);
    if (sw <= 0.0f || sh <= 0.0f) return;
    const int isw = std::max(1, int(sw)), ish = std::max(1, int(sh));
    const float px = output_scale();
    const int max_tex = renderer_max_texture_size(r);
    int factor = int(std::ceil(std::max(dst.w * px / sw, dst.h * px / sh)));
    factor = std::clamp(factor, 1, std::max(1, std::min(max_tex / isw, max_tex / ish)));
    const int tw = isw * factor, th = ish * factor;
    if (tw <= 0 || th <= 0 || tw > max_tex || th > max_tex) {
        SDL_RenderTexture(r, src, nullptr, &dst);
        if (g_video.filter == Filter::Lcd) overlay_lcd_mask(dst, which);
        return;
    }
    SDL_Texture*& big = g_video.integer_up[place];
    float bw = 0, bh = 0;
    if (big) SDL_GetTextureSize(big, &bw, &bh);
    if (!big || int(bw) != tw || int(bh) != th) {
        if (big) SDL_DestroyTexture(big);
        big = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, tw, th);
        if (!big) {
            SDL_RenderTexture(r, src, nullptr, &dst);
            if (g_video.filter == Filter::Lcd) overlay_lcd_mask(dst, which);
            return;
        }
        SDL_SetTextureBlendMode(big, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(big, SDL_SCALEMODE_LINEAR);
        g_video.integer_up_frame[place] = 0;
    }
    if (g_video.integer_up_frame[place] == 0 || g_video.integer_up_frame[place] != g_clock.picture) {
        SDL_Texture* old_target = SDL_GetRenderTarget(r);
        SDL_SetRenderTarget(r, big);
        SDL_RenderTexture(r, src, nullptr, nullptr);
        SDL_SetRenderTarget(r, old_target);
        g_video.integer_up_frame[place] = g_clock.picture;
    }
    SDL_RenderTexture(r, big, nullptr, &dst);
    if (g_video.filter == Filter::Lcd) overlay_lcd_mask(dst, which);
}

// The fade of a screen whose picture is drawn without it (video.smooth_fades, slow_fade.h).
void draw_fade_veil(SDL_Renderer* r, int which, const SDL_FRect& dst) {
    const float dark = g_last.dark[which];
    if (dark <= 0) return;
    SDL_BlendMode before = SDL_BLENDMODE_NONE;
    SDL_FColor colour = {0, 0, 0, 1};
    SDL_GetRenderDrawBlendMode(r, &before);
    SDL_GetRenderDrawColorFloat(r, &colour.r, &colour.g, &colour.b, &colour.a);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColorFloat(r, 0, 0, 0, dark);
    SDL_RenderFillRect(r, &dst);
    SDL_SetRenderDrawBlendMode(r, before);
    SDL_SetRenderDrawColorFloat(r, colour.r, colour.g, colour.b, colour.a);
}

// One screen into `dst` with the configured filter.
void draw_one(int place, int which, const SDL_FRect& at) {
    SDL_FRect dst = at;
    const bool cut = small_middle_only(which);
    if (cut) {  // the whole picture, its side columns out of `at`
        const float side = at.w * float(g_video.margin[which]) / kScreenWidth;
        dst = {at.x - side, at.y, at.w + 2 * side, at.h};
        const SDL_Rect clip = {int(std::round(at.x)), int(std::round(at.y)), int(std::round(at.w)), int(std::round(at.h))};
        SDL_SetRenderClipRect(g_video.renderer, &clip);
    }
    if (whole_pixels(g_video.filter)) draw_integer_scaled(place, which, dst);
    else if (SDL_Texture* src = screen_source(which)) SDL_RenderTexture(g_video.renderer, src, nullptr, &dst);
    window_text::draw(g_video.renderer, which, dst, std::max(0, g_video.margin[which]), output_scale());
    draw_fade_veil(g_video.renderer, which, dst);
    if (cut) SDL_SetRenderClipRect(g_video.renderer, nullptr);
    if (which == 0 && field_menu_hides_top()) {
        SDL_SetRenderDrawColor(g_video.renderer, 0, 0, 0, 255);
        SDL_RenderFillRect(g_video.renderer, &at);
    }
}

void draw_stylus_cursor_in(SDL_Renderer* renderer, const SDL_FRect& r);  // below, with overlays
void draw_remote_players_in(int which, const SDL_FRect& rect);         // below, with the online HUD
void upload_second_screen(int which, const uint32_t* pixels, int scale, int margin);

// The small screen's frame, in the units of `r`.
float small_edge(const SDL_FRect& r) { return std::max(1.0f, std::round(r.h / 160)); }

// The small screen while it fades: put together with its frame in a picture of its own, then drawn
// over the large one. The screens keep the 3D mask in their alpha (upload_screen_texture), so that
// picture's alpha is made whole first; a renderer that cannot do it shows the screen, or not.
void draw_small_fading(int which, const SDL_FRect& r, float shown) {
    SDL_Renderer* ren = g_video.renderer;
    SDL_Texture*& picture = g_video.small_fading;
    const float edge = small_edge(r);
    const SDL_FRect frame = {r.x - edge, r.y - edge, r.w + 2 * edge, r.h + 2 * edge};
    const SDL_BlendMode whole_alpha =
        SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD,
                                   SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ZERO, SDL_BLENDOPERATION_ADD);
    SDL_BlendMode before = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(ren, &before);
    ensure_target(picture, int(std::ceil(frame.w)), int(std::ceil(frame.h)), SDL_BLENDMODE_BLEND);
    if (!picture || !SDL_SetRenderDrawBlendMode(ren, whole_alpha)) {
        SDL_SetRenderDrawBlendMode(ren, before);
        if (shown >= 0.5f) draw_one(which, which, r);
        return;
    }
    SDL_Texture* target = SDL_GetRenderTarget(ren);
    SDL_SetRenderTarget(ren, picture);
    SDL_SetRenderDrawColor(ren, 24, 24, 28, 255);
    SDL_RenderClear(ren);
    draw_one(which, which, {edge, edge, r.w, r.h});
    SDL_SetRenderDrawBlendMode(ren, whole_alpha);
    SDL_RenderFillRect(ren, nullptr);
    SDL_SetRenderTarget(ren, target);
    SDL_SetRenderDrawBlendMode(ren, before);
    SDL_SetTextureAlphaModFloat(picture, shown);
    SDL_RenderTexture(ren, picture, nullptr, &frame);
}

bool menu_panel_here() {
    if (g_page.panel) return true;
    const game::State* const state = theme_setting() == PageTheme::None ? nullptr : game_state();
    return state && state->on_field() && gpu2d_light() <= 0;
}

// A page of the game in a wide window: nothing beside its 4:3 part, and no movie.
bool page_in_wide_window(int margin) {
    return g_video.widescreen > 0 && (margin <= 0 || gpu3d_sides_empty()) && !gpu2d_movie(1);
}

// The side columns the bands start from: those of the picture when it has its own (a sky, the black beside the town map, a
// pitch on one side), none for a page: its 4:3 part then goes on.
int page_side_columns(int margin) { return margin <= 0 || gpu2d_page_sides() ? 0 : margin; }

// [accessibility]: colour-vision filter and flash limiter on the finished screens (accessibility.h).
a11y::ScreenFilters g_a11y;

// The map to travel by: what is beside it is not its edges carried on but a picture of its own (map_sides.h).
struct MapBeside {
    const TravelGround* ground = nullptr;  // the map on the touch screen
    MapShown shown;
    uint32_t id = 0;  // the map `canvas` is made of
    MapCanvas canvas;
    MapShown drawn;  // what g_video.map_sides is made of
    bool filtered = false;  // with the colours of [accessibility]
};
MapBeside g_map_beside;

// After the screens are in their textures: which map it is, and how the game shows it.
void see_map_beside() {
    MapBeside& m = g_map_beside;
    m.ground = g_video.widescreen > 0 ? native_travel_ground() : nullptr;
    m.shown = {};
    if (!m.ground) return;
    static std::vector<uint32_t> map, screen;
    map.clear();
    for (int y = 0; y < kScreenHeight; y++) {
        for (int i = 0; i < kMapEdges; i++) {
            const int x = i < MapCanvas::kOver ? i : kScreenWidth - kMapEdges + i;
            const uint16_t c = m.ground->pixels[size_t(y * kScreenWidth + x)];
            const auto part = [&](int shift) { return uint32_t(c >> shift & 31) * 255 / 31; };
            map.push_back(part(0) << 16 | part(5) << 8 | part(10));
        }
    }
    gpu2d_edges(screen, MapCanvas::kOver);
    m.shown = map_shown(map, screen, m.ground->button);
}

// `r`: the 4:3 map in the window; `area`: the large screen's, which it does not fill.
void draw_map_beside(const SDL_FRect& r, const SDL_FRect& area) {
    MapBeside& m = g_map_beside;
    SDL_Renderer* const ren = g_video.renderer;
    const float right = r.x + r.w, low = r.y + r.h, far_right = area.x + area.w, far_low = area.y + area.h;
    const float k = r.h / kScreenHeight;
    // By steps: the map moves and shrinks when the small screen comes in, and the canvas takes long to make.
    const auto steps = [k](float gap) { return int(std::ceil(gap / k / 32)) * 32; };
    const int side = steps(std::max({r.x - area.x, far_right - right, 0.0f})), above = steps(std::max({r.y - area.y, far_low - low, 0.0f}));
    if (!side && !above) return;
    if (m.shown.there) {
        const bool made = m.id == m.ground->id && m.canvas.side >= side && m.canvas.above >= above;
        if (!made) m.canvas = map_canvas(m.ground->pixels, m.ground->sea, side, above), m.id = m.ground->id;
        if (!made || !g_video.map_sides || m.filtered || g_a11y.active() || m.drawn != m.shown) {
            m.filtered = g_a11y.active(), m.drawn = m.shown;
            const int w = m.canvas.width(), h = m.canvas.height();
            float had_w = 0, had_h = 0;
            if (g_video.map_sides && SDL_GetTextureSize(g_video.map_sides, &had_w, &had_h) && (int(had_w) != w || int(had_h) != h)) {
                SDL_DestroyTexture(g_video.map_sides);
                g_video.map_sides = nullptr;
            }
            if (!g_video.map_sides) g_video.map_sides = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
            if (g_video.map_sides) {
                SDL_SetTextureBlendMode(g_video.map_sides, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(g_video.map_sides, SDL_SCALEMODE_LINEAR);
                const std::vector<uint32_t> lit = map_lit(m.canvas, m.shown);
                SDL_UpdateTexture(g_video.map_sides, nullptr, g_a11y.coloured(lit), w * 4);
            }
        }
        if (g_video.map_sides) {
            const SDL_FRect from = {(area.x - r.x) / k + float(m.canvas.side), (area.y - r.y) / k + float(m.canvas.above), area.w / k, area.h / k};
            SDL_RenderTexture(ren, g_video.map_sides, &from, &area);
            return;
        }
    }
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(ren, &blend);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    for (const SDL_FRect& part : {SDL_FRect{area.x, area.y, area.w, r.y - area.y}, SDL_FRect{area.x, low, area.w, far_low - low},
                                  SDL_FRect{area.x, r.y, r.x - area.x, r.h}, SDL_FRect{right, r.y, far_right - right, r.h}})
        if (part.w > 0 && part.h > 0) SDL_RenderFillRect(ren, &part);
    SDL_SetRenderDrawBlendMode(ren, blend);
}

// In the themes, a picture the story shows over the field (a lesson, a chapter's title) has the window for itself: the town's
// small map goes, and the picture stays in the middle.
bool story_picture_here() {
    game::Shown shown;
    return theme_setting() != PageTheme::None && !g_match.shown && page_in_wide_window(std::max(0, g_video.margin[1])) && game_shown(shown) && shown.scene && !shown.menu;
}

// What a 4:3 page leaves of the large screen's area, beside it and around it (it moves and shrinks for the small screen,
// overlay_main_rect): the page's edges carried on (page_surround.h). `r` is the whole picture, side columns included.
void draw_page_bands(int which, const SDL_FRect& r, float ox, float oy, float k) {
    const int margin = std::max(0, g_video.margin[1]);
    if (which != 1 || (!g_map_beside.ground && !page_in_wide_window(margin))) return;
    int w, h;
    logical_size(w, h);
    const SDL_FRect area = overlay_main_area(float(w), float(h));
    const float x0 = ox + area.x * k, y0 = oy + area.y * k;
    if (g_map_beside.ground) {
        const float side = r.w * float(margin) / float(kScreenWidth + 2 * margin);
        draw_map_beside({r.x + side, r.y, r.w - 2 * side, r.h}, {x0, y0, area.w * k, area.h * k});
        return;
    }
    const int own = page_side_columns(margin), skip = margin - own;
    const float columns = float(kScreenWidth + 2 * margin), side = r.w * float(skip) / columns;
    SurroundRect part = {0, 0, 2, float(g_video.page_edges_h)};
    float tw = 2, th = part.h;
    SDL_Texture* tex = g_video.page_edges;
    if (!g_video.page_edges_h || !tex) {
        tex = screen_source(which);
        if (!tex || !SDL_GetTextureSize(tex, &tw, &th)) return;
        part = {tw * float(skip) / columns, 0, tw * float(kScreenWidth + 2 * own) / columns, th};
    }
    static constexpr int kIndex[6] = {0, 1, 2, 0, 2, 3};
    const float left = 1 - g_last.dark[which];  // as the page
    for (const SurroundQuad& quad : page_surround({r.x + side - x0, r.y - y0, r.w - 2 * side, r.h}, area.w * k, area.h * k, part, tw, th)) {
        if (quad[1].x <= quad[0].x) continue;
        SDL_Vertex v[4];
        for (size_t i = 0; i < 4; i++) {
            const SurroundPoint& p = quad[i];
            v[i] = {{x0 + p.x, y0 + p.y}, {p.light * left, p.light * left, p.light * left, 1.0f}, {p.u, p.v}};
        }
        SDL_RenderGeometry(g_video.renderer, tex, v, 4, kIndex, 6);
    }
}

void draw_dialogue_in(const SDL_FRect& area, bool live);  // below, with the overlays
void draw_menu_button_in(const SDL_FRect& area, bool live);       // the same
void draw_map_words(const SDL_FRect& map, float k, float shown, bool live);  // the same

// Draws the layout with its logical origin at (ox, oy), scaled by k. When `with_stylus` is
// true, the game runs: draws our dialogue box as it is now, and the gamepad stylus cursor over the active bottom screen in exact z-order (under
// a top-screen PiP so the PiP cleanly occludes the cursor, and clipped to the bottom screen).
void draw_layout(float ox, float oy, float k, bool with_stylus = false) {
    auto scaled = [&](const SDL_FRect& r) -> SDL_FRect { return {ox + r.x * k, oy + r.y * k, r.w * k, r.h * k}; };
    if (with_stylus) g_map.shown = 0, g_dialogue.shown = false, g_dialogue.answers.clear(), g_dialogue.area = {}, g_button.shown = false, g_button.places.clear();
    auto place = [&](int slot, int which, const SDL_FRect& r) {
        draw_one(slot, which, scaled(r));
        if (g_video.free_shape && !g_video.phone && !g_video.second_window && which == overlay_main()) draw_page_bands(which, scaled(r), ox, oy, k);
        if (which == 1) {
            int w, h;
            logical_size(w, h);  // it may go beside the large 4:3 picture, never above or below it
            const bool wide = g_video.free_shape && overlay_main() == 1 && (interface_setting() == Interface::New || themed_talk());
            draw_menu_button_in(scaled(r), with_stylus);
            draw_dialogue_in(wide ? SDL_FRect{ox, scaled(r).y, float(w) * k, r.h * k} : scaled(r), with_stylus);
        }
        if (with_stylus) draw_remote_players_in(which, scaled(r));  // online: other players
    };
    SDL_FRect r;
    if (g_video.phone) {
        for (int which = 0; which < 2; which++) {
            if (screen_rect(which, r)) {
                place(which, which, r);
                if (with_stylus && which == 1) draw_stylus_cursor_in(g_video.renderer, scaled(r));
            }
        }
        return;
    }
    if (g_video.second_window) {
        const int main_screen = second_win::primary_screen(g_video.swap);
        if (screen_rect(main_screen, r)) {
            place(main_screen, main_screen, r);
            if (with_stylus && main_screen == 1) draw_stylus_cursor_in(g_video.renderer, scaled(r));
        }
        return;
    }
    if (g_video.free_shape) {
        const int big = overlay_main(), small = 1 - big;
        if (screen_rect(big, r)) {
            place(big, big, r);
            if (with_stylus && big == 1) draw_stylus_cursor_in(g_video.renderer, scaled(r));
        }
        const bool menu = g_page.menu || menu_panel_here();  // ours says more than the small screen under it
        const float shown = g_match.shown || menu ? 0 : big == 1 ? g_small.shown() : 1;
        if (g_video.overlay && shown < 1) {
            if (shown > 0 && screen_rect(small, r)) {
                draw_small_fading(small, scaled(r), shown);
                if (small == 0) draw_map_words(scaled(r), k, shown, with_stylus);
            }
        } else if (screen_rect(small, r)) {  // a thin dark frame sets it apart from the large one
            const float edge = small_edge(r) * k;
            const SDL_FRect frame = {ox + r.x * k - edge, oy + r.y * k - edge, r.w * k + 2 * edge, r.h * k + 2 * edge};
            SDL_SetRenderDrawColor(g_video.renderer, 24, 24, 28, 255);
            SDL_RenderFillRect(g_video.renderer, &frame);
            place(small, small, r);
            if (with_stylus && small == 1) draw_stylus_cursor_in(g_video.renderer, scaled(r));
            if (small == 0) draw_map_words(scaled(r), k, 1, with_stylus);
        }
        return;
    }
    for (int which = 0; which < 2; which++) {
        if (screen_rect(which, r)) {
            place(which, which, r);
            if (with_stylus && which == 1) draw_stylus_cursor_in(g_video.renderer, scaled(r));
        }
        if (screen_rect(which, r, true)) {
            place(2, which, r);
            if (with_stylus && which == 1) draw_stylus_cursor_in(g_video.renderer, scaled(r));
        }
    }
}

// Uploads an ARGB8888 screen buffer into `tex`, keeping alpha for post-processing shaders
// (with SDL_BLENDMODE_NONE so direct draws ignore alpha) and capping to the GPU texture limit.
bool upload_screen_texture(SDL_Renderer* r, SDL_Texture*& tex, int& cur_w, int& cur_h, const uint32_t* pixels,
                           int src_w, int src_h) {
    if (!r || !pixels || src_w <= 0 || src_h <= 0) return false;
    const int max_tex = renderer_max_texture_size(r);
    int dst_w = src_w, dst_h = src_h;
    if (dst_w > max_tex || dst_h > max_tex) {
        const int div = std::max(2, std::max((dst_w + max_tex - 1) / max_tex, (dst_h + max_tex - 1) / max_tex));
        dst_w = std::max(1, src_w / div);
        dst_h = std::max(1, src_h / div);
    }
    if (!tex || cur_w != dst_w || cur_h != dst_h) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, dst_w, dst_h);
        if (!tex) {
            cur_w = cur_h = 0;
            return false;
        }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(tex, kScreenSampling);
        cur_w = dst_w;
        cur_h = dst_h;
    }
    if (dst_w == src_w && dst_h == src_h) {
        SDL_UpdateTexture(tex, nullptr, pixels, src_w * 4);
    } else {
        static std::vector<uint32_t> down;
        down.resize(size_t(dst_w) * dst_h);
        for (int y = 0; y < dst_h; y++) {
            const uint32_t* srow = pixels + size_t(y * src_h / dst_h) * src_w;
            uint32_t* drow = down.data() + size_t(y) * dst_w;
            for (int x = 0; x < dst_w; x++) drow[x] = srow[x * src_w / dst_w];
        }
        SDL_UpdateTexture(tex, nullptr, down.data(), dst_w * 4);
    }
    return true;
}

// Uploads the frame's pictures into the screen textures, recreating one whose size changed.

// The colours the bands beside the touch screen's page take (draw_page_bands).
void upload_page_edges(const uint32_t* pixels, int scale, int margin) {
    g_video.page_edges_h = 0;
    if (!page_in_wide_window(margin) || native3d::on_card(pixels)) return;
    static PageEdges edges;
    const int width = (kScreenWidth + 2 * margin) * scale, height = kScreenHeight * scale;
    const int skip = (margin - page_side_columns(margin)) * scale;
    edges.left.resize(size_t(height)), edges.right.resize(size_t(height));
    for (int y = 0; y < height; y++) {
        const uint32_t* row = pixels + size_t(y) * width;
        edges.left[y] = row[skip] & 0xFFFFFF, edges.right[y] = row[width - 1 - skip] & 0xFFFFFF;
    }
    edges.clean();
    static std::vector<uint32_t> columns;
    columns.resize(size_t(height) * 2);
    for (size_t y = 0; y < size_t(height); y++) columns[2 * y] = edges.left[y], columns[2 * y + 1] = edges.right[y];
    float had = 0;
    if (g_video.page_edges && SDL_GetTextureSize(g_video.page_edges, nullptr, &had) && int(had) != height) {
        SDL_DestroyTexture(g_video.page_edges);
        g_video.page_edges = nullptr;
    }
    if (!g_video.page_edges) {
        g_video.page_edges = SDL_CreateTexture(g_video.renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, 2, height);
        if (!g_video.page_edges) return;
        SDL_SetTextureBlendMode(g_video.page_edges, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(g_video.page_edges, SDL_SCALEMODE_LINEAR);
    }
    if (SDL_UpdateTexture(g_video.page_edges, nullptr, columns.data(), 2 * 4)) g_video.page_edges_h = height;
}

void upload_screens(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                    int bottom_margin, bool again = false) {
    const uint32_t* pixels[2] = {top, bottom};
    const int scales[2] = {top_scale, bottom_scale};
    const int margins[2] = {top_margin, bottom_margin};
    for (int i = 0; i < 2; i++) {
        // The filters work in memory: a picture of the graphics card is brought back for them.
        if (g_a11y.active()) pixels[i] = native3d::pixels(pixels[i]);
        if (scales[i] > 0 && pixels[i] && !native3d::on_card(pixels[i]))
            pixels[i] = g_a11y.process(i, pixels[i], (kScreenWidth + 2 * margins[i]) * scales[i], kScreenHeight * scales[i], again);
    }
    for (int i = 0; i < 2; i++) {
        if (scales[i] <= 0 || !pixels[i]) continue;
        const int width = (kScreenWidth + 2 * margins[i]) * scales[i];
        const int height = kScreenHeight * scales[i];
        if (g_video.screen_on_card[i]) {  // the last one was not ours to change
            g_video.screen[i] = nullptr;
            g_video.screen_tex_w[i] = g_video.screen_tex_h[i] = 0;
            g_video.screen_on_card[i] = false;
        }
        if (native3d::on_card(pixels[i])) {
            int w = 0, h = 0;
            SDL_Texture* picture = native3d::texture(pixels[i], w, h);
            if (!picture) continue;  // it just failed: the processor's picture comes with the next frame
            if (g_video.screen[i]) SDL_DestroyTexture(g_video.screen[i]);
            g_video.screen[i] = picture;
            g_video.screen_on_card[i] = true;
            g_video.screen_tex_w[i] = w;
            g_video.screen_tex_h[i] = h;
            SDL_SetTextureScaleMode(picture, kScreenSampling);
            g_video.screen_scale[i] = scales[i];
            g_video.margin[i] = margins[i];
            continue;
        }
        if (upload_screen_texture(g_video.renderer, g_video.screen[i], g_video.screen_tex_w[i],
                                  g_video.screen_tex_h[i], pixels[i], width, height)) {
            g_video.screen_scale[i] = scales[i];
            g_video.margin[i] = margins[i];
        }
    }
    if (bottom_scale > 0 && pixels[1]) upload_page_edges(pixels[1], bottom_scale, bottom_margin);
    see_map_beside();
    if (g_sub.renderer) {
        const int sub = second_win::secondary_screen(g_video.swap);
        upload_second_screen(sub, pixels[sub], scales[sub], margins[sub]);
    }
    if (!g_video.screen_on_card[0] && !g_video.screen_on_card[1]) native3d::release();
    native3d::tick();
}

// In a theme, the panel the DS puts on the top screen for its own menu is never seen: after our menu closes, until that
// screen has gone black and comes back with the map, and before it opens, while the field is still black under it.
void menu_panel_tick() {
    const game::State* const state = game_state();
    if (theme_setting() == PageTheme::None || !state || !state->on_field()) {
        g_page.panel = g_page.panel_out = false;
    } else if (g_page.menu) {
        g_page.panel = true, g_page.panel_out = false;
    } else if (g_page.panel) {
        const float light = gpu2d_top_light();
        if (light <= 0) g_page.panel_out = true;
        else if (g_page.panel_out) g_page.panel = g_page.panel_out = false;
    }
}

// Once a shown frame, after upload_screens: what the small screen shows and hides now (small_screen.h).
// `pixels`: its picture, null when the graphics card has it (then it has 3D: never empty).
void small_screen_tick(const uint32_t* pixels, size_t count) {
    static uint64_t last = 0;
    const uint64_t now = SDL_GetTicksNS();
    const float dt = last ? float(double(now - last) / 1e9) : 0;
    last = now;
    menu_panel_tick();
    if (!g_video.overlay || overlay_main() != 1) {
        g_small.restart();
        g_beside = 0;
        return;
    }
    static const std::string default_spot = config_default("video", "pip_spot");
    bool automatic =
        g_video.overlay_spot != kCustomSpot && same_text(default_spot, kOverlaySpots[g_video.overlay_spot].name);
    if (g_page.panel && !g_page.menu) g_small.restart();  // it comes back at its place
    small_screen::Seen seen;
    const bool picture = story_picture_here();
    seen.empty = !g_in.dragging_small && (picture || (pixels && count && small_screen::one_colour(pixels, count)) || native_gallery_here());
    if (game::Shown shown; game_shown(shown)) {
        int iw, ih;
        logical_size(iw, ih);
        const float w = float(iw), h = float(ih);
        const small_screen::Rect home = plain(overlay_small_at(g_video.overlay_spot, w, h));
        const small_screen::Rect big =
            beside_small(fit_rect(overlay_main_area(w, h), screen_aspect(1)), drawn(home), w, h);
        const float unit = big.h / kScreenHeight;
        // The place and the objective, over it in the lower half of the window (field_map.h).
        FieldMapView map;
        const float words = field_map_view(map) ? ui::map_words_height() * h / 720 : 0;
        const bool low = home.y + home.h / 2 > h / 2;
        const auto hides = [&](const small_screen::Rect& at) {  // what is there would be under the small screen
            if (at.x >= home.x + home.w || at.x + at.w <= home.x) return false;
            seen.limit = seen.limit > 0 ? std::min(seen.limit, at.y) : at.y;
            return small_screen::overlap(at, low ? small_screen::Rect{home.x, home.y - words, home.w, home.h + words} : home);
        };
        const auto under = [&](const game::State::Box& b) {
            return hides({big.x + float(b.x0 + g_video.margin[1]) * unit, big.y + float(b.y0) * unit, float(b.x1 - b.x0) * unit,
                          float(b.y1 - b.y0) * unit});
        };
        const game::State::Dialogue& talk = shown.talk;
        const bool menu = shown.menu;
        if (talk.open && under(talk.text)) seen.covers = true;
        if (talk.open && talk.choosing && under(talk.answers)) seen.covers = true, automatic |= text_font_setting() != TextFont::Ds;
        // Ours are elsewhere than the DS's (where they were in the last picture): never hidden, wherever the player put it.
        if (g_dialogue.shown && talk.open && talk.choosing) {
            for (const SDL_FRect& answer : g_dialogue.answers)
                if (hides(plain(answer))) seen.covers = automatic = true;
        }
        if (menu && under(kFieldMenuTotals)) seen.covers = true;
        if (seen.covers) seen.limit = std::max(1.0f, seen.limit - words);  // raised, it has them below it
        seen.goes_on = talk.open || menu || shown.scene;
        game::State::Box commands;
        if (button_play_commands(commands.x0, commands.y0, commands.x1, commands.y1) && under(commands)) seen.covers = true;
    }
    g_small.frame(dt, seen, automatic);
    if (!g_in.touching) g_beside = g_match.shown || picture ? 0 : g_small.shown();
}

// ===========================================================================================
// Overlays: the gamepad stylus's cursor, toasts, achievement popups
// ===========================================================================================

// A ring (or a disc, with inner = 0) of the drawing's units, filled with one colour.
void fill_ring_in(SDL_Renderer* r, float cx, float cy, float outer, float inner, SDL_FColor color) {
    constexpr int kSides = 24;
    SDL_Vertex v[kSides * 2];
    int index[kSides * 6];
    for (int i = 0; i < kSides; i++) {
        const float a = float(i) * 6.2831853f / kSides;
        const float c = std::cos(a), s = std::sin(a);
        v[i * 2] = {{cx + c * outer, cy + s * outer}, color, {0, 0}};
        v[i * 2 + 1] = {{cx + c * inner, cy + s * inner}, color, {0, 0}};
        const int j = (i + 1) % kSides;
        const int quad[6] = {i * 2, i * 2 + 1, j * 2, j * 2, i * 2 + 1, j * 2 + 1};
        std::copy(quad, quad + 6, index + i * 6);
    }
    SDL_RenderGeometry(r, nullptr, v, kSides * 2, index, kSides * 6);
}

// Draws the gamepad stylus cursor clipped strictly inside `r` (the active touch screen
// rectangle on `renderer`): a white ring with a dark edge, filled in yellow while the stylus
// is down. Fades out a few seconds after its last use; never drawn while the mouse touches.
void draw_stylus_cursor_in(SDL_Renderer* renderer, const SDL_FRect& r) {
    if (!renderer || r.w <= 0.0f || r.h <= 0.0f) return;
    const uint64_t now = SDL_GetTicksNS();
    if (g_stylus.stick == 0 && !g_stylus.pen) return;
    if (now >= g_stylus.seen_until || g_in.touching) return;
    const int width = kScreenWidth + 2 * g_video.margin[1];
    const float k = r.h / kScreenHeight;  // drawing units per bottom-screen pixel
    const float x = r.x + (g_stylus.x + 0.5f + g_video.margin[1]) * r.w / width;
    const float y = r.y + (g_stylus.y + 0.5f) * k;
    if (!inside(r, x, y)) return;
    if (renderer == g_video.renderer && g_video.overlay && overlay_main() == 1) {
        int lw = 0, lh = 0;
        logical_size(lw, lh);
        if (on_small_screen(float(lw), float(lh), x, y)) return;
    }
    const float left = float(g_stylus.seen_until - now) / kSecondNs;  // 3 .. 0
    const float alpha = std::min(1.0f, left / 0.5f);
    SDL_BlendMode prev_blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(renderer, &prev_blend);
    const bool had_clip = SDL_RenderClipEnabled(renderer);
    SDL_Rect prev_clip = {};
    if (had_clip) SDL_GetRenderClipRect(renderer, &prev_clip);
    const int cx0 = int(std::floor(r.x));
    const int cy0 = int(std::floor(r.y));
    const SDL_Rect clip = {cx0, cy0, std::max(0, int(std::ceil(r.x + r.w)) - cx0),
                           std::max(0, int(std::ceil(r.y + r.h)) - cy0)};
    SDL_SetRenderClipRect(renderer, &clip);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    const float size = std::max(6.0f * k, 7.0f);
    fill_ring_in(renderer, x, y, size + k, size * 0.45f - k * 0.5f, {0.04f, 0.08f, 0.2f, 0.85f * alpha});
    fill_ring_in(renderer, x, y, size, size * 0.45f, {1, 1, 1, alpha});
    if (g_stylus.pen) fill_ring_in(renderer, x, y, size * 0.45f, 0, {1, 0.83f, 0.3f, alpha});
    else fill_ring_in(renderer, x, y, std::max(k * 0.8f, 1.0f), 0, {1, 1, 1, alpha});
    SDL_SetRenderClipRect(renderer, had_clip ? &prev_clip : nullptr);
    SDL_SetRenderDrawBlendMode(renderer, prev_blend);
}

// ===========================================================================================
// Second independent window ([video] second_window, roadmap 2.5.c)
// ===========================================================================================

void apply_cartridge_icon(SDL_Window* window);  // below, with host_set_cartridge_icon
void apply_video_settings();                    // below, with the settings
void initial_window_size(int scale, int& w, int& h);

void second_window_title_update() {
    if (!g_sub.window) return;
    const std::string title = std::string(game_version().title) + " - " +
                              (second_win::secondary_screen(g_video.swap) == 1 ? L("Bottom screen") : L("Top screen"));
    SDL_SetWindowTitle(g_sub.window, title.c_str());
}

// Picks another monitor when there is more than one, so the second window opens straight on it.
SDL_DisplayID second_window_display() {
    const SDL_DisplayID main_display = g_video.window ? SDL_GetDisplayForWindow(g_video.window) : SDL_GetPrimaryDisplay();
    int count = 0;
    if (SDL_DisplayID* displays = SDL_GetDisplays(&count)) {
        SDL_DisplayID other = 0;
        for (int i = 0; i < count; i++) {
            if (displays[i] != main_display) {
                other = displays[i];
                break;
            }
        }
        SDL_free(displays);
        if (other) return other;
    }
    return main_display;
}

// Creates a renderer for the second window: shares the main SDL_GPUDevice when using SDL_GPU,
// otherwise matches the main renderer's driver. Vsync is kept off so the second window never
// double-waits on a second monitor's vblank (the main window paces the game).
SDL_Renderer* make_second_renderer(SDL_Window* window) {
    SDL_Renderer* r = nullptr;
    if (SDL_GPUDevice* dev = SDL_GetGPURendererDevice(g_video.renderer)) r = SDL_CreateGPURenderer(dev, window);
    if (!r) {
        const char* name = g_video.renderer ? SDL_GetRendererName(g_video.renderer) : nullptr;
        if (name && SDL_strcasecmp(name, "gpu") != 0) r = SDL_CreateRenderer(window, name);
    }
    if (!r) r = SDL_CreateRenderer(window, nullptr);
    if (r) SDL_SetRenderVSync(r, 0);
    return r;
}

void upload_second_screen(int which, const uint32_t* pixels, int scale, int margin) {
    if (g_sub.renderer) pixels = native3d::pixels(pixels);
    if (!g_sub.renderer || !pixels || scale <= 0) return;
    const int width = (kScreenWidth + 2 * margin) * scale;
    const int height = kScreenHeight * scale;
    if (!upload_screen_texture(g_sub.renderer, g_sub.tex, g_sub.tex_w, g_sub.tex_h, pixels, width, height)) return;
    g_sub.tex_scale = scale;
    g_sub.tex_margin = margin;
    g_sub.tex_screen = which;
    g_sub.integer_up_frame = 0;  // new frame uploaded: refresh sharp/LCD upscaled cache
}

bool open_second_window() {
    if (g_sub.window) return true;
    if (!g_video.window || !g_video.renderer) return false;
    const SDL_DisplayID main_display = SDL_GetDisplayForWindow(g_video.window);
    const SDL_DisplayID target_display = second_window_display();
    SDL_Rect usable = {0, 0, 1280, 800};
    SDL_GetDisplayUsableBounds(target_display, &usable);
    int w = 0, h = 0;
    if (const char* env = std::getenv("NTR_SECOND_WINDOW_SIZE");
        !env || std::sscanf(env, "%dx%d", &w, &h) != 2 || w <= 0 || h <= 0) {
        int scale = g_app.env_scale ? int(env_number("NTR_SCALE")) : g_app.config.get_int("video", "window_scale", 1, 16);
        if (scale <= 0) scale = 2;
        second_win::initial_size(scale, usable.w, usable.h, w, h);
    }
    const std::string title = std::string(game_version().title) + " - " +
                              (second_win::secondary_screen(g_video.swap) == 1 ? L("Bottom screen") : L("Top screen"));
    g_sub.window = SDL_CreateWindow(title.c_str(), w, h, SDL_WINDOW_RESIZABLE);
    if (!g_sub.window) {
        NTR_LOG("[host] second window unavailable; staying in single window\n");
        log_sdl_fallback_detail("second window");
        return false;
    }
    if (target_display != main_display) {
        SDL_SetWindowPosition(g_sub.window, int(SDL_WINDOWPOS_CENTERED_DISPLAY(target_display)),
                              int(SDL_WINDOWPOS_CENTERED_DISPLAY(target_display)));
    } else if (!(SDL_GetWindowFlags(g_video.window) & SDL_WINDOW_FULLSCREEN)) {
        int mx = 0, my = 0, mw = 0, mh = 0;
        if (SDL_GetWindowPosition(g_video.window, &mx, &my) && SDL_GetWindowSize(g_video.window, &mw, &mh)) {
            if (mx + mw + 16 + w <= usable.x + usable.w) SDL_SetWindowPosition(g_sub.window, mx + mw + 16, my);
            else if (mx - w - 16 >= usable.x) SDL_SetWindowPosition(g_sub.window, mx - w - 16, my);
        }
    }
    g_sub.renderer = make_second_renderer(g_sub.window);
    if (!g_sub.renderer) {
        NTR_LOG("[host] second window renderer unavailable; staying in single window\n");
        log_sdl_fallback_detail("second window renderer");
        SDL_DestroyWindow(g_sub.window);
        g_sub = SecondWindow{};
        return false;
    }
    g_sub.id = SDL_GetWindowID(g_sub.window);
    g_in.focus.set_secondary_open(true);
    if (g_video.has_cartridge_icon) apply_cartridge_icon(g_sub.window);
    const int which = second_win::secondary_screen(g_video.swap);
    if (g_last.pixels[which]) {
        upload_second_screen(which, g_last.pixels[which], g_last.scale[which], g_last.margin[which]);
    }
    if (g_in.in_menu) SDL_RaiseWindow(g_video.window);  // keep focus on the pause menu
    NTR_LOG("[host] second window opened (%dx%d)\n", w, h);
    return true;
}

void close_second_window() {
    if (!g_sub.window && !g_sub.renderer) return;
    const bool sub_focused = g_in.focus.secondary;
    if (g_in.touch_window == g_sub.id) {
        g_in.touching = false;
        g_in.touch_window = 0;
    }
    if (g_sub.lcd_mask) SDL_DestroyTexture(g_sub.lcd_mask);
    if (g_sub.integer_up) SDL_DestroyTexture(g_sub.integer_up);
    if (g_sub.tex) SDL_DestroyTexture(g_sub.tex);
    if (g_sub.renderer) SDL_DestroyRenderer(g_sub.renderer);
    if (g_sub.window) SDL_DestroyWindow(g_sub.window);
    g_sub = SecondWindow{};
    g_in.focus.set_secondary_open(false);
    if (sub_focused && g_video.window) {
        SDL_RaiseWindow(g_video.window);
        if (SDL_GetWindowFlags(g_video.window) & SDL_WINDOW_INPUT_FOCUS) g_in.focus.set_primary(true);
    }
    update_focus_audio();
}

// Player clicked the second window's close button: fall back to a single window and save it.
void dismiss_second_window() {
    if (!g_sub.window) return;
    close_second_window();
    g_app.config.set("video", "second_window", "false");
    g_app.overlay_save_debounce.clear();
    if (!g_app.config_path.empty() && !config_save(g_app.config_path, g_app.config))
        NTR_LOG("[host] cannot write %s\n", g_app.config_path.c_str());
    const Layout was = g_video.layout;
    const bool was_second = g_video.second_window;
    apply_video_settings();
    if ((was_second != g_video.second_window || g_video.layout != was) && !g_video.widescreen &&
        !(SDL_GetWindowFlags(g_video.window) & SDL_WINDOW_FULLSCREEN)) {
        int w, h;
        initial_window_size(g_app.env_scale ? int(env_number("NTR_SCALE")) : g_video.window_scale_applied, w, h);
        SDL_SetWindowSize(g_video.window, w, h);
        SDL_SetWindowPosition(g_video.window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    NTR_LOG("[host] second window closed; back to a single window\n");
}

// Playing with the buttons, on the bottom screen in the second window: the player they move (a yellow
// arrow) and the command under the cursor (a yellow frame), as the main window draws them.
void draw_button_play_in(SDL_Renderer* r, const SDL_FRect& dst) {
    if (!button_play_on() || g_replay.active) return;
    const int m = std::max(0, g_sub.tex_margin >= 0 ? g_sub.tex_margin : g_video.margin[1]);
    const float sx = dst.w / float(kScreenWidth + 2 * m), sy = dst.h / float(kScreenHeight);
    int x, y, w, h;
    for (const bool target : {false, true}) {
        if (!(target ? button_play_target(x, y) : button_play_marker(x, y))) continue;
        const float s = (target ? 4 : 5) * sy, cx = dst.x + (x + m) * sx, top = dst.y + (y - 26) * sy;
        if (g_video.distinct_match_markers && !online_rules()) {
            const auto mesh=match_markers::geometry({dst.x,dst.y,dst.w,dst.h},cx,top,sy,
                target?match_markers::Role::PassTarget:match_markers::Role::Mover);
            SDL_Vertex vertices[72]{};
            for (int i=0;i<mesh.count;++i) for (int j=0;j<3;++j) {
                const auto &t=mesh.triangles[i];
                vertices[3*i+j]={{t.p[j].x,t.p[j].y},t.white?SDL_FColor{1,1,1,1}:SDL_FColor{.024f,.055f,.157f,1},{}};
            }
            if (mesh.count) SDL_RenderGeometry(r,nullptr,vertices,mesh.count*3,nullptr,0);
            continue;
        }
        const SDL_FColor yellow = target ? SDL_FColor{1, 1, 1, 1} : SDL_FColor{1.0f, 0.83f, 0.3f, 1.0f};
        const SDL_Vertex v[3] = {{{cx - s, top - s * 1.6f}, yellow, {}}, {{cx + s, top - s * 1.6f}, yellow, {}}, {{cx, top}, yellow, {}}};
        SDL_RenderGeometry(r, nullptr, v, 3, nullptr, 0);
    }
    if (button_play_cursor(x, y, w, h)) {
        SDL_SetRenderDrawColor(r, 255, 211, 77, 255);
        for (float i = 0; i < 2 * sy; i++) {
            const SDL_FRect box{dst.x + (x + m) * sx + i, dst.y + y * sy + i, w * sx - 2 * i, h * sy - 2 * i};
            SDL_RenderRect(r, &box);
        }
    }
}

void draw_second_window(bool dimmed) {
    if (!g_sub.renderer) return;
    SDL_Renderer* r = g_sub.renderer;
    const int which = second_win::secondary_screen(g_video.swap);
    if (g_sub.tex_screen != which && g_last.pixels[which]) {
        upload_second_screen(which, g_last.pixels[which], g_last.scale[which], g_last.margin[which]);
    }
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    if (g_sub.tex) {
        const SDL_FRect dst = second_window_screen_rect(which);
        if (dst.w > 0.0f && dst.h > 0.0f && whole_pixels(g_video.filter)) {
            float sw = 0, sh = 0;
            SDL_GetTextureSize(g_sub.tex, &sw, &sh);
            const int isw = std::max(1, int(sw)), ish = std::max(1, int(sh));
            const int max_tex = renderer_max_texture_size(r);
            int factor = int(std::ceil(std::max(dst.w / float(isw), dst.h / float(ish))));
            factor = std::clamp(factor, 1, std::max(1, std::min(max_tex / isw, max_tex / ish)));
            const int tw = isw * factor, th = ish * factor;
            float bw = 0, bh = 0;
            if (g_sub.integer_up) SDL_GetTextureSize(g_sub.integer_up, &bw, &bh);
            if ((!g_sub.integer_up || int(bw) != tw || int(bh) != th) && tw > 0 && th > 0 && tw <= max_tex &&
                th <= max_tex) {
                if (g_sub.integer_up) SDL_DestroyTexture(g_sub.integer_up);
                g_sub.integer_up = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, tw, th);
                if (g_sub.integer_up) {
                    SDL_SetTextureBlendMode(g_sub.integer_up, SDL_BLENDMODE_NONE);
                    SDL_SetTextureScaleMode(g_sub.integer_up, SDL_SCALEMODE_LINEAR);
                }
                g_sub.integer_up_frame = 0;
            }
            if (g_sub.integer_up) {
                if (g_sub.integer_up_frame != g_clock.frame || g_sub.integer_up_frame == 0) {
                    SDL_Texture* old_target = SDL_GetRenderTarget(r);
                    SDL_SetRenderTarget(r, g_sub.integer_up);
                    SDL_RenderTexture(r, g_sub.tex, nullptr, nullptr);
                    SDL_SetRenderTarget(r, old_target);
                    g_sub.integer_up_frame = g_clock.frame;
                }
                SDL_RenderTexture(r, g_sub.integer_up, nullptr, &dst);
            } else {
                SDL_RenderTexture(r, g_sub.tex, nullptr, &dst);
            }
            if (g_video.filter == Filter::Lcd) {
                const int sub_margin = g_sub.tex_margin >= 0 ? g_sub.tex_margin : g_video.margin[which];
                overlay_lcd_mask_in(r, g_sub.lcd_mask, dst, sub_margin);
            }
        } else if (dst.w > 0.0f && dst.h > 0.0f) {
            SDL_RenderTexture(r, g_sub.tex, nullptr, &dst);
        }
        draw_fade_veil(r, which, dst);
        if (!dimmed && which == 1) draw_button_play_in(r, dst);
        if (!dimmed && which == 1) draw_stylus_cursor_in(r, dst);
    }
    if (dimmed) {
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 170);
        SDL_RenderFillRect(r, nullptr);
    }
    if (!dimmed && g_clock.frame == g_auto.second_window_bmp_frame && !g_auto.second_window_bmp_path.empty()) {
        if (SDL_Surface* s = read_window(r)) {
            SDL_SaveBMP(s, g_auto.second_window_bmp_path.c_str());
            SDL_DestroySurface(s);
        }
    }
    present(r);
}

// Events belonging to the second window that should not reach ImGui (attached to the main window).
bool is_second_window_ui_event(const SDL_Event& ev) {
    if (!g_sub.window) return false;
    if (ev.type >= SDL_EVENT_WINDOW_FIRST && ev.type <= SDL_EVENT_WINDOW_LAST) return ev.window.windowID == g_sub.id;
    if (ev.type == SDL_EVENT_MOUSE_MOTION) return ev.motion.windowID == g_sub.id;
    if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) return ev.button.windowID == g_sub.id;
    if (ev.type == SDL_EVENT_MOUSE_WHEEL) return ev.wheel.windowID == g_sub.id;
    return false;
}

// Dear ImGui, started the first time the menu, the pause or a popup needs it.
void ensure_ui() {
    if (g_video.ui_started) return;
    const float dpi = SDL_GetWindowDisplayScale(g_video.window);
    ui::init(g_video.window, g_video.renderer, dpi > 0 ? dpi : 1);
    g_video.ui_started = true;
}

// Tears down background workers, SDL audio, input, UI, GPU passes, textures, renderers and
// windows in reverse dependency order.
void shutdown_sdl() {
    flush_overlay_save();
    shutdown_runtime_workers();
    if (g_sound.stream) {
        SDL_DestroyAudioStream(g_sound.stream);
        g_sound.stream = nullptr;
        g_sound.device_resumed = false;
        g_sound.tail_played = true;
        g_sound.silenced = true;
    }
    rumble_stop();
    for (SDL_Gamepad* pad : g_in.gamepads) SDL_CloseGamepad(pad);
    g_in.gamepads.clear();
    close_second_window();
    if (g_video.ui_started) {
        ui::shutdown();
        g_video.ui_started = false;
    }
    SDL_GPUDevice* device = g_video.renderer ? SDL_GetGPURendererDevice(g_video.renderer) : nullptr;
    destroy_shader_pass(device, g_video.smaa_edge);
    destroy_shader_pass(device, g_video.smaa_weight);
    for (ShaderPass& p : g_video.smaa_mix) destroy_shader_pass(device, p);
    if (device) {
        if (g_video.sampler_linear) {
            SDL_ReleaseGPUSampler(device, g_video.sampler_linear);
            g_video.sampler_linear = nullptr;
        }
        if (g_video.sampler_point) {
            SDL_ReleaseGPUSampler(device, g_video.sampler_point);
            g_video.sampler_point = nullptr;
        }
    }
    auto drop_tex = [](SDL_Texture*& t) {
        if (t) {
            SDL_DestroyTexture(t);
            t = nullptr;
        }
    };
    for (int i = 0; i < 2; i++) {
        if (g_video.screen_on_card[i]) g_video.screen[i] = nullptr;
        drop_tex(g_video.screen[i]);
    }
    native3d::stop();
    for (SDL_Texture*& t : g_video.integer_up) drop_tex(t);
    drop_tex(g_video.lcd_mask);
    drop_tex(g_video.smaa_area_tex);
    drop_tex(g_video.smaa_search_tex);
    for (SDL_Texture*& t : g_video.smaa_edges) drop_tex(t);
    for (SDL_Texture*& t : g_video.smaa_weights) drop_tex(t);
    drop_tex(g_video.small_fading);
    drop_tex(g_video.page_edges);
    drop_tex(g_video.map_sides);
    g_video.page_edges_h = 0;
    for (SDL_Texture*& t : g_video.post) drop_tex(t);
    if (g_video.renderer) {
        window_text::forget();
        SDL_DestroyRenderer(g_video.renderer);
        g_video.renderer = nullptr;
    }
    if (g_video.window) {
        SDL_DestroyWindow(g_video.window);
        g_video.window = nullptr;
    }
    SDL_Quit();
}

// How much of the latest short message shows (a quick save, a screenshot...): 0 to 1, it comes and goes in a blink.
float toast_shown() {
    if (g_video.toast.empty()) return 0;
    const uint64_t now = SDL_GetTicksNS();
    if (now >= g_video.toast_end) {
        g_video.toast.clear();
        return 0;
    }
    constexpr uint64_t kFadeNs = 150'000'000;
    return float(std::min({now - g_video.toast_since, g_video.toast_end - now, kFadeNs})) / float(kFadeNs);
}

// Inside a frame of the interface.
void draw_toast() {
    if (const float shown = toast_shown(); shown > 0) ui::short_message(g_video.toast.c_str(), shown, g_video.phone);
}

// The corner says how far the test of the 3D resolutions is, in place of the FPS.
std::string benchmark_progress() {
    if (!g_app.benchmark.running()) return {};
    char text[32];
    std::snprintf(text, sizeof text, "  \xC3\x97%d  %d%%", g_app.benchmark.current_scale(), int(std::lround(g_app.benchmark.progress() * 100.0)));
    return L("Performance benchmark") + std::string(text);
}

// IE1 Online Mode lifecycle helpers and corner HUD badge + chat/server notice toast.
// Strictly dormant (single-branch no-op) in Solo mode.
int ghost_test_mode();
void remote_players_swap_hook();
void online_refused_game(const std::string& code);  // below

void start_online_if_enabled() {
    g_fair_play.reset();
    // Asked to play online with a game the online world has not (IE1 Japan): said, never played alone instead.
    const char *server = std::getenv("NTR_ONLINE_SERVER"), *ticket = std::getenv("NTR_ONLINE_TICKET");
    online::Cartridge cart{};
    if (server && *server && ticket && *ticket && !online::is_online_cartridge(game_version().game_code, cart)) {
        online_refused_game("wrong_game");
    }
    online::OnlineSessionOptions options;
    options.bridge_options.game_data = game_digest_ready;
    const bool online = g_online.start_from_env(game_version().game_code, std::move(options));
    // Remote players are drawn into the game's 3D frame (docs/online/IE1-REMOTE-PLAYERS.md); in
    // Solo mode no hook is installed.
    if (online || ghost_test_mode()) gpu3d_set_swap_hook(remote_players_swap_hook);
    else field_figures_start();
    if (!online) return;
    NTR_LOG("[online] fair play: fast forward, rewind, savestates, auto A and restart are off\n");
    g_in.ff_latched = g_in.turbo_latched = false;
    if (g_video.window) SDL_SetWindowTitle(g_video.window, window_title().c_str());
}

// The developer inputs of read_test_environment give what fair play takes away (more speed, a
// script that plays): only a test server keeps them. What only looks (captures, logs, NTR_PEEK) stays.
void online_drop_dev_inputs() {
    if (g_online.dev_tools()) {
        NTR_LOG("[online] test server: developer inputs stay on\n");
        return;
    }
    const bool any = !g_auto.spans.empty() || g_auto.bot_out || g_auto.stall_ms || !g_app.throttle || g_app.benchmark.running();
    g_auto.spans.clear();
    for (FILE** f : {&g_auto.bot_in, &g_auto.bot_out}) {
        if (*f) std::fclose(*f);
        *f = nullptr;
    }
    g_auto.bot_buttons = 0;
    g_auto.bot_touch = false;
    g_auto.stall_ms = 0;
    g_app.throttle = true;
    if (any) {
        stop_benchmark();
        restart_pacing();
        NTR_LOG("[online] fair play: scripted inputs, NTR_FAST, NTR_STALL and the benchmark are off\n");
    }
}

// Which of the player's mods are not in this session: said once, when the world can be seen.
void online_tell_left_out_mods() {
    const std::vector<std::string>& mods = mods_left_out_online();
    if (mods.empty()) return;
    char text[320];
    std::snprintf(text, sizeof text, L("Mods off online: %s. Everyone plays the same game."), first_names(mods).c_str());
    g_online.add_system_chat_line(text, online::steady_clock_ms());
}

void setup_alert(SDL_MessageBoxFlags flags, const std::string& text);  // below, with the first run

// The server refused this game itself, not the player: a clear message, and nothing is played.
void online_refused_game(const std::string& code) {
    const bool modified = code == "game_data_modified", other = code == "wrong_game";
    NTR_LOG("[online] start: %s: the game stops, nothing is written\n",
            modified ? "the game's data is not the original one" : other ? "this cartridge is not played online" : "this version is too old");
    g_autosave.on = false;
    g_online.stop();
    if (!g_app.headless) {
        std::string text =
            modified ? std::string(L("The game's data is not the one of the original cartridge, so the game did not start online.")) + "\n\n" +
                           L("The game package was changed or is damaged. Delete it, then prepare the game again from your cartridge. "
                             "Your online progress is safe.")
            : other ? std::string(L("This cartridge cannot be played online yet. Your own game is untouched: start it in Solo."))
                    : std::string(L("This version of the game is too old to play online. Update it in the launcher."));
        // Some systems' boxes do not wrap their text: a new line at the first space past 60 bytes.
        for (size_t i = 0, line = 0; i < text.size(); i++) {
            if (text[i] == '\n' || (text[i] == ' ' && i - line > 60)) text[i] = '\n', line = i;
        }
        setup_alert(SDL_MESSAGEBOX_ERROR, text);
    }
    session_end(modified ? "game data refused online" : other ? "cartridge not played online" : "game too old for the server");
    log_close();
    shutdown_runtime_workers();
    if (!g_app.headless) shutdown_sdl();
    std::exit(3);
}

void tick_online() {
    if (!g_online.is_active()) return;
    online::Arm9RamView ram;
    const auto& main_ram = memory().main_ram;
    ram.main_ram = main_ram.data();
    ram.main_ram_size = main_ram.size();
    const online::Ie1OverworldAddresses& addrs = g_online.addresses();
    ram.active_main_overlay = addrs.presence_overlay_area ? overlay_at(addrs.presence_overlay_area) : -1;
    ram.active_movie_overlay = addrs.movie_overlay_area ? overlay_at(addrs.movie_overlay_area) : -1;
    g_online.tick(ram, online::steady_clock_ms());
    const std::string refused = g_online.final_error();
    if (refused == "game_data_modified" || refused == "game_update_required") online_refused_game(refused);
    static bool dropped = false, told = false;
    if (!dropped && g_online.is_welcomed()) {
        dropped = true;
        online_drop_dev_inputs();
    }
    if (!told && g_online.is_welcomed() && !card_over_game()) {
        told = true;
        online_tell_left_out_mods();
    }
}

// The online start, once a frame (docs/online/IE1-ONLINE-BOOT.md): the game's application state,
// the loading card and, in the world, the overworld state that START is filtered with.
void tick_online_boot() {
    if (!g_boot.on) return;
    online::Arm9RamView ram;
    const auto& main_ram = memory().main_ram;
    ram.main_ram = main_ram.data();
    ram.main_ram_size = main_ram.size();
    online::read_ie1_app_state(ram, g_boot.addrs, g_boot.app);
    g_boot.start.tick(g_boot.app, online_start_fade(0), online_start_fade(1));
    online_start_name_tick();
    g_boot.overworld = online::Ie1OverworldSnapshot{};
    if (!g_boot.start.loading() && g_boot.app.current_mode == online::kIe1AppModeStory) {
        ram.active_main_overlay = g_boot.world.presence_overlay_area ? overlay_at(g_boot.world.presence_overlay_area) : -1;
        ram.active_movie_overlay = g_boot.world.movie_overlay_area ? overlay_at(g_boot.world.movie_overlay_area) : -1;
        online::read_ie1_overworld_from_ram(ram, g_boot.world, g_boot.overworld);
    }
    const online::OnlineStart::Phase phase = g_boot.start.phase();
    if (phase != g_boot.logged) {
        g_boot.logged = phase;
        NTR_LOG("[online] start: %s (frame %llu, %llu frames%s)\n", online::online_start_phase_name(phase),
                (unsigned long long)g_clock.frame, (unsigned long long)g_boot.start.frames(),
                g_boot.start.timed_out() ? ", the time limit" : "");
    }
}

// --- The station (station.h) ----------------------------------------------------------------

// Between two frames of the game's main loop, like the online automatic save: the game's own save routine.
void ride_guest_hook(Cpu& c) {
    if (g_ride.phase == Ride::Phase::Travelling && g_ride.start_now) {
        g_ride.start_now = false;
        station_travel(c);
        return;
    }
    if (g_ride.phase != Ride::Phase::Saving) return;
    const uint32_t sp = c.r[13], mgr = g_ride.save.manager_addr;
    if (g_ride.start_now) {
        g_ride.start_now = false;
        c.r[0] = mgr;
        c.r[1] = rd8(g_ride.save.slot_addr);
        c.r[2] = 1;  // the card write runs on, as with the menu (polled below)
        call_address(c, g_ride.save.save_fn);
        g_ride.policy.on_started(int32_t(c.r[0]));
    }
    if (g_ride.policy.writing()) {
        c.r[0] = mgr;
        c.r[13] = sp;
        call_address(c, g_ride.save.poll_fn);
        g_ride.policy.on_polled(int32_t(c.r[0]));
    }
    c.r[13] = sp;
}

void start_ride() {
    online::Cartridge cart{};
    if (!station_on() && !station_arrives()) return;
    if (!online::is_online_cartridge(game_version().game_code, cart, true)) return;
    g_ride.boot = online::online_boot_addresses(cart);
    g_ride.world = online::online_overworld_addresses(cart);
    g_ride.save = online::ie1_save_addresses(cart);
    if (!station_arrives()) return;
    g_ride.phase = Ride::Phase::Arriving;
    g_ride.start.begin();
}

void ride_away();  // below, with relaunch()

// --- The offline tournament (tournament.h), behind NTR_TOURNAMENT=1 -----------------------

void solo_guest_hook(Cpu& c) {
    ride_guest_hook(c);
    tournament_guest_frame(c);
}

void start_tournament() {
    tournament_install();
    if (tournament_ready() || station_on() || station_arrives()) set_task_frame_hook(solo_guest_hook);
}

void tell_tournament() {
    TournamentScore s;
    const TournamentNews news = tournament_take_news(s);
    char text[160] = "";
    char score[48];
    std::snprintf(score, sizeof score, s.shootout ? "%d – %d (%d – %d)" : "%d – %d", s.mine, s.theirs, s.my_kicks, s.their_kicks);
    switch (news) {
    case TournamentNews::None: return;
    case TournamentNews::Round: std::snprintf(text, sizeof text, L("Tournament: match %d of %d"), s.round, tournament::kRounds); break;
    case TournamentNews::Won: std::snprintf(text, sizeof text, L("Won %s. The next team is stronger! Hold L + R to stop here."), score); break;
    case TournamentNews::Champion: std::snprintf(text, sizeof text, L("%s: you have won the tournament!"), score); break;
    case TournamentNews::Lost: std::snprintf(text, sizeof text, L("%s: the tournament ends here."), score); break;
    case TournamentNews::Stopped: std::snprintf(text, sizeof text, "%s", L("The tournament is over. Your game is as you left it.")); break;
    case TournamentNews::NotStarted: std::snprintf(text, sizeof text, "%s", L("The match could not start. Your game is as you left it.")); break;
    }
    NTR_LOG("[tournament] %s\n", text);
    toast(text, 5000000000ull);
}

void tick_tournament() {
    if (!tournament_ready()) return;
    static int held = 0;
    constexpr int kHeld = 60;
    constexpr uint16_t kBoth = uint16_t(bit(8) | bit(9));  // R, L
    held = ((g_in.buttons | g_auto.buttons | g_auto.bot_buttons) & 0x3FF) == kBoth ? held + 1 : 0;
    online::Cartridge cart{};
    if (!online::is_online_cartridge(game_version().game_code, cart, true)) return;
    static const online::Ie1BootAddresses boot = online::online_boot_addresses(cart);
    static const online::Ie1OverworldAddresses place = online::online_overworld_addresses(cart);
    static const uint32_t fade_at = online::online_start_addresses(cart).fade_addr;
    online::Arm9RamView ram;
    ram.main_ram = memory().main_ram.data();
    ram.main_ram_size = memory().main_ram.size();
    online::Ie1AppState app;
    online::read_ie1_app_state(ram, boot, app);
    TournamentWorld world;
    world.asked = held == kHeld;
    world.in_match = app.valid && app.current_mode == online::kIe1AppModeMatch && app.requested_mode == 0;
    if (!tournament_away() && g_ride.phase == Ride::Phase::None && app.valid && app.current_mode == online::kIe1AppModeStory) {
        online::Ie1OverworldSnapshot at;
        ram.active_main_overlay = place.presence_overlay_area ? overlay_at(place.presence_overlay_area) : -1;
        ram.active_movie_overlay = place.movie_overlay_area ? overlay_at(place.movie_overlay_area) : -1;
        online::read_ie1_overworld_from_ram(ram, place, at);
        online::Ie1AutoSaveInput in;
        in.story_mode = app.requested_mode == 0;
        in.in_overworld = at.in_overworld;
        in.busy = at.busy;
        in.has_coordinates = at.has_coordinates;
        in.map_id = at.map_id;
        const auto level = [](int screen) { return rd16(fade_at + 4 + uint32_t(screen) * 0x0C); };
        world.calm = online::Ie1AutoSave::safe(in) && fade_at != 0 && level(0) == 0 && level(1) == 0;
    }
    tournament_frame(world);
    tell_tournament();
}

// `jumped`: a quick save was loaded or the rewind went a step back.
void tick_ride(bool jumped) {
    if (!station_on() && !station_arrives()) return;
    if (jumped && g_ride.phase != Ride::Phase::None && g_ride.phase != Ride::Phase::Leaving) {
        // Another moment of the game is there: not the one to save, nor the arrival that was awaited.
        const bool left = g_ride.phase >= Ride::Phase::Choosing;
        station_take_go();
        g_ride.phase = Ride::Phase::None;
        g_ride.start_now = false;
        g_ride.policy = {};
        NTR_LOG("[station] another moment was loaded: the train stays here (frame %llu)\n", (unsigned long long)g_clock.frame);
        if (left) toast(L("The train could not leave. Your game goes on here."), 5000000000ull);
        return;
    }
    online::Arm9RamView ram;
    ram.main_ram = memory().main_ram.data();
    ram.main_ram_size = memory().main_ram.size();
    using Phase = Ride::Phase;
    bool go = station_take_go() && g_ride.phase == Phase::None;
    if (go) {
        g_ride.guest = 0;
        g_ride.travellers = station_guest_choices();
        if (!g_ride.travellers.empty()) {  // the card asks first who comes along
            g_ride.travellers.push_back({0, L("Nobody")});
            g_ride.chosen = 0, g_ride.clicked = -1, g_ride.held = 0xFFFF;
            g_ride.phase = Phase::Choosing;
            go = false;
        }
    }
    if (g_ride.phase == Phase::Choosing) {
        const uint16_t held = g_in.buttons | g_auto.buttons;
        const uint16_t pressed = uint16_t(held & ~g_ride.held);
        const int count = int(g_ride.travellers.size());
        g_ride.held = held;
        if (pressed & bit(6)) g_ride.chosen = (g_ride.chosen + count - 1) % count;
        if (pressed & bit(7)) g_ride.chosen = (g_ride.chosen + 1) % count;
        if (pressed & bit(1)) g_ride.chosen = count - 1;  // B: nobody, still to be confirmed
        if (g_ride.clicked >= 0) g_ride.chosen = std::min(g_ride.clicked, count - 1);
        go = g_ride.clicked >= 0 || (pressed & (bit(0) | bit(3)));
        g_ride.clicked = -1;
        if (!go) return;
        g_ride.guest = g_ride.travellers[size_t(g_ride.chosen)].uid;
    }
    if (go) {
        NTR_LOG("[station] the train to %s: the game saves first (frame %llu)\n", station_other().stem.c_str(), (unsigned long long)g_clock.frame);
        g_ride.phase = Phase::Saving;
        g_ride.since = g_clock.frame;
        g_ride.saves_before = card_saves_complete();
        g_ride.written = false;
        g_ride.policy.start(~uint64_t(0) / 2);
        g_ride.policy.request(online::Ie1AutoSave::Reason::Quit);
    }
    if (g_ride.phase == Phase::None || g_ride.phase == Phase::Leaving) return;
    online::Ie1AppState app;
    online::read_ie1_app_state(ram, g_ride.boot, app);
    if (g_ride.phase == Phase::Arriving) {
        g_ride.start.tick(app, online_start_fade(0), online_start_fade(1));
        if (g_ride.start.loading() && station_arrives()) return;
        g_ride.phase = station_arrives() && station_walks() ? Phase::InWorld : Phase::None;
        g_ride.since = g_clock.frame;
        NTR_LOG("[station] in the world (frame %llu)\n", (unsigned long long)g_clock.frame);
        return;
    }
    online::Ie1OverworldSnapshot world;
    ram.active_main_overlay = g_ride.world.presence_overlay_area ? overlay_at(g_ride.world.presence_overlay_area) : -1;
    ram.active_movie_overlay = g_ride.world.movie_overlay_area ? overlay_at(g_ride.world.movie_overlay_area) : -1;
    online::read_ie1_overworld_from_ram(ram, g_ride.world, world);
    online::Ie1AutoSaveInput in;
    in.story_mode = app.valid && app.current_mode == online::kIe1AppModeStory && app.requested_mode == 0;
    in.in_overworld = world.in_overworld;
    in.busy = world.busy;
    in.has_coordinates = world.has_coordinates;
    in.map_id = world.map_id;
    if (g_ride.phase == Phase::InWorld || g_ride.phase == Phase::Travelling) {
        const bool calm = online::Ie1AutoSave::safe(in);
        // The map has its new name before it is drawn: the screens are lit again for a moment first.
        const bool lit = calm && world.map_code == station::kSquare && online_start_fade(0) == 0 && online_start_fade(1) == 0;
        g_ride.lit = lit ? g_ride.lit + 1 : 0;
        g_ride.moved |= g_ride.phase == Phase::Travelling && !lit;  // a save made on the square starts there
        const bool there = g_ride.moved && g_ride.lit >= Ride::kLitFrames;
        const uint64_t waited = g_clock.frame - g_ride.since;
        if (g_ride.phase == Phase::InWorld && calm) {
            g_ride.phase = Phase::Travelling;
            g_ride.since = g_clock.frame;
            g_ride.start_now = true;
        } else if ((g_ride.phase == Phase::Travelling && there) || waited > (g_ride.phase == Phase::InWorld ? Ride::kSceneWait : Ride::kPatience)) {
            // A scene of the story that starts with the save goes first: the card opens on it, and the train is over.
            NTR_LOG("[station] %s (frame %llu)\n", there ? "at the station" : "the game goes on where it was saved", (unsigned long long)g_clock.frame);
            g_ride.phase = Phase::None;
        }
        return;
    }
    in.write_pending = rd32(g_ride.save.manager_addr + online::kIe1SaveMgrBufferOffset) != 0;
    g_ride.start_now = g_ride.policy.tick(in);
    const online::Ie1AutoSave::Outcome outcome = g_ride.policy.take_outcome();
    g_ride.written |= outcome == online::Ie1AutoSave::Outcome::Saved;
    const bool saved = g_ride.written && card_saves_complete() != g_ride.saves_before;  // and it is in the file
    if (saved) {
        g_ride.phase = Ride::Phase::Leaving;
        if (station_guest_on()) station_guest_send(g_ride.guest);
        station_guest_home();
        ride_away();  // comes back when the other game could not be started
    }
    const bool refused = outcome == online::Ie1AutoSave::Outcome::Refused || outcome == online::Ie1AutoSave::Outcome::TimedOut;
    if (!saved && !refused && (g_clock.frame - g_ride.since < Ride::kPatience || g_ride.policy.writing())) return;
    g_ride.phase = Ride::Phase::None;
    g_ride.start_now = false;
    g_ride.policy = {};
    NTR_LOG("[station] the train stays here (frame %llu)\n", (unsigned long long)g_clock.frame);
    toast(L("The train could not leave. Your game goes on here."), 5000000000ull);
}

// --- The automatic online save (docs/online/IE1-ONLINE-SAVE.md) ---------------------------

// Between two frames of the game's main loop (Task_RunAll hook, task.cpp): the game's own save
// routine when the policy asked for it, then the state of its card write once a frame.
void autosave_guest_hook(Cpu& c) {
    if (!g_autosave.on) return;
    const uint32_t sp = c.r[13];
    const uint32_t mgr = g_autosave.addrs.manager_addr;
    if (g_autosave.start_now) {
        g_autosave.start_now = false;
        if (rd32(mgr + online::kIe1SaveMgrBufferOffset) != 0) {
            g_autosave.started_result = 1;  // the game's own save is writing: not now
        } else {
            c.r[0] = mgr;
            c.r[1] = rd8(g_autosave.addrs.slot_addr);
            c.r[2] = 1;  // the card write runs on, as with the menu (polled below)
            c.r[13] = sp;
            call_address(c, g_autosave.addrs.save_fn);  // IE1 or IE2 SaveManager::Save
            g_autosave.started_result = int32_t(c.r[0]);
            if (g_autosave.started_result == 0 && online_session_on()) online_session_full_started();
        }
        g_autosave.policy.on_started(g_autosave.started_result);
    }
    if (g_autosave.policy.writing()) {
        c.r[0] = mgr;
        c.r[13] = sp;
        call_address(c, g_autosave.addrs.poll_fn);
        g_autosave.policy.on_polled(int32_t(c.r[0]));
    }
    c.r[13] = sp;
}

void start_online_autosave(online::Cartridge cart) {
    // The game's save routine is called by address: IE1 Europe and IE2 France (Feu = Glace) are
    // mapped (docs/online/IE1-ONLINE-SAVE.md, IE2-HOOKS.md). A cartridge without the table keeps
    // the game's own save (each one still goes to the server).
    const online::Ie1SaveAddresses addrs = online::ie1_save_addresses(cart);
    if (!addrs.mapped()) {
        NTR_LOG("[online] autosave: off on this cartridge, the game's own save still goes to the server\n");
        return;
    }
    const char* env = std::getenv("NTR_ONLINE_AUTOSAVE_SECS");
    const uint64_t secs = online::ie1_autosave_interval_secs(env);
    g_autosave.on = true;
    g_autosave.addrs = addrs;
    g_autosave.policy.start(secs * 60);
    g_autosave.interval_secs = secs;
    g_autosave.game_writes_seen = card_saves_complete();
    set_task_frame_hook(autosave_guest_hook);
    NTR_LOG("[online] autosave: every %llu s on the free overworld, on quit and when the connection drops\n",
            (unsigned long long)secs);
}

// The game saved by itself (one of our automatic saves): the online save signal says so and the
// chat stays quiet (online_save_tick).
bool autosave_claims_write() {
    if (!g_autosave.on) return false;
    if (g_autosave.policy.writing()) {  // the file is written before the game's write task ends
        g_autosave.claimed_early = true;
        return true;
    }
    const bool ours = g_autosave.claim_write;
    g_autosave.claim_write = false;
    return ours;
}

// Quit asked online: the game saves first when it can (the overworld calm right now), the window
// closes once the save is written or after kIe1AutoSaveQuitWaitFrames. Not calm (a dialogue, a
// match, a menu): it closes at once, the last save stands. Asked again: closes at once, unless a
// card write runs (it ends first).
//
// With the server holding the game, the calm world leaves with a full state; anywhere else, with
// the last changes and the exact moment. The window closes when the server has it, or a little later.
void quit_online_session(const char* reason) {
    if (versus_away()) {  // the world is the one saved before the match
        quit(reason);  // and the match is given up
    }
    if (!g_autosave.quit_reason.empty() || !online_session_playing()) quit(reason);  // asked again, or nothing played yet
    g_autosave.quit_reason = reason;
    const bool calm = g_autosave.policy.safe_frames() > 0;
    g_autosave.quit_deadline = online::steady_clock_ms() + (calm ? 5000 : 3000);  // real time here
    g_autosave.quit_full = calm;
    if (calm) g_autosave.policy.request(online::Ie1AutoSave::Reason::Quit);
    else online_session_moment();
    NTR_LOG("[online] session: closing, %s (frame %llu)\n", calm ? "a full state first" : "the exact moment is kept",
            (unsigned long long)g_clock.frame);
}

void quit_after_online_save(const char* reason) {
    if (!g_autosave.on) quit(reason);
    if (online_session_on()) return quit_online_session(reason);
    if (!g_autosave.quit_reason.empty()) {
        if (g_autosave.policy.writing()) return;
        quit(reason);
    }
    if (g_autosave.policy.safe_frames() == 0 && !g_autosave.policy.writing()) quit(reason);
    g_autosave.quit_reason = reason;
    g_autosave.quit_deadline = g_clock.frame + online::kIe1AutoSaveQuitWaitFrames;
    g_autosave.policy.request(online::Ie1AutoSave::Reason::Quit);
    NTR_LOG("[online] autosave: saving before quitting (frame %llu)\n", (unsigned long long)g_clock.frame);
}

void draw_dimmed_frame();  // below, with the pause

// A match over the server while nothing comes from the other console: this one stops too, or the
// game's own time-out (10 s) would end the match before the server's (a player may come back).
void wait_for_other_console() {
    if (!versus_online_waits()) return;
    NTR_LOG("[versus] the other console is silent: the match waits (frame %llu)\n", (unsigned long long)g_clock.frame);
    if (!g_app.headless) audio_pause();
    while (versus_online_waits()) {
        if (diag_termination_requested()) quit("terminated by signal");
        diag_frame(g_clock.frame);  // waiting is not hung
        if (g_app.headless) {
            SDL_DelayPrecise(16666667);
        } else {
            handle_events();
            draw_dimmed_frame();
            ui::begin_overlay_frame(g_video.renderer);
            ui::online_loading(L("The match waits"), L("The connection with the other player is lost for now."),
                               double(SDL_GetTicksNS()) / 1e9);
            ui::end_overlay_frame(g_video.renderer);
            present(g_video.renderer);
            idle_wait();
        }
        tick_online();
        versus_online_frame(g_online);
    }
    if (!g_app.headless) {
        forget_quick_presses();
        refresh_input();
        if (!g_app.background) audio_resume();
        restart_pacing();
    }
    if (versus_in_match()) NTR_LOG("[versus] the match goes on\n");
}

// A match between players (versus.h, docs/online/VERSUS.md), once a frame.
void tick_versus() {
    if (!g_boot.on) return;
    // Tests, without a server: NTR_VERSUS=host or join, with the wireless link of NTR_WM_LINK
    // (with one: versus_online.cpp).
    static const char* test = std::getenv("NTR_VERSUS");
    if (test && online::local_versus_test_requested(test) && !g_online.is_active() && !versus_on() && g_autosave.policy.safe_frames() > 0) {
        versus_request(std::string_view(test) == "host" ? VersusRole::Host : VersusRole::Join);
        test = nullptr;
    }
    VersusWorld world;
    world.calm = g_autosave.policy.safe_frames() > 0 && !g_autosave.policy.writing();
    world.saved_game = versus_on() && !versus_away() && !g_autosave.policy.writing() && !g_boot.start.loading() && g_boot.app.valid &&
                       g_boot.app.requested_mode == 0 && online_save_readable(card_save_data());
    world.saves = g_autosave.policy.saves();
    versus_frame(world,
                 [] { g_autosave.policy.request(online::Ie1AutoSave::Reason::Interval); });
    if (g_online.is_active()) {
        // Only an explicit local test opts into quick matchmaking. The native team and calm
        // overworld are checked before a request can enter the real friendly queue.
        if (test && online::quick_match_test_requested(test)) {
            g_online.quick_match_test_tick(world.calm && !versus_on() && versus_team_complete(), online::steady_clock_ms());
        }
        versus_online_frame(g_online);
        online_duel_tick();
        wait_for_other_console();
    } else if (VersusResult result; versus_take_result(result)) {
        NTR_LOG("[versus] back in the world, %s, %d - %d (frame %llu)\n", result.played ? "played" : "not played",
                result.mine, result.theirs, (unsigned long long)g_clock.frame);
    }
}

// The online state protocol, once a frame (online_session.cpp).
void tick_online_session() {
    if (!g_online.is_active() || !g_boot.on) return;
    OnlineSessionFrame f;
    f.world = !versus_away() && !g_boot.start.loading() && g_boot.app.valid && g_boot.app.requested_mode == 0;
    f.calm = g_autosave.policy.safe_frames() > 0;
    f.in_match = g_boot.app.valid && g_boot.app.current_mode == online::kIe1AppModeMatch;
    f.versus = g_online.match_client().has_active_match();
    if (online_session_asks()) {
        g_boot.start.begin();  // the card waits for the answer
        // The game's own buttons answer: left and right choose, A takes it, B is « No ».
        const uint16_t held = g_in.buttons | g_auto.buttons;
        const uint16_t pressed = g_ask.shown ? uint16_t(held & ~g_ask.held) : uint16_t(0);
        g_ask.held = held;
        g_ask.shown = true;
        if (pressed & (bit(4) | bit(5))) g_ask.yes = !g_ask.yes;
        if (g_ask.clicked >= 0 || (pressed & (bit(0) | bit(1) | bit(3)))) {
            const bool yes = g_ask.clicked >= 0 ? g_ask.clicked == 1 : !(pressed & bit(1)) && g_ask.yes;
            g_ask = OnlineAsk{};
            online_session_answer(yes);
        }
    } else if (g_ask.shown) {
        g_ask = OnlineAsk{};
    }
    online_session_frame(g_online, f);
    using Notice = online::StateLink::Notice;
    const char* text = nullptr;
    switch (online_session_notice()) {
        case Notice::None: break;
        case Notice::ResumeRefused: text = L("The exact moment could not be used: you are back at your last save."); break;
        case Notice::PutBack: text = L("The server put your game back to its last save."); break;
        case Notice::SessionOver: text = L("You were away too long: you are back at your last save."); break;
    }
    if (text) g_online.add_system_chat_line(text, online::steady_clock_ms());
}

// Once a frame, after tick_online_boot (its game state and overworld snapshot).
void tick_online_autosave() {
    if (!g_autosave.on) return;
    if (g_online.is_active()) {
        const online::OnlineState st = g_online.state();
        // The connection left « connected » (lost, or already reconnecting within the frame).
        const bool lost = st == online::OnlineState::Disconnected || st == online::OnlineState::Connecting ||
                          st == online::OnlineState::Authenticating;
        if (lost && g_autosave.last_state == online::OnlineState::Connected && !online_session_on()) {
            g_autosave.policy.request(online::Ie1AutoSave::Reason::Disconnect);
            NTR_LOG("[online] autosave: connection lost, saving at the next calm moment\n");
        }
        g_autosave.last_state = st;
    }
    online::Ie1AutoSaveInput in;
    in.story_mode = !g_boot.start.loading() && g_boot.app.valid && g_boot.app.current_mode == online::kIe1AppModeStory &&
                    g_boot.app.requested_mode == 0;
    in.in_overworld = g_boot.overworld.in_overworld;
    in.busy = g_boot.overworld.busy;
    in.has_coordinates = g_boot.overworld.has_coordinates;
    in.map_id = g_boot.overworld.map_id;
    in.write_pending = rd32(g_autosave.addrs.manager_addr + online::kIe1SaveMgrBufferOffset) != 0;
    {
        online::Arm9RamView ram;
        ram.main_ram = memory().main_ram.data();
        ram.main_ram_size = memory().main_ram.size();
        g_autosave.save_screen = in.story_mode && online::ie1_save_screen_open(ram, g_boot.addrs.app_addr);
    }
    // A save that is not ours: the player saved in the game's menu.
    const uint64_t writes = card_saves_complete();
    if (writes != g_autosave.game_writes_seen) {
        g_autosave.game_writes_seen = writes;
        if (!g_autosave.claim_write && !g_autosave.policy.writing()) g_autosave.policy.on_game_saved();
    }
    if (!g_autosave.logged_place && online::Ie1AutoSave::safe(in)) {
        g_autosave.logged_place = true;  // where the save put the player (a reload proves the place)
        NTR_LOG("[online] autosave: in the world, %s at %.2f %.2f %.2f (frame %llu)\n", g_boot.overworld.map_code.c_str(),
                g_boot.overworld.x, g_boot.overworld.y, g_boot.overworld.z, (unsigned long long)g_clock.frame);
    }
    const bool session = online_session_on();
    if (session && !g_autosave.policy.urgent() && !g_autosave.policy.writing() && online_session_wants_full()) {
        g_autosave.policy.request(online::Ie1AutoSave::Reason::Interval);
    }
    const online::Ie1AutoSave::Reason reason = g_autosave.policy.reason();
    g_autosave.start_now = g_autosave.policy.tick(in);
    switch (g_autosave.policy.take_outcome()) {
        case online::Ie1AutoSave::Outcome::None: break;
        case online::Ie1AutoSave::Outcome::Saved: {
            g_autosave.claim_write = !g_autosave.claimed_early;
            g_autosave.claimed_early = false;
            if (session) {
                g_autosave.claim_write = false;
                g_autosave.quit_full = false;
                online_session_full_done(reason == online::Ie1AutoSave::Reason::Quit);
                break;  // the server has the game as it is played: nothing to tell
            }
            const uint64_t now = SDL_GetTicksNS();
            if (now >= g_autosave.shown_until_ns) g_autosave.shown_since_ns = now;
            g_autosave.shown_until_ns = now + 2500000000ull;
            NTR_LOG("[online] autosave: saved (%s, %s at %.2f %.2f %.2f, frame %llu, save %u of the session)\n",
                    online::ie1_autosave_reason_name(reason), g_boot.overworld.map_code.c_str(), g_boot.overworld.x,
                    g_boot.overworld.y, g_boot.overworld.z, (unsigned long long)g_clock.frame,
                    (unsigned)g_autosave.policy.saves());
            break;
        }
        case online::Ie1AutoSave::Outcome::Refused:
            online_session_full_dropped();
            NTR_LOG("[online] autosave: the game declined (code %d), next try in 30 s\n", int(g_autosave.started_result));
            break;
        case online::Ie1AutoSave::Outcome::TimedOut:
            online_session_full_dropped();
            NTR_LOG("[online] autosave: the card write took too long, next try in 30 s\n");
            break;
    }
    if (session && !g_autosave.quit_reason.empty()) {
        if ((!g_autosave.quit_full && online_session_settled()) || online::steady_clock_ms() >= g_autosave.quit_deadline) {
            const std::string why = g_autosave.quit_reason;
            quit(why.c_str());
        }
        return;
    }
    if (!g_autosave.quit_reason.empty() && (!g_autosave.policy.urgent() || g_clock.frame >= g_autosave.quit_deadline)) {
        if (g_autosave.policy.writing()) return;  // never in the middle of a card write
        const std::string why = g_autosave.quit_reason;
        quit(why.c_str());
    }
}

// The ASCII status pill of the first online tests: only in diagnostic mode now (the player
// sees the translated badge of draw_imgui_overlays, with the chat line under it).
void draw_online_hud() {
    if (!g_online.is_active()) return;
    if (!host_verbose_logs()) return;
    const online::OnlineHudState hud = g_online.hud_state(online::steady_clock_ms());
    if (!hud.visible || hud.status_line.empty()) return;

    SDL_Renderer* r = g_video.renderer;
    int lw = 0, lh = 0;
    logical_size(lw, lh);
    const float zoom = std::max(1.0f, std::floor(lh / 320.0f));
    const float view_w = float(lw) / zoom;
    const bool align_left = g_video.wide && g_video.column_right;

    SDL_SetRenderScale(r, zoom, zoom);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    auto draw_pill = [&](float y, const std::string& text, uint8_t br, uint8_t bg, uint8_t bb,
                         uint8_t tr, uint8_t tg, uint8_t tb) {
        const float w = 8.0f * float(text.size()) + 8.0f;
        const float x = align_left ? 4.0f : std::max(4.0f, view_w - w - 4.0f);
        const SDL_FRect box = {x, y, w, 16.0f};
        SDL_SetRenderDrawColor(r, br, bg, bb, 210);
        SDL_RenderFillRect(r, &box);
        SDL_SetRenderDrawColor(r, tr, tg, tb, 255);
        SDL_RenderDebugText(r, box.x + 4.0f, y + 4.0f, text.c_str());
    };

    switch (hud.state) {
        case online::OnlineState::Connected:
            draw_pill(4.0f, hud.status_line, 12, 42, 34, 220, 255, 240);
            break;
        case online::OnlineState::Queued:
            draw_pill(4.0f, hud.status_line, 54, 38, 12, 255, 224, 102);
            break;
        case online::OnlineState::Connecting:
        case online::OnlineState::Authenticating:
            draw_pill(4.0f, hud.status_line, 14, 28, 56, 190, 225, 255);
            break;
        case online::OnlineState::Disconnected:
        case online::OnlineState::Dormant:
            draw_pill(4.0f, hud.status_line, 48, 20, 24, 255, 200, 200);
            break;
    }

    SDL_SetRenderScale(r, 1, 1);
}

// Remote players on the overworld (docs/online/IE1-REMOTE-PLAYERS.md): every remote player of the
// local map is projected with the game's own camera (NNS_G3dGlb, as NNS_G3dWorldPosToScrPos)
// and drawn over the 3D screen as a marker with a name tag. NTR_ONLINE_GHOST_TEST=1 adds a fake
// player walking in a circle around the local one, also without a server (development only).
// 0: off, 1: one ghost walking around the local player, 2 ("npc"): a ghost on every non-party NPC.
int ghost_test_mode() {
    static const int mode = [] {
        const char* v = std::getenv("NTR_ONLINE_GHOST_TEST");
        if (!v || !v[0] || v[0] == '0') return 0;
        return std::string_view(v) == "npc" ? 2 : 1;
    }();
    return mode;
}

void fill_ellipse(SDL_Renderer* r, float cx, float cy, float rx, float ry, SDL_FColor col) {
    constexpr int kSeg = 20;
    SDL_Vertex v[kSeg + 1];
    int idx[kSeg * 3];
    v[0] = {{cx, cy}, col, {0, 0}};
    for (int i = 0; i < kSeg; i++) {
        const float a = 6.2831853f * float(i) / kSeg;
        v[i + 1] = {{cx + rx * std::cos(a), cy + ry * std::sin(a)}, col, {0, 0}};
        idx[i * 3] = 0;
        idx[i * 3 + 1] = 1 + i;
        idx[i * 3 + 2] = 1 + (i + 1) % kSeg;
    }
    SDL_RenderGeometry(r, nullptr, v, kSeg + 1, idx, kSeg * 3);
}

struct RemoteMarkers {
    int which = -1;  // the 3D screen (0 top, 1 bottom), -1: nothing to draw this frame
    int margin = 0;
    std::vector<online::Ie1RemoteMarker> markers;
    std::vector<uint8_t> hidden;  // per marker: behind the scenery (its name tag is not drawn)
    // What the last frame showed, in the renderer's logical pixels: the name tags to draw with the
    // interface's font, and where a click opens the player's card.
    struct Tag {
        std::string id, name;
        float x = 0, head_y = 0, unit = 1;
        SDL_FRect body{};
    };
    std::vector<Tag> tags;
} g_remote;

bool online_blocked(const std::string& character_id);  // below, with the online interface

// The remote players of the local map this frame, when the local player is on the overworld and
// not in a match. During an event or a dialogue `local.busy` is set: they are then drawn faintly,
// without a name. False otherwise: nobody is drawn.
bool gather_remote_players(online::Arm9RamView& ram, const online::Ie1OverworldAddresses*& addrs_out,
                           online::Ie1OverworldSnapshot& local, std::vector<online::RemotePlayerState>& players) {
    players.clear();
    const int test = ghost_test_mode();
    if (!g_online.is_active() && !test) return false;
    online::Cartridge cart{};
    if (!online::is_online_cartridge(game_version().game_code, cart)) return false;
    static const online::Ie1OverworldAddresses test_addrs = online::online_overworld_addresses(cart);
    const online::Ie1OverworldAddresses& addrs = g_online.is_active() ? g_online.addresses() : test_addrs;
    addrs_out = &addrs;
    const auto& main_ram = memory().main_ram;
    ram.main_ram = main_ram.data();
    ram.main_ram_size = main_ram.size();
    ram.active_main_overlay = addrs.presence_overlay_area ? overlay_at(addrs.presence_overlay_area) : -1;
    ram.active_movie_overlay = addrs.movie_overlay_area ? overlay_at(addrs.movie_overlay_area) : -1;
    if (!online::read_ie1_overworld_from_ram(ram, addrs, local) || !local.in_overworld) return false;
    if (g_online.is_active()) {
        for (const online::RemotePlayerState& st : g_online.tracker().players()) {
            if (online_blocked(st.character_id)) continue;
            // Same map, same game (IE1 and IE2 map IDs come from the same kind of map names).
            if (st.map_id == local.map_id && online::online_game_of(st.cartridge) == online::online_game_of(cart)) {
                players.push_back(st);
            }
        }
    }
    if (test == 1 && local.has_coordinates) {
        players.push_back(online::ie1_ghost_test_player(local, online::steady_clock_ms()));
        // NTR_ONLINE_GHOST_LOOK=<character ID of the game>: the ghost's look (as the server's `look`).
        static const uint16_t look = [] {
            const char* v = std::getenv("NTR_ONLINE_GHOST_LOOK");
            return uint16_t(v ? std::strtoul(v, nullptr, 10) : 0);
        }();
        players.back().sprite_id = look;
        // NTR_ONLINE_GHOST_AVATAR=<avatar> (format_ie1_avatar): the ghost's avatar;
        // NTR_ONLINE_GHOST_AVATAR2: a second ghost on the other side of the circle.
        static const std::array<online::Ie1Avatar, 2> avatars = [] {
            std::array<online::Ie1Avatar, 2> a{};
            if (const char* v = std::getenv("NTR_ONLINE_GHOST_AVATAR")) online::parse_ie1_avatar(v, a[0]);
            if (const char* v = std::getenv("NTR_ONLINE_GHOST_AVATAR2")) online::parse_ie1_avatar(v, a[1]);
            return a;
        }();
        players.back().avatar = avatars[0];
        if (avatars[1].present()) {
            players.push_back(online::ie1_ghost_test_player(local, online::steady_clock_ms() + 4000));
            players.back().character_id = "ghost-test-2";
            players.back().name = "Ghost 2";
            players.back().avatar = avatars[1];
        }
    }
    if (test == 2) online::ie1_ghost_test_npcs(ram, addrs, local, players);
    return true;
}

// Remote players drawn as the game's own sprite (docs/online/IE1-REMOTE-PLAYERS.md, section 4):
// at every SWAP_BUFFERS the leader's billboard (sprite layers and shadow) is found in the 3D list
// and copied, moved in clip space, to each remote player's position, so the depth buffer hides
// them behind the scenery and they sort with the game's sprites. The leader's frames are learned
// as they show (texture VRAM holds only the frame drawn), so each remote player gets its own
// facing and walk cycle. Nothing is written to the game's memory.
struct RemoteSprites {
    online::Ie1SpriteFrameCache cache;
    uint32_t leader_handle = 0;
    uint32_t map_id = 0;
    uint64_t tick = 0;
    // The leader's billboard of the previous swap: its picture is in VRAM at this swap.
    bool have_prev = false;
    uint8_t prev_facing = 0, prev_anim = 0;
    std::vector<online::Ie1SpriteLayer> prev_layers;
    std::vector<online::Ie1SpritePoly> prev_polys;
    uint64_t drawn_frame = 0;  // g_clock.frame of the last swap that drew remote players as sprites
    std::vector<online::Ie1FramePolygon> polys;  // scratch
} g_rsprite;

// Online looks (docs/online/IE1-REMOTE-PLAYERS.md, section 7): a remote player's own character,
// drawn from the sprite files of the local cartridge (heads, bodies, palettes), read once on the
// first player with a look. A look that cannot be read is drawn as the leader's billboard.
struct RemoteLooks {
    bool tried = false, ready = false;
    std::vector<uint8_t> unitbase, wearset;
    online::Ie1SpritePack heads, head_palettes, bodies, body_palettes;
    std::map<uint16_t, std::unique_ptr<online::Ie1CharacterSprite>> sprites;  // null: unavailable
    std::vector<uint8_t> scratch;

    bool open_files() {
        if (tried) return ready;
        tried = true;
        // IE1 and IE2 build a field character the same way (the same files, records and keys:
        // docs/online/IE2-HOOKS.md, section 6); a look is a character ID of the player's own game
        // (the server keeps one list per game) and an avatar the same parts.
        online::Cartridge cart{};
        if (!online::is_online_cartridge(game_version().game_code, cart, true)) {
            NTR_LOG("[online] player looks: this cartridge has no look table, every player looks like the leader\n");
            return false;
        }
        const RomImage& rom = rom_image();
        if (!rom.is_open()) return false;
        // The cartridge's own files (game_files.h): online, mods are off.
        auto read = [&](std::string_view suffix, std::vector<uint8_t>& out) {
            for (const NitroFile& f : game_files()) {
                if (f.path.size() >= suffix.size() && f.end > f.start &&
                    f.path.compare(f.path.size() - suffix.size(), suffix.size(), suffix) == 0) {
                    out = game_file_original(f);
                    return true;
                }
            }
            return false;
        };
        std::vector<uint8_t> pkh, pkb;
        auto pack = [&](const char* name, online::Ie1SpritePack& p, bool palettes) {
            const std::string base = std::string("data_iz/spr/char/") + name;
            return read(base + ".pkh", pkh) && read(base + ".pkb", pkb) && p.parse(pkh, std::move(pkb), palettes);
        };
        // unitbase.dat is in the language folder of logic/ (fr/, en/...).
        ready = read("/unitbase.dat", unitbase) && read("data_iz/logic/wearset.dat", wearset) &&
                pack("pch", heads, false) && pack("pph", head_palettes, true) && pack("pcb", bodies, false) &&
                pack("ppb", body_palettes, true);
        NTR_LOG("[online] player looks: %s\n", ready ? "sprite files read" : "sprite files unavailable, every player looks like the leader");
        return ready;
    }

    std::map<uint64_t, std::unique_ptr<online::Ie1CharacterSprite>> avatars;  // by Ie1Avatar::hash()

    // An avatar's sprite (its parts and colours), null when a part is not on this cartridge.
    const online::Ie1CharacterSprite* get_avatar(const online::Ie1Avatar& a) {
        if (!a.present() || !open_files()) return nullptr;
        const uint64_t key = a.hash();
        auto it = avatars.find(key);
        if (it == avatars.end()) {
            if (avatars.size() >= 256) avatars.clear();  // a bounded cache: players come and go
            auto sp = std::make_unique<online::Ie1CharacterSprite>();
            if (!sp->load_avatar_from(wearset, heads, head_palettes, bodies, body_palettes, a)) {
                NTR_LOG("[online] avatar %s unavailable on this cartridge: drawn with its look\n",
                        online::format_ie1_avatar(a).c_str());
                sp.reset();
            }
            it = avatars.emplace(key, std::move(sp)).first;
        }
        return it->second.get();
    }

    // What a player is drawn with: the avatar, else the look, else null (the leader's frames).
    const online::Ie1CharacterSprite* get_for(const online::Ie1Avatar& a, uint16_t look, uint64_t& key) {
        if (const online::Ie1CharacterSprite* sp = get_avatar(a)) {
            key = a.hash() << 16;
            return sp;
        }
        key = uint64_t(look) << 32;
        return get(look);
    }

    const online::Ie1CharacterSprite* get(uint16_t look) {
        if (look == 0 || !open_files()) return nullptr;
        auto it = sprites.find(look);
        if (it == sprites.end()) {
            auto sp = std::make_unique<online::Ie1CharacterSprite>();
            if (!sp->load_from(unitbase, wearset, heads, head_palettes, bodies, body_palettes, look)) {
                NTR_LOG("[online] look %u unavailable on this cartridge: drawn as the leader\n", unsigned(look));
                sp.reset();
            }
            it = sprites.emplace(look, std::move(sp)).first;
        }
        return it->second.get();
    }
} g_looks;

void retexture_local_leader(const online::Ie1OverworldSnapshot& local, const std::vector<size_t>& group,
                            const std::vector<online::Ie1SpriteLayer>& layers,
                            const std::vector<online::Ie1SpritePoly>& spolys, const std::vector<uint8_t>& mirrored_now);

void remote_players_swap_hook() {
    RemoteSprites& rs = g_rsprite;
    online::Arm9RamView ram;
    const online::Ie1OverworldAddresses* addrs = nullptr;
    online::Ie1OverworldSnapshot local;
    static std::vector<online::RemotePlayerState> players;
    if (!gather_remote_players(ram, addrs, local, players)) {
        rs.cache.interrupt();
        rs.have_prev = false;
        return;
    }
    uint32_t leader_entity = 0, handle = 0;
    if (online::resolve_ie1_player_entity(ram, *addrs, leader_entity)) {
        online::ram_read_u32(ram, leader_entity + online::kIe1EntityHandleOffset, handle);
    }
    if (handle != rs.leader_handle) {  // another leader: another sprite sheet
        rs.cache.clear();
        rs.leader_handle = handle;
        rs.have_prev = false;
    }
    if (local.map_id != rs.map_id) {
        rs.cache.interrupt();
        rs.map_id = local.map_id;
        rs.have_prev = false;
    }
    online::Ie1ScreenPoint foot;
    if (!online::project_ie1_world_point(ram, addrs->g3d_glb_addr, local.x, local.y, local.z, foot)) return;
    const size_t n = gpu3d_pending_polygons();
    rs.polys.resize(n);
    Gpu3dPolygonView pv;
    for (size_t i = 0; i < n; i++) {
        online::Ie1FramePolygon& fp = rs.polys[i];
        fp = {};
        if (!gpu3d_pending_polygon(i, pv) || pv.count < 3) continue;
        fp.min_x = fp.min_y = 1e9f;
        fp.max_x = fp.max_y = -1e9f;
        for (int k = 0; k < pv.count; k++) {
            fp.min_x = std::min(fp.min_x, pv.x[k] - float(pv.margin));
            fp.max_x = std::max(fp.max_x, pv.x[k] - float(pv.margin));
            fp.min_y = std::min(fp.min_y, pv.y[k]);
            fp.max_y = std::max(fp.max_y, pv.y[k]);
            fp.mean_w += pv.w[k] / float(pv.count);
        }
        fp.teximage = pv.teximage;
        fp.palette = pv.palette;
        fp.attr = pv.attr;
    }
    const std::vector<size_t> group = online::select_ie1_leader_billboard(rs.polys, foot);
    if (group.empty()) {
        rs.cache.interrupt();
        rs.have_prev = false;
        return;
    }
    // The billboard as drawn this swap: its layers and texture coordinates.
    std::vector<online::Ie1SpriteLayer> layers;
    std::vector<online::Ie1SpritePoly> spolys;
    std::vector<uint8_t> mirrored_now;
    for (size_t idx : group) {
        gpu3d_pending_polygon(idx, pv);
        size_t layer = 0;
        while (layer < layers.size() && !(layers[layer].teximage == pv.teximage && layers[layer].palette == pv.palette)) layer++;
        if (layer == layers.size()) layers.push_back({pv.teximage, pv.palette, 0});
        online::Ie1SpritePoly sp;
        sp.layer = uint8_t(layer);
        sp.count = uint8_t(pv.count);
        for (int k = 0; k < pv.count; k++) sp.u[k] = pv.u[k], sp.v[k] = pv.v[k];
        spolys.push_back(sp);
        // Drawn mirrored (u decreasing to the right): the leader faces west, east, ... A look's
        // pictures are drawn already turned, so they need the coordinates the right way round.
        float mx = 0, mu = 0, cov = 0;
        for (int k = 0; k < pv.count; k++) mx += pv.x[k] / pv.count, mu += pv.u[k] / pv.count;
        for (int k = 0; k < pv.count; k++) cov += (pv.x[k] - mx) * (pv.u[k] - mu);
        mirrored_now.push_back(cov < 0);
    }
    // Texture VRAM holds the picture of the previous swap's list (uploaded at the VBlank after it).
    if (rs.have_prev && rs.prev_layers.size() == layers.size()) {
        online::Ie1SpriteFrame frame;
        frame.layers = rs.prev_layers;
        frame.polys = rs.prev_polys;
        frame.id = 1469598103934665603ull;
        bool ok = true;
        for (online::Ie1SpriteLayer& l : frame.layers) {
            uint64_t hash = 0;
            l.host_tex = gpu3d_host_texture_capture(l.teximage, l.palette, &hash);
            ok = ok && l.host_tex != 0;
            frame.id = (frame.id ^ hash) * 1099511628211ull;
        }
        // East and west share their pictures, drawn mirrored: the orientation is part of the frame.
        for (const online::Ie1SpritePoly& sp : frame.polys) {
            frame.id = (frame.id ^ uint64_t(sp.u[0] < sp.u[sp.count > 2 ? 2 : 0])) * 1099511628211ull;
        }
        if (ok) rs.cache.observe(rs.prev_facing, rs.prev_anim, frame);
    }
    rs.prev_layers = layers;
    rs.prev_polys = spolys;
    rs.prev_facing = local.dir;
    rs.prev_anim = local.anim;
    rs.have_prev = true;
    rs.tick++;
    // Last, once the remote players were copied from the leader's polygons as the game drew them.
    struct SelfAvatar {
        const online::Ie1OverworldSnapshot& local;
        const std::vector<size_t>& group;
        const std::vector<online::Ie1SpriteLayer>& layers;
        const std::vector<online::Ie1SpritePoly>& spolys;
        const std::vector<uint8_t>& mirrored;
        ~SelfAvatar() { retexture_local_leader(local, group, layers, spolys, mirrored); }
    } self_avatar{local, group, layers, spolys, mirrored_now};
    if (players.empty()) return;
    double leader_clip[4];
    if (!online::ie1_world_to_clip(ram, addrs->g3d_glb_addr, local.x, local.y, local.z, leader_clip)) return;
    bool drawn = false;
    // During a dialogue or an event the others stay, faintly, so the scene reads first.
    const int alpha = local.busy ? 14 : 31;
    for (const online::RemotePlayerState& st : players) {
        double clip[4];
        if (!online::ie1_world_to_clip(ram, addrs->g3d_glb_addr, st.render_x, st.render_y, st.render_z, clip) || clip[3] < 0.5) continue;
        int32_t delta[4];
        for (int k = 0; k < 4; k++) delta[k] = int32_t(std::lround((clip[k] - leader_clip[k]) * 4096.0));
        // Each player walks on its own beat.
        uint64_t phase = 0;
        for (char c : st.character_id) phase = phase * 31 + uint8_t(c);
        // The player's own look: one picture (body and head) on the first layer's polygons (the
        // sprite and its shadow), nothing on the others.
        uint64_t look_key = 0;
        if (const online::Ie1CharacterSprite* look = g_looks.get_for(st.avatar, st.sprite_id, look_key);
            look && !layers.empty() && online::Ie1CharacterSprite::kSize == 32) {
            const int anim = online::ie1_sprite_anim_index(st.facing, st.anim);
            const uint64_t t60 = (g_clock.frame + phase % 97) * (st.anim == 2 ? 3 : 2) / 2;
            const int fid = look->frame_id(anim, t60);
            const uint64_t key = look_key ^ uint64_t(uint32_t(fid));
            const uint32_t teximage = layers[0].teximage;
            uint16_t tex = gpu3d_host_texture_add(teximage, nullptr, 0, key);  // already made?
            if (!tex && fid >= 0 && look->render(anim, t60, g_looks.scratch)) {
                tex = gpu3d_host_texture_add(teximage, g_looks.scratch.data(), g_looks.scratch.size() / 4, key);
            }
            static const std::vector<uint8_t> clear(32 * 32 * 4, 0);
            const uint16_t blank = gpu3d_host_texture_add(teximage, clear.data(), clear.size() / 4, 0xB1A4Cull);
            if (tex && blank) {
                for (size_t i = 0; i < group.size(); i++) {
                    const online::Ie1SpritePoly& sp = spolys[i];
                    float u[10], v[10], umin = 1e9f, umax = -1e9f;
                    for (int k = 0; k < sp.count; k++) umin = std::min(umin, sp.u[k]), umax = std::max(umax, sp.u[k]);
                    for (int k = 0; k < sp.count; k++) {
                        u[k] = mirrored_now[i] ? umin + umax - sp.u[k] : sp.u[k];
                        v[k] = sp.v[k];
                    }
                    drawn |= gpu3d_clone_pending_polygon(group[i], delta, u, v, sp.count, sp.layer == 0 ? tex : blank,
                                                         layers[sp.layer].teximage, alpha);
                }
                continue;
            }
        }
        bool mirrored = false;
        const online::Ie1SpriteFrame* frame = rs.cache.frame_at(st.facing, st.anim, rs.tick + phase % 64, mirrored);
        if (frame && frame->polys.size() != group.size()) frame = nullptr;
        for (size_t i = 0; i < group.size(); i++) {
            if (!frame) {
                drawn |= gpu3d_clone_pending_polygon(group[i], delta, nullptr, nullptr, 0, 0, 0, alpha);
                continue;
            }
            const online::Ie1SpritePoly& sp = frame->polys[i];
            const online::Ie1SpriteLayer& layer = frame->layers[sp.layer];
            float u[10], v[10];
            float umin = 1e9f, umax = -1e9f;
            for (int k = 0; k < sp.count; k++) umin = std::min(umin, sp.u[k]), umax = std::max(umax, sp.u[k]);
            for (int k = 0; k < sp.count; k++) {
                u[k] = mirrored ? umin + umax - sp.u[k] : sp.u[k];
                v[k] = sp.v[k];
            }
            drawn |= gpu3d_clone_pending_polygon(group[i], delta, u, v, sp.count, layer.host_tex, layer.teximage, alpha);
        }
    }
    if (drawn) rs.drawn_frame = g_clock.frame;
}

// The local player's own avatar online (docs/online/IE1-AVATAR.md): the leader's billboard
// (sprite and shadow) is drawn with the avatar's picture instead of the game's, so the player
// sees themself as the others see them. Only the 3D list changes, never the game's memory.
void retexture_local_leader(const online::Ie1OverworldSnapshot& local, const std::vector<size_t>& group,
                            const std::vector<online::Ie1SpriteLayer>& layers,
                            const std::vector<online::Ie1SpritePoly>& spolys, const std::vector<uint8_t>& mirrored_now) {
    // NTR_ONLINE_SELF_AVATAR=<avatar>: the same with the test flags, without a server.
    static const online::Ie1Avatar test_self = [] {
        online::Ie1Avatar a;
        if (const char* v = std::getenv("NTR_ONLINE_SELF_AVATAR")) online::parse_ie1_avatar(v, a);
        return a;
    }();
    const online::Ie1Avatar& self = g_online.is_active() ? g_online.local_avatar() : test_self;
    // The look the others see too; the leader of the story is drawn as the game does.
    const uint16_t look = g_online.is_active() && g_online.local_look() != online::kDefaultLook ? g_online.local_look() : 0;
    if ((!self.present() && look == 0) || layers.empty()) return;
    uint64_t look_key = 0;
    const online::Ie1CharacterSprite* sp = g_looks.get_for(self, look, look_key);
    if (!sp) return;
    const int anim = online::ie1_sprite_anim_index(local.dir, local.anim);
    const uint64_t t60 = g_clock.frame * (local.anim == 2 ? 3 : 2) / 2;
    const int fid = sp->frame_id(anim, t60);
    if (fid < 0) return;
    const uint64_t key = look_key ^ uint64_t(uint32_t(fid));
    const uint32_t teximage = layers[0].teximage;
    uint16_t tex = gpu3d_host_texture_add(teximage, nullptr, 0, key);
    if (!tex && sp->render(anim, t60, g_looks.scratch)) {
        tex = gpu3d_host_texture_add(teximage, g_looks.scratch.data(), g_looks.scratch.size() / 4, key);
    }
    static const std::vector<uint8_t> clear(32 * 32 * 4, 0);
    const uint16_t blank = gpu3d_host_texture_add(teximage, clear.data(), clear.size() / 4, 0xB1A4Cull);
    if (!tex || !blank) return;
    for (size_t i = 0; i < group.size() && i < spolys.size(); i++) {
        const online::Ie1SpritePoly& p = spolys[i];
        float u[10], v[10], umin = 1e9f, umax = -1e9f;
        for (int k = 0; k < p.count; k++) umin = std::min(umin, p.u[k]), umax = std::max(umax, p.u[k]);
        for (int k = 0; k < p.count; k++) {
            u[k] = mirrored_now[i] ? umin + umax - p.u[k] : p.u[k];
            v[k] = p.v[k];
        }
        gpu3d_retexture_pending_polygon(group[i], u, v, p.count, p.layer == 0 ? tex : blank);
    }
}

// Once per presented frame, before draw_layout: projects the remote players of the local map
// (for their name tags, and the fallback marker when their sprite could not be drawn).
void prepare_remote_players() {
    g_remote.which = -1;
    g_remote.tags.clear();
    online::Arm9RamView ram;
    const online::Ie1OverworldAddresses* addrs = nullptr;
    online::Ie1OverworldSnapshot local;
    static std::vector<online::RemotePlayerState> players;
    if (!gather_remote_players(ram, addrs, local, players) || players.empty() || local.busy) return;

    // The 3D engine is engine A: on the top screen when POWCNT1 bit 15 is set.
    const int which = (load32(memory().io.data() + 0x304) & 0x8000) ? 0 : 1;
    const int margin = g_video.margin[which];
    if (online::layout_ie1_remote_markers(ram, addrs->g3d_glb_addr, players, margin, g_remote.markers) == 0) return;
    g_remote.which = which;
    g_remote.margin = margin;
    // A name tag shows only while some of its player is in sight: points of the sprite (chest and
    // head) are tested against the depth of the last 3D frame. The game's billboards face the
    // screen, so the whole sprite has the depth of the feet; something nearer by more than a small
    // margin (a wall, a pole) hides it.
    g_remote.hidden.assign(g_remote.markers.size(), 0);
    for (size_t i = 0; i < g_remote.markers.size(); i++) {
        const online::Ie1RemoteMarker& m = g_remote.markers[i];
        double c[4];
        if (!online::ie1_world_to_clip(ram, addrs->g3d_glb_addr, m.world_x, m.world_y, m.world_z, c, 0.3f)) continue;
        const int32_t clip_near[4] = {int32_t(std::lround(c[0] * 4096)), int32_t(std::lround(c[1] * 4096)),
                                      int32_t(std::lround(c[2] * 4096)), int32_t(std::lround(c[3] * 4096))};
        int hidden_points = 0, tested = 0;
        for (const float t : {0.45f, 0.8f}) {  // from the feet towards the head
            const float y = m.foot_y + (m.head_y - m.foot_y) * t;
            const int r = gpu3d_depth_hidden(m.foot_x + float(gpu3d_margin()), y, clip_near);
            if (r < 0) continue;
            tested++;
            hidden_points += r;
        }
        g_remote.hidden[i] = tested > 0 && hidden_points == tested;
    }
}

// Draws the markers over one placed copy of the 3D screen (called by draw_layout right after the
// screen, so a picture-in-picture screen drawn later covers them).
void draw_remote_players_in(int which, const SDL_FRect& rect) {
    if (which != g_remote.which || g_remote.markers.empty()) return;
    SDL_Renderer* rr = g_video.renderer;
    const int margin = g_remote.margin;
    const float t = float(SDL_GetTicks() % 100000) / 1000.0f;
    {
        if (rect.w <= 0.0f || rect.h <= 0.0f) return;
        const float width = float(kScreenWidth + 2 * margin);
        const float kx = rect.w / width, ky = rect.h / kScreenHeight;
        auto X = [&](float dsx) { return rect.x + (dsx + float(margin)) * kx; };
        auto Y = [&](float dsy) { return rect.y + dsy * ky; };
        const SDL_Rect clip = {int(std::floor(rect.x)), int(std::floor(rect.y)), int(std::ceil(rect.w)),
                               int(std::ceil(rect.h))};
        SDL_SetRenderClipRect(rr, &clip);
        SDL_SetRenderDrawBlendMode(rr, SDL_BLENDMODE_BLEND);
        // The players are drawn by the game's 3D frame (remote_players_swap_hook); this marker is
        // only the fallback for a frame where the leader's sprite was not found.
        const bool as_sprites = g_clock.frame - g_rsprite.drawn_frame <= 4;
        for (size_t mi = 0; mi < g_remote.markers.size(); mi++) {
            const online::Ie1RemoteMarker& m = g_remote.markers[mi];
            const float fx = X(m.foot_x), fy = Y(m.foot_y);
            const float h = std::max(6.0f, Y(m.foot_y) - Y(m.head_y));  // window pixels, feet to head
            const bool behind = mi < g_remote.hidden.size() && g_remote.hidden[mi];
            if (!behind && fx >= rect.x && fx <= rect.x + rect.w && fy >= rect.y && Y(m.head_y) <= rect.y + rect.h) {
                const SDL_FRect body = {fx - h * 0.4f, Y(m.head_y) - h * 0.35f, h * 0.8f, h * 1.4f};
                g_remote.tags.push_back({m.character_id, m.name, fx, Y(m.head_y) - 2.0f * ky, ky, body});
            }
            if (as_sprites) continue;
            const float bob = m.anim ? std::fabs(std::sin(t * (m.anim == 2 ? 16.0f : 11.0f))) * h * 0.05f : 0.0f;
            // Shadow, then a translucent figure: body and head.
            fill_ellipse(rr, fx, fy, h * 0.26f, h * 0.09f, SDL_FColor{0, 0, 0, 0.35f});
            const SDL_FColor body{0.36f, 0.80f, 1.0f, 0.80f}, rim{0.06f, 0.24f, 0.46f, 0.90f};
            const float top = fy - h * 0.66f - bob;   // shoulders
            const float bw = h * 0.34f;
            const float hr = h * 0.17f;               // head radius
            const float head_cy = top - hr * 1.05f;
            // Body: a capsule from the shoulders to just above the feet (rim, then fill).
            for (int pass = 0; pass < 2; pass++) {
                const float e = pass == 0 ? 1.0f : 0.0f;
                const SDL_FColor c = pass == 0 ? rim : body;
                const float hw = bw / 2 + e;
                const SDL_FRect mid = {fx - hw, top + hw * 0.6f - e, hw * 2, (fy - h * 0.06f - bob) - (top + hw * 0.6f) + 2 * e};
                SDL_SetRenderDrawColorFloat(rr, c.r, c.g, c.b, c.a);
                SDL_RenderFillRect(rr, &mid);
                fill_ellipse(rr, fx, top + hw * 0.6f, hw, hw * 0.6f, c);
                fill_ellipse(rr, fx, head_cy, hr + e, hr + e, c);
            }
            // Facing: a small arrow on the ground.
            if (m.facing_dx != 0.0f || m.facing_dy != 0.0f) {
                const float ax = m.facing_dx * kx, ay = m.facing_dy * ky;
                const float n = std::sqrt(ax * ax + ay * ay);
                if (n > 1e-4f) {
                    const float ux = ax / n, uy = ay / n, len = h * 0.34f, wdt = h * 0.1f;
                    const SDL_FColor c{1.0f, 0.86f, 0.2f, 0.9f};
                    SDL_Vertex v[3] = {{{fx + ux * len, fy + uy * len * 0.5f}, c, {0, 0}},
                                       {{fx - uy * wdt + ux * len * 0.45f, fy + (ux * wdt + uy * len * 0.45f) * 0.5f}, c, {0, 0}},
                                       {{fx + uy * wdt + ux * len * 0.45f, fy + (-ux * wdt + uy * len * 0.45f) * 0.5f}, c, {0, 0}}};
                    SDL_RenderGeometry(rr, nullptr, v, 3, nullptr, 0);
                }
            }
        }
        SDL_SetRenderClipRect(rr, nullptr);
    }
}

// The badge's corner: top left. The game keeps its bag at the top right of the field and the
// achievements appear there. Right when the two small screens (hybrid) or the touch controls
// (phone) are on the left.
bool online_badge_left() { return !(g_video.wide && !g_video.column_right) && !g_video.phone; }

// The online badge's details and colour (ui::online_badge): channel, players nearby and ping
// once connected; the score in a match; the queue; or the connection's state.
std::string online_badge_detail(const online::OnlineHudState& hud, int& tone) {
    char text[160] = {};
    tone = 1;
    switch (hud.state) {
        case online::OnlineState::Connected:
            if (hud.silent) return L("The connection does not answer…");
            tone = 0;
            if (versus_on()) {  // the game has its own scoreboard
                std::snprintf(text, sizeof text, "%s", L("Match between players"));
            } else if (hud.in_match) {
                std::snprintf(text, sizeof text, hud.match_spectating ? L("Watching a match %d – %d") : L("Match %d – %d"),
                              int(hud.match_score_home), int(hud.match_score_away));
            } else {
                std::snprintf(text, sizeof text, L("Channel %d · %d nearby"), int(hud.channel_id), int(hud.visible_players));
            }
            if (hud.rtt_ms >= 0) {
                char ping[48];
                std::snprintf(ping, sizeof ping, L("%d ms"), int(std::min<int64_t>(hud.rtt_ms, 99999)));
                return std::string(text) + " · " + ping;
            }
            return text;
        case online::OnlineState::Queued:
            if (hud.queue_len > 0) {
                std::snprintf(text, sizeof text, L("In the queue: %d of %d"), int(hud.queue_position), int(hud.queue_len));
                return text;
            }
            return L("In the queue");
        case online::OnlineState::Connecting:
        case online::OnlineState::Authenticating:
            return L("Connecting…");
        case online::OnlineState::Disconnected:
        case online::OnlineState::Dormant:
            tone = 2;
            return L("Connection lost");
    }
    return text;
}

// The card of a chat message the server refused, or of a mute (with the time left when the
// server told it), in the interface's language.
void draw_chat_notice(const online::OnlineHudState& hud) {
    const char* appeal = L("You can see this sanction and appeal it in the launcher, under Settings › Account.");
    const char* title = "";
    const char* icon_name = "info";
    std::string body;
    switch (hud.chat_moderation) {
        case online::ChatModeration::Blocked:
            title = L("Message not sent");
            body = L("The chat filter blocked it. After 5 blocked messages in 10 minutes, the chat is muted for a while.");
            break;
        case online::ChatModeration::LinkBlocked:
            title = L("Message not sent");
            body = L("Links and invitations to other apps are not allowed in the chat. After 5 blocked messages in 10 minutes, the chat is muted for a while.");
            break;
        case online::ChatModeration::Muted: {
            title = L("Chat muted");
            icon_name = "lock";
            char line[256];
            if (hud.mute_permanent) {
                std::snprintf(line, sizeof line, "%s", L("This mute has no end date: your messages are not sent."));
            } else if (hud.mute_remaining_secs > 0) {
                const long long minutes = (hud.mute_remaining_secs + 59) / 60;
                char left[64];
                if (minutes >= 2 * 24 * 60) {
                    std::snprintf(left, sizeof left, L("%d days"), int((minutes + 24 * 60 - 1) / (24 * 60)));
                } else if (minutes >= 60) {
                    std::snprintf(left, sizeof left, L("%d h %02d min"), int(minutes / 60), int(minutes % 60));
                } else {
                    std::snprintf(left, sizeof left, L("%d min"), int(minutes));
                }
                std::snprintf(line, sizeof line, L("You can write again in %s."), left);
            } else {
                std::snprintf(line, sizeof line, "%s", L("Your messages are not sent for now."));
            }
            body = std::string(line) + " " + appeal;
            break;
        }
        case online::ChatModeration::RateLimited:
            title = L("Slow down");
            body = L("Wait a few seconds before sending another message.");
            break;
        case online::ChatModeration::RestrictedUnder16:
            title = L("Chat unavailable");
            icon_name = "lock";
            body = L("Global and private chat are closed to players under 16. Party and club chat stay open.");
            break;
        case online::ChatModeration::None:
            return;
    }
    ui::chat_notice(title, body.c_str(), icon_name, hud.chat_moderation_shown);
}

// ===========================================================================================
// The online interface (IE1, the PokeMMO model, docs/online/IE1-HOOKS.md)
// ===========================================================================================
//
// Online the game never stops: there is no pause and no pause menu. The menu key opens the
// online menu, a window drawn over the running game (its settings, the players here, the
// friends, Quit); the chat key opens a line to write in at the bottom left, where the chat log
// fades; holding the players key shows who is here. While the menu or the chat line is open,
// the keyboard and the controllers go to it (the team stands still, the game goes on). The
// game's own save goes to the server through the launcher (online_save_tick). Solo: none of
// this runs (online_rules() is false).

ui::SettingsOptions menu_options();  // below, with the pause menu

struct OnlineUi {
    bool panel = false;                       // the online menu is open
    ui::OnlineTab tab = ui::OnlineTab::Players;
    bool chat = false;                        // the chat is open
    bool chat_focus = false;                  // its first frame: the keyboard goes to it
    uint64_t chat_opened_frame = 0;           // the key that opened it types nothing
    online::ChatKind chat_kind = online::ChatKind::Local;  // the chosen tab
    bool chat_kind_chosen = false;            // the player's default (NTR_ONLINE_CHAT_CHANNEL) applied
    std::array<uint64_t, 7> chat_seen{};      // per ChatKind: the last line read (its seq)
    std::string private_id, private_name;     // who a private message goes to
    bool players_by_pad = false;              // the players' button is held on a gamepad
    bool players_held = false;                // the players key is held
    uint64_t players_since_ms = 0;            // since when: a short press opens the list
    // Friends, blocks and reports, through the launcher.
    online::SocialLink social;
    bool social_ready = false;
    std::vector<std::string> blocked_now;     // blocked in this session, before the lists say so
    std::map<std::string, uint64_t> asks_shown;  // requests already shown at the top, since when
    std::string ask_id;                       // the request shown at the top now, "" for none
    bool ask_group = false;
    float ask_hit[8] = {};                    // its two buttons (ui::online_request_card)
    // A player's card.
    bool card = false;
    bool card_new = false;                    // its first frame, or another page
    enum class CardPage { Main, Block, Remove, Report, Duel, Result } card_page = CardPage::Main;
    std::string card_id, card_name;
    // A match challenge: the one received (still waiting), the one sent (since when), how the last
    // match went.
    online::PendingMatchChallenge duel;
    std::string duel_to_id, duel_to_name;
    uint64_t duel_to_ms = 0;
    std::string duel_card_challenge;          // exact invitation shown on the open card
    std::string duel_auto_id;                 // bound automatic replies during queue backpressure
    uint64_t duel_auto_ms = 0;
    bool duel_started = false;                // the match under way has been said
    VersusEnd duel_end;
    // What an action did, at the top centre.
    std::string toast;
    int toast_tone = 0;
    uint64_t toast_ms = 0;
    bool settings_dirty = false;              // a setting changed in the menu: applied after the frame
    bool opts_stale = true;                   // the menu's options are read again (it opened)
    bool quit = false;                        // Quit was chosen in the menu
    // The automatic online save (docs/online/IE1-ONLINE-SAVE.md).
    bool save_ready = false;
    std::string signal_path;                  // "" when the game has no save file
    uint64_t save_writes_seen = 0;
    uint64_t save_seq = 0;
    uint32_t map_id = 0;                      // the map last seen online (the exit signal comes after stop)
    bool saved_this_session = false;
    online::OnlineSaveStatus save_status;
    bool save_status_known = false;
    uint64_t save_status_read_ms = 0;
};
OnlineUi g_onl;

bool online_ui_captures() { return online_rules() && (g_onl.panel || g_onl.chat || g_onl.card); }

// Held, the players key shows who is here over the game; a short press opens the list.
bool pad_bound(int b) {
    return std::any_of(g_in.pad.begin(), g_in.pad.end(), [b](const PadBind& p) { return p.bind == b; });
}

void online_set_players_held(bool held) {
    if (held == g_onl.players_held) return;
    if (held) g_onl.players_by_pad = (g_in.from_pads & bit(kBindOnlinePlayers)) != 0;
    g_onl.players_held = held;
    const uint64_t now = online::steady_clock_ms();
    if (held) g_onl.players_since_ms = now;
    else if (now - g_onl.players_since_ms >= 250) return;
    // A gamepad has no button left for the chat: a short press opens it, held the button still
    // shows who is here (and the players' list is the first tab of the online menu).
    else if (g_onl.players_by_pad && !pad_bound(kBindOnlineChat)) online_open_chat();
    else online_open_panel(ui::OnlineTab::Players);
}
void forget_held_keys();  // below, with the pause
void settings_changed();  // below, with the settings

// The name of the first key (or controller input) bound to `b`, for the hints: the device used last first.
std::string bound_name(int b) {
    const bool pad_first = ui::last_input_is_gamepad();
    if (pad_first && b == kBindOnlineChat && !pad_bound(b)) b = kBindOnlinePlayers;  // a short press
    for (const bool pad : {pad_first, !pad_first}) {
        for (const KeyBind& k : g_in.keys) {
            if (!pad && k.bind == b) return ui::input_name(SDL_GetScancodeName(k.key), false);
        }
        for (const PadBind& p : g_in.pad) {
            if (!pad || p.bind != b) continue;
            const char* name = p.button != SDL_GAMEPAD_BUTTON_INVALID ? SDL_GetGamepadStringForButton(SDL_GamepadButton(p.button))
                                                                      : SDL_GetGamepadStringForAxis(SDL_GamepadAxis(p.axis));
            if (name) return ui::input_name(name, true);
        }
    }
    return "";
}

// The keyboard and the controllers go to the menu or the chat line from now on: what the game
// had held is released, so the team stops where it is.
void online_capture_begin() {
    g_in.down.clear();
    g_in.touching = false;
    g_in.touch_window = 0;
    g_in.held = g_in.from_keys = g_in.from_pads = 0;
    g_in.buttons = 0;
    forget_quick_presses();
    g_onl.players_held = false;
    ensure_ui();
    ui::release_inputs();
}

// ... and back to the game; ImGui forgets what it saw held (the releases go to the game).
void online_capture_end() {
    if (g_onl.panel || g_onl.chat || g_onl.card) return;
    ui::release_inputs();
    if (g_video.window) SDL_StopTextInput(g_video.window);
    forget_held_keys();
}

void online_open_panel(ui::OnlineTab tab) {
    if (!online_rules()) return;
    const bool was = online_ui_captures();
    if (g_onl.chat) {
        g_onl.chat = false;
        if (g_video.window) SDL_StopTextInput(g_video.window);
    }
    g_onl.panel = true;
    g_onl.tab = tab;
    g_onl.opts_stale = true;
    g_onl.social.refresh();  // the friends and requests of now
    if (!was) online_capture_begin();
    session_event("online menu opened");
}

void online_close_panel() {
    if (!g_onl.panel) return;
    g_onl.panel = false;
    online_capture_end();
    session_event("online menu closed");
}

// The chat's tabs for this player now: World and Private are closed under 16 (the server refuses
// them too), Group and Club show only to a member.
std::vector<online::ChatKind> online_chat_kinds() {
    using online::ChatKind;
    std::vector<ChatKind> kinds = {ChatKind::Local, ChatKind::Language};
    if (!g_online.chat_restricted_by_age()) {
        kinds.push_back(ChatKind::World);
        kinds.push_back(ChatKind::Private);
    }
    if (g_online.party().active()) kinds.push_back(ChatKind::Group);
    if (g_onl.social.state().club) kinds.push_back(ChatKind::Club);
    return kinds;
}

bool online_chat_has(online::ChatKind kind) {
    const auto kinds = online_chat_kinds();
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

// A line the player reads: the game's own ones, and everyone not blocked.
bool online_line_visible(const online::ChatLogLine& l) { return l.own || !online_blocked(l.from_character_id); }

int online_unread(online::ChatKind kind) {
    int n = 0;
    for (const online::ChatLogLine& l : g_online.chat_log()) {
        n += online::chat_kind_of(l) == kind && !l.own && l.seq > g_onl.chat_seen[size_t(kind)] && online_line_visible(l);
    }
    return n;
}

void online_mark_read(online::ChatKind kind) {
    for (const online::ChatLogLine& l : g_online.chat_log()) {
        if (online::chat_kind_of(l) == kind) g_onl.chat_seen[size_t(kind)] = std::max(g_onl.chat_seen[size_t(kind)], l.seq);
    }
}

void online_open_chat() {
    if (!online_rules() || g_onl.chat || g_onl.panel || g_onl.card) return;
    using online::ChatKind;
    if (!g_onl.chat_kind_chosen) {  // the first time: the channel chosen in the launcher
        g_onl.chat_kind_chosen = true;
        switch (g_online.player_prefs().chat_channel) {
            case online::OnlineChatDefault::Local: g_onl.chat_kind = ChatKind::Local; break;
            case online::OnlineChatDefault::Language: g_onl.chat_kind = ChatKind::Language; break;
            case online::OnlineChatDefault::Global: g_onl.chat_kind = ChatKind::World; break;
        }
    }
    // Messages meant for this player first.
    for (const ChatKind kind : {ChatKind::Private, ChatKind::Group, ChatKind::Club}) {
        if (online_chat_has(kind) && online_unread(kind) > 0) {
            g_onl.chat_kind = kind;
            break;
        }
    }
    if (!online_chat_has(g_onl.chat_kind)) g_onl.chat_kind = ChatKind::Local;
    g_onl.chat = true;
    g_onl.chat_focus = true;
    g_onl.chat_opened_frame = g_clock.frame;
    online_capture_begin();
    if (g_video.window) SDL_StartTextInput(g_video.window);
}

void online_close_chat() {
    if (!g_onl.chat) return;
    g_onl.chat = false;
    online_capture_end();
}

void online_toast(std::string text, int tone) {
    g_onl.toast = std::move(text);
    g_onl.toast_tone = tone;
    g_onl.toast_ms = online::steady_clock_ms();
}

std::string online_text1(const char* format, const std::string& value) { return online::fill_notice(format, {value}); }

// A player's card (its buttons: online_card_view). Over the menu or the chat, which stay as they
// were and come back when it closes.
void online_open_card(const std::string& character_id, const std::string& name) {
    if (!online_rules() || character_id.empty() || character_id == g_online.local_character_id()) return;
    const bool was = online_ui_captures();
    g_onl.card = g_onl.card_new = true;
    g_onl.card_page = OnlineUi::CardPage::Main;
    g_onl.card_id = character_id;
    g_onl.card_name = name.empty() ? std::string(L("Player")) : name;
    if (!was) online_capture_begin();
    ui::release_inputs();
}

void online_close_card() {
    if (!g_onl.card) return;
    g_onl.card = false;
    g_onl.chat_focus = g_onl.chat;
    ui::release_inputs();
    online_capture_end();
}

// Back: from a page of the card to its first one, then closed.
void online_card_back() {
    using Page = OnlineUi::CardPage;
    if (g_onl.card_page == Page::Main || g_onl.card_page == Page::Duel || g_onl.card_page == Page::Result) return online_close_card();
    g_onl.card_page = OnlineUi::CardPage::Main;
    g_onl.card_new = true;
}

bool online_blocked(const std::string& id) {
    if (id.empty()) return false;
    const auto& list = g_onl.social.state().blocked;
    return std::find(list.begin(), list.end(), id) != list.end() ||
           std::find(g_onl.blocked_now.begin(), g_onl.blocked_now.end(), id) != g_onl.blocked_now.end();
}

bool online_answer(const std::string& id, bool group, bool yes) {
    if (id.empty()) return false;
    if (id == g_onl.duel.challenge_id) {
        if (!g_online.respond_match_challenge(id, yes)) {
            online_toast(L("That did not work. Try again in a moment."), 2);
            return false;  // leave the same invitation, card and original deadline intact
        }
        g_onl.duel = {};
    } else if (group) {
        g_online.respond_party_invite(id, yes);
    } else {
        for (const online::SocialRequest& r : g_onl.social.state().incoming) {
            if (r.id != id) continue;
            g_onl.social.ask({yes ? online::SocialAction::Accept : online::SocialAction::Decline, id, {}, r.name, {}, {}, {}});
        }
    }
    if (g_onl.ask_id == id) g_onl.ask_id.clear();
    g_onl.asks_shown[id] = 0;  // never at the top again
    return true;
}

// --- A match between players (docs/online/VERSUS.md): challenge, answers, result -----------------

constexpr uint64_t kDuelMs = 30000;  // the time to answer, as on the server

// The server must carry the match, and both games be able to play it together.
bool online_can_duel(const std::string& id) {
    if (!g_online.player_match() || versus_on() || g_online.match_client().has_active_match() || online_blocked(id)) return false;
    const auto& players = g_online.tracker().players();
    return std::any_of(players.begin(), players.end(), [&](const online::RemotePlayerState& p) {
        return p.character_id == id && versus_supported(p.cartridge);
    });
}

bool online_cannot_meet(const std::string& id) {
    if (!g_online.player_match()) return false;
    const auto& players = g_online.tracker().players();
    return std::any_of(players.begin(), players.end(), [&](const online::RemotePlayerState& p) {
        return p.character_id == id && !versus_supported(p.cartridge);
    });
}

bool online_challenge(const std::string& id, const std::string& name) {
    // They have asked already: this is a yes.
    if (g_onl.duel.from_character_id == id) return online_answer(std::string(g_onl.duel.challenge_id), false, true);
    if (!versus_team_complete()) {
        online_toast(L("Your team needs eleven players to play a match"), 1);
        return false;
    }
    if (!g_online.challenge_player(id)) {
        online_toast(L("That did not work. Try again in a moment."), 2);
        return false;
    }
    g_onl.duel_to_id = id;
    g_onl.duel_to_name = name;
    g_onl.duel_to_ms = online::steady_clock_ms();
    online_toast(online_text1(L("Challenge sent to %s"), name), 0);
    return true;
}

// The request at the top, opened with the friends' key: its two buttons for the keyboard and the pad.
bool online_open_duel() {
    if (g_onl.duel.challenge_id.empty() || online_ui_captures()) return false;
    online_open_card(g_onl.duel.from_character_id, online::sanitize_chat_text(g_onl.duel.from_name, online::kMaxChatNameChars));
    if (g_onl.card) {
        g_onl.card_page = OnlineUi::CardPage::Duel;
        g_onl.duel_card_challenge = g_onl.duel.challenge_id;
    }
    return g_onl.card;
}

void online_duel_refused(const std::string& code) {
    const std::string name = std::exchange(g_onl.duel_to_name, {});
    g_onl.duel_to_id.clear();
    NTR_LOG("[versus] no match: %s\n", code.empty() ? "refused" : code.c_str());
    if (code.empty()) return online_toast(online_text1(L("%s refused your challenge"), name), 1);
    if (code == "left" || code == "player_offline" || code == "player_not_found") return online_toast(online_text1(L("%s is no longer online"), name), 1);
    if (code == "player_busy" || code == "already_in_match") return online_toast(online_text1(L("%s is not available right now"), name), 1);
    if (code == "other_version" || code == "wrong_game" || code == "pvp_unavailable") return online_toast(online_text1(L("%s cannot play this match with their game"), name), 1);
    if (code == "team_incomplete") return online_toast(online_text1(L("%s does not have eleven players yet"), name), 1);
    if (code == "no_answer") return online_toast(online_text1(L("%s did not answer"), name), 1);
    if (code == "blocked") return online_toast(L("You cannot contact this player"), 2);
    if (code == "rate_limited") return online_toast(L("Too many requests: wait a little, then try again."), 2);
    online_toast(L("That did not work. Try again in a moment."), 2);
}

void online_duel_end(VersusEnd end) {
    const VersusResult& r = end.result;
    if (r.shootout) NTR_LOG("[versus] shoot-out %d - %d\n", r.my_kicks, r.their_kicks);
    NTR_LOG("[versus] back in the world, %s, %d - %d (frame %llu)\n", r.played ? "played" : "not played", r.mine, r.theirs,
            (unsigned long long)g_clock.frame);
    end.opponent_name = online::sanitize_chat_text(end.opponent_name, online::kMaxChatNameChars);
    if (!r.played && r.gave_up) return online_toast(L("The match did not take place"), 1);
    g_onl.duel_end = std::move(end);
    if (g_app.headless) return;
    online_open_card(g_onl.duel_end.opponent_id, g_onl.duel_end.opponent_name);
    g_onl.card_page = OnlineUi::CardPage::Result;
}

void online_duel_tick() {
    using Page = OnlineUi::CardPage;
    const uint64_t now = online::steady_clock_ms();
    const auto asked = online_rules() ? g_online.pending_match_challenge() : std::nullopt;
    g_onl.duel = {};
    if (asked) {
        const std::string &id = asked->challenge_id, &from = asked->from_character_id;
        const uint64_t since = g_onl.asks_shown.try_emplace(id, now).first->second;
        // The deadline never restarts when a local enqueue fails. Ignore a duplicate of an answered request.
        if (since == 0 || now - since >= kDuelMs) {
            g_online.forget_match_challenge(id);
        } else {
            auto reply = [&](bool yes, std::optional<std::string> reason = std::nullopt) {
                // Automatic refusal or crossed challenges may retry, but never on every frame.
                if (g_onl.duel_auto_id == id && now - g_onl.duel_auto_ms < 500) return false;
                g_onl.duel_auto_id = id;
                g_onl.duel_auto_ms = now;
                if (!g_online.respond_match_challenge(id, yes, std::move(reason))) return false;
                g_onl.asks_shown[id] = 0;
                return true;
            };
            if (!g_online.player_match() || !versus_supported(asked->from_cartridge)) {
                reply(false, "other_version");
            } else if (!versus_team_complete()) {
                if (reply(false, "team_incomplete")) online_toast(L("Your team needs eleven players to play a match"), 1);
            } else if (online_blocked(from)) {
                reply(false);
            } else if (from == g_onl.duel_to_id) {  // each has challenged the other: one of the two says yes
                if (g_online.local_character_id() > from && !reply(true)) g_onl.duel = *asked;
            } else {
                g_onl.duel = *asked;
            }
        }
    } else {
        g_onl.duel_auto_id.clear();
    }
    if (g_onl.card && g_onl.card_page == Page::Duel &&
        (g_onl.duel.from_character_id != g_onl.card_id || g_onl.duel.challenge_id != g_onl.duel_card_challenge)) online_close_card();
    if (const auto refusal = g_online.take_challenge_refusal()) online_duel_refused(*refusal);
    if (!g_onl.duel_to_id.empty() && now - g_onl.duel_to_ms >= kDuelMs + 2000) online_duel_refused("no_answer");
    const auto& match = g_online.match_client();
    const bool playing = match.has_active_match() && match.is_participant();
    if (playing && !g_onl.duel_started) {
        const online::RealtimeMatchState st = match.state();
        const bool home = st.local_role == online::MatchLocalRole::Home;
        g_onl.duel_to_id.clear();
        online_close_card();
        online_close_panel();
        online_toast(online_text1(L("Match against %s: here we go!"), online::sanitize_chat_text(home ? st.away_name : st.home_name, online::kMaxChatNameChars)), 0);
    }
    g_onl.duel_started = playing;
    if (versus_waits_for_player() && g_onl.toast.empty()) online_toast(L("Your match starts as soon as you finish here."), 0);
    if (VersusEnd end; versus_online_take_end(end)) online_duel_end(std::move(end));
}

// A left click in the game's window: the request shown at the top, or a player on the map. True
// when it was for them; it is then not a touch.
bool online_world_click(const SDL_Event& ev) {
    if (!online_rules() || ev.button.button != SDL_BUTTON_LEFT || !g_video.window ||
        ev.button.windowID != SDL_GetWindowID(g_video.window)) {
        return false;
    }
    float x = 0, y = 0;
    SDL_RenderCoordinatesFromWindow(g_video.renderer, ev.button.x, ev.button.y, &x, &y);
    if (!g_onl.ask_id.empty()) {
        for (int i = 0; i < 2; i++) {
            const float* r = g_onl.ask_hit + i * 4;
            if (r[2] > 0 && inside(SDL_FRect{r[0], r[1], r[2], r[3]}, x, y)) {
                online_answer(std::string(g_onl.ask_id), g_onl.ask_group, i == 0);
                return true;
            }
        }
    }
    int iw, ih;
    logical_size(iw, ih);
    if (on_small_screen(float(iw), float(ih), x, y)) return false;
    for (size_t i = g_remote.tags.size(); i-- > 0;) {  // the nearest is drawn last
        const auto& t = g_remote.tags[i];
        if (!inside(t.body, x, y)) continue;
        online_open_card(std::string(t.id), std::string(t.name));
        return true;
    }
    return false;
}

// An input event while the online menu or the chat line is open: it goes to them, never to the
// game. Returns false for the events the game still handles (window, devices, quit...).
bool online_ui_event(const SDL_Event& ev) {
    switch (ev.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_TEXT_EDITING:
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
            break;
        default:
            return false;
    }
    // The key that opened the chat line would type its letter in it.
    if (ev.type == SDL_EVENT_TEXT_INPUT && g_onl.chat && g_clock.frame == g_onl.chat_opened_frame) return true;
    if (g_onl.card && ((ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && ev.key.scancode == SDL_SCANCODE_ESCAPE) ||
                       event_is(ev, kBindMenu) || is_back_button(ev))) {
        online_card_back();
        return true;
    }
    if (g_onl.card) {
        if (!is_second_window_ui_event(ev)) ui::process_event(ev);
        return true;
    }
    const bool bindable = ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                          ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION;
    if (g_onl.panel && ui::capturing() && bindable) {
        ui::capture_event(ev);  // the Controls page waits for a new binding
        return true;
    }
    if (g_onl.panel && (event_is(ev, kBindMenu) || is_back_button(ev))) {
        if (!ui::close_list()) online_close_panel();
        return true;
    }
    // The keys named at the foot of the window work in it too; the key of the tab shown closes it.
    if (g_onl.panel && ev.type == SDL_EVENT_KEY_DOWN && !SDL_TextInputActive(g_video.window)) {
        const bool players = event_is(ev, kBindOnlinePlayers), friends = event_is(ev, kBindOnlineFriends);
        if (players || friends) {
            const ui::OnlineTab tab = players ? ui::OnlineTab::Players : ui::OnlineTab::Friends;
            if (g_onl.tab == tab) online_close_panel();
            else online_open_panel(tab);
            return true;
        }
        if (event_is(ev, kBindOnlineChat)) {
            online_close_panel();
            online_open_chat();
            return true;
        }
    }
    if (g_onl.chat && ((ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_ESCAPE) ||
                       (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && event_is(ev, kBindMenu)) || is_back_button(ev))) {
        online_close_chat();
        return true;
    }
    if (!is_second_window_ui_event(ev)) ui::process_event(ev);
    return true;
}

const char* online_chat_language() {
    // The server knows the project's languages: the others talk with English.
    return language_code(language_is_community(language()) ? Language::English : language());
}

// The channel a message of this tab goes to.
online::ChatChannel online_chat_channel(online::ChatKind kind) {
    using online::ChatKind;
    switch (kind) {
        case ChatKind::Language: return online::ChatChannelLanguage{online_chat_language()};
        case ChatKind::World: return online::ChatChannelGlobal{};
        case ChatKind::Private: return online::ChatChannelPrivate{g_onl.private_id};
        case ChatKind::Group: return online::ChatChannelParty{g_online.party().party_id};
        case ChatKind::Club: return online::ChatChannelClub{g_onl.social.state().club ? g_onl.social.state().club->id : ""};
        default: return online::ChatChannelLocal{g_online.map_id()};
    }
}

std::string online_chat_name(online::ChatKind kind) {
    using online::ChatKind;
    switch (kind) {
        case ChatKind::Language: return language_name(language_is_community(language()) ? Language::English : language());
        case ChatKind::World: return L("World");
        case ChatKind::Private: return L("Private");
        case ChatKind::Group: return L("Group");
        case ChatKind::Club: return L("Club");
        default: return L("Local");
    }
}

// "Close by", "Further away"... for a player at `d` (the game's world units) from the leader.
const char* online_distance_text(float d) {
    if (d < 4) return L("Right here");
    if (d < 12) return L("Close by");
    return L("Further away");
}

// "just now", "2 min ago", "1 h ago".
std::string online_ago(int64_t ms) {
    if (ms < 60000) return L("just now");
    char text[64];
    if (ms < 3600000) std::snprintf(text, sizeof text, L("%d min ago"), int(ms / 60000));
    else std::snprintf(text, sizeof text, L("%d h ago"), int(ms / 3600000));
    return text;
}

int64_t unix_now_ms() {
    return int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count());
}

// The friends: the launcher's list (offline ones too) with the presence the server announces.
std::vector<online::FriendPresence> online_friend_list() {
    std::vector<online::FriendPresence> live = g_online.friends();
    if (!g_onl.social.known()) return live;
    std::vector<online::FriendPresence> out;
    for (const online::SocialFriend& f : g_onl.social.state().friends) {
        online::FriendPresence p;
        const auto it = std::find_if(live.begin(), live.end(), [&](const auto& l) { return l.character_id == f.character_id; });
        if (it != live.end()) {
            p = *it;
        } else {
            p.character_id = f.character_id;
            p.online = f.online;
            p.map_id = f.map_id;
            p.channel_id = f.channel_id;
        }
        p.name = online::sanitize_chat_text(f.name, online::kMaxChatNameChars);
        p.game = f.game;
        out.push_back(std::move(p));
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.online > b.online; });
    return out;
}

// A friend in the other game: friends and messages go across, a group does not.
bool online_other_game(const online::FriendPresence& f) {
    return !f.game.empty() && f.game != "ie" NTR_GAME_NUMBER;
}

std::string online_friend_where(const online::FriendPresence& f) {
    if (!f.online) return L("Offline");
    if (online_other_game(f)) return std::string(L("Online")) + " · " + (f.game == "ie2" ? "Inazuma Eleven 2" : "Inazuma Eleven");
    if (f.map_id && *f.map_id == g_online.map_id() && f.channel_id && *f.channel_id == g_online.channel_id()) return L("Here, on your map");
    if (!f.channel_id) return L("Online");
    char where[64];
    std::snprintf(where, sizeof where, L("Online · channel %d"), int(*f.channel_id));
    return where;
}

// What the online menu and the players overlay show.
ui::OnlinePanelData online_panel_data() {
    ui::OnlinePanelData d;
    const online::OnlineHudState hud = g_online.hud_state(online::steady_clock_ms());
    {
        std::string me = online::sanitize_chat_text(g_online.local_name(), online::kMaxChatNameChars);
        char line[128];
        std::snprintf(line, sizeof line, L("Channel %d"), int(g_online.channel_id()));
        if (!me.empty()) me += " \xC2\xB7 ";
        me += line;
        if (hud.rtt_ms >= 0) {
            std::snprintf(line, sizeof line, L("%d ms"), int(std::min<int64_t>(hud.rtt_ms, 99999)));
            me += std::string(" \xC2\xB7 ") + line;
        }
        d.me = me;
    }
    // The players on this map and channel, the nearest first.
    const online::Ie1OverworldSnapshot& local = g_online.last_snapshot();
    struct Near {
        float dist;
        ui::OnlinePlayerRow row;
    };
    std::vector<Near> rows;
    auto add = [&](const online::RemotePlayerState& p) {
        if (local.has_coordinates && p.map_id != local.map_id && local.map_id != 0) return;
        if (online_blocked(p.character_id)) return;
        Near n;
        n.row.id = p.character_id;
        const float dx = p.render_x - local.x, dz = p.render_z - local.z;
        n.dist = local.has_coordinates ? std::sqrt(dx * dx + dz * dz) : 0;
        n.row.name = online::sanitize_chat_text(p.name, online::kMaxChatNameChars);
        if (n.row.name.empty()) n.row.name = L("Player");
        n.row.club = online::sanitize_chat_text(p.club_tag, 6);
        n.row.detail = p.busy ? L("Busy") : local.has_coordinates ? online_distance_text(n.dist) : "";
        n.row.nearness = local.has_coordinates ? std::clamp(1.0f - n.dist / 24.0f, 0.05f, 1.0f) : 0.5f;
        rows.push_back(std::move(n));
    };
    for (const online::RemotePlayerState& p : g_online.tracker().players()) add(p);
    std::stable_sort(rows.begin(), rows.end(), [](const Near& a, const Near& b) { return a.dist < b.dist; });
    for (Near& n : rows) d.players.push_back(std::move(n.row));
    {
        char title[96];
        std::snprintf(title, sizeof title, L("PLAYERS HERE · %d"), int(d.players.size()));
        d.players_title = title;
    }
    d.can_add = g_onl.social.on();
    if (!g_onl.duel.challenge_id.empty()) {
        const uint64_t since = g_onl.asks_shown[g_onl.duel.challenge_id], now = online::steady_clock_ms();
        d.requests.push_back({g_onl.duel.challenge_id, online::sanitize_chat_text(g_onl.duel.from_name, online::kMaxChatNameChars),
                              L("challenges you to a match"), false, 1.0f - float(double(now - since) / kDuelMs)});
    }
    for (const online::PartyInvite& i : g_online.party_invites()) {
        if (!online_blocked(i.from_character_id)) d.requests.push_back({i.party_id, i.from_name, L("invites you to their group"), true, -1});
    }
    for (const online::SocialRequest& r : g_onl.social.state().incoming) d.requests.push_back({r.id, r.name, L("wants to be your friend"), false, -1});
    if (const online::PartyState& party = g_online.party(); party.active()) {
        for (const online::PartyMember& m : party.members) {
            if (m.character_id == g_online.local_character_id()) continue;
            ui::OnlinePlayerRow r;
            r.id = m.character_id;
            r.name = online::sanitize_chat_text(m.name, online::kMaxChatNameChars);
            r.detail = m.character_id == party.leader_character_id ? L("Leader")
                       : m.map_id == g_online.map_id() && m.channel_id == g_online.channel_id() ? L("Here, on your map") : "";
            r.nearness = m.map_id == g_online.map_id() && m.channel_id == g_online.channel_id() ? 1.0f : 0.3f;
            d.group.push_back(std::move(r));
        }
        char title[96];
        std::snprintf(title, sizeof title, L("YOUR GROUP · %d of %d"), int(party.members.size()), int(online::kMaxPartyMembers));
        d.group_title = title;
    }
    for (const online::FriendPresence& f : online_friend_list()) {
        ui::OnlineFriendRow r;
        r.id = f.character_id;
        r.name = f.name.empty() ? L("A friend") : f.name;
        r.online = f.online;
        r.where = online_friend_where(f);
        d.friends.push_back(std::move(r));
    }
    // The online save, as the launcher last told it.
    d.save_title = L("Online save");
    if (online_session_on()) {
        const bool here = g_online.state() == online::OnlineState::Connected;
        const bool settled = online_session_settled();
        const bool soon = online_session_server_empty();  // the opening of a new character
        d.keeper = soon ? ui::OnlinePanelData::Keeper::ServerSoon : ui::OnlinePanelData::Keeper::Server;
        d.save_status = !here     ? L("kept on this PC until the connection is back")
                        : soon    ? L("starts once you can walk around")
                        : settled ? L("up to date on the server")
                                  : L("being sent…");
        d.save_tone = !here ? 2 : settled && !soon ? 0 : 1;
    } else if (g_onl.signal_path.empty()) {
        d.save_status = L("no save file");
        d.save_tone = 2;
    } else if (g_onl.save_status_known) {
        const online::OnlineSaveStatus& st = g_onl.save_status;
        const int64_t ago = std::max<int64_t>(0, unix_now_ms() - st.at_unix_ms);
        switch (st.state) {
            case online::OnlineSaveStatus::State::Uploaded:
                d.save_status = std::string(L("sent to the server")) + " " + online_ago(ago);
                d.save_tone = 0;
                break;
            case online::OnlineSaveStatus::State::Pending:
            case online::OnlineSaveStatus::State::Uploading:
                d.save_status = L("being sent…");
                d.save_tone = 1;
                break;
            case online::OnlineSaveStatus::State::Error:
                d.save_status = L("not sent yet, the launcher tries again");
                d.save_tone = 2;
                break;
            case online::OnlineSaveStatus::State::Unknown:
                break;
        }
    } else if (g_onl.saved_this_session) {
        d.save_status = L("saved by the game, the launcher sends it");
        d.save_tone = 1;
    } else {
        d.save_status = L("sent each time the game saves");
        d.save_tone = 0;
    }
    // The shortcuts, by their keys.
    std::string keys;
    auto hint = [&](int b, const char* what) {
        const std::string name = bound_name(b);
        if (name.empty()) return;
        if (!keys.empty()) keys += "   ";
        keys += name + " " + what;
    };
    if (const std::string chat = bound_name(kBindOnlineChat); chat != bound_name(kBindOnlinePlayers)) hint(kBindOnlinePlayers, L("players"));
    hint(kBindOnlineChat, L("chat"));
    hint(kBindOnlineFriends, L("friends"));
    hint(kBindMenu, L("close"));
    d.shortcuts = keys;
    return d;
}

// A line as the chat shows it; the names of the private ones say who is on the other side.
ui::OnlineChatLine online_chat_view_line(const online::ChatLogLine& l) {
    ui::OnlineChatLine line;
    if (const online::ChatKind kind = online::chat_kind_of(l); kind == online::ChatKind::Language) line.tag = l.tag;  // [FR]
    else if (kind != online::ChatKind::System) line.tag = "[" + online_chat_name(kind) + "]";
    line.name = l.from_name.empty() && !l.tag.empty() ? std::string(L("Player")) : l.from_name;
    line.text = l.text;
    line.own = l.own;
    if (!l.own) line.from_id = l.from_character_id;
    if (const auto* to = std::get_if<online::ChatChannelPrivate>(&l.channel); to && l.own) {
        std::string name;
        if (to->to_character_id == g_onl.private_id) name = g_onl.private_name;
        for (const online::ChatLogLine& o : g_online.chat_log()) {
            if (name.empty() && o.from_character_id == to->to_character_id) name = o.from_name;
        }
        for (const online::FriendPresence& f : online_friend_list()) {
            if (name.empty() && f.character_id == to->to_character_id) name = f.name;
        }
        if (!name.empty()) line.name = online_text1(L("To %s"), name);
    }
    return line;
}

// The chat log while the chat is closed: each line stays 12 s, then fades out.
// The chat leaves the game its text and its choices: at the top during a dialogue; in a match, between
// the scores of a duel (the top fifth) and its two answers (from three quarters down).
ui::OnlineChatArea online_chat_area() {
    if (versus_in_match()) return {0.19f, 0.74f, true};
    if (g_online.last_snapshot().busy) return {0, 0.68f, true};
    return {};
}

std::vector<ui::OnlineChatLine> online_chat_lines(uint64_t now_ms) {
    constexpr uint64_t kStayMs = 12000, kFadeMs = 1500;
    std::vector<ui::OnlineChatLine> out;
    for (const online::ChatLogLine& l : g_online.chat_log()) {
        const uint64_t age = now_ms > l.at_ms ? now_ms - l.at_ms : 0;
        if (age >= kStayMs + kFadeMs || !online_line_visible(l)) continue;
        ui::OnlineChatLine line = online_chat_view_line(l);
        line.alpha = age < kStayMs ? 1.0f : 1.0f - float(age - kStayMs) / kFadeMs;
        out.push_back(std::move(line));
    }
    return out;
}

// The open chat: its tabs, the chosen one's lines and who a private message goes to.
ui::OnlineChatView online_chat_view(const std::vector<online::ChatKind>& kinds) {
    using online::ChatKind;
    ui::OnlineChatView v;
    const ChatKind kind = g_onl.chat_kind;
    if (kind == ChatKind::Private && g_onl.private_id.empty()) {  // whoever wrote last
        for (const online::ChatLogLine& l : g_online.chat_log()) {
            if (online::chat_kind_of(l) == kind && !l.own && online_line_visible(l)) {
                g_onl.private_id = l.from_character_id;
                g_onl.private_name = l.from_name;
            }
        }
    }
    for (const online::ChatLogLine& l : g_online.chat_log()) {
        const ChatKind k = online::chat_kind_of(l);
        // The game's own lines (saved, a friend online) show in the first tab.
        if (k != kind && !(k == ChatKind::System && kind == ChatKind::Local)) continue;
        if (online_line_visible(l)) v.lines.push_back(online_chat_view_line(l));
    }
    online_mark_read(kind);
    for (const ChatKind k : kinds) {
        if (k == kind) v.chosen = int(v.tabs.size());
        v.tabs.push_back({online_chat_name(k), online_unread(k)});
    }
    v.hint = L("Say something…");
    v.empty = L("No message here yet.");
    if (kind == ChatKind::Private) {
        if (g_onl.private_id.empty()) {
            v.empty = L("Choose a player on the map or in the lists, then Message.");
            v.can_write = false;
            v.hint = L("Nobody chosen yet");
        } else {
            v.to = online_text1(L("To %s"), g_onl.private_name);
        }
    }
    if (ui::last_input_is_gamepad()) v.quick = {L("Hello!"), L("Good game!"), L("Shall we play together?"), L("Thank you!"), L("See you later!")};
    return v;
}

enum OnlineCardDo : int {
    kCardMessage, kCardAdd, kCardAccept, kCardInvite, kCardKick, kCardRemove, kCardBlock, kCardReport,
    kCardDuel, kCardDuelYes, kCardDuelNo, kCardDone,
    kCardBack, kCardBlockYes, kCardRemoveYes, kCardReason  // + the reason's index
};
struct ReportReason {
    const char *id, *text;
};
const std::array<ReportReason, 6>& report_reasons() {
    static const std::array<ReportReason, 6> list = {{{"harassment", L("Insults or harassment")},
                                                      {"chat", L("Spam or bad messages")},
                                                      {"cheating", L("Cheating")},
                                                      {"username", L("Offensive name")},
                                                      {"impersonation", L("Pretends to be someone else")},
                                                      {"other", L("Something else")}}};
    return list;
}

// How the match went (Page::Result).
ui::OnlineCard online_result_view() {
    ui::OnlineCard c;
    const VersusEnd& end = g_onl.duel_end;
    const VersusResult& r = end.result;
    const auto count = [](int a, int b) { return std::to_string(a) + " - " + std::to_string(b); };
    const bool shootout = r.played && r.shootout && r.mine == r.theirs;
    if (r.played) c.result = r.mine != r.theirs ? (r.mine > r.theirs ? 1 : -1) : shootout ? (r.my_kicks > r.their_kicks ? 1 : -1) : 0;
    else if (end.opponent_left) c.result = 1;
    c.name = !r.played && !end.opponent_left ? L("Match stopped") : c.result > 0 ? L("Victory!") : c.result < 0 ? L("Defeat") : L("Draw");
    c.where = online_text1(L("Match against %s"), end.opponent_name);
    c.mine = online::sanitize_chat_text(g_online.local_name(), online::kMaxChatNameChars);
    c.theirs = end.opponent_name;
    c.score = count(r.mine, r.theirs);
    if (shootout) c.text = online_text1(L("Shoot-out: %s"), count(r.my_kicks, r.their_kicks));
    else if (!r.played) c.text = end.opponent_left ? online_text1(L("%s left the match."), end.opponent_name) : std::string(L("The connection was lost before the end."));
    if (g_onl.duel.from_character_id == end.opponent_id) c.text = online_text1(L("%s wants a rematch!"), end.opponent_name);
    if (r.played) c.buttons.push_back({kCardDuel, L("Rematch"), "play", false});
    c.buttons.push_back({kCardDone, L("Continue"), "check", false});
    return c;
}

ui::OnlineCard online_card_view() {
    if (g_onl.card_page == OnlineUi::CardPage::Result) return online_result_view();
    ui::OnlineCard c;
    const std::string& id = g_onl.card_id;
    const online::SocialState& social = g_onl.social.state();
    const online::PartyState& party = g_online.party();
    c.name = g_onl.card_name;
    bool here = false, reachable = false, friend_already = false, other_game = false;
    for (const online::RemotePlayerState& p : g_online.tracker().players()) {
        if (p.character_id != id) continue;
        here = reachable = true;
        c.club = online::sanitize_chat_text(p.club_tag, 6);
        const online::Ie1OverworldSnapshot& me = g_online.last_snapshot();
        const float dx = p.render_x - me.x, dz = p.render_z - me.z;
        c.where = p.busy ? L("Busy") : me.has_coordinates && p.map_id == me.map_id ? online_distance_text(std::sqrt(dx * dx + dz * dz)) : L("Online");
    }
    for (const online::FriendPresence& f : online_friend_list()) {
        if (f.character_id != id) continue;
        friend_already = true;
        reachable = reachable || f.online;
        other_game = online_other_game(f);
        const std::string where = here ? c.where : online_friend_where(f);
        c.where = std::string(L("Friend")) + " · " + where;
    }
    bool in_group = false;
    for (const online::PartyMember& m : party.members) in_group = in_group || m.character_id == id;
    reachable = reachable || in_group;
    if (in_group) c.where = c.where.empty() ? std::string(L("In your group")) : std::string(L("In your group")) + " · " + c.where;
    if (c.where.empty()) c.where = L("Not on your map");

    using Page = OnlineUi::CardPage;
    auto add = [&](int action, const char* label, const char* icon = nullptr, bool danger = false) {
        c.buttons.push_back({action, label, icon, danger});
    };
    if (g_onl.card_page == Page::Duel) {
        c.text = L("Do you want to play? The match starts right away, with your story team.");
        add(kCardDuelYes, L("Accept"), "check");
        add(kCardDuelNo, L("Decline"));
        return c;
    }
    if (g_onl.card_page == Page::Block) {
        c.text = L("You will no longer see each other or receive messages from each other. You can undo this in the launcher.");
        add(kCardBack, L("Cancel"));
        add(kCardBlockYes, L("Block this player"), "lock", true);
        return c;
    }
    if (g_onl.card_page == Page::Remove) {
        c.text = L("You will no longer be friends.");
        add(kCardBack, L("Cancel"));
        add(kCardRemoveYes, L("Remove from friends"), "trash", true);
        return c;
    }
    if (g_onl.card_page == Page::Report) {
        c.text = L("What happened? A person reads each report; their last message is sent with it.");
        for (size_t i = 0; i < report_reasons().size(); i++) add(kCardReason + int(i), report_reasons()[i].text);
        add(kCardBack, L("Cancel"));
        return c;
    }
    if (!g_online.chat_restricted_by_age()) add(kCardMessage, L("Send a message"), "globe");
    if (online_can_duel(id)) {
        if (g_onl.duel_to_id == id) c.text = L("Your challenge is waiting for an answer.");
        else add(kCardDuel, L("Challenge"), "play");
    } else if (online_cannot_meet(id)) {
        c.text = online_text1(L("%s cannot play this match with their game"), c.name);
    }
    if (g_onl.social.known() && !friend_already) {
        const auto asked = [&](const std::vector<online::SocialRequest>& list) {
            return std::any_of(list.begin(), list.end(), [&](const auto& r) { return r.character_id == id; });
        };
        if (asked(social.incoming)) add(kCardAccept, L("Accept the friend request"), "check");
        else if (asked(social.outgoing)) c.text = L("Your friend request is waiting for an answer.");
        else add(kCardAdd, L("Add to friends"), "check");
    }
    const bool leader = party.leader_character_id == g_online.local_character_id();
    if (reachable && !other_game && !in_group && (!party.active() || (leader && int(party.members.size()) < int(online::kMaxPartyMembers)))) {
        add(kCardInvite, L("Invite to my group"), "play");
    }
    if (in_group && leader) add(kCardKick, L("Remove from the group"));
    if (friend_already) add(kCardRemove, L("Remove from friends"), "trash");
    if (g_onl.social.on()) {
        add(kCardBlock, L("Block"), "lock");
        add(kCardReport, L("Report"), "info");
    }
    if (c.buttons.empty()) c.text = L("Nothing to do with this player right now.");
    return c;
}

void online_card_do(int action) {
    using Page = OnlineUi::CardPage;
    using online::SocialAction;
    const std::string id = g_onl.card_id, name = g_onl.card_name;
    auto page = [](Page p) { g_onl.card_page = p, g_onl.card_new = true; };
    if (action == ui::kOnlineCardNone) return;
    if (action == ui::kOnlineCardClose) return online_card_back();
    if (action == kCardBack) return page(Page::Main);
    if (action == kCardBlock) return page(Page::Block);
    if (action == kCardRemove) return page(Page::Remove);
    if (action == kCardReport) return page(Page::Report);
    if (action == kCardDuel && !online_challenge(id, name)) return;
    if (action == kCardDuelYes || action == kCardDuelNo) {
        if (g_onl.duel.challenge_id != g_onl.duel_card_challenge || g_onl.duel.from_character_id != id) return online_close_card();
        if (!online_answer(std::string(g_onl.duel_card_challenge), false, action == kCardDuelYes)) return;
    }
    if (action == kCardMessage) {
        if (g_onl.chat_kind != online::ChatKind::Private || g_onl.private_id != id) ui::online_chat_forget();
        g_onl.private_id = id;
        g_onl.private_name = name;
        g_onl.panel = false;
        g_onl.chat = false;
        g_onl.card = false;
        ui::release_inputs();
        g_onl.chat_kind_chosen = true;
        online_open_chat();
        g_onl.chat_kind = online::ChatKind::Private;
        return;
    }
    if (action == kCardAdd) g_onl.social.ask({SocialAction::AddFriend, {}, id, name, {}, {}, {}});
    if (action == kCardAccept) {
        for (const online::SocialRequest& r : g_onl.social.state().incoming) {
            if (r.character_id == id) return online_answer(std::string(r.id), false, true), online_close_card();
        }
    }
    if (action == kCardInvite && g_online.invite_to_party(id)) online_toast(online_text1(L("Invitation sent to %s"), name), 0);
    if (action == kCardKick) g_online.kick_from_party(id);
    if (action == kCardRemoveYes) {
        for (const online::SocialFriend& f : g_onl.social.state().friends) {
            if (f.character_id == id) g_onl.social.ask({SocialAction::RemoveFriend, f.id, {}, name, {}, {}, {}});
        }
    }
    if (action == kCardBlockYes) {
        g_onl.blocked_now.push_back(id);
        g_onl.social.ask({SocialAction::Block, {}, id, name, {}, {}, {}});
        if (g_onl.private_id == id) g_onl.private_id.clear(), g_onl.private_name.clear();
    }
    if (action >= kCardReason && action < kCardReason + int(report_reasons().size())) {
        online::SocialAsk ask{SocialAction::Report, {}, id, name, report_reasons()[size_t(action - kCardReason)].id, {}, {}};
        static const char* const kNames[] = {"local", "language", "global", "private", "party", "club", ""};
        for (const online::ChatLogLine& l : g_online.chat_log()) {  // the last one stays
            if (l.from_character_id == id) ask.excerpt = l.text, ask.channel = kNames[size_t(online::chat_kind_of(l))];
        }
        g_onl.social.ask(std::move(ask));
    }
    online_close_card();
}

// What the launcher answered to an action, in the player's words.
void online_social_done(const online::SocialDone& d) {
    using online::SocialAction;
    if (d.ok) {
        switch (d.ask.action) {
            case SocialAction::AddFriend: return online_toast(online_text1(L("Friend request sent to %s"), d.ask.name), 0);
            case SocialAction::Accept: return online_toast(online_text1(L("You and %s are now friends"), d.ask.name), 0);
            case SocialAction::Decline: return;
            case SocialAction::RemoveFriend: return online_toast(online_text1(L("%s is no longer your friend"), d.ask.name), 1);
            case SocialAction::Block: return online_toast(online_text1(L("%s is blocked"), d.ask.name), 1);
            case SocialAction::Report: return online_toast(L("Report sent. Thank you."), 0);
        }
    }
    NTR_LOG("[online] social action refused: %s\n", d.code.empty() ? "no answer" : d.code.c_str());
    if (d.ask.action == SocialAction::Block) std::erase(g_onl.blocked_now, d.ask.character_id);
    if (d.code == "rate_limited") return online_toast(L("Too many requests: wait a little, then try again."), 2);
    if (d.code == "already_friends") return online_toast(online_text1(L("You and %s are now friends"), d.ask.name), 0);
    if (d.code == "request_pending" || d.code == "already_requested") return online_toast(L("Your friend request is waiting for an answer."), 1);
    if (d.code == "blocked") return online_toast(L("You cannot contact this player"), 2);
    online_toast(L("That did not work. Try again in a moment."), 2);
}

// Friends, blocks and requests: read from the launcher, and the newest request put at the top.
void online_social_tick(uint64_t now_ms) {
    if (!g_onl.social_ready) {
        g_onl.social_ready = true;
        const char *url = std::getenv("NTR_ONLINE_SOCIAL_URL"), *key = std::getenv("NTR_ONLINE_TICKET_KEY");
        if (url && key) g_onl.social.configure(url, key);
        else NTR_LOG("[online] friends and blocks are managed in the launcher only\n");
    }
    g_onl.social.tick(now_ms);
    for (const online::SocialDone& d : g_onl.social.take_done()) online_social_done(d);
    // Once the list has a player just blocked, the list alone speaks: unblocked in the launcher, they
    // are seen again.
    std::erase_if(g_onl.blocked_now, [&list = g_onl.social.state().blocked](const std::string& id) {
        return std::find(list.begin(), list.end(), id) != list.end();
    });

    constexpr uint64_t kShownMs = 30000;
    g_onl.ask_id.clear();
    for (const ui::OnlineRequestRow& r : online_panel_data().requests) {
        const auto [it, fresh] = g_onl.asks_shown.try_emplace(r.id, now_ms);
        if (!g_onl.ask_id.empty()) {  // one at a time: the next one waits its turn
            if (fresh) g_onl.asks_shown.erase(it);
            continue;
        }
        if (it->second == 0 || now_ms - it->second >= kShownMs) continue;
        g_onl.ask_id = r.id;
        g_onl.ask_group = r.group;
        const double in = double(now_ms - it->second) / 250, out = double(it->second + kShownMs - now_ms) / 250;
        const std::string key = bound_name(kBindOnlineFriends);
        if (!g_onl.panel && !g_onl.card) {
            ui::online_request_card(r, key.empty() ? "" : online_text1(L("or %s to answer"), key), float(std::clamp(std::min(in, out), 0.0, 1.0)), g_onl.ask_hit);
        } else {
            std::fill(std::begin(g_onl.ask_hit), std::end(g_onl.ask_hit), 0.0f);
        }
    }
}

// The automatic online save: a signal file each time the game has written its save (the
// launcher uploads it), and the launcher's answer read back once a second for the menu.
void online_save_write_signal(online::OnlineSaveReason reason) {
    if (g_onl.signal_path.empty()) return;
    if (online_save_blank(card_save_data())) return;  // a new character that has saved nothing yet
    const std::string body = online::online_save_signal_json(++g_onl.save_seq, reason, unix_now_ms(), g_onl.map_id,
                                                             card_save_writes());
    const std::string tmp = g_onl.signal_path + ".tmp";
    bool ok = false;
    if (FILE* f = open_file(fs_path(tmp), "wb")) {
        ok = std::fwrite(body.data(), 1, body.size(), f) == body.size();
        ok = std::fclose(f) == 0 && ok;
    }
    std::error_code ec;
    if (ok) std::filesystem::rename(fs_path(tmp), fs_path(g_onl.signal_path), ec);
    if (!ok || ec) {
        NTR_LOG("[online] save signal %llu could not be written\n", (unsigned long long)g_onl.save_seq);
        return;
    }
    NTR_LOG("[online] save signal %llu (%s)\n", (unsigned long long)g_onl.save_seq,
            reason == online::OnlineSaveReason::Exit        ? "exit"
            : reason == online::OnlineSaveReason::AutoSaved ? "autosave"
                                                             : "game saved");
}

void online_save_tick() {
    // Online; and with NTR_ONLINE_BOOT_TEST (no server), the signal file for the tests.
    if (!online_rules() && !(g_autosave.on && online_boot_test())) return;
    if (!g_onl.save_ready) {
        g_onl.save_ready = true;
        if (const char* env = SDL_getenv("NTR_ONLINE_SAVE_SIGNAL"); env && *env) g_onl.signal_path = env;
        else if (const std::string save = card_save_path(); !save.empty()) g_onl.signal_path = save + ".online.json";
        g_onl.save_writes_seen = card_saves_complete();
        if (g_onl.signal_path.empty()) NTR_LOG("[online] no save file: the online save signal is off\n");
    }
    if (g_online.map_id() != 0) g_onl.map_id = g_online.map_id();
    // A complete save in the file (the native save event where the game's routine is hooked).
    const uint64_t writes = card_saves_complete();
    if (writes != g_onl.save_writes_seen) {
        g_onl.save_writes_seen = writes;
        g_onl.saved_this_session = true;
        if (online_session_on()) {
            // The server has the game from the engine itself: no file to send.
        } else if (autosave_claims_write()) {  // the automatic save: its own small notice, no chat line
            online_save_write_signal(online::OnlineSaveReason::AutoSaved);
        } else {
            online_save_write_signal(online::OnlineSaveReason::GameSaved);
            // Behind the loading card the file is only being set up: the player saved nothing.
            if (online_rules() && !card_over_game()) {
                g_online.add_system_chat_line(L("Game saved: your progress goes to the server."), online::steady_clock_ms());
            }
        }
    }
    const uint64_t now = online::steady_clock_ms();
    if (!g_onl.signal_path.empty() && now - g_onl.save_status_read_ms >= 1000) {
        g_onl.save_status_read_ms = now;
        if (FILE* f = open_file(fs_path(g_onl.signal_path + ".status"), "rb")) {
            char buf[1024];
            const size_t n = std::fread(buf, 1, sizeof buf, f);
            std::fclose(f);
            online::OnlineSaveStatus st;
            if (online::parse_online_save_status(std::string_view(buf, n), st)) {
                g_onl.save_status = st;
                g_onl.save_status_known = true;
            }
        }
    }
}

// The tail of a frame online: the settings changed in the menu are applied, Quit is honoured.
void online_ui_frame_end() {
    if (g_onl.settings_dirty) {
        g_onl.settings_dirty = false;
        settings_changed();
    }
    if (g_onl.quit) {
        g_onl.quit = false;
        quit_after_online_save("quit from the online menu");
    }
}

// Draws the online interface in the overlay frame (badge excepted): the chat log, the players
// while held, the online menu and the chat line.
void draw_online_ui(uint64_t now_ms) {
    // A friend came online (NTR_ONLINE_FRIEND_NOTIFY): a line in the chat log.
    for (const std::string& name : g_online.take_friend_online_notices()) {
        char line[160];
        g_onl.social.refresh();  // which of their characters it is
        if (name.empty()) std::snprintf(line, sizeof line, "%s", L("A friend is online."));
        else std::snprintf(line, sizeof line, L("%s is online."), name.c_str());
        g_online.add_system_chat_line(line, now_ms);
    }
    // The other players' names, over the picture and under everything else.
    if (g_online.player_prefs().show_names) {
        int iw, ih;
        logical_size(iw, ih);
        for (const auto& t : g_remote.tags) {
            if (on_small_screen(float(iw), float(ih), t.x, t.head_y)) continue;
            bool friendly = false;
            for (const online::SocialFriend& f : g_onl.social.state().friends) friendly = friendly || f.character_id == t.id;
            for (const online::PartyMember& m : g_online.party().members) friendly = friendly || m.character_id == t.id;
            ui::online_name_tag(t.name.c_str(), t.x, t.head_y, t.unit, friendly);
        }
    }
    online_social_tick(now_ms);
    if (!g_onl.toast.empty() && g_onl.ask_id.empty()) {
        const double age = double(now_ms - g_onl.toast_ms) / 1000;
        if (age > 4) g_onl.toast.clear();
        else ui::online_toast(g_onl.toast.c_str(), g_onl.toast_tone, float(std::clamp(std::min(age, 4 - age) / 0.25, 0.0, 1.0)));
    }
    if (!g_onl.chat) {
        std::vector<ui::OnlineChatLine> lines = online_chat_lines(now_ms);
        // Chat over the game off (NTR_ONLINE_CHAT_BUBBLES=0): the players' lines show only while
        // the chat is open; the game's own lines (saved, a friend online) still show.
        if (!g_online.player_prefs().chat_bubbles) {
            std::erase_if(lines, [](const ui::OnlineChatLine& l) { return !l.tag.empty(); });
        }
        int unread = 0;
        for (const online::ChatKind kind : {online::ChatKind::Private, online::ChatKind::Group, online::ChatKind::Club}) {
            if (online_chat_has(kind)) unread += online_unread(kind);
        }
        if (!g_onl.panel) ui::online_chat_log(lines, unread, bound_name(kBindOnlineChat), online_chat_area());
    }
    if (g_onl.players_held && now_ms - g_onl.players_since_ms >= 150 && !online_ui_captures()) ui::online_players_overlay(online_panel_data());
    if (g_onl.panel && !g_onl.card) {
        static ui::SettingsOptions opts;
        static uint64_t opts_frame = 0;
        if (g_onl.opts_stale || g_clock.frame - opts_frame > 30) {
            g_onl.opts_stale = false;
            opts = menu_options();
            opts.on_change = [] { g_onl.settings_dirty = true; };
            opts.online = true;
            opts_frame = g_clock.frame;
        }
        const ui::OnlinePanelData data = online_panel_data();
        const ui::OnlinePanelResult r = ui::online_panel(g_app.config, g_app.config_path, opts, data, g_onl.tab);
        switch (r.action) {
            case ui::OnlinePanelAction::None: break;
            case ui::OnlinePanelAction::Close: online_close_panel(); break;
            case ui::OnlinePanelAction::Quit: g_onl.quit = true; break;
            case ui::OnlinePanelAction::Accept:
            case ui::OnlinePanelAction::Decline: online_answer(r.id, r.group, r.action == ui::OnlinePanelAction::Accept); break;
            case ui::OnlinePanelAction::LeaveGroup: g_online.leave_party(); break;
            case ui::OnlinePanelAction::OpenPlayer: {
                std::string name;
                for (const auto* rows : {&data.players, &data.group}) {
                    for (const ui::OnlinePlayerRow& p : *rows) {
                        if (p.id == r.id) name = p.name;
                    }
                }
                for (const ui::OnlineFriendRow& f : data.friends) {
                    if (f.id == r.id) name = f.name;
                }
                online_open_card(r.id, name);
                break;
            }
        }
    }
    if (g_onl.chat) {
        const std::vector<online::ChatKind> kinds = online_chat_kinds();
        if (!online_chat_has(g_onl.chat_kind)) g_onl.chat_kind = online::ChatKind::Local;  // the group is over
        ui::OnlineChatView view = online_chat_view(kinds);
        view.area = online_chat_area();
        const ui::OnlineChatResult r = ui::online_chat(view, g_onl.chat_focus && !g_onl.card, !g_onl.card);
        if (!g_onl.card) g_onl.chat_focus = false;
        switch (r.kind) {
            case ui::OnlineChatResult::Kind::Send: {
                const std::string clean = online::sanitize_chat_text(r.text);
                if (clean.empty()) {  // Enter on an empty line: back to the game
                    online_close_chat();
                } else {
                    g_online.send_chat(online_chat_channel(g_onl.chat_kind), clean);
                    g_onl.chat_focus = true;  // the conversation goes on; Escape gives the game back
                }
                break;
            }
            case ui::OnlineChatResult::Kind::Tab:
                g_onl.chat_kind = kinds[size_t(std::clamp(r.tab, 0, int(kinds.size()) - 1))];
                g_onl.chat_focus = true;
                break;
            case ui::OnlineChatResult::Kind::OpenPlayer: {
                std::string name;
                for (const online::ChatLogLine& l : g_online.chat_log()) {
                    if (l.from_character_id == r.text) name = l.from_name;
                }
                online_open_card(r.text, name);
                break;
            }
            case ui::OnlineChatResult::Kind::Cancel: online_close_chat(); break;
            case ui::OnlineChatResult::Kind::None: break;
        }
    }
    if (g_onl.card) {
        const bool fresh = std::exchange(g_onl.card_new, false);
        online_card_do(ui::online_card(online_card_view(), fresh));
    }
}

// [ui] speedrun_corner: 0 top left, 1 top right, 2 bottom left, 3 bottom right.
int speedrun_corner() {
    const std::string corner = g_app.config.get("ui", "speedrun_corner");
    if (corner == "top_right") return 1;
    if (corner == "bottom_left") return 2;
    if (corner == "bottom_right") return 3;
    return 0;
}

// Draws touch controls and achievement popups in a single ImGui overlay frame when active.
// Where the hints of playing with the buttons may go: a part of the picture that shows none of the
// game's own buttons or texts (renderer logical pixels; false: nowhere, they are not drawn). The game
// draws its interface in the 4:3 middle of each screen, so the candidates are the parts of the
// picture outside every screen and the widescreen columns of a screen (3D only). A layout without
// such a part (stacked, side by side, hybrid in 4:3) shows no hints: nothing of the game is hidden.
// The touch controls take that room on a phone, and name the buttons themselves.
bool button_hints_area(SDL_FRect& out) {
    if (touch_controls_shown()) return false;
    int w, h;
    logical_size(w, h);
    struct Shown {
        SDL_FRect r;
        int margin;
    };
    std::vector<Shown> shown;
    SDL_FRect a, b;
    for (int which = 0; which < 2; which++) {
        const bool once = screen_rect(which, a), twice = screen_rect(which, b, true);
        if (once) shown.push_back({a, margin_in_view(which)});
        if (twice) shown.push_back({b, margin_in_view(which)});
    }
    if (shown.empty()) return false;
    auto middle = [](const Shown& s) {  // the 4:3 part, where the game draws its interface
        const float sx = s.r.w / float(kScreenWidth + 2 * s.margin);
        return SDL_FRect{s.r.x + s.margin * sx, s.r.y, kScreenWidth * sx, s.r.h};
    };
    auto overlaps = [](const SDL_FRect& p, const SDL_FRect& q) {
        return p.x < q.x + q.w - 0.5f && q.x < p.x + p.w - 0.5f && p.y < q.y + q.h - 0.5f && q.y < p.y + p.h - 0.5f;
    };
    std::vector<SDL_FRect> busy, candidates;
    float x0 = float(w), y0 = float(h), x1 = 0, y1 = 0;
    for (const Shown& s : shown) {
        x0 = std::min(x0, s.r.x), y0 = std::min(y0, s.r.y);
        x1 = std::max(x1, s.r.x + s.r.w), y1 = std::max(y1, s.r.y + s.r.h);
        const SDL_FRect m = middle(s);
        busy.push_back(m);
        if (g_video.overlay && s.r.w * s.r.h < float(w) * float(h) / 4) busy.push_back(s.r);  // the small screen over the large one
        if (s.margin > 0) {
            candidates.push_back({s.r.x, s.r.y, m.x - s.r.x, s.r.h});
            candidates.push_back({m.x + m.w, s.r.y, s.r.x + s.r.w - m.x - m.w, s.r.h});
        }
    }
    candidates.push_back({0, 0, float(w), y0});
    candidates.push_back({0, y1, float(w), float(h) - y1});
    candidates.push_back({0, 0, x0, float(h)});
    candidates.push_back({x1, 0, float(w) - x1, float(h)});
    if (g_video.overlay && screen_rect(overlay_main(), a) && screen_rect(1 - overlay_main(), b)) {
        // The large picture beside the small screen: the band that one is in, over it and under it.
        const float from = b.x > a.x ? a.x + a.w : 0, width = b.x > a.x ? float(w) - from : a.x;
        candidates.push_back({from, 0, width, b.y});
        candidates.push_back({from, b.y + b.h, width, float(h) - b.y - b.h});
    }
    float best = 0;
    for (const SDL_FRect& c : candidates) {
        if (c.w < 40 || c.h < 16) continue;
        bool free = true;
        for (const SDL_FRect& q : busy) free = free && !overlaps(c, q);
        if (free && c.w * c.h > best) best = c.w * c.h, out = c;
    }
    return best > 0;
}

// The letters typed in a page's search, one area each.
void page_letters(const char* text) {
    while (const uint32_t letter = SDL_StepUTF8(&text, nullptr))
        if (letter <= 0xFFFF && letter != SDL_INVALID_UNICODE_CODEPOINT) native_page_press(kTeamType + int(letter));
}

// The key that confirms a name or leaves it is still down once the page is gone: its repeats are not the game's.
bool page_kept_key(const SDL_Event& ev) {
    if (ev.type == SDL_EVENT_KEY_UP) g_page.kept.erase(ev.key.scancode);
    if (ev.type != SDL_EVENT_KEY_DOWN) return false;
    if (!ev.key.repeat) g_page.kept.erase(ev.key.scancode);
    return ev.key.repeat && !g_page.typing && g_page.kept.count(ev.key.scancode);
}

// The keyboard while a name is typed: all of it but the function keys and the shortcuts with Alt.
bool name_key(const SDL_KeyboardEvent& key) {
    if ((key.key >= SDLK_F1 && key.key <= SDLK_F12) || (key.mod & SDL_KMOD_ALT && key.key == SDLK_RETURN)) return false;
    if (g_page.held_over) return true;
    int area = -1;
    switch (key.key) {
        case SDLK_BACKSPACE: area = kNameErase; break;
        case SDLK_RETURN: case SDLK_KP_ENTER: if (!key.repeat) area = kNameOk; break;
        case SDLK_ESCAPE: if (!key.repeat) area = kNameBack; break;
        default: break;
    }
    if (area >= 0) native_page_press(area);
    if (!key.repeat) g_page.kept.insert(key.scancode);
    return true;
}

// The keyboard while a page's search is open: none of it reaches the game, but the keys let go.
bool page_key_event(const SDL_Event& ev) {
    if (ev.type == SDL_EVENT_TEXT_INPUT && g_page.typing) {
        if (!g_page.held_over) page_letters(ev.text.text);
        return true;
    }
    if (ev.type != SDL_EVENT_KEY_DOWN || is_back_button(ev)) return false;
    if (!ev.key.repeat) g_page.held_over = false;
    if (g_page.naming) return name_key(ev.key);
    if (ev.key.repeat && !g_in.down.count(ev.key.scancode)) return true;  // held since the search: still its own
    if (!g_page.typing) {
        if (ev.key.key != SDLK_F || !(ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) || ev.key.repeat) return false;
        native_page_press(kTeamSearch);
        return true;
    }
    switch (ev.key.key) {
        case SDLK_BACKSPACE: native_page_press(kTeamErase); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_ESCAPE: case SDLK_DOWN: native_page_press(kTeamSearchEnd); break;
        default: break;
    }
    return true;
}

// A release that will not be seen (another window, a pause, a savestate): a player held by the mouse is let go where
// they were, not put down.
void lose_page_mouse() {
    g_page.mouse.clicked = g_page.mouse.menu = g_page.mouse.held = false;
    g_page.mouse.lost = true;
    g_page.finger = {};
    g_page.finger_id.reset();
}

// A finger on a page, in the phone layout: a tap is a click when it is lifted; one that moves takes the player under it, else
// the list goes with it. x, y in output pixels. False: no page, the finger is the pad's or the stylus.
bool page_touch(const SDL_Event& ev, float x, float y) {
    const bool down = ev.type == SDL_EVENT_FINGER_DOWN, mine = g_page.finger_id == ev.tfinger.fingerID;
    if (!g_page.shown) {
        if (mine && ev.type != SDL_EVENT_FINGER_MOTION) g_page.finger_id.reset();
        return false;
    }
    if (down ? g_page.finger_id.has_value() : !mine) return true;  // one finger has the page
    using Does = touch::PageFinger::Does;
    touch::PageFinger& finger = g_page.finger;
    ui::PageMouse& mouse = g_page.mouse;
    if (down) {
        g_page.finger_id = ev.tfinger.fingerID;
        finger.down(x, y);
        mouse.x = x, mouse.y = y, mouse.inside = true;
        return true;
    }
    if (ev.type == SDL_EVENT_FINGER_MOTION) {
        int w = 0, h = 0;
        logical_size(w, h);
        const touch::Rect safe = phone_safe_area(float(w), float(h));
        const float unit = std::min(safe.w / 1280, safe.h / 720);
        const Does before = finger.does;
        const int lines = finger.move(x, y, 16 * unit, 52 * unit);
        if (finger.does == Does::Ask && before == Does::Tap) {
            mouse.x = finger.start_x, mouse.y = finger.start_y, mouse.inside = mouse.held = mouse.grab = true;
            mouse.along = finger.along;
        } else if (finger.does == Does::Drag || finger.does == Does::Tap) {
            mouse.x = x, mouse.y = y;
        }
        for (int i = 0; i < std::abs(lines) && !g_page.menu; i++) press_page(lines > 0 ? kPagePrevious : kPageNext);
        return true;
    }
    const bool lifted = ev.type == SDL_EVENT_FINGER_UP;
    if (lifted && finger.does == Does::Tap && g_page.talking) g_in.next_line = 6;
    else if (lifted && finger.does == Does::Tap) mouse.x = x, mouse.y = y, mouse.clicked = true;
    else if (lifted && finger.does == Does::Drag) mouse.x = x, mouse.y = y, mouse.held = false;
    else if (finger.does == Does::Drag || finger.does == Does::Ask) lose_page_mouse();
    finger.up();
    g_page.finger_id.reset();
    return true;
}

// The page takes the main window's mouse (its buttons, and the wheel) and, in its search, the keyboard.
bool page_event(const SDL_Event& ev) {
    if (page_key_event(ev)) return true;
    if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) lose_page_mouse();
    const bool button = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP;
    if (!button && ev.type != SDL_EVENT_MOUSE_MOTION && ev.type != SDL_EVENT_MOUSE_WHEEL) return false;
    if (g_video.phone && ((button && ev.button.which == SDL_TOUCH_MOUSEID) || (ev.type == SDL_EVENT_MOUSE_MOTION && ev.motion.which == SDL_TOUCH_MOUSEID))) return true;  // page_touch has the finger itself
    const SDL_WindowID window = button ? ev.button.windowID : ev.type == SDL_EVENT_MOUSE_WHEEL ? ev.wheel.windowID : ev.motion.windowID;
    if (!g_video.window || window != SDL_GetWindowID(g_video.window)) return false;
    if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
        if (ev.wheel.y != 0 && !g_page.menu) press_page(ev.wheel.y > 0 ? kPagePrevious : kPageNext);
        return true;
    }
    const float density = SDL_GetWindowPixelDensity(g_video.window);
    g_page.mouse.x = (button ? ev.button.x : ev.motion.x) * density;
    g_page.mouse.y = (button ? ev.button.y : ev.motion.y) * density;
    g_page.mouse.inside = true;
    if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
        if (g_page.talking) g_in.next_line = 6;
        else g_page.mouse.clicked = g_page.mouse.held = true;
    }
    if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_RIGHT) g_page.mouse.menu = true;
    if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) g_page.mouse.held = false;
    if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) g_in.touching = g_in.dragging_small = false;  // begun before the page
    return true;
}

// What each page shows: one line per page here, in read_page and in show_page.
using PageView = std::variant<std::monostate, TeamView, ItemsView, EquipView, TechView, ShopView, TrainView, PassView, ScoutView, SearchView, FormationView, PrematchView, AnnounceView, StatsView, OrderView, GainsView, IndexView, BlogView, RecordsView, TallyView, ResultsView, BinderView, BracketView, SaveView, RelationsView, EmblemView, ShirtsView, FriendlyView, JoinView, NameView, TitleView, GalleryView, TravelView, HelpView, FieldMenuView, ExtrasView, OsakaView>;

bool read_page(PageView& view) {
    if (native_team_view(view.emplace<TeamView>())) return true;
    if (native_items_view(view.emplace<ItemsView>())) return true;
    if (native_equipment_view(view.emplace<EquipView>())) return true;
    if (native_techniques_view(view.emplace<TechView>())) return true;
    if (native_shop_view(view.emplace<ShopView>())) return true;
    if (native_train_view(view.emplace<TrainView>())) return true;
    if (native_pass_view(view.emplace<PassView>())) return true;
    if (native_scout_view(view.emplace<ScoutView>())) return true;
    if (native_search_view(view.emplace<SearchView>())) return true;
    if (native_formation_view(view.emplace<FormationView>())) return true;
    if (native_prematch_view(view.emplace<PrematchView>())) return true;
    if (native_announce_view(view.emplace<AnnounceView>())) return true;
    if (native_stats_view(view.emplace<StatsView>())) return true;
    if (native_order_view(view.emplace<OrderView>())) return true;
    if (native_gains_view(view.emplace<GainsView>())) return true;
    if (native_index_view(view.emplace<IndexView>())) return true;
    if (native_blog_view(view.emplace<BlogView>())) return true;
    if (native_records_view(view.emplace<RecordsView>())) return true;
    if (native_tally_view(view.emplace<TallyView>())) return true;
    if (native_results_view(view.emplace<ResultsView>())) return true;
    if (native_help_view(view.emplace<HelpView>())) return true;
    if (native_emblem_view(view.emplace<EmblemView>())) return true;
    if (native_binder_view(view.emplace<BinderView>())) return true;
    if (native_bracket_view(view.emplace<BracketView>())) return true;
    if (native_save_view(view.emplace<SaveView>())) return true;
    if (native_relations_view(view.emplace<RelationsView>())) return true;
    if (native_shirts_view(view.emplace<ShirtsView>())) return true;
    if (native_friendly_view(view.emplace<FriendlyView>())) return true;
    if (native_join_view(view.emplace<JoinView>())) return true;
    if (native_name_view(view.emplace<NameView>())) return true;
    if (native_gallery_view(view.emplace<GalleryView>())) return true;
    if (native_extras_view(view.emplace<ExtrasView>())) return true;
    if (native_osaka_view(view.emplace<OsakaView>())) return true;
    if (native_title_view(view.emplace<TitleView>())) return true;
    if (native_travel_view(view.emplace<TravelView>())) return true;
    FieldMenuView& menu = view.emplace<FieldMenuView>();
    if (!field_menu_view(menu) || !menu.open) return false;
    menu.theme = theme_setting();
    if (menu.theme != PageTheme::None) field_menu_walkers(menu);
    return true;
}

// Draws it, and returns the area clicked, -1 for none.
// What someone says while a page shows, over it: it covers the box of the bottom screen.
void talk_over_page() {
    DialogueView talk;
    int w = 0, h = 0;
    if (!dialogue_view(talk, true) || !SDL_GetCurrentRenderOutputSize(g_video.renderer, &w, &h)) return;
    std::vector<SDL_FRect> answers;  // nothing is asked there
    ui::dialogue_box(g_app.config, g_video.renderer, talk, {0, 0, float(w), float(h)}, answers, theme_setting());
}

int show_page(const PageView& view) {
    if (const TeamView* team = std::get_if<TeamView>(&view)) return ui::team_page(g_app.config, g_video.renderer, *team, g_page.mouse);
    if (const FieldMenuView* menu = std::get_if<FieldMenuView>(&view)) return ui::field_menu(g_app.config, g_video.renderer, *menu, g_page.mouse);
    if (const ItemsView* items = std::get_if<ItemsView>(&view)) return ui::items_page(g_app.config, g_video.renderer, *items, g_page.mouse);
    if (const EquipView* worn = std::get_if<EquipView>(&view)) return ui::equipment_page(g_app.config, g_video.renderer, *worn, g_page.mouse);
    if (const TechView* known = std::get_if<TechView>(&view)) return ui::techniques_page(g_app.config, g_video.renderer, *known, g_page.mouse);
    if (const ShopView* shop = std::get_if<ShopView>(&view)) return ui::shop_page(g_app.config, g_video.renderer, *shop, g_page.mouse);
    if (const TrainView* training = std::get_if<TrainView>(&view)) return ui::train_page(g_app.config, g_video.renderer, *training, g_page.mouse);
    if (const PassView* passed = std::get_if<PassView>(&view)) return ui::pass_page(g_app.config, g_video.renderer, *passed, g_page.mouse);
    if (const ScoutView* found = std::get_if<ScoutView>(&view)) {
        const int area = ui::scout_page(g_app.config, g_video.renderer, *found, g_page.mouse);
        if (found->ending) talk_over_page();
        return area;
    }
    if (const SearchView* asked = std::get_if<SearchView>(&view)) {
        const int area = ui::search_page(g_app.config, g_video.renderer, *asked, g_page.mouse);
        if (asked->ending) talk_over_page();
        return area;
    }
    if (const FormationView* shape = std::get_if<FormationView>(&view)) return ui::formation_page(g_app.config, g_video.renderer, *shape, g_page.mouse);
    if (const PrematchView* teams = std::get_if<PrematchView>(&view)) return ui::prematch_page(g_app.config, g_video.renderer, *teams, g_page.mouse);
    if (const AnnounceView* announce = std::get_if<AnnounceView>(&view)) return ui::announce_page(g_app.config, *announce, g_page.mouse);
    if (const StatsView* stats = std::get_if<StatsView>(&view)) return ui::stats_page(g_app.config, g_video.renderer, *stats, g_page.mouse);
    if (const OrderView* order = std::get_if<OrderView>(&view)) return ui::order_page(g_app.config, g_video.renderer, *order, g_page.mouse);
    if (const GainsView* gains = std::get_if<GainsView>(&view)) return ui::gains_page(g_app.config, g_video.renderer, *gains, g_page.mouse);
    if (const IndexView* index = std::get_if<IndexView>(&view)) return ui::index_page(g_app.config, g_video.renderer, *index, g_page.mouse);
    if (const BlogView* blog = std::get_if<BlogView>(&view)) return ui::blog_page(g_app.config, g_video.renderer, *blog, g_page.mouse);
    if (const HelpView* help = std::get_if<HelpView>(&view)) return ui::help_page(g_app.config, g_video.renderer, *help, g_page.mouse);
    if (const EmblemView* emblem = std::get_if<EmblemView>(&view)) return ui::emblem_page(g_app.config, g_video.renderer, *emblem, g_page.mouse);
    if (const RecordsView* records = std::get_if<RecordsView>(&view)) return ui::records_page(g_app.config, g_video.renderer, *records, g_page.mouse);
    if (const TallyView* tally = std::get_if<TallyView>(&view)) return ui::tally_page(g_app.config, g_video.renderer, *tally, g_page.mouse);
    if (const ResultsView* results = std::get_if<ResultsView>(&view)) return ui::results_page(g_app.config, g_video.renderer, *results, g_page.mouse);
    if (const BinderView* binder = std::get_if<BinderView>(&view)) return ui::binder_page(g_app.config, g_video.renderer, *binder, g_page.mouse);
    if (const BracketView* bracket = std::get_if<BracketView>(&view)) return ui::bracket_page(g_app.config, g_video.renderer, *bracket, g_page.mouse);
    if (const SaveView* save = std::get_if<SaveView>(&view)) return ui::save_page(g_app.config, g_video.renderer, *save, g_page.mouse);
    if (const RelationsView* relations = std::get_if<RelationsView>(&view)) return ui::relations_page(g_app.config, g_video.renderer, *relations, g_page.mouse);
    if (const FriendlyView* friendly = std::get_if<FriendlyView>(&view)) return ui::friendly_page(g_app.config, g_video.renderer, *friendly, g_page.mouse);
    if (const JoinView* join = std::get_if<JoinView>(&view)) return ui::join_page(g_app.config, g_video.renderer, *join, g_page.mouse);
    if (const NameView* name = std::get_if<NameView>(&view)) return ui::name_page(g_app.config, g_video.renderer, *name, g_page.mouse);
    if (const TitleView* title = std::get_if<TitleView>(&view)) return ui::title_page(g_app.config, g_video.renderer, *title, g_page.mouse);
    if (const ExtrasView* extras = std::get_if<ExtrasView>(&view)) return ui::extras_page(g_app.config, g_video.renderer, *extras, g_page.mouse);
    if (const OsakaView* osaka = std::get_if<OsakaView>(&view)) return ui::osaka_page(g_app.config, g_video.renderer, *osaka, g_page.mouse);
    if (const GalleryView* gallery = std::get_if<GalleryView>(&view)) return ui::gallery_page(g_app.config, g_video.renderer, *gallery, g_page.mouse);
    if (const TravelView* travel = std::get_if<TravelView>(&view)) return ui::travel_page(g_app.config, g_video.renderer, *travel, g_page.mouse);
    if (const ShirtsView* shirts = std::get_if<ShirtsView>(&view)) {
        ShirtsView shown = *shirts;
        shown.scene = screen_source(1);
        return ui::shirts_page(g_app.config, g_video.renderer, shown, g_page.mouse);
    }
    return -1;
}

// The page the game has opened instead of its own screen: alone in the window, whatever the layout of the screens.
bool page_view(PageView& view) {
    apply_native_screens();
    const bool on = !g_replay.active && !card_over_game() && read_page(view);
    if (!on) g_page.mouse = {}, g_page.finger = {}, g_page.finger_id.reset();
    if (!on && g_page.shown) ui::forget_page_drag();
    if (on && !g_page.shown && g_video.phone) {
        g_touch.pad.clear();  // what the fingers held on the pad, which goes
        g_in.touching = false;
        refresh_input();
    }
    g_page.shown = on;
    if (on && g_video.phone) {
        int w = 0, h = 0;
        SDL_GetRenderOutputSize(g_video.renderer, &w, &h);
        const touch::Rect safe = phone_safe_area(float(w), float(h));
        ui::set_page_touch({g_in.gamepads.empty(), safe.x, safe.y, safe.w, safe.h});
    } else if (on) {
        ui::set_page_touch({});
    }
    g_page.menu = on && std::holds_alternative<FieldMenuView>(view);
    const ScoutView* const found = on ? std::get_if<ScoutView>(&view) : nullptr;
    const SearchView* const asked = on ? std::get_if<SearchView>(&view) : nullptr;
    g_page.talking = (found && found->ending) || (asked && asked->ending);
    native_shirts_drawn(on && std::holds_alternative<ShirtsView>(view));
    const TeamView* const team = on ? std::get_if<TeamView>(&view) : nullptr;
    const IndexView* const index = on ? std::get_if<IndexView>(&view) : nullptr;
    const NameView* const name = on ? std::get_if<NameView>(&view) : nullptr;
    const bool naming = name && name->ready;
    const bool typing = (team && team->ready && team->mode == TeamMode::Typing) || (index && index->ready && index->mode == IndexMode::Typing) || naming;
    if (typing && !SDL_TextInputActive(g_video.window)) {
        if (naming) SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");  // the page has its own keys for a finger or a gamepad
        SDL_StartTextInput(g_video.window);
        if (naming) SDL_ResetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD);
    }
    if (!typing && g_page.typing) SDL_StopTextInput(g_video.window);
    if (typing && !g_page.typing) g_page.held_over = !g_in.down.empty();
    g_page.typing = typing;
    g_page.naming = naming;
    return on;
}

// Our button in place of the field's bag, on the corner of a copy of the bottom screen. Its picture is made while the
// game runs, and shown again while it is stopped.
void draw_menu_button_in(const SDL_FRect& area, bool live) {
    FieldMenuView view;
    if (g_app.headless || !field_menu_view(view) || !view.bag || view.open) return;
    SDL_Renderer* r = g_video.renderer;
    float unit = std::min(area.h / 720, area.w / 960);
    if (live) {
        // The picture has the window's pixels, more than the layout's when that one is stretched.
        int lw = 0, lh = 0, ow = 0, oh = 0;
        logical_size(lw, lh);
        SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
        int pw = 0, ph = 0;
        SDL_GetRenderLogicalPresentation(r, &pw, &ph, &mode);
        const bool stretched = mode != SDL_LOGICAL_PRESENTATION_DISABLED && lw > 0 && lh > 0 && SDL_GetRenderOutputSize(r, &ow, &oh);
        const float dense = stretched ? std::max(1.0f, std::min(float(ow) / float(lw), float(oh) / float(lh))) : 1;
        unit = std::max(unit * dense, std::min(0.65f, area.w * dense / 480));  // still read on a small screen
        const int w = int(std::ceil(360 * unit)), h = int(std::ceil(96 * unit));
        float had_w = 0, had_h = 0;
        if (g_button.picture) SDL_GetTextureSize(g_button.picture, &had_w, &had_h);
        if (w < 1 || h < 1) return;
        if (!g_button.picture || had_w < float(w) || had_h < float(h)) {
            if (g_button.picture) SDL_DestroyTexture(g_button.picture);
            g_button.picture = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
            if (!g_button.picture) return;
            SDL_SetTextureBlendMode(g_button.picture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
            had_w = float(w), had_h = float(h);
        }
        SDL_Texture* const before = SDL_GetRenderTarget(r);
        SDL_SetRenderTarget(r, g_button.picture);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
        SDL_RenderClear(r);
        ensure_ui();
        ui::begin_overlay_frame(r);
        const SDL_FPoint taken = ui::field_button(g_app.config, {had_w, had_h}, unit);
        ui::end_overlay_frame(r);
        SDL_SetRenderTarget(r, before);
        g_button.part = {had_w - taken.x, 0, taken.x, taken.y};
        g_button.shown = true;
        g_button.touch_x = int(view.bag_x) + 16, g_button.touch_y = int(view.bag_y) + 16;
        g_button.places.push_back({area.x + area.w - taken.x / dense, area.y, taken.x / dense, taken.y / dense});
        g_button.wide = area.w * dense;
    }
    if (!g_button.picture || g_button.wide <= 0) return;
    const float k = area.w / g_button.wide;
    const SDL_FRect at = {area.x + area.w - g_button.part.w * k, area.y, g_button.part.w * k, g_button.part.h * k};
    SDL_SetTextureColorModFloat(g_button.picture, view.light, view.light, view.light);
    SDL_SetTextureAlphaModFloat(g_button.picture, view.light);
    SDL_RenderTexture(r, g_button.picture, &g_button.part, &at);
}

// The place and the objective, beside the map in the small screen. As the dialogue's, a picture of them is kept for when
// the game is stopped (keep_overlays).
void draw_map_words(const SDL_FRect& map, float k, float shown, bool live) {
    if (!live) {
        // The picture is the window's, the map it was made for may now be drawn at another size.
        float w = 0, h = 0;
        if (!g_map.behind || g_map.at.w <= 0 || !SDL_GetTextureSize(g_map.behind, &w, &h)) return;
        const float s = map.w / g_map.at.w;
        const SDL_FRect all = {map.x - g_map.at.x * s, map.y - g_map.at.y * s, w * s, h * s};
        SDL_RenderTexture(g_video.renderer, g_map.behind, nullptr, &all);
        return;
    }
    if (g_map.behind) SDL_DestroyTexture(std::exchange(g_map.behind, nullptr));
    FieldMapView view;
    if (g_app.headless || !field_map_view(view)) return;
    int w = 0, h = 0;
    logical_size(w, h);
    ensure_ui();
    ui::begin_overlay_frame(g_video.renderer);
    ui::field_map(g_app.config, view, map, {float(w) * k, float(h) * k}, shown);
    ui::end_overlay_frame(g_video.renderer);
    g_map.shown = shown, g_map.at = map;
}

// The dialogue box we draw, in the way of the interface chosen.
void dialogue_drawn(const DialogueView& view, const SDL_FRect& area, std::vector<SDL_FRect>& answers) {
    if (interface_setting() == Interface::New || themed_talk()) return ui::dialogue_box(g_app.config, g_video.renderer, view, area, answers, theme_setting());
    // The game's own goes on the 4:3 part of the screen, and its answers are where the game's touch looks for them.
    const int side = std::max(0, g_video.margin[1]);
    const float unit = area.w / float(kScreenWidth + 2 * side);
    ui::dialogue_sharp(g_app.config, g_video.renderer, view, {area.x + float(side) * unit, area.y, float(kScreenWidth) * unit, area.h});
}

// Our dialogue box over a copy of the bottom screen, in `area`. Drawing it takes a frame of the interface, which the
// menus need for their own clicks and keys: while the game is stopped, the picture kept then is shown (keep_dialogue).
void draw_dialogue_in(const SDL_FRect& area, bool live) {
    if (!live) {
        if (g_dialogue.behind) SDL_RenderTexture(g_video.renderer, g_dialogue.behind, nullptr, &area);
        return;
    }
    if (g_dialogue.behind) SDL_DestroyTexture(std::exchange(g_dialogue.behind, nullptr));
    DialogueView view;
    if (g_app.headless || g_video.phone || g_video.second_window || !dialogue_view(view)) return;
    ensure_ui();
    ui::begin_overlay_frame(g_video.renderer);
    dialogue_drawn(view, area, g_dialogue.answers);
    ui::end_overlay_frame(g_video.renderer);
    g_dialogue.answer_count = view.answer_count;
    g_dialogue.shown = true;
    if (area.w > g_dialogue.area.w) g_dialogue.area = area;
}

// What `draw` draws with a frame of the interface, on a clear picture.
template <class Draw>
SDL_Texture* interface_picture(int w, int h, const Draw& draw) {
    SDL_Renderer* r = g_video.renderer;
    SDL_Texture* const picture = w >= 1 && h >= 1 ? SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h) : nullptr;
    if (!picture) return nullptr;
    SDL_Texture* const before = SDL_GetRenderTarget(r);
    SDL_SetRenderTarget(r, picture);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
    SDL_RenderClear(r);
    ensure_ui();
    ui::begin_overlay_frame(r);
    draw();
    ui::end_overlay_frame(r);
    SDL_SetRenderTarget(r, before);
    SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_BLEND_PREMULTIPLIED);  // what was blended over nothing
    return picture;
}

// Taken when the game stops, for the pause and its menu, and for a screenshot.
void keep_dialogue() {
    if (g_dialogue.behind) SDL_DestroyTexture(std::exchange(g_dialogue.behind, nullptr));
    DialogueView view;
    int w = 0, h = 0, lw = 0, lh = 0;
    logical_size(lw, lh);
    if (!g_dialogue.shown || g_app.headless || !SDL_GetRenderOutputSize(g_video.renderer, &w, &h) || lw <= 0 || lh <= 0 || !dialogue_view(view)) return;
    const float k = std::min(float(w) / float(lw), float(h) / float(lh));
    const SDL_FRect area = {0, 0, std::floor(g_dialogue.area.w * k), std::floor(g_dialogue.area.h * k)};
    std::vector<SDL_FRect> answers;
    g_dialogue.behind = interface_picture(int(area.w), int(area.h), [&] { dialogue_drawn(view, area, answers); });
}
void keep_map_words() {
    if (g_map.behind) SDL_DestroyTexture(std::exchange(g_map.behind, nullptr));
    FieldMapView view;
    int w = 0, h = 0;
    logical_size(w, h);
    if (g_map.shown <= 0 || g_app.headless || !field_map_view(view)) return;
    g_map.behind = interface_picture(w, h, [&] { ui::field_map(g_app.config, view, g_map.at, {float(w), float(h)}, g_map.shown); });
}
void keep_overlays() {
    keep_dialogue();
    keep_map_words();
}

// The game's screens on a picture of w x h, as large as they fit.
void draw_layout_whole(int w, int h) {
    int lw = 0, lh = 0;
    logical_size(lw, lh);
    const float k = lw > 0 && lh > 0 ? std::min(float(w) / float(lw), float(h) / float(lh)) : 1;
    draw_layout((float(w) - float(lw) * k) / 2, (float(h) - float(lh) * k) / 2, k);
}

// The window as it is shown, with our dialogue box and texts, for a screenshot. With the bottom screen in a second
// window, the two screens one over the other. nullptr when it could not be made.
SDL_Surface* window_surface() {
    if (g_app.headless) return nullptr;
    if (g_dialogue.shown && !g_dialogue.behind) keep_dialogue();
    if (g_map.shown > 0 && !g_map.behind) keep_map_words();
    SDL_Renderer* r = g_video.renderer;
    int w = 0, h = 0;
    if (g_sub.renderer) {
        const int scale = std::max({g_last.scale[0], g_last.scale[1], gpu3d_scale()});
        w = std::max(last_width(0), last_width(1)) * scale, h = 2 * kScreenHeight * scale;
    } else {
        SDL_GetRenderOutputSize(r, &w, &h);
    }
    SDL_Texture* picture = w > 0 && h > 0 ? SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h) : nullptr;
    if (!picture) return nullptr;
    SDL_Texture* const before = SDL_GetRenderTarget(r);
    SDL_SetRenderTarget(r, picture);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    if (g_sub.renderer) {
        for (int which = 0; which < 2; which++) {
            const float wide = float(last_width(which)) * float(h) / float(2 * kScreenHeight);
            const SDL_FRect area = {(float(w) - wide) / 2, float(h * which) / 2, wide, float(h) / 2};
            draw_one(which, which, area);
            if (which == 1) draw_dialogue_in(area, false);
        }
    } else {
        draw_layout_whole(w, h);
    }
    SDL_Surface* read = read_window(r);
    SDL_SetRenderTarget(r, before);
    SDL_DestroyTexture(picture);
    // The DS's pictures carry a mask in their alpha: a screenshot has none.
    SDL_Surface* out = read ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_XRGB8888) : nullptr;
    SDL_DestroySurface(read);
    return out;
}

void draw_page(const PageView& view) {
    int w = 0, h = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    SDL_GetRenderLogicalPresentation(g_video.renderer, &w, &h, &mode);
    SDL_SetRenderLogicalPresentation(g_video.renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    ensure_ui();
    // A page that shows the game's 3D player: of the DS screen, only where the 3D is (its alpha).
    SDL_Texture* const player = std::holds_alternative<ShirtsView>(view) ? screen_source(1) : nullptr;
    if (player) SDL_SetTextureBlendMode(player, SDL_BLENDMODE_BLEND);
    ui::begin_overlay_frame(g_video.renderer);
    const int area = show_page(view);
    ui::end_overlay_frame(g_video.renderer);
    if (player) SDL_SetTextureBlendMode(player, SDL_BLENDMODE_NONE);
    SDL_SetRenderLogicalPresentation(g_video.renderer, w, h, mode);
    g_page.mouse.clicked = g_page.mouse.menu = g_page.mouse.lost = g_page.mouse.grab = false;
    if (g_video.phone && g_page.finger.drawn(ui::page_dragging())) g_page.mouse.inside = g_page.mouse.held = false;  // nothing stays lit under a finger that left
    if (area >= 0) press_page(area);
}

// The page as a picture, for what shows the game while it is stopped (the pauses, a savestate's picture): nullptr
// when it is not open. The caller destroys it.
SDL_Texture* page_picture(int w, int h) {
    PageView view;
    if (!g_page.shown || g_app.headless || w <= 0 || h <= 0 || !page_view(view)) return nullptr;
    SDL_Renderer* r = g_video.renderer;
    SDL_Texture* picture = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!picture) return nullptr;
    SDL_Texture* const before = SDL_GetRenderTarget(r);
    const ui::PageMouse mouse = std::exchange(g_page.mouse, {});
    SDL_SetRenderTarget(r, picture);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    if (g_page.menu) draw_layout_whole(w, h);
    draw_page(view);
    SDL_SetRenderTarget(r, before);
    g_page.mouse = mouse;
    SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE);
    return picture;
}

SDL_Surface* read_and_free(SDL_Texture* page) {
    if (!page) return nullptr;
    SDL_Renderer* r = g_video.renderer;
    SDL_Texture* const before = SDL_GetRenderTarget(r);
    SDL_SetRenderTarget(r, page);
    SDL_Surface* out = read_window(r);
    SDL_SetRenderTarget(r, before);
    SDL_DestroyTexture(page);
    return out;
}

SDL_Surface* page_surface(int w, int h) { return read_and_free(page_picture(w, h)); }

// --- The match's display --------------------------------------------------------------------------------------------

// Once a shown frame, before the screens are drawn: whether the display is there, and what it says.
void match_tick() {
    apply_native_screens();
    MatchView view;
    g_match.shown = !g_app.headless && native_match_view(view) && !card_over_game();
    g_match.view = std::move(view);
    DialogueView talk;  // the story speaks during a match: its box is where the two plates go
    if (g_match.shown && (g_match.view.scene == MatchScene::Play || g_match.view.scene == MatchScene::Pens) && dialogue_view(talk)) g_match.view.side[0].clear(), g_match.view.side[1].clear();
    if (!g_match.shown) g_match.mouse = {};
}

// The clicks of a choice are the display's: the DS's buttons under it are not seen. In play the stylus is the player's.
bool match_event(const SDL_Event& ev) {
    const bool button = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP;
    if (!button && ev.type != SDL_EVENT_MOUSE_MOTION) return false;
    if (!g_video.window || (button ? ev.button.windowID : ev.motion.windowID) != SDL_GetWindowID(g_video.window)) return false;
    const float density = SDL_GetWindowPixelDensity(g_video.window);
    g_match.mouse.x = (button ? ev.button.x : ev.motion.x) * density;
    g_match.mouse.y = (button ? ev.button.y : ev.motion.y) * density;
    g_match.mouse.inside = true;
    if (!button || ev.button.button != SDL_BUTTON_LEFT || !(g_match.view.choosing || g_match.view.confirm)) return false;
    if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) g_match.mouse.clicked = true;
    else g_in.touching = g_in.dragging_small = false;  // begun before the choice
    return true;
}

// The logical layout in a picture of w x h: its scale and its corner.
void layout_place(int w, int h, float& ox, float& oy, float& k) {
    int lw = 0, lh = 0;
    logical_size(lw, lh);
    k = lw > 0 && lh > 0 ? std::min(float(w) / float(lw), float(h) / float(lh)) : 1;
    ox = (float(w) - float(lw) * k) / 2, oy = (float(h) - float(lh) * k) / 2;
}

void draw_match_hud() {
    SDL_Renderer* r = g_video.renderer;
    int w = 0, h = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    SDL_GetRenderLogicalPresentation(r, &w, &h, &mode);
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    ensure_ui();
    int ow = 0, oh = 0;
    SDL_GetCurrentRenderOutputSize(r, &ow, &oh);
    float ox, oy, k;
    layout_place(ow, oh, ox, oy, k);
    SDL_FRect at;
    if (screen_rect(1, at)) {
        const ui::MatchPlace place = {ox + at.x * k, oy + at.y * k, at.w * k, at.h * k};
        MatchView view = g_match.view;
        const float columns = float(kScreenWidth + 2 * std::max(0, g_video.margin[1]));
        view.ball_x = place.x + (view.ball_x + float(std::max(0, g_video.margin[1]))) * place.w / columns;
        view.ball_y = place.y + view.ball_y * place.h / kScreenHeight;
        const float margin = float(std::max(0, g_video.margin[1])), sx = place.w / columns, sy = place.h / kScreenHeight;
        for (MatchTag& t : view.tags) t.x = place.x + (t.x + margin) * sx, t.y = place.y + t.y * sy;
        for (MatchShout& t : view.shouts) t.x = place.x + (t.x + margin) * sx, t.y = place.y + t.y * sy;
        view.says.x = place.x + (view.says.x + margin) * sx, view.says.y = place.y + view.says.y * sy;
        std::erase_if(view.tags, [&](const MatchTag& t) { return t.x < place.x || t.x > place.x + place.w; });
        for (MatchButton& b : view.buttons) {
            b.x0 = place.x + (b.x0 + margin) * sx, b.x1 = place.x + (b.x1 + margin) * sx;
            b.y0 = place.y + b.y0 * sy, b.y1 = place.y + b.y1 * sy;
        }
        const auto placed = [&](MatchZone& z) {
            z.x0 = place.x + (z.x0 + margin) * sx, z.x1 = place.x + (z.x1 + margin) * sx;
            z.y0 = place.y + z.y0 * sy, z.y1 = place.y + z.y1 * sy;
        };
        placed(view.pens.goal);
        for (MatchZone& z : view.pens.zones) placed(z);
        if (view.field_w > 0) {
            const float more = float(std::max(0, g_video.margin[1])) / view.field_w;
            view.seen[0] -= more, view.seen[2] += more;
        }
        ui::begin_overlay_frame(r);
        const int area = ui::match_hud(g_app.config, r, view, place, g_match.mouse);
        ui::end_overlay_frame(r);
        if (area >= 0) native_match_press(area);
    }
    SDL_SetRenderLogicalPresentation(r, w, h, mode);
    g_match.mouse.clicked = false;
}

// The display as a picture: alone and transparent around it, or over the field (`field`). The caller destroys it.
SDL_Texture* match_picture(bool field) {
    if (!g_match.shown || g_app.headless) return nullptr;
    SDL_Renderer* r = g_video.renderer;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    SDL_Texture* picture = w > 0 && h > 0 ? SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h) : nullptr;
    if (!picture) return nullptr;
    SDL_Texture* const before = SDL_GetRenderTarget(r);
    const ui::PageMouse mouse = std::exchange(g_match.mouse, {});
    SDL_SetRenderTarget(r, picture);
    SDL_SetRenderDrawColor(r, 0, 0, 0, field ? 255 : 0);
    SDL_RenderClear(r);
    if (field) {
        if (g_dialogue.shown && !g_dialogue.behind) keep_dialogue();
        float ox, oy, k;
        layout_place(w, h, ox, oy, k);
        draw_layout(ox, oy, k);
    }
    draw_match_hud();
    SDL_SetRenderTarget(r, before);
    g_match.mouse = mouse;
    SDL_SetTextureBlendMode(picture, field ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    return picture;
}

SDL_Surface* match_surface() { return read_and_free(match_picture(true)); }

// Before the screens are drawn while the game is stopped: a layout changed in the menu may have no place for the display.
void check_kept_match() {
    apply_native_screens();
    if (!native_match_enabled()) g_match.shown = false;
}

void draw_kept_match_picture() {
    if (!g_match.behind || !g_match.shown) return;
    SDL_SetRenderLogicalPresentation(g_video.renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    SDL_RenderTexture(g_video.renderer, g_match.behind, nullptr, nullptr);
}

// Taken when the game stops, shown under the pause and its menu instead of the DS screens.
void keep_page() {
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(g_video.renderer, &w, &h);
    if (g_page.behind) SDL_DestroyTexture(g_page.behind);
    g_page.behind = page_picture(w, h);
    if (g_match.behind) SDL_DestroyTexture(g_match.behind);
    g_match.behind = match_picture(false);
    keep_overlays();
}

bool draw_kept_page() {
    if (!g_page.behind) return false;
    SDL_SetRenderLogicalPresentation(g_video.renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    SDL_RenderTexture(g_video.renderer, g_page.behind, nullptr, nullptr);
    return true;
}

void draw_imgui_overlays() {
    PageView view;
    const bool page = g_touch.page = page_view(view);
    if (page) draw_page(view);  // the notices go over it, the pictures and hints of the DS screens do not show
    else if (g_match.shown) draw_match_hud();  // the same
    const bool choosing = g_match.shown && (g_match.view.choosing || g_match.view.confirm);
    constexpr double kVisibleS = 4.5, kSlideS = 0.35;
    const uint64_t now = SDL_GetTicksNS();
    if (g_video.banner && (now - g_video.banner_since) / 1e9 > kVisibleS) g_video.banner = nullptr;
    while (const Achievement* next = achievements_take_unlocked()) {
        if (g_app.config.get_bool("ui", "achievement_popups") && !achievements_quiet_toasts()) g_video.unlocked.push_back(next);
    }
    if (!g_video.banner && !g_video.unlocked.empty()) {
        // An advanced save unlocks many at its first start: told once, not one after the other.
        constexpr size_t kOneByOne = 3;
        const size_t told = g_video.unlocked.size() > kOneByOne ? g_video.unlocked.size() : 1;
        g_video.banner = g_video.unlocked.front();
        g_video.banner_others = int(told) - 1;
        g_video.banner_since = now;
        g_video.unlocked.erase(g_video.unlocked.begin(), g_video.unlocked.begin() + std::ptrdiff_t(told));
    }
    std::vector<ui::TouchButton> buttons;
    float touch_opacity = 0;
    bool to_stacked = false;
    const bool draw_touch = gather_touch_controls(buttons, touch_opacity, to_stacked);
    const bool draw_banner = g_video.banner != nullptr;
    // The slowdown notice (perf_warning_second): after the achievement's, if one is on screen;
    // then the menu asks for kOfferS more.
    constexpr double kNoticeS = 12, kOfferS = 60;
    float notice_shown = 0;
    if (g_app.slow_notice && (g_app.slow_notice_since || !draw_banner)) {
        if (!g_app.slow_notice_since) {
            g_app.slow_notice_since = now;
            g_app.slow_offer_until = now + uint64_t((kNoticeS + kOfferS) * 1e9);
        }
        const double t = (now - g_app.slow_notice_since) / 1e9;
        if (t > kNoticeS) g_app.slow_notice = false;
        const float linear = float(std::clamp(std::min(t, kNoticeS - t) / kSlideS, 0.0, 1.0));
        notice_shown = 1 - (1 - linear) * (1 - linear);
    }
    const bool draw_notice = notice_shown > 0;
    // Online chat: a refused message or a mute, translated (the server's text is English).
    online::OnlineHudState online_hud;
    const uint64_t online_now = online::steady_clock_ms();
    if (g_online.is_active()) online_hud = g_online.hud_state(online_now);
    const bool draw_chat = online_hud.visible && online_hud.chat_moderation != online::ChatModeration::None &&
                           online_hud.chat_moderation_shown > 0;
    // Online: the badge, and the card of a blocked action (fair play) unless the
    // chat's card has the same place.
    // The badge covers the corner of the game's own screens (a story match, the team menu): in the
    // online start's story it shows on the overworld, in an online match, and for any news or trouble.
    if (g_boot.overworld.in_overworld) g_video.online_world_seen = now;
    const bool badge_quiet = g_boot.on && online_hud.state == online::OnlineState::Connected && !online_hud.in_match &&
                             online_hud.notice_line.empty() && now - g_video.online_world_seen > 1'000'000'000;
    // In a match between players it would cover the game's scores: only when the connection has something to say.
    const bool badge_match = versus_in_match() && !card_over_game() && online_hud.state == online::OnlineState::Connected &&
                             !online_hud.silent && online_hud.notice_line.empty();
    const bool draw_badge = online_hud.visible && !badge_quiet && !badge_match;
    VersusClock clock;  // what the match waits for, and for how long
    const bool draw_clock = !card_over_game() && versus_clock(clock);
    const bool draw_online = online_rules();  // the chat, the players, the online menu
    const bool draw_mods = !mods_native_draws().empty();  // native mods' overlays (ie_mod_api.h)
    const bool draw_loading = card_over_game();  // the online start's card
    // The automatic save's « Saved » (2.5 s, sliding in and out over 0.25 s).
    float saved_shown = 0;
    if (g_autosave.on && now < g_autosave.shown_until_ns) {
        const double in = (now - g_autosave.shown_since_ns) / 1e9, out = (g_autosave.shown_until_ns - now) / 1e9;
        saved_shown = float(std::clamp(std::min(in, out) / 0.25, 0.0, 1.0));
    }
    const bool draw_saved = saved_shown > 0 || (g_autosave.on && (g_autosave.save_screen || now < g_autosave.told_until_ns));
    // The speedrun timer (Solo) and the card of the last match's statistics (12 s, sliding).
    const bool draw_timer = !online_rules() && g_app.config.get_bool("ui", "speedrun_timer");
    const bool draw_fps = (g_app.config.get_bool("video", "show_fps") || g_app.benchmark.running()) && !card_over_game();
    constexpr double kCardS = 12;
    if (match_stats_take_card()) g_video.stats_card_since = now;
    float card_shown = 0;
    if (g_video.stats_card_since) {
        const double t = (now - g_video.stats_card_since) / 1e9;
        if (t > kCardS) g_video.stats_card_since = 0;
        card_shown = float(std::clamp(std::min(t, kCardS - t) / kSlideS, 0.0, 1.0));
        card_shown = 1 - (1 - card_shown) * (1 - card_shown);
    }
    const bool draw_card = card_shown > 0;
    // Goal replays: the offer after a goal (5 s), then the replay's own notice while it runs.
    const bool draw_replay = g_replay.active || now < g_replay.offer_until;
    // Playing with the buttons: the hints of the screen shown now and the player they move.
    std::vector<std::pair<std::string, std::string>> hints;
    struct PlayerMarkerDraw { float x,y,scale; bool target; SDL_FRect clip; };
    std::vector<PlayerMarkerDraw> markers; // renderer logical pixels for each copy of the screen
    if (button_play_on() && !g_replay.active && !page && !choosing) {
        ButtonHint list[4];
        // Our dialogue box shows its own key, where they would be.
        const bool told = g_match.shown && (g_match.view.told || g_match.view.scene == MatchScene::Pens || g_match.view.pens.on || gpu2d_light() <= 0);  // the match's display has them, or nothing is on the screen
        for (int i = 0, n = g_dialogue.shown || told ? 0 : button_play_hints(list, 4); i < n; i++) hints.emplace_back(list[i].button, list[i].text);
        int tx, ty;
        const bool pens = g_match.shown && g_match.view.scene == MatchScene::Pens;  // the game marks the shooter
        for (const bool target : {false, true}) {
            if (pens || !(target ? button_play_target(tx, ty) : button_play_marker(tx, ty))) continue;
            for (const bool twice : {false, true}) {
                SDL_FRect r;
                if (!screen_rect(1, r, twice)) continue;
                const int m = std::max(0, g_video.margin[1]);
                const float sx = r.w / float(kScreenWidth + 2 * m), sy = r.h / float(kScreenHeight);
                markers.push_back({r.x + (tx + m) * sx, r.y + ty * sy, sy, target, r});
            }
        }
    }
    // The match's display lights its own button; nothing is lit on a black picture.
    const bool chosen = g_match.shown && (gpu2d_light() <= 0 || std::any_of(g_match.view.buttons.begin(), g_match.view.buttons.end(), [](const MatchButton& b) { return b.chosen; }));
    std::vector<std::array<float, 5>> cursors;  // x, y, width, height, scale: the command under the cursor
    if (int cx, cy, cw, ch; button_play_on() && !g_replay.active && !page && !choosing && !chosen && button_play_cursor(cx, cy, cw, ch)) {
        for (const bool twice : {false, true}) {
            SDL_FRect r;
            if (!screen_rect(1, r, twice)) continue;
            const int m = std::max(0, g_video.margin[1]);
            const float sx = r.w / float(kScreenWidth + 2 * m), sy = r.h / float(kScreenHeight);
            cursors.push_back({r.x + (cx + m) * sx, r.y + cy * sy, cw * sx, ch * sy, sy});
        }
    }
    const bool draw_marker = !markers.empty() || !cursors.empty();
    // The game's own pictures that speak of the DS's controls, covered by the player's (control_words.h).
    struct ControlDraw {
        const ControlMark* mark;
        SDL_FRect at, clip;
    };
    std::vector<ControlDraw> pictures;
    if (!g_replay.active && !page) {
        // The small screen of the picture in picture hides what is under it on the large one.
        SDL_FRect small{};
        const int main = overlay_main();
        const bool there = !g_match.shown && (main != 1 || g_small.shown() > 0);  // not faded out
        const bool over = there && g_video.free_shape && g_video.overlay && !g_video.phone && !g_video.second_window && screen_rect(1 - main, small);
        for (const int which : {0, 1}) {
            for (const ControlMark& mark : control_marks(which)) {
                for (const bool twice : {false, true}) {
                    SDL_FRect r;
                    if (!screen_rect(which, r, twice)) continue;
                    const int m = margin_in_view(which);
                    const float sx = r.w / float(kScreenWidth + 2 * m), sy = r.h / float(kScreenHeight);
                    const SDL_FRect at{r.x + float(mark.x + m) * sx, r.y + float(mark.y) * sy, float(mark.w) * sx, float(mark.h) * sy};
                    if (!over || which != main || !SDL_HasRectIntersectionFloat(&at, &small)) {
                        pictures.push_back({&mark, at, at});
                        continue;
                    }
                    const float right = small.x + small.w, below = small.y + small.h, x1 = at.x + at.w, y1 = at.y + at.h;
                    const float y0 = std::max(at.y, small.y), y2 = std::min(y1, below);
                    if (at.y < small.y) pictures.push_back({&mark, at, {at.x, at.y, at.w, small.y - at.y}});
                    if (below < y1) pictures.push_back({&mark, at, {at.x, below, at.w, y1 - below}});
                    if (at.x < small.x) pictures.push_back({&mark, at, {at.x, y0, small.x - at.x, y2 - y0}});
                    if (right < x1) pictures.push_back({&mark, at, {right, y0, x1 - right, y2 - y0}});
                }
            }
        }
    }
    SDL_FRect hints_area{};
    const bool draw_hints = !hints.empty() && button_hints_area(hints_area);
    if (g_match.shown && g_match.view.scene == MatchScene::Play) hints_area.h *= 0.83f;  // over the players' plates
    if (!draw_touch && !draw_banner && !draw_notice && !draw_chat && !draw_badge && !draw_online && !draw_loading &&
        !draw_saved && !draw_mods && !draw_replay && !draw_timer && !draw_card && !draw_hints && !draw_marker && !draw_clock &&
        !draw_fps && toast_shown() <= 0 && pictures.empty())
        return;
    ensure_ui();
    ui::begin_overlay_frame(g_video.renderer);
    for (const ControlDraw& d : pictures) ui::control_picture(g_app.config, *d.mark, d.at, d.clip);
    for (const auto& mk : markers) {
        if (g_video.distinct_match_markers && !online_rules())
            ui::distinct_player_marker(mk.x,mk.y,mk.scale,mk.target,mk.clip);
        else ui::player_marker(mk.x,mk.y,mk.scale,mk.target);
    }
    for (const auto& c : cursors) ui::command_cursor(c[0], c[1], c[2], c[3], c[4]);
    if (draw_hints) ui::button_hints(g_app.config, hints, hints_area.x, hints_area.y, hints_area.w, hints_area.h);
    if (draw_mods) {  // first: the game's own notices go over them
        ImDrawList* list = ImGui::GetBackgroundDrawList();
        for (const NativeDraw& d : mods_native_draws()) {
            const ImU32 col = IM_COL32(d.rgba >> 24, (d.rgba >> 16) & 0xFF, (d.rgba >> 8) & 0xFF, d.rgba & 0xFF);
            if (d.rect) list->AddRectFilled(ImVec2(d.x, d.y), ImVec2(d.x + d.w, d.y + d.h), col);
            else list->AddText(ImVec2(d.x, d.y), col, d.text.c_str());
        }
    }
    if (draw_loading && g_ask.shown) {
        const int clicked = ui::online_question(L("Your session is still open"), L("Go back to the exact moment you left?"), L("Yes"), L("No"), g_ask.yes);
        if (clicked >= 0) g_ask.clicked = clicked;
    } else if (g_ride.phase == Ride::Phase::Choosing) {
        std::vector<std::string> names;
        for (const StationTraveller& t : g_ride.travellers) names.push_back(t.name);
        const int clicked = ui::card_list(L("Who comes with you?"), L("They play at the level of your team there, and go home when you take the train back."), names, g_ride.chosen);
        if (clicked >= 0) g_ride.clicked = clicked;
    } else if (g_ride.card()) {
        const bool leaves = g_ride.phase >= Ride::Phase::Saving;
        const bool to_ie2 = station_other().ie2 == leaves;
        ui::online_loading(leaves ? L("All aboard!") : L("Arriving at the station"),
                           leaves ? L("Your game is being saved before the train leaves.") : to_ie2 ? "Inazuma Eleven 2" : "Inazuma Eleven",
                           double(now) / 1e9);
    } else if (draw_loading) {  // under the badge: the connection's state stays readable
        const bool versus = versus_away();
        ui::online_loading(versus ? L("Match between players") : L("Entering the world"),
                           versus ? L("The other player is on the way.")
                           : online_session_on() ? L("The server is getting your game ready.")
                           : online_save_blank(card_save_data())
                               ? L("Your adventure begins.")
                               : L("Your online save is loading: you will be where you last saved."),
                           double(now) / 1e9);
    }
    if (draw_badge) {  // first: the other notices go over it
        int tone = 0;
        const std::string detail = online_badge_detail(online_hud, tone);
        // A chat message is in the chat log; the strip under the badge keeps the server's news.
        const std::string notice = online_hud.notice_is_chat ? std::string()
                                   : online_hud.notice_text ? online::fill_notice(L(online_hud.notice_text), online_hud.notice_args)
                                                            : online_hud.notice_line;
        ui::online_badge(L("ONLINE"), detail.c_str(), tone, online_badge_left(), notice.c_str());
    }
    if (draw_clock) {
        char text[128];
        if (clock.mine) std::snprintf(text, sizeof text, L("The match goes on in %d s"), clock.seconds);
        else if (clock.seconds > 0) std::snprintf(text, sizeof text, L("The other player has %d s left"), clock.seconds);
        else std::snprintf(text, sizeof text, "%s", L("Waiting for the other player"));
        ui::match_clock(text, clock.mine && clock.seconds <= 10, online_badge_left());
    }
    if (draw_online) draw_online_ui(online_now);
    if (draw_saved) {  // under the badge
        const bool left = online_badge_left();
        if (saved_shown > 0) {
            ui::online_saved(L("Saved"), saved_shown, left);
        } else if (online_session_on()) {
            ui::online_saved(L("The server keeps your game as you play"), 1, left);
        } else {  // the game's save screen: it still saves, and the game also saves by itself
            char text[160];
            std::snprintf(text, sizeof text, L("Automatic save: every %d min and when you quit"),
                          int((g_autosave.interval_secs + 59) / 60));
            ui::online_saved(text, 1, left);
        }
    }
    if (draw_timer) ui::speedrun_overlay(speedrun_timer(), speedrun_corner(), g_page.shown);
    if (draw_fps) ui::fps_counter(g_clock.shown_fps, g_page.shown, benchmark_progress());  // under what the corner already has
    if (draw_card) {
        ui::MatchStatsView view;
        if (match_stats_view(view) && !g_onl.card) ui::match_stats_card(view, card_shown);
    }
    if (draw_touch) ui::touch_controls(buttons, g_touch.pad.unit(), touch_opacity, to_stacked);
    if (draw_banner) {
        const double t = (now - g_video.banner_since) / 1e9;
        const float linear = float(std::clamp(std::min(t, kVisibleS - t) / kSlideS, 0.0, 1.0));
        const float eased = 1 - (1 - linear) * (1 - linear);
        ui::achievement_popup(g_video.banner->name(), g_video.banner_others, g_video.renderer, achievements().icon_path(*g_video.banner), eased);
    }
    if (draw_notice) ui::slow_notice(g_app.slow_from, g_app.slow_to, notice_shown, draw_banner);
    if (draw_chat) draw_chat_notice(online_hud);
    if (draw_replay) {
        if (g_replay.active) {
            ui::replay_notice(L("REPLAY"), replay_notice_text().c_str(), 1);
        } else {
            const double left = double(g_replay.offer_until - now) / 1e9;
            const float shown = float(std::clamp(std::min(5.0 - left, left) / kSlideS, 0.0, 1.0));
            const std::string key = bound_name(kBindGoalReplay);
            char text[200];
            if (g_video.phone) std::snprintf(text, sizeof text, "%s", L("Tap to watch it again"));
            else std::snprintf(text, sizeof text, L("Press %s to watch it again"), key.empty() ? "G" : key.c_str());
            ui::replay_notice(L("GOAL!"), text, shown);
        }
    }
    draw_toast();
    ui::end_overlay_frame(g_video.renderer);
}

// ===========================================================================================
// Settings
// ===========================================================================================

// The window size for the layout. Hybrid, wide and single: 16:9 at 85% of the monitor's
// usable height (capped at 95% of its width); 16:10 and ultrawide (21:9) the same way.
// Stacked and side by side: `scale` times 256x384 or 512x192.
void initial_window_size(int scale, int& w, int& h) {
    if (const char* env = std::getenv("NTR_WINDOW_SIZE"); env && std::sscanf(env, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
        return;
    if (g_video.layout == Layout::Phone) {  // a 20:9 phone held upright (on a PC: tests)
        w = 405;
        h = 900;
        return;
    }
    if (g_video.second_window && !g_video.widescreen) {
        SDL_Rect usable = {0, 0, 1280, 800};
        const SDL_DisplayID display = g_video.window ? SDL_GetDisplayForWindow(g_video.window) : SDL_GetPrimaryDisplay();
        if (!SDL_GetDisplayUsableBounds(display, &usable)) {
            NTR_LOG("[host] display bounds unavailable; using default %dx%d\n", usable.w, usable.h);
            log_sdl_fallback_detail("display bounds");
        }
        second_win::initial_size(scale, usable.w, usable.h, w, h);
        return;
    }
    if (g_video.layout == Layout::Stacked || g_video.layout == Layout::SideBySide) {
        const bool side = g_video.layout == Layout::SideBySide;
        w = kScreenWidth * (side ? 2 : 1) * scale;
        h = kScreenHeight * (side ? 1 : 2) * scale;
        return;
    }
    const int rw = g_video.layout == Layout::Ultrawide ? 21 : 16;
    const int rh = g_video.layout == Layout::Wide1610 ? 10 : 9;
    SDL_Rect usable = {0, 0, 1280, 800};
    const SDL_DisplayID display = g_video.window ? SDL_GetDisplayForWindow(g_video.window) : SDL_GetPrimaryDisplay();
    if (!SDL_GetDisplayUsableBounds(display, &usable)) {
        NTR_LOG("[host] display bounds unavailable; using default %dx%d\n", usable.w, usable.h);
        log_sdl_fallback_detail("display bounds");
    }
    h = std::max(usable.h * 85 / 100, kScreenHeight * 2);
    w = h * rw / rh;
    if (w > usable.w * 95 / 100) {
        w = std::max(usable.w * 95 / 100, kScreenWidth * 2);
        h = w * rh / rw;
    }
}

// The filter in use: redrawn pictures ([video] hd_textures) take the place of the other two.
Filter filter_setting() {
    if (g_as_on_ds.on) return Filter::Nearest;
    if (g_app.config.get_bool("video", "hd_textures")) return Filter::Redrawn;
    return same_text(g_app.config.get("video", "filter"), "lcd") ? Filter::Lcd : Filter::Nearest;
}

PostAa post_aa_setting(const std::string& v) { return !g_as_on_ds.on && same_text(v, "smaa") ? PostAa::Smaa : PostAa::Off; }

// A percentage setting as a fraction, within [lo, hi] percent.
float percent_setting(const char* key, float lo, float hi) {
    const std::string v = g_app.config.get("video", key);
    char* end = nullptr;
    const float f = std::strtof(v.c_str(), &end);
    if (end == v.c_str()) return lo / 100;
    return std::clamp(f, lo, hi) / 100;
}

// The size of the display the window is on (the primary one before the window exists). False without
// one. NTR_DISPLAY_SIZE stands in for it.
bool display_size(int& w, int& h) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return false;
    const SDL_DisplayID display = g_video.window ? SDL_GetDisplayForWindow(g_video.window) : SDL_GetPrimaryDisplay();
    const char* env = std::getenv("NTR_DISPLAY_SIZE");
    if (env && std::sscanf(env, "%dx%d", &w, &h) == 2) return true;
    if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(display)) {
        w = mode->w;
        h = mode->h;
        return true;
    }
    SDL_Rect bounds;
    if (!SDL_GetDisplayBounds(display, &bounds)) return false;
    w = bounds.w;
    h = bounds.h;
    return true;
}

// video.widescreen = auto: the shape that suits the display the window is on (the primary
// one before the window exists), from its width over its height (widescreen.h): 2.05 or wider
// (21:9, 32:9) gives 21:9; from 1.68 (16:9) gives 16:9; from 1.50 (16:10, 3:2) gives 16:10;
// narrower (4:3, 5:4) gives off, the two DS screens. The display, not the window, so that
// resizing a window never changes the layout under the mouse; picked again when the window
// moves to another display or a display changes mode (handle_events). Without a display
// (headless runs, the tests): off. NTR_DISPLAY_SIZE (e.g. 2560x1080) stands in for the
// display's size (tests: SDL's offscreen driver has a 1024x768 display).
const char* auto_widescreen() {
    int w = 0, h = 0;
    return display_size(w, h) ? auto_widescreen_for_size(w, h) : "off";
}

// video.widescreen (16:10, 16:9 or 21:9: the overlay layout of that shape, with the 3D widened
// to it; auto: one of them or off, auto_widescreen), else video.layout. config_load turns the
// wide_layout of older files, and their wide and ultrawide layouts, into these.
Layout layout_setting(const Config& cfg) {
    static std::string warned;  // read again on every settings change: told once per value
    // The phone layout has no widescreen: it is chosen whatever video.widescreen says.
    if (same_text(cfg.get("video", "layout"), "phone")) return Layout::Phone;
    const Config::Entry* wide = cfg.find("video", "widescreen");
    std::string shape = cfg.get("video", "widescreen");
    if (same_text(shape, "auto")) shape = auto_widescreen();
    if (same_text(shape, "16:10")) return Layout::Wide1610;
    if (same_text(shape, "16:9")) return Layout::Wide;
    if (same_text(shape, "21:9")) return Layout::Ultrawide;
    if (wide && !same_text(shape, "off") && warned != shape) {
        cfg.warn(*wide, "widescreen \"" + shape + "\" is not auto, off, 16:10, 16:9 or 21:9");
        warned = shape;
    }
    const Config::Entry* layout = cfg.find("video", "layout");
    const std::string v = cfg.get("video", "layout");
    for (int i = 0; i < int(std::size(kLayoutNames)); i++) {
        if (same_text(v, kLayoutNames[i])) return Layout(i);
    }
    if (layout && warned != v) {
        cfg.warn(*layout, "layout \"" + v + "\" is not hybrid, stacked, side-by-side, single or phone");
        warned = v;
    }
    return Layout::Hybrid;
}

// The layout settings (also read without a window: they decide the widescreen 3D).
void read_layout_settings() {
    const Config& cfg = g_app.config;
    g_video.layout = layout_setting(cfg);
    g_video.phone = g_video.layout == Layout::Phone;
    const bool is_widescreen =
        g_video.layout == Layout::Wide1610 || g_video.layout == Layout::Wide || g_video.layout == Layout::Ultrawide;
#ifdef __ANDROID__
    g_video.second_window = false;
#else
    g_video.second_window = !g_video.phone && cfg.get_bool("video", "second_window");
#endif
    g_video.wide = g_video.layout == Layout::Hybrid && !g_video.second_window;
    g_video.overlay = is_widescreen && !g_video.second_window;
    g_video.free_shape = g_video.overlay || g_video.second_window || g_video.layout == Layout::Single || g_video.phone;
    g_video.integer_scale = cfg.get_bool("video", "integer_scale");
    const std::string screens = cfg.get("video", "phone_screens");
    g_video.phone_screens = same_text(screens, "stacked")        ? touch::Arrangement::Stacked
                            : same_text(screens, "side-by-side") ? touch::Arrangement::SideBySide
                                                                 : touch::Arrangement::Auto;
    g_touch.mode = cfg.get("touch", "controls");
    g_touch.opacity = cfg.get_int("touch", "opacity", 10, 100) / 100.0f;
    g_touch.size = cfg.get_int("touch", "size", 50, 200) / 100.0f;
    g_touch.autohide.set_delay(cfg.get_int("touch", "autohide", 0, 60));
    static const char *haptic_trials = std::getenv("NTR_TRIALS");
    g_touch.haptic = haptic_trials && *haptic_trials == '1' && cfg.get_bool("touch", "haptic");
    const bool left_handed = haptic_trials && *haptic_trials == '1' && cfg.get_bool("touch", "left_handed");
    if (g_touch.left_handed != left_handed) {
        // Release only touch input before moving its targets; a connected
        // physical controller and its bindings are not changed.
        g_touch.pad.clear();
        g_in.quick_touch.clear();
        g_in.touching = false;
        g_in.touch_window = 0;
        g_touch.autohide.touched(touch_now());
    }
    g_touch.left_handed = left_handed;
    g_video.column_right = same_text(cfg.get("video", "wide_side"), "right");
    g_video.swap = cfg.get_bool("video", "swap_screens");
    g_video.widescreen = !is_widescreen                        ? 0
                         : g_video.layout == Layout::Ultrawide ? kUltrawideMargin
                         : g_video.layout == Layout::Wide      ? kWideMargin
                                                               : kWide1610Margin;
    gpu3d_set_widescreen(g_video.widescreen);
    static int logged = -1;  // read again on every settings change: logged when it changes
    if (logged != g_video.widescreen) {
        NTR_LOG("[host] widescreen: %s (%d more 3D columns on each side)\n",
                g_video.widescreen == kUltrawideMargin  ? "21:9"
                : g_video.widescreen == kWideMargin     ? "16:9"
                : g_video.widescreen == kWide1610Margin ? "16:10"
                                                        : "off",
                g_video.widescreen);
        logged = g_video.widescreen;
    }
    const std::string spot = cfg.get("video", "pip_spot");
    g_video.overlay_spot = kCustomSpot;
    for (int i = 0; i < int(std::size(kOverlaySpots)); i++) {
        if (same_text(spot, kOverlaySpots[i].name)) g_video.overlay_spot = i;
    }
    g_video.overlay_x = percent_setting("pip_x", 0, 100);
    g_video.overlay_y = percent_setting("pip_y", 0, 100);
    g_video.overlay_size = percent_setting("pip_size", 10, 60);
}

// [accessibility]: the screens' filters, and the size and theme of the pause menu and notices.
void read_accessibility_settings() {
    const Config& cfg = g_app.config;
    const a11y::ColorFilter filter = a11y::color_filter_from(cfg.get("accessibility", "color_filter"));
    const int strength = cfg.get_int("accessibility", "color_strength", 0, 100);
    const bool flashes = cfg.get_bool("accessibility", "reduce_flashes");
    static int logged = -1;
    const int state = int(filter) * 1000 + strength * 2 + (flashes ? 1 : 0);
    if (logged != state) {
        static const char* const kNames[] = {"off", "protanopia", "deuteranopia", "tritanopia"};
        NTR_LOG("[host] accessibility: colour filter %s (%d %%), flash limiter %s\n", kNames[int(filter)], strength,
                flashes ? "on" : "off");
        logged = state;
    }
    g_a11y.configure(filter, strength / 100.0f, flashes);
    static const char *marker_trials=std::getenv("NTR_TRIALS");
    g_video.distinct_match_markers=marker_trials && *marker_trials=='1' && cfg.get_bool("accessibility","match_markers");
    g_in.hold_toggles = cfg.get_bool("accessibility", "hold_toggles");
    ui::set_accessibility(cfg.get_int("accessibility", "ui_scale", 75, 200) / 100.0f,
                          cfg.get_bool("accessibility", "high_contrast"));
}

SkyChoice sky_asked() {
    static const char* env = std::getenv("NTR_SKY");  // NTR_SKY=night+snow for tests
    static const char* const trials = std::getenv("NTR_TRIALS");
    return sky_choice_of(env && *env ? env : g_app.config.get("video", "sky_time") + "+" + g_app.config.get("video", "sky_weather") +
                                          (g_app.config.get_bool("video", "sky_seasons") ? "+season" : "") + (trials && *trials == '1' ? "+trials" : "") +
                                          (sky_has_ground() && g_app.config.get_bool("video", "ground_marks") ? "+ground" : "") +
                                          (g_app.config.get("video", "lighting") == "full" ? "+sun" : ""));
}
bool soft_shadows_asked() {
    static const char* env = std::getenv("NTR_SOFT_CORNERS");
    return env && *env ? *env != '0' : g_app.config.get("video", "lighting") != "game";
}

// Who draws the 3D. The hour, the weather and the soft shadows are too much for most processors at the large sizes: with them the graphics
// card draws it even when it was not chosen, as long as it can and keeps up (host_native3d.cpp).
std::string renderer_asked() {
#ifndef __ANDROID__
    if (sky_asked().on() || gpu3d_sky_on() || soft_shadows_asked()) return "gpu";  // a weather turned off goes away in a few seconds
#endif
    return g_app.config.get("video", "renderer");
}

// One line each time what is asked for, where it is seen or who draws it changes.
void log_sky() {
    if (host_fast_forward()) return;  // one picture in two is small then: a line for each
    static std::string last;
    const SkyChoice choice = sky_asked();
    if (last.empty() && !choice.on() && !soft_shadows_asked()) return;
    const std::string now = sky_name(choice) + (!choice.on() ? "" : gpu3d_sky_on() ? ", drawn in this place" : ", not in this place") +
                            "; the 3D at x" + std::to_string(gpu3d_scale()) + (soft_shadows_asked() ? ", soft shadows" : "") + (native3d::active() ? " by the graphics card" : " by the processor");
    if (now == last) return;
    last = now;
    NTR_LOG("[sky] %s (frame %llu)\n", now.c_str(), (unsigned long long)g_clock.frame);
}

// Layout, logical presentation, filter and shader passes from the settings.
void apply_video_settings() {
    const Config& cfg = g_app.config;
    const bool was_swap = g_video.swap;
    const Layout was_layout = g_video.layout;
    const Filter was_filter = g_video.filter;
    const bool was_second_window = g_video.second_window;
    const int was_widescreen = g_video.widescreen;
    const bool was_column_right = g_video.column_right;
    read_layout_settings();
    read_accessibility_settings();
    gpu3d_set_soft_corners(soft_shadows_asked());
    native3d::configure(g_video.renderer, renderer_asked(), g_as_on_ds.on ? "off" : cfg.get("video", "supersampling"));
    if (sky_asked().on() && gpu3d_backend()) gpu3d_backend()->draws_sky();  // its shader made now, not on the way out of a house
    if (g_video.second_window && !g_sub.window) {
        if (!open_second_window()) {
            g_app.config.set("video", "second_window", "false");
            read_layout_settings();
        }
    } else if (!g_video.second_window && g_sub.window) {
        close_second_window();
        NTR_LOG("[host] second window closed\n");
    } else if (g_sub.window) {
        second_window_title_update();
    }
    int lw, lh;
    logical_size(lw, lh);
    // Integer scaling never fits the 2304x1296 wide layout in a normal window.
    const bool integer = g_video.integer_scale &&
                         (g_video.layout == Layout::Stacked || g_video.layout == Layout::SideBySide);
    SDL_RendererLogicalPresentation mode =
        integer ? SDL_LOGICAL_PRESENTATION_INTEGER_SCALE : SDL_LOGICAL_PRESENTATION_LETTERBOX;
    if (g_video.free_shape) {  // drawn in window pixels
        lw = lh = 0;
        mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    }
    // Set it only when it changes: every call drops a frame, and the pause menu reapplies the
    // settings on each change (dragging a slider made the menu flicker).
    const int want[3] = {lw, lh, int(mode)};
    if (!std::equal(std::begin(want), std::end(want), g_video.logical)) {
        SDL_SetRenderLogicalPresentation(g_video.renderer, lw, lh, mode);
        std::copy(std::begin(want), std::end(want), g_video.logical);
    }
    g_video.filter = filter_setting();
    gpu2d_set_redraw(g_video.filter == Filter::Redrawn);
    gpu3d_set_redraw_scenery(filter_setting() == Filter::Redrawn);
    for (SDL_Texture* tex : g_video.screen) {
        if (tex) SDL_SetTextureScaleMode(tex, kScreenSampling);
    }
    if (g_sub.tex) SDL_SetTextureScaleMode(g_sub.tex, kScreenSampling);
    const PostAa aa = post_aa_setting(cfg.get("video", "post_aa"));
    const bool pass_changed = aa != g_video.post_aa;
    g_video.post_aa = aa;
    if (pass_changed || was_swap != g_video.swap || was_layout != g_video.layout || was_filter != g_video.filter ||
        was_second_window != g_video.second_window || was_widescreen != g_video.widescreen ||
        was_column_right != g_video.column_right) {
        invalidate_screen_caches();
    }
    auto drop_tex = [](SDL_Texture*& t) {
        if (t) {
            SDL_DestroyTexture(t);
            t = nullptr;
        }
    };
    auto drop_pass_state = [](ShaderPass& pass) {
        if (pass.state) {
            SDL_DestroyGPURenderState(pass.state);
            pass.state = nullptr;
            std::fill(std::begin(pass.extra), std::end(pass.extra), SDL_GPUTextureSamplerBinding{});
            pass.extra_size[0] = pass.extra_size[1] = 0;
        }
    };
    // Release intermediate render targets once the option or layout slot that uses them is turned off.
    if (!whole_pixels(g_video.filter)) {
        for (SDL_Texture*& t : g_video.integer_up) drop_tex(t);
    }
    if (!whole_pixels(g_video.filter)) drop_tex(g_sub.integer_up);
    if (g_video.filter != Filter::Lcd) {
        drop_tex(g_video.lcd_mask);
        drop_tex(g_sub.lcd_mask);
    }
    if (!g_video.wide || g_video.overlay) {
        drop_tex(g_video.integer_up[2]);
    }
    if (g_video.second_window) {
        const int sub = second_win::secondary_screen(g_video.swap);
        drop_pass_state(g_video.smaa_mix[sub]);
        drop_tex(g_video.integer_up[sub]);
        drop_tex(g_video.post[sub]);
        drop_tex(g_video.smaa_edges[sub]);
        drop_tex(g_video.smaa_weights[sub]);
    }
    if (g_video.post_aa != PostAa::Smaa) {
        drop_pass_state(g_video.smaa_weight);
        for (int i = 0; i < 2; i++) {
            drop_pass_state(g_video.smaa_mix[i]);
            drop_tex(g_video.smaa_edges[i]);
            drop_tex(g_video.smaa_weights[i]);
        }
        drop_tex(g_video.smaa_area_tex);
        drop_tex(g_video.smaa_search_tex);
        if (SDL_GPUDevice* device = g_video.renderer ? SDL_GetGPURendererDevice(g_video.renderer) : nullptr) {
            if (g_video.sampler_linear) {
                SDL_ReleaseGPUSampler(device, g_video.sampler_linear);
                g_video.sampler_linear = nullptr;
            }
            if (g_video.sampler_point) {
                SDL_ReleaseGPUSampler(device, g_video.sampler_point);
                g_video.sampler_point = nullptr;
            }
        }
    }
    if (g_video.post_aa == PostAa::Off) {
        drop_tex(g_video.small_fading);
    for (SDL_Texture*& t : g_video.post) drop_tex(t);
    }
}

void setup_rewind() {
    const Config& cfg = g_app.config;
    // Headless (tests): only for NTR_REWIND, or NTR_REPLAY_AT (goal replays come from its states).
    const bool on = cfg.get_bool("game", "rewind") && (!g_app.headless || g_auto.rewind_to || SDL_getenv("NTR_REPLAY_AT"));
    rewind_configure(on, cfg.get_int("game", "rewind_seconds", 5, 120), kRewindEvery);
}

// video.fps_cap: 60 (default, every DS frame) or 30 (present every second DS frame while keeping
// full 60 Hz simulation, audio and input).
// unlimited: pictures in between as fast as the PC makes them, without vsync; 60 when none can be made
// (interpolate_3d off, or the 3D at the DS's size).
int fps_cap_setting() {
    const std::string cap = g_app.config.get("video", "fps_cap");
    if (same_text(cap, "30")) return 30;
    const bool between = g_app.config.get_bool("video", "interpolate_3d") && !same_text(g_app.config.get("video", "resolution_3d"), "1");
    return same_text(cap, "unlimited") && between ? kFpsUnlimited : 60;
}

// video.vsync: auto (default) locks the game to the display when its refresh rate is close to
// a whole multiple of the presentation rate (60 Hz, 59.94, 120..., or 30 / 60 / 90 / 120 Hz with
// fps_cap = 30; frame_pacer.h): each shown frame is presented with vsync and the display sets
// the pace; other displays keep the DS clock without vsync, as before. on: the same, and vsync
// on the other displays as well (no tearing, a frame now and then shown twice). off: never
// vsync, the DS clock (the picture may judder or tear while it scrolls). Called at start, after
// the settings change, and when the window changes display or the display its mode. Without
// throttling (NTR_FAST) there is no vsync.
// NTR_DISPLAY_HZ stands in for the display's refresh rate (tests: SDL's offscreen and dummy
// video drivers report none).
void apply_vsync() {
    if (!g_video.renderer) return;
    if (g_clock.smooth_on) {  // taken up again by the next frame, if still wanted
        g_clock.smooth_on = false;
        gpu3d_set_between_step(1, 0, 0);
        present_at_once(false);
    }
    const std::string mode_str = g_app.config.get("video", "vsync");
    const VsyncMode mode = same_text(mode_str, "off")  ? VsyncMode::Off
                           : same_text(mode_str, "on") ? VsyncMode::On
                                                       : VsyncMode::Auto;
    const bool paced = g_app.throttle || g_auto.present_dump;
    const int cap = fps_cap_setting();
    const int div = cap == 30 ? 2 : 1;
    double hz = 0;
    if (const char* env = std::getenv("NTR_DISPLAY_HZ")) {
        hz = std::atof(env);
    } else if (const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_video.window))) {
        hz = dm->refresh_rate_numerator > 0 && dm->refresh_rate_denominator > 0
                 ? double(dm->refresh_rate_numerator) / dm->refresh_rate_denominator
                 : double(dm->refresh_rate);
    }
    const int desired = (!paced || mode == VsyncMode::Off) ? 0 : lock_interval(hz, 4 * div, div);
    bool hw_multi = false;
    bool hw_vsync1 = false;
    if (desired > 1 && desired <= 4 && SDL_SetRenderVSync(g_video.renderer, desired)) {
        hw_multi = true;
        hw_vsync1 = true;
    } else if (desired > 0 || (mode == VsyncMode::On && paced)) {
        hw_vsync1 = SDL_SetRenderVSync(g_video.renderer, 1);
    }
    if (g_auto.present_dump) hw_vsync1 = true;  // an ideal display
    const VsyncPlan plan = plan_vsync(mode, hz, div, paced, hw_multi, hw_vsync1);
    if (!plan.hw_vsync) SDL_SetRenderVSync(g_video.renderer, 0);
    // While paused or in the pause menu, keep hardware vsync at 1 so the UI stays at 60 fps.
    if (g_video.menu_depth > 0 && plan.hw_vsync > 1) SDL_SetRenderVSync(g_video.renderer, 1);
    g_sound.pacer.set_speed(plan.audio_speed);
    if (plan.hw_vsync != g_video.vsync || cap != g_video.fps_cap || plan.locked != g_video.locked ||
        plan.cadence_sync != g_video.cadence_sync || plan.interval != g_video.sync_interval ||
        std::fabs(hz - g_video.refresh_hz) > 0.01 || plan.period_ns != g_clock.pacer.period()) {
        if (plan.locked) {
            if (div > 1)
                NTR_LOG("[host] vsync: locked to the display (%.3f Hz, %d refresh%s per shown frame: %.3f shown / %.3f game frames/s)\n",
                        hz, plan.interval, plan.interval > 1 ? "es" : "", hz / plan.interval,
                        hz * div / plan.interval);
            else
                NTR_LOG("[host] vsync: locked to the display (%.3f Hz, %d refresh%s per frame: %.3f frames/s)\n", hz,
                        plan.interval, plan.interval > 1 ? "es" : "", hz / plan.interval);
        } else if (plan.cadence_sync) {
            if (div > 1)
                NTR_LOG("[host] vsync: cadence-synced to the display (%.3f Hz, %d refreshes per shown frame, hw vsync 1: %.3f shown / %.3f game frames/s)\n",
                        hz, plan.interval, hz / plan.interval, hz * div / plan.interval);
            else
                NTR_LOG("[host] vsync: cadence-synced to the display (%.3f Hz, %d refreshes per frame, hw vsync 1: %.3f frames/s)\n",
                        hz, plan.interval, hz / plan.interval);
        } else {
            if (div > 1)
                NTR_LOG("[host] vsync %s (display %.3f Hz, video.vsync = %s, fps_cap = 30): DS clock, %.4f shown / %.4f game frames/s\n",
                        plan.hw_vsync ? "on" : "off", hz, mode_str.c_str(), kDsFrameHz / div, kDsFrameHz);
            else
                NTR_LOG("[host] vsync %s (display %.3f Hz, video.vsync = %s): DS clock, %.4f frames/s\n",
                        plan.hw_vsync ? "on" : "off", hz, mode_str.c_str(), kDsFrameHz);
        }
    }
    g_video.vsync = plan.hw_vsync;
    g_video.fps_cap = cap;
    g_video.refresh_hz = hz;
    g_video.locked = plan.locked;
    g_video.cadence_sync = plan.cadence_sync;
    g_video.sync_interval = plan.interval;
    g_clock.pacer.configure(plan.period_ns, plan.locked, div, plan.cadence_sync, plan.refresh_ns);
#ifdef __ANDROID__
    g_clock.pacer.set_mobile_recovery(true);
#endif
    restart_pacing();
}

// The window went to another display, or a display changed mode: the refresh rate (vsync)
// and, with widescreen = auto, the shape picked may differ. A window (not full screen) takes
// the new layout's size, as when the setting is changed in the menu.
void display_changed() {
    const Layout was = g_video.layout;
    if (same_text(g_app.config.get("video", "widescreen"), "auto")) apply_video_settings();
    if (g_video.layout != was && !(SDL_GetWindowFlags(g_video.window) & SDL_WINDOW_FULLSCREEN)) {
        int w, h;
        initial_window_size(g_app.env_scale ? int(env_number("NTR_SCALE")) : g_video.window_scale_applied, w, h);
        SDL_SetWindowSize(g_video.window, w, h);
        SDL_SetWindowPosition(g_video.window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    g_clock.smooth.forget();
    gpu3d_forget_between_pause();
    apply_vsync();
}

// Called by the pause menu after each change: every setting takes effect right away.
// Fullscreen and the window size are only touched when their own setting changed, so F11 and
// a window resized by hand are kept otherwise.
void settings_changed() {
    const Config& cfg = g_app.config;
    if (g_sound.stream) SDL_SetAudioStreamGain(g_sound.stream, volume_gain());
    apply_sound_settings();
    g_in.ff_speed = cfg.get_int("game", "fast_forward_speed", 2, 10);
    setup_rewind();
    mods_apply_settings(cfg);
    const Layout was = g_video.layout;
    const bool was_second = g_video.second_window;
    apply_video_settings();
    const bool fullscreen = cfg.get_bool("video", "fullscreen");
    if (fullscreen != g_video.fullscreen_applied) {
        SDL_SetWindowFullscreen(g_video.window, fullscreen);
        g_video.fullscreen_applied = fullscreen;
    }
    g_clock.smooth.forget();  // paused because the PC did not follow: a lighter setting may do
    gpu3d_forget_between_pause();
    apply_vsync();
    const int scale = cfg.get_int("video", "window_scale", 1, 16);
    const bool layout_changed = g_video.layout != was || (g_video.second_window != was_second && !g_video.widescreen);
    const bool scaled = !g_video.second_window && (g_video.layout == Layout::Stacked || g_video.layout == Layout::SideBySide);
    const bool scale_changed = scaled && !g_app.env_scale && scale != g_video.window_scale_applied;
    if ((layout_changed || scale_changed) && !(SDL_GetWindowFlags(g_video.window) & SDL_WINDOW_FULLSCREEN)) {
        int w, h;
        initial_window_size(g_app.env_scale ? int(env_number("NTR_SCALE")) : scale, w, h);
        SDL_SetWindowSize(g_video.window, w, h);
        SDL_SetWindowPosition(g_video.window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    if (!g_app.env_scale) g_video.window_scale_applied = scale;
    if (g_app.benchmark.running()) {
        if (configured_3d_scale(cfg) != g_app.bench_orig_config_scale) {
            stop_benchmark();
            if (!g_app.env_scale_3d) apply_3d_scale(cfg);
        }
    } else if (!g_app.env_scale_3d) {
        apply_3d_scale(cfg);
    }
    gpu3d_set_interpolate(cfg.get_bool("video", "interpolate_3d") && fps_cap_setting() != 30);
    gpu3d_set_smooth_textures(cfg.get_bool("video", "smooth_textures"));
    read_bindings();
    if (!g_in.gamepads.empty()) follow_pad_letters(g_in.gamepads.back());  // the defaults put back in the menu
    second_window_title_update();
}

// Reads the settings file; false when there is none. One that another program holds is waited for a moment, and never
// taken for a missing one: the defaults written over it would lose the player's keys and choices.
bool load_settings(bool scripted = false) {  // scripted: nothing is written
    std::error_code ec;
    for (int tries = 0; tries < 10; tries++) {
        if (scripted ? config_load(g_app.config_path, g_app.config) : config_load_kept(g_app.config_path, g_app.config, g_app.config_found)) {
            if (g_app.config_found == ConfigFile::Lost) config_write_default(g_app.config_path);
            return true;
        }
        if (!std::filesystem::exists(fs_path(g_app.config_path), ec)) return false;
        SDL_Delay(100);
    }
    NTR_LOG("[config] %s cannot be read: the defaults for this time\n", g_app.config_path.c_str());
    return true;
}

// The first run made the package of another version than the one assumed until then (the
// first): it becomes the one played, with its own settings file, read now like at startup.
void switch_version(const std::string& game_code) {
    if (game_code == game_version().game_code || !select_game_version(game_code)) return;
    if (!SDL_getenv("NTR_CONFIG")) {
        g_app.config_path = player_file(host_data_path(), ".ini");
        if (!load_settings()) config_write_default(g_app.config_path);
        set_language(g_app.config);
        discord_refresh();
        migrate_keyboard();
        migrate_gamepad();
        migrate_right_hand();
        settings_changed();
    }
    SDL_SetWindowTitle(g_video.window, window_title().c_str());
    second_window_title_update();
}

// ===========================================================================================
// Pause and pause menu
// ===========================================================================================

// "Restart the game": launches the same command line as a new process (a new session) and
// exits; this session is closed and the log released first. When `reset_parameter` is set
// (guest OS_ResetSystem), it is passed via an explicit child SDL_Environment without mutating
// the parent process environment while threads may be running.
void relaunch(std::optional<uint32_t> reset_parameter = std::nullopt, bool lost_card = false) {
    std::vector<std::string> args;
    for (const std::string& a : g_app.command_line) {
        if (a != "--benchmark") args.push_back(a);
    }
    if (args.empty()) {
#ifdef _WIN32
        args.push_back(host_base_path() + NTR_FILE_STEM ".exe");
#else
        args.push_back(host_base_path() + NTR_FILE_STEM);
#endif
    }
    std::vector<const char*> argv;
    argv.reserve(args.size() + 1);
    for (const std::string& a : args) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    memory_log_summary();
    NTR_LOG("[host] restarting the game\n");
    flush_overlay_save();
    replay_finish(g_clock.frame);
    g_online.stop();
    achievements_shutdown();
    card_flush();
    session_end(lost_card ? kCardLostReason : reset_parameter ? "restarted by the game" : "restarted from the menu");
    shutdown_runtime_workers();
    log_close();
    // Started by the launcher (or a catalog through it): it starts the game again itself when
    // the game exits with the code it gave, so it keeps following one game (its music stays
    // off, the same log goes on). A process started here was a stranger to it.
    if (const char* code = std::getenv("NTR_RESTART_EXIT_CODE"); code && std::atoi(code) > 0) {
        if (lost_card) std::_Exit(std::atoi(code));  // nothing more is asked of that card
        if (!g_app.headless) shutdown_sdl();
        std::exit(std::atoi(code));
    }
    SDL_Environment* child_env = SDL_CreateEnvironment(true);
    if (child_env) {
        if (reset_parameter) {
            // The new process reads it at boot (boot.cpp); a savestate to load would undo the reset.
            const std::string param = std::to_string(*reset_parameter);
            SDL_SetEnvironmentVariable(child_env, "NTR_RESET_PARAMETER", param.c_str(), true);
            SDL_UnsetEnvironmentVariable(child_env, "NTR_STATE_LOAD");
        } else {
            SDL_UnsetEnvironmentVariable(child_env, "NTR_RESET_PARAMETER");
            if (lost_card)  // it goes on from the kept game: nothing meant for one start only
                for (const char* name : {"NTR_STATE_LOAD", "NTR_INPUT", "NTR_REPLAY", "NTR_REPLAY_AT", "NTR_REPLAY_GOAL"}) SDL_UnsetEnvironmentVariable(child_env, name);
        }
    }
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    if (child_env) SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, child_env);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    // A background process gets no output by default: the new game writes where this one did
    // (the launcher's game log), instead of nowhere.
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_Process* child = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (child_env) SDL_DestroyEnvironment(child_env);
    if (!child) {
        NTR_LOG("[host] cannot restart: %s\n", SDL_GetError());
        return;
    }
    SDL_DestroyProcess(child);
    if (lost_card) std::_Exit(0);
    if (!g_app.headless) shutdown_sdl();
    std::exit(0);
}

// What the train closes with: the save is written, this session ends like with Quit, and only the process stays.
void close_for_the_train() {
    memory_log_summary();
    flush_overlay_save();
    replay_finish(g_clock.frame);
    achievements_shutdown();
    card_flush();
    session_end("left by train");
    for (FILE** f : {&g_auto.bot_in, &g_auto.bot_out}) {
        if (*f) std::fclose(*f);
        *f = nullptr;
    }
    shutdown_runtime_workers();
    log_close();
    if (!g_app.headless) shutdown_sdl();
}

struct RideGame {
    std::vector<std::string> command;
    std::string stem;
};

// `own`: the game this process was, with what the player started it with.
SDL_Process* start_ride_game(const RideGame& game, const std::string& from, bool arrives, bool own) {
    SDL_Environment* env = SDL_CreateEnvironment(true);
    if (!env) return nullptr;
    // What was meant for one start only: a savestate, a test's inputs. And for one game only: its save, its settings.
    for (const char* name : {"NTR_RESET_PARAMETER", "NTR_STATE_LOAD", "NTR_INPUT", "NTR_REPLAY", "NTR_RECORD", "NTR_STATION_ARRIVES"})
        SDL_UnsetEnvironmentVariable(env, name);
    if (!own)
        for (const char* name : {"NTR_SAVE", "NTR_CONFIG", "NTR_GAME_FILES"}) SDL_UnsetEnvironmentVariable(env, name);
    SDL_SetEnvironmentVariable(env, "NTR_STATION_CHILD", "1", true);
    if (station_guest_on()) SDL_SetEnvironmentVariable(env, "NTR_STATION_GUEST", "1", true);
    SDL_SetEnvironmentVariable(env, "NTR_STATION_FROM", from.c_str(), true);
    SDL_SetEnvironmentVariable(env, "NTR_RESTART_EXIT_CODE", std::to_string(kStationRestartCode).c_str(), true);
    if (arrives) SDL_SetEnvironmentVariable(env, "NTR_STATION_ARRIVES", "1", true);
    std::vector<const char*> argv;
    for (const std::string& a : game.command) argv.push_back(a.c_str());
    argv.push_back(nullptr);
    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_INHERITED);
    SDL_Process* child = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    return child;
}

// The train leaves. A game the train itself started only says so with its exit code: the first one, which stays without
// a window, starts the two games in turn and ends with the last one's code, so the launcher follows one game.
void ride_away() {
    if (station_child()) {
        NTR_LOG("[station] back by the train\n");
        close_for_the_train();
        std::exit(kStationExitCode);
    }
    RideGame games[2];  // this one, the other one
    for (const std::string& a : g_app.command_line)
        if (a != "--benchmark") games[0].command.push_back(a);
    if (games[0].command.empty()) return;
    games[0].stem = file_stem();
    games[1] = {{station_other().exe, station_other().pak}, station_other().stem};
    int now = 1;
    SDL_Process* child = start_ride_game(games[now], games[0].stem, true, false);
    if (!child) {
        NTR_LOG("[station] %s did not start\n", games[now].stem.c_str());
        log_sdl_fallback_detail("station");
        return;
    }
    NTR_LOG("[station] the train leaves for %s\n", games[now].stem.c_str());
    close_for_the_train();
    for (;;) {
        int code = 0;
        while (!SDL_WaitProcess(child, false, &code)) {
            if (diag_termination_requested()) SDL_KillProcess(child, false);
            SDL_Delay(100);
        }
        SDL_DestroyProcess(child);
        if (diag_termination_requested() || (code != kStationExitCode && code != kStationRestartCode)) std::exit(code < 0 ? 1 : code);
        const bool rides = code == kStationExitCode;
        if (rides) now = 1 - now;
        child = start_ride_game(games[now], games[1 - now].stem, rides, now == 0);
        if (!child) std::exit(1);
    }
}

// The last picture, dimmed, behind the menu or the "Paused" text. Drawn without the logical
// presentation (apply_video_settings restores it afterwards).
void draw_dimmed_frame() {
    SDL_Renderer* r = g_video.renderer;
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    g_video.logical[2] = -1;
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(r, &ow, &oh);
    if (g_video.screen[0] && ow > 0 && oh > 0 && !draw_kept_page()) {
        int lw, lh;
        logical_size(lw, lh);
        if (lw > 0 && lh > 0) {
            float k = std::min(float(ow) / lw, float(oh) / lh);
            const bool integer = g_video.integer_scale &&
                                 (g_video.layout == Layout::Stacked || g_video.layout == Layout::SideBySide);
            if (integer && k >= 1.0f) k = std::floor(k);
            const float ox = integer ? std::floor((ow - lw * k) * 0.5f) : (ow - lw * k) * 0.5f;
            const float oy = integer ? std::floor((oh - lh * k) * 0.5f) : (oh - lh * k) * 0.5f;
            check_kept_match();
            draw_layout(ox, oy, k);
            draw_kept_match_picture();
        }
    }
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 170);
    SDL_RenderFillRect(r, nullptr);
}

// --- The Display page's preview -----------------------------------------------------------------
//
// The menu stands on a frame of the game: nothing runs, so its 3D polygons, its 2D and its textures
// are still where the frame left them. When a setting changes, that frame is drawn again, put in the
// screen textures (the game behind the menu follows too), and the screen with the 3D is drawn as the
// window would show it, at the same size, in a picture of its own. No picture is stored anywhere.

// Before the pause or the menu: one frame drawn whole with everything kept (it is asked for when the
// player asks for the menu, so the frames of the game never pay for it). A few frames at most, when
// the PC is late or a rewind is on: the menu then opens without a preview.
bool preview_ready() {
    constexpr int kMostFrames = 6;
    if (!g_preview.armed) {
        g_preview = {};
        g_preview.armed = true;
        gpu2d_keep_frame(true);
        return false;
    }
    return (gpu2d_frame_kept() && !host_light_frame()) || ++g_preview.waited >= kMostFrames;
}

void preview_end() {
    if (!g_preview.armed) return;
    if (g_preview.now) SDL_DestroyTexture(g_preview.now);
    if (g_preview.before) SDL_DestroyTexture(g_preview.before);
    g_preview = {};
    gpu2d_keep_frame(false);
}

// The menu opens (again, over the pause): the picture to compare with is the one of now.
void preview_restart() {
    if (g_preview.before) SDL_DestroyTexture(g_preview.before);
    g_preview.before = nullptr;
    g_preview.look.clear();
}

// The size the window shows a screen at (its largest place), in window pixels.
void preview_size(int which, int& w, int& h) {
    int ow = 0, oh = 0, lw = 0, lh = 0;
    SDL_GetRenderOutputSize(g_video.renderer, &ow, &oh);
    logical_size(lw, lh);
    if (g_video.free_shape) lw = ow, lh = oh;
    float k = lw > 0 && lh > 0 ? std::min(float(ow) / float(lw), float(oh) / float(lh)) : 1;
    if (g_video.integer_scale && k >= 1 && (g_video.layout == Layout::Stacked || g_video.layout == Layout::SideBySide))
        k = std::floor(k);  // as draw_dimmed_frame
    SDL_FRect best = {}, r;
    for (const bool twice : {false, true}) {
        if (screen_rect(which, r, twice) && r.h > best.h) best = r;
    }
    if (best.h <= 0) {  // not in this window: as large as it would go
        best = fit_rect({0, 0, float(ow), float(oh)}, screen_aspect(which));
        best.w /= k;
        best.h /= k;
    }
    w = std::max(1, int(std::lround(best.w * k)));
    h = std::max(1, int(std::lround(best.h * k)));
}

// What the pictures depend on.
std::string preview_look() {
    const Config& cfg = g_app.config;
    std::string look;
    for (const char* key : {"renderer", "supersampling", "smooth_textures", "filter", "hd_textures", "interface", "text_font", "post_aa"}) look += cfg.get("video", key) + "|";
    for (const char* key : {"color_filter", "color_strength", "reduce_flashes"}) look += cfg.get("accessibility", key) + "|";
    look += std::to_string(g_app.res_auto ? g_app.res.scale() : configured_3d_scale(cfg)) + "|" + native3d::refusal();
    return look;
}

// The frame drawn again and handed to the window; what it took goes to draw_ns.
bool preview_draw_frame() {
    static uint64_t since, took;
    since = SDL_GetTicksNS();
    native3d::measure_next();
    text_hd_window(sharp_text());
    text_hd_window_font(text_font_setting() == TextFont::Sharp);
    if (!gpu3d_draw_again() && gpu2d_shows_3d()) return false;
    const bool shown = gpu2d_show_again([](const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom,
                                           int bottom_scale, int bottom_margin) {
        took = SDL_GetTicksNS() - since;
        remember_last(top, top_scale, top_margin, bottom, bottom_scale, bottom_margin);
        take_window_text();
        upload_screens(top, top_scale, top_margin, bottom, bottom_scale, bottom_margin, true);
    });
    bool drew_3d = false;
    gpu_take_scaled_work(drew_3d);  // not the next frame's
    g_preview.draw_ns = !native3d::active() ? took : g_preview.has_3d ? native3d::frame_ns() : 0;
    return shown;
}

// Each picture of the menu, before it is drawn: draws the preview again when something changed.
void preview_tick() {
    if (!std::exchange(g_preview.asked, false) || !gpu2d_frame_kept()) return;
    DisplayPreview& p = g_preview;
    p.has_3d = gpu2d_shows_3d();
    p.which = p.has_3d ? (gpu2d_3d_on_top() ? 0 : 1) : g_video.free_shape && !g_video.phone ? overlay_main() : g_video.swap ? 0 : 1;
    int w, h;
    preview_size(p.which, w, h);
    const std::string look = preview_look();
    const bool same_size = w == p.w && h == p.h;
    if (look == p.look && same_size && p.now) return;
    const bool first = p.look.empty();
    p.look = look;
    if (!preview_draw_frame()) return;
    const uint64_t frame = g_clock.pacer.cycle_period();
    if (preview::too_heavy(p.draw_ns, frame) && !native3d::active()) {  // the first time also reads the textures again
        const uint64_t once = p.draw_ns;
        preview_draw_frame();
        p.draw_ns = std::min(p.draw_ns, once);
    }
    p.heavy = !g_app.res_auto && preview::too_heavy(p.draw_ns, frame);
    if (first) {
        p.first_look = look;
        const LastFrame& l = g_last;
        if (const uint32_t* pixels = p.has_3d ? native3d::pixels(l.pixels[p.which]) : nullptr) {
            const int scale = std::max(1, l.scale[p.which]);
            p.middle = preview::middle_of_3d(pixels, (kScreenWidth + 2 * l.margin[p.which]) * scale, kScreenHeight * scale, scale);
        }
    }
    // The picture until now is the one to compare with, when it was drawn with the first settings.
    if (!first && same_size && !p.before) std::swap(p.now, p.before);
    if (!same_size && p.before) {
        SDL_DestroyTexture(p.before);
        p.before = nullptr;
        p.first_look = look;
    }
    p.w = w;
    p.h = h;
    ensure_target(p.now, w, h, SDL_BLENDMODE_NONE);
    if (!p.now) return;
    invalidate_screen_caches();
    SDL_Renderer* r = g_video.renderer;
    SDL_Texture* old_target = SDL_GetRenderTarget(r);
    SDL_SetRenderTarget(r, p.now);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    draw_one(p.which, p.which, {0, 0, float(w), float(h)});
    SDL_SetRenderTarget(r, old_target);
    invalidate_screen_caches();
}

ui::SettingsOptions::Preview preview_for_menu() {
    g_preview.asked = true;
    ui::SettingsOptions::Preview out;
    const DisplayPreview& p = g_preview;
    out.available = gpu2d_frame_kept() && (p.look.empty() || p.now);
    out.now = p.now;
    out.before = p.look != p.first_look ? p.before : nullptr;
    out.w = p.w;
    out.h = p.h;
    out.x = p.middle.x;
    out.y = p.middle.y;
    out.has_3d = p.has_3d;
    out.heavy = p.heavy;
    out.ms = float(double(p.draw_ns) / 1e6);
    return out;
}

// Shows "paused" on the Discord profile for as long as it exists.
class DiscordPausedScope {
public:
    DiscordPausedScope() { discord_paused(true); }
    ~DiscordPausedScope() { discord_paused(false); }
    DiscordPausedScope(const DiscordPausedScope&) = delete;
    DiscordPausedScope& operator=(const DiscordPausedScope&) = delete;
};

// Keeps hardware vsync at 1 (60 fps) while paused or in the pause menu when gameplay uses a
// multi-refresh vsync interval (e.g. 2 at 60 Hz for fps_cap = 30); nests cleanly.
class MenuVsyncScope {
public:
    MenuVsyncScope() {
        if (g_video.menu_depth++ == 0 && g_video.renderer && g_video.vsync > 1)
            SDL_SetRenderVSync(g_video.renderer, 1);
    }
    ~MenuVsyncScope() {
        if (--g_video.menu_depth == 0 && g_video.renderer && g_video.vsync > 1)
            SDL_SetRenderVSync(g_video.renderer, g_video.vsync);
    }
    MenuVsyncScope(const MenuVsyncScope&) = delete;
    MenuVsyncScope& operator=(const MenuVsyncScope&) = delete;
};

// After the menu or the pause: what is held is read again from scratch (presses and releases
// went to the menu meanwhile).
void forget_held_keys() {
    g_in.down.clear();
    g_touch.pad.clear();
    g_in.quick_touch.clear();
    g_in.touching = false;
    g_in.touch_window = 0;
    forget_quick_presses();
    {
        const std::lock_guard lock(g_pad_holds_lock);
        g_pad_holds.hide_held();
    }
    refresh_input();
    lose_page_mouse();
}

// What the pause menu and the online menu show: the game, the pages, the settings' helpers.
ui::SettingsOptions menu_options() {
    ui::SettingsOptions opts;
    opts.on_change = settings_changed;
    opts.subtitle = std::string(game_version().title);
    if (const std::string place = discord_place(); !place.empty()) opts.subtitle += " \xC2\xB7 " + place;
    opts.extra_pages.push_back({L("Achievements"), "trophy", [] { ui::achievements_list(achievements(), g_video.renderer); }});
    // The match in progress or the last one, and the speedrun's splits (Solo, timer on).
    if (ui::MatchStatsView view; g_app.config.get_bool("ui", "match_stats") && match_stats_view(view)) {
        opts.extra_pages.push_back({L("Match"), "info", [] {
            ui::MatchStatsView v;
            match_stats_view(v);
            ui::match_stats_page(v);
        }});
    }
    if (!online_rules() && g_app.config.get_bool("ui", "speedrun_timer")) {
        opts.extra_pages.push_back({L("Speedrun"), "refresh", [] {
            if (ui::speedrun_page(speedrun_timer(), speedrun_file(),
                                  L("Hold L + R + Select for one second during play to start a new run.")))
                speedrun_restart();
        }});
    }
    opts.active_renderer = g_video.renderer_name;
#ifndef __ANDROID__
    // It stops the game for some fifteen seconds: not online.
    if (!g_app.headless && !online_rules()) opts.test_3d = [] { g_in.want_3d_test = true; };
#endif
    opts.themes = themes_offered();
    opts.pages = native_pages_exist();
    static const char* const trials = std::getenv("NTR_TRIALS");
    opts.trials = trials && *trials == '1';
    opts.native_3d_refused = [] { return *native3d::refusal() != 0; };
    opts.photo_available = photo_and_replays_on() && !online_rules();
    opts.replay_unavailable = replay_unavailable();
    opts.widescreen_shape = [] {
        return std::string(g_video.layout == Layout::Ultrawide  ? "21:9"
                           : g_video.layout == Layout::Wide     ? "16:9"
                           : g_video.layout == Layout::Wide1610 ? "16:10"
                                                                : "off");
    };
    opts.auto_3d_scale = [] { return g_app.res_auto ? g_app.res.scale() : 0; };
    opts.benchmark_status = [] {
        ui::SettingsOptions::BenchmarkUi b;
        b.available = !g_app.headless && !online_rules() && !g_app.env_scale_3d;
        b.running = g_app.benchmark.running();
        b.in_warmup = g_app.benchmark.in_warmup();
        b.completed = g_app.benchmark.completed();
        b.current_scale = g_app.benchmark.current_scale();
        b.phase_index = int(g_app.benchmark.current_phase_index()) + 1;
        b.total_phases = int(g_app.benchmark.total_phases());
        b.progress = float(g_app.benchmark.progress());
        if (b.completed) {
            const BenchmarkReport& rep = g_app.benchmark.report();
            b.recommended_scale = rep.recommended_scale;
            b.limited_3d = rep.observed_3d_frames == 0;
            if (const BenchmarkScaleStats* s = rep.find_scale(rep.recommended_scale)) {
                b.recommended_mean_ms = s->mean_ms;
                b.recommended_p95_ms = s->p95_ms;
            }
        }
        return b;
    };
    opts.benchmark_start = [] { start_benchmark(BenchmarkConfig::from_env(), true); };
    opts.benchmark_stop = [] { stop_benchmark(); };
    opts.benchmark_applied = [](int scale) {
        NTR_LOG("[bench] applied recommended 3D resolution: x%d\n", scale);
    };
    opts.mods = mods_settings();
    for (const std::string& name : mods_changing_files()) opts.state_mods += (opts.state_mods.empty() ? "" : ", ") + name;
    opts.game_settings = game_settings();
    opts.online = online_rules();  // online: savestates, mods, Restart... are not in the menu
    opts.save_refused = [] {
        card_retry_save();  // card_frame does not run in the menu
        return card_save_unwritten();
    };
    if (opts.trials && !opts.online) {  // hidden for now: the save of the other game is not read for nothing
        const StationReport r = station_report();
        opts.train = {r.news != StationNews::NoLine, r.news >= StationNews::NoSave, r.news >= StationNews::Closed,
                      r.news == StationNews::Ready, station_on(), station_failed(), station_forced(), r.to_ie2 ? "Inazuma Eleven 2" : "Inazuma Eleven"};
    }
    opts.match_duels = match_ai_duels_supported();
    opts.ground_marks = sky_has_ground();
    opts.match_difficulty = match_ai_supported() && !online_rules();  // off online: not shown there
    return opts;
}

void as_on_ds_forget_picture() {
    if (g_as_on_ds.before) SDL_DestroyTexture(std::exchange(g_as_on_ds.before, nullptr));
}

void as_on_ds_set(bool on) {
    if (g_as_on_ds.on == on) return;
    g_as_on_ds.on = on;
    NTR_LOG("[host] the picture %s (frame %llu)\n", on ? "as on the DS" : "as in the settings", (unsigned long long)g_clock.frame);
    apply_native_screens();
    apply_video_settings();
    if (g_app.env_scale_3d) gpu3d_set_scale(on ? 1 : int(env_number("NTR_3D_SCALE")));
    else apply_3d_scale(g_app.config);
}

// Before a frame's pictures reach the window: the one it still shows is kept, then the look changes.
void as_on_ds_tick() {
    const bool due = g_as_on_ds.at.erase(g_clock.frame) > 0;
    if (!std::exchange(g_as_on_ds.asked, false) && !due) return;
    if (g_app.benchmark.running() || g_replay.active || g_video.phone) return;
    as_on_ds_forget_picture();
    // window_surface has the DS's screens only, and both of them with a second window: there, no fade.
    const bool plain = !g_sub.window && !g_page.shown && !g_match.shown;
    if (SDL_Surface* shown = plain ? window_surface() : nullptr) {
        g_as_on_ds.before = SDL_CreateTextureFromSurface(g_video.renderer, shown);
        SDL_DestroySurface(shown);
    }
    if (g_as_on_ds.before) SDL_SetTextureBlendMode(g_as_on_ds.before, SDL_BLENDMODE_BLEND);
    g_as_on_ds.hold_until = g_clock.frame + 3;
    as_on_ds_set(!g_as_on_ds.on);
}

// The picture from before the change, over the whole window: whole at first, then gone in a third of a second.
void as_on_ds_draw() {
    constexpr uint64_t kFade = kSecondNs / 3;
    AsOnDs& a = g_as_on_ds;
    if (!a.before) return;
    const uint64_t now = SDL_GetTicksNS();
    if (g_clock.frame < a.hold_until) a.since = now;
    if (now - a.since >= kFade) return as_on_ds_forget_picture();
    SDL_Renderer* r = g_video.renderer;
    int w = 0, h = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    SDL_GetRenderLogicalPresentation(r, &w, &h, &mode);
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    SDL_SetTextureAlphaModFloat(a.before, 1 - float(now - a.since) / float(kFade));
    SDL_RenderTexture(r, a.before, nullptr, nullptr);
    SDL_SetRenderLogicalPresentation(r, w, h, mode);
}

// The pause menu. The game stays stopped inside host_present, so nothing advances (the
// emulated clock included) and the sound is paused. When opened over the pause
// (`over_pause`), closing it returns to the pause with the sound still off. Returns true
// when the game must run again anyway: a savestate save or load was chosen (it happens in
// the game's frame).
bool open_menu(bool over_pause = false) {
    if (online_rules()) {  // online there is no pause menu (the online menu, end_windowed_frame)
        g_in.want_menu = false;
        return false;
    }
    flush_overlay_save();
    g_in.want_menu = false;
    g_in.in_menu = true;
    as_on_ds_forget_picture();
    as_on_ds_set(false);  // the menu shows what its settings do
    if (g_sub.window && g_in.focus.secondary && !g_in.focus.primary) SDL_RaiseWindow(g_video.window);
    ensure_ui();
    if (!over_pause) keep_page();
    audio_pause();
    session_event("pause menu opened");
    DiscordPausedScope discord;
    MenuVsyncScope menu_vsync;
    ui::SettingsOptions opts = menu_options();
    opts.preview = preview_for_menu;
    opts.game_settings_changed = [&opts](const GameSettings& wanted) {
        opts.game_settings = wanted;
        game_settings_press(wanted);
    };
    preview_restart();
    // The slowdown offer, while it can be answered (and the resolution is still the one judged).
    if (g_app.slow_from && configured_3d_scale(g_app.config) == g_app.slow_from) {
        g_app.slow_notice = false;
        if (!g_app.slow_notice_since) g_app.slow_notice_since = SDL_GetTicksNS();
        opts.lower_3d.from = g_app.slow_from;
        opts.lower_3d.to = g_app.slow_to;
        opts.lower_3d.answer = slow_offer_answered;
    }
    // Saving or loading closes the menu; deleting a slot reads them again.
    auto read_slots = [] {
        std::vector<ui::StateSlot> out;
        for (int s = 1; s <= kStateSlots; s++) {
            ui::StateSlot slot;
            slot.text = savestate_describe(s);
            slot.loadable = !slot.text.empty() && std::isdigit(uint8_t(slot.text[0]));
            if (slot.loadable) {
                slot.thumbnail = savestate_thumbnail(s);
                slot.place = savestate_place(s);
            }
            out.push_back(std::move(slot));
        }
        return out;
    };
    std::vector<ui::StateSlot> slots = read_slots();
    int menu_frames = 0;  // for NTR_MENU_SHOT
    bool savestate_chosen = false;
    bool open = true;
    touch::MenuGesture phone_menu_gesture;
    touch::MenuPointer<std::pair<SDL_TouchID,SDL_FingerID>> phone_menu_pointer;
    const auto window = SDL_GetWindowID(g_video.window);
    auto pointer = [&](float px,float py) {
        SDL_Event e{};
        e.type=SDL_EVENT_MOUSE_MOTION; e.motion.windowID=window; e.motion.which=SDL_TOUCH_MOUSEID;
        e.motion.x=px; e.motion.y=py; ui::process_event(e);
    };
    auto click = [&](bool press,float px,float py) {
        pointer(px,py);
        SDL_Event e{};
        e.type=press ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        e.button.windowID=window; e.button.which=SDL_TOUCH_MOUSEID; e.button.button=SDL_BUTTON_LEFT;
        e.button.down=press; e.button.clicks=1; e.button.x=px; e.button.y=py;
        ui::process_event(e);
    };
    auto cancel_phone_menu = [&] {
        if (phone_menu_pointer.finish()) click(false,-1000.0f,-1000.0f);
    };
    auto phone_menu_event = [&](const SDL_Event &ev) {
        if (!g_video.phone) return false;
        // Suppress SDL's mouse synthesized from the same finger only in this menu.
        if (ev.type == SDL_EVENT_MOUSE_MOTION && ev.motion.which == SDL_TOUCH_MOUSEID) return true;
        if ((ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) && ev.button.which == SDL_TOUCH_MOUSEID) return true;
        if (ev.type != SDL_EVENT_FINGER_DOWN && ev.type != SDL_EVENT_FINGER_MOTION &&
            ev.type != SDL_EVENT_FINGER_UP && ev.type != SDL_EVENT_FINGER_CANCELED) return false;
        const auto id = std::pair{ev.tfinger.touchID,ev.tfinger.fingerID};
        const bool down = ev.type == SDL_EVENT_FINGER_DOWN, motion = ev.type == SDL_EVENT_FINGER_MOTION;
        const bool cancelled = ev.type == SDL_EVENT_FINGER_CANCELED;
        if (!phone_menu_pointer.accept(id, down, !g_app.background && g_in.focus.primary)) return true;
        int w=0,h=0;
        SDL_GetWindowSize(g_video.window,&w,&h);
        const float x=ev.tfinger.x*w, y=ev.tfinger.y*h;
        if (down) {
            phone_menu_gesture.begin(x,y); pointer(x,y);
        } else if (motion) {
            const auto prior=phone_menu_gesture.kind;
            const float short_side=float(std::min(w,h));
            const auto kind=phone_menu_gesture.move(x,y,std::max(7.0f,short_side*.017f));
            if (kind==touch::Gesture::Horizontal) {
                if (prior==touch::Gesture::Tap) {
                    click(true,phone_menu_gesture.start_x,phone_menu_gesture.start_y);
                    phone_menu_pointer.press();
                }
                pointer(x,y);
            } else if (kind==touch::Gesture::Vertical) {
                pointer(x,y);
                SDL_Event e{};
                e.type=SDL_EVENT_MOUSE_WHEEL; e.wheel.windowID=window; e.wheel.which=SDL_TOUCH_MOUSEID;
                e.wheel.y=phone_menu_gesture.scroll(y,short_side*.09f);
                e.wheel.direction=SDL_MOUSEWHEEL_NORMAL; e.wheel.mouse_x=x; e.wheel.mouse_y=y;
                ui::process_event(e);
            }
        } else {
            const bool release = phone_menu_pointer.finish();
            if (!cancelled && phone_menu_gesture.kind==touch::Gesture::Tap) {
                click(true,x,y); click(false,x,y);
            } else if (release) {
                click(false,cancelled?-1000.0f:x,cancelled?-1000.0f:y);
            }
        }
        return true;
    };
    while (open) {
        if (diag_termination_requested()) quit("terminated by signal");
        g_auto.menu_frame++;
        drive_virtual_pad();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) quit("closed the window");
            if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (g_sub.window && ev.window.windowID == g_sub.id) {
                    dismiss_second_window();
                    continue;
                }
                if (g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) quit("closed the window");
            }
            ui::track_input_device(ev);
            if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED) gamepad_hotplug(ev);
            track_focus(ev);
            track_audio_device(ev);
            if (g_video.phone && ((ev.type == SDL_EVENT_WINDOW_FOCUS_LOST || ev.type == SDL_EVENT_WINDOW_RESIZED ||
                                   ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || ev.type == SDL_EVENT_WINDOW_SAFE_AREA_CHANGED) &&
                                  ev.window.windowID == window)) cancel_phone_menu();
            if (ev.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED &&
                (!g_video.window || ev.window.windowID == SDL_GetWindowID(g_video.window))) {
                display_changed();
            } else if (ev.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED ||
                       ev.type == SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED) {
                display_changed();
            }
            const bool bindable = ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
                                  ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION;
            if (ev.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
                // The game runs again for the suspend state (handle_events stops reading).
                cancel_phone_menu();
                enter_background();
                savestate_chosen = true;
                open = false;
                break;
            }
            if (ui::capturing() && bindable) {
                ui::capture_event(ev);  // the menu is waiting for a new binding
            } else if (event_is(ev, kBindMenu) || is_back_button(ev)) {
                if (!ui::close_list()) open = false;
            } else if (!is_second_window_ui_event(ev) && !phone_menu_event(ev)) {
                ui::process_event(ev);
            }
        }
        diag_frame(g_clock.frame);  // paused is not hung: keep the watchdog quiet
        preview_tick();
        draw_dimmed_frame();
        ui::begin_frame();
        int slot = g_in.slot;
        const ui::PauseAction act = ui::pause_menu(g_app.config, g_app.config_path, opts, slots, slot);
        ui::end_frame(g_video.renderer);
        static const int shot_after = std::getenv("NTR_MENU_SHOT_AFTER") ? std::max(1, int(env_number("NTR_MENU_SHOT_AFTER"))) : 8;
        if (!g_auto.menu_shot_path.empty() && ++menu_frames == shot_after) {
            if (SDL_Surface* s = read_window(g_video.renderer)) {
                if (!SDL_SavePNG(s, g_auto.menu_shot_path.c_str())) NTR_LOG("[host] cannot write %s\n", g_auto.menu_shot_path.c_str());
                SDL_DestroySurface(s);
            }
            quit("menu shot taken");
        }
        draw_second_window(true);
        present(g_video.renderer);
        switch (act) {
            case ui::PauseAction::Resume:
                open = false;
                break;
            case ui::PauseAction::SaveState:
            case ui::PauseAction::LoadState:
                if (online_rules()) break;  // not in the online menu (fair play)
                savestate_chosen = true;
                g_in.slot = slot;  // the shortcuts continue with that slot
                if (act == ui::PauseAction::SaveState) savestate_request_save(slot);
                else savestate_request_load(slot);
                open = false;
                break;
            case ui::PauseAction::DeleteState:
                if (!savestate_delete(slot)) toast(L("Could not erase slot ") + std::to_string(slot));
                session_event("savestate slot %d deleted", slot);
                slots = read_slots();
                break;
            case ui::PauseAction::Restart:
                if (online_rules()) {  // not in the online menu: the session would be left behind
                    fair_play_blocked(online::FairPlayLock::Restart);
                    break;
                }
                relaunch();
                break;
            case ui::PauseAction::Quit:
                quit("quit from the menu");
                break;
            case ui::PauseAction::PhotoMode:  // on the next frame of polygons
                photo_request();
                savestate_chosen = true;  // the game runs that frame
                open = false;
                break;
            case ui::PauseAction::GoalReplay:
                g_replay.want = true;
                savestate_chosen = true;
                open = false;
                break;
            default:
                break;
        }
        if (card_lost()) {  // the game runs again to be kept, and comes back with the menu open
            g_card.stopped = savestate_chosen = true;
            open = false;
        }
        idle_wait();
    }
    cancel_phone_menu();
    g_in.in_menu = false;
    // The slowdown question was on screen and the menu closed without an answer: kept.
    if (opts.lower_3d.to && g_app.slow_from) slow_offer_answered(false);
    g_auto.menu_frame = 0;
    config_keep_copy(g_app.config_path);
    drive_virtual_pad();  // the menu's presses are released
    apply_video_settings();
    forget_held_keys();
    const bool must_run = savestate_chosen || g_app.benchmark.running();
    if (over_pause && !must_run) {
        session_event("pause menu closed; still paused");
        return false;
    }
    if (!g_app.background) audio_resume();
    restart_pacing();
    restart_fps();
    session_event("game resumed");
    return must_run;
}

// The name of what resumes from the pause, for the hint: the first key bound to `pause`,
// else its first gamepad button.
std::string resume_input_name() {
    for (const KeyBind& k : g_in.keys) {
        if (k.bind == kBindPause) return SDL_GetKeyName(SDL_GetKeyFromScancode(k.key, SDL_KMOD_NONE, false));
    }
    for (const PadBind& p : g_in.pad) {
        if (p.bind != kBindPause || p.button == SDL_GAMEPAD_BUTTON_INVALID) continue;
        if (const char* name = SDL_GetGamepadStringForButton(SDL_GamepadButton(p.button))) return name;
    }
    return "pause";
}

// The centered "Paused" title with its hint, drawn with ImGui over the dimmed frame.
void draw_pause_label() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* draw = ImGui::GetForegroundDrawList();
    const char* title = L("Paused");
    const float size = std::max(32.0f, vp->Size.y / 12);
    ImFont* bold = ui::bold_font();
    const ImVec2 tsize = bold->CalcTextSizeA(size, FLT_MAX, 0, title);
    const ImVec2 at(vp->Pos.x + (vp->Size.x - tsize.x) / 2, vp->Pos.y + (vp->Size.y - tsize.y) / 2);
    draw->AddText(bold, size, ImVec2(at.x + 3, at.y + 3), IM_COL32(0, 0, 0, 160), title);
    draw->AddText(bold, size, at, IM_COL32_WHITE, title);
    const std::string hint = L("Press ") + resume_input_name() + L(" to resume");
    const float hint_size = std::clamp(vp->Size.y / 36.0f, 14.0f, 40.0f);
    ImFont* regular = ImGui::GetFont();
    const ImVec2 hsize = regular->CalcTextSizeA(hint_size, FLT_MAX, 0, hint.c_str());
    draw->AddText(regular, hint_size, ImVec2(vp->Pos.x + (vp->Size.x - hsize.x) / 2, at.y + tsize.y + 8),
                  IM_COL32(220, 220, 230, 220), hint.c_str());
}

// ===========================================================================================
// Photo mode and goal replays (photo_camera.h, docs/features/PHOTO-REPLAY.md)
// ===========================================================================================

// The shortcut or the menu: photo mode opens on the next frame of 3D polygons kept for it.
void photo_request() {
    if (online_rules() || g_photo.open) return;
    g_photo.want = true;
    g_photo.waited = 0;
    g_photo.asked_generation = gpu3d_photo_generation();
    gpu3d_photo_arm(true);
}

int photo_size_setting() { return g_app.config.get_int("photo", "size", 1, 4); }

// The photo's scale: `size` times the 3D resolution, x16 at most.
int photo_save_scale() { return std::clamp(std::max(1, gpu3d_scale()) * photo_size_setting(), 1, 16); }

void photo_reset_view() {
    const bool hide_flat = g_photo.view.hide_flat;
    g_photo.view = PhotoView{};
    g_photo.view.hide_flat = hide_flat;
    g_photo.dirty = true;
}

// Draws the kept frame again through the free camera, at the 3D resolution, for the screen.
void photo_refresh_preview() {
    if (!g_photo.dirty) return;
    g_photo.dirty = false;
    if (!gpu3d_photo_render(g_photo.view, std::max(1, gpu3d_scale()), g_photo.pixels, g_photo.width, g_photo.height))
        return;
    photo_apply_look(g_photo.pixels.data(), g_photo.width, g_photo.height, g_photo.look);
    if (g_app.headless || !g_video.renderer) return;
    if (!g_photo.texture || g_photo.tex_w != g_photo.width || g_photo.tex_h != g_photo.height) {
        if (g_photo.texture) SDL_DestroyTexture(g_photo.texture);
        g_photo.texture = SDL_CreateTexture(g_video.renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                                            g_photo.width, g_photo.height);
        if (g_photo.texture) SDL_SetTextureScaleMode(g_photo.texture, SDL_SCALEMODE_LINEAR);
        g_photo.tex_w = g_photo.width;
        g_photo.tex_h = g_photo.height;
    }
    if (g_photo.texture) SDL_UpdateTexture(g_photo.texture, nullptr, g_photo.pixels.data(), g_photo.width * 4);
}

// The photo over the whole window (the touch screen under it when chosen), without the logical
// presentation of the layouts.
void photo_draw_view() {
    SDL_Renderer* r = g_video.renderer;
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    g_video.logical[2] = -1;
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(r, &ow, &oh);
    if (!g_photo.texture || ow <= 0 || oh <= 0) return;
    const float pw = float(g_photo.width), ph = float(g_photo.height);
    const bool bottom = g_photo.show_bottom && g_video.screen[1];
    const float bh = bottom ? ph * 0.5f : 0;  // the touch screen at half the photo's height
    const float bw = bottom ? bh * float(last_width(1)) / float(kScreenHeight) : 0;
    const float k = std::min(float(ow) / pw, float(oh) / (ph + bh));
    const float x = (float(ow) - pw * k) / 2, y = (float(oh) - (ph + bh) * k) / 2;
    const SDL_FRect photo = {x, y, pw * k, ph * k};
    SDL_RenderTexture(r, g_photo.texture, nullptr, &photo);
    if (bottom) {
        const SDL_FRect touch = {(float(ow) - bw * k) / 2, y + ph * k, bw * k, bh * k};
        SDL_RenderTexture(r, g_video.screen[1], nullptr, &touch);
        draw_fade_veil(r, 1, touch);
    }
}

// Saves the photo (the free camera's view at photo_save_scale, with the look, and the touch
// screen under it when chosen) as a PNG; `path` empty: <screenshots>/<stem>-photo-<date>.png.
bool photo_save(std::string path) {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
    const int scale = photo_save_scale();
    if (!gpu3d_photo_render(g_photo.view, scale, px, w, h)) return false;
    photo_apply_look(px.data(), w, h, g_photo.look);
    const bool bottom = g_photo.show_bottom && g_last.pixels[1];
    const int bh = bottom ? h / 2 : 0;
    const int bw = bottom ? bh * last_width(1) / kScreenHeight : 0;
    SDL_Surface* s = SDL_CreateSurface(w, h + bh, SDL_PIXELFORMAT_XRGB8888);
    if (!s) return false;
    SDL_FillSurfaceRect(s, nullptr, 0);
    for (int y = 0; y < h; y++) {
        std::memcpy(static_cast<uint8_t*>(s->pixels) + size_t(y) * size_t(s->pitch), px.data() + size_t(y) * size_t(w),
                    size_t(w) * 4);
    }
    if (bottom) paint_screen(s, 1, {(w - bw) / 2, h, bw, bh});
    if (path.empty()) {
        std::error_code ec;
        const std::filesystem::path dir = fs_path(host_shots_path());
        std::filesystem::create_directories(dir, ec);
        const std::time_t now = std::time(nullptr);
        char stamp[32];
        std::strftime(stamp, sizeof stamp, "-photo-%Y%m%d-%H%M%S", std::localtime(&now));
        std::string base = file_stem() + std::string(stamp);
        for (int n = 2; std::filesystem::exists(dir / (base + ".png"), ec); n++) {
            base = file_stem() + std::string(stamp) + "-" + std::to_string(n);
        }
        path = utf8_string(dir / (base + ".png"));
    }
    const bool ok = SDL_SavePNG(s, path.c_str());
    SDL_DestroySurface(s);
    if (ok) {
        NTR_LOG("[photo] %dx%d saved to %s\n", w, h + bh, path.c_str());
    } else {
        NTR_LOG("[photo] cannot write %s\n", path.c_str());
        log_sdl_fallback_detail("photo");
    }
    return ok;
}

// The free camera's controls that act once: mouse drags and the wheel (when the panel does not
// have the mouse). True when the event was the camera's.
bool photo_camera_event(const SDL_Event& ev) {
    const bool panel_mouse = g_photo.open && !g_photo.hide_panel && ImGui::GetCurrentContext() &&
                             ImGui::GetIO().WantCaptureMouse;
    switch (ev.type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (panel_mouse) return false;
            if (ev.button.button == SDL_BUTTON_LEFT) g_photo.orbiting = true;
            if (ev.button.button == SDL_BUTTON_RIGHT || ev.button.button == SDL_BUTTON_MIDDLE) g_photo.panning = true;
            return true;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (ev.button.button == SDL_BUTTON_LEFT) g_photo.orbiting = false;
            if (ev.button.button == SDL_BUTTON_RIGHT || ev.button.button == SDL_BUTTON_MIDDLE) g_photo.panning = false;
            return true;
        case SDL_EVENT_MOUSE_MOTION:
            if (g_photo.orbiting) {
                g_photo.view.yaw += ev.motion.xrel * 0.006f;
                g_photo.view.pitch = std::clamp(g_photo.view.pitch + ev.motion.yrel * 0.006f, -kPhotoMaxPitch, kPhotoMaxPitch);
                g_photo.dirty = true;
            } else if (g_photo.panning) {
                g_photo.view.pan_x -= ev.motion.xrel * 0.0025f / g_photo.view.zoom;
                g_photo.view.pan_y += ev.motion.yrel * 0.0025f / g_photo.view.zoom;
                g_photo.dirty = true;
            }
            return true;
        case SDL_EVENT_MOUSE_WHEEL:
            if (panel_mouse) return false;
            if (SDL_GetModState() & SDL_KMOD_SHIFT) {
                g_photo.view.zoom = std::clamp(g_photo.view.zoom * std::pow(1.12f, ev.wheel.y), kPhotoMinZoom, kPhotoMaxZoom);
            } else {
                g_photo.view.dolly = std::clamp(g_photo.view.dolly + ev.wheel.y * 0.06f, -4.0f, 0.95f);
            }
            g_photo.dirty = true;
            return true;
        default:
            return false;
    }
}

// The free camera's held controls, by time: keys (by place: W A S D turn, Q E roll, R F move
// forward and back, the arrows pan, Page Up / Page Down zoom) and every gamepad (left stick
// turns, right stick pans, triggers move, shoulders zoom, the pad's left and right roll).
void photo_camera_tick() {
    const uint64_t now = SDL_GetTicksNS();
    const float dt = g_photo.last_tick ? std::min(0.1f, float(now - g_photo.last_tick) / 1e9f) : 0.0f;
    g_photo.last_tick = now;
    if (dt <= 0 || (g_video.phone && !g_in.focus.primary)) return;
    float yaw = 0, pitch = 0, roll = 0, dolly = 0, px = 0, py = 0, zoom = 0;
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (keys && !(ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput)) {
        yaw += float(keys[SDL_SCANCODE_D]) - float(keys[SDL_SCANCODE_A]);
        pitch += float(keys[SDL_SCANCODE_S]) - float(keys[SDL_SCANCODE_W]);
        roll += float(keys[SDL_SCANCODE_E]) - float(keys[SDL_SCANCODE_Q]);
        dolly += float(keys[SDL_SCANCODE_R]) - float(keys[SDL_SCANCODE_F]);
        px += float(keys[SDL_SCANCODE_RIGHT]) - float(keys[SDL_SCANCODE_LEFT]);
        py += float(keys[SDL_SCANCODE_UP]) - float(keys[SDL_SCANCODE_DOWN]);
        zoom += float(keys[SDL_SCANCODE_PAGEUP]) - float(keys[SDL_SCANCODE_PAGEDOWN]);
    }
    auto axis = [](SDL_Gamepad* pad, SDL_GamepadAxis a) {
        const float v = SDL_GetGamepadAxis(pad, a) / 32767.0f;
        return std::fabs(v) < 0.18f ? 0.0f : v;
    };
    for (SDL_Gamepad* pad : g_in.gamepads) {
        yaw += axis(pad, SDL_GAMEPAD_AXIS_LEFTX);
        pitch += axis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        px += axis(pad, SDL_GAMEPAD_AXIS_RIGHTX);
        py -= axis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
        dolly += axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) - axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        zoom += float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) -
                float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER));
        roll += float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) -
                float(SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT));
    }
    if (yaw == 0 && pitch == 0 && roll == 0 && dolly == 0 && px == 0 && py == 0 && zoom == 0) return;
    PhotoView& v = g_photo.view;
    v.yaw += yaw * 1.4f * dt;
    v.pitch = std::clamp(v.pitch + pitch * 1.0f * dt, -kPhotoMaxPitch, kPhotoMaxPitch);
    v.roll = std::clamp(v.roll + roll * 0.8f * dt, -0.8f, 0.8f);
    v.dolly = std::clamp(v.dolly + dolly * 0.6f * dt, -4.0f, 0.95f);
    v.pan_x += px * 0.5f * dt / v.zoom;
    v.pan_y += py * 0.5f * dt / v.zoom;
    v.zoom = std::clamp(v.zoom * std::pow(2.0f, zoom * dt), kPhotoMinZoom, kPhotoMaxZoom);
    g_photo.dirty = true;
}

// The controls, for the panel and the replay's notice (translated).
std::string photo_keys_text() {
    return std::string(L("Mouse: drag to turn, right-drag to pan, wheel to move (Shift: zoom)")) + "\n" +
           L("Keys: W A S D turn, R F move, Q E tilt, arrows pan, Page Up / Page Down zoom") + "\n" +
           L("Gamepad: sticks turn and pan, triggers move, LB / RB zoom, A save, Y reset, X panel, B back") + "\n" +
           L("Enter: save · Backspace: reset · H: hide the panel · B: touch screen · Esc: back");
}

// Photo mode: the game stays stopped while the player moves the camera around the last 3D frame,
// tunes the look and saves PNGs. Esc, B / Circle or the photo shortcut goes back.
void run_photo() {
    if (gpu3d_photo_polygons() == 0) return;
    flush_overlay_save();
    ensure_ui();
    audio_pause();
    session_event("photo mode");
    DiscordPausedScope discord;
    MenuVsyncScope menu_vsync;
    NTR_LOG("[photo] open at frame %llu (%zu polygons)\n", (unsigned long long)g_clock.frame, gpu3d_photo_polygons());
    g_photo.open = true;
    g_photo.dirty = true;
    g_photo.last_tick = 0;
    g_photo.orbiting = g_photo.panning = false;
    bool open = true;
    while (open) {
        if (diag_termination_requested()) quit("terminated by signal");
        SDL_Event ev;
        bool save = false;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) quit("closed the window");
            if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (g_sub.window && ev.window.windowID == g_sub.id) {
                    dismiss_second_window();
                    continue;
                }
                if (g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) quit("closed the window");
            }
            ui::track_input_device(ev);
            if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED) gamepad_hotplug(ev);
            track_focus(ev);
            track_audio_device(ev);
            if (g_video.phone && ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                cancel_photo_input();
                save = false;
            }
            if (ev.type == SDL_EVENT_TERMINATING) quit("Android activity terminated");
            if (ev.type == SDL_EVENT_WILL_ENTER_BACKGROUND || (g_replay.active && ev.type == SDL_EVENT_DID_ENTER_BACKGROUND)) {
                const bool replaying = g_replay.active;
                save = false;
                enter_background();
                // A normal photo leaves for the suspend slot, as before. A
                // photo of a replay remains held until the activity returns.
                if (replaying) continue;
                open = false;
                break;
            }
            if (g_video.phone && !g_in.focus.primary) {
                if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) ui::process_event(ev);
                continue;
            }
            if (!is_second_window_ui_event(ev)) ui::process_event(ev);
            if (event_is(ev, kBindPhoto) || is_back_button(ev) ||
                (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == kMenuTogether) ||
                (ev.type == SDL_EVENT_KEY_DOWN && ev.key.scancode == SDL_SCANCODE_ESCAPE) ||
                (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == SDL_GAMEPAD_BUTTON_EAST)) {
                open = false;
                continue;
            }
            if (event_is(ev, kBindFullscreen)) flip_fullscreen();
            if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat && !ImGui::GetIO().WantTextInput) {
                switch (ev.key.scancode) {
                    case SDL_SCANCODE_RETURN:
                    case SDL_SCANCODE_KP_ENTER:
                    case SDL_SCANCODE_F12: save = true; break;
                    case SDL_SCANCODE_BACKSPACE: photo_reset_view(); break;
                    case SDL_SCANCODE_H: g_photo.hide_panel = !g_photo.hide_panel; break;
                    case SDL_SCANCODE_B: g_photo.show_bottom = !g_photo.show_bottom; break;
                    case SDL_SCANCODE_T:
                        g_photo.look.tone = (g_photo.look.tone + 1) % 5;
                        g_photo.dirty = true;
                        break;
                    default: break;
                }
            }
            if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                switch (ev.gbutton.button) {
                    case SDL_GAMEPAD_BUTTON_SOUTH: save = true; break;
                    case SDL_GAMEPAD_BUTTON_NORTH: photo_reset_view(); break;
                    case SDL_GAMEPAD_BUTTON_WEST: g_photo.hide_panel = !g_photo.hide_panel; break;
                    case SDL_GAMEPAD_BUTTON_BACK: g_photo.show_bottom = !g_photo.show_bottom; break;
                    default: break;
                }
            }
            photo_camera_event(ev);
        }
        diag_frame(g_clock.frame);  // stopped is not hung: keep the watchdog quiet
        if (!open) break;
        photo_camera_tick();
        photo_refresh_preview();
        photo_draw_view();
        ui::begin_frame();
        if (!g_photo.hide_panel) {
            ui::PhotoPanelData d;
            d.zoom = g_photo.view.zoom;
            d.roll_deg = g_photo.view.roll * 57.29578f;
            d.contrast = g_photo.look.contrast;
            d.saturation = g_photo.look.saturation;
            d.brightness = g_photo.look.brightness;
            d.vignette = g_photo.look.vignette;
            d.tone = g_photo.look.tone;
            d.show_bottom = g_photo.show_bottom;
            d.hide_flat = g_photo.view.hide_flat;
            d.size = photo_size_setting();
            d.out_w = g_photo.width / std::max(1, gpu3d_scale()) * photo_save_scale();
            d.out_h = g_photo.height / std::max(1, gpu3d_scale()) * photo_save_scale();
            d.keys = photo_keys_text();
            const ui::PhotoPanelAction act = ui::photo_panel(d);
            const bool look_changed = d.contrast != g_photo.look.contrast || d.saturation != g_photo.look.saturation ||
                                      d.brightness != g_photo.look.brightness || d.vignette != g_photo.look.vignette ||
                                      d.tone != g_photo.look.tone;
            const bool view_changed = d.zoom != g_photo.view.zoom || d.roll_deg != g_photo.view.roll * 57.29578f ||
                                      d.hide_flat != g_photo.view.hide_flat;
            g_photo.look.contrast = d.contrast;
            g_photo.look.saturation = d.saturation;
            g_photo.look.brightness = d.brightness;
            g_photo.look.vignette = d.vignette;
            g_photo.look.tone = d.tone;
            if (view_changed) {
                g_photo.view.zoom = d.zoom;
                g_photo.view.roll = d.roll_deg / 57.29578f;
                g_photo.view.hide_flat = d.hide_flat;
            }
            g_photo.show_bottom = d.show_bottom;
            if (d.size != photo_size_setting()) {
                g_app.config.set("photo", "size", std::to_string(d.size));
                if (!g_app.config_path.empty()) config_save(g_app.config_path, g_app.config);
            }
            g_photo.dirty |= look_changed || view_changed;
            if (act == ui::PhotoPanelAction::Save) save = true;
            if (act == ui::PhotoPanelAction::Reset) photo_reset_view();
            if (act == ui::PhotoPanelAction::Close) open = false;
        }
        draw_toast();
        ui::end_frame(g_video.renderer);
        if (save) {
            if (photo_save("")) toast(L("Photo saved in the screenshots folder"));
            else toast(L("Could not save the photo"));
        }
        present(g_video.renderer);
        if (card_lost()) {
            g_card.stopped = !g_replay.active;
            open = false;
        }
        idle_wait();
    }
    g_photo.open = false;
    g_photo.orbiting = g_photo.panning = false;
    if (!g_replay.active) gpu3d_photo_arm(false);  // a replay keeps it for its free camera
    apply_video_settings();
    if (!g_app.background) audio_resume();
    forget_held_keys();
    restart_pacing();
    session_event("photo mode closed");
}

// After each frame: photo mode when asked for and a frame of polygons came, or the test photo.
void photo_frame() {
    if (!photo_and_replays_on()) return;
    if (g_photo.auto_frame && g_clock.frame == g_photo.auto_frame) photo_request();
    if (!g_photo.want) return;
    if (online_rules()) {
        g_photo.want = false;
        if (!g_replay.active) gpu3d_photo_arm(false);
        return;
    }
    if (gpu3d_photo_generation() == g_photo.asked_generation || gpu3d_photo_polygons() == 0) {
        if (++g_photo.waited > 30) {  // half a second without 3D: nothing to take
            g_photo.want = false;
            if (!g_replay.active) gpu3d_photo_arm(false);
            NTR_LOG("[photo] no 3D picture at frame %llu\n", (unsigned long long)g_clock.frame);
            toast(L("Photo mode: no 3D scene on screen right now"));
        }
        return;
    }
    g_photo.want = false;
    if (!g_photo.auto_path.empty()) {  // tests: the photo of NTR_PHOTO_* without a window
        if (const char* yaw = SDL_getenv("NTR_PHOTO_YAW")) g_photo.view.yaw = float(std::atof(yaw) * kPhotoPi / 180.0);
        // NTR_PHOTO_VIEW=yaw,pitch,roll (degrees),dolly,zoom,contrast,vignette,tone: the whole view.
        if (const char* v = SDL_getenv("NTR_PHOTO_VIEW")) {
            float yaw = 0, pitch = 0, roll = 0, dolly = 0, zoom = 1, contrast = 1, vignette = 0;
            int tone = 0;
            std::sscanf(v, "%f,%f,%f,%f,%f,%f,%f,%d", &yaw, &pitch, &roll, &dolly, &zoom, &contrast, &vignette, &tone);
            const float rad = float(kPhotoPi / 180.0);
            g_photo.view.yaw = yaw * rad;
            g_photo.view.pitch = std::clamp(pitch * rad, -kPhotoMaxPitch, kPhotoMaxPitch);
            g_photo.view.roll = roll * rad;
            g_photo.view.dolly = dolly;
            g_photo.view.zoom = std::clamp(zoom, kPhotoMinZoom, kPhotoMaxZoom);
            g_photo.look.contrast = contrast;
            g_photo.look.vignette = vignette;
            g_photo.look.tone = tone;
        }
        photo_save(g_photo.auto_path);
        g_photo.view = PhotoView{};
        g_photo.look = PhotoLook{};
        gpu3d_photo_arm(false);
        return;
    }
    if (g_app.headless) return;
    run_photo();
}

// --- goal replays ----------------------------------------------------------------------------

// The input logged for a game frame (the last one before it when missing).
ReplayInput replay_input_at(uint64_t frame) {
    const auto& in = g_replay.inputs;
    auto it = std::upper_bound(in.begin(), in.end(), frame,
                               [](uint64_t f, const std::pair<uint64_t, ReplayInput>& e) { return f < e.first; });
    if (it == in.begin()) return {};
    return std::prev(it)->second;
}

// What makes a replay impossible now, translated; "" when it can start.
std::string replay_unavailable() {
    if (online_rules()) return L("Not online");
    if (!rewind_enabled()) return L("Needs rewind (Game page)");
    if (!g_replay.goal_frame) return L("No goal yet in this match");
    return "";
}

float replay_speed_setting() {
    const int pct = g_app.config.get_int("photo", "replay_speed", 25, 100);
    return pct >= 100 ? 1.0f : pct >= 50 ? 0.5f : 0.25f;
}

// Goes back to a rewind state about replay_seconds before the last goal and lets the game run
// again from there, with the inputs of then, until a little after the goal.
bool replay_start() {
    const std::string why = replay_unavailable();
    if (!why.empty()) {
        NTR_LOG("[replay] not started (%s)\n", g_replay.goal_frame ? "rewind is off" : "no goal yet");
        toast(why);
        return false;
    }
    const uint64_t seconds = uint64_t(g_app.config.get_int("photo", "replay_seconds", 4, 15));
    const uint64_t goal = g_replay.goal_frame;
    // From two seconds before the shot at the latest: its film can last longer than `seconds`.
    const auto before = [](uint64_t frame, uint64_t frames) { return frame > frames ? frame - frames : 0; };
    uint64_t lowest = std::min(before(goal, seconds * 60), before(g_replay.goal_shot, 120));
    if (!g_replay.inputs.empty()) lowest = std::max(lowest, g_replay.inputs.front().first);
    uint64_t start = 0;
    bool found = false;
    const std::vector<uint64_t> tags = rewind_tags();
    for (uint64_t t : tags) {
        if (t >= lowest && t < goal) {
            start = t;
            found = true;
            break;
        }
    }
    if (!found) {
        NTR_LOG("[replay] not started: no rewind state before the goal\n");
        toast(L("This goal is too far back to watch again"));
        return false;
    }
    constexpr int kSyncEvery = 60;
    g_replay.syncs.clear();
    uint64_t last = start;
    for (uint64_t t : tags) {
        if (t > start && t - last >= uint64_t(kSyncEvery)) {
            g_replay.syncs.push_back(t);
            last = t;
        }
    }
    if (!goal_replay_request_begin(start, kSyncEvery)) {
        toast(L("The replay cannot start now"));
        return false;
    }
    g_replay.active = true;
    g_replay.begun = false;
    g_replay.ending = false;
    g_replay.paused = false;
    g_replay.free_cam = false;
    g_replay.speed = replay_speed_setting();
    g_replay.frame = start;
    g_replay.end = std::min(g_replay.game_frame, goal + 150);  // two and a half seconds after it
    g_replay.back_frame = g_replay.game_frame;
    g_replay.now = replay_input_at(start);
    g_replay.offer_until = 0;
    gpu3d_photo_arm(true);  // for the free camera
    replay_finish(g_clock.frame);  // the session recording cannot be replayed from boot any more
    fade_out_audio_queue();
    session_event("goal replay");
    NTR_LOG("[replay] goal replay from game frame %llu to %llu (goal at %llu)\n", (unsigned long long)start,
            (unsigned long long)g_replay.end, (unsigned long long)goal);
    return true;
}

// The replay is over (or could not start): the game goes on from where it was.
void replay_finished() {
    g_replay.active = false;
    g_replay.ending = false;
    g_replay.free_cam = false;
    g_replay.paused = false;
    g_replay.game_frame = g_replay.back_frame;
    g_replay.now = {};
    if (!g_photo.open && !g_photo.want) gpu3d_photo_arm(false);
    restart_audio_queue();
    restart_pacing();
    if (!g_app.headless) {
        apply_video_settings();
        forget_held_keys();
    }
    session_event("goal replay over");
}

void replay_end() {
    if (!g_replay.active || g_replay.ending) return;
    goal_replay_request_end();
    g_replay.ending = true;
}

void start_again_without_loss() {
    const int times = card_loss::in_a_row(g_card.before.times, SDL_GetTicks());
    std::ofstream(fs_path(card_loss_file()), std::ios::binary) << card_loss::text_of({times, g_card.stopped}, std::time(nullptr));
    relaunch(std::nullopt, true);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, window_title().c_str(), L("The graphics card stopped answering: the game had to start again."), nullptr);
    std::_Exit(1);
}

// Each frame: the game that lost the graphics card is kept, then the program starts again; and the start after that
// says what happened. `jumped`: a kept state has just been loaded.
void card_loss_tick(bool jumped) {
    if (g_app.headless) return;
    if (!g_card.told && (jumped || g_clock.frame > 60)) {
        g_card.told = true;
        toast(!jumped ? L("The graphics card stopped answering: the game had to start again.")
              : g_card.draw != card_loss::Draw::AsSet
                  ? L("The graphics card stopped answering. The game is now drawn without it, more slowly.")
                  : L("The graphics card stopped answering. The game goes on."), 6000000000ull);
        if (jumped && g_card.before.stopped) g_in.want_menu = true;
    }
    if (!card_lost()) return;
    const uint64_t now = SDL_GetTicksNS();
    g_in.want_menu = g_in.want_pause = g_photo.want = g_replay.want = false;
    if (!g_card.since) {
        g_card.since = now;
        audio_pause();
        if (gpu3d_backend()) gpu3d_drop_backend();  // the processor draws what is left to draw
    }
    const bool late = now - g_card.since > 10 * kSecondNs;
    if (g_replay.active && !late) {  // a goal replay shows the past: first back to the match
        if (g_replay.begun) replay_end();
        return;
    }
    if (online_rules()) {  // a state would undo the server's progress: what is played is saved or sent, as with the window's cross
        if (!g_card.keeping) quit_after_online_save(kCardLostReason);  // (at the end: start_again_without_loss)
        g_card.keeping = true;
        if (!late) return;
    }
    // A game that has not gone on yet has its state still.
    if (!g_card.keeping && !g_app.resume_frame && !late) {
        // Not in the middle of a save: that one would be lost, and the state with it (its save would not be the file's).
        if (g_savestate_pending || card_save_pending()) return;
        savestate_delete(kSuspendSlot);
        savestate_request_save(kSuspendSlot);
        g_card.keeping = true;
        return;
    }
    if (g_card.keeping && g_savestate_pending && !late) return;
    start_again_without_loss();
}

// At the start of host_present: counts the game's frames, or moves the replay on one frame.
void replay_frame_start() {
    if (!g_replay.active) {
        if (g_in.rewinding) {  // the state of the last step back, one frame on
            g_replay.game_frame = rewind_newest_tag() + 1;
            if (g_replay.goal_frame >= g_replay.game_frame) {  // back before it, maybe with its shot already gone
                g_replay.goal_frame = 0;
                g_replay.shot_frame = g_replay.goal_shot;
            }
            if (g_replay.shot_frame >= g_replay.game_frame) g_replay.shot_frame = 0;
            g_replay.goals = g_replay.decided = -1;
        } else {
            g_replay.game_frame++;
        }
        rewind_tag_next(g_replay.game_frame);
        return;
    }
    if (g_replay.ending) {  // the state from before the replay is back
        NTR_LOG("[replay] back to the match at frame %llu\n", (unsigned long long)g_clock.frame);
        replay_finished();
        g_replay.game_frame++;
        rewind_tag_next(g_replay.game_frame);
        return;
    }
    if (!g_replay.begun) {
        g_replay.begun = true;
        if (!goal_replay_running()) {  // the first state could not be loaded: nothing changed
            replay_finished();
            toast(L("The replay cannot start now"));
            return;
        }
    }
    g_replay.frame++;
    g_replay.now = replay_input_at(g_replay.frame);
    if (g_replay.frame >= g_replay.end) {
        replay_end();
    } else if (std::find(g_replay.syncs.begin(), g_replay.syncs.end(), g_replay.frame) != g_replay.syncs.end()) {
        goal_replay_request_sync(g_replay.frame);
    }
}

// After each frame of the match: a goal when the two teams' goals add up to one more. The game
// decides it as the shot leaves, 4 to 11 seconds before the ball is in the net: that moment is only
// kept for the replay, and nothing is said until the game itself writes the new score.
void goal_watch() {
    if (g_replay.active || online_rules() || !photo_and_replays_on()) return;
    if (const char* at = SDL_getenv("NTR_REPLAY_GOAL"); at && g_clock.frame == uint64_t(std::atoll(at))) {
        g_replay.goal_frame = g_replay.goal_shot = g_replay.game_frame;  // tests: a goal here
        NTR_LOG("[replay] test goal at game frame %llu\n", (unsigned long long)g_replay.goal_frame);
        if (rewind_enabled() && g_app.config.get_bool("photo", "replay_offer")) g_replay.offer_until = SDL_GetTicksNS() + 5000000000ull;
    }
    if (const char* at = SDL_getenv("NTR_REPLAY_AT"); at && g_clock.frame == uint64_t(std::atoll(at))) g_replay.want = true;
    int real[2] = {0, 0}, shown[2] = {0, 0};
    if (!match_goals_now(real, shown)) {
        g_replay.goals = g_replay.decided = -1;
        g_replay.shot_frame = 0;
        return;
    }
    const int decided = real[0] + real[1], goals = shown[0] + shown[1];
    if (g_replay.decided >= 0 && decided == g_replay.decided + 1) g_replay.shot_frame = g_replay.game_frame;
    g_replay.decided = decided;
    if (g_replay.goals >= 0 && goals == g_replay.goals + 1) {
        g_replay.goal_frame = g_replay.game_frame;
        g_replay.goal_shot = g_replay.shot_frame ? g_replay.shot_frame : g_replay.game_frame;
        g_replay.shot_frame = 0;
        NTR_LOG("[replay] goal shown at game frame %llu, shot at %llu (%d - %d)\n", (unsigned long long)g_replay.goal_frame,
                (unsigned long long)g_replay.goal_shot, shown[0], shown[1]);
        if (rewind_enabled() && g_app.config.get_bool("photo", "replay_offer")) {
            g_replay.offer_until = SDL_GetTicksNS() + 5000000000ull;
        }
    }
    g_replay.goals = goals;
}

// Inputs while replaying: the replay's own controls; the game gets the inputs of then. True when
// the event was an input (consumed).
bool replay_event(const SDL_Event& ev) {
    const bool finger = ev.type == SDL_EVENT_FINGER_DOWN || ev.type == SDL_EVENT_FINGER_MOTION ||
                        ev.type == SDL_EVENT_FINGER_UP || ev.type == SDL_EVENT_FINGER_CANCELED;
    if (g_video.phone && finger) {
        if (!g_in.focus.primary || g_app.background) return true;
        if (ev.type == SDL_EVENT_FINGER_DOWN) {
            int w, h;
            logical_size(w,h);
            const float x = ev.tfinger.x * w, y = ev.tfinger.y * h;
            for (const auto &b : touch::replay_buttons(phone_layout_now())) {
                if (!b.rect.contains(x,y)) continue;
                switch (b.action) {
                    case touch::ReplayAction::Exit: replay_end(); break;
                    case touch::ReplayAction::Pause: g_replay.paused = !g_replay.paused; break;
                    case touch::ReplayAction::Slower: g_replay.speed = g_replay.speed > .5f ? .5f : .25f; break;
                    case touch::ReplayAction::Faster: g_replay.speed = g_replay.speed < .5f ? .5f : 1.0f; break;
                    case touch::ReplayAction::Camera:
                        g_replay.free_cam = !g_replay.free_cam;
                        photo_reset_view(); g_photo.last_tick = 0;
                        if (!g_replay.free_cam) apply_video_settings();
                        break;
                }
                break;
            }
        }
        // Never leak touches to the underlying game while replaying.
        return true;
    }
    const bool key = ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP;
    const bool pad = ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || ev.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
                     ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION;
    const bool mouse = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP ||
                       ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_WHEEL;
    if (!key && !pad && !mouse) return false;
    if (g_video.phone && (!g_in.focus.primary || g_app.background)) return true;
    if (event_is(ev, kBindGoalReplay) || event_is(ev, kBindMenu) || is_back_button(ev) ||
        (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev.gbutton.button == SDL_GAMEPAD_BUTTON_EAST)) {
        replay_end();
        return true;
    }
    if (event_is(ev, kBindScreenshot)) g_in.want_screenshot = true;
    if (event_is(ev, kBindFullscreen)) flip_fullscreen();
    if (event_is(ev, kBindPhoto)) photo_request();  // photo mode on the frame on screen
    const bool down = (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) || ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    if (down) {
        const int code = ev.type == SDL_EVENT_KEY_DOWN ? int(ev.key.scancode) : -1 - int(ev.gbutton.button);
        auto is = [&](SDL_Scancode k, SDL_GamepadButton b) { return code == int(k) || code == -1 - int(b); };
        constexpr float kSpeeds[] = {1.0f, 0.5f, 0.25f};
        int speed = 0;
        while (speed < 2 && kSpeeds[speed] > g_replay.speed + 1e-3f) speed++;
        if (is(SDL_SCANCODE_SPACE, SDL_GAMEPAD_BUTTON_SOUTH)) g_replay.paused = !g_replay.paused;
        const bool slower = (!g_replay.free_cam && is(SDL_SCANCODE_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) ||
                            code == int(SDL_SCANCODE_MINUS) || code == int(SDL_SCANCODE_KP_MINUS);
        const bool faster = (!g_replay.free_cam && is(SDL_SCANCODE_UP, SDL_GAMEPAD_BUTTON_DPAD_UP)) ||
                            code == int(SDL_SCANCODE_EQUALS) || code == int(SDL_SCANCODE_KP_PLUS);
        if (slower) g_replay.speed = kSpeeds[std::min(2, speed + 1)];
        if (faster) g_replay.speed = kSpeeds[std::max(0, speed - 1)];
        if (is(SDL_SCANCODE_C, SDL_GAMEPAD_BUTTON_NORTH)) {
            g_replay.free_cam = !g_replay.free_cam;
            photo_reset_view();
            g_photo.last_tick = 0;
            if (!g_replay.free_cam) apply_video_settings();
        }
    }
    if (g_replay.free_cam) photo_camera_event(ev);
    return true;
}

// The replay's notice at the top of the screen: what it is and its controls.
std::string replay_notice_text() {
    char speed[32];
    std::snprintf(speed, sizeof speed, "%d %%", int(g_replay.speed * 100 + 0.5f));
    std::string text = std::string(L("Speed")) + " " + speed;
    if (g_replay.paused) text += std::string(" · ") + L("Paused");
    text += "\n";
    text += g_video.phone ? L("Touch - / +: speed · II: pause · CAM: free camera · X: back to the match")
                          : L("Space: pause · Up / Down or + / -: speed · C: free camera · Esc: back to the match");
    return text;
}

// While replaying, in the windowed part of host_present: the free camera's picture instead of the
// screens, slow motion, and the stop of a paused replay (the frame stays on screen meanwhile).
void replay_after_present() {
    if (!g_replay.active || g_replay.ending) return;
    const float speed = std::clamp(g_replay.speed, 0.25f, 1.0f);
    const int repeats = int(std::lround(1.0f / speed)) - 1;
    for (int i = 0; i < repeats || g_replay.paused; i++) {
        const bool was_paused = g_replay.paused, was_camera = g_replay.free_cam;
        const float was_speed = g_replay.speed;
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) quit("closed the window");
            if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && g_video.window &&
                ev.window.windowID == SDL_GetWindowID(g_video.window))
                quit("closed the window");
            ui::track_input_device(ev);
            if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED) gamepad_hotplug(ev);
            track_focus(ev);
            track_audio_device(ev);
            if (ev.type == SDL_EVENT_TERMINATING) quit("Android activity terminated");
            if (ev.type == SDL_EVENT_WILL_ENTER_BACKGROUND || ev.type == SDL_EVENT_DID_ENTER_BACKGROUND) {
                enter_background();
                continue;
            }
            if (ev.type == SDL_EVENT_DID_ENTER_FOREGROUND) { enter_foreground(); continue; }
            if (ev.type == SDL_EVENT_RENDER_DEVICE_RESET) { context_lost(); continue; }
            if (g_video.phone && ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) cancel_photo_input();
            if (g_video.phone && !g_in.focus.primary) continue;
            replay_event(ev);
        }
        diag_frame(g_clock.frame);
        if (!g_replay.active || g_replay.ending || g_photo.want || card_lost()) break;
        if (g_replay.free_cam) {
            photo_camera_tick();
            photo_refresh_preview();
            photo_draw_view();
            draw_imgui_overlays();
            present(g_video.renderer);
        } else if (was_paused != g_replay.paused || was_speed != g_replay.speed || was_camera != g_replay.free_cam) {
            // Refresh the held picture and its controls after a touch/key
            // while paused, rather than leaving stale "speed" or pause state.
            SDL_SetRenderDrawColor(g_video.renderer, 0, 0, 0, 255);
            SDL_RenderClear(g_video.renderer);
            draw_layout(0, 0, 1, true);
            draw_imgui_overlays();
            present(g_video.renderer);
        }
        SDL_DelayPrecise(16666667);
    }
    if (repeats > 0 || g_replay.paused) restart_pacing();
}

// The pause shortcut. The game stops as in the menu; the picture is dimmed with "Paused" over
// it until the shortcut is pressed again. A double press (second within kDoubleTapNs) instead
// freezes the picture untouched until another double press; until that delay has passed the
// picture is not dimmed, so a freeze never flashes "Paused". The menu shortcut opens the menu
// on top (closing it returns to this pause unless a savestate was chosen); screenshots and
// fullscreen keep working.
void run_pause() {
    if (online_rules()) {  // the game never stops online
        g_in.want_pause = false;
        return;
    }
    flush_overlay_save();
    constexpr uint64_t kDoubleTapNs = 350000000;
    g_in.want_pause = false;
    ensure_ui();
    keep_page();
    audio_pause();
    session_event("game paused");
    DiscordPausedScope discord;
    MenuVsyncScope menu_vsync;
    NTR_LOG("[host] paused at frame %llu\n", (unsigned long long)g_clock.frame);
    const uint64_t began = SDL_GetTicksNS();
    bool frozen = false;
    uint64_t first_tap = 0;  // while frozen: when the first press of a double press came
    bool paused = true;
    while (paused) {
        if (diag_termination_requested()) quit("terminated by signal");
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) quit("closed the window");
            if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (g_sub.window && ev.window.windowID == g_sub.id) {
                    dismiss_second_window();
                    continue;
                }
                if (g_video.window && ev.window.windowID == SDL_GetWindowID(g_video.window)) quit("closed the window");
            }
            ui::track_input_device(ev);
            if (ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED) gamepad_hotplug(ev);
            track_focus(ev);
            track_audio_device(ev);
            if (ev.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED &&
                (!g_video.window || ev.window.windowID == SDL_GetWindowID(g_video.window))) {
                display_changed();
            } else if (ev.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED ||
                       ev.type == SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED) {
                display_changed();
            }
            if (ev.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {  // the game runs for the suspend state
                enter_background();
                paused = false;
                break;
            }
            if (event_is(ev, kBindPause)) {
                const uint64_t now = SDL_GetTicksNS();
                if (!frozen && now - began < kDoubleTapNs) {
                    frozen = true;
                    session_event("screen frozen");
                } else if (!frozen || (first_tap && now - first_tap < kDoubleTapNs)) {
                    paused = false;
                } else {
                    first_tap = now;
                }
            }
            if (event_is(ev, kBindMenu)) {
                if (open_menu(true)) return;  // savestate chosen: open_menu already resumed
                g_in.want_pause = false;
                first_tap = 0;
                continue;
            }
            if (event_is(ev, kBindScreenshot)) take_screenshot();
            if (event_is(ev, kBindFullscreen)) flip_fullscreen();
            if (event_is(ev, kBindPhoto) || event_is(ev, kBindGoalReplay)) {  // on the next frame
                if (event_is(ev, kBindPhoto)) photo_request();
                else g_replay.want = true;
                paused = false;
            }
            if (!is_second_window_ui_event(ev)) ui::process_event(ev);
        }
        diag_frame(g_clock.frame);  // paused is not hung: keep the watchdog quiet
        const bool dimmed = !frozen && SDL_GetTicksNS() - began >= kDoubleTapNs;
        if (dimmed) {
            draw_dimmed_frame();
        } else {  // the picture exactly as the game shows it
            apply_video_settings();
            SDL_SetRenderDrawColor(g_video.renderer, 0, 0, 0, 255);
            SDL_RenderClear(g_video.renderer);
            if (!draw_kept_page()) {
                check_kept_match();
                draw_layout(0, 0, 1);
                draw_kept_match_picture();
            }
        }
        ui::begin_frame();
        if (dimmed) draw_pause_label();
        draw_toast();
        ui::end_frame(g_video.renderer);
        draw_second_window(dimmed);
        present(g_video.renderer);
        if (card_lost()) {
            g_card.stopped = true;
            paused = false;
        }
        idle_wait();
    }
    apply_video_settings();
    if (!g_app.background) audio_resume();
    forget_held_keys();
    restart_pacing();
    restart_fps();
    session_event("game resumed");
}

// Events, the session recording, and the pause / menu if asked for, then pacing: the tail
// of every windowed frame.
void end_windowed_frame() {
    handle_events();
    flush_overlay_save_if_due();
    quick_press_tick();
    field_menu_tick();
    record_frame_input();
    if (ui::gamepad_gone() && !g_replay.active) {  // nobody holds the game any more
        if (online_rules()) toast(L("Gamepad unplugged")), ui::forget_gamepad_gone();
        else g_in.want_menu = true;
    }
    if (online_rules()) {  // the game never stops online: the menu key opens the online menu
        g_in.want_pause = false;
        if (g_in.want_menu) {
            g_in.want_menu = false;
            if (g_onl.card) online_card_back();
            else if (g_onl.panel) online_close_panel();
            else if (g_onl.chat) online_close_chat();
            else online_open_panel(ui::OnlineTab::Players);
        }
        online_ui_frame_end();
    } else if ((g_in.want_pause || g_in.want_menu) && preview_ready()) {
        if (g_in.want_pause) run_pause();
        if (g_in.want_menu) open_menu();
        preview_end();
    }
    wait_frame();
}

// ===========================================================================================
// Paths, renderer creation
// ===========================================================================================

// A directory from the environment with a trailing separator, or "" when unset.
// SDL_getenv returns UTF-8 on Windows as well.
std::string env_folder(const char* name) {
    const char* v = SDL_getenv(name);
    if (!v || !*v) return "";
    std::string dir = v;
    if (dir.back() != '/' && dir.back() != '\\') dir += '/';
    return dir;
}

bool api_is(const std::string& api, const char* name) { return same_text(api, name); }

// The renderer for video.api (or NTR_GPU_API). auto = SDL's GPU renderer on the API SDL picks
// (Direct3D 12 or Vulkan), so that post_aa works, else SDL's default renderer
// (Direct3D 11 on Windows, OpenGL on Linux); d3d11 / opengl = SDL's renderer on that API;
// vulkan / d3d12 / metal = SDL's GPU renderer on that API (metal: macOS, the launcher offers it). If the requested one does not start
// (missing driver, old GPU), SDL's default is used.
SDL_Renderer* make_renderer(SDL_Window* window, const std::string& api) {
#ifdef __ANDROID__
    // Phones: auto is OpenGL ES (SDL's default there), which every Android GPU runs well;
    // Vulkan stays a choice (video.api = vulkan) for the shader passes.
    if (api.empty() || api_is(api, "auto") || api_is(api, "opengl")) {
        if (SDL_Renderer* r = SDL_CreateRenderer(window, nullptr)) {
            g_video.renderer_name = SDL_GetRendererName(r);
            return r;
        }
    }
#endif
    if (api.empty() || api_is(api, "auto")) {
        if (SDL_Renderer* r = SDL_CreateGPURenderer(nullptr, window)) {
            g_video.renderer_name = std::string("SDL_GPU (") + SDL_GetGPUDeviceDriver(SDL_GetGPURendererDevice(r)) + ")";
            return r;
        }
        NTR_LOG("[host] api = auto: no GPU renderer; using SDL's default\n");
        log_sdl_fallback_detail("api = auto");
    } else if (api_is(api, "vulkan") || api_is(api, "d3d12") || api_is(api, "metal")) {
        SDL_SetHint(SDL_HINT_GPU_DRIVER, api_is(api, "vulkan") ? "vulkan" : api_is(api, "metal") ? "metal" : "direct3d12");
        if (SDL_Renderer* r = SDL_CreateGPURenderer(nullptr, window)) {
            g_video.renderer_name = std::string("SDL_GPU (") + SDL_GetGPUDeviceDriver(SDL_GetGPURendererDevice(r)) + ")";
            return r;
        }
        NTR_LOG("[host] api = %s did not start; using SDL's default\n", api.c_str());
        log_sdl_fallback_detail("gpu api");
        SDL_ResetHint(SDL_HINT_GPU_DRIVER);
    } else if (api_is(api, "d3d11") || api_is(api, "opengl")) {
        if (SDL_Renderer* r = SDL_CreateRenderer(window, api_is(api, "d3d11") ? "direct3d11" : "opengl")) {
            g_video.renderer_name = SDL_GetRendererName(r);
            return r;
        }
        NTR_LOG("[host] api = %s did not start; using SDL's default\n", api.c_str());
        log_sdl_fallback_detail("renderer api");
    }
    SDL_Renderer* r = SDL_CreateRenderer(window, nullptr);
    if (r) g_video.renderer_name = SDL_GetRendererName(r);
    return r;
}

// Logs a warning when the setting is not one of `allowed` (case-insensitive).
void check_choice(const char* key, std::initializer_list<const char*> allowed, const char* message) {
    const Config& cfg = g_app.config;
    const std::string value = cfg.get("video", key);
    for (const char* a : allowed) {
        if (same_text(value, a)) return;
    }
    if (const Config::Entry* entry = cfg.find("video", key)) {
        cfg.warn(*entry, "\"" + value + "\" " + message);
    }
}

// ===========================================================================================
// host_init helpers: the environment
// ===========================================================================================

void read_test_environment() {
    for (const char* var : {"NTR_SCREENSHOT_FRAME", "NTR_SCREENSHOT_FRAMES"}) {
        const char* p = std::getenv(var);
        while (p && *p) {
            char* stop;
            const uint64_t f = std::strtoull(p, &stop, 10);
            if (stop == p) break;
            g_auto.bmp_frames.insert(f);
            p = *stop == ',' ? stop + 1 : stop;
        }
    }
    if (const char* p = SDL_getenv("NTR_SCREENSHOT")) g_auto.bmp_pattern = p;
    if (const char* p = SDL_getenv("NTR_PRESENT_FRAMES")) {
        g_auto.present_folder = env_folder("NTR_PRESENT_DUMP");
        unsigned long long from = 0, to = 0;
        g_auto.present_dump = !g_auto.present_folder.empty() && std::sscanf(p, "%llu-%llu", &from, &to) == 2;
        g_auto.present_from = from;
        g_auto.present_to = to;
    }
    // Photo mode without a window (tests): the photo of the frame at NTR_PHOTO_FRAME, written to
    // NTR_PHOTO_OUT (NTR_PHOTO_YAW: the free camera turned by that many degrees).
    if (const char* p = SDL_getenv("NTR_PHOTO_OUT"); p && *p && SDL_getenv("NTR_PHOTO_FRAME")) {
        g_photo.auto_path = p;
        g_photo.auto_frame = uint64_t(env_number("NTR_PHOTO_FRAME"));
    }
    g_auto.exit_frame = env_number("NTR_EXIT_FRAME");
    if (const char* spec = as_on_ds_offered() ? SDL_getenv("NTR_AS_ON_DS") : nullptr)
        for (const std::string& frame : setting_list(spec)) g_as_on_ds.at.insert(std::strtoull(frame.c_str(), nullptr, 10));
    if (const char* spec = SDL_getenv("NTR_WINDOW_SHOT")) {
        if (const char* colon = std::strchr(spec, ':')) {
            g_auto.window_bmp_frame = std::strtoull(spec, nullptr, 10);
            g_auto.window_bmp_path = colon + 1;
        }
    }
    if (const char* spec = SDL_getenv("NTR_SECOND_WINDOW_SHOT")) {
        if (const char* colon = std::strchr(spec, ':')) {
            g_auto.second_window_bmp_frame = std::strtoull(spec, nullptr, 10);
            g_auto.second_window_bmp_path = colon + 1;
        }
    }
    if (const char* spec = SDL_getenv("NTR_MENU_SHOT")) {
        if (const char* colon = std::strchr(spec, ':')) {
            g_auto.menu_shot_frame = std::strtoull(spec, nullptr, 10);
            g_auto.menu_shot_path = colon + 1;
        }
    }
    g_auto.slow_notice_frame = env_number("NTR_SLOW_NOTICE");
    g_auto.save_frame = env_number("NTR_STATE_SAVE");
    g_auto.load_frame = env_number("NTR_STATE_LOAD");
    parse_span(std::getenv("NTR_REWIND"), g_auto.rewind_from, g_auto.rewind_to);
    parse_span(std::getenv("NTR_FAST_FORWARD"), g_auto.ff_from, g_auto.ff_to);
    parse_span(std::getenv("NTR_LIGHT_FRAMES"), g_auto.light_from, g_auto.light_to);
    // NTR_AWAY=<frame>[:<ms>]: the phone puts the app away at that frame, and brings it back after so long (never without it).
    if (const char* s = std::getenv("NTR_AWAY")) {
        unsigned long long at = 0, ms = 0;
        std::sscanf(s, "%llu:%llu", &at, &ms);
        g_auto.away_frame = at;
        g_auto.away_ms = uint32_t(ms);
    }
    g_app.throttle = !std::getenv("NTR_FAST");
    g_app.pacing_log = std::getenv("NTR_PACING_LOG") != nullptr;
    if (const char* s = std::getenv("NTR_CRASH")) g_auto.crash_at = std::strtoull(s, nullptr, 10);
    if (const char* s = std::getenv("NTR_STALL")) {
        unsigned long long from = 0, to = 0, every = 1, ms = 0;
        if (std::sscanf(s, "%llu-%llu/%llu:%llu", &from, &to, &every, &ms) == 4 && every > 0) {
            g_auto.stall_from = from;
            g_auto.stall_to = to;
            g_auto.stall_every = every;
            g_auto.stall_ms = ms;
        }
    }
    if (const char* s = std::getenv("NTR_INPUT")) add_input_spans(s);
    if (const char* to = SDL_getenv("NTR_BOT_TO")) {
        g_auto.bot_out = open_file(fs_path(to), "w");
        if (const char* from = SDL_getenv("NTR_BOT_FROM")) g_auto.bot_in = open_file(fs_path(from), "r");
        g_auto.bot_every = std::max<uint64_t>(1, env_number("NTR_BOT_EVERY"));
    }
    if (const char* path = SDL_getenv("NTR_REPLAY")) read_recording(path);
    if (const char* s = std::getenv("NTR_PEEK")) std::sscanf(s, "%x:%u", &g_auto.peek_addr, &g_auto.peek_len);
    if (const char* s = std::getenv("NTR_POKE")) {
        for_each_piece(s, ';', [](const std::string& piece) {
            unsigned long long from = 0, to = 0;
            unsigned addr = 0, value = 0;
            if (std::sscanf(piece.c_str(), "%llu-%llu:%x=%x", &from, &to, &addr, &value) == 4)
                g_auto.pokes.push_back({from, to, addr, uint8_t(value)});
        });
    }
    if (const char* p = SDL_getenv("NTR_WAV")) {
        g_sound.wav = open_file(fs_path(p), "wb");
        if (g_sound.wav) wav_header(g_sound.wav, 0);
    }
}

// ===========================================================================================
// Per-frame work (host_present)
// ===========================================================================================

// After a savestate save or load (savestate.cpp), before the frame is shown.
void after_savestate() {
    if (g_savestate_loaded) {
        g_savestate_loaded = false;
        button_play_stop();   // nothing of before the load goes on after it: the orders, a command
        button_play_take(0);
        native_pages_forget();
        native_prematch_forget();
        native_gains_forget();
        native_match_forget();
        native_order_forget();
        lose_page_mouse();
        g_small.restart();
        // The game jumped elsewhere: queued sound would play over it, and the recording can no
        // longer be replayed from boot.
        fade_out_audio_queue();
        restart_audio_queue();
        restart_pacing();
        if (!g_app.headless && !g_in.rewinding)
            NTR_LOG("[host] savestate loaded at frame %llu\n", (unsigned long long)g_clock.frame);
        replay_finish(g_clock.frame);
        if (!g_in.rewinding) {  // a quick save loaded: the goal replay's inputs and goal are of before
            g_replay.inputs.clear();
            g_replay.goal_frame = g_replay.shot_frame = 0;
            g_replay.goals = g_replay.decided = -1;
        }
    }
    if (!g_savestate_message.empty()) {
        toast(g_savestate_message);
        g_savestate_message.clear();
    }
}

// Rewind held: one step back every frame. Otherwise a state is captured every kRewindEvery
// frames.
void rewind_tick() {
    if (!rewind_enabled()) return;
    if (online_rules()) {  // online: no rewind (nor its states)
        g_in.rewinding = false;
        return;
    }
    const bool held = !tournament_moving() && (g_in.rewind_held || in_span(g_clock.frame, g_auto.rewind_from, g_auto.rewind_to));
    if (!held) {
        if (g_in.rewinding) {
            NTR_LOG("[rewind] released at frame %llu\n", (unsigned long long)g_clock.frame);
            session_event("rewind released");
            restart_audio_queue();  // nothing was queued while rewinding
        }
        g_in.rewinding = false;
        g_in.rewind_at_end = false;
        if (g_clock.frame % kRewindEvery == 0) rewind_request_capture();
        return;
    }
    const bool stepped = rewind_request_step();
    if (!g_in.rewinding) {
        NTR_LOG("[rewind] held at frame %llu\n", (unsigned long long)g_clock.frame);
        rewind_log();
        session_event("rewind (the input recording ends here)");
    }
    g_in.rewinding = true;
    if (!stepped && !g_in.rewind_at_end) {
        g_in.rewind_at_end = true;
        toast(L("Rewind: nothing more to go back"));
    }
}

void apply_pokes() {
    if (online_rules()) return;  // online: the game's memory is not written by hand
    for (const Poke& p : g_auto.pokes) {
        if (in_span(g_clock.frame, p.from, p.to)) {
            wr8(p.addr, p.value);
            achievements_casual("debug");
        }
    }
}

// NTR_PEEK: the bytes logged on one line. I/O registers are read from the register file, as
// a real read with side effects would move time forward.
void log_peek() {
    if (!g_auto.peek_len) return;
    NTR_LOG("[peek] frame %llu %08X:", (unsigned long long)g_clock.frame, g_auto.peek_addr);
    for (uint32_t i = 0; i < g_auto.peek_len; i++) {
        const uint32_t a = g_auto.peek_addr + i;
        const bool io = (a >> 24) == 0x04 && a - 0x04000000 < kIoSize;
        NTR_LOG(" %02X", io ? memory().io[a - 0x04000000] : rd8(a));
    }
    NTR_LOG("\n");
}

void dump_main_ram(const char* pattern) {
    FILE* f = open_file(fs_path(with_frame(pattern)), "wb");
    if (!f) return;
    std::vector<uint8_t> ram(kMainRamSize);
    for (uint32_t i = 0; i < kMainRamSize; i++) ram[i] = rd8(0x02000000u + i);
    std::fwrite(ram.data(), 1, ram.size(), f);
    std::fclose(f);
}

// The page of the window (native_page.h) in place of a BMP of the DS screens, at the window's size. False when none is
// open: the screens are then what the game shows. Read afresh, since frames that are not presented do not update g_page.
bool save_page_bmp(const std::string& path) {
    PageView view;
    if (g_app.headless || !g_video.renderer) {
        if (read_page(view)) NTR_LOG("[host] %s: a page is open, only a window can draw it; these are the DS screens\n", path.c_str());
        return false;
    }
    if (!page_view(view)) return false;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(g_video.renderer, &w, &h);
    SDL_Surface* const page = page_surface(w, h);
    if (!page) {
        NTR_LOG("[host] %s: the open page could not be drawn; these are the DS screens\n", path.c_str());
        return false;
    }
    if (!SDL_SaveBMP(page, path.c_str())) NTR_LOG("[host] cannot write %s\n", path.c_str());
    SDL_DestroySurface(page);
    return true;
}

// BMP captures asked for by the tests, the bot and F8.
void save_shown_bmp(const std::string& path, const uint32_t* top, int top_scale, const uint32_t* bottom, int bottom_scale, int scale,
                    const int* margins) {
    if (save_page_bmp(path)) return;
    if (!g_app.headless && g_video.renderer) {  // the match's display is over this frame's field
        apply_native_screens();
        if (native_match_enabled()) {
            upload_screens(top, top_scale, margins[0], bottom, bottom_scale, margins[1]);
            match_tick();
        }
        if (SDL_Surface* const match = native_match_enabled() ? match_surface() : nullptr) {
            if (!SDL_SaveBMP(match, path.c_str())) NTR_LOG("[host] cannot write %s\n", path.c_str());
            SDL_DestroySurface(match);
            return;
        }
    }
    save_bmp(path, top, top_scale, bottom, bottom_scale, scale, margins);
}

void write_captures(const uint32_t* top, int top_scale, const uint32_t* bottom, int bottom_scale,
                    const int* margins) {
    // As large as the 3D resolution, whatever each screen comes at.
    const int scale = std::max({top_scale, bottom_scale, gpu3d_scale()});
    if (g_auto.bmp_frames.count(g_clock.frame)) {  // the picture plus a state dump, like F8
        const std::string path = with_frame(g_auto.bmp_pattern);
        save_shown_bmp(path, top, top_scale, bottom, bottom_scale, scale, margins);
        debug_dump("screenshot");
        if (const char* ram = SDL_getenv("NTR_RAM_DUMP")) dump_main_ram(ram);
    }
    if (!g_auto.bot_bmp.empty()) {
        save_shown_bmp(g_auto.bot_bmp, top, top_scale, bottom, bottom_scale, 1, margins);
        g_auto.bot_bmp.clear();
    }
    if (g_clock.frame == g_auto.dump_bmp_frame) {
        const std::string path = with_frame(NTR_FILE_STEM "-%d.bmp");
        save_shown_bmp(path, top, top_scale, bottom, bottom_scale, scale, margins);
    }
}

// Headless: accumulates the time between frames for the report at exit.
void bench_tick() {
    const uint64_t now = SDL_GetTicksNS();
    bool drew_3d = false;
    const uint64_t scaled = gpu_take_scaled_work(drew_3d);
    if (g_clock.bench_prev) {
        const uint64_t ns = now - g_clock.bench_prev;
        g_clock.bench_ns += ns;
        g_clock.bench_frames++;
        if (ns > kDsFrameNs) g_clock.bench_slow++;
        if (ns > g_clock.bench_worst_ns) {
            g_clock.bench_worst_ns = ns;
            g_clock.bench_worst_frame = g_clock.frame;
        }
        if (g_app.benchmark.running()) {
            benchmark_frame(ns, scaled, drew_3d, false);
        }
    }
    g_clock.bench_prev = now;
}

// NTR_WINDOW_SHOT: the whole window as rendered, overlays included; also what is outside the layout (a page in a 4:3 window).
void save_window_bmp() {
    int w = 0, h = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    SDL_GetRenderLogicalPresentation(g_video.renderer, &w, &h, &mode);
    SDL_SetRenderLogicalPresentation(g_video.renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    if (SDL_Surface* s = read_window(g_video.renderer)) {
        SDL_SaveBMP(s, g_auto.window_bmp_path.c_str());
        SDL_DestroySurface(s);
    }
    SDL_SetRenderLogicalPresentation(g_video.renderer, w, h, mode);
}

// ===========================================================================================
// First run: building the game data package
// ===========================================================================================

[[noreturn]] void abandon_setup() {
    NTR_LOG("[setup] closed by the player\n");
    g_online.stop();
    shutdown_runtime_workers();
    if (!g_app.headless) shutdown_sdl();
    std::exit(0);
}

// The setup screen. SDL's debug font is ASCII only, hence ascii_fold. No bar when
// progress < 0.
void paint_setup(const std::vector<const char*>& lines, double progress) {
    SDL_Renderer* r = g_video.renderer;
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    float y = 150;
    for (const char* text : lines) {
        // Letters with no Latin ones to fold to (Japanese): the text's English then.
        std::string ascii = ascii_fold(text);
        if (std::count(ascii.begin(), ascii.end(), '?') > std::count(text, text + std::strlen(text), '?'))
            ascii = ascii_fold(english_of(text));
        SDL_RenderDebugText(r, (kScreenWidth - 8.0f * float(ascii.size())) / 2, y, ascii.c_str());
        y += 14;
    }
    if (progress >= 0) {
        const SDL_FRect outline = {28, y + 10, 200, 12};
        SDL_RenderRect(r, &outline);
        const SDL_FRect fill = {30, y + 12, float(196 * std::min(progress, 1.0)), 8};
        SDL_SetRenderDrawColor(r, 80, 160, 255, 255);
        SDL_RenderFillRect(r, &fill);
    }
    present(r);
}

// Keeps the window alive (and closable) until `done` is set.
void setup_wait(const std::atomic<bool>& done, const std::vector<const char*>& lines,
                const std::atomic<double>* progress) {
    while (!done) {
        if (diag_termination_requested()) abandon_setup();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) abandon_setup();
            if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (g_sub.window && ev.window.windowID == g_sub.id) dismiss_second_window();
                else abandon_setup();
            }
        }
        paint_setup(lines, progress ? progress->load() : -1);
        idle_wait();
    }
}

void setup_alert(SDL_MessageBoxFlags flags, const std::string& text) {
    SDL_ShowSimpleMessageBox(flags, window_title().c_str(), text.c_str(), g_video.window);
}

// Asks the player for their dump: an explanation, then a file dialog. False if they give up.
bool ask_for_dump(std::string& chosen) {
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, L("Choose the dump...")},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, L("Quit")},
    };
    // Titles, product codes and package size come from config/<game>/dumps.json (known_dumps.h):
    // every version of the game is listed.
    std::string text = L("To play, choose the dump of your cartridge of ");
    size_t count = 0;
    const GameVersion* versions = game_versions(count);
    for (size_t i = 0; i < count; i++) {
        if (i != 0) text += L(" or ");
        text += versions[i].title;
        text += L(" (.nds file, code ");
        text += versions[i].game_code;
        text += ")";
    }
    text += ".\n\n";
    text += L("It is only used now, to create the game data package (about ");
    text += std::to_string(NTR_GAME_PAK_MB);
    text += L(" MB) in the game's folder. After that, the game no longer needs the dump.");
    const std::string title = window_title();
    const SDL_MessageBoxData box = {SDL_MESSAGEBOX_INFORMATION, g_video.window, title.c_str(), text.c_str(), 2, buttons, nullptr};
    int pressed = 0;
    if (!SDL_ShowMessageBox(&box, &pressed) || pressed != 1) return false;

    struct Picker {
        std::atomic<bool> done{false};
        std::string file, error;
    } picker;
    const SDL_DialogFileFilter filters[] = {{L("Nintendo DS dump (*.nds)"), "nds"},
                                            {L("All files"), "*"}};
    SDL_ShowOpenFileDialog(
        [](void* user, const char* const* files, int) {
            Picker& p = *static_cast<Picker*>(user);
            if (!files) p.error = SDL_GetError();
            else if (files[0]) p.file = files[0];
            p.done = true;
        },
        &picker, g_video.window, filters, 2, nullptr, false);
    setup_wait(picker.done,
               {L("First run"), "", L("Choose the game's dump (.nds)"),
                L("in the window that opened.")},
               nullptr);
    if (!picker.error.empty()) {
        NTR_LOG("[setup] no file dialog: %s\n", picker.error.c_str());
        setup_alert(SDL_MESSAGEBOX_ERROR,
                    L("Could not open the file chooser (") +
                        picker.error + ").\n\n" +
                        L("Drag the .nds file onto the game's executable."));
        return false;
    }
    chosen = picker.file;
    return !chosen.empty();
}

// A 32x32 4bpp banner icon (4x4 tiles of 8x8, low nibble = left pixel, palette entry 0
// transparent) as an ARGB surface enlarged `zoom` times.
SDL_Surface* banner_icon(const uint8_t* tiles, const uint16_t* palette, int zoom) {
    const int size = 32 * zoom;
    SDL_Surface* s = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return nullptr;
    auto to8 = [](uint16_t c, int shift) { return uint32_t((c >> shift) & 31) * 255 / 31; };
    for (int y = 0; y < size; y++) {
        auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(s->pixels) + y * s->pitch);
        for (int x = 0; x < size; x++) {
            const int ix = x / zoom, iy = y / zoom;
            const uint8_t pair = tiles[((iy >> 3) * 4 + (ix >> 3)) * 32 + (iy & 7) * 4 + (ix & 7) / 2];
            const int index = ix & 1 ? pair >> 4 : pair & 15;
            const uint16_t c = palette[index];
            row[x] = index == 0 ? 0 : 0xFF000000u | to8(c, 0) << 16 | to8(c, 5) << 8 | to8(c, 10);
        }
    }
    return s;
}

void apply_cartridge_icon(SDL_Window* window) {
    if (!window) return;
    const uint32_t banner = rom_read32(0x68);
    if (banner == 0) return;
    uint8_t tiles[512];
    uint16_t palette[16];
    rom_read(banner + 0x20, tiles, sizeof tiles);
    rom_read(banner + 0x220, palette, sizeof palette);
    SDL_Surface* icon = banner_icon(tiles, palette, 1);
    if (!icon) return;
    // Larger nearest-neighbour copies for the taskbar and high-DPI displays.
    for (int zoom : {2, 4, 8}) {
        if (SDL_Surface* alt = banner_icon(tiles, palette, zoom)) {
            SDL_AddSurfaceAlternateImage(icon, alt);
            SDL_DestroySurface(alt);
        }
    }
    if (!SDL_SetWindowIcon(window, icon)) {
        NTR_LOG("[host] window icon unavailable; using default\n");
        log_sdl_fallback_detail("window icon");
    }
    SDL_DestroySurface(icon);
}

}  // namespace

void host_write_main_screen(const std::string& path, int width, int height) {
    if (SDL_Surface* large = page_surface(width * 3, height * 3)) {
        SDL_Surface* small = SDL_ScaleSurface(large, width, height, SDL_SCALEMODE_LINEAR);
        const bool written = small && SDL_SavePNG(small, path.c_str());
        SDL_DestroySurface(small);
        SDL_DestroySurface(large);
        if (written) return;
    }
    write_main_screen(path, width, height);
}

// ===========================================================================================
// Public entry points
// ===========================================================================================

bool host_fast_forward() { return runs_free(); }

// The games send a 3D picture every frame or every other one: the last two before a frame that is shown.
bool host_fast_forward_shows() { return (g_clock.frame + 2) % ff_step() < 2; }
// A screenshot asked for is taken from a frame that is drawn in full.
bool host_light_frame() {
    // g_clock.frame counts the frames presented: the one being emulated is the next.
    const bool forced = g_auto.light_to && in_span(g_clock.frame + 1, g_auto.light_from, g_auto.light_to);
    const bool hidden = g_boot.on && versus_opens();  // behind the loading card
    return (g_clock.skip_present || g_clock.cap_present || forced || hidden) && !g_in.want_screenshot;
}

double host_frame_load() {
    // At every refresh, SmoothClock judges by itself: the pictures in between go before anything else.
    if (!g_app.throttle || runs_free() || g_clock.smooth_on || !g_clock.pacer.cycle_period()) return -1;
    const double work = g_clock.pacer.cycle_work_ns();
    return work < 0 ? -1 : work / double(g_clock.pacer.cycle_period());
}

namespace {
bool g_reset_requested = false;
uint32_t g_reset_parameter = 0;
}  // namespace

void host_request_reset(uint32_t parameter) {
    if (versus_away()) {  // the wireless mode restarts the console when it is done
        versus_takes_exit(0);
        return;
    }
    if (tournament_takes_reset()) return;
    if (g_boot.on && fresh_state() == FreshState::Kept) {  // online: the world again, the window stays
        NTR_LOG("[online] start: the game starts again in the world\n");
        host_online_loading();
        fresh_state_request_load();
        return;
    }
    speedrun_console_reset();
    NTR_LOG("[host] the game resets the system (parameter %08X)\n", parameter);
    // Stored in host state and forwarded to the relaunched child via SDL_Environment (no
    // parent-process environment mutation while worker threads are active).
    g_reset_parameter = parameter;
    g_reset_requested = true;
}

const Config& host_config() { return g_app.config; }

void host_config_edit(bool (*edit)(Config& config)) {
    if (edit(g_app.config)) {
        g_app.overlay_save_debounce.clear();
        if (!g_app.config_path.empty() && !config_save(g_app.config_path, g_app.config))
            NTR_LOG("[config] could not write %s\n", g_app.config_path.c_str());
    }
}

void host_set_command_line(const std::vector<std::string>& args) { g_app.command_line = args; }

// The cartridge banner (pointer at header 0x68): tiles at +0x20, 16 BGR555 colors at +0x220.
// It is read from the player's own cartridge each launch; the executable carries nothing of
// the game.
void host_set_cartridge_icon() {
    g_video.has_cartridge_icon = true;
    apply_cartridge_icon(g_video.window);
    if (g_sub.window) apply_cartridge_icon(g_sub.window);
}

namespace {
std::string g_base_path_override;
std::string g_data_path_override;

std::string ensure_trailing_slash(std::string dir) {
    if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += '/';
    return dir;
}
}  // namespace

void host_set_paths(const std::string& base_dir, const std::string& data_dir) {
    g_base_path_override = ensure_trailing_slash(base_dir);
    g_data_path_override = ensure_trailing_slash(data_dir);
    if (!g_data_path_override.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(fs_path(g_data_path_override), ec);
    }
}

void host_set_module_mode(bool enabled, bool preserve_suspend_state, bool preserve_phone_layout) {
    android_set_module_mode(enabled);
    if (enabled) {
        config_set_mobile_defaults(preserve_phone_layout, preserve_suspend_state);
    }
}

std::string host_base_path() {
    if (!g_base_path_override.empty()) return g_base_path_override;
#ifdef __ANDROID__
    return android_files_dir();  // the app's own folder: its package is read-only
#else
    const char* base = SDL_GetBasePath();
    return base ? base : "";
#endif
}

std::string host_data_path() {
    if (!g_data_path_override.empty()) return g_data_path_override;
    static const std::string dir = [] {
        const std::string env = env_folder("NTR_DATA_DIR");
        if (env.empty()) return host_base_path();
        std::error_code ec;
        std::filesystem::create_directories(fs_path(env), ec);
        return env;
    }();
    return dir;
}

std::string host_shots_path() {
    const std::string env = env_folder("NTR_SHOTS_DIR");
    if (!env.empty()) return env;
    const std::string data = host_data_path();
    return (data.empty() ? std::string("./") : data) + "screenshots/";
}

bool host_init() {
    read_test_environment();
    const bool headless = std::getenv("NTR_HEADLESS") != nullptr;
    const bool scripted = std::getenv("NTR_INPUT") || SDL_getenv("NTR_REPLAY") || SDL_getenv("NTR_BOT_TO");
    const bool player = !headless && !scripted;
    if (player || std::getenv("NTR_RECORD")) replay_enable();
    if (player) session_track();
    diag_describe_code({kRecompModules, kRecompModuleCount, fiber_stack_top});
    diag_init(!headless);
    diag_install_termination_handlers();

    // Settings. Old file names are migrated first (2.1.b): the .pak stays next to the game,
    // the rest moves with the data.
    const char* config_env = SDL_getenv("NTR_CONFIG");
    if (!headless) {
        migrate_file_names(host_base_path(), false);
        if (host_data_path() != host_base_path()) migrate_file_names(host_data_path(), false);
    }
    g_app.config_path = config_env ? config_env : player_file(host_data_path(), ".ini");
    g_app.env_scale = env_number("NTR_SCALE") > 0;
    g_app.env_scale_3d = env_number("NTR_3D_SCALE") > 0;
    if (config_env || !headless) {
        if (!load_settings(headless) && !headless) {
            config_write_default(g_app.config_path);
            // The very first start without the launcher (which chooses the language, and gives its data folder): the PC's.
            if (const std::string pc = config_env || SDL_getenv("NTR_DATA_DIR") ? std::string() : pc_language(); !pc.empty()) {
                g_app.config.set("ui", "language", pc);
                config_save(g_app.config_path, g_app.config);
            }
        }
    } else {
        config_load("", g_app.config);  // defaults only
    }
    // Replaces the settings file's choice; the menu then changes it as usual.
    if (const char* env = std::getenv("NTR_THEME")) {  // original: the DS's menus; a theme: ours
        const bool ds = same_text(env, "original");
        g_app.config.set("video", "game_menus", ds ? "original" : "modern");
        if (!ds) g_app.config.set("video", "theme", env);
    }
    if (const char* env = std::getenv("NTR_INTERFACE")) {
        g_app.config.set("video", "interface", same_text(env, "new") || same_text(env, "native") ? "native" : "original");
        const bool ds = same_text(env, "original");
        g_app.config.set("video", "text_font", same_text(env, "original_hd") ? "traced" : "ds");  // original_hd: the DS's screens and font, sharp
        if (ds) g_app.config.set("video", "hd_textures", "false");
    } else if (headless) {  // a scripted run reads the game's own screens
        for (const auto& [key, value] : {std::pair{"interface", "original"}, std::pair{"text_font", "ds"}}) {
            const Config::Entry* chosen = g_app.config.find("video", key);
            if (!chosen || !chosen->line) g_app.config.set("video", key, value);
        }
    }
    apply_native_screens();
    const Config& cfg = g_app.config;
    set_language(cfg);  // language of the menu and on-screen messages
    apply_sound_settings();  // here for a run without a window; done again below once the audio device exists
    if (!headless) take_card_loss();
    // NTR_DISCORD_TEST enables presence in scripted runs too (against a fake Discord).
    if (player || std::getenv("NTR_DISCORD_TEST")) discord_init();
    const int env_3d = int(env_number("NTR_3D_SCALE"));
    if (env_3d > 0) {
        gpu3d_set_scale(env_3d);
    } else if (headless && !config_env) {
        gpu3d_set_scale(1);
    } else {
        apply_3d_scale(cfg, AutoResolution::kStartScale);  // auto measures only in a window
    }
    gpu3d_set_interpolate(cfg.get_bool("video", "interpolate_3d") && fps_cap_setting() != 30);
    gpu3d_set_smooth_textures(cfg.get_bool("video", "smooth_textures"));
    g_in.ff_speed = cfg.get_int("game", "fast_forward_speed", 2, 10);
    read_layout_settings();
    setup_rewind();  // done again below once the window exists
    frame_dump_start();
    if (headless) {
        gpu2d_set_redraw(filter_setting() == Filter::Redrawn);
        gpu3d_set_redraw_scenery(filter_setting() == Filter::Redrawn);
        native3d::configure(nullptr, "software", cfg.get("video", "supersampling"));
        if (benchmark_flag_enabled(std::getenv("NTR_BENCHMARK"), g_app.command_line)) {
            start_benchmark(BenchmarkConfig::from_env(), false);
        }
        start_online_if_enabled();
        return true;
    }
    native3d::keep_starts(host_data_path() + std::string(file_stem()) + "-3d-start.txt");

    // The window.
    SDL_SetMainReady();
    // Keep our async-signal-safe SIGINT/SIGTERM handlers instead of SDL's own.
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
#ifdef __ANDROID__
    // Any way the phone is held (the phone layout follows); the back button reaches the game
    // (the pause menu) instead of closing the app.
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight Portrait");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    phone_lifecycle::before_init();
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        NTR_LOG("[host] SDL_Init failed: %s\n", SDL_GetError());
        shutdown_runtime_workers();
        return false;
    }
#ifdef __ANDROID__
    phone_lifecycle::install();
#endif
    SDL_SetEventFilter(pad_holds_filter, nullptr);
    int scale = int(env_number("NTR_SCALE"));
    if (scale <= 0) scale = cfg.get_int("video", "window_scale", 1, 16);
#ifdef __ANDROID__
    const bool fullscreen = true;  // an app has the whole screen
#else
    const bool fullscreen = cfg.get_bool("video", "fullscreen");
#endif
    read_layout_settings();
    int win_w, win_h;
    initial_window_size(scale, win_w, win_h);
    std::string api = cfg.get("video", "api");
    check_choice("api", {"auto", "d3d11", "opengl", "vulkan", "d3d12", "metal"}, "is not auto, d3d11, opengl, vulkan, d3d12 or metal");
    if (const char* env = std::getenv("NTR_GPU_API")) api = env;
    g_video.window = SDL_CreateWindow(window_title().c_str(), win_w, win_h, SDL_WINDOW_RESIZABLE | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0));
    if (g_video.window && g_card.draw != card_loss::Draw::AsSet) {  // not the way it was lost with
        for (const char* name : {"direct3d11", "opengl", "software"}) {
            if (g_card.draw == card_loss::Draw::Processor && !same_text(name, "software")) continue;
            if (!(g_video.renderer = SDL_CreateRenderer(g_video.window, name))) continue;
            g_video.renderer_name = SDL_GetRendererName(g_video.renderer);
            break;
        }
    }
    if (g_video.window && !g_video.renderer) g_video.renderer = make_renderer(g_video.window, api);
    if (!g_video.renderer) {
        NTR_LOG("[host] cannot create the window: %s\n", SDL_GetError());
        if (g_video.window) {
            SDL_DestroyWindow(g_video.window);
            g_video.window = nullptr;
        }
        shutdown_runtime_workers();
        SDL_Quit();
        return false;
    }
    NTR_LOG("[host] renderer: %s\n", g_video.renderer_name.c_str());
    check_choice("text_font", {"ds", "traced", "modern"}, "is not ds or modern");
    check_choice("vsync", {"auto", "on", "off"}, "is not auto, on or off");
    check_choice("fps_cap", {"60", "30", "unlimited"}, "is not 60, 30 or unlimited");
    check_choice("post_aa", {"off", "smaa"}, "is not off or smaa");
    check_choice("renderer", {"software", "gpu"}, "is not software or gpu");
    check_choice("supersampling", {"off", "2", "3", "4"}, "is not off, 2, 3 or 4");
    if (const Config::Entry* entry = cfg.find("accessibility", "color_filter")) {
        if (a11y::color_filter_from(entry->value) == a11y::ColorFilter::Off && !same_text(entry->value, "off"))
            cfg.warn(*entry, "\"" + entry->value + "\" is not off, protanopia, deuteranopia or tritanopia");
    }
    apply_video_settings();
    g_video.fullscreen_applied = fullscreen;
    g_video.window_scale_applied = scale;
    migrate_keyboard();
    migrate_gamepad();
    migrate_right_hand();
    read_bindings();
    if (const char* pad = std::getenv("NTR_VIRTUAL_PAD")) plug_virtual_pad(pad);
    int touch_devices = 0;
    if (SDL_TouchID* ids = SDL_GetTouchDevices(&touch_devices)) SDL_free(ids);
    g_touch.touchscreen = touch_devices > 0;
    // The app was closed in the background last time: on from there (game.suspend_state).
    // Whether there is a state, and of this game, is only known once the game has started (its mods, its stacks).
    // So does a game that lost the graphics card, whatever the setting.
    if ((cfg.get_bool("game", "suspend_state") && !scripted) || g_card.before.times) g_app.resume_frame = 2;
#ifndef __ANDROID__
    SDL_AddEventWatch(watch_card, nullptr);
#endif
    g_app.headless = false;
    setup_rewind();
    start_audio();
    apply_sound_settings();
    apply_vsync();
    g_clock.fps_since = SDL_GetTicksNS();
    restart_pacing();
    if (benchmark_flag_enabled(std::getenv("NTR_BENCHMARK"), g_app.command_line)) {
        start_benchmark(BenchmarkConfig::from_env(), false);
    }
    start_online_if_enabled();
    return true;
}

// This session starts straight in the world (docs/online/IE1-ONLINE-BOOT.md).
bool host_online_start(online::Cartridge& cart) {
    return host_online_session() && online::is_online_cartridge(game_version().game_code, cart);
}

// The reset parameter of the first start when the launcher gave none (boot.cpp): online, the one
// the game's wireless mode leaves, so that its startup mode is never asked for.
uint32_t host_boot_reset_parameter() {
    online::Cartridge cart{};
    start_ride();
    start_tournament();
    if (station_arrives()) return station_reset_parameter();
    if (!host_online_start(cart) || !online_start_ready()) return 0;
    g_boot.on = true;
    g_boot.addrs = online::online_boot_addresses(cart);
    g_boot.world = online::online_overworld_addresses(cart);
    g_boot.start.begin();
    start_online_autosave(cart);
    return online::kIe1OnlineBootResetParameter;
}

void host_online_loading() {
    g_boot.start.begin();
    if (g_autosave.quit_reason.empty()) g_autosave.policy.start(g_autosave.interval_secs * 60);  // nothing under way
}

void host_versus_arrived() { g_boot.start.resumed(); }

void host_versus_world_back(bool ok) {
    // The server holding the game keeps its saves in memory; else the file follows again.
    card_keep_in_memory(online_session_on());
    if (ok) host_online_resumed();
    else host_request_reset(online::kIe1OnlineBootResetParameter);
}

void host_online_resumed() {
    g_boot.start.resumed();
    if (g_autosave.on) g_autosave.policy.start(g_autosave.interval_secs * 60);
}

bool host_online_menu_save() {
    if (!g_autosave.on) return false;
    if (online_session_on()) {
        online_session_ask_full();
        g_autosave.told_until_ns = SDL_GetTicksNS() + 3'000'000'000ull;
        return true;
    }
    g_autosave.policy.request(online::Ie1AutoSave::Reason::Interval);  // as soon as the menu is closed
    g_autosave.told_until_ns = SDL_GetTicksNS() + 3'000'000'000ull;
    return true;
}

std::string host_online_name() {
    if (g_online.is_active()) return g_online.local_name();
    const char* name = online_boot_test() ? std::getenv("NTR_ONLINE_BOOT_NAME") : nullptr;
    return name ? name : "";
}

bool host_online_name_expected() { return g_online.is_active(); }

void host_online_check_save() {
    if (g_boot.on && g_autosave.on && g_online.is_active()) online_session_begin();
    if (g_boot.on && !online_save_readable(card_save_data())) host_online_refuse_save();
}

// The save cannot be used: the player is told, and nothing is played, written or sent.
void host_online_refuse_save() {
    NTR_LOG("[online] start: the online save cannot be read: the game stops, nothing is written\n");
    g_autosave.on = false;
    g_online.stop();
    if (!g_app.headless) {
        const std::string text = std::string(L("Your online save could not be read, so the game did not start.")) + "\n\n" +
                                 L("Your progress was not replaced. Close the game everywhere else, then start it online again. If this "
                                   "message comes back, ask for help on our Discord.");
        setup_alert(SDL_MESSAGEBOX_ERROR, text);
    }
    session_end("online save unreadable");
    log_close();
    shutdown_runtime_workers();
    if (!g_app.headless) shutdown_sdl();
    std::exit(3);
}

bool host_first_run(const std::string& nds_path, const std::string& dir, std::string& pak_path) {
    if (g_app.headless) return false;
    for (;;) {
        std::string dump = nds_path;
        if (dump.empty() && !ask_for_dump(dump)) return false;
        std::atomic<bool> done{false};
        std::atomic<double> progress{0};
        std::string error;
        bool built = false;
        std::thread worker([&] {
            built = pak_create(dump, dir, pak_path, error, [&](double p) { progress = p; });
            done = true;
        });
        setup_wait(done,
                   {L("Preparing the game data"),
                    L("(only the first time)")},
                   &progress);
        worker.join();
        if (built) {
            switch_version(peek_game_code(pak_path));
            return true;
        }
        setup_alert(SDL_MESSAGEBOX_ERROR, error);
        if (!nds_path.empty()) return false;  // a dump given on the command line: no retry
    }
}

void host_data_error(const std::string& path) {
    if (g_app.headless || !g_video.window) return;
    setup_alert(SDL_MESSAGEBOX_ERROR, L("The game data cannot be read:") + std::string("\n") + path + "\n\n" +
                                          L("Delete this file and start the game again to make it again from your dump, or reinstall the game from the launcher."));
}

// The match difficulty chosen ([game] match_difficulty, or NTR_MATCH_DIFFICULTY): normal, hard or expert.
std::string match_difficulty_setting() {
    static const char* forced = std::getenv("NTR_MATCH_DIFFICULTY");
    if (forced && *forced) return forced;
    return g_app.config.get("game", "match_difficulty");
}

namespace {

// NTR_INTERFACE_AUDIT=1: counts the pictures shown where the game's own box is seen while ours takes its place
// (tools/bot/interface_audit.py).
void audit_present() {
    static const char* const asked = std::getenv("NTR_INTERFACE_AUDIT");
    if (!asked || !*asked || *asked == '0') return;
    static uint64_t pictures = 0, with_ours = 0, between = 0;
    const int left = dialogue_left_to_the_game();
    pictures++, with_ours += g_dialogue.shown, between += gpu3d_between_shown() < 1;
    if (left < 0) NTR_LOG("[interface] picture %llu cannot be looked at: 3D at native size\n", (unsigned long long)g_clock.frame);
    if (left > 0) NTR_LOG("[interface] picture %llu-%03d: %d pieces of the game's own box\n", (unsigned long long)g_clock.frame,
                          int(std::lround(gpu3d_between_shown() * 100)), left);
    if (pictures % 60 == 0) NTR_LOG("[interface] %llu pictures, %llu with our box, %llu in between\n", (unsigned long long)pictures,
                                    (unsigned long long)with_ours, (unsigned long long)between);
}

// NTR_PRESENT_DUMP: the window as shown, one BMP per picture: <frame>-<ten-thousandths of a frame>-<how far on the
// way between two 3D frames, %>.bmp.
void dump_present(double offset) {
    if (!in_span(g_clock.frame, g_auto.present_from, g_auto.present_to)) return;
    SDL_Surface* s = read_window(g_video.renderer);
    if (!s) return;
    char name[64];
    std::snprintf(name, sizeof name, "%07llu-%04d-%03d.bmp", (unsigned long long)g_clock.frame, int(std::lround(offset * 10000)),
                  int(std::lround(gpu3d_between_shown() * 100)));
    SDL_SaveBMP(s, (g_auto.present_folder + name).c_str());
    SDL_DestroySurface(s);
}

// At every refresh of a faster display: presents the frame's first picture, then draws and presents the
// ones that follow until the refresh the next frame is for.
void present_pictures(int top_scale, int top_margin, int bottom_scale, int bottom_margin) {
    SmoothClock& clock = g_clock.smooth;
    auto present_next = [&]() -> const SmoothClock::Next& {
        if (g_auto.present_dump) {  // an ideal display
            const uint64_t due = clock.due();
            return clock.shown(due, SmoothClock::kWaitedNs);
        }
        const uint64_t before = SDL_GetTicksNS();
        if (const uint64_t hold = clock.hold_ns(before)) SDL_DelayPrecise(hold);
        const uint64_t held = SDL_GetTicksNS();
        present(g_video.renderer);
        const uint64_t after = SDL_GetTicksNS();
        g_clock.smooth_waited += after - before;
        return clock.shown(after, after - held);
    };
    bool drew_3d = false;
    const uint64_t scaled = gpu_take_scaled_work(drew_3d);  // of the frame itself
    SmoothClock::Next next = present_next();
    double on_screen = gpu3d_between_shown();
    while (next.what == SmoothClock::Next::Between) {
        const uint64_t since = SDL_GetTicksNS();
        gpu3d_show_between(next.offset);
        if (const double shown = gpu3d_between_shown(); shown != on_screen) {
            on_screen = shown;
            const uint32_t *top = nullptr, *bottom = nullptr;
            gpu_between_pictures(top, bottom);
            g_clock.picture++;
            const uint64_t prev = g_clock.picture - 1;
            const uint32_t* const pics[2] = {top, bottom};
            const int scales[2] = {top_scale, bottom_scale};
            for (int i = 0; i < 2; i++) {
                if ((!pics[i] || scales[i] <= 0) && prev && g_video.post_frame[i] == prev &&
                    g_video.smaa_edges_frame[i] == prev && g_video.smaa_weights_frame[i] == prev) {
                    g_video.smaa_edges_frame[i] = g_video.smaa_weights_frame[i] = g_video.post_frame[i] = g_clock.picture;
                }
            }
            upload_screens(top, top_scale, top_margin, bottom, bottom_scale, bottom_margin, true);
            g_clock.between++;
        } else if (clock.unlimited()) {  // the same again: the next DS frame may move something
            next = clock.still();
            break;
        }
        // The navy reserved phone area never touches the game's two textures.
        if (touch_controls_shown()) SDL_SetRenderDrawColor(g_video.renderer, 5, 12, 27, 255);
        else SDL_SetRenderDrawColor(g_video.renderer, 0, 0, 0, 255);
        SDL_RenderClear(g_video.renderer);
        draw_layout(0, 0, 1, true);
        as_on_ds_draw();
        draw_imgui_overlays();
        draw_online_hud();
        if (g_auto.present_dump) dump_present(next.offset);
        audit_present();
        g_clock.smooth_extra += SDL_GetTicksNS() - since;
        next = present_next();
        if (card_lost()) break;
    }
    bool ignored = false;
    gpu_take_scaled_work(ignored);
    gpu_add_scaled_work(scaled, drew_3d);
}

}  // namespace

void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                  int bottom_margin) {
    const bool light = host_light_frame();  // of this frame (before it is counted)
    g_clock.frame++;
    // Not in the DS's picture, without a window, or under a page that shows a part of the game's picture.
    gpu2d_set_smooth_fades(!g_app.headless && !g_as_on_ds.on && !g_page.shown && g_app.config.get_bool("video", "smooth_fades"));
    const bool jumped = g_savestate_loaded;
    after_savestate();
    replay_frame_start();
    const bool replaying = g_replay.active;
    if (!replaying) {  // a goal replay: no rewind states, achievements or presence from the past
        rewind_tick();
        // The speedrun timer counts this frame (neither the pause menu nor a goal replay gets
        // here, nor do the match statistics count it twice); rewind and fast forward make the
        // run assisted.
        if (g_in.rewinding) speedrun_assist("rewind");
        if (fast_forward()) speedrun_assist("fast_forward");
        speedrun_frame(!online_rules() && g_app.config.get_bool("ui", "speedrun_timer"),
                       g_app.config.get_bool("ui", "match_stats"), held_buttons());
        rumble_frame();
        achievements_frame();
    }
    // Match difficulty: never online nor with a second player (fair play, and both games must play the
    // same match); NTR_MATCH_DIFFICULTY takes priority (tests).
    // Also during a goal replay, as when the frames were first played.
    match_ai_set_level(online_rules() || versus_on() || wm_link() != nullptr ? 0 : match_difficulty_from_text(match_difficulty_setting()));
    apply_dialogue_box(jumped);
    // The player's controls in the game's words and pictures; recorded inputs keep the DS's (button_play_on).
    if (!g_control_words_on) {
        if (g_video.phone) ui::stylus_used(true);
        g_control_words_on = [] { return button_play_on() && !ui::stylus_used_last(); };
        g_control_word = [](const char* button, const char* code) {  // in the language of the sentence, the cartridge's
            const Language menus = language();
            Language words = Language::English;
            language_from_code(code, words);
            set_language(words);
            const std::string name = ui::control_word(g_app.config, button);
            set_language(menus);
            return name;
        };
    }
    // Dialogue text speed: allowed online (it gives no advantage); NTR_TEXT_SPEED takes priority (tests).
    static const char* text_speed_env = std::getenv("NTR_TEXT_SPEED");
    text_speed_set(text_speed_from_text(text_speed_env && *text_speed_env ? text_speed_env
                                                                            : g_app.config.get("game", "text_speed").c_str()));
    camera_zoom_frame();
    match_ai_frame();
    card_frame();
    refused_save_tick();
    if (!online_rules()) {  // online: no savestate (NTR_STATE_SAVE / _LOAD)
        if (g_clock.frame == g_auto.save_frame) savestate_request_save(1);
        if (g_clock.frame == g_auto.load_frame) savestate_request_load(1);
    }
    if (g_app.resume_frame && g_clock.frame == g_app.resume_frame) {
        // The app was closed in the background: on from where it was (the state is used once).
        // Online, a state from an earlier run would undo the server's progress: not loaded.
        if (const std::string saved = online_rules() ? "" : savestate_describe(kSuspendSlot); !saved.empty()) {
            NTR_LOG("[host] a state was saved in the background (%s)\n", saved.c_str());
            savestate_request_load(kSuspendSlot);
        }
        g_app.resume_frame = 0;
    }
    diag_frame(g_clock.frame);
    trace_frame(g_clock.frame);
    if (diag_termination_requested()) quit("terminated by signal");
    play_spans();
    bot_exchange();
    drive_virtual_pad();
    stylus_tick();
    if (!replaying) {  // a goal replay: the recorded inputs already hold what the mods made of them
        mod_input_tick();
        discord_frame(g_clock.frame);
        sky_set(sky_asked());
        sky_frame();
        // Catch-up/capped frames are rendered at native scale and not shown.
        // Logging their scale here writes a pair of lines every time the frame
        // skipper alternates x1/full resolution, which costs I/O on phones.
        // Continue advancing the sky on every game frame.
        if (!light) log_sky();
    } else {
        button_play_replay(g_replay.now.act);
        sky_frame(true);
    }
    tick_online();
    tick_online_boot();
    tick_ride(jumped);
    tick_tournament();
    tick_versus();
    tick_online_session();
    tick_online_autosave();
    online_save_tick();
    mods_native_frame(g_clock.frame);
    apply_pokes();
    log_peek();
    const int margins[2] = {top_margin, bottom_margin};
    write_captures(top, top_scale, bottom, bottom_scale, margins);
    // A light frame has no enlarged pictures: the pause menu keeps the last full one behind it
    // (an enlarged picture keeps its contents until the next full frame builds it again).
    if (!light) {
        remember_last(top, top_scale, top_margin, bottom, bottom_scale, bottom_margin);
        take_window_text();
    }
    if (g_in.want_screenshot) {
        g_in.want_screenshot = false;
        take_screenshot();
    }
    static const uint64_t test_at = env_number("NTR_3D_TEST");
    if (g_in.want_3d_test || (test_at && g_clock.frame == test_at)) {
        g_in.want_3d_test = false;
        const std::string name = std::string(file_stem()) + "-3d-test.txt";
        if (!gpu3d_shown_polygons()) {
            toast(L("3D test: no 3D on the screen"));
        } else {
            const bool saved = native3d::test(host_data_path() + name, game_version().title);
            toast(native3d::test_running() ? std::string(L("3D test: keep playing for ten seconds"))
                  : saved                  ? std::string(L("3D test")) + ": " + name
                                           : std::string(L("3D test: the file could not be written")));
        }
        restart_pacing();
    }
    if (std::string text; native3d::test_tick(text)) {
        // The result is also in the clipboard: ready to paste in a message.
        const bool copied = !g_app.headless && SDL_SetClipboardText(text.c_str());
        toast(copied ? L("3D test finished: the result is copied, paste it in a message") : std::string(L("3D test")) + " (" + file_stem() + "-3d-test.txt)");
    }
    goal_watch();
    if (g_replay.want) {
        g_replay.want = false;
        if (g_replay.active) replay_end();
        else replay_start();
    }
    if (g_reset_requested) {
        g_reset_requested = false;
        relaunch(g_reset_parameter);
    }
    card_loss_tick(jumped);
    if (g_auto.exit_frame && g_clock.frame >= g_auto.exit_frame) {
        if (!g_autosave.on) {
            NTR_LOG("[host] exiting after %llu frames\n", (unsigned long long)g_clock.frame);
            quit("NTR_EXIT_FRAME");
        } else if (g_autosave.quit_reason.empty()) {
            NTR_LOG("[host] exiting after %llu frames\n", (unsigned long long)g_clock.frame);
            quit_after_online_save("NTR_EXIT_FRAME");  // online: the game saves first, as on Quit
        }
    }
    if (g_app.headless) {
        bench_tick();
        photo_frame();
        record_frame_input();
        return;
    }
    if (g_auto.away_frame && g_clock.frame == g_auto.away_frame) {
        for (const SDL_EventType type : {SDL_EVENT_WILL_ENTER_BACKGROUND, SDL_EVENT_DID_ENTER_BACKGROUND}) {
            SDL_Event ev{};
            ev.type = type;
            SDL_PushEvent(&ev);
        }
        if (g_auto.away_ms) {
            std::thread([ms = g_auto.away_ms] {
                SDL_Delay(ms);
                SDL_Event ev{};
                ev.type = SDL_EVENT_DID_ENTER_FOREGROUND;
                SDL_PushEvent(&ev);
            }).detach();
        }
    }
    if (g_auto.crash_at && g_clock.frame == g_auto.crash_at) *reinterpret_cast<volatile int*>(uintptr_t(16)) = 0;  // NTR_CRASH
    if (g_auto.stall_ms && in_span(g_clock.frame, g_auto.stall_from, g_auto.stall_to) &&
        (g_clock.frame - g_auto.stall_from) % g_auto.stall_every == 0) {
        SDL_Delay(uint32_t(g_auto.stall_ms));  // NTR_STALL: a hiccup, as a busy machine has
    }
    // Fast forward shows every (ff_speed * present_div)-th frame (60 or 30 pictures/s); with
    // fps_cap = 30 every second frame is skipped from presentation while simulation keeps 60 Hz;
    // locked to the display, a frame after a missed refresh is not shown either (catching up).
    if ((runs_free() && g_clock.frame % ff_step() != 0) || g_clock.skip_present || g_clock.cap_present ||
        g_app.background || card_lost()) {
        if (g_clock.skip_present) g_clock.skipped++;
        if (g_clock.smooth_on) g_clock.smooth.unseen(present_now());
        end_windowed_frame();
        return;
    }
    g_clock.picture++;
    as_on_ds_tick();
    upload_screens(top, top_scale, top_margin, bottom, bottom_scale, bottom_margin);
    match_tick();
    small_screen_tick(native3d::on_card(top) ? nullptr : top,
                      size_t(kScreenWidth + 2 * top_margin) * top_scale * kScreenHeight * top_scale);
    if (touch_controls_shown() && !g_replay.free_cam) SDL_SetRenderDrawColor(g_video.renderer, 5, 12, 27, 255);
    else SDL_SetRenderDrawColor(g_video.renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_video.renderer);
    prepare_remote_players();
    if (g_replay.active && g_replay.free_cam) {  // the replay seen through the free camera
        photo_camera_tick();
        g_photo.dirty = true;
        photo_refresh_preview();
        photo_draw_view();
    } else {
        draw_layout(0, 0, 1, true);
    }
    as_on_ds_draw();
    draw_imgui_overlays();
    draw_online_hud();
    if (g_auto.window_bmp_frame && g_clock.frame >= g_auto.window_bmp_frame) {
        save_window_bmp();
        g_auto.window_bmp_frame = 0;
    }
    // From the first frame shown at or after it (a frame caught up unseen would miss it).
    if (g_auto.menu_shot_frame && g_clock.frame >= g_auto.menu_shot_frame) {
        g_in.want_menu = true;
        g_auto.menu_shot_frame = 0;
    }
    draw_second_window(false);
    if (g_auto.present_dump) dump_present(g_clock.smooth_on ? g_clock.smooth.next().offset : 0);
    audit_present();
    if (g_clock.smooth_on) {
        present_pictures(top_scale, top_margin, bottom_scale, bottom_margin);
    } else {
        const uint64_t before = SDL_GetTicksNS();
        if (const uint64_t hold = g_clock.pacer.pre_present_sleep_ns(before, runs_free())) SDL_DelayPrecise(hold);
        present(g_video.renderer);
        // Only attribute present duration to display wait when vsync is actually enabled.
        g_clock.present_wait = g_video.vsync ? SDL_GetTicksNS() - before : 0;
    }
    g_clock.shown++;
    replay_after_present();
    photo_frame();
    end_windowed_frame();
}

void host_audio_push(const int16_t* frames, size_t count) {
    if (g_sound.wav) {
        std::fwrite(frames, 4, count, g_sound.wav);
        g_sound.wav_frames += uint32_t(count);
    }
    if (!g_sound.stream || g_in.rewinding || g_app.background || count == 0) {
        if (g_app.pacing_log && (g_in.rewinding || g_app.background)) g_sound.diagnostic.break_interval();
        return;
    }
    if (g_replay.active && (g_replay.speed < 1 || g_replay.free_cam)) {
        if (g_app.pacing_log) g_sound.diagnostic.break_interval();
        return; // slow motion: silent
    }
    refit_audio_device();
    // Grow reusable audio buffers outside the stream lock so the locked path never allocates.
    if (g_sound.fade_buf.size() < count * 2) g_sound.fade_buf.resize(count * 2);
    if (g_sound.silence_buf.empty()) g_sound.silence_buf.assign(4096 * 2, 0);
    const bool silent_frame = is_silent_frames(frames, int(count));
    SDL_LockAudioStream(g_sound.stream);  // the audio thread's callback reads the history
    const int queued_bytes = SDL_GetAudioStreamQueued(g_sound.stream);
    const int queued = queued_bytes / 4;
    const int missing = g_sound.missing.exchange(0);
    const bool was_gap = std::exchange(g_sound.gap, false);
    const int effective_missing = was_gap ? 0 : missing;
    if (g_sound.device_resumed && !was_gap) g_sound.queue_min = std::min(g_sound.queue_min, queued);
    // A late frame is caught up by the frames after it, which run at once: their sound refills
    // the queue, so no silence is queued for it (AudioPacer::next).
    const int behind = g_app.throttle ? g_clock.pacer.frames_behind(SDL_GetTicksNS()) : 0;
    const bool free_run = runs_free();
    if (g_app.pacing_log) {
        if (g_sound.device_resumed && !was_gap && !free_run && queued_bytes >= 0)
            g_sound.diagnostic.observe(SDL_GetTicksNS(), queued, int(count));
        else g_sound.diagnostic.break_interval();
    }
    const uint32_t prev_underruns = g_sound.pacer.stats().underruns;
    const AudioPacer::Decision d = g_sound.pacer.next(queued, int(count), free_run, effective_missing,
                                                      behind * int(count), silent_frame);
    if (g_sound.pacer.stats().underruns > prev_underruns) g_sound.starves++;
    if (d.stretch) g_sound.longer++;
    SDL_SetAudioStreamFrequencyRatio(g_sound.stream, float(d.ratio));
    if (d.push) {
        if (d.silence > 0) {
            play_audio_tail(g_sound.stream);  // what play_on() was playing does not stop short
            const int chunk_cap = int(g_sound.silence_buf.size() / 2);
            int rem = d.silence;
            while (rem > 0) {
                const int n = std::min(rem, chunk_cap);
                SDL_PutAudioStreamData(g_sound.stream, g_sound.silence_buf.data(), n * 4);
                g_sound.history.push(g_sound.silence_buf.data(), n);
                rem -= n;
            }
        }
        if (d.fade_in) g_sound.stretch.reset();
        int made = 0;
        const int16_t* sound = g_sound.stretch.push(frames, int(count), d.stretch, made);
        if (d.fade_in || d.fade_out) {
            if (g_sound.fade_buf.size() < size_t(made) * 2) g_sound.fade_buf.resize(size_t(made) * 2);
            std::memcpy(g_sound.fade_buf.data(), sound, size_t(made) * 4);
            audio_fade(g_sound.fade_buf.data(), made, d.fade_in, d.fade_out);
            sound = g_sound.fade_buf.data();
        }
        SDL_PutAudioStreamData(g_sound.stream, sound, made * 4);
        g_sound.history.push(sound, made);
        g_sound.tail_played = d.fade_out;  // nothing for play_on() to go on from
        g_sound.silenced = false;
    } else if (d.fade_tail) {
        play_audio_tail(g_sound.stream);
    }
    SDL_UnlockAudioStream(g_sound.stream);
    if (!g_sound.device_resumed && d.push) {
        SDL_ResumeAudioStreamDevice(g_sound.stream);
        g_sound.device_resumed = true;
    }
}

uint16_t host_keyinput() { return uint16_t(~held_buttons() & 0x3FF); }

uint16_t host_extkeys() {
    // Bit 0 = X, bit 1 = Y, bit 6 = pen down, bit 7 = hinge closed; all active low.
    const uint16_t xy = uint16_t(held_buttons() >> 10) & 3;
    uint16_t value = 0x007F & ~xy;
    if (pen_down()) value &= ~(1u << 6);
    return value;
}

// The point the game gets: inside the 256x192 screen (see touch_reach).
bool host_touch(int& x, int& y) {
    if (g_replay.active) {
        if (g_replay.now.mod_point) x = g_replay.now.x, y = g_replay.now.y;
        else widescreen_clamp_touch_4_3(g_replay.now.x, g_replay.now.y, x, y);
        return pen_down();
    }
    widescreen_clamp_touch_4_3(g_in.touch_x, g_in.touch_y, x, y);
    if (g_mod_in.on && g_mod_in.moved) {
        x = g_mod_in.x;
        y = g_mod_in.y;
    }
    return pen_down();
}

bool host_touch_wide(int& x, int& y) {
    if (g_replay.active) {
        if (g_replay.now.mod_point) x = g_replay.now.x, y = g_replay.now.y;
        else widescreen_clamp_touch_wide(g_replay.now.x, g_replay.now.y, touch_reach(), x, y);
        return pen_down();
    }
    widescreen_clamp_touch_wide(g_in.touch_x, g_in.touch_y, touch_reach(), x, y);
    if (g_mod_in.on && g_mod_in.moved) {
        x = g_mod_in.x;
        y = g_mod_in.y;
    }
    return pen_down();
}

// The online start's test (NTR_ONLINE_BOOT_TEST) plays like an online session: no native mods.
bool host_online_session() { return online_rules() || online_boot_test(); }

int host_touch_reach() { return touch_reach(); }

}  // namespace ntr
