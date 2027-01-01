// The native 3D renderer: compute passes on SDL's GPU API.
//   raster  : the DS polygon list, pixel by pixel in submission order (raster.comp.hlsl)
//   corners : with soft shadows (off), four passes between the opaque triangles and the rest (corners.comp.hlsl)
//   sky     : with the hour or the weather, passes over the finished scene, before what is drawn flat over it (sky.comp.hlsl)
//   post    : edge marking, anti-aliasing, fog (post.comp.hlsl); one picture per 3D frame
//   compose : that picture between the 2D layers of the screen (compose.comp.hlsl); every frame
// Nothing is submitted before a picture is asked for: a frame that is never shown costs nothing.
#include "gpu3d_native.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

#include <SDL3/SDL.h>

#include "gpu3d_shaders_embedded.h"
#include "ntr/common.h"

namespace ntr {

namespace {

constexpr int kSlots = 3;  // the game's frame, the in-between one, draw_back's
constexpr uint32_t kFirstHeapTexels = 1u << 21;  // 8 MiB
constexpr uint32_t kMaxHeapTexels = 1u << 25;    // 128 MiB: what every driver gives a storage buffer
constexpr size_t kMaxBufferBytes = size_t(1) << 27;
constexpr uint32_t kRasterBytes = 12;  // a pixel of the raster buffer

struct RasterParams {
    uint32_t size[4], where[4], clear[4], options[4], toon[32];
};
struct CornersParams {
    uint32_t size[4], sizes[4];
    float across[4], up[4], away[4], base[4], distance[4], view[4];
};
struct SkyParams {
    uint32_t size[4], sizes[4], turn[4], depths[4];
    float rest[Gpu3dScene::Sky::kParams];
};
constexpr uint32_t kSkyPattern = 65536, kSkyTracks = 262144, kSkyField = 1024 * 8, kSkyMist = 128 * 128;  // words of what is given to it
constexpr uint32_t kSkyWork = 4104;  // words of its work buffer before the light
constexpr int kSkyWet = 47;          // of its uniforms: how wet the ground is
struct PostParams {
    uint32_t size[4], fog[4], edge[8], table[32];
};
struct ComposeParams {
    uint32_t size[4], where[4], cuts[4];
};

class Native final : public Gpu3dNative {
public:
    explicit Native(SDL_GPUDevice* device) : device_(device) {}
    ~Native() override {
        SDL_WaitForGPUIdle(device_);
        for (SDL_GPUComputePipeline* p : {raster_, corners_, sky_, post_, compose_}) {
            if (p) SDL_ReleaseGPUComputePipeline(device_, p);
        }
        for (Buffer* b : {&heap_, &scene_buffer_, &raster_buffer_, &cells_, &sky_given_, &sky_work_}) release(*b);
        for (Slot& s : slots_) release(s.picture);
        for (Screen& s : screens_) {
            release(s.words);
            if (s.texture) SDL_ReleaseGPUTexture(device_, s.texture);
        }
        if (upload_) SDL_ReleaseGPUTransferBuffer(device_, upload_);
        if (readback_) SDL_ReleaseGPUTransferBuffer(device_, readback_);
    }

    bool start(std::string& why) {
        raster_ = pipeline(kGpu3dRasterShader, 2, 1, 0);
        post_ = pipeline(kGpu3dPostShader, 1, 1, 0);
        compose_ = pipeline(kGpu3dComposeShader, 2, 0, 1);
        if (!raster_ || !post_ || !compose_) {
            why = std::string("its shaders did not start (") + SDL_GetError() + ")";
            return false;
        }
        if (!SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTURETYPE_2D,
                                          kPictureUsage)) {
            why = "no writable picture format";
            return false;
        }
        if (!fit(heap_, size_t(kFirstHeapTexels) * 4, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ)) {
            why = std::string("no memory for the textures (") + SDL_GetError() + ")";
            return false;
        }
        heap_texels_ = kFirstHeapTexels;
        return true;
    }

    bool scene(int slot, Gpu3dScene&& s) override {
        if (broken_ || slot < 0 || slot >= kSlots) return false;
        stats_.scenes++;
        if (raster_bytes(s) > kMaxBufferBytes) s.corners.opaque = 0;  // the largest sizes: without the soft shadows
        if (raster_bytes(s) > kMaxBufferBytes) s.sky.scene = 0;
        if (raster_bytes(s) > kMaxBufferBytes) return fail("a 3D frame too large");
        if (s.pixels.empty() && !place_textures(slot, s)) return false;
        slots_[slot].scene = std::move(s);
        slots_[slot].due = true;
        slots_[slot].version++;
        return true;
    }

    bool layers(int engine, int slot, Gpu3dLayers&& l) override {
        if (broken_) return false;
        Screen& screen = screens_[engine & 1];
        screen.layers = std::move(l);
        screen.slot = slot;
        screen.due = true;
        screen.pixels_due = true;
        return true;
    }

    Gpu3dLayers* layers_there(int engine) override {
        Gpu3dLayers& l = screens_[engine & 1].layers;
        return broken_ || l.words.empty() ? nullptr : &l;
    }
    bool layers_again(int engine, int slot) override {
        if (broken_) return false;
        Screen& screen = screens_[engine & 1];
        const Gpu3dLayers& l = screen.layers;
        const bool same_3d = !l.with_3d || (screen.slot == slot && screen.version == slots_[slot].version);
        if (!screen.due && same_3d && !l.whole && l.changed.empty() && screen.texture) {
            stats_.left++;
            return true;  // the picture is already it
        }
        screen.slot = slot;
        screen.due = true;
        screen.pixels_due = true;
        return true;
    }

    const uint32_t* token(int engine) const override { return &tokens_[engine & 1]; }

    uint64_t generation(int engine) const override { return screens_[engine & 1].generation; }

    uint64_t frame_ns() const override { return frame_ns_; }
    void measure_next() override { next_probe_ = 0; }

    SDL_GPUTexture* picture(int engine, int& width, int& height) override {
        Screen& screen = screens_[engine & 1];
        if (screen.due && !compose(screen)) return nullptr;
        width = screen.width;
        height = screen.height;
        return screen.texture;
    }

    const std::vector<uint32_t>* download(int engine) override {
        Screen& screen = screens_[engine & 1];
        int w = 0, h = 0;
        SDL_GPUTexture* texture = picture(engine, w, h);
        if (!texture) return nullptr;
        if (!screen.pixels_due) return &screen.pixels;
        SDL_GPUTextureRegion from = {};
        from.texture = texture;
        from.w = Uint32(w);
        from.h = Uint32(h);
        from.d = 1;
        const size_t count = size_t(w) * h;
        if (!fetch(count * 4, screen.pixels, [&](SDL_GPUCopyPass* pass, SDL_GPUTransferBuffer* to) {
                SDL_GPUTextureTransferInfo info = {};
                info.transfer_buffer = to;
                info.pixels_per_row = Uint32(w);
                info.rows_per_layer = Uint32(h);
                SDL_DownloadFromGPUTexture(pass, &from, &info);
            })) {
            return nullptr;
        }
        for (uint32_t& p : screen.pixels) {  // R8G8B8A8 bytes to ARGB8888
            p = (p & 0xFF00FF00u) | (p & 0xFF) << 16 | ((p >> 16) & 0xFF);
        }
        screen.pixels_due = false;
        stats_.downloads++;
        return &screen.pixels;
    }

    bool draw_back(Gpu3dScene&& s, std::vector<uint32_t>& pixels) override {
        const size_t count = size_t(s.width) * s.height;
        if (!scene(2, std::move(s)) || !draw(slots_[2])) return false;
        SDL_GPUBufferRegion from = {slots_[2].picture.buffer, 0, Uint32(count * 4)};
        return fetch(count * 4, pixels, [&](SDL_GPUCopyPass* pass, SDL_GPUTransferBuffer* to) {
            const SDL_GPUTransferBufferLocation at = {to, 0};
            SDL_DownloadFromGPUBuffer(pass, &from, &at);
        });
    }

    bool draws_sky() override {
        if (!sky_ && !sky_refused_) {
            sky_ = pipeline(kGpu3dSkyShader, 2, 2, 0);
            sky_refused_ = !sky_;
            if (sky_refused_) NTR_LOG("[3d] no hour nor weather by the graphics card (%s)\n", SDL_GetError());
        }
        return sky_ != nullptr;
    }

    uint64_t draw_timed(Gpu3dScene&& s) override {
        if (!scene(2, std::move(s))) return 0;
        SDL_WaitForGPUIdle(device_);
        probing_ = true;
        probe_ns_ = 0;
        const bool ok = draw(slots_[2]);
        probing_ = false;
        return ok ? std::max<uint64_t>(probe_ns_, 1) : 0;
    }

    void set_timing(bool on) override { timing_ = on; }

    Gpu3dNativeStats stats() const override {
        Gpu3dNativeStats s = stats_;
        s.gpu_bytes = heap_.bytes + scene_buffer_.bytes + raster_buffer_.bytes + cells_.bytes + sky_given_.bytes + sky_work_.bytes;
        for (const Slot& slot : slots_) s.gpu_bytes += slot.picture.bytes;
        for (const Screen& screen : screens_) s.gpu_bytes += size_t(screen.width) * screen.height * 4 + screen.words.bytes;
        return s;
    }

private:
    static constexpr SDL_GPUTextureUsageFlags kPictureUsage =
        SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;

    struct Buffer {
        SDL_GPUBuffer* buffer = nullptr;
        size_t bytes = 0;
        bool fresh = false;  // made just now: nothing in it (fit)
    };
    struct Slot {
        Gpu3dScene scene;
        bool due = false;  // `picture` is not `scene` yet
        uint64_t version = 0;
        Buffer picture;
    };
    struct Screen {
        Gpu3dLayers layers;
        Buffer words;  // layers.words on the card
        int slot = 0;
        uint64_t version = 0;  // of the slot, in `texture`
        bool due = false, pixels_due = true;
        SDL_GPUTexture* texture = nullptr;
        int width = 0, height = 0;
        uint64_t generation = 0;
        std::vector<uint32_t> pixels;
    };
    struct Upload {
        const void* data;
        size_t bytes;
        SDL_GPUBuffer* to;
        size_t at;
        bool cycle;  // the buffer's old contents may be dropped
    };

    // With soft shadows or the sky, one word more a pixel (gpu3d.hlsli).
    static size_t raster_bytes(const Gpu3dScene& s) { return size_t(s.width) * s.height * (kRasterBytes + (s.corners.opaque || s.sky.scene ? 4 : 0)); }

    bool fail(const char* what) {
        if (!broken_) NTR_LOG("[3d] graphics card renderer stopped: %s (%s)\n", what, SDL_GetError());
        broken_ = true;
        return false;
    }

    SDL_GPUComputePipeline* pipeline(const EmbeddedShader& code, Uint32 read_buffers, Uint32 write_buffers,
                                     Uint32 write_textures) {
        const SDL_GPUShaderFormat accepted = SDL_GetGPUShaderFormats(device_);
        SDL_GPUComputePipelineCreateInfo info = {};
        info.entrypoint = "main";
        if ((accepted & SDL_GPU_SHADERFORMAT_SPIRV) && code.spirv) {
            info.code = code.spirv;
            info.code_size = code.spirv_size;
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        } else if ((accepted & SDL_GPU_SHADERFORMAT_DXIL) && code.dxil) {
            info.code = code.dxil;
            info.code_size = code.dxil_size;
            info.format = SDL_GPU_SHADERFORMAT_DXIL;
        } else if ((accepted & SDL_GPU_SHADERFORMAT_MSL) && code.msl) {
            info.code = code.msl;
            info.code_size = code.msl_size;
            info.format = SDL_GPU_SHADERFORMAT_MSL;
            info.entrypoint = "main0";
        } else {
            SDL_SetError("no shader for this driver");
            return nullptr;
        }
        info.num_readonly_storage_buffers = read_buffers;
        info.num_readwrite_storage_buffers = write_buffers;
        info.num_readwrite_storage_textures = write_textures;
        info.num_uniform_buffers = 1;
        info.threadcount_x = info.threadcount_y = 8;
        info.threadcount_z = 1;
        return SDL_CreateGPUComputePipeline(device_, &info);
    }

    bool corners_ready() {
        if (!corners_ && !corners_refused_) {
            corners_ = pipeline(kGpu3dCornersShader, 0, 2, 0);
            corners_refused_ = !corners_;
            if (corners_refused_) NTR_LOG("[3d] no soft shadows by the graphics card (%s)\n", SDL_GetError());
        }
        return corners_ != nullptr;
    }

    void release(Buffer& b) {
        if (b.buffer) SDL_ReleaseGPUBuffer(device_, b.buffer);
        b = {};
    }

    // Makes `b` at least `bytes` large (its contents are lost when it grows).
    bool fit(Buffer& b, size_t bytes, SDL_GPUBufferUsageFlags usage) {
        // Shrunk too, when the resolution goes well down.
        if (b.buffer && b.bytes >= bytes && (b.bytes <= bytes * 4 || b.bytes < (1u << 22))) return true;
        release(b);
        SDL_GPUBufferCreateInfo info = {};
        info.usage = usage;
        info.size = Uint32(std::max<size_t>(bytes, 65536));
        b.buffer = SDL_CreateGPUBuffer(device_, &info);
        b.bytes = b.buffer ? info.size : 0;
        b.fresh = true;
        return b.buffer != nullptr;
    }

    // Gives every texture of the scene a place in the heap, writes the places into the triangles
    // and queues the new textures.
    bool place_textures(int slot, Gpu3dScene& s) {
        for (int attempt = 0;; attempt++) {
            bool full = false;
            places_.assign(s.textures.size(), 0);
            for (size_t i = 0; i < s.textures.size() && !full; i++) {
                const Gpu3dTexture& t = s.textures[i];
                const auto known = heap_places_.find(t.serial);
                if (known != heap_places_.end()) {
                    places_[i] = known->second;
                } else if (heap_used_ + t.count > heap_texels_) {
                    full = true;
                } else {
                    places_[i] = heap_used_;
                    heap_places_.emplace(t.serial, heap_used_);
                    const size_t at = new_texels_.size();
                    if (at == 0) new_texels_at_ = heap_used_;
                    new_texels_.resize(at + t.count);
                    if (t.words) std::copy_n(t.words, t.count, new_texels_.begin() + std::ptrdiff_t(at));
                    const uint8_t* from = t.texels;
                    for (size_t k = 0; from && k < t.count; k++, from += 4) {
                        new_texels_[at + k] = uint32_t(from[0] | from[1] << 5 | from[2] << 10 | from[3] << 15);
                    }
                    heap_used_ += uint32_t(t.count);
                }
            }
            if (!full) break;
            // Full: the pictures still due are drawn first (their triangles name places of this
            // heap), then it starts again empty, larger when this scene fills half of it.
            for (int other = 0; other < kSlots; other++) {
                if (other != slot && slots_[other].due && !draw(slots_[other])) return false;
            }
            size_t wanted = 0;
            for (const Gpu3dTexture& t : s.textures) wanted += t.count;
            uint32_t texels = heap_texels_;
            while (texels < kMaxHeapTexels && wanted > texels / 2) texels *= 2;
            if (wanted > texels || attempt > 1) return fail("the textures of a frame do not fit");
            if (texels != heap_texels_) {
                release(heap_);
                if (!fit(heap_, size_t(texels) * 4, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ)) return fail("texture memory");
                heap_texels_ = texels;
            }
            heap_places_.clear();
            new_texels_.clear();
            heap_used_ = 0;
            stats_.heap_resets++;
        }
        for (uint32_t i = 0; i < s.tris; i++) {
            if (s.tri_texture[i] != ~0u) {
                s.words[s.tris_at + size_t(i) * Gpu3dScene::kTriWords + Gpu3dScene::kTriTexture] = places_[s.tri_texture[i]];
            }
        }
        return true;
    }

    // Copies memory into buffers at the start of `cmd`.
    bool send(SDL_GPUCommandBuffer* cmd, const Upload* uploads, int count) {
        size_t total = 0;
        for (int i = 0; i < count; i++) total += uploads[i].bytes;
        if (total == 0) return true;
        if (!upload_ || upload_bytes_ < total) {
            if (upload_) SDL_ReleaseGPUTransferBuffer(device_, upload_);
            SDL_GPUTransferBufferCreateInfo info = {};
            info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            info.size = Uint32(std::max<size_t>(total + total / 2, 1u << 20));
            upload_ = SDL_CreateGPUTransferBuffer(device_, &info);
            upload_bytes_ = upload_ ? info.size : 0;
            if (!upload_) return false;
        }
        auto* to = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, upload_, true));
        if (!to) return false;
        size_t at = 0;
        for (int i = 0; i < count; i++) {
            if (uploads[i].bytes) std::memcpy(to + at, uploads[i].data, uploads[i].bytes);
            at += uploads[i].bytes;
        }
        SDL_UnmapGPUTransferBuffer(device_, upload_);
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
        at = 0;
        for (int i = 0; i < count; i++) {
            if (!uploads[i].bytes) continue;
            const SDL_GPUTransferBufferLocation from = {upload_, Uint32(at)};
            const SDL_GPUBufferRegion region = {uploads[i].to, Uint32(uploads[i].at), Uint32(uploads[i].bytes)};
            SDL_UploadToGPUBuffer(pass, &from, &region, uploads[i].cycle);
            at += uploads[i].bytes;
        }
        SDL_EndGPUCopyPass(pass);
        return true;
    }

    bool submit(SDL_GPUCommandBuffer* cmd) {
        if (!timing_ && !probing_) return SDL_SubmitGPUCommandBuffer(cmd);
        const uint64_t since = SDL_GetTicksNS();
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) return false;
        const bool ok = SDL_WaitForGPUFences(device_, true, &fence, 1);
        SDL_ReleaseGPUFence(device_, fence);
        const uint64_t took = SDL_GetTicksNS() - since;
        if (probing_) probe_ns_ += took;
        else stats_.gpu_ns += took;
        return ok;
    }

    void dispatch(SDL_GPUCommandBuffer* cmd, SDL_GPUComputePipeline* pipe, SDL_GPUBuffer* const* read, Uint32 reads,
                  SDL_GPUBuffer* write, SDL_GPUBuffer* write_too, SDL_GPUTexture* texture, const void* params, size_t param_bytes, int w, int h) {
        SDL_PushGPUComputeUniformData(cmd, 0, params, Uint32(param_bytes));
        SDL_GPUStorageBufferReadWriteBinding buffers[2] = {};
        buffers[0].buffer = write;
        buffers[1].buffer = write_too;
        SDL_GPUStorageTextureReadWriteBinding picture = {};
        picture.texture = texture;
        picture.cycle = true;  // the window may still be drawing the previous picture
        SDL_GPUComputePass* pass =
            SDL_BeginGPUComputePass(cmd, &picture, texture ? 1 : 0, buffers, (write ? 1u : 0u) + (write_too ? 1u : 0u));
        SDL_BindGPUComputePipeline(pass, pipe);
        if (reads) SDL_BindGPUComputeStorageBuffers(pass, 0, read, reads);
        SDL_DispatchGPUCompute(pass, Uint32(w + 7) / 8, Uint32(h + 7) / 8, 1);
        SDL_EndGPUComputePass(pass);
    }

    // The hour and the weather: from the finished picture of the scene, the colors of the raster buffer.
    void draw_sky(SDL_GPUCommandBuffer* cmd, const Gpu3dScene& s, SDL_GPUBuffer* picture) {
        const Gpu3dScene::Sky& sky = s.sky;
        const bool match = sky.flags & 2, field = sky.flags & 4, glows = sky.flags & 8;
        SkyParams p = {{uint32_t(s.width), uint32_t(s.height), s.clear_depth, uint32_t(s.scale)}, {sky.cells_x, sky.cells_y, 0, sky.flags | sky.marks << 8}, {}, {}, {}};
        std::copy_n(sky.depths, 4, p.depths), std::copy_n(sky.params, Gpu3dScene::Sky::kParams, p.rest);
        SDL_GPUBuffer* const from[2] = {sky_given_.buffer, picture};
        const auto run = [&](uint32_t which, uint32_t a, uint32_t b, uint32_t c, uint32_t d, int w, int h) {
            p.sizes[2] = which, p.turn[0] = a, p.turn[1] = b, p.turn[2] = c, p.turn[3] = d;
            dispatch(cmd, sky_, from, 2, raster_buffer_.buffer, sky_work_.buffer, nullptr, &p, sizeof p, w, h);
        };
        const int cells_x = int(sky.cells_x), cells_y = int(sky.cells_y);
        if (!field) {
            const uint32_t across = match ? uint32_t(cells_x + 10) / 12 : 1, down = match ? uint32_t(cells_y + 10) / 12 : 1;
            run(0, across, down, 0, 0, int(across), int(down));
            if (match) run(1, across, down, 0, 0, int(across), int(down));
        }
        if (glows) {
            run(2, 0, 0, 0, 0, cells_x, cells_y);
            const auto blur = [&](uint32_t first, uint32_t to, std::initializer_list<uint32_t> reaches) {
                for (const uint32_t reach : reaches) {
                    run(3, first, 1, reach, 0, cells_x, cells_y);
                    run(3, 1, to, reach, 1, cells_x, cells_y);
                    first = to;
                }
            };
            blur(0, 2, {2, 2}), blur(0, 3, {13, 13, 9});
        }
        run(4, 0, 0, 0, 0, s.width, s.height);
        if (sky.falling) run(5, sky.flakes, sky.falling, sky.landing, 0, 64, int(sky.falling + 63) / 64);
        if (!field && p.rest[kSkyWet] > 0) run(7, 0, 0, 0, 0, cells_x, cells_y);
        run(6, 0, 0, 0, 0, s.width, s.height);
    }

    // Draws the slot's scene into its picture.
    bool draw(Slot& slot) {
        if (!slot.due) return true;
        if (broken_) return false;
        const Gpu3dScene& s = slot.scene;
        const size_t pixels = size_t(s.width) * s.height;
        constexpr SDL_GPUBufferUsageFlags kBoth =
            SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
        if (!fit(slot.picture, pixels * 4, kBoth)) return fail("no memory for the 3D picture");
        if (s.pixels.empty() && (!fit(raster_buffer_, raster_bytes(s), kBoth) ||
                                 !fit(scene_buffer_, s.words.size() * 4, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ))) {
            return fail("no memory for a 3D frame");
        }
        const Gpu3dScene::Corners& c = s.corners;
        // The pipeline is made when the shadows are first asked for: a driver that refuses it loses nothing else.
        const bool lit = s.pixels.empty() && c.opaque && corners_ready() && fit(cells_, size_t(c.cells_x) * c.cells_y * 24, kBoth);
        const Gpu3dScene::Sky& sky = s.sky;
        bool skies = s.pixels.empty() && sky.scene && draws_sky();
        if (skies) {
            const bool kept = sky_given_.buffer != nullptr;
            skies = fit(sky_given_, size_t(kSkyPattern + kSkyTracks + kSkyField + kSkyMist) * 4, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ) &&
                    fit(sky_work_, (kSkyWork + size_t(sky.cells_x) * sky.cells_y * 16 + pixels) * 4, kBoth);
            if (!kept) sky_pattern_there_ = false;
        }
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd) return fail("no command buffer");
        if (!s.pixels.empty()) {
            const Upload up = {s.pixels.data(), pixels * 4, slot.picture.buffer, 0, true};
            if (!send(cmd, &up, 1)) {
                SDL_CancelGPUCommandBuffer(cmd);
                return fail("upload");
            }
        } else {
            const bool pattern = skies && !sky_pattern_there_;
            const Upload up[6] = {{new_texels_.data(), new_texels_.size() * 4, heap_.buffer, size_t(new_texels_at_) * 4, false},
                                  {s.words.data(), s.words.size() * 4, scene_buffer_.buffer, 0, true},
                                  {sky.pattern, pattern ? size_t(kSkyPattern) * 4 : 0, sky_given_.buffer, 0, false},
                                  {sky.tracks.data(), sky.tracks.size() * 4, sky_given_.buffer, size_t(kSkyPattern) * 4, false},
                                  {sky.field.data(), std::min<size_t>(sky.field.size(), kSkyField) * 4, sky_given_.buffer, size_t(kSkyPattern + kSkyTracks) * 4, false},
                                  {sky.mist.data(), std::min<size_t>(sky.mist.size(), kSkyMist) * 4, sky_given_.buffer, size_t(kSkyPattern + kSkyTracks + kSkyField) * 4, false}};
            sky_pattern_there_ |= pattern;
            if (!send(cmd, up, skies ? 6 : 2)) {
                SDL_CancelGPUCommandBuffer(cmd);
                return fail("upload");
            }
            stats_.texels_uploaded += new_texels_.size();
            new_texels_.clear();
            RasterParams r = {{uint32_t(s.width), uint32_t(s.height), uint32_t(s.scale), s.tiles_x},
                              {s.lists_at * 4, s.tris_at * 4, s.disp3d, s.alpha_ref},
                              {s.clear_depth, s.clear_flags, s.clear_color, s.clear_alpha},
                              {s.smooth ? 1u : 0u, 0, lit ? c.opaque : skies ? sky.scene : ~0u, 0},
                              {}};
            std::copy(std::begin(s.toon), std::end(s.toon), r.toon);
            SDL_GPUBuffer* const from[2] = {scene_buffer_.buffer, heap_.buffer};
            dispatch(cmd, raster_, from, 2, raster_buffer_.buffer, nullptr, nullptr, &r, sizeof r, s.width, s.height);
            if (lit) {
                CornersParams q = {{uint32_t(s.width), uint32_t(s.height), s.clear_depth, c.w_depth ? 1u : 0u},
                                   {c.cells_x, c.cells_y, c.cell, 0}, {}, {}, {}, {}, {}, {}};
                std::copy_n(c.across, 4, q.across), std::copy_n(c.up, 4, q.up), std::copy_n(c.away, 4, q.away);
                std::copy_n(c.base, 4, q.base), std::copy_n(c.distance, 4, q.distance), std::copy_n(c.view, 4, q.view);
                for (; q.sizes[3] < 4; q.sizes[3]++) {
                    const bool cells = q.sizes[3] < 3;
                    dispatch(cmd, corners_, nullptr, 0, raster_buffer_.buffer, cells_.buffer, nullptr, &q, sizeof q,
                             cells ? int(c.cells_x) : s.width, cells ? int(c.cells_y) : s.height);
                }
                if (c.opaque < (skies ? sky.scene : s.tris)) {
                    r.options[1] = c.opaque, r.options[2] = skies ? sky.scene : ~0u, r.options[3] = 1;
                    dispatch(cmd, raster_, from, 2, raster_buffer_.buffer, nullptr, nullptr, &r, sizeof r, s.width, s.height);
                }
            }
            PostParams p = {{uint32_t(s.width), uint32_t(s.height), uint32_t(s.scale), s.disp3d},
                            {s.fog_color, s.fog_alpha, s.fog_offset, s.fog_shift},
                            {},
                            {}};
            std::copy(std::begin(s.edge), std::end(s.edge), p.edge);
            std::copy(std::begin(s.fog_table), std::end(s.fog_table), p.table);
            SDL_GPUBuffer* const drawn[1] = {raster_buffer_.buffer};
            const auto finish = [&] { dispatch(cmd, post_, drawn, 1, slot.picture.buffer, nullptr, nullptr, &p, sizeof p, s.width, s.height); };
            finish();
            if (skies) {
                draw_sky(cmd, s, slot.picture.buffer);
                if (sky.scene < s.tris) {
                    r.options[1] = sky.scene, r.options[2] = ~0u, r.options[3] = 1;
                    dispatch(cmd, raster_, from, 2, raster_buffer_.buffer, nullptr, nullptr, &r, sizeof r, s.width, s.height);
                }
                finish();
            }
        }
        if (!submit(cmd)) return fail("a 3D frame was refused");
        slot.due = false;
        stats_.drawn++;
        return true;
    }

    bool compose(Screen& screen) {
        Slot& slot = slots_[screen.slot];
        Gpu3dLayers& l = screen.layers;
        // A probe: a frame with new 3D, whatever came before finished, so that the wait is this frame's.
        if (l.with_3d && slot.due && !timing_ && stats_.drawn >= next_probe_) {
            SDL_WaitForGPUIdle(device_);
            probing_ = true;
            probe_ns_ = 0;
        }
        const bool ok = compose_now(screen, slot, l);
        if (probing_ && ok) {
            frame_ns_ = probe_ns_;
            probe_gap_ = frame_ns_ < 6'000'000 ? std::min<uint64_t>(probe_gap_ * 2, 1024) : 64;
            next_probe_ = stats_.drawn + probe_gap_;
        }
        probing_ = false;
        return ok;
    }

    bool compose_now(Screen& screen, Slot& slot, Gpu3dLayers& l) {
        if (l.with_3d && !draw(slot)) return false;
        if (broken_) return false;
        const int width = (256 + 2 * l.margin) * l.scale, height = 192 * l.scale;
        const int samples = l.with_3d ? slot.scene.samples : 1;
        if (l.with_3d && (slot.scene.width != width * samples || slot.scene.height != height * samples)) {
            return fail("the 3D and the 2D have other sizes");
        }
        if (!screen.texture || screen.width != width || screen.height != height) {
            if (screen.texture) SDL_ReleaseGPUTexture(device_, screen.texture);
            SDL_GPUTextureCreateInfo info = {};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            info.usage = kPictureUsage;
            info.width = Uint32(width);
            info.height = Uint32(height);
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            screen.texture = SDL_CreateGPUTexture(device_, &info);
            screen.generation = ++generations_;
            if (!screen.texture) return fail("no memory for the picture of a screen");
            screen.width = width;
            screen.height = height;
        }
        // Without 3D the shader reads nothing of it, but something has to be bound.
        if (!l.with_3d && !slot.picture.buffer &&
            !fit(slot.picture, 65536, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE)) {
            return fail("no memory for the 3D picture");
        }
        if (!fit(screen.words, l.words.size() * 4, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ)) return fail("no memory for the 2D layers");
        std::vector<Upload>& up = uploads_;
        up.clear();
        if (l.whole || screen.words.fresh) {
            up.push_back({l.words.data(), l.words.size() * 4, screen.words.buffer, 0, true});
        } else {
            for (const Gpu3dLayers::Range& r : l.changed) {
                const size_t end = std::min(size_t(r.at) + r.count, l.words.size());  // fewer letters since
                if (r.at < end) up.push_back({l.words.data() + r.at, (end - r.at) * 4, screen.words.buffer, size_t(r.at) * 4, false});
            }
        }
        for (const Upload& u : up) stats_.layer_words_sent += u.bytes / 4;
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd) return fail("no command buffer");
        if (!send(cmd, up.data(), int(up.size()))) {
            SDL_CancelGPUCommandBuffer(cmd);
            return fail("upload");
        }
        l.whole = screen.words.fresh = false;
        l.changed.clear();
        const ComposeParams c = {{uint32_t(width), uint32_t(height), uint32_t(l.scale), uint32_t(samples)},
                                 {uint32_t(l.margin), l.pixels_at * 4, l.letters_at * 4, l.letter_words},
                                 {l.cuts_at * 4, l.covers_at * 4, 0, 0}};
        SDL_GPUBuffer* const from[2] = {slot.picture.buffer, screen.words.buffer};
        dispatch(cmd, compose_, from, 2, nullptr, nullptr, screen.texture, &c, sizeof c, width, height);
        if (!submit(cmd)) return fail("a picture was refused");
        if (timing_) stats_.gpu_frames++;
        screen.due = false;
        screen.version = slot.version;
        stats_.composed++;
        return true;
    }

    // Copies something back and waits for it.
    template <class Record>
    bool fetch(size_t bytes, std::vector<uint32_t>& out, Record record) {
        if (broken_) return false;
        if (!readback_ || readback_bytes_ < bytes) {
            if (readback_) SDL_ReleaseGPUTransferBuffer(device_, readback_);
            SDL_GPUTransferBufferCreateInfo info = {};
            info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
            info.size = Uint32(bytes);
            readback_ = SDL_CreateGPUTransferBuffer(device_, &info);
            readback_bytes_ = readback_ ? bytes : 0;
            if (!readback_) return fail("no memory to read a picture back");
        }
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd) return fail("no command buffer");
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
        record(pass, readback_);
        SDL_EndGPUCopyPass(pass);
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) return fail("a read-back was refused");
        const bool waited = SDL_WaitForGPUFences(device_, true, &fence, 1);
        SDL_ReleaseGPUFence(device_, fence);
        if (!waited) return fail("a read-back did not finish");
        const void* from = SDL_MapGPUTransferBuffer(device_, readback_, false);
        if (!from) return fail("a read-back cannot be read");
        out.resize(bytes / 4);
        std::memcpy(out.data(), from, bytes);
        SDL_UnmapGPUTransferBuffer(device_, readback_);
        return true;
    }

    SDL_GPUDevice* device_;
    SDL_GPUComputePipeline *raster_ = nullptr, *corners_ = nullptr, *sky_ = nullptr, *post_ = nullptr, *compose_ = nullptr;
    Buffer heap_, scene_buffer_, raster_buffer_, cells_, sky_given_, sky_work_;
    Slot slots_[kSlots];
    Screen screens_[2];
    uint32_t tokens_[2] = {};
    SDL_GPUTransferBuffer *upload_ = nullptr, *readback_ = nullptr;
    size_t upload_bytes_ = 0, readback_bytes_ = 0;
    // The textures on the graphics card: one after the other, until the heap is full.
    std::unordered_map<uint64_t, uint32_t> heap_places_;
    uint32_t heap_texels_ = 0, heap_used_ = 0;
    std::vector<uint32_t> new_texels_;  // not uploaded yet, for the heap from new_texels_at_ on
    uint32_t new_texels_at_ = 0;
    std::vector<uint32_t> places_;
    std::vector<Upload> uploads_;
    bool corners_refused_ = false, sky_refused_ = false, sky_pattern_there_ = false;
    bool broken_ = false, timing_ = false, probing_ = false;
    uint64_t probe_ns_ = 0, frame_ns_ = 0, generations_ = 0;
    uint64_t probe_gap_ = 32, next_probe_ = 30;  // in 3D frames drawn
    Gpu3dNativeStats stats_;
};

}  // namespace

std::unique_ptr<Gpu3dNative> Gpu3dNative::create(SDL_GPUDevice* device, std::string& why) {
    if (!device) {
        why = "the window is not drawn with Vulkan, Direct3D 12 or Metal";
        return nullptr;
    }
    auto native = std::make_unique<Native>(device);
    if (!native->start(why)) return nullptr;
    return native;
}

}  // namespace ntr
