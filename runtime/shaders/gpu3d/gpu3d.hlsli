// Shared by the compute shaders of the native 3D renderer (runtime/src/gpu3d_native.cpp).
//
// The renderer draws the DS polygon list in compute shaders instead of the graphics pipeline:
// what a DS pixel does (IDs, shadow masks, equal-depth tests, translucency with IDs, coverage)
// reads the pixel it writes, in submission order, which fixed blending cannot express. Each
// pixel walks the triangles of its tile in order and keeps its state in registers. The
// arithmetic is the processor renderer's (gpu3d.cpp), on the same setup values.
//
// Registers follow SDL_GPU's compute layout: t in space0, u in space1, b in space2.
#ifndef GPU3D_HLSLI
#define GPU3D_HLSLI

// Words of a pixel of the raster buffer.
//   0: depth (24 bits) | alpha << 24 (5 bits) | sprite << 29
//   1: colour (15 bits) | ID << 16 | kOpaque... << 16 (gpu3d.cpp's flags, 14 bits)
//   2: colour under the top opaque pixel | its alpha << 15 | coverage << 20 | translucent ID << 25
// With soft shadows the frame is drawn in two times. For the second one, a word a pixel follows those of the picture:
//   depth under the top opaque pixel | the ID there << 24
static const uint kRasterWords = 3;

static const uint kIdMask = 63;
static const uint kOpaque = 1u << 6;
static const uint kAntialias = 1u << 7;
static const uint kFog = 1u << 8;
static const uint kTranslucent = 1u << 9;
static const uint kShadowMask = 1u << 10;
static const uint kBorder = 1u << 11;
static const uint kGlow = 1u << 12;  // under a light of the game (sky.comp.hlsl)
static const uint kWindow = 1u << 13;  // of glass (sky.comp.hlsl)

uint red5(uint c) { return c & 31; }
uint green5(uint c) { return (c >> 5) & 31; }
uint blue5(uint c) { return (c >> 10) & 31; }

// Alpha blend of two BGR555 colours, a (0-31) being the weight of src.
uint alpha_blend(uint src, uint dst, uint a) {
    const uint r = (red5(src) * (a + 1) + red5(dst) * (31 - a)) / 32;
    const uint g = (green5(src) * (a + 1) + green5(dst) * (31 - a)) / 32;
    const uint b = (blue5(src) * (a + 1) + blue5(dst) * (31 - a)) / 32;
    return r | g << 5 | b << 10;
}

#endif
