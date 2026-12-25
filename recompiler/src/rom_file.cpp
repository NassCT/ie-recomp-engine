#include "rom_file.h"

#include <stdexcept>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace xlat {
namespace {

int seek(std::FILE* f, uint64_t at, int from) {
#ifdef _WIN32
    return _fseeki64(f, static_cast<long long>(at), from);
#else
    return fseeko(f, static_cast<off_t>(at), from);
#endif
}

}  // namespace

RomFile::RomFile(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    name_.assign(u8.begin(), u8.end());
#ifdef _WIN32
    file_ = _wfopen(path.c_str(), L"rb");
#else
    file_ = std::fopen(path.c_str(), "rb");
#endif
    measure();
}

#ifndef _WIN32
RomFile::RomFile(int fd) : name_("the cartridge file") {
    const int own = dup(fd);
    file_ = own < 0 ? nullptr : fdopen(own, "rb");
    if (!file_ && own >= 0) close(own);
    measure();
}
#endif

RomFile::~RomFile() {
    if (file_) std::fclose(file_);
}

void RomFile::measure() {
    long long end = -1;
    if (file_ && seek(file_, 0, SEEK_END) == 0) {
#ifdef _WIN32
        end = _ftelli64(file_);
#else
        end = ftello(file_);
#endif
    }
    // A folder opens on Linux, and says it is as large as can be.
    if (end < 0 || end > (1ll << 40)) {
        if (file_) std::fclose(file_);
        file_ = nullptr;
        throw std::runtime_error("cannot read " + name_);
    }
    size_ = static_cast<uint64_t>(end);
}

void RomFile::read(uint64_t at, uint8_t* data, size_t size) {
    if (at > size_ || size > size_ - at) throw std::runtime_error("reading past the end of " + name_);
    if (seek(file_, at, SEEK_SET) != 0 || std::fread(data, 1, size, file_) != size) {
        throw std::runtime_error("cannot read " + name_);
    }
}

}  // namespace xlat
