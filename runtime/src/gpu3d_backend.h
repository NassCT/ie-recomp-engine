// What the 3D engine (gpu3d.cpp) and the 2D engines (gpu2d.cpp) hand to the native 3D renderer
// (gpu3d_native.cpp, docs/graphics/NATIVE-3D.md), which draws on the graphics card. The two
// engines only know this interface, so they still build without SDL's GPU API (unit tests).
//
// The geometry engine, its test results and everything the game can read stay on the processor;
// the graphics card only gets finished triangles. A 3D frame is described at the start of the
// frame that shows it, textures included (decoded from VRAM at that moment, as the DS samples
// them), so nothing the game does to VRAM later can reach it. The big picture never comes back:
// the 2D layers go up instead and are put together with the 3D there.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ntr {

// A decoded texture used by a frame: `texels` are r, g, b, a bytes of 5 bits each. `serial` names
// the picture for good (a texture decoded again gets another one), so it is uploaded once.
struct Gpu3dTexture {
    uint64_t serial = 0;
    const uint8_t* texels = nullptr;  // only valid during Gpu3dBackend::scene
    const uint32_t* words = nullptr;  // instead of `texels`: ready to send, HD letters included
    size_t count = 0;
};
// The word of a texel with a piece of an HD letter: this | where its block is (raster.comp.hlsl).
constexpr uint32_t kGpu3dLetterBlock = 1u << 31;

// One 3D frame, ready to draw.
struct Gpu3dScene {
    static constexpr uint32_t kTriWords = 48;   // a triangle in `words` (raster.comp.hlsl reads it)
    static constexpr uint32_t kTriTexture = 43;  // the word of its texture's place

    int width = 0, height = 0;  // render size: (256 + 2 * margin) x 192 times `scale`
    int scale = 1;              // render scale: out_scale * samples
    int out_scale = 1;          // of the picture shown
    int samples = 1;            // supersampling, samples per side of an output pixel
    int margin = 0;
    uint32_t disp3d = 0, alpha_ref = 0;
    uint32_t clear_depth = 0, clear_flags = 0, clear_color = 0, clear_alpha = 0;
    bool smooth = false;  // bilinear textures
    uint32_t toon[32] = {}, edge[8] = {}, fog_table[32] = {};
    uint32_t fog_color = 0, fog_alpha = 0, fog_offset = 0, fog_shift = 0;

    // Tile heads (first entry of the list, count), tile lists (triangle numbers in drawing
    // order), triangles. A tile is 8x8 native pixels.
    std::vector<uint32_t> words;
    uint32_t tiles_x = 0, lists_at = 0, tris_at = 0;  // in words
    uint32_t tris = 0;
    std::vector<Gpu3dTexture> textures;
    std::vector<uint32_t> tri_texture;  // per triangle: index in `textures`, or ~0u

    // Soft shadows on the triangles before `opaque` (corners.comp.hlsl, scene_light.h); 0: none.
    struct Corners {
        uint32_t opaque = 0;
        uint32_t cell = 1, cells_x = 0, cells_y = 0;  // the pixels in the side of a cell, the cells
        bool w_depth = false;
        float across[4] = {}, up[4] = {}, away[4] = {}, base[4] = {}, distance[4] = {}, view[4] = {};  // its uniforms
    } corners;

    // The hour and the weather over the triangles before `scene` (sky.comp.hlsl, sky.h); 0: none.
    struct Sky {
        uint32_t scene = 0;
        uint32_t cells_x = 0, cells_y = 0, flags = 0;
        uint32_t flakes = 0, landing = 0, falling = 0;  // how many fall: the flakes first, the drops, those that land
        uint32_t depths[4] = {};
        uint32_t marks = 0;               // how many the techniques left on the pitch (ground_marks.h)
        static constexpr int kParams = 80 + 4 * 10 + 12 * 8;
        float params[kParams] = {};  // the rest of its uniforms
        const float* pattern = nullptr;  // 256 x 256, always the same
        std::vector<uint32_t> tracks;    // 1024 x 1024 bytes; empty: no snow
        std::vector<float> mist;         // on the ground, 128 x 128 (ground_mist.h); empty: none
        std::vector<float> field;        // what falls on the match seen from above, 8 each
    } sky;

    // A finished picture instead of triangles (a frame loaded from a savestate):
    // colour | alpha << 15 | sprite << 20 per pixel.
    std::vector<uint32_t> pixels;
};

// The 2D side of one screen's enlarged picture (compose.comp.hlsl): per line 8 words, then 258
// pixels of 2 words per line (the last two: the widescreen columns), then the HD letters.
struct Gpu3dLayers {
    static constexpr int kLineWords = 8, kLinePixels = 258;
    int scale = 1, margin = 0;
    bool with_3d = false;
    std::vector<uint32_t> words;
    uint32_t pixels_at = 0, letters_at = 0, letter_words = 0;  // in words
    // The outlines drawn again (gpu2d.cpp, pack_cut_pixels): a pixel with kCutPixel has its place there in bits 12-30.
    static constexpr uint32_t kCutPixel = 0x80000000u, kMaxCutWords = 1u << 19;
    uint32_t cuts_at = 0, covers_at = 0;
    // What of `words` is new since the backend last sent them, for the layers changed where they are (layers_there):
    // else all of it.
    struct Range {
        uint32_t at, count;
    };
    bool whole = true;
    std::vector<Range> changed;
};

class Gpu3dBackend {
public:
    virtual ~Gpu3dBackend() = default;
    // The 3D frame of a slot: 0 the game's, 1 the in-between one (interpolate_3d). False when it
    // cannot be drawn (the processor renderer then takes over for good).
    virtual bool scene(int slot, Gpu3dScene&& s) = 0;
    // The 2D layers of screen `engine` (0: A, 1: B) over the 3D frame of `slot`, for this frame.
    virtual bool layers(int engine, int slot, Gpu3dLayers&& l) = 0;
    // The layers it was given last for that screen, to be changed there instead of made again (NTR_NATIVE_2D), then
    // shown by layers_again. Null: give them all.
    virtual Gpu3dLayers* layers_there(int) { return nullptr; }
    virtual bool layers_again(int, int) { return false; }
    // What host_present gets instead of pixels for that screen; host.cpp asks for the picture.
    virtual const uint32_t* token(int engine) const = 0;
    // Draws a frame at once and brings its pixels back (photo mode, checks): width * height words
    // like Gpu3dScene::pixels.
    virtual bool draw_back(Gpu3dScene&& s, std::vector<uint32_t>& pixels) = 0;
    // It has the hour and the weather. Else the processor draws the 3D while they are on.
    virtual bool draws_sky() { return false; }
    // Draws a frame and waits for it: nanoseconds on the graphics card, 0 on a failure.
    virtual uint64_t draw_timed(Gpu3dScene&&) { return 0; }
};

// gpu3d.cpp. Null: the processor renderer. `samples`: supersampling (1, 2, 3 or 4 per side).
// Returns to the processor renderer when a frame cannot be drawn.
void gpu3d_set_backend(Gpu3dBackend* backend);
Gpu3dBackend* gpu3d_backend();
void gpu3d_drop_backend();  // the program ends: without drawing the frame on screen again
int gpu3d_shown_slot();             // the slot of the frame on screen
uint64_t gpu3d_native_renders();    // frames the processor still drew, at native size, because it needed them
void gpu3d_set_supersampling(int samples);
int gpu3d_supersampling();
int gpu3d_supersampling_drawn();  // at this size: less when the frame would be too large
// Draws a made-up frame with both renderers and returns the share of pixels that differ (1 when
// the backend fails): whether this driver can be trusted. Called before the game starts.
// `seed` 0: that frame; others vary the registers, depth mode, filter, size and polygons (tests).
double gpu3d_check_backend(Gpu3dBackend& backend, uint32_t seed = 0);
// The 3D frame on screen drawn again and again by one of the two renderers at a size, for the 3D
// test of the pause menu: milliseconds per frame (the card's: preparing the frame on the
// processor, then drawing it), and the pixels in a million that are not the processor's.
struct Gpu3dMeasure {
    double processor_ms = 0, card_ms = 0;
    double differ_ppm = 0;
    int runs = 0;
};
// `with_sky`: with the hour and the weather when they are on; else without, which the two renderers can be compared on.
// `backend` null: the processor renderer. False when there is no 3D frame or the card fails.
bool gpu3d_measure(Gpu3dBackend* backend, int scale, int samples, Gpu3dMeasure& out, int most_runs = 60, bool with_sky = false);
size_t gpu3d_shown_polygons();
// The backend failed after the frame started: the frame on screen is drawn by the processor.
void gpu3d_backend_failed();

// NTR_GPU_COMPARE: while set, one 3D frame of the backend in g_gpu3d_compare_every is also drawn by the processor, and this
// gets the processor's picture of a screen (ARGB8888) to compare with the graphics card's.
using Gpu3dCompare = void (*)(int engine, const std::vector<uint32_t>& picture);
extern Gpu3dCompare g_gpu3d_compare;
extern int g_gpu3d_compare_every;
bool gpu3d_compare_due();  // for the 3D frame on screen

}  // namespace ntr
