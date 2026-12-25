// The ARM7 services of the wireless menus on their own: arm7_wm.cpp (PXI tag 10), arm7_nvram.cpp
// (tag 4) and arm7_pm.cpp (tag 8), compiled and run by tools/tests/test_wireless.py.
// Requests are written to a fake main RAM and sent as the NitroSDK ARM9 libraries send them; the
// answers are checked against what those libraries wait for, as a DS with nobody around.
// With a link (wm_link.h) the test plays the other console, first as a child, then as a parent.
// Prints one line per failed check and exits with 1 if any failed.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <memory>
#include <vector>

#include "pxi.h"
#include "runtime.h"
#include "wm_link.h"

namespace ntr {

uint8_t* g_read_pages[1u << 20];
uint8_t* g_write_pages[1u << 20];
uint32_t slow_read32(uint32_t) { return 0; }
uint16_t slow_read16(uint32_t) { return 0; }
uint8_t slow_read8(uint32_t) { return 0; }
void slow_write32(uint32_t, uint32_t) {}
void slow_write16(uint32_t, uint16_t) {}
void slow_write8(uint32_t, uint8_t) {}
void log_printf(const char*, ...) {}
void guest_copy_in(uint32_t dst, const void* src, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) wr8(dst + i, static_cast<const uint8_t*>(src)[i]);
}

std::map<uint32_t, PxiService> g_services;
void pxi_register_service(uint32_t tag, PxiService service) { g_services[tag] = std::move(service); }
std::map<uint32_t, std::vector<uint32_t>> g_replies;
void pxi_reply(uint32_t tag, uint32_t data, bool) { g_replies[tag].push_back(data); }

}  // namespace ntr

namespace {

using namespace ntr;

// Main RAM, 4 MB mirrored over 0x02000000-0x02FFFFFF as on the DS.
std::vector<uint8_t> g_ram(4u << 20);
int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

void map_ram() {
    for (uint32_t page = 0; page < (16u << 20) / 4096; page++) {
        uint8_t* at = g_ram.data() + (page % ((4u << 20) / 4096)) * 4096;
        g_read_pages[(0x02000000u >> 12) + page] = at;
        g_write_pages[(0x02000000u >> 12) + page] = at;
    }
}

// --- WM ----------------------------------------------------------------------------------------

constexpr uint32_t kStatus = 0x02100500;  // WMStatus, u16 state at +0
constexpr uint32_t kCmd = 0x02101000;      // one command buffer

void vblanks(int n) {
    for (int i = 0; i < n; i++) arm7_wm_vblank();
}

// Sends a WM command whose arguments are u32 (WMi_SendCommand).
void wm_send(uint16_t api, std::initializer_list<uint32_t> args) {
    std::memset(g_ram.data() + (kCmd & 0x3FFFFF), 0, 0x100);
    wr16(kCmd, api);
    uint32_t at = kCmd + 4;
    for (uint32_t a : args) wr32(at, a), at += 4;
    g_services[10](kCmd, false);
}

// Waits up to `frames` V-Blanks for the answer to the command buffer; returns the frames waited,
// or -1 if none came.
int wm_wait(int frames) {
    for (int i = 1; i <= frames; i++) {
        arm7_wm_vblank();
        auto& r = g_replies[10];
        if (!r.empty()) {
            expect(r.size() == 1 && r[0] == kCmd, "one WM answer, the command buffer's address");
            r.clear();
            return i;
        }
    }
    return -1;
}

uint16_t state() { return rd16(kStatus); }

void test_wm() {
    // Initialize: the status pointer is the second argument; the allowed channels show up.
    wm_send(0, {0, kStatus, 0x02100000, 0});
    expect(g_replies[10].empty(), "WM answers at a V-Blank, not from inside the request");
    expect(wm_wait(1) == 1, "Initialize answered at the next V-Blank");
    expect(rd16(kCmd + 2) == 0, "Initialize succeeds");
    expect(state() == 2, "Initialize leaves WM IDLE");
    expect(rd16(0x027FFCFA) != 0, "WM_GetAllowedChannel finds channels");

    // Host: the parent starts, nobody connects, MP starts, sending finds no child.
    wm_send(7, {0x02102000});  // SetParentParameter
    expect(wm_wait(1) == 1 && rd16(kCmd + 2) == 0, "SetParentParameter accepted");
    wm_send(8, {});
    expect(wm_wait(1) == 1 && rd16(kCmd + 2) == 0, "StartParent succeeds");
    expect(rd16(kCmd + 8) == 0, "StartParent reports PARENT_START");
    expect(state() == 7, "StartParent leaves WM PARENT");
    expect(rd16(0x02100500 + 0x182) == 0, "no child connected");
    wm_send(14, {});
    expect(wm_wait(1) == 1 && rd16(kCmd + 2) == 0, "StartMP succeeds");
    expect(rd16(kCmd + 4) == 10, "StartMP reports MP_START");
    expect(state() == 9, "StartMP leaves WM MP_PARENT");
    wm_send(15, {});
    expect(wm_wait(1) == 1 && rd16(kCmd + 2) == 7, "SetMPData: no child");
    // Cancel (B): Reset, then End.
    wm_send(1, {});
    expect(wm_wait(1) == 1 && state() == 2, "Reset leaves WM IDLE");
    wm_send(2, {});
    expect(wm_wait(1) == 1 && state() == 0, "End leaves WM READY");

    // Join: every scan ends with nobody found after its scan time, connections fail.
    wm_send(0, {0, kStatus, 0x02100000, 0});
    wm_wait(1);
    wm_send(10, {0x02103000});  // StartScan, SDK default time
    const int scan = wm_wait(60);
    expect(scan >= 10 && scan <= 14, "StartScan lasts the SDK default of 200 ms");
    expect(rd16(kCmd + 8) == 4, "StartScan reports PARENT_NOT_FOUND");
    expect(state() == 5, "StartScan leaves WM SCAN");
    // StartScanEx copies its parameters: channel list at +2, time per channel at +0xA.
    std::memset(g_ram.data() + (kCmd & 0x3FFFFF), 0, 0x100);
    wr16(kCmd, 38);
    wr16(kCmd + 2, 0x0421);  // channels 1, 6, 11
    wr32(kCmd + 4, 0x02103000);
    wr16(kCmd + 8, 0x400);
    wr16(kCmd + 0xA, 100);
    g_services[10](kCmd, false);
    const int scan_ex = wm_wait(60);
    expect(scan_ex == 18, "StartScanEx lasts 3 channels x 100 ms");
    expect(rd16(kCmd + 2) == 0 && rd16(kCmd + 8) == 4, "StartScanEx: nobody found");
    expect(rd16(kCmd + 0xA) == 0x0421 && rd16(kCmd + 0xE) == 0, "StartScanEx: the channels, no parent");
    wm_send(11, {});
    expect(wm_wait(1) == 1 && state() == 2, "EndScan leaves WM IDLE");
    wm_send(12, {0x02104000});
    expect(wm_wait(1) == 1 && rd16(kCmd + 2) == 1, "StartConnect fails");

    // Answers keep the order of the requests: a short one queued after a scan waits for it.
    const uint32_t other = kCmd + 0x100;
    wm_send(10, {0x02103000});
    wr16(other, 3);  // Enable, sent while the scan runs
    wr32(other + 8, kStatus);
    g_services[10](other, false);
    std::vector<uint32_t> order;
    for (int i = 0; i < 60 && order.size() < 2; i++) {
        arm7_wm_vblank();
        for (uint32_t a : g_replies[10]) order.push_back(a);
        g_replies[10].clear();
    }
    expect(order == std::vector<uint32_t>{kCmd, other}, "WM answers in request order");

    // MeasureChannel copies its parameters: the channel is at +6.
    std::memset(g_ram.data() + (kCmd & 0x3FFFFF), 0, 0x100);
    wr16(kCmd, 30);
    wr16(kCmd + 6, 11);
    g_services[10](kCmd, false);
    expect(wm_wait(1) == 1, "MeasureChannel answered");
    expect(rd16(kCmd + 8) == 11 && rd16(kCmd + 0xA) == 0, "MeasureChannel: that channel, the air is free");
}

// --- WM with a partner --------------------------------------------------------------------------

// The other console, played by the test: what the game sent, and what it will receive.
struct FakeLink final : WmLink {
    void send(const std::vector<uint8_t>& m) override { sent.push_back(m); }
    bool receive(std::vector<uint8_t>& m) override {
        if (incoming.empty()) return false;
        m = incoming.front();
        incoming.erase(incoming.begin());
        return true;
    }
    uint8_t side() const override { return 1; }
    std::vector<std::vector<uint8_t>> sent, incoming;
    // The last message of a type; empty when none was sent.
    std::vector<uint8_t> last(uint8_t type) const {
        std::vector<uint8_t> found;
        for (const auto& m : sent) if (m[0] == type) found = m;
        return found;
    }
};

void frame() {
    for (uint32_t line = 0; line < 263; line++) {
        arm7_wm_line(line);
        if (line == 192) arm7_wm_vblank();
    }
}

// Frames until the next answer or notification; its address, consumed as the ARM9 does.
uint32_t next_note(int frames) {
    auto& r = g_replies[10];
    for (int i = 0; r.empty() && i < frames; i++) frame();
    if (r.empty()) return 0;
    const uint32_t at = r.front();
    r.erase(r.begin());
    if (at != kCmd) wr16(at, rd16(at) | 0x8000);
    return at;
}

uint16_t id(uint32_t note) { return rd16(note) & 0x7FFF; }

void test_link() {
    constexpr uint32_t kWork = 0x02100200, kParam = 0x02102000, kInfo = 0x02102100, kRecv = 0x02104000,
                       kData = 0x02106000, kScanBuf = 0x02103000, kGgid = 0x00400123;
    auto owned = std::make_unique<FakeLink>();
    FakeLink& link = *owned;
    wm_link_set(std::move(owned));
    g_replies[10].clear();
    const std::vector<uint8_t> mac = {0, 9, 0xBF, 1, 2, 4};
    std::vector<uint8_t> connect = {2, 0x34, 0x12};
    connect.insert(connect.end(), mac.begin(), mac.end());
    connect.resize(3 + 6 + 24, 0x55);

    // Parent: the beacon carries the game's group and its own information, a child joins, the data
    // of both sides crosses with its port and sequence number, the child leaves.
    wm_send(0, {kWork, kStatus, 0x02100D00, 0});
    expect(next_note(2) == kCmd, "Initialize answered");
    expect((rd8(0x027FFCF9) & 1) == 1, "the two consoles have different addresses");
    for (uint32_t i = 0; i < 0x40; i += 4) wr32(kParam + i, 0);
    wr32(kParam, kInfo), wr16(kParam + 4, 8), wr32(kParam + 8, kGgid), wr16(kParam + 0xC, 0x1234);
    wr16(kParam + 0xE, 1), wr16(kParam + 0x10, 3), wr16(kParam + 0x32, 7);
    wr16(kParam + 0x34, 0x1E4), wr16(kParam + 0x36, 0x78);
    wr32(kInfo, 0x44434241);
    wm_send(7, {kParam});
    next_note(2);
    wm_send(8, {});
    expect(next_note(2) == kCmd && rd16(kCmd + 8) == 0, "PARENT_START");
    frame();
    const std::vector<uint8_t> beacon = link.last(1);
    expect(beacon.size() == 4 + 0xC0 && beacon[3] == 1, "a parent shows itself, entries allowed");
    if (beacon.size() == 4 + 0xC0) {
        const uint8_t* d = beacon.data() + 4;
        expect(d[0x36] == 7 && d[0x44] == 0x23 && d[0x48] == 0x34 && d[0x4A] == 8 && d[0x50] == 'A',
               "the beacon has the channel, the groups and the game's information");
    }
    wm_send(14, {kRecv, 0x400, 0x02105000, 0x200});
    expect(next_note(2) == kCmd && rd16(kCmd + 4) == 10, "MP_START");
    link.incoming.push_back(connect);
    uint32_t n = next_note(2);
    expect(n != 0 && id(n) == 8 && rd16(n + 8) == 7 && rd16(n + 0x10) == 1 && rd8(n + 0xF) == 4,
           "StartParent reports the child, its number and its address");
    expect(link.last(3).size() == 13, "the child is accepted");
    expect(rd16(kStatus + 0x182) == 2 && rd32(kStatus + 0xC) == 1, "WMStatus shows the child and MP");
    link.incoming.push_back(connect);
    frame();
    expect(link.last(4).size() == 3, "a second child is refused");

    wr32(kData, 0x04030201);
    wm_send(15, {kData, 4, 0xFFFF, 14, 2, 0x02001234, 0x77});
    expect((rd16(kCmd) & 0x8000) != 0, "SetMPData frees its command at once");
    n = next_note(2);
    expect(n != 0 && id(n) == 0x81 && rd16(n + 2) == 0 && rd32(n + 0x1C) == 0x02001234 && rd32(n + 0x20) == 0x77,
           "the data counts as sent, with the game's callback");
    const std::vector<uint8_t> data = link.last(6);
    expect(data.size() == 10 && data[3] == 14 && data[6] == 1 && data[9] == 4, "the data crosses the link");
    for (uint8_t i = 0; i < 10; i++) link.incoming.push_back({6, 0x34, 0x12, 13, i, 0, i, 0xEE});
    link.incoming.push_back({6, 0x35, 0x12, 13, 99, 0, 99, 0xEE});  // another session's
    for (uint8_t i = 0; i < 10; i++) {
        n = next_note(2);
        expect(n != 0 && id(n) == 0x82 && rd16(n + 4) == 21 && rd16(n + 6) == 13 && rd16(n + 0x10) == 2 &&
                   rd16(n + 0x12) == 1 && rd16(n + 0x1A) == i && rd8(rd32(n + 0xC)) == i,
               "more data than there are buffers arrives whole and in order");
    }
    expect(next_note(3) == 0, "data of another session is dropped");
    // The engines' own notes: through the same link, kept from the game.
    static std::vector<uint8_t> heard;
    wm_note_set([](const std::vector<uint8_t>& note) { heard = note; });
    link.incoming.push_back({7, 0x35, 0x12, 1});  // another session's
    frame();
    expect(heard.empty(), "a note of another session is dropped");
    link.incoming.push_back({7, 0x34, 0x12, 1, 2, 3});
    expect(next_note(2) == 0 && heard == std::vector<uint8_t>{1, 2, 3}, "a note reaches the engine, not the game");
    wm_note_send({4, 5});
    expect(link.last(7) == std::vector<uint8_t>{7, 0x34, 0x12, 4, 5}, "a note leaves with the session");
    link.incoming.push_back({5, 0x34, 0x12});
    n = next_note(2);
    expect(n != 0 && id(n) == 8 && rd16(n + 8) == 9, "the child left");
    wm_send(15, {kData, 4, 0xFFFF, 14, 2, 0x02001234, 0x77});
    n = next_note(2);
    expect(n != 0 && id(n) == 0x81 && rd16(n + 2) == 7, "data for nobody: NO_CHILD");
    wm_send(2, {});
    next_note(2);

    // Child: the scan finds the parent on its channel only, the connection waits for its word.
    wm_send(0, {kWork, kStatus, 0x02100D00, 0});
    next_note(2);
    link.incoming.push_back(beacon);
    frame();
    auto scan = [&](uint16_t channels) {
        std::memset(g_ram.data() + (kCmd & 0x3FFFFF), 0, 0x100);
        wr16(kCmd, 38), wr16(kCmd + 2, channels), wr32(kCmd + 4, kScanBuf), wr16(kCmd + 8, 0x400), wr16(kCmd + 0xA, 30);
        g_services[10](kCmd, false);
        next_note(20);
        return rd16(kCmd + 8);
    };
    expect(scan(1) == 4, "nobody on channel 1");
    expect(scan(1 << 6) == 5 && rd16(kCmd + 0xE) == 1 && rd32(kCmd + 0x10) == kScanBuf &&
               rd32(kScanBuf + 0x44) == kGgid, "the parent is found on channel 7");
    wm_send(11, {});
    next_note(2);
    wm_send(12, {kScanBuf});
    expect(next_note(2) == 0 && link.last(2).size() == 33, "StartConnect asks the parent");
    link.incoming.push_back({3, 0x34, 0x12, 0, 9, 0xBF, 1, 2, 4, 0xE4, 1, 0x78, 0});
    expect(next_note(2) == kCmd && rd16(kCmd + 2) == 0 && rd16(kCmd + 8) == 7 && rd16(kCmd + 0xA) == 1 && state() == 8,
           "connected as child 1");
    expect(rd16(kStatus + 0x3C) == 0x78 && rd16(kStatus + 0x3E) == 0x1E4 && rd16(kStatus + 0x188) == 1,
           "WMStatus has the sizes of the parent and our number");
    link.sent.clear();
    wm_send(13, {});
    next_note(2);
    expect(link.last(5).size() == 3, "Disconnect tells the parent");
    wm_send(12, {kScanBuf});
    expect(next_note(100) == 0 && next_note(100) == kCmd && rd16(kCmd + 2) == 1, "no word from the parent: failed");

    // A slow connection holds messages back.
    auto slow_owned = std::make_unique<FakeLink>();
    slow_owned->incoming.push_back({9});
    auto slow = wm_link_delayed(std::move(slow_owned), 3);
    std::vector<uint8_t> m;
    expect(!slow->receive(m), "held back");
    wm_link_tick(), wm_link_tick();
    expect(!slow->receive(m), "still held back");
    wm_link_tick();
    expect(slow->receive(m) && m.size() == 1 && m[0] == 9, "then received");
    wm_link_set(nullptr);
}

// A match between two players ends anywhere: the console's memory is replaced by the world the player left
// (savestate.cpp), whose own data is now where the wireless library had its buffers.
void test_forget() {
    constexpr uint32_t kWork = 0x02100200, kParam = 0x02102000, kInfo = 0x02102100, kRecv = 0x02104000;
    auto owned = std::make_unique<FakeLink>();
    FakeLink& link = *owned;
    wm_link_set(std::move(owned));
    g_replies[10].clear();
    wm_send(2, {});
    next_note(2);
    std::vector<uint8_t> before;  // the world: the wireless is off
    StateIo keep(before, false);
    wm_state(keep);
    std::vector<uint8_t> connect = {2, 0x34, 0x12, 0, 9, 0xBF, 1, 2, 4};
    connect.resize(3 + 6 + 24, 0x55);
    wm_send(0, {kWork, kStatus, 0x02100D00, 0});
    next_note(2);
    for (uint32_t i = 0; i < 0x40; i += 4) wr32(kParam + i, 0);
    wr32(kParam, kInfo), wr16(kParam + 4, 8), wr16(kParam + 0xC, 0x1234), wr16(kParam + 0xE, 1);
    wr16(kParam + 0x32, 7), wr16(kParam + 0x34, 0x1E4), wr16(kParam + 0x36, 0x78);
    wm_send(7, {kParam});
    next_note(2);
    wm_send(8, {});
    next_note(2);
    wm_send(14, {kRecv, 0x400, 0x02105000, 0x200});
    next_note(2);
    link.incoming.push_back(connect);
    next_note(2);
    link.incoming.push_back({6, 0x34, 0x12, 13, 0, 0, 1, 0xEE});
    expect(id(next_note(4)) == 0x82, "the two consoles play");
    wm_send(8, {});  // a request still waiting for its answer

    std::memset(g_ram.data(), 0xFF, g_ram.size());  // the world
    StateIo world(before, true);
    wm_state(world);
    arm7_wm_forget();
    g_replies[10].clear();
    link.sent.clear();
    for (uint8_t i = 0; i < 4; i++) link.incoming.push_back({6, 0x34, 0x12, 13, i, 0, i, 0xEE});
    link.incoming.push_back({5, 0x34, 0x12});
    for (int i = 0; i < 20; i++) frame();
    size_t written = 0;
    for (uint8_t b : g_ram) written += b != 0xFF;
    expect(written == 0, "what the other console still sends is not written in the world");
    expect(g_replies[10].empty(), "the world gets no answer of the match");
    expect(link.sent.empty(), "nothing is sent for a console that is gone");
    wm_link_set(nullptr);
}

// A savestate taken while a scan runs, loaded in a game started since: the answer still comes, once,
// after the time that was left, and the game can stop its search.
void test_savestate() {
    g_replies[10].clear();
    wm_send(0, {0, kStatus, 0x02100000, 0});
    wm_wait(1);
    wm_send(10, {0x02103000});
    vblanks(4);
    std::vector<uint8_t> saved;
    StateIo save(saved, false);
    wm_state(save);
    const std::vector<uint8_t> ram = g_ram;
    const int left = wm_wait(60);
    expect(left > 0, "the scan ends");
    wm_send(11, {});
    wm_wait(1);
    wm_send(2, {});
    wm_wait(1);
    vblanks(7);

    for (int time = 0; time < 2; time++) {  // the second time while the first load's answer is under way
        g_ram = ram;
        StateIo load(saved, true);
        wm_state(load);
        expect(load.ok(), "the wireless is read back");
        if (time == 0) vblanks(1);
    }
    expect(wm_wait(60) == left && rd16(kCmd + 8) == 4, "a loaded search ends when it would have");
    expect(wm_wait(60) == -1, "it answers once");
    wm_send(11, {});
    expect(wm_wait(1) == 1 && state() == 2, "and can be stopped");
    saved.resize(saved.size() - 1);
    StateIo cut(saved, true);
    wm_state(cut);
    expect(!cut.ok(), "a state cut short is refused");
    wm_send(2, {});
    vblanks(60);
    g_replies[10].clear();
}

// --- NVRAM and PM -------------------------------------------------------------------------------

constexpr uint32_t kStart = 0x02000000, kEnd = 0x01000000;

// Sends an SPI command as packets of 16 bits; packet 0 holds the opcode in bits 8-15.
uint32_t spi(uint32_t tag, std::initializer_list<uint16_t> packets) {
    uint32_t index = 0;
    for (uint16_t p : packets) {
        uint32_t word = index << 16 | p;
        if (index == 0) word |= kStart;
        if (index + 1 == packets.size()) word |= kEnd;
        g_services[tag](word, false);
        index++;
    }
    auto& r = g_replies[tag];
    expect(r.size() == 1, "one answer per SPI command");
    const uint32_t reply = r.empty() ? 0xFFFFFFFF : r[0];
    r.clear();
    return reply;
}

uint16_t crc16(const uint8_t* data, size_t size) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < size; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}

void test_nvram() {
    for (uint32_t i = 0; i < 0x70; i++) wr8(0x027FFC80 + i, uint8_t(i * 7 + 1));  // user settings
    constexpr uint32_t buf = 0x02110000;
    // READ 0x200 bytes at 0x3FE00 into buf: address 23-16 in packet 0, 15-0, size, buffer.
    uint32_t r = spi(4, {0x2303, 0xFE00, 0x0000, 0x0200, 0x0211, 0x0000});
    expect(r == (0x8000 | 0x23 << 8), "NVRAM READ succeeds, with the opcode in the answer");
    bool same = true;
    for (uint32_t i = 0; i < 0x70; i++) same &= rd8(buf + i) == uint8_t(i * 7 + 1);
    expect(same, "the user settings come from RAM");
    const uint16_t crc = crc16(g_ram.data() + (buf & 0x3FFFFF), 0x70);
    expect(rd16(buf + 0x72) == crc && rd16(buf + 0x172) == crc, "both copies carry a valid CRC16");
    expect(rd8(buf + 0x70) == 0 && rd8(buf + 0x170) == 1, "update counters 0 and 1");
    r = spi(4, {0x2300, 0x0020, 0x0000, 0x0002, 0x0211, 0x0000});
    expect(r == (0x8000 | 0x23 << 8) && rd16(buf) == 0x3FE00 / 8, "the header locates the user settings");
    // The access point slots are erased.
    spi(4, {0x2303, 0xFA00, 0x0000, 0x0010, 0x0211, 0x0000});
    expect(rd32(buf) == 0xFFFFFFFF, "access point settings erased");

    // A page write needs WREN, lands, and clears WEL; RDSR reports WEL.
    for (uint32_t i = 0; i < 0x10; i++) wr8(0x02120000 + i, uint8_t(0xA0 + i));
    spi(4, {0x2503, 0xFA00, 0x0010, 0x0212, 0x0000});  // without WREN: ignored
    spi(4, {0x2303, 0xFA00, 0x0000, 0x0010, 0x0211, 0x0000});
    expect(rd8(buf) == 0xFF, "a write without WREN changes nothing");
    expect(spi(4, {0x2000}) == (0x8000 | 0x20 << 8), "WREN succeeds");
    spi(4, {0x2202, 0x1200, 0x0000});  // RDSR into 0x02120000
    expect(rd8(0x02120000) == 0x02, "RDSR shows WEL after WREN");
    wr8(0x02120000, 0xA0);
    spi(4, {0x2503, 0xFA00, 0x0010, 0x0212, 0x0000});
    spi(4, {0x2303, 0xFA00, 0x0000, 0x0010, 0x0211, 0x0000});
    expect(rd8(buf) == 0xA0 && rd8(buf + 15) == 0xAF, "PW writes the page");
    spi(4, {0x2202, 0x1200, 0x0000});
    expect(rd8(0x02120000) == 0x00, "WEL clears after a write");
    // Out of range and unknown commands fail.
    expect((spi(4, {0x2304, 0x0000, 0x0000, 0x0010, 0x0211, 0x0000}) & 0xFF) != 0, "READ past the end fails");
    expect((spi(4, {0x7F00}) & 0xFF) != 0, "unknown opcode fails");
}

void test_pm() {
    // PMi_CommonCallback reads the command from bits 8-14 and the result from bits 0-7.
    expect(spi(8, {0x6100, 0x0003}) == (0x61 << 8), "PM utility command succeeds");
    expect(spi(8, {0x6000}) == (0x60 << 8), "PM sync succeeds");
}

}  // namespace

int main() {
    map_ram();
    arm7_wm_init();
    arm7_nvram_init();
    arm7_pm_init();
    test_wm();
    test_savestate();
    test_link();
    test_forget();
    test_nvram();
    test_pm();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
