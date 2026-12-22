#include "frame_dump.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include "runtime.h"

namespace ntr {

namespace {

struct Settings {
    std::string folder;
    std::vector<uint64_t> frames;
    uint64_t every = 0;
};

const Settings& settings() {
    static const Settings s = [] {
        Settings v;
        const char* folder = std::getenv("NTR_FRAME_DUMP");
        if (!folder || !*folder) return v;
        v.folder = folder;
        std::error_code ec;
        std::filesystem::create_directories(fs_path(v.folder), ec);
        if (const char* at = std::getenv("NTR_FRAME_DUMP_AT")) {
            for (char* end = nullptr; *at; at = *end ? end + 1 : end) {
                v.frames.push_back(std::strtoull(at, &end, 10));
                if (end == at) break;
            }
        }
        if (const char* every = std::getenv("NTR_FRAME_DUMP_EVERY")) v.every = std::strtoull(every, nullptr, 10);
        return v;
    }();
    return s;
}

uint64_t g_frame = 0;
std::vector<uint8_t> g_part_3d;
std::string g_requested;

void dump_3d();
void dump_2d();

}  // namespace

void frame_dump_start() {
    if (settings().folder.empty()) return;
    g_frame_dump_3d = dump_3d;
    g_frame_dump_2d = dump_2d;
}

void frame_dump_request(const char* why) { g_requested = why; }

void frame_memory(StateIo& io, std::vector<uint8_t>& textures, std::vector<uint8_t>& palettes) {
    if (!io.loading()) {
        auto read = [](VramArea area, std::vector<uint8_t>& out) {
            const VramView& view = vram_view(area);
            out.resize(view.size);
            for (uint32_t i = 0; i < view.size; i++) out[i] = view.read8(i);
        };
        read(VramArea::Texture, textures);
        read(VramArea::TexPalette, palettes);
    }
    io.bytes(memory().io.data(), 0x700);
    io.vector(textures);
    io.vector(palettes);
}

namespace {

void dump_3d() {
    g_part_3d.clear();
    StateIo io(g_part_3d, false);
    std::vector<uint8_t> textures, palettes;
    frame_memory(io, textures, palettes);
    gpu3d_frame_inputs(io);
}

void dump_2d() {
    g_frame++;
    const Settings& s = settings();
    const bool listed = std::find(s.frames.begin(), s.frames.end(), g_frame) != s.frames.end();
    const std::string why = std::exchange(g_requested, {});
    if (g_part_3d.empty() || (!listed && why.empty() && !(s.every && g_frame % s.every == 0))) return;
    std::vector<uint8_t> file;
    StateIo io(file, false);
    uint32_t magic = kFrameFileMagic;
    io.value(magic);
    io.vector(g_part_3d);
    gpu2d_frame_inputs(io);
    const std::string path = s.folder + "/" + why + std::to_string(g_frame) + ".frame";
    std::ofstream out(fs_path(path), std::ios::binary);
    out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
    if (!out.flush()) NTR_LOG("[3d] could not write %s\n", path.c_str());
}

}  // namespace

}  // namespace ntr
