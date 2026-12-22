// High-level ARM7 real-time clock, reached through PXI tag 5.
//
// RTCi_SendPxiCommand puts the command number in bits 8-14 of the PXI word. For the read
// commands the ARM7 stores the clock registers in shared main memory and answers with
// (command << 8) | status, status 0 meaning success. RTCi_CallbackFromPxi then decodes:
//   0x02FFFDE8  date word: BCD year since 2000 (bits 0-7), month (8-12), day (16-21),
//               weekday (24-26; the SDK derives its own from the date anyway)
//   0x02FFFDEC  time word: BCD hour (bits 0-5, 24-hour), minute (8-14), second (16-22)
// Supported: 0x10 = date and time, 0x11 = date, 0x12 = time. Any other command (status,
// alarm, write) gets a success reply and changes nothing.
//
// The clock's origin is the host local time at boot, or NTR_RTC="YYYY-MM-DD HH:MM:SS", or
// the origin stored in a session recording. From there it follows emulated time only, so
// a run is fully determined by its origin and its input.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <string>

#include "pxi.h"
#include "runtime.h"

namespace ntr {

namespace {

constexpr uint32_t kPxiTagRtc = 5;
constexpr uint32_t kDateWordAddr = 0x02FFFDE8;
constexpr uint32_t kTimeWordAddr = 0x02FFFDEC;
constexpr uint64_t kArm9CyclesPerSecond = 33513982;

constexpr uint32_t kCmdDateTime = 0x10;
constexpr uint32_t kCmdDate = 0x11;
constexpr uint32_t kCmdTime = 0x12;

struct ClockOrigin {
    std::tm when{};           // broken-down origin, normalized by mktime
    std::string text;         // the same origin as "YYYY-MM-DD HH:MM:SS"
    std::string from_replay;  // origin asked for by a session recording, if any
};
ClockOrigin g_origin;

// Two decimal digits packed as BCD.
uint32_t to_bcd(int value) {
    const int tens = value / 10;
    const int units = value % 10;
    return uint32_t(tens << 4 | units);
}

bool to_local_time(std::time_t when, std::tm& out) {
#ifdef _WIN32
    return localtime_s(&out, &when) == 0;
#else
    return localtime_r(&when, &out) != nullptr;
#endif
}

// Reads "YYYY-MM-DD HH:MM:SS" into `result` (left untouched on failure).
bool parse_origin(const std::string& text, std::tm& result) {
    std::tm parsed{};
    const int fields = std::sscanf(text.c_str(), "%d-%d-%d %d:%d:%d", &parsed.tm_year, &parsed.tm_mon,
                                   &parsed.tm_mday, &parsed.tm_hour, &parsed.tm_min, &parsed.tm_sec);
    if (fields != 6) return false;
    if (parsed.tm_year < 1900 || parsed.tm_year > 9999 || parsed.tm_mon < 1 || parsed.tm_mon > 12 ||
        parsed.tm_mday < 1 || parsed.tm_mday > 31 || parsed.tm_hour < 0 || parsed.tm_hour > 23 ||
        parsed.tm_min < 0 || parsed.tm_min > 59 || parsed.tm_sec < 0 || parsed.tm_sec > 60) {
        return false;
    }
    parsed.tm_year -= 1900;
    parsed.tm_mon -= 1;
    parsed.tm_isdst = -1;
    if (std::mktime(&parsed) == std::time_t(-1)) return false;
    result = parsed;
    return true;
}

// Origin plus the whole seconds of emulated time elapsed so far.
std::tm clock_now() {
    std::tm now = g_origin.when;
    const uint64_t elapsed = now_cycles() / kArm9CyclesPerSecond;
    const int max_add = std::numeric_limits<int>::max() - std::max(0, now.tm_sec);
    now.tm_sec += elapsed > uint64_t(max_add) ? max_add : int(elapsed);
    now.tm_isdst = -1;
    if (std::mktime(&now) == std::time_t(-1)) return g_origin.when;
    return now;
}

uint32_t encode_date(const std::tm& t) {
    int year = t.tm_year + 1900 - 2000;
    if (year < 0) year = 0;
    if (year > 99) year = 99;
    return to_bcd(year) | to_bcd(t.tm_mon + 1) << 8 | to_bcd(t.tm_mday) << 16 | uint32_t(t.tm_wday) << 24;
}

uint32_t encode_time(const std::tm& t) {
    return to_bcd(t.tm_hour) | to_bcd(t.tm_min) << 8 | to_bcd(t.tm_sec) << 16;
}

void store_reading(bool with_date, bool with_time) {
    const std::tm now = clock_now();
    if (with_date) wr32(kDateWordAddr, encode_date(now));
    if (with_time) wr32(kTimeWordAddr, encode_time(now));
}

void on_rtc_command(uint32_t data, bool) {
    const uint32_t command = (data >> 8) & 0x7F;
    if (command == kCmdDateTime) {
        store_reading(true, true);
    } else if (command == kCmdDate) {
        store_reading(true, false);
    } else if (command == kCmdTime) {
        store_reading(false, true);
    } else {
        static LogCap cap;
        if (cap.allow("[rtc]", "unhandled command")) {
            NTR_LOG("[rtc] command %02X acknowledged without effect\n", command);
        }
    }
    pxi_reply(kPxiTagRtc, command << 8);
}

}  // namespace

void rtc_request_start(const std::string& text) { g_origin.from_replay = text; }

const std::string& rtc_start_text() { return g_origin.text; }

// Only the origin is saved: emulated time, saved elsewhere, gives the rest.
void rtc_state(StateIo& io) {
    io.section("RTC ");
    std::vector<char> chars(g_origin.text.begin(), g_origin.text.end());
    io.vector(chars);
    if (!io.loading() || !io.ok()) return;
    const std::string loaded(chars.begin(), chars.end());
    if (!parse_origin(loaded, g_origin.when)) return io.fail("bad clock start");
    g_origin.text = loaded;
}

namespace {

void set_origin() {
    const char* env = std::getenv("NTR_RTC");
    const std::string requested = env ? std::string(env) : g_origin.from_replay;
    bool parsed = false;
    if (!requested.empty()) {
        parsed = parse_origin(requested, g_origin.when);
        if (!parsed) {
            NTR_LOG("[rtc] \"%s\" is not \"YYYY-MM-DD HH:MM:SS\"; using the host clock\n", requested.c_str());
        }
    }
    if (!parsed) {
        const std::time_t host_now = std::time(nullptr);
        if (!to_local_time(host_now, g_origin.when)) {
            g_origin.when = {};
            g_origin.when.tm_year = 100;  // 2000-01-01 00:00:00
            g_origin.when.tm_mday = 1;
            g_origin.when.tm_wday = 6;
            g_origin.when.tm_isdst = -1;
        }
    }

    char formatted[32] = "";
    std::strftime(formatted, sizeof formatted, "%Y-%m-%d %H:%M:%S", &g_origin.when);
    g_origin.text = formatted;
    NTR_LOG("[rtc] clock starts at %s\n", formatted);
}

}  // namespace

void rtc_start_now() {
    set_origin();
    store_reading(true, true);
}

void arm7_rtc_init() {
    set_origin();
    replay_start(g_origin.text);

    // The firmware leaves a reading in place before the game starts.
    store_reading(true, true);
    pxi_register_service(kPxiTagRtc, on_rtc_command);
}

}  // namespace ntr
