// The game's letters drawn over the window, at its own resolution and in a real font, instead of being part of the
// picture ([video] text_font, docs/graphics/REDRAWN-2D.md): the renderers leave them out and say where each
// one is (WindowGlyph, runtime.h), and what covers it.
#pragma once

#include <SDL3/SDL.h>

#include "runtime.h"

namespace ntr {
struct TracedLetter;
}

namespace ntr::window_text {

void take(int screen, const std::vector<WindowGlyph>& letters);  // of the picture shown from now on
bool any();
// Over a copy of the screen: `r` has the picture and its `margin` widescreen columns on each side, and
// a unit of the renderer's is `dense` pixels.
void draw(SDL_Renderer* renderer, int screen, const SDL_FRect& r, int margin, float dense);
// One letter of the game's font as a white picture for a DS pixel `unit` large: its bitmap's corner is x, y in it.
struct Letter {
    SDL_Texture* picture = nullptr;
    float x = 0, y = 0, w = 0, h = 0;
};
Letter letter(SDL_Renderer* renderer, const TracedLetter& of, float unit, float bold);
void forget();  // the textures, with their renderer

}  // namespace ntr::window_text
