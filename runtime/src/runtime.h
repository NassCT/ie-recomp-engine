// Internal interfaces shared between the runtime's source files. Generated code never
// includes this header; it only sees the public ones under ntr/.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

#include <ntr/achievements.h>
#include <ntr/common.h>
#include <ntr/guest.h>
#include <ntr/mod_settings.h>

namespace ntr {

// =====================================================================================
// Memory
// =====================================================================================

constexpr uint32_t kMainRamSize = 4u << 20;
constexpr uint32_t kItcmSize = 32u << 10;
constexpr uint32_t kDtcmSize = 16u << 10;
constexpr uint32_t kDtcmBase = 0x027E0000;
constexpr uint32_t kIoSize = 0x2000;

// Backing storage of every guest memory region the ARM9 side can see.
struct Memory {
    std::vector<uint8_t> main_ram = std::vector<uint8_t>(kMainRamSize);
    std::vector<uint8_t> itcm = std::vector<uint8_t>(kItcmSize);
    std::vector<uint8_t> dtcm = std::vector<uint8_t>(kDtcmSize);
    std::vector<uint8_t> shared_wram = std::vector<uint8_t>(32u << 10);
    std::vector<uint8_t> palette = std::vector<uint8_t>(2u << 10);
    std::vector<uint8_t> vram = std::vector<uint8_t>(0x00A4000);  // banks A-I, as laid out in LCDC mode
    std::vector<uint8_t> oam = std::vector<uint8_t>(2u << 10);
    std::vector<uint8_t> io = std::vector<uint8_t>(kIoSize);
};

Memory& memory();
void memory_init();

// Bulk copies between host buffers and guest addresses (used by the HLE routines).
void guest_copy_in(uint32_t dst, const void* src, uint32_t size);
void guest_copy_out(void* dst, uint32_t src, uint32_t size);

// =====================================================================================
// Memory-mapped I/O
// =====================================================================================

uint32_t io_read32(uint32_t addr);
void io_write32(uint32_t addr, uint32_t value, uint32_t mask);

// =====================================================================================
// VRAM banks
// =====================================================================================
// Memory::vram stores banks A to I one after another, in LCDC order. A VramView is one
// of the address ranges the 2D and 3D engines fetch from, cut into 16 KiB granules;
// a granule that no bank is mapped to is null.

enum class VramArea { ABg, BBg, AObj, BObj, Texture, TexPalette, ABgExtPal, BBgExtPal, AObjExtPal, BObjExtPal, Count };

struct VramView {
    uint8_t* granule[32] = {};
    uint32_t size = 0;  // span of the area in bytes; offsets past it wrap around

    uint8_t* ptr(uint32_t off) const {
        if (off >= size) off %= size;  // kept out of the common path: this runs for every texel
        uint8_t* g = granule[off >> 14];
        return g ? g + (off & 0x3FFF) : nullptr;
    }
    uint8_t read8(uint32_t off) const {
        const uint8_t* p = ptr(off);
        return p ? *p : 0;
    }
    uint16_t read16(uint32_t off) const {
        const uint8_t* p = ptr(off & ~1u);
        return p ? uint16_t(p[0] | p[1] << 8) : 0;
    }
};

const VramView& vram_view(VramArea area);
void vram_remap();  // after any VRAMCNT write: rebuilds the views and the CPU-side pages
uint8_t* vram_lcdc_bank(int bank);  // banks 0-3 (A-D) for display mode 2; null unless the bank is in LCDC mode

// =====================================================================================
// Video
// =====================================================================================

constexpr int kScreenWidth = 256;
constexpr int kScreenHeight = 192;

void gpu_init();
void gpu_render_line(uint32_t line);  // the LCD is about to draw this visible line
void gpu_vblank();                    // VBlank begins: the frame is presented
void gpu_io_written(uint32_t addr);   // a write to an affine reference point reloads its latch

void gpu3d_init();
void gpu3d_write(uint32_t addr, uint32_t value);     // geometry FIFO and command ports
void gpu3d_write_gxstat(uint32_t value);
uint32_t gpu3d_read(uint32_t addr, uint32_t stored);  // GXSTAT, RAM_COUNT, box/position tests, matrices
void gpu3d_frame_start();                            // renders what SWAP_BUFFERS submitted and shows it
void gpu3d_irq_check();                              // the GXSTAT FIFO interrupt
const uint16_t* gpu3d_line_color(uint32_t line);     // BGR555 at native resolution
const uint8_t* gpu3d_line_alpha(uint32_t line);      // 0-31, where 0 means no 3D pixel
// The 3D engine can render above native resolution (scale 1 = native). The hi-res rows
// below are 256 * scale pixels wide, and there are 192 * scale of them.
constexpr int kMax3dScale = 10;
void gpu3d_set_scale(int scale);
void gpu3d_set_interpolate(bool on);  // video.interpolate_3d (overridden by NTR_INTERPOLATE)
void gpu3d_set_smooth_textures(bool on);  // video.smooth_textures (overridden by NTR_SMOOTH_TEXTURES)
int gpu3d_scale();
// The time spent drawing at the 3D resolution (the 3D, the enlarged pictures) since the last
// take, and whether the 3D was drawn: the automatic 3D resolution (res_auto.h) predicts the
// cost of other sizes from it.
void gpu_add_scaled_work(uint64_t ns, bool drew_3d);
uint64_t gpu_take_scaled_work(bool& drew_3d);
// Widescreen (video.widescreen): `margin` more native columns on each side of the 3D frame
// (kWideMargin: 340x192, about 16:9; kUltrawideMargin: 448x192, 21:9); the hi-res rows are
// then (256 + 2 * margin) * scale pixels wide. gpu3d_margin() is the margin of the frame on
// screen (0 when not widescreen).
constexpr int kWideMargin = 42, kUltrawideMargin = 96;
void gpu3d_set_widescreen(int margin);
int gpu3d_margin();
int gpu3d_widescreen();  // the margin asked for (video.widescreen), whatever the frame shows
const uint16_t* gpu3d_hi_row_color(uint32_t row);
const uint8_t* gpu3d_hi_row_alpha(uint32_t row);
// 1 where the top polygon is drawn like a 2D sprite (sharp pixel art); null when unknown.
const uint8_t* gpu3d_hi_row_sprite(uint32_t row);

// =====================================================================================
// Host front end (SDL3, host.cpp)
// =====================================================================================

// The two physical screens, top and bottom, in XRGB8888. Each is (256 + 2 * margin) * scale
// by 192 * scale pixels: the screen showing 3D comes at the 3D resolution, the other at
// native size; margin is gpu3d_margin() for a widescreen 3D picture, else 0.
void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                  int bottom_margin);
#ifdef __ANDROID__
std::string android_files_dir();     // the app's folder for the player's files, with a trailing '/'
std::string android_package_path();  // the installed APK
#endif
bool host_fast_forward();  // true while fast forward is on (the window then skips frames)
// True for a frame the window will not show (catching up, frame_pacer.h): the 3D renders at
// native size and the enlarged pictures are not built, so the game keeps its speed.
bool host_light_frame();
// The work of the frames the window shows, as a share of a frame's time (averaged over about 16
// frames; frame_pacer.h); 0 when unknown (headless, fast forward, before the first frames).
double host_frame_load();
const Config& host_config();  // the .ini file over the defaults (defaults only when headless)
// Lets `edit` change the settings and saves them to the .ini file when it returns true.
void host_config_edit(bool (*edit)(Config& config));
uint16_t host_keyinput();  // REG_KEYINPUT value, active low
uint16_t host_extkeys();   // ARM7 EXTKEYIN value (X, Y, pen, hinge), active low
bool host_touch(int& x, int& y);  // bottom-screen pixel (0-255, 0-191); true while the pen is down
// The same point without the 4:3 clamp on x: below 0 or past 255 when the stylus is in the
// widescreen columns of the bottom screen (host.cpp, touch_reach); for the game hooks of
// wide_touch.cpp, which give it to the code that can take it.
bool host_touch_wide(int& x, int& y);
int host_touch_reach();  // how far past 0-255 that x goes: the bottom screen's widescreen columns
void host_audio_push(const int16_t* frames, size_t count);  // interleaved stereo at kSoundHz

// =====================================================================================
// Sound (arm7_sound.cpp)
// =====================================================================================

// The DS mixer makes one sample every 1024 bus cycles: 33513982 / 1024 = 32728.498 Hz (the
// "32768 Hz" of the documentation is a round figure). A channel whose timer is 0x200, as IE2's
// streams use, gives exactly one of its samples per mixed sample.
constexpr uint32_t kBusCyclesPerSample = 1024;
constexpr double kSoundHz = 33513982.0 / kBusCyclesPerSample;
constexpr int kSoundRate = 32728;  // kSoundHz rounded down, where a whole number is needed (WAV)
void sound_advance();  // mixes up to the current emulated time and fires the SND alarms due
// How a channel goes from one of its samples to the next. The DS holds each sample (Off: the
// faithful sound); Linear and Cubic smooth the steps, which softens the hiss of low-rate
// samples played higher (an improvement the DS does not have). [audio] interpolation.
enum SoundInterpolation { kInterpolationOff = 0, kInterpolationLinear = 1, kInterpolationCubic = 2 };
void sound_set_interpolation(SoundInterpolation mode);
// The game opened the stream <name>.SAD (FS_OpenFileEx, hle.cpp); `loops` is its loop flag.
// For the music mods, which may replace it (music/<name>.wav).
void sound_stream_opened(const std::string& name, bool loops);
void sound_vblank();   // passes this frame's samples to the host

// A music track brought by a mod (mod_music.cpp): music/<name>.wav, played by the sound
// driver in place of the game's track <name> (docs/modding/MODS.md, "Music").
struct MusicTrack {
    std::vector<int16_t> frames;  // interleaved stereo at kSoundHz
    size_t loop_start = 0, loop_end = 0;  // in frames: from the WAV's "smpl" loop, else the whole file
};
// Reads a PCM (8, 16, 24 or 32 bits) or 32-bit float WAV, mono or stereo, at any rate.
bool music_decode_wav(const std::vector<uint8_t>& wav, MusicTrack& track, std::string& error);

// =====================================================================================
// Time and interrupts
// =====================================================================================

uint64_t now_cycles();
void advance_time(uint64_t cycles);
uint64_t cycles_to_next_line();
uint32_t current_vcount();
bool in_hblank();
void raise_irq(uint32_t bits);
uint16_t timer_read_counter(int i);
void timer_write(int i, uint16_t reload, uint16_t ctrl);
bool irq_pending(const Cpu& c);       // an IRQ would be taken now (IME, IE & IF, CPSR.I)
void check_interrupts(Cpu& c);        // enters the IRQ handler when one is pending
void wait_for_interrupt(Cpu& c);      // halts until IE & IF != 0, then services the IRQ
void irq_leave_for_switch();
void irq_resume_after_switch();

// =====================================================================================
// CPU and dispatch
// =====================================================================================

Cpu& cpu();
void cpu_reset(uint32_t mode);
void call_address(Cpu& c, uint32_t target);  // looks the target up and calls it (call_indirect)
void overlay_set_active(uint32_t overlay_id, bool active);  // tracked per 4 KiB page; the latest load wins
bool overlay_active_at(uint32_t overlay_id, uint32_t addr);
int overlay_at(uint32_t addr);  // overlay most recently loaded over addr's page, -1 if none
// Executes the ARM code at `entry` in the interpreter (interp.cpp) until it returns to c.r[14].
void interpret_arm(Cpu& c, uint32_t entry);

// =====================================================================================
// Cartridge image (rom.cpp)
// =====================================================================================

// Reads by ROM offset; bytes beyond the image read as 0xFF.
void rom_read(uint32_t offset, void* dst, uint32_t size);
uint32_t rom_read32(uint32_t offset);
// The image as loaded, before any mod is applied.
class RomImage;
const RomImage& rom_image();
// Serves reads of [offset, offset + size) from `data`, which the caller keeps alive.
// Overridden ranges must not overlap.
void rom_override(uint32_t offset, const uint8_t* data, uint32_t size);
// Same, but the bytes are produced on the first read that needs them (e.g. a file inside a
// zipped mod).
void rom_override_lazy(uint32_t offset, uint32_t size, std::function<const uint8_t*()> load);

// =====================================================================================
// Mods (mods.cpp)
// =====================================================================================

// mods_apply (ntr/runtime.h) layers the enabled mods ([mods] enabled in the settings, or
// NTR_MODS) over the cartridge image. Problems are logged; a mod with any error is skipped
// entirely.
// A hash of the game files and overlays the active mods replace and of their contents, part
// of the savestate identity; 0 when no mod changes the game's files. The same files give the
// same value, whatever the order of the list or the dates of the files. Worked out in the
// background: the first call may wait for it.
uint64_t mods_fingerprint();
// The active mods that change the game's files ("name v1.0"), in load order.
const std::vector<std::string>& mods_changing_files();
// Applies the player's mod options ([mod_settings] in the .ini): once the mods are loaded,
// then after every change made in the pause menu (an HD text font switch is immediate).
void mods_apply_settings(const Config& config);
std::vector<ModSettings> mods_settings();  // active mods that expose options, in load order
// HD texture packs (roadmap 3.6): active mods may ship hd/textures/<name>.png, where <name>
// is the identifier NTR_TEXTURE_DUMP gives the game's texture (gpu3d.cpp). False when no
// mod provides any.
bool mods_have_hd_textures();
bool mods_hd_texture_exists(const std::string& name);  // read-only once mods are loaded: safe from any thread
bool mods_hd_texture(const std::string& name, std::vector<uint8_t>& png);  // safe from any thread
// Music tracks (docs/modding/MODS.md, "Music"): active mods may ship music/<name>.wav, where
// <name> is the game's track (the name of its wave bank, "M207" for M207.SWD), in lower case
// here. The last mod in load order providing a name wins. False when no mod provides any.
bool mods_have_music();
bool mods_music_exists(const std::string& name);  // read-only once mods are loaded: safe from any thread
bool mods_music(const std::string& name, std::vector<uint8_t>& wav);  // safe from any thread
// A top-screen string stored in the save (place name, label, objective) that is about to be
// drawn from `text`. If it was written by the scripts of a different version (the base
// game's, or a mod's in mods/, enabled or not), it is replaced, at `text` and at `copy` (the
// same field in the save's second copy), by the string the current scripts use. `size` is
// the field's size.
void saved_text_fix(uint32_t text, uint32_t copy, uint32_t size);

void trace_install();
void trace_frame(uint64_t frame);  // NTR_PROFILE window accounting
void trace_dump_ring();           // most recent guest functions entered (NTR_TRACE)
uint32_t trace_last();             // last guest function entered (0 when NTR_TRACE is off)

// =====================================================================================
// HD text (text_hd.cpp)
// =====================================================================================
// Bytes into which the game drew letters carry tags, and copies carry the tags along. A tag
// is id << 16 | row << 8 | column of the pixel inside the letter (0 = untagged; columns stay
// below 64, which leaves the two bits above free for the 2D engine).

enum class TextFont : uint8_t { Other, Font8, Rubi8, Font12, Font12T };
struct TextGlyph {  // a letter as the game drew it
    TextFont font;
    uint8_t cell_w, cell_h;  // font cell size (bitmap rows are cell_w bits long)
    uint8_t columns;         // columns drawn per row (CWDH advance minus left)
    uint8_t bpp;             // bitmap depth: 1, or 2 for FONT12T (fill, then two outline colors)
    uint8_t colors[4];       // color index written into the buffer for each bitmap value (1-3)
    bool depth8;             // drawn into an 8 bpp buffer
    uint16_t index;          // glyph index within the font
    uint32_t bitmap;         // guest address of the glyph bitmap
    uint32_t cglp;           // guest address of the font's glyph section
};
int64_t text_space_of(const uint8_t* host);  // index of the byte in main RAM, then VRAM; -1 elsewhere
uint32_t text_tag(const uint8_t* host, int nibble);  // nibble 1 = the high nibble of a 4 bpp byte
const TextGlyph* text_glyph(uint32_t tag);
int text_glyph_value(const TextGlyph& g, uint32_t tag);  // bitmap value at that pixel (0 = no ink)
void text_tags_copy(uint32_t dst, uint32_t src, uint32_t size);  // guest addresses
void text_tags_clear(uint32_t dst, uint32_t size);
// Whether any game font has an HD font now: without one no tag can change a pixel, and the
// renderers skip looking them up (most players: the mod's default is the game's own letters).
bool text_hd_drawing();
bool text_hd_debug();  // NTR_HD_TEXT_DEBUG: tagged pixels highlighted at native size
// Value of the HD letter at (fx, fy) in [0, 1) within the pixel tagged `tag` (0 none, 1 fill,
// 2/3 outline), or -1 when the mod fonts have no HD letter for it (the game's letter is used).
int text_hd_value(uint32_t tag, float fx, float fy);
// Loads a TrueType font to replace one of the game's fonts (FONT8, RUBI8, FONT12, FONT12T);
// `codepoints` maps each glyph index of the game font to a character (0 = none). Returns a
// handle for text_hd_use, or -1 if it fails to load. NTR_HD_TEXT=0 disables HD text entirely.
int text_hd_load(const std::string& font, std::vector<uint8_t> ttf, std::vector<uint32_t> codepoints);
// Selects the HD font used for one of the game's fonts from now on (-1 = none: the game's own letters).
void text_hd_use(const std::string& font, int handle);
// Technique names (roadmap 1.7.c-22). The name shown big in a technique's 3D cut-in is no
// letter of a font but a picture, one per technique (data_iz/pic3d/script/<language>/mbv_c.pkb,
// entry mbv_c<n> for technique n of command.dat). text_hd_names_load reads them all once
// mods are applied, with each technique's name (command.STR); the 3D engine then recognises
// such a picture in VRAM by its bytes and draws the name again with the HD font of FONT12.
void text_hd_names_load();  // at startup, after mods_apply (reads the cartridge)
// Nonzero while an HD font is in use for FONT12 and names were found: changes with the font.
uint32_t text_hd_names_font();
// Whether a name picture has that many bytes of texels (a cheap test before text_hd_name_key).
bool text_hd_name_size(size_t size);
// The name shown by a 4 bpp texture (its bytes as in VRAM), or 0 when it is not a name picture.
uint64_t text_hd_name_key(const uint8_t* bytes, size_t size);
// The name `key` drawn again in a picture 2^shift times larger than the game's (w x h texels,
// RGBA with 5 bits per channel, 4 bytes each): the same colors, outline and place. False when
// the HD font lacks one of its letters (the game's picture is kept then).
bool text_hd_name_picture(uint64_t key, const uint8_t* texels, int w, int h, int shift, std::vector<uint8_t>& out);
// LZ10 (LZ77 type 0x10) data of `size` bytes at `offset` in `in`, decompressed into `out` (mods.cpp).
bool lz10_decompress(const std::vector<uint8_t>& in, size_t offset, size_t size, std::vector<uint8_t>& out);

// =====================================================================================
// Achievements (achievements_game.cpp)
// =====================================================================================

void achievements_init(const std::string& save_path);  // loads the save's achievements and checks them once
void achievements_game_saved();  // a backup memory write; checked once the writes settle
void achievements_frame();       // every frame, with or without a window
void achievements_flush();       // at exit: a save still pending a check is checked now
const Achievements& achievements();
// The next newly unlocked achievement to announce since the previous call; nullptr if none.
const Achievement* achievements_take_unlocked();

// =====================================================================================
// Discord Rich Presence (discord.cpp)
// =====================================================================================

// Only for player sessions, always on (no setting since 2026-12-10: [ui] discord_presence of
// older files is not read); it does nothing while the Discord app is not running. Permanently
// off in builds without an application id (unless NTR_DISCORD_APP_ID provides one).
void discord_init();
void discord_save_changed(const SaveSummary& save);  // at boot and after every save
void discord_overlay_loaded();                    // the player's activity may have changed
void discord_frame(uint64_t frame);               // every frame: the location may have changed
void discord_paused(bool paused);                 // pause and pause menu; calls nest

// =====================================================================================
// Logging
// =====================================================================================

// Terminal plus log file (diag.cpp); log_detail writes to the file only.
void log_detail(const char* fmt, ...) NTR_PRINTF_FORMAT;
void log_disable_file();  // terminal only (<stem> --check-mods is not a play session)

// =====================================================================================
// Diagnostics (diag.cpp)
// =====================================================================================

void diag_init(bool windowed);  // crash handlers, plus the stall watchdog when windowed
void diag_frame(uint64_t frame);  // every presented frame
void debug_dump(const char* reason);  // display/IRQ registers, overlays and threads, to the log
std::string overlay_active_list();
std::string screen_now();  // named screens of the active overlays, for the session record
// Play sessions (logs/history.txt and the log's [session] lines). The host tracks player
// sessions (windowed and not scripted); the start line is written on the first frame.
void session_track();
void session_info(const std::string& key, const std::string& value);  // added to the start line
void session_event(const char* fmt, ...) NTR_PRINTF_FORMAT;            // one [session] line
void session_game_saved();                                             // a backup memory write
void session_savestate(bool saved, int slot);
void session_slow_second();                     // a second containing frames over 16.7 ms
void session_end(const char* reason);           // the closing line; written once
// Session recordings (logs/replays/<session>.txt + .sav).
void replay_enable();  // called by the host before boot; otherwise the others do nothing
void replay_start(const std::string& rtc_start);
void replay_initial_save(const std::vector<uint8_t>& data, bool existed);
void replay_record(uint64_t frame, uint16_t keys, bool touch, int x, int y);
void replay_finish(uint64_t frame);
void log_close();  // before a restarted game takes over the log files
const std::string& rtc_start_text();  // "YYYY-MM-DD HH:MM:SS" the RTC started at (arm7_rtc.cpp)
void rtc_request_start(const std::string& text);  // before boot: start the RTC at that time

// =====================================================================================
// Savestates (savestate.cpp)
// =====================================================================================

struct Fiber;

// A single walk over the emulator state that either appends it to a buffer or reads it back
// in place. Each stateful module has a <module>_state(StateIo&) that visits its fields in a
// fixed order; the same function serves both directions. A failed read leaves the state
// partially overwritten, so the caller restores a copy taken beforehand.
class StateIo {
public:
    StateIo(std::vector<uint8_t>& data, bool loading) : data_(data), loading_(loading) {}
    bool loading() const { return loading_; }
    bool ok() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    void fail(const std::string& why) {
        if (error_.empty()) error_ = why;
    }

    void bytes(void* p, size_t n) {
        if (!ok()) return;
        if (!loading_) {
            const uint8_t* b = static_cast<const uint8_t*>(p);
            data_.insert(data_.end(), b, b + n);
        } else if (n > data_.size() - pos_) {
            fail("truncated");
        } else {
            std::memcpy(p, data_.data() + pos_, n);
            pos_ += n;
        }
    }
    template <class T>
    void value(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes(&v, sizeof v);
    }
    template <class T>
    void vector(std::vector<T>& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        uint64_t n = v.size();
        value(n);
        if (loading_) {
            if (!ok() || n > (data_.size() - pos_) / sizeof(T)) return fail("truncated");
            v.resize(size_t(n));
        }
        bytes(v.data(), size_t(n) * sizeof(T));
    }
    template <class T>
    void deque(std::deque<T>& d) {
        std::vector<T> v(d.begin(), d.end());
        vector(v);
        if (loading_) d.assign(v.begin(), v.end());
    }
    // A four-character marker written between modules; a mismatch on load names the module
    // that went out of step.
    void section(const char (&tag)[5]) {
        char got[4];
        std::memcpy(got, tag, 4);
        bytes(got, 4);
        if (loading_ && ok() && std::memcmp(got, tag, 4) != 0) fail(std::string("section ") + tag + " not found");
    }

private:
    std::vector<uint8_t>& data_;
    bool loading_;
    size_t pos_ = 0;
    std::string error_;
};

void memory_state(StateIo& io);
void cpu_state(StateIo& io);
void timing_state(StateIo& io);
void irq_state(StateIo& io);
void thread_state(StateIo& io);
void task_state(StateIo& io);
void io_state(StateIo& io);
void pxi_state(StateIo& io);
void gpu2d_state(StateIo& io);
void gpu3d_state(StateIo& io);
void sound_state(StateIo& io);
void card_state(StateIo& io);
void card_frame();  // every frame: the save file follows the game's writes (on another thread)
void card_flush();  // at exit: the save file written and done
const std::vector<uint8_t>& card_save_data();  // backup memory as the game last wrote it
void rtc_state(StateIo& io);

// Runs the game on the `game` fiber while this (main) fiber performs the savestate work the
// game's fibers hand over to it. Never returns.
[[noreturn]] void savestate_run(Fiber* game);
// Called from poll(): if a save or load is pending, switches to the main fiber.
void savestate_poll();
extern bool g_savestate_pending;

// Requests from the host (shortcut keys, pause menu), carried out at the next poll.
constexpr int kStateSlots = 6;
// A savestate's picture (the top screen, <state>.png) and place (<state>.txt, the Discord
// presence's location), written next to it when it is saved. "" when there is none.
std::string savestate_thumbnail(int slot);
std::string savestate_place(int slot);
// Writes the top screen of the last frame as a PNG (savestate pictures).
void host_write_top_screen(const std::string& path, int width, int height);
// The current location as the Discord presence shows it ("" when unknown).
std::string discord_place();
void savestate_request_save(int slot);  // slot 1..kStateSlots
void savestate_request_load(int slot);
// Deletes a slot's state with its picture and place (the pause menu). False when a file
// could not be removed.
bool savestate_delete(int slot);
// A slot's contents for the menu: "" when empty, otherwise the date and time of the save
// (or the reason it cannot be loaded).
std::string savestate_describe(int slot);
// Set when a save or load completes, for the host's on-screen message; the host clears it.
extern std::string g_savestate_message;
extern bool g_savestate_loaded;  // a load replaced the state: the host resets pacing and audio

// Rewind: in-memory states, one every `interval` frames, reaching back `seconds`.
void rewind_configure(bool enabled, int seconds, int interval);
bool rewind_enabled();
void rewind_request_capture();  // ignored while another request is pending
bool rewind_request_step();     // steps back one state; false at the oldest (which is reloaded)
void rewind_clear();
void rewind_log();              // number of states and memory used, to the log

}  // namespace ntr
