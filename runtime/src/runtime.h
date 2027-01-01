// Internal interfaces shared between the runtime's source files. Generated code never
// includes this header; it only sees the public ones under ntr/.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

#include <ntr/achievements.h>
#include <ntr/common.h>
#include <ntr/guest.h>
#include <ntr/mod_settings.h>
#include <ntr/registry.h>

#include "widescreen.h"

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
void memory_log_summary();  // total/suppressed unmapped accesses at exit, if capped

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
    uint32_t size = 0;              // span of the area in bytes; offsets past it wrap around
    uint64_t generation = 0;        // bumped when mappings/contents change (0 = untracked test stub)
    uint64_t granule_gen[32] = {};  // per-16 KiB slot generation (0 = fall back to area generation)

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
void vram_remap();                    // after any VRAMCNT write: rebuilds the views and the CPU-side pages
void vram_mark_dirty(VramArea area);  // bumps generation for `area` and all its granules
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
// Background layers of engine A left out of its picture, a bit each (0: none): what the port draws itself instead
// (native_match.cpp). The game's memory and its captures are as without it.
void gpu2d_hide_layers(uint8_t layers);
// The same for the words over the field's map (field_map.cpp), sprites of the second engine; and which are there.
struct MapWords {
    bool place = false, objective = false;
    float light = 1;  // of that engine's picture
};
void gpu2d_hide_map_words(bool on);
MapWords gpu2d_map_words();
size_t gpu2d_big_capacity_bytes();    // current RAM capacity of 2D enlarged frame buffers
struct WindowGlyph;
bool gpu2d_captures();  // the game keeps pictures of its screen in memory (display capture), now or a moment ago
std::vector<WindowGlyph> gpu2d_window_letters(int screen);  // text_hd_window: over the picture of a screen, 0 the top one
float gpu2d_light();                  // what the fade of engine A's picture leaves of it: 0 when all black or white
float gpu2d_fade_veil(int screen);    // how dark the window makes a screen whose fade is not in its picture, 0 to 1 (slow_fade.h)
void gpu2d_set_smooth_fades(bool on); // from the next picture on
float gpu2d_top_light();              // the same for the picture of the top screen, whichever engine makes it

// The frame on screen drawn again with other settings while the game stands still (the pause menu's
// preview, display_preview.h). gpu2d_keep_frame(true) makes the next frames keep all that takes;
// gpu2d_frame_kept() once one was drawn whole. gpu2d_show_again puts the pictures together again, with
// the 3D as gpu3d_draw_again just drew it, and hands them to `show`, which gets what host_present does.
using HostPresent = void (*)(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom,
                             int bottom_scale, int bottom_margin);
void gpu2d_keep_frame(bool on);
bool gpu2d_frame_kept();
bool gpu2d_show_again(HostPresent show);
bool gpu2d_shows_3d();         // the kept frame has 3D in it...
bool gpu2d_3d_on_top();        // ...and this is the screen it is on

void gpu3d_init();
void gpu3d_write(uint32_t addr, uint32_t value);     // geometry FIFO and command ports
void gpu3d_write_gxstat(uint32_t value);
uint32_t gpu3d_read(uint32_t addr, uint32_t stored);  // GXSTAT, RAM_COUNT, box/position tests, matrices
void gpu3d_frame_start();                            // renders what SWAP_BUFFERS submitted and shows it
void gpu3d_irq_check();                              // the GXSTAT FIFO interrupt
const uint16_t* gpu3d_line_color(uint32_t line);     // BGR555 at native resolution
const uint8_t* gpu3d_line_alpha(uint32_t line);      // 0-31, where 0 means no 3D pixel
const uint8_t* gpu3d_line_sprite(uint32_t line);     // 1 where the top native 3D pixel is a 2D-like sprite; null when unknown
// The 3D engine can render above native resolution (scale 1 = native). The hi-res rows
// below are 256 * scale pixels wide, and there are 192 * scale of them.
constexpr int kMax3dScale = 10;
void gpu3d_set_scale(int scale);
void gpu3d_set_interpolate(bool on);  // video.interpolate_3d (overridden by NTR_INTERPOLATE)
// The pictures between two 3D frames on a display faster than the game (smooth_clock.h). A 3D frame is
// reached at the last refresh before the next one, so each picture is one `step` (a display refresh, in
// DS frames) further on the way; the default, 1, is a 60 Hz display. `offset`: when the first picture of
// the DS frame about to run is shown, in DS frames from its start; `next_offset`: of the one after it.
void gpu3d_set_between_step(double step, double offset, double next_offset);
// Between two DS frames: the rows below become those of the picture `offset` into the DS frame just run.
// False when that is the game's own frame (already there, another scene, nothing to move).
bool gpu3d_show_between(double offset);
bool gpu3d_between_on();       // the pictures in between are wanted, and the 3D is above native size
void gpu3d_pause_between(uint64_t rest_ns);  // pause in-between frames for at least rest_ns
void gpu3d_forget_between_pause();           // clear overload pause and backoff (settings/display changed)
double gpu3d_between_shown();  // how far on the way the picture shown is (1: the game's own frame)
// Puts the enlarged pictures together again after gpu3d_show_between, within host_present: null for a
// screen that shows no 3D (unchanged).
void gpu_between_pictures(const uint32_t*& top, const uint32_t*& bottom);
void gpu3d_set_smooth_textures(bool on);  // video.smooth_textures (overridden by NTR_SMOOTH_TEXTURES)
int gpu3d_scale();
int gpu3d_scale_wanted();  // the one asked for, whatever fast forward draws
// The time spent drawing at the 3D resolution (the 3D, the enlarged pictures) since the last
// take, and whether the 3D was drawn: the automatic 3D resolution (res_auto.h) predicts the
// cost of other sizes from it.
void gpu_add_scaled_work(uint64_t ns, bool drew_3d);
uint64_t gpu_take_scaled_work(bool& drew_3d);
// Widescreen (video.widescreen): `margin` more native columns on each side of the 3D frame
// (kWide1610Margin: 308x192, about 16:10; kWideMargin: 340x192, about 16:9;
// kUltrawideMargin: 448x192, 21:9; widescreen.h); the hi-res rows are then
// (256 + 2 * margin) * scale pixels wide. gpu3d_margin() is the margin of the frame on
// screen (0 when not widescreen).
void gpu3d_set_widescreen(int margin);
int gpu3d_margin();
bool gpu3d_page_shown();  // a page of 2D hides the whole 4:3 part of that frame: nothing to see on its sides either
bool gpu3d_menu_shown();  // 2D drawn with the 3D engine, whose lines may go on past the edges; not an empty scene, a plain sky
bool gpu3d_sides_empty();  // that, or only 2D drawn with the 3D engine: a menu
bool gpu3d_menu_only();  // 2D drawn with the 3D engine that reaches neither side: not a match beside a touchline, nor nothing at all
bool gpu2d_page_sides();  // the touch screen's side columns hold nothing of its own: its 4:3 part is what goes on beside it
void gpu2d_edges(std::vector<uint32_t>& out, int columns);  // of each line of the touch screen, its first and its last ones, at the DS's size: its 2D alone
bool gpu2d_movie(int screen);  // that screen (0 top, 1 bottom) shows colours put in memory pixel by pixel: a movie
int gpu3d_widescreen();  // the margin asked for (video.widescreen), whatever the frame shows
int gpu3d_wide_perspective_margin();  // active widescreen margin for full-width perspective 3D, else 0
void gpu3d_note_sprite_cull(bool wide_kept);
// Host polygons drawn in the game's 3D frame (IE1 online: remote players, see
// docs/online/IE1-REMOTE-PLAYERS.md). The hook runs at every SWAP_BUFFERS, before the list is
// sorted and frozen; inside it the host reads the polygons the game sent this frame and may copy
// some of them, moved in clip space. The in-between frames move the copies like the game's.
using Gpu3dSwapHook = void (*)();
void gpu3d_set_swap_hook(Gpu3dSwapHook hook);
struct Gpu3dPolygonView {
    int count = 0;
    float x[10] = {}, y[10] = {};  // screen position in native pixels (x includes the widescreen margin)
    float w[10] = {};              // clip w (depth)
    float u[10] = {}, v[10] = {};  // texture coordinates in texels
    float rgb[3] = {};             // colour of its first corner, 0 to 31
    uint32_t attr = 0, teximage = 0, palette = 0;
    bool translucent = false;
    int margin = 0;  // widescreen margin baked into x
};
// The story's dialogue box, drawn by the host over the window (docs/features/DIALOGUE-BOX.md): each flat polygon is
// given its piece as the game sends it (gpu3d_set_pieces) and keeps it until the picture is shown; those the host draws
// itself (gpu3d_set_lift) are left out of the picture and listed instead.
struct Gpu3dPicture {
    uint64_t serial = 0;  // another one: another picture
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};
struct WindowGlyph;
struct Gpu3dLifted {
    uint8_t piece = 0;                             // as gpu3d_set_pieces named it
    std::shared_ptr<const Gpu3dPicture> texels;    // the game's own picture, as it was when the frame was drawn
    float x0 = 0, x1 = 0, y0 = 0, y1 = 0;  // in native pixels of the 4:3 part
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;  // texels; u0 > u1 in a mirrored one
    float depth = 0;                       // further away when larger
    uint8_t rgb[3] = {}, alpha = 0;        // the colour that tints it, 0 to 31
    std::shared_ptr<const Gpu3dPicture> replaced;  // a mod's picture for it
};
// Which piece of the interface a polygon is, asked as the game sends it, when its memory is that of the picture it draws:
// the answer goes with the polygon until it is shown. 0: none. Null: not asked.
using Gpu3dPieces = uint8_t (*)(uint32_t teximage);
void gpu3d_set_pieces(Gpu3dPieces pieces);
// Whether we draw that piece: the game's is then left out of every picture of its 3D. Null: none of them.
using Gpu3dLift = bool (*)(uint8_t piece);
void gpu3d_set_lift(Gpu3dLift lift);
const std::vector<WindowGlyph>& gpu3d_window_letters();  // of the 3D frame drawn last (text_hd_window)
const std::vector<Gpu3dLifted>& gpu3d_lifted();  // of the 3D frame on screen, the game's or one in between
// How many polygons of the 3D frame on screen the game's picture shows itself, of those whose texture's place
// (TEXIMAGE_PARAM's low half) `ours` knows; -1 when they were not kept: at native size (tests).
int gpu3d_left_to_the_game(bool (*ours)(uint16_t place));
void gpu3d_read_texture(uint32_t teximage, uint32_t palette, std::vector<uint8_t>& rgba, int& w, int& h);
size_t gpu3d_pending_polygons();
bool gpu3d_pending_polygon(size_t index, Gpu3dPolygonView& out);
// Emits a copy of polygon `index` with clip_delta (20.12 clip space) added to every vertex, the
// texture coordinates replaced by u/v when uv_count is the polygon's vertex count, and, when
// host_tex is non-zero, the texture taken from that host texture (with `teximage` for its size
// and format). Clipped and culled like a polygon of the game. False when nothing was added.
bool gpu3d_clone_pending_polygon(size_t index, const int32_t clip_delta[4], const float* u, const float* v,
                                 int uv_count, uint16_t host_tex, uint32_t teximage,
                                 int alpha = 31);
// Adds a triangle of the host's own, in clip space (20.12), with a host texture (gpu3d_host_texture_add, for `teximage`);
// clipped and culled like the game's, over its limit of polygons. False when nothing was added.
struct Gpu3dHostCorner {
    int32_t clip[4] = {};
    float rgb[3] = {};   // 0 to 31
    float u = 0, v = 0;  // in texels
};
bool gpu3d_add_host_triangle(const Gpu3dHostCorner corners[3], uint32_t attr, uint32_t teximage, uint16_t host_tex);
void gpu3d_begin_host_object();  // the next ones are another object, for the pictures in between
// Draws polygon `index` itself (not a copy) with a host texture and these texture coordinates
// (uv_count must be its vertex count): the local player's online avatar. False when refused.
bool gpu3d_retexture_pending_polygon(size_t index, const float* u, const float* v, int uv_count, uint16_t host_tex);
// Copies a texture as VRAM holds it now into a host texture and returns its slot (1..), the same
// slot for the same picture (hash_out: its content hash); 0 when it cannot be kept.
uint16_t gpu3d_host_texture_capture(uint32_t teximage, uint32_t palette, uint64_t* hash_out);
// Adds a picture made by the host (`rgba5`: width x height texels of `teximage`'s size, 4 bytes
// each: r, g, b, a in 0..31) as a host texture under `key`, and returns its slot (1..); the same
// slot for the same key (rgba5 may then be null: a lookup). 0 when the size does not match, the
// table is full, or (lookup) the key is unknown.
uint16_t gpu3d_host_texture_add(uint32_t teximage, const uint8_t* rgba5, size_t texels, uint64_t key);
// Whether the last rendered 3D frame has something nearer than clip_near at native pixel (x, y)
// (x counts the widescreen margin): 1 hidden, 0 not hidden, -1 unknown.
int gpu3d_depth_hidden(float x, float y, const int32_t clip_near[4]);  // NTR_LOG_3D stats for Sprite3D_IsOnScreen widening
const uint16_t* gpu3d_hi_row_color(uint32_t row);
const uint8_t* gpu3d_hi_row_alpha(uint32_t row);
// 1 where the top polygon is drawn like a 2D sprite (sharp pixel art); null when unknown.
const uint8_t* gpu3d_hi_row_sprite(uint32_t row);
// 24-bit depth buffer row of the last rendered 3D frame (for unit verification).
const uint32_t* gpu3d_depth_row(uint32_t row);
// Thread override for scanline-band 3D rasterization (0 = auto / NTR_3D_THREADS, 1 = single-thread).
void gpu3d_set_threads(int threads);
int gpu3d_active_threads();
uint64_t gpu3d_pictures_kept();  // how many 3D pictures were the same as the one before, and not drawn again
// Decoded 3D texture cache invalidation, bounds, and diagnostics (R-31, R-32).
struct Gpu3dTexCacheStats {
    uint64_t hits = 0;
    uint64_t misses = 0;
    uint64_t evictions = 0;
    size_t entries = 0;
    size_t bytes = 0;
    size_t max_bytes = 0;
};
void gpu3d_invalidate_textures();
Gpu3dTexCacheStats gpu3d_tex_cache_stats();
void gpu3d_tex_cache_set_limit(size_t max_bytes, size_t max_entries);  // 0 restores defaults
bool gpu3d_draw_again();  // the frame on screen, at the resolution and with the renderer asked for now
size_t gpu3d_buffer_capacity_bytes();  // current RAM capacity of 3D render/depth/tween buffers
// In-between 3D frame interpolation diagnostics (R-27).
struct Gpu3dTweenStats {
    uint64_t made = 0;
    uint64_t rendered = 0;
    uint64_t skipped = 0;
    uint64_t paused = 0;
    size_t log_words = 0;
    size_t frame_bytes = 0;
    bool shown = false;
};
Gpu3dTweenStats gpu3d_tween_stats();

// Photo mode and goal replays (photo_camera.h). Armed, the geometry engine also keeps each
// frame's polygons as they came (before culling and clipping) with their projection; the latest
// frozen frame is drawn again through the free camera by gpu3d_photo_render, at `scale` (1-16),
// into `out` (ARGB8888, width x height), without touching the game's own frames.
struct PhotoView;
void gpu3d_photo_arm(bool on);  // off frees the kept frames
bool gpu3d_photo_armed();
uint64_t gpu3d_photo_generation();  // +1 at each frame kept
size_t gpu3d_photo_polygons();      // in the latest kept frame
bool gpu3d_photo_render(const PhotoView& view, int scale, std::vector<uint32_t>& out, int& width, int& height);

// =====================================================================================
// Host front end (SDL3, host.cpp)
// =====================================================================================

// The two physical screens, top and bottom, in ARGB8888 (alpha is the 3D post-process mask:
// 0xFF for 3D scene pixels, 0x00 for 2D layers and 3D sprites). Each is (256 + 2 * margin) * scale
// by 192 * scale pixels: the screen showing 3D comes at the 3D resolution, the other at
// native size; margin is gpu3d_margin() for a widescreen 3D picture, else 0.
void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,
                  int bottom_margin);
#ifdef __ANDROID__
std::string android_files_dir();     // the app's folder for the player's files, with a trailing '/'
std::string android_package_path();  // the installed APK
#endif
std::string android_intent_extra(const char* name);  // Android: getIntent().getStringExtra(name); "" elsewhere
void android_set_module_mode(bool enabled);
bool android_is_module_mode();
bool host_fast_forward();  // true while fast forward is on (the window then skips frames)
bool host_fast_forward_shows();  // in fast forward: a 3D picture of this frame may be the one the window shows next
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
uint32_t host_boot_reset_parameter();  // the first start's reset parameter when none was given (online: 0x15)
void wide_touch_reset(); // clears transient widescreen touch / bag drag state on savestate load
void field_zoom_set(int percent);  // video.camera_zoom, 60 to 120 (100: the game's own view), from the next frame of the field
double field_zoom_shown();         // the zoom the field has now, 1 at the game's own view
void field_zoom_saving(bool begin); // around a savestate's capture: it holds the game's own camera, not the zoom's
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
// Native sound (roadmap 4.9, step 4): the game's sequenced music tracks and its sound effects
// are played by the engine's own sequencer (native_sound.cpp) instead of the DS channels, which
// stay programmed but muted; voices and streams stay on the channels. `reverb`: a light room
// reverb on the music. [audio] native_sound and native_reverb; off by default.
void sound_set_native(bool on, bool reverb);
// How loud the music and the effects are beside each other, 0 to 100 (100: as the game plays them). The voices and the
// weather go with the effects; the videos' sound, music and voices in one, with the music. [audio] music_volume, effects_volume.
void sound_set_levels(int music, int effects);
// IE2's voices, recorded at half the mixer's rate, brought to it with a band-limited filter instead of the game's own
// averages of two samples. NTR_NATIVE_VOICES=1; off by default. On from the next stream that starts, off at once.
void sound_set_native_voices(bool on);
// The game opened the stream <name>.SAD (FS_OpenFileEx, hle.cpp); `loops` is its loop flag.
// For its volume, and for the music mods, which may replace it (music/<name>.wav).
void sound_stream_opened(const std::string& name, bool loops);
void sound_vblank();   // passes this frame's samples to the host
// The weather's own sound, over the game's (weather_sound.h): how much rain and storm there is, 0 to 1, how much
// wind, 1 with a quiet snow and 1.5 in a blizzard, and a
// thunder `delay` seconds from now, `closeness` 1 overhead, 0 far away.
void sound_weather(float rain, float storm, float wind);
void sound_thunder(float delay, float closeness);

// A music track brought by a mod (mod_music.cpp): music/<name>.wav, played by the sound
// driver in place of the game's track <name> (docs/modding/MODS.md, "Music").
struct MusicTrack {
    std::vector<int16_t> frames;  // interleaved stereo at kSoundHz
    size_t loop_start = 0, loop_end = 0;  // in frames: from the WAV's "smpl" loop, else the whole file
};
// Reads a PCM (8, 16, 24 or 32 bits) or 32-bit float WAV, mono or stereo, at any rate.
bool music_decode_wav(const std::vector<uint8_t>& wav, MusicTrack& track, std::string& error);
// Decodes music/<name>.wav on a single joinable background worker; music_loader_shutdown joins it.
using MusicTrackFuture = std::shared_future<std::shared_ptr<const MusicTrack>>;
MusicTrackFuture music_load_track_async(const std::string& name);
void music_loader_shutdown();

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
bool rom_overridden();  // something replaces the cartridge's data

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
// The main program with its data as a mod leaves it (arm9.bin.bps, mod_program.h), for boot() to
// put in RAM in place of the cartridge's; null when no mod in use changes it.
const std::vector<uint8_t>* mods_main_program();
// Applies the player's mod options ([mod_settings] in the .ini): once the mods are loaded,
// then after every change made in the pause menu (an HD text font switch is immediate).
void mods_apply_settings(const Config& config);
// The names of the enabled mods left out of this online session (fair play), in load order.
const std::vector<std::string>& mods_left_out_online();
// The names of the enabled mods the game could not take (damaged, missing, made for another version), in load order.
const std::vector<std::string>& mods_refused();
std::vector<ModSettings> mods_settings();  // active mods, in load order, those without options too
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
void mods_shutdown();
bool host_online_session();  // an online session is on (fair play: no native mods)
bool mods_saved_texts_should_start(bool overrides_text);
bool mods_saved_texts_started();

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

enum class TextFont : uint8_t { Other, Font8, Rubi8, Font12, Font12T, Picture };  // Picture: half of a technique's name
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
    uint32_t shape;          // hash of the bitmap when it was drawn (its memory may hold something else later)
    const void* strokes;     // the letter as smooth strokes (text_hd.cpp), null without
};
// A letter that is left out of the game's picture and drawn over the window, at its resolution (window_text.h).
struct WindowGlyph {
    static constexpr int kCell = 16;
    float x = 0, y = 0;  // the corner of its cell, in DS pixels of the 4:3 part of the screen
    float zoom = 1;      // DS pixels in one of its bitmap
    char32_t c = 0;
    uint8_t left = 0, right = 0, top = 0, bottom = 0;  // its ink in the cell, ends included; right < left: none
    uint8_t columns = 0;                               // of the cell, up to the next letter
    uint8_t cap = 0, base = 0;                         // of its font: a capital's height, the row under it
    const struct TracedLetter* traced = nullptr;  // the game's letter as lines; null: written in our font
    bool bold = false;
    bool edged = false;
    uint32_t rgb = 0, edge = 0;
    float alpha = 1;
    uint16_t hidden[kCell] = {};  // a bit for each pixel of the cell that something covers, by row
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
// The letters that have a character go over the window; the pictures then have only what is under them.
void text_hd_window(bool on);
bool text_hd_window();
void text_hd_window_font(bool sharp);  // that text in our own font instead of the game's, drawn as lines
bool text_hd_traces();                 // that text is in the game's font drawn as lines, so its pictures' words are too
const struct TracedLetter* text_game_letter(char32_t c, bool always = false);  // of the game's large font; null: not known, or our font is asked for and not `always`
const struct TracedLetter* text_mod_letter(char32_t c);   // one a mod drew over the game's, our font asked for or not (game_letters_redrawn)
bool text_window_glyph(const TextGlyph& g, WindowGlyph& out);  // all but its place and colours; false: it stays in the picture
bool text_window_ink(const TextGlyph& g, int column, int row);
// A word as wide as the game's (`width`, for its ink) with capitals `cap` tall, in pixels: how much of each pixel its
// letters cover and, with `reach`, how much they cover once grown by it. Where its ink starts and its baseline.
struct WordPicture {
    int w = 0, h = 0;
    float x = 0, y = 0;
    std::vector<uint8_t> fill, edge;
};
WordPicture text_word_picture(const std::u32string& word, bool bold, float cap, float width, float reach);
bool text_hd_debug();  // NTR_HD_TEXT_DEBUG: tagged pixels highlighted at native size
// Value of the HD letter at (fx, fy) in [0, 1) within the pixel tagged `tag` (0 none, 1 fill,
// 2/3 outline), or -1 when the mod fonts have no HD letter for it (the game's letter is used).
int text_hd_value(uint32_t tag, float fx, float fy);
bool text_hd_followed(uint32_t tag);  // drawn again, in the picture or over the window
// Loads a TrueType font to replace one of the game's fonts (FONT8, RUBI8, FONT12, FONT12T);
// `codepoints` maps each glyph index of the game font to a character (0 = none). Returns a
// handle for text_hd_use, or -1 if it fails to load. NTR_HD_TEXT=0 disables HD text entirely.
int text_hd_load(const std::string& font, std::vector<uint8_t> ttf, std::vector<uint32_t> codepoints);
// Selects the HD font used for one of the game's fonts from now on (-1 = none: the game's own letters).
void text_hd_use(const std::string& font, int handle);
// The letters of the game's own fonts with smooth strokes, where no mod gives a font ([video] text_font).
void text_hd_own_strokes(bool on);
// Technique names (roadmap 1.7.c-22). The name shown big in a technique's 3D cut-in is no
// letter of a font but a picture, one per technique (data_iz/pic3d/script/<language>/mbv_c.pkb,
// entry mbv_c<n> for technique n of command.dat). text_hd_names_load reads them all once
// mods are applied, with each technique's name (command.STR); the 3D engine then recognises
// such a picture in VRAM by its bytes and draws the name again with the HD font of FONT12.
constexpr int kNamePictureHalf = 56;  // dots across each of the two glyphs of a name's small picture
void text_hd_names_load();  // at startup, after mods_apply (reads the cartridge)
// The menus and a match's buttons show them small, from data_iz/pic2d/cmd*/<language>/mbd_c.pkb: 112 x 16 dots each, one
// read of the cartridge a picture. text_hd_names_read tags their dots as those of letters, and the 2D engine draws
// the name again as it does an HD letter.
void text_hd_names_read(uint32_t rom, uint32_t dst, uint32_t size);  // the game has read `size` bytes at `rom` into `dst`
// Names drawn with the port's own font when the mods in use bring none for FONT12 ([video] interface = native).
void text_hd_names_own(bool on);
// The font of the names at a 3D resolution of `scale`, nonzero while they are drawn again: changes with the HD font of
// FONT12. Our own font is only for a scale of 2 and more: at 1 the game's picture stays.
uint32_t text_hd_names_font(int scale);
// Whether a name picture has that many bytes of texels (a cheap test before text_hd_name_key).
bool text_hd_name_size(size_t size);
// The name shown by a 4 bpp texture (its bytes as in VRAM), or 0 when it is not a name picture.
uint64_t text_hd_name_key(const uint8_t* bytes, size_t size);
// The name `key` drawn again with `font` (a nonzero handle from text_hd_names_font) in a picture
// 2^shift times larger than the game's (w x h texels, RGBA with 5 bits per channel, 4 bytes each):
// the same colors, outline and place. False when the HD font lacks one of its letters.
bool text_hd_name_picture(uint64_t key, uint32_t font, const uint8_t* texels, int w, int h, int shift,
                          std::vector<uint8_t>& out);
// LZ10 (LZ77 type 0x10) data of `size` bytes at `offset` in `in`, decompressed into `out` (mods.cpp).
bool lz10_decompress(const std::vector<uint8_t>& in, size_t offset, size_t size, std::vector<uint8_t>& out);

// =====================================================================================
// Match difficulty (match_ai.cpp, docs/modding/MATCH-AI.md)
// =====================================================================================

int match_difficulty_from_text(const std::string& text);  // "normal" 0, "hard" 1, "expert" 2, "legend" 3
const char* match_difficulty_name(int level);
void match_ai_set_level(int level);  // 0 normal (the original game), 1 hard, 2 expert, 3 legend
int match_ai_level();
int match_ai_side_level(bool rivals);  // the level that plays a team (ours: NTR_MATCH_OURS, for measurements)
// A rival's stat: base * percent / 100, at least what brings his team's mean to `share` % of ours; at most 255.
uint8_t match_rival_stat(uint8_t base, int percent, int share, int ours, int theirs);
// The rivals' decisions in hard and expert (match_ai_hooks.cpp hooks the game's routines).
float match_shot_range(int level);   // pixels from our goal a rival may shoot from (0: normal)
// 1: shoot from there (dx, dy from the middle of our goal line), 0: rather not, -1: the game decides
int match_shot_verdict(int level, float dx, float dy);
float match_pass_score(float forward, float open);  // pass receivers, best first
int match_pass_bonus(int level, float forward, float open);  // points added to the game's PassScore
int match_pass_receiver_bonus(uint32_t holder, uint32_t receiver);  // the same for two roster entries
int match_shot_decision(uint32_t entry);  // match_shot_verdict for a rival holder (roster entry), -1 otherwise
// A player of the match on the field, for the statistics (speedrun_game.cpp).
struct MatchOnField {
    int index = 0;  // his slot (IE1 Japan: his entry in the roster)
    int rank = 0;   // his entry in the roster: he keeps it, a substitution changes the slots
    bool rival = false, keeper = false, holder = false;
    float x = 0, y = 0;  // pixels
    int tp = 0;          // TP now
};
int match_on_field(MatchOnField* out, int room);  // how many were written; 0 without the addresses
bool match_open_play();                           // the ball is in play: no set piece, duel menu or cut-in
bool match_duel_asked();                          // our player chooses his command in a duel
bool match_in_own_area(uint32_t entry);  // near the goal his team defends, where a foul is a penalty
// The order to try a team's 11 players as pass receivers (the most open teammate ahead first);
// false: leave the game's order (normal, not a rival holder, no match)
bool match_pass_order(uint32_t holder, const uint32_t members[11], uint8_t order[11]);
bool match_ai_decisions();     // hard or expert, decisions not turned off (NTR_MATCH_DECISIONS=0)
bool match_ai_decision_log();  // NTR_MATCH_LOG=1
void match_ai_install_hooks();  // once, before the native mods (mods_apply)
// The commands of a duel (match_ai_hooks.cpp asks the game for the powers, these choose).
struct MatchPower {
    float low = 0;    // with the worst dice
    float range = 0;  // what the dice add at most
};
// What a shot gains or loses with the distance to the goal, in hundredths of its power (docs/modding/MATCH-AI.md).
// `range`: the game's own answer for this player; `far`: a technique made for long shots.
int match_shot_bonus(int distance, int range, bool far);
float match_power_beats(const MatchPower& a, const MatchPower& b);  // the chance (0-1) that a beats b
struct DuelChoice {
    float win = 0;           // the chance to win the duel with it
    float risk = 0;          // the chance (0-1) that winning is worth nothing: a foul, a ball let go
    float cost = 0;          // the part (0-1) of the player's TP it takes; 0: a basic command
    bool technique = false;
};
// The command a rival takes in hard or expert, `picked` (an index) being the game's own choice.
// `decisive`: a shot or a save, worth more TP; `own_area`: a foul is a penalty, its risk counts more.
// `price`: of TP (legend: match_brain_price).
int match_choose_command(int level, const DuelChoice* commands, int count, int picked, bool decisive,
                         bool own_area, float price = 1);
bool match_ai_duels();  // hard or expert, the commands not turned off (NTR_MATCH_DUELS=0)
void match_stats_after_reset(uint32_t stats);  // after MatchStats_Reset: the rivals' base stats scaled
bool match_ai_duels_supported();     // and those of the duels' commands (not IE1 Japan)
bool match_ai_supported();           // this game has the addresses (NTR_MATCH_ROSTER in game_<game>.h)
void match_ai_frame();               // every frame: the rivals' orders in open play

// =====================================================================================
// Achievements (achievements_game.cpp)
// =====================================================================================

void achievements_init(const std::string& save_path);  // loads the save's achievements and checks them once
void achievements_game_saved();  // a backup memory write; checked once the writes settle
void achievements_save_complete();  // a native save commit: the save is whole, checked now
void achievements_frame();       // every frame, with or without a window
void achievements_flush();       // flushes pending save checks and queued Recomp Achievements events
void achievements_shutdown();    // at exit: flushes and closes the Recomp Achievements channel
void achievements_casual(const char* reason);        // marks unlocks Casual for this session (save_state, debug)
void achievements_presence(const std::string& text);  // rich presence line for RecompLauncher profiles
bool achievements_quiet_toasts();                    // true when RecompLauncher draws its own unlock toast
const Achievements& achievements();
// The next newly unlocked achievement to announce since the previous call; nullptr if none.
const Achievement* achievements_take_unlocked();

// =====================================================================================
// Speedrun timer and match statistics (speedrun_game.cpp, docs/features/SPEEDRUN-STATS.md)
// =====================================================================================

class SpeedrunTimer;
namespace ui {
struct MatchStatsView;
}
// Once per game frame (not while the pause menu is open): [ui] speedrun_timer and match_stats,
// and the DS buttons held (KEYINPUT bits, 1 = held) for the new-run combo L + R + Select.
void speedrun_frame(bool timer_on, bool stats_on, uint16_t ds_buttons);
void speedrun_assist(const char* reason);           // rewind, fast_forward, save_state, debug (NTR_POKE)
void speedrun_save_changed(const SaveSummary& save);  // at boot and after every save: chapter splits
// The game resets the console (a lost story match goes back to the title): a match still going is over, its score logged.
void speedrun_console_reset();
void speedrun_restart();                             // the pause menu's « New run »
void speedrun_shutdown();                            // at exit: the run is finished and written
const SpeedrunTimer& speedrun_timer();
const std::string& speedrun_file();                  // the splits file, "" before the timer was on
// The match in progress or the last one, false before any; and true once after a match ended
// with [ui] match_stats on (the card to show).
bool match_stats_view(ui::MatchStatsView& view);
bool match_stats_take_card();
// The vibration of this frame of the match (rumble.h), nothing outside one.
struct RumblePulse;
RumblePulse match_rumble();
void match_stats_told();  // the page at the end of the match showed them: no card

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
void discord_refresh();                           // re-send activity (e.g. after a language change)
void discord_shutdown();                          // at exit: signals and joins the IPC thread
// The goals of the match in progress (the game's team, then the rival); false outside a match or in
// a game without them. `real`: the counts the game decides the result with, which change as the shot
// leaves. `shown`: the score it writes, 4 to 11 seconds later, with the ball in the net. Whatever the
// player sees goes by `shown`: anything earlier tells them the end of the shot (goal replays).
bool match_goals_now(int (&real)[2], int (&shown)[2]);

// =====================================================================================
// Logging
// =====================================================================================

// Terminal plus log file (diag.cpp); log_detail writes to the file only.
void log_detail(const char* fmt, ...) NTR_PRINTF_FORMAT;
void log_disable_file();  // terminal only (<stem> --check-mods is not a play session)

// Bounds repetitive runtime notices: returns true for the first `limit` hits, emits one
// suppression line on hit `limit + 1`, and stays quiet afterwards while keeping counts.
struct LogCap {
    uint64_t limit = 32;
    uint64_t total = 0;
    uint64_t suppressed = 0;

    bool allow(const char* prefix, const char* what) {
        ++total;
        if (total <= limit) return true;
        ++suppressed;
        if (suppressed == 1) {
            NTR_LOG("%s %s log limit (%llu) reached; further notices suppressed\n",
                    prefix, what, (unsigned long long)limit);
        }
        return false;
    }
};

// =====================================================================================
// Diagnostics (diag.cpp)
// =====================================================================================

void diag_init(bool windowed);  // crash handlers, plus the stall watchdog when windowed
// What a crash report names the code with: the game's recompiled routines, and where the stack
// holding an address ends (0: unknown stack, not read).
struct CodeMap {
    const ModuleEntry* modules = nullptr;
    size_t count = 0;
    uintptr_t (*stack_top)(uintptr_t sp) = nullptr;
};
void diag_describe_code(const CodeMap& code);
#ifdef _WIN32
void diag_fatal_exception(void* exception, void* context);  // EXCEPTION_RECORD*, CONTEXT*: reports, ends the process
#endif
void diag_shutdown();           // stops and joins the watchdog thread
void diag_install_termination_handlers();  // async-signal-safe SIGINT/SIGTERM flag handlers
void diag_request_termination(int sig);    // async-signal-safe: records a termination signal
bool diag_termination_requested();         // true once SIGINT or SIGTERM was received
int diag_termination_signal();             // last termination signal number (0 if none)
void diag_clear_termination();             // clears the termination flag (for tests)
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
void replay_record(uint64_t frame, uint16_t keys, bool touch, int x, int y, int area);  // area: clicked on a page, or -1
void replay_zoom(uint64_t frame, int percent);  // video.camera_zoom, written when it changes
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
    // `light`: a rewind state, kept in memory only. It may leave out what the engine can draw
    // again after loading it (the enlarged 3D frame), so it is never written to a file.
    StateIo(std::vector<uint8_t>& data, bool loading, bool light = false)
        : data_(data), loading_(loading), light_(light) {}
    bool loading() const { return loading_; }
    bool light() const { return light_; }
    bool ok() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    void fail(const std::string& why) {
        if (error_.empty()) error_ = why;
    }

    void bytes(void* p, size_t n) {
        if (!ok() || n == 0) return;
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
        if (marks_ != nullptr && !loading_) marks_->push_back({load32le(tag), data_.size()});
        bytes(got, 4);
        if (loading_ && ok() && std::memcmp(got, tag, 4) != 0) fail(std::string("section ") + tag + " not found");
    }
    // Where each section starts in the buffer (saving only): the tag as a little-endian word and
    // its offset. For the roundtrip check, which names the sections that differ.
    using Marks = std::vector<std::pair<uint32_t, size_t>>;
    void record_sections(Marks* marks) { marks_ = marks; }

private:
    std::vector<uint8_t>& data_;
    bool loading_;
    bool light_;
    size_t pos_ = 0;
    std::string error_;
    Marks* marks_ = nullptr;
    static uint32_t load32le(const char* t) {
        return uint32_t(uint8_t(t[0])) | uint32_t(uint8_t(t[1])) << 8 | uint32_t(uint8_t(t[2])) << 16 |
               uint32_t(uint8_t(t[3])) << 24;
    }
};

void memory_state(StateIo& io);
void cpu_state(StateIo& io);
void timing_state(StateIo& io);
void irq_state(StateIo& io);
void thread_state(StateIo& io);
void task_state(StateIo& io);
// Called by the Task_RunAll hook once all tasks had their turn, between two frames of the
// game's main loop, with the guest registers of that call (a place the host can call game
// functions from: IE1's automatic online save). nullptr: nothing.
using TaskFrameHook = void (*)(Cpu& c);
void set_task_frame_hook(TaskFrameHook hook);
void io_state(StateIo& io);
void pxi_state(StateIo& io);
void wm_state(StateIo& io);
void gpu2d_state(StateIo& io);
void gpu3d_state(StateIo& io);
void sound_state(StateIo& io);
void card_state(StateIo& io);
void card_frame();  // every frame: the save file follows the game's writes (on another thread)
void card_flush();  // at exit: the save file written and done
const std::vector<uint8_t>& card_save_data();  // backup memory as the game last wrote it
// Times the save file has been written in full since the start (online save signal, host.cpp),
// and its path ("" without NTR_SAVE).
uint64_t card_save_writes();
// Complete saves written to the save file this session: one per native save commit (the game's
// own save routine, save_store.h) where it is hooked, else one per write of the file. What the
// online save signal follows.
uint64_t card_saves_complete();
uint64_t card_saves_failed();  // writes of the save file the disk refused
// The last save is not in the file: the disk refused it. It is tried again every few seconds.
bool card_save_unwritten();
bool card_save_guest_refused();  // refused before disk by the station guest safety check (retrying will not help)
void card_retry_save();  // tries it again now if five seconds have passed: card_frame, and the pause menu
std::string card_save_path();
// Online with the server holding the game (online_session.cpp): the game's saves stay in memory,
// counted as before, and no file is written; and the image the server gave.
void card_keep_in_memory(bool on);
void card_set_image(std::vector<uint8_t> image);
bool card_save_pending();  // the game is writing its save
bool card_save_lost();  // there was a save file at the start, and nothing in it or beside it could be read

// The game's state by name (runtime/game/state.h), null for a game without a table (YEEJ) or when
// the table does not match the code in memory (said once in the log). Game thread only.
namespace game {
class State;
struct Shown;
}
game::State* game_state();
// The dialogue, the menu or the scene on the lower screen, also on a cartridge without a table (NTR_SHOWN_WINDOW).
bool game_shown(game::Shown& shown);
// At each save of the game: the parts of the save the layout says are copied from one place in
// memory are compared with that place, and a difference is said in the log (once).
void game_layer_check_save(const std::vector<uint8_t>& save);
void rtc_state(StateIo& io);

// Runs the game on the `game` fiber while this (main) fiber performs the savestate work the
// game's fibers hand over to it. Never returns.
[[noreturn]] void savestate_run(Fiber* game);
// Called from poll(): if a save or load is pending, switches to the main fiber.
void savestate_poll();
extern bool g_savestate_pending;

// Requests from the host (shortcut keys, pause menu), carried out at the next poll.
constexpr int kStateSlots = 6;
// A savestate's picture (the screen being played, <state>.png) and place (<state>.txt, the Discord
// presence's location), written next to it when it is saved. "" when there is none.
std::string savestate_thumbnail(int slot);
std::string savestate_place(int slot);
// Writes the screen being played, from the last frame, as a PNG (savestate pictures).
void host_write_main_screen(const std::string& path, int width, int height);
// The current location as the Discord presence shows it ("" when unknown).
std::string discord_place();
// What the game shows, from the overlay loaded (discord.cpp): 0 unknown, 1 the story, 2 a match,
// 3 the title screen, 4 a video. The speedrun timer and the match statistics follow it.
int presence_screen();
// The name of a team of the match in progress (0 the player's, 1 the rival), UTF-8; "" when
// unknown ("???", a rival the story has not named yet) or for a game without NTR_MATCH_TEAMS.
std::string presence_team_name(int team);
void savestate_request_save(int slot);  // slot 1..kStateSlots
void savestate_request_load(int slot);
// The game as it was once started, kept in memory for the online start (online_start.cpp).
enum class FreshState { None, Kept, Unavailable };
FreshState fresh_state();
void fresh_state_request_keep();
void fresh_state_request_load();  // only when Kept
// The session's exact moment (online_session.cpp): `kept` gets the whole game, between two of its
// steps; loading runs `done` when the game is that one again (true) or could not be. False: another
// request is waiting.
bool moment_request_keep(std::function<void(std::vector<uint8_t>&&)> kept);
bool moment_request_load(std::vector<uint8_t> moment, std::function<void(bool)> done);
uint64_t savestate_build_id();    // the same only for the same build with the same mods
void rtc_start_now();             // the emulated clock tells the host's time from here (arm7_rtc.cpp)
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
// Goal replays (host.cpp): each rewind state carries the host's game frame it was taken at (its
// tag). A replay rebuilds copies of the states from `start_tag` on (the rewind states are left as
// they are), keeps the current state, then loads the first; a sync loads the kept copy tagged
// `tag` again; the end loads back the state the replay started from. Logged with "[replay]".
void rewind_tag_next(uint64_t tag);  // the tag of the next capture
std::vector<uint64_t> rewind_tags();  // oldest first
uint64_t rewind_newest_tag();
bool goal_replay_request_begin(uint64_t start_tag, int checkpoint_every);
bool goal_replay_request_sync(uint64_t tag);
void goal_replay_request_end();
bool goal_replay_running();

}  // namespace ntr
