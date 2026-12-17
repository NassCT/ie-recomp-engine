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
// There is no radio and no other console. The service answers as a DS alone in a room:
// power and configuration commands succeed, a parent starts and nobody joins, every scan
// ends with "parent not found" after its scan time, and connecting to anyone fails. Games
// then show their own "nobody found" / "could not connect" screens and stay cancellable.
// Real local play would replace the decisions marked "no partner" below with a link to
// another instance (docs decision 0007); the protocol side stays as it is.
//
// Answers are queued and sent at the next V-Blanks, never from inside the request, as the
// ARM7 does: a callback that issues the next request (scan again, end, reset) then runs
// after the current one returned. The queue is not part of savestates; a state saved in
// the one frame where an answer is pending loses that answer.
#include <cstdint>
#include <cstdlib>
#include <deque>

#include "pxi.h"
#include "runtime.h"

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

uint32_t popcount16(uint32_t bits) {
    uint32_t n = 0;
    for (bits &= 0xFFFF; bits; bits &= bits - 1) n++;
    return n;
}

void on_command(uint32_t buffer) {
    const uint16_t api = rd16(buffer);
    const uint16_t before = state();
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

void arm7_wm_init() {
    pxi_register_service(kWmTag, [](uint32_t data, bool err) {
        if (err) return;
        on_command(data);
    });
}

// Sends the answers that are due.
void arm7_wm_vblank() {
    g_frame++;
    while (!g_answers.empty() && g_answers.front().due_frame <= g_frame) {
        pxi_reply(kWmTag, g_answers.front().buffer);
        g_answers.pop_front();
    }
}

}  // namespace ntr
