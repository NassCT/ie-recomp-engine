// IE1 online multiplayer client implementation: zero-dependency JSON codec aligned with
// ie-recomp-server/crates/ie-protocol v1, clean-room SHA-1 + Base64 + RFC 6455 WebSocket
// framing, POSIX/Winsock2 non-blocking transport, background I/O bridge, and overworld
// remote player interpolation/eviction tracker.
#include <ntr/common.h>
#include <ntr/online_bridge.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

// Winsock and BCrypt are loaded when first used, so the game links with only the default Windows
// libraries: launchers up to 0.1.32 link the player's build without ws2_32 and bcrypt.
namespace ntr_w32 {
template <typename F>
F load(const char* dll, const char* name) noexcept {
    HMODULE m = GetModuleHandleA(dll);
    if (!m) m = LoadLibraryA(dll);
    return m ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}
#define NTR_W32_FN(dll, ret, fail, name, params, args)                          \
    inline ret name params noexcept {                                            \
        using Fn = ret(WSAAPI*) params;                                          \
        static const Fn fn = load<Fn>(dll, #name);                               \
        return fn ? fn args : fail;                                              \
    }
NTR_W32_FN("ws2_32.dll", int, -1, WSAStartup, (WORD v, LPWSADATA d), (v, d))
NTR_W32_FN("ws2_32.dll", int, WSAEINVAL, WSAGetLastError, (), ())
NTR_W32_FN("ws2_32.dll", int, -1, getaddrinfo, (PCSTR n, PCSTR s, const ADDRINFOA* h, PADDRINFOA* r), (n, s, h, r))
NTR_W32_FN("ws2_32.dll", SOCKET, INVALID_SOCKET, socket, (int af, int type, int proto), (af, type, proto))
NTR_W32_FN("ws2_32.dll", int, -1, ioctlsocket, (SOCKET s, long cmd, u_long* arg), (s, cmd, arg))
NTR_W32_FN("ws2_32.dll", int, -1, closesocket, (SOCKET s), (s))
NTR_W32_FN("ws2_32.dll", int, -1, setsockopt, (SOCKET s, int l, int o, const char* v, int n), (s, l, o, v, n))
NTR_W32_FN("ws2_32.dll", int, -1, getsockopt, (SOCKET s, int l, int o, char* v, int* n), (s, l, o, v, n))
NTR_W32_FN("ws2_32.dll", int, -1, connect, (SOCKET s, const sockaddr* a, int n), (s, a, n))
NTR_W32_FN("ws2_32.dll", int, -1, WSAPoll, (LPWSAPOLLFD f, ULONG n, INT t), (f, n, t))
NTR_W32_FN("ws2_32.dll", int, -1, recv, (SOCKET s, char* b, int n, int f), (s, b, n, f))
NTR_W32_FN("ws2_32.dll", int, -1, send, (SOCKET s, const char* b, int n, int f), (s, b, n, f))
inline void freeaddrinfo(PADDRINFOA a) noexcept {
    using Fn = void(WSAAPI*)(PADDRINFOA);
    static const Fn fn = load<Fn>("ws2_32.dll", "freeaddrinfo");
    if (fn) fn(a);
}
inline NTSTATUS BCryptGenRandom(BCRYPT_ALG_HANDLE a, PUCHAR b, ULONG n, ULONG f) noexcept {
    using Fn = NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE, PUCHAR, ULONG, ULONG);
    static const Fn fn = load<Fn>("bcrypt.dll", "BCryptGenRandom");
    return fn ? fn(a, b, n, f) : static_cast<NTSTATUS>(0xC0000001L);
}
#undef NTR_W32_FN
}  // namespace ntr_w32
#else
#include <cerrno>
#include <memory>
#include <optional>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#if defined(__linux__) && (defined(__GLIBC__) || (defined(__ANDROID_API__) && __ANDROID_API__ >= 28))
#include <sys/random.h>
#define NTR_ONLINE_HAVE_GETRANDOM 1
#endif
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#define NTR_ONLINE_HAVE_ARC4RANDOM 1
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#endif

namespace ntr::online {

namespace {

constexpr int kJsonMaxDepth = 32;
constexpr size_t kJsonMaxNodes = 4096;
constexpr size_t kMaxHttpHeaderBytes = 8192;
constexpr size_t kMaxTicketBytes = 512;
constexpr size_t kMaxEngineVersionBytes = 64;
constexpr float kTeleportSnapDistSq = 2500.0f;  // 50 world units squared -> snap instead of lerp
constexpr const char* kWsGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

#ifdef NTR_ENGINE_VERSION
constexpr const char* kDefaultEngineVersion = NTR_ENGINE_VERSION;
#else
constexpr const char* kDefaultEngineVersion = "dev";
#endif

uint64_t monotonic_ms() noexcept {
    using namespace std::chrono;
    return uint64_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void secure_zero(void* ptr, size_t len) noexcept {
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    for (size_t i = 0; i < len; ++i) p[i] = 0;
}

bool constant_time_equal(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<uint8_t>(a[i]) ^ static_cast<uint8_t>(b[i]);
    }
    return diff == 0;
}

bool ascii_iequal(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

std::string_view trim_ascii_ws(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool is_printable_ascii(std::string_view s) noexcept {
    for (char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x21 || u > 0x7E) return false;
    }
    return true;
}

bool is_valid_ticket(std::string_view ticket) noexcept {
    return !ticket.empty() && ticket.size() <= kMaxTicketBytes && is_printable_ascii(ticket);
}

// --- Zero-dependency bounded JSON parser and compact writer ----------------------

struct JsonVal {
    enum class Kind : uint8_t { Null, Bool, Int64, Uint64, Double, String, Array, Object };
    Kind kind = Kind::Null;
    bool b = false;
    int64_t i64 = 0;
    uint64_t u64 = 0;
    double dbl = 0.0;
    std::string str;
    std::vector<JsonVal> arr;
    std::vector<std::string> obj_keys;
    std::vector<JsonVal> obj_vals;

    const JsonVal* find(std::string_view key) const noexcept;
};

const JsonVal* JsonVal::find(std::string_view key) const noexcept {
    if (kind != Kind::Object) return nullptr;
    for (size_t i = 0; i < obj_keys.size(); ++i) {
        if (obj_keys[i] == key) return &obj_vals[i];
    }
    return nullptr;
}

void append_utf8_cp(std::string& dst, uint32_t cp) {
    if (cp < 0x80) {
        dst.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        dst.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        dst.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        dst.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        dst.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view src) noexcept : src_(src) {}

    bool parse(JsonVal& out) {
        if (src_.size() > kMaxWsFrameBytes) return false;
        if (!is_valid_utf8(src_)) return false;
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return pos_ == src_.size();
    }

private:
    std::string_view src_;
    size_t pos_ = 0;
    size_t nodes_ = 0;

    bool at_end() const noexcept { return pos_ >= src_.size(); }

    void skip_ws() noexcept {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool consume(std::string_view lit) noexcept {
        if (src_.size() - pos_ < lit.size()) return false;
        if (src_.substr(pos_, lit.size()) != lit) return false;
        pos_ += lit.size();
        return true;
    }

    static int hex_val(char c) noexcept {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    }

    bool parse_hex4(uint32_t& out) noexcept {
        if (src_.size() - pos_ < 4) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const int d = hex_val(src_[pos_++]);
            if (d < 0) return false;
            v = (v << 4) | static_cast<uint32_t>(d);
        }
        out = v;
        return true;
    }

    bool parse_string(std::string& out) {
        if (at_end() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (!at_end()) {
            const char ch = src_[pos_++];
            if (ch == '"') return true;
            if (static_cast<unsigned char>(ch) < 0x20) return false;
            if (ch != '\\') {
                out.push_back(ch);
                continue;
            }
            if (at_end()) return false;
            const char esc = src_[pos_++];
            switch (esc) {
                case '"':
                case '\\':
                case '/': out.push_back(esc); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parse_hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (!consume("\\u")) return false;
                        uint32_t low = 0;
                        if (!parse_hex4(low)) return false;
                        if (low < 0xDC00 || low > 0xDFFF) return false;
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return false;
                    }
                    append_utf8_cp(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool parse_number(JsonVal& out) {
        const size_t start = pos_;
        const bool negative = (!at_end() && src_[pos_] == '-');
        if (negative) ++pos_;
        if (at_end() || src_[pos_] < '0' || src_[pos_] > '9') return false;
        if (src_[pos_] == '0') {
            ++pos_;
        } else {
            while (!at_end() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        bool is_float = false;
        size_t dot_rel = std::string::npos;
        if (!at_end() && src_[pos_] == '.') {
            is_float = true;
            dot_rel = pos_ - start;
            ++pos_;
            if (at_end() || src_[pos_] < '0' || src_[pos_] > '9') return false;
            while (!at_end() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }
        if (!at_end() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (!at_end() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (at_end() || src_[pos_] < '0' || src_[pos_] > '9') return false;
            while (!at_end() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
        }

        const char* first = src_.data() + start;
        const char* last = src_.data() + pos_;
        if (!is_float) {
            if (negative) {
                int64_t v = 0;
                const auto res = std::from_chars(first, last, v);
                if (res.ec == std::errc{} && res.ptr == last) {
                    out.kind = JsonVal::Kind::Int64;
                    out.i64 = v;
                    return true;
                }
            } else {
                uint64_t v = 0;
                const auto res = std::from_chars(first, last, v);
                if (res.ec == std::errc{} && res.ptr == last) {
                    out.kind = JsonVal::Kind::Uint64;
                    out.u64 = v;
                    return true;
                }
            }
        }

        double d = 0.0;
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
        const auto res = std::from_chars(first, last, d);
        if (res.ec != std::errc{} || res.ptr != last || !std::isfinite(d)) return false;
#else
        std::string token(first, static_cast<size_t>(last - first));
        if (dot_rel != std::string::npos) {
            const char* dp = std::localeconv()->decimal_point;
            if (dp && dp[0] && (dp[0] != '.' || dp[1] != '\0')) token.replace(dot_rel, 1, dp);
        }
        char* endp = nullptr;
        d = std::strtod(token.c_str(), &endp);
        if (endp != token.c_str() + token.size() || !std::isfinite(d)) return false;
#endif
        (void)dot_rel;
        out.kind = JsonVal::Kind::Double;
        out.dbl = d;
        return true;
    }

    bool parse_array(JsonVal& out, int depth) {
        ++pos_;
        out.kind = JsonVal::Kind::Array;
        skip_ws();
        if (!at_end() && src_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (true) {
            JsonVal elem;
            if (!parse_value(elem, depth + 1)) return false;
            out.arr.push_back(std::move(elem));
            skip_ws();
            if (at_end()) return false;
            if (src_[pos_] == ',') {
                ++pos_;
            } else if (src_[pos_] == ']') {
                ++pos_;
                return true;
            } else {
                return false;
            }
        }
    }

    bool parse_object(JsonVal& out, int depth) {
        ++pos_;
        out.kind = JsonVal::Kind::Object;
        skip_ws();
        if (!at_end() && src_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (true) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (at_end() || src_[pos_] != ':') return false;
            ++pos_;
            JsonVal member;
            if (!parse_value(member, depth + 1)) return false;
            // Last-key-wins semantics for duplicate keys.
            bool replaced = false;
            for (size_t i = 0; i < out.obj_keys.size(); ++i) {
                if (out.obj_keys[i] == key) {
                    out.obj_vals[i] = std::move(member);
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                out.obj_keys.push_back(std::move(key));
                out.obj_vals.push_back(std::move(member));
            }
            skip_ws();
            if (at_end()) return false;
            if (src_[pos_] == ',') {
                ++pos_;
            } else if (src_[pos_] == '}') {
                ++pos_;
                return true;
            } else {
                return false;
            }
        }
    }

    bool parse_value(JsonVal& out, int depth) {
        if (depth > kJsonMaxDepth) return false;
        if (++nodes_ > kJsonMaxNodes) return false;
        skip_ws();
        if (at_end()) return false;
        const char lead = src_[pos_];
        if (lead == '{') return parse_object(out, depth);
        if (lead == '[') return parse_array(out, depth);
        if (lead == '"') {
            out.kind = JsonVal::Kind::String;
            return parse_string(out.str);
        }
        if (consume("true")) {
            out.kind = JsonVal::Kind::Bool;
            out.b = true;
            return true;
        }
        if (consume("false")) {
            out.kind = JsonVal::Kind::Bool;
            out.b = false;
            return true;
        }
        if (consume("null")) {
            out.kind = JsonVal::Kind::Null;
            return true;
        }
        if (lead == '-' || (lead >= '0' && lead <= '9')) return parse_number(out);
        return false;
    }
};

// Typed JSON object field extractors.
bool val_to_u64(const JsonVal& v, uint64_t& out) noexcept {
    if (v.kind == JsonVal::Kind::Uint64) {
        out = v.u64;
        return true;
    }
    if (v.kind == JsonVal::Kind::Int64 && v.i64 >= 0) {
        out = static_cast<uint64_t>(v.i64);
        return true;
    }
    return false;
}

bool val_to_i64(const JsonVal& v, int64_t& out) noexcept {
    if (v.kind == JsonVal::Kind::Int64) {
        out = v.i64;
        return true;
    }
    if (v.kind == JsonVal::Kind::Uint64 && v.u64 <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        out = static_cast<int64_t>(v.u64);
        return true;
    }
    return false;
}

bool val_to_f32(const JsonVal& v, float& out) noexcept {
    double d = 0.0;
    if (v.kind == JsonVal::Kind::Double) {
        d = v.dbl;
    } else if (v.kind == JsonVal::Kind::Int64) {
        d = static_cast<double>(v.i64);
    } else if (v.kind == JsonVal::Kind::Uint64) {
        d = static_cast<double>(v.u64);
    } else {
        return false;
    }
    const float f = static_cast<float>(d);
    if (!std::isfinite(f)) return false;
    out = f;
    return true;
}

bool req_string(const JsonVal& obj, std::string_view key, std::string& out) {
    const JsonVal* v = obj.find(key);
    if (!v || v->kind != JsonVal::Kind::String) return false;
    out = v->str;
    return true;
}

bool opt_nullable_string(const JsonVal& obj, std::string_view key, std::optional<std::string>& out) {
    const JsonVal* v = obj.find(key);
    if (!v || v->kind == JsonVal::Kind::Null) {
        out = std::nullopt;
        return true;
    }
    if (v->kind != JsonVal::Kind::String) return false;
    out = v->str;
    return true;
}

bool req_bool(const JsonVal& obj, std::string_view key, bool& out) noexcept {
    const JsonVal* v = obj.find(key);
    if (!v || v->kind != JsonVal::Kind::Bool) return false;
    out = v->b;
    return true;
}

bool opt_bool(const JsonVal& obj, std::string_view key, bool default_val, bool& out) noexcept {
    const JsonVal* v = obj.find(key);
    if (!v) {
        out = default_val;
        return true;
    }
    if (v->kind != JsonVal::Kind::Bool) return false;
    out = v->b;
    return true;
}

template <typename Unsigned>
bool req_uint(const JsonVal& obj, std::string_view key, Unsigned& out) noexcept {
    const JsonVal* v = obj.find(key);
    uint64_t tmp = 0;
    if (!v || !val_to_u64(*v, tmp)) return false;
    if (tmp > static_cast<uint64_t>(std::numeric_limits<Unsigned>::max())) return false;
    out = static_cast<Unsigned>(tmp);
    return true;
}

// An unsigned field that older peers may leave out.
template <typename Unsigned>
bool opt_uint(const JsonVal& obj, std::string_view key, Unsigned default_val, Unsigned& out) noexcept {
    if (!obj.find(key)) {
        out = default_val;
        return true;
    }
    return req_uint(obj, key, out);
}

template <typename Unsigned>
bool opt_nullable_uint(const JsonVal& obj, std::string_view key, std::optional<Unsigned>& out) noexcept {
    const JsonVal* v = obj.find(key);
    if (!v || v->kind == JsonVal::Kind::Null) {
        out = std::nullopt;
        return true;
    }
    uint64_t tmp = 0;
    if (!val_to_u64(*v, tmp)) return false;
    if (tmp > static_cast<uint64_t>(std::numeric_limits<Unsigned>::max())) return false;
    out = static_cast<Unsigned>(tmp);
    return true;
}

bool req_i32(const JsonVal& obj, std::string_view key, int32_t& out) noexcept {
    const JsonVal* v = obj.find(key);
    int64_t tmp = 0;
    if (!v || !val_to_i64(*v, tmp)) return false;
    if (tmp < std::numeric_limits<int32_t>::min() || tmp > std::numeric_limits<int32_t>::max()) return false;
    out = static_cast<int32_t>(tmp);
    return true;
}

bool req_i64(const JsonVal& obj, std::string_view key, int64_t& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && val_to_i64(*v, out);
}

bool req_f32(const JsonVal& obj, std::string_view key, float& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && val_to_f32(*v, out);
}

bool req_cartridge(const JsonVal& obj, std::string_view key, Cartridge& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && v->kind == JsonVal::Kind::String && parse_cartridge(v->str, out);
}

bool req_room_kind(const JsonVal& obj, std::string_view key, RoomKind& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && v->kind == JsonVal::Kind::String && parse_room_kind(v->str, out);
}

bool req_match_mode(const JsonVal& obj, std::string_view key, MatchMode& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && v->kind == JsonVal::Kind::String && parse_match_mode(v->str, out);
}

bool req_match_status(const JsonVal& obj, std::string_view key, MatchStatus& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && v->kind == JsonVal::Kind::String && parse_match_status(v->str, out);
}

bool req_match_phase(const JsonVal& obj, std::string_view key, MatchPhase& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && v->kind == JsonVal::Kind::String && parse_match_phase(v->str, out);
}

bool req_match_side(const JsonVal& obj, std::string_view key, MatchSide& out) noexcept {
    const JsonVal* v = obj.find(key);
    return v && v->kind == JsonVal::Kind::String && parse_match_side(v->str, out);
}

bool opt_match_action_kind(const JsonVal& obj,
                           std::string_view key,
                           MatchActionKind default_val,
                           MatchActionKind& out) noexcept {
    const JsonVal* v = obj.find(key);
    if (!v) {
        out = default_val;
        return true;
    }
    return v->kind == JsonVal::Kind::String && parse_match_action_kind(v->str, out);
}

// Compact JSON writer that validates UTF-8 and finite floats strictly.
class JsonWriter {
public:
    bool ok() const noexcept { return ok_; }
    const std::string& str() const noexcept { return out_; }

    void begin_obj() { out_.push_back('{'); }
    void end_obj() { out_.push_back('}'); }
    void begin_arr() { out_.push_back('['); }
    void end_arr() { out_.push_back(']'); }
    void comma() { out_.push_back(','); }

    void key(std::string_view k) {
        write_string(k);
        out_.push_back(':');
    }

    void write_null() { out_ += "null"; }
    void write_bool(bool b) { out_ += b ? "true" : "false"; }

    void write_u64(uint64_t v) {
        char buf[32];
        const auto res = std::to_chars(buf, buf + sizeof(buf), v);
        out_.append(buf, static_cast<size_t>(res.ptr - buf));
    }

    void write_i64(int64_t v) {
        char buf[32];
        const auto res = std::to_chars(buf, buf + sizeof(buf), v);
        out_.append(buf, static_cast<size_t>(res.ptr - buf));
    }

    void write_f32(float v) {
        if (!std::isfinite(v)) {
            ok_ = false;
            return;
        }
        // Normalize -0.0f to 0.0f for canonical output.
        if (v == 0.0f) v = 0.0f;
        char buf[64];
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
        const auto res = std::to_chars(buf, buf + sizeof(buf), v);
        if (res.ec == std::errc{}) {
            out_.append(buf, static_cast<size_t>(res.ptr - buf));
            return;
        }
#endif
        std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(v));
        std::string tmp(buf);
        const char* dp = std::localeconv()->decimal_point;
        if (dp && dp[0] && (dp[0] != '.' || dp[1] != '\0')) {
            const size_t at = tmp.find(dp);
            if (at != std::string::npos) tmp.replace(at, std::strlen(dp), ".");
        }
        out_ += tmp;
    }

    void write_string(std::string_view s) {
        if (!is_valid_utf8(s)) {
            ok_ = false;
            return;
        }
        out_.push_back('"');
        for (char c : s) {
            const auto u = static_cast<unsigned char>(c);
            switch (c) {
                case '"': out_ += "\\\""; break;
                case '\\': out_ += "\\\\"; break;
                case '\b': out_ += "\\b"; break;
                case '\f': out_ += "\\f"; break;
                case '\n': out_ += "\\n"; break;
                case '\r': out_ += "\\r"; break;
                case '\t': out_ += "\\t"; break;
                default:
                    if (u < 0x20) {
                        char esc[8];
                        std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(u));
                        out_ += esc;
                    } else {
                        out_.push_back(c);
                    }
                    break;
            }
        }
        out_.push_back('"');
    }

private:
    std::string out_;
    bool ok_ = true;
};

// Shared struct encode/decode helpers.
void write_chat_channel(JsonWriter& w, const ChatChannel& ch) {
    w.begin_obj();
    std::visit(
        [&w](const auto& c) {
            using T = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<T, ChatChannelLocal>) {
                w.key("kind");
                w.write_string("local");
                w.comma();
                w.key("map_id");
                w.write_u64(c.map_id);
            } else if constexpr (std::is_same_v<T, ChatChannelLanguage>) {
                w.key("kind");
                w.write_string("language");
                w.comma();
                w.key("lang");
                w.write_string(c.lang);
            } else if constexpr (std::is_same_v<T, ChatChannelGlobal>) {
                w.key("kind");
                w.write_string("global");
            } else if constexpr (std::is_same_v<T, ChatChannelPrivate>) {
                w.key("kind");
                w.write_string("private");
                w.comma();
                w.key("to_character_id");
                w.write_string(c.to_character_id);
            } else if constexpr (std::is_same_v<T, ChatChannelRoom>) {
                w.key("kind");
                w.write_string("room");
                w.comma();
                w.key("room_id");
                w.write_string(c.room_id);
            } else if constexpr (std::is_same_v<T, ChatChannelParty>) {
                w.key("kind");
                w.write_string("party");
                w.comma();
                w.key("party_id");
                w.write_string(c.party_id);
            } else if constexpr (std::is_same_v<T, ChatChannelClub>) {
                w.key("kind");
                w.write_string("club");
                w.comma();
                w.key("club_id");
                w.write_string(c.club_id);
            }
        },
        ch);
    w.end_obj();
}

bool decode_chat_channel(const JsonVal& obj, ChatChannel& out) {
    if (obj.kind != JsonVal::Kind::Object) return false;
    std::string kind;
    if (!req_string(obj, "kind", kind)) return false;
    if (kind == "local") {
        ChatChannelLocal v;
        if (!req_uint(obj, "map_id", v.map_id)) return false;
        out = std::move(v);
        return true;
    }
    if (kind == "language") {
        ChatChannelLanguage v;
        if (!req_string(obj, "lang", v.lang)) return false;
        out = std::move(v);
        return true;
    }
    if (kind == "global") {
        out = ChatChannelGlobal{};
        return true;
    }
    if (kind == "private") {
        ChatChannelPrivate v;
        if (!req_string(obj, "to_character_id", v.to_character_id)) return false;
        out = std::move(v);
        return true;
    }
    if (kind == "room") {
        ChatChannelRoom v;
        if (!req_string(obj, "room_id", v.room_id)) return false;
        out = std::move(v);
        return true;
    }
    if (kind == "party") {
        ChatChannelParty v;
        if (!req_string(obj, "party_id", v.party_id)) return false;
        out = std::move(v);
        return true;
    }
    if (kind == "club") {
        ChatChannelClub v;
        if (!req_string(obj, "club_id", v.club_id)) return false;
        out = std::move(v);
        return true;
    }
    return false;
}

void write_avatar(JsonWriter& w, const Ie1Avatar& a) {
    w.begin_obj();
    w.key("head");
    w.write_u64(a.head);
    w.comma();
    w.key("head_palette");
    w.write_u64(a.head_palette);
    w.comma();
    w.key("body_type");
    w.write_u64(a.body_type);
    w.comma();
    w.key("outfit");
    w.write_u64(a.outfit);
    w.comma();
    w.key("body_palette");
    w.write_u64(a.body_palette);
    const std::pair<const char*, int32_t> colours[] = {{"hair", a.hair}, {"skin", a.skin}, {"kit1", a.kit1}, {"kit2", a.kit2}};
    for (const auto& [key, c] : colours) {
        if (c == Ie1Avatar::kNoColor) continue;
        w.comma();
        w.key(key);
        w.write_u64(uint64_t(c));
    }
    w.end_obj();
}

void write_presence_fields(JsonWriter& w, const PlayerPresence& p, bool leading_comma) {
    if (leading_comma) w.comma();
    w.key("character_id");
    w.write_string(p.character_id);
    w.comma();
    w.key("name");
    w.write_string(p.name);
    w.comma();
    w.key("cartridge");
    w.write_string(cartridge_code(p.cartridge));
    w.comma();
    w.key("map_id");
    w.write_u64(p.map_id);
    w.comma();
    w.key("channel_id");
    w.write_u64(p.channel_id);
    w.comma();
    w.key("x");
    w.write_f32(p.x);
    w.comma();
    w.key("y");
    w.write_f32(p.y);
    w.comma();
    w.key("z");
    w.write_f32(p.z);
    w.comma();
    w.key("dir");
    w.write_u64(p.dir);
    w.comma();
    w.key("anim");
    w.write_u64(p.anim);
    w.comma();
    w.key("busy");
    w.write_bool(p.busy);
    w.comma();
    w.key("look");
    w.write_u64(p.look);
    if (p.avatar.present()) {
        w.comma();
        w.key("avatar");
        write_avatar(w, p.avatar);
    }
}

// The avatar of a presence or a welcome (docs/online/IE1-AVATAR.md). An absent, null or invalid
// one reads as none: the player is then drawn with `look`, the message itself stays valid.
void decode_avatar(const JsonVal& obj, Ie1Avatar& out) {
    out = {};
    const JsonVal* v = obj.find("avatar");
    if (!v || v->kind != JsonVal::Kind::Object) return;
    Ie1Avatar a;
    auto colour = [&](const char* key, int32_t& c) {
        const JsonVal* x = v->find(key);
        uint64_t n = 0;
        if (!x || x->kind == JsonVal::Kind::Null) return true;
        if (!val_to_u64(*x, n) || n > 0x7FFF) return false;
        c = int32_t(n);
        return true;
    };
    if (!req_uint(*v, "head", a.head) || !req_uint(*v, "head_palette", a.head_palette) ||
        !opt_uint(*v, "body_type", uint8_t(0), a.body_type) || !req_uint(*v, "outfit", a.outfit) ||
        !opt_uint(*v, "body_palette", uint16_t(0), a.body_palette) || !colour("hair", a.hair) ||
        !colour("skin", a.skin) || !colour("kit1", a.kit1) || !colour("kit2", a.kit2) || !ie1_avatar_in_range(a)) {
        return;
    }
    out = a;
}

bool decode_presence_fields(const JsonVal& obj, PlayerPresence& p) {
    return req_string(obj, "character_id", p.character_id) &&
           req_string(obj, "name", p.name) &&
           req_cartridge(obj, "cartridge", p.cartridge) &&
           req_uint(obj, "map_id", p.map_id) &&
           req_uint(obj, "channel_id", p.channel_id) &&
           req_f32(obj, "x", p.x) &&
           req_f32(obj, "y", p.y) &&
           req_f32(obj, "z", p.z) &&
           req_uint(obj, "dir", p.dir) &&
           req_uint(obj, "anim", p.anim) &&
           req_bool(obj, "busy", p.busy) &&
           opt_uint(obj, "look", kDefaultLook, p.look) && (decode_avatar(obj, p.avatar), true);
}

void write_trade_item(JsonWriter& w, const TradeItem& it) {
    w.begin_obj();
    w.key("kind");
    w.write_u64(it.kind);
    w.comma();
    w.key("item_id");
    w.write_u64(it.item_id);
    w.comma();
    w.key("qty");
    w.write_u64(it.qty);
    w.end_obj();
}

bool decode_trade_item(const JsonVal& obj, TradeItem& it) {
    return obj.kind == JsonVal::Kind::Object &&
           req_uint(obj, "kind", it.kind) &&
           req_uint(obj, "item_id", it.item_id) &&
           req_uint(obj, "qty", it.qty);
}

void write_trade_items(JsonWriter& w, const std::vector<TradeItem>& items) {
    w.begin_arr();
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) w.comma();
        write_trade_item(w, items[i]);
    }
    w.end_arr();
}

bool decode_trade_items(const JsonVal& arr, std::vector<TradeItem>& out) {
    if (arr.kind != JsonVal::Kind::Array) return false;
    out.clear();
    out.reserve(arr.arr.size());
    for (const JsonVal& el : arr.arr) {
        TradeItem it;
        if (!decode_trade_item(el, it)) return false;
        out.push_back(it);
    }
    return true;
}

void write_trade_participant(JsonWriter& w, const TradeParticipantState& ps) {
    w.begin_obj();
    w.key("character_id");
    w.write_string(ps.character_id);
    w.comma();
    w.key("items");
    write_trade_items(w, ps.items);
    w.comma();
    w.key("ready");
    w.write_bool(ps.ready);
    w.comma();
    w.key("confirmed");
    w.write_bool(ps.confirmed);
    w.end_obj();
}

bool decode_trade_participant(const JsonVal& obj, TradeParticipantState& ps) {
    if (obj.kind != JsonVal::Kind::Object) return false;
    const JsonVal* items = obj.find("items");
    return req_string(obj, "character_id", ps.character_id) &&
           items != nullptr &&
           decode_trade_items(*items, ps.items) &&
           req_bool(obj, "ready", ps.ready) &&
           req_bool(obj, "confirmed", ps.confirmed);
}

void write_party_member(JsonWriter& w, const PartyMember& m) {
    w.begin_obj();
    w.key("character_id");
    w.write_string(m.character_id);
    w.comma();
    w.key("name");
    w.write_string(m.name);
    w.comma();
    w.key("cartridge");
    w.write_string(cartridge_code(m.cartridge));
    w.comma();
    w.key("map_id");
    w.write_u64(m.map_id);
    w.comma();
    w.key("channel_id");
    w.write_u64(m.channel_id);
    w.end_obj();
}

bool decode_party_member(const JsonVal& obj, PartyMember& m) {
    return obj.kind == JsonVal::Kind::Object &&
           req_string(obj, "character_id", m.character_id) &&
           req_string(obj, "name", m.name) &&
           req_cartridge(obj, "cartridge", m.cartridge) &&
           req_uint(obj, "map_id", m.map_id) &&
           req_uint(obj, "channel_id", m.channel_id);
}

void write_match_opponent(JsonWriter& w, const MatchOpponent& o) {
    w.begin_obj();
    w.key("character_id");
    w.write_string(o.character_id);
    w.comma();
    w.key("name");
    w.write_string(o.name);
    w.comma();
    w.key("cartridge");
    w.write_string(cartridge_code(o.cartridge));
    w.comma();
    w.key("elo");
    w.write_i64(o.elo);
    w.end_obj();
}

bool decode_match_opponent(const JsonVal& obj, MatchOpponent& o) {
    return obj.kind == JsonVal::Kind::Object &&
           req_string(obj, "character_id", o.character_id) &&
           req_string(obj, "name", o.name) &&
           req_cartridge(obj, "cartridge", o.cartridge) &&
           req_i32(obj, "elo", o.elo);
}

void write_match_frame_fields(JsonWriter& w, const MatchFrame& f, bool leading_comma) {
    if (leading_comma) w.comma();
    w.key("match_id");
    w.write_string(f.match_id);
    w.comma();
    w.key("seq");
    w.write_u64(f.seq);
    w.comma();
    w.key("tick");
    w.write_u64(f.tick);
    w.comma();
    w.key("input_bits");
    w.write_u64(f.input_bits);
    w.comma();
    w.key("stylus_x");
    w.write_u64(f.stylus_x);
    w.comma();
    w.key("stylus_y");
    w.write_u64(f.stylus_y);
    w.comma();
    w.key("action_kind");
    w.write_string(match_action_kind_str(f.action_kind));
    if (f.state_hash.has_value()) {
        w.comma();
        w.key("state_hash");
        w.write_u64(*f.state_hash);
    }
}

bool decode_match_frame_fields(const JsonVal& obj, MatchFrame& f) {
    return obj.kind == JsonVal::Kind::Object &&
           req_string(obj, "match_id", f.match_id) &&
           req_uint(obj, "seq", f.seq) &&
           req_uint(obj, "tick", f.tick) &&
           req_uint(obj, "input_bits", f.input_bits) &&
           req_uint(obj, "stylus_x", f.stylus_x) &&
           req_uint(obj, "stylus_y", f.stylus_y) &&
           opt_match_action_kind(obj, "action_kind", MatchActionKind::Input, f.action_kind) &&
           opt_nullable_uint(obj, "state_hash", f.state_hash);
}

void write_match_session_snapshot(JsonWriter& w, const MatchSessionSnapshot& s) {
    w.begin_obj();
    w.key("match_id");
    w.write_string(s.match_id);
    w.comma();
    w.key("rng_seed");
    w.write_u64(s.rng_seed);
    w.comma();
    w.key("mode");
    w.write_string(match_mode_str(s.mode));
    w.comma();
    w.key("rated");
    w.write_bool(s.rated);
    w.comma();
    w.key("home_character_id");
    w.write_string(s.home_character_id);
    w.comma();
    w.key("home_name");
    w.write_string(s.home_name);
    w.comma();
    w.key("home_cartridge");
    w.write_string(cartridge_code(s.home_cartridge));
    w.comma();
    w.key("away_character_id");
    w.write_string(s.away_character_id);
    w.comma();
    w.key("away_name");
    w.write_string(s.away_name);
    w.comma();
    w.key("away_cartridge");
    w.write_string(cartridge_code(s.away_cartridge));
    w.comma();
    w.key("phase");
    w.write_string(match_phase_str(s.phase));
    w.comma();
    w.key("score_home");
    w.write_u64(s.score_home);
    w.comma();
    w.key("score_away");
    w.write_u64(s.score_away);
    w.comma();
    w.key("tick");
    w.write_u64(s.tick);
    w.comma();
    w.key("spectator_count");
    w.write_u64(s.spectator_count);
    w.comma();
    w.key("home_connected");
    w.write_bool(s.home_connected);
    w.comma();
    w.key("away_connected");
    w.write_bool(s.away_connected);
    w.comma();
    w.key("started_at_ms");
    w.write_i64(s.started_at_ms);
    w.end_obj();
}

bool decode_match_session_snapshot(const JsonVal& obj, MatchSessionSnapshot& s) {
    return obj.kind == JsonVal::Kind::Object &&
           req_string(obj, "match_id", s.match_id) &&
           req_uint(obj, "rng_seed", s.rng_seed) &&
           req_match_mode(obj, "mode", s.mode) &&
           req_bool(obj, "rated", s.rated) &&
           req_string(obj, "home_character_id", s.home_character_id) &&
           req_string(obj, "home_name", s.home_name) &&
           req_cartridge(obj, "home_cartridge", s.home_cartridge) &&
           req_string(obj, "away_character_id", s.away_character_id) &&
           req_string(obj, "away_name", s.away_name) &&
           req_cartridge(obj, "away_cartridge", s.away_cartridge) &&
           req_match_phase(obj, "phase", s.phase) &&
           req_uint(obj, "score_home", s.score_home) &&
           req_uint(obj, "score_away", s.score_away) &&
           req_uint(obj, "tick", s.tick) &&
           req_uint(obj, "spectator_count", s.spectator_count) &&
           req_bool(obj, "home_connected", s.home_connected) &&
           req_bool(obj, "away_connected", s.away_connected) &&
           req_i64(obj, "started_at_ms", s.started_at_ms);
}

bool decode_string_array(const JsonVal& obj, std::string_view key, std::vector<std::string>& out) {
    const JsonVal* v = obj.find(key);
    if (!v || v->kind != JsonVal::Kind::Array) return false;
    out.clear();
    out.reserve(v->arr.size());
    for (const JsonVal& el : v->arr) {
        if (el.kind != JsonVal::Kind::String) return false;
        out.push_back(el.str);
    }
    return true;
}

// --- Clean-room FIPS 180-4 SHA-1 helper ------------------------------------------

inline uint32_t sha1_rotl(uint32_t x, unsigned n) noexcept {
    return (x << n) | (x >> (32u - n));
}

inline uint32_t load_be32(const uint8_t* p) noexcept {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void sha1_compress(uint32_t state[5], const uint8_t block[64]) noexcept {
    uint32_t w[80];
    for (int t = 0; t < 16; ++t) w[t] = load_be32(block + t * 4);
    for (int t = 16; t < 80; ++t) w[t] = sha1_rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);

    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t e = state[4];

    for (int t = 0; t < 80; ++t) {
        uint32_t f = 0;
        uint32_t k = 0;
        if (t < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999u;
        } else if (t < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        } else if (t < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        const uint32_t temp = sha1_rotl(a, 5) + f + e + k + w[t];
        e = d;
        d = c;
        c = sha1_rotl(b, 30);
        b = a;
        a = temp;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

// --- Winsock one-time initializer (Windows only) ---------------------------------

#ifdef _WIN32
bool ensure_winsock_initialized() noexcept {
    static const bool ok = []() {
        WSADATA data{};
        return ntr_w32::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
}
#endif

// --- HTTP token check for RFC 6455 Connection / Upgrade headers ------------------

bool header_has_token(std::string_view value, std::string_view token) noexcept {
    size_t i = 0;
    while (i < value.size()) {
        size_t comma = value.find(',', i);
        if (comma == std::string_view::npos) comma = value.size();
        const std::string_view part = trim_ascii_ws(value.substr(i, comma - i));
        if (ascii_iequal(part, token)) return true;
        i = (comma < value.size()) ? comma + 1 : value.size();
    }
    return false;
}

}  // namespace

// --- Public enum & validation helpers --------------------------------------------

const char* cartridge_code(Cartridge cartridge) noexcept {
    switch (cartridge) {
        case Cartridge::Ie1Fr: return "YEEF";
        case Cartridge::Ie1En: return "YEEP";
        case Cartridge::Ie1It: return "YEEI";
        case Cartridge::Ie1Es: return "YEES";
        case Cartridge::Ie2FrFire: return "BEEF";
        case Cartridge::Ie2FrBlizzard: return "BEBF";
        case Cartridge::Ie2EnFire: return "BEEP";
        case Cartridge::Ie2EnBlizzard: return "BEBP";
        case Cartridge::Ie2ItFire: return "BEEI";
        case Cartridge::Ie2ItBlizzard: return "BEBI";
        case Cartridge::Ie2EsFire: return "BEES";
        case Cartridge::Ie2EsBlizzard: return "BEBS";
    }
    return "YEEF";
}

const char* cartridge_language(Cartridge cartridge) noexcept {
    switch (cartridge) {
        case Cartridge::Ie1Fr: return "fr";
        case Cartridge::Ie1En: return "en";
        case Cartridge::Ie1It: return "it";
        case Cartridge::Ie1Es: return "es";
        case Cartridge::Ie2FrFire:
        case Cartridge::Ie2FrBlizzard: return "fr";
        case Cartridge::Ie2EnFire:
        case Cartridge::Ie2EnBlizzard: return "en";
        case Cartridge::Ie2ItFire:
        case Cartridge::Ie2ItBlizzard: return "it";
        case Cartridge::Ie2EsFire:
        case Cartridge::Ie2EsBlizzard: return "es";
    }
    return "fr";
}

bool parse_cartridge(std::string_view code, Cartridge& out) noexcept {
    if (code == "YEEF") {
        out = Cartridge::Ie1Fr;
        return true;
    }
    if (code == "YEEP") {
        out = Cartridge::Ie1En;
        return true;
    }
    if (code == "YEEI") {
        out = Cartridge::Ie1It;
        return true;
    }
    if (code == "YEES") {
        out = Cartridge::Ie1Es;
        return true;
    }
    if (code == "BEEF") {
        out = Cartridge::Ie2FrFire;
        return true;
    }
    if (code == "BEBF") {
        out = Cartridge::Ie2FrBlizzard;
        return true;
    }
    for (Cartridge c : {Cartridge::Ie2EnFire, Cartridge::Ie2EnBlizzard, Cartridge::Ie2ItFire, Cartridge::Ie2ItBlizzard,
                        Cartridge::Ie2EsFire, Cartridge::Ie2EsBlizzard}) {
        if (code == cartridge_code(c)) {
            out = c;
            return true;
        }
    }
    return false;
}

bool valid_position(uint32_t map_id, float x, float y, float z) noexcept {
    return map_id <= kMaxMapId &&
           std::isfinite(x) &&
           std::isfinite(y) &&
           std::isfinite(z) &&
           std::fabs(x) <= kMaxCoordAbs &&
           std::fabs(y) <= kMaxCoordAbs &&
           std::fabs(z) <= kMaxCoordAbs;
}

bool chat_channel_restricted_under_16(const ChatChannel& channel) noexcept {
    return std::holds_alternative<ChatChannelGlobal>(channel) ||
           std::holds_alternative<ChatChannelPrivate>(channel);
}

bool is_supported_chat_language(std::string_view lang) noexcept {
    return lang == "en" || lang == "fr" || lang == "it" ||
           lang == "es" || lang == "de" || lang == "ja";
}

const char* room_kind_str(RoomKind kind) noexcept {
    switch (kind) {
        case RoomKind::FriendlyMatch: return "friendly_match";
        case RoomKind::RankedMatch: return "ranked_match";
        case RoomKind::Trade: return "trade";
        case RoomKind::CoopChallenge: return "coop_challenge";
    }
    return "friendly_match";
}

bool parse_room_kind(std::string_view s, RoomKind& out) noexcept {
    if (s == "friendly_match") {
        out = RoomKind::FriendlyMatch;
        return true;
    }
    if (s == "ranked_match") {
        out = RoomKind::RankedMatch;
        return true;
    }
    if (s == "trade") {
        out = RoomKind::Trade;
        return true;
    }
    if (s == "coop_challenge") {
        out = RoomKind::CoopChallenge;
        return true;
    }
    return false;
}

const char* match_mode_str(MatchMode mode) noexcept {
    switch (mode) {
        case MatchMode::Friendly: return "friendly";
        case MatchMode::Ranked: return "ranked";
    }
    return "friendly";
}

bool parse_match_mode(std::string_view s, MatchMode& out) noexcept {
    if (s == "friendly") {
        out = MatchMode::Friendly;
        return true;
    }
    if (s == "ranked") {
        out = MatchMode::Ranked;
        return true;
    }
    return false;
}

const char* match_status_str(MatchStatus status) noexcept {
    switch (status) {
        case MatchStatus::Active: return "active";
        case MatchStatus::Completed: return "completed";
        case MatchStatus::Disputed: return "disputed";
        case MatchStatus::Cancelled: return "cancelled";
    }
    return "active";
}

bool parse_match_status(std::string_view s, MatchStatus& out) noexcept {
    if (s == "active") {
        out = MatchStatus::Active;
        return true;
    }
    if (s == "completed") {
        out = MatchStatus::Completed;
        return true;
    }
    if (s == "disputed") {
        out = MatchStatus::Disputed;
        return true;
    }
    if (s == "cancelled") {
        out = MatchStatus::Cancelled;
        return true;
    }
    return false;
}

const char* match_phase_str(MatchPhase phase) noexcept {
    switch (phase) {
        case MatchPhase::Warmup: return "warmup";
        case MatchPhase::FirstHalf: return "first_half";
        case MatchPhase::HalfTime: return "half_time";
        case MatchPhase::SecondHalf: return "second_half";
        case MatchPhase::ExtraTime: return "extra_time";
        case MatchPhase::Penalties: return "penalties";
        case MatchPhase::Finished: return "finished";
    }
    return "warmup";
}

bool parse_match_phase(std::string_view s, MatchPhase& out) noexcept {
    if (s == "warmup") {
        out = MatchPhase::Warmup;
        return true;
    }
    if (s == "first_half") {
        out = MatchPhase::FirstHalf;
        return true;
    }
    if (s == "half_time") {
        out = MatchPhase::HalfTime;
        return true;
    }
    if (s == "second_half") {
        out = MatchPhase::SecondHalf;
        return true;
    }
    if (s == "extra_time") {
        out = MatchPhase::ExtraTime;
        return true;
    }
    if (s == "penalties") {
        out = MatchPhase::Penalties;
        return true;
    }
    if (s == "finished") {
        out = MatchPhase::Finished;
        return true;
    }
    return false;
}

bool valid_match_phase_transition(MatchPhase current,
                                  MatchPhase next,
                                  uint8_t score_home,
                                  uint8_t score_away) noexcept {
    switch (current) {
        case MatchPhase::Warmup:
            return next == MatchPhase::FirstHalf;
        case MatchPhase::FirstHalf:
            return next == MatchPhase::HalfTime;
        case MatchPhase::HalfTime:
            return next == MatchPhase::SecondHalf;
        case MatchPhase::SecondHalf:
            if (next == MatchPhase::ExtraTime) return score_home == score_away;
            return next == MatchPhase::Finished;
        case MatchPhase::ExtraTime:
            if (next == MatchPhase::Penalties) return score_home == score_away;
            return next == MatchPhase::Finished;
        case MatchPhase::Penalties:
            return next == MatchPhase::Finished;
        case MatchPhase::Finished:
            return false;
    }
    return false;
}

const char* match_side_str(MatchSide side) noexcept {
    switch (side) {
        case MatchSide::Home: return "home";
        case MatchSide::Away: return "away";
    }
    return "home";
}

bool parse_match_side(std::string_view s, MatchSide& out) noexcept {
    if (s == "home") {
        out = MatchSide::Home;
        return true;
    }
    if (s == "away") {
        out = MatchSide::Away;
        return true;
    }
    return false;
}

const char* match_action_kind_str(MatchActionKind kind) noexcept {
    switch (kind) {
        case MatchActionKind::Input: return "input";
        case MatchActionKind::Hissatsu: return "hissatsu";
        case MatchActionKind::Tactics: return "tactics";
        case MatchActionKind::Substitution: return "substitution";
        case MatchActionKind::Timeout: return "timeout";
    }
    return "input";
}

bool parse_match_action_kind(std::string_view s, MatchActionKind& out) noexcept {
    if (s == "input") {
        out = MatchActionKind::Input;
        return true;
    }
    if (s == "hissatsu") {
        out = MatchActionKind::Hissatsu;
        return true;
    }
    if (s == "tactics") {
        out = MatchActionKind::Tactics;
        return true;
    }
    if (s == "substitution") {
        out = MatchActionKind::Substitution;
        return true;
    }
    if (s == "timeout") {
        out = MatchActionKind::Timeout;
        return true;
    }
    return false;
}

bool valid_match_stylus(uint16_t x, uint16_t y) noexcept {
    return x <= kDsScreenWidth && y <= kDsScreenHeight;
}

void clamp_match_stylus(uint16_t& x, uint16_t& y) noexcept {
    if (x > kMaxMatchStylusX) x = kMaxMatchStylusX;
    if (y > kMaxMatchStylusY) y = kMaxMatchStylusY;
}

uint64_t compute_match_state_hash(uint64_t rng_seed,
                                  uint32_t tick,
                                  MatchPhase phase,
                                  uint8_t score_home,
                                  uint8_t score_away,
                                  const uint8_t* ram_snapshot,
                                  size_t ram_snapshot_len) noexcept {
    constexpr uint64_t kFnvOffsetBasis = 0xCBF29CE484222325ULL;
    constexpr uint64_t kFnvPrime = 0x100000001B3ULL;

    uint64_t h = kFnvOffsetBasis;
    auto mix_byte = [&](uint8_t b) noexcept {
        h ^= static_cast<uint64_t>(b);
        h *= kFnvPrime;
    };
    auto mix_u32 = [&](uint32_t v) noexcept {
        mix_byte(static_cast<uint8_t>(v & 0xFFu));
        mix_byte(static_cast<uint8_t>((v >> 8) & 0xFFu));
        mix_byte(static_cast<uint8_t>((v >> 16) & 0xFFu));
        mix_byte(static_cast<uint8_t>((v >> 24) & 0xFFu));
    };
    auto mix_u64 = [&](uint64_t v) noexcept {
        for (unsigned shift = 0; shift < 64; shift += 8) {
            mix_byte(static_cast<uint8_t>((v >> shift) & 0xFFu));
        }
    };

    // Domain tag ("IE1M") separates match state checkpoints from unrelated FNV hashes.
    mix_byte('I');
    mix_byte('E');
    mix_byte('1');
    mix_byte('M');
    mix_u64(rng_seed);
    mix_u32(tick);
    mix_byte(static_cast<uint8_t>(phase));
    mix_byte(score_home);
    mix_byte(score_away);

    const size_t effective_len = (ram_snapshot != nullptr) ? ram_snapshot_len : 0u;
    mix_u64(static_cast<uint64_t>(effective_len));
    for (size_t i = 0; i < effective_len; ++i) {
        mix_byte(ram_snapshot[i]);
    }
    return h;
}

bool valid_trade_items(const std::vector<TradeItem>& items) noexcept {
    if (items.size() > kMaxTradeItems) return false;
    for (const TradeItem& it : items) {
        if (it.qty < 1 || it.qty > kMaxTradeItemQty) return false;
    }
    return true;
}

// --- Strict UTF-8 validation (RFC 3629) ------------------------------------------

bool is_valid_utf8(std::string_view text) noexcept {
    const auto* p = reinterpret_cast<const uint8_t*>(text.data());
    const size_t n = text.size();
    size_t i = 0;
    while (i < n) {
        const uint8_t b0 = p[i];
        if (b0 < 0x80) {
            ++i;
            continue;
        }
        if (b0 >= 0xC2 && b0 <= 0xDF) {
            if (i + 1 >= n) return false;
            const uint8_t b1 = p[i + 1];
            if ((b1 & 0xC0) != 0x80) return false;
            i += 2;
            continue;
        }
        if (b0 >= 0xE0 && b0 <= 0xEF) {
            if (i + 2 >= n) return false;
            const uint8_t b1 = p[i + 1];
            const uint8_t b2 = p[i + 2];
            if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return false;
            if (b0 == 0xE0 && b1 < 0xA0) return false;  // overlong
            if (b0 == 0xED && b1 >= 0xA0) return false;  // UTF-16 surrogates U+D800..U+DFFF
            i += 3;
            continue;
        }
        if (b0 >= 0xF0 && b0 <= 0xF4) {
            if (i + 3 >= n) return false;
            const uint8_t b1 = p[i + 1];
            const uint8_t b2 = p[i + 2];
            const uint8_t b3 = p[i + 3];
            if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) return false;
            if (b0 == 0xF0 && b1 < 0x90) return false;  // overlong
            if (b0 == 0xF4 && b1 > 0x8F) return false;  // > U+10FFFF
            i += 4;
            continue;
        }
        return false;
    }
    return true;
}

// --- ClientMessage encode / decode -----------------------------------------------

bool encode_client_message(const ClientMessage& msg, std::string& out_json) {
    if (const auto* state = std::get_if<ClientStateMessage>(&msg)) {
        if (state->json.size() > kMaxWsFrameBytes || !is_valid_utf8(state->json)) return false;
        out_json = state->json;
        return true;
    }
    JsonWriter w;
    w.begin_obj();
    std::visit(
        [&w](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, ClientHello>) {
                w.key("type");
                w.write_string("hello");
                w.comma();
                w.key("protocol_version");
                w.write_u64(m.protocol_version);
                w.comma();
                w.key("ticket");
                w.write_string(m.ticket);
                w.comma();
                w.key("engine_version");
                w.write_string(m.engine_version);
                if (!m.game_data.empty()) {
                    w.comma();
                    w.key("game_data");
                    w.write_string(m.game_data);
                }
            } else if constexpr (std::is_same_v<T, ClientPing>) {
                w.key("type");
                w.write_string("ping");
                w.comma();
                w.key("seq");
                w.write_u64(m.seq);
            } else if constexpr (std::is_same_v<T, ClientMove>) {
                w.key("type");
                w.write_string("move");
                w.comma();
                w.key("map_id");
                w.write_u64(m.map_id);
                w.comma();
                w.key("x");
                w.write_f32(m.x);
                w.comma();
                w.key("y");
                w.write_f32(m.y);
                w.comma();
                w.key("z");
                w.write_f32(m.z);
                w.comma();
                w.key("dir");
                w.write_u64(m.dir);
                w.comma();
                w.key("anim");
                w.write_u64(m.anim);
                w.comma();
                w.key("busy");
                w.write_bool(m.busy);
            } else if constexpr (std::is_same_v<T, ClientSwitchChannel>) {
                w.key("type");
                w.write_string("switch_channel");
                w.comma();
                w.key("channel_id");
                w.write_u64(m.channel_id);
            } else if constexpr (std::is_same_v<T, ClientChat>) {
                w.key("type");
                w.write_string("chat");
                w.comma();
                w.key("channel");
                write_chat_channel(w, m.channel);
                w.comma();
                w.key("text");
                w.write_string(m.text);
            } else if constexpr (std::is_same_v<T, ClientCreateRoom>) {
                w.key("type");
                w.write_string("create_room");
                w.comma();
                w.key("kind");
                w.write_string(room_kind_str(m.kind));
                w.comma();
                w.key("max_players");
                w.write_u64(m.max_players);
            } else if constexpr (std::is_same_v<T, ClientJoinRoom>) {
                w.key("type");
                w.write_string("join_room");
                w.comma();
                w.key("code");
                w.write_string(m.code);
            } else if constexpr (std::is_same_v<T, ClientLeaveRoom>) {
                w.key("type");
                w.write_string("leave_room");
            } else if constexpr (std::is_same_v<T, ClientRoomRelay>) {
                w.key("type");
                w.write_string("room_relay");
                w.comma();
                w.key("payload_b64");
                w.write_string(m.payload_b64);
            } else if constexpr (std::is_same_v<T, ClientJoinMatchmaking>) {
                w.key("type");
                w.write_string("join_matchmaking");
                w.comma();
                w.key("mode");
                w.write_string(match_mode_str(m.mode));
            } else if constexpr (std::is_same_v<T, ClientLeaveMatchmaking>) {
                w.key("type");
                w.write_string("leave_matchmaking");
            } else if constexpr (std::is_same_v<T, ClientMatchChallenge>) {
                w.key("type");
                w.write_string("match_challenge");
                w.comma();
                w.key("target_character_id");
                w.write_string(m.target_character_id);
            } else if constexpr (std::is_same_v<T, ClientMatchChallengeRespond>) {
                w.key("type");
                w.write_string("match_challenge_respond");
                w.comma();
                w.key("challenge_id");
                w.write_string(m.challenge_id);
                w.comma();
                w.key("accept");
                w.write_bool(m.accept);
                if (m.reason) {
                    w.comma();
                    w.key("reason");
                    w.write_string(*m.reason);
                }
            } else if constexpr (std::is_same_v<T, ClientMatchFrame>) {
                w.key("type");
                w.write_string("match_frame");
                write_match_frame_fields(w, m.frame, true);
            } else if constexpr (std::is_same_v<T, ClientMatchGoalEvent>) {
                w.key("type");
                w.write_string("match_goal_event");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("tick");
                w.write_u64(m.tick);
                w.comma();
                w.key("scorer_side");
                w.write_string(match_side_str(m.scorer_side));
            } else if constexpr (std::is_same_v<T, ClientMatchPhaseEvent>) {
                w.key("type");
                w.write_string("match_phase_event");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("tick");
                w.write_u64(m.tick);
                w.comma();
                w.key("next_phase");
                w.write_string(match_phase_str(m.next_phase));
            } else if constexpr (std::is_same_v<T, ClientMatchSpectate>) {
                w.key("type");
                w.write_string("match_spectate");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
            } else if constexpr (std::is_same_v<T, ClientMatchLeaveSpectate>) {
                w.key("type");
                w.write_string("match_leave_spectate");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
            } else if constexpr (std::is_same_v<T, ClientMatchReconnect>) {
                w.key("type");
                w.write_string("match_reconnect");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
            } else if constexpr (std::is_same_v<T, ClientSubmitMatchResult>) {
                w.key("type");
                w.write_string("submit_match_result");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("my_score");
                w.write_u64(m.my_score);
                w.comma();
                w.key("opponent_score");
                w.write_u64(m.opponent_score);
                w.comma();
                w.key("forfeited");
                w.write_bool(m.forfeited);
                if (m.my_shootout) {
                    w.comma();
                    w.key("my_shootout");
                    w.write_u64(*m.my_shootout);
                }
                if (m.opponent_shootout) {
                    w.comma();
                    w.key("opponent_shootout");
                    w.write_u64(*m.opponent_shootout);
                }
            } else if constexpr (std::is_same_v<T, ClientTradeSetOffer>) {
                w.key("type");
                w.write_string("trade_set_offer");
                w.comma();
                w.key("items");
                write_trade_items(w, m.items);
            } else if constexpr (std::is_same_v<T, ClientTradeSetReady>) {
                w.key("type");
                w.write_string("trade_set_ready");
                w.comma();
                w.key("ready");
                w.write_bool(m.ready);
            } else if constexpr (std::is_same_v<T, ClientTradeConfirm>) {
                w.key("type");
                w.write_string("trade_confirm");
            } else if constexpr (std::is_same_v<T, ClientPartyInvite>) {
                w.key("type");
                w.write_string("party_invite");
                w.comma();
                w.key("target_character_id");
                w.write_string(m.target_character_id);
            } else if constexpr (std::is_same_v<T, ClientPartyRespond>) {
                w.key("type");
                w.write_string("party_respond");
                w.comma();
                w.key("party_id");
                w.write_string(m.party_id);
                w.comma();
                w.key("accept");
                w.write_bool(m.accept);
            } else if constexpr (std::is_same_v<T, ClientPartyLeave>) {
                w.key("type");
                w.write_string("party_leave");
            } else if constexpr (std::is_same_v<T, ClientPartyKick>) {
                w.key("type");
                w.write_string("party_kick");
                w.comma();
                w.key("target_character_id");
                w.write_string(m.target_character_id);
            } else if constexpr (std::is_same_v<T, ClientPartySyncChannel>) {
                w.key("type");
                w.write_string("party_sync_channel");
            }
        },
        msg);
    w.end_obj();
    if (!w.ok() || w.str().size() > kMaxWsFrameBytes) return false;
    out_json = w.str();
    return true;
}

bool decode_client_message(std::string_view json, ClientMessage& out_msg) {
    JsonVal root;
    JsonParser parser(json);
    if (!parser.parse(root) || root.kind != JsonVal::Kind::Object) return false;

    std::string type;
    if (!req_string(root, "type", type)) return false;

    if (type == "hello") {
        ClientHello m;
        if (!req_uint(root, "protocol_version", m.protocol_version) ||
            !req_string(root, "ticket", m.ticket) ||
            !req_string(root, "engine_version", m.engine_version)) {
            return false;
        }
        if (root.find("game_data") && !req_string(root, "game_data", m.game_data)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "ping") {
        ClientPing m;
        if (!req_uint(root, "seq", m.seq)) return false;
        out_msg = m;
        return true;
    }
    if (type == "move") {
        ClientMove m;
        if (!req_uint(root, "map_id", m.map_id) ||
            !req_f32(root, "x", m.x) ||
            !req_f32(root, "y", m.y) ||
            !req_f32(root, "z", m.z) ||
            !req_uint(root, "dir", m.dir) ||
            !req_uint(root, "anim", m.anim) ||
            !opt_bool(root, "busy", false, m.busy)) {
            return false;
        }
        out_msg = m;
        return true;
    }
    if (type == "switch_channel") {
        ClientSwitchChannel m;
        if (!req_uint(root, "channel_id", m.channel_id)) return false;
        out_msg = m;
        return true;
    }
    if (type == "chat") {
        ClientChat m;
        const JsonVal* ch = root.find("channel");
        if (!ch || !decode_chat_channel(*ch, m.channel) || !req_string(root, "text", m.text)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "create_room") {
        ClientCreateRoom m;
        if (!req_room_kind(root, "kind", m.kind) || !req_uint(root, "max_players", m.max_players)) {
            return false;
        }
        out_msg = m;
        return true;
    }
    if (type == "join_room") {
        ClientJoinRoom m;
        if (!req_string(root, "code", m.code)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "leave_room") {
        out_msg = ClientLeaveRoom{};
        return true;
    }
    if (type == "room_relay") {
        ClientRoomRelay m;
        if (!req_string(root, "payload_b64", m.payload_b64)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "join_matchmaking") {
        ClientJoinMatchmaking m;
        if (!req_match_mode(root, "mode", m.mode)) return false;
        out_msg = m;
        return true;
    }
    if (type == "leave_matchmaking") {
        out_msg = ClientLeaveMatchmaking{};
        return true;
    }
    if (type == "match_challenge") {
        ClientMatchChallenge m;
        if (!req_string(root, "target_character_id", m.target_character_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_challenge_respond") {
        ClientMatchChallengeRespond m;
        if (!req_string(root, "challenge_id", m.challenge_id) ||
            !req_bool(root, "accept", m.accept) ||
            !opt_nullable_string(root, "reason", m.reason)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_frame") {
        ClientMatchFrame m;
        if (!decode_match_frame_fields(root, m.frame)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_goal_event") {
        ClientMatchGoalEvent m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_uint(root, "tick", m.tick) ||
            !req_match_side(root, "scorer_side", m.scorer_side)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_phase_event") {
        ClientMatchPhaseEvent m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_uint(root, "tick", m.tick) ||
            !req_match_phase(root, "next_phase", m.next_phase)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_spectate") {
        ClientMatchSpectate m;
        if (!req_string(root, "match_id", m.match_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_leave_spectate") {
        ClientMatchLeaveSpectate m;
        if (!req_string(root, "match_id", m.match_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_reconnect") {
        ClientMatchReconnect m;
        if (!req_string(root, "match_id", m.match_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "submit_match_result") {
        ClientSubmitMatchResult m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_uint(root, "my_score", m.my_score) ||
            !req_uint(root, "opponent_score", m.opponent_score) ||
            !opt_bool(root, "forfeited", false, m.forfeited) ||
            !opt_nullable_uint(root, "my_shootout", m.my_shootout) ||
            !opt_nullable_uint(root, "opponent_shootout", m.opponent_shootout)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "trade_set_offer") {
        ClientTradeSetOffer m;
        const JsonVal* items = root.find("items");
        if (!items || !decode_trade_items(*items, m.items)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "trade_set_ready") {
        ClientTradeSetReady m;
        if (!req_bool(root, "ready", m.ready)) return false;
        out_msg = m;
        return true;
    }
    if (type == "trade_confirm") {
        out_msg = ClientTradeConfirm{};
        return true;
    }
    if (type == "party_invite") {
        ClientPartyInvite m;
        if (!req_string(root, "target_character_id", m.target_character_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "party_respond") {
        ClientPartyRespond m;
        if (!req_string(root, "party_id", m.party_id) || !req_bool(root, "accept", m.accept)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "party_leave") {
        out_msg = ClientPartyLeave{};
        return true;
    }
    if (type == "party_kick") {
        ClientPartyKick m;
        if (!req_string(root, "target_character_id", m.target_character_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "party_sync_channel") {
        out_msg = ClientPartySyncChannel{};
        return true;
    }
    return false;
}

// --- ServerMessage encode / decode -----------------------------------------------

bool encode_server_message(const ServerMessage& msg, std::string& out_json) {
    if (const auto* state = std::get_if<ServerStateMessage>(&msg)) {
        out_json = state->json;
        return !out_json.empty();
    }
    JsonWriter w;
    w.begin_obj();
    std::visit(
        [&w](const auto& m) {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, ServerWelcome>) {
                w.key("type");
                w.write_string("welcome");
                w.comma();
                w.key("character_id");
                w.write_string(m.character_id);
                w.comma();
                w.key("name");
                w.write_string(m.name);
                w.comma();
                w.key("cartridge");
                w.write_string(cartridge_code(m.cartridge));
                w.comma();
                w.key("map_id");
                w.write_u64(m.map_id);
                w.comma();
                w.key("channel_id");
                w.write_u64(m.channel_id);
                w.comma();
                w.key("online_players");
                w.write_u64(m.online_players);
                w.comma();
                w.key("max_players");
                w.write_u64(m.max_players);
                w.comma();
                w.key("chat_restricted_by_age");
                w.write_bool(m.chat_restricted_by_age);
                w.comma();
                w.key("look");
                w.write_u64(m.look);
                if (m.avatar.present()) {
                    w.comma();
                    w.key("avatar");
                    write_avatar(w, m.avatar);
                }
            } else if constexpr (std::is_same_v<T, ServerQueued>) {
                w.key("type");
                w.write_string("queued");
                w.comma();
                w.key("position");
                w.write_u64(m.position);
                w.comma();
                w.key("queue_len");
                w.write_u64(m.queue_len);
                w.comma();
                w.key("online_players");
                w.write_u64(m.online_players);
                w.comma();
                w.key("max_players");
                w.write_u64(m.max_players);
                w.comma();
                w.key("estimated_wait_secs");
                w.write_u64(m.estimated_wait_secs);
            } else if constexpr (std::is_same_v<T, ServerPong>) {
                w.key("type");
                w.write_string("pong");
                w.comma();
                w.key("seq");
                w.write_u64(m.seq);
                w.comma();
                w.key("server_time_ms");
                w.write_i64(m.server_time_ms);
            } else if constexpr (std::is_same_v<T, ServerPresenceSnapshot>) {
                w.key("type");
                w.write_string("presence_snapshot");
                w.comma();
                w.key("map_id");
                w.write_u64(m.map_id);
                w.comma();
                w.key("channel_id");
                w.write_u64(m.channel_id);
                w.comma();
                w.key("players");
                w.begin_arr();
                for (size_t i = 0; i < m.players.size(); ++i) {
                    if (i > 0) w.comma();
                    w.begin_obj();
                    write_presence_fields(w, m.players[i], false);
                    w.end_obj();
                }
                w.end_arr();
            } else if constexpr (std::is_same_v<T, ServerPlayerMoved>) {
                w.key("type");
                w.write_string("player_moved");
                write_presence_fields(w, m.presence, true);
            } else if constexpr (std::is_same_v<T, ServerPlayerLeft>) {
                w.key("type");
                w.write_string("player_left");
                w.comma();
                w.key("character_id");
                w.write_string(m.character_id);
            } else if constexpr (std::is_same_v<T, ServerChatMessage>) {
                w.key("type");
                w.write_string("chat_message");
                w.comma();
                w.key("id");
                w.write_string(m.id);
                w.comma();
                w.key("channel");
                write_chat_channel(w, m.channel);
                w.comma();
                w.key("from_character_id");
                w.write_string(m.from_character_id);
                w.comma();
                w.key("from_name");
                w.write_string(m.from_name);
                w.comma();
                w.key("text");
                w.write_string(m.text);
                w.comma();
                w.key("sent_at_ms");
                w.write_i64(m.sent_at_ms);
            } else if constexpr (std::is_same_v<T, ServerRoomJoined>) {
                w.key("type");
                w.write_string("room_joined");
                w.comma();
                w.key("room_id");
                w.write_string(m.room_id);
                w.comma();
                w.key("code");
                w.write_string(m.code);
                w.comma();
                w.key("kind");
                w.write_string(room_kind_str(m.kind));
                w.comma();
                w.key("host_character_id");
                w.write_string(m.host_character_id);
                w.comma();
                w.key("members");
                w.begin_arr();
                for (size_t i = 0; i < m.members.size(); ++i) {
                    if (i > 0) w.comma();
                    w.write_string(m.members[i]);
                }
                w.end_arr();
                w.comma();
                w.key("max_players");
                w.write_u64(m.max_players);
            } else if constexpr (std::is_same_v<T, ServerRoomUpdated>) {
                w.key("type");
                w.write_string("room_updated");
                w.comma();
                w.key("room_id");
                w.write_string(m.room_id);
                w.comma();
                w.key("code");
                w.write_string(m.code);
                w.comma();
                w.key("host_character_id");
                w.write_string(m.host_character_id);
                w.comma();
                w.key("members");
                w.begin_arr();
                for (size_t i = 0; i < m.members.size(); ++i) {
                    if (i > 0) w.comma();
                    w.write_string(m.members[i]);
                }
                w.end_arr();
            } else if constexpr (std::is_same_v<T, ServerRoomLeft>) {
                w.key("type");
                w.write_string("room_left");
                w.comma();
                w.key("room_id");
                w.write_string(m.room_id);
            } else if constexpr (std::is_same_v<T, ServerRoomRelayed>) {
                w.key("type");
                w.write_string("room_relayed");
                w.comma();
                w.key("from_character_id");
                w.write_string(m.from_character_id);
                w.comma();
                w.key("payload_b64");
                w.write_string(m.payload_b64);
            } else if constexpr (std::is_same_v<T, ServerMatchmakingQueued>) {
                w.key("type");
                w.write_string("matchmaking_queued");
                w.comma();
                w.key("mode");
                w.write_string(match_mode_str(m.mode));
                w.comma();
                w.key("queue_size");
                w.write_u64(m.queue_size);
            } else if constexpr (std::is_same_v<T, ServerMatchFound>) {
                w.key("type");
                w.write_string("match_found");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("room_code");
                w.write_string(m.room_code);
                w.comma();
                w.key("opponent");
                write_match_opponent(w, m.opponent);
                w.comma();
                w.key("mode");
                w.write_string(match_mode_str(m.mode));
            } else if constexpr (std::is_same_v<T, ServerMatchChallenged>) {
                w.key("type");
                w.write_string("match_challenged");
                w.comma();
                w.key("challenge_id");
                w.write_string(m.challenge_id);
                w.comma();
                w.key("from_character_id");
                w.write_string(m.from_character_id);
                w.comma();
                w.key("from_name");
                w.write_string(m.from_name);
                w.comma();
                w.key("from_cartridge");
                w.write_string(cartridge_code(m.from_cartridge));
            } else if constexpr (std::is_same_v<T, ServerMatchChallengeDeclined>) {
                w.key("type");
                w.write_string("match_challenge_declined");
                w.comma();
                w.key("challenge_id");
                w.write_string(m.challenge_id);
                w.comma();
                w.key("by_character_id");
                w.write_string(m.by_character_id);
                if (m.reason) {
                    w.comma();
                    w.key("reason");
                    w.write_string(*m.reason);
                }
            } else if constexpr (std::is_same_v<T, ServerMatchSessionStarted>) {
                w.key("type");
                w.write_string("match_session_started");
                w.comma();
                w.key("session");
                write_match_session_snapshot(w, m.session);
                w.comma();
                w.key("your_side");
                w.write_string(match_side_str(m.your_side));
            } else if constexpr (std::is_same_v<T, ServerMatchFrameAck>) {
                w.key("type");
                w.write_string("match_frame_ack");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("seq");
                w.write_u64(m.seq);
                w.comma();
                w.key("server_seq");
                w.write_u64(m.server_seq);
                w.comma();
                w.key("tick");
                w.write_u64(m.tick);
            } else if constexpr (std::is_same_v<T, ServerMatchFrameRelayed>) {
                w.key("type");
                w.write_string("match_frame_relayed");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("from_character_id");
                w.write_string(m.from_character_id);
                w.comma();
                w.key("side");
                w.write_string(match_side_str(m.side));
                w.comma();
                w.key("server_seq");
                w.write_u64(m.server_seq);
                w.comma();
                w.key("frame");
                w.begin_obj();
                write_match_frame_fields(w, m.frame, false);
                w.end_obj();
            } else if constexpr (std::is_same_v<T, ServerMatchScoreUpdated>) {
                w.key("type");
                w.write_string("match_score_updated");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("tick");
                w.write_u64(m.tick);
                w.comma();
                w.key("score_home");
                w.write_u64(m.score_home);
                w.comma();
                w.key("score_away");
                w.write_u64(m.score_away);
                w.comma();
                w.key("scorer_side");
                w.write_string(match_side_str(m.scorer_side));
            } else if constexpr (std::is_same_v<T, ServerMatchPhaseChanged>) {
                w.key("type");
                w.write_string("match_phase_changed");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("tick");
                w.write_u64(m.tick);
                w.comma();
                w.key("phase");
                w.write_string(match_phase_str(m.phase));
            } else if constexpr (std::is_same_v<T, ServerMatchDesyncWarning>) {
                w.key("type");
                w.write_string("match_desync_warning");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("tick");
                w.write_u64(m.tick);
                w.comma();
                w.key("mismatch_count");
                w.write_u64(m.mismatch_count);
                w.comma();
                w.key("max_mismatches");
                w.write_u64(m.max_mismatches);
                w.comma();
                w.key("aborted");
                w.write_bool(m.aborted);
            } else if constexpr (std::is_same_v<T, ServerMatchSpectateStarted>) {
                w.key("type");
                w.write_string("match_spectate_started");
                w.comma();
                w.key("session");
                write_match_session_snapshot(w, m.session);
            } else if constexpr (std::is_same_v<T, ServerMatchSpectateEnded>) {
                w.key("type");
                w.write_string("match_spectate_ended");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("reason");
                w.write_string(m.reason);
            } else if constexpr (std::is_same_v<T, ServerMatchPlayerDisconnected>) {
                w.key("type");
                w.write_string("match_player_disconnected");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("character_id");
                w.write_string(m.character_id);
                w.comma();
                w.key("side");
                w.write_string(match_side_str(m.side));
                w.comma();
                w.key("grace_secs");
                w.write_u64(m.grace_secs);
            } else if constexpr (std::is_same_v<T, ServerMatchPlayerReconnected>) {
                w.key("type");
                w.write_string("match_player_reconnected");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("character_id");
                w.write_string(m.character_id);
                w.comma();
                w.key("side");
                w.write_string(match_side_str(m.side));
            } else if constexpr (std::is_same_v<T, ServerMatchReconnected>) {
                w.key("type");
                w.write_string("match_reconnected");
                w.comma();
                w.key("session");
                write_match_session_snapshot(w, m.session);
                w.comma();
                w.key("your_side");
                w.write_string(match_side_str(m.your_side));
                w.comma();
                w.key("last_ack_seq");
                w.write_u64(m.last_ack_seq);
            } else if constexpr (std::is_same_v<T, ServerMatchCompleted>) {
                w.key("type");
                w.write_string("match_completed");
                w.comma();
                w.key("match_id");
                w.write_string(m.match_id);
                w.comma();
                w.key("status");
                w.write_string(match_status_str(m.status));
                w.comma();
                w.key("elo_delta");
                w.write_i64(m.elo_delta);
                w.comma();
                w.key("new_elo");
                w.write_i64(m.new_elo);
            } else if constexpr (std::is_same_v<T, ServerTradeStateUpdated>) {
                w.key("type");
                w.write_string("trade_state_updated");
                w.comma();
                w.key("room_id");
                w.write_string(m.room_id);
                w.comma();
                w.key("revision");
                w.write_u64(m.revision);
                w.comma();
                w.key("participants");
                w.begin_arr();
                for (size_t i = 0; i < m.participants.size(); ++i) {
                    if (i > 0) w.comma();
                    write_trade_participant(w, m.participants[i]);
                }
                w.end_arr();
            } else if constexpr (std::is_same_v<T, ServerTradeCompleted>) {
                w.key("type");
                w.write_string("trade_completed");
                w.comma();
                w.key("trade_id");
                w.write_string(m.trade_id);
                w.comma();
                w.key("received");
                write_trade_items(w, m.received);
            } else if constexpr (std::is_same_v<T, ServerTradeCancelled>) {
                w.key("type");
                w.write_string("trade_cancelled");
                w.comma();
                w.key("room_id");
                w.write_string(m.room_id);
                w.comma();
                w.key("reason");
                w.write_string(m.reason);
            } else if constexpr (std::is_same_v<T, ServerPartyInvited>) {
                w.key("type");
                w.write_string("party_invited");
                w.comma();
                w.key("party_id");
                w.write_string(m.party_id);
                w.comma();
                w.key("from_character_id");
                w.write_string(m.from_character_id);
                w.comma();
                w.key("from_name");
                w.write_string(m.from_name);
            } else if constexpr (std::is_same_v<T, ServerPartyUpdated>) {
                w.key("type");
                w.write_string("party_updated");
                w.comma();
                w.key("party_id");
                w.write_string(m.party_id);
                w.comma();
                w.key("leader_character_id");
                w.write_string(m.leader_character_id);
                w.comma();
                w.key("members");
                w.begin_arr();
                for (size_t i = 0; i < m.members.size(); ++i) {
                    if (i > 0) w.comma();
                    write_party_member(w, m.members[i]);
                }
                w.end_arr();
            } else if constexpr (std::is_same_v<T, ServerPartyDisbanded>) {
                w.key("type");
                w.write_string("party_disbanded");
                w.comma();
                w.key("party_id");
                w.write_string(m.party_id);
                w.comma();
                w.key("reason");
                w.write_string(m.reason);
            } else if constexpr (std::is_same_v<T, ServerFriendStatusChanged>) {
                w.key("type");
                w.write_string("friend_status_changed");
                w.comma();
                w.key("character_id");
                w.write_string(m.character_id);
                w.comma();
                w.key("online");
                w.write_bool(m.online);
                w.comma();
                w.key("map_id");
                if (m.map_id.has_value()) {
                    w.write_u64(*m.map_id);
                } else {
                    w.write_null();
                }
                w.comma();
                w.key("channel_id");
                if (m.channel_id.has_value()) {
                    w.write_u64(*m.channel_id);
                } else {
                    w.write_null();
                }
                if (m.name.has_value()) {  // Same as ie-protocol: only when set.
                    w.comma();
                    w.key("name");
                    w.write_string(*m.name);
                }
            } else if constexpr (std::is_same_v<T, ServerError>) {
                w.key("type");
                w.write_string("error");
                w.comma();
                w.key("code");
                w.write_string(m.code);
                w.comma();
                w.key("message");
                w.write_string(m.message);
                // Same as ie-protocol: the optional fields only when set.
                if (m.muted_until.has_value()) {
                    w.comma();
                    w.key("muted_until");
                    w.write_string(*m.muted_until);
                }
                if (m.retry_after_secs.has_value()) {
                    w.comma();
                    w.key("retry_after_secs");
                    w.write_u64(*m.retry_after_secs);
                }
                if (m.permanent) {
                    w.comma();
                    w.key("permanent");
                    w.write_bool(true);
                }
            }
        },
        msg);
    w.end_obj();
    if (!w.ok() || w.str().size() > kMaxWsFrameBytes) return false;
    out_json = w.str();
    return true;
}

bool decode_server_message(std::string_view json, ServerMessage& out_msg) {
    JsonVal root;
    JsonParser parser(json);
    if (!parser.parse(root) || root.kind != JsonVal::Kind::Object) return false;

    std::string type;
    if (!req_string(root, "type", type)) return false;

    if (type == "welcome") {
        ServerWelcome m;
        if (!req_string(root, "character_id", m.character_id) ||
            !req_string(root, "name", m.name) ||
            !req_cartridge(root, "cartridge", m.cartridge) ||
            !req_uint(root, "map_id", m.map_id) ||
            !req_uint(root, "channel_id", m.channel_id) ||
            !req_uint(root, "online_players", m.online_players) ||
            !req_uint(root, "max_players", m.max_players) ||
            !req_bool(root, "chat_restricted_by_age", m.chat_restricted_by_age) ||
            !opt_uint(root, "look", kDefaultLook, m.look) ||
            !opt_bool(root, "player_match", false, m.player_match) ||
            !opt_bool(root, "dev_tools", false, m.dev_tools)) {
            return false;
        }
        decode_avatar(root, m.avatar);
        const JsonVal* held = root.find("state");
        if (held && held->kind == JsonVal::Kind::Object) m.state_json = std::string(json);
        out_msg = std::move(m);
        return true;
    }
    if (type.starts_with("state_")) {
        out_msg = ServerStateMessage{std::string(json)};
        return true;
    }
    if (type == "queued") {
        ServerQueued m;
        if (!req_uint(root, "position", m.position) ||
            !req_uint(root, "queue_len", m.queue_len) ||
            !req_uint(root, "online_players", m.online_players) ||
            !req_uint(root, "max_players", m.max_players) ||
            !req_uint(root, "estimated_wait_secs", m.estimated_wait_secs)) {
            return false;
        }
        out_msg = m;
        return true;
    }
    if (type == "pong") {
        ServerPong m;
        if (!req_uint(root, "seq", m.seq) || !req_i64(root, "server_time_ms", m.server_time_ms)) {
            return false;
        }
        out_msg = m;
        return true;
    }
    if (type == "presence_snapshot") {
        ServerPresenceSnapshot m;
        const JsonVal* players = root.find("players");
        if (!req_uint(root, "map_id", m.map_id) ||
            !req_uint(root, "channel_id", m.channel_id) ||
            !players || players->kind != JsonVal::Kind::Array) {
            return false;
        }
        m.players.reserve(players->arr.size());
        for (const JsonVal& el : players->arr) {
            if (el.kind != JsonVal::Kind::Object) return false;
            PlayerPresence p;
            if (!decode_presence_fields(el, p)) return false;
            m.players.push_back(std::move(p));
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "player_moved") {
        ServerPlayerMoved m;
        if (!decode_presence_fields(root, m.presence)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "player_left") {
        ServerPlayerLeft m;
        if (!req_string(root, "character_id", m.character_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "chat_message") {
        ServerChatMessage m;
        const JsonVal* ch = root.find("channel");
        if (!req_string(root, "id", m.id) ||
            !ch || !decode_chat_channel(*ch, m.channel) ||
            !req_string(root, "from_character_id", m.from_character_id) ||
            !req_string(root, "from_name", m.from_name) ||
            !req_string(root, "text", m.text) ||
            !req_i64(root, "sent_at_ms", m.sent_at_ms)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "room_joined") {
        ServerRoomJoined m;
        if (!req_string(root, "room_id", m.room_id) ||
            !req_string(root, "code", m.code) ||
            !req_room_kind(root, "kind", m.kind) ||
            !req_string(root, "host_character_id", m.host_character_id) ||
            !decode_string_array(root, "members", m.members) ||
            !req_uint(root, "max_players", m.max_players)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "room_updated") {
        ServerRoomUpdated m;
        if (!req_string(root, "room_id", m.room_id) ||
            !req_string(root, "code", m.code) ||
            !req_string(root, "host_character_id", m.host_character_id) ||
            !decode_string_array(root, "members", m.members)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "room_left") {
        ServerRoomLeft m;
        if (!req_string(root, "room_id", m.room_id)) return false;
        out_msg = std::move(m);
        return true;
    }
    if (type == "room_relayed") {
        ServerRoomRelayed m;
        if (!req_string(root, "from_character_id", m.from_character_id) ||
            !req_string(root, "payload_b64", m.payload_b64)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "matchmaking_queued") {
        ServerMatchmakingQueued m;
        if (!req_match_mode(root, "mode", m.mode) || !req_uint(root, "queue_size", m.queue_size)) {
            return false;
        }
        out_msg = m;
        return true;
    }
    if (type == "match_found") {
        ServerMatchFound m;
        const JsonVal* opp = root.find("opponent");
        if (!req_string(root, "match_id", m.match_id) ||
            !req_string(root, "room_code", m.room_code) ||
            !opp || !decode_match_opponent(*opp, m.opponent) ||
            !req_match_mode(root, "mode", m.mode)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_challenged") {
        ServerMatchChallenged m;
        if (!req_string(root, "challenge_id", m.challenge_id) ||
            !req_string(root, "from_character_id", m.from_character_id) ||
            !req_string(root, "from_name", m.from_name) ||
            !req_cartridge(root, "from_cartridge", m.from_cartridge)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_challenge_declined") {
        ServerMatchChallengeDeclined m;
        if (!req_string(root, "challenge_id", m.challenge_id) ||
            !req_string(root, "by_character_id", m.by_character_id) ||
            !opt_nullable_string(root, "reason", m.reason)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_session_started") {
        ServerMatchSessionStarted m;
        const JsonVal* sess = root.find("session");
        if (!sess || !decode_match_session_snapshot(*sess, m.session) ||
            !req_match_side(root, "your_side", m.your_side)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_frame_ack") {
        ServerMatchFrameAck m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_uint(root, "seq", m.seq) ||
            !req_uint(root, "server_seq", m.server_seq) ||
            !req_uint(root, "tick", m.tick)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_frame_relayed") {
        ServerMatchFrameRelayed m;
        const JsonVal* fr = root.find("frame");
        if (!req_string(root, "match_id", m.match_id) ||
            !req_string(root, "from_character_id", m.from_character_id) ||
            !req_match_side(root, "side", m.side) ||
            !req_uint(root, "server_seq", m.server_seq) ||
            !fr || !decode_match_frame_fields(*fr, m.frame)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_score_updated") {
        ServerMatchScoreUpdated m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_uint(root, "tick", m.tick) ||
            !req_uint(root, "score_home", m.score_home) ||
            !req_uint(root, "score_away", m.score_away) ||
            !req_match_side(root, "scorer_side", m.scorer_side)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_phase_changed") {
        ServerMatchPhaseChanged m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_uint(root, "tick", m.tick) ||
            !req_match_phase(root, "phase", m.phase)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_desync_warning") {
        ServerMatchDesyncWarning m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_uint(root, "tick", m.tick) ||
            !req_uint(root, "mismatch_count", m.mismatch_count) ||
            !req_uint(root, "max_mismatches", m.max_mismatches) ||
            !req_bool(root, "aborted", m.aborted)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_spectate_started") {
        ServerMatchSpectateStarted m;
        const JsonVal* sess = root.find("session");
        if (!sess || !decode_match_session_snapshot(*sess, m.session)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_spectate_ended") {
        ServerMatchSpectateEnded m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_string(root, "reason", m.reason)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_player_disconnected") {
        ServerMatchPlayerDisconnected m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_string(root, "character_id", m.character_id) ||
            !req_match_side(root, "side", m.side) ||
            !req_uint(root, "grace_secs", m.grace_secs)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_player_reconnected") {
        ServerMatchPlayerReconnected m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_string(root, "character_id", m.character_id) ||
            !req_match_side(root, "side", m.side)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_reconnected") {
        ServerMatchReconnected m;
        const JsonVal* sess = root.find("session");
        if (!sess || !decode_match_session_snapshot(*sess, m.session) ||
            !req_match_side(root, "your_side", m.your_side) ||
            !req_uint(root, "last_ack_seq", m.last_ack_seq)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "match_completed") {
        ServerMatchCompleted m;
        if (!req_string(root, "match_id", m.match_id) ||
            !req_match_status(root, "status", m.status) ||
            !req_i32(root, "elo_delta", m.elo_delta) ||
            !req_i32(root, "new_elo", m.new_elo)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "trade_state_updated") {
        ServerTradeStateUpdated m;
        const JsonVal* parts = root.find("participants");
        if (!req_string(root, "room_id", m.room_id) ||
            !req_uint(root, "revision", m.revision) ||
            !parts || parts->kind != JsonVal::Kind::Array) {
            return false;
        }
        m.participants.reserve(parts->arr.size());
        for (const JsonVal& el : parts->arr) {
            TradeParticipantState ps;
            if (!decode_trade_participant(el, ps)) return false;
            m.participants.push_back(std::move(ps));
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "trade_completed") {
        ServerTradeCompleted m;
        const JsonVal* recv = root.find("received");
        if (!req_string(root, "trade_id", m.trade_id) ||
            !recv || !decode_trade_items(*recv, m.received)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "trade_cancelled") {
        ServerTradeCancelled m;
        if (!req_string(root, "room_id", m.room_id) || !req_string(root, "reason", m.reason)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "party_invited") {
        ServerPartyInvited m;
        if (!req_string(root, "party_id", m.party_id) ||
            !req_string(root, "from_character_id", m.from_character_id) ||
            !req_string(root, "from_name", m.from_name)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "party_updated") {
        ServerPartyUpdated m;
        const JsonVal* members = root.find("members");
        if (!req_string(root, "party_id", m.party_id) ||
            !req_string(root, "leader_character_id", m.leader_character_id) ||
            !members || members->kind != JsonVal::Kind::Array) {
            return false;
        }
        m.members.reserve(members->arr.size());
        for (const JsonVal& el : members->arr) {
            PartyMember pm;
            if (!decode_party_member(el, pm)) return false;
            m.members.push_back(std::move(pm));
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "party_disbanded") {
        ServerPartyDisbanded m;
        if (!req_string(root, "party_id", m.party_id) || !req_string(root, "reason", m.reason)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "friend_status_changed") {
        ServerFriendStatusChanged m;
        if (!req_string(root, "character_id", m.character_id) ||
            !req_bool(root, "online", m.online) ||
            !opt_nullable_uint(root, "map_id", m.map_id) ||
            !opt_nullable_uint(root, "channel_id", m.channel_id) ||
            !opt_nullable_string(root, "name", m.name)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    if (type == "error") {
        ServerError m;
        if (!req_string(root, "code", m.code) || !req_string(root, "message", m.message) ||
            !opt_nullable_string(root, "muted_until", m.muted_until) ||
            !opt_nullable_uint(root, "retry_after_secs", m.retry_after_secs) ||
            !opt_bool(root, "permanent", false, m.permanent)) {
            return false;
        }
        out_msg = std::move(m);
        return true;
    }
    return false;
}

// --- Configuration & URL security validation -------------------------------------

void OnlineConfig::clear_secret() noexcept {
    if (!ticket.empty()) {
        secure_zero(ticket.data(), ticket.size());
        ticket.clear();
    }
}

bool load_online_config_from_env(OnlineConfig& out) {
    const char* raw_server = std::getenv("NTR_ONLINE_SERVER");
    const char* raw_ticket = std::getenv("NTR_ONLINE_TICKET");
    if (!raw_server || !*raw_server || !raw_ticket || !*raw_ticket) return false;

    const std::string_view server_sv = trim_ascii_ws(raw_server);
    const std::string_view ticket_sv = trim_ascii_ws(raw_ticket);
    if (server_sv.empty() || ticket_sv.empty()) return false;

    out.server_url.assign(server_sv);
    out.ticket.assign(ticket_sv);
    out.character_id.clear();
    out.channel_id = 0;
    out.reconnect_match_id.clear();

    if (const char* raw_char = std::getenv("NTR_ONLINE_CHARACTER_ID"); raw_char && *raw_char) {
        const std::string_view char_sv = trim_ascii_ws(raw_char);
        if (!char_sv.empty() && char_sv.size() <= 128 && is_printable_ascii(char_sv)) {
            out.character_id.assign(char_sv);
        }
    }
    if (const char* raw_ch = std::getenv("NTR_ONLINE_CHANNEL_ID"); raw_ch && *raw_ch) {
        const std::string_view ch_sv = trim_ascii_ws(raw_ch);
        uint16_t parsed_ch = 0;
        const auto res = std::from_chars(ch_sv.data(), ch_sv.data() + ch_sv.size(), parsed_ch);
        if (res.ec == std::errc{} && res.ptr == ch_sv.data() + ch_sv.size()) {
            out.channel_id = parsed_ch;
        }
    }
    if (const char* raw_mid = std::getenv("NTR_ONLINE_RECONNECT_MATCH_ID"); raw_mid && *raw_mid) {
        const std::string_view mid_sv = trim_ascii_ws(raw_mid);
        if (!mid_sv.empty() && mid_sv.size() <= 128 && is_printable_ascii(mid_sv)) {
            out.reconnect_match_id.assign(mid_sv);
        }
    }
    return true;
}

bool parse_and_validate_server_url(std::string_view url, ParsedServerUrl& out) {
    if (url.empty() || url.size() > 2048) return false;
    for (char c : url) {
        const auto u = static_cast<unsigned char>(c);
        if (u <= 0x20 || u >= 0x7F || c == '#') return false;
    }

    const size_t scheme_sep = url.find("://");
    if (scheme_sep == std::string_view::npos || scheme_sep == 0) return false;

    const std::string_view raw_scheme = url.substr(0, scheme_sep);
    bool use_tls = false;
    if (ascii_iequal(raw_scheme, "wss")) {
        use_tls = true;
    } else if (ascii_iequal(raw_scheme, "ws")) {
        use_tls = false;
    } else {
        return false;
    }

    const std::string_view rest = url.substr(scheme_sep + 3);
    if (rest.empty()) return false;

    const size_t path_pos = rest.find_first_of("/?");
    const std::string_view authority = (path_pos == std::string_view::npos) ? rest : rest.substr(0, path_pos);
    const std::string_view raw_path = (path_pos == std::string_view::npos) ? std::string_view{} : rest.substr(path_pos);

    if (authority.empty() || authority.find('@') != std::string_view::npos) return false;

    std::string host;
    bool is_ipv6 = false;
    std::string_view port_sv;

    if (authority.front() == '[') {
        is_ipv6 = true;
        const size_t close_br = authority.find(']');
        if (close_br == std::string_view::npos || close_br <= 1) return false;
        const std::string_view inner = authority.substr(1, close_br - 1);
        for (char c : inner) {
            const bool valid_v6 = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                                  (c >= 'A' && c <= 'F') || c == ':' || c == '.';
            if (!valid_v6) return false;
        }
        host.reserve(inner.size());
        for (char c : inner) host.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        if (close_br + 1 < authority.size()) {
            if (authority[close_br + 1] != ':') return false;
            port_sv = authority.substr(close_br + 2);
            if (port_sv.empty()) return false;
        }
    } else {
        if (authority.find('[') != std::string_view::npos || authority.find(']') != std::string_view::npos) {
            return false;
        }
        const size_t first_colon = authority.find(':');
        const size_t last_colon = authority.rfind(':');
        if (first_colon != last_colon) return false;  // unbracketed IPv6 or extra colon
        std::string_view host_sv = authority;
        if (first_colon != std::string_view::npos) {
            host_sv = authority.substr(0, first_colon);
            port_sv = authority.substr(first_colon + 1);
            if (port_sv.empty()) return false;
        }
        if (host_sv.empty() || host_sv.size() > 253) return false;
        if (host_sv.front() == '.' || host_sv.back() == '.' || host_sv.front() == '-' || host_sv.back() == '-') {
            return false;
        }
        bool prev_dot = false;
        for (char c : host_sv) {
            const bool ok_char = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                 (c >= '0' && c <= '9') || c == '-' || c == '.';
            if (!ok_char) return false;
            if (c == '.') {
                if (prev_dot) return false;
                prev_dot = true;
            } else {
                prev_dot = false;
            }
        }
        host.reserve(host_sv.size());
        for (char c : host_sv) host.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }

    const uint16_t default_port = use_tls ? 443 : 80;
    uint16_t port = default_port;
    if (!port_sv.empty()) {
        for (char c : port_sv) {
            if (c < '0' || c > '9') return false;
        }
        uint32_t parsed_port = 0;
        const auto res = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), parsed_port);
        if (res.ec != std::errc{} || res.ptr != port_sv.data() + port_sv.size() || parsed_port == 0 || parsed_port > 65535) {
            return false;
        }
        port = static_cast<uint16_t>(parsed_port);
    }

    const bool is_loopback = (host == "127.0.0.1" || host == "localhost" || (is_ipv6 && host == "::1"));
    if (!use_tls && !is_loopback) return false;

    std::string path;
    if (raw_path.empty()) {
        path = "/";
    } else if (raw_path.front() == '?') {
        path.reserve(raw_path.size() + 1);
        path.push_back('/');
        path.append(raw_path);
    } else {
        path.assign(raw_path);
    }

    std::string host_header = is_ipv6 ? ("[" + host + "]") : host;
    if (port != default_port) {
        host_header.push_back(':');
        host_header += std::to_string(port);
    }

    out.use_tls = use_tls;
    out.is_loopback = is_loopback;
    out.scheme = use_tls ? "wss" : "ws";
    out.host = std::move(host);
    out.host_header = std::move(host_header);
    out.port = port;
    out.path = std::move(path);
    return true;
}

// --- Clean-room SHA-1, Base64, CSPRNG, RFC 6455 handshake & framing --------------

std::array<uint8_t, 20> sha1_digest(const uint8_t* data, size_t len) noexcept {
    uint32_t state[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    uint8_t block[64];
    size_t offset = 0;

    while (len - offset >= 64) {
        sha1_compress(state, data + offset);
        offset += 64;
    }

    const size_t rem = len - offset;
    std::memset(block, 0, sizeof(block));
    if (rem > 0) std::memcpy(block, data + offset, rem);
    block[rem] = 0x80u;
    if (rem >= 56) {
        sha1_compress(state, block);
        std::memset(block, 0, sizeof(block));
    }

    const uint64_t bit_len = static_cast<uint64_t>(len) * 8u;
    for (int i = 0; i < 8; ++i) {
        block[56 + i] = static_cast<uint8_t>(bit_len >> (8 * (7 - i)));
    }
    sha1_compress(state, block);

    std::array<uint8_t, 20> digest{};
    for (int i = 0; i < 5; ++i) {
        digest[size_t(i * 4 + 0)] = static_cast<uint8_t>(state[i] >> 24);
        digest[size_t(i * 4 + 1)] = static_cast<uint8_t>(state[i] >> 16);
        digest[size_t(i * 4 + 2)] = static_cast<uint8_t>(state[i] >> 8);
        digest[size_t(i * 4 + 3)] = static_cast<uint8_t>(state[i]);
    }
    return digest;
}

std::string base64_encode(const uint8_t* data, size_t len) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);

    size_t i = 0;
    while (i + 3 <= len) {
        const uint32_t triple = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8) | uint32_t(data[i + 2]);
        out.push_back(kAlphabet[(triple >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3Fu]);
        out.push_back(kAlphabet[(triple >> 6) & 0x3Fu]);
        out.push_back(kAlphabet[triple & 0x3Fu]);
        i += 3;
    }

    const size_t rem = len - i;
    if (rem == 1) {
        const uint32_t triple = uint32_t(data[i]) << 16;
        out.push_back(kAlphabet[(triple >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3Fu]);
        out.push_back('=');
        out.push_back('=');
    } else if (rem == 2) {
        const uint32_t triple = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8);
        out.push_back(kAlphabet[(triple >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3Fu]);
        out.push_back(kAlphabet[(triple >> 6) & 0x3Fu]);
        out.push_back('=');
    }
    return out;
}

bool base64_decode(std::string_view input, std::vector<uint8_t>& out) {
    out.clear();
    if (input.size() % 4 != 0) return false;
    auto dec = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
        if (c >= '0' && c <= '9') return 52 + (c - '0');
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };

    out.reserve((input.size() / 4) * 3);
    for (size_t i = 0; i < input.size(); i += 4) {
        const char c0 = input[i];
        const char c1 = input[i + 1];
        const char c2 = input[i + 2];
        const char c3 = input[i + 3];
        const int v0 = dec(c0);
        const int v1 = dec(c1);
        if (v0 < 0 || v1 < 0) return false;

        if (c2 == '=') {
            if (c3 != '=' || i + 4 != input.size()) return false;
            if ((v1 & 0x0F) != 0) return false;  // non-canonical padding bits
            out.push_back(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
        } else if (c3 == '=') {
            if (i + 4 != input.size()) return false;
            const int v2 = dec(c2);
            if (v2 < 0 || (v2 & 0x03) != 0) return false;
            out.push_back(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
            out.push_back(static_cast<uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
        } else {
            const int v2 = dec(c2);
            const int v3 = dec(c3);
            if (v2 < 0 || v3 < 0) return false;
            out.push_back(static_cast<uint8_t>((v0 << 2) | (v1 >> 4)));
            out.push_back(static_cast<uint8_t>(((v1 & 0x0F) << 4) | (v2 >> 2)));
            out.push_back(static_cast<uint8_t>(((v2 & 0x03) << 6) | v3));
        }
    }
    return true;
}

bool csprng_bytes(uint8_t* out, size_t len) noexcept {
    if (len == 0) return true;
    if (!out) return false;
#ifdef _WIN32
    return ntr_w32::BCryptGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#elif defined(NTR_ONLINE_HAVE_ARC4RANDOM)
    arc4random_buf(out, len);
    return true;
#else
    size_t done = 0;
#if defined(NTR_ONLINE_HAVE_GETRANDOM)
    while (done < len) {
        const ssize_t r = ::getrandom(out + done, len - done, 0);
        if (r > 0) {
            done += static_cast<size_t>(r);
            continue;
        }
        if (r < 0 && errno == EINTR) continue;
        if (r < 0 && errno == ENOSYS) break;  // fallback to /dev/urandom
        return false;
    }
    if (done == len) return true;
#endif
    const int fd = ::open("/dev/urandom", O_RDONLY);
    if (fd < 0) return false;
    while (done < len) {
        const ssize_t r = ::read(fd, out + done, len - done);
        if (r > 0) {
            done += static_cast<size_t>(r);
            continue;
        }
        if (r < 0 && errno == EINTR) continue;
        ::close(fd);
        return false;
    }
    ::close(fd);
    return true;
#endif
}

std::string ws_compute_accept_key(std::string_view client_key) {
    std::string combined;
    combined.reserve(client_key.size() + 36);
    combined.append(client_key);
    combined.append(kWsGuid);
    const auto digest = sha1_digest(reinterpret_cast<const uint8_t*>(combined.data()), combined.size());
    return base64_encode(digest.data(), digest.size());
}

std::string ws_build_handshake_request(const ParsedServerUrl& url,
                                       std::string_view client_key,
                                       std::string_view engine_version) {
    std::string ua_ver = engine_version.empty() ? std::string(kDefaultEngineVersion) : std::string(engine_version);
    if (!is_printable_ascii(ua_ver) || ua_ver.size() > kMaxEngineVersionBytes) {
        ua_ver = kDefaultEngineVersion;
    }
    std::string req;
    req.reserve(256 + url.path.size() + url.host_header.size());
    req += "GET ";
    req += url.path;
    req += " HTTP/1.1\r\n";
    req += "Host: ";
    req += url.host_header;
    req += "\r\n";
    req += "Upgrade: websocket\r\n";
    req += "Connection: Upgrade\r\n";
    req += "Sec-WebSocket-Key: ";
    req += client_key;
    req += "\r\n";
    req += "Sec-WebSocket-Version: 13\r\n";
    req += "User-Agent: IE-Recomp/";
    req += ua_ver;
    req += "\r\n\r\n";
    return req;
}

bool ws_validate_handshake_response(std::string_view response_headers,
                                    std::string_view expected_accept) {
    if (response_headers.empty() || response_headers.size() > kMaxHttpHeaderBytes) return false;

    const size_t first_eol = response_headers.find("\r\n");
    if (first_eol == std::string_view::npos) return false;

    const std::string_view status_line = response_headers.substr(0, first_eol);
    // Expected: "HTTP/1.1 101 ..."
    if (status_line.size() < 12) return false;
    if (status_line.substr(0, 9) != "HTTP/1.1 ") return false;
    if (status_line.substr(9, 3) != "101") return false;
    if (status_line.size() > 12 && status_line[12] != ' ') return false;

    bool has_upgrade = false;
    bool has_connection = false;
    bool has_accept = false;

    size_t pos = first_eol + 2;
    while (pos < response_headers.size()) {
        size_t eol = response_headers.find("\r\n", pos);
        if (eol == std::string_view::npos) eol = response_headers.size();
        const std::string_view line = response_headers.substr(pos, eol - pos);
        pos = (eol + 2 <= response_headers.size()) ? eol + 2 : response_headers.size();
        if (line.empty()) break;

        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0) return false;
        const std::string_view name = trim_ascii_ws(line.substr(0, colon));
        const std::string_view value = trim_ascii_ws(line.substr(colon + 1));

        if (ascii_iequal(name, "Upgrade")) {
            if (header_has_token(value, "websocket")) has_upgrade = true;
        } else if (ascii_iequal(name, "Connection")) {
            if (header_has_token(value, "upgrade")) has_connection = true;
        } else if (ascii_iequal(name, "Sec-WebSocket-Accept")) {
            if (has_accept) return false;  // duplicate accept header
            if (!constant_time_equal(value, expected_accept)) return false;
            has_accept = true;
        }
    }

    return has_upgrade && has_connection && has_accept;
}

bool ws_encode_frame(WsOpcode opcode,
                     const uint8_t* payload,
                     size_t len,
                     bool mask,
                     const uint8_t mask_key[4],
                     std::vector<uint8_t>& out) {
    if (len > kMaxWsFrameBytes) return false;
    const uint8_t op_val = static_cast<uint8_t>(opcode);
    const bool is_control = (op_val & 0x08u) != 0;
    if (is_control && len > 125) return false;
    if (len > 0 && !payload) return false;
    if (mask && !mask_key) return false;

    const size_t header_len = 2 + (len <= 125 ? 0 : (len <= 65535 ? 2 : 8)) + (mask ? 4 : 0);
    out.reserve(out.size() + header_len + len);

    out.push_back(static_cast<uint8_t>(0x80u | (op_val & 0x0Fu)));
    const uint8_t mask_bit = mask ? 0x80u : 0x00u;
    if (len <= 125) {
        out.push_back(static_cast<uint8_t>(mask_bit | len));
    } else if (len <= 65535) {
        out.push_back(static_cast<uint8_t>(mask_bit | 126u));
        out.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>(len & 0xFFu));
    } else {
        out.push_back(static_cast<uint8_t>(mask_bit | 127u));
        const uint64_t len64 = static_cast<uint64_t>(len);
        for (int shift = 56; shift >= 0; shift -= 8) {
            out.push_back(static_cast<uint8_t>((len64 >> shift) & 0xFFu));
        }
    }

    if (mask) {
        out.insert(out.end(), mask_key, mask_key + 4);
        for (size_t i = 0; i < len; ++i) {
            out.push_back(static_cast<uint8_t>(payload[i] ^ mask_key[i & 3u]));
        }
    } else if (len > 0) {
        out.insert(out.end(), payload, payload + len);
    }
    return true;
}

bool ws_encode_client_frame(WsOpcode opcode,
                            const uint8_t* payload,
                            size_t len,
                            std::vector<uint8_t>& out) {
    uint8_t key[4] = {};
    if (!csprng_bytes(key, sizeof(key))) return false;
    return ws_encode_frame(opcode, payload, len, true, key, out);
}

WsFrameDecoder::WsFrameDecoder(size_t max_frame_bytes, bool require_unmasked) noexcept
    : max_frame_bytes_(max_frame_bytes == 0 ? kMaxWsFrameBytes : max_frame_bytes),
      require_unmasked_(require_unmasked) {}

void WsFrameDecoder::reset() noexcept {
    buf_.clear();
    read_pos_ = 0;
    in_fragment_ = false;
    fragment_opcode_ = WsOpcode::Text;
    fragment_buf_.clear();
}

bool WsFrameDecoder::append(const uint8_t* data, size_t len) {
    if (len == 0) return true;
    if (!data) return false;
    // Compact consumed prefix before appending so buffer stays bounded.
    if (read_pos_ > 0) {
        if (read_pos_ == buf_.size()) {
            buf_.clear();
        } else if (read_pos_ >= 4096 || buf_.size() + len > max_frame_bytes_ + 128) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(read_pos_));
        }
        read_pos_ = 0;
    }
    // Cap raw buffered bytes generously for pipelined frames without allowing unbounded OOM.
    const size_t max_buf = max_frame_bytes_ * 2 + 1024;
    if (buf_.size() - read_pos_ + len > max_buf) return false;
    buf_.insert(buf_.end(), data, data + len);
    return true;
}

WsDecodeStatus WsFrameDecoder::next_frame(WsFrame& out) {
    while (true) {
        const size_t avail = buf_.size() - read_pos_;
        if (avail < 2) return WsDecodeStatus::NeedMoreData;

        const uint8_t* p = buf_.data() + read_pos_;
        const uint8_t b0 = p[0];
        const uint8_t b1 = p[1];

        // RSV1..RSV3 must be 0 when no extensions are negotiated (RFC 6455 §5.2).
        if ((b0 & 0x70u) != 0) return WsDecodeStatus::ProtocolViolation;

        const bool fin = (b0 & 0x80u) != 0;
        const uint8_t op_raw = b0 & 0x0Fu;
        const bool masked = (b1 & 0x80u) != 0;
        if (require_unmasked_ && masked) return WsDecodeStatus::ProtocolViolation;

        const bool valid_opcode = (op_raw == 0x0u || op_raw == 0x1u || op_raw == 0x2u ||
                                   op_raw == 0x8u || op_raw == 0x9u || op_raw == 0xAu);
        if (!valid_opcode) return WsDecodeStatus::ProtocolViolation;

        const bool is_control = (op_raw & 0x08u) != 0;
        if (is_control && !fin) return WsDecodeStatus::ProtocolViolation;

        size_t hdr = 2;
        uint64_t payload_len = b1 & 0x7Fu;
        if (payload_len == 126u) {
            if (avail < hdr + 2) return WsDecodeStatus::NeedMoreData;
            payload_len = (uint64_t(p[hdr]) << 8) | uint64_t(p[hdr + 1]);
            if (payload_len < 126u) return WsDecodeStatus::ProtocolViolation;  // non-minimal length
            hdr += 2;
        } else if (payload_len == 127u) {
            if (avail < hdr + 8) return WsDecodeStatus::NeedMoreData;
            if ((p[hdr] & 0x80u) != 0) return WsDecodeStatus::ProtocolViolation;  // MSB must be 0
            payload_len = 0;
            for (int i = 0; i < 8; ++i) payload_len = (payload_len << 8) | uint64_t(p[hdr + i]);
            if (payload_len <= 65535u) return WsDecodeStatus::ProtocolViolation;  // non-minimal length
            hdr += 8;
        }

        if (is_control && payload_len > 125u) return WsDecodeStatus::ProtocolViolation;
        if (payload_len > max_frame_bytes_) return WsDecodeStatus::FrameTooLarge;

        const size_t mask_len = masked ? 4u : 0u;
        const uint64_t total_frame = static_cast<uint64_t>(hdr + mask_len) + payload_len;
        if (avail < total_frame) return WsDecodeStatus::NeedMoreData;

        const uint8_t* mask_key = masked ? (p + hdr) : nullptr;
        const uint8_t* payload_src = p + hdr + mask_len;
        const size_t plen = static_cast<size_t>(payload_len);

        auto copy_payload = [&](std::vector<uint8_t>& dst) {
            const size_t old_sz = dst.size();
            dst.resize(old_sz + plen);
            if (masked) {
                for (size_t i = 0; i < plen; ++i) {
                    dst[old_sz + i] = static_cast<uint8_t>(payload_src[i] ^ mask_key[i & 3u]);
                }
            } else if (plen > 0) {
                std::memcpy(dst.data() + old_sz, payload_src, plen);
            }
        };

        read_pos_ += static_cast<size_t>(total_frame);
        if (read_pos_ == buf_.size()) {
            buf_.clear();
            read_pos_ = 0;
        }

        const auto op = static_cast<WsOpcode>(op_raw);
        if (is_control) {
            out.opcode = op;
            out.payload.clear();
            copy_payload(out.payload);
            if (op == WsOpcode::Close) {
                if (out.payload.size() == 1) return WsDecodeStatus::ProtocolViolation;
                if (out.payload.size() > 2) {
                    const std::string_view reason(reinterpret_cast<const char*>(out.payload.data() + 2),
                                                  out.payload.size() - 2);
                    if (!is_valid_utf8(reason)) return WsDecodeStatus::ProtocolViolation;
                }
            }
            return WsDecodeStatus::FrameReady;
        }

        if (op == WsOpcode::Continuation) {
            if (!in_fragment_) return WsDecodeStatus::ProtocolViolation;
            if (fragment_buf_.size() + plen > max_frame_bytes_) {
                fragment_buf_.clear();
                in_fragment_ = false;
                return WsDecodeStatus::FrameTooLarge;
            }
            copy_payload(fragment_buf_);
            if (!fin) continue;  // wait for remaining fragments
            out.opcode = fragment_opcode_;
            out.payload = std::move(fragment_buf_);
            fragment_buf_.clear();
            in_fragment_ = false;
            if (out.opcode == WsOpcode::Text) {
                const std::string_view txt(reinterpret_cast<const char*>(out.payload.data()), out.payload.size());
                if (!is_valid_utf8(txt)) return WsDecodeStatus::ProtocolViolation;
            }
            return WsDecodeStatus::FrameReady;
        }

        // Data frame (Text or Binary).
        if (in_fragment_) return WsDecodeStatus::ProtocolViolation;
        if (!fin) {
            in_fragment_ = true;
            fragment_opcode_ = op;
            fragment_buf_.clear();
            copy_payload(fragment_buf_);
            continue;
        }

        out.opcode = op;
        out.payload.clear();
        copy_payload(out.payload);
        if (out.opcode == WsOpcode::Text) {
            const std::string_view txt(reinterpret_cast<const char*>(out.payload.data()), out.payload.size());
            if (!is_valid_utf8(txt)) return WsDecodeStatus::ProtocolViolation;
        }
        return WsDecodeStatus::FrameReady;
    }
}

// --- PlainSocketTransport (POSIX + Winsock2, loopback plaintext only) ------------

struct PlainSocketTransport::SocketState {
#ifdef _WIN32
    SOCKET fd = INVALID_SOCKET;
#else
    int fd = -1;
    int wake_read = -1;
    int wake_write = -1;
    std::mutex wake_mu;
#endif
    std::atomic<bool> connected{false};
};

PlainSocketTransport::PlainSocketTransport() noexcept = default;
PlainSocketTransport::~PlainSocketTransport() { close(); }

bool PlainSocketTransport::connect(const ParsedServerUrl& url, uint32_t timeout_ms) {
    close();
    // Never speak plaintext over a wss:// URL or to a non-loopback host.
    if (url.use_tls || !url.is_loopback) return false;

#ifdef _WIN32
    if (!ensure_winsock_initialized()) return false;
#endif

    struct addrinfo hints {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    const std::string port_str = std::to_string(url.port);
    struct addrinfo* res = nullptr;
#ifdef _WIN32
    if (ntr_w32::getaddrinfo(url.host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
#else
    if (::getaddrinfo(url.host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
#endif
        return false;
    }

    auto state = std::make_unique<SocketState>();
    bool ok = false;

    for (struct addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
#ifdef _WIN32
        SOCKET s = ntr_w32::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == INVALID_SOCKET) continue;

        u_long nonblock = 1;
        if (ntr_w32::ioctlsocket(s, FIONBIO, &nonblock) != 0) {
            ntr_w32::closesocket(s);
            continue;
        }
        const int one = 1;
        ntr_w32::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));

        int rc = ntr_w32::connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
        if (rc != 0) {
            const int err = ntr_w32::WSAGetLastError();
            if (err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
                ntr_w32::closesocket(s);
                continue;
            }
            WSAPOLLFD pfd{};
            pfd.fd = s;
            pfd.events = POLLWRNORM;
            const int pr = ntr_w32::WSAPoll(&pfd, 1, static_cast<INT>(timeout_ms));
            if (pr <= 0 || (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                ntr_w32::closesocket(s);
                continue;
            }
            int so_err = 0;
            int optlen = sizeof(so_err);
            if (ntr_w32::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &optlen) != 0 || so_err != 0) {
                ntr_w32::closesocket(s);
                continue;
            }
        }
        state->fd = s;
        state->connected.store(true, std::memory_order_release);
        ok = true;
        break;
#else
        int s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0) continue;

        const int flags = ::fcntl(s, F_GETFL, 0);
        if (flags < 0 || ::fcntl(s, F_SETFL, flags | O_NONBLOCK) != 0) {
            ::close(s);
            continue;
        }
        const int one = 1;
        ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#ifdef SO_NOSIGPIPE
        ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif

        int rc = ::connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0) {
            if (errno != EINPROGRESS) {
                ::close(s);
                continue;
            }
            const uint64_t deadline = monotonic_ms() + timeout_ms;
            bool ready = false;
            while (true) {
                const uint64_t now = monotonic_ms();
                const int wait_ms = (now >= deadline) ? 0 : static_cast<int>(std::min<uint64_t>(deadline - now, 100));
                pollfd pfd{s, POLLOUT, 0};
                const int pr = ::poll(&pfd, 1, wait_ms);
                if (pr > 0) {
                    if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) == 0) ready = true;
                    break;
                }
                if (pr < 0 && errno == EINTR) continue;
                if (now >= deadline) break;
            }
            if (!ready) {
                ::close(s);
                continue;
            }
            int so_err = 0;
            socklen_t optlen = sizeof(so_err);
            if (::getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &optlen) != 0 || so_err != 0) {
                ::close(s);
                continue;
            }
        }

        int p[2] = {-1, -1};
        if (::pipe(p) == 0) {
            ::fcntl(p[0], F_SETFL, O_NONBLOCK);
            ::fcntl(p[1], F_SETFL, O_NONBLOCK);
            state->wake_read = p[0];
            state->wake_write = p[1];
        }
        state->fd = s;
        state->connected.store(true, std::memory_order_release);
        ok = true;
        break;
#endif
    }

#ifdef _WIN32
    ntr_w32::freeaddrinfo(res);
#else
    ::freeaddrinfo(res);
#endif
    if (!ok) return false;
    sock_ = std::move(state);
    return true;
}

void PlainSocketTransport::close() {
    if (!sock_) return;
    sock_->connected.store(false, std::memory_order_release);
#ifdef _WIN32
    if (sock_->fd != INVALID_SOCKET) {
        ntr_w32::closesocket(sock_->fd);
        sock_->fd = INVALID_SOCKET;
    }
#else
    {
        std::lock_guard<std::mutex> lk(sock_->wake_mu);
        if (sock_->wake_write >= 0) {
            ::close(sock_->wake_write);
            sock_->wake_write = -1;
        }
    }
    if (sock_->wake_read >= 0) {
        ::close(sock_->wake_read);
        sock_->wake_read = -1;
    }
    if (sock_->fd >= 0) {
        ::close(sock_->fd);
        sock_->fd = -1;
    }
#endif
    sock_.reset();
}

bool PlainSocketTransport::is_connected() const {
    return sock_ != nullptr && sock_->connected.load(std::memory_order_acquire);
}

TransportIoResult PlainSocketTransport::read_nonblocking(uint8_t* buf, size_t cap, size_t& out_bytes) {
    out_bytes = 0;
    if (!is_connected() || !buf || cap == 0) return TransportIoResult::Disconnected;
#ifdef _WIN32
    const int n = ntr_w32::recv(sock_->fd, reinterpret_cast<char*>(buf), static_cast<int>(cap), 0);
    if (n > 0) {
        out_bytes = static_cast<size_t>(n);
        return TransportIoResult::Ok;
    }
    if (n == 0) {
        sock_->connected.store(false, std::memory_order_release);
        return TransportIoResult::Closed;
    }
    const int err = ntr_w32::WSAGetLastError();
    if (err == WSAEWOULDBLOCK) return TransportIoResult::WouldBlock;
    sock_->connected.store(false, std::memory_order_release);
    return TransportIoResult::Disconnected;
#else
    while (true) {
        const ssize_t n = ::recv(sock_->fd, buf, cap, 0);
        if (n > 0) {
            out_bytes = static_cast<size_t>(n);
            return TransportIoResult::Ok;
        }
        if (n == 0) {
            sock_->connected.store(false, std::memory_order_release);
            return TransportIoResult::Closed;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return TransportIoResult::WouldBlock;
        sock_->connected.store(false, std::memory_order_release);
        return TransportIoResult::Disconnected;
    }
#endif
}

TransportIoResult PlainSocketTransport::write_nonblocking(const uint8_t* buf, size_t len, size_t& out_bytes) {
    out_bytes = 0;
    if (!is_connected()) return TransportIoResult::Disconnected;
    if (len == 0) return TransportIoResult::Ok;
    if (!buf) return TransportIoResult::Disconnected;
#ifdef _WIN32
    const int n = ntr_w32::send(sock_->fd, reinterpret_cast<const char*>(buf), static_cast<int>(len), 0);
    if (n > 0) {
        out_bytes = static_cast<size_t>(n);
        return TransportIoResult::Ok;
    }
    const int err = ntr_w32::WSAGetLastError();
    if (err == WSAEWOULDBLOCK) return TransportIoResult::WouldBlock;
    sock_->connected.store(false, std::memory_order_release);
    return TransportIoResult::Disconnected;
#else
    while (true) {
        const ssize_t n = ::send(sock_->fd, buf, len, MSG_NOSIGNAL);
        if (n > 0) {
            out_bytes = static_cast<size_t>(n);
            return TransportIoResult::Ok;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return TransportIoResult::WouldBlock;
        sock_->connected.store(false, std::memory_order_release);
        return TransportIoResult::Disconnected;
    }
#endif
}

bool PlainSocketTransport::poll_ready(uint32_t timeout_ms, bool want_write) {
    if (!is_connected()) return false;
#ifdef _WIN32
    WSAPOLLFD pfd{};
    pfd.fd = sock_->fd;
    pfd.events = static_cast<SHORT>(POLLRDNORM | (want_write ? POLLWRNORM : 0));
    const INT slice = static_cast<INT>(std::min<uint32_t>(timeout_ms, 10u));
    return ntr_w32::WSAPoll(&pfd, 1, slice) > 0;
#else
    pollfd pfds[2]{};
    nfds_t nfds = 1;
    pfds[0].fd = sock_->fd;
    pfds[0].events = static_cast<short>(POLLIN | (want_write ? POLLOUT : 0));
    if (sock_->wake_read >= 0) {
        pfds[1].fd = sock_->wake_read;
        pfds[1].events = POLLIN;
        nfds = 2;
    }
    int r = 0;
    do {
        r = ::poll(pfds, nfds, static_cast<int>(timeout_ms));
    } while (r < 0 && errno == EINTR);
    if (nfds == 2 && (pfds[1].revents & POLLIN) != 0) {
        uint8_t drain[32];
        while (::read(sock_->wake_read, drain, sizeof(drain)) > 0) {}
    }
    return r > 0;
#endif
}

void PlainSocketTransport::wake() {
#ifndef _WIN32
    if (!sock_) return;
    std::lock_guard<std::mutex> lk(sock_->wake_mu);
    if (sock_->wake_write >= 0) {
        const uint8_t b = 1;
        const ssize_t ignored = ::write(sock_->wake_write, &b, 1);
        (void)ignored;
    }
#endif
}

// --- RemotePlayerTracker ---------------------------------------------------------

RemotePlayerTracker::RemotePlayerTracker(size_t max_players,
                                         uint64_t stale_timeout_ms,
                                         uint64_t default_interp_ms) noexcept
    : max_players_(max_players == 0 ? 1 : max_players),
      stale_timeout_ms_(stale_timeout_ms == 0 ? 1 : stale_timeout_ms),
      default_interp_ms_(default_interp_ms == 0 ? 1 : default_interp_ms) {}

void RemotePlayerTracker::clear() noexcept {
    players_.clear();
}

void RemotePlayerTracker::set_local_context(std::string local_character_id,
                                            uint32_t map_id,
                                            uint16_t channel_id) {
    const bool zone_changed = !has_context_ || current_map_id_ != map_id || current_channel_id_ != channel_id;
    local_character_id_ = std::move(local_character_id);
    current_map_id_ = map_id;
    current_channel_id_ = channel_id;
    has_context_ = true;
    if (zone_changed) {
        players_.clear();
    } else if (!local_character_id_.empty()) {
        apply_player_left(local_character_id_);
    }
}

void RemotePlayerTracker::apply_presence_snapshot(const ServerPresenceSnapshot& snapshot, uint64_t now_ms) {
    const bool same_zone = has_context_ &&
                           current_map_id_ == snapshot.map_id &&
                           current_channel_id_ == snapshot.channel_id;
    current_map_id_ = snapshot.map_id;
    current_channel_id_ = snapshot.channel_id;
    has_context_ = true;

    std::vector<RemotePlayerState> next;
    next.reserve(std::min(snapshot.players.size(), max_players_));

    for (const PlayerPresence& p : snapshot.players) {
        if (next.size() >= max_players_) break;
        if (p.character_id.empty() || p.character_id == local_character_id_) continue;
        if (!valid_position(p.map_id, p.x, p.y, p.z)) continue;
        if (p.map_id != snapshot.map_id || p.channel_id != snapshot.channel_id) continue;

        RemotePlayerState st;
        st.character_id = p.character_id;
        st.name = p.name;
        st.cartridge = p.cartridge;
        st.map_id = p.map_id;
        st.channel_id = p.channel_id;
        st.target_x = p.x;
        st.target_y = p.y;
        st.target_z = p.z;
        st.facing = p.dir;
        st.anim = p.anim;
        st.busy = p.busy;
        st.sprite_id = p.look;
        st.avatar = p.avatar;
        st.prev_update_ms = now_ms;
        st.last_update_ms = now_ms;
        st.interp_window_ms = default_interp_ms_;

        const RemotePlayerState* existing = same_zone ? find(p.character_id) : nullptr;
        if (existing) {
            st.club_tag = existing->club_tag;
            const float dx = p.x - existing->render_x;
            const float dy = p.y - existing->render_y;
            const float dz = p.z - existing->render_z;
            if (dx * dx + dy * dy + dz * dz <= kTeleportSnapDistSq) {
                st.prev_x = existing->render_x;
                st.prev_y = existing->render_y;
                st.prev_z = existing->render_z;
                st.render_x = existing->render_x;
                st.render_y = existing->render_y;
                st.render_z = existing->render_z;
            } else {
                st.prev_x = st.render_x = p.x;
                st.prev_y = st.render_y = p.y;
                st.prev_z = st.render_z = p.z;
            }
        } else {
            st.prev_x = st.render_x = p.x;
            st.prev_y = st.render_y = p.y;
            st.prev_z = st.render_z = p.z;
        }
        next.push_back(std::move(st));
    }
    players_ = std::move(next);
}

bool RemotePlayerTracker::apply_player_moved(const PlayerPresence& presence, uint64_t now_ms) {
    if (presence.character_id.empty() || presence.character_id == local_character_id_) return false;
    if (!valid_position(presence.map_id, presence.x, presence.y, presence.z)) return false;
    if (has_context_ && (presence.map_id != current_map_id_ || presence.channel_id != current_channel_id_)) {
        return false;
    }

    for (RemotePlayerState& st : players_) {
        if (st.character_id != presence.character_id) continue;
        const float dx = presence.x - st.render_x;
        const float dy = presence.y - st.render_y;
        const float dz = presence.z - st.render_z;
        if (dx * dx + dy * dy + dz * dz > kTeleportSnapDistSq) {
            st.prev_x = st.render_x = presence.x;
            st.prev_y = st.render_y = presence.y;
            st.prev_z = st.render_z = presence.z;
        } else {
            st.prev_x = st.render_x;
            st.prev_y = st.render_y;
            st.prev_z = st.render_z;
        }
        st.target_x = presence.x;
        st.target_y = presence.y;
        st.target_z = presence.z;
        st.name = presence.name;
        st.cartridge = presence.cartridge;
        st.map_id = presence.map_id;
        st.channel_id = presence.channel_id;
        st.facing = presence.dir;
        st.anim = presence.anim;
        st.busy = presence.busy;
        st.sprite_id = presence.look;
        st.avatar = presence.avatar;
        if (now_ms > st.last_update_ms) {
            const uint64_t dt = now_ms - st.last_update_ms;
            st.interp_window_ms = std::clamp<uint64_t>(dt, 50, 250);
        } else {
            st.interp_window_ms = default_interp_ms_;
        }
        st.prev_update_ms = now_ms;
        st.last_update_ms = now_ms;
        return true;
    }

    // Evict stale players first if we are at the deterministic cap.
    if (players_.size() >= max_players_) {
        tick(now_ms);
        if (players_.size() >= max_players_) return false;
    }

    RemotePlayerState st;
    st.character_id = presence.character_id;
    st.name = presence.name;
    st.cartridge = presence.cartridge;
    st.map_id = presence.map_id;
    st.channel_id = presence.channel_id;
    st.prev_x = st.target_x = st.render_x = presence.x;
    st.prev_y = st.target_y = st.render_y = presence.y;
    st.prev_z = st.target_z = st.render_z = presence.z;
    st.facing = presence.dir;
    st.anim = presence.anim;
    st.busy = presence.busy;
    st.sprite_id = presence.look;
    st.avatar = presence.avatar;
    st.prev_update_ms = now_ms;
    st.last_update_ms = now_ms;
    st.interp_window_ms = default_interp_ms_;
    players_.push_back(std::move(st));
    return true;
}

bool RemotePlayerTracker::apply_player_left(std::string_view character_id) {
    const auto it = std::find_if(players_.begin(), players_.end(), [&](const RemotePlayerState& st) {
        return st.character_id == character_id;
    });
    if (it == players_.end()) return false;
    players_.erase(it);
    return true;
}

bool RemotePlayerTracker::set_player_visuals(std::string_view character_id,
                                             uint16_t sprite_id,
                                             std::string club_tag) {
    for (RemotePlayerState& st : players_) {
        if (st.character_id == character_id) {
            st.sprite_id = sprite_id;
            st.club_tag = std::move(club_tag);
            return true;
        }
    }
    return false;
}

void RemotePlayerTracker::apply_server_message(const ServerMessage& msg, uint64_t now_ms) {
    if (const auto* w = std::get_if<ServerWelcome>(&msg)) {
        set_local_context(w->character_id, w->map_id, w->channel_id);
    } else if (const auto* snap = std::get_if<ServerPresenceSnapshot>(&msg)) {
        apply_presence_snapshot(*snap, now_ms);
    } else if (const auto* moved = std::get_if<ServerPlayerMoved>(&msg)) {
        apply_player_moved(moved->presence, now_ms);
    } else if (const auto* left = std::get_if<ServerPlayerLeft>(&msg)) {
        apply_player_left(left->character_id);
    }
}

size_t RemotePlayerTracker::tick(uint64_t now_ms) {
    size_t evicted = 0;
    auto it = players_.begin();
    while (it != players_.end()) {
        if (now_ms > it->last_update_ms && (now_ms - it->last_update_ms) >= stale_timeout_ms_) {
            it = players_.erase(it);
            ++evicted;
            continue;
        }
        const uint64_t elapsed = (now_ms > it->prev_update_ms) ? (now_ms - it->prev_update_ms) : 0;
        const uint64_t span = std::max<uint64_t>(it->interp_window_ms, 1);
        const float alpha = (elapsed >= span) ? 1.0f : (static_cast<float>(elapsed) / static_cast<float>(span));
        it->render_x = it->prev_x + (it->target_x - it->prev_x) * alpha;
        it->render_y = it->prev_y + (it->target_y - it->prev_y) * alpha;
        it->render_z = it->prev_z + (it->target_z - it->prev_z) * alpha;
        ++it;
    }
    return evicted;
}

const RemotePlayerState* RemotePlayerTracker::find(std::string_view character_id) const noexcept {
    for (const RemotePlayerState& st : players_) {
        if (st.character_id == character_id) return &st;
    }
    return nullptr;
}

// --- Real-time PvP match session client state machine (Roadmap 5.3) --------------

MatchSessionClient::MatchSessionClient(size_t relay_ring_capacity,
                                       size_t pending_history_capacity) noexcept
    : relay_cap_(relay_ring_capacity > 0 ? relay_ring_capacity : 1),
      pending_cap_(pending_history_capacity > 0 ? pending_history_capacity : 1) {}

void MatchSessionClient::clear_rings_locked() noexcept {
    relay_head_ = 0;
    relay_count_ = 0;
    relay_ring_.clear();
    relay_ring_.shrink_to_fit();
    unacked_frames_.clear();
    unacked_frames_.shrink_to_fit();
}

void MatchSessionClient::reset() noexcept {
    std::lock_guard<std::mutex> lk(mu_);
    state_ = RealtimeMatchState{};
    last_relayed_server_seq_ = {0, 0};
    last_relayed_frame_seq_ = {0, 0};
    clear_rings_locked();
    pending_challenges_.clear();
    pending_challenges_.shrink_to_fit();
}

void MatchSessionClient::apply_snapshot_locked(const MatchSessionSnapshot& snap, MatchLocalRole role) {
    state_.active = (snap.phase != MatchPhase::Finished);
    state_.completed = false;
    state_.reconnect_pending = false;
    state_.match_id = snap.match_id;
    state_.rng_seed = snap.rng_seed;
    state_.mode = snap.mode;
    state_.rated = snap.rated;
    state_.local_role = role;
    state_.home_character_id = snap.home_character_id;
    state_.home_name = snap.home_name;
    state_.home_cartridge = snap.home_cartridge;
    state_.away_character_id = snap.away_character_id;
    state_.away_name = snap.away_name;
    state_.away_cartridge = snap.away_cartridge;
    state_.phase = snap.phase;
    state_.score_home = snap.score_home;
    state_.score_away = snap.score_away;
    state_.tick = snap.tick;
    state_.spectator_count = snap.spectator_count;
    state_.started_at_ms = snap.started_at_ms;
    state_.home_connected = snap.home_connected;
    state_.away_connected = snap.away_connected;
    if (role == MatchLocalRole::Home) {
        state_.opponent_disconnected = !snap.away_connected;
    } else if (role == MatchLocalRole::Away) {
        state_.opponent_disconnected = !snap.home_connected;
    } else {
        state_.opponent_disconnected = false;
    }
    if (!state_.opponent_disconnected) {
        state_.opponent_disconnect_grace_secs = 0;
    }
}

void MatchSessionClient::prune_acked_locked(uint64_t ack_seq) {
    if (unacked_frames_.empty()) return;
    auto it = std::remove_if(unacked_frames_.begin(), unacked_frames_.end(), [&](const MatchFrame& f) {
        return f.seq <= ack_seq || f.match_id != state_.match_id;
    });
    unacked_frames_.erase(it, unacked_frames_.end());
}

void MatchSessionClient::record_unacked_locked(const MatchFrame& frame) {
    if (pending_cap_ == 0 || frame.seq == 0) return;
    for (const MatchFrame& existing : unacked_frames_) {
        if (existing.seq == frame.seq && existing.match_id == frame.match_id) {
            return;
        }
    }
    if (unacked_frames_.size() >= pending_cap_) {
        unacked_frames_.erase(unacked_frames_.begin());
    }
    unacked_frames_.push_back(frame);
}

bool MatchSessionClient::push_relayed_locked(RelayedMatchFrame frame) {
    if (relay_cap_ == 0) return false;
    if (relay_ring_.size() < relay_cap_) {
        relay_ring_.resize(relay_cap_);
    }
    if (relay_count_ == relay_cap_) {
        relay_ring_[relay_head_] = std::move(frame);
        relay_head_ = (relay_head_ + 1) % relay_cap_;
        return false;  // oldest frame evicted
    }
    const size_t tail = (relay_head_ + relay_count_) % relay_cap_;
    relay_ring_[tail] = std::move(frame);
    ++relay_count_;
    return true;
}

bool MatchSessionClient::apply_server_message(const ServerMessage& msg) {
    std::lock_guard<std::mutex> lk(mu_);

    if (const auto* ch = std::get_if<ServerMatchChallenged>(&msg)) {
        if (ch->challenge_id.empty()) return true;
        auto it = std::find_if(pending_challenges_.begin(), pending_challenges_.end(),
                               [&](const PendingMatchChallenge& p) { return p.challenge_id == ch->challenge_id; });
        PendingMatchChallenge entry{ch->challenge_id, ch->from_character_id, ch->from_name, ch->from_cartridge};
        if (it != pending_challenges_.end()) {
            *it = std::move(entry);
        } else {
            if (pending_challenges_.size() >= kMaxPendingMatchChallenges) {
                pending_challenges_.erase(pending_challenges_.begin());
            }
            pending_challenges_.push_back(std::move(entry));
        }
        return true;
    }

    if (const auto* dec = std::get_if<ServerMatchChallengeDeclined>(&msg)) {
        auto it = std::remove_if(pending_challenges_.begin(), pending_challenges_.end(),
                                 [&](const PendingMatchChallenge& p) { return p.challenge_id == dec->challenge_id; });
        pending_challenges_.erase(it, pending_challenges_.end());
        return true;
    }

    if (const auto* started = std::get_if<ServerMatchSessionStarted>(&msg)) {
        state_ = RealtimeMatchState{};
        last_relayed_server_seq_ = {0, 0};
        last_relayed_frame_seq_ = {0, 0};
        clear_rings_locked();
        pending_challenges_.clear();
        const MatchLocalRole role =
            (started->your_side == MatchSide::Home) ? MatchLocalRole::Home : MatchLocalRole::Away;
        apply_snapshot_locked(started->session, role);
        state_.last_local_tick = started->session.tick;
        return true;
    }

    if (const auto* spec = std::get_if<ServerMatchSpectateStarted>(&msg)) {
        state_ = RealtimeMatchState{};
        last_relayed_server_seq_ = {0, 0};
        last_relayed_frame_seq_ = {0, 0};
        clear_rings_locked();
        apply_snapshot_locked(spec->session, MatchLocalRole::Spectator);
        return true;
    }

    if (const auto* spec_end = std::get_if<ServerMatchSpectateEnded>(&msg)) {
        if (state_.active && state_.local_role == MatchLocalRole::Spectator &&
            state_.match_id == spec_end->match_id) {
            state_.active = false;
            state_.local_role = MatchLocalRole::None;
            state_.spectate_end_reason = spec_end->reason;
            clear_rings_locked();
        }
        return true;
    }

    if (const auto* ack = std::get_if<ServerMatchFrameAck>(&msg)) {
        if (!state_.active || state_.match_id != ack->match_id) return true;
        if (ack->seq > state_.last_ack_seq) state_.last_ack_seq = ack->seq;
        if (ack->seq > state_.local_seq) state_.local_seq = ack->seq;
        if (ack->server_seq > state_.last_server_seq) state_.last_server_seq = ack->server_seq;
        if (ack->tick <= kMaxMatchTicks && ack->tick > state_.tick) state_.tick = ack->tick;
        prune_acked_locked(state_.last_ack_seq);
        return true;
    }

    if (const auto* rel = std::get_if<ServerMatchFrameRelayed>(&msg)) {
        if (!state_.active || state_.match_id != rel->match_id) return true;
        const size_t side_idx = (rel->side == MatchSide::Home) ? 0u : 1u;
        if (rel->server_seq == 0 ||
            rel->server_seq <= last_relayed_server_seq_[side_idx] ||
            rel->frame.match_id != rel->match_id ||
            rel->frame.seq == 0 ||
            rel->frame.seq <= last_relayed_frame_seq_[side_idx] ||
            rel->frame.tick > kMaxMatchTicks ||
            !valid_match_stylus(rel->frame.stylus_x, rel->frame.stylus_y)) {
            ++state_.relayed_frames_rejected;
            return true;
        }
        last_relayed_server_seq_[side_idx] = rel->server_seq;
        last_relayed_frame_seq_[side_idx] = rel->frame.seq;
        if (rel->server_seq > state_.last_server_seq) state_.last_server_seq = rel->server_seq;
        if (rel->frame.tick > state_.tick) state_.tick = rel->frame.tick;

        RelayedMatchFrame entry;
        entry.from_character_id = rel->from_character_id;
        entry.side = rel->side;
        entry.server_seq = rel->server_seq;
        entry.frame = rel->frame;
        if (!push_relayed_locked(std::move(entry))) {
            ++state_.relayed_frames_dropped;
        }
        ++state_.relayed_frames_received;
        return true;
    }

    if (const auto* score = std::get_if<ServerMatchScoreUpdated>(&msg)) {
        if (!state_.active || state_.match_id != score->match_id) return true;
        if (score->score_home > kMaxMatchScore || score->score_away > kMaxMatchScore ||
            score->tick > kMaxMatchTicks) {
            return true;
        }
        state_.score_home = score->score_home;
        state_.score_away = score->score_away;
        if (score->tick > state_.tick) state_.tick = score->tick;
        return true;
    }

    if (const auto* ph = std::get_if<ServerMatchPhaseChanged>(&msg)) {
        if (!state_.active || state_.match_id != ph->match_id) return true;
        if (ph->tick > kMaxMatchTicks) return true;
        state_.phase = ph->phase;
        if (ph->tick > state_.tick) state_.tick = ph->tick;
        return true;
    }

    if (const auto* warn = std::get_if<ServerMatchDesyncWarning>(&msg)) {
        if (!state_.active || state_.match_id != warn->match_id) return true;
        state_.desync_warning_count = warn->mismatch_count;
        state_.max_desync_mismatches = warn->max_mismatches;
        state_.last_desync_tick = warn->tick;
        state_.desync_aborted = warn->aborted;
        if (warn->aborted) {
            state_.phase = MatchPhase::Finished;
        }
        return true;
    }

    if (const auto* dc = std::get_if<ServerMatchPlayerDisconnected>(&msg)) {
        if (!state_.active || state_.match_id != dc->match_id) return true;
        if (dc->side == MatchSide::Home) {
            state_.home_connected = false;
        } else {
            state_.away_connected = false;
        }
        if (state_.is_participant() && state_.local_side() != dc->side) {
            state_.opponent_disconnected = true;
            state_.opponent_disconnect_grace_secs = dc->grace_secs;
        }
        return true;
    }

    if (const auto* rc = std::get_if<ServerMatchPlayerReconnected>(&msg)) {
        if (!state_.active || state_.match_id != rc->match_id) return true;
        if (rc->side == MatchSide::Home) {
            state_.home_connected = true;
        } else {
            state_.away_connected = true;
        }
        if (state_.is_participant() && state_.local_side() != rc->side) {
            state_.opponent_disconnected = false;
            state_.opponent_disconnect_grace_secs = 0;
        }
        return true;
    }

    if (const auto* recon = std::get_if<ServerMatchReconnected>(&msg)) {
        const bool same_match = (state_.match_id == recon->session.match_id);
        if (!same_match) {
            state_ = RealtimeMatchState{};
            last_relayed_server_seq_ = {0, 0};
            last_relayed_frame_seq_ = {0, 0};
            clear_rings_locked();
        }
        const MatchLocalRole role =
            (recon->your_side == MatchSide::Home) ? MatchLocalRole::Home : MatchLocalRole::Away;
        apply_snapshot_locked(recon->session, role);
        if (recon->last_ack_seq > state_.last_ack_seq) state_.last_ack_seq = recon->last_ack_seq;
        if (recon->last_ack_seq > state_.local_seq) state_.local_seq = recon->last_ack_seq;
        if (recon->session.tick > state_.last_local_tick) state_.last_local_tick = recon->session.tick;
        prune_acked_locked(state_.last_ack_seq);
        return true;
    }

    if (const auto* done = std::get_if<ServerMatchCompleted>(&msg)) {
        if (state_.match_id == done->match_id) {
            state_.active = false;
            state_.completed = true;
            state_.reconnect_pending = false;
            state_.phase = MatchPhase::Finished;
            state_.final_status = done->status;
            state_.elo_delta = done->elo_delta;
            state_.new_elo = done->new_elo;
            unacked_frames_.clear();
        }
        return true;
    }

    // Back too late: the server has closed the match without this console.
    if (const auto* error = std::get_if<ServerError>(&msg);
        error && state_.active && (error->code == "match_not_found" || error->code == "match_finished" ||
                                   error->code == "reconnect_expired")) {
        state_.active = false;
        state_.completed = true;
        state_.reconnect_pending = false;
        state_.phase = MatchPhase::Finished;
        unacked_frames_.clear();
        return true;
    }

    return false;
}

bool MatchSessionClient::build_local_frame(uint32_t tick,
                                           uint32_t input_bits,
                                           uint16_t stylus_x,
                                           uint16_t stylus_y,
                                           MatchActionKind action_kind,
                                           const uint8_t* ram_snapshot,
                                           size_t ram_snapshot_len,
                                           std::optional<uint64_t> state_hash_override,
                                           MatchFrame& out_frame) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!state_.is_participant() || state_.phase == MatchPhase::Finished) return false;
    if (tick > kMaxMatchTicks || tick < state_.last_local_tick) return false;

    clamp_match_stylus(stylus_x, stylus_y);

    ++state_.local_seq;
    state_.last_local_tick = tick;
    if (tick > state_.tick) state_.tick = tick;

    MatchFrame f;
    f.match_id = state_.match_id;
    f.seq = state_.local_seq;
    f.tick = tick;
    f.input_bits = input_bits;
    f.stylus_x = stylus_x;
    f.stylus_y = stylus_y;
    f.action_kind = action_kind;

    if (state_hash_override.has_value()) {
        f.state_hash = state_hash_override;
    } else if (is_match_checkpoint_tick(tick)) {
        f.state_hash = compute_match_state_hash(state_.rng_seed,
                                                tick,
                                                state_.phase,
                                                state_.score_home,
                                                state_.score_away,
                                                ram_snapshot,
                                                ram_snapshot_len);
    }

    record_unacked_locked(f);
    out_frame = std::move(f);
    return true;
}

void MatchSessionClient::record_sent_frame(const MatchFrame& frame) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!state_.is_participant() || frame.match_id != state_.match_id || frame.seq == 0) return;
    if (frame.seq > state_.local_seq) state_.local_seq = frame.seq;
    if (frame.tick <= kMaxMatchTicks) {
        if (frame.tick > state_.last_local_tick) state_.last_local_tick = frame.tick;
        if (frame.tick > state_.tick) state_.tick = frame.tick;
    }
    if (frame.seq > state_.last_ack_seq) {
        record_unacked_locked(frame);
    }
}

void MatchSessionClient::mark_transport_disconnected() noexcept {
    std::lock_guard<std::mutex> lk(mu_);
    if (state_.is_participant() && !state_.completed && state_.phase != MatchPhase::Finished) {
        state_.reconnect_pending = true;
    }
}

std::string MatchSessionClient::pending_reconnect_match_id() const {
    std::lock_guard<std::mutex> lk(mu_);
    if (state_.reconnect_pending && !state_.match_id.empty()) {
        return state_.match_id;
    }
    return {};
}

size_t MatchSessionClient::collect_replay_frames(std::vector<MatchFrame>& out) const {
    std::lock_guard<std::mutex> lk(mu_);
    size_t added = 0;
    for (const MatchFrame& f : unacked_frames_) {
        if (f.match_id == state_.match_id && f.seq > state_.last_ack_seq) {
            out.push_back(f);
            ++added;
        }
    }
    return added;
}

bool MatchSessionClient::has_active_match() const noexcept {
    std::lock_guard<std::mutex> lk(mu_);
    return state_.active;
}

bool MatchSessionClient::is_participant() const noexcept {
    std::lock_guard<std::mutex> lk(mu_);
    return state_.is_participant();
}

bool MatchSessionClient::is_spectator() const noexcept {
    std::lock_guard<std::mutex> lk(mu_);
    return state_.is_spectator();
}

RealtimeMatchState MatchSessionClient::state() const {
    std::lock_guard<std::mutex> lk(mu_);
    return state_;
}

size_t MatchSessionClient::relayed_queue_size() const noexcept {
    std::lock_guard<std::mutex> lk(mu_);
    return relay_count_;
}

size_t MatchSessionClient::unacked_frame_count() const noexcept {
    std::lock_guard<std::mutex> lk(mu_);
    return unacked_frames_.size();
}

bool MatchSessionClient::poll_relayed_frame(RelayedMatchFrame& out) {
    std::lock_guard<std::mutex> lk(mu_);
    if (relay_count_ == 0 || relay_ring_.empty()) return false;
    out = std::move(relay_ring_[relay_head_]);
    relay_head_ = (relay_head_ + 1) % relay_cap_;
    --relay_count_;
    return true;
}

size_t MatchSessionClient::drain_relayed_frames(std::vector<RelayedMatchFrame>& out, size_t max_count) {
    if (max_count == 0) return 0;
    std::lock_guard<std::mutex> lk(mu_);
    size_t n = 0;
    while (n < max_count && relay_count_ > 0 && !relay_ring_.empty()) {
        out.push_back(std::move(relay_ring_[relay_head_]));
        relay_head_ = (relay_head_ + 1) % relay_cap_;
        --relay_count_;
        ++n;
    }
    return n;
}

std::optional<PendingMatchChallenge> MatchSessionClient::latest_challenge() const {
    std::lock_guard<std::mutex> lk(mu_);
    if (pending_challenges_.empty()) return std::nullopt;
    return pending_challenges_.back();
}

bool MatchSessionClient::dismiss_challenge(std::string_view challenge_id) {
    std::lock_guard<std::mutex> lk(mu_);
    const size_t before = pending_challenges_.size();
    auto it = std::remove_if(pending_challenges_.begin(), pending_challenges_.end(),
                             [&](const PendingMatchChallenge& p) { return p.challenge_id == challenge_id; });
    pending_challenges_.erase(it, pending_challenges_.end());
    return pending_challenges_.size() != before;
}

// --- Non-blocking OnlineBridge ---------------------------------------------------

struct OnlineBridge::Impl {
    std::atomic<OnlineState>& state;
    OnlineConfig config;
    ParsedServerUrl url;
    OnlineBridgeOptions options;

    std::atomic<bool> stop_requested{false};
    std::thread io_thread;

    std::mutex send_mu;
    std::deque<ClientMessage> send_queue;

    std::mutex recv_mu;
    std::deque<ServerMessage> recv_queue;

    std::mutex transport_mu;
    OnlineTransport* active_transport = nullptr;

    std::unique_ptr<MatchSessionClient> match_client;

    std::atomic<uint64_t> messages_sent{0};
    std::atomic<uint64_t> messages_received{0};
    std::atomic<uint64_t> bytes_sent{0};
    std::atomic<uint64_t> bytes_received{0};
    std::atomic<uint64_t> send_dropped{0};
    std::atomic<uint64_t> recv_dropped{0};
    std::atomic<uint64_t> decode_rejected{0};
    std::atomic<int64_t> last_rtt_ms{-1};
    std::atomic<uint64_t> last_heard_ms{0};  // monotonic_ms of the last bytes read, 0 before

    explicit Impl(std::atomic<OnlineState>& st,
                  std::unique_ptr<MatchSessionClient> existing_match = nullptr)
        : state(st),
          match_client(existing_match ? std::move(existing_match)
                                      : std::make_unique<MatchSessionClient>()) {}

    ~Impl() {
        config.clear_secret();
    }

    void wake_io() {
        std::lock_guard<std::mutex> lk(transport_mu);
        if (active_transport) active_transport->wake();
    }

    bool enqueue_send(ClientMessage msg) {
        if (const auto* mf = std::get_if<ClientMatchFrame>(&msg); mf && match_client) {
            match_client->record_sent_frame(mf->frame);
        }
        {
            std::lock_guard<std::mutex> lk(send_mu);
            if (send_queue.size() >= kSendQueueCapacity) {
                send_dropped.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            send_queue.push_back(std::move(msg));
        }
        wake_io();
        return true;
    }

    bool push_recv(ServerMessage msg) {
        std::lock_guard<std::mutex> lk(recv_mu);
        if (recv_queue.size() >= kRecvQueueCapacity) {
            recv_dropped.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        recv_queue.push_back(std::move(msg));
        return true;
    }

    bool write_all_bounded(OnlineTransport& tr, const uint8_t* data, size_t len, uint32_t timeout_ms) {
        size_t off = 0;
        const uint64_t deadline = monotonic_ms() + timeout_ms;
        while (off < len && !stop_requested.load(std::memory_order_acquire)) {
            size_t wrote = 0;
            const TransportIoResult r = tr.write_nonblocking(data + off, len - off, wrote);
            if (r == TransportIoResult::Ok) {
                off += wrote;
                bytes_sent.fetch_add(wrote, std::memory_order_relaxed);
                continue;
            }
            if (r == TransportIoResult::WouldBlock) {
                const uint64_t now = monotonic_ms();
                if (now >= deadline) return false;
                tr.poll_ready(static_cast<uint32_t>(std::min<uint64_t>(deadline - now, 25)), true);
                continue;
            }
            return false;
        }
        return off == len;
    }

    bool perform_handshake(OnlineTransport& tr, WsFrameDecoder& decoder) {
        uint8_t nonce[16] = {};
        if (!csprng_bytes(nonce, sizeof(nonce))) return false;
        const std::string client_key = base64_encode(nonce, sizeof(nonce));
        const std::string expected_accept = ws_compute_accept_key(client_key);

        const std::string engine_ver =
            config.engine_version.empty() ? std::string(kDefaultEngineVersion) : config.engine_version;
        const std::string req = ws_build_handshake_request(url, client_key, engine_ver);
        if (!write_all_bounded(tr, reinterpret_cast<const uint8_t*>(req.data()), req.size(),
                               options.handshake_timeout_ms)) {
            return false;
        }

        std::string hdr_buf;
        hdr_buf.reserve(512);
        const uint64_t deadline = monotonic_ms() + options.handshake_timeout_ms;
        uint8_t tmp[1024];

        while (!stop_requested.load(std::memory_order_acquire)) {
            size_t got = 0;
            const TransportIoResult r = tr.read_nonblocking(tmp, sizeof(tmp), got);
            if (r == TransportIoResult::Ok && got > 0) {
                bytes_received.fetch_add(got, std::memory_order_relaxed);
                if (hdr_buf.size() + got > kMaxHttpHeaderBytes + sizeof(tmp)) return false;
                hdr_buf.append(reinterpret_cast<const char*>(tmp), got);
                const size_t end_pos = hdr_buf.find("\r\n\r\n");
                if (end_pos != std::string::npos) {
                    const std::string_view headers(hdr_buf.data(), end_pos + 2);
                    if (!ws_validate_handshake_response(headers, expected_accept)) return false;
                    const size_t body_off = end_pos + 4;
                    if (body_off < hdr_buf.size()) {
                        if (!decoder.append(reinterpret_cast<const uint8_t*>(hdr_buf.data() + body_off),
                                            hdr_buf.size() - body_off)) {
                            return false;
                        }
                    }
                    return true;
                }
                if (hdr_buf.size() > kMaxHttpHeaderBytes) return false;
                continue;
            }
            if (r == TransportIoResult::WouldBlock) {
                const uint64_t now = monotonic_ms();
                if (now >= deadline) return false;
                tr.poll_ready(static_cast<uint32_t>(std::min<uint64_t>(deadline - now, 25)), false);
                continue;
            }
            return false;
        }
        return false;
    }

    void io_main() {
        state.store(OnlineState::Connecting, std::memory_order_release);

        std::unique_ptr<OnlineTransport> transport;
        if (options.transport_factory) {
            transport = options.transport_factory(url);
        } else {
            transport = std::make_unique<PlainSocketTransport>();
        }
        if (!transport) {
            if (match_client) match_client->mark_transport_disconnected();
            state.store(OnlineState::Disconnected, std::memory_order_release);
            return;
        }

        NTR_LOG("[online] connecting to %s:%u%s\n", url.host.c_str(), unsigned(url.port), url.path.c_str());
        // Before connecting: the server gives a new connection a few seconds to say hello.
        std::string game_data;
        if (options.game_data) {
            const uint64_t since = monotonic_ms();
            while (!options.game_data(game_data) && !stop_requested.load(std::memory_order_acquire) &&
                   monotonic_ms() - since < options.game_data_wait_ms) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }

        if (!transport->connect(url, options.connect_timeout_ms)) {
            NTR_LOG("[online] transport connect timed out or refused\n");
            if (match_client) match_client->mark_transport_disconnected();
            state.store(OnlineState::Disconnected, std::memory_order_release);
            return;
        }

        {
            std::lock_guard<std::mutex> lk(transport_mu);
            active_transport = transport.get();
        }

        auto detach_transport = [&]() {
            {
                std::lock_guard<std::mutex> lk(transport_mu);
                active_transport = nullptr;
            }
            transport->close();
        };

        WsFrameDecoder decoder(kMaxWsFrameBytes, true);
        if (!perform_handshake(*transport, decoder)) {
            NTR_LOG("[online] websocket handshake rejected\n");
            detach_transport();
            if (match_client) match_client->mark_transport_disconnected();
            state.store(OnlineState::Disconnected, std::memory_order_release);
            return;
        }
        last_heard_ms.store(monotonic_ms(), std::memory_order_relaxed);  // its answer; the first messages may be in it

        state.store(OnlineState::Authenticating, std::memory_order_release);
        NTR_LOG("[online] authenticating with gateway\n");

        std::vector<uint8_t> tx_buf;
        size_t tx_off = 0;

        auto queue_ws_frame = [&](WsOpcode op, const uint8_t* data, size_t len) -> bool {
            if (tx_off > 0 && tx_off == tx_buf.size()) {
                tx_buf.clear();
                tx_off = 0;
            }
            return ws_encode_client_frame(op, data, len, tx_buf);
        };

        auto queue_client_msg = [&](const ClientMessage& msg) -> bool {
            std::string json;
            if (!encode_client_message(msg, json)) return false;
            if (!queue_ws_frame(WsOpcode::Text,
                                reinterpret_cast<const uint8_t*>(json.data()),
                                json.size())) {
                return false;
            }
            messages_sent.fetch_add(1, std::memory_order_relaxed);
            return true;
        };

        // Send initial ClientHello frame carrying the one-time ticket (never logged).
        {
            ClientHello hello;
            hello.protocol_version = kProtocolVersion;
            hello.ticket = config.ticket;
            hello.engine_version =
                config.engine_version.empty() ? std::string(kDefaultEngineVersion) : config.engine_version;
            hello.game_data = game_data;
            const bool queued = queue_client_msg(hello);
            // Wipe ticket immediately after framing Hello so it does not remain in memory.
            secure_zero(hello.ticket.data(), hello.ticket.size());
            config.clear_secret();
            if (!queued) {
                detach_transport();
                if (match_client) match_client->mark_transport_disconnected();
                state.store(OnlineState::Disconnected, std::memory_order_release);
                return;
            }
        }

        bool peer_closed = false;
        uint64_t next_ping_seq = 1;
        uint64_t last_ping_sent_ms = monotonic_ms();
        uint64_t pending_ping_seq = 0;
        uint64_t pending_ping_ms = 0;
        uint8_t rx_chunk[4096];

        while (!stop_requested.load(std::memory_order_acquire) && transport->is_connected()) {
            // 1. Drain outbound ClientMessage queue into tx_buf.
            while (tx_buf.size() - tx_off < kMaxWsFrameBytes * 2) {
                ClientMessage outbound;
                {
                    std::lock_guard<std::mutex> lk(send_mu);
                    if (send_queue.empty()) break;
                    outbound = std::move(send_queue.front());
                    send_queue.pop_front();
                }
                if (const auto* ping = std::get_if<ClientPing>(&outbound)) {
                    pending_ping_seq = ping->seq;
                    pending_ping_ms = monotonic_ms();
                }
                queue_client_msg(outbound);
            }

            // 2. Periodic keepalive ClientPing when connected.
            if (options.keepalive_interval_ms > 0 &&
                state.load(std::memory_order_acquire) == OnlineState::Connected) {
                const uint64_t now = monotonic_ms();
                if (now - last_ping_sent_ms >= options.keepalive_interval_ms) {
                    const uint64_t seq = next_ping_seq++;
                    if (queue_client_msg(ClientPing{seq})) {
                        pending_ping_seq = seq;
                        pending_ping_ms = now;
                        last_ping_sent_ms = now;
                    }
                }
            }

            // 3. Flush tx_buf non-blockingly.
            bool write_blocked = false;
            while (tx_off < tx_buf.size()) {
                size_t wrote = 0;
                const TransportIoResult wr =
                    transport->write_nonblocking(tx_buf.data() + tx_off, tx_buf.size() - tx_off, wrote);
                if (wr == TransportIoResult::Ok) {
                    tx_off += wrote;
                    bytes_sent.fetch_add(wrote, std::memory_order_relaxed);
                } else if (wr == TransportIoResult::WouldBlock) {
                    write_blocked = true;
                    break;
                } else {
                    break;
                }
            }
            if (tx_off == tx_buf.size()) {
                tx_buf.clear();
                tx_off = 0;
            }
            if (!transport->is_connected()) break;

            // 4. Read available bytes non-blockingly into decoder.
            bool read_any = false;
            bool read_eof = false;
            // A pass takes less than the decoder holds: after a cut, seconds of messages come at once.
            size_t pass = 0;
            while (pass + sizeof(rx_chunk) <= kMaxWsFrameBytes) {
                size_t got = 0;
                const TransportIoResult rr = transport->read_nonblocking(rx_chunk, sizeof(rx_chunk), got);
                if (rr == TransportIoResult::Ok && got > 0) {
                    read_any = true;
                    pass += got;
                    bytes_received.fetch_add(got, std::memory_order_relaxed);
                    last_heard_ms.store(monotonic_ms(), std::memory_order_relaxed);
                    if (!decoder.append(rx_chunk, got)) {
                        NTR_LOG("[online] oversized frame rejected; closing transport\n");
                        const uint8_t code[2] = {0x03, 0xF1};  // 1009 Message Too Big
                        queue_ws_frame(WsOpcode::Close, code, sizeof(code));
                        read_eof = true;
                        break;
                    }
                    continue;
                }
                if (rr == TransportIoResult::WouldBlock) break;
                read_eof = true;
                break;
            }

            if (options.keepalive_interval_ms > 0 && options.dead_peer_ms > 0 &&
                state.load(std::memory_order_acquire) == OnlineState::Connected &&
                monotonic_ms() - last_heard_ms.load(std::memory_order_relaxed) > options.dead_peer_ms) {
                NTR_LOG("[online] nothing from the gateway for %u s: connection closed\n", options.dead_peer_ms / 1000);
                read_eof = true;
            }

            // 5. Decode and dispatch any complete WebSocket frames.
            bool fatal_ws = false;
            while (true) {
                WsFrame frame;
                const WsDecodeStatus ds = decoder.next_frame(frame);
                if (ds == WsDecodeStatus::NeedMoreData) break;
                if (ds == WsDecodeStatus::FrameTooLarge) {
                    NTR_LOG("[online] oversized frame rejected; closing transport\n");
                    const uint8_t code[2] = {0x03, 0xF1};  // 1009 Message Too Big
                    queue_ws_frame(WsOpcode::Close, code, sizeof(code));
                    fatal_ws = true;
                    break;
                }
                if (ds == WsDecodeStatus::ProtocolViolation) {
                    NTR_LOG("[online] protocol violation; closing transport\n");
                    const uint8_t code[2] = {0x03, 0xEA};  // 1002 Protocol Error
                    queue_ws_frame(WsOpcode::Close, code, sizeof(code));
                    fatal_ws = true;
                    break;
                }

                if (frame.opcode == WsOpcode::Ping) {
                    queue_ws_frame(WsOpcode::Pong, frame.payload.data(), frame.payload.size());
                    continue;
                }
                if (frame.opcode == WsOpcode::Pong) {
                    continue;
                }
                if (frame.opcode == WsOpcode::Close) {
                    peer_closed = true;
                    const uint8_t code[2] = {0x03, 0xE8};  // 1000 Normal Closure
                    queue_ws_frame(WsOpcode::Close, code, sizeof(code));
                    fatal_ws = true;
                    break;
                }
                if (frame.opcode != WsOpcode::Text) {
                    continue;
                }

                const std::string_view text(reinterpret_cast<const char*>(frame.payload.data()),
                                            frame.payload.size());
                ServerMessage decoded;
                if (!decode_server_message(text, decoded)) {
                    decode_rejected.fetch_add(1, std::memory_order_relaxed);
                    NTR_LOG("[online] ignored malformed gateway payload\n");
                    continue;
                }

                messages_received.fetch_add(1, std::memory_order_relaxed);

                if (const auto* w = std::get_if<ServerWelcome>(&decoded)) {
                    state.store(OnlineState::Connected, std::memory_order_release);
                    last_ping_sent_ms = monotonic_ms();
                    // Not the character's name: the log goes into bug reports.
                    NTR_LOG("[online] connected (%s) map=%u ch=%u (%zu/%zu)\n", cartridge_code(w->cartridge),
                            unsigned(w->map_id), unsigned(w->channel_id),
                            w->online_players, w->max_players);
                    if (config.channel_id != 0 && config.channel_id != w->channel_id) {
                        queue_client_msg(ClientSwitchChannel{config.channel_id});
                    }
                    std::string resume_match_id = config.reconnect_match_id;
                    if (resume_match_id.empty() && match_client) {
                        resume_match_id = match_client->pending_reconnect_match_id();
                    }
                    if (!resume_match_id.empty()) {
                        if (queue_client_msg(ClientMatchReconnect{resume_match_id})) {
                            NTR_LOG("[online] requesting match session resume\n");
                        }
                    }
                } else if (const auto* q = std::get_if<ServerQueued>(&decoded)) {
                    state.store(OnlineState::Queued, std::memory_order_release);
                    NTR_LOG("[online] queued at position %zu/%zu (wait ~%llu s)\n",
                            q->position, q->queue_len,
                            static_cast<unsigned long long>(q->estimated_wait_secs));
                } else if (const auto* p = std::get_if<ServerPong>(&decoded)) {
                    if (pending_ping_seq != 0 && p->seq == pending_ping_seq) {
                        const uint64_t now = monotonic_ms();
                        if (now >= pending_ping_ms) {
                            last_rtt_ms.store(static_cast<int64_t>(now - pending_ping_ms),
                                              std::memory_order_relaxed);
                        }
                        pending_ping_seq = 0;
                    }
                } else if (std::holds_alternative<ServerError>(decoded)) {
                    NTR_LOG("[online] gateway rejected request\n");
                }

                if (match_client) {
                    match_client->apply_server_message(decoded);
                    if (std::holds_alternative<ServerMatchReconnected>(decoded)) {
                        std::vector<MatchFrame> replay;
                        const size_t n = match_client->collect_replay_frames(replay);
                        if (n > 0) {
                            NTR_LOG("[online] replaying %zu unacknowledged match frames\n", n);
                            for (const MatchFrame& f : replay) {
                                queue_client_msg(ClientMatchFrame{f});
                            }
                        }
                    } else if (const auto* warn = std::get_if<ServerMatchDesyncWarning>(&decoded)) {
                        NTR_LOG("[online] match sync mismatch (%u/%u)\n",
                                unsigned(warn->mismatch_count), unsigned(warn->max_mismatches));
                    }
                }

                push_recv(std::move(decoded));
            }

            if (fatal_ws || read_eof) {
                // Best-effort flush of any Close frame queued above.
                if (tx_off < tx_buf.size() && transport->is_connected()) {
                    size_t wrote = 0;
                    transport->write_nonblocking(tx_buf.data() + tx_off, tx_buf.size() - tx_off, wrote);
                }
                break;
            }

            // 6. Wait for socket readability, writability, or wake() from game thread.
            const bool have_more_send = [&]() {
                std::lock_guard<std::mutex> lk(send_mu);
                return !send_queue.empty();
            }();
            const bool have_tx_pending = (tx_off < tx_buf.size()) || have_more_send;
            if (!read_any && (!have_tx_pending || write_blocked)) {
                transport->poll_ready(25, have_tx_pending);
            }
        }

        // Stopped here while still connected: what was already asked to be sent (a match given up) leaves
        // first, for at most half a second, then a clean Close (1000).
        if (stop_requested.load(std::memory_order_acquire) && !peer_closed && transport->is_connected()) {
            for (;;) {
                ClientMessage outbound;
                {
                    std::lock_guard<std::mutex> lk(send_mu);
                    if (send_queue.empty()) break;
                    outbound = std::move(send_queue.front());
                    send_queue.pop_front();
                }
                queue_client_msg(outbound);
            }
            std::vector<uint8_t> close_frame;
            const uint8_t code[2] = {0x03, 0xE8};  // 1000 Normal Closure
            if (ws_encode_client_frame(WsOpcode::Close, code, sizeof(code), close_frame)) {
                tx_buf.insert(tx_buf.end(), close_frame.begin(), close_frame.end());
            }
            const uint64_t deadline = monotonic_ms() + 500;
            while (tx_off < tx_buf.size() && transport->is_connected() && monotonic_ms() < deadline) {
                size_t wrote = 0;
                const TransportIoResult wr =
                    transport->write_nonblocking(tx_buf.data() + tx_off, tx_buf.size() - tx_off, wrote);
                if (wr == TransportIoResult::Ok) tx_off += wrote;
                else if (wr == TransportIoResult::WouldBlock) transport->poll_ready(25, true);
                else break;
            }
        }

        detach_transport();
        if (match_client) match_client->mark_transport_disconnected();
        state.store(OnlineState::Disconnected, std::memory_order_release);
        NTR_LOG("[online] transport disconnected\n");
    }
};

OnlineBridge::OnlineBridge() noexcept = default;

OnlineBridge::~OnlineBridge() {
    stop();
}

bool OnlineBridge::start_from_env(OnlineBridgeOptions options) {
    // Fast zero-allocation Solo check before constructing OnlineConfig strings.
    const char* raw_server = std::getenv("NTR_ONLINE_SERVER");
    const char* raw_ticket = std::getenv("NTR_ONLINE_TICKET");
    if (!raw_server || !*raw_server || !raw_ticket || !*raw_ticket) return false;

    OnlineConfig cfg;
    if (!load_online_config_from_env(cfg)) return false;
    return start(std::move(cfg), std::move(options));
}

bool OnlineBridge::start(OnlineConfig config, OnlineBridgeOptions options) {
    const OnlineState cur = state_.load(std::memory_order_acquire);
    if (cur == OnlineState::Disconnected && impl_) {
        stop();
    } else if (cur != OnlineState::Dormant) {
        config.clear_secret();
        return false;
    }

    ParsedServerUrl parsed;
    if (!parse_and_validate_server_url(config.server_url, parsed)) {
        config.clear_secret();
        NTR_LOG("[online] invalid server url rejected\n");
        return false;
    }
    if (!is_valid_ticket(config.ticket)) {
        config.clear_secret();
        NTR_LOG("[online] invalid session credentials rejected\n");
        return false;
    }
    if (parsed.use_tls && !options.transport_factory) {
        config.clear_secret();
        NTR_LOG("[online] tls transport backend unavailable for wss endpoint\n");
        return false;
    }

    auto impl = std::make_unique<Impl>(state_);
    impl->config = std::move(config);
    impl->url = std::move(parsed);
    impl->options = std::move(options);

    state_.store(OnlineState::Connecting, std::memory_order_release);
    impl_ = std::move(impl);
    impl_->io_thread = std::thread([ptr = impl_.get()]() { ptr->io_main(); });
    return true;
}

bool OnlineBridge::reconnect(OnlineConfig config, OnlineBridgeOptions options) {
    ParsedServerUrl parsed;
    if (!parse_and_validate_server_url(config.server_url, parsed)) {
        config.clear_secret();
        NTR_LOG("[online] invalid server url rejected\n");
        return false;
    }
    if (!is_valid_ticket(config.ticket)) {
        config.clear_secret();
        NTR_LOG("[online] invalid session credentials rejected\n");
        return false;
    }
    if (parsed.use_tls && !options.transport_factory) {
        config.clear_secret();
        NTR_LOG("[online] tls transport backend unavailable for wss endpoint\n");
        return false;
    }

    std::unique_ptr<MatchSessionClient> preserved_match;
    if (impl_) {
        impl_->stop_requested.store(true, std::memory_order_release);
        impl_->wake_io();
        if (impl_->io_thread.joinable()) impl_->io_thread.join();
        preserved_match = std::move(impl_->match_client);
        impl_.reset();
    }

    if (preserved_match) {
        preserved_match->mark_transport_disconnected();
        if (config.reconnect_match_id.empty()) {
            config.reconnect_match_id = preserved_match->pending_reconnect_match_id();
        }
    }

    auto impl = std::make_unique<Impl>(state_, std::move(preserved_match));
    impl->config = std::move(config);
    impl->url = std::move(parsed);
    impl->options = std::move(options);

    state_.store(OnlineState::Connecting, std::memory_order_release);
    impl_ = std::move(impl);
    impl_->io_thread = std::thread([ptr = impl_.get()]() { ptr->io_main(); });
    return true;
}

void OnlineBridge::stop() {
    if (!impl_) {
        state_.store(OnlineState::Dormant, std::memory_order_release);
        return;
    }
    impl_->stop_requested.store(true, std::memory_order_release);
    impl_->wake_io();
    if (impl_->io_thread.joinable()) impl_->io_thread.join();
    impl_.reset();
    state_.store(OnlineState::Dormant, std::memory_order_release);
    NTR_LOG("[online] bridge stopped\n");
}

bool OnlineBridge::send(const ClientMessage& msg) {
    if (!impl_ || !is_active()) return false;
    return impl_->enqueue_send(msg);
}

bool OnlineBridge::send_move(uint32_t map_id,
                             float x,
                             float y,
                             float z,
                             uint8_t dir,
                             uint8_t anim,
                             bool busy) {
    if (!valid_position(map_id, x, y, z)) return false;
    return send(ClientMove{map_id, x, y, z, dir, anim, busy});
}

bool OnlineBridge::send_chat(ChatChannel channel, std::string text) {
    if (text.empty() || !is_valid_utf8(text)) return false;
    if (const auto* lang = std::get_if<ChatChannelLanguage>(&channel); lang && lang->lang.empty()) {
        return false;
    }
    return send(ClientChat{std::move(channel), std::move(text)});
}

bool OnlineBridge::send_ping(uint64_t seq) {
    return send(ClientPing{seq});
}

bool OnlineBridge::send_join_matchmaking(MatchMode mode) {
    if (!impl_ || state() != OnlineState::Connected) return false;
    return send(ClientJoinMatchmaking{mode});
}

bool OnlineBridge::send_leave_matchmaking() {
    if (!impl_ || !is_active()) return false;
    return send(ClientLeaveMatchmaking{});
}

bool OnlineBridge::send_match_challenge(std::string target_character_id) {
    if (!impl_ || !is_active()) return false;
    if (target_character_id.empty() || !is_valid_utf8(target_character_id)) return false;
    return send(ClientMatchChallenge{std::move(target_character_id)});
}

bool OnlineBridge::send_match_challenge_respond(std::string challenge_id, bool accept, std::optional<std::string> reason) {
    // A disconnected/authenticating bridge can be active without a live queue consumer.
    // Only a locally admitted reply consumes the invitation; this is not a server ACK.
    if (!impl_ || state() != OnlineState::Connected) return false;
    if (challenge_id.empty() || !is_valid_utf8(challenge_id)) return false;
    if (!send(ClientMatchChallengeRespond{challenge_id, accept, std::move(reason)})) return false;
    if (impl_->match_client) {
        impl_->match_client->dismiss_challenge(challenge_id);
    }
    return true;
}

bool OnlineBridge::send_match_frame(uint32_t tick,
                                    uint32_t input_bits,
                                    uint16_t stylus_x,
                                    uint16_t stylus_y,
                                    MatchActionKind action_kind,
                                    const uint8_t* ram_snapshot,
                                    size_t ram_snapshot_len,
                                    std::optional<uint64_t> state_hash_override) {
    const OnlineState st = state();
    if (!impl_ || st == OnlineState::Dormant || st == OnlineState::Disconnected || !impl_->match_client) {
        return false;
    }
    MatchFrame frame;
    if (!impl_->match_client->build_local_frame(tick,
                                                input_bits,
                                                stylus_x,
                                                stylus_y,
                                                action_kind,
                                                ram_snapshot,
                                                ram_snapshot_len,
                                                state_hash_override,
                                                frame)) {
        return false;
    }
    return impl_->enqueue_send(ClientMatchFrame{std::move(frame)});
}

bool OnlineBridge::send_match_goal_event(uint32_t tick, MatchSide scorer_side) {
    if (!impl_ || !is_active() || !impl_->match_client) return false;
    const RealtimeMatchState st = impl_->match_client->state();
    if (!st.is_participant() || st.phase == MatchPhase::Finished || tick > kMaxMatchTicks) return false;
    const uint8_t cur_score = (scorer_side == MatchSide::Home) ? st.score_home : st.score_away;
    if (cur_score >= kMaxMatchScore) return false;
    return send(ClientMatchGoalEvent{st.match_id, tick, scorer_side});
}

bool OnlineBridge::send_match_phase_event(uint32_t tick, MatchPhase next_phase) {
    if (!impl_ || !is_active() || !impl_->match_client) return false;
    const RealtimeMatchState st = impl_->match_client->state();
    if (!st.is_participant() || st.phase == MatchPhase::Finished || tick > kMaxMatchTicks) return false;
    if (!valid_match_phase_transition(st.phase, next_phase, st.score_home, st.score_away)) return false;
    return send(ClientMatchPhaseEvent{st.match_id, tick, next_phase});
}

bool OnlineBridge::send_match_spectate(std::string match_id) {
    if (!impl_ || !is_active()) return false;
    if (match_id.empty() || !is_valid_utf8(match_id)) return false;
    if (impl_->match_client && impl_->match_client->is_participant()) return false;
    return send(ClientMatchSpectate{std::move(match_id)});
}

bool OnlineBridge::send_match_leave_spectate() {
    if (!impl_ || !is_active() || !impl_->match_client) return false;
    const RealtimeMatchState st = impl_->match_client->state();
    if (!st.is_spectator() || st.match_id.empty()) return false;
    return send(ClientMatchLeaveSpectate{st.match_id});
}

bool OnlineBridge::send_match_reconnect(std::string match_id) {
    if (!impl_ || !is_active()) return false;
    if (match_id.empty() && impl_->match_client) {
        match_id = impl_->match_client->pending_reconnect_match_id();
        if (match_id.empty()) {
            const RealtimeMatchState st = impl_->match_client->state();
            if (st.is_participant()) match_id = st.match_id;
        }
    }
    if (match_id.empty() || !is_valid_utf8(match_id)) return false;
    return send(ClientMatchReconnect{std::move(match_id)});
}

bool OnlineBridge::send_submit_match_result(uint8_t my_score, uint8_t opponent_score, bool forfeited) {
    if (!impl_ || !is_active() || !impl_->match_client) return false;
    if (my_score > kMaxMatchScore || opponent_score > kMaxMatchScore) return false;
    const RealtimeMatchState st = impl_->match_client->state();
    if (!st.is_participant() || st.match_id.empty()) return false;
    return send(ClientSubmitMatchResult{st.match_id, my_score, opponent_score, forfeited, {}, {}});
}

bool OnlineBridge::poll_message(ServerMessage& out) {
    if (!impl_) return false;
    std::lock_guard<std::mutex> lk(impl_->recv_mu);
    if (impl_->recv_queue.empty()) return false;
    out = std::move(impl_->recv_queue.front());
    impl_->recv_queue.pop_front();
    return true;
}

size_t OnlineBridge::drain_messages(std::vector<ServerMessage>& out, size_t max_count) {
    if (!impl_ || max_count == 0) return 0;
    size_t n = 0;
    std::lock_guard<std::mutex> lk(impl_->recv_mu);
    while (n < max_count && !impl_->recv_queue.empty()) {
        out.push_back(std::move(impl_->recv_queue.front()));
        impl_->recv_queue.pop_front();
        ++n;
    }
    return n;
}

RealtimeMatchState OnlineBridge::match_state() const {
    if (!impl_ || !impl_->match_client) return RealtimeMatchState{};
    return impl_->match_client->state();
}

std::optional<PendingMatchChallenge> OnlineBridge::pending_match_challenge() const {
    if (!impl_ || !impl_->match_client) return std::nullopt;
    return impl_->match_client->latest_challenge();
}

bool OnlineBridge::poll_relayed_match_frame(RelayedMatchFrame& out) {
    if (!impl_ || !impl_->match_client) return false;
    return impl_->match_client->poll_relayed_frame(out);
}

size_t OnlineBridge::drain_relayed_match_frames(std::vector<RelayedMatchFrame>& out, size_t max_count) {
    if (!impl_ || !impl_->match_client || max_count == 0) return 0;
    return impl_->match_client->drain_relayed_frames(out, max_count);
}

OnlineStats OnlineBridge::stats() const noexcept {
    OnlineStats s;
    if (!impl_) return s;
    s.messages_sent = impl_->messages_sent.load(std::memory_order_relaxed);
    s.messages_received = impl_->messages_received.load(std::memory_order_relaxed);
    s.bytes_sent = impl_->bytes_sent.load(std::memory_order_relaxed);
    s.bytes_received = impl_->bytes_received.load(std::memory_order_relaxed);
    s.send_dropped = impl_->send_dropped.load(std::memory_order_relaxed);
    s.recv_dropped = impl_->recv_dropped.load(std::memory_order_relaxed);
    s.decode_rejected = impl_->decode_rejected.load(std::memory_order_relaxed);
    s.last_rtt_ms = impl_->last_rtt_ms.load(std::memory_order_relaxed);
    if (const uint64_t heard = impl_->last_heard_ms.load(std::memory_order_relaxed);
        heard != 0 && impl_->options.keepalive_interval_ms > 0) {
        const uint64_t now = monotonic_ms();
        s.quiet_ms = now > heard ? now - heard : 0;
    }
    return s;
}

// --- Fresh tickets from the launcher (reconnection without a restart) ---------------------

LauncherAnswer launcher_request(std::string_view url, std::string_view key, std::string_view body, uint32_t timeout_ms,
                                size_t max_answer) {
    LauncherAnswer out;
    // Loopback http:// only (the launcher's own tunnel): the key and the answer never leave the PC.
    constexpr std::string_view kHttp = "http://";
    if (url.substr(0, kHttp.size()) != kHttp || key.empty() || key.size() > 256 || !is_printable_ascii(key)) return out;
    ParsedServerUrl parsed;
    if (!parse_and_validate_server_url(std::string("ws://").append(url.substr(kHttp.size())), parsed) ||
        parsed.use_tls || !parsed.is_loopback) {
        return out;
    }
    PlainSocketTransport t;
    if (!t.connect(parsed, timeout_ms)) return out;
    std::string req = std::string(body.empty() ? "GET " : "POST ") + parsed.path + " HTTP/1.1\r\nHost: " + parsed.host_header +
                      "\r\nAuthorization: Bearer " + std::string(key) + "\r\nAccept: application/json\r\n";
    if (!body.empty()) req += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    req += "Connection: close\r\n\r\n";
    req += body;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    auto left_ms = [&]() -> uint32_t {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return 0;
        return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count()) + 1;
    };
    size_t sent = 0;
    while (sent < req.size()) {
        size_t n = 0;
        const TransportIoResult r = t.write_nonblocking(reinterpret_cast<const uint8_t*>(req.data()) + sent,
                                                        req.size() - sent, n);
        if (r == TransportIoResult::Ok) {
            sent += n;
        } else if (r == TransportIoResult::WouldBlock && left_ms() > 0) {
            t.poll_ready(std::min<uint32_t>(left_ms(), 100), true);
        } else {
            secure_zero(req.data(), req.size());
            return out;
        }
    }
    secure_zero(req.data(), req.size());
    std::string resp;
    uint8_t buf[2048];
    for (;;) {
        size_t n = 0;
        const TransportIoResult r = t.read_nonblocking(buf, sizeof buf, n);
        if (r == TransportIoResult::Ok) {
            resp.append(reinterpret_cast<const char*>(buf), n);
            if (resp.size() > max_answer) return out;
        } else if (r == TransportIoResult::WouldBlock) {
            if (left_ms() == 0) return out;
            t.poll_ready(std::min<uint32_t>(left_ms(), 100), false);
        } else {
            break;  // closed: the whole answer is in
        }
    }
    t.close();
    const size_t head_end = resp.find("\r\n\r\n");
    if (head_end != std::string::npos && resp.compare(0, 9, "HTTP/1.1 ") == 0 && resp.size() >= 12) {
        out.status = std::atoi(resp.substr(9, 3).c_str());
        out.body = resp.substr(head_end + 4);
    }
    secure_zero(resp.data(), resp.size());
    secure_zero(buf, sizeof buf);
    return out;
}

TicketFetchResult fetch_launcher_ticket(std::string_view url, std::string_view key, std::string& ticket_out,
                                        uint32_t timeout_ms) {
    ticket_out.clear();
    LauncherAnswer answer = launcher_request(url, key, {}, timeout_ms, 16 * 1024);
    TicketFetchResult result = TicketFetchResult::Unavailable;
    if (answer.status == 202) {
        result = TicketFetchResult::Queued;  // the server is full: the launcher keeps the place
    } else if (answer.status == 401 || answer.status == 403) {
        result = TicketFetchResult::Refused;  // signed out, banned, or a wrong key
    } else if (answer.status == 200) {
        JsonVal root;
        JsonParser parser(answer.body);
        std::string ticket;
        if (parser.parse(root) && root.kind == JsonVal::Kind::Object && req_string(root, "ticket", ticket) &&
            is_valid_ticket(ticket)) {
            ticket_out = std::move(ticket);
            result = TicketFetchResult::Ok;
        }
    }
    if (!answer.body.empty()) secure_zero(answer.body.data(), answer.body.size());
    return result;
}

bool parse_social_state(std::string_view json, SocialState& out) {
    JsonVal root;
    JsonParser parser(json);
    if (!parser.parse(root) || root.kind != JsonVal::Kind::Object) return false;
    SocialState st;
    auto list = [&](const char* key, auto&& each) {
        const JsonVal* v = root.find(key);
        if (!v || v->kind != JsonVal::Kind::Array) return;
        size_t n = 0;
        for (const JsonVal& e : v->arr) {
            if (n++ >= kMaxSocialEntries) break;
            each(e);
        }
    };
    list("friends", [&](const JsonVal& e) {
        SocialFriend f;
        if (req_string(e, "id", f.id) && req_string(e, "character_id", f.character_id) && req_string(e, "name", f.name) &&
            opt_bool(e, "online", false, f.online) && opt_nullable_uint(e, "map_id", f.map_id) &&
            opt_nullable_uint(e, "channel_id", f.channel_id)) {
            req_string(e, "game", f.game);
            st.friends.push_back(std::move(f));
        }
    });
    auto requests = [&](const char* key, std::vector<SocialRequest>& to) {
        list(key, [&](const JsonVal& e) {
            SocialRequest r;
            if (req_string(e, "id", r.id) && req_string(e, "character_id", r.character_id) && req_string(e, "name", r.name)) {
                to.push_back(std::move(r));
            }
        });
    };
    requests("incoming_requests", st.incoming);
    requests("outgoing_requests", st.outgoing);
    if (const JsonVal* c = root.find("club"); c && c->kind == JsonVal::Kind::Object) {
        SocialClub club;
        if (req_string(*c, "id", club.id) && req_string(*c, "name", club.name) && req_string(*c, "tag", club.tag)) {
            st.club = std::move(club);
        }
    }
    list("blocked", [&](const JsonVal& e) {
        if (e.kind == JsonVal::Kind::String) st.blocked.push_back(e.str);
    });
    out = std::move(st);
    return true;
}

std::string social_error_code(std::string_view json) {
    JsonVal root;
    JsonParser parser(json);
    if (!parser.parse(root) || root.kind != JsonVal::Kind::Object) return {};
    const JsonVal* e = root.find("error");
    std::string code;
    if (e && e->kind == JsonVal::Kind::Object && req_string(*e, "code", code)) return code;
    req_string(root, "code", code);
    return code;
}

std::string social_ask_json(const SocialAsk& ask) {
    static constexpr const char* kActions[] = {"friend", "accept", "decline", "remove", "block", "report"};
    JsonWriter w;
    w.begin_obj();
    w.key("action");
    w.write_string(kActions[size_t(ask.action)]);
    auto field = [&](const char* key, const std::string& value) {
        if (value.empty()) return;
        w.comma();
        w.key(key);
        w.write_string(value);
    };
    field("id", ask.id);
    field("character_id", ask.character_id);
    if (ask.action == SocialAction::Report) {
        field("category", ask.category);
        field("excerpt", ask.excerpt);
        field("channel", ask.channel);
    }
    w.end_obj();
    return w.ok() ? w.str() : std::string();
}

}  // namespace ntr::online
