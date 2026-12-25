// The DS's flat pictures redrawn at a higher resolution (docs/graphics/REDRAWN-2D.md).
//
// The game's menus, frames, icons and letters are drawn at 256x192 from the player's own cartridge. Enlarged as
// they are, every pixel becomes a square. Here each layer of the picture (a background, the sprites) is looked at
// on its own, before the layers are put together: where a step of a slanted or curved outline is found, the step
// is replaced by the line it stands for, whose exact cover of each enlarged pixel is worked out for any size. The
// straight lines, the flat colours and the square corners of the frames stay as they are. No picture is stored or
// shipped: the outlines are found in what the game draws, each time it draws it.
//
// How a step is found: the rule of the "xBR" family of enlargers (Hyllian): the colours along both diagonals of the
// 2x2 pixels at a corner, with their neighbours, tell which way the outline goes; two more comparisons
// tell whether it is a 45 degree line, a flatter one or a steeper one. Working on the layers instead of
// the finished picture, a sprite's outline is found in the sprite, whatever lies behind it.
#pragma once

#include <cstdint>
#include <vector>

namespace ntr::art2d {

constexpr int kWidth = 256, kHeight = 192;
constexpr uint16_t kDrawn = 0x8000;  // a drawn pixel: BGR555 with this bit; 0: nothing there

// The four corners of a pixel, 4 bits each: the line that cuts the corner (Cut) and, in bit 3, whose colour comes in
// (0: the pixel beside, left or right; 1: the one above or below). 0: a whole square.
using Corners = uint16_t;
enum Corner { kBottomRight = 0, kBottomLeft = 1, kTopRight = 2, kTopLeft = 3 };
enum Cut : uint32_t { kWhole = 0, kSlant = 1, kFlat = 2, kSteep = 3, kBoth = 4 };

inline uint32_t cut_of(Corners c, int corner) { return c >> (4 * corner) & 7u; }
inline bool from_row(Corners c, int corner) { return c >> (4 * corner + 3) & 1u; }  // colour from above or below
inline int side_x(int corner) { return corner & 1 ? -1 : 1; }
inline int side_y(int corner) { return corner & 2 ? -1 : 1; }

// A layer (kWidth x kHeight) and the cuts found in it. Only the rows whose neighbourhood changed are looked at again.
class Layer {
public:
    uint16_t* row(int y) { return pixels_.data() + y * kWidth; }
    const uint16_t* row(int y) const { return pixels_.data() + y * kWidth; }
    const Corners* corners(int y) const { return corners_.data() + y * kWidth; }
    bool any(int y) const { return any_[y]; }            // some pixel of the row is cut
    bool changed(int y) const { return changed_[y]; }    // the cuts or colours of the row, since the last find()

    Layer();
    // Works out the cuts of rows [y0, y1) (each row by one caller).
    void find(int y0, int y1);
    // Between two pictures: what was drawn becomes what find() compares with.
    void keep();
    void forget() { fresh_ = true; }

private:
    std::vector<uint16_t> pixels_, before_;
    std::vector<Corners> corners_;
    bool any_[kHeight] = {}, changed_[kHeight] = {};
    bool fresh_ = true;
};

// The cuts of one pixel: `p` points at it in a picture of `w` x `h` pixels, at (x, y).
Corners find_corners(const uint16_t* p, int x, int y, int w, int h);

// How much of each enlarged pixel a cut covers, 0 to 256: [(sy * scale) + sx], the pixel being scale x scale.
const uint16_t* cover(int scale, uint32_t cut, int corner);

constexpr int kMaxScale = 10;

}  // namespace ntr::art2d

namespace ntr {
void gpu2d_set_redraw(bool on);  // the pictures of the two 2D engines go through it or not (gpu2d.cpp)
void gpu3d_set_redraw_scenery(bool on);  // and, with it, the textures of the scenery and the models
// Experiments, off (docs/graphics/SMOOTH-3D.md): rounder models, cleaner textures.
void gpu3d_set_smooth_models(bool on);
void gpu3d_set_soft_corners(bool on);  // processor renderer only
void gpu3d_set_clean_textures(bool on, bool wait);  // wait: the frame waits for them, instead of showing the game's meanwhile
void gpu3d_set_redraw(bool on);  // the 3D engine's sprites too, when the 3D is above 256x192 (gpu3d.cpp; set by the one above)
}
