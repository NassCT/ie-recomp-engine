// See game_digest.h.
#include "game_digest.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

#include <ntr/common.h>
#include <ntr/runtime.h>

#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kChunk = 1u << 20;
constexpr uint64_t kMaxBytes = uint64_t(1) << 30;  // a DS card is 512 MiB at most

struct Worker {
    std::atomic<bool> stop{false};
    std::thread thread;
    std::mutex mutex;
    std::string digest;

    ~Worker() { shutdown(); }
    void shutdown() {
        stop.store(true);
        if (thread.joinable()) thread.join();
    }
};
Worker g_worker;

class Reader {
public:
    // False once stopped, or past what a card can hold (a file table that lies).
    bool add(uint64_t offset, uint64_t size) {
        put(uint32_t(offset));
        put(uint32_t(size));
        if (offset + size > 0xFFFFFFFFull || (total_ += size) > kMaxBytes) return false;
        while (size > 0) {
            if (g_worker.stop.load(std::memory_order_relaxed)) return false;
            const uint32_t n = uint32_t(std::min<uint64_t>(size, kChunk));
            rom_read(uint32_t(offset), chunk_.data(), n);
            hash_.update(chunk_.data(), n);
            offset += n;
            size -= n;
        }
        return true;
    }
    std::string hex() { return hash_.hex(); }

private:
    void put(uint32_t v) {
        const uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
        hash_.update(b, 4);
    }
    Sha256 hash_;
    std::vector<uint8_t> chunk_ = std::vector<uint8_t>(kChunk);
    uint64_t total_ = 0;
};

}  // namespace

std::string game_digest_compute() {
    const std::string refused(64, '0');  // never a real one: the server says no
    Reader r;
    // Tools that copy a cartridge differ on two places the game does not need: what follows the
    // header (0x200-0x3FFF) and the secure area (2 KB at 0x4000, encrypted or not).
    bool ok = r.add(0, 0x200);
    // ARM9 and ARM7 keep (offset, ..., size) at +0 / +0x0C; the four tables at +0 / +4.
    constexpr uint32_t kParts[][2] = {{0x20, 0x2C}, {0x30, 0x3C}, {0x40, 0x44}, {0x48, 0x4C}, {0x50, 0x54}, {0x58, 0x5C}};
    for (const auto& part : kParts) {
        uint32_t offset = rom_read32(part[0]), size = rom_read32(part[1]);
        if (offset == 0x4000 && size >= 0x800) offset += 0x800, size -= 0x800;
        ok = ok && r.add(offset, size);
    }
    const uint32_t fat = rom_read32(0x48), fat_size = ok ? rom_read32(0x4C) : 0;
    for (uint32_t at = 0; ok && at + 8 <= fat_size; at += 8) {
        const uint32_t begin = rom_read32(fat + at), end = rom_read32(fat + at + 4);
        if (end > begin) ok = r.add(begin, end - begin);
    }
    if (g_worker.stop.load()) return {};
    return ok ? r.hex() : refused;
}

void game_digest_start() {
    const auto work = [] {
        const auto since = std::chrono::steady_clock::now();
        const std::string digest = game_digest_compute();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - since);
        if (digest.empty()) return;
        NTR_LOG("[online] game data %s (%lld ms)\n", digest.c_str(), (long long)ms.count());
        std::lock_guard lock(g_worker.mutex);
        g_worker.digest = digest;
    };
    if (rom_overridden()) {
        work();
    } else if (!g_worker.thread.joinable()) {
        g_worker.thread = std::thread(work);
    }
}

bool game_digest_ready(std::string& digest) {
    std::lock_guard lock(g_worker.mutex);
    digest = g_worker.digest;
    return !digest.empty();
}

void game_digest_shutdown() { g_worker.shutdown(); }

int game_digest_print(const std::string& pak_path) {
    if (!rom_load(pak_path)) return 1;
    std::printf("%s %s\n", game_version().game_code, game_digest_compute().c_str());
    return 0;
}

}  // namespace ntr
