// The game's letters drawn over the window, at its own resolution and in a real font, instead of being part of the
// picture ([video] interface = original_hd, docs/graphics/REDRAWN-2D.md): the renderers leave them out and say where each
// one is (WindowGlyph, runtime.h), and what covers it.
#pragma once

#include <SDL3/SDL.h>

#include "runtime.h"

namespace ntr::window_text {

void take(int screen, const std::vector<WindowGlyph>& letters);  // of the picture shown from now on
bool any();
// Over a copy of the screen: `r` has the picture and its `margin` widescreen columns on each side, and
// a unit of the renderer's is `dense` pixels.
void draw(SDL_Renderer* renderer, int screen, const SDL_FRect& r, int margin, float dense);
void forget();  // the textures, with their renderer

}  // namespace ntr::window_text
