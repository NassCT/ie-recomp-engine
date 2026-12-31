// The native 3D renderer on SDL's GPU API (Vulkan, Direct3D 12, Metal): see gpu3d_backend.h and
// docs/graphics/NATIVE-3D.md.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gpu3d_backend.h"

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace ntr {

struct Gpu3dNativeStats {
    uint64_t scenes = 0, drawn = 0, composed = 0, downloads = 0;
    uint64_t left = 0;               // pictures without anything new, left as they were
    uint64_t layer_words_sent = 0;
    uint64_t texels_uploaded = 0, heap_resets = 0;
    size_t gpu_bytes = 0;
    uint64_t gpu_ns = 0;  // time from submitting to finished, only while timing (set_timing)
    uint64_t gpu_frames = 0;
};

class Gpu3dNative : public Gpu3dBackend {
public:
    // Null with `why` when the device cannot run it.
    static std::unique_ptr<Gpu3dNative> create(SDL_GPUDevice* device, std::string& why);

    // The picture of a screen after layers(): drawn on the first call, null on a failure.
    // R8G8B8A8, alpha 255 on 3D pixels and 0 on 2D ones.
    virtual SDL_GPUTexture* picture(int engine, int& width, int& height) = 0;
    // Changes whenever that picture becomes another texture object.
    virtual uint64_t generation(int engine) const = 0;
    // The same picture in memory, ARGB8888 (screenshots, accessibility filters): waits for it.
    virtual const std::vector<uint32_t>* download(int engine) = 0;
    // Waits for the graphics card after each frame to measure it (slower; benchmarks).
    virtual void set_timing(bool on) = 0;
    virtual Gpu3dNativeStats stats() const = 0;
    // How long the graphics card takes for a frame (3D and picture), from a frame now and then
    // that is waited for (every 64 3D frames, about two seconds, then rarer while it is quick);
    // 0 before the first one.
    virtual uint64_t frame_ns() const = 0;
    // The next frame with new 3D is measured, whatever the last one was.
    virtual void measure_next() = 0;
};

}  // namespace ntr
