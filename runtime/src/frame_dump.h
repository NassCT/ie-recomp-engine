// Frames of the game kept as test cases of the 3D renderers (docs/graphics/NATIVE-3D.md):
// everything a picture is drawn from (the polygon list, the 3D registers, texture and palette
// memory, the 2D layers written down line by line), which tools/gpu3d_compare draws again
// without the game. The files hold game data: they stay on the machine that made them.
//
//   NTR_FRAME_DUMP=<folder>          where to write <frame>.frame
//   NTR_FRAME_DUMP_AT=<n>,<n>,...    the frames to keep (counted from the start, as NTR_EXIT_FRAME)
//   NTR_FRAME_DUMP_EVERY=<n>         or one in n
//
// The 3D resolution must be above 1 (NTR_3D_SCALE=2): the 2D layers are only written down then.
#pragma once

#include <cstdint>
#include <vector>

namespace ntr {

class StateIo;

constexpr uint32_t kFrameFileMagic = 0x32464E44;  // "DNF2"

// Reads the settings above and starts keeping frames; nothing without them.
void frame_dump_start();
// Called with the 3D inputs at the moment a 3D frame is drawn, and with the 2D ones at VBlank
// (null: off; gpu3d.cpp, gpu2d.cpp).
extern void (*g_frame_dump_3d)();
extern void (*g_frame_dump_2d)();
// Comparisons at the DS's own resolution: the big picture is built there too, not only above it.
extern bool g_big_at_native;
// Keeps this frame whatever the settings say (NTR_GPU_COMPARE: one that differs).
void frame_dump_request(const char* why);

// The parts of a file, both ways (gpu3d.cpp, gpu2d.cpp): saving, they describe the frame in
// progress; loading, gpu3d_frame_start and gpu_vblank then draw it.
void gpu3d_frame_inputs(StateIo& io);
void gpu2d_frame_inputs(StateIo& io);
// The registers and memory both read.
void frame_memory(StateIo& io, std::vector<uint8_t>& textures, std::vector<uint8_t>& palettes);

}  // namespace ntr
