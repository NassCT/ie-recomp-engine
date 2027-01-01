// The window's side of the native 3D renderer (gpu3d_native.h): [video] renderer = gpu, its
// start-up checks and its way back to the processor renderer, and its pictures as textures of
// the window. docs/graphics/NATIVE-3D.md.
#pragma once

#include <cstdint>
#include <string>

struct SDL_Renderer;
struct SDL_Texture;

namespace ntr::native3d {

// Follows the settings: `renderer` is [video] renderer (NTR_RENDERER overrides it), `samples`
// [video] supersampling (NTR_SUPERSAMPLING). `window` is null when headless: the renderer then
// opens a device of its own, only when NTR_RENDERER asks for it (tests).
void configure(SDL_Renderer* window, const std::string& renderer, const std::string& samples);
// The small file that counts the starts with the graphics card that ended within seconds: after two
// the processor draws, until the player chooses the graphics card again. Before configure.
void keep_starts(const std::string& path);
// Called for each frame shown. When the graphics card is too slow, supersampling goes down first,
// then the processor renderer takes over if it is faster; at once when the card stopped working.
void tick();
bool active();
// Why the graphics card is not used although it was asked for; empty when it is, or was not.
const char* refusal();
uint64_t frame_ns();  // what a frame costs the graphics card; 0: unknown or not in use
void measure_next();  // frame_ns() will be the next frame's with new 3D

// The 3D test of the pause menu (NTR_3D_TEST=<frame> in the tests): draws the 3D on screen with
// both renderers at every size, compares the pictures and writes the times to `path` and to the
// log. Then the game goes on for ten seconds with every picture drawn by both. False when there
// is no 3D on screen or the file cannot be written; without a graphics card, only the
// processor's times.
bool test(const std::string& path, const std::string& title);
bool test_running();
// Once per frame of the game: true when a test has ended, with its result as a message (test_3d_message.h).
bool test_tick(std::string& text);

// host_present gets a token instead of pixels for a picture that is on the graphics card.
bool on_card(const uint32_t* pixels);
// The pixels (ARGB8888) behind a pointer handed to host_present: itself, or the picture brought
// back from the graphics card (slow: screenshots, accessibility filters). Null on a failure.
const uint32_t* pixels(const uint32_t* pixels);
// The picture as a texture of the window's renderer; it stays this module's. Null on a failure.
SDL_Texture* texture(const uint32_t* token, int& width, int& height);
void release();  // frees everything that is not in use any more (nothing while active)
void stop();     // before the window's renderer goes

}  // namespace ntr::native3d
