// High-level ARM7 wireless manager (WM), reached through PXI tag 10.
//
// Protocol of the NitroSDK WM library, ARM9 side:
//   - WM_Init hands the library a system buffer: WMArm9Buf, then WMArm7Buf (the ARM7's own
//     work area), WMStatus (shared state, u16 state at +0) and two 0x100-byte FIFO buffers.
//     It only goes on if the ARM7 registered tag 10.
//   - Each request is a 0x100-byte command buffer: u16 API id at +0, u32 arguments from +4.
//     The ARM9 sends its address on tag 10 and does not reuse it before the ARM7 answers.
//   - The ARM7 answers by writing a WMCallback over that same buffer (u16 API id, u16 error
//     code, then fields that depend on the API) and sending its address back on tag 10.
//     The ARM9 calls the callback registered for the API id, then sets bit 15 of the API id
//     to mark the buffer free. Later notifications of a running command (a child
//     connecting, MP data) come through the ARM7->ARM9 FIFO buffer instead.
//   - Commands check WMStatus.state themselves before being sent, so the ARM7 must keep it
//     up to date: READY -> Enable -> STOP -> PowerOn -> IDLE (Initialize does all three),
//     then IDLE <-> PARENT / SCAN / CHILD / MP_* as sessions start and end.
//
// Without a link (wm_link.h), there is no other console. The service answers as a DS alone in a room:
// power and configuration commands succeed, a parent starts and nobody joins, every scan
// ends with "parent not found" after its scan time, and connecting to anyone fails. Games
// then show their own "nobody found" / "could not connect" screens and stay cancellable.
//
// With a link, another instance of the game is in the room and the two play the cartridge's own
// two-console modes: a parent's beacon is found by the other's scan, a child connects, and the MP
// data of each port reaches the other side ("With a partner" below, docs/online/VERSUS.md). The
// link is ordered and loses nothing, so data counts as sent as soon as it is handed over.
//
// Answers are queued and sent at the next V-Blanks, never from inside the request, as the
// ARM7 does: a callback that issues the next request (scan again, end, reset) then runs
// after the current one returned. The queue is part of savestates: a scan answers seconds after
// its request, and a game loaded without that answer would search forever.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <utility>
#include <vector>

#include "pxi.h"
#include "runtime.h"
#include "wm_link.h"

namespace ntr {

namespace {

constexpr uint32_t kWmTag = 10;

// WMApiid
enum Api : uint16_t {
    kInitialize = 0, kReset = 1, kEnd = 2, kEnable = 3, kDisable = 4, kPowerOn = 5, kPowerOff = 6,
    kSetParentParam = 7, kStartParent = 8, kEndParent = 9, kStartScan = 10, kEndScan = 11,
    kStartConnect = 12, kDisconnect = 13, kStartMp = 14, kSetMpData = 15, kEndMp = 16,
    kStartDcf = 17, kSetDcfData = 18, kEndDcf = 19, kMeasureChannel = 30, kStartScanEx = 38,
};

// WMErrCode
constexpr uint16_t kSuccess = 0;
constexpr uint16_t kFailed = 1;
constexpr uint16_t kNoChild = 7;

// WMState (WMStatus.state)
enum State : uint16_t {
    kReady = 0, kStop = 1, kIdle = 2, kScan = 5, kParent = 7, kChild = 8, kMpParent = 9, kMpChild = 10,
};

// WMStateCode, in the callbacks of commands that report progress
constexpr uint16_t kParentStart = 0;
constexpr uint16_t kParentNotFound = 4;
constexpr uint16_t kMpStart = 10;

// Offsets in the callbacks (WMCallback and its variants).
constexpr uint32_t kCbErrcode = 2;
constexpr uint32_t kCbState = 8;            // StartParent, StartScan(Ex), StartConnect
constexpr uint32_t kCbMpState = 4;          // StartMP
constexpr uint32_t kCbScanExChannels = 0xA; // StartScanEx: channel list scanned
constexpr uint32_t kCbScanExCount = 0xE;    // StartScanEx: number of parents found
constexpr uint32_t kCbMeasureChannel = 8;   // MeasureChannel: channel, then busy ratio
constexpr uint32_t kCbMeasureBusy = 0xA;

constexpr uint32_t kFramesPerSecond = 60;

// WM_GetAllowedChannel reads the channels the ARM7 allows (bit n = channel n + 1) from shared
// memory, next to the MAC address. With none, games give up before scanning or hosting.
constexpr uint32_t kAllowedChannelsAddr = 0x027FFCFA;
constexpr uint16_t kAllowedChannels = 0x1FFF;  // channels 1-13

struct Answer {
    uint64_t due_frame;
    uint32_t buffer;
};

uint32_t g_status = 0;  // WMStatus, given by Initialize and Enable
uint64_t g_frame = 0;
std::deque<Answer> g_answers;

uint32_t arg(uint32_t buffer, uint32_t n) { return rd32(buffer + 4 + n * 4); }

void set_state(uint16_t state) {
    if (g_status != 0) wr16(g_status, state);
}

uint16_t state() { return g_status != 0 ? rd16(g_status) : uint16_t(kReady); }

// Sends the answer written in `buffer` after `frames` V-Blanks (at least one), keeping
// answers in request order.
void answer(uint32_t buffer, uint16_t errcode, uint32_t frames = 1) {
    wr16(buffer + kCbErrcode, errcode);
    wr16(buffer + 4, 0);  // wlCmdID
    wr16(buffer + 6, 0);  // wlResult
    uint64_t due = g_frame + (frames == 0 ? 1 : frames);
    if (!g_answers.empty() && g_answers.back().due_frame > due) due = g_answers.back().due_frame;
    g_answers.push_back({due, buffer});
}

// Frames a scan of `channels` channels lasts, `ms_per_channel` each (0 = the SDK default).
uint32_t scan_frames(uint32_t channels, uint32_t ms_per_channel) {
    if (ms_per_channel == 0) ms_per_channel = 200;
    if (channels == 0) channels = 1;
    return (channels * ms_per_channel * kFramesPerSecond + 999) / 1000;
}

// --- With a partner ----------------------------------------------------------------------------

// Notifications of the ARM7 use the same callback layouts, with these ids of their own.
constexpr uint16_t kIdPortSend = 0x81, kIdPortRecv = 0x82;
constexpr uint16_t kConsumed = 0x8000;  // set in a buffer's id by its receiver, once done with it

// WMStateCode
constexpr uint16_t kParentFound = 5, kConnected = 7, kDisconnected = 9, kPortSend = 20, kPortRecv = 21;

// WMStatus fields the ARM9 library reads.
constexpr uint32_t kStMpFlag = 0x0C, kStMpSendSize = 0x3C, kStMpRecvSize = 0x3E, kStMpRecvBufSize = 0x72,
                   kStLinkLevel = 0xBC, kStChildMpAllowed = 0xC6, kStMaxEntry = 0xF8, kStChildBitmap = 0x182,
                   kStMpReadyBitmap = 0x186, kStAid = 0x188;

constexpr uint32_t kMacAddr = 0x027FFCF4;
constexpr uint32_t kBssDescSize = 0xC0;
constexpr uint32_t kMaxPayload = 0x200;  // WM_SIZE_MP_DATA_MAX
constexpr uint16_t kChildAid = 1;        // the link joins two consoles: one parent, one child
constexpr uint64_t kBeaconFrames = 8;    // a parent shows itself this often...
constexpr uint64_t kBeaconLife = 60;     // ...and is forgotten after this long without a word
constexpr uint64_t kConnectFrames = 180;

// Messages on the link: type, u16 session (the parent's temporary group id), then the fields.
enum Message : uint8_t {
    kMsgBeacon = 1,  // u8 entry allowed, the parent's WMBssDesc
    kMsgConnect,     // child: mac[6], ssid[24]
    kMsgAccept,      // parent: mac[6], u16 parent size, u16 child size
    kMsgRefuse,
    kMsgLeave,       // either side: the session is over
    kMsgData,        // u8 port, u16 sequence number, payload
    kMsgNote,        // between the engines (wm_note_send)
};

struct Bytes {
    std::vector<uint8_t> v;
    explicit Bytes(Message type, uint16_t session) { u8(type), u16(session); }
    void u8(uint8_t x) { v.push_back(x); }
    void u16(uint16_t x) { u8(uint8_t(x)), u8(uint8_t(x >> 8)); }
    void guest(uint32_t at, uint32_t size) { for (uint32_t i = 0; i < size; i++) u8(rd8(at + i)); }
};

struct Partner {
    // Parent
    bool hosting = false, entry = false;
    std::vector<uint8_t> desc;  // our beacon: WMBssDesc
    uint64_t next_beacon = 0;
    // Child
    std::vector<uint8_t> found;  // the parent last heard
    bool found_entry = false;
    uint64_t found_frame = 0;
    uint32_t connecting = 0;  // the StartConnect buffer waiting for its answer
    uint64_t connect_until = 0;
    // Both
    uint16_t session = 0, parent_size = 0, child_size = 0, sequence = 0;
    bool connected = false, mp = false;
    std::deque<std::vector<uint8_t>> data;  // received before our own MP started, or waiting for a buffer
    std::deque<std::vector<uint8_t>> notes;  // other notifications, in order
    uint32_t work = 0;       // WMArm7Buf, the ARM7's own area: our notification buffers
    uint32_t recv = 0, recv_size = 0;  // StartMP's receive buffer
    uint32_t next_slot = 0;
    uint64_t data_from = 0;  // MP data waits until the game has heard that its MP started
};
Partner g_partner;

constexpr uint32_t kNoteSize = 0x80;                 // the largest notification takes 0x4C bytes
constexpr uint32_t kNotes = 0x300 / kNoteSize;       // WMArm7Buf is 0x300 bytes long

uint16_t field16(const std::vector<uint8_t>& m, size_t at) { return uint16_t(m[at] | m[at + 1] << 8); }
void put16(std::vector<uint8_t>& m, size_t at, uint16_t x) { m[at] = uint8_t(x), m[at + 1] = uint8_t(x >> 8); }
void put32(std::vector<uint8_t>& m, size_t at, uint32_t x) { put16(m, at, uint16_t(x)), put16(m, at + 2, uint16_t(x >> 16)); }

bool log_partner() {  // NTR_LOG_WM: what crosses the link
    static const bool on = std::getenv("NTR_LOG_WM") != nullptr;
    return on;
}

WmNote g_note_heard = nullptr;

void link_send(const Bytes& b) {
    if (WmLink* link = wm_link()) link->send(b.v);
}

std::vector<uint8_t> note(uint16_t id) {
    std::vector<uint8_t> n(kNoteSize);
    put16(n, 0, id);
    return n;
}

void session_status() {
    if (g_status == 0) return;
    const Partner& p = g_partner;
    wr16(g_status + kStChildBitmap, p.hosting && p.connected ? 1u << kChildAid : 0);
    wr16(g_status + kStMpReadyBitmap, p.hosting && p.connected && p.mp ? 1u << kChildAid : 0);
    wr16(g_status + kStAid, !p.hosting && p.connected ? kChildAid : 0);
    wr16(g_status + kStChildMpAllowed, !p.hosting && p.connected ? 1 : 0);
    wr16(g_status + kStLinkLevel, p.connected ? 3 : 0);
    wr16(g_status + kStMpSendSize, p.hosting ? p.parent_size : p.child_size);
    wr16(g_status + kStMpRecvSize, p.hosting ? p.child_size : p.parent_size);
    wr32(g_status + kStMpFlag, p.mp ? 1 : 0);
}

// The child came or went, as the parent hears it (WMStartParentCallback); the parent went, as the
// child hears it (WMStartConnectCallback).
void note_connection(uint16_t state, const uint8_t* mac, const uint8_t* ssid) {
    Partner& p = g_partner;
    std::vector<uint8_t> n = note(p.hosting ? kStartParent : kStartConnect);
    put16(n, 8, state);
    const size_t mac_at = p.hosting ? 0xA : 0x10;
    for (int i = 0; mac && i < 6; i++) n[mac_at + i] = mac[i];
    if (p.hosting) {
        put16(n, 0x10, kChildAid);
        for (int i = 0; ssid && i < 24; i++) n[0x14 + i] = ssid[i];
        put16(n, 0x2C, p.parent_size), put16(n, 0x2E, p.child_size);
    } else {
        put16(n, 0xA, kChildAid);
        put16(n, 0x16, p.parent_size), put16(n, 0x18, p.child_size);
    }
    p.notes.push_back(std::move(n));
}

// The session is over on this side; `tell` lets the other side know.
void leave_session(bool tell) {
    Partner& p = g_partner;
    if (tell && (p.connected || p.connecting != 0)) link_send(Bytes(kMsgLeave, p.session));
    p.connected = false;
    p.connecting = 0;
    p.data.clear();
}

void start_hosting(uint32_t param) {  // WMParentParam
    Partner& p = g_partner;
    p.desc.assign(kBssDescSize, 0);
    auto& d = p.desc;
    const uint32_t info = rd32(param);
    const uint16_t length = std::min<uint16_t>(rd16(param + 4), 0x70);
    p.entry = rd16(param + 0xE) != 0;
    p.session = rd16(param + 0xC);
    p.parent_size = rd16(param + 0x34);
    p.child_size = rd16(param + 0x36);
    put16(d, 0, kBssDescSize / 2);
    put16(d, 2, 0x100 | 0x30);  // signal strength
    for (uint32_t i = 0; i < 6; i++) d[4 + i] = rd8(kMacAddr + i);
    put16(d, 0xA, 32);
    put32(d, 0xC, rd32(param + 8));      // the SSID starts with the game group id
    put16(d, 0x10, p.session);
    put16(d, 0x2C, 0x21), put16(d, 0x2E, 3), put16(d, 0x30, 3);
    put16(d, 0x32, rd16(param + 0x18));  // beacon period
    put16(d, 0x36, rd16(param + 0x32));  // channel
    put16(d, 0x3C, uint16_t(0x10 + length));
    put16(d, 0x40, 1);                   // WMGameInfo: magic, version 0, platform DS
    put32(d, 0x44, rd32(param + 8));
    put16(d, 0x48, p.session);
    d[0x4A] = uint8_t(length);
    d[0x4B] = uint8_t((p.entry ? 1 : 0) | (rd16(param + 0x12) ? 2 : 0) | (rd16(param + 0x14) ? 4 : 0) |
                      (rd16(param + 0x16) ? 8 : 0));
    put16(d, 0x4C, p.parent_size), put16(d, 0x4E, p.child_size);
    for (uint32_t i = 0; i < length; i++) d[0x50 + i] = rd8(info + i);
    if (g_status != 0) wr16(g_status + kStMaxEntry, rd16(param + 0x10));
}

void write_guest(uint32_t to, const std::vector<uint8_t>& from, size_t at = 0) {
    guest_copy_in(to, from.data() + at, uint32_t(from.size() - at));
}

// A parent was heard not long ago on one of `channels`.
bool parent_heard(uint32_t channels) {
    const Partner& p = g_partner;
    if (p.found.empty() || g_frame - p.found_frame > kBeaconLife || !p.found_entry) return false;
    const uint32_t channel = field16(p.found, 0x36);
    return channel >= 1 && channel <= 16 && (channels >> (channel - 1) & 1);
}

// The commands a partner changes. False: answer as a DS alone.
bool partner_command(uint16_t api, uint32_t buffer) {
    Partner& p = g_partner;
    switch (api) {
    case kInitialize: {
        p = Partner{};
        p.work = arg(buffer, 0);
        for (uint32_t i = 0; i < kNotes; i++) wr16(p.work + i * kNoteSize, kConsumed);
        const uint8_t last = uint8_t(rd8(kMacAddr + 5) & 0xFE) | (wm_link()->side() & 1);
        wr8(kMacAddr + 5, last);  // two consoles never share an address
        return false;
    }
    case kEnd: case kReset:
        leave_session(true);
        p.hosting = p.mp = false;
        session_status();
        if (api == kEnd) p.work = 0;
        return false;
    case kSetParentParam: start_hosting(arg(buffer, 0)); return false;
    case kStartParent:
        p.hosting = true;
        p.next_beacon = 0;
        session_status();
        return false;
    case kEndParent: case kDisconnect:
        leave_session(true);
        p.hosting = p.mp = false;
        session_status();
        return false;
    case kStartScanEx: {
        const uint16_t channels = rd16(buffer + 2);
        const uint32_t to = rd32(buffer + 4);
        if (!parent_heard(channels) || rd16(buffer + 8) < kBssDescSize) return false;
        write_guest(to, p.found);
        set_state(kScan);
        answer(buffer, kSuccess, 2);
        wr16(buffer + kCbState, kParentFound);
        wr16(buffer + kCbScanExChannels, channels);
        wr16(buffer + kCbScanExCount, 1);
        wr32(buffer + 0x10, to);
        wr16(buffer + 0x50, 3);
        return true;
    }
    case kStartConnect: {
        const uint32_t desc = arg(buffer, 0);
        if (p.found.empty()) return false;
        p.hosting = false;
        p.session = rd16(desc + 0x48);
        p.connecting = buffer;
        p.connect_until = g_frame + kConnectFrames;
        Bytes b(kMsgConnect, p.session);
        b.guest(kMacAddr, 6);
        b.guest(buffer + 8, 24);
        link_send(b);
        return true;
    }
    case kStartMp:
        p.recv = arg(buffer, 0);
        p.recv_size = arg(buffer, 1) * 2;  // two halves
        p.next_slot = 0;
        p.mp = true;
        p.data_from = g_frame + 2;
        session_status();
        wr16(g_status + kStMpRecvBufSize, uint16_t(p.recv_size / 2));
        return false;
    case kEndMp:
        p.mp = false;
        session_status();
        return false;
    case kSetMpData: {
        const uint32_t data = arg(buffer, 0), size = arg(buffer, 1), dest = arg(buffer, 2), port = arg(buffer, 3);
        const uint32_t callback = arg(buffer, 5), user = arg(buffer, 6);
        const bool sent = p.connected && p.mp && size <= kMaxPayload;
        std::vector<uint8_t> n = note(kIdPortSend);
        put16(n, 2, sent ? kSuccess : kNoChild);
        put16(n, 8, kPortSend);
        put16(n, 0xA, uint16_t(port));
        put16(n, 0xC, uint16_t(dest));
        put16(n, 0xE, sent ? 0 : uint16_t(dest));
        put16(n, 0x10, sent ? uint16_t(dest) : 0);
        put32(n, 0x14, data);
        put16(n, 0x18, uint16_t(size));
        put16(n, 0x1A, p.sequence);
        put32(n, 0x1C, callback), put32(n, 0x20, user);
        p.notes.push_back(std::move(n));
        if (sent) {
            Bytes b(kMsgData, p.session);
            b.u8(uint8_t(port)), b.u16(p.sequence), b.guest(data, size);
            link_send(b);
            if (WmTap tap = wm_tap()) {
                std::vector<uint8_t> payload(size);
                for (uint32_t i = 0; i < size; i++) payload[i] = rd8(data + i);
                tap(true, payload.data(), payload.size());
            }
        }
        if (log_partner()) NTR_LOG("[wm] frame %llu: send port %u size %u to %04X %s, seq %u\n",
                                   (unsigned long long)g_frame, port, size, dest, sent ? "ok" : "nobody", p.sequence);
        p.sequence += 2;
        wr16(buffer, api | kConsumed);  // the notification is the answer; the command's buffer is free
        return true;
    }
    default: return false;
    }
}

void partner_message(const std::vector<uint8_t>& m) {
    Partner& p = g_partner;
    if (m.size() < 3) return;
    const uint16_t session = field16(m, 1);
    switch (m[0]) {
    case kMsgBeacon:
        if (m.size() != 4 + kBssDescSize) return;
        p.found_entry = m[3] != 0;
        p.found.assign(m.begin() + 4, m.end());
        p.found_frame = g_frame;
        return;
    case kMsgConnect: {
        if (m.size() != 3 + 6 + 24) return;
        if (!p.hosting || !p.entry || p.connected || session != p.session) {
            link_send(Bytes(kMsgRefuse, session));
            return;
        }
        p.connected = true;
        session_status();
        Bytes b(kMsgAccept, session);
        b.guest(kMacAddr, 6);
        b.u16(p.parent_size), b.u16(p.child_size);
        link_send(b);
        note_connection(kConnected, m.data() + 3, m.data() + 9);
        NTR_LOG("[wm] a partner joined\n");
        return;
    }
    case kMsgAccept: case kMsgRefuse: {
        if (p.connecting == 0 || session != p.session) return;
        const uint32_t buffer = std::exchange(p.connecting, 0);
        if (m[0] == kMsgRefuse || m.size() != 3 + 6 + 4) {
            answer(buffer, kFailed);
            return;
        }
        p.parent_size = field16(m, 9), p.child_size = field16(m, 11);
        p.connected = true;
        set_state(kChild);
        session_status();
        answer(buffer, kSuccess);
        wr16(buffer + kCbState, kConnected);
        wr16(buffer + 0xA, kChildAid);
        wr16(buffer + 0xC, 0);
        for (uint32_t i = 0; i < 6; i++) wr8(buffer + 0x10 + i, m[3 + i]);
        wr16(buffer + 0x16, p.parent_size), wr16(buffer + 0x18, p.child_size);
        NTR_LOG("[wm] joined the partner\n");
        return;
    }
    case kMsgLeave:
        if (!p.connected || session != p.session) return;
        note_connection(kDisconnected, nullptr, nullptr);
        leave_session(false);
        session_status();
        NTR_LOG("[wm] the partner left\n");
        return;
    case kMsgData:
        if (p.connected && session == p.session && m.size() > 6 && m.size() <= 6 + kMaxPayload) p.data.push_back(m);
        return;
    case kMsgNote:
        if (p.connected && session == p.session && g_note_heard) g_note_heard({m.begin() + 3, m.end()});
        return;
    default: return;
    }
}

// Hands over what waits, as many notifications as there are free buffers.
void partner_deliver() {
    Partner& p = g_partner;
    if (p.work == 0) return;
    while (!p.notes.empty() || (p.mp && g_frame >= p.data_from && !p.data.empty())) {
        const uint32_t to = p.work + p.next_slot * kNoteSize;
        if (!(rd16(to) & kConsumed)) return;
        if (!p.notes.empty()) {
            write_guest(to, p.notes.front());
            p.notes.pop_front();
        } else {
            // The payload waits in the game's receive buffer until the notification is consumed.
            const std::vector<uint8_t>& m = p.data.front();
            const uint32_t size = uint32_t(m.size() - 6);
            const uint32_t slots = p.recv_size / kMaxPayload;
            const uint32_t at = p.recv + (slots > 1 ? p.next_slot % slots * kMaxPayload : 0);
            if (slots < kNotes) {  // a small buffer holds fewer payloads than there are notifications
                for (uint32_t i = 0; i < kNotes; i++) {
                    if (i % std::max(slots, 1u) == p.next_slot % std::max(slots, 1u) &&
                        !(rd16(p.work + i * kNoteSize) & kConsumed)) return;
                }
            }
            if (size > p.recv_size) {
                p.data.pop_front();
                continue;
            }
            write_guest(at, m, 6);
            if (WmTap tap = wm_tap()) tap(false, m.data() + 6, size);
            std::vector<uint8_t> n = note(kIdPortRecv);
            put16(n, 4, kPortRecv);
            put16(n, 6, m[3]);
            put32(n, 8, p.recv);
            put32(n, 0xC, at);
            put16(n, 0x10, uint16_t(size));
            put16(n, 0x12, p.hosting ? kChildAid : 0);
            put16(n, 0x1A, field16(m, 4));
            put16(n, 0x20, p.hosting ? 0 : kChildAid);
            if (log_partner()) NTR_LOG("[wm] frame %llu: receive port %u size %u seq %u\n",
                                       (unsigned long long)g_frame, m[3], size, field16(m, 4));
            write_guest(to, n);
            p.data.pop_front();
        }
        p.next_slot = (p.next_slot + 1) % kNotes;
        pxi_reply(kWmTag, to);
    }
}

// Once per frame.
void partner_vblank() {
    Partner& p = g_partner;
    if (p.hosting && g_status != 0 && g_frame >= p.next_beacon) {
        p.next_beacon = g_frame + kBeaconFrames;
        Bytes b(kMsgBeacon, p.session);
        b.u8(p.entry && !p.connected ? 1 : 0);
        b.v.insert(b.v.end(), p.desc.begin(), p.desc.end());
        link_send(b);
    }
    if (p.connecting != 0 && g_frame >= p.connect_until) answer(std::exchange(p.connecting, 0), kFailed);
}

// -----------------------------------------------------------------------------------------------

uint32_t popcount16(uint32_t bits) {
    uint32_t n = 0;
    for (bits &= 0xFFFF; bits; bits &= bits - 1) n++;
    return n;
}

void on_command(uint32_t buffer) {
    const uint16_t api = rd16(buffer);
    const uint16_t before = state();
    if (wm_link() != nullptr && partner_command(api, buffer)) return;
    switch (api) {
    case kInitialize:  // Enable + PowerOn
    case kEnable:
        g_status = arg(buffer, 1);
        wr16(kAllowedChannelsAddr, kAllowedChannels);
        set_state(api == kInitialize ? kIdle : kStop);
        answer(buffer, kSuccess);
        break;
    case kPowerOn: set_state(kIdle); answer(buffer, kSuccess); break;
    case kPowerOff: set_state(kStop); answer(buffer, kSuccess); break;
    case kDisable: case kEnd:
        set_state(kReady);
        g_status = 0;  // the ARM9 may free the system buffer once it has the answer
        answer(buffer, kSuccess);
        break;
    case kReset: set_state(kIdle); answer(buffer, kSuccess); break;

    // Parent side. No partner: the parent starts and no child ever connects.
    case kStartParent:
        set_state(kParent);
        wr16(buffer + kCbState, kParentStart);
        answer(buffer, kSuccess);
        break;
    case kEndParent: set_state(kIdle); answer(buffer, kSuccess); break;
    case kStartMp:
        set_state(before == kChild ? kMpChild : kMpParent);
        answer(buffer, kSuccess);
        wr16(buffer + kCbMpState, kMpStart);  // over wlCmdID: this callback has no such field
        break;
    case kEndMp: set_state(before == kMpChild ? kChild : kParent); answer(buffer, kSuccess); break;
    case kSetMpData: answer(buffer, kNoChild); break;

    // Child side. No partner: scans find nobody once their time is up, connections fail.
    case kStartScan: {  // one channel, with the SDK's default scan time
        set_state(kScan);
        wr16(buffer + kCbState, kParentNotFound);
        answer(buffer, kSuccess, scan_frames(1, 0));
        break;
    }
    case kStartScanEx: {  // u16 channelList at +2, u16 maxChannelTime at +0xA
        const uint16_t channels = rd16(buffer + 2);
        const uint32_t frames = scan_frames(popcount16(channels), rd16(buffer + 0xA));
        set_state(kScan);
        wr16(buffer + kCbState, kParentNotFound);
        wr16(buffer + kCbScanExChannels, channels);
        wr16(buffer + kCbScanExCount, 0);
        answer(buffer, kSuccess, frames);
        break;
    }
    case kEndScan: set_state(kIdle); answer(buffer, kSuccess); break;
    case kStartConnect: case kStartDcf: answer(buffer, kFailed); break;
    case kDisconnect: case kEndDcf: set_state(kIdle); answer(buffer, kSuccess); break;
    case kSetDcfData: answer(buffer, kFailed); break;

    case kMeasureChannel: {  // u16 ccaMode, edThreshold, channel, measureTime: the air is free
        const uint16_t channel = rd16(buffer + 6);
        wr16(buffer + kCbMeasureChannel, uint16_t(channel));
        wr16(buffer + kCbMeasureBusy, 0);
        answer(buffer, kSuccess);
        break;
    }

    // Settings (parent parameters, game info, WEP keys, life time, beacon period...)
    // only change what a radio would send.
    default: {
        static LogCap cap;
        if (cap.allow("[wm]", "unhandled api")) NTR_LOG("[wm] api %u: accepted, nothing to do\n", api);
        answer(buffer, kSuccess);
        break;
    }
    }
    // Scans repeat for as long as a game searches: only state changes are worth a line.
    static const bool log_wm = std::getenv("NTR_LOG_WM") != nullptr;
    if (state() != before || log_wm) NTR_LOG("[wm] api %u: state %u -> %u\n", api, before, state());
}

}  // namespace

void wm_note_send(const std::vector<uint8_t>& note) {
    const Partner& p = g_partner;
    if (!p.connected) return;
    Bytes b(kMsgNote, p.session);
    for (uint8_t x : note) b.u8(x);
    link_send(b);
}
void wm_note_set(WmNote heard) { g_note_heard = heard; }

void arm7_wm_init() {
    pxi_register_service(kWmTag, [](uint32_t data, bool err) {
        if (err) return;
        on_command(data);
    });
    // Tests: two games of this machine in the same room, NTR_WM_LINK=<my port>:<the other's port>,
    // NTR_WM_LINK_DELAY=<frames> for a slow connection.
    if (const char* spec = std::getenv("NTR_WM_LINK"); spec != nullptr && *spec != '\0') {
        const char* delay = std::getenv("NTR_WM_LINK_DELAY");
        wm_link_set(wm_link_delayed(wm_link_local(spec), delay ? uint32_t(std::atoi(delay)) : 0));
        NTR_LOG("[wm] link %s: %s\n", spec, wm_link() ? "open" : "unavailable");
    }
}

// With a partner the answers leave in the middle of the frame. The game's net step runs right after
// the V-Blank and reads its state, then its « MP started » flag, on both sides of a call: an answer
// that comes in between reads as a lost connection (0x0209FFB0 on IE2 FR). The real wireless chip
// answers at any time; here every answer came exactly there.
constexpr uint32_t kAnswerLine = 104;

void send_due_answers() {
    while (!g_answers.empty() && g_answers.front().due_frame <= g_frame) {
        pxi_reply(kWmTag, g_answers.front().buffer);
        g_answers.pop_front();
    }
}

void arm7_wm_vblank() {
    g_frame++;
    if (wm_link() == nullptr) return send_due_answers();
    wm_link_tick();
    partner_vblank();
}

void arm7_wm_forget() {
    // The buffers the link writes into were in the memory that is gone. The status and the answers
    // under way are those of the state just loaded (wm_state).
    g_partner = {};
}

// What the wireless owes the game: the address of its status, and the answers still to come, each
// with the V-Blanks left until it leaves.
void wm_state(StateIo& io) {
    io.section("WM  ");
    io.value(g_status);
    uint32_t count = uint32_t(g_answers.size());
    io.value(count);
    if (io.loading()) g_answers.clear();
    for (uint32_t i = 0; i < count && io.ok(); i++) {
        uint32_t left = 0, buffer = 0;
        if (!io.loading()) {
            left = uint32_t(g_answers[i].due_frame > g_frame ? g_answers[i].due_frame - g_frame : 0);
            buffer = g_answers[i].buffer;
        }
        io.value(left);
        io.value(buffer);
        if (io.loading() && io.ok()) g_answers.push_back({g_frame + left, buffer});
    }
}

// Several times per frame, so that data and its answer can cross within one.
void arm7_wm_line(uint32_t line) {
    if (line % 16 != 8 || wm_link() == nullptr) return;
    std::vector<uint8_t> m;
    while (wm_link()->receive(m)) partner_message(m);
    if (line == kAnswerLine) send_due_answers();
    partner_deliver();
}

}  // namespace ntr
