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
#include <ntr/control_words.h>
#include <ntr/dialogue_box.h>
#include <ntr/field_map.h>
#include <ntr/field_menu.h>
#include <ntr/game_settings.h>
#include <ntr/mod_settings.h>
#include <ntr/native_match.h>
#include <ntr/native_equipment.h>
#include <ntr/native_shop.h>
#include <ntr/native_train.h>
#include <ntr/native_pass.h>
#include <ntr/native_scout.h>
#include <ntr/native_search.h>
#include <ntr/native_techniques.h>
#include <ntr/native_formation.h>
#include <ntr/native_prematch.h>
#include <ntr/native_gains.h>
#include <ntr/native_order.h>
#include <ntr/native_stats.h>
#include <ntr/native_index.h>
#include <ntr/native_blog.h>
#include <ntr/native_records.h>
#include <ntr/native_results.h>
#include <ntr/native_tally.h>
#include <ntr/native_help.h>
#include <ntr/native_emblem.h>
#include <ntr/native_binder.h>
#include <ntr/native_bracket.h>
#include <ntr/native_relations.h>
#include <ntr/native_save.h>
#include <ntr/native_friendly.h>
#include <ntr/native_join.h>
#include <ntr/native_name.h>
#include <ntr/native_title.h>
#include <ntr/native_extras.h>
#include <ntr/native_osaka.h>
#include <ntr/native_gallery.h>
#include <ntr/native_travel.h>
#include <ntr/native_shirts.h>
#include <ntr/native_items.h>
#include <ntr/game_font.h>
#include <ntr/native_team.h>

struct ImFont;

namespace ntr {
class Achievements;
struct Achievement;
class SpeedrunTimer;
class MatchStatsTracker;
}  // namespace ntr

namespace ntr::ui {

// Sets up the ImGui context, style and the embedded fonts (Kanit, Barlow) for a window, scaled by `scale`.
void init(SDL_Window* window, SDL_Renderer* renderer, float scale);
ImFont* bold_font();  // used for titles; the regular weight is the default font
// [accessibility]: size of the pause menu and notices (0.75 to 2) and the high-contrast theme.
void set_accessibility(float ui_scale, bool high_contrast);
void shutdown();
void process_event(const SDL_Event& ev);
// A gamepad was plugged in or removed. The events of the running game are not given to process_event: without this
// call, the menu keeps the gamepads it had when the interface first drew something.
void gamepads_changed();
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
    // video.renderer = gpu was asked for and the graphics card cannot do it.
    std::function<bool()> native_3d_refused;
    bool pages = false;   // the game has menus of ours ([video] game_menus): Display shows the theme and the menus in use
    bool themes = false;  // the looks of [video] theme are offered (themes_offered in host.cpp)
    bool trials = false;  // NTR_TRIALS=1: what is hidden for now is shown (config.cpp, hide_trials)
    // The widescreen shape in use ("16:10", "16:9", "21:9" or "off"): what video.widescreen = auto
    // picked for this display. Asked again after each change.
    std::function<std::string()> widescreen_shape;
    // The 3D resolution video.resolution_3d = auto has chosen (its scale), or 0 when not auto.
    std::function<int()> auto_3d_scale;
    // Built-in performance benchmark (Display page, roadmap 1.8.b).
    struct BenchmarkUi {
        bool available = false;
        bool running = false;
        bool in_warmup = false;
        bool completed = false;
        bool limited_3d = false;
        int current_scale = 0;
        int phase_index = 0;
        int total_phases = 0;
        float progress = 0.0f;
        int recommended_scale = 0;
        double recommended_mean_ms = 0.0;
        double recommended_p95_ms = 0.0;
    };
    std::function<BenchmarkUi()> benchmark_status;
    std::function<void()> benchmark_start;
    std::function<void()> benchmark_stop;
    std::function<void(int)> benchmark_applied;
    // The 3D test (docs/graphics/NATIVE-3D.md): runs once the menu is closed.
    std::function<void()> test_3d;
    // The PC did not keep up with the 3D resolution chosen by hand (the host's slowdown notice):
    // with `to` set, the menu opens on the question of switching from ×`from` to ×`to`. Yes
    // stores video.resolution_3d like the Display page; `answer` then gets true, or false when
    // the player keeps the current one (No, Escape, B / Circle).
    struct Lower3d {
        int from = 0, to = 0;
        std::function<void(bool)> answer;
    };
    Lower3d lower_3d;
    // The Display page's preview: the frame the menu opened on, as the window would show its main screen
    // with the settings of the moment, and with those of when the menu was opened. Asked for each picture
    // of the page: the next ones follow the settings.
    struct Preview {
        bool available = false;         // a frame of the game was kept; its picture comes at once, or nearly
        SDL_Texture* now = nullptr;
        SDL_Texture* before = nullptr;  // null until something changes the picture
        int w = 0, h = 0;               // their size, in window pixels
        float x = 0.5f, y = 0.5f;       // the part to look at first (the middle of the 3D)
        bool has_3d = false;            // the frame has 3D in it
        bool heavy = false;             // the processor takes too long for the game to keep its speed
        float ms = 0;                   // what one frame's picture takes, in milliseconds
    };
    std::function<Preview()> preview;
    // The active mods that have options (settings.json), for the Mods page.
    std::vector<ModSettings> mods;
    // The mods the savestate slots go with ("A v1.0, B"): those that change the game's files;
    // empty without any.
    std::string state_mods;
    // Online session (IE1, fair play): a slimmer menu. The Savestates and Mods pages, Restart,
    // the fast forward and rewind settings and the shortcuts that do nothing online (fast
    // forward, auto A, rewind, savestates and their slots) are not shown at all. Solo: false.
    bool online = false;
    // The Photo page (Solo): photo mode can open; the last goal's replay cannot when this says
    // why (translated), "" when it can.
    bool photo_available = false;
    std::string replay_unavailable;
    std::function<bool()> save_refused;  // is the last save still missing from the file (the disk refused it)?
    // The train between IE1 and IE2 (station.h), asked for when the menu opens. `line`: this cartridge has one.
    struct Train {
        bool line = false, prepared = false, saved = false, open = false;  // the other game, its save, the station in it
        bool running = false;                                             // the agent is in the game now
        bool failed = false;                                              // this game, as its mods leave it, refused him
        bool forced = false;                                              // whatever the option: the train opened this game
        std::string other;                                                // the other game's name
    };
    Train train;
    bool ground_marks = false;  // the techniques can mark the pitch (not on the Japanese cartridges)
    bool match_duels = false;  // on Hard and Expert the rivals choose their duels too (not IE1 Japan)
    // The cartridge's own settings (ntr/game_settings.h), on the Sound and Controls pages; a change is told, and shown at once.
    GameSettings game_settings;
    std::function<void(const GameSettings&)> game_settings_changed;
    bool match_difficulty = false;  // the game has the match difficulty (match_ai.cpp): General shows it
};

// Photo mode's panel (host.cpp run_photo): the camera's zoom and tilt, the look, the photo's
// size and what goes in it. The host fills it each frame and reads the changes back.
struct PhotoPanelData {
    float zoom = 1, roll_deg = 0;
    float contrast = 1, saturation = 1, brightness = 0, vignette = 0;
    int tone = 0;  // 0 none, 1 black and white, 2 sepia, 3 warm, 4 cold
    bool show_bottom = false;  // the touch screen under the photo
    bool hide_flat = true;     // leave out what the game draws flat in 3D (menus, 2D marks)
    int size = 4;              // 1 to 4 times the 3D resolution
    int out_w = 0, out_h = 0;  // the photo's size in pixels
    std::string keys;          // the controls, translated, one line each
};
enum class PhotoPanelAction { None, Save, Reset, Close };
PhotoPanelAction photo_panel(PhotoPanelData& data);

// True while waiting for a key or gamepad input to bind; such events must then be passed
// to capture_event instead of being handled normally.
bool capturing();
void capture_event(const SDL_Event& ev);

// Button icons = auto follows the device used last: every input event of the game and of the
// menu goes through here (a key press: the keyboard; a gamepad button, a trigger or a stick
// pushed well past its middle, or a gamepad plugged in: that gamepad).
void track_input_device(const SDL_Event& ev);
// The gamepad the player was holding was unplugged, and nothing was pressed since. The menu says it.
bool gamepad_gone();
void forget_gamepad_gone();
// Whether the last input came from a gamepad.
bool last_input_is_gamepad();
// The gamepad in the player's hands, 0 when he last used something else.
uint32_t held_gamepad();
// A saved input in words: the key as printed ("Esc" in the player's language), or the button as
// that gamepad names it ("LT", "L2", "ZL").
std::string input_name(const std::string& input, bool gamepad);

// A savestate slot as the pause menu shows it.
struct StateSlot {
    std::string text;       // "" when empty; otherwise when it was saved, or why it cannot be loaded
    bool loadable = false;
    std::string thumbnail;  // its picture (PNG), "" when none
    std::string place;      // where it was saved, "" when unknown
};

enum class PauseAction { None, Resume, Restart, Quit, SaveState, LoadState, DeleteState, PhotoMode, GoalReplay };
void pause_open_game();  // the menu opens on the Game page
void pause_open_benchmark();  // on the speed test's row of the Display page
// Closes the list of choices or the question open in the menu; false when there is none (the key of the menu then closes the menu).
bool close_list();
// One frame of the in-game pause menu, settings included, filling the window over the
// dimmed game. For SaveState, LoadState and DeleteState, `slot` receives the chosen slot (1 is the first).
PauseAction pause_menu(Config& config, const std::string& path, const SettingsOptions& options,
                       const std::vector<StateSlot>& slots, int& slot);

// --- achievements (ntr/achievements.h) ----------------------------------------------------

// Lists every achievement with its icon, name, description and unlock time, unlocked ones
// first: the pause menu's Achievements page.
void achievements_list(const Achievements& achievements, SDL_Renderer* renderer);
// The "achievement unlocked" notice in the top corner of an overlay frame; `shown` runs
// from 0 (hidden) to 1 (fully visible).
// `others`: how many more came with it, then told together.
void achievement_popup(const std::string& name, int others, SDL_Renderer* renderer, const std::string& icon_path, float shown);

// --- speedrun timer and match statistics (docs/features/SPEEDRUN-STATS.md) ------------------

// The timer in a corner of an overlay frame (0 top left, 1 top right, 2 bottom left, 3 bottom
// right): the run's in-game time coloured against the personal best, the last split and its
// delta, « Assisted » when rewind, fast forward, savestates or cheats were used.
void speedrun_overlay(const SpeedrunTimer& timer, int corner, bool page = false);
// The pause menu's Speedrun page: the run's splits with their deltas and LiveSplit colours, the
// personal best's next ones, the rules. True when « New run » was chosen.
bool speedrun_page(const SpeedrunTimer& timer, const std::string& splits_file, const std::string& reset_hint);

// A match's statistics for the card and the pause menu's Match page. `detailed` is false for a
// cartridge whose match memory is not mapped yet: only the goals are known.
struct MatchStatsView {
    const MatchStatsTracker* stats = nullptr;
    std::string home, away;  // team names (UTF-8), "" when unknown
    bool detailed = false;
    bool live = false;       // the match is still going
    bool training_solo = false;
    bool training_interrupted = false;
};
void match_stats_page(const MatchStatsView& view);
// The card shown after the final whistle, at the top centre of an overlay frame; `shown` 0..1.
void match_stats_card(const MatchStatsView& view, float shown);

// The PC does not keep up with the 3D resolution ×`from`: the notice in the top corner of an
// overlay frame that tells the player to open the menu to switch to ×`to`; `shown` as above,
// `below_popup` when the achievement's notice is on screen too.
// Playing with the buttons: the hints (DS button key of Controls, English text) at the bottom of
// the window, and the marker over the player the buttons move (renderer logical pixels of his feet, and of a DS pixel).
void button_hints(Config& config, const std::vector<std::pair<std::string, std::string>>& hints, float x, float y,
                  float w, float h);
void player_marker(float x, float y, float scale, bool target = false);
void distinct_player_marker(float x, float y, float scale, bool target, const SDL_FRect& clip);
// The player's controls in the game's own pictures (control_words.h): one of them covered by ours, over
// the rectangle it has in the renderer's logical pixels, drawn inside `clip` only; behind the other overlays.
void control_picture(Config& config, const ControlMark& mark, const SDL_FRect& at, const SDL_FRect& clip);
// The name of a DS button ("A", "MOVE" for the directions) in the words of a dialogue: "" when unbound.
std::string control_word(Config& config, const char* button);
// The stylus (a click in the game, a finger) was the last device used: set by the host, cleared by a key or a button.
void stylus_used(bool used);
bool stylus_used_last();
// The command under the cursor of the buttons (a duel, a shot...): a yellow frame around it.
void command_cursor(float x, float y, float w, float h, float scale);

// The game's "Players" screen as one page over the whole window (native_team.h), between begin_overlay_frame and
// end_overlay_frame, with the mouse in output pixels. Returns the game's touch area that was clicked, -1 for none.
struct PageMouse {
    float x = 0, y = 0;
    bool inside = false;
    bool clicked = false, menu = false;  // the left and the right button, just pressed
    bool held = false;                   // the left one
    bool lost = false;                   // what it was doing is over without an end: a pause, another window
    bool grab = false, along = false;    // a finger starts to move: it takes what can be dragged and clicks nothing; `along`: up or down, as a list goes
};
// How the pages show on a phone: for a finger (no keys drawn, larger places to touch), in the part of the window nothing of the phone covers.
struct PageTouch {
    bool finger = false;
    float x = 0, y = 0, w = 0, h = 0;  // w 0: the whole window
};
void set_page_touch(const PageTouch& touch);
void forget_page_drag();  // the page has gone
bool page_dragging();  // the last picture of a page has something that follows the finger
// Whether a page can be read there: on an upright phone its words would be a few pixels high, the game's own two screens are larger.
inline bool page_fits(float w, float h) { return w >= 1280 * 0.42f && h >= 720 * 0.42f; }
void use_game_fonts(const GameFont* (*font)(GameFace face));  // the letters of the orange look, game_font; none: the interface's own
int team_page(Config& config, SDL_Renderer* renderer, const TeamView& view, const PageMouse& mouse);
int items_page(Config& config, SDL_Renderer* renderer, const ItemsView& view, const PageMouse& mouse);  // "Items" (native_items.h)
int equipment_page(Config& config, SDL_Renderer* renderer, const EquipView& view, const PageMouse& mouse);  // "Equipment" (native_equipment.h)
int techniques_page(Config& config, SDL_Renderer* renderer, const TechView& view, const PageMouse& mouse);  // "Techniques" (native_techniques.h)
int shop_page(Config& config, SDL_Renderer* renderer, const ShopView& view, const PageMouse& mouse);             // a shop, to buy and to sell (native_shop.h)
int train_page(Config& config, SDL_Renderer* renderer, const TrainView& view, const PageMouse& mouse);           // a training spot, before and after (native_train.h)
int pass_page(Config& config, SDL_Renderer* renderer, const PassView& view, const PageMouse& mouse);             // a technique passed on (native_pass.h)
int scout_page(Config& config, SDL_Renderer* renderer, const ScoutView& view, const PageMouse& mouse);           // the players found, to recruit (native_scout.h)
int search_page(Config& config, SDL_Renderer* renderer, const SearchView& view, const PageMouse& mouse);         // what is asked of that search (native_search.h)
int formation_page(Config& config, SDL_Renderer* renderer, const FormationView& view, const PageMouse& mouse);  // "Formation" (native_formation.h)
int prematch_page(Config& config, SDL_Renderer* renderer, const PrematchView& view, const PageMouse& mouse);  // the teams before a match (native_prematch.h)
int announce_page(Config& config, const AnnounceView& view, const PageMouse& mouse);  // the controls, before the kick-off (native_prematch.h)
int gains_page(Config& config, SDL_Renderer* renderer, const GainsView& view, const PageMouse& mouse);  // a match won (native_gains.h)
int stats_page(Config& config, SDL_Renderer* renderer, const StatsView& view, const PageMouse& mouse);  // half time, full time (native_stats.h)
int order_page(Config& config, SDL_Renderer* renderer, const OrderView& view, const PageMouse& mouse);  // the shoot-out (native_order.h)
int index_page(Config& config, SDL_Renderer* renderer, const IndexView& view, const PageMouse& mouse);  // the players index (native_index.h)
int blog_page(Config& config, SDL_Renderer* renderer, const BlogView& view, const PageMouse& mouse);  // the blog (native_blog.h)
int help_page(Config& config, SDL_Renderer* renderer, const HelpView& view, const PageMouse& mouse);  // the game's help (native_help.h)
int emblem_page(Config& config, SDL_Renderer* renderer, const EmblemView& view, const PageMouse& mouse);  // the crest of the multiplayer's team (native_emblem.h)
int records_page(Config& config, SDL_Renderer* renderer, const RecordsView& view, const PageMouse& mouse);  // IE2's records (native_records.h)
int tally_page(Config& config, SDL_Renderer* renderer, const TallyView& view, const PageMouse& mouse);  // IE2's friendly matches won (native_tally.h)
int results_page(Config& config, SDL_Renderer* renderer, const ResultsView& view, const PageMouse& mouse);  // the record of the wireless games (native_results.h)
int binder_page(Config& config, SDL_Renderer* renderer, const BinderView& view, const PageMouse& mouse);  // IE2's index of techniques (native_binder.h)
int bracket_page(Config& config, SDL_Renderer* renderer, const BracketView& view, const PageMouse& mouse);  // IE1's tournament (native_bracket.h)
int save_page(Config& config, SDL_Renderer* renderer, const SaveView& view, const PageMouse& mouse);  // "Sauvegarde" (native_save.h)
int relations_page(Config& config, SDL_Renderer* renderer, const RelationsView& view, const PageMouse& mouse);  // who can join the club (native_relations.h)
int shirts_page(Config& config, SDL_Renderer* renderer, const ShirtsView& view, const PageMouse& mouse);  // the friendlies' shirt (native_shirts.h)
int friendly_page(Config& config, SDL_Renderer* renderer, const FriendlyView& view, const PageMouse& mouse);  // the friendly matches (native_friendly.h)
int join_page(Config& config, SDL_Renderer* renderer, const JoinView& view, const PageMouse& mouse);  // the new member (native_join.h)
int name_page(Config& config, SDL_Renderer* renderer, const NameView& view, const PageMouse& mouse);  // the name entry (native_name.h)
int title_page(Config& config, SDL_Renderer* renderer, const TitleView& view, const PageMouse& mouse);  // the title's menu (native_title.h)
int extras_page(Config& config, SDL_Renderer* renderer, const ExtrasView& view, const PageMouse& mouse);  // the gifts of the closed services (native_extras.h)
int osaka_page(Config& config, SDL_Renderer* renderer, const OsakaView& view, const PageMouse& mouse);  // the training centre of Osaka (native_osaka.h)
int gallery_page(Config& config, SDL_Renderer* renderer, const GalleryView& view, const PageMouse& mouse);  // the title's films and music (native_gallery.h)
int travel_page(Config& config, SDL_Renderer* renderer, const TravelView& view, const PageMouse& mouse);  // the map to travel by (native_travel.h)
// The story's dialogue (dialogue_box.h), between begin_overlay_frame and end_overlay_frame, in `area` (the renderer's
// logical pixels). Adds where its answers are to `answers`.
void dialogue_box(Config& config, SDL_Renderer* renderer, const DialogueView& view, const SDL_FRect& area,
                  std::vector<SDL_FRect>& answers);
void dialogue_box(Config& config, SDL_Renderer* renderer, const DialogueView& view, const SDL_FRect& area,
                  std::vector<SDL_FRect>& answers, PageTheme theme);  // in the look of the pages (themed_dialogue.h)
// The same for the cartridge's own box drawn again, over the 4:3 picture of the bottom screen in `screen`.
void dialogue_sharp(Config& config, SDL_Renderer* renderer, const DialogueView& view, const SDL_FRect& screen);
void dialogue_box_forget();  // their textures
// The field's menu (field_menu.h) over the whole window, between begin_overlay_frame and end_overlay_frame, with the
// mouse in output pixels. Returns the area of the line clicked, -1 for none.
int field_menu(Config& config, SDL_Renderer* renderer, const FieldMenuView& view, const PageMouse& mouse);
// The button in place of the game's bag, on the top right corner of a picture of `size` pixels, `unit` of them for one of
// a 720 lines high screen. Returns the part of the picture it takes, from that corner.
SDL_FPoint field_button(Config& config, SDL_FPoint size, float unit);
// The place and the objective beside the field's map (field_map.h), which is at `map` in a window of `size`; `shown`: 0 to 1.
constexpr float kMapWordsHeight = 84;  // at most, in a window 720 high, before the size of the interface
float map_words_height();              // with it
void field_map(Config& config, const FieldMapView& view, const SDL_FRect& map, SDL_FPoint size, float shown);
void native_kit_forget();  // its textures (made again when needed)
// The match's display (native_match.h) over the game's picture, at `at` in output pixels, where the ball of the view
// is too. Returns the command that was clicked, -1 for none.
struct MatchPlace {
    float x = 0, y = 0, w = 0, h = 0;
};
int match_hud(Config& config, SDL_Renderer* renderer, const MatchView& view, const MatchPlace& at, const PageMouse& mouse);
void slow_notice(int from, int to, float shown, bool below_popup);

// Online chat: a message the server refused or a mute, at the top centre of an overlay frame.
// `title` and `body` are already translated (L()); `icon_name` is one of the menu's icons
// ("lock", "info"...); `shown` as above.
void chat_notice(const char* title, const char* body, const char* icon_name, float shown);

// Goal replays: the offer after a goal and the replay's own notice, at the top centre of an
// overlay frame, like chat_notice but in the menu's blue and yellow. Texts already translated.
void replay_notice(const char* title, const char* body, float shown);
bool replay_notice_hit(float x, float y);  // the last rendered card in output pixels

// Online session (IE1): the badge in the top corner of an overlay frame, under the notices
// drawn after it. `title` ("ONLINE") and `detail` ("Channel 1 · 3 nearby · 18 ms") are already
// translated; `tone` is 0 connected (green), 1 waiting (yellow: connecting, queue), 2 the
// connection is lost (red); `left` puts it in the top left corner instead of the top right.
// `notice`, when not empty, is the latest chat line or server notice, in a strip under it.
void online_badge(const char* title, const char* detail, int tone, bool left, const char* notice);

// Online session (IE1): the loading card over the whole window while the game starts straight
// into the world (docs/online/IE1-ONLINE-BOOT.md): the game behind it is hidden. `title` and
// `detail` are already translated; `t` is a clock in seconds for the dots' animation.
void online_loading(const char* title, const char* detail, double t);
// A match between players: the time left to answer, on the online badge's side of the window (under it when
// it is shown). `hurry`: in red.
void match_clock(const char* text, bool hurry, bool left);
// The pictures per second ([video] show_fps), in the top left corner, under what this frame put there.
// `running`: a test under way, said in its place.
void fps_counter(double fps, bool page, const std::string& running = {});
// « Your session is still open »: 1 yes, 0 no when the mouse presses a button, else -1.
int online_question(const char* title, const char* detail, const char* yes, const char* no, bool on_yes);
// The same card with a list, a few lines of it around the chosen one: the line the mouse presses, else -1.
int card_list(const char* title, const char* detail, const std::vector<std::string>& lines, int chosen);

// Online session (IE1): the small « Saved » notice of the automatic save, in a top corner (`left`:
// the top left one, across from the badge), sliding in and out with `shown` (0..1). `text` is
// translated.
void online_saved(const char* text, float shown, bool left);

// --- online session (IE1): the PokeMMO-style interface ----------------------------------------
//
// Online the game never stops: no pause and no pause menu. The online menu is a window over the
// running game (its settings, the players here, the friends, Quit); the chat log fades in the
// bottom left corner; holding the players key shows who is here. All texts are already
// translated (L()) or are the players' own (UTF-8, sanitize_chat_text).

struct OnlinePlayerRow {
    std::string id;      // the character, given back when the row is chosen
    std::string name;
    std::string club;    // club tag, "" when none
    std::string detail;  // "Close by", "Further away", "Busy"... translated
    float nearness = 0;  // 1 right here, 0 far away (the bar beside the name)
};
struct OnlineFriendRow {
    std::string id;      // the character shown for that friend
    std::string name;
    bool online = false;
    std::string where;  // "Channel 1 · here", "Offline"... translated
};
// A friend request or a group invitation waiting for an answer.
struct OnlineRequestRow {
    std::string id;      // the friendship or the group
    std::string name;
    std::string detail;  // "wants to be your friend"... translated
    bool group = false;
    float left = -1;     // what is left of the time to answer, 0 to 1; < 0: no limit
};
struct OnlineChatLine {
    std::string from_id;  // the character who wrote, "" for the player and the game itself
    std::string tag;   // "[L]", "[FR]"..., "" for a line of the game itself
    std::string name;  // "" for a line of the game itself
    std::string text;
    bool own = false;
    float alpha = 1;   // fading out
};
struct OnlinePanelData {
    std::string me;            // "Mark · Channel 1 · 18 ms"
    std::string players_title; // "Players here · 3"
    std::vector<OnlinePlayerRow> players;
    std::vector<OnlineFriendRow> friends;
    std::vector<OnlineRequestRow> requests;
    std::string group_title;   // "Your group · 2 of 4"
    std::vector<OnlinePlayerRow> group;  // without the player; empty: no group
    bool can_add = false;      // the launcher answers friend requests and blocks
    std::string save_title;    // "Online save"
    std::string save_status;   // "Sent to the server 2 min ago"...
    enum class Keeper { SaveFile, Server, ServerSoon } keeper = Keeper::SaveFile;  // what holds the game once closed
    int save_tone = 0;         // 0 fine (green), 1 waiting (yellow), 2 a problem (red)
    std::string shortcuts;     // "Tab: players · T: chat · F: friends"
};
enum class OnlineTab { Players, Friends, Settings, Quit };
enum class OnlinePanelAction { None, Close, Quit, OpenPlayer, Accept, Decline, LeaveGroup };
struct OnlinePanelResult {
    OnlinePanelAction action = OnlinePanelAction::None;
    std::string id;      // OpenPlayer: the character; Accept, Decline: the request
    bool group = false;  // Accept, Decline: a group invitation
};
// One frame of the online menu, between begin_overlay_frame and end_overlay_frame. The settings
// pages are the pause menu's (Display, Sound, Controls, General), without what is off online.
OnlinePanelResult online_panel(Config& config, const std::string& path, const SettingsOptions& options,
                               const OnlinePanelData& data, OnlineTab& tab);
// While the players key is held: who is here, at the top of the screen.
void online_players_overlay(const OnlinePanelData& data);
// A player's card: what can be done with them, over the game, the menu or the chat. Escape or B:
// back to the first page, then closed.
struct OnlineCardButton {
    int action = 0;  // the host's own number, >= 0
    std::string label;
    const char* icon = nullptr;
    bool danger = false;
};
struct OnlineCard {
    std::string name, club;
    std::string where;   // "Close by", "Online · channel 1"...
    std::string text;    // a sentence above the buttons, "" for none
    // The end of a match: the two names and the goals between them ("" for none), the title in the
    // colour of the result (1 won, 0 drawn, -1 lost).
    std::string mine, theirs, score;
    int result = 0;
    std::vector<OnlineCardButton> buttons;
};
inline constexpr int kOnlineCardNone = -1, kOnlineCardClose = -2;
int online_card(const OnlineCard& card, bool opened);

// A request that has just arrived, at the top centre: who, what they ask, two buttons for the
// mouse and the key that opens the menu to answer. `hit` gets the two buttons' rectangles in the
// renderer's logical pixels (accept, decline: x, y, w, h), so a click never reaches the game.
void online_request_card(const OnlineRequestRow& row, const std::string& key_hint, float shown, float hit[8]);

// A short message at the top centre: what an action did. `tone` as the badge's.
void online_toast(const char* text, int tone, float shown);

// What the port has just done (a quick save, a screenshot...): bottom left, the corner that the menu, the dialogues
// and the small screen leave free; at the top centre on a phone, over whose bottom the buttons are.
void short_message(const char* text, float shown, bool phone);

// A player's name above their head: `x`, `head_y` and `unit` (the height of one DS pixel) in the
// renderer's logical pixels; `friendly`: a friend or someone of the group, in green.
void online_name_tag(const char* name, float x, float head_y, float unit, bool friendly);

// The chat log in the bottom left corner while the chat is closed, oldest first, each line fading.
// `unread`: how many messages meant for the player wait, `key`: the key that opens the chat; `top`:
// in the top left corner instead (a dialogue has the bottom of the picture).
// The part of the window's height the chat may take, where the game shows nothing to read or to answer.
struct OnlineChatArea {
    float from = 0, to = 1;
    bool top = false;  // at the top of it, under the badge
};
void online_chat_log(const std::vector<OnlineChatLine>& lines, int unread, const std::string& key, const OnlineChatArea& area);
struct OnlineChatTab {
    std::string name;
    int unread = 0;
};
struct OnlineChatView {
    std::vector<OnlineChatTab> tabs;
    int chosen = 0;
    std::vector<OnlineChatLine> lines;  // the chosen tab's, oldest first
    std::string to;                     // who a private message goes to, "" elsewhere
    std::string hint;                   // the grey text of an empty line
    std::string empty;                  // the sentence of a tab without a line
    bool can_write = true;              // false: only `hint` shows (nobody to write to yet)
    OnlineChatArea area;
    std::vector<std::string> quick;     // with a gamepad: ready sentences, D-pad and A
};
struct OnlineChatResult {
    enum class Kind { None, Send, Cancel, Tab, OpenPlayer } kind = Kind::None;
    int tab = 0;
    std::string text;  // Send: UTF-8, may be empty; OpenPlayer: the character
};
// One frame of the open chat at the bottom left. Enter sends, Tab / Shift+Tab / LB / RB or a click
// change the tab, a click on a name opens that player's card, Escape or B closes. `keyboard`: the
// line has the keyboard (false while a card is over it).
OnlineChatResult online_chat(const OnlineChatView& view, bool focus_now, bool keyboard);
// Forgets the line being written: it was meant for somebody else.
void online_chat_forget();
// Forgets the keys and buttons ImGui saw held (the online menu or the chat input closed: their
// releases go to the game).
void release_inputs();

// --- touch controls (phone layout) ---------------------------------------------------------

// One control of the virtual gamepad (runtime/src/touch_pad.h), in output pixels of an overlay
// frame: its centre and half sizes (the radius for the round ones).
// Hide: the button that hides them by hand; Show: the small handle left at its place then.
enum class TouchKind { Dpad, Face, Shoulder, Small, Menu, Layout, FastForward, Rewind, Turbo, Hide, Show };
struct TouchButton {
    TouchKind kind = TouchKind::Face;
    float cx = 0, cy = 0, rx = 0, ry = 0;
    const char* label = "";
    bool held = false;
    int face = 0;       // Face: 0 A, 1 B, 2 X, 3 Y (their colours)
    uint32_t ways = 0;  // Dpad: the directions held, kTouchRight | kTouchLeft | kTouchUp | kTouchDown
    const char* word = nullptr;  // what it does on this screen, in English (touch_words.h); null: nothing said
    float word_shown = 0;        // 0 to 1, while it comes or goes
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
